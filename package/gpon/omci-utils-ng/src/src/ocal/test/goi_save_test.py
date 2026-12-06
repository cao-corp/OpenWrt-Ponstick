#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""goi_save_test.py — ocal's goi_config sanitizer rewrites the unit's calibration file and its VAPD table WHOLE or NOT AT ALL
(src/ocal/ocal_goi.c og_save / og_vapd_write, #CLONE-DELTA(ocal goi atomic save)): the vendor truncated goi_config and wrote it
in place, and removed the VAPD table when the new one could not be created. Run for real (ocal_goi_save_test under qemu in a
user-namespace chroot, synthetic calibration values):
  · writes fail past 64 bytes (RLIMIT_FSIZE — a full overlay in miniature): both files byte for byte as before, no temporary
    left beside them, and the two failure lines said;
  · the positive control, no limit: both files rewritten (the defaults added, the VAPD row), no temporary left.

  goi_save_test.py --prog <build/mips/ocal_goi_save_test> --work <.../build/scratch/ocal_goi_save>
rc 0 PASS · 1 FAIL · 2 BROKEN PROBE (the program did not run, or the control wrote nothing)
"""
import argparse, os, shutil, sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "tools"))
from image_box import run_root  # noqa: E402  (THE image box)

sys.dont_write_bytecode = True

GOI = (b"config 'goi' 'global'\n\toption 'CalibrationTimestamp' 'synthetic test calibration'\n\n"
       b"config 'goi' 'monitor'\n\toption 'Dcalref0_PL0' '100'\n\toption 'Dref0_PL0' '200'\n\n"
       b"config 'goi' 'temperature_tables'\n\toption 'Tref' '300'\n\toption 'VAPD_bd_ref' '40.5'\n"
       b"\toption 'VAPD_scal_ref' '0.1'\n\n")
DEFAULTS = b"config 'goi' 'ranges'\n\toption 'Ibias_Max' '40'\n\n"
CSV = (b"# synthetic VAPD breakdown table for the atomic-save test, long enough to cross the limit\n"
       b"Type=VAPD_BD\n290;40.000\n310;41.000\n")
FILES = {"etc/config/goi_config": GOI, "etc/config/goi_defaults": DEFAULTS, "etc/optic/goi_table_vapd_bd.csv": CSV,
         "etc/optic/goi_age": b"0\n"}


def build_root(R, prog):
    if os.path.lexists(R):
        shutil.rmtree(R)
    for d in ("etc/config", "etc/optic", "dev", "tmp", "bin"):
        os.makedirs(os.path.join(R, d))
    open(os.path.join(R, "dev/null"), "w").close()
    for k, v in FILES.items():
        open(os.path.join(R, k), "wb").write(v)
    shutil.copy(prog, os.path.join(R, "bin/prog"))
    os.chmod(os.path.join(R, "bin/prog"), 0o755)


def snap(R):
    return {k: open(os.path.join(R, k), "rb").read() for k in FILES}


def strays(R):
    return sorted(set(os.listdir(os.path.join(R, "etc/config"))) - {"goi_config", "goi_defaults"}) + \
        sorted(set(os.listdir(os.path.join(R, "etc/optic"))) - {"goi_table_vapd_bd.csv", "goi_age"})


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--prog", required=True)
    ap.add_argument("--work", required=True)
    a = ap.parse_args()
    work = os.path.realpath(a.work)
    if not work.endswith("/build/scratch/ocal_goi_save"):
        print("goi_save_test: refusing work dir %r (must end in /build/scratch/ocal_goi_save)" % work)
        return 2
    if not os.path.isfile(a.prog):
        print("goi_save_test: BROKEN PROBE: missing %s" % a.prog)
        return 2
    os.makedirs(work, exist_ok=True)
    R = os.path.join(work, "root")
    why = []
    # the positive control first: the sanitizer really writes both files here
    build_root(R, a.prog)
    p = run_root(R, ["/bin/prog"], host_devs=())
    after = snap(R)
    if "sanitize=0" not in p.stdout:
        print("goi_save_test: BROKEN PROBE (the program did not run: %r %r)" % (p.stdout[-200:], p.stderr[-200:]))
        return 2
    if after["etc/config/goi_config"] == GOI or after["etc/optic/goi_table_vapd_bd.csv"] == CSV:
        print("goi_save_test: BROKEN PROBE (the control rewrote %s)" %
              [k for k in ("etc/config/goi_config", "etc/optic/goi_table_vapd_bd.csv") if after[k] == FILES[k]])
        return 2
    if b"300;" not in after["etc/optic/goi_table_vapd_bd.csv"] or b"Type=VAPD_BD" not in after["etc/optic/goi_table_vapd_bd.csv"]:
        why.append("control: the VAPD table is not the head + the new row: %r" % after["etc/optic/goi_table_vapd_bd.csv"])
    if strays(R):
        why.append("control: files left beside the tables: %s" % strays(R))
    print("control   %s" % ("FAIL" if why else "PASS"))
    # the failing writes
    build_root(R, a.prog)
    p = run_root(R, ["/bin/prog", "--fsize", "64"], host_devs=())
    after = snap(R)
    w2 = []
    if "sanitize=" not in p.stdout:
        print("goi_save_test: BROKEN PROBE (the limited run did not finish: %r %r)" % (p.stdout[-200:], p.stderr[-200:]))
        return 2
    for k in FILES:
        if after[k] != FILES[k]:
            w2.append("%s changed (%d bytes, was %d)" % (k, len(after[k]), len(FILES[k])))
    if strays(R):
        w2.append("files left beside the tables: %s" % strays(R))
    for line in ("Can't save GOI config to '/etc/config/goi_config'", "goi_table_vapd_bd.csv could not be written"):
        if line not in p.stderr:
            w2.append("no %r line (stderr %r)" % (line, p.stderr[-300:]))
    print("fsize 64  %s %s" % ("FAIL" if w2 else "PASS", "; ".join(w2)))
    why += w2
    shutil.rmtree(R, ignore_errors=True)
    print("goi_save_test: %s" % ("FAIL: " + "; ".join(why) if why else
                                 "a failed write leaves goi_config and the VAPD table whole"))
    return 1 if why else 0


if __name__ == "__main__":
    sys.exit(main())
