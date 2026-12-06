// SPDX-License-Identifier: GPL-2.0-only
// pipe_oracle.uc — the tests' ORACLE of omcid's TEXT replies (#658 W903 F15, W910): `md` / `meg` through omci_pipe, parsed, as a
// mib.dump (STATUS_SCHEMA §26). Until W910 this parser was model.uc's second source "for an omcid without the API"; our omcid
// always has the API, so the shipped model / MIB viewer read the API only and this file is NOT installed. It stays the
// independent route to the same document: the scenarios' MIBs as omcid's text -> this parser -> a dump -> the model / the viewer
// through omcid's API model (tools/fake_omcid_api.uc) == the golden, as the API twin (fake_mib.py's own dump) is. The text comes
// from `pipe` run once per request: in model_test / mib_test src/mib/test/fifo_pipe.sh on fake_mib.py's FIFOs; in api_xdiff the
// REAL omci_pipe — since W914 the front end of OUR omcid's ubus method `cli` (omcid has ONE transport; --batch went with it).
//
//   const O = loadfile('…/pipe_oracle.uc')();
//   O.dump({ pipe, replies?, stated? })  -> { gen, seq, data_sync, omcc, me_count, mes, classes } | { error }   (the whole MIB)
//     stated: { "<c>": { layout, added } } — whose each class's layout is (r684 part MB2, mib.dump's class `layout` / `added`):
//     the text cannot carry it, so the harness hands the API's (api_xdiff); none = omcid's first layout, nothing appended
//   O.parse_md(text) · O.parse_meg(text, full) · O.attr_decode(a) · O.check_request(cmd) · O.run_batch(ctx, cmds, env)
//
// THE REPLY FORMAT (DATA: captured from stock2's omcid on the bench spare, 2026-09-28, src/mib/test/fixtures/real_stock2;
// the renderer of test/fake_mib.py reproduces all 111 captured MEs byte for byte):
//   meg ok:   "Class ID    = C (name)" "Instance ID = I" "Upload      = yes|no" "Alarms      = -|<28 bytes on 2 lines>"
//             79 dashes; per attribute "%2u %-25s %5db %-5s<11 prop chars>" (index = G.988 attribute number - 1), then
//             value line(s) starting with 3 spaces, then 79 dashes; a legend; ""; "errorcode=0".
//             value: size 1/2/4 without P -> "0x%0*x (%u|%d)" (the integer, big-endian = wire order); P (no swap) ->
//             "0x%02x " per byte + a second line = the bytes as text (IGNORED here: it can look like hex, e.g. OLT-G's
//             time of day prints "0x000000000000"); T (table) -> "0x%02x " per byte, a line per row (omcid @0x40495e:
//             "\n   " after every <size> bytes; no populated table was captured, so the parser also accepts rows split
//             across lines — it concatenates the tokens and cuts them by <size>); other sizes -> "0x%02x " per byte.
//   meg fail: "errorcode=-11" (instance) / "errorcode=-8" (class) FIRST, then the legend and a trailing "errorcode=0" —
//             the LAST errorcode is not the result; the first line is.
//   md:       "Found N Managed Entities in the MIB:", a +---/| table "|    %5d | %5d (0x%04x) | name", "errorcode=0".
'use strict';

'use strict';

const fs = require('fs');
const popen = fs.popen;
const MARK = '@@omci_model@@';
const READ_VERBS = { md: true, meg: true };         // everything else writes (SPEC_PIPES §2, omci_pipe verbs)

// ================================================================================================================
// PARSERS (exported for the tests)
// ================================================================================================================

// NO REGULAR EXPRESSION ON THE PARSE PATH: one musl regexec over a 200-byte string costs ~190 k guest instructions and a
// global match over one `meg` reply ~1.7 M (model_test.py --icount, IMPL_P2_MODEL.md §4.3) — the first version of this
// parser spent 3.5 M instructions per ME. Fixed columns, plain-string split/index/substr, and values decoded LAZILY
// (only the attributes a decoder reads; parse_meg(text, true) decodes all of them, for the tests).

// a string of decimal digits (optionally one leading '-') -> int, anything else -> null
function dec(x) {
	x = trim(x ?? '');
	let v = int(x);
	return (length(x) && type(v) == 'int' && sprintf('%d', v) === x) ? v : null;
}

