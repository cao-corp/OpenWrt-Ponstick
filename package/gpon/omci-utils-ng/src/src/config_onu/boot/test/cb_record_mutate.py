#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""cb_record_mutate.py --cc CC --flags "STATICFL -I… -D…" --ldflags "LDSTATIC" --srcs "CO_PURE CO_SYS CO_IMGSRC libng.a"
                     --src OMCI_UTILS_NG --busybox BUSYBOX --tree OPENWRT_DIR --work DIR
— the mutants of step R's calibration-record path (W1434 ZA: boot/cb_steps.c recover_record, cb_step_recover_goi): each defect
below, put into a COPY of cb_steps.c, is compiled into a config_onu.vie (the tree's own sources and flags for everything else) and
must make `cb_box_test.py --only record,record_bad,env_path` FAIL. The unmutated copy, built the same way, must PASS first (the
control). Run under port_scoping/scripts/host_guard.sh (qemu in a chroot).
rc 0 every mutant killed · 1 one survived · 2 BROKEN (a needle not found exactly once, the control failing, a build failing)."""
import argparse, os, shlex, shutil, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
STEPS = "src/config_onu/boot/cb_steps.c"
MUTANTS = [
    ("the row's record ignored (every board on the env path)", "\tif (b->cal_part) return recover_record(b);",
     "\tif (0) return recover_record(b);"),
    ("the env pipeline also run on a record board", "\tif (b->cal_part) return recover_record(b);",
     "\tif (b->cal_part) (void)recover_record(b);"),
    ("the files not written", "\t\tint w = io_replace_file(path, g_gr.f[i].data, g_gr.f[i].size, (int)g_gr.f[i].mode);",
     "\t\tint w = 0;"),
    ("no stamp after the record", "\tif (touch_stamp()) return 1;\n\tco_logt(\"[recover_goi]\", \"Laser",
     "\tco_logt(\"[recover_goi]\", \"Laser"),
    ("a stamp after a refusal", "\t\t\t    b->cal_part, sb_str(&why));\n\t\treturn 1;",
     "\t\t\t    b->cal_part, sb_str(&why));\n\t\t(void)touch_stamp();\n\t\treturn 1;"),
    ("the record read again over a stamp", "\tif (cb_exists(GOI_STAMP_PATH)) return 0;        /* both paths",
     "\tif (0) return 0;        /* both paths"),
    ("a refusal said nowhere", "\t\tco_logt_err(\"[recover_goi]\", \"No laser calibration read:", "\t\tif (0) co_logt_err(\"[recover_goi]\", \"No laser calibration read:"),
]


def build(a, root, out):
    srcs = [s for s in shlex.split(a.srcs) if s != STEPS] + [os.path.join(root, STEPS)]
    cmd = [a.cc] + shlex.split(a.flags) + ["-I" + os.path.join(a.src, "src/config_onu/boot")] + shlex.split(a.ldflags) + ["-o", out] + srcs
    p = subprocess.run(cmd, capture_output=True, text=True, cwd=a.src)
    return p.returncode == 0, p.stderr[-1500:]


def guard(a, prog, work):
    p = subprocess.run([sys.executable, os.path.join(HERE, "cb_box_test.py"), "--only", "record,record_bad,env_path", "--co", prog,
                        "--busybox", a.busybox, "--tree", a.tree, "--work", work], capture_output=True, text=True)
    return p.returncode, (p.stdout + p.stderr)[-1500:]


def main():
    ap = argparse.ArgumentParser()
    for o in ("cc", "flags", "ldflags", "srcs", "src", "busybox", "tree", "work"):
        ap.add_argument("--" + o, required=True)
    a = ap.parse_args()
    a.src = os.path.abspath(a.src)
    shutil.rmtree(a.work, ignore_errors=True)
    os.makedirs(a.work)
    survived = 0
    for i, m in enumerate([("CONTROL (no mutation)", None, None)] + MUTANTS):
        name, needle, repl = m
        root = os.path.join(a.work, "m%02d" % i)
        os.makedirs(os.path.join(root, "src/config_onu/boot"))
        for d in ("common", "optic", "goi_decode", "sfp_i2c"):          # cb_steps.c's "../../<dir>/…" includes
            os.symlink(os.path.join(a.src, "src", d), os.path.join(root, "src", d))
        t = open(os.path.join(a.src, STEPS)).read()
        if needle:
            if t.count(needle) != 1:
                print("cb_record_mutate: BROKEN: %r: the needle occurs %d times in %s" % (name, t.count(needle), STEPS))
                return 2
            t = t.replace(needle, repl)
        open(os.path.join(root, STEPS), "w").write(t)
        prog = os.path.join(root, "config_onu.vie")
        ok, err = build(a, root, prog)
        if not ok:
            print("cb_record_mutate: BROKEN: %r does not build:\n%s" % (name, err))
            return 2
        rc, out = guard(a, prog, os.path.join(root, "w"))
        if needle is None:
            if rc != 0:
                print("cb_record_mutate: BROKEN: the control fails (rc %d):\n%s" % (rc, out))
                return 2
            print("control    PASS (the unmutated copy)")
            continue
        if rc == 2:
            print("cb_record_mutate: BROKEN: %r: the box could not run:\n%s" % (name, out))
            return 2
        killed = rc == 1
        survived += not killed
        print("%-10s %s" % ("KILLED" if killed else "SURVIVED", name))
    print("cb_record_mutate: %d mutants, %d survived" % (len(MUTANTS), survived))
    return 1 if survived else 0


if __name__ == "__main__":
    sys.exit(main())
