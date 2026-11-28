#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""ident_mutate.py — every behaviour of the D17 identity rules (DECISIONS.md D17, TASKS #462, W510) is load-bearing: each
mutant below removes or inverts ONE behaviour in a COPY of the tree and must make its NAMED test fail.

  kind "ident"  config_onu rebuilt from the mutated copy, then ident_test.py --only <cases>: each named case must
                FAIL (and the run's rc must be 1, not 2)
  kind "host"   one host unit test (ASan/UBSan) rebuilt from the mutated copy and run: it must exit non-zero with a
                FAIL line naming the assertion
  kind "cred"   config_onu rebuilt from the mutated copy, then cred_test.py --only <rows> with the REAL sfp_i2c (--sfp, its
                unmutated sandbox build): each named row must FAIL (W922: the host-identity hand-over and the anchors, whose
                effects are the env and the configuration — what cred_test reads, not ident_test)
  kind "credsfp" as "cred", with sfp_i2c's sandbox build ALSO rebuilt from the mutated copy (src/sfp_i2c/test/sbx_mut.py: the
                exact compile line `make -n` prints) — for the rules config_onu and sfp_i2c share (sfp_img.c) or sfp_i2c's own half
                of a credential path (W1036: the auth-mode byte after factoryreset / a clear)

A CONTROL run of the unmutated copy (every ident case, every host test) must pass first; a needle that does not occur
exactly once is BROKEN (rc 2), never a pass. Nothing outside --work is written; the copy is deleted per mutant.

usage: ident_mutate.py --top <omci-utils-ng> --work <abs dir ending in /config_onu_ident_mut> --cc <cross gcc>
                       --strip <cross strip> --cflags "<STATICFL + MTD switch>" --ldflags "<LDSTATIC>"
                       --argrec <build/mips/co_argrec> --omcidstub <build/mips/co_omcidstub> [--hostcc gcc]
                       [--sfp <build/mips/sfp_i2c.sbx>] [--only name,...]
