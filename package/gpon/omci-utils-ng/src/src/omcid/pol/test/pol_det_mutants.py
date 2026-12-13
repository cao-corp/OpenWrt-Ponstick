#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""pol_det_mutants.py — TASKS #632 N2.7 (W828): every rule of the engine's detectors inside omcid (src/omcid/pol/pol_det.c) is
load-bearing — each mutant breaks ONE (the refusal's answer test, its result byte, busy / success, the cycle's signature set and its
full-set rule, the silence's clock and its once-per-silence, the routine test's two halves, the O5 entry / disarm / once-per-entry,
the provisioning tracker's arm / upload / quiet / once-per-cycle, the extended forms) and pol_det_test (host, ASan/UBSan) must FAIL
on it. TEST ONLY.

    pol_det_mutants.py --top <omci-utils-ng> --work <abs dir> --cc "<host cc + flags + includes>" --srcs "<the other sources>"
                       [--only a,b] [--list]

Per mutant: a copy of src/omcid/pol/pol_det.c under <work>/<name>/ with ONE (needle, replacement) applied — each needle must occur
exactly once, else BROKEN — compiled with the test and the unchanged other sources (-I<work>/<name> first), then run. CAUGHT = the
test exits 1. A CONTROL (the unmutated file) must pass first. rc 0 every mutant caught · 1 a mutant survived · 2 broken probe. The
only delete: <work>/<name>, after a realpath check that it is inside <work>.
"""
import argparse, concurrent.futures, os, shutil, subprocess, sys

SRC = "src/omcid/pol/pol_det.c"
TEST = "src/omcid/pol/test/pol_det_test.c"

MUTANTS = [
    # TASKS #632 N2.7: the page's past
    ("seed_ignored", "\tif (down_before && !d->down_seen) {", "\tif (0) {"),
    ("seed_sums", "\tif (svc_before > d->svc)\n\t\td->svc = svc_before;", "\td->svc += svc_before;"),
    ("seed_clock_kept", "\t\td->down_ms = now;                        /* its silence", "\t\td->down_ms = 0;                        /* its silence"),
    # the refusal
    ("tx_requests_count", "\tif (!(mt & OMIO_MT_AK) || (mt & OMIO_MT_AR) || !result_action(act))",
     "\tif (!(mt & OMIO_MT_AK) || !result_action(act))"),
    ("tx_any_action", "\tif (!(mt & OMIO_MT_AK) || (mt & OMIO_MT_AR) || !result_action(act))",
     "\tif (!(mt & OMIO_MT_AK) || (mt & OMIO_MT_AR))"),
    ("tx_ext_result_at_8", "\trpos = m[3] == OMIO_DEV_EXT ? 10u : 8u;", "\trpos = 8u;"),
    ("tx_busy_is_refusal", "\tif (res == 0u || res == 6u)", "\tif (res == 0u)"),
    ("tx_short_accepted", "\tif (len <= rpos)\n\t\treturn false;", "\tif (len < rpos)\n\t\treturn false;"),
    ("tx_other_dev", "\tif (!m || len < 8u || (m[3] != OMIO_DEV_BASE && m[3] != OMIO_DEV_EXT))\n\t\treturn false;\n\tmt = m[2];\n\tact = mt & OMIO_MT_ACTION;\n\tif (!(mt",
     "\tif (!m || len < 8u)\n\t\treturn false;\n\tmt = m[2];\n\tact = mt & OMIO_MT_ACTION;\n\tif (!(mt"),
    ("sig_never_remembered", "\t\td->sig[d->nsig++] = sg;", "\t\t(void)sg;"),
    ("sig_full_not_fresh", "\tif (d->nsig >= POL_DET_SIG_N)\n\t\tr->fresh = true;", "\tif (0)\n\t\tr->fresh = true;"),
    ("sig_ignores_result", "\tsg = (u32)r->cls << 16 | act << 8 | res;", "\tsg = (u32)r->cls << 16 | act << 8;"),
    ("reset_keeps_sigs", "\t\td->nsig = 0;                             /* every refusal is news again */", "\t\t(void)0;"),
    # the silence
    ("rx_no_down_clock", "\td->down_ms = now;\n\td->down_seen = true;", "\td->down_seen = true;"),
    ("rx_keeps_stall_fired", "\td->stall_fired = false;\n\td->o5_armed = false;", "\td->o5_armed = false;"),
    ("stall_every_tick", "\t\td->stall_fired = true;\n\t\t/* eng_nothing_made", "\t\t/* eng_nothing_made"),
    ("routine_ignores_mark", "\t\t*routine = d->creates != d->cr_base && d->svc != 0u;", "\t\t*routine = d->svc != 0u;"),
    ("routine_ignores_services", "\t\t*routine = d->creates != d->cr_base && d->svc != 0u;", "\t\t*routine = d->creates != d->cr_base;"),
    ("mark_not_moved", "\t\td->marks++;                              /* a MIB upload (next) or reset: the set-up window starts again */\n\t\td->cr_base = d->creates;",
     "\t\td->marks++;                              /* a MIB upload (next) or reset: the set-up window starts again */"),
    ("svc_without_266", "(cls == 268u || cls == 47u || cls == 266u)", "(cls == 268u || cls == 47u)"),
    ("stall_without_traffic", "\tif (d->down_seen && !d->stall_fired && now - d->down_ms >= POL_DET_STALL_MS) {",
     "\tif (!d->stall_fired && now - d->down_ms >= POL_DET_STALL_MS) {"),
    # the O5 silence
    ("o5_no_entry_test", "\tif (cur == 5u && prev != 5u) {", "\tif (cur == 5u) {"),
    ("o5_rx_keeps_armed", "\td->stall_fired = false;\n\td->o5_armed = false;", "\td->stall_fired = false;\n\t(void)0;"),
    ("o5_left_keeps_armed", "\t} else if (cur != 5u) {\n\t\td->o5_armed = false;", "\t} else if (cur != 5u) {\n\t\t(void)0;"),
    ("o5_every_tick", "\t\td->o5_armed = false;\n\t\td->n_o5++;", "\t\td->n_o5++;"),
    # the provisioning tracker
    ("reset_not_armed", "\t\tngd_fb_arm_c(&d->prov, &d->cnt, now);", "\t\t(void)0;"),
    ("reset_keeps_fired", "\t\td->prov_fired = false;\n\t\td->nsig = 0;", "\t\td->nsig = 0;"),
    ("response_reset_counts", "\tif ((mt & OMIO_MT_AR) && cls == OMIO_CLASS_DATA && act == OMIO_ACT_RESET) {",
     "\tif (cls == OMIO_CLASS_DATA && act == OMIO_ACT_RESET) {"),
    ("upload_any_class", "\tif ((mt & OMIO_MT_AR) && cls == OMIO_CLASS_DATA && act == OMIO_ACT_MIB_UPLOAD)\n\t\td->cnt.up++;",
     "\tif ((mt & OMIO_MT_AR) && act == OMIO_ACT_MIB_UPLOAD)\n\t\td->cnt.up++;"),
    ("get_is_provisioning", "\tif (act == OMIO_ACT_CREATE || act == OMIO_ACT_DELETE || act == OMIO_ACT_SET || act == 29u ||",
     "\tif (act == OMIO_ACT_GET || act == OMIO_ACT_CREATE || act == OMIO_ACT_DELETE || act == OMIO_ACT_SET || act == 29u ||"),
    ("set_table_not_provisioning", "act == OMIO_ACT_SET || act == 29u ||", "act == OMIO_ACT_SET ||"),
    ("prov_every_tick", "\t\td->prov_fired = true;\n\t\td->n_provisioned++;", "\t\td->n_provisioned++;"),
    ("prov_quiet_from_tick", "\tif (d->prov.armed && !d->prov_fired)\n\t\t(void)ngd_fb_quiet_c(&d->prov, &d->cnt, now, 0xffffffffu);\n\treturn r;",
     "\treturn r;"),
    ("next_ignores_prov", "\tif (d->prov.armed && !d->prov_fired && d->prov.upload && (!t || d->prov.since_ms + quiet_ms < t))",
     "\tif (0)"),
    ("next_ignores_o5", "\tif (d->o5_armed && (!t || d->o5_ms + POL_DET_STALL_MS < t))", "\tif (0)"),
    # the frame filter
    ("ext_frames_ignored", "\tif (!m || len < 8u || (m[3] != OMIO_DEV_BASE && m[3] != OMIO_DEV_EXT))\n\t\treturn 0;",
     "\tif (!m || len < 8u || m[3] != OMIO_DEV_BASE)\n\t\treturn 0;"),
]


def run(cmd, cwd=None, timeout=300):
    return subprocess.run(cmd, cwd=cwd, shell=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=timeout)


def build_and_run(top, work, name, text, cc, srcs):
    d = os.path.join(work, name)
    if os.path.realpath(d).startswith(os.path.realpath(work) + os.sep) and os.path.isdir(d):
        shutil.rmtree(d)
    os.makedirs(d)
    with open(os.path.join(d, "pol_det.c"), "w") as f:
        f.write(text)
    others = " ".join(s for s in srcs.split() if not s.endswith("pol/pol_det.c"))
    exe = os.path.join(d, "t")
    b = run("%s -I%s -o %s %s %s %s" % (cc, os.path.join(top, "src/omcid/pol"), exe, os.path.join(top, TEST),
                                        os.path.join(d, "pol_det.c"), " ".join(os.path.join(top, s) for s in others.split())),
            cwd=top)
    if b.returncode != 0:
        return "BUILD", b.stdout.decode(errors="replace")[-600:]
    r = run(exe, cwd=d, timeout=120)
    out = r.stdout.decode(errors="replace")
    if os.path.realpath(d).startswith(os.path.realpath(work) + os.sep):
        shutil.rmtree(d)
    return ("CAUGHT" if r.returncode == 1 else "SURVIVED" if r.returncode == 0 else "BROKEN rc %d" % r.returncode), out[-400:]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--top", required=True)
    ap.add_argument("--work", required=True)
    ap.add_argument("--cc", required=True)
    ap.add_argument("--srcs", required=True)
    ap.add_argument("--only", default="")
    ap.add_argument("--list", action="store_true")
    a = ap.parse_args()
    if a.list:
        for m in MUTANTS:
            print(m[0])
        return 0
    if not os.path.isabs(a.work):
        print("pol_det_mutants: --work must be absolute"); return 2
    os.makedirs(a.work, exist_ok=True)
    src = open(os.path.join(a.top, SRC)).read()
    only = [x for x in a.only.split(",") if x]
    sel = [m for m in MUTANTS if not only or m[0] in only]
    if only and len(sel) != len(only):
        print("pol_det_mutants: unknown mutant in --only"); return 2
    v, out = build_and_run(a.top, a.work, "control", src, a.cc, a.srcs)
    if v != "SURVIVED":                  # the unmutated file must PASS (rc 0)
        print("pol_det_mutants: BROKEN PROBE — the control does not pass (%s)\n%s" % (v, out)); return 2
    jobs = []
    for m in sel:
        name, t = m[0], src
        for needle, repl in [(m[1], m[2])] + (list(m[3]) if len(m) > 3 else []):
            n = t.count(needle)
            if n != 1:
                print("pol_det_mutants: BROKEN — needle of %s occurs %d times" % (name, n)); return 2
            t = t.replace(needle, repl, 1)
        jobs.append((name, t))
    bad = 0
    with concurrent.futures.ThreadPoolExecutor(max_workers=min(8, os.cpu_count() or 2)) as ex:
        futs = {ex.submit(build_and_run, a.top, a.work, n, t, a.cc, a.srcs): n for n, t in jobs}
        res = {futs[f]: f.result() for f in concurrent.futures.as_completed(futs)}
    for name, _ in jobs:
        v, out = res[name]
        print("%-36s %s" % (name, v))
        if v != "CAUGHT":
            bad += 1
            print("   " + out.replace("\n", "\n   "))
    print("pol_det_mutants: %d of %d caught" % (len(jobs) - bad, len(jobs)))
    return 0 if bad == 0 else (2 if any(res[n][0].startswith(("BUILD", "BROKEN")) for n, _ in jobs) else 1)


if __name__ == "__main__":
    sys.exit(main())
