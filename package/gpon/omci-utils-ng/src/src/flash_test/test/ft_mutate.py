#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""ft_mutate.py — every rule of `omng flash_test` is load-bearing (W840, TASKS #638 step 5): each MUTANT below (one needle of
src/flash_test replaced) must make its NAMED check FAIL; the unmutated copy must pass every check the mutants use first.

    ft_mutate.py --top <omci-utils-ng> --work <dir> --host-cc "<cc + flags + includes>" --pure "<lib/ PURE sources>"
                 --mips-cc "<cc + sandbox flags + includes + link flags>" --mips-lib <libng.a> --qemu Q

Each mutant: a copy of src/flash_test with ONE needle replaced (occurring exactly once, else BROKEN PROBE); the host unit test
and the MIPS sandbox are rebuilt from it; the named check must then fail:
  unit           build/host ft_test (its "FAIL ft:<name>" lines)
  <group>.<n>    ft_sbx.py --only <group> against the mutant's sandbox (cut runs every 8th operation here; the full sweep is
                 test-flash_test's)
The refusal rules each have their own mutant (booted, the start setting — both halves, in src/common/omng_flash_refuse.h, copied
in beside the tool like omng_flashbad.h —, mtd0, mtd1, window, RAM boot, no mtdparts, the three-way running-slot check, the running
slot valid, retired, env, busy) and one SAFETY TWIN removes all three range rules at once: the sandbox must
then see the flash outside the slot change. rc 0 every mutant caught · 1 a mutant survived / the control failed · 2 BROKEN PROBE.
"""
import argparse, os, re, shutil, subprocess, sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "tools"))
import test_slots  # noqa: E402

RANGES = ("\t\t\t\tif (lo < FT_MTD0_END) t->refuse |= OMNG_FR_MTD0;\n"
          "\t\t\t\tif (lo < FT_MTD1_END && hi > FT_MTD0_END) t->refuse |= OMNG_FR_MTD1;\n"
          "\t\t\t\t/* W950: the slot as U-Boot's table on the command line places it (the boundary may have moved) */\n"
          "\t\t\t\tbool win = bnd > FT_SLOT0_OFF && bnd < FT_FLASH_END &&\n"
          "\t\t\t\t\t   ((s == 0 && lo == FT_SLOT0_OFF && m->size == bnd - FT_SLOT0_OFF) ||\n"
          "\t\t\t\t\t    (s == 1 && lo == bnd && m->size == FT_FLASH_END - bnd));\n"
          "\t\t\t\tif (!win || m->erasesize != FT_BLOCK) t->refuse |= OMNG_FR_WINDOW;\n")
# the shared headers whose rules are the tool's: copied in beside it so a mutant can change them
SHARED = ("omng_flashbad.h", "omng_flash_refuse.h")
# (name, file, needle, replacement, the check that must FAIL: "unit:<ft:name>" or "<group>.<name>")
MUTANTS = [
    # ---- the refusal rules
    ("no_booted", "ft_core.c", "if (s == t->booted) t->refuse |= OMNG_FR_BOOTED;", "", "refuse.booted"),
    ("no_booted_unit", "ft_core.c", "if (s == t->booted) t->refuse |= OMNG_FR_BOOTED;", "", "unit:ft:decide.booted"),
    ("no_start_rule", "ft_core.c", "\tt->refuse |= omng_fr_start(f->env_read, f->committed, s, false);\n", "",
     "refuse.starts_target"),
    ("starts_target_off", "omng_flash_refuse.h", "(committed == target ? OMNG_FR_STARTS_TARGET : 0)", "0", "refuse.starts_target"),
    ("start_unset_ok", "omng_flash_refuse.h", "\tif (committed != 0 && committed != 1) return OMNG_FR_START_UNSET;\n", "",
     "refuse.start_unset"),
    ("no_mtd0", "ft_core.c", "if (lo < FT_MTD0_END) t->refuse |= OMNG_FR_MTD0;", "", "refuse.mtd0"),
    ("no_mtd1", "ft_core.c", "if (lo < FT_MTD1_END && hi > FT_MTD0_END) t->refuse |= OMNG_FR_MTD1;", "(void)hi;", "refuse.mtd1"),
    ("mtd1_edge", "ft_core.c", "if (lo < FT_MTD1_END && hi > FT_MTD0_END)", "if (lo < FT_MTD0_END && hi > FT_MTD0_END)",
     "unit:ft:decide.mtd1_inside"),
    ("no_window", "ft_core.c", "if (!win || m->erasesize != FT_BLOCK) t->refuse |= OMNG_FR_WINDOW;", "(void)win;", "refuse.window"),
    ("no_erasesize", "ft_core.c", "if (!win || m->erasesize != FT_BLOCK)", "if (!win)", "unit:ft:decide.erasesize"),
    ("no_ranges_at_all", "ft_core.c", RANGES, "\t\t\t\t(void)hi;\n", "refuse.mtd0"),
    ("no_ram_boot", "ft_core.c", "if (!f->mounts_read || !f->root_flash) t->refuse |= OMNG_FR_RAM_BOOT;", "", "refuse.ram_boot"),
    ("no_cmdline_rule", "ft_core.c", "if (b_cmd < 0) t->refuse |= OMNG_FR_NO_CMDLINE;", "", "refuse.no_mtdparts"),
    ("trust_linux_name", "ft_core.c", "b_cmd != b_lin || b_lin != b_name", "b_lin != b_name", "refuse.running_unknown"),
    ("no_running_valid", "ft_core.c",
     "\tt->refuse |= omng_fr_running_valid(f->env_read, t->booted, t->booted >= 0 ? f->valid[t->booted] : -1);\n", "",
     "refuse.running_invalid"),
    ("running_valid_ignored", "omng_flash_refuse.h", "env_read && (running == 0 || running == 1) && valid != 1", "false",
     "refuse.running_invalid"),
    ("no_retired", "ft_core.c", "if ((s == 0 || s == 1) && f->flash_bad_present && ft_bad_names(f->flash_bad, s))", "if (0)",
     "refuse.retired"),
    ("no_env_rule", "ft_core.c", "if (!f->env_read) t->refuse |= OMNG_FR_ENV;", "", "refuse.env"),
    ("no_busy", "flash_test.c", "if (g_lockfd < 0 || flock(g_lockfd, LOCK_EX | LOCK_NB) < 0) R.t.refuse |= OMNG_FR_BUSY;",
     "if (g_lockfd < 0) R.t.refuse |= OMNG_FR_BUSY;", "refuse.busy"),
    ("bad_names_loose", "omng_flashbad.h", "p[5] == (char)('0' + s) &&\n\t       (e - p == 6 || p[6] == ':')", "p[5] == (char)('0' + s)",
     "unit:ft:bad.strict"),
    # ---- the order and the engine
    ("no_invalidate", "ft_core.c", "if (o->env_set(o->ctx, names, vals, 1, r->env_why, sizeof r->env_why)) {",
     "(void)names; (void)vals; if (0) {",
     "cut.slot_invalid"),
    ("no_invalidate_unit", "ft_core.c", "if (o->env_set(o->ctx, names, vals, 1, r->env_why, sizeof r->env_why)) {",
     "(void)names; (void)vals; if (0) {", "unit:ft:engine.invalidate_first"),
    ("invalidate_failure_ignored", "ft_core.c", "\t\t\tr->errors |= FT_E_ENV_INVALIDATE;\n\t\t\tr->state = FT_S_FAILED;\n"
     "\t\t\tr->ms = o->now_ms(o->ctx) - r->t0_ms;\n\t\t\treturn r->state;\n", "", "fault.env_invalidate"),
    ("program_twice", "ft_core.c", "int e = o->program(o->ctx, k * FT_BLOCK, buf, FT_BLOCK);",
     "int e = o->program(o->ctx, k * FT_BLOCK, buf, FT_BLOCK); o->program(o->ctx, k * FT_BLOCK, buf, FT_BLOCK);",
     "run.doc"),
    ("program_over_unblank", "ft_core.c", "\t\tif (skip[k]) continue;                         /* never program", "\t\t/* never program",
     "unit:ft:engine.erase_fail.once"),
    ("no_verify", "ft_core.c", "if (s1 || s0) {", "if (0) {", "fault.stuck1.rc"),
    ("no_blank_check", "ft_core.c", "if (zeros) {", "if (0) {", "fault.stuck0.rc"),
    ("no_ecc", "ft_core.c", "if (v & 0x06) {", "if (0) {", "fault.ecc.rc"),
    ("no_latch", "ft_core.c", "if (l == 1) b->flags |= FT_B_LATCH;", "if (l == 1) (void)b;", "fault.latch.rc"),
    ("erase_rc_ignored", "ft_core.c", "\t\t\tb->flags |= FT_B_ERASE_FAIL;\n", "", "fault.erase_fail.blocks"),
    ("prog_rc_ignored", "ft_core.c", "if (e < 0) b->flags |= FT_B_PROG_FAIL;", "(void)e;", "fault.prog_fail.blocks"),
    # (a read failure is flagged in the blank check AND the verify: either alone catches the fault, so the mutant takes the
    # flag out of the failing set)
    ("read_not_failing", "ft.h", "#define FT_B_FAILING      0x007fu", "#define FT_B_FAILING      0x005fu", "fault.read_fail.rc"),
    ("no_retire", "ft_core.c", "\tretire(r, o);\n\tr->phase = FT_PH_END;", "\t(void)retire;\n\tr->phase = FT_PH_END;", "fault.erase_fail.retired"),
    ("retire_revalidates", "ft_core.c", "*vals[2] = { \"0\", r->flash_bad_new };", "*vals[2] = { \"1\", r->flash_bad_new };",
     "fault.erase_fail.env_delta"),
    ("no_final_erase", "ft_core.c", "r->passes = r->npat + 1;", "r->passes = r->npat;", "run.slot_erased"),
    ("pass_on_failure", "ft_core.c", "return ft_failing_blocks(r, list, 1) ? 1 : 0;", "(void)list;\n\treturn 0;", "fault.erase_fail.rc"),
    ("slow_fails", "ft.h", "#define FT_B_FAILING      0x007fu", "#define FT_B_FAILING      0x067fu", "fault.slow"),
    ("status_never_died", "flash_test.c", "return says_running && !held ? 5 : 0;", "(void)says_running;\n\treturn 0;", "cut.status_died"),
    # W950: the single-slot layout is refused by name, and the window follows the command line's boundary
    ("single_not_refused", "ft_core.c", "t->refuse |= OMNG_FR_SINGLE | (f->env_read ? 0 : OMNG_FR_ENV);", "(void)0;", "unit:ft:decide.single"),
    ("window_fixed_factory", "ft_core.c", "(s == 1 && lo == bnd && m->size == FT_FLASH_END - bnd)",
     "(s == 1 && lo == FT_SLOT1_OFF && m->size == 0x00800000u)", "unit:ft:decide.moved"),   # (the factory image1: 8 MiB)
    ("w25_claims_ecc", "ft_core.c", "\tif (!r->caps.ecc) {\n\t\tomng_json_str(sb, \"weak_cells\");",
     "\tif (0) {\n\t\tomng_json_str(sb, \"weak_cells\");", "fault.w25q128.blind"),
]


def cc_for(cc, src):
    return cc.replace("-Isrc/flash_test", "-I" + src)


def build(a, src, out):
    os.makedirs(out, exist_ok=True)
    host, sbx = os.path.join(out, "ft_test"), os.path.join(out, "flash_test.sbx")
    cmds = [
        "%s -I%s -o %s %s/test/ft_test.c %s/ft_core.c src/common/omng_status.c %s" % (cc_for(a.host_cc, src), src, host, src,
                                                                                     src, a.pure),
        "%s -I%s -o %s %s/flash_test.c %s/ft_core.c src/flash_health/fh_core.c src/common/omng_status.c src/common/omng_env.c %s"
        % (cc_for(a.mips_cc, src), src, sbx, src, src, a.mips_lib),
    ]
    for c in cmds:
        p = subprocess.run(c, shell=True, cwd=a.top, capture_output=True, text=True)
        if p.returncode:
            raise RuntimeError(p.stderr[-600:])
    return host, sbx


def run_check(a, want, host, sbx, work):
    """(rc, [failed check names]) for the side the wanted check lives on"""
    if want.startswith("unit:"):
        p = subprocess.run([host], capture_output=True, text=True, timeout=600)
        return p.returncode, ["unit:" + n for n in re.findall(r"^FAIL (\S+)", p.stderr, re.M)]
    group = want.split(".")[0]
    cmd = [sys.executable, os.path.join(a.top, "src/flash_test/test/ft_sbx.py"), "--sbx", sbx, "--qemu", a.qemu, "--work", work,
           "--only", group, "--cut-stride", "8"]
    p = subprocess.run(cmd, capture_output=True, text=True, timeout=1800)
    return p.returncode, re.findall(r"^FAIL (\S+)", p.stdout, re.M)


def one(a, m):
    name, fn, needle, repl, want = m
    d = os.path.join(a.work, name)
    src = os.path.join(d, "src")
    shutil.copytree(os.path.join(a.top, "src/flash_test"), src, ignore=shutil.ignore_patterns("__pycache__"))
    for h in SHARED:
        shutil.copy(os.path.join(a.top, "src/common", h), src)           # found before src/common: "" include, same dir
    path = os.path.join(src, fn)
    text = open(path).read()
    n = text.count(needle)
    if n != 1:
        return (name, "broken", "needle occurs %d times" % n)
    open(path, "w").write(text.replace(needle, repl))
    try:
        host, sbx = build(a, src, os.path.join(d, "bin"))
    except RuntimeError as e:
        return (name, "nobuild", str(e))
    rc, fails = run_check(a, want, host, sbx, os.path.join(d, "t"))
    shutil.rmtree(os.path.join(d, "t"), ignore_errors=True)
    return (name, "caught" if want in fails else "survived", "wants %s; rc %d fails %s" % (want, rc, fails[:6]))


def main():
    ap = argparse.ArgumentParser()
    for k in ("--top", "--work", "--host-cc", "--pure", "--mips-cc", "--mips-lib", "--qemu"):
        ap.add_argument(k, required=True)
    a = ap.parse_args()
    a.work = os.path.abspath(a.work)
    if os.path.isdir(a.work):
        shutil.rmtree(a.work)
    os.makedirs(a.work)
    if not shutil.which(a.qemu):
        print("ft_mutate: BROKEN PROBE: qemu %s not found" % a.qemu)
        return 2
    ctl = os.path.join(a.work, "_control")
    shutil.copytree(os.path.join(a.top, "src/flash_test"), os.path.join(ctl, "src"), ignore=shutil.ignore_patterns("__pycache__"))
    for h in SHARED:
        shutil.copy(os.path.join(a.top, "src/common", h), os.path.join(ctl, "src"))
    try:
        bins = build(a, os.path.join(ctl, "src"), os.path.join(ctl, "bin"))
    except RuntimeError as e:
        print("ft_mutate: BROKEN PROBE: the control does not build: %s" % e)
        return 2
    sides = sorted({("unit:" if m[4].startswith("unit:") else m[4].split(".")[0]) for m in MUTANTS})
    for side in sides:
        want = "unit:x" if side == "unit:" else side + ".x"
        rc, fails = run_check(a, want, *bins, os.path.join(ctl, "t." + side.rstrip(":")))
        if rc != 0 or fails:
            print("ft_mutate: BROKEN PROBE: the unmutated control fails %s: rc %d %s" % (side, rc, fails))
            return 2
    res = test_slots.pmap(lambda m: one(a, m), MUTANTS, rss_mb=300, label="ft_mut")
    bad = broken = 0
    for name, verdict, detail in res:
        print("%-9s %-28s %s" % (verdict.upper(), name, detail))
        if verdict in ("broken", "nobuild"):
            broken += 1
        elif verdict != "caught":
            bad += 1
    print("ft_mutate: %d mutants, %d caught, %d survived, %d broken" % (len(res), len(res) - bad - broken, bad, broken))
    return 2 if broken else (1 if bad else 0)


if __name__ == "__main__":
    sys.exit(main())
