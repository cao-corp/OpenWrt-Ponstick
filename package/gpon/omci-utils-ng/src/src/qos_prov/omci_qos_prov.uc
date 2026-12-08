#!/usr/bin/ucode
// SPDX-License-Identifier: GPL-2.0-only
// omci_qos_prov — which provider limit (OMCI traffic descriptor, ME 280) programmed which shaper / meter (TASKS #531, W764;
// document port_scoping/omci_utils/STATUS_SCHEMA.md §20; the rule: port_scoping/a4_specs/W764_531_shaper_provenance.md §2)
//
//   omci_qos_prov [--json | --text] [--mib PATH | --mib-text PATH] [--trace-text PATH] [--qos-hw PATH | --no-hw]
//                 [--iop-mask N] [--root DIR] [--omng PATH]
//
//   (default)        English text
//   --json           the omci-ng/1 document (tool `qos_prov`) on stdout
//   --mib PATH       mib.json to read (default /var/run/omci-ng/mib.json — the MIB viewer's cache; this program never asks omcid)
//   --mib-text PATH  a logger MIB file instead (a tester's run-mib.scrubbed.txt: the mib.json line the logger writes since #523,
//                    or its retired `omci-mib: dump` text form — the LAST dump in the file, TASKS #632 (a))
//   --trace-text P   omci_trace's printed text (a tester's run-omci_trace.scrubbed.txt): when each ME was created / set
//   --qos-hw PATH    `omng qos_hw`'s document instead of running it; --no-hw: no hardware (the prediction only)
//                    (default: runs `/usr/sbin/omng qos_hw --gem-ids <the MIB's GEM port ids>` under `timeout 20`: getters only)
//   --iop-mask N     omcid's IOP mask (default: the running omcid's own /var/run/omci-ng/omcid.json — iop_mask.value, TASKS #619 —
//                    else its `-i` from /proc/<pid>/cmdline (an older omcid); unknown when omcid does not run)
//   --root DIR       TESTS: a prefix for every file read (/var/run/omci-ng/…, /proc)
// rc 0 done · 2 BROKEN PROBE: no MIB (the document is still printed, complete=false) · 3 usage
// READ-ONLY: reads files and runs one getter walk; never talks to omcid (W759/W760: our MIB readers stay off its CLI pipe here).
'use strict';

const fs = require('fs');
const LIB = getenv('OMCI_QOS_PROV_LIB') ?? '/usr/share/omci-ng/assist/qos_prov.uc';     // the environment: tests only
const QP = loadfile(LIB)();

let fmt = 'text', mib_path = null, mib_text = null, trace_text = null, hw_path = null, no_hw = false, iop = null, root = '';
let omng = '/usr/sbin/omng', a = ARGV, i = 0;
function usage(msg) {
	warn((msg ? 'omci_qos_prov: ' + msg + '\n' : '') +
		'usage: omci_qos_prov [--json | --text] [--mib PATH | --mib-text PATH] [--trace-text PATH] [--qos-hw PATH | --no-hw]\n' +
		'                     [--iop-mask N]   (tests: [--root DIR] [--omng PATH])\n');
	exit(3);
}
function need(o) { if (i >= length(a) || !length(a[i])) usage(o + ' needs a value'); return a[i++]; }
while (i < length(a)) {
	let o = a[i++];
	if (o == '--json') fmt = 'json';
	else if (o == '--text') fmt = 'text';
	else if (o == '--mib') mib_path = need(o);
	else if (o == '--mib-text') mib_text = need(o);
	else if (o == '--trace-text') trace_text = need(o);
	else if (o == '--qos-hw') hw_path = need(o);
	else if (o == '--no-hw') no_hw = true;
	else if (o == '--root') root = need(o);
	else if (o == '--omng') omng = need(o);
	else if (o == '--iop-mask') {
		let s = need(o), n = match(s, /^0[xX][0-9a-fA-F]+$/) ? hex(s) : (match(s, /^[0-9]+$/) ? int(s) : null);
		if (n == null) usage('--iop-mask takes a number');
		iop = n;
	}
	else if (o == '-h' || o == '--help') usage();
	else usage('unknown argument ' + o);
}
if (mib_path != null && mib_text != null) usage('--mib and --mib-text exclude each other');
if (hw_path != null && no_hw) usage('--qos-hw and --no-hw exclude each other');

function rd(p) { return fs.readfile(p); }
function uptime_s() { let u = rd(root + '/proc/uptime'); return u ? int(split(u, '.')[0]) : 0; }

