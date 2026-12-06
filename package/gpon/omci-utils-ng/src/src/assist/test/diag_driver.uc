// SPDX-License-Identifier: GPL-2.0-only
// diag_driver.uc — the test driver of diagnose.uc: one target-ucode process diagnoses every sandbox root given on the
// command line, in that order, and prints one line per root AS IT IS DIAGNOSED: { "<root>": <assist.json> } (assist_test.py
// diag_docs / Runner.stream; one qemu start instead of one per scenario — and a run judged root by root stops at its first
// failing check, TASKS #834 part BL7, instead of waiting for every root).
// <root>/gem_map.json, when present, is passed as opts.gem_map (what rpcd's luci.gpon passes from its qos_hw cache, #503);
// <root>/run_opts.json's keys are added to the options (#583: rpcd's omcid back-off). opts.ubus: fake_bus.uc's connection
// for the root (omci_ngd's live documents in <root>/fake_bus/), as rpcd hands its own.
'use strict';
const fs = require('fs');
const D = loadfile(getenv('OMCI_ASSIST_LIB') + '/diagnose.uc')();
const B = loadfile(sourcepath(0, true) + '/fake_bus.uc')();      // each root's omci_ngd / omcid over "ubus" (#658 W910)
for (let r in ARGV) {
	let gm = null;
	try { gm = json(fs.readfile(r + '/gem_map.json') ?? 'null'); } catch (e) { gm = 'unparseable'; }
	// <root>/run_opts.json, when present: the run options rpcd adds (#583: omcid_answering false during its back-off)
	let ro = null;
	try { ro = json(fs.readfile(r + '/run_opts.json') ?? 'null'); } catch (e) { ro = null; }
	const o = { root: r, gem_map: gm, ubus: B.conn(r) };
	if (type(ro) == 'object')
		for (let k, v in ro) o[k] = v;
	print(sprintf('%J\n', { [r]: D.run(o) }));
	fs.stdout.flush();
}