// md -> { rows: [[class, inst], ...], found: N } or { error }
function parse_md(text) {
	if (type(text) != 'string') return { error: 'no reply' };
	let found = null, rows = [], rc = null;
	for (let l in split(text, '\n')) {
		let c0 = substr(l, 0, 1);
		if (c0 == '|') {
			// "|    %5d | %5d (0x%04x) | <name>"; the column-title row ("| Class id |") is not a row
			let f = split(l, '|'), c = int(f[1]), i = int(f[2]);
			if (length(f) >= 4 && type(c) == 'int' && type(i) == 'int' && index(f[2], ' (0x') > 0) push(rows, [c, i]);
		}
		else if (substr(l, 0, 6) == 'Found ' && index(l, ' Managed Entities') > 0)
			found = dec(substr(l, 6, index(l, ' Managed Entities') - 6));
		else if (substr(l, 0, 10) == 'errorcode=')
			rc = dec(substr(l, 10));
	}
	if (rc == null) return { error: 'md: no errorcode line (reply cut short?)' };
	if (rc != 0) return { error: sprintf('md: errorcode=%d', rc) };
	if (found == null || found != length(rows))
		return { error: sprintf('md: %d rows for "Found %s"', length(rows), found ?? '?') };
	return { rows, found };
}

// "0xHH 0xHH …" (omcid's "0x%02x " per byte, trimmed) -> a byte string, or null unless it is exactly that with `size`
// tokens (size -1: any count)
// (no per-token loop: n tokens of 4 characters and n-1 single blanks are 5n-1 characters; dropping every " 0x" must leave 2n
// characters, which hexdec + hexenc prove are lower-case hex digits — #520: the MIB viewer decodes every attribute of every ME)
function byte_list(t, size) {
	if (!length(t)) return size <= 0 ? '' : null;
	let n = (length(t) + 1) / 5;
	if (n != int(n) || (size >= 0 && n != size) || substr(t, 0, 2) != '0x') return null;
	let digits = replace(substr(t, 2), ' 0x', '');
	if (length(digits) != 2 * n) return null;
	let d = hexdec(digits);
	// hexdec accepts upper case; omcid prints "%02x": the round trip must give the same digits back
	return (d != null && hexenc(d) === digits) ? d : null;
}

const DASHES = '\n-------------------------------------------------------------------------------\n';
const PROPS_CH = '-RWSAOUTPNEY';
let props_seen = {};                         // property strings repeat: each distinct one is checked once
function props_ok(p) {
	if (props_seen[p]) return true;
	if (length(p) != 11) return false;
	for (let k = 0; k < 11; k++) if (index(PROPS_CH, substr(p, k, 1)) < 0) return false;
	props_seen[p] = true;
	return true;
}
const TYPES = { PTR: true, BF: true, SINT: true, UINT: true, STR: true, ENUM: true, TBL: true, '': true };

// read one attribute block's header (memoized): "%2u %-25s %5db %-5s<11 props>", from the RIGHT with fixed widths (a
// longer name only widens the middle); sets name, size, type, props, vtext; returns null when fine, else the reason
let hdr_seen = {};                           // a header line repeats across MEs of a class: each distinct one is parsed once
function attr_hdr(a) {
	if (a.size != null) return null;
	if (a.bad) return a.bad;
	let b = a.blk, nl = index(b, '\n'), l = nl < 0 ? b : substr(b, 0, nl), ln = length(l);
	let h = hdr_seen[l];
	if (h) {
		a.name = h[0]; a.type = h[1]; a.props = h[2];
		a.vtext = nl < 0 ? '' : substr(b, nl + 1);
		a.size = h[3];
		return null;
	}
	let ok = (ln >= 52 && substr(l, 2, 1) == ' ' && substr(l, ln - 18, 2) == 'b ' && substr(l, ln - 24, 1) == ' ');
	let size = ok ? dec(substr(l, ln - 23, 5)) : null, ty = ok ? trim(substr(l, ln - 16, 5)) : null;
	let props = ok ? substr(l, ln - 11) : null;
	if (size == null || size < 1 || !TYPES[ty] || !props_ok(props))
		return (a.bad = sprintf('unreadable attribute header "%s"', l));
	a.name = trim(substr(l, 3, ln - 27));
	a.type = ty;
	a.props = props;
	a.vtext = nl < 0 ? '' : substr(b, nl + 1);
	a.size = size;
	hdr_seen[l] = [ a.name, ty, props, size ];
	return null;
}

