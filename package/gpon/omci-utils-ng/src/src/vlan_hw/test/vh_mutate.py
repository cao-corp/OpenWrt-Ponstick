#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""vh_mutate.py — every vlan_hw rule is load-bearing (TASKS #542): each mutant below, applied to a COPY of the sources,
must make its NAMED assertion fail (vh_test's "vh: …" lines, or vh_sbx.py's "vh.*" checks); the unmutated copy must pass first.

    vh_mutate.py --top <omci-utils-ng> --work <dir> [--qemu Q] [--only a,b]

The unit test and the sandbox are built in the copy by the Makefile's own commands for build/host/vh_test and
build/mips/vlan_hw.sbx (mutlib.compile_cmd), never a source list of this file's.

rc 0 every mutant caught · 1 a mutant survived · 2 BROKEN PROBE (a needle not found exactly once, a build failed, the
unmutated copy failed). ⛔ Every delete is under --work.
#512: after the control, the mutants run in parallel through tools/test_slots.py (the machine-wide pool) — each in its own
copy (m_<name>, its own sbxroot); their lines are printed in MUTANTS order once all have ended, and a BROKEN mutant stops the
report at its place, as before.
"""
import argparse, os, shutil, subprocess, sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "tools"))
import mutlib  # noqa: E402
import test_slots  # noqa: E402  (#512: the machine-wide case pool)

UNIT_T, SBX_T, LIBNG = "build/host/vh_test", "build/mips/vlan_hw.sbx", "build/mips/libng.a"


class Broken(Exception):
    """a BROKEN line: printed in its place, then rc 2"""

# (name, file (relative to --top), needle, replacement, where: "unit" | "sbx", the assertion that must fail)
MUTANTS = [
    ("gate_off", "src/vlan_hw/vh.c", "\tif (!verb || !vh_verb_ok(verb)) return -1;", "\tif (!verb) return -1;",
     "unit", "vh: cmd: every verb outside the table is refused"),
    ("never_check_off", "src/vlan_hw/vh.c", '\t{ "gpetr", "COP/MBX" },', '\t{ "gpetr", "COP/MBX" },\n\t{ "onurg", "IND" },',
     "unit", "vh: never-list: every never-list verb is refused by vh_cmd",
     ("\tif (ngd_live_verb_forbidden(verb)) return -1;", "\t(void)ngd_live_verb_forbidden;")),
    ("tr_row_unbounded", "src/vlan_hw/vh.c", "\tif (!vh_table_rows(table) || row >= vh_table_rows(table)) return -1;",
     "\tif (!vh_table_rows(table)) return -1;", "unit",
     "vh: tr: any other table, any row outside the table refused (an unmasked row would change the command)"),
    ("tr_any_table", "src/vlan_hw/vh.c", "\tif (!vh_table_rows(table) || row >= vh_table_rows(table)) return -1;", "\tif (row >= 1024u) return -1;",
     "unit", "vh: tr: any other table, any row outside the table refused (an unmasked row would change the command)"),
    ("tr_via_vh_cmd", "src/vlan_hw/vh.c", '\tif (str_eq(verb, "gpetr")) return -1;', "", "unit", "vh: tr: the one-argument builder refuses gpetr"),
    ("pe_printed_reversed", "src/vlan_hw/vh.c", "\t{ 67, 8, 8, false },", "\t{ 67, 8, 8, true },", "sbx", "vh.section:lan_ports"),
    ("cop_not_unreversed", "src/vlan_hw/vh.c", "\t{ 41, 128, 2, true },", "\t{ 41, 128, 2, false },", "sbx", "vh.section:ext_vlans_heads"),
    ("end_bit_ignored", "src/vlan_hw/vh.c", "\t\t\tif (B(r[1], 30)) {", "\t\t\tif (0) {", "unit",
     "vh: walk: rules read until the end bit, at most 64, a treatment only for a valid rule"),
    ("max_vlans_65", "src/vlan_hw/vh.c", "k < VH_MAX_VLANS && ptr + k < VH_RULE_ROWS", "k <= VH_MAX_VLANS && ptr + k < VH_RULE_ROWS", "unit",
     "vh: bounds: without an end bit a set stops after 64 rows (ONU_GPE_MAX_VLANS), invalid rows skipped"),
    ("past_table_end", "src/vlan_hw/vh.c", "k < VH_MAX_VLANS && ptr + k < VH_RULE_ROWS", "k < VH_MAX_VLANS && ptr + k <= VH_RULE_ROWS", "unit",
     "vh: bounds: a set never reads past the rule table's last row (1023)"),
    ("invalid_rule_decoded", "src/vlan_hw/vh.c", "\t\t\tif (r[1] >> 31) {", "\t\t\tif (1) {", "sbx", "vh.commands_exact"),
    ("single_tag_inner_filter", "src/vlan_hw/vh.c", "if (n >= 1) { has_vid = o.vid_en; vid = o.vid; has_prio = o.prio_en; prio = o.prio; }",
     "if (n >= 1) { has_vid = in.vid_en; vid = in.vid; has_prio = in.prio_en; prio = in.prio; }", "sbx", "vh.rules_decoded"),
    ("copy_name_swapped", "src/vlan_hw/vh.c", 'if (n == 1 && want_outer) return "inner";', 'if (n == 1 && !want_outer) return "inner";', "sbx",
     "vh.rules_decoded"),
    ("tag_order_swapped", "src/vlan_hw/vh.c", "\t\t\tif (ta.treat <= 10) add[na++] = &ta;\n\t\t\tif (tb.treat <= 10) add[na++] = &tb;",
     "\t\t\tif (tb.treat <= 10) add[na++] = &tb;\n\t\t\tif (ta.treat <= 10) add[na++] = &ta;", "sbx", "vh.rules_decoded"),
    ("no_tag_only_15", "src/vlan_hw/vh.c", "\t\t\tif (ta.treat <= 10) add[na++] = &ta;", "\t\t\tif (ta.treat < 15) add[na++] = &ta;", "unit",
     "vh: rule: treatments 11-15 add no tag (taga 11 skipped, tagb on top)"),
    ("keep_outer_inverted", "src/vlan_hw/vh.c", "keep_outer = !B(t1, 25)", "keep_outer = B(t1, 25)", "unit",
     "vh: rule: the oracle-named fields (W642 §1.2/§1.3), raw in data order"),
    ("lan_void_followed", "src/vlan_hw/vh.c", "if (!row(io, VH_TBL_LAN_PORT, l, d) || !(d[0] >> 31)) continue;",
     "if (!row(io, VH_TBL_LAN_PORT, l, d)) continue;", "sbx", "vh.section:lan_ports"),
    ("lan_upstream_port_word3", "src/vlan_hw/vh.c", "B(d[4], 7), F(d[4], 0, 7),", "B(d[4], 7), F(d[3], 0, 7),", "unit",
     "vh: walk: LAN ports: valid rows only, their five ext VLAN pointers (W642 §1.6) and the upstream bridge port (w4)"),
    ("bp_filter_enable_ignored", "src/vlan_hw/vh.c", 'put_u_or_null(sb, "ingress_filter", B(d[3], 1), F(d[2], 16, 7));',
     'put_u_or_null(sb, "ingress_filter", true, F(d[2], 16, 7));', "sbx", "vh.section:bridge_ports"),
    ("filters_all_read", "src/vlan_hw/vh.c", "\t\tif (!W->tf_used[k]) continue;\n", "", "sbx", "vh.commands_exact"),
    ("sets_all_read", "src/vlan_hw/vh.c", "\t\tif (!W->ev_used[i]) continue;\n", "", "sbx", "vh.commands_exact"),
    ("us_ev_enable_bit", "src/vlan_hw/vh.c", "\t\tbool en = B(us[0], 15);", "\t\tbool en = B(us[0], 14);", "sbx", "vh.section:gem_ports"),
    ("ds_ev_index_bits", "src/vlan_hw/vh.c", 'put_ev(sb, "ext_vlan", en, F(ds[2], 13, 7), true, F(ds[2], 10, 2));',
     'put_ev(sb, "ext_vlan", en, F(ds[2], 12, 7), true, F(ds[2], 10, 2));', "sbx", "vh.section:gem_ports"),
    ("dead_ignored", "src/qos_hw/qh.c", "\t\tio->dead = true;                                  /* the device went away: stop, say so */\n", "",
     "sbx", "vh.vanish"),
    ("unnamed_mask_wide", "src/vlan_hw/vh.c", "#define RULE_W1_NAMED 0xE3FBFFFFu", "#define RULE_W1_NAMED 0xE3FFFFFFu", "sbx", "vh.rules_decoded"),
    ("ethertype_first_of_many", "src/vlan_hw/vh.c", 'ne == 1 ? ETHN[eth[0]] : NULL', 'ne >= 1 ? ETHN[eth[0]] : NULL', "sbx", "vh.rules_decoded"),
    ("inner_filter_on_single", "src/vlan_hw/vh.c", 'put_u_or_null(sb, "inner_vid", n == 2 && in.vid_en, in.vid);',
     'put_u_or_null(sb, "inner_vid", in.vid_en, in.vid);', "sbx", "vh.rules_decoded"),
    ("nodev_rc0", "src/qos_hw/qh_main.c", "\t\trc = 2;\n", "", "sbx", "vh.nodev_rc2"),
    ("usage_rc0", "src/qos_hw/qh_main.c", "\treturn 2;\n}\n\nstatic long call", "\treturn 0;\n}\n\nstatic long call", "sbx",
     "vh.usage_rc2:--nope"),
]

COPY = ["src/vlan_hw", "src/qos_hw", "src/common", "src/omci_ngd", "lib"]
# single files the copied trees import (2026-10-21: omci_ngd's sandbox needs tools/host_starve.py since W837 — without it
# the unmutated copy failed and every run read BROKEN PROBE)
COPY_FILES = ["tools/host_starve.py"]


def sh(cmd, cwd):
    p = subprocess.run(cmd, shell=True, cwd=cwd, capture_output=True, text=True)
    return p.returncode, p.stdout + p.stderr


def build_and_run(a, d, where):
    """build the copy in d; run the unit test or the sandbox; returns (rc, output) or raises Broken on a build failure"""
    unit = os.path.join(d, "vh_test")
    sbx = os.path.join(d, "vlan_hw.sbx")
    try:                                   # the copy's relative paths: the command runs in d
        mutlib.rebuild(d, a.unit_base, UNIT_T, {}, unit)
    except mutlib.Broken as e:
        raise Broken("vh_mutate: BROKEN: host build\n" + str(e)[-1500:])
    if where == "unit":
        return sh(unit, d)
    try:                                   # libng.a is the tree's own build
        mutlib.rebuild(d, a.sbx_base, SBX_T, {LIBNG: os.path.join(a.top, LIBNG)}, sbx)
    except mutlib.Broken as e:
        raise Broken("vh_mutate: BROKEN: MIPS build\n" + str(e)[-1500:])
    root = os.path.join(d, "sbxroot")
    os.makedirs(root)
    return sh("python3 %s/src/vlan_hw/test/vh_sbx.py --root %s --bin %s --omng %s --unit %s" %
              (d, root, sbx, os.path.join(a.top, "build/mips/omng"), unit), d)


def fresh(a, name):
    d = os.path.join(a.work, name)
    if os.path.isdir(d):
        shutil.rmtree(d)
    os.makedirs(d)
    for c in COPY:
        shutil.copytree(os.path.join(a.top, c), os.path.join(d, c), ignore=shutil.ignore_patterns("__pycache__"))
    for f in COPY_FILES:
        os.makedirs(os.path.dirname(os.path.join(d, f)), exist_ok=True)
        shutil.copy2(os.path.join(a.top, f), os.path.join(d, f))
    return d


def failed(out, want, where):
    return ("FAIL " + want) in out if where == "unit" else ("FAIL " + want) in out


def main():
    ap = argparse.ArgumentParser()
    for k in ("--top", "--work"):
        ap.add_argument(k, required=True)
    ap.add_argument("--qemu", default="qemu-mips-static")
    ap.add_argument("--only", default="")
    a = ap.parse_args()
    try:
        a.unit_base = mutlib.compile_cmd(a.top, UNIT_T, "src/vlan_hw/vh.c")
        a.sbx_base = mutlib.compile_cmd(a.top, SBX_T, "src/vlan_hw/vlan_hw.c")
    except mutlib.Broken as e:
        print("vh_mutate: BROKEN PROBE: %s" % e)
        return 2
    a.work = os.path.realpath(a.work)
    if a.work.count("/") < 3:
        print("vh_mutate: BROKEN PROBE: --work too shallow")
        return 2
    # the mips lib names build/mips/libng.a by absolute path; the rest relative to the copy
    only = set(x for x in a.only.split(",") if x)
    d = fresh(a, "control")
    for where in ("unit", "sbx"):
        try:
            rc, out = build_and_run(a, d, where)
        except Broken as e:
            print(e); return 2
        if rc != 0:
            print("vh_mutate: BROKEN PROBE: the unmutated copy fails (%s)\n%s" % (where, out[-2000:]))
            return 2

    def mutant(m):
        """-> ("broken" | "caught" | "survived", the text to print); nothing is printed here"""
        name, rel, needle, repl, where, want = m[:6]
        d = fresh(a, "m_" + name)
        edits = [(rel, needle, repl)] + ([(rel, m[6][0], m[6][1])] if len(m) > 6 else [])
        for f, nd, rp in edits:
            p = os.path.join(d, f)
            s = open(p).read()
            if s.count(nd) != 1:
                return "broken", "vh_mutate: BROKEN PROBE: mutant %s: needle found %d times in %s" % (name, s.count(nd), f)
            open(p, "w").write(s.replace(nd, rp))
        try:
            rc, out = build_and_run(a, d, where)
        except Broken as e:
            return "broken", str(e)
        caught = rc != 0 and failed(out, want, where)
        text = "%s mutant %s -> %s" % ("ok  " if caught else "SURVIVED", name, "caught (%s)" % want if caught else "NOT caught")
        if not caught:
            text += "\n" + out[-1200:]
        shutil.rmtree(d)
        return ("caught" if caught else "survived"), text

    sel = [m for m in MUTANTS if not only or m[0] in only]
    survived = 0
    n = 0
    for status, text in test_slots.pmap(mutant, sel, rss_mb=400, label="vh_mut"):
        if status == "broken":
            print(text); return 2
        n += 1
        survived += status == "survived"
        print(text)
    print("vh_mutate: %d mutants, %d survived" % (n, survived))
    return 1 if survived else 0


if __name__ == "__main__":
    sys.exit(main())