// omcid's IOP mask: TASKS #619 — our omcid resolves it itself (env > uci > 0) and publishes it in omcid.json, the document of ITS
// pid; an older omcid got `-i N` on its command line (stock2's omcid.sh passed `-i $omci_iop_mask`, default 0)
function omcid_doc_iop(pid) {
	let t = rd(root + '/var/run/omci-ng/omcid.json'), d = null;
	if (t) try { d = json(t); } catch (e) { d = null; }
	let o = (type(d) == 'object' && d.tool == 'omcid' && d.pid == pid && type(d.omcid) == 'object') ? d.omcid : null;
	let im = o ? o.iop_mask : null;
	if (type(im) != 'object' || type(im.value) != 'int')
		return null;
	// W1457 UC: the unit the descriptors are read in is omcid's td_unit (the owner's bit 0x10 only where he stated it, else what
	// the line shows): bit 0x10 of the mask handed on follows it, so the prediction scales x125 exactly where omcid does
	let u = (type(o.td_unit) == 'object') ? o.td_unit.unit : null;
	return (u == 'kbit') ? (im.value | 0x10) : (u == 'bytes') ? (im.value & ~0x10) : im.value;
}

function omcid_iop() {
	let d = fs.opendir(root + '/proc');
	if (!d) return null;
	let e, r = null;
	while ((e = d.read()) != null) {
		if (!match(e, /^[0-9]+$/)) continue;
		let c = rd(root + '/proc/' + e + '/cmdline');
		if (!c) continue;
		let v = split(rtrim(c, chr(0)), chr(0));
		if (!length(v) || !match(v[0], /(^|\/)omcid$/)) continue;
		r = omcid_doc_iop(int(e));
		if (r != null) break;
		for (let k = 1; k + 1 < length(v); k++)
			if (v[k] == '-i') {
				let s = v[k + 1];
				r = match(s, /^0[xX][0-9a-fA-F]+$/) ? hex(s) : (match(s, /^[0-9]+$/) ? int(s) : null);
			}
		if (r == null) r = 0;                 // omcid without -i: its mask starts at 0 (W679 §2: only -i writes it at start)
		break;
	}
	d.close();
	return r;
}

let view;
if (mib_text != null) view = QP.mib_from_text(rd(mib_text) ?? '');
else {
	// the document's TEXT one ME at a time (the same view as the whole parse, what rpcd's qos_prov_get reads); only a document
	// that is not a MIB is parsed whole again, to tell text that is not JSON (unreadable) from a JSON of another shape
	let t = rd(root + (mib_path ?? '/var/run/omci-ng/mib.json'));
	view = t ? QP.mib_from_doc_text(t) : QP.mib_from_doc(null);
	if (!t) view.error = 'mib:absent';
	else if (view.error == 'mib:shape') {
		let d = null;
		try { d = json(t); } catch (e) { d = null; }
		if (d == null) view.error = 'mib:unreadable';
	}
}
let tr = trace_text != null ? QP.trace_from_text(rd(trace_text) ?? '') : null;
if (iop == null) iop = omcid_iop();

let hw = null, hw_err = null;
if (hw_path != null) {
	let t = rd(hw_path);
	if (t) try { hw = json(t); } catch (e) { hw = null; }
	if (hw == null) hw_err = 'qos_hw:unreadable';
}
else if (!no_hw && view.complete) {
	let ids = [];
	for (let k, me in view.me['268'] ?? {}) if (type(me.a['1']) == 'int') push(ids, me.a['1']);
	ids = sort(ids, (x, y) => x - y);
	let cmd = sprintf('timeout 20 %s qos_hw %s 2>/dev/null', omng,
			  length(ids) ? '--gem-ids ' + join(',', slice(ids, 0, 64)) : '--gem-max 0');
	let p = fs.popen(cmd, 'r');
	if (p) {
		let t = p.read('all'); p.close();
		if (t) try { hw = json(t); } catch (e) { hw = null; }
	}
	if (hw == null) hw_err = 'qos_hw:failed';
}

let S = QP.join({ mib: view, qos_hw: hw, iop_mask: iop, trace: tr });
if (hw_err) push(S.errors, hw_err);
let self = int(fs.readlink('/proc/self') ?? '');
if (fmt == 'json') print(sprintf('%J', QP.document(S, type(self) == 'int' ? self : 0, uptime_s())), '\n');
else print(QP.text(S));
exit(S.complete ? 0 : 2);
