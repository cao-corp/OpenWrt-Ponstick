#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""sv_mutate.py — every check of `omng slot_verify` is load-bearing (W840, TASKS #638 step 6): each MUTANT below (one needle of
src/slot_verify, or of the directory walk / decode cache it added to src/slot_inspect, replaced) must make its NAMED check of
sv_test.py FAIL; the unmutated copy must pass every group the mutants use first.

    sv_mutate.py --top <omci-utils-ng> --work <dir> --test-args "--qemu Q --stock2 DIR --ours IMG --hostbin DIR"

The sandbox program is built by the Makefile's OWN rule for build/mips/slot_verify.sbx (mutlib.compile_cmd: `make -n`'s
compiler line, every source of the copied directories swapped in) — no source list or flag set of its own (W1391, TASKS #792).

The runner is tools/mutlib.py (control first, needles exactly once, mutants in parallel, caught mutants' trees removed).
rc 0 every mutant caught · 1 a mutant survived · 2 BROKEN PROBE (the control failing included).
"""
# (the decode cache's own mutants are in src/slot_inspect/test/si_mutate.py: the file CONTENTS are checked there, through
# si_host --cache against the host's extraction; slot_verify reports no content)
import argparse, os, re, shlex, shutil, sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "tools"))
import mutlib  # noqa: E402

# (name, file under src/, needle, replacement, the sv_test check that must FAIL)
MUTANTS = [
    ("files_not_read", "slot_verify/sv_core.c", "int r = ops->read(fs, ents[i].ino, 0, size, count_sink, &c);",
     "int r = 0; c.n = size; (void)count_sink;", "ours.read_all"),
    ("dirs_not_entered", "slot_verify/sv_core.c", "if (ndir >= SV_MAX_DIRS || dp_used + need > SV_DIRPATH_POOL) {", "if (1) {",
     "ours.counts"),
    ("dots_walked", "slot_inspect/si_erofs.c",
     "if ((nlen == 1 && name[0] == '.') || (nlen == 2 && name[0] == '.' && name[1] == '.')) return 0;", "", "ours.counts"),
    ("sb_crc_ignored", "slot_verify/sv_core.c", "return sv_crc32c(0xffffffffu, tmp, n) == want ? 1 : 0;", "(void)want; (void)n; return 1;",
     "flip.superblock"),
    ("dcrc_not_damage", "slot_verify/sv_core.c", " || has_err(s, \"uimage_bad_dcrc\")", "", "flip.kernel"),
    ("walk_failure_not_damage", "slot_verify/sv_core.c", "if (!r->walked || r->w.failed) return \"damaged\";",
     "if (!r->walked) return \"damaged\";", "flip.data_walk"),
    ("compare_blind", "slot_verify/slot_verify.c", "if (memcmp(cmp_a, cmp_b, k)) {", "if (0) {", "ours.compare_differs"),
    ("compare_short", "slot_verify/slot_verify.c", "u64 n = S.rootfs_off + S.rootfs_bytes;", "u64 n = S.rootfs_off;",
     "ours.compare_equal"),
    ("ecc_one_region", "slot_verify/sv_core.c", "while (r < SV_R_N - 1 && a >= e->r_end[r]) r++;", "(void)0;", "ecc.corrected"),
    ("ecc_events_ignored", "slot_verify/sv_core.c", "if (ecc_events(r)) return \"intact_corrected\";", "", "ecc.corrected"),
    ("w25_weak_cells_hidden", "slot_verify/sv_core.c", "if (!r->ecc.supported) list_item(sb, &first, \"weak_cells\");",
     "if (0) list_item(sb, &first, \"weak_cells\");", "ecc.w25q128"),
    ("no_ecc_is_complete", "slot_verify/sv_core.c", " || (r->ecc.supported && !r->ecc.done)", "", "ecc.no_ecc"),
    ("running_guessed", "slot_verify/slot_verify.c", "if (str_eq(want, \"running\")) slot = t.booted;",
     "if (str_eq(want, \"running\")) slot = 0;", "slot.running_unknown"),
    ("erased_not_empty", "slot_verify/sv_core.c", "if (has_err(s, \"slot_erased\")) return \"empty\";", "", "slot.erased"),
    ("readonly_broken", "slot_verify/slot_verify.c", "struct si_dev d = { open(path, O_RDONLY | O_CLOEXEC | O_LARGEFILE) };",
     "struct si_dev d = { open(path, O_RDWR | O_CLOEXEC | O_LARGEFILE) };", "misc.read_only"),
]

TARGET = "build/mips/slot_verify.sbx"
DIRS = ["slot_verify", "slot_inspect", "flash_test", "flash_health", "common"]     # what a mutant may edit, copied whole


def build(a, src, out):
    """the Makefile's rule, every src/<DIRS>/*.c it names compiled from the copy under src"""
    os.makedirs(out, exist_ok=True)
    sbx = os.path.join(out, "slot_verify.sbx")
    swaps = {t: os.path.join(src, t[len("src/"):]) for t in a.base.split()
             if t.endswith(".c") and t.split("/")[:2][-1] in DIRS and t.startswith("src/")}
    if not swaps:
        raise mutlib.Broken("the rule for %s names no source under %s" % (TARGET, DIRS))
    return mutlib.rebuild(a.top, a.base, TARGET, swaps, sbx)


def run_group(a, sbx, group, work):
    cmd = [sys.executable, os.path.join(a.top, "src/slot_verify/test/sv_test.py"), "--sbx", sbx, "--work", work, "--only", group]
    p = mutlib.sh(cmd + shlex.split(a.test_args), timeout=3600, stderr=False)
    return p.rc, re.findall(r"^FAIL (\S+)", p.out, re.M)


def copy_src(a, dst, m=None):
    for dname in DIRS:
        shutil.copytree(os.path.join(a.top, "src", dname), os.path.join(dst, dname),
                        ignore=shutil.ignore_patterns("__pycache__", "test"))
    if m:
        mutlib.apply_once(dst, m)
    return dst


def main():
    ap = argparse.ArgumentParser()
    for k in ("--top", "--work", "--test-args"):
        ap.add_argument(k, required=True)
    ap.add_argument("--only", default="", help="name,name: only these mutants (the control runs their groups)")
    a = ap.parse_args()
    a.base = mutlib.compile_cmd(a.top, TARGET, "src/slot_verify/slot_verify.c")
    muts = mutlib.select([mutlib.Mutant(m[0], [(m[1], m[2], m[3])], m) for m in MUTANTS], a.only)

    def control(d):
        sbx = build(a, copy_src(a, os.path.join(d, "src")), os.path.join(d, "bin"))
        for group in sorted({m.row[4].split(".")[0] for m in muts}):
            rc, fails = run_group(a, sbx, group, os.path.join(d, "t." + group))
            if rc != 0 or fails:
                return "group %s: rc %d %s" % (group, rc, fails)

    def one(m, d):
        want = m.row[4]
        sbx = build(a, copy_src(a, os.path.join(d, "src"), m), os.path.join(d, "bin"))
        rc, fails = run_group(a, sbx, want.split(".")[0], os.path.join(d, "t"))
        return mutlib.verdict(want in fails, "wants %s; rc %d fails %s" % (want, rc, fails[:6]))

    return mutlib.run("sv_mutate", muts, one, control=control, work=a.work, rss_mb=400)


if __name__ == "__main__":
    sys.exit(mutlib.main("sv_mutate", main))