// decode one attribute's value text (memoized): sets a.data (byte string) or a.rows (table: one byte string per row);
// returns null when fine, else the reason
function attr_decode_text(a) {
	let why = attr_hdr(a);
	if (why) return why;
	let size = a.size, vt = a.vtext, nl0 = index(vt, '\n'), v0 = nl0 < 0 ? vt : substr(vt, 0, nl0);
	if (index(a.props, 'T') >= 0 || a.type == 'TBL') {
		let vals = split(vt, '\n');
		// a table: every "0xHH" token of every value line (omcid: a row per line), cut into rows of <size> bytes
		let parts = [];
		for (let v in vals) {
			if (index(v, 'table get error') >= 0) return (a.bad = trim(v));
			let t = trim(v);
			if (length(t)) push(parts, t);
		}
		let data = byte_list(join(' ', parts), -1);
		if (data == null) return (a.bad = 'table value is not "0xHH" tokens');
		if (length(data) % size) return (a.bad = sprintf('%d table bytes, not rows of %d', length(data), size));
		a.rows = [];
		for (let k = 0; k < length(data); k += size) push(a.rows, substr(data, k, size));
		return null;
	}
	if (index(a.props, 'P') < 0 && (size == 1 || size == 2 || size == 4)) {
		// "   0x%0*x (%u|%d)": the hex digits between "   0x" and " (", 2 per byte, big-endian
		let v = v0, p = index(v, ' ('), d = null;
		if (substr(v, 0, 5) == '   0x' && p == 5 + 2 * size && substr(v, length(v) - 1) == ')') {
			let dg = substr(v, 5, 2 * size);
			d = hexdec(dg);
			if (d != null && hexenc(d) !== dg) d = null;
		}
		if (d == null || length(d) != size) return (a.bad = sprintf('integer value line "%s"', v));
		a.data = d;
		return null;
	}
	// a byte list on the FIRST value line only (a P attribute's second line is its text rendering)
	let d = byte_list(trim(v0), size);
	if (d == null) return (a.bad = sprintf('not %d "0xHH" bytes: "%s"', size, trim(v0)));
	a.data = d;
	return null;
}

// (memoized by the attribute's whole block text too: the 64 upstream queues of a default MIB print the same block for most of
// their 16 attributes, and an identical block decodes identically — #520's MIB viewer decodes every attribute of every ME)
// bounded: rpcd keeps this module loaded for days and values that move (an optical level, a counter) add new blocks
let dec_seen = {}, dec_n = 0;
// nomemo (TASKS #636, W822): neither read nor fill the memo — the MIB viewer's one-shot build decodes every attribute of every
// ME once (it has its own per-class memo) and the memo would only hold ~2,000 decoded blocks until the process ends
function attr_decode(a, nomemo) {
	if (a.data != null || a.rows != null) return null;
	if (a.bad != null) return a.bad;          // (decoded before and unreadable — or a dumped value the adapter could not take)
	if (nomemo) return attr_decode_text(a);
	let hit = dec_seen[a.blk];
	if (hit) {
		a.name = hit.name; a.type = hit.type; a.props = hit.props; a.size = hit.size; a.vtext = hit.vtext;
		if (hit.rows != null) a.rows = slice(hit.rows); else a.data = hit.data;
		return null;
	}
	let why = attr_decode_text(a);
	if (!why && ++dec_n > 6000) { dec_seen = {}; dec_n = 1; }
	if (!why) dec_seen[a.blk] = { name: a.name, type: a.type, props: a.props, size: a.size, vtext: a.vtext, data: a.data, rows: a.rows };
	return why;
}


