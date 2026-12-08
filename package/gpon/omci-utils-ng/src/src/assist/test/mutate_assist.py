#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""mutate_assist.py — every signature and every safety rule of the Connection Assistant is load-bearing: each mutant below
changes ONE of them in a copy of the installed files (src/assist/*.uc, src/kb/kb.uc + kb.json), and assist_test.py (run on that
copy with --lib, the mutant's groups only) must FAIL. The unmutated copy runs first, group by group side by side, and every
group must pass (else BROKEN PROBE: a test that fails anyway catches nothing).

On tools/mutlib.py (TASKS #834 part BL7): each mutant is a CHILD `assist_test.py --lib <its copy> --only <its groups>
--stop-at-first` in a session of its own (mutlib.sh_mutant: killed whole past RUN_TIMEOUT_S, read TIMEOUT), the mutants side by
side through the machine's test pool, the dearest first (build/scratch/assist_mut.cost.json); its run ENDS at its first failing
check (assist_test: first failing check: …) — a mutant not caught runs every check of its groups. The check that caught a mutant
is kept (build/scratch/assist_mut.first.json, mutlib.Memo) and its scenario / tick / journal case runs first the next time
(--first-check): an order, never a verdict. The persona library every child imports is computed once here (lib_dist, the same
tree) and handed over as <work>.library.json (ASSIST_TEST_LIBRARY): 1.3 s of each child's start.
  CAUGHT     assist_test rc 1 and its first failing check named
  SURVIVED   rc 0 (every check of the mutant's groups passed)
  BROKEN     any other end (rc 2 BROKEN PROBE, a traceback, a signal) — never counted caught
  TIMEOUT    past RUN_TIMEOUT_S, its whole process tree killed

usage: mutate_assist.py [--only NAME,…] [--work DIR]     rc 0 every mutant caught · 1 a mutant survived · 2 broken / timeout
       controls (tools/mutlib.py): MUTLIB_PLANT_SURVIVOR=1|each · MUTLIB_PLANT_BROKEN=1 (a needle no file holds) ·
       MUTLIB_PLANT_HUNG=1 (a real run under a sleeping wrapper: TIMEOUT)
"""
import argparse
import json
import os
import re
import shutil
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ASSIST = os.path.dirname(HERE)
NG = os.path.dirname(os.path.dirname(ASSIST))
sys.path.insert(0, os.path.join(NG, "tools"))
import mutlib                    # noqa: E402  (TASKS #834 part BL7: the one mutation runner)
FILES = ("diagnose.uc", "fixes.uc", "omci_assist.uc", "mem_admit.uc")
# E4 (W676): the knowledge base beside them, as installed (/usr/share/omci-ng/assist/kb.uc + kb.json); a mutant may name it
KB_DIR = os.path.join(os.path.dirname(ASSIST), "kb")
KB_FILES = ("kb.uc", "kb.json")


def src_of(f):
    return os.path.join(KB_DIR if f in KB_FILES else ASSIST, f)

# (name, file, old text (must occur exactly once), new text, test groups that must catch it)
MUTANTS = [
    # ---- W1024: THE attempt rule (one copy, fixes.uc; the agent API calls it too — agent_test.py group costs has its own mutants)
    ("attempt-o1-counted", "fixes.uc", "function olt_sees(line) {\n\treturn line.ploam == null || line.ploam != 1;",
     "function olt_sees(line) {\n\treturn true;", "fixes"),
    ("attempt-apply-past-rule", "fixes.uc", "\tconst pushed = rereg && attempt_apply(P, st, id, mark);",
     "\tconst pushed = rereg && (push(st.attempts, { time_s: time(), id: id, what: 'apply' }) || true);", "fixes"),
    ("attempt-undo-past-rule", "fixes.uc", "\t\tattempt_undo(P, st, id, rec);\n",
     "\t\tpush(st.attempts, { time_s: time(), id: id, what: 'undo' });\n", "fixes"),
    ("attempt-deferred-lost", "fixes.uc", "\tif (rec && rec.apply_uncounted) {", "\tif (false) {", "fixes"),
    # ---- TASKS #656 (W992): the OLT's LOID verdict (olt_requests.json logical_id_check) — scenarios loid_unknown / _password /
    # _clash / _accepted
    ("loid-not-outranking", "diagnose.uc", "\t\tconst lr = loid_rejection(inp);\n\t\tif (lr) {", "\t\tconst lr = loid_rejection(inp);\n\t\tif (false) {",
     "scenarios"),
    ("loid-accepted-refused", "diagnose.uc", "return (st == 2 || st == 3 || st == 4) ? { status: st,", "return (st >= 1) ? { status: st,",
     "scenarios"),
    ("loid-stage-text-one", "diagnose.uc", "\t\t\t\tlr.status == 3 ? 'The OLT refused this module", "\t\t\t\tfalse ? 'The OLT refused this module",
     "scenarios"),
    ("loid-clash-asks", "diagnose.uc", "\tif (lr.status == 4) {\n\t\tpush(out, finding('id.loid'", "\tif (false) {\n\t\tpush(out, finding('id.loid'",
     "scenarios"),
    ("loid-password-asks-loid", "diagnose.uc", "\t\tlr.status == 2\n\t\t\t? { tier: 2, kind: 'ask', label_code: 'fix.enter_loid',",
     "\t\tlr.status >= 2\n\t\t\t? { tier: 2, kind: 'ask', label_code: 'fix.enter_loid',", "scenarios"),
    # ---- W995 (TASKS #672, W991 G2 / G3 / G8): what the service stage judges — scenarios svc_absent_uni / svc_broadcast_no /
    # mgmt_not_delivered
    ("svc-absent-uni-counted", "diagnose.uc", "(x) => x.role != 'broadcast' && x.absent_uni !== true", "(x) => x.role != 'broadcast'",
     "scenarios"),
    ("svc-broadcast-counted", "diagnose.uc", "(x) => x.role != 'broadcast' && x.absent_uni !== true", "(x) => x.absent_uni !== true",
     "scenarios"),
    # TASKS #787: svc.conflict worded by the map's source — scenarios conflict_olt / _owner / _unsourced
    ("conflict-source-ignored", "diagnose.uc",
     "const src = (c.source == 'olt' || c.source == 'owner' || c.source == 'module') ? c.source : null;", "const src = null;",
     "scenarios"),
    ("conflict-module-as-olt", "diagnose.uc", "\t\tif (src == 'olt')\n", "\t\tif (src == 'olt' || src == 'module')\n", "scenarios"),
    ("conflict-module-unsourced", "diagnose.uc", "c.source == 'owner' || c.source == 'module') ? c.source", "c.source == 'owner') ? c.source",
     "scenarios"),
    ("conflict-olt-warns", "diagnose.uc", "if (src == 'olt')\n\t\t\tpush(out, finding(id, 'info',",
     "if (src == 'olt')\n\t\t\tpush(out, finding(id, 'warn',", "scenarios"),
    ("conflict-module-warns", "diagnose.uc", "if (src == 'module')\n\t\t\tpush(out, finding(id, 'info',",
     "if (src == 'module')\n\t\t\tpush(out, finding(id, 'warn',", "scenarios"),
    ("conflict-owner-as-olt", "diagnose.uc", "\t\tif (src == 'olt')\n", "\t\tif (src == 'olt' || src == 'owner')\n", "scenarios"),
    ("conflict-engine-text", "diagnose.uc",
     "'It is one of the internet, TV or management VLAN settings. The configuration page says why it is not in force.'",
     "facts.text ?? ''", "scenarios"),
    ("mgmt-string-compare", "diagnose.uc", "l.mgmt_delivered === false)", "l.mgmt_delivered == 'no')", "scenarios"),
    # ---- W1090 (TASKS #692): the VLANs passed as they are — scenario vlans_passed (W1131: no svc.untag_* finding)
    ("vlans-passed-silent", "diagnose.uc", "index(s.rules, 'R8') >= 0)", "index(s.rules, 'R9') >= 0)", "scenarios"),
    ("mgmt-null-fires", "diagnose.uc", "l.mgmt_delivered === false)", "l.mgmt_delivered !== true)", "scenarios"),
    # ---- W943: omci.reset_loop — the loop and its trigger
    ("loop-min", "diagnose.uc", "const RESET_LOOP_MIN = FLAP_MIN;", "const RESET_LOOP_MIN = FLAP_MIN + 10;", "scenarios"),
    ("loop-trigger-window", "diagnose.uc", "const RESET_TRIGGER_S = 30;", "const RESET_TRIGGER_S = -1;", "scenarios"),
    ("loop-burst-counted", "diagnose.uc", "const burst = r.type == ACT.mib_reset && last_down != null && last_down.type == ACT.mib_reset;",
     "const burst = false;", "scenarios"),
    ("loop-resend-ignored", "diagnose.uc", "(sends > 1) ? 'repeated' : 'answered'", "false ? 'repeated' : 'answered'", "scenarios"),
    # ---- TASKS #697 (W1096): the trigger re-aimed at the request the OLT reacted to — scenarios loop_micallan_1026 / _1027 (the
    # corpus sessions), loop_micallan_today (373 / 350 answered, the 278 write refused), loop_ordinary_start, loop_write
    ("loop-runup-whole-cycle", "diagnose.uc", "\t\t\tif (x.dir == 'down' && x.cls != 2 && RESET_WRITE['' + x.type])\n\t\t\t\tlast_w = j;",
     "\t\t\tif (false)\n\t\t\t\tlast_w = j;", "scenarios"),
    ("loop-maker-read-ignored", "diagnose.uc", "\t\t\tif (it.answer == 'answered' && !vendor_class(x.cls)) continue;",
     "\t\t\tif (it.answer == 'answered') continue;", "scenarios"),
    ("loop-ordinary-start-named", "diagnose.uc", "\t\t\tif (it.answer == 'answered' && !vendor_class(x.cls)) continue;",
     "\t\t\tif (false) continue;", "scenarios"),
    ("loop-write-trigger-off", "diagnose.uc", "\t\tif (trig == null && last_w >= 0 && near(R[last_w])) {", "\t\tif (false) {",
     "scenarios"),
    ("loop-counters-writes", "diagnose.uc", "\t\tif (RESET_READ['' + e.action] && type(e.clock_s) == 'int'", "\t\tif (type(e.clock_s) == 'int'",
     "scenarios"),
    ("loop-check-dropped", "diagnose.uc", "\t\tcheck = slice(filter(rc.check,", "\t\tcheck = slice(filter([],", "scenarios"),
    ("loop-check-cards-twice", "diagnose.uc", "\tfor (let it in rl.check)\n\t\to['' + it.class] = true;", "", "scenarios"),
    ("loop-counters-trigger-off", "diagnose.uc", "\tif (!trig && ct && ct.answers >= RESET_LOOP_MIN)", "\tif (false)", "scenarios"),
    ("loop-counters-one-refusal", "diagnose.uc", "\tif (!trig && ct && ct.answers >= RESET_LOOP_MIN)", "\tif (!trig && ct && ct.answers >= 1)", "scenarios"),
    ("loop-reg-flap-text", "diagnose.uc", "\tif (leaves >= FLAP_MIN && rl) {", "\tif (false) {", "scenarios"),
    ("loop-shallow-read", "diagnose.uc", "deep ? TRACE_LAST_LOOP : TRACE_LAST", "TRACE_LAST", "scenarios"),
    ("loop-trace-no-tci", "diagnose.uc", "\to.tci = first_int(r, [ 'tci', 'tid' ]);", "\to.tci = null;", "scenarios"),
    # ---- TASKS #697 (W1096): the deactivation loop (deact_loop, assist.json `loops`) — scenarios deact_*
    ("deact-password", "diagnose.uc", "s.mono_ms - p.to <= PASSWORD_WINDOW_MS)))\n\t\t\tcontinue;",
     "s.mono_ms - p.to <= PASSWORD_WINDOW_MS && false)))\n\t\t\tcontinue;", "scenarios"),
    ("loops-always-shown", "diagnose.uc", "...((rl || dl) ?", "...(true ?", "scenarios"),
    # TASKS #798: an old state file's record of the remedy trials is dropped (group fixes, the damaged state file)
    ("state-remedies-kept", "diagnose.uc", "\tdelete d.remedies;", "", "fixes"),
    # ---- TASKS #605 (W872): the O3 stall's discovery power stepping offer — never automatic (tier 2), only while it is off
    ("power-stepping-tier0", "diagnose.uc", "on ? null : { tier: 2, kind: 'uci', label_code: 'fix.sn_power_cycling',",
     "on ? null : { tier: 0, kind: 'uci', label_code: 'fix.sn_power_cycling',", "scenarios"),
    ("power-stepping-offered-when-on", "diagnose.uc", "\t\t\ton ? null : { tier: 2, kind: 'uci', label_code: 'fix.sn_power_cycling',",
     "\t\t\tfalse ? null : { tier: 2, kind: 'uci', label_code: 'fix.sn_power_cycling',", "scenarios"),
    ("power-stepping-counts-attempts", "diagnose.uc", "\t\t\t  counts_attempts: false, risk: 'launch_power' }));",
     "\t\t\t  risk: 'launch_power' }));", "scenarios,fixes"),
    # ---- light
    ("light-low-threshold", "diagnose.uc", "const LIGHT_LOW_DBM = -27;", "const LIGHT_LOW_DBM = -37;", "scenarios"),
    ("light-los-ignored", "diagnose.uc", "if (los === true)\n", "if (los === 'never')\n", "scenarios"),
    ("light-raw-zero-is-dark", "diagnose.uc", "else if (raw != null && raw > 0) {", "else if (raw != null && raw >= 0) {", "scenarios"),
    ("light-rssi-conversion", "diagnose.uc", "const RSSI_MW_DIV = 131072.0;", "const RSSI_MW_DIV = 16384.0;", "scenarios"),
    # ---- registration
    ("reg-password-window", "diagnose.uc", "const PASSWORD_WINDOW_MS = 30000;", "const PASSWORD_WINDOW_MS = 0;", "scenarios"),
    ("reg-password-kept-ignored", "diagnose.uc", "for (let k in [ 'ploam', 'ploam_kept' ])", "for (let k in [ 'ploam' ])",
     "scenarios"),   # TASKS #538 b: the refusal's Deactivate in omci_ngd's ploam_kept
    ("reg-password-window-large", "diagnose.uc", "const PASSWORD_WINDOW_MS = 30000;", "const PASSWORD_WINDOW_MS = 3000000;", "scenarios"),
    ("reg-stop-any-onu", "diagnose.uc", "return e.onu_id == 255 || onu_id == null || e.onu_id == onu_id;", "return true;", "scenarios"),
    ("reg-password-o5-between", "diagnose.uc", "\t\t\tif (!o5)\n\t\t\t\treturn {", "\t\t\tif (true)\n\t\t\t\treturn {", "scenarios"),
    ("reg-stop-not-ours", "diagnose.uc", "return e.onu_id == 255 || onu_id == null || e.onu_id == onu_id;", "return false;", "scenarios"),
    ("reg-flap-min", "diagnose.uc", "const FLAP_MIN = 3;", "const FLAP_MIN = 4;", "scenarios"),
    ("reg-settle", "diagnose.uc", "const SETTLE_S = 60;", "const SETTLE_S = 6000;", "scenarios"),
    ("reg-no-id-assigned", "diagnose.uc", "if (st == 3 && pf.sn_sent && !pf.assigned)", "if (st == 3 && pf.sn_sent && pf.assigned)", "scenarios"),
    ("reg-assign-self", "diagnose.uc", "e.name == 'Assign_ONU-ID' && match(e.info ?? '', /target=self/)", "e.name == 'Assign_ONU-ID'", "scenarios"),
    # TASKS #496 (a), W722: the O2<->O3 cycle on the r582 refused run's real rings (assist_test.py group `replay`)
    ("reg-cycle-to1-min", "diagnose.uc", "const CYCLE_TO1_MIN = 2;", "const CYCLE_TO1_MIN = 200;", "replay"),
    ("reg-cycle-known-ignored", "diagnose.uc", "\t\tif (k.known) {", "\t\tif (false) {", "replay"),
    ("reg-cycle-no-id-dropped", "diagnose.uc", "\t\tif (pf.sn_sent)\n\t\t\treturn stage('registered', 'err', 'reg.no_id'",
     "\t\tif (false)\n\t\t\treturn stage('registered', 'err', 'reg.no_id'", "replay"),
    ("reg-cycle-o4-not-cycle", "diagnose.uc", "(t.state != 2 && t.state != 3 && t.state != 4)", "(t.state != 2 && t.state != 3)", "replay"),
    # ---- omci
    ("omci-silent-threshold", "diagnose.uc", "const OMCI_SILENT_S = 60;", "const OMCI_SILENT_S = 6000;", "scenarios"),
    ("omci-get-not-looking", "diagnose.uc", "if (r.type == ACT.get || r.type == ACT.get_all_alarms", "if (r.type == 99 || r.type == ACT.get_all_alarms", "scenarios"),
    ("omci-identity-classes", "diagnose.uc", "const IDENTITY_CLASSES = { '7': true, '256': true, '257': true };", "const IDENTITY_CLASSES = { '7': true, '256': true };", "scenarios"),
    ("omci-stall-counters", "diagnose.uc", "stalled = created == 0 && uploads > 0;", "stalled = false;", "scenarios"),
    ("omci-busy-counted", "diagnose.uc", "e.result == 0 || e.result == RES.busy) continue;", "e.result == 0) continue;", "scenarios"),
    ("omci-down-errors-counted", "diagnose.uc", "if (type(e) != 'object' || e.direction != 'up' ||", "if (type(e) != 'object' ||", "scenarios"),
    # ---- ME findings
    ("trace-read-before-o5", "diagnose.uc", "const want_trace = !(type(st5) == 'int' && st5 != 5 && !opts.trace);",
     "const want_trace = true;", "scenarios"),
    ("trace-keeps-nothing-up", "diagnose.uc", "if (dir == 'up' && !uni_create && (res == null || res == 0 || res == RES.busy))", "if (dir == 'up')", "scenarios"),
    ("me-errors-no-dedup", "diagnose.uc", "return [ ...recorded, ...filter(counters, (e) => !seen[key(e)]) ];", "return [ ...recorded, ...counters ];", "scenarios"),
    ("me-errors-no-trace", "diagnose.uc", "const answers = merge_errors(errors_of(inp), trace_errors(inp.trace));", "const answers = errors_of(inp);", "scenarios"),
    ("me-class-repeat", "diagnose.uc", "if (b.n < 2 && b.writes < 1) continue;", "if (b.n < 3) continue;", "scenarios"),
    ("me-class-7-mocked", "diagnose.uc", "if (e.result != RES.unknown_me || e.class == 2 || e.class == 7) continue;", "if (e.result != RES.unknown_me || e.class == 2) continue;", "scenarios"),
    ("me-instance-slot", "diagnose.uc", "if ((e.instance & 0xff) != 1 || unis['' + e.instance]) continue;", "if ((e.instance & 0xff) != 2) continue;", "scenarios"),
    ("me-instance-ours", "diagnose.uc", "if ((e.instance & 0xff) != 1 || unis['' + e.instance]) continue;", "if ((e.instance & 0xff) != 1) continue;", "scenarios"),
    ("me-uni-veip-code", "diagnose.uc", "(a == 11 ? 'veip' : a == 1 ? 'pptp' : null)", "(a == 12 ? 'veip' : a == 1 ? 'pptp' : null)", "scenarios"),
    ("me-uni-accepted", "diagnose.uc", "if (failed == 0) return;", "if (false) return;", "scenarios"),
    # ---- the firmware guard, the remote-control record, the liveness of the producers
    ("guard-off", "diagnose.uc", "if (g.olt_fw_guard == '0')\n", "if (g.olt_fw_guard == '1')\n", "scenarios"),
    ("guard-log", "diagnose.uc", "if (type(log) == 'array' && length(log)) {", "if (type(log) == 'array' && length(log) > 99) {", "scenarios"),
    # (re-aimed 2026-10-16, TASKS #620's run: #622 rebuilt find_remote_control around omcid's ME 158 record and the old needle
    # was gone — the mutant was BROKEN on master 2ee75e22)
    ("remote-control", "diagnose.uc", "\tif (!length(rc.items))\n\t\treturn;", "\tif (true)\n\t\treturn;", "scenarios"),
    ("liveness", "diagnose.uc", "return type(pid) == 'int' && pid > 0 && fs.stat(P.proc + '/' + pid) != null;", "return true;", "scenarios"),
    # ---- robustness (junk inputs)
    ("robust-timeline", "diagnose.uc", "const timeline = filter((ev && type(ev.s.timeline) == 'array') ? ev.s.timeline : [], (t) => type(t) == 'object');", "const timeline = (ev && type(ev.s.timeline) == 'array') ? ev.s.timeline : [];", "robust"),
    # ---- fixes: safety
    # ---- TASKS #679 (W1050): THE attempt rule — the OLT's verdict on each attempt, the two limits, the cool-down, the report's
    # list (assist_test.py group fixes, its "rule:" checks; the agent API's calls of it are agent_test.py's attempts group)
    ("rule-accepted-limit", "fixes.uc", "const ACCEPTED_ACK = 5;", "const ACCEPTED_ACK = 6;", "fixes"),
    ("rule-refused-limit", "fixes.uc", "const REFUSED_WARN = 2, REFUSED_ACK = 3;", "const REFUSED_WARN = 2, REFUSED_ACK = 4;", "fixes"),
    ("rule-refused-warn", "fixes.uc", "const REFUSED_WARN = 2, REFUSED_ACK = 3;", "const REFUSED_WARN = 3, REFUSED_ACK = 3;", "fixes"),
    ("rule-buckets-merged", "fixes.uc", "const acc = c.accepted + c.pending + c.unknown, ref = c.refused;",
     "const acc = c.n, ref = c.refused;", "fixes"),
    ("rule-unknown-as-refused", "fixes.uc", "const acc = c.accepted + c.pending + c.unknown, ref = c.refused;",
     "const acc = c.accepted + c.pending, ref = c.refused + c.unknown;", "fixes"),
    ("rule-accepted-without-omci", "fixes.uc", "\t\tconst omci = L.omci_s != null && L.omci_s * 1000 + 999 >= t.mono_ms",
     "\t\tconst omci = true || L.omci_s != null && L.omci_s * 1000 + 999 >= t.mono_ms", "fixes"),
    ("rule-accepted-not-held", "fixes.uc", "\t\tif (held && omci)\n\t\t\tpush(out", "\t\tif (omci)\n\t\t\tpush(out", "fixes"),
    ("rule-own-leave-ignored", "fixes.uc", "\t\tif (tl[i].state <= 1) {\n\t\t\tfrom = tl[i].mono_ms - 1;",
     "\t\tif (false) {\n\t\t\tfrom = tl[i].mono_ms - 1;", "fixes"),
    # W1053 (the orchestrator's refinement): refused = an ACTIVE rejection — not being admitted is pending
    ("rule-rejection-without-password", "fixes.uc", "\t\t\tfor (let pw in pf.password)\n\t\t\t\tif (type(pw.from) == 'int' && st.mono_ms >= pw.from",
     "\t\t\tpush(rej, { mono_ms: st.mono_ms, pw_ms: st.mono_ms });\n\t\t\tfor (let pw in pf.password)\n\t\t\t\tif (type(pw.from) == 'int' && st.mono_ms >= pw.from",
     "fixes"),
    ("rule-fall-is-rejection", "fixes.uc", "\t\tif (x.state == 7 && (to == null || x.mono_ms <= to))",
     "\t\tif ((x.state == 7 || (x.state == 2 && x.previous >= 3)) && (to == null || x.mono_ms <= to))", "fixes"),
    ("rule-o7-ignored", "fixes.uc", "\t\tif (x.state == 7 && (to == null || x.mono_ms <= to))", "\t\tif (false)", "fixes"),
    # (the orchestrator's decision: the outcome by persistence and the final result) — judged by the first event; refused before
    # the window ends
    ("rule-first-event", "fixes.uc", "\tif (length(filter(accepted_sessions(L, j.tl), (x) => x.from <= wend)))\n\t\treturn 'accepted';",
     "\tif (length(rejections(L, j.from, wend, j.tl)))\n\t\treturn 'refused';\n\tif (length(filter(accepted_sessions(L, j.tl), (x) => x.from <= wend)))\n\t\treturn 'accepted';",
     "fixes"),
    ("rule-refused-before-window-end", "fixes.uc", "\tif (!late)\n\t\treturn 'pending';\n\treturn length(rejections(",
     "\tif (!late && !length(rejections(L, j.from, wend, j.tl)))\n\t\treturn 'pending';\n\treturn length(rejections(", "fixes"),
    ("rule-loid-ignored", "fixes.uc", "\tconst loid = (type(la) == 'object' && (la.status == 2", "\tconst loid = false && (type(la) == 'object' && (la.status == 2",
     "fixes"),
    ("rule-verdict-not-stored", "fixes.uc", "\t\t\ta.outcome = o;\n\t\t\ta.outcome_s = time();\n\t\t\tchanged = true;",
     "\t\t\tchanged = true;", "fixes"),
    ("rule-cooldown-off", "fixes.uc", "const cd = o.automated ? cooldown_left(st, L, o.undo_of) : 0;", "const cd = 0;", "fixes"),
    ("rule-cooldown-ends-at-refusal", "fixes.uc", "if (o == 'accepted' || (o == 'refused' && undo_of != null && last.id == undo_of))",
     "if (o == 'accepted' || o == 'refused')", "fixes"),
    ("rule-cooldown-longer", "fixes.uc", "const COOLDOWN_S = 600;", "const COOLDOWN_S = 900;", "fixes"),
    ("rule-assistant-not-automated", "fixes.uc", "\t\tconst g = attempt_gate(P, st, { what: 'apply', automated: true, undo_of: null,",
     "\t\tconst g = attempt_gate(P, st, { what: 'apply', automated: false, undo_of: null,", "fixes"),
    ("rule-list-stored-only", "fixes.uc", "\t\toutcome: attempt_outcome(a, L) }));", "\t\toutcome: a.outcome ?? 'pending' }));", "fixes"),
    ("rule-list-not-in-report", "omci_assist.uc", "\tdoc.attempts = F.attempt_list(", "\tdoc.attempts_gone = F.attempt_list(", "fixes"),
    ("fix-window", "fixes.uc", "(t > now || now - t < DAY_S)", "(now - t < DAY_S * 3)", "fixes"),
    ("fix-future-attempt", "fixes.uc", "(t > now || now - t < DAY_S)", "(t <= now && now - t < DAY_S)", "fixes"),
    ("fix-undo-restores-new", "fixes.uc", "const w = uci_write(P, map(rec.uci, (c) => [ c[0], c[1], c[2], c[3] ]));", "const w = uci_write(P, map(rec.uci, (c) => [ c[0], c[1], c[2], c[4] ]));", "fixes"),
    ("fix-changed-since", "fixes.uc", "if (length(changed) && !opts.force)", "if (false)", "fixes"),
    ("fix-credential-shown", "fixes.uc", "return CREDENTIAL[opt] ? '(hidden)' : v;", "return v;", "fixes"),
    ("fix-no-event", "fixes.uc", "bus_call(P, 'service', 'event', { type: 'config.change', data: { package: p } })",
     "bus_call(P, 'service', 'event', { type: 'none', data: { package: p } })", "fixes"),
    # ---- W1026: the asks are judged by THE option validator (config_onu key_check, the registry's gk_check), never a copy
    ("fix-validator-skipped", "fixes.uc", "\t\tconst bad = length(typed) ? ask_refusal(P, typed) : null;", "\t\tconst bad = null;", "fixes"),
    ("fix-validator-refusal-ignored", "fixes.uc", "\t\tif (r.refused[k])\n\t\t\treturn { option: x[0], error: r.refused[k] };",
     "\t\tif (false)\n\t\t\treturn { option: x[0], error: r.refused[k] };", "fixes"),
    ("fix-validator-ploam-format", "fixes.uc", "unshift(pairs, [ 'gpon', 'onu', 'ploam_password_fmt', 'text' ]);",
     "unshift(pairs, [ 'gpon', 'onu', 'ploam_password_fmt', 'hex' ]);", "fixes"),
    ("fix-validator-error-passes", "fixes.uc", "\tif (r.rc != 0 && r.rc != 1) {", "\tif (false) {", "fixes"),
    ("fix-already-applied", "fixes.uc", "\tif (rec)\n\t\treturn refuse(id, 'already-applied'", "\tif (false)\n\t\treturn refuse(id, 'already-applied'", "fixes"),
    ("fix-state-perm", "fixes.uc", "write_atomic(P.state, sprintf('%J\\n', st), 0600)", "write_atomic(P.state, sprintf('%J\\n', st), 0644)", "fixes"),
    # ---- TASKS #486 P5: an optional ask left empty is not changed (the LOID's password)
    ("p5-optional-ignored", "fixes.uc", "if ((v == null || v === '') && optional[k])", "if (false)", "fixes"),
    # ---- W1334 §5.6 (part R2a): the identity fix asks for the MODEL alone and writes nothing else of the identity (scenario
    # stalled_trace; group fixes)
    ("ident-asks-labels", "diagnose.uc", "ask: [ 'persona' ], effect: 'reregister'", "ask: [ 'vendor_id', 'persona' ], effect: 'reregister'",
     "scenarios"),
    # ---- R2a commit 2: an IDENTITY value is written ONE way, the journal's trial (group journal: the real journal in the agent
    # test's box — kept when the line holds, undone when it does not, the owner's undo its revert)
    ("trial-route-off", "fixes.uc", "\tif (ident)\n\t\treturn { trial:", "\tif (false)\n\t\treturn { trial:", "journal"),
    ("trial-flag-ignored", "fixes.uc", "\t\tif (K.rows[k].flags.olt)\n\t\t\tout[k] = true;", "\t\tif (false)\n\t\t\tout[k] = true;", "journal"),
    ("trial-keys-unreadable-ignored", "fixes.uc", "\tif (idn == null)\n\t\treturn refuse(id, 'keys-unreadable'",
     "\tif (false)\n\t\treturn refuse(id, 'keys-unreadable'", "journal"),
    ("trial-note-unread", "diagnose.uc", "return sprintf('Connection assistant: %s (%s)', id, code);",
     "return sprintf('Connection assistant %s (%s)', id, code);", "journal"),
    ("trial-undo-not-journal", "fixes.uc", "return (tr && tr.id == id) ? { trial: tr } :", "return false ? { trial: tr } :", "journal"),
    ("trial-text-dropped", "diagnose.uc", "re-registers with the OLT. ', slot) + TRIAL_TEXT,", "re-registers with the OLT.', slot),",
     "scenarios"),
    ("fix-writes-unasked", "fixes.uc", "\t\tfor (let k in fix.ask) {\n\t\t\tconst v = vals[k];",
     "\t\tfor (let k in uniq([ ...fix.ask, ...keys(vals) ])) {\n\t\t\tconst v = vals[k];", "journal"),
    ("device-count-dropped", "diagnose.uc", "devices: library_devices(inp) }", "devices: null }", "fixes"),
    # ---- the integration round (BENCH_r585 wording): blocked writes per kind, the ring's held count
    ("int-guard-count-lost", "diagnose.uc", "\t\tby[k].count++;", "\t\tby[k].count = 1;", "scenarios"),
    ("int-guard-kind-calibration", "diagnose.uc", "if (w[1] == 'goi_config') return 'calibration';", "if (w[1] == 'goi_config') return 'other';",
     "scenarios"),
    ("int-guard-no-age", "diagnose.uc", "const when = ago_text(ago);", "const when = null;", "scenarios"),
    ("int-held-not-read-before-o5", "diagnose.uc", "held: opts.no_trace ? null : read_ring_held(P) };", "held: null };", "scenarios"),
    ("int-held-is-records", "diagnose.uc", "held: ring_held(d) ?? length(recs),", "held: used,", "scenarios"),
    ("int-cli-held-dropped", "omci_assist.uc", "const held = (type(r.held) == 'int') ?", "const held = false ?", "cli"),
    # ---- a fix's own risk and its attempts (reg.power_stepping: launch_power, nothing reaches the OLT — counts_attempts false)
    ("ds-risk-not-named", "diagnose.uc", "\tif (RISK[fix.risk] && fix.risk != 'untested') r = fix.risk;", "\tif (false) r = fix.risk;", "scenarios"),
    ("ds-attempts-counted", "fixes.uc", "const rereg = fix.tier == 2 && fix.counts_attempts !== false;", "const rereg = fix.tier == 2;", "fixes"),
    ("ds-undo-counted", "fixes.uc", "if (rec.tier == 2 && rec.counts_attempts !== false && olt_sees(line_state(P))) {",
     "if (rec.tier == 2 && olt_sees(line_state(P))) {", "fixes"),
    # ---- TASKS #660 (W934): observed two-way traffic on a service outranks a configuration inference (service stage)
    ("observed-never-outranks", "diagnose.uc", "\tconst o = observed_two_way(inp, traffic);\n\tif (!o)\n\t\treturn svc;",
     "\tconst o = null;\n\tif (!o)\n\t\treturn svc;", "scenarios"),
    ("observed-findings-hidden", "diagnose.uc", "\t\t\tpush(f.evidence, ev);", "\t\t\tf.severity = 'info';", "scenarios"),
    # ---- TASKS #503: the traffic stage from the live counters (CODES.md §1 traffic)
    ("live-stale-read", "diagnose.uc", "const LIVE_FRESH_S = 10;", "const LIVE_FRESH_S = 100;", "scenarios"),
    ("live-dead-sampler-read", "diagnose.uc", "type(s.m) != 'object' || !alive(P, d.pid))", "type(s.m) != 'object')", "scenarios"),
    ("live-no-span-rule", "diagnose.uc", "const LIVE_MIN_SPAN_MS = 5000;", "const LIVE_MIN_SPAN_MS = 0;", "scenarios"),
    ("live-window-unbounded", "diagnose.uc", "const LIVE_WINDOW_MS = 20000;", "const LIVE_WINDOW_MS = 2000000;", "scenarios"),
    ("live-one-direction-counts", "diagnose.uc", "\t\tif (down[i] == null || up[i] == null)\n\t\t\tcontinue;", "\t\tif (false)\n\t\t\tcontinue;", "scenarios"),
    ("live-idle-in-use", "diagnose.uc", "index(L.gem_in_use, idx) < 0 && port_read", "index(L.gem_in_use, idx) >= 0 && port_read", "scenarios"),
    ("live-idle-without-port", "diagnose.uc", "index(L.gem_in_use, idx) < 0 && port_read", "index(L.gem_in_use, idx) < 0", "scenarios"),
    ("live-omci-followed", "diagnose.uc", "g.idx < 0 || g.is_omci == 1)", "g.idx < 0)", "scenarios"),
    ("live-ambiguous-followed", "diagnose.uc", "\t\t\tbad[k] = true;", "\t\t\t;", "scenarios"),
    ("live-port-swapped", "diagnose.uc", "const dk = L.m['uni.tx_kbps'], uk = L.m['uni.rx_kbps']", "const dk = L.m['uni.rx_kbps'], uk = L.m['uni.tx_kbps']", "scenarios"),
    ("live-gem-swapped", "diagnose.uc", "const dn = L.m[sprintf('gem.%d.rx_kbps', idx)], up = L.m[sprintf('gem.%d.tx_kbps', idx)];",
     "const dn = L.m[sprintf('gem.%d.tx_kbps', idx)], up = L.m[sprintf('gem.%d.rx_kbps', idx)];", "scenarios"),
    ("live-pps-only", "diagnose.uc", "(p ?? 0) + (kbps[i] ?? 0)", "(p ?? 0)", "scenarios"),
    ("live-port-not-page", "diagnose.uc", "? 'Traffic passes between the router and the module in both directions. This page\\'s own traffic counts too.'",
     "? 'Traffic passes in both directions.'", "scenarios"),
    # ---- r599: every refused answer explained, and a harmless one does not warn (CODES.md §7)
    ("refusal-identity-off", "diagnose.uc", "if (IDENTITY_CLASSES['' + c] && e.result != RES.unknown_me)\n\t\t\twhy = 'identity';",
     "if (false)\n\t\t\twhy = 'identity';", "scenarios"),
    ("refusal-no-port-any-port", "diagnose.uc", "ctx.ports_known && !ctx.ports['' + inst])", "ctx.ports_known)", "scenarios"),
    ("refusal-no-port-off", "diagnose.uc", "else if (c == 84 && e.action == ACT.create", "else if (c == 85 && e.action == ACT.create", "scenarios"),
    ("refusal-trace-ports-ignored", "diagnose.uc", "if (r.dir == 'up' && r.type == ACT.create && r.cls == 47 && r.result == 0) port(r.inst);",
     "if (false) port(r.inst);", "scenarios"),
    ("refusal-vendor-off", "diagnose.uc", "else if (e.result == RES.unknown_instance && vendor_class(c))", "else if (e.result == RES.unknown_instance && false)", "scenarios"),
    ("refusal-uni-own-port", "diagnose.uc", "type(inst) == 'int' && !ctx.unis[c + '/' + inst] &&", "type(inst) == 'int' &&", "scenarios"),
    ("refusal-uni-slot", "diagnose.uc", "!((inst & 0xff) == 1 && (inst >> 8) >= 1 && (inst >> 8) <= 0xfe))", "true)", "scenarios"),
    ("refusal-served-ignored", "diagnose.uc", "if (ctx.served && (e.direction == null", "if ((e.direction == null", "scenarios"),
    ("refusal-stage-ignores-meaning", "diagnose.uc", "const harmless = (e) => explain_refusal(e, rctx).harmless || (IDENTITY_CLASSES['' + e.class] && e.result != RES.unknown_me);\n\tconst absorbed", "const harmless = (e) => false || (IDENTITY_CLASSES['' + e.class] && e.result != RES.unknown_me);\n\tconst absorbed", "scenarios"),
    ("refusal-order", "diagnose.uc", "|| (a.n - b.n));", "|| (b.n - a.n));", "scenarios"),
    # ---- TASKS #632 N2.7: the counters are omcid's omci_stats.json (the one source since W1224)
    ("n27-stats-not-read", "diagnose.uc", "\treturn o ? o.s : null;\n", "\treturn null;\n", "scenarios"),
    ("n27-stats-missing-silent", "diagnose.uc", "\t\telse\n\t\t\tpush(inp.missing, 'omci_stats');",
     "\t\telse\n\t\t\t;", "scenarios"),
    # ---- TASKS #592 (W768): the verdict is the SET-UP's (omci_ngd's tally), and a performance-monitoring refusal is harmless
    ("w768-verdict-from-ring", "diagnose.uc", "const errs = setup_errors(inp) ?? answers;", "const errs = answers;", "scenarios"),
    ("w768-tally-not-read", "diagnose.uc", "if (type(tl) != 'object' || type(tl.items) != 'array')\n\t\treturn null;",
     "if (true)\n\t\treturn null;", "scenarios"),
    ("w768-pm-not-harmless", "diagnose.uc", "\t\telse if (pm_class(c))\n\t\t\twhy = 'pm';", "\t\telse if (false)\n\t\t\twhy = 'pm';", "scenarios"),
    ("w768-pm-rule-old", "diagnose.uc", "const PM_NAME = /\\bPM\\b|performance[ -]monitoring|monitoring (history )?data/;",
     "const PM_NAME = /performance[ -]monitoring|\\bPM\\b/;", "scenarios"),
    ("w768-pm-rule-any-monitor", "diagnose.uc", "const PM_NAME = /\\bPM\\b|performance[ -]monitoring|monitoring (history )?data/;",
     "const PM_NAME = /\\bPM\\b|performance[ -]monitoring|monitor|Threshold/;", "scenarios"),
    ("w768-pm-not-listed-on-ok", "diagnose.uc", "(omci_code == 'omci.errors' || omci_code == 'omci.ok') ? errs : []",
     "(omci_code == 'omci.errors') ? errs : []", "scenarios"),
    ("w768-count-not-n", "diagnose.uc", "return (type(e.n) == 'int' && e.n > 0) ? e.n : 1;", "return 1;", "scenarios"),
    ("w768-partial-not-completed", "diagnose.uc", "if (!(tl.partial === true ||", "if (true || !(tl.partial === true ||", "scenarios"),
    ("w768-partial-old-writes", "diagnose.uc", "\t\tif (WRITE_ACT['' + r.type] && i < start) continue;\n", "", "scenarios"),
    ("w768-refusals-from-setup", "diagnose.uc", "explain_refusals([ ...reverse(filter(answers, (e) => e.source == 'recording')), ...filter(answers,",
     "explain_refusals([ ...reverse(filter(errs, (e) => e.source == 'recording')), ...filter(errs,", "scenarios"),
    ("refusal-cli-dropped", "omci_assist.uc", "const rf = (type(doc.refusals) == 'array') ? doc.refusals : [];", "const rf = [];", "cli"),
    # ---- E4 (W676): one knowledge base
    ("e4-kb-fd12-huawei-range", "kb.json", "{ \"from\": 350, \"to\": 377, \"vendor\": \"HWTC\"", "{ \"from\": 351, \"to\": 377, \"vendor\": \"HWTC\"",
     "scenarios"),
    ("e4-kb-vendor-name", "kb.uc", "\treturn v ? v.name : null;", "\treturn null;", "scenarios"),
    ("e4-kb-owner-range", "kb.uc", "if (type(o) != 'object' || c < o.from || c > o.to)", "if (type(o) != 'object' || c != o.from)", "scenarios"),
    ("e4-kb-owner-by-class-alone", "kb.uc", "if (keyed && !(type(o.vendor) == 'string' && same_maker(o.vendor, olt_vendor)))", "if (false)", "scenarios"),
    ("e4-owner-sentence-vendor-specific", "diagnose.uc", "return (o == null || o == 'vendor-specific') ? null : o;", "return o;", "scenarios"),
    # ---- W681 (#526 content): the VEIP pointer refusal
    ("w681-veip-pointer-ours", "diagnose.uc", "slot > 0xfe || veips['' + ptr]) continue;", "slot > 0xfe || !veips['' + ptr]) continue;",
     "scenarios"),
    # W784: the management VLAN stays on the module — information
    ("w784-mgmt-vlan-severity", "diagnose.uc", "finding('mgmt.vlan_local', 'info'", "finding('mgmt.vlan_local', 'warn'", "scenarios"),
    # ---- E5 FD13 (W685): the identity the OLT read vs the settings
    ("fd13-since-ignored", "diagnose.uc", "type(r.t) == 'int' &&\n\t\t\t    r.t >= since &&", "type(r.t) == 'int' &&\n\t\t\t    true &&", "scenarios"),
    # W1189: compared with what omcid PRESENTS (persona.cells[]) — a module-sourced row (value null) is not compared, a device's
    # value is (scenarios fd13_no_custom, fd13_device, fd13_no_omcid)
    ("fd13-module-compared", "diagnose.uc", "if (type(val) != 'string' || trim(val) == '' || type(f.hex) != 'string') continue;",
     "if (f == null) continue;", "scenarios"),
    # part R2a: the cells by coordinate — a cell compared with another coordinate's read (scenario fd13); the old carrier read
    # again (presented[]: no synthetic persona holds it — fd13)
    ("fd13-wrong-coordinate", "diagnose.uc", "[ 'sw_version_0', '7.0.1' ], [ 'sw_version_1', '7.1.1' ]",
     "[ 'sw_version_0', '7.1.1' ], [ 'sw_version_1', '7.0.1' ]", "scenarios"),
    ("fd13-old-presented-read", "diagnose.uc", "\t\tconst f = in_force(inp, w.id);",
     "\t\tconst f = filter(dig(persona_doc(inp), 'presented') ?? [], (r) => type(r) == 'object' && r.id == w.id)[0];", "scenarios"),
    ("fd13-from-dropped", "diagnose.uc", "seq: b.seq, from: b.from }", "seq: b.seq, from: null }", "scenarios"),
    ("fd13-oldest-read", "diagnose.uc", "(rd == null || r.seq > rd.seq)", "(rd == null)", "scenarios"),
    ("fd13-padding-counts", "diagnose.uc", "if (ident_trim(sent) == ident_trim(hex_bytes(f.hex))) continue;", "if (sent == hex_bytes(f.hex)) continue;", "scenarios"),
    ("fd13-upload-ignored", "diagnose.uc", "if (dir == 'up' && (ty == ACT.get || ty == ACT.mib_upload_next) && (res == null || res == 0)) {", "if (dir == 'up' && ty == ACT.get && (res == null || res == 0)) {", "scenarios"),
    # ---- TASKS #642 (W873): classes below 65280 that collide are keyed to the OLT's maker (kb.json olt_keyed_classes)
    ("w873-kb-250-unkeyed", "kb.json", '    { "from": 250, "to": 250, "src": "DATA: three MEs', '    { "from": 1250, "to": 1250, "src": "DATA: three MEs',
     "scenarios"),
    ("w873-kb-253-unkeyed", "kb.json", '    { "from": 253, "to": 254, "src": "DATA: two MEs each', '    { "from": 1253, "to": 1254, "src": "DATA: two MEs each',
     "scenarios"),
    ("w873-kb-ericsson-row", "kb.json", '{ "from": 250, "to": 250, "vendor": "ENTR",', '{ "from": 1250, "to": 1250, "vendor": "ENTR",', "scenarios"),
    ("w873-kb-owner-unkeyed", "kb.uc", "if (keyed && !(type(o.vendor) == 'string'", "if (false && !(type(o.vendor) == 'string'", "scenarios"),
    ("w873-kb-list-ignored", "kb.uc", "\tfor (let r in KEYED_ALSO)\n", "\tfor (let r in [])\n", "scenarios"),
    ("w873-maker-article", "diagnose.uc", "match(m, /^[AEIOU]/) ? 'an' : 'a'", "'a'", "scenarios"),
    # ---- W714 P1 (r626): the recording read through omci_trace --assist; trace_norm the reference
    ("e1-assist-key-kept", "diagnose.uc", "\tdelete d.assist;\n", "\n", "trace"),
    # (e1-no-fallback retired, #658 W910 D1: the --json fallback for an omci_trace without --assist is gone; trace_equiv's
    # collect now holds that a refusing omci_trace is NOT read again)
    ("e1-json-again", "diagnose.uc", "'timeout %d %s --assist --last %d 2>/dev/null', secs", "'timeout %d %s --json --last %d 2>/dev/null', secs",
     "scenarios"),
    ("e1-assist-doc-unchecked", "diagnose.uc", "\tif (type(d) != 'object' || d.assist !== 1 || type(d.records) != 'array')\n\t\treturn null;",
     "\tif (type(d) != 'object')\n\t\treturn null;", "scenarios"),
    # ---- W695: WHAT the provider asked for (the G.988 name)
    ("w695-g988-name-dropped", "diagnose.uc", "\n\t\tconst g988 = kb().g988_name(cls);", "\n\t\tconst g988 = null;", "scenarios"),
    ("w695-kb-g988-names-off", "kb.uc", "const NAMES = (D && type(D.g988_names) == 'object') ? D.g988_names : {};", "const NAMES = {};",
     "scenarios"),
    ("w695-kb-292-name", "kb.json", "\"292\": \"Dot1X performance monitoring history data\"", "\"292\": \"Dot1X\"", "scenarios"),
    # ---- the PLOAM password's notations (config_onu co_pure.h, gpon.onu.ploam_password_fmt): the ask's text validator and the
    #      unit's notation kept
    ("ploam-notation-ignored", "fixes.uc", "\tif (f != 'hex')\n\t\treturn v;", "\tif (true)\n\t\treturn v;", "fixes"),
    # ---- TASKS #583: omcid does not answer — the finding, and rpcd's back-off keeping it up
    # ---- TASKS #687 (W1064): the owner is told when omcid answers the OLT as an OEM device (scenario persona)
    ("persona-finding-dropped", "diagnose.uc",
     "\tif (!p || type(p.name) != 'string' || p.name == '' || template_from(inp) != 'model')\n\t\treturn;",
     "\tif (true)\n\t\treturn;", "scenarios"),
    # ---- W1079: an ANSWER persona (its own MIB) says nothing (scenario answer_persona); W1189 (R4): nor a template device whose
    # template a named one replaced (persona_named_template); a resource refusal warns, naming the item (refused, refused_stale)
    ("persona-answer-said", "diagnose.uc", "p.name == '' || template_from(inp) != 'model')", "p.name == '')", "scenarios"),
    ("refused-finding-dropped", "diagnose.uc", "\tif (!n)\n\t\treturn;\n\tpush(out, finding('omcid.refused'",
     "\tif (true)\n\t\treturn;\n\tpush(out, finding('omcid.refused'", "scenarios"),
    ("refused-stale-read", "diagnose.uc", "\t\tif (lr != null && type(r.last_s) == 'int' && r.last_s < lr) continue;",
     "\t\tif (false) continue;", "scenarios"),
    ("accepted-probes-as-settings", "diagnose.uc",
     "\tfor (let r in req) if (r.action == 'get' || r.action == 'get_next' || r.action == 'get_current_data' || r.action == 'get_current' ||\n\t\t\t       r.action == 'test') asked += r.count;",
     "", "scenarios"),
    ("refused-cause-dropped", "diagnose.uc", "REFUSED_CAUSE[i.cause] ?? 'it could not be carried out'",
     "'it could not be carried out'", "scenarios"),
    ("persona-count-dropped", "diagnose.uc",
     "(acc ? sprintf(' The module answered %d request%s as that device does and keeps %s as sent.', acc, acc == 1 ? '' : 's',\n\t\t\t       acc == 1 ? 'it' : 'them') : '')",
     "''", "scenarios"),
    # ---- TASKS #716 (decision Q24): the answer-rule findings are QUIET — never a card / numbered finding (CODES.md §0 `quiet`)
    ("persona-not-quiet", "diagnose.uc",
     "acc == 1 ? 'it' : 'them') : ''),\n\t\t[],\n\t\t{ tier: 0, kind: 'none', label_code: 'fix.none', label: null });\n\tf.quiet = true;",
     "acc == 1 ? 'it' : 'them') : ''),\n\t\t[],\n\t\t{ tier: 0, kind: 'none', label_code: 'fix.none', label: null });", "scenarios"),
    ("accepted-not-quiet", "diagnose.uc",
     "+ '.' : ''),\n\t\t[],\n\t\t{ tier: 0, kind: 'none', label_code: 'fix.none', label: null });\n\tf.quiet = true;",
     "+ '.' : ''),\n\t\t[],\n\t\t{ tier: 0, kind: 'none', label_code: 'fix.none', label: null });", "scenarios"),
    # TASKS #716: quiet only when every refusal it gathers is harmless (else it is the card the amber stage points at)
    ("other-refused-never-quiet", "diagnose.uc", "\t\tf.quiet = all_harmless;\n", "\t\tf.quiet = false;\n", "scenarios"),
    ("other-refused-always-quiet", "diagnose.uc", "\t\tf.quiet = all_harmless;\n", "\t\tf.quiet = true;\n", "scenarios"),
    ("other-refused-harmless-claimed", "diagnose.uc", "\t\tif (!harmless(e)) all_harmless = false;\n", "", "scenarios"),
    ("cli-quiet-numbered", "omci_assist.uc", "const cards = filter(doc.findings, (f) => !f.quiet), quiet",
     "const cards = doc.findings, quiet", "cli"),
    # ---- TASKS #689 (W1066): the owner is told what omcid's default policy answered done without doing (scenario accepted)
    ("accepted-finding-dropped", "diagnose.uc",
     "\tif (!p || answer_rule(inp) != 'default' || type(p.accepted_unapplied) != 'int' || p.accepted_unapplied < 1)\n\t\treturn;",
     "\tif (true)\n\t\treturn;", "scenarios"),
    ("accepted-under-persona", "diagnose.uc", "answer_rule(inp) != 'default' || type(p.accepted_unapplied)", "type(p.accepted_unapplied)",
     "scenarios"),
    ("accepted-items-dropped", "diagnose.uc", "(length(cls) ? ' Items: ' + join(', ', map(cls, (c) => '' + c)) + '.' : '')", "''",
     "scenarios"),
    # ---- W1071 (TASKS #689): a request the default policy answered done but only STORED feeds the self-repair findings — read
    # from omcid's record (scenarios w1071_*, veip_pointer_stored*, uni_type_stored*, ip_hosts_stored); W1101 (TASKS #699, Q24):
    # only where the Service Map shows what it costs (stored_cost), and never the omci stage
    ("w1071-record-ignored", "diagnose.uc", "\tinp.stored = stored_requests(inp);", "\tinp.stored = [];", "scenarios"),
    ("w1071-stale-entries-read", "diagnose.uc", "\t\tif (lr != null && type(a.last_s) == 'int' && a.last_s < lr) continue;",
     "\t\tif (false) continue;", "scenarios"),
    ("w1071-persona-record-read", "diagnose.uc", "\tif (type(p) != 'object' || answer_rule(inp) != 'default' || type(p.accepted) != 'array')",
     "\tif (type(p) != 'object' || type(p.accepted) != 'array')", "scenarios"),
    ("w1101-stage-counts-stored", "diagnose.uc", "\tconst all = errs;", "\tconst all = [ ...errs, ...stored ];", "scenarios"),
    ("w1101-cost-ignored", "diagnose.uc",
     "\t\tif (x.role == 'broadcast' || x.delivered != 'no' || x.absent_uni !== true || dup[x.id]) continue;",
     "\t\tif (x.role == 'broadcast') continue;", "scenarios"),
    # ---- W1180 (TASKS #754): a service placed nowhere is a loss only with a VLAN no delivered service carries, or frames on its
    # own GEM ports; otherwise svc.absent_uni_duplicate (scenarios w1180_anime4000_isp*)
    ("w1180-dup-is-a-cost", "diagnose.uc", " || x.absent_uni !== true || dup[x.id]) continue;",
     " || x.absent_uni !== true) continue;", "scenarios"),
    ("w1180-dup-frames-ignored", "diagnose.uc",
     "\t\tif (type(t) != 'object' || t.state != 'not_seen' || t.reason != null)\n\t\t\tcontinue;",
     "\t\tif (false)\n\t\t\tcontinue;", "scenarios"),
    ("w1180-dup-seen-counts", "diagnose.uc", "t.state != 'not_seen' || t.reason != null)",
     "t.state == 'unknown' || t.reason != null)", "scenarios"),
    ("w1180-dup-vlans-ignored", "diagnose.uc", "\t\t\tif (!length(d) || (up && !length(u))) { ok = false; break; }",
     "\t\t\tif (false) { ok = false; break; }", "scenarios"),
    ("w1180-dup-upstream-ignored", "diagnose.uc", "\t\t\tif (!length(d) || (up && !length(u))) { ok = false; break; }",
     "\t\t\tif (!length(d)) { ok = false; break; }", "scenarios"),
    ("w1180-dup-carrier-undelivered", "diagnose.uc", "\t\tif (x.role == 'unicast' && x.delivered == 'yes' && x.absent_uni !== true) {",
     "\t\tif (x.role == 'unicast' && x.absent_uni !== true) {", "scenarios"),
    ("w1180-dup-any-filter", "diagnose.uc",
     "\t\tif (type(p) != 'object' || p.any !== false || type(p.vids) != 'array' || !length(p.vids) ||",
     "\t\tif (type(p) != 'object' || type(p.vids) != 'array' ||", "scenarios"),
    ("w1180-routed-dup-left", "diagnose.uc", "x.absent_uni === true && !dup[x.id]));", "x.absent_uni === true));", "scenarios"),
    ("w1180-dup-info-silent", "diagnose.uc", "\t\tif (n)\n\t\t\tpush(out, finding('svc.absent_uni_duplicate'",
     "\t\tif (false)\n\t\t\tpush(out, finding('svc.absent_uni_duplicate'", "scenarios"),
    # ---- W1334 part K2: a second bridge's same_vlan services are information while no frame travels on them (scenarios k2_*)
    ("k2-same-in-stage", "diagnose.uc", "x.absent_uni !== true && !same[x.id] &&", "x.absent_uni !== true &&", "scenarios"),
    ("k2-same-info-silent", "diagnose.uc", "\t\tif (n)\n\t\t\tpush(out, finding('svc.same_vlan'",
     "\t\tif (false)\n\t\t\tpush(out, finding('svc.same_vlan'", "scenarios"),
    ("w1101-cost-any-point", "diagnose.uc", "\t\t\t    !want(pt['class'], pt.inst)) continue;", "\t\t\t    false) continue;", "scenarios"),
    ("w1101-cost-old-map-none", "diagnose.uc", "\t\tif (type(x.plan) == 'object') {\n\t\t\tconst pt = x.plan.point;",
     "\t\tif (true) {\n\t\t\tconst pt = dig(x, 'plan', 'point');", "scenarios"),
    # W1189 (R4): the fix's option parameterises the MIB in force only by omcid.json persona `shape`; W1232 (W1228 §4 C2): where it
    # does not, the finding stays with no setting change and names what decides — since W1334 §5.6 R4 only the port type under a
    # template named in the settings (uni_type_template); every shape reads the owner's slot and IP hosts and, but the named
    # template, his port type (veip_pointer_stored_ignored / _named / _module_mib, veip_pointer_model, uni_type_model,
    # ip_hosts_model); the values in force are the shape's (uni_type_shape_pptp, ip_hosts_shape)
    ("shape-value-ignored", "diagnose.uc", "\tconst f = in_force(inp, 'shape.' + opt);\n\tif (!f)\n\t\treturn null;",
     "\tconst f = null;\n\tif (!f)\n\t\treturn null;", "scenarios"),
    ("shape-template-decides-nothing", "diagnose.uc", "== 'unit') ? 'template' : null;", "== 'unit') ? null : null;", "scenarios"),
    # part R2a: the shape rows hold the slot and the IP hosts as decimal TEXT (the renderer's form: ip_hosts_rows_model) — read
    # as they are, no number reaches the findings; the old carriers read again (no synthetic persona holds them)
    ("shape-number-text-kept", "diagnose.uc",
     "\treturn { v: (type(f.value) == 'string' && match(f.value, /^[0-9]{1,3}$/)) ? int(f.value) : null };", "\treturn { v: f.value };",
     "scenarios"),
    ("shape-old-value-read", "diagnose.uc", "\tconst f = in_force(inp, 'shape.' + opt);\n\tif (!f)",
     "\tconst sh = dig(persona_doc(inp), 'shape');\n\tconst f = (type(sh) == 'object' && index(keys(sh), opt) >= 0) ? { value: sh[opt] } : null;\n\tif (!f)",
     "scenarios"),
    ("shape-old-from-read", "diagnose.uc", "\tconst v = dig(in_force(inp, 'shape.template'), 'from');",
     "\tconst v = dig(persona_doc(inp), 'shape', 'from');", "scenarios"),
    ("answer-rule-old-read", "diagnose.uc", "\tconst v = dig(in_force(inp, 'unsupported'), 'value');",
     "\tconst v = dig(persona_doc(inp), 'accept');", "scenarios"),
    ("in-force-any-row", "diagnose.uc", "\t\tif (type(r) == 'object' && r.id == id)\n\t\t\treturn (type(r.in_force)",
     "\t\tif (type(r) == 'object')\n\t\t\treturn (type(r.in_force)", "scenarios"),
    ("shape-uni-not-read-offers", "diagnose.uc", "ev, ut_by ? null : { tier: 2, kind: 'uci',", "ev, { tier: 2, kind: 'uci',", "scenarios"),
    ("shape-uni-not-read-kind", "diagnose.uc", "(rpc == 329) ? 'veip' : 'pptp';", "'veip';", "scenarios"),
    # (the rule R4 replaced, back: the model's own layout over the owner's port type / slot — no setting change offered)
    ("shape-r4-model-decides-uni", "diagnose.uc", "ev, ut_by ? null : { tier: 2, kind: 'uci',",
     "ev, (ut_by || ut_from == 'model') ? null : { tier: 2, kind: 'uci',", "scenarios"),
    ("shape-r4-model-decides-slot", "diagnose.uc", "\t\t\t{ tier: 2, kind: 'uci', label_code: 'fix.set_slot',",
     "\t\t\t(template_from(inp) == 'model') ? null : { tier: 2, kind: 'uci', label_code: 'fix.set_slot',", "scenarios"),
    ("shape-slot-current-raw", "diagnose.uc", "const slot_cur = slot_now ? ((type(slot_now.v) == 'int') ? slot_now.v : null) :",
     "const slot_cur = false ? null :", "scenarios"),
    ("w1101-instance-stored-always", "diagnose.uc", "\t\tif (!length(lost)) { x.stored = 0; x.vps = 0; }", "\t\t;", "scenarios"),
    ("w1101-instance-slot-any", "diagnose.uc", "(c == 11 || c == 329) && (i & 0xff) == 1 && (i >> 8) == slot)",
     "(c == 11 || c == 329))", "scenarios"),
    ("w1101-uni-stored-always", "diagnose.uc", "\tif (!length(lost)) stored = 0;", "\t;", "scenarios"),
    ("w1101-uni-kind-any", "diagnose.uc", "stored_cost(inp, (c) => c == (want == 'veip' ? 329 : 11))",
     "stored_cost(inp, (c) => true)", "scenarios"),
    ("w1101-lost-evidence-dropped", "diagnose.uc", "\tif (length(lost))\n\t\tpush(ev, ev_lost(lost));\n\tpush(out, finding('me.uni_type_'",
     "\tpush(out, finding('me.uni_type_'", "scenarios"),
    # ---- TASKS #696 (W1089): me.uni_type stays silent when omcid routed the services of that kind of port (uni_type_routed*)
    ("w1089-routed-ignored", "diagnose.uc", "\tif (routed_kind(inp, want)) return;", "\t;", "scenarios"),
    ("w1089-routed-absent-ignored", "diagnose.uc",
     "\treturn !length(filter(map_services(inp, false), (x) => x.role == 'unicast' && x.absent_uni === true && !dup[x.id]));",
     "\treturn true;", "scenarios"),
    ("w1071-uni-stored-done", "diagnose.uc", "\t\tif (res === 0 && stored_at(st, r.cls, r.inst, ACT.create)) stored++;",
     "\t\tif (false) stored++;", "scenarios"),
    ("w1071-uni-unrecorded-failed", "diagnose.uc", "\t\telse if (res == 0) ok++;\n\t\telse failed++;",
     "\t\telse failed++;", "scenarios"),
    ("w1071-instance-stored-ignored", "diagnose.uc",
     "\tfor (let e in [ ...errs, ...stored ]) {\n\t\tif (e.result != RES.unknown_instance || (e.class != 11",
     "\tfor (let e in errs) {\n\t\tif (e.result != RES.unknown_instance || (e.class != 11", "scenarios"),
    ("w1071-veip-pointer-stored-ignored", "diagnose.uc", "\t\telse if (res === 0 && stored_at(st, 171, r.inst, ACT.create))",
     "\t\telse if (false)", "scenarios"),
    ("w1101-ip-hosts-reads-stored", "diagnose.uc",
     "\t\tfor (let e in errs) {\n\t\t\tif (e.result != RES.unknown_instance || e.class != 134",
     "\t\tfor (let e in [ ...errs, ...(inp.stored ?? []) ]) {\n\t\t\tif (e.result != RES.unknown_instance || e.class != 134", "scenarios"),
    ("w1071-stored-as-probe", "diagnose.uc", "\tfor (let e in errs) {\n\t\tif (e.result != RES.unknown_me || e.class == 2 || e.class == 7) continue;",
     "\tfor (let e in [ ...errs, ...(inp.stored ?? []) ]) {\n\t\tif (e.result != RES.unknown_me || e.class == 2 || e.class == 7) continue;",
     "scenarios"),
    ("w1071-unlisted-dropped", "diagnose.uc", "unlisted: (n > listed) ? n - listed : 0,", "unlisted: 0,", "scenarios"),
    ("omcid-finding-dropped", "diagnose.uc", "\tif (inp.omcid_answering !== false)\n\t\treturn;",
     "\tif (true)\n\t\treturn;", "scenarios"),
    # TASKS #664 (W936): the ONU3-G poll is the OEM's own refusal — harmless, information, no imitation offered; W1101: keyed on
    # the stock ONT in force (its refusal rows, its class set), never the OLT's maker (scenarios onu3g_*, zte_247_*)
    ('664-onu3g-not-oem', "diagnose.uc", "\tif (oem_refuses(e, ctx)) {", "\tif (false) {", 'scenarios'),
    ('w1101-oem-classes-ignored', "diagnose.uc", "\t\treturn 'classes';", "\t\treturn null;", 'scenarios'),
    ('w1101-oem-classes-any-mode', "diagnose.uc", "\tif (o.unsupported == 'default' && o.classes && probe", "\tif (o.classes && probe", 'scenarios'),
    ('w1101-oem-classes-none-needed', "diagnose.uc", "\tif (o.unsupported == 'default' && o.classes && probe", "\tif (o.unsupported == 'default' && probe",
     'scenarios'),
    ('w1101-oem-rows-ignored', "diagnose.uc", "\t\t\treturn 'row';", "\t\t\t;", 'scenarios'),
    ('w1101-oem-row-any-action', "diagnose.uc",
     "r['class'] == e.class && length(filter(r.actions, (w) => STORED_ACT[w] != null && STORED_ACT[w] == e.action)) &&",
     "r['class'] == e.class &&", 'scenarios'),
    # W1189: the stock ONT's facts are version 2's facts[] — only an APPLIED one (onu3g_not_applied); a fixed answer is its
    # refusal too, for its instance only (zte_247_fixed, zte_247_fixed_other_inst)
    ('oem-unapplied-fact-read', "diagnose.uc", "\t\tif (type(f) != 'object' || f.applied !== true) continue;",
     "\t\tif (type(f) != 'object') continue;", 'scenarios'),
    ('oem-fixed-answers-ignored', "diagnose.uc", "\t\t\t\telse if (f.kind == 'fixed_answers' &&", "\t\t\t\telse if (false &&", 'scenarios'),
    ('oem-fixed-instance-ignored', "diagnose.uc", "(r.instance == null || r.instance === e.instance)", "true", 'scenarios'),
    # ---- THE ROUTER PLAN (W1189, W1272; one finding since TASKS #777 R1, W1279): every row SHOWN and said; an unknown kind
    # counted, never guessed; the line's TV rows from the Service Map only; ONE merge by kind on one precedence over `evidence` —
    # scenarios router_advice* / router_plan_* / router_tv_* + the corpus sweep
    ('advice-dropped', "diagnose.uc", "\tfind_router_advice(inp, findings, omci.state == 'ok' || omci.state == 'warn');", "\t;",
     'scenarios'),
    ('advice-unknown-uncounted', "diagnose.uc", "if (!t) { unknown++; continue; }", "if (!t) { continue; }", 'scenarios'),
    ('advice-optional-unsaid', "diagnose.uc", "(it.required ? '' : ' It may not be needed.')", "''", 'scenarios'),
    ('advice-provisional-unsaid', "diagnose.uc", "((it.evidence == 'provisional') ? ' This is not yet confirmed.' : '')", "''",
     'scenarios'),
    ('plan-line-rows-dropped', "diagnose.uc", "\tif (line_in)\n\t\tfor (let r in line_advice(inp)) push(rows, r);\n", "", 'scenarios'),
    ('plan-line-rows-before-config', "diagnose.uc", "find_router_advice(inp, findings, omci.state == 'ok' || omci.state == 'warn');",
     "find_router_advice(inp, findings, true);", 'scenarios'),
    ('plan-weaker-kept', "diagnose.uc", "\t\tif (advice_rank(r.evidence) == top[r.kind]) {", "\t\tif (true) {", 'scenarios'),
    ('plan-device-over-olt', "diagnose.uc", "{ olt: 4, model: 3, maker: 2, provisional: 1 }",
     "{ olt: 2, model: 3, maker: 2, provisional: 1 }", 'scenarios'),
    ('plan-provisional-over-model', "diagnose.uc", "{ olt: 4, model: 3, maker: 2, provisional: 1 }",
     "{ olt: 4, model: 1, maker: 2, provisional: 3 }", 'scenarios'),
    ('plan-replaced-unrecorded', "diagnose.uc", "\t\t\tw.replaces = [ ...(w.replaces ?? []), x ];", "", 'scenarios'),
    ('tv-advice-undelivered', "diagnose.uc", "(s.mc || s.role == 'multicast') && s.delivered == 'yes' && s.absent_uni !== true",
     "(s.mc || s.role == 'multicast') && s.absent_uni !== true", 'scenarios'),
    ('tv-advice-absent-uni', "diagnose.uc", "(s.mc || s.role == 'multicast') && s.delivered == 'yes' && s.absent_uni !== true",
     "(s.mc || s.role == 'multicast') && (s.delivered == 'yes' || s.absent_uni === true)", 'scenarios'),
    ('tv-advice-internet-unflagged', "diagnose.uc", "internet: key != '*' && !!inet[key]", "internet: false", 'scenarios'),
    ('tv-advice-version-dropped', "diagnose.uc", "\tfor (let x in versions) push(rows, x);\n", "", 'scenarios'),
    ('tv-advice-mld-as-igmp', "diagnose.uc", "const fam = (v == 16 || v == 17) ? 'mld' : 'igmp';", "const fam = 'igmp';", 'scenarios'),
    ('tv-advice-untagged-as-any', "diagnose.uc", "(r == 'untagged') ? false : null", "null", 'scenarios'),
    ('w1101-unknown-class-why-own', "diagnose.uc", "(p_rule == 'refuse') ? 'own' : 'other'", "'other'", 'scenarios'),
    # W1135 (TASKS #726 A2): the device the answers copy is NAMED (the persona's label, else the stack's maker) — scenarios
    # onu3g_alcl / onu3g_stack
    ('w1135-who-label-ignored', "diagnose.uc", "\tif (type(p.label) == 'string' && p.label != '')\n\t\treturn a(p.label);", "", 'scenarios'),
    ('w1135-who-stack-ignored', "diagnose.uc", "? a(m + ' device') :", "? 'the device it presents to the OLT' :", 'scenarios'),
    ('w1135-who-not-in-title', "diagnose.uc", "sprintf('The OLT requests an item that %s does not have either.', rctx.oem.who)",
     "'The OLT requests an item the operator\\'s own device does not have either.'", 'scenarios'),
    # ---- W771 (#597 FD3 id.host_serial, Z12-05)
    # TASKS #619: omcid's own document (omcid.json) counts only for ITS pid; and it is read at all
    ('w771-trace-262-attrs', "diagnose.uc", '\t\tconst tcont_set = ty == ACT.set && cls == 262;', '\t\tconst tcont_set = ty == ACT.set && cls == 263;', 'scenarios,trace'),
    ('w771-serial-luci', "diagnose.uc", '\tif (eeprom == null || setting == null || eeprom == setting || sn_usable(eeprom))',
     '\tif (eeprom == null || setting == null || sn_usable(eeprom))', 'scenarios'),
    # W922 (TASKS #657 D2 step 3): a usable host serial becomes the setting (config_onu host_identity) — only a refused one is raised
    ('w922-serial-usable-raised', "diagnose.uc", ' || eeprom == setting || sn_usable(eeprom))', ' || eeprom == setting)', 'scenarios'),
    ('w922-serial-usable-any-text', "diagnose.uc", "!match(s, /^[!-~]{4}[0-9A-F]{8}$/)", "!match(s, /^[!-~]{12}$/)", 'scenarios'),
    ('w771-serial-sent', "diagnose.uc", '\tif (!sent || sent.sn == null || sent.sn == eeprom)', '\tif (!sent || sent.sn == null)', 'scenarios'),
    ('w771-serial-d12', "diagnose.uc", '{ setting_used: sent.sn == setting }', '{ setting_used: sent.sn == setting, sn: eeprom }', 'scenarios'),
    ('w771-fd4-stick-item', "diagnose.uc", "const own = kind == 'other' && OMCID_VENDOR_CLASSES['' + cls] == true;", 'const own = false;', 'scenarios'),
    ('w771-fd4-table', "diagnose.uc", "\t'65282': true, '65528': true,", "\t'65528': true,", 'scenarios'),
    # (W1101: the OLT's maker no longer decides — the F601's refusal row does; its Test-only action is w1101-oem-row-any-action)
    ('w771-z1205-sentence', "diagnose.uc", "((c == 247 && e.action == ACT.test)", "((false)", 'scenarios'),
    # ---- W774 (#599 FD5): the ranging-loop finding (reg.ranging_loop) and its nT01 offer
    ('w774-ranging-loop-min', "diagnose.uc", 'const RANGING_LOOP_MIN = 2;', 'const RANGING_LOOP_MIN = 99;', 'scenarios'),
    ('w774-ranging-loop-raise', "diagnose.uc", '\tconst raised = cur * 2;', '\tconst raised = cur * 1;', 'scenarios'),
    ('w774-ranging-loop-stop-guard', "diagnose.uc", '\tif (cycle_known(pf, cyc).stop != null) return;', '\tif (false) return;', 'scenarios'),
    # ---- W774 (#599 MT1): the ZTE extra-IP-hosts finding (me.ip_hosts)
    # (W1101: the loop reads the refused answers only again)
    ('w774-ip-hosts-vendor', "diagnose.uc", "\tif (olt_vendor == 'ZTEG')\n\t\tfor (let e in errs) {",
     "\tif (true)\n\t\tfor (let e in errs) {", 'scenarios'),
    ('w774-ip-hosts-inst', "diagnose.uc", '|| e.class != 134 || type(e.instance) != \'int\' || e.instance < 1) continue;', '|| e.class != 134 || type(e.instance) != \'int\' || e.instance < 99) continue;', 'scenarios'),
    # ---- W866 (TASKS #633 MT1): the offer of gpon.onu.ip_hosts
    ('w866-ip-hosts-no-offer', "diagnose.uc", "\t\t\t(ip_offer != null) ? { tier: 2, kind: 'uci', label_code: 'fix.set_ip_hosts'", "\t\t\t(false) ? { tier: 2, kind: 'uci', label_code: 'fix.set_ip_hosts'", 'scenarios'),
    ('w866-ip-hosts-no-cap', "diagnose.uc", "ip_want = (ip_max + 1 > IP_HOSTS_MAX) ? IP_HOSTS_MAX : ip_max + 1;", "ip_want = ip_max + 1;", 'scenarios'),
    ('w866-ip-hosts-ignore-setting', "diagnose.uc", ": ip_hosts_setting(gpon.ip_hosts);", ": 1;", 'scenarios'),
    ('w866-ip-hosts-tier1', "diagnose.uc", "{ tier: 2, kind: 'uci', label_code: 'fix.set_ip_hosts'", "{ tier: 0, kind: 'uci', label_code: 'fix.set_ip_hosts'", 'scenarios'),
    # ---- W773 §4.8 (#599): the upstream burst-preamble budget finding (us.header_clip)
    ('w773-header-clip-cap', "diagnose.uc", '\tif (bits <= 1024) return;', '\tif (bits <= 9999) return;', 'scenarios'),
    ('w773-header-clip-t3-bits', "diagnose.uc", '\tconst bits = g + t1 + t2 + 8 * t3 + 24;', '\tconst bits = g + t1 + t2 + t3 + 24;', 'scenarios'),
    # ---- W773 §5 (#599): the Alloc-ID re-ranging reorder detector (ploam.alloc_reorder)
    ('w773-alloc-reorder-min', "diagnose.uc", '\t\tif (length(a) < 2 || length(a) != length(b)) continue;', '\t\tif (length(a) < 99 || length(a) != length(b)) continue;', 'scenarios'),
    ('w773-alloc-reorder-always', "diagnose.uc", '\t\tlet same_set = true, reordered = false;', '\t\tlet same_set = true, reordered = true;', 'scenarios'),
    # ---- W_sn_same (2026-10-15): every refusal carries its reason — the static half (group refusals reads the sources) and the
    #      run-time half (refusal_runtime_check, each on its own: the static sweep cannot see the last two) — and a value equal
    #      to the stored one is `unchanged`
    ('sn-sweep-refuse-empty', "fixes.uc", "refuse(id, 'not-applied', 'this fix is not applied');",
     "refuse(id, 'not-applied', '');", 'refusals'),
    ('sn-runtime-fixes-no-error', "fixes.uc", "\tconst r = { ok: false, id: id, code: code, error: error };",
     "\tconst r = { ok: false, id: id, code: code, error: (code == 'needs-values') ? '' : error };", 'fixes'),
    ('sn-ask-unchanged', "fixes.uc", "if (length(pairs) && unchanged(P, pairs))", "if (false && unchanged(P, pairs))", 'fixes'),
    ('sn-unchanged-compare', "fixes.uc", "\t\tif (uci_get(cu.c, p[0], p[1], p[2]) !== p[3])\n\t\t\tsame = false;",
     "\t\tif (uci_get(cu.c, p[0], p[1], p[2]) === p[3])\n\t\t\tsame = false;", 'fixes'),
    ('sn-ask-applied-unchanged', "fixes.uc", "if (rec && rec.kind == 'ask' && same_values(P, rec, opts.values))",
     "if (false)", 'fixes'),
    ('sn-ask-applied-any-value', "fixes.uc", "\treturn length(pairs) > 0 && ask_refusal(P, typed) == null && unchanged(P, pairs);",
     "\treturn length(pairs) > 0 && ask_refusal(P, typed) == null;",
     'fixes'),
    # ---- TASKS #727 (W1136): TV said delivered only on counted frames — the mc.tv finding (scenarios tv_*)
    ("tv-seen-said", "diagnose.uc", "\t\telse if (t.state != 'not_seen')\n\t\t\tcontinue;", "\t\telse if (false)\n\t\t\tcontinue;", "scenarios"),
    ("tv-blocked-info", "diagnose.uc", "push(out, finding(id, 'warn', 'service', 'mc.tv'", "push(out, finding(id, 'info', 'service', 'mc.tv'",
     "scenarios"),
    ("tv-arrival-ignored", "diagnose.uc", "\t\telse if (arr != null && arr >= MC_SEEN_FRAMES)\n", "\t\telse if (false)\n", "scenarios"),
    ("tv-read-failed-silent", "diagnose.uc", "if (t.state == 'unknown' && t.reason == 'read_failed')", "if (false)", "scenarios"),
    ("tv-not-read-said", "diagnose.uc", "if (t.state == 'unknown' && t.reason == 'read_failed')", "if (t.state == 'unknown')",
     "scenarios"),
    ("tv-stage-verdict", "diagnose.uc", "\t\tif (f.stage == 'service' && f.severity != 'info' && !match(f.code, /^mc\\./))\n\t\t\treturn stage('service', 'warn', 'svc.settings'",
     "\t\tif (f.stage == 'service' && f.severity != 'info')\n\t\t\treturn stage('service', 'warn', 'svc.settings'", "scenarios"),
]


# The budget is WALL time per mutant (sh_mutant; a run past it is TIMEOUT, never caught): measured 2026-10-09, the unmutated
# control took 81 s alone and passed 900 s in the r636 overlay zip's suite under a loaded pool (a false BROKEN PROBE then).
RUN_TIMEOUT_S = 1800
ASSIST_TEST = os.path.join(HERE, "assist_test.py")
SCRATCH = os.path.join(NG, "build", "scratch")
COST_FILE = os.path.join(SCRATCH, "assist_mut.cost.json")      # each mutant's last run time: the dearest start first
FIRST_FILE = os.path.join(SCRATCH, "assist_mut.first.json")    # the check that caught each mutant last: run first next time
MUT_RSS_MB = 300                 # a child's peak (assist_test + its qemu ucode; group fixes' sandbox ubusd)
FIRST_RE = re.compile(r"^assist_test: first failing check: (.*)$", re.M)


def rel_of(f):
    """a table file -> its tree-relative path (src/assist/<f> or src/kb/<f>)"""
    return os.path.relpath(src_of(f), NG)


def mut_list():
    return [mutlib.Mutant(name, [(rel_of(f), old, new)], row=groups) for name, f, old, new, groups in MUTANTS]


def lib_of(d, texts):
    """d/lib: the installed files, each the tree's own but the mutated ones (texts: {tree-relative path: text})"""
    lib = os.path.join(d, "lib")
    os.makedirs(lib)
    for f in FILES + KB_FILES:
        if rel_of(f) in texts:
            with open(os.path.join(lib, f), "w") as fh:
                fh.write(texts[rel_of(f)])
        else:
            shutil.copy(src_of(f), os.path.join(lib, f))
    return lib


def tail_of(out, n=12):
    return "\n".join(out.rstrip("\n").split("\n")[-n:])


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--only", default="", help="comma list of mutant names (a targeted run; MUTLIB_ONLY works too)")
    ap.add_argument("--work", default=os.path.join(SCRATCH, "assist_mut"))
    a = ap.parse_args()
    muts = mutlib.select(mut_list(), a.only)
    memo = mutlib.Memo(FIRST_FILE)

    def control_of(group):
        def control(d):
            r = mutlib.sh_bounded([sys.executable, ASSIST_TEST, "--lib", lib_of(d, {}), "--only", group,
                                   "--work", os.path.join(d, "t")], RUN_TIMEOUT_S, env=env)
            return None if r.rc == 0 else "rc %d%s:\n%s" % (r.rc, r.signal_note(), tail_of(r.out))
        return control

    def one(m, d):
        texts = mutlib.mutate_texts(m, lambda f: open(os.path.join(NG, f)).read())
        hint = memo.get(m.name)
        cmd = [sys.executable, ASSIST_TEST, "--lib", lib_of(d, texts), "--only", m.row, "--work", os.path.join(d, "t"),
               "--stop-at-first"] + (["--first-check", hint] if hint else [])
        r = mutlib.sh_mutant(m, cmd, RUN_TIMEOUT_S, env=env)
        first = FIRST_RE.search(r.out)
        if r.rc == 1 and first:
            memo.put(m.name, first.group(1))
            return mutlib.caught(first.group(1)[:160])
        if r.rc == 0:
            return mutlib.survived(tail_of(r.out, 1))
        raise mutlib.Broken("assist_test rc %d%s with no failing check named:\n%s" % (r.rc, r.signal_note(), tail_of(r.out)))

    # the persona library every child imports (assist_test.LIBRARY), computed once here from the same tree
    sys.path.insert(0, os.path.join(NG, "src", "presets"))
    import lib_dist
    lib_json = a.work.rstrip("/") + ".library.json"
    with open(lib_json + ".tmp", "w") as fh:
        json.dump(lib_dist.dist(lib_dist.merge()), fh)
    os.replace(lib_json + ".tmp", lib_json)
    env = dict(os.environ, ASSIST_TEST_LIBRARY=lib_json)
    groups = sorted({g for m in muts for g in m.row.split(",")})
    rc = mutlib.run("mutate_assist", muts, one, control=[(g, control_of(g)) for g in groups], work=a.work,
                    rss_mb=MUT_RSS_MB, cost_file=COST_FILE, plant_key=lambda m: m.row, bounded=True,
                    plant_broken=lambda ms: mutlib.Mutant("_planted_broken", [(ms[0].edits[0][0],
                                                          "\x00 planted: a needle no file holds \x00", "")], ms[0].row))
    if not memo.save():
        print("mutate_assist: the first catching checks were not kept (%s): the next run judges in table order" % FIRST_FILE)
    return rc


if __name__ == "__main__":
    sys.exit(mutlib.main("mutate_assist", main))
