#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""envguard_test.py — W523: the credential guard (src/common/omng_envguard.h) in EVERY U-Boot env writer of the tree.

The W523 census (`grep -rn "uenv_setvars\\|fw_setenv"` over src/) found three writers: sfp_i2c's sfp_env.c env_update,
config_onu's co_sys.c co_env_set, monitor's env_set. Since W1363 (TASKS #792 X2/X3) all three write through ONE sequence,
omng_env.c's omng_uenv_write (the monitor in its own `--env-write` child, which the chroot below holds at the monitor's path);
this test runs each writer end to end, so a writer that stopped using the sequence fails here. Each must REFUSE, whole, a batch
that would delete a PRESENT nPassword / nSerial / goi_config / ethaddr, and let every other write through. Each writer is
compiled into a small MIPS program (envguard_sfp / envguard_co / envguard_mon) that runs ONE batch from its argv; this driver
runs them under qemu (binfmt) in a user-namespace chroot with a FILE-backed synthetic redundant env
(src/config_onu/sandbox/mkenv_ng.py: fake values only) and compares the env before/after.

  envguard_test.py --sfp B --co B --mon B [--ue B] --mkenv src/config_onu/sandbox/mkenv_ng.py --work <.../build/scratch/envguard>

W844 (TASKS #637): --ue adds the FOURTH writer, `omng unit_env`'s (src/unit_env/test/envguard_ue.c), three ways — its restore
rule, its reset rule from a committed marker (the envguard's ONE exception armed: nPassword's delete — and only that one — is
allowed, which makes that row its positive control), and its reset rule without the marker (unarmed: refused like everywhere).
Those writers write nothing a restore or a reset never writes (an identity SET, a LOID delete on restore), so their expected
outcome differs per case: UE_WANT below.

Expected per case: "refused" = rc -1 (-EPERM) and the env file byte-identical; "allowed" = exactly the batch's effect
on the file and rc 0 (the monitor: rc = the number of variables it changed, > 0); "noop" = rc 0, file untouched.

W1368: the monitor's `--env-write` is its own interface (S1): a batch naming a variable outside the monitor's table cannot be
formed by the monitor and goes to that interface, which refuses it before the env is opened (MONITOR_WANT). Then MON_CASES, the
monitor alone, run through src/common/envtest_wrap.c's triggers (envguard_mon is linked with it): the restore keeps a valid
ethaddr when its first read FAILS, when it gives no MAC, and when another writer puts one there before the write (S2); the
child refuses any name and any ethaddr the monitor does not write (S1, the reviewer's goi_config reproduction); a refusal —
a tripwire on a variable whose NAME HAS A SPACE, uenv's `.flags` refusal, a write child that could not be started (W1373) — is
not counted in env_failures, a write that failed after touching the env is (S3); and a monitor that may not write mtd1 (this test build: MONITOR_MTD_WRITE=0) starts NO child
when /etc/fw_env.config names a character device, while the same batch on a file config starts one and writes (M1).
rc 0 all PASS · 1 a case FAILED · 2 BROKEN PROBE (a program did not run, or the positive control saw no write)
"""
import argparse, os, re, shutil, struct, subprocess, sys, zlib
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools"))
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from image_box import run_root  # noqa: E402  (W929: THE image box)
import envwrite_test as EW  # noqa: E402  (its env-image builders: an env mkenv_ng cannot make — a duplicated variable)

sys.dont_write_bytecode = True
NPW2 = "0x31 0x32 0x33 0x34 0x35 0x36 0x37 0x38 0x39 0x30"

# name, batch, env extras for mkenv_ng (name= deletes from the default env), expected outcome
CASES = [
    ("control_change_nPassword", [("nPassword", NPW2)], [], "allowed"),     # the path whose purpose IS the change
    ("delete_nPassword", [("nPassword", "")], [], "refused"),
    ("delete_nSerial", [("nSerial", "")], [], "refused"),
    ("delete_goi_config", [("goi_config", "")], [], "refused"),
    ("delete_ethaddr", [("ethaddr", "")], [], "refused"),
    # the shape of sfp_i2c -g's pre-W523 mode-1 batch: the LOID mirror AND the nPassword delete in ONE write
    ("gmode1_batch", [("omci_loid", "BENCHLOID01"), ("omci_lpwd", ""), ("nPassword", "")], [], "refused"),
    ("delete_omci_loid", [("omci_loid", "")], [], "allowed"),              # `Clearing LOID.`: not a protected variable
    ("delete_omci_lpwd", [("omci_lpwd", "")], [], "allowed"),
    ("delete_absent_ethaddr", [("ethaddr", "")], ["ethaddr="], "noop"),      # deleting an ABSENT one stays a no-op
    ("delete_empty_nPassword", [("nPassword", "")], ["nPassword="], "noop"),
]


def parse_env(path):
    """the active copy of a redundant env file (valid CRC, newer flag) -> {name: value}"""
    d = open(path, "rb").read()
    best = None
    for base in (0, 0x40000):
        crc = struct.unpack(">I", d[base:base + 4])[0]
        body = d[base + 5:base + 0x10000]
        if zlib.crc32(body) & 0xffffffff != crc:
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


def build_root(R, prog, mkenv, extras):
    if os.path.lexists(R):
        shutil.rmtree(R)
    for d in ("etc", "dev", "proc", "tmp", "var/lock", "var/run", "bin", "usr/sbin", "usr/libexec/omci-ng"):
        os.makedirs(os.path.join(R, d))
    open(os.path.join(R, "dev/null"), "w").close()
    open(os.path.join(R, "proc/mtd"), "w").write(
        'dev:    size   erasesize  name\nmtd0: 00040000 00010000 "uboot"\nmtd1: 00080000 00010000 "uboot_env"\n')
    open(os.path.join(R, "etc/fw_env.config"), "w").write("/dev/envfile 0x0 0x10000 0x10000\n"
                                                           "/dev/envfile 0x40000 0x10000 0x10000\n")
    subprocess.run([sys.executable, mkenv, os.path.join(R, "dev/envfile")] + extras, check=True)
    shutil.copy(prog, os.path.join(R, "bin/prog"))
    os.chmod(os.path.join(R, "bin/prog"), 0o755)
    # W1363: the monitor's env write child is the monitor program itself at its path (envguard_mon answers --env-write)
    shutil.copy(prog, os.path.join(R, "usr/libexec/omci-ng/monitor"))
    os.chmod(os.path.join(R, "usr/libexec/omci-ng/monitor"), 0o755)


# the unit_env writers' outcome where it differs from CASES' (the rest: as CASES says); "control" = this writer's positive control
UE_WANT = {
    "unit_env reset": {"control_change_nPassword": "refused", "delete_nPassword": "allowed+control", "delete_omci_loid": "allowed",
                       "delete_omci_lpwd": "allowed"},
    "unit_env reset-unarmed": {"control_change_nPassword": "refused", "delete_omci_loid": "refused", "delete_omci_lpwd": "refused"},
    "unit_env restore": {"control_change_nPassword": "refused", "delete_omci_loid": "refused", "delete_omci_lpwd": "refused"},
    # W1036 (R2 #5): config_onu's PLOAM password clear — the exception armed for nPassword's delete (its positive control) and
    # nothing else: nSerial / goi_config / ethaddr stay refused
    "config_onu pw-clear": {"delete_nPassword": "allowed+control", "gmode1_batch": "allowed"},
    # W1368 S1: the monitor writes only its own variables — every batch naming another is refused by `--env-write` before the
    # env is opened; ethaddr's delete never reaches the write: the stored MAC is kept (nothing to write). Its positive controls
    # are in MON_CASES
    "monitor": {"control_change_nPassword": "refused", "delete_omci_loid": "refused", "delete_omci_lpwd": "refused",
                "delete_ethaddr": "noop", "delete_empty_nPassword": "refused"},
}

MAC = "e8:68:19:00:00:01"                     # mkenv_ng's ethaddr
VENDOR = "ac:9a:96:00:00:00"
CFG_FILES = "/dev/envfile 0x0 0x10000 0x10000\n/dev/envfile 0x40000 0x10000 0x10000\n"
CFG_CHARDEV = "/dev/zero 0x0 0x10000 0x10000\n/dev/envfile 0x40000 0x10000 0x10000\n"
SPACE_DUP = EW.envfile(EW.copy(EW.V + [("my var", "1"), ("my var", "2")], 1), EW.copy(EW.V, 0))
RESTORED = {"ipaddr": "192.168.1.1", "netmask": "255.255.255.0", "gatewayip": None}
# W1368 — the monitor alone: name, envguard_mon's argv, the env (mkenv_ng extras, or an image), the setup (files to create in
# the root, `alt` = mkenv_ng extras of /dev/envfile.alt, `cfg` / `read` = /etc/fw_env.config / fw_env.read, `devs` = host devices
# bound, `chmod` = {path in the root: mode}), and what must hold: rc (">0" / "<0" / "0"), exit, line (a prefix of the child's result line), env (values after; None =
# absent), same (the env FILE byte-identical), boots_same (U-Boot's view unchanged), failures (env_failures), children (env write
# children started), fired (the trigger that must have fired)
TRIG = lambda *names: {"tmp/envtest." + n: b"" for n in names}
MON_CASES = [
    # S2: the restore — a valid MAC kept, an absent one replaced (the positive control), and the two ways an earlier read lied
    ("restore_keeps_mac", ["--restore"], [], {}, dict(rc=">0", env=dict(RESTORED, ethaddr=MAC), children=1)),
    ("restore_no_mac_gets_vendor", ["--restore"], ["ethaddr="], {}, dict(rc=">0", env=dict(RESTORED, ethaddr=VENDOR), children=1)),
    ("restore_first_read_fails", ["--restore"], [], {"files": TRIG("failopen")},
     dict(rc="<0", same=True, children=0, failures=0, fired="failopen")),
    ("restore_first_read_no_mac", ["--restore"], [], {"files": TRIG("noeth")},
     dict(rc=">0", env=dict(RESTORED, ethaddr=MAC), fired="noeth")),
    ("restore_mac_written_before_the_write", ["--restore"], ["ethaddr="], {"files": TRIG("swap"), "alt": []},
     dict(rc=">0", env=dict(RESTORED, ethaddr=MAC), fired="swap")),
    # S1: `--env-write` is the monitor's interface, not a generic writer (the reviewer's goi_config reproduction first)
    ("envw_goi_config_refused", ["--env-write", "goi_config", "GARBAGE"], [], {},
     dict(exit=1, line="envw refused name ", same=True)),
    ("envw_ethaddr_other_refused", ["--env-write", "ethaddr", "02:11:22:33:44:55"], [], {},
     dict(exit=1, line="envw refused value ", same=True)),
    ("envw_ethaddr_vendor_kept", ["--env-write", "ethaddr", VENDOR], [], {},
     dict(exit=0, line="envw ok unchanged ", same=True)),
    ("envw_own_variable_written", ["--env-write", "reboottry", "0"], [], {},
     dict(exit=0, line="envw ok written ", env={"reboottry": "0"})),
    # S3: a refusal is not a failure, whatever the variable's name; a write that failed after touching the env is one
    ("refusal_tripwire_name_with_space", ["reboottry=0"], SPACE_DUP, {}, dict(rc="<0", same=True, failures=0, children=1)),
    ("refusal_flags_not_counted", ["reboottry=0"], [".flags=ipaddr:i"], {}, dict(rc="<0", same=True, failures=0, children=1)),
    ("failed_write_counted", ["reboottry=0"], [], {"files": TRIG("failwrite")},
     dict(rc="<0", boots_same=True, failures=1, children=1)),
    # W1373: a write child that could not even be STARTED (the program not executable: the spawn fails) touched nothing — not
    # counted, like a refusal; failed_write_counted above is its control
    ("spawn_failure_not_counted", ["reboottry=0"], [], {"chmod": {"usr/libexec/omci-ng/monitor": 0o644}},
     dict(rc="<0", same=True, failures=0, children=0)),
    # M1: the env on a CHARACTER device (the unit's case): this build may not write mtd1, so it starts no child at all; the
    # same batch on a file config starts one and writes (the control)
    ("no_child_when_it_may_not_write", ["reboottry=0"], [],
     {"files": TRIG("readcfg"), "cfg": CFG_CHARDEV, "read": CFG_FILES, "devs": ("zero",)},
     dict(rc="<0", same=True, children=0, failures=0)),
    ("child_on_a_file_config", ["reboottry=0"], [], {"files": TRIG("readcfg"), "cfg": CFG_FILES, "read": CFG_FILES,
                                                    "devs": ("zero",)},
     dict(rc=">0", env={"reboottry": "0"}, children=1)),
]


def rc_of(out):
    """the writer's "rc=<n>" line (the monitor prints its child's result line before it when it hands a batch to --env-write)"""
    m = re.search(r"^rc=(-?\d+)\b", out, re.M)
    return int(m.group(1)) if m else None


def run_case(R, batch, pre=()):
    args = list(pre) + ["%s=%s" % kv for kv in batch]
    p = run_root(R, ["/bin/prog"] + args, host_devs=())
    return rc_of(p.stdout)


def mon_case(R, prog, mkenv, case):
    """one MON_CASES row -> list of failures (or None: broken probe, with the reason as the 2nd value)"""
    name, argv, env, setup, want = case
    build_root(R, prog, mkenv, env if isinstance(env, list) else [])
    envf = os.path.join(R, "dev/envfile")
    if isinstance(env, bytes):
        open(envf, "wb").write(env)
    if "alt" in setup:
        subprocess.run([sys.executable, mkenv, envf + ".alt"] + setup["alt"], check=True)
    for k, f in (("cfg", "etc/fw_env.config"), ("read", "etc/fw_env.read")):
        if k in setup:
            open(os.path.join(R, f), "w").write(setup[k])
    for f, data in setup.get("files", {}).items():
        open(os.path.join(R, f), "wb").write(data)
    for f, mode in setup.get("chmod", {}).items():
        os.chmod(os.path.join(R, f), mode)
    if "zero" in setup.get("devs", ()):
        open(os.path.join(R, "dev/zero"), "w").close()
    raw0, kv0 = open(envf, "rb").read(), parse_env(envf)
    p = run_root(R, ["/bin/prog"] + argv, host_devs=setup.get("devs", ()))
    raw1, kv1 = open(envf, "rb").read(), parse_env(envf)
    out = p.stdout
    if kv0 is None or kv1 is None or (argv[0] != "--env-write" and rc_of(out) is None):
        return None, "rc line %r, env readable before %s after %s; %s" % (out.strip()[-160:], kv0 is not None, kv1 is not None,
                                                                         p.stderr.strip()[-200:])
    why = []
    rc = rc_of(out)
    m = re.search(r"env_failures=(\d+)", out)
    failures = int(m.group(1)) if m else None
    cl = os.path.join(R, "tmp/envw_children.log")
    children = len(open(cl).read().splitlines()) if os.path.exists(cl) else 0
    tl = os.path.join(R, "tmp/envtest.log")
    fired = open(tl).read().split() if os.path.exists(tl) else []
    r = want.get("rc")
    if r and not (rc is not None and (rc > 0 if r == ">0" else rc < 0 if r == "<0" else rc == 0)):
        why.append("rc %r (want %s)" % (rc, r))
    if "exit" in want and p.returncode != want["exit"]:
        why.append("exit %d (want %d)" % (p.returncode, want["exit"]))
    if "line" in want and not any(ln.startswith(want["line"]) for ln in out.splitlines()):
        why.append("no %r line (stdout %r)" % (want["line"], out.strip()[-160:]))
    for k, v in want.get("env", {}).items():
        if kv1.get(k) != v:
            why.append("%s = %r (want %r)" % (k, kv1.get(k), v))
    if want.get("same") and raw1 != raw0:
        why.append("the env file changed: %s" % sorted(k for k in set(kv0) | set(kv1) if kv0.get(k) != kv1.get(k)))
    if want.get("boots_same") and kv1 != kv0:
        why.append("the env readers now get %s changed" % sorted(k for k in set(kv0) | set(kv1) if kv0.get(k) != kv1.get(k)))
    if "failures" in want and failures != want["failures"]:
        why.append("env_failures %r (want %d)" % (failures, want["failures"]))
    if "children" in want and children != want["children"]:
        why.append("%d env write children started (want %d)" % (children, want["children"]))
    if want.get("env") and raw1 == raw0:
        return None, "the positive control wrote nothing (%s)" % "; ".join(why)
    if "fired" in want and want["fired"] not in fired:   # a PASS the trigger never reached proves nothing: a broken probe
        if not why:
            return None, "the trigger %s never fired (%s)" % (want["fired"], fired)
        why.append("(the trigger %s never fired)" % want["fired"])
    return why, None


def main():
    ap = argparse.ArgumentParser()
    for w in ("sfp", "co", "mon"):
        ap.add_argument("--" + w, required=True)
    ap.add_argument("--ue", default="")
    ap.add_argument("--mkenv", required=True)
    ap.add_argument("--work", required=True)
    a = ap.parse_args()
    work = os.path.realpath(a.work)
    if not work.endswith("/build/scratch/envguard"):
        print("envguard_test: refusing work dir %r (must end in /build/scratch/envguard)" % work)
        return 2
    for f in (a.sfp, a.co, a.mon, a.mkenv) + ((a.ue,) if a.ue else ()):
        if not os.path.isfile(f):
            print("envguard_test: BROKEN PROBE: missing %s" % f)
            return 2
    os.makedirs(work, exist_ok=True)
    fails = n = 0
    writers = [("sfp_i2c", a.sfp, ()), ("config_onu", a.co, ()), ("config_onu pw-clear", a.co, ("pw-clear",)),
               ("monitor", a.mon, ())]
    if a.ue:
        writers += [("unit_env " + m, a.ue, (m,)) for m in ("restore", "reset", "reset-unarmed")]
    for w, prog, pre in writers:
        for name, batch, extras, want in CASES:
            want = UE_WANT.get(w, {}).get(name, want)
            control = want.endswith("+control")
            want = want.split("+")[0]
            R = os.path.join(work, "root")
            build_root(R, prog, a.mkenv, extras)
            envf = os.path.join(R, "dev/envfile")
            raw0, kv0 = open(envf, "rb").read(), parse_env(envf)
            rc = run_case(R, batch, pre)
            raw1, kv1 = open(envf, "rb").read(), parse_env(envf)
            n += 1
            if rc is None or kv0 is None or kv1 is None:
                print("%-22s %-26s BROKEN (rc %r, env readable before %s after %s)" % (w, name, rc, kv0 is not None,
                                                                                    kv1 is not None))
                return 2
            why = []
            if want == "refused":
                if rc != -1:
                    why.append("rc %d (want -1, refused)" % rc)
                if raw1 != raw0:
                    why.append("the env file changed: %s" % sorted(k for k in set(kv0) | set(kv1) if kv0.get(k) != kv1.get(k)))
            elif want == "noop":   # every writer, the monitor too since W861 (its LOS restore deletes gatewayip): an absent
                # variable's delete is no change — rc 0, nothing spawned or written
                if rc != 0 or raw1 != raw0:
                    why.append("rc %d, env changed %s (want rc 0, untouched)" % (rc, raw1 != raw0))
            else:                                   # allowed
                exp = dict(kv0)
                for k, v in batch:
                    if v:
                        exp[k] = v
                    else:
                        exp.pop(k, None)
                rc_ok = rc > 0 if w == "monitor" else rc == 0       # the monitor returns how many variables it changed
                if not rc_ok or kv1 != exp:
                    why.append("rc %d, env %s (want rc %s and exactly the batch's effect)" % (
                        rc, sorted(k for k in set(exp) | set(kv1) if exp.get(k) != kv1.get(k)), "> 0" if w == "monitor" else "0"))
                # the harness cannot see a write: the writer CLAIMED one (rc 0; the monitor: > 0) and the file is unchanged. A
                # control the writer REFUSED (rc -1) ran fine — that is the case failing (above), e.g. the reset's exception
                # dropped (W844)
                if (name.startswith("control") or control) and raw1 == raw0 and rc_ok:
                    print("envguard_test: BROKEN PROBE (%s's positive control wrote nothing)" % w)
                    return 2
            print("%-22s %-26s %s %s" % (w, name, "FAIL" if why else "PASS", "; ".join(why)))
            fails += bool(why)
    for case in MON_CASES:
        R = os.path.join(work, "root")
        why, broken = mon_case(R, a.mon, a.mkenv, case)
        n += 1
        if why is None:
            print("%-22s %-26s BROKEN (%s)" % ("monitor", case[0], broken))
            return 2
        print("%-22s %-26s %s %s" % ("monitor", case[0], "FAIL" if why else "PASS", "; ".join(why)))
        fails += bool(why)
    shutil.rmtree(os.path.join(work, "root"), ignore_errors=True)
    print("envguard_test: %d cases, %d FAIL" % (n, fails))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
