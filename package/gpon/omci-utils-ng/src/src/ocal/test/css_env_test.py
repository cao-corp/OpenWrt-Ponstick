#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""css_env_test.py — ocal_calibration_status_set (src/ocal/ocal_cli.c h_css) writes ONLY goi_calibrated, and only for an input
that parses as a number (W523 envguard style; DEVIATIONS #CLONE-DELTA(ocal mtd1 fail-close)) — run for real: since W1363 the
handler writes the env in process through omng_env.h's write sequence (omng_uenv_write), so each case runs ocal_css_test (the
handler on one input) under qemu in a user-namespace chroot on a FILE-backed redundant env holding every credential, and
compares the env before / after:
  · a numeric input — and an adversarial one naming a credential, which parses to a number (cli_sscanf %u) — changes
    goi_calibrated to that number (the vendor's "%d") and NOTHING else, errorcode=0;
  · help / an empty input leaves the env byte-identical (the usage, no write);
  · an env no copy of which reads (both CRCs bad) is never written: errorcode=-1, byte-identical.

  css_env_test.py --prog <build/mips/ocal_css_test> --mkenv src/config_onu/sandbox/mkenv_ng.py --work <.../build/scratch/ocal_css>
rc 0 all PASS · 1 a case FAILED · 2 BROKEN PROBE (the program did not run; the env unreadable; a positive control wrote nothing)
"""
import argparse, os, re, shutil, struct, subprocess, sys, zlib
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "tools"))
from image_box import run_root  # noqa: E402  (W929: THE image box)

sys.dont_write_bytecode = True

# input, the goi_calibrated it must leave (None = the env untouched), the errorcode
CASES = [
    ("0", "0", 0), ("1", "1", 0), ("7", "7", 0), ("255", "255", 0), ("4294967295", "-1", 0),
    ("5 nPassword", "5", 0),            # %u parses 5; the trailing credential name is dropped
    ("0x41", "65", 0),                  # cli_sscanf's %u is base 0 (hex)
    ("nSerial", "0", 0),                # parses to 0: the key is STILL goi_calibrated, the value "0"
    ("nPassword=1", "0", 0), ("ethaddr 1", "0", 0), ("goi_config", "0", 0), ("goi_calibrated", "0", 0),
    ("", None, None),                   # empty -> usage, no write
    ("-h", None, None),                 # help -> usage
]


def parse_env(path):
    d = open(path, "rb").read()
    best = None
    for base in (0, 0x40000):
        body = d[base + 5:base + 0x10000]
        if zlib.crc32(body) & 0xffffffff != struct.unpack(">I", d[base:base + 4])[0]:
            continue
        flag = d[base + 4]
        if best is None or (((flag - best[0]) & 0xff) < 0x80 and flag != best[0]):
            best = (flag, body)
    if best is None:
        return None
    kv = {}
    for e in best[1].split(b"\0\0")[0].split(b"\0"):
        k, _, v = e.decode("latin1").partition("=")
        if k:
            kv[k] = v
    return kv


def build_root(R, prog, mkenv, extras, corrupt=False):
    if os.path.lexists(R):
        shutil.rmtree(R)
    for d in ("etc", "dev", "proc", "tmp", "var/lock", "var/run", "bin"):
        os.makedirs(os.path.join(R, d))
    open(os.path.join(R, "dev/null"), "w").close()
    open(os.path.join(R, "proc/mtd"), "w").write(
        'dev:    size   erasesize  name\nmtd0: 00040000 00010000 "uboot"\nmtd1: 00080000 00010000 "uboot_env"\n')
    open(os.path.join(R, "etc/fw_env.config"), "w").write("/dev/envfile 0x0 0x10000 0x10000\n"
                                                           "/dev/envfile 0x40000 0x10000 0x10000\n")
    envf = os.path.join(R, "dev/envfile")
    subprocess.run([sys.executable, mkenv, envf] + extras, check=True)
    if corrupt:                                          # both copies' CRC wrong: no copy reads
        b = bytearray(open(envf, "rb").read())
        b[0] ^= 1
        b[0x40000] ^= 1
        open(envf, "wb").write(bytes(b))
    shutil.copy(prog, os.path.join(R, "bin/prog"))
    os.chmod(os.path.join(R, "bin/prog"), 0o755)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--prog", required=True)
    ap.add_argument("--mkenv", required=True)
    ap.add_argument("--work", required=True)
    a = ap.parse_args()
    work = os.path.realpath(a.work)
    if not work.endswith("/build/scratch/ocal_css"):
        print("css_env_test: refusing work dir %r (must end in /build/scratch/ocal_css)" % work)
        return 2
    for f in (a.prog, a.mkenv):
        if not os.path.isfile(f):
            print("css_env_test: BROKEN PROBE: missing %s" % f)
            return 2
    os.makedirs(work, exist_ok=True)
    R = os.path.join(work, "root")
    fails = n = wrote = 0
    for inp, want, err in CASES + [("3", None, -1)]:
        corrupt = n == len(CASES)
        build_root(R, a.prog, a.mkenv, ["goi_calibrated=9"], corrupt)
        envf = os.path.join(R, "dev/envfile")
        raw0, kv0 = open(envf, "rb").read(), parse_env(envf)
        p = run_root(R, ["/bin/prog", inp], host_devs=())
        raw1, kv1 = open(envf, "rb").read(), parse_env(envf)
        m = re.search(r"^reply=(.*)$", p.stdout, re.M)        # the handler's own ERR lines (oc_dbg) come first
        n += 1
        if not m or (kv0 is None) != corrupt or (kv1 is None) != corrupt:
            print("%-16r BROKEN (reply %r, env readable before %s after %s)" % (inp, p.stdout.strip()[:120], kv0 is not None,
                                                                             kv1 is not None))
            return 2
        reply = m.group(1)
        got_err = re.search(r"errorcode=(-?\d+)", reply)
        why = []
        if err is None:                                  # usage: no errorcode field, nothing written
            if got_err or raw1 != raw0:
                why.append("an answer or a write for a non-numeric input (reply %r, env changed %s)" % (reply[:60], raw1 != raw0))
        else:
            if not got_err or int(got_err.group(1)) != err:
                why.append("errorcode %s (want %d)" % (got_err.group(1) if got_err else None, err))
            if want is None:
                if raw1 != raw0:
                    why.append("the env file changed")
            else:
                exp = dict(kv0)
                exp["goi_calibrated"] = want
                changed = sorted(k for k in set(exp) | set(kv1) if exp.get(k) != kv1.get(k))
                if changed:
                    why.append("the env holds %s other than the batch's effect (only goi_calibrated=%s may change)" % (changed, want))
                wrote += raw1 != raw0
        print("%-16r %s %s" % (inp, "FAIL" if why else "PASS", "; ".join(why)))
        fails += bool(why)
    shutil.rmtree(R, ignore_errors=True)
    if not wrote:
        print("css_env_test: BROKEN PROBE (no case wrote the env: the positive controls)")
        return 2
    print("css_env_test: %d cases, %d FAIL — css %s" % (n, fails, "CAN write another variable" if fails else
                                                          "only ever writes goi_calibrated (fail-closed)"))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
