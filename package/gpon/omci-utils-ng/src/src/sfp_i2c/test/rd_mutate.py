#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""rd_mutate.py — TASKS #546 PHASE 2 (W652): do the tests of the read-presence drain (`host_reads`) and the VPE1 counter view
(`vpe1`) BITE? Each MUTANT below is one plausible defect; the test that guards it must FAIL on the mutated build.

  sfp_rd.c mutants (folding, formatting, parsing, deltas) -> rebuilt into the HOST img_test (`make -n` of build/host/sfp_img_test,
                                                            sfp_rd.c swapped for the mutant); img_test's section 11 must exit non-zero
  sfp_daemon.c / sfp_dev.c mutants (the drain, the sample,  -> rebuilt into the sandbox binary (`make -n` of build/mips/sfp_i2c.sbx);
  the publication)                                            the sbx_diff scenarios named per mutant must report UNEXPECTED (rc 1)

A mutant 'caught' by a harness that fails anyway measures nothing: the UNMUTATED sources go through the same two paths first and
must pass (else BROKEN, rc 2). rc 0 = every mutant CAUGHT · 1 = one SURVIVED · 2 = BROKEN (a mutant's text is not in its source
exactly once, a mutant does not compile, the control fails, or a compile command cannot be read).

  rd_mutate.py --make-dir <omci-utils-ng> --mut-dir <scratch dir> --work <…/build/scratch/sfp_i2c_sandbox> --sandbox <sandbox_w472>
  (make test-sfp_i2c-rdmap-mutate; ~2 min, not part of `make test`, like the other -mutate targets)
