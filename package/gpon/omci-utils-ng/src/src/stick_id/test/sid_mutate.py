#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""sid_mutate.py — the mutation half of `make test-stick_id` (TASKS #640, W847): each C mutant of sid_core.c (or of a library
it reads through: lib/mtd/mtd.c, the mtdparts= parser since W908) must make a NAMED check of sid_test.py fail. TEST ONLY.

    sid_mutate.py --top <omci-utils-ng> --work DIR --qemu Q
                  [--tester-logs DIR]

Each mutant is built as a HOST core (sid_host.c + the mutated sid_core.c, ASan/UBSan) and run through sid_test.py's host groups
(maker, board, eeprom, user, corpus). The unmutated core must pass first (the control). A mutant whose text is not found
exactly once is BROKEN (the runner is stale), never skipped. The runner is tools/mutlib.py (mutants in parallel).
rc 0 every mutant caught · 1 one survived · 2 BROKEN PROBE
"""
import argparse, os, re, sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "..", "tools"))
import mutlib  # noqa: E402
CORE = "src/stick_id/sid_core.c"

MUTANTS = [
    # (name, old, new, checks that must FAIL)
    # W1183: the converted G-010S-A — each piece of the conversion rule load-bearing
    ("conv_env_ignored", "same = v && vl == strlen(b->conv_val[k]) && !memcmp(v, b->conv_val[k], vl);", "same = true;",
     ["board.cig_converted_needs_no_reset", "board.cig_converted_needs_kernel1"]),
    ("conv_env_prefix", "same = v && vl == strlen(b->conv_val[k]) && !memcmp(v, b->conv_val[k], vl);",
     "same = v && vl >= 3 && !memcmp(v, b->conv_val[k], 3);", ["board.cig_converted_needs_no_reset"]),
    ("conv_map_ignored", "same = !o->parts[i].rest && o->parts[i].size_k == b->conv_map[i];", "same = true;",
     ["board.cig_converted_needs_map"]),
    ("conv_not_the_row", "\t\t\to->converted = true;\n\t\t\to->map_row = o->uboot_row;", "\t\t\to->converted = true;",
     ["board.cig_converted"]),
    ("conv_off", "\t\tif (same) {\n\t\t\to->converted = true;", "\t\tif (0) {\n\t\t\to->converted = true;",
     ["board.cig_converted", "board.cig_converted_restoring"]),
    ("conv_text_plain", "if (o->converted)", "if (0)",
     ["board.cig_converted_text"]),
    # W1169 (TASKS #749): the omci_version value-prefix mark, the model's vendor match
    ("value_prefix_ignored", "return v && vl >= ml && !memcmp(v, r->marker, ml) ? 1 : 0;", "return v ? 1 : 0;",
     ["eeprom.w1169_model_cloned_version_is_no_mark"]),
    ("model_ignores_vendor", "if (o->maker_vendor && b->model_vendor[i] && str_eq(b->model_vendor[i], o->maker_vendor)) {",
     "if (o->maker_vendor) {", ["eeprom.w1169_model_huawei"]),
    # W1291: the EEPROM verdict is the census, safety from the guard; TASKS #893 b: the chip's A0h judged by its identifier
    # (chip_valid) and, as a fact of its own, its two checksums (chip_cc_ok) — one mutant per fact
    ("census_ignored", 'o->eeprom_verdict = c.v[0] == SFP_CENSUS_OCCUPIED ? "chip" : c.v[0] == SFP_CENSUS_FREE ? "emulated" : "undecided";',
     'o->eeprom_verdict = "emulated";', ["eeprom.occupied", "eeprom.unknown"]),
    ("census_not_run_counts", '\tif (c.ran) {\n\t\to->census[0] = W[c.v[0]];', '\tif (1) {\n\t\to->census[0] = W[c.v[0]];',
     ["eeprom.not_run"]),
    ("chip_valid_no_identifier", 'o->chip_valid = in->chip_a0[0] == 0x03 && in->chip_a0[1] == 0x04;', 'o->chip_valid = 1;',
     ["eeprom.chip_invalid"]),
    ("chip_cc_ok_base_only", 'o->chip_cc_ok = base == in->chip_a0[63] && ext == in->chip_a0[95];',
     'o->chip_cc_ok = base == in->chip_a0[63];', ["eeprom.chip_badext"]),
    # TASKS #783 + #886: the chip's text — only on a chip board, each field from its own bytes, the serial only in chip_sn
    ("chip_text_chipless", '\t\tif (str_eq(o->eeprom_verdict, "chip")) {\n\t\t\tsfp_a0v_render(SFP_A0V_NAME',
     '\t\tif (1) {\n\t\t\tsfp_a0v_render(SFP_A0V_NAME', ["eeprom.chip_text_chipless"]),
    ("chip_pn_is_serial", "sfp_a0v_render(SFP_A0V_PN, in->chip_a0,", "sfp_a0v_render(SFP_A0V_SN, in->chip_a0,",
     ["eeprom.chip_text", "eeprom.chip_serial_only_chip_sn"]),
    ("chip_vendor_is_serial", "sfp_a0v_render(SFP_A0V_NAME, in->chip_a0,", "sfp_a0v_render(SFP_A0V_SN, in->chip_a0,",
     ["eeprom.chip_text", "eeprom.chip_serial_only_chip_sn"]),
    ("chip_text_never", "\t\t\to->chip_text = true;", "\t\t\to->chip_text = false;", ["eeprom.chip_text"]),
    ("contention_ignored", '\t\tif (o->contention[k] && c.foreign_ack[k] >= 2) o->safety = "collision";', '\t\t(void)k;',
     ["eeprom.collision", "eeprom.collision_a2"]),
    ("collision_on_one_count", '\t\tif (o->contention[k] && c.foreign_ack[k] >= 2) o->safety = "collision";',
     '\t\tif (o->contention[k]) o->safety = "collision";', ["eeprom.contention_alone"]),
    ("collision_across_banks", '\t\tif (o->contention[k] && c.foreign_ack[k] >= 2) o->safety = "collision";',
     '\t\tif (o->contention[k] && c.foreign_ack[0] + c.foreign_ack[1] >= 2) o->safety = "collision";',
     ["eeprom.contention_other_bank"]),
    ("mark_misweighted", "u32 w = h ? 1 : 0;", "u32 w = h;", ["maker.two_swlogs_one_mark"]),
    ("nserial_decides", "const char *v = sid_env_get(in, r->key, &vl);\n\t\tif (!v) return 0;",
     "const char *v = sid_env_get(in, r->key, &vl);\n\t\tif (!v) v = sid_env_get(in, \"nSerial\", &vl);\n\t\tif (!v) return 0;",
     ["user.values_never_decide", "maker.fs_unknown"]),
    ("without_ignored", "if (r->without && sid_env_get(in, r->without, NULL)) return 0;",
     "if (0 && r->without && sid_env_get(in, r->without, NULL)) return 0;", ["maker.user_loid_not_a_mark"]),
    ("gserial_any_vendor", "if (code[0] && !str_eq(code, r->vendor)) {", "if (0) {", ["maker.gserial_other_vendor"]),
    ("factory_on_one_mark", "cnt[0] >= 2 ? \"factory\"", "cnt[0] >= 1 ? \"factory\"", ["maker.probably_gserial"]),
    ("conflict_ignored", "else if (nv > 1) o->maker_verdict = \"conflicting\";", "else if (0) o->maker_verdict = \"conflicting\";",
     ["maker.conflicting"]),
    ("swlog_any_version", "if (vl < 4 || v[0] != 'V' || !is_digit(v[1])) return false;", "out[0] = 0;\n\tif (cap) return true;",
     ["maker.swlog_needs_version"]),
    ("eeprom_from_maker", "\teval_user(in, o);\n",
     "\teval_user(in, o);\n\tif (o->maker_vendor && str_eq(o->eeprom_basis, \"none\")) o->eeprom_verdict = \"emulated\";\n",
     ["eeprom.no_view"]),
    ("one_signal_certain", "\t\to->board_verdict = \"likely\";", "\t\to->board_verdict = \"certain\";",
     ["board.sps_map_only_likely"]),
    ("board_conflict_hidden", "\t\t} else\n\t\t\to->board_verdict = \"conflicting\";",
     "\t\t} else {\n\t\t\to->board_verdict = \"certain\";\n\t\t\to->board_row = o->uboot_row;\n\t\t}",
     ["board.conflicting_tw_sps"]),
    ("mtdparts_first_wins", "if ((size_t)(p - w) >= kl && !memcmp(w, key, kl)) {",
     "if (!val && (size_t)(p - w) >= kl && !memcmp(w, key, kl)) {", ["board.mtdparts_last_wins"], "lib/mtd/mtd.c"),
    ("fits_ignore_eeprom", "\treturn !eeprom_decided(o) || str_eq(b->model_eeprom[i], \"unknown\") || "
                           "str_eq(b->model_eeprom[i], o->eeprom_verdict);",
     "\treturn true;", ["board.g010sp_fits"]),
    ("text_leaks_nserial", "sb_printf(sb, \" boot-loader preboot %s\\n\", in->env_readable ? o->preboot_class : \"unread\");",
     "sb_printf(sb, \" boot-loader preboot %s %s\\n\", in->env_readable ? o->preboot_class : \"unread\", o->nserial_code);",
     ["user.text_no_personal"]),
    ("oui_from_user_decides", "\to->maker_vendor = NULL;\n\tif (!in->env_readable) { o->maker_verdict = \"unknown\"; return; }",
     "\to->maker_vendor = NULL;\n\tif (!in->env_readable) { o->maker_verdict = \"unknown\"; return; }\n"
     "\tif (sid_env_get(in, \"ethaddr\", NULL) && !sid_env_get(in, \"gSerial\", NULL) && !sid_env_get(in, \"omci_loid\", NULL)) "
     "{ o->maker_verdict = \"probably\"; o->maker_vendor = SID_MARKS[0].vendor; return; }",
     ["user.values_never_decide"]),
]


def run_test(a, host, d, groups="maker,board,eeprom,user,corpus"):
    cmd = [sys.executable, os.path.join(HERE, "sid_test.py"), "--host", host, "--work", os.path.join(d, "t"), "--only", groups]
    if a.tester_logs:
        cmd += ["--tester-logs", a.tester_logs]
    if a.real:
        cmd += ["--real", a.real]
    p = mutlib.sh(cmd, timeout=1200, stderr=False)
    return p.rc, set(re.findall(r"^FAIL (\S+)", p.out, re.M)), p.out


def build(a, d, m=None):
    """the host core in d: build/host/sid_host's own command (mutlib.compile_cmd) with m's edits (sid_core.c or a PURE
    library) swapped in"""
    texts = mutlib.mutate_texts(m, lambda f: open(os.path.join(a.top, f)).read()) if m else {}
    swaps = {}                             # build/host/sid_host's own command (a.host_base), each mutated file swapped in
    for f, text in texts.items():
        p = os.path.join(d, os.path.basename(f))
        open(p, "w").write(text)
        swaps[f] = p
    return mutlib.rebuild(a.top, a.host_base, "build/host/sid_host", swaps, os.path.join(d, "sid_host"))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--top", required=True)
    ap.add_argument("--work", required=True)
    ap.add_argument("--qemu")
    ap.add_argument("--tester-logs")
    ap.add_argument("--real")
    a = ap.parse_args()
    a.host_base = mutlib.compile_cmd(a.top, "build/host/sid_host", CORE)      # the rule's own command, never a list of ours
    a.top = os.path.abspath(a.top)

    def control(d):
        rc0, f0, out0 = run_test(a, build(a, d), d)
        if rc0 != 0:
            return "the unmutated core does not pass (%s)\n%s" % (sorted(f0), out0[-800:])

    def one(m, d):
        must = m.row[3]
        r, failed, out = run_test(a, build(a, d, m), d)
        return mutlib.verdict(set(must) <= failed, "— failed %s, required %s" % (sorted(failed)[:6], must))

    muts = [mutlib.Mutant(r[0], [(r[4] if len(r) > 4 else CORE, r[1], r[2])], r) for r in MUTANTS]
    return mutlib.run("sid_mutate", muts, one, control=control, work=os.path.join(os.path.abspath(a.work), "mut"))


if __name__ == "__main__":
    sys.exit(mutlib.main("sid_mutate", main))
