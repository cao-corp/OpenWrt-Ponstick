#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""qh_mutate.py — every qos_hw rule is load-bearing (TASKS #498 phase 5): each mutant below, applied to a COPY of the sources,
must make its NAMED assertion fail (qh_test's "qh: …" lines, or qh_sbx.py's "qh.*" checks); the unmutated copy must pass first.

    qh_mutate.py --top <omci-utils-ng> --work <dir> [--qemu Q] [--only a,b]

The unit test and the sandbox are built in the copy by the Makefile's own commands for build/host/qh_test and
build/mips/qos_hw.sbx (mutlib.compile_cmd), never a source list of this file's.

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

UNIT_T, SBX_T, LIBNG = "build/host/qh_test", "build/mips/qos_hw.sbx", "build/mips/libng.a"


class Broken(Exception):
    """a BROKEN line: printed in its place, then rc 2"""

# (name, file (relative to --top), needle, replacement, where: "unit" | "sbx", the assertion that must fail)
MUTANTS = [
    ("gate_off", "src/qos_hw/qh.c", "\tif (!verb || !qh_verb_ok(verb)) return -1;", "\tif (!verb) return -1;",
     "unit", "qh: cmd: every verb outside the table is refused"),
    ("table_takes_never_verb", "src/qos_hw/qh.c", '\t{ "gpeepcg", "IND" },', '\t{ "gpeepcg", "IND" },\n\t{ "gtcag", "IND" },',
     "unit", "qh: never-list: no qos_hw verb is on the sampler's never-list"),
    ("never_check_off", "src/qos_hw/qh.c", '\t{ "gpeepcg", "IND" },', '\t{ "gpeepcg", "IND" },\n\t{ "onurg", "IND" },',
     "unit", "qh: never-list: every never-list verb is refused by qh_cmd",
     ("\tif (ngd_live_verb_forbidden(verb)) return -1;", "\t(void)ngd_live_verb_forbidden;")),
    ("alloc_255_kept", "src/qos_hw/qh.c", "\t\tif (v[1] == QH_ALLOC_NONE) continue;", "", "sbx", "qh.section:tconts"),
    ("port_127_not_null", "src/qos_hw/qh.c", "\tif (epn >= QH_EPORTS) sb_printf", "\tif (epn > 255u) sb_printf",
     "unit", "qh: walk: T-CONTs: alloc_id 255 dropped, port 127 = null"),
    ("gem_error_kept", "src/qos_hw/qh.c", 'if (get(io, "gpegpg", id) != 1 ||', 'if (get(io, "gpegpg", id) < 0 ||',
     "sbx", "qh.section:gem_ports"),
    ("queue_disabled_kept", "src/qos_hw/qh.c", "v[0] != q || v[1] != 1) continue;", "v[0] != q) continue;",
     "sbx", "qh.section:queues"),
    ("queue_walk_257", "src/qos_hw/qh.c", "for (u32 q = 0; q < QH_QUEUES && !io->dead; q++)",
     "for (u32 q = 0; q <= QH_QUEUES && !io->dead; q++)", "sbx", "qh.commands_exact"),
    ("sched_disabled_kept", "src/qos_hw/qh.c", "c[0] != s || c[1] != 1) continue;", "c[0] != s) continue;",
     "sbx", "qh.section:schedulers"),
    ("shaper_disabled_kept", "src/qos_hw/qh.c", "v[0] != i || v[1] != 1) continue;", "v[0] != i) continue;",
     "sbx", "qh.section:shapers"),
    ("meter_odd_indices", "src/qos_hw/qh.c", "for (u32 m = 0; m < QH_METERS && !io->dead; m += 2)",
     "for (u32 m = 0; m < QH_METERS && !io->dead; m++)", "sbx", "qh.commands_exact"),
    ("eports_all", "src/qos_hw/qh.c", "\t\tif (!W->epn_used[e]) continue;\n", "", "sbx", "qh.section:egress_ports"),
    ("tcont_by_port_off", "src/qos_hw/qh.c", "if (W->tc_valid[i] && (W->tc_reg[i] == t[1] || W->tc_pre[i] == t[1])) tc = (s32)i;",
     "(void)i;", "sbx", "qh.section:queues"),
    ("dead_ignored", "src/qos_hw/qh.c", "\t\tio->dead = true;                                  /* the device went away: stop, say so */",
     "", "sbx", "qh.vanish"),
    ("eio_is_error", "src/qos_hw/qh.c", "\tif (r == -EIO) return 0;\n", "", "unit",
     "qh: errors: a driver refusal (EIO) is an absent object, not an error"),
    ("field_suffix_match", "src/qos_hw/qh.c", "\t\tif (p != reply && !is_ws(p[-1])) continue;   /* \"sbin_enable=\" is not \"enable=\" */\n",
     "", "unit", "qh: parse: a field after its suffix twin"),
    # W631: the GEM port table rows and the queue paths
    ("tr_row_unbounded", "src/qos_hw/qh.c", "(table != QH_TBL_US_GEM && table != QH_TBL_DS_GEM) || row >= QH_GPIX)",
     "(table != QH_TBL_US_GEM && table != QH_TBL_DS_GEM))", "unit",
     "qh: tr: any other table, any row >= 256 refused (an unmasked row would change the COP command)"),
    ("tr_any_table", "src/qos_hw/qh.c", "(table != QH_TBL_US_GEM && table != QH_TBL_DS_GEM) || row >= QH_GPIX)",
     "row >= QH_GPIX)", "unit", "qh: tr: any other table, any row >= 256 refused (an unmasked row would change the COP command)"),
    ("tr_via_qh_cmd", "src/qos_hw/qh.c", '\tif (str_eq(verb, "gpetr")) return -1;', "", "unit",
     "qh: tr: the one-argument builder refuses gpetr"),
    ("words_loose_count", "src/qos_hw/qh.c", "\t\tif (!is_ws(*q)) return false;               /* exactly n words",
     "\t\tif (0) return false;               /* exactly n words", "unit",
     "qh: words: anything but exactly n 8-digit words refused"),
    ("rows_not_unreversed", "src/qos_hw/qh.c", "d[k] = p[n - 1 - k];", "d[k] = p[k];", "sbx", "qh.section:gem_ports"),
    ("us_void_decoded", "src/qos_hw/qh.c", "\tif (!(d[1] >> 31)) {", "\tif (0) {", "sbx", "qh.section:gem_ports"),
    ("ds_void_decoded", "src/qos_hw/qh.c", "\tif (!(d[3] >> 31)) {", "\tif (0) {", "sbx", "qh.section:gem_ports"),
    ("us_tcont_dropped", "src/qos_hw/qh.c", "W->q_kept[q] && W->q_tcont[q] >= 0,", "false,", "sbx", "qh.section:gem_ports"),
    ("ds_bridge_count", "src/qos_hw/qh.c", "nb = ((d[3] >> 12) & 7u) + 1;", "nb = ((d[3] >> 12) & 7u);", "sbx",
     "qh.section:gem_ports"),
    ("shaper_unmapped", "src/qos_hw/qh.c", "if (l[1] < QH_SBINS && W->shaper_at[l[1]] < 0) W->shaper_at[l[1]] = (s16)i;", "", "sbx",
     "qh.section:queues"),
    ("nodev_rc0", "src/qos_hw/qh_main.c", "\t\trc = 2;\n", "", "sbx", "qh.nodev_rc2"),
    ("usage_rc0", "src/qos_hw/qh_main.c", "\treturn 2;\n}\n\nstatic long call", "\treturn 0;\n}\n\nstatic long call", "sbx",
     "qh.usage_rc2:--nope"),
]

