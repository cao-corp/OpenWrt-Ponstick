#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""mutate.py — the monitor sandbox's MUTANTS (W817, TEST ONLY): does the suite on the VIRTUAL clock still catch a timing
defect, and does a broken clock or a skipped delay fail it instead of passing vacuously?

usage: mutate.py --cc CC --cflags STATICFL --ldflags LDSTATIC --wrap MON_VCLOCK_WRAP --lib librt.a --work DIR [--only M,...]
       (make test-monitor-sbx-mutants; run from omci-utils-ng/)

Each mutant is ONE textual edit (the needle must occur exactly once — else BROKEN PROBE, rc 2) to a copy of src/monitor +
src/common; monitor_sim (and mon_vsleep) are rebuilt from the copies with the real build's flags, and the mutant's scenarios
are run by player.py on the virtual clock, each in its own copy of a sandbox made by setup.sh, and asserted by check.py's own
ck_<scenario> + d1_verify + vclock_ok. CAUGHT = one of the mutant's scenarios FAILS the named assertion (`want`); a
mutant that only fails some other assertion is reported as CAUGHT-ELSEWHERE and counts as SURVIVED (the named check is the
one the mutant exists to prove). CONTROL: the unmutated copies, built the same way, must PASS every scenario used here — a
broken driver cannot read as "every mutant caught".
rc 0 = control passes and every mutant caught · 1 = a mutant survived or the control failed · 2 = broken probe.
"""
import argparse, json, os, re, shlex, shutil, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.path.abspath(os.path.join(HERE, "..", "..", ".."))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(TOP, "tools"))
import check  # noqa: E402
import player  # noqa: E402
import test_slots  # noqa: E402

# (name, file under omci-utils-ng, needle, replacement, [(scenario, the FAIL text that must appear)], why)
MUTANTS = [
    ("stall_early", "src/monitor/mon_core.h", "#define MON_STUCK_S 20u", "#define MON_STUCK_S 18u",
     [("img_stuck_deaf", "verdict B 20-21 s after the last answer")],
     "the stall verdict (omcid answers no OMCI) one TICK early (2 s with the signal present)"),
    ("stall_late", "src/monitor/mon_core.h", "#define MON_STUCK_S 20u", "#define MON_STUCK_S 22u",
     [("img_stuck_deaf", "verdict B 20-21 s after the last answer")],
     "the stall verdict one TICK late (inside the old real-time 20-30 s window: only the virtual clock's exact tick sees it)"),
    ("stuck_late", "src/monitor/mon_core.h", "#define MON_STUCK_S 20u", "#define MON_STUCK_S 31u",
     [("img_stuck", "the verdict 20-30 s after the page stopped")],
     "the omcid-stuck verdict (takes no OMCI) late (31 s)"),
    ("retry_early", "src/monitor/monitor.c", "msleep_s(OMNG_REBOOT_RETRY_AFTER_S);", "msleep_s(OMNG_REBOOT_RETRY_AFTER_S - 1);",
     [("fifo26_force", "the second run waited the full 300 s")],
     "the monitor's own reboot re-run one monitor second early (its log line still says 300 s: only the clock sees it)"),
    ("ubus_bound_tick", "src/common/omng_reboot.c", "static int child_ms(u32 s) { return (int)(s * 1000u); }",
     "static int child_ms(u32 s) { return (int)(s * 100u); }",
     [("fifo26_ubus_slow", "a slow ubus answer is no timeout")],
     "W808's defect: the bound on `ubus` scaled to the fast monitor second (a late procd answer read as a timeout)"),
    ("env_bound_tick", "src/monitor/monitor.c", "static int child_ms(u32 s) { return (int)(s * 1000u); }",
     "static int child_ms(u32 s) { return (int)(s * 20u); }",
     [("fifo26_fwslow", "rebootcause=2")],
     "W808's defect: the bound on the env write child scaled to the fast monitor second (the cause never written)"),
    ("vsleep_noop", "src/monitor/mon_vsleep.c", "return mono_sleep_ms(ms) == 0 ? 0 : 1;", "(void)ms; return 0;",
     [("o5_fwslow", "P9a: the 1-s LOS reads go on while the env write runs")],
     "the stubs' delay never happens (a slow-program scenario must not pass without its slow program)"),
    ("clock_real", "src/monitor/mon_vclock.c", "	if (!vc_on()) return __real___clock_gettime64(c, ts);",
     "	if (vc_on() || 1) return __real___clock_gettime64(c, ts);",
     [("o5_steady", "2-s stock tick with signal present")],
     "the monitor reads the REAL clock while the player keeps the virtual one (a leak of host time into a run)"),
    # ---- W861: the LOS restore writes the reset defaults (omng_lct.h) and deletes gatewayip only when it is there
    ("restore_stock_gw", "src/monitor/monitor.c",
     "const char *vals[] = { OMNG_LCT_DEFAULT_ADDR, OMNG_LCT_DEFAULT_MASK, \"\", MON_ENV[EV_ETHADDR].only };",
     "const char *vals[] = { OMNG_LCT_DEFAULT_ADDR, OMNG_LCT_DEFAULT_MASK, \"192.168.2.0\", MON_ENV[EV_ETHADDR].only };",
     [("los_restore", "restored network env values")],
     "stock's restore value: Huawei's 192.168.2.0 (another subnet's network address) back into gatewayip"),
    ("restore_delete_absent", "src/monitor/monitor.c",
     "if (vals[i][0] ? !pres[i] || !str_eq(cur[i], vals[i]) : pres[i]) idx[(*nc)++] = i;",
     "if (!pres[i] || !str_eq(cur[i], vals[i])) idx[(*nc)++] = i;",
     [("los_restore_lctdef", "only CHANGED vars written: reboottry only")],
     "a delete of an ABSENT variable counted as a change: an env write (an mtd1 erase) for nothing"),
    # ---- TASKS #632 step 3 (W830): the stuck check reads omcid.json `omci` (no stats page, no /proc scan)
    ("doc_answers_ignored", "src/monitor/mon_core.c", "\tin->rsp = ans + fail;", "\tin->rsp = fail;",
     [("img_stuck_respawn2", "the verdict logged once")],
     "omcid's answers not read as responses: a healthy omcid answering every request reads as deaf (verdict B)"),
    ("doc_instance_ignored", "src/monitor/monitor.c",
     "\tif (pid != M.stk_pid) {\n\t\tM.stk_pid = pid;\n\t\tstk_bump();\n\t\tmemset(&M.stk, 0, sizeof M.stk);\n\t}",
     "\tif (pid != M.stk_pid) {\n\t\tM.stk_pid = pid;\n\t\tstk_bump();\n\t}",
     [("img_stuck_swap", "a new omcid's document (its own pid, counts from 0) starts a new instance")],
     "a new omcid (its own pid, counts from 0) continues the old one's episode"),
    ("doc_pid_not_checked", "src/monitor/monitor.c", "int pid = page && dpid > 0 && stk_omcid_is((int)dpid) ? (int)dpid : 0;",
     "int pid = page && dpid > 0 ? (int)dpid : 0;\n\t(void)stk_omcid_is;",
     [("img_stuck_dead", "the document of an omcid that has exited names no instance")],
     "the document of an omcid that has exited is followed as a live instance"),
    # ---- W1038 (R4 #2): the stop re-enables the host lane before it waits for an env write in flight
    ("stop_lane_after_wait", "src/monitor/monitor.c",
     "\tlct_port_enable(\"stopping\");\n\tjobs_kill_all();\n",
     "\tjobs_kill_all();\n\tlct_port_enable(\"stopping\");\n",
     [("lct_term_fwslow", "port 0 re-enabled BEFORE the stop settles the env write in flight")],
     "the pre-W1038 order: the stop waits for the env write (up to 30 s) before it re-enables LAN port 0"),
    # (the `"tool":"omcid"` test of mon_stuck_doc has no sandbox scenario — the path is omcid's own document; mon_test
    #  t_stuck_doc asserts it)
]

SRC_DIRS = ("src/monitor", "src/common", "tests")   # tests/: wrap_musl.h, which mon_sim.c includes (TASKS #608 (2), W833)


def sh(cmd, cwd):
    p = subprocess.run(cmd, cwd=cwd, shell=True, capture_output=True, text=True)
    if p.returncode != 0:
        raise RuntimeError("%s\n%s%s" % (cmd, p.stdout[-2000:], p.stderr[-2000:]))


def build(a, name, edit):
    """copies of src/monitor + src/common (one edit applied), monitor_sim + mon_vsleep built from them -> the bin dir"""
    w = os.path.join(a.work, "build", name)
    if os.path.lexists(w):
        shutil.rmtree(w)
    for d in SRC_DIRS:
        shutil.copytree(os.path.join(TOP, d), os.path.join(w, d), ignore=shutil.ignore_patterns("sbx", "files", "test"))
    if edit:
        f, needle, repl = edit
        p = os.path.join(w, f)
        t = open(p).read()
        if t.count(needle) != 1:
            return None, "BROKEN PROBE: '%s' occurs %d times in %s" % (needle, t.count(needle), f)
        open(p, "w").write(t.replace(needle, repl))
    m, c = os.path.join(w, "src/monitor"), os.path.join(w, "src/common")
    o = os.path.join(w, "obj")
    os.makedirs(o)
    cf = "%s %s" % (a.cc, a.cflags)
    units = [("monitor.c", m, "-I%s -I%s -DMONITOR_MTD_WRITE=0" % (m, c)), ("mon_core.c", m, "-I%s" % m), ("mon_sim.c", m, "-I%s" % m),
             ("mon_vclock.c", m, ""), ("mon_vsleep.c", m, ""), ("omng_status.c", c, "-I%s" % c),
             ("omng_reboot.c", c, "-I%s" % c), ("omng_env.c", c, "-I%s" % c),
             # src/monitor/tool.mk MON_OBJS (W908: omng_ubus, omng_cmdline; TASKS #672 (3): omng_line) — missing here until
             # W1038, so the control build failed to link and the whole mutant suite read BROKEN
             ("omng_line.c", c, "-I%s" % c), ("omng_ubus.c", c, "-I%s" % c), ("omng_cmdline.c", c, "-I%s" % c),
             ("gpon_keys_table.c", c, "-I%s" % c)]      # (W1280: the option table and gk_flag, mon_core.c's flag rule)
    try:
        for f, d, inc in units:
            sh("%s %s -c %s -o %s" % (cf, inc, shlex.quote(os.path.join(d, f)), shlex.quote(os.path.join(o, f[:-2] + ".o"))), TOP)
        objs = " ".join(os.path.join(o, x) for x in ("monitor.o", "mon_core.o", "omng_status.o", "omng_reboot.o", "omng_env.o",
                                                     "omng_line.o", "omng_ubus.o", "omng_cmdline.o", "gpon_keys_table.o",
                                                     "mon_sim.o", "mon_vclock.o"))
        b = os.path.join(w, "bin")
        os.makedirs(b)
        sh("%s %s -Wl,--wrap=ioctl %s -o %s/monitor_sim %s %s" % (cf, a.ldflags, a.wrap, b, objs, a.lib), TOP)
        sh("%s %s %s -o %s/mon_vsleep %s %s %s" % (cf, a.ldflags, a.wrap, b, os.path.join(o, "mon_vsleep.o"),
                                                  os.path.join(o, "mon_vclock.o"), a.lib), TOP)
    except RuntimeError as e:
        return None, "BUILD FAILED: %s" % e
    return b, None


def run_one(a, tag, bindir, scen):
    """one scenario of one build on the virtual clock in its own sandbox copy -> (FAIL lines, None) or (None, error)"""
    lane = os.path.join(a.work, "lanes", "%s.%s" % (tag, scen))
    if os.path.lexists(lane):
        shutil.rmtree(lane)
    os.makedirs(lane)
    base = os.path.join(a.work, "base")
    p = subprocess.run(["cp", "-a", os.path.join(base, "sbx"), os.path.join(lane, "sbx")], capture_output=True, text=True)
    if p.returncode != 0:
        return None, "cannot copy the sandbox: " + p.stderr
    for f in ("env_initial.bin", "gpon.default", "network.default", "syslogd.py"):
        shutil.copy2(os.path.join(base, f), os.path.join(lane, f))
    for b in ("monitor_sim", "mon_vsleep"):
        shutil.copy2(os.path.join(bindir, b), os.path.join(lane, "sbx", "root", "cfg", "w476", "bin", b))
    out = os.path.join(lane, "%s.ours.json" % scen)
    p = subprocess.run([sys.executable, os.path.join(HERE, "player.py"), lane, scen, "ours", out, "--scale", "100"],
                       capture_output=True, text=True, errors="replace")
    if not os.path.exists(out):
        return None, "player rc %s: %s" % (p.returncode, (p.stdout + p.stderr)[-600:])
    r = json.load(open(out))
    n0 = len(check.FAILS)
    check.run_check(check.CHECKS[scen], r)
    check.run_check(check.d1_verify, r)
    check.run_check(check.vclock_ok, r, "fast")
    fails = check.FAILS[n0:]
    del check.FAILS[n0:]
    shutil.rmtree(lane, ignore_errors=True)
    return fails, None


def main():
    ap = argparse.ArgumentParser()
    for k in ("cc", "cflags", "ldflags", "wrap", "lib", "work"):
        ap.add_argument("--" + k, required=True)
    ap.add_argument("--only")
    a = ap.parse_args()
    a.work = os.path.abspath(a.work)
    a.lib = os.path.abspath(a.lib)
    muts = [m for m in MUTANTS if not a.only or m[0] in a.only.split(",")]
    # W837: setup.sh --ensure reuses base/ only when its READY marker matches the setup inputs (a cfg/w476 directory is made
    # BEFORE setup's cross-compile, so testing for it reused half-built sandboxes)
    p = subprocess.run(["bash", os.path.join(HERE, "setup.sh"), "--ensure", os.path.join(a.work, "base")],
                       capture_output=True, text=True, env=dict(os.environ, MON_SBX_CC=a.cc.split()[0]))
    if p.returncode != 0:
        print("mutate.py: BROKEN PROBE: setup.sh failed\n" + p.stdout[-1000:] + p.stderr[-1000:])
        return 2
    builds = [("control", None)] + [(m[0], (m[1], m[2], m[3])) for m in muts]
    bins = {}
    for name, edit in builds:
        b, err = build(a, name, edit)
        if err:
            print("mutate.py: %s: %s" % (name, err))
            return 2
        bins[name] = b
    scen_all = sorted({s for m in muts for s, _ in m[4]})
    jobs = [("control", s) for s in scen_all] + [(m[0], s) for m in muts for s, _ in m[4]]
    res = test_slots.pmap(lambda j: run_one(a, j[0], bins[j[0]], j[1]), jobs, rss_mb=150, label="monitor_sbx_mut")
    got = dict(zip(jobs, res))
    rc, control_ok = 0, True
    for s in scen_all:
        fails, err = got[("control", s)]
        if err or fails:
            print("CONTROL FAILED %-18s %s" % (s, err or " | ".join(fails)[:600]))
            rc, control_ok = 1, False
        else:
            print("control  %-18s passes" % s)
    caught = 0
    for name, _, _, _, want, why in muts:
        verdicts = []
        for s, text in want:
            fails, err = got[(name, s)]
            if err:
                print("mutate.py: %s/%s: BROKEN PROBE: %s" % (name, s, err))
                return 2
            hit = [f for f in fails if text in f]
            verdicts.append("caught" if hit else ("CAUGHT-ELSEWHERE %s" % fails[:2] if fails else "SURVIVED"))
        ok = all(v == "caught" for v in verdicts)
        caught += ok
        print("%-8s %-16s %s — %s" % ("caught" if ok else "SURVIVED", name, "; ".join(verdicts), why))
        if not ok:
            rc = 1
    print("mutate.py: %d/%d monitor sandbox mutant(s) caught, control %s" % (caught, len(muts), "passes" if control_ok else "FAILED"))
    return rc


if __name__ == "__main__":
    sys.exit(main())
