#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""ue_mutate.py — every rule of `omng unit_env` and of the unit snapshot is load-bearing (W841, TASKS #639): each MUTANT below
(one needle of the tree replaced, occurring exactly once — else BROKEN PROBE) must make its NAMED check FAIL; the unmutated
copy must pass every check the mutants use first.

    ue_mutate.py --top <omci-utils-ng> --work <dir> --root <image rootfs> --host-cc "<host cc + flags + includes>"
                 --pure "<lib/ PURE sources>" [--only NAME]
    ue_mutate.py --check-catchers [<omci-utils-ng>]   (no build: every unit mutant's named check is in ue_test.c; bless pre-flight)

  unit  the host ue_test rebuilt from the mutant copy (its "FAIL ue:<name>" lines)
  sbx   the mutant copy's build/mips/omng + unit_env_cut rebuilt (`make` in a copy of the tree with its build/ — only what the
        needle touches recompiles), then ue_sbx.py (from the UNMUTATED tree) --only <case> against them
  sh    the mutant copy's src/unit_env/files/unit_env-upgrade.sh, ue_sbx.py --only sysupgrade (no rebuild)
  rsbx  (W844, the reset) as sbx, then reset_sbx.py --only <case> with the mutant copy's preinit hook
  esbx  (W846, the env test + rebuild) as sbx, then envtest_sbx.py --only <case>
  ufault (W846) the mutant copy's build/mips/uenv_fault under tests/uenv_fault.py --quick (a FAIL line of a rebuild start)
