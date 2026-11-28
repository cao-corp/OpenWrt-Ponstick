// SPDX-License-Identifier: GPL-2.0-only
// fake_omcid_api.uc — the omcid API MODEL the consumers' tests answer from (TASKS #632 N1.1-N1.5): every method of OUR omcid's
// API (STATUS_SCHEMA §26) a test plays, from the STATE FILE DIR/state.json (read again at every call). ONE model, two doors
// (#658 W910): tools/fake_omcid_ubus.uc publishes it on a ubusd (tools/ubus_box.py); a test driver that runs a module in its
// own process hands the module a connection object whose call() is answer() (src/mib/test, tools/omcid_exec_diff).
//   const API = loadfile('fake_omcid_api.uc')()(DIR);   API.answer(method, args) -> the reply (an object), or an integer = the
//   ubus status of a failed call (state.json `fail`); every call is appended to DIR/calls.jsonl {m, args}
//   API.conn() -> a connection object (call / error / disconnect) answering from the model in this process
// The state file's keys, the paging and the faults: fake_omcid_ubus.uc's header.
'use strict';
const fs = require('fs');
const readfile = fs.readfile, writefile = fs.writefile, open = fs.open;

return function(DIR) {
	let used = {};                          // busy answers given so far, per method
	let pages = 0;                          // mib.dump pages served (seq_bump_after_pages)

	function state() {
		let t = readfile(DIR + '/state.json');
		try { return t ? json(t) : {}; } catch (e) { return {}; }
	}

	function log(m, args) {
		let f = open(DIR + '/calls.jsonl', 'a');
		if (f) { f.write(sprintf('%J\n', { m, args })); f.close(); }
	}

	function copy(x) { return json(sprintf('%J', x)); }

	// r684 part IH1: mib.state's `iphost` (omcid_me_uni.c THE IP HOST) — the dump's own `iphost` when the test gives one, else the
	// rule as far as a dump can show it: the lowest ME 134 instance uploaded, else the lowest (a dump carries no "no interface"
	// flag: a test of an ip_hosts instance names its iphost); null with no ME 134
	function iphost_of(d) {
		if (exists(d, 'iphost')) return d.iphost;
		let best = null;
		for (let me in (d.mes ?? []))
			if (me['class'] == 134 && (best == null || ((me.upload != 'no') != (best.upload != 'no') ? me.upload != 'no' : me.inst < best.inst)))
				best = me;
		return best ? best.inst : null;
	}

	function mib_state(S) {
		let d = S.dump ?? {};
		let r = { ok: true, gen: d.gen ?? 1, seq: d.seq ?? 0, data_sync: d.data_sync ?? 0, me_count: d.me_count ?? length(d.mes ?? []),
			omcc: d.omcc ?? 160, quiet_ms: 600000, last_reset: { mono_ms: 1000, by: 'start' }, upload: { active: false, last_mono_ms: 0 },
			iphost: iphost_of(d) };
		for (let k, v in (S.mib_state ?? {})) r[k] = v;
		return r;
	}

	function me_view(me, values) {
		let o = { class: me.class, inst: me.inst, upload: me.upload, origin: me.origin ?? 'template' };
		if (!values) return o;
		o.alarms = me.alarms;
		o.attrs = {};
		for (let n, v in (me.attrs ?? {}))
			o.attrs[n] = copy(v);
		return o;
	}

	function m_dump(S, a) {
		let d = S.dump ?? { mes: [], classes: {} };
		let gen = d.gen ?? 1, seq = d.seq ?? 0, start = 0;
		let maxb = a.max_bytes ?? S.page_max ?? 262144, values = a.values !== false, meta = a.meta !== false;
		if (maxb < 4096 || maxb > 786432) return { ok: false, error: 'invalid', detail: 'max_bytes outside 4096..786432' };
		if (a.cursor != null) {
			let c = split(a.cursor, ':');
			if (length(c) != 3) return { ok: false, error: 'invalid', detail: 'cursor is not <gen>:<seq>:<index>' };
			if (+c[0] != gen || +c[1] != seq) return { ok: false, error: 'changed', gen, seq };
			start = +c[2];
		}
		let want = null;
		if (type(a.classes) == 'array') { want = {}; for (let c in a.classes) want[c] = true; }
		let out = { ok: true, gen, seq, data_sync: d.data_sync ?? 0, omcc: d.omcc ?? 160, me_count: d.me_count ?? length(d.mes), mes: [] };
		let size = 256, cls = {}, next = null, kept = 0;
		for (let i = start; i < length(d.mes); i++) {
			let me = d.mes[i];
			if (want && !want[me.class]) continue;
			let v = me_view(me, values), n = length(sprintf('%J', v));
			let cm = (meta && !cls[me.class] && d.classes[me.class]) ? length(sprintf('%J', d.classes[me.class])) : 0;
			if (kept && size + n + cm > maxb) { next = sprintf('%d:%d:%d', gen, seq, i); break; }
			push(out.mes, v);
			size += n + cm;
			kept++;
			if (meta) cls[me.class] = true;
		}
		if (meta) {
			out.classes = {};
			for (let c in keys(cls)) out.classes[c] = d.classes[c];
		}
		out.next = next;
		pages++;
		if ((S.seq_bump_after_pages != null && pages == S.seq_bump_after_pages) || (S.seq_bump_every_page && next != null)) {
			// the MIB moves between two pages: the next page's cursor is stale (the state file is the test's: bumped in it)
			d.seq = seq + 1;
			writefile(DIR + '/state.json', sprintf('%J', S));
		}
		return out;
	}

	function m_me_get(S, a) {
		let d = S.dump ?? { mes: [], classes: {} };
		let c = d.classes[a.class];
		if (!c) return { ok: false, error: 'no_class', errorcode: -8, detail: 'the class is not in the MIB' };
		let me = null;
		for (let x in d.mes) if (x.class == a.class && x.inst == a.inst) { me = x; break; }
		if (!me) return { ok: false, error: 'no_me', errorcode: -11, detail: 'no such managed entity' };
		let v = me_view(me, true);
		let r = { ok: true, gen: d.gen ?? 1, seq: d.seq ?? 0, name: c.name, ...v };
		if (type(a.attrs) == 'array') {
			let keep = {}, ref = null;
			for (let n in a.attrs) {
				if (r.attrs['' + n] != null) keep['' + n] = r.attrs['' + n];
				else { ref ??= {}; ref['' + n] = { error: 'no_attr', errorcode: -7 }; }
			}
			r.attrs = keep;
			if (ref) r.refused = ref;
		}
		return r;
	}

	function answer(name, args) {
		let S = state(), a = args ?? {};
		log(name, a);
		if (S.sleep_ms && S.sleep_ms[name]) sleep(S.sleep_ms[name]);
		if (S.fail && S.fail[name]) return S.fail[name];
		if (S.busy && (used[name] ?? 0) < (S.busy[name] ?? 0)) { used[name] = (used[name] ?? 0) + 1; return { ok: false, error: 'busy' }; }
		switch (name) {
		case 'status':     return S.status ?? {};
		case 'mib.state': {
			let r = mib_state(S);
			if (S.seq_bump_after_state) {
				// the MIB moves right after this answer (before the caller's dump) — once: the flag goes with it
				S.dump.seq = (S.dump.seq ?? 0) + 1;
				delete S.seq_bump_after_state;
				writefile(DIR + '/state.json', sprintf('%J', S));
			}
			return r;
		}
		case 'mib.dump':   return m_dump(S, a);
		case 'me.get':     return m_me_get(S, a);
		case 'reregister': return S.reregister ?? { result: 'ok', line: 'cycled', mib: 'rebuilt', took_ms: 1 };
		case 'reload':     return S.reload ?? { result: 'ok' };
		case 'services':   return S.services ?? { ok: false, error: 'unavailable' };   // TASKS #672: the Service Map
		case 'profile_resolve':   // W1230: the draft's preview — the state's answer (default: an empty draft is the profile in force)
			return S.profile_resolve ?? { ok: true, same: true, checks: [], plan: { reregister: [], live: [], refused: [] },
				persona: { v: 2 }, suggest: [], suggest_more: 0 };
		}
		return { ok: false, error: 'invalid', detail: 'unknown method' };
	}

	// the in-process door: a connection object as rpcd hands one (opts.ubus) — call() on object `omcid` answers from the model,
	// an integer answer (`fail`) is that ubus status with no data; any other object: 4 (no such object)
	function conn() {
		let st = 0;
		return {
			call: (obj, method, args) => {
				if (obj != 'omcid') { st = 4; return null; }
				let r = answer(method, args);
				if (type(r) == 'int') { st = r; return null; }
				st = 0;
				return r;
			},
			error: () => st,
			disconnect: () => true,
		};
	}

	return { answer, state, conn };
};
