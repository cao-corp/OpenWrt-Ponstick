// SPDX-License-Identifier: GPL-2.0-only
// trace_equiv.uc — W714 P1's differential driver (trace_equiv.py): ONE target-ucode process compares, for every pair of files
// it is given, diagnose.uc's REFERENCE reading of `omci_trace --json` (trace_norm) with the C reading `omci_trace --assist`
// (read through trace_assist_doc, as read_trace reads it): `%J` of both, byte for byte.
//   pair:<json file>:<assist file>   -> { same, records, identity, attrs, count, total, held, available }
//   collect:<root>                   -> D.collect on a root holding a ring and an omci_trace (the real one, or one refusing
//                                       --assist): its `trace` vs trace_norm(<root>/ref.json) -> { same, reason, records, argv }
'use strict';
const fs = require('fs');
const D = loadfile(getenv('OMCI_ASSIST_LIB') + '/diagnose.uc')();
const out = {};
for (let arg in ARGV) {
	const m = match(arg, /^(pair|collect):(.*)$/);
	if (!m) {
		out[arg] = { error: 'bad argument' };
		continue;
	}
	if (m[1] == 'pair') {
		const f = split(m[2], ':');
		const ref = D.trace_norm(fs.readfile(f[0]));
		const c = D.trace_assist_doc(fs.readfile(f[1]));
		const jr = sprintf('%J', ref), jc = (c == null) ? null : sprintf('%J', c);
		let attrs = 0;
		for (let r in (ref.records ?? []))
			if (length(keys(r.attrs ?? {}))) attrs++;
		out[arg] = { same: jr === jc, c_doc: c != null, records: length(ref.records ?? []), identity: length(ref.identity ?? []),
			attrs: attrs, count: ref.count, total: ref.total, held: ref.held, available: ref.available,
			diff: (jr === jc) ? null : { ref: substr(jr, 0, 1500), c: substr(jc ?? 'null', 0, 1500) } };
	}
	else {
		const r = m[2];
		const inp = D.collect({ root: r });
		const ref = D.trace_norm(fs.readfile(r + '/ref.json'));
		const jt = sprintf('%J', inp.trace), jr = sprintf('%J', ref);
		out[arg] = { same: jt === jr, reason: inp.trace.reason, records: length(inp.trace.records ?? []),
			argv: trim(fs.readfile(r + '/trace.argv') ?? ''),
			diff: (jt === jr) ? null : { ref: substr(jr, 0, 1000), got: substr(jt, 0, 1000) } };
	}
}
print(sprintf('%J\n', out));