EQUIVALENT (not a mutant, by construction — documented here and in W841's report): ue_write_ok's envguard line
(omng_env_refuse_delete_reset) can never be the REFUSING rule: every protected name is classed factory or identity
(ue:class.protected), factory is only SET, identity only on another module's archive or (W876) on this module's own with its
snapshot — a credential deleted there only where the snapshot holds none, exactly the arming's condition — and nSerial only SET
— the class rules refuse every delete the envguard would. It stays as the shared belt of every env writer; its ARMING (Q4, W848:
nPassword's delete on another module's archive; W876: on this module's own archive whose snapshot holds none) is load-bearing and
caught (restore_exception_unarmed, own_exception_unarmed). Arming it for every row instead of foreign_id || own_lacks is
EQUIVALENT too: nPassword is always identity class, and the identity case refuses a same-module delete of a credential the
snapshot holds (own_delete_held) and every identity row without a snapshot (own_no_snapshot_writes) by itself. The re-plan refusal in env_apply (`if (p->id_refused) {`) is a belt no deterministic run reaches: the
env would have to gain a non-canonical A2 image between the plan and the transaction.
EQUIVALENT (W844, the reset): a nSerial / goi_config / ethaddr DELETE let through by ue_reset_write_ok's own class rules — the
envguard (omng_env_refuse_delete_reset, its exception one name wide: exception_widened) refuses it first, so those mutants are
caught only there (no rw_nserial_delete); and ue_reset_write_ok's `armed = … && w->marker_committed` — a RUN row from an env without a committed
marker is refused by the rule's own RUN gate (`if (w->mode != UE_RW_RUN || !w->marker_committed) return false;`, mutant
rw_run_unarmed below) before any class rule, so the arming only matters to omng_env_refuse_delete_reset itself, whose two
mutants (exception_unarmed, exception_widened) are caught directly; and the hook's `[ "$INITRAMFS" = "1" ] ||` — the image's own
70_initramfs_test ends preinit_main for an initramfs before 79 runs, and the program returns on a RAM root (ram_check_off).
EQUIVALENT (W846, the env test): the per-step env lock (et_lock) — a concurrency belt shared with every env writer, not provable by a
deterministic run (envtest_sbx's refuse.env_locked shows a held lock stops the run before anything is written); the engine's
post-write read-back (uenv_setimage reads the copy back itself before committing — a mutant removing ours is caught by nothing
uenv does not already catch); omng_uenv_setimage's own env-safety verdict — the engine asks the same verdict under the same lock
just before (et_copy), so the setimage copy of it never refuses first.
rc 0 every mutant caught · 1 a mutant survived / the control failed · 2 BROKEN PROBE.
"""
import argparse, os, shutil, stat, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "..", "tools"))
import test_slots  # noqa: E402
import mkvars  # noqa: E402

U, C, CO, SN = "src/unit_env/ue_core.c", "src/unit_env/unit_env.c", "src/common/omng_env.c", "src/common/omng_unitsnap.c"
ET, UV = "src/unit_env/ue_envtest.c", "lib/uenv/uenv.c"
G = "src/common/omng_envguard.h"
SI, SC = "src/sfp_i2c/sfp_img.c", "src/sfp_i2c/sfp_i2c.c"
# (name, file, needle, replacement, side unit|sbx|sh, sbx case, the check that must FAIL)
MUTANTS = [
    # ---- W1189 (§2 G5): mib_file / omci_iop_mask have no reader — a restore lists them, never writes them
    ("no_reader_unlisted", U, '\t\tif (snapv(c, NO_READER[i]) || cur(c, NO_READER[i]))\n\t\t\trow(c, NO_READER[i], UE_A_SKIP, NULL, "no_reader");\n',
     "\t\t;\n", "unit", "", "ue:same.no_reader_current"),
    ("no_reader_restored", U, 'static const char *const SETTINGS[] = { "olt_type",',
     'static const char *const SETTINGS[] = { "mib_file", "omci_iop_mask", "olt_type",', "unit", "", "ue:same.no_reader_not_written"),
    # ---- the writer's rule (ue_write_ok)
    ("factory_other", U, "if (!u->same || r->act != UE_A_SET) return false;", "if (r->act != UE_A_SET) return false;", "unit", "",
     "ue:write.ethaddr_other"),
    ("factory_present", U, 'return str_eq(r->name, "ethaddr") || !present_now;', "return true;", "unit", "",
     "ue:write.factory_present"),
    ("default_true", U, "return false;                                                       /* boot, runtime, … never */",
     "return true;", "unit", "", "ue:write.boot"),
    ("class_lie", U, "if (ue_class_of(r->name) != r->cls) return false;", "", "unit", "", "ue:write.class_lie"),
    ("asc_any", U, 'return str_eq(r->name, "asc0");', "return true;", "unit", "", "ue:write.asc"),
    ("empty_set", U, "if (r->act == UE_A_SET && (!r->value || !r->value[0])) return false;", "", "unit", "", "ue:write.empty_set"),
    # ---- the unit decision, the votes
    ("chip_not_counted", U, 'else if (chip == UE_V_MATCH) u->same = true, u->basis = "chip";', 'else if (0) u->same = true;', "unit",
     "", "ue:unit.chip_match"),
    ("gserial_overrides", U, "else if (calibration == UE_V_UNKNOWN && chip == UE_V_UNKNOWN && factory_serial == UE_V_MATCH)",
     "else if (factory_serial == UE_V_MATCH)", "unit", "", "ue:unit.gserial_no_override"),
    ("calib_raw", U, "\tr = out;\n\tout = NULL;\ndone:", "\tr = strndup(text, len);\ndone:", "unit", "", "ue:calib.normalised"),
    # ---- the restore rules
    ("factory_crosses", U, 'if (!u->same) row(c, n, UE_A_SKIP, NULL, "other_module_kept");', "if (0) {}", "unit", "",
     "ue:other.goi"),
    # ---- Q4 (W848): another module's archive leaves EXACTLY the backup's identity
    ("foreign_path_off", U, "\tif (!u->same && has_gpon) {\n\t\tpass_identity_foreign(c);", "\tif (0) {\n\t\tpass_identity_foreign(c);",
     "unit", "", "ue:foreign.loid_removed"),
    ("lacking_not_removed", U, 'else row(c, CREDS[i].env, UE_A_DELETE, NULL, "backup_lacks");',
     'else row(c, CREDS[i].env, UE_A_KEEP, NULL, "backup_lacks");', "unit", "", "ue:foreign.loid_removed"),
    ("password_never_removed", U, '{ { "nPassword", "gpon.onu.ploam_password" }, { "omci_loid"', '{ { "omci_loid"', "unit", "",
     "ue:foreign.password_removed"),
    ("password_empty_is_set", U, "bool set = co_ploam_bytes(f, v, b) != CO_PW_EMPTY;", "bool set = true;", "unit", "",
     "ue:foreign.password_empty_removed"),
    ("a2_not_reset", U, 'row(c, "sfp_a2_info", str_eq(p->rs_a2, a2) ? UE_A_KEEP : UE_A_SET, p->rs_a2, "identity_fields_reset");',
     'row(c, "sfp_a2_info", UE_A_KEEP, p->rs_a2, "identity_fields_reset");', "unit", "", "ue:foreign.a2_fields_reset"),
    ("a2_refusal_off", U, "\t\t\tp->id_refused = why;\n", "", "unit", "", "ue:foreign.a2_refused"),
    ("serial_not_factory", U, 'set_or_keep(c, "nSerial", p->rs_serial, "factory_serial");',
     'row(c, "nSerial", UE_A_KEEP, NULL, "factory_serial");', "unit", "", "ue:foreign.serial_factory"),
    ("a2_serial_not_factory", U, "factory ? p->rs_serial : NULL, UE_RESET_A2_AUTH_MODE", "NULL, UE_RESET_A2_AUTH_MODE", "unit", "",
     "ue:foreign.a2_factory_serial"),
    ("restore_arm_same", U, "bool foreign_id = !u->same && r->cls == UE_C_IDENTITY;", "bool foreign_id = r->cls == UE_C_IDENTITY;",
     "unit", "", "ue:write.loid_delete"),
    ("restore_exception_unarmed", U, "if (omng_env_refuse_delete_reset(r->name, v, present_now, foreign_id || own_lacks)) return false;",
     "if (omng_env_refuse_delete_reset(r->name, v, present_now, false)) return false;", "unit", "",
     "ue:write.foreign_npassword_delete"),
    ("restore_cred_set", U, "return r->act == UE_A_DELETE;                                       /* nPassword, omci_loid, omci_lpwd */",
     "return true;", "unit", "", "ue:write.foreign_npassword_set"),
    ("restore_serial_any", U, 'if (str_eq(r->name, "nSerial")) return r->act == UE_A_SET && ue_factory_serial(v, fs) && str_eq(fs, v);',
     'if (str_eq(r->name, "nSerial")) return r->act == UE_A_SET;', "unit", "", "ue:write.foreign_serial_other"),
    ("restore_a2_delete", U, 'if (str_eq(r->name, "sfp_a2_info")) return r->act == UE_A_SET;\n\t\treturn r->act == UE_A_DELETE;',
     'if (str_eq(r->name, "sfp_a2_info")) return true;\n\t\treturn r->act == UE_A_DELETE;', "unit", "", "ue:write.foreign_a2_delete"),
    # ---- W876: THIS module's own archive leaves EXACTLY the backup's identity too
    ("own_path_off", U, "\tif (has_gpon && c->in->snap) {\n\t\tpass_identity_own(c);", "\tif (0) {\n\t\tpass_identity_own(c);",
     "unit", "", "ue:own.password_removed"),
    ("own_lacking_kept", U, 'row(c, e, UE_A_DELETE, NULL, "backup_lacks");', 'row(c, e, UE_A_KEEP, NULL, "backup_lacks");', "unit", "",
     "ue:own.password_removed"),
    ("own_env_only_not_back", U, 'set_or_keep(c, e, sv, "from_snapshot");', 'row(c, e, UE_A_KEEP, NULL, "from_snapshot");', "unit",
     "", "ue:own.env_only_back"),
    ("own_a2_kept", U, 'row(c, "sfp_a2_info", changed ? UE_A_SET : UE_A_KEEP, changed ? p->rs_a2 : NULL,',
     'row(c, "sfp_a2_info", UE_A_KEEP, NULL,', "unit", "", "ue:own.a2_identity_from_backup"),
    ("own_a2_reset_always", U, "int r = sa2 ? ue_a2_identity_from(", "int r = 0 ? ue_a2_identity_from(", "unit", "",
     "ue:own.a2_identity_from_backup"),
    ("own_refusal_off", U, "\t\tp->id_refused = w;\n", "", "unit", "", "ue:own.a2_refused"),
    ("a2_from_whole_image", U, "\tmemcpy(want, img, sizeof want);\n\tif (!sfp_a2_identity_copy(want, bimg)) {",
     "\tmemcpy(want, bimg, sizeof want);\n\tif (!sfp_a2_identity_copy(want, bimg)) {", "unit", "", "ue:own.a2_identity_from_backup"),
    # W876 follow-up: the identity byte list is sfp_img.c's ONE copy (the restore and `sfp_i2c -R ident` both use it)
    ("a2_from_mode_kept", SI, "\tdst[232] = src[232];\n\treturn changed;", "\treturn changed;", "unit", "",
     "ue:own.a2_identity_from_backup"),
    ("a2_ident_equip_lost", SI, "\tfor (u32 k = 6; k <= 10; k++) {\n\t\tconst struct sfp_field *f = &sfp_fields[k];\n\t\tfor (u32 i",
     "\tfor (u32 k = 7; k <= 10; k++) {\n\t\tconst struct sfp_field *f = &sfp_fields[k];\n\t\tfor (u32 i", "unit", "",
     "ue:own.a2_identity_from_backup"),
    ("a2_from_noncanon", U, ' || !str_eq(again, cur)) { *why = "a2_not_canonical"', ') { *why = "a2_not_canonical"', "unit", "",
     "ue:own.a2_refused"),
    ("a2_from_backup_unchecked", U, "if (!from || sfp_decode(from, bimg, &dec) || dec < SFP_IMG) {", "if (!from) {", "unit", "",
     "ue:own.a2_backup_broken_refused"),
    ("own_set_any", U,
     'return (sv && str_eq(v, sv)) || (str_eq(r->name, "nSerial") && ue_factory_serial(v, fs) && str_eq(fs, v));', "return true;",
     "unit", "", "ue:write.own_loid_other"),
    ("own_delete_held", U, 'return !sv && !str_eq(r->name, "nSerial");', 'return !str_eq(r->name, "nSerial");', "unit", "",
     "ue:write.own_loid_held_delete"),
    ("own_no_snapshot_writes", U, "\tif (!snap) return false;\n\tif (str_eq(r->name, \"sfp_a2_info\"))",
     "\tif (str_eq(r->name, \"sfp_a2_info\"))", "unit", "", "ue:own.no_snapshot_refused"),
    ("own_exception_unarmed", U, "present_now, foreign_id || own_lacks)) return false;", "present_now, foreign_id)) return false;",
     "unit", "", "ue:write.own_password_lacking_delete"),
    ("gateway_reason_plain", U, 'ogv != CO_GW_OK && ogv != CO_GW_NOT_IPV4 ? "gateway_unusable" : "from_config"', '"from_config"',
     "unit", "", "ue:lct.gateway_unusable_absent"),
    ("absent_kept", U, "if (!want || !want[0]) row(c, name, now ? UE_A_DELETE : UE_A_KEEP, NULL, reason);",
     "if (!want || !want[0]) row(c, name, UE_A_KEEP, NULL, reason);", "unit", "", "ue:lct.gateway_usable_removed"),
    ("gateway_kept", U, 'set_or_keep(c, "gatewayip", NULL, ogv != CO_GW_OK && ogv != CO_GW_NOT_IPV4 ? "gateway_unusable" : "from_config");',
     'row(c, "gatewayip", UE_A_KEEP, NULL, "from_config");', "unit", "", "ue:same.gateway_removed"),
    ("console_inverted", U, 'bool now_on = omng_board_console_on(c->board, now);', 'bool now_on = !omng_board_console_on(c->board, now);', "unit", "",
     "ue:same.asc0_on"),
    ("nokia_ignored", U, 'row(c, "asc0", UE_A_SET, c->board->asc0_off, why);', 'row(c, "asc0", UE_A_SET, "1", why);', "unit", "",
     "ue:console.nokia_off"),   # W1178: the board fact's console-off value (was c->nokia ? "3" : "1")
    ("uboot_not_validated", U, "if (x->level != CU_ERROR || has_finding(&before, x)) continue;", "continue;", "unit", "",
     "ue:uboot.refused_rows"),
    ("uboot_absent_deleted", U, 'else if (cur(c, nm[i])) row(c, nm[i], UE_A_KEEP, NULL, "absent_kept");',
     'else if (cur(c, nm[i])) row(c, nm[i], UE_A_DELETE, NULL, "absent_kept");', "unit", "", "ue:uboot.absent_kept"),
    ("factory_unproven", U, 'else if (u->chip != UE_V_MATCH) row(c, n, UE_A_SKIP, NULL, "missing_unproven");', "else if (0) {}",
     "unit", "", "ue:factory.unproven"),
    ("calibration_unchecked", U, "bool ok = g && !co_goi_unpack(g, sv, &why);", "bool ok = g != NULL;", "unit", "",
     "ue:factory.calibration_must_parse"),
    ("addip_ignored", U, "\tif (!c->in->addip) {\n", "\tif (0) {\n", "unit", "", "ue:noaddip.from_snapshot"),
    ("lct_conflict_silent", U, "\t\tif (!str_eq(sv, res)) conflict(c, nm[i]);\n", "", "unit", "", "ue:conflict.reported"),
    # ---- the snapshot (PURE)
    ("snap_no_hash", SN, "if (memcmp(got, want, 32)) {", "if (0) {", "unit", "", "ue:snap.damaged_body"),
    ("snap_count", SN, "if ((long)s->n != nvars) {", "if (0) {", "unit", "", "ue:snap.damaged_count"),
    ("snap_runtime_in", "src/common/omng_unitsnap.h", "return c != UE_C_RUNTIME; }", "return true; }", "unit", "",
     "ue:snap.no_runtime"),
    ("snap_newline_in", SN, "bool carry = nl < sizeof nm && name_ok(e, nl) && value_ok(eq + 1);",
     "bool carry = nl < sizeof nm && name_ok(e, nl);", "unit", "", "ue:snap.skipped_newline"),
    ("chip_unsalted", SN, "\tsha256_update(&h, c->salt, UE_SALT_LEN);\n", "", "unit", "", "ue:chip.salted"),
    ("first_duplicate", SN, "if (uenv_get(data, dlen, nm) != eq + 1) continue;", "", "unit", "", "ue:snap.first_duplicate"),
    # ---- the program (sbx: the release omng / the cut build from the mutant copy)
    ("keep_own_off", C, "for (u32 i = 0; i < ARRAY_LEN(UE_KEEP_OWN); i++) {", "for (u32 i = 0; i < ARRAY_LEN(UE_KEEP_OWN) && 0; i++) {", "sbx", "other",
     "sbx:other.calibration_file"),
    ("macs_not_edited", C, "if (edit_macs(j) || edit_identity(j)) {", "if ((0 && edit_macs(j)) || edit_identity(j)) {", "sbx", "other",
     "sbx:other.macs_kept"),
    # N3 (the r682 tester note's second reader, D3): a `config device` matched only with an anonymous one here (r682's rule), and the
    # MAC in force not taken from this module's resolver — each loses this module's MACs once the migration named its sections
    ("d3_device_anonymous_only", C, "\t\tif (!str_eq(x->type, s->type)) continue;\n\t\tfor (const ucf_opt *o = x->opts; o; o = o->next)",
     "\t\tif (!x->anonymous || !str_eq(x->type, s->type)) continue;\n\t\tfor (const ucf_opt *o = x->opts; o; o = o->next)", "sbx",
     "other_named", "sbx:named.named_target.this_modules_macs"),
    ("d3_in_force_not_resolved", C, "\t\t\t\tmine = mine_home[k];\n", "", "sbx", "other_named",
     "sbx:named.copies_only.this_modules_macs"),
    ("identity_not_restored", C, "\tif (!j->a_gpon.have || !j->snap) return 0;\n\tstatic struct ucf_op ops[16];",
     "\treturn 0;\n\tstatic struct ucf_op ops[16];", "sbx", "other", "sbx:other.identity_restored"),
    ("identity_report_false", C, "\treturn (!j->unit.same || j->snap) && j->a_gpon.have && !(j->plan && j->plan->id_refused);\n",
     "\treturn false;\n", "sbx", "other", "sbx:other.report_identity"),
    ("identity_refusal_ignored", C, "\tif (!dry && j->plan->id_refused) {\n", "\tif (0) {\n", "sbx", "other_exact",
     "sbx:other_exact.refused_nothing_restored"),
    ("env_creds_not_moved", C, "if (!sv || !sv[0] || pkg_get(&j->a_gpon, \"onu\", m[i][1], a, sizeof a)) continue;", "continue;",
     "sbx", "other", "sbx:other.identity_restored"),
    # W876: the own-archive cycle end to end (foreign_archive.py, the boot's sfp_i2c -d yes / config_onu init / sfp_i2c -g)
    ("own_path_off_sbx", U, "\tif (has_gpon && c->in->snap) {\n\t\tpass_identity_own(c);", "\tif (0) {\n\t\tpass_identity_own(c);",
     "sbx", "own_cycle", "sbx:own_cycle_spare.env_as_before"),
    ("own_a2_kept_sbx", U, 'row(c, "sfp_a2_info", changed ? UE_A_SET : UE_A_KEEP, changed ? p->rs_a2 : NULL,',
     'row(c, "sfp_a2_info", UE_A_KEEP, NULL,', "sbx", "own_cycle", "sbx:own_cycle_spare.env_as_before"),
    ("own_env_only_not_back_sbx", U, 'set_or_keep(c, e, sv, "from_snapshot");', 'row(c, e, UE_A_KEEP, NULL, "from_snapshot");', "sbx",
     "own_cycle", "sbx:own_cycle_envonly.env_as_before"),
    ("own_writer_refuses", C, "if (!ue_write_ok(w, &j->unit, j->snap, uenv_get(now, nl, w->name) != NULL)) {",
     "if (!ue_write_ok(w, &j->unit, NULL, uenv_get(now, nl, w->name) != NULL)) {", "sbx", "own_cycle",
     "sbx:own_cycle_spare.own_restored"),
    # W876 follow-up: the restore leaves the RUNNING EEPROM holding the identity it wrote (the K15 stop's config_onu init and every
    # later save store the live image) — the sync off, sfp_i2c -R writing nothing, -R image overwriting the run-time bytes
    ("eeprom_sync_off", C, "\teeprom_sync(j);                             /* W876: the live EEPROM to the bytes the restore wrote */\n",
     "\tif (0) eeprom_sync(j);\n", "sbx", "own_cycle", "sbx:own_cycle_spare.stop_keeps_restored_a2"),
    ("reload_writes_nothing", SC, "\t\tif (dev_set(1, want + i, j - i, i)) {", "\t\tif (0) {", "sbx", "own_cycle",
     "sbx:own_cycle_spare.engine_synced_own"),
    ("reload_image_volatile", SC, "\t\t\tif (!sfp_a2_volatile(i)) want[i] = st[i];", "\t\t\twant[i] = st[i];", "sbx", "own_cycle",
     "sbx:own_cycle_spare.reload_image_keeps_runtime"),
    ("gateway_line_off", C, '\tif (gw && str_eq(gw->reason, "gateway_unusable"))\n', "\tif (0)\n", "sbx", "own_cycle",
     "sbx:own_cycle_spare.gateway_said"),
    ("hook_not_installed", "src/omng/omng.c", "\tomng_unitsnap_install_hook();\n\tconst struct applet", "\tconst struct applet", "sbx",
     "writethrough", "sbx:writethrough.follows"),
    ("hook_not_called", CO, "if (!r && *written && omng_env_written_hook) omng_env_written_hook(x);", "", "sbx", "writethrough",
     "sbx:writethrough.follows"),
    ("not_compare_first", SN, "if (cl == (long)sb.len && !memcmp(cur, neu, sb.len)) goto out;", "", "sbx", "snapshot",
     "sbx:snapshot.compare_first"),
    ("new_salt_always", C, "\tif (keep) return c;\n", "\tif (keep && 0) return c;\n", "sbx", "snapshot", "sbx:snapshot.chip_kept"),
    ("plan_writes", C, "\tif (dry) {\n", "\tif (0) {\n", "sbx", "plan", "sbx:plan.read_only"),
    ("report_absent", C, "r = io_replace_file(UE_REPORT_PATH, buf, sb.len, 0644);", "r = 0;", "sbx", "same", "sbx:same.report"),
    ("env_not_applied", C, "\tif (!j->failed) env_apply(j);\n", "\tif (0) env_apply(j);\n", "sbx", "same", "sbx:same.lct_env"),
    ("values_in_doc", C, "\t\tomng_json_str(sb, p->r[i].name);\n", "\t\tomng_json_str(sb, p->r[i].value ? p->r[i].value : p->r[i].name);\n",
     "sbx", "same", "sbx:same.no_values"),
    ("dir_mode_changed", C, "if (stat(dst, &st) == 0) return S_ISDIR(st.st_mode) ? 0 : -ENOTDIR;",
     "if (stat(dst, &st) == 0) return chmod(dst, src->st_mode & 07777) ? -errno : 0;", "sbx", "other", "sbx:other.dir_mode_kept"),
    ("mode_lost", C, "if (!r && fchmod(fd, s->st_mode & 07777)) r = -errno;", "", "sbx", "other", "sbx:other.travelling_files"),
    ("link_as_file", C, "\tif (S_ISLNK(s->st_mode)) {\n", "\tif (0) {\n", "sbx", "other", "sbx:other.travelling_files"),
    ("snapshot_fw_copy", C, "int sel = g_x.e.redundant ? uenv_select_uboot(g_x.e.img[0], g_x.e.img[1], g_x.e.envsize) : g_x.e.current;",
     "int sel = g_x.e.current;", "sbx", "envsafe", "sbx:envsafe.snapshot_booted_copy"),
    ("envsafe_bypassed", CO, "\tif (v != OMNG_ENVSAFE_OK) {\n\t\tif (why && cap) strlcpy(why, w, cap);",
     "\tif (v < 0) {\n\t\tif (why && cap) strlcpy(why, w, cap);", "sbx", "envsafe", "sbx:envsafe.env_not_written"),
    # ---- the sysupgrade hooks (shell)
    ("backup_hook_off", "src/unit_env/files/unit_env-upgrade.sh",
     '*) sysupgrade_init_conffiles="unit_env_backup_hook $sysupgrade_init_conffiles" ;;', "*) ;;", "sh", "sysupgrade",
     "sbx:sysupgrade.backup_fresh"),
    ("addip_always", C, "return n > 0 && omng_cmdline_get(t, \"ip\", v, sizeof v) && v[0];", "return (n > 0 && omng_cmdline_get(t, \"ip\", v, sizeof v) && v[0]) || 1;", "sbx", "same",
     "sbx:same.noaddip_env_not_config"),
    ("version_probe_off", C, '''if (argc == 2 && str_eq(argv[1], "version")) {''', '''if (0) {''', "sbx", "sysupgrade",
     "sbx:sysupgrade.restore_hook"),
    ("import_kept", C, "\tif (drop_import(j)) {\n", "\tif (0 && drop_import(j)) {\n", "sbx", "other", "sbx:other.import_dropped"),
    # ==== W844 (TASKS #637): the reset
    # ---- the envguard's one exception (omng_envguard.h)
    ("exception_unarmed", G, "if (reset_armed && omng_env_name_eq(name, OMNG_ENV_RESET_MAY_DELETE)) return false;",
     "if (omng_env_name_eq(name, OMNG_ENV_RESET_MAY_DELETE)) return false;", "unit", "", "ue:rw.guard_exception"),
    ("exception_widened", G, "if (reset_armed && omng_env_name_eq(name, OMNG_ENV_RESET_MAY_DELETE)) return false;",
     "if (reset_armed && omng_env_protected(name)) return false;", "unit", "", "ue:rw.guard_exception_one_name"),
    # ---- the reset's writer rule (ue_reset_write_ok)
    ("rw_run_unarmed", U, "if (w->mode != UE_RW_RUN || !w->marker_committed) return false;", "if (w->mode != UE_RW_RUN) return false;",
     "unit", "", "ue:rw.setting_unarmed"),
    ("rw_nserial_any", U, 'if (str_eq(r->name, "nSerial")) return set && ue_factory_serial(v, fs) && str_eq(fs, v);',
     'if (str_eq(r->name, "nSerial")) return set;', "unit", "", "ue:rw.nserial_lower"),
    ("rw_factory_deletable", U, "return false;                                                   /* factory, boot, U-Boot, console, unknown: never */",
     "return !set;", "unit", "", "ue:rw.gserial_delete"),
    ("rw_lct_any", U, "if (str_eq(r->name, \"ipaddr\")) return set && str_eq(v, UE_LCT_DEFAULT_ADDR);",
     "if (str_eq(r->name, \"ipaddr\")) return set;", "unit", "", "ue:rw.lct_other"),
    # ---- W861: a configured gateway that is no usable host of the LCT subnet is restored as NO gateway
    ("lct_gw_unusable_kept", U, 'else if (gwv != CO_GW_OK && gwv != CO_GW_NOT_IPV4) set_or_keep(c, "gatewayip", NULL, "gateway_unusable");',
     "else if (0) {}", "unit", "", "ue:lct.gateway_unusable_deleted"),
    ("rw_mark_any_slot", U, "snprintf(want, sizeof want, \"%d\", w->running);\n\t\t\treturn set && str_eq(v, want);",
     "snprintf(want, sizeof want, \"%d\", w->running);\n\t\t\treturn set;", "unit", "", "ue:rw.mark_other_slot"),
    ("rw_slot_any", U, "if (str_eq(r->name, n_valid_r)) return set && str_eq(v, \"1\");\n\t\treturn false;",
     "if (str_eq(r->name, n_valid_r)) return set && str_eq(v, \"1\");\n\t\treturn true;", "unit", "", "ue:rw.slot_running_version"),
    ("rw_class_lie", U, "if (r->cls != ue_class_of(r->name)) return false;", "", "unit", "", "ue:rw.class_lie"),
    # ---- W852 (the r660 integration): a slot W840's flash test retired is never re-validated by a reset
    ("rw_retired_revalidated", U,
     'if (set && str_eq(r->name, nv) && !str_eq(v, "0") && omng_flash_bad_names(w->flash_bad, s)) return false;', "",
     "unit", "", "ue:rw.retired_never_valid"),
    ("running_retired_not_refused", C, 'if (other && f->running_retired) return "running_retired";', "", "rsbx", "refuse",
     "rsbx:refuse.running_retired"),
    ("rw_cancel_any", U, "\t\tcase UE_RW_CANCEL:\n\t\t\treturn !set;", "\t\tcase UE_RW_CANCEL:\n\t\t\treturn true;", "unit", "",
     "ue:rw.cancel_no_set"),
    # ---- the batch (ue_plan_reset) and its helpers
    ("plan_keeps_npassword", U, 'static const char *const RESET_DELETE_ID[] = { "nPassword", "omci_loid", "omci_lpwd" };',
     'static const char *const RESET_DELETE_ID[] = { "omci_loid", "omci_lpwd" };', "unit", "", "ue:reset.credentials_deleted"),
    ("plan_factory_deleted", U, 'case UE_C_FACTORY: keep = "factory"; break;', 'case UE_C_FACTORY: del = "factory"; break;', "unit", "",
     "ue:reset.kept"),
    ("plan_unknown_deleted", U, 'default: keep = "unknown_kept"; break;', 'default: del = "unknown"; break;', "unit", "",
     "ue:reset.kept"),
    ("plan_console_deleted", U, 'case UE_C_CONSOLE: keep = "console"; break;', 'case UE_C_CONSOLE: del = "console"; break;', "unit", "",
     "ue:reset.kept"),
    ("plan_gateway_kept", U, '\tset_or_keep(&c, "gatewayip", NULL, "lct_default");\n', "", "unit", "", "ue:reset.lct_default"),
    ("plan_calibration_unchecked", U, "bool ok = g && !co_goi_unpack(g, goi, &why);", "bool ok = g != NULL;", "unit", "",
     "ue:reset.refuse_bad_calibration"),
    ("fserial_not_upper", U, "if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');", "", "unit", "", "ue:reset.fserial_upper"),
    ("a2_not_canon", U, " || strcmp(again, cur)) { *why = \"a2_not_canonical\"", ") { *why = \"a2_not_canonical\"", "unit", "",
     "ue:reset.a2_noncanon"),
    ("a2_mode_2", "src/unit_env/ue.h", "#define UE_RESET_A2_AUTH_MODE 0", "#define UE_RESET_A2_AUTH_MODE 2", "unit", "",
     "ue:reset.a2_set"),
    ("a2_vendor_kept", U, "\t\tif (k == 8) continue;", "\t\tif (k == 8 || k == 7) continue;", "unit", "",
     "ue:reset.a2_factory_serial"),
    # (W908 F-E: the slot rule is lib/mtd's mtd_slot_by_names — its cases are lib_test's; here its USE by the reset: the running
    # slot comes from the partition table, never from committed_image — an inverted rule makes the harness's own probe refuse)
    ("slot_from_env", C, "f->running = mtd_slot_by_names(rows, k);",
     "{ const char *c0 = env_get(\"committed_image\"); f->running = c0 && c0[0] == '1'; }", "rsbx", "refuse",
     "rsbx:refuse.switch_pending"),
    ("marker_any_stage", U, "if (v[1] == ':' && v[2] == '2' && !v[3]) { *stage = 2; return true; }",
     "if (v[1] == ':') { *stage = 2; return true; }", "unit", "", "ue:reset.marker_bad"),
    # ---- W880: the first start's ip= (ue_reset_boot_ip)
    ("bootip_field_order", U, "static const u8 pos[UE_BIP_N] = { 0, 2, 3 };", "static const u8 pos[UE_BIP_N] = { 0, 1, 3 };", "unit",
     "", "ue:bootip.stock_env"),
    ("bootip_any_field", U, "if (pos[j] == i && strlen(w) == l && !memcmp(s, w, l)) {", "if (pos[j] == i) { (void)w;", "unit", "",
     "ue:bootip.foreign_field_kept"),
    ("bootip_unchanged_reported", U, "\tif (str_eq(out, ip)) { out[0] = 0; return 0; }\n", "", "unit", "", "ue:bootip.already_reset"),
    # ---- the program (rsbx: the release omng / the cut build from the mutant copy, reset_sbx.py)
    ("marker_deleted_early", U, 'set_or_keep(&c, UE_RESET_MARKER, p->rs_marker, "reset_marker");',
     'set_or_keep(&c, UE_RESET_MARKER, NULL, "reset_marker");', "rsbx", "cut", "rsbx:cut.no_marker_on_mixed_overlay"),
    ("erase_first", C, '\tklog("reset to defaults: starting (slot %d)", f.running);\n',
     '\tklog("reset to defaults: starting (slot %d)", f.running);\n\t{ u32 xb; mtd_erase_all(&f.ov, "rootfs_data", true, &xb); }\n',
     "rsbx", "run", "rsbx:run.env_refused_overlay_kept"),
    ("marker_not_deleted", C, "\treset_txn(TX_DONE, f.running, &tp, &to, &t2);\n", "\t(void)tp; (void)to; memset(&t2, 0, sizeof t2);\n", "rsbx", "run",
     "rsbx:run.env"),
    ("no_deadcode_mark", C, "\tif (!r && mark) {\n", "\tif (0) {\n", "rsbx", "run", "rsbx:run.overlay_erased"),
    ("other_slot_marker_used", C, "\tif (f.mslot != f.running) {\n", "\tif (0) {\n", "rsbx", "run",
     "rsbx:run.other_slot_marker_ignored"),
    ("ram_check_off", C, "\tif (f.ram != 0) { free(g_env); return 0; }\n", "", "rsbx", "run", "rsbx:run.ram_boot_not_consumed"),
    ("go_writes_batch", C, "\treset_txn(TX_MARK, f.running, &tp, &to, &tx);\n", "\treset_txn(TX_PLAN_RESET, f.running, &tp, &to, &tx);\n",
     "rsbx", "run", "rsbx:run.go_marker_only"),
    ("ram_boot_allowed", C, '\tif (f->ram != 0) return f->ram == 1 ? "ram_boot" : "boot_unknown";\n', "", "rsbx", "refuse",
     "rsbx:refuse.ram_boot"),
    ("switch_pending_allowed", C, '\tif (f->committed != f->running) return "switch_pending";\n', "", "rsbx", "refuse",
     "rsbx:refuse.switch_pending"),
    ("cancel_half_done", C, "\tif (f.marker && f.marker_ok && f.mstage == 2) {\n", "\tif (0) {\n", "rsbx", "cancel",
     "rsbx:cancel.half_done_refused"),
    ("other_slot_valid", C, "\t\treset_txn(TX_SLOT, f.running, &tp, &to, &tx);\n", "\t\tmemset(&tx, 0, sizeof tx);\n", "rsbx", "other",
     "rsbx:other.env"),
    ("erase_not_verified", C, "\t\t\tif (buf[i] != 0xff) { r = -EIO; break; }\n", "\t\t\t;\n", "rsbx", "run",
     "rsbx:run.erase_fault_detected"),
    # ---- W880: the first start after a reset answers on the reset's address (reset_boot_ip + lct.sh)
    ("bootip_not_recorded", C, "\treset_boot_ip();                       /* W880:", "\t(void)reset_boot_ip;                   /* W880:", "rsbx", "addip",
     "rsbx:addip.first_start_answers_on_reset_address"),
    ("bootip_gateway_kept", C, "const char *now[UE_BIP_N] = { UE_LCT_DEFAULT_ADDR, NULL, UE_LCT_DEFAULT_MASK };",
     'const char *now[UE_BIP_N] = { UE_LCT_DEFAULT_ADDR, "192.168.1.254", UE_LCT_DEFAULT_MASK };', "rsbx", "addip",
     "rsbx:addip.boot_ip_is_next_uboot"),
    ("bootip_on_refused_env", C, "\tif (tx.err) {\n\t\tf.refused = o.refused;", "\tif (tx.err) {\n\t\treset_boot_ip();\n\t\tf.refused = o.refused;",
     "rsbx", "addip", "rsbx:addip.env_refused_no_file"),
    ("bootip_two_words", C, "if (k != 1 || !omng_cmdline_get(t, \"ip\", ip, sizeof ip) || !ip[0]) return;",
     "if (!omng_cmdline_get(t, \"ip\", ip, sizeof ip) || !ip[0]) return;", "rsbx", "addip", "rsbx:addip.two_ip_no_file"),
    ("hook_not_registered", "src/unit_env/files/unit_env-preinit.sh",
     '[ "$INITRAMFS" = "1" ] || boot_hook_add preinit_main unit_env_reset_preinit', "true", "rsbxsh", "preinit",
     "rsbx:preinit.before_mount_root"),
    # ==== W846 (TASKS #638 step 7): the env test + rebuild, its calibration gate; (TASKS #639) the expert menu after a restore
    # ---- THE BLOCK RULE and the block map (ue_envtest.c)
    ("rule_booted_ok", ET, "return sel >= 0 && sel == !t;", "return sel >= 0;", "unit", "", "et:rule.booted_copy_never"),
    ("rule_disagree_ok", ET, "return sel >= 0 && sel == !t;", "return sel != t;", "unit", "", "et:rule.disagree_never"),
    ("copy1_as_unused", ET, "(o >= off1 && o < off1 + span) ? UE_ET_COPY1 : UE_ET_UNUSED", "0 ? UE_ET_COPY1 : UE_ET_UNUSED", "unit", "",
     "et:geo.roles"),
    ("overlap_allowed", ET, "if (off0 < off1 + span && off1 < off0 + span) return g->refused = \"geometry_overlap\", -1;", "", "unit", "",
     "et:geo.overlap"),
    # ---- the rebuilt area and its property
    ("rebuild_keeps_tail", ET, "memset(out + used, 0, slen - used);", "memcpy(out + used, src + used, slen - used);", "unit", "",
     "et:rebuild.tail_zero"),
    ("rebuild_dup_allowed", ET, "\t\t\t\treturn rb->refused = \"duplicate\", -1;", "\t\t\t\tbreak;", "unit", "", "et:rebuild.duplicate"),
    ("check_tail_ignored", ET, "\t\tif (out[i]) return false;", "\t\t;", "unit", "", "et:check.tail_byte"),
    ("check_vars_ignored", ET, "\tif (memcmp(src, out, used)) return false;\n", "", "unit", "", "et:check.value_changed"),
    ("pattern_may_be_env", ET, "if (crc32_ieee(0, buf + 5, env_sized - 5) == stored) buf[0] ^= 0xff;", "(void)stored;", "unit", "",
     "et:pat.never_env"),
    # ---- THE GATE
    ("gate_state_ignored", ET, '\tif (g->state != UE_GATE_VERIFIED) return "calibration_not_verified";\n', "", "unit", "",
     "et:gate.downloaded_not_enough"),
    ("gate_boot_ignored", ET, '\tif (!boot || !boot[0] || !str_eq(g->boot, boot)) return "calibration_not_verified";     /* another boot\'s proof */\n',
     "", "unit", "", "et:gate.check_other_boot"),
    ("gate_value_ignored", ET, '\tif (!names_value(g, env_goi)) return "calibration_changed";\n\treturn NULL;', "\treturn NULL;", "unit", "",
     "et:gate.check_changed"),
    ("verify_prefix", ET, "if (n != (u32)strlen(env_goi) || memcmp(up + a, env_goi, n)) {", "if (memcmp(up + a, env_goi, n)) {", "unit", "",
     "et:gate.prefix"),
    ("verify_case", ET, "if (n != (u32)strlen(env_goi) || memcmp(up + a, env_goi, n)) {",
     "if (n != (u32)strlen(env_goi) || strncasecmp(up + a, env_goi, n)) {", "unit", "", "et:gate.case"),
    ("verify_no_download", ET, '\tif (g->state == UE_GATE_NONE || !boot || !str_eq(g->boot, boot)) return "not_downloaded";\n', "", "unit", "",
     "et:gate.verify_without_download"),
    ("verify_unparsable", ET, "bool ok = cg && !co_goi_unpack(cg, env_goi, &why);", "bool ok = cg != NULL;", "unit", "",
     "et:gate.unparsable"),
    ("mismatch_keeps_proof", ET, '\t\tg->state = UE_GATE_DOWNLOADED;\n\t\treturn "upload_mismatch";', '\t\treturn "upload_mismatch";', "unit", "",
     "et:gate.withdrawn"),
    # ---- the program (esbx: envtest_sbx.py against the mutant copy's omng + cut build)
    ("gate_not_required", C, "\tif (t->go && t->gate_refused) { t->refused = t->gate_refused; rc = 1; }\n", "", "esbx", "plan",
     "esbx:plan.go_needs_gate_envtest"),
    ("gate_not_rechecked", C, "\t\tif (gv) { r = -EPERM; t->gate_refused = gv;", "\t\tif (0) { r = -EPERM; t->gate_refused = gv;", "esbx", "fault",
     "esbx:fault.gate_rechecked"),
    ("rule_not_rechecked", C, "\t\tif (!ue_et_block_ok(&t->g, b, t->sel)) { r = -EPERM; k->why = \"rule\"; goto out; }\n\t\tg_et_ops++;\n\t\tbool half",
     "\t\tg_et_ops++;\n\t\tbool half", "esbx", "fault", "esbx:fault.decay_stops"),
    ("writer_path_off", C, "\t\tif (pass == 0 && t->sel == c) {", "\t\tif (0) {", "esbx", "fault", "esbx:fault.concurrent_writer_done"),
    ("other_blocks_unchecked", C, '\t\t\tif (memcmp(h, hs[o], 32)) { r = -EIO; k->why = "other_block_changed"; goto out; }\n', "", "esbx",
     "fault", "esbx:fault.alias_detected"),
    ("erase_unverified", C, '\t\t\tif (rb[i] != 0xff) { r = -EIO; k->why = "erase_incomplete"; goto out; }\n', "", "esbx", "fault",
     "esbx:fault.unused_detected"),
    ("program_unverified", C, '\t\tif (memcmp(rb, pat, es)) { r = -EIO; k->why = "pattern_mismatch"; goto out; }\n', "", "esbx", "fault",
     "esbx:fault.program_detected"),
    ("failed_copy_written", C, "\t\t\t\t\t\t\t\t\t      \"copies no longer agree\", c);\n\t\t\tgoto out;\n", "\t\t\t\t\t\t\t\t\t      \"copies no longer agree\", c);\n", "esbx",
     "fault", "esbx:fault.copy_other_booted"),
    ("rebuild_not_forced", C, "\t\tcut(\"et_env\");\n\t\tr = omng_uenv_setimage(&g_x, area, dl, true, &wr, w, sizeof w);",
     "\t\tcut(\"et_env\");\n\t\tr = omng_uenv_setimage(&g_x, area, dl, false, &wr, w, sizeof w);", "esbx", "run", "esbx:run.done"),
    ("last_erase_skipped", C, "for (u32 step = 0; step <= t->npats; step++) {", "for (u32 step = 0; step < t->npats; step++) {", "esbx", "run",
     "esbx:run.unused_blank"),
    ("rebuild_tests_unused", C, '\t\tif (!t->test) t->blk[b2i].result = "skipped";\n', "", "esbx", "run", "esbx:run.rebuild"),
    ("gate_file_not_stored", C, 'if (gate_store(&g)) v = v ? v : "cannot_store", g.state = before;', "(void)before;", "esbx", "calgate",
     "esbx:calgate.status_verified"),
    ("download_before_file", C, "\t\tif (out) {\n\t\t\tint fd = open(out, O_WRONLY", "\t\tif (gate_store(&n) == 0 && out) {\n\t\t\tint fd = open(out, O_WRONLY",
     "esbx", "calgate", "esbx:calgate.download_failed_no_state"),
    ("plan_writes_gate", C, "\tgate_load(&t->gate);\n\tint r = omng_uenv_open", "\tgate_load(&t->gate);\n\tgate_store(&t->gate);\n\tint r = omng_uenv_open",
     "esbx", "plan", "esbx:plan.read_only"),
    ("setimage_hook_not_called", CO, "\tif (r == 0 && *written && omng_env_written_hook != NULL) omng_env_written_hook(x);", "", "esbx", "run",
     "esbx:run.snapshot_written_through"),
    # ---- the protocol: uenv_setimage (tests/uenv_fault.py)
    ("setimage_not_forced", UV, "\tif (same && !force) return 0;", "\tif (same) return 0;", "ufault", "",
     "uenv_fault: rebuild"),
    # ---- the expert menu after a restore (TASKS #639)
    ("ui_menu_not_synced", C, "\tj->ui_menu = ui_menu_sync();\n", '\tj->ui_menu = 0 ? ui_menu_sync() : "simple";\n', "sbx", "uimenu",
     "sbx:uimenu.expert_installed"),
    ("ui_menu_cache_kept", C, '\t\tif (strncmp(de->d_name, "luci-indexcache", 15)) continue;', "\t\tcontinue;", "sbx", "uimenu",
     "sbx:uimenu.cache_dropped"),
    ("ui_menu_stale_kept", C, '\t\tif (unlink(UE_UI_MENU) && errno != ENOENT) res = "failed";', '\t\tif (0) res = "failed";', "sbx", "uimenu",
     "sbx:uimenu.simple_removed"),
    # W922 (TASKS #657 D2 step 4): a restore runs the configuration's migration table (the retired gpon.ploam.nPassword) once
    ("migrate_not_run", C, "\tconfig_migrate(j);", "\t(void)config_migrate;", "sbx", "migrate", "sbx:migrate.ran_once"),
]
SKIP_COPY = {"scratch"}


def copy_tree(top, dst):
    """the tree with its build/ (minus build/scratch): make in the copy recompiles only what a needle touched.
    Skipped at ANY depth (W1051): a build/scratch (another make's sandboxes, e.g. an out-of-tree B=build/<x> with its
    own build/scratch) and every socket / FIFO / device node — a sandbox's /dev/log socket made copytree raise ENXIO
    and the whole suite read as a Traceback; no make output is ever one"""
    def ign(d, names):
        out = []
        for n in names:
            p = os.path.join(d, n)
            if n == "__pycache__" or (n == "scratch" and os.path.basename(d) == "build"):
                out.append(n)
                continue
            try:
                st = os.lstat(p)
            except FileNotFoundError:
                out.append(n)          # vanished between listdir and copy (a sandbox being torn down)
                continue
            if stat.S_ISSOCK(st.st_mode) or stat.S_ISFIFO(st.st_mode) or stat.S_ISBLK(st.st_mode) or stat.S_ISCHR(st.st_mode):
                out.append(n)
        return out
    shutil.copytree(top, dst, symlinks=True, ignore=ign)


def apply(dst, f, needle, repl):
    p = os.path.join(dst, f)
    s = open(p).read()
    if s.count(needle) != 1:
        return "needle occurs %d times in %s" % (s.count(needle), f)
    open(p, "w").write(s.replace(needle, repl))
    return None


def unit_run(a, tree, out):
    os.makedirs(out, exist_ok=True)
    # the unit test's sources as make lists them (UE_PURE, src/unit_env/tool.mk) — never re-modelled here (W908: a hand list
    # missed a file the tool.mk gained)
    srcs = ["src/unit_env/test/ue_test.c"] + mkvars.mkvars(tree, "UE_PURE")["UE_PURE"] + a.pure.split()
    cc = a.host_cc.split() + ["-I" + os.path.join(tree, "lib"), "-I" + os.path.join(tree, "src/unit_env"),
                              "-I" + os.path.join(tree, "src/common"), "-I" + os.path.join(tree, "src/config_onu"),
                              "-I" + os.path.join(tree, "src/sfp_i2c")]
    exe = os.path.join(out, "ue_test")
    r = subprocess.run(cc + ["-o", exe] + [os.path.join(tree, s) for s in srcs], stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    if r.returncode:
        return None, "build failed: " + r.stdout.decode()[-600:]
    vec = os.path.join(out, "vec")
    subprocess.run([sys.executable, os.path.join(a.top, "src/unit_env/test/ue_vectors.py"), vec], check=True)
    r = subprocess.run([exe, vec], stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    return r.returncode, r.stdout.decode(errors="replace")


def sbx_run(a, tree, out, case, build=True):
    if build:
        r = subprocess.run(["make", "-C", tree, "build/mips/omng", "build/mips/unit_env_cut", "build/mips/sfp_i2c.sbx"] + a.make_vars,
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        if r.returncode:
            return None, "build failed: " + r.stdout.decode()[-800:]
    # W876 follow-up: the tree's own sfp_i2c.sbx (a mutant of sfp_i2c.c's -R is rebuilt there; else the copied build/ is current)
    sfp = os.path.join(tree, "build/mips/sfp_i2c.sbx") if os.path.exists(os.path.join(tree, "build/mips/sfp_i2c.sbx")) else a.sfp
    r = subprocess.run([sys.executable, os.path.join(a.top, "src/unit_env/test/ue_sbx.py"),
                        "--omng", os.path.join(tree, "build/mips/omng"), "--cut", os.path.join(tree, "build/mips/unit_env_cut"),
                        "--root", a.root, "--status-check", os.path.join(a.top, "src/common/status_check.py"),
                        "--upgrade-sh", os.path.join(tree, "src/unit_env/files/unit_env-upgrade.sh"), "--platform-sh", a.platform_sh,
                        "--sfp", sfp, "--work", os.path.join(out, "sbx"), "--only", case], stdout=subprocess.PIPE,
                       stderr=subprocess.STDOUT)
    return r.returncode, r.stdout.decode(errors="replace")


def rsbx_run(a, tree, out, case, build=True):
    if build:
        r = subprocess.run(["make", "-C", tree, "build/mips/omng", "build/mips/unit_env_cut"] + a.make_vars,
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        if r.returncode:
            return None, "build failed: " + r.stdout.decode()[-800:]
    r = subprocess.run([sys.executable, os.path.join(a.top, "src/unit_env/test/reset_sbx.py"),
                        "--omng", os.path.join(tree, "build/mips/omng"), "--cut", os.path.join(tree, "build/mips/unit_env_cut"),
                        "--root", a.root, "--status-check", os.path.join(a.top, "src/common/status_check.py"),
                        "--hook", os.path.join(tree, "src/unit_env/files/unit_env-preinit.sh"), "--co", a.co,
                        "--work", os.path.join(out, "rsbx"), "--only", case], stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    return r.returncode, r.stdout.decode(errors="replace")


def esbx_run(a, tree, out, case, build=True):
    if build:
        r = subprocess.run(["make", "-C", tree, "build/mips/omng", "build/mips/unit_env_cut"] + a.make_vars,
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        if r.returncode:
            return None, "build failed: " + r.stdout.decode()[-800:]
    r = subprocess.run([sys.executable, os.path.join(a.top, "src/unit_env/test/envtest_sbx.py"),
                        "--omng", os.path.join(tree, "build/mips/omng"), "--cut", os.path.join(tree, "build/mips/unit_env_cut"),
                        "--root", a.root, "--status-check", os.path.join(a.top, "src/common/status_check.py"),
                        "--work", os.path.join(out, "esbx"), "--only", case], stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    return r.returncode, r.stdout.decode(errors="replace")


def ufault_run(a, tree, out):
    """tests/uenv_fault.py (from the UNMUTATED tree) against the mutant copy's uenv_fault binary; its "FAIL <tag>" lines name the
    start (the mutant's want is "uenv_fault: rebuild": a FAIL line of a rebuild start)"""
    r = subprocess.run(["make", "-C", tree, "build/mips/uenv_fault"] + a.make_vars, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    if r.returncode:
        return None, "build failed: " + r.stdout.decode()[-800:]
    env = dict(os.environ, QEMU_CPU=os.environ.get("QEMU_CPU", "34Kf"))     # the -mdsp userland (the Makefile exports the same)
    r = subprocess.run([sys.executable, os.path.join(a.top, "tests/uenv_fault.py"), os.path.join(tree, "build/mips/uenv_fault"),
                        os.path.join(out, "uenv_fault.w"), "--quick"], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=env)
    t = r.stdout.decode(errors="replace")
    hit = any(l.startswith("FAIL ") and " rebuild" in l for l in t.splitlines())
    return r.returncode, t + ("\nFAIL uenv_fault: rebuild \n" if hit else "")


def one(a, m):
    name, f, needle, repl, side, case, want = m
    out = os.path.join(a.work, name)
    tree = os.path.join(out, "tree")
    if os.path.lexists(out):
        shutil.rmtree(out)
    copy_tree(a.top, tree)
    err = apply(tree, f, needle, repl)
    if err:
        return name, "BROKEN", err
    if side == "unit":
        rc, text = unit_run(a, tree, out)
    elif side == "esbx":
        rc, text = esbx_run(a, tree, out, case)
    elif side == "ufault":
        rc, text = ufault_run(a, tree, out)
    elif side in ("rsbx", "rsbxsh"):
        rc, text = rsbx_run(a, tree, out, case, build=(side == "rsbx"))
    else:
        rc, text = sbx_run(a, tree, out, case, build=(side == "sbx"))
    if rc is None:
        return name, "BROKEN", text
    caught = ("FAIL %s " % want) in (text + " ") or ("FAIL %s\n" % want) in text
    shutil.rmtree(tree, ignore_errors=True)
    return name, "caught" if caught else "SURVIVED", "" if caught else text[-600:]


def check_catchers(top):
    """--check-catchers (bless pre-flight, no build): every `unit` mutant's named check is a literal of ue_test.c — a check removed
    or renamed leaves its mutant reported SURVIVED two hours into the mutants suite (r681: package K replaced
    ue:same.setting_deleted). rc 0 every catcher present, 1 one is gone (named)"""
    t = open(os.path.join(top, "src/unit_env/test/ue_test.c"), encoding="utf-8").read()
    gone = [(m[0], m[6]) for m in MUTANTS if m[4] == "unit" and '"%s"' % m[6] not in t]
    for name, chk in gone:
        print("ue_mutate: %s names %s, which ue_test.c no longer has" % (name, chk))
    n = sum(1 for m in MUTANTS if m[4] == "unit")
    print("ue_mutate --check-catchers: %s — %d unit mutant(s), %d catcher(s) gone" % ("FAIL" if gone else "PASS", n, len(gone)))
    return 1 if gone else 0


def main():
    if sys.argv[1:2] == ["--check-catchers"]:
        sys.exit(check_catchers(sys.argv[2] if len(sys.argv) > 2 else os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..")))
    ap = argparse.ArgumentParser()
    ap.add_argument("--top", required=True)
    ap.add_argument("--work", required=True)
    ap.add_argument("--root", required=True)
    ap.add_argument("--host-cc", required=True)
    ap.add_argument("--pure", required=True)
    ap.add_argument("--make-vars", default="")
    ap.add_argument("--platform-sh", required=True)
    ap.add_argument("--co", required=True, help="build/mips/config_onu.vie (reset_sbx.py's addip case: `config_onu boot lan` step C, W880)")
    ap.add_argument("--sfp", default="", help="build/mips/sfp_i2c.sbx (ue_sbx's own_cycle boot chain; W876)")
    ap.add_argument("--only", default="")
    a = ap.parse_args()
    a.top = os.path.abspath(a.top)
    a.make_vars = a.make_vars.split()
    if os.path.lexists(a.work):
        shutil.rmtree(a.work)
    os.makedirs(a.work)
    # the control: the unmutated copy passes everything the mutants key on
    ctl = os.path.join(a.work, "control")
    copy_tree(a.top, os.path.join(ctl, "tree"))
    rc, text = unit_run(a, os.path.join(ctl, "tree"), ctl)
    if rc != 0:
        print("BROKEN PROBE: the unmutated unit test fails:\n" + str(text)[-800:])
        return 2
    rc, text = sbx_run(a, os.path.join(ctl, "tree"), ctl, "")
    if rc != 0:
        print("BROKEN PROBE: the unmutated sandbox fails:\n" + str(text)[-1500:])
        return 2
    rc, text = rsbx_run(a, os.path.join(ctl, "tree"), ctl, "", build=False)
    if rc != 0:
        print("BROKEN PROBE: the unmutated reset sandbox fails:\n" + str(text)[-1500:])
        return 2
    # (W846) the env test's cases the mutants key on (the ~4-min cut sweep is not one of them: test-unit_env-envtest runs it)
    for case in sorted({m[5] for m in MUTANTS if m[4] == "esbx"}):
        rc, text = esbx_run(a, os.path.join(ctl, "tree"), ctl, case, build=False)
        if rc != 0:
            print("BROKEN PROBE: the unmutated env-test sandbox fails (%s):\n" % case + str(text)[-1500:])
            return 2
    rc, text = ufault_run(a, os.path.join(ctl, "tree"), ctl)
    if rc != 0:
        print("BROKEN PROBE: the unmutated uenv_fault fails:\n" + str(text)[-1500:])
        return 2
    shutil.rmtree(ctl, ignore_errors=True)
    ms = [m for m in MUTANTS if not a.only or m[0] in a.only.split(",")]
    res = test_slots.pmap(lambda m: one(a, m), ms, label="ue_mutate", rss_mb=400)
    bad = 0
    for (name, verdict, detail), m in zip(res, ms):
        print("ue_mutate: %-22s %-8s (%s %s)" % (name, verdict, m[4], m[6]))
        if verdict != "caught":
            bad += 1
            print("   " + detail.replace("\n", "\n   ")[-700:])
    print("ue_mutate: %d/%d mutants caught" % (len(ms) - bad, len(ms)))
    if any(v == "BROKEN" for _, v, _ in res):
        return 2
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