// meg -> { cls, inst, name, attrs: { <G.988 attr number>: { name, size, type, props, vtext[, data | rows] } } }
//        or { errorcode } (the ME/class does not exist) or { error } (a reply we cannot read)
function parse_meg(text, full) {
	if (type(text) != 'string' || !length(text)) return { error: 'meg: empty reply' };
	if (substr(text, 0, 10) == 'errorcode=') {
		let nl = index(text, '\n'), rc = dec(substr(text, 10, nl < 0 ? length(text) - 10 : nl - 10));
		if (rc == null) return { error: 'meg: unreadable errorcode line' };
		return rc == 0 ? { error: 'meg: errorcode=0 without a body' } : { errorcode: rc };
	}
	// "Class ID    = C (name)\nInstance ID = I\n"
	let n1 = index(text, '\n'), l0 = substr(text, 0, n1), rest = substr(text, n1 + 1), n2 = index(rest, '\n');
	let l1 = substr(rest, 0, n2), po = index(l0, ' (');
	let me = { cls: (substr(l0, 0, 14) == 'Class ID    = ' && po > 14) ? dec(substr(l0, 14, po - 14)) : null,
		name: po > 0 ? substr(l0, po + 2, length(l0) - po - 3) : null,
		inst: substr(l1, 0, 14) == 'Instance ID = ' ? dec(substr(l1, 14)) : null, attrs: {} };
	if (n1 < 0 || n2 < 0 || me.cls == null || me.inst == null || substr(l0, length(l0) - 1) != ')')
		return { error: 'meg: no Class ID / Instance ID header' };
	// the blocks between the 79-dash lines: [head, attribute…, legend + "\nerrorcode=N"]
	let blocks = split(text, DASHES), nb = length(blocks), last = blocks[nb - 1];
	let e = rindex(last, '\nerrorcode=');
	if (nb < 2 || e < 0 || dec(substr(last, e + 11)) == null)
		return { error: sprintf('meg %d/%d: no trailing errorcode (reply cut short?)', me.cls, me.inst) };
	for (let k = 1; k < nb - 1; k++) {
		// only the index here ("%2u " = the G.988 number - 1); the rest of the header and the value are read when an
		// attribute is used (attr_hdr / attr_decode), or all of them with `full`
		let b = blocks[k], ix = int(substr(b, 0, 2));
		if (type(ix) != 'int' || ix < 0 || substr(b, 2, 1) != ' ' || me.attrs[ix + 1])
			return { error: sprintf('meg %d/%d: unreadable attribute block "%s"', me.cls, me.inst, substr(b, 0, 60)) };
		let a = { blk: b };
		if (full) {
			let why = attr_decode(a);
			if (why) return { error: sprintf('meg %d/%d attr %d: %s', me.cls, me.inst, ix + 1, why) };
		}
		me.attrs[ix + 1] = a;
	}
	return me;
}

// ================================================================================================================
// THE PIPE (read-only)
// ================================================================================================================
function shq(s) { return "'" + replace(s, "'", "'\\''") + "'"; }

// true only for the read-only requests this module sends: `md` and `meg <class> <inst>` (exported for the tests)
function check_request(cmd) {
	if (type(cmd) != 'string' || index(cmd, '\n') >= 0 || index(cmd, ';') >= 0) return false;
	let w = split(cmd, ' '), verb = w[0];
	if (!READ_VERBS[verb]) return false;
	if (verb == 'md') return length(w) == 1;
	return length(w) == 3 && dec(w[1]) != null && dec(w[2]) != null && dec(w[1]) >= 0 && dec(w[2]) >= 0;
}

// the ONE read-only pipe reader. ctx = { pipe, calls, popens, replies?, deadline?, now }; every request must pass
// check_request() (else it dies). One shell for the round, one `pipe <request> 2>&1; echo "MARK<k>:$?"` line per request — the
// pipe's output and its exit code, in order. (W914: omci_pipe's --batch mode, the one-process form used here until then, went —
// over omcid's `cli` method a batch saved no process, each request being one ubus call either way.)
function run_batch(ctx, cmds, env) {
	let sh = '';
	for (let k = 0; k < length(cmds); k++) {
		if (!check_request(cmds[k]))
			die(sprintf('model.uc: refusing a non read-only pipe request "%s"', cmds[k]));
		sh += sprintf('%s %s 2>&1; echo "%s%d:$?"\n', shq(ctx.pipe), cmds[k], MARK, k);
	}
	if (ctx.replies) {
		// TEST SEAM (opts.replies = { "<request>": "<reply text>" }): no process at all, so the model's own CPU cost can be
		// counted (model_test.py --icount). A request with no reply behaves like a failed omci_pipe (rc 1).
		ctx.calls += length(cmds);
		ctx.popens++;
		return map(cmds, (c) => exists(ctx.replies, c) ? { rc: 0, out: ctx.replies[c] } : { rc: 1, out: '' });
	}
	if (ctx.deadline != null) {
		let left = ctx.deadline - (ctx.now() ?? 0);
		if (left < 1) return map(cmds, () => ({ rc: -1, out: '' }));
		sh = sprintf('timeout %d sh -c %s', left, shq(sh));
	}
	// TASKS #583: per-request limits for this round (omci_pipe's OMCI_PIPE_TOTAL_MS), inherited through `timeout` / `sh -c`;
	// env is built by the caller from integers only
	if (env) sh = env + sh;
	let p = popen(sh, 'r');
	if (!p) return map(cmds, () => ({ rc: -1, out: '' }));
	let out = p.read('all') ?? '';
	p.close();
	ctx.calls += length(cmds);
	ctx.popens++;
	let res = [], parts = split(out, MARK);
	// parts[0] = reply 0; parts[k] = "<k-1>:<rc>\n" + reply k; the last part = "<n-1>:<rc>\n"
	for (let k = 0; k < length(cmds); k++) {
		let body = parts[k] ?? '', tail = parts[k + 1];
		if (k > 0) { let nl = index(body, '\n'); body = nl < 0 ? '' : substr(body, nl + 1); }
		let rc = -1;
		if (tail != null) {
			let nl = index(tail, '\n'), f = split(nl < 0 ? tail : substr(tail, 0, nl), ':');
			if (length(f) == 2 && dec(f[0]) === k && dec(f[1]) != null) rc = dec(f[1]);
		}
		push(res, { rc, out: body });
	}
	return res;
}