COPY = ["src/qos_hw", "src/common", "src/omci_ngd", "lib"]
# single files the copied trees import (2026-10-21: omci_ngd's sandbox needs tools/host_starve.py since W837 — without it
# the unmutated copy failed and every run read BROKEN PROBE)
COPY_FILES = ["tools/host_starve.py"]


def sh(cmd, cwd):
    p = subprocess.run(cmd, shell=True, cwd=cwd, capture_output=True, text=True)
    return p.returncode, p.stdout + p.stderr


def build_and_run(a, d, where):
    """build the copy in d; run the unit test or the sandbox; returns (rc, output) or raises Broken on a build failure"""
    unit = os.path.join(d, "qh_test")
    sbx = os.path.join(d, "qos_hw.sbx")
    try:                                   # the copy's relative paths: the command runs in d
        mutlib.rebuild(d, a.unit_base, UNIT_T, {}, unit)
    except mutlib.Broken as e:
        raise Broken("qh_mutate: BROKEN: host build\n" + str(e)[-1500:])
    if where == "unit":
        return sh(unit, d)
    try:                                   # libng.a is the tree's own build
        mutlib.rebuild(d, a.sbx_base, SBX_T, {LIBNG: os.path.join(a.top, LIBNG)}, sbx)
    except mutlib.Broken as e:
        raise Broken("qh_mutate: BROKEN: MIPS build\n" + str(e)[-1500:])
    root = os.path.join(d, "sbxroot")
    os.makedirs(root)
    return sh("python3 %s/src/qos_hw/test/qh_sbx.py --root %s --bin %s --omng %s --unit %s" %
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
        a.unit_base = mutlib.compile_cmd(a.top, UNIT_T, "src/qos_hw/qh.c")
        a.sbx_base = mutlib.compile_cmd(a.top, SBX_T, "src/qos_hw/qos_hw.c")
    except mutlib.Broken as e:
        print("qh_mutate: BROKEN PROBE: %s" % e)
        return 2
    a.work = os.path.realpath(a.work)
    if a.work.count("/") < 3:
        print("qh_mutate: BROKEN PROBE: --work too shallow")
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
            print("qh_mutate: BROKEN PROBE: the unmutated copy fails (%s)\n%s" % (where, out[-2000:]))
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
                return "broken", "qh_mutate: BROKEN PROBE: mutant %s: needle found %d times in %s" % (name, s.count(nd), f)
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
    for status, text in test_slots.pmap(mutant, sel, rss_mb=400, label="qh_mut"):
        if status == "broken":
            print(text); return 2
        n += 1
        survived += status == "survived"
        print(text)
    print("qh_mutate: %d mutants, %d survived" % (n, survived))
    return 1 if survived else 0


if __name__ == "__main__":
    sys.exit(main())
