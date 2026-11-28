#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""thr_json_mutate.py — TASKS #545 (W646): do the tests of the status `thresholds` object BITE? Each MUTANT below is one
plausible defect; the test that guards it must FAIL on the mutated build.

  sfp_thr.c mutants (the formatter)  -> rebuilt into the HOST img_test (`make -n` of build/host/sfp_img_test, sfp_thr.c
                                        swapped for the mutant); img_test's section 10 must exit non-zero
  sfp_daemon.c mutants (publishing)  -> rebuilt into the sandbox binary (`make -n` of build/mips/sfp_i2c.sbx, the same way
                                        thr_restore_test --mutate does it); the sandbox scenarios named per mutant
                                        (sbx_diff.py --only …, thr_restore_test.py --only status) must report a failure

A mutant 'caught' by a harness that fails anyway measures nothing: the UNMUTATED sources go through the same two paths first
and must pass (else BROKEN, rc 2). rc 0 = every mutant CAUGHT · 1 = one SURVIVED · 2 = BROKEN (a mutant's text is not in the
source exactly once, a mutant does not compile, the control fails, or a compile command cannot be read).

  thr_json_mutate.py --make-dir <omci-utils-ng> --mut-dir <scratch dir> --work <…/build/scratch/sfp_i2c_sandbox> --sandbox <sandbox_w472>
  (make test-sfp_i2c-thrjson-mutate; ~1.5 min, not part of `make test`, like the other -mutate targets)