"""
import argparse, os, re, subprocess, sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "tools"))
import mutlib  # noqa: E402

HERE = os.path.dirname(os.path.abspath(__file__))

RD_MUTANTS = [
    # name, old, new — each must make img_test fail
    ("bucket_edge", '{ "thresholds", 0, 96 }', '{ "thresholds", 0, 95 }'),
    ("seen_not_counted", "if (n) { m->b[k].drains_seen++; m->b[k].last_seen_s = now_s; }",
     "if (n) { m->b[k].last_seen_s = now_s; }"),
    ("failed_drain_valid", "if (rc != 0) { m->valid = false; return; }", "if (rc != 0) { return; }"),
    ("last_seen_never_null", 'if (s->drains_seen) put_u(&w, s->last_seen_s); else put(&w, "null");', "put_u(&w, s->last_seen_s);"),
    ("no_wrap", "t->d_busy = v.busy_ticks - t->prev_busy;",
     "t->d_busy = v.busy_ticks > t->prev_busy ? v.busy_ticks - t->prev_busy : 0;"),
    ("inconsistent_delta", "if (!v.consistent) { t->have_delta = false; return; }", "if (0) { t->have_delta = false; return; }"),
    ("permille_scale", "((u64)t->d_busy * 1000000ull) / den", "((u64)t->d_busy * 1000ull) / den"),
    ("not_present_as_present", 'else if (word_is(v, "not")) state = 0;', 'else if (word_is(v, "not")) state = 1;'),
    ("no_reload_baseline", "if (t->have_prev && v.txn >= t->prev_txn && now_ms > t->prev_ms) {",
     "if (t->have_prev && now_ms > t->prev_ms) {"),
    # #535: the engine's location
    ("engine_shared_ignored", 'if (lit(&v, ", shared with Linux CPU")) e.shared = true;', '(void)lit(&v, ", shared with Linux CPU");'),
    ("engine_unclosed_ok", "if (*v != ')') return -1;", "(void)0;"),
]
SBX_MUTANTS = [
    # name, source, old, new, sbx_diff scenarios (regex) that must report UNEXPECTED
    ("no_drain", "src/sfp_i2c/sfp_daemon.c", "\t\t\thost_reads_drain();                     /* W652 */\n",
     "\t\t\tif (0) host_reads_drain();\n", "^dm_start$"),
    ("drain_a0_only", "src/sfp_i2c/sfp_daemon.c", "\tfor (int m = 0; m < 2; m++) {\n\t\tu8 fl[256];\n\t\tint r = dev_rd_get(m, fl);",
     "\tfor (int m = 0; m < 1; m++) {\n\t\tu8 fl[256];\n\t\tint r = dev_rd_get(m, fl);", "^dm_start$"),
    ("drains_wr_get", "src/sfp_i2c/sfp_dev.c", "if (sio_ioctl(fd, SFP_NR_RD_GET, &c)) return -1;",
     "if (sio_ioctl(fd, SFP_NR_WR_GET, &c)) return -1;", "^dm_rd_map$"),
    ("not_published", "src/sfp_i2c/sfp_daemon.c", "n = w < end ? sfp_rd_fmt(w, (u32)(end - w), D.rd) : 0;", "n = 0;",
     "^dm_start$"),
    ("no_clock", "src/sfp_i2c/sfp_daemon.c", "sfp_rd_account(&D.rd[m], m, r, fl, any ? uptime_s() : 0);",
     "sfp_rd_account(&D.rd[m], m, r, fl, 0);", "^dm_rd_map$"),
    ("never_sampled", "src/sfp_i2c/sfp_daemon.c", "\tvpe1_sample();                                /* W652: <= once per publish (5 s idle), never per pass */\n",
     "\tif (0) vpe1_sample();\n", "^dm_vpe1_present$"),
    ("stats_path", "src/sfp_i2c/sfp_io_fake.c", 'io_read_file("/cfg/w472/state/vpe1_stats", buf, cap)',
     'io_read_file("/cfg/w472/state/vpe1_stat", buf, cap)', "^dm_vpe1_notpresent$"),
    ("engine_not_published", "src/sfp_i2c/sfp_daemon.c", "D.have_engine = n > 0 && sfp_engine_parse(buf, &D.engine) == 0;",
     "D.have_engine = false;", "^dm_vpe1_notpresent$"),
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

    rc = 0
    # ---- sfp_rd.c: host img_test
    t_rel, t_target = "src/sfp_i2c/sfp_rd.c", "build/host/sfp_img_test"
    t_base, err = compile_cmd(mk, t_target, t_rel)
    if not t_base:
        print("rd_mutate: BROKEN — cannot read the img_test compile command:\n" + (err or ""))
        return 2
    text = open(os.path.join(mk, t_rel)).read()
    ok, out = build(mk, t_base, t_rel, t_target, os.path.join(mk, t_rel), os.path.join(md, "control_img_test"))
    r0, o0 = run_quiet([os.path.join(md, "control_img_test")], mk) if ok else (-1, out)
    if not ok or r0:
        print("rd_mutate: BROKEN — the unmutated img_test does not build/pass (rc %s)\n%s" % (r0, o0[-800:]))
        return 2
    print("  %-24s img_test passes (the control)" % "unmutated sfp_rd.c")
    for name, old, new in RD_MUTANTS:
        if text.count(old) != 1:
            print("  BROKEN mutant %s: its text occurs %d times in sfp_rd.c" % (name, text.count(old)))
            rc = 2
            continue
        msrc, mbin = os.path.join(md, name + "_sfp_rd.c"), os.path.join(md, name + "_img_test")
        open(msrc, "w").write(text.replace(old, new))
        ok, out = build(mk, t_base, t_rel, t_target, msrc, mbin)
        if not ok:
            print("  BROKEN mutant %s: does not compile\n%s" % (name, out))
            rc = 2
            continue
        r, o = run_quiet([mbin], mk)
        fails = re.findall(r"^FAIL .*$", o, re.M)
        caught = r != 0 and fails
        print("  %-24s %s — img_test rc %d, %d failing checks%s" % (name, "CAUGHT" if caught else "SURVIVED", r, len(fails),
                                                                 (": " + fails[0][:110]) if fails else ""))
        if not caught:
            rc = rc or 1
    # ---- the daemon / device layer / sandbox seam: the sandbox binary
    target = "build/mips/sfp_i2c.sbx"
    bases = {}
    for src in sorted({m[1] for m in SBX_MUTANTS}):
        b, err = compile_cmd(mk, target, src)
        if not b:
            print("rd_mutate: BROKEN — cannot read the sbx compile command for %s:\n%s" % (src, err or ""))
            return 2
        bases[src] = b
    control = os.path.join(md, "control.sbx")
    src0 = SBX_MUTANTS[0][1]
    ok, out = build(mk, bases[src0], src0, target, os.path.join(mk, src0), control)
    if not ok:
        print("rd_mutate: BROKEN — the unmutated sbx does not build\n" + out)
        return 2
    only_all = "|".join(sorted({m[4] for m in SBX_MUTANTS}))
    r1, o1 = sbx(control, only_all)
    if r1:
        print("rd_mutate: BROKEN — the unmutated sbx fails its scenarios (sbx_diff rc %d)\n%s" % (r1, o1[-1200:]))
        return 2
    print("  %-24s sbx_diff (%s) passes (the control)" % ("unmutated sources", only_all))
    for name, src, old, new, only in SBX_MUTANTS:
        stext = open(os.path.join(mk, src)).read()
        if stext.count(old) != 1:
            print("  BROKEN mutant %s: its text occurs %d times in %s" % (name, stext.count(old), src))
            rc = 2
            continue
        msrc, mbin = os.path.join(md, name + "_" + os.path.basename(src)), os.path.join(md, name + ".sbx")
        open(msrc, "w").write(stext.replace(old, new))
        ok, out = build(mk, bases[src], src, target, msrc, mbin)
        if not ok:
            print("  BROKEN mutant %s: does not compile\n%s" % (name, out))
            rc = 2
            continue
        rs, os_ = sbx(mbin, only)
        caught = rs == 1                    # 1 = a scenario UNEXPECTED (its property failed); 2 = BROKEN, not a catch
        print("  %-24s %s — sbx_diff rc %d (required: %s)" % (name, "CAUGHT" if caught else "SURVIVED", rs, only))
        if not caught:
            rc = rc or 1
    print("rd_mutate: rc %d" % rc)
    return rc


if __name__ == "__main__":
    sys.exit(main())
