#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""fh_mutate.py — every rule of `omng flash_health` is load-bearing (TASKS #607 item 2): each MUTANT below (one needle of
src/flash_health replaced) must make its NAMED check FAIL; the unmutated copy must pass every check the mutants use first.

    fh_mutate.py --top <omci-utils-ng> --work <dir> --qemu Q

Each mutant: a copy of src/flash_health with ONE needle replaced (occurring exactly once, else BROKEN PROBE); from the copy the
host unit test, the MIPS sandbox program and the standalone MIPS program are rebuilt by the Makefile's own commands
(mutlib.rule_builder: build/host/fh_test, build/mips/flash_health.sbx, and that command without -DFH_SANDBOX); the named check
must then fail:
  unit  build/host fh_test (its "FAIL fh:<name>" lines)
  sbx   fh_sbx.py --only sbx against the mutant's sandbox build
  mips  fh_sbx.py --only mips against the mutant's real program
rc 0 every mutant caught · 1 a mutant survived / the control failed · 2 BROKEN PROBE.
The read-only and streaming guards are safety twins (write_sneaks_in → mips.readonly, no_read_cap → mips.streaming).
"""
import argparse, os, re, shutil, subprocess, sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "tools"))
import mutlib  # noqa: E402
import test_slots  # noqa: E402

# (name, file, needle, replacement, side unit|sbx|mips, the check that must FAIL)
MUTANTS = [
    ("reg_range", "fh_core.c", "if (e - v < 3 || e - v > 4 || v[0]", "if (e - v < 3 || v[0]", "unit", "fh:status.reg_range"),
    ("latch_swap", "fh_core.c", "*p = v[6] - '0';", "*p = v[14] - '0';", "unit", "fh:status.p_err"),
    ("ecc_never_supported", "fh_core.c", "s->ecc_seen = s->ecc_supported = true;", "s->ecc_seen = true;", "unit",
     "fh:status.spare.ecc"),
    ("ecc_not_required", "fh_core.c", "!s->latch_seen || !s->ecc_seen) return -1;", "!s->latch_seen) return -1;", "unit",
     "fh:status.no_ecc"),
    ("uid_odd", "fh_core.c", "if (n < 2 || n > 32 || n % 2 || n + 1 > cap) return -1;",
     "if (n < 2 || n > 32 || n + 1 > cap) return -1;", "unit", "fh:uid.odd"),
    ("uid_case", "fh_core.c", "hex[i] = (c >= 'A' && c <= 'F') ? (char)(c - 'A' + 'a') : c;", "hex[i] = c;", "unit",
     "fh:uid.128"),
    ("mount_type", "fh_core.c", 'fe[2] - f[2] == 7 && !strncmp(f[2], "debugfs", 7))', "1)", "unit", "fh:mounts.type"),
    ("ecc_min", "fh.h", "#define FH_ECC_MIN          0x000C0000u", "#define FH_ECC_MIN          0x000B0000u", "unit",
     "fh:plan.linux.range"),
    ("linux_name", "fh_core.c", 'if (str_eq(m[i].name, "linux") && m[i].offset >= 0) break;',
     'if (str_eq(m[i].name, "rootfs") && m[i].offset >= 0) break;', "unit", "fh:plan.linux.range"),
    ("part_order", "fh_core.c", "while (j > 0 && s->p[j - 1].idx > m[i].idx) {", "while (j > 0 && s->p[j - 1].idx < m[i].idx) {",
     "unit", "fh:plan.linux.parts"),
    ("no_mask", "fh_core.c", "u8 v = b[i] & FH_ECCSR_MASK;", "u8 v = b[i];", "unit", "fh:feed.runs"),
    ("events_any", "fh_core.c", "if (v & (FH_EECCD | FH_EECC)) {", "if (v) {", "unit", "fh:feed.events"),
    ("run_gap", "fh_core.c", "if (s->run_open && s->run_next == u && s->runs[s->nruns - 1].v == v) {",
     "if (s->run_open && s->runs[s->nruns - 1].v == v) {", "unit", "fh:feed.run_gap"),
    ("hard_is_1", "fh_core.c", "if (r->errors & FH_E_HARD) return 2;", "if (r->errors & FH_E_HARD) return 1;", "unit",
     "fh:exit.permission"),
    ("unsupported_is_0", "fh_core.c",
     "if (!r->st.part_known || !r->st.ecc_supported || !r->st.latch_supported || (r->errors & FH_E_SCAN_UNSUPPORTED)) return 1;",
     "if (!r->st.part_known) return 1;", "unit", "fh:exit.w25"),
    ("uid_hidden", "fh_core.c", 'key_str(sb, "unique_id", r->uid_read ? r->uid : NULL);', 'key_str(sb, "unique_id", NULL);',
     "unit", "fh:render.spare"),
    ("busy_not_hard", "fh.h", "FH_E_NO_LINUX | FH_E_SCAN_BUSY | FH_E_SCAN_READ", "FH_E_NO_LINUX | FH_E_SCAN_READ", "sbx",
     "sbx.busy_forever.rc"),
    ("no_busy_retry", "flash_health.c", "if (r != -EBUSY || tries >= FH_BUSY_RETRIES) return r;", "return r;", "sbx",
     "sbx.busy.rc"),
    ("eio_not_recorded", "flash_health.c", "\t\t\tfh_scan_unreadable(s, u);\n", "", "sbx", "sbx.spare_linux.scan"),
    ("eio_no_limit", "flash_health.c", "if (s->unreadable > FH_UNREADABLE_MAX) {", "if (0) {", "sbx", "sbx.eio_limit.rc"),
    ("short_silent", "flash_health.c", "\t\t\trun.errors |= FH_E_SCAN_SHORT;\n", "", "sbx", "sbx.ecc_short.rc"),
    ("debugfs_swapped", "flash_health.c", "fh_debugfs_mounted(mounts_buf) ? FH_E_NO_DOOR : FH_E_DEBUGFS_NOT_MOUNTED",
     "fh_debugfs_mounted(mounts_buf) ? FH_E_DEBUGFS_NOT_MOUNTED : FH_E_NO_DOOR", "sbx", "sbx.no_debugfs.reason"),
    ("no_mismatch", "flash_health.c",
     "else if (run.st.part_known && !str_eq(run.st.part, run.sysfs_part)) run.errors |= FH_E_PART_MISMATCH;", "", "sbx",
     "sbx.mismatch.rc"),
    ("scan_unsupported_ignored", "flash_health.c", "} else if (run.status_read && !run.st.ecc_supported) {", "} else if (0) {",
     "sbx", "sbx.w25_linux.unsupported"),
    ("no_read_cap", "flash_health.c", "u32 want = s->u1 - u < FH_READ_MAX ? s->u1 - u : FH_READ_MAX;", "u32 want = s->u1 - u;",
     "mips", "mips.streaming"),
    ("write_sneaks_in", "flash_health.c", "int fd = open(FH_ROOT FH_DIR \"/eccsr\", O_RDONLY |",
     "int fd = open(FH_ROOT FH_DIR \"/eccsr\", O_RDWR |", "mips", "mips.readonly"),
    # W1129: the Macronix c22018 lines and the sfdp file
    ("scur_unparsed", "fh_core.c", '} else if (kv_is(k, kn, "scur")) {', '} else if (kv_is(k, kn, "scurX")) {', "unit",
     "fh:mx.status.regs"),
    ("sfdp_present_is_absent", "fh_core.c", 'if (le - v == 7 && !strncmp(v, "present", 7)) s->sfdp = 1;',
     'if (le - v == 7 && !strncmp(v, "present", 7)) s->sfdp = 0;', "unit", "fh:mx.status.regs"),
    ("sfdp_no_signature", "fh_core.c", "if (b[0] != 'S' || b[1] != 'F' || b[2] != 'D' || b[3] != 'P') return 0;",
     "if (0) return 0;", "unit", "fh:sfdp.ff"),
    ("sfdp_table_past_bytes", "fh_core.c", "if (!d->dwords || d->ptr >= n || len > n - d->ptr) continue;",
     "if (!d->dwords || !len) continue;", "unit", "fh:sfdp.short"),
    ("sfdp_r112_bit", "fh_core.c", "s->r112 = (s8)!!(w1 & 1u << 16);", "s->r112 = (s8)!!(w1 & 1u << 17);", "unit",
     "fh:sfdp.35e.fields"),
    ("sfdp_qer_bits", "fh_core.c", "s->qer = (s32)(le32_at(t + 56) >> 20 & 7);", "s->qer = (s32)(le32_at(t + 56) >> 21 & 7);",
     "unit", "fh:sfdp.45g.fields"),
    ("match_ignores_suspend", "fh_core.c", "s->r444 == MX_SFDP[i].r444 && s->mx_suspend == MX_SFDP[i].susp)",
     "s->r444 == MX_SFDP[i].r444)", "unit", "fh:sfdp.unpublished"),
    ("sfdp_not_rendered", "fh_core.c", "if (r->sfdp_read) render_sfdp(sb, r);", "if (0) render_sfdp(sb, r);", "unit",
     "fh:mx.render"),
    ("sfdp_mismatch_ignored", "flash_health.c",
     "if (run.sfdp.signature != (run.st.sfdp == 1)) run.errors |= FH_E_SFDP_MISMATCH;", "", "sbx", "sbx.mx_mismatch.rc"),
    ("sfdp_never_read", "flash_health.c", "if (run.st.sfdp >= 0) {", "if (0) {", "sbx", "sbx.mx.sfdp"),
    ("sfdp_no_busy_retry", "flash_health.c", "r = read_retry(read_sfdp, sfdp_buf, sizeof sfdp_buf);",
     "r = read_sfdp(sfdp_buf, sizeof sfdp_buf);", "sbx", "sbx.mx_sfdp_busy.rc"),
    ("sfdp_short_accepted", "flash_health.c", "\t\t\tif (r >= 8) {", "\t\t\tif (r >= 0) {", "sbx", "sbx.mx_sfdp_short.err"),
    ("sfdp_busy_not_hard", "fh.h", "FH_E_SCAN_REFUSED | FH_E_SFDP_BUSY |", "FH_E_SCAN_REFUSED |", "sbx",
     "sbx.mx_sfdp_busy_forever.rc"),
    # W1434 ZC: a part the door does not know (the GD25Q64, 8 MiB): spi-nor's SFDP copy, the chip's end, nothing claimed
    ("plan_whole_window", "fh_core.c", "if (end > FH_ECC_MIN) units_of(FH_ECC_MIN, end, &s->u0, &s->u1);", "(void)end;",
     "unit", "fh:gd.plan.all"),
    ("density_in_bits", "fh_core.c", ": ((u64)w2 + 1) / 8;", ": ((u64)w2 + 1);", "unit", "fh:gd.sfdp.fields"),
    ("qer_reserved_is_none", "fh_core.c", '{"sr2", 1, true}, {"sr2", 1, true},', '{NULL, -1, false}, {NULL, -1, false},',
     "unit", "fh:gd.sfdp.qe"),
    ("qe_from_door_sr2", "fh_core.c", 'str_eq(f->qe_reg, "sr2") && door_sr2_is_35h(st->jedec)', 'str_eq(f->qe_reg, "sr2")', "unit",
     "fh:qe_set.sr2_not_35h"),
    ("match_any_maker", "fh_core.c", "if (!fh_jedec_mx(jedec)) s->match = NULL;", "(void)jedec;", "unit", "fh:gd.for_part"),
    ("unknown_regs_blank", "fh_core.c",
     'sb_puts(sb, "  registers       : not read (the kernel\'s health door does not know this part)\\n");',
     'sb_puts(sb, "  registers       :\\n");', "unit", "fh:gd.text"),
    ("macronix_words_any_maker", "fh_core.c", 'else if (fh_jedec_mx(st->jedec)) sb_puts(sb, "; no published Macronix table");',
     'else sb_puts(sb, "; no published Macronix table");', "unit", "fh:gd.text"),
    ("nor_sfdp_never_read", "flash_health.c", "if (!run.st.part_known && run.st.sfdp < 0) {", "if (0) {", "sbx", "sbx.gd.sfdp"),
    ("nor_sfdp_for_every_part", "flash_health.c", "if (!run.st.part_known && run.st.sfdp < 0) {", "if (run.st.sfdp < 0) {",
     "sbx", "sbx.w25_nor_sfdp.same"),
    ("nor_sfdp_short_accepted", "flash_health.c", "if (nr >= 8) {", "if (nr >= 0) {", "sbx", "sbx.gd_sfdp_short.err"),
    ("nor_listing_dir_lost", "flash_health.c", "strlcpy(nor_dir, d, sizeof nor_dir);", "", "sbx", "sbx.gd_listing"),
    ("nor_source_named_door", "flash_health.c", 'run.sfdp_source = "spi-nor";', 'run.sfdp_source = "door";', "sbx",
     "sbx.gd.sfdp"),
]


def run_side(a, side, host, sbx, real, work):
    """(rc, [failed check names])"""
    if side == "unit":
        p = subprocess.run([host], capture_output=True, text=True, timeout=300)
        return p.returncode, re.findall(r"^FAIL (\S+)", p.stderr, re.M)
    cmd = [sys.executable, os.path.join(a.top, "src/flash_health/test/fh_sbx.py"), "--sbx", sbx, "--mips", real, "--qemu",
           a.qemu, "--work", work, "--only", side]
    p = subprocess.run(cmd, capture_output=True, text=True, timeout=1200)
    return p.returncode, re.findall(r"^FAIL (\S+)", p.stdout, re.M)


def one(a, m):
    name, fn, needle, repl, side, want = m
    d = os.path.join(a.work, name)
    src = os.path.join(d, "src")
    shutil.copytree(os.path.join(a.top, "src/flash_health"), src, ignore=shutil.ignore_patterns("__pycache__"))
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
    rc, fails = run_side(a, side, host, sbx, real, os.path.join(d, "t"))
    return (name, "caught" if want in fails else "survived", "rc %d fails %s" % (rc, fails[:6]))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--top", required=True)
    ap.add_argument("--work", required=True)
    ap.add_argument("--qemu", required=True)
    a = ap.parse_args()
    try:
        a.build = mutlib.rule_builder(a.top, "src/flash_health", [
            ("build/host/fh_test", "src/flash_health/fh_core.c", "fh_test", None),
            ("build/mips/flash_health.sbx", "src/flash_health/flash_health.c", "flash_health.sbx", None),
            ("build/mips/flash_health.sbx", "src/flash_health/flash_health.c", "flash_health", "-DFH_SANDBOX")])
    except mutlib.Broken as e:
        print("fh_mutate: BROKEN PROBE: %s" % e)
        return 2
    a.work = os.path.abspath(a.work)
    if os.path.isdir(a.work):
        shutil.rmtree(a.work)
    os.makedirs(a.work)
    if not shutil.which(a.qemu):
        print("fh_mutate: BROKEN PROBE: qemu %s not found" % a.qemu)
        return 2
    ctl = os.path.join(a.work, "_control")
    shutil.copytree(os.path.join(a.top, "src/flash_health"), os.path.join(ctl, "src"),
                    ignore=shutil.ignore_patterns("__pycache__"))
    try:
        bins = a.build(os.path.join(ctl, "src"), os.path.join(ctl, "bin"))
    except mutlib.Broken as e:
        print("fh_mutate: BROKEN PROBE: the control does not build: %s" % e)
        return 2
    wanted = {}
    for m in MUTANTS:
        wanted.setdefault(m[4], set()).add(m[5])
    for side in sorted(wanted):
        rc, fails = run_side(a, side, *bins, os.path.join(ctl, "t." + side))
        if rc != 0 or fails:
            print("fh_mutate: BROKEN PROBE: the unmutated control fails side %s: rc %d %s" % (side, rc, fails))
            return 2
    res = test_slots.pmap(lambda m: one(a, m), MUTANTS, rss_mb=300, label="fh_mut")
    bad = broken = 0
    for name, verdict, detail in res:
        print("%-9s %-26s %s" % (verdict.upper(), name, detail))
        if verdict in ("broken", "nobuild"):
            broken += 1
        elif verdict != "caught":
            bad += 1
    print("fh_mutate: %d mutants, %d caught, %d survived, %d broken" % (len(res), len(res) - bad - broken, bad, broken))
    return 2 if broken else (1 if bad else 0)


if __name__ == "__main__":
    sys.exit(main())