"""
import argparse, os, re, subprocess, sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "tools"))
import mutlib  # noqa: E402

HERE = os.path.dirname(os.path.abspath(__file__))

THR_MUTANTS = [
    # name, old, new — each must make img_test fail
    ("byte_order", "u16 v = (u16)(a2[q * 8 + k * 2] << 8 | a2[q * 8 + k * 2 + 1]);",
     "u16 v = (u16)(a2[q * 8 + k * 2 + 1] << 8 | a2[q * 8 + k * 2]);"),
    ("level_order", '{ "high_alarm", "low_alarm", "high_warning", "low_warning" }',
     '{ "high_alarm", "high_warning", "low_alarm", "low_warning" }'),
    ("dbm_of_zero", "if (v) { sfp_fmt_dbm(n1, sizeof n1, v); tput(&w, n1); }",
     "if (1) { sfp_fmt_dbm(n1, sizeof n1, v); tput(&w, n1); }"),
    ("bias_scale", "sfp_fmt_1e4(n1, sizeof n1, (u32)v * 20u);", "sfp_fmt_1e4(n1, sizeof n1, (u32)v * 2u);"),
    ("power_unit_mw", "tput_u(&w, v / 10u); tput(&w, \".\"); n1[0] = (char)('0' + v % 10u);",
     "tput_u(&w, v / 10000u); tput(&w, \".\"); n1[0] = (char)('0' + v % 10u);"),
    ("no_overflow_refusal", "if (w.ovf) { out[0] = 0; return 0; }", "if (0) { out[0] = 0; return 0; }"),
    # log10 of the raw word (0.1 µW units) instead of mW, without the float truncation — as this mutant was on the sfp_sf
    # code before TASKS #617. (The truncation ALONE is invisible in "%.2f": no power word's dBm text changes — fp_diff.py.)
    ("dbm_log_of_raw", "double db = (double)(float)(log10(mw) * 10.0);",
     "double db = log10((double)(u32)raw) * 10.0;"),
]
DAEMON_MUTANTS = [
    # name, old, new, sbx_diff scenarios (regex) that must fail, thr_restore_test --only regex that must fail (or None)
    ("not_the_eeprom", "!sfp_fmt_thresholds(t, sizeof t, D.a2id)", "!sfp_fmt_thresholds(t, sizeof t, sfp_ma5671a_thresholds)",
     "dm_start", "status"),
    ("flag_table_always_current", 'sb_puts(sb, same ? "true, " : "false, ");',
     'sb_puts(sb, (same || 1) ? "true, " : "false, ");',
     "dm_thr_hostwrite", None),
    ("not_published", 'thresholds_put(&sb);\n\t\t\tsb_puts(&sb, "  \\"identity\\": { \\"vendor\\": ");',
     'sb_puts(&sb, "  \\"identity\\": { \\"vendor\\": ");', "dm_start|dm_thr_hostwrite", "status"),
]


def compile_cmd(mk, target, src_rel):
    """mutlib.compile_cmd (THE reader of make's compiler line, W1391) as (line, None) or (None, why)"""
    try:
        return mutlib.compile_cmd(mk, target, src_rel), None
    except mutlib.Broken as e:
        return None, str(e)


def build(mk, base, src_rel, target, msrc, mbin):
    """mutlib.rebuild with src_rel swapped for msrc, as (built, why)"""
    try:
        mutlib.rebuild(mk, base, target, {src_rel: msrc}, mbin)
        return True, ""
    except mutlib.Broken as e:
        return False, str(e)[-800:]


def run_quiet(cmd, cwd):
    p = subprocess.run(cmd, cwd=cwd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, universal_newlines=True)
    return p.returncode, p.stdout


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--make-dir", required=True)
    ap.add_argument("--mut-dir", required=True)
    ap.add_argument("--work", required=True)
    ap.add_argument("--sandbox", required=True)
    a = ap.parse_args()
    mk, md = os.path.realpath(a.make_dir), os.path.realpath(a.mut_dir)
    os.makedirs(md, exist_ok=True)

    def sbx(binary, only):
        return run_quiet([sys.executable, os.path.join(HERE, "sbx_diff.py"), "--ours", binary, "--work", a.work,
                          "--sandbox", a.sandbox, "--only", only], mk)

    def tr(binary, only):
        return run_quiet([sys.executable, os.path.join(HERE, "thr_restore_test.py"), "--bin", binary, "--work", a.work,
                          "--sandbox", a.sandbox, "--only", only], mk)

    rc = 0
    # ---- the formatter: host img_test
    t_rel, t_target = "src/sfp_i2c/sfp_thr.c", "build/host/sfp_img_test"
    t_base, err = compile_cmd(mk, t_target, t_rel)
    if not t_base:
        print("thr_json_mutate: BROKEN — cannot read the img_test compile command:\n" + (err or ""))
        return 2
    text = open(os.path.join(mk, t_rel)).read()
    ok, out = build(mk, t_base, t_rel, t_target, os.path.join(mk, t_rel), os.path.join(md, "control_img_test"))
    r0, o0 = run_quiet([os.path.join(md, "control_img_test")], mk) if ok else (-1, out)
    if not ok or r0:
        print("thr_json_mutate: BROKEN — the unmutated img_test does not build/pass (rc %s)\n%s" % (r0, o0[-800:]))
        return 2
    print("  %-26s img_test passes (the control)" % "unmutated sfp_thr.c")
    for name, old, new in THR_MUTANTS:
        if text.count(old) != 1:
            print("  BROKEN mutant %s: its text occurs %d times in sfp_thr.c" % (name, text.count(old)))
            rc = 2
            continue
        msrc, mbin = os.path.join(md, name + "_sfp_thr.c"), os.path.join(md, name + "_img_test")
        open(msrc, "w").write(text.replace(old, new))
        ok, out = build(mk, t_base, t_rel, t_target, msrc, mbin)
        if not ok:
            print("  BROKEN mutant %s: does not compile\n%s" % (name, out))
            rc = 2
            continue
        r, o = run_quiet([mbin], mk)
        fails = re.findall(r"^FAIL .*$", o, re.M)
        caught = r != 0 and fails
        print("  %-26s %s — img_test rc %d, %d failing checks%s" % (name, "CAUGHT" if caught else "SURVIVED", r, len(fails),
                                                                 (": " + fails[0][:110]) if fails else ""))
        if not caught:
            rc = rc or 1
    # ---- the daemon: the sandbox binary
    d_rel, d_target = "src/sfp_i2c/sfp_daemon.c", "build/mips/sfp_i2c.sbx"
    d_base, err = compile_cmd(mk, d_target, d_rel)
    if not d_base:
        print("thr_json_mutate: BROKEN — cannot read the sbx compile command:\n" + (err or ""))
        return 2
    dtext = open(os.path.join(mk, d_rel)).read()
    control = os.path.join(md, "control.sbx")
    ok, out = build(mk, d_base, d_rel, d_target, os.path.join(mk, d_rel), control)
    if not ok:
        print("thr_json_mutate: BROKEN — the unmutated sbx does not build\n" + out)
        return 2
    only_all = "|".join(sorted({x for m in DAEMON_MUTANTS for x in m[3].split("|")}))
    r1, o1 = sbx(control, only_all)
    r2, o2 = tr(control, "status")
    if r1 or r2:
        print("thr_json_mutate: BROKEN — the unmutated sbx fails its scenarios (sbx_diff rc %d, thr_restore_test rc %d)\n%s%s"
              % (r1, r2, o1[-600:], o2[-600:]))
        return 2
    print("  %-26s sbx_diff (%s) and thr_restore_test (status) pass (the control)" % ("unmutated sfp_daemon.c", only_all))
    for name, old, new, sbx_only, tr_only in DAEMON_MUTANTS:
        if dtext.count(old) != 1:
            print("  BROKEN mutant %s: its text occurs %d times in sfp_daemon.c" % (name, dtext.count(old)))
            rc = 2
            continue
        msrc, mbin = os.path.join(md, name + "_sfp_daemon.c"), os.path.join(md, name + ".sbx")
        open(msrc, "w").write(dtext.replace(old, new))
        ok, out = build(mk, d_base, d_rel, d_target, msrc, mbin)
        if not ok:
            print("  BROKEN mutant %s: does not compile\n%s" % (name, out))
            rc = 2
            continue
        rs, os_ = sbx(mbin, sbx_only)
        got = ["sbx_diff rc %d" % rs]
        caught = rs == 1                    # 1 = a scenario UNEXPECTED (its property failed); 2 = BROKEN, not a catch
        if tr_only:
            rt, ot = tr(mbin, tr_only)
            got.append("thr_restore_test rc %d" % rt)
            caught = caught and rt == 1
        print("  %-26s %s — %s (required: sbx_diff %s%s)" % (name, "CAUGHT" if caught else "SURVIVED", ", ".join(got),
                                                             sbx_only, ", thr_restore_test " + tr_only if tr_only else ""))
        if not caught:
            rc = rc or 1
    print("thr_json_mutate: rc %d" % rc)
    return rc


if __name__ == "__main__":
    sys.exit(main())