// ================================================================================================================
// THE DUMP: what omcid's mib.dump would answer for the MIB the pipe printed (an ME whose meg fails is left out: one snapshot
// cannot list an ME it does not hold; class metadata = meg's attribute headers; values as hex; upload / alarms from meg's lines)
// ================================================================================================================
function upload_of(out) { return (index(out, '\nUpload      = no\n') >= 0) ? 'no' : 'yes'; }
function alarms_of(out) {
	let ap = index(out, '\nAlarms      = ');
	if (ap < 0) return null;
	let ae = index(substr(out, ap + 15), '\n----');
	let al = replace(replace(replace(substr(out, ap + 15, ae < 0 ? 0 : ae), '0x', ''), ' ', ''), '\n', '');
	return (al != '-' && length(al)) ? al : null;
}

function dump(opts) {
	opts = opts ?? {};
	let ctx = { pipe: opts.pipe ?? '/usr/sbin/omci_pipe', calls: 0, popens: 0, replies: opts.replies, now: () => null };
	let r1 = run_batch(ctx, [ 'md' ]);
	if (r1[0].rc != 0) return { error: sprintf('omci_pipe md exited %d', r1[0].rc) };
	let md = parse_md(r1[0].out);
	if (md.error) return { error: md.error };
	let res = run_batch(ctx, map(md.rows, (r) => sprintf('meg %d %d', r[0], r[1])));
	let mes = [], classes = {}, ds = 0;
	for (let k = 0; k < length(md.rows); k++) {
		let c = md.rows[k][0], i = md.rows[k][1], out = res[k].out;
		if (res[k].rc != 0) continue;
		let p = parse_meg(out, false);
		if (p.errorcode != null || p.error) continue;
		let attrs = {}, meta = [];
		for (let n in sort(map(keys(p.attrs), (x) => int(x)), (a, b) => a - b)) {
			let a = p.attrs[n], why = attr_decode(a);
			if (a.size == null) continue;
			push(meta, { n: n, name: a.name, size: a.size, fmt: a.type, props: a.props });
			if (why) attrs['' + n] = { error: why };
			else if (a.rows != null) attrs['' + n] = { rows: map(a.rows, (x) => hexenc(x)) };
			else attrs['' + n] = { raw: hexenc(a.data) };
		}
		push(mes, { class: c, inst: i, upload: upload_of(out), origin: 'template', alarms: alarms_of(out), attrs: attrs });
		let st = (opts.stated ?? {})['' + c] ?? {};
		classes['' + c] ??= { name: p.name, flags: 0, layout: st.layout ?? 1, added: st.added ?? [], attrs: meta };
		if (c == 2 && i == 0 && attrs['1'] && attrs['1'].raw != null) ds = int(attrs['1'].raw, 16);
	}
	return { gen: 1, seq: 0, data_sync: ds, omcc: 160, me_count: length(mes), mes: mes, classes: classes, pipe_calls: ctx.calls };
}

return { dump: dump, parse_md: parse_md, parse_meg: parse_meg, attr_decode: attr_decode, check_request: check_request,
	run_batch: run_batch };