rc 0 every mutant caught · 1 a mutant survived · 2 BROKEN
"""
import argparse, os, re, shutil, subprocess, sys

sys.dont_write_bytecode = True
HOST_FL = ["-std=gnu11", "-O1", "-g", "-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-Wall", "-Wextra",
           "-Wno-unused-parameter", "-Ilib", "-DHOST_TEST"]

# the source lists as MAKE expands them (tools/mkvars.py; never re-modelled from tool.mk text: a hand copy missed co_stall*.c,
# #583; a one-line regex lost ngd_live.c / -Isrc/rules, W872, and $(CO_BOOT), 2026-10-25): config_onu's standalone program
# (CO_PROG, repo-relative — built inside the mutated tree copy), its pure half (CO_PURE), omng's include list, and omci_ngd's
# host unit test (NGD_INC + NGD_PURE)
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "tools"))
import mkvars  # noqa: E402
_MK = mkvars.mkvars(os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..")),
                    "CO_PROG", "CO_PURE", "OMNG_INC", "NGD_INC", "NGD_PURE", "PURE_SRC")
_NGD_INC, _NGD_PURE = _MK["NGD_INC"], _MK["NGD_PURE"]
# the pure library tier the host tests link (make's PURE_SRC: a hand copy here lacked lib/gpon/cli_join.c once cb_pure.c — in
# CO_PURE — called it, W917, so the co_img control stopped linking and the whole harness read BROKEN; found by W922)
PURE = _MK["PURE_SRC"]

HOST_TESTS = {
    # (omio_apply / omio_entry: lib_hook's host tests, deleted with src/omci_io — TASKS #632 step 3; their mutants are RETIRED)
    "ngd": (_NGD_INC, ["src/omci_ngd/test/ngd_test.c"] + _NGD_PURE + PURE, []),
    "co_img": (["-Isrc/config_onu"], ["src/config_onu/test/co_test.c"] + _MK["CO_PURE"] +
               ["src/sfp_i2c/sfp_img.c"] + PURE, ["VEC"]),
}
CO = "src/config_onu/config_onu.c"
KN = "src/config_onu/co_knobs.c"
ID = "src/common/omng_ident.h"
# name, file, needle, replacement, kind, target (ident case names, or a host test + the FAIL text it must print)
MUTANTS = [
    ("no_nul_decode", ID, "if (s[0] == '\\\\' && s[1] == '0') {", "if (0) {", "ident", ["decode_nul_padding"]),
    ("no_hex_decode", ID, "} else if (s[0] == '\\\\' && s[1] == 'x'", "} else if (0 && s[1] == 'x'", "ident", ["decode_hex"]),
    ("write_unchanged", CO, "\tif (!memcmp(ew, ec, f->len)) return 0;\n", "\n", "ident",
     ["default_emptyfield", "unchanged_both", "unchanged_literal_5c30"]),
    ("raw_not_effective", CO, "\tmemcpy(out, b[0] ? b : f->dflt, f->len);", "\tmemcpy(out, b, f->len);", "ident",
     ["default_emptyfield", "default_sparelike"]),
    ("nserial_gate", CO, "\tif (id_desired(f, want, text, cap, quiet)) return -1;",
     "\tif (id_desired(f, want, text, cap, quiet)) return -1;\n\t{ char ns[CO_V]; co_uci_get(\"gpon.onu.nSerial\", ns, "
     "sizeof ns); if (!ns[0]) return 0; }", "ident", ["set_both_no_gate"]),
    ("mib_gate", CO, "\tif (id_desired(f, want, text, cap, quiet)) return -1;",
     "\tif (id_desired(f, want, text, cap, quiet)) return -1;\n\t{ char mc[CO_V]; co_uci_get(\"gpon.onu.mib_customized\", "
     "mc, sizeof mc); if (!str_eq(mc, \"1\")) return 0; }", "ident", ["set_both_no_gate"]),
    ("no_tail_zero_check", CO, "\tif (!omng_ident_tail_zero(out, f->len)) {", "\tif (0) {", "ident",
     ["refuse_byte_after_nul"]),
    ("no_fits_check", CO, "\tif (!omng_ident_fits(text, f->len)) {", "\tif (0) {", "ident", ["refuse_too_long"]),
    ("load_overwrites", CO, "\t\tco_uci_set(\"gpon.onu.nSerial\", v);\n\t}", "\t\tco_uci_set(\"gpon.onu.nSerial\", v);\n"
     "\t\tco_uci_set(\"gpon.onu.equipment_id\", v);\n\t}", "ident", ["load_keeps_identity"]),
    # (W908, D2: the migration's mutants — mig_not_from_eeprom, mig_keeps_marker, mig_commit_unchecked, mig_ignores_custom_mib,
    #  mig_ignores_mangled, mig_pending_applied — went with id_migrate)
    # TASKS #493 (W722): the identity is written only from a gpon file config_onu could read, after its own changes were saved
    ("anchor_commit_unchecked", CO, "if (dirty && co_uci_commit(\"gpon.onu\") < 0) {",
     "if (dirty && co_uci_commit(\"gpon.onu\") < 0 && 0) {", "ident", ["anchor_commit_fails"]),
    ("gpon_unreadable_ok", CO, "\tif (!e) return true;\n\tstatic bool said;", "\tif (1) return true;\n\tstatic bool said;", "ident",
     ["unreadable_gpon"]),
    # TASKS #574 (W727): `reload` writes nothing from a gpon file it cannot read
    ("reload_unreadable_ok", CO, "\tif (!e) return true;\n\tco_log(\"Settings not applied",
     "\tif (1) return true;\n\tco_log(\"Settings not applied", "ident", ["reload_unreadable_creds", "reload_missing_gpon"]),
    # ---- TASKS #620: the Save & Apply hands over to omcid's in-process reload (ident_test's hand-over / I2 cases)
    ("no_handover", CO, "\tomcid_handover(live);", "\t(void)live;", "ident",
     ["reload_vendor_handover", "reload_nochange_handover", "fold_one_handover"]),
    ("handover_when_unreadable", CO, "\t\tco_knob_lct_vlan();\n\t\treturn;", "\t\tco_knob_lct_vlan();\n\t\t(void)0;", "ident",
     ["reload_unreadable_creds", "reload_missing_gpon"]),
    ("cred_never_asked", CO, "\tomcid_handover(live);", "\tomcid_handover(false);", "ident",
     ["live_sn_handover", "live_both_handover"]),
    # W922 (TASKS #657 D2 step 2): no `sfp_i2c -g` before the hand-over — its env mirror is gone, and a failing -g no longer holds
    # the credentials back (the pre-W922 gate, put back, must fail; "cred_despite_g_failure" / "loid_no_env_sync" tested the
    # -g step itself: RETIRED below)
    ("g_gate_back", CO, "\tomcid_handover(live);",
     "\t{ static char gg[256]; omcid_handover(live && co_sfp_i2c_get(gg, sizeof gg) == 0); }", "ident",
     ["live_g_fails", "live_sn_handover"]),
    # W922 step 3: the EEPROM serial is a VIEW — a reload writes it when the STORED image's bytes differ, never compared with the
    # env's anchor
    # (the pre-W922 rule put back: the configured text compared with the env's nSerial — a mutant that stops the reload's write
    # altogether trips ident_test's own control, control_write, and reads BROKEN)
    ("sn_view_env_compare", CO, "\tif (sn[0] && (init || !a2_serial_stored(sn))) {",
     "\tif (sn[0] && (init || ({ char e_[CO_V]; co_env_get(\"nSerial\", e_, sizeof e_); !str_eq(e_, sn); }))) {", "ident",
     ["reload_sn_view_repair", "reload_sn_view_holds"]),
    ("sn_view_always_written", CO, "\tif (sn[0] && (init || !a2_serial_stored(sn))) {", "\tif (sn[0]) {", "ident",
     ["reload_sn_view_holds"]),
    # W922 step 2: the anchors are config_onu's, at every reload
    ("anchors_not_on_reload", CO, "\t\tanchors_persist(true);", "\t\t(void)0;", "cred",
     ["w922_reload_set_then_remove", "w922_host_serial_ploam"]),
    ("anchors_no_clear", CO, "\t} else if (r == CO_ID_BLANK && may_clear && cred_removed(\"gpon.onu.ploam_password\")",
     "\t} else if (0 && r == CO_ID_BLANK && may_clear && cred_removed(\"gpon.onu.ploam_password\")", "cred",
     ["w922_reload_set_then_remove"]),
    # W1036: config_onu reads the LOID pair TRIMMED (gpon_keys.h BLANKS: co_uci_get drops the blanks at either end — W1165,
    # TASKS #747: the trim moved there from omng_loid_config, where it was a second one on omcid's path) — the anchors' read
    # taken RAW again
    ("loid_untrimmed", CO, "\t\tif (co_uci_get(OMNG_LOID_KEY(i), raw, sizeof raw) == 0) src = omng_loid_config(",
     "\t\tif (co_uci_get_raw(OMNG_LOID_KEY(i), raw, sizeof raw) == 0) src = omng_loid_config(", "cred",
     ["w1036_loid_blanks_trimmed"]),
    # W1036 (W1042 4a): factoryreset / a removed serial's clear write the factory serial in THE env form (co_sn_config's
    # 4 characters + 8 hex digits), never -g's 16-hex notation
    ("factory_serial_raw_form", CO, "\tif (fac[0] && co_sn_config(fac, out) != CO_ID_SET) out[0] = 0;",
     "\tif (fac[0] && co_sn_config(fac, out) == CO_ID_SET) memcpy(out, fac, strlen(fac) + 1);", "cred",
     ["loid586_pw_factoryreset", "loid586_loid_factoryreset", "w922_reload_set_then_remove"]),
    # W1036 (W1044 O1): the auth-mode byte A2[232] follows the PLOAM password field — a clear (factoryreset, a host -s "" / -X 00)
    # leaves the factory mode 0, never 2; a clear in LOID mode writes nothing; a stored "mode 2 over an empty field" is healed
    ("pw_clear_mode2", "src/sfp_i2c/sfp_img.c", "\treturn prev == 2 ? 0 : prev;", "\treturn 2;", "credsfp",
     ["loid586_pw_factoryreset", "w1036_host_pw_clear_text", "w1036_host_pw_clear_hex"]),
    ("set_field_mode2", "src/sfp_i2c/sfp_i2c.c", "\t\tu8 m = val ? 2 : !dev_get8(1, 232, &pp) ? sfp_pw_write_mode(buf, pp, &wr) : 0;",
     "\t\tu8 m = 2;\n\t\t(void)val; (void)pp;", "credsfp",
     ["loid586_pw_factoryreset", "w1036_host_pw_clear_text", "w1036_host_pw_clear_hex"]),
    ("pw_clear_loid_written", "src/sfp_i2c/sfp_img.c", "\t\t*write = false;", "\t\t*write = true;", "credsfp",
     ["w1036_pw_clear_in_loid_mode"]),
    ("mode2_empty_not_healed", CO, "img[232] == 2 && !sfp_pw_has_value(img + 191)) {",
     "img[232] == 2 && 0 && !sfp_pw_has_value(img + 191)) {", "cred", ["w1036_pw_mode2_empty_heals", "w1036_host_pw_clear"]),
    # W922 step 3: `host_identity` — a host write of the A2 identity becomes the configuration
    ("host_same_retaken", CO, "\t\t\tr = co_sn_config(raw, cur) == CO_ID_SET && str_eq(cur, t) ? 0 : 1;", "\t\t\tr = 1;", "cred",
     ["w922_host_same"]),
    ("host_serial_unchecked", CO, "\t\tif (sfp_a2_serial(img, v, &bad, &ctrl) == 1 && co_sn_config(v, t) == CO_ID_SET) {",
     "\t\tif ((sfp_a2_serial(img, v, &bad, &ctrl), co_sn_config(v, t), 1)) {", "cred", ["w922_host_refused"]),
    ("host_pw_any_mode", CO, "\t\tif (img[232] == 2) {\n\t\t\tu8 cb[CO_PLOAM_LEN]", "\t\tif (1) {\n\t\t\tu8 cb[CO_PLOAM_LEN]",
     "cred", ["w922_host_mode_refused"]),
    ("host_pw_text_only", CO, "\t\t\t\t\tif (hex) co_uci_set(\"gpon.onu.ploam_password_fmt\", \"hex\");",
     "\t\t\t\t\tif (0) co_uci_set(\"gpon.onu.ploam_password_fmt\", \"hex\");", "cred", ["w922_host_ploam_hex"]),
    ("host_no_event", CO, "\tint e = co_run(argv, 15000);", "\tint e = 0;\n\t(void)argv;", "cred",
     ["w922_host_serial_ploam", "w922_host_loid", "w922_host_vendor"]),
    ("host_not_committed", CO, "\tif (co_uci_commit(\"gpon.onu\") < 0) {\n\t\tco_log(\"The router's change",
     "\tif (0) {\n\t\tco_log(\"The router's change", "cred", ["w922_host_serial_ploam", "w922_host_loid"]),
    ("host_event_failure_ok", CO, "\tif (e) {\n\t\tco_log(\"The router wrote the %s into the module's EEPROM: saved",
     "\tif (0) {\n\t\tco_log(\"The router wrote the %s into the module's EEPROM: saved", "cred", ["w922_host_event_fails"]),
    ("live_no_probe", CO, "\tbool live = co_onu_typed(FIO_GTC_SN_GET, probe, 8) == 0;",
     "\tbool live = true;", "ident", ["live_no_driver"]),
    ("live_never", CO, "\tbool live = co_onu_typed(FIO_GTC_SN_GET, probe, 8) == 0;", "\tbool live = false;",
     "ident", ["live_sn_handover", "live_pw_handover"]),
    ("cred_not_running_silent", CO, "\t\tif (cred)\n\t\t\tco_log(\"GPON serial / PLOAM password not applied live: omcid is not",
     "\t\tif (0)\n\t\t\tco_log(\"GPON serial / PLOAM password not applied live: omcid is not", "ident",
     ["live_not_running"]),
    # (TASKS #672, W975: iop_hold's and the recipe request's mutants — doc_any_pid, hold_*, recipe_* — went with the verb and the
    #  phase: their code is deleted)
    ("no_hup_fallback", CO, "\tint k = co_omcid_hup(pid);", "\tint k = -1;", "ident", ["reload_ubus_fails_hup"]),
    ("label_unchecked", CO, "\t\tok = (*s >= 'a' && *s <= 'z')", "\t\tok = 1 || (*s >= 'a' && *s <= 'z')", "ident",
     ["pr_bad_label"]),
    # TASKS #666 / #672 (W975): the OMCC coherence check at the Save & Apply
    ("omcc_coherence_skipped", CO, "\t\tomcc_coherence();", "\t\t(void)omcc_coherence;", "ident", ["reload_omcc_incoherent"]),
    ("no_cap_line", CO, "\tsb_puts(&sb, \"cap reregister\\n\");", "", "ident", ["apply_rules_decl"]),
    ("process_restart_when_stopped", CO, "\tif (pid0 <= 0) {\n\t\tco_log(\"%s; omcid is not running", "\tif (0) {\n\t\tco_log(\"%s; omcid is not running",
     "ident", ["pr_not_running"]),
    ("process_restart_no_new_pid", CO, "\tif (pid1 <= 0) {\n\t\tco_log(\"%s: omcid restart FAILED", "\tif (0) {\n\t\tco_log(\"%s: omcid restart FAILED",
     "ident", ["pr_failed"]),
    ("process_restart_no_capture", CO, "\tbool stall = ok && (str_eq(by, \"monitor-fifo_overflow\")",
     "\tbool stall = 0 && (str_eq(by, \"monitor-fifo_overflow\")", "ident", ["pr_stall_capture", "pr_fifo_label"]),
    # (lib_mib_gate / lib_active_mib: RETIRED below — TASKS #632 step 3)
    # (ngd_wake_parse: RETIRED by W1023 — omci_ngd's cfg parse, which decoded ont_version for lib_hook's page, is deleted)
    # TASKS #495: init skips credential writes only when the stored image already holds exactly their result
    ("creds_always_skip", CO, "\tbool same = any && !bad && !memcmp(want, img, sizeof img);", "\tbool same = any;", "ident",
     ["init_creds_pw_changed_writes", "init_creds_mode_wrong_writes", "init_creds_hex_differs_writes"]),
    ("creds_never_skip", CO, "\tif (init_creds_stored()) {", "\tif (0) {", "ident",
     ["init_creds_stored_nowrite", "init_loid_only_stored_nowrite"]),
    ("creds_no_mode", CO, "\t\twant[232] = mode[i];", "", "ident", ["init_creds_mode_wrong_writes"]),
    ("live_sn_cli_trap", "src/config_onu/co_pure.c",
     "\tif (strstr(v, \"-h\") || strstr(v, \"/h\") || strstr(v, \"-?\")) return -1;\n", "", "host",
     ("co_img", "boot serial refused")),
    ("live_pw_boot_any_count", "src/config_onu/co_pure.c",
     "\tif (co_npassword_bytes(v, out, &n) == CO_NPW_TOKENS && n == CO_PLOAM_LEN) return 0;",
     "\tif (co_npassword_bytes(v, out, &n) > CO_NPW_EMPTY) return 0;", "host", ("co_img", "boot password refused")),
    ("render_no_escape", ID, "if (c < 0x20 || c > 0x7e || c == '\\\\') {", "if (c < 0x20 || c > 0x7e) {", "host",
     ("co_img", "render")),
    # TASKS #559: the identity anchor copies the flash identity into a blank config, and never clobbers a user value
    ("no_anchor", CO, "\tid_anchor();", "\tif (0) id_anchor();", "ident", ["anchor_fresh_from_env"]),
    ("anchor_clobbers_user", CO, "\t\tif (co_uci_get(f->key, cfg, sizeof cfg) == 0) continue;",
     "\t\tif (co_uci_get(f->key, cfg, sizeof cfg), 0) continue;", "ident", ["anchor_keeps_user_value"]),
    # the PLOAM password's Text / Hex notation (co_pure.h; IMPL_CONFIG_ONU.md §3 F6): the padding, every byte of the env
    # decoded, the byte-safe -X path, the untrimmed compare, the notation option watched, the value never logged, #495 in hex
    ("ploam_pad_space", "src/config_onu/co_pure.c", "\t\tmemcpy(out, val, n);                        /* the rest stays 0x00: the padding */",
     "\t\tmemset(out, ' ', CO_PLOAM_LEN);\n\t\tmemcpy(out, val, n);", "host", ("co_img", "ploam encode")),
    ("ploam_nul_truncates", "src/config_onu/co_pure.c", "\t\t\tout[j++] = (u8)v;                      /* a 0x00 is a byte like any other",
     "\t\t\tif (!v) break;\n\t\t\tout[j++] = (u8)v;                      /* a 0x00 is a byte like any other", "host",
     ("co_img", "nPassword [")),
    ("ploam_never_hexarg", CO, "\t\t\tif (tail) {\n\t\t\t\tco_ploam_hex(nb, arg, sizeof arg);", "\t\t\tif (0 && tail) {\n\t\t\t\tco_ploam_hex(nb, arg, sizeof arg);",
     "ident", ["init_creds_hex_differs_writes"]),
    # TASKS #621 Step 4: the reload's password write is creds_reconcile's cr_run (init keeps apply_ploam_password)
    ("cr_never_hexarg", CO, "\tif (c->idx == 11 && c->tail) {", "\tif (0 && c->idx == 11 && c->tail) {", "ident",
     ["ploam_hex_nul_uses_X"]),
    # D38 (W818): the reload's credential line carries the value; masked again it fails, and so does a text with a space
    # printed raw (the export's patterns would read only its first word)
    ("cr_value_masked", CO, "\t\tco_log(\"Setting %s: %s.\", c->name, pw ?", "\t\tco_log(\"Setting %s: %s.\", c->name, 1 ? \"<set>\" : pw ?",
     "ident", ["ploam_text_symbols_untrimmed", "ploam_hex_nul_uses_X", "loid_logged"]),
    ("cred_shown_never_hex", CO, "\tfor (u32 i = 0; i < n && !hex; i++)", "\tfor (u32 i = 0; i < 0 && !hex; i++)",
     "ident", ["ploam_text_symbols_untrimmed", "loid_space_logged_hex"]),
    ("loid_value_masked", CO, "\tconst char *shown = secret ? cred_shown(", "\tconst char *shown = secret ? \"<set>\" : 0 ? cred_shown(",
     "ident", ["loid_logged_init"]),
    ("ploam_trimmed_compare", CO, "\t}\n\tco_uci_get_raw(\"gpon.onu.ploam_password\", raw, sizeof raw);",
     "\t}\n\tco_uci_get(\"gpon.onu.ploam_password\", raw, sizeof raw);",
     "ident", ["ploam_text_trailing_space_is_a_change"]),
    # the notation decides the bytes: a reload that ignores it reads a hex value as (invalid) text and writes nothing
    ("ploam_fmt_ignored", CO, "\tint r = co_ploam_bytes(fmt, raw, st[2].field);",
     "\tint r = co_ploam_bytes(\"\", raw, st[2].field);", "ident", ["ploam_hex_nul_uses_X", "ploam_hex_trailing_nul_uses_s"]),
    # ---- TASKS #621 Step 4 (W798): the transaction's own rules, each load-bearing
    ("cr_longest_tail", CO, "\t\t\tint k = 2;", "\t\t\tint k = 0;", "ident", ["tx_pw_change_alone"]),
    ("cr_clear_without_record", CO, "\treturn str_eq(r, \"set\") && !cred_is_set(key);", "\treturn !cred_is_set(key);", "ident",
     ["tx_cred_absent_no_record_kept"]),
    ("cr_clear_never", CO, "\treturn str_eq(r, \"set\") && !cred_is_set(key);", "\treturn 0 && str_eq(r, \"set\");", "ident",
     ["tx_cred_removed_cleared", "tx_loid_removed_cleared"]),
    ("reboot_once_every_save", CO, "\t\tif (act_changed()) cmd_reboot_delay();", "\t\tif (act_changed() || 1) cmd_reboot_delay();",
     "ident", ["tx_reboot_once_not_again"]),
    ("anchor_without_record", CO, "\tif (!was[0]) return false;\n\tintent_val(key, now, sizeof now);\n\treturn !str_eq(now, was);",
     "\tif (!was[0]) return true;\n\tintent_val(key, now, sizeof now);\n\treturn !str_eq(now, was);", "ident",
     ["tx_anchor_no_record"]),
    ("anchor_never", CO, "\tintent_val(key, now, sizeof now);\n\treturn !str_eq(now, was);",
     "\tintent_val(key, now, sizeof now);\n\treturn 0 && !str_eq(now, was);", "ident", ["tx_anchor_user_change"]),
    # W1036 (R5 #1): network.lct is the ONE source — the env is made equal to it at every apply (only what differs is written)
    ("lct_net_unchanged_written", CO, "\t\t\tif (!str_eq(addr, old)) {\n\t\t\t\tco_log(\"Setting IP Address: %s.\", addr);",
     "\t\t\tif (1) {\n\t\t\t\tco_log(\"Setting IP Address: %s.\", addr);", "ident", ["tx_lct_addr_equal_nowrite"]),
    ("lct_net_never", CO, "\t * configuration that names none must not overwrite — the section header). Each writes only what differs from the env. */\n"
     "\tapply_lct_net();", "\t * configuration that names none must not overwrite — the section header). Each writes only what differs from the env. */\n"
     "\t(void)0;", "ident", ["tx_lct_addr_changed", "tx_lct_addr_unchanged_kept", "tx_lct_addr_no_record"]),
    # (user_change_without_record retired by W1036: the LCT address no longer reads the intent record — R5 #1 — so it was the same
    # mutation of user_changed as anchor_without_record above)
    ("knob_o1_not_quiet", KN, "\t\t    en == (u32)want)\n\t\t\treturn;", "\t\t    en == (u32)want && 0)\n\t\t\treturn;", "ident",
     ["tx_knobs_quiet"]),
    # W908 F-J: the Save & Apply's and the boot's ONE implementation (co_lct_mac_apply)
    ("lct_mac_always_written", KN, "\tif (!(st == 0 && lanpmcg_mac(g_kr, cur) && !memcmp(cur, t->mac, 6))) {",
     "\tif (1 || !(st == 0 && lanpmcg_mac(g_kr, cur) && !memcmp(cur, t->mac, 6))) {", "ident", ["tx_lct_mac_same"]),
    ("lct_mac_never", KN, "\t\tok = onu_sh(args);\n\t\tif (announce) co_log(\"LCT MAC filter",
     "\t\t(void)args;\n\t\tif (announce) co_log(\"LCT MAC filter", "ident", ["tx_lct_mac_rewritten"]),
    ("ploam_value_masked", CO, "\t\t\tco_log(\"Setting %s: %s.\", \"Ploam Password\", cred_shown(",
     "\t\t\tco_log(\"Setting %s: %s.\", \"Ploam Password\", 1 ? \"<set>\" : cred_shown(", "ident",
     ["init_ploam_value_logged", "init_ploam_hex_tail_logged"]),
    ("ploam_creds_text_fill", CO, "\t\t\tmemcpy(want + f->off, pw, CO_PLOAM_LEN);", "\t\t\tsfp_field_fill(want + f->off, f, v[i]);",
     "ident", ["init_creds_stored_hex_nowrite"]),
    # ---- TASKS #605 (W872): the discovery power stepping knob (sn_power_cycling): only '1' is on; a Save & Apply writes only on
    #      a difference; the read-back accepts the kernel's Y/N
    ("snpc_on_value_inverted", KN, '\tconst char *want = gk_flag("gpon.onu.sn_power_cycling", opt) ? "1" : "0";\n\tif (!exists(SNPC_PARAM)) {',
     '\tconst char *want = gk_flag("gpon.onu.sn_power_cycling", opt) ? "0" : "1";\n\tif (!exists(SNPC_PARAM)) {', "ident",
     ["snpc_boot_absent", "snpc_boot_on"]),
    ("snpc_reconcile_writes_always", KN, "\t\tif (str_eq(param_bool(rb), want)) return;", "\t\t(void)0;", "ident",
     ["snpc_reload_same"]),
    ("snpc_not_in_boot_knobs", KN, "\tco_knob_lan_policer();\n\tco_knob_sn_power_cycling();\n\tco_knob_host_shaper();\n}",
     "\tco_knob_lan_policer();\n\tco_knob_host_shaper();\n}", "ident", ["snpc_boot_on", "snpc_reload_on"]),
    # ---- W1154: the host path limit knob (host_shaper): only '1' limits, kbit/s scaled to the driver's bytes/s, a refused value
    #      falls back to 7.5.1's, a Save & Apply writes only on a difference
    ("hshp_not_in_boot_knobs", KN, "\tco_knob_sn_power_cycling();\n\tco_knob_host_shaper();\n}",
     "\tco_knob_sn_power_cycling();\n}", "ident", ["hshp_boot_on_default", "hshp_reload_on"]),
    ("hshp_kbps_not_scaled", KN, '\t\tsnprintf(want, sizeof want, "%u,%u", kbps * 125u, bytes);',
     '\t\tsnprintf(want, sizeof want, "%u,%u", kbps, bytes);', "ident", ["hshp_boot_on_default", "hshp_boot_on_values"]),
    ("hshp_refused_value_used", KN, "%u %s is used instead\", why, def, unit);\n\t\treturn def;",
     "%u %s is used instead\", why, def, unit);\n\t\treturn (unsigned)co_atoi(v);", "ident", ["hshp_boot_refused"]),
    ("hshp_reconcile_writes_always", KN,
     "\tif (g_reconcile && cat_file(HOST_SHP_PARAM, have, sizeof have) && str_eq(have, want)) return;", "\t(void)0;", "ident",
     ["hshp_reload_same"]),
]

# mutants retired, each with its verdict (never dropped silently)
RETIRED = {
    "cred_despite_g_failure": "W922 (TASKS #657 D2 step 2): the reload runs no `sfp_i2c -g` before the hand-over, so there is no "
                              "-g result to gate on; its successor g_gate_back puts the old gate back and must fail",
    "loid_no_env_sync": "W922 (TASKS #657 D2 step 2): the reload's -g env sync is gone — config_onu writes the env anchors itself "
                        "(anchors_persist); anchors_not_on_reload / anchors_no_clear are its mutants (kind cred)",
    "lib_mib_gate": "TASKS #632 step 3 (W830): omio_apply.c — lib_hook's floor, where D17's ONU-G version rewrite had no "
                    "mib_customized gate — is not shipped since N2.1 and is deleted; the shipped floor (the policy stage) is "
                    "held equal to the PINNED omio_apply.c by grid_test, whose mib_customized grid rows are that gate's check",
    "lib_active_mib": "TASKS #632 step 3 (W830): lib_hook.so's 'the table can change a message' switch (omio_entry.c) is "
                      "deleted with the .so; OUR omcid's policy stage has no such switch (pol_may_touch, pol_mutants.py)",
}


def sh(cmd, cwd, **kw):
    return subprocess.run(cmd, cwd=cwd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace", **kw)


def copy_tree(top, dst):
    if os.path.exists(dst):
        shutil.rmtree(dst)
    os.makedirs(dst)
    for d in ("lib", "src", "tools"):
        shutil.copytree(os.path.join(top, d), os.path.join(dst, d),
                        ignore=shutil.ignore_patterns("__pycache__", "*.pyc", "sandbox_*"))



def build_img(a, root, sbx=False):
    """the shipped config_onu (--cflags as given), or with sbx its SANDBOX build (tool.mk: MTD switch 0 +
    CONFIG_ONU_SANDBOX — the driver CLI a recorder), both from the mutated copy"""
    out = os.path.join(root, "config_onu.sbx" if sbx else "config_onu")
    src = _MK["CO_PROG"]
    fl = a.cflags.split()
    if sbx:
        fl = [f for f in fl if not f.startswith("-DCONFIG_ONU_MTD_WRITE")] + ["-DCONFIG_ONU_MTD_WRITE=0",
                                                                               "-DCONFIG_ONU_SANDBOX"]
    # -Wno-error: a mutant may leave a function unused (the real build keeps -Werror)
    cmd = [a.cc] + fl + ["-Wno-error", "-Isrc/config_onu"] + _MK["OMNG_INC"] + a.ldflags.split() + [
        "-o", out + ".full"] + src + [
        os.path.join(a.top, "build/mips/libng.a"), "-lm"]
    p = sh(cmd, root)
    if p.returncode:
        return None, p.stdout[-800:]
    p = sh([a.strip, "-o", out, out + ".full"], root)
    return (out, "") if p.returncode == 0 else (None, p.stdout)


def build_both(a, root):
    binp, err = build_img(a, root)
    if not binp:
        return None, err
    sbxp, err = build_img(a, root, sbx=True)
    return ((binp, sbxp), "") if sbxp else (None, err)


def run_ident(a, root, binp, cases):
    work = os.path.join(root, "work")
    p = sh([sys.executable, os.path.join(root, "src/config_onu/test/ident_test.py"), "--bin", binp[0], "--sbx", binp[1],
            "--argrec", a.argrec,
            "--omcidstub", a.omcidstub,
            "--work", work, "--src", os.path.join(root, "src/config_onu")] + (["--only", ",".join(cases)] if cases else []),
           root)
    res = {}
    for ln in p.stdout.splitlines():
        m = re.match(r"(\S+)\s+(PASS|FAIL|BROKEN)\b", ln)
        if m:
            res[m.group(1)] = m.group(2)
    return p.returncode, res, p.stdout


def run_cred(a, root, binp, rows, sfp=None):
    """W922: cred_test.py --only <rows> with this copy's config_onu and the REAL sfp_i2c sandbox build (sfp: a mutant's own)"""
    work = os.path.join(root, "build/scratch/config_onu_cred")          # cred_test refuses any other suffix
    os.makedirs(work, exist_ok=True)
    p = sh([sys.executable, os.path.join(root, "src/config_onu/test/cred_test.py"), "--co", binp[0], "--sbx", binp[1],
            "--sfp", sfp or a.sfp, "--omcidstub", a.omcidstub, "--argrec", a.argrec, "--src", os.path.join(root, "src/config_onu"),
            "--work", work, "--only", "^(%s)$" % "|".join(re.escape(r) for r in rows)], root)
    res = {}
    for ln in p.stdout.splitlines():
        m = re.match(r"^(\S+)\s+(PASS|FAIL|BROKEN)\b", ln)
        if m:
            res[m.group(1)] = m.group(2)
    return p.returncode, res, p.stdout


def run_host(a, root, name):
    fl, srcs, extra = HOST_TESTS[name]
    out = os.path.join(root, name + "_test")
    p = sh([a.hostcc] + HOST_FL + fl + ["-o", out] + srcs, root)
    if p.returncode:
        return None, p.stdout[-800:]
    args = [out] + ([os.path.join(a.top, "build/scratch/config_onu_vectors")] if "VEC" in extra else [])
    p = sh(args, root)
    return p.returncode, p.stdout


def main():
    ap = argparse.ArgumentParser()
    for k in ("top", "work", "cc", "strip", "cflags", "ldflags", "argrec", "omcidstub"):
        ap.add_argument("--" + k, required=True)
    ap.add_argument("--hostcc", default="gcc")
    ap.add_argument("--sfp", default="", help="build/mips/sfp_i2c.sbx: the kind cred mutants' EEPROM tool (W922)")
    ap.add_argument("--only", default="")
    a = ap.parse_args()
    a.work = os.path.abspath(a.work)
    if not a.work.endswith("/config_onu_ident_mut"):
        print("ident_mutate: BROKEN: --work must end in /config_onu_ident_mut")
        return 2
    if not os.path.isfile(os.path.join(a.top, "build/scratch/config_onu_vectors/goi/cases.txt")):
        print("ident_mutate: BROKEN: run `make build/scratch/config_onu_vectors/goi/cases.txt` first")
        return 2
    only = set(x for x in a.only.split(",") if x)
    # CONTROL
    root = os.path.join(a.work, "control")
    copy_tree(a.top, root)
    binp, err = build_both(a, root)
    if not binp:
        print("ident_mutate: BROKEN: control build failed\n" + err)
        return 2
    rc, res, out = run_ident(a, root, binp, [])
    if rc != 0 or not res or any(v != "PASS" for v in res.values()):
        print("ident_mutate: BROKEN: the unmutated copy does not pass ident_test\n" + out[-1500:])
        return 2
    for name in HOST_TESTS:
        hrc, hout = run_host(a, root, name)
        if hrc != 0:
            print("ident_mutate: BROKEN: the unmutated copy fails host test %s\n%s" % (name, (hout or "")[-800:]))
            return 2
    cred_rows = sorted(set(r for m in MUTANTS if m[4] in ("cred", "credsfp") and (not only or m[0] in only) for r in m[5]))
    if cred_rows:
        if not a.sfp or not os.path.isfile(a.sfp):
            print("ident_mutate: BROKEN: the cred mutants need --sfp <build/mips/sfp_i2c.sbx>")
            return 2
        crc, cres, cout = run_cred(a, root, binp, cred_rows)
        if crc != 0 or any(cres.get(r) != "PASS" for r in cred_rows):
            print("ident_mutate: BROKEN: the unmutated copy does not pass cred_test %s\n%s" % (cred_rows, cout[-1500:]))
            return 2
    print("control: ident_test %d cases PASS, cred_test %d rows PASS, host tests %s PASS" % (
        len(res), len(cred_rows), ", ".join(HOST_TESTS)))
    shutil.rmtree(root)
    survived = n = 0
    for name, f, needle, repl, kind, target in MUTANTS:
        if only and name not in only:
            continue
        n += 1
        root = os.path.join(a.work, name)
        copy_tree(a.top, root)
        path = os.path.join(root, f)
        text = open(path).read()
        if text.count(needle) != 1:
            print("%-24s BROKEN: needle occurs %d times in %s" % (name, text.count(needle), f))
            return 2
        open(path, "w").write(text.replace(needle, repl))
        if kind == "ident":
            binp, err = build_both(a, root)
            if not binp:
                print("%-24s BROKEN: build failed: %s" % (name, err))
                return 2
            rc, res, out = run_ident(a, root, binp, target)
            caught = rc == 1 and all(res.get(c) == "FAIL" for c in target)
            detail = "rc %d, %s" % (rc, " ".join("%s=%s" % (c, res.get(c)) for c in target))
        elif kind in ("cred", "credsfp"):
            binp, err = build_both(a, root)
            if not binp:
                print("%-24s BROKEN: build failed: %s" % (name, err))
                return 2
            sfp = None
            if kind == "credsfp":
                sys.path.insert(0, os.path.join(a.top, "src/sfp_i2c/test"))
                import sbx_mut
                try:
                    sfp = sbx_mut.build(a.top, sbx_mut.SBX, sbx_mut.mutlib.Mutant(name, [(f, needle, repl)]), root)
                except sbx_mut.mutlib.Broken as e:
                    print("%-24s BROKEN: sfp_i2c.sbx: %s" % (name, e))
                    return 2
            rc, res, out = run_cred(a, root, binp, target, sfp)
            if any(res.get(c) not in ("PASS", "FAIL") for c in target):
                print("%-24s BROKEN: cred_test did not run its rows\n%s" % (name, out[-1200:]))
                return 2
            caught = rc == 1 and all(res.get(c) == "FAIL" for c in target)
            detail = "rc %d, %s" % (rc, " ".join("%s=%s" % (c, res.get(c)) for c in target))
        else:
            test, text_needed = target
            hrc, hout = run_host(a, root, test)
            if hrc is None:
                print("%-24s BROKEN: build failed: %s" % (name, hout))
                return 2
            caught = hrc != 0 and any(("FAIL" in ln and text_needed in ln) for ln in hout.splitlines())
            detail = "%s rc %d" % (test, hrc)
        print("%-24s %s  (%s)" % (name, "CAUGHT" if caught else "SURVIVED", detail))
        survived += not caught
        shutil.rmtree(root)
    print("ident_mutate: %d mutants, %d caught, %d survived" % (n, n - survived, survived))
    return 1 if survived else 0


if __name__ == "__main__":
    sys.exit(main())
