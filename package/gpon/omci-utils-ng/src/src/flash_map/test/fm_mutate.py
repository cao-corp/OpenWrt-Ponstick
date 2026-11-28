#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""fm_mutate.py — every safety rule of `omng flash_map` is load-bearing (W950): each MUTANT below (one needle of src/flash_map
replaced) must make its NAMED check FAIL; the unmutated control must pass every check the mutants use first.

    fm_mutate.py --top <omci-utils-ng> --work <dir> --host-cc "<cc + flags + includes>" --pure "<lib/ PURE sources>"
                 --mips-cc "<cc + sandbox flags + includes + link flags>" --mips-lib <libng.a> --qemu Q
                 [--ft-sbx <flash_test.sbx>] [--spare-env <mtd1 dump>]

Each mutant: a copy of src/flash_map with ONE needle replaced (occurring exactly once, else BROKEN PROBE); the host unit test and
the MIPS sandbox are rebuilt from it; the named check (fnmatch pattern) must then fail:
  unit:<fm:name>   build/host fm_test (its "FAIL fm:<name>" lines)
  <group>.<name>   fm_sbx.py --only <group> against the mutant's sandbox (cuts every 7th operation here; the full sweep is
                   test-flash_map's)
rc 0 every mutant caught · 1 a mutant survived / the control failed · 2 BROKEN PROBE.
"""
import argparse, fnmatch, os, re, shutil, subprocess, sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "tools"))
import test_slots  # noqa: E402

# (name, file, needle, replacement, the check that must FAIL)
MUTANTS = [
    # ---- the layout grammar: a variable outside its form is "not supported", never a guess
    ("kernel1_offs_unchecked", "fm_core.c", "if (hex0x(G(\"kernel1_offs\"), &k1) || k1 != b) BAD(\"kernel1_offs\");", "(void)k1;",
     "unit:fm:layout.bad.kernel1_offs.*"),
    ("image1_addr_unchecked", "fm_core.c", "if (hex0x(G(\"image1_addr\"), &ad1) || ad1 != FM_ADDR_BASE + b) BAD(\"image1_addr\");", "(void)ad1;",
     "unit:fm:layout.bad.image1_addr.*"),
    ("single_half_aliased", "fm_core.c", "if (hex0x(G(\"kernel1_offs\"), &k1) || k1 != FM_SLOT0_OFF) BAD(\"kernel1_offs\");", "",
     "unit:fm:compose.single_half"),
    ("select_unchecked", "fm_core.c", "\t\tBAD(\"select_image\");", "\t\t(void)0;", "unit:fm:layout.bad.select_image.*"),
    ("boot_template_unchecked", "fm_core.c", "if (cu_parse_boot(G(bi[s]), s, NULL) < 0) BAD(bi[s]);", "(void)bi;", "unit:fm:layout.bad.boot_image*"),
    # ---- the decisions
    ("copy_no_start_rule", "fm_core.c", "\tr |= omng_fr_start(f->env_read, f->committed, t, false);\n", "",
     "copy.refuse.starts_target"),
    ("copy_start_unset_ok", "fm_core.c", "\tr |= omng_fr_start(f->env_read, f->committed, t, false);\n",
     "\tif (f->committed == 0 || f->committed == 1) r |= omng_fr_start(f->env_read, f->committed, t, false);\n",
     "copy.refuse.start_unset"),
    ("layout_no_start_rule", "fm_core.c", "\treturn r | omng_fr_start(f->env_read, f->committed, -1, true);", "\treturn r;",
     "layout.refuse.start_not_image0"),
    ("running_valid_unchecked", "fm_core.c", "\tr |= omng_fr_running_valid(f->env_read, run, run >= 0 ? f->valid[run] : -1);\n", "",
     "unit:fm:copy.running_invalid"),
    ("copy_no_retired", "fm_core.c", "if (f->flash_bad[t]) r |= OMNG_FR_RETIRED;", "", "copy.refuse.retired"),
    ("copy_fit_ignores_settings", "fm_core.c", "!fm_overlay_fits(alen, tsize - f->span)", "!fm_overlay_fits(0, tsize - f->span)",
     "unit:fm:copy.settings_blocks"),
    # ---- the settings room (W1039, W1034 F2): what the restore needs, at run, at start 1, at start 2
    ("room_no_extract", "fm_core.c", " + (u32)(((u64)alen * FM_RESTORE_FACTOR + FM_BLOCK - 1) / FM_BLOCK);", ";",
     "unit:fm:room.large"),
    ("room_no_reserve", "fm_core.c", "\tu32 n = fm_jffs2_resv_blocks(blocks);", "\tu32 n = 0;", "unit:fm:room.large"),
    ("shrink_room_ignored", "fm_core.c", "\t\tif (*op == FM_OP_SHRINK && s0 >= f->span && !fm_overlay_fits(alen, (u32)(s0 - f->span))) r |= OMNG_FR_NO_FIT;",
     "", "room.refused"),
    ("preinit_room_unchecked", "flash_map.c",
     "if (F.span && (F.span > b - FM_SLOT0_OFF || !fm_overlay_fits(len, b - FM_SLOT0_OFF - F.span))) {", "if (0) {",
     "room.old_marker_withdrawn"),
    ("phase2_room_unchecked", "flash_map.c", "\telse if (!fm_overlay_fits(len, b - re)) {", "\telse if (0) {", "room.p2_defaults"),
    # both start-2 bounds out at once (the loop's own bound is reached only without the room check): the twin
    ("phase2_past_end", "flash_map.c",
     (("\telse if (!fm_overlay_fits(len, b - re)) {", "\telse if (0) {"),
      ("for (u32 o = 0; o < jlen && re + o < b; o += FM_BLOCK)", "for (u32 o = 0; o < jlen; o += FM_BLOCK)")),
     None, "room.p2_not_past_end"),
    ("p2_prog_retries", "flash_map.c", "phase2_give_up(re, \"writing the settings failed\");", "say(LOG_ERR, \"x\");",
     "room.p2_prog_gives_up"),
    ("p2_erase_retries", "flash_map.c", "phase2_give_up(re, \"erasing the settings partition failed\");", "say(LOG_ERR, \"x\");",
     "room.p2_erase_gives_up"),
    ("p1_env_retries", "flash_map.c", "\t\t\twithdraw(why);", "\t\t\t(void)why;", "room.p1_env_withdrawn"),
    ("withdraw_keeps_file", "flash_map.c", "\toverlay_file_remove();\n\tif (env_one", "\t(void)overlay_file_remove;\n\tif (env_one",
     "room.withdrawn_file_removed"),
    ("runtime_fail_keeps_file", "flash_map.c", "\t\t\tlayout_file_remove();\n\t\t\treturn -1;\n\t\t}", "\t\t\treturn -1;\n\t\t}",
     "room.runtime_env_fail_no_file"),
    ("copy_single_allowed", "fm_core.c", "\t\tr |= OMNG_FR_SINGLE;\n\t\t*target = -1;\n\t\treturn r;", "\t\t*target = 1;", "copy.refuse.single"),
    ("no_pending_rule", "fm_core.c", "if (f->marker || f->reset_marker) r |= OMNG_FR_PENDING;", "", "copy.refuse.pending"),
    ("no_table_rule", "fm_core.c", "else if (run >= 0 && !table_is_layout(f, run)) r |= OMNG_FR_TABLE;",
     "else if (run >= 0 && !table_is_layout(f, run) && 0) r |= OMNG_FR_TABLE;", "layout.refuse.restart_needed"),
    ("layout_from_image1", "fm_core.c", "if (f->running != 0) r |= OMNG_FR_NOT_IMAGE0;", "", "layout.refuse.not_image0"),
    ("layout_fit_off", "fm_core.c", "if (s0 < need || s1 < need) r |= OMNG_FR_NO_FIT;", "", "layout.refuse.no_fit"),
    ("busy_ignored", "fm_core.c", "if (f->ft_busy || f->job_busy) r |= OMNG_FR_BUSY;", "", "copy.refuse.busy.*"),
    # ---- the order of the writes (power-cut safety)
    ("copy_no_invalidate", "flash_map.c", "\tif (F.valid[t] != 0 && env_one(vn, \"0\")) return -1;", "\t(void)vn;",
     "copy.cut*.valid_means_copied"),
    ("copy_validate_early", "flash_map.c", "\t/* 2. erase the whole slot, each block proven blank */",
     "\t{ const char *n0[1] = { vn }, *v0[1] = { \"1\" }; env_write(n0, v0, 1, false, -1, false); }\n\t/* 2. */", "copy.cut*.valid_means_copied"),
    ("copy_no_verify", "flash_map.c", "if (!str_eq(J.sha_src, J.sha_dst)) {", "if (0) {", "copy.disturb"),
    ("copy_no_readback", "flash_map.c", "\treturn memcmp(b, blk_b, n) ? -EIO : 0;", "\treturn 0;", "copy.stuck"),
    ("grow_no_erase", "flash_map.c", "\t\tif (erase_blank(o)) { set_err(\"erasing the block at 0x%x failed\", o); return -1; }",
     "\t\t(void)o;", "layout.grow.erased"),
    ("grow_no_invalidate", "flash_map.c", "\tif (F.valid[1] != 0 && env_one(\"image1_is_valid\", \"0\")) return -1;", "",
     "layout.grow.env"),
    # the single conversion's flags BEFORE its layout, each its own transaction: a cut between leaves image1 valid with
    # kernel1_offs still at the erased old image1 — the boot-once mailbox then starts nothing
    ("layout_flags_first", "flash_map.c", "\tif (env_write(names, values, (u32)n, true, single ? 1 : -1, single)) return -1;",
     "\tfor (int q = n - 1; q >= 0; q--) if (env_write(&names[q], &values[q], 1, false, -1, false)) return -1;",
     "layout.single.cut*.boots.1"),
    ("single_no_mirror", "flash_map.c", "names[n] = \"image1_is_valid\", values[n++] = F.valid[0] == 1 ? \"1\" : \"0\";", "",
     "layout.single.env"),
    ("shrink_no_stash", "flash_map.c", "if (stash_place(b, F.lay.b, fm_stash_count(len), at) || stash_write(at, len, crc, b)) {",
     "if (0 && (stash_place(b, F.lay.b, fm_stash_count(len), at) || stash_write(at, len, crc, b))) {", "layout.shrink.settings_restored"),
    ("stash_anywhere", "flash_map.c", "(!fl_read(o, blk_a, FM_BLOCK) && fm_block_clean(blk_a, FM_BLOCK))", "true",
     "layout.shrink_single.stash_in_clean_blocks"),
    # phase 2 on a start that does not run the new table: both guards (the table, rootfs_data's end) out at once — the twin
    ("phase2_unguarded", "flash_map.c",
     (("if (F.lay.kind != FM_L_TWO || F.lay.b != b || (fm_refusals_common(&F) & OMNG_FR_TABLE)) {",
       "if (F.lay.kind != FM_L_TWO || F.lay.b != b) {"),
      ("if (rd < 0 || F.m[rd].offset < 0 || (u64)F.m[rd].offset + F.m[rd].size != b) {", "if (rd < 0 || F.m[rd].offset < 0) {")),
     None, "layout.shrink.phase2_old_table"),
    ("missing_archive_kept", "flash_map.c", "\t\t\t\twithdraw(\"the settings backup for the flash layout change was not found\");",
     "\t\t\t\tsay(LOG_ERR, \"x\");", "layout.shrink.missing_withdrawn"),
    # ---- W969 S6: preinit writes the env on a read-only /etc — no write-through of the unit snapshot there (no false warning)
    ("preinit_snapshot_write", "flash_map.c", "\tomng_unitsnap_path = NULL;\n", "", "layout.shrink.preinit_no_snapshot"),
    # ---- preinit sees the flash root at "/" (mount_root moves it to /rom only later): a /rom-only test never runs the shrink
    ("preinit_root_rom_only", "flash_map.c", " || strstr(mounts_buf, \"/dev/root / \") != NULL;", ";", "layout.shrink.settings_restored"),
    # ---- the backup
    ("backup_env_not_first", "flash_map.c",
     "\tp[n++] = (struct bpart){ \"uboot_env\", \"uboot_env.bin\", FM_ENV_OFF, FM_ENV_SIZE, -1 };\n\tp[n++] = (struct bpart){ \"uboot\", \"uboot.bin\", 0, FM_UBOOT_SIZE, -1 };",
     "\tp[n++] = (struct bpart){ \"uboot\", \"uboot.bin\", 0, FM_UBOOT_SIZE, -1 };\n\tp[n++] = (struct bpart){ \"uboot_env\", \"uboot_env.bin\", FM_ENV_OFF, FM_ENV_SIZE, -1 };",
     "backup.order"),
    ("backup_sum_wrong", "flash_map.c", "\t\t\tsha256_update(&c, blk_a, n);\n\t\t\tif (live && o < span_pre)", "\t\t\tif (o) sha256_update(&c, blk_a, n);\n\t\t\tif (live && o < span_pre)",
     "backup.sums"),
    # ---- W1238: a layout this tool does not know lists the kernel's slot partitions (the map AND the backup: one rule)
    ("map_unknown_no_slots", "flash_map.c", "\t\tnp = kernel_slots(P, np, 4);", "\t\t(void)0;", "show.unsupported_slots"),
    ("map_unknown_not_marked", "flash_map.c", "\tbool from_kernel = !F.lay.kind;", "\tbool from_kernel = false;",
     "show.unsupported_slots"),
    ("map_kernel_mtd_lost", "flash_map.c", "\t\tint mi = P[i].mtd;", "\t\tint mi = -1;", "show.unsupported_slots"),
    ("backup_unknown_no_slots", "flash_map.c", "\treturn kernel_slots(p, n, 4);", "\treturn n;", "show.unsupported_backup_same"),
]


def build(a, src, out):
    os.makedirs(out, exist_ok=True)
    host, sbx = os.path.join(out, "fm_test"), os.path.join(out, "flash_map.sbx")
    hcc = a.host_cc.replace("-Isrc/flash_map", "-I" + src)
    mcc = a.mips_cc.replace("-Isrc/flash_map", "-I" + src)
    cmds = [
        "%s -I%s -o %s %s/test/fm_test.c %s/fm_core.c src/config_onu/co_uboot.c %s" % (hcc, src, host, src, src, a.pure),
        "%s -I%s -o %s %s/flash_map.c %s/fm_core.c src/config_onu/co_uboot.c src/common/omng_status.c src/common/omng_env.c src/common/omng_unitsnap.c src/common/omng_release.c %s"
        % (mcc, src, sbx, src, src, a.mips_lib),
    ]
    for c in cmds:
        p = subprocess.run(c, shell=True, cwd=a.top, capture_output=True, text=True)
        if p.returncode:
            raise RuntimeError(p.stderr[-600:])
    return host, sbx


def run_check(a, want, host, sbx, work):
    if want.startswith("unit:"):
        p = subprocess.run([host] + (["--spare-env", a.spare_env] if a.spare_env else []), capture_output=True, text=True,
                           timeout=600)
        return p.returncode, ["unit:" + n for n in re.findall(r"^FAIL (\S+)", p.stderr, re.M)]
    group = want.split(".")[0]
    cmd = [sys.executable, os.path.join(a.top, "src/flash_map/test/fm_sbx.py"), "--sbx", sbx, "--qemu", a.qemu, "--work", work,
           "--only", group, "--cut-stride", "7"] + (["--ft-sbx", a.ft_sbx] if a.ft_sbx else [])
    p = subprocess.run(cmd, capture_output=True, text=True, timeout=3600)
    return p.returncode, re.findall(r"^FAIL (\S+)", p.stdout, re.M)


def one(a, m):
    name, fn, needle, repl, want = m
    d = os.path.join(a.work, name)
    src = os.path.join(d, "src")
    shutil.copytree(os.path.join(a.top, "src/flash_map"), src, ignore=shutil.ignore_patterns("__pycache__"))
    path = os.path.join(src, fn)
    text = open(path).read()
    # a tuple of (needle, replacement) pairs = one mutant made of several changes (a twin of two guards)
    for nd, rp in (needle if isinstance(needle, tuple) else ((needle, repl),)):
        n = text.count(nd)
        if n != 1:
            return (name, "broken", "needle occurs %d times" % n)
        text = text.replace(nd, rp)
    open(path, "w").write(text)
    try:
        host, sbx = build(a, src, os.path.join(d, "bin"))
    except RuntimeError as e:
        return (name, "nobuild", str(e))
    rc, fails = run_check(a, want, host, sbx, os.path.join(d, "t"))
    shutil.rmtree(os.path.join(d, "t"), ignore_errors=True)
    hit = any(fnmatch.fnmatchcase(f, want) for f in fails)
    return (name, "caught" if hit else "survived", "wants %s; rc %d fails %s" % (want, rc, fails[:5]))


def main():
    ap = argparse.ArgumentParser()
    for k in ("--top", "--work", "--host-cc", "--pure", "--mips-cc", "--mips-lib", "--qemu"):
        ap.add_argument(k, required=True)
    ap.add_argument("--ft-sbx")
    ap.add_argument("--spare-env")
    ap.add_argument("--only", help="comma list of mutant names (a rerun of a few)")
    a = ap.parse_args()
    a.work = os.path.abspath(a.work)
    if os.path.isdir(a.work):
        shutil.rmtree(a.work)
    os.makedirs(a.work)
    if not shutil.which(a.qemu):
        print("fm_mutate: BROKEN PROBE: qemu %s not found" % a.qemu)
        return 2
    muts = [m for m in MUTANTS if not a.only or m[0] in a.only.split(",")]
    ctl = os.path.join(a.work, "_control")
    shutil.copytree(os.path.join(a.top, "src/flash_map"), os.path.join(ctl, "src"), ignore=shutil.ignore_patterns("__pycache__"))
    try:
        bins = build(a, os.path.join(ctl, "src"), os.path.join(ctl, "bin"))
    except RuntimeError as e:
        print("fm_mutate: BROKEN PROBE: the control does not build: %s" % e)
        return 2
    for side in sorted({("unit:" if m[4].startswith("unit:") else m[4].split(".")[0]) for m in muts}):
        want = "unit:x" if side == "unit:" else side + ".x"
        rc, fails = run_check(a, want, *bins, os.path.join(ctl, "t." + side.rstrip(":")))
        if rc != 0 or fails:
            print("fm_mutate: BROKEN PROBE: the unmutated control fails %s: rc %d %s" % (side, rc, fails[:6]))
            return 2
    res = test_slots.pmap(lambda m: one(a, m), muts, rss_mb=300, label="fm_mut")
    bad = broken = 0
    for name, verdict, detail in res:
        print("%-9s %-28s %s" % (verdict.upper(), name, detail))
        if verdict in ("broken", "nobuild"):
            broken += 1
        elif verdict != "caught":
            bad += 1
    print("fm_mutate: %d mutants, %d caught, %d survived, %d broken" % (len(res), len(res) - bad - broken, bad, broken))
    return 2 if broken else (1 if bad else 0)


if __name__ == "__main__":
    sys.exit(main())
