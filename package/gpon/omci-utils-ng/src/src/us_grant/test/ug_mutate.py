#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""ug_mutate.py — every rule of `omng us_grant` is load-bearing (TASKS #593, W769): each MUTANT below (one needle of
src/us_grant replaced) must make its NAMED check FAIL; the unmutated copy must pass every check the mutants use first.

    ug_mutate.py --top <omci-utils-ng> --work <dir> --qemu Q [--omng <omng>]
                 [--only NAME,...]   (a targeted run of the named mutants and their sides' control)

Each mutant: a copy of src/us_grant with ONE needle replaced (the needle must occur exactly once — else BROKEN PROBE); from the
copy the host unit test, the MIPS sandbox program and the standalone MIPS program are rebuilt by the Makefile's own commands
(mutlib.rule_builder: build/host/ug_test, build/mips/us_grant.sbx, and that command without -DUG_SANDBOX); then the named check
runs:
  unit  build/host ug_test (its "FAIL ug:<name>" lines)
  sbx   ug_sbx.py --only sbx  against the mutant's sandbox build
  mips  ug_sbx.py --only mips against the mutant's real program
rc 0 every mutant caught · 1 a mutant survived / the control failed · 2 BROKEN PROBE · 75 nothing survived or broke, but a
timed row (mips.real_rate) was left unmeasured by a starved host on the control or a mutant ("starved"; W858).
The brief's named mutants map onto this program as: "wrong frame period" = frame_period / frame_period_sbx; "restore the
<=5 %-only rule" = five_pct_only_rule (+ _unit): the live MEO speed test's ~504 Mbit/s plateau must then be lost; "no disarm
on timeout" has no analogue (nothing is armed — W769 §2), so its two safety twins are here instead: write_sneaks_in (any write
or O_RDWR open fails mips.readonly) and no_sigterm_handler (a signal mid-window must still end in a complete document).
"""
import argparse, os, re, shutil, subprocess, sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "tools"))
import mutlib  # noqa: E402
import test_slots  # noqa: E402

# (name, file, needle, replacement, side unit|sbx|mips, the check that must FAIL)
MUTANTS = [
    ("wrap_modulo", "ug_core.c", "grant = (u32)(cur->txtcnt - prev->txtcnt);",
     "grant = cur->txtcnt >= prev->txtcnt ? cur->txtcnt - prev->txtcnt : 0;", "unit", "ug:wrap.delta"),
    ("wrap_modulo_sbx", "ug_core.c", "grant = (u32)(cur->txtcnt - prev->txtcnt);",
     "grant = cur->txtcnt >= prev->txtcnt ? cur->txtcnt - prev->txtcnt : 0;", "sbx", "sbx.wrap"),
    ("idle_unit", "ug.h", "#define UG_IDLE_FRAME_BYTES   5u", "#define UG_IDLE_FRAME_BYTES   4u", "unit", "ug:idle.grant"),
    ("frame_period", "ug.h", "#define UG_FRAMES_PS          8000u", "#define UG_FRAMES_PS          4000u", "unit",
     "ug:full.bytes_per_frame"),
    ("frame_period_sbx", "ug.h", "#define UG_FRAMES_PS          8000u", "#define UG_FRAMES_PS          4000u", "sbx",
     "sbx.full_400"),
    ("line_rate", "ug.h", "#define UG_LINE_BYTES_PS      155520000u", "#define UG_LINE_BYTES_PS      311040000u", "unit",
     "ug:bound.line_rate_over"),
    ("line_kbps", "ug.h", "#define UG_LINE_KBPS          1244160u", "#define UG_LINE_KBPS          1000000u", "unit",
     "ug:full.line_pm"),
    ("full_boundary", "ug_core.c", "idle * 1000u <= (u64)UG_FULL_IDLE_PM * grant", "idle * 1000u < (u64)UG_FULL_IDLE_PM * grant",
     "unit", "ug:boundary.at_50"),
    # the cap = the PLATEAU (W769 §4.2): restoring the old "idle <= 5 %"-only rule must lose the live MEO cap
    ("five_pct_only_rule", "ug_core.c", "return b->grant && b->data * 1000u >= (u64)UG_LOADED_DATA_PM * b->grant;",
     "return b->grant && b->idle * 1000u <= (u64)UG_FULL_IDLE_PM * b->grant;", "sbx", "sbx.live_speedtest.cap"),
    ("five_pct_only_rule_unit", "ug_core.c", "return b->grant && b->data * 1000u >= (u64)UG_LOADED_DATA_PM * b->grant;",
     "return b->grant && b->idle * 1000u <= (u64)UG_FULL_IDLE_PM * b->grant;", "unit", "ug:plateau.idle10"),
    ("loaded_edge", "ug_core.c", "b->data * 1000u >= (u64)UG_LOADED_DATA_PM", "b->data * 1000u > (u64)UG_LOADED_DATA_PM", "unit",
     "ug:plateau.loaded_at_850"),
    ("loaded_threshold_low", "ug.h", "#define UG_LOADED_DATA_PM     850u", "#define UG_LOADED_DATA_PM     500u", "unit",
     "ug:plateau.below_850"),
    ("no_spread_check", "ug_core.c", "if ((u64)(mx - mn) * 1000u > (u64)UG_PLATEAU_SPREAD_PM * mx) break;", "", "sbx",
     "sbx.live_speedtest.cap"),
    ("spread_edge", "ug_core.c", "(u64)(mx - mn) * 1000u > (u64)UG_PLATEAU_SPREAD_PM * mx",
     "(u64)(mx - mn) * 1000u >= (u64)UG_PLATEAU_SPREAD_PM * mx", "unit", "ug:plateau.spread_at_50"),
    ("min_buckets_one", "ug.h", "#define UG_PLATEAU_MIN_BUCKETS 3u", "#define UG_PLATEAU_MIN_BUCKETS 1u", "unit",
     "ug:plateau.two_buckets"),
    ("plateau_spans_gap", "ug_core.c", "(j > i && b->gap_before)", "0", "unit", "ug:plateau.gap"),
    ("first_run_not_longest", "ug_core.c", "if (run.count > best.count ||", "if (!best.count ||", "unit", "ug:plateau.longest"),
    ("open_bucket_judged", "ug_core.c", "if (a->open.dt_us >= UG_BUCKET_US) {", "if (a->open.dt_us) {", "unit",
     "ug:plateau.open_bucket"),
    ("unstable_is_cap", "ug_core.c", 'if (ug_bucket_loaded(&a->b[i])) v = "loaded";',
     'if (ug_bucket_loaded(&a->b[i])) v = "capped";', "unit", "ug:plateau.unstable"),
    ("stall_guard", "ug_core.c", "if (dt_us > UG_STALL_US) {", "if (0) {", "unit", "ug:stall.dropped"),
    ("stall_guard_sbx", "ug_core.c", "if (dt_us > UG_STALL_US) {", "if (0) {", "sbx", "sbx.stall"),
    ("reset_guard", "ug_core.c", "if (grant > limit || ", "if (", "unit", "ug:reset.implausible"),
    ("idle_guard", "ug_core.c", "idle > grant + 1024u || ", "", "unit", "ug:bound.idle_le_grant"),
    ("off_guard", "ug_core.c", "if (!(prev->ctrl & 1u) || !(cur->ctrl & 1u)) {", "if (0) {", "unit", "ug:off.dropped"),
    ("o5_both_ends", "ug_core.c", "return r->state0 == 5 && r->state1 == 5;", "return r->state0 == 5;", "unit",
     "ug:state.left_o5"),
    ("cap_is_window_mean", "ug_core.c", "plateau ? ug_kbps(pl.grant, pl.dt_us) : 0", "plateau ? ug_kbps(a->grant, a->dt_us) : 0",
     "sbx", "sbx.live_speedtest.cap"),
    ("share_bytes", "ug_core.c", "u64 share = div_round(d->bytes * 1000u, tot);",
     "u64 share = div_round((u64)d->hits * 1000u, tot);", "unit", "ug:split.values"),
    ("exact_name", "ug_core.c", "(p[n] == ' ' || p[n] == '=')", "1", "unit", "ug:parse.exact_name"),
    ("not_o5_without_window", "ug_core.c", "!o5 && !(errors & (UG_E_NO_OCTRLG | UG_E_INACTIVE | UG_E_PARSE)))", "!o5)", "sbx",
     "sbx.inactive"),
    ("measured_clock", "us_grant.c", "(void)ug_acc_add(&acc, &prev, &cur, t - t_prev);",
     "(void)ug_acc_add(&acc, &prev, &cur, (u64)UG_INTERVAL_MS * 1000u);", "sbx", "sbx.irregular"),
    ("deadline_ignored", "us_grant.c", "if (t >= deadline) break;", "if (t >= deadline + 1000000u) break;", "sbx",
     "sbx.full_400"),
    ("no_sigterm_handler", "us_grant.c", "\tsigaction(SIGTERM, &(struct sigaction){ .sa_handler = on_signal }, NULL);\n", "", "sbx", "sbx.signal"),
    ("lost_vs_absent", "us_grant.c", "return n ? UG_E_LOST : UG_E_NO_OCTRLG;", "return UG_E_NO_OCTRLG;", "sbx", "sbx.vanish"),
    ("split_flag", "us_grant.c", "\t\tif (run.split_wanted) {", "\t\tif (1) {", "sbx", "sbx.no_split_flag.unread"),
    ("write_sneaks_in", "us_grant.c", '\treturn io_read_file("/proc/driver/onu/octrlg", octrlg_buf, sizeof octrlg_buf);',
     '\t{ int fd = open("/proc/driver/onu/octrlg", O_RDWR | O_CLOEXEC, 0); if (fd >= 0) close(fd); }\n'
     '\treturn io_read_file("/proc/driver/onu/octrlg", octrlg_buf, sizeof octrlg_buf);', "mips", "mips.readonly"),
    ("window_min", "us_grant.c", "run.window_ms < UG_WINDOW_MIN_MS ||", "", "mips", "mips.usage_window_2999"),
    # W858: the REAL program's clock and sleep (the timed row mips.real_rate must FAIL on each at any host load — a wrong
    # clock or a long sleep is time the program runs or sleeps, never run-queue wait)
    ("real_clock_scale", "us_grant.c", "\treturn mono_us();", "\treturn mono_us() * 2u;", "mips", "mips.real_rate"),
    ("real_nap_double", "us_grant.c", "\tmono_sleep_ms(ms);", "\tmono_sleep_ms(ms * 2u);", "mips", "mips.real_rate"),
]


def run_side(a, side, host, sbx, real, work):
    """(rc, [failed check names], [rows the host starved — "BRKN <name>", W858], the lines that say why: FAIL / BRKN / BROKEN)"""
    if side == "unit":
        p = subprocess.run([host], capture_output=True, text=True, timeout=300)
        return p.returncode, re.findall(r"^FAIL (\S+)", p.stderr, re.M), [], why(p.stderr)
    cmd = [sys.executable, os.path.join(a.top, "src/us_grant/test/ug_sbx.py"), "--sbx", sbx, "--mips", real, "--qemu", a.qemu,
           "--work", work, "--only", side]
    p = subprocess.run(cmd, capture_output=True, text=True, timeout=1200)
    return (p.returncode, re.findall(r"^FAIL (\S+)", p.stdout, re.M), re.findall(r"^BRKN (\S+)", p.stdout, re.M),
            why(p.stdout + p.stderr))


def why(text):
    """the lines of a run that say why it failed (W1257: the control's BROKEN PROBE named the checks, never their numbers)"""
    return [(l if l.startswith("HANG") else l[:400]) for l in text.splitlines() if re.match(r"(FAIL|BRKN|BROKEN|HANG|Traceback|\w*Error)\b", l)][:12]


def one(a, m):
    name, fn, needle, repl, side, want = m
    d = os.path.join(a.work, name)
    src = os.path.join(d, "src")
    shutil.copytree(os.path.join(a.top, "src/us_grant"), src, ignore=shutil.ignore_patterns("__pycache__"))
    path = os.path.join(src, fn)
    text = open(path).read()
    n = text.count(needle)
    if n != 1:
        return (name, "broken", "needle occurs %d times" % n)
    open(path, "w").write(text.replace(needle, repl))
    try:
        host, sbx, real = a.build(src, os.path.join(d, "bin"))
    except mutlib.Broken as e:
        return (name, "nobuild", str(e))
    rc, fails, brkn, _ = run_side(a, side, host, sbx, real, os.path.join(d, "t"))
    # W858: a timed row the host starved measured nothing — the mutant is neither caught nor survived ("starved", rc 75)
    verdict = "caught" if want in fails else ("starved" if want in brkn else "survived")
    return (name, verdict, "rc %d fails %s%s" % (rc, fails[:6], " starved %s" % brkn if brkn else ""))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--top", required=True)
    ap.add_argument("--work", required=True)
    ap.add_argument("--qemu", required=True)
    ap.add_argument("--omng", default="")
    ap.add_argument("--only", default="", help="comma list of mutant names (a targeted run; default: every mutant)")
    a = ap.parse_args()
    try:
        a.build = mutlib.rule_builder(a.top, "src/us_grant", [
            ("build/host/ug_test", "src/us_grant/ug_core.c", "ug_test", None),
            ("build/mips/us_grant.sbx", "src/us_grant/us_grant.c", "us_grant.sbx", None),
            ("build/mips/us_grant.sbx", "src/us_grant/us_grant.c", "us_grant", "-DUG_SANDBOX")])
    except mutlib.Broken as e:
        print("ug_mutate: BROKEN PROBE: %s" % e)
        return 2
    muts = MUTANTS
    if a.only:
        names = set(a.only.split(","))
        muts = [m for m in MUTANTS if m[0] in names]
        if names - {m[0] for m in muts}:
            ap.error("unknown mutant(s): %s" % ", ".join(sorted(names - {m[0] for m in muts})))
    a.work = os.path.abspath(a.work)
    if os.path.isdir(a.work):
        shutil.rmtree(a.work)
    os.makedirs(a.work)
    if not shutil.which(a.qemu):
        print("ug_mutate: BROKEN PROBE: qemu %s not found" % a.qemu)
        return 2
    ctl = os.path.join(a.work, "_control")
    shutil.copytree(os.path.join(a.top, "src/us_grant"), os.path.join(ctl, "src"), ignore=shutil.ignore_patterns("__pycache__"))
    try:
        bins = a.build(os.path.join(ctl, "src"), os.path.join(ctl, "bin"))
    except mutlib.Broken as e:
        print("ug_mutate: BROKEN PROBE: the control does not build: %s" % e)
        return 2
    wanted = {}
    for m in muts:
        wanted.setdefault(m[4], set()).add(m[5])
    ctl_starved = []
    for side in sorted(wanted):
        rc, fails, brkn, lines = run_side(a, side, *bins, os.path.join(ctl, "t." + side))
        if rc == 75 and not fails:
            ctl_starved += brkn                       # W858: the control's timed row unmeasured (host starved)
            continue
        if rc != 0 or fails:
            print("ug_mutate: BROKEN PROBE: the unmutated control fails side %s: rc %d %s" % (side, rc, fails))
            for l in lines:
                print("ug_mutate:   " + l)
            return 2
    res = test_slots.pmap(lambda m: one(a, m), muts, rss_mb=300, label="ug_mut")
    bad = broken = starved = 0
    for name, verdict, detail in res:
        print("%-9s %-24s %s" % (verdict.upper(), name, detail))
        if verdict in ("broken", "nobuild"):
            broken += 1
        elif verdict == "starved":
            starved += 1
        elif verdict != "caught":
            bad += 1
    if ctl_starved:
        print("ug_mutate: the unmutated control's timed rows were left unmeasured by a starved host: %s" % ctl_starved)
    print("ug_mutate: %d mutants, %d caught, %d survived, %d broken, %d starved"
          % (len(res), len(res) - bad - broken - starved, bad, broken, starved))
    # rc 75 (tools/host_starve.py RC_STARVED): nothing failed, but a timed row measured nothing on this host
    return 2 if broken else (1 if bad else (75 if starved or ctl_starved else 0))


if __name__ == "__main__":
    sys.exit(main())
