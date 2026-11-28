#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""ft_sbx.py — `omng flash_test` as a PROGRAM under qemu over a FAKE NOR flash (W840, TASKS #638 step 5).

    ft_sbx.py --sbx <flash_test.sbx> --mips <flash_test> --omng <omng> --qemu Q --work DIR [--only GROUPS] [--cut-stride N]
    ft_sbx.py --json-only --sbx <flash_test.sbx> --qemu Q --work DIR --status-json DIR   (the test-status-json fixture)

The tree is what the program reads on the unit (proc/mtd, proc/cmdline, proc/mounts, sys/class/mtd/mtdN/offset, the door's
status text, etc/fw_env.config) plus the flash itself: ./flash.img, 16 MiB laid out as this board's NOR (mtd0 U-Boot at 0,
the env's two copies at 0x40000 / 0x80000 — built HERE with U-Boot's format: CRC-32 BE + flag + data — image0 at 0xC0000,
image1 at 0x800000), and ./flash.prog (a program count per 16-byte unit: the door's ECCDI). The env holds the spare's own
select_image script (DATA, device_backup/spare/spare_mtd1_uboot_env.bin) and U-Boot's choice is recomputed HERE from the flash
file: copy selection = this unit's U-Boot 2011.12 rule (both CRCs good: copy 1 only for flags (1,0), else copy 2), then
select_image (committed_image, imageN_is_valid). Nothing below trusts the program's own report for a safety property.
Groups (PASS/FAIL <name>; the mutation runner keys on the names):
  plan.*     the read-only plan: rc, the slot, the flash file byte-identical, and under qemu -strace no write but fd 1
  run.*      a clean run of the free slot: the env as U-Boot reads it (only image1_is_valid changed), the slot erased, every
             byte outside the slot and the env copies unchanged, the status file and `status`
  refuse.*   each refusal on a tree that triggers exactly it: booted, starts_target, start_unset, mtd0, mtd1, window,
             ram_boot, no_uboot_mtdparts, running_unknown, running_invalid, retired, busy, env — the flash file untouched each
             time (the codes: src/common/omng_flash_refuse.h)
  fault.*    every fault class of the fake NOR: rc 1, the failing block named, flash_bad + image1_is_valid=0 in the copy U-Boot
             reads, U-Boot boots the running slot, nothing outside the slot changed; the W25Q128 (no ECC, no latch) misses an
             ECC event and says what it cannot see; env failures (invalidation: nothing erased; retirement: rc 2)
  cut.*      a POWER CUT after every N-th operation of a failing run (erase, program, env transaction): after each, U-Boot
             boots the running slot, its bytes and U-Boot's are unchanged, the slot is invalid once the first transaction
             landed, the status file says it died (`status` rc 5), and a re-run finishes with the slot retired
  mips.*     the REAL applet: `omng flash_test plan` on the host tree refuses (the host is no MA5671A) with rc 3, usage rc 2,
             `run` without --go writes nothing
rc 0 all passed · 1 a check failed · 2 BROKEN PROBE.
LIMITS: the flash is a file: the fake NOR's faults are this file's model of failures (a stuck bit, a half erase, a failed program
with one bit left, an aliased block, an ECC-corrected unit, a latch); the real part's timing and its ECC engine are not in it.
A power cut is modelled BETWEEN operations (after the N-th completed); a cut inside one erase/program is the part's (a partly
erased block reads as garbage, which the slot's invalid flag makes harmless); inside an env write it is uenv's CRC-last
protocol, proven by tests/protocol_model.py and test-uenv-fault.
"""
import argparse, binascii, fcntl, hashlib, json, os, re, shutil, struct, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.path.abspath(os.path.join(HERE, "..", "..", ".."))
sys.path.insert(0, os.path.join(TOP, "tools"))
import test_slots  # noqa: E402

results = {"fail": 0, "n": 0, "lines": []}
FLASH = 16 << 20
BLK = 0x10000
ENV0, ENV1, ENVSZ = 0x40000, 0x80000, 0x10000
S0, S0SZ, S1, S1SZ = 0xC0000, 0x740000, 0x800000, 0x800000

ST_S25 = "part s25fl128s1\njedec 0120184d0180\nsr1 0x00\nsr2 0x00\ncr1 0x02\nerr_latch p_err=0 e_err=0\necc supported\n"
ST_W25 = ("part w25q128\njedec ef4018\nsr1 0x00\nsr2 0x02\nsr3 0x60\n"
          "err_latch unsupported (no program/erase error latch on this part)\necc unsupported (no internal ECC on this part)\n")
MTD_IMAGE0 = [(0, "uboot", 0, 0x40000), (1, "uboot_env", 0x40000, 0x80000), (2, "linux", 0xC0000, 0x740000),
              (3, "kernel", 0xC0000, 0x1f0000), (4, "rootfs", 0x2B0000, 0x550000), (5, "rootfs_data", 0x750000, 0xb0000),
              (6, "image1", 0x800000, 0x800000)]
CMD0 = ("console=ttyLTQ0,115200 rootfstype=erofs mtdparts=sflash:256k(uboot)ro,512k(uboot_env),7424k(linux),8192k(image1) "
        "init=/etc/preinit\n")
MOUNTS = "/dev/root /rom erofs ro,relatime 0 0\nproc /proc proc rw,nosuid,nodev,noexec,relatime 0 0\n"
# DATA: the spare's own select_image (device_backup/spare/spare_mtd1_uboot_env.bin, copy 1)
SELECT_IMAGE = ("setenv activate_image -1;if itest *${magic_addr} == ${magic_val} ; then if itest *${act_img_addr} == 0 ; then "
                "setenv activate_image 0;fi;if itest *${act_img_addr} == 1 ; then setenv activate_image 1;fi;mw ${magic_addr} "
                "0x0;mw ${act_img_addr} 0x0;fi;if test $activate_image = -1 ; then setenv c_img $committed_image;else setenv "
                "c_img $activate_image;setenv activate_image -1;fi;if test $c_img = 0 && test $image0_is_valid = 0 ; then "
                "setenv c_img 1;fi;if test $c_img = 1 && test $image1_is_valid = 0 ; then setenv c_img 0;fi;if test "
                "$image0_is_valid = 0 && test $image1_is_valid = 0 ; then setenv c_img _err;fi;exit 0")
BASE_ENV = [("bootcmd", "run flash_flash"), ("flash_flash", "run select_image boot_image"), ("select_image", SELECT_IMAGE),
            ("boot_image", "run boot_image${c_img};"), ("committed_image", "0"), ("image0_is_valid", "1"),
            ("image1_is_valid", "1"), ("env_offs", "0x40000"), ("env_offs_redund", "0x80000"),
            ("max_kernel_size", "210000"), ("goi_config", "ZZCALIBRATION0123"), ("nSerial", "HWTC00000000"),
            ("ethaddr", "02:00:00:00:00:01"), ("ipaddr", "192.168.1.1")]


def check(name, cond, detail=""):
    results["n"] += 1
    if cond:
        results["lines"].append("PASS %s" % name)
    else:
        results["fail"] += 1
        results["lines"].append("FAIL %s%s" % (name, (" — " + detail) if detail else ""))
    return cond


def flush():
    for l in results["lines"]:
        print(l)
    results["lines"] = []
    sys.stdout.flush()


# ---------------------------------------------------------------------------------------------- the env (U-Boot's view)
def env_image(pairs, flag):
    data = b"".join(("%s=%s" % kv).encode() + b"\0" for kv in pairs) + b"\0"
    data = data.ljust(ENVSZ - 5, b"\0")
    return struct.pack(">I", binascii.crc32(data) & 0xffffffff) + bytes([flag]) + data


def env_parse(img):
    crc = struct.unpack(">I", img[:4])[0]
    ok = binascii.crc32(img[5:]) & 0xffffffff == crc
    d = {}
    for e in img[5:].split(b"\0"):
        if not e:
            break
        k, _, v = e.partition(b"=")
        d[k.decode()] = v.decode(errors="replace")
    return ok, img[4], d


def uboot_env(flash):
    """the env THIS unit's U-Boot 2011.12 boots with: one good CRC -> it; both -> copy 1 only for flags (1,0)"""
    a, b = env_parse(flash[ENV0:ENV0 + ENVSZ]), env_parse(flash[ENV1:ENV1 + ENVSZ])
    if not a[0] and not b[0]:
        return None
    if a[0] and not b[0]:
        return a[2]
    if b[0] and not a[0]:
        return b[2]
    return a[2] if (a[1] == 1 and b[1] == 0) else b[2]


def uboot_boots(env):
    """select_image without the RAM mailbox: the slot U-Boot loads ('_err' = nothing)"""
    if env is None:
        return "_err"
    c = env.get("committed_image", "")
    if c == "0" and env.get("image0_is_valid") == "0":
        c = "1"
    if c == "1" and env.get("image1_is_valid") == "0":
        c = "0"
    if env.get("image0_is_valid") == "0" and env.get("image1_is_valid") == "0":
        c = "_err"
    return c


# ---------------------------------------------------------------------------------------------- the tree
def slot_bytes(seed, n):
    out = bytearray()
    h = hashlib.sha256(seed.encode()).digest()
    while len(out) < n:
        out += h
        h = hashlib.sha256(h).digest()
    return bytes(out[:n])


BASE_FLASH = None


def base_flash():
    global BASE_FLASH
    if BASE_FLASH is None:
        f = bytearray(b"\xff" * FLASH)
        f[0:0x40000] = slot_bytes("uboot", 0x40000)
        f[S0:S0 + 0x600000] = slot_bytes("image0", 0x600000)
        f[S1:S1 + 0x500000] = slot_bytes("image1-r653", 0x500000)
        BASE_FLASH = bytes(f)
    return BASE_FLASH


def make_tree(d, env=None, mtd=MTD_IMAGE0, cmdline=CMD0, mounts=MOUNTS, status=ST_S25, faults="", env_bad=False):
    if os.path.exists(d):
        shutil.rmtree(d)
    for sub in ("proc", "etc", "var/lock", "var/run/omci-ng", "dev", "sys/kernel/debug/spi-falcon/flash_health",
                "sys/bus/spi/devices/spi0.0/spi-nor"):
        os.makedirs(os.path.join(d, sub), exist_ok=True)
    w = lambda p, t: open(os.path.join(d, p), "w").write(t)
    w("proc/mtd", "dev:    size   erasesize  name\n" + "".join('mtd%d: %08x 00010000 "%s"\n' % (i, s, n) for i, n, o, s in mtd))
    for i, n, o, s in mtd:
        os.makedirs(os.path.join(d, "sys/class/mtd/mtd%d" % i), exist_ok=True)
        w("sys/class/mtd/mtd%d/offset" % i, "%d\n" % o)
    w("proc/cmdline", cmdline)
    w("proc/mounts", mounts)
    w("sys/kernel/debug/spi-falcon/flash_health/status", status)
    w("sys/bus/spi/devices/spi0.0/spi-nor/partname", status.split("\n")[0].split()[1] + "\n")
    w("etc/fw_env.config", "flash.img 0x40000 0x10000 0x10000\nflash.img 0x80000 0x10000 0x10000\n")
    w("ft_faults", faults)
    f = bytearray(base_flash())
    pairs = list(BASE_ENV)
    if env:
        dd = dict(pairs)
        for k, v in env.items():
            if v is None:
                dd.pop(k, None)
            else:
                dd[k] = v
        pairs = list(dd.items())
    f[ENV0:ENV0 + ENVSZ] = env_image(pairs, 1)
    f[ENV1:ENV1 + ENVSZ] = env_image(pairs, 0)
    if env_bad:
        f[ENV0 + 10] ^= 0xff
        f[ENV1 + 10] ^= 0xff
    open(os.path.join(d, "flash.img"), "wb").write(f)
    open(os.path.join(d, "flash.prog"), "wb").write(b"\x01" * (FLASH // 16))
    return d


def flash(d):
    return open(os.path.join(d, "flash.img"), "rb").read()


def run(args, d, qemu, sbx, strace=False, timeout=600):
    cmd = [qemu] + (["-strace"] if strace else []) + [sbx] + args
    env = dict(os.environ, OMNG_ENVSAFE_FILE_BASE="0", QEMU_CPU=os.environ.get("QEMU_CPU", "34Kf"))
    p = subprocess.run(cmd, cwd=d, capture_output=True, text=True, env=env, timeout=timeout)
    return p.returncode, p.stdout, p.stderr


def doc(out):
    try:
        return json.loads(out)["flash_test"]
    except Exception:
        return None


def outside_same(before, after, slot_off, slot_size):
    """every byte outside [slot) and outside the two env copies identical"""
    regions = [(0, ENV0), (ENV0 + ENVSZ, ENV1), (ENV1 + ENVSZ, slot_off), (slot_off + slot_size, FLASH)]
    return all(before[a:b] == after[a:b] for a, b in regions)


def env_delta(before, after):
    b, a = uboot_env(before), uboot_env(after)
    if a is None or b is None:
        return None
    keys = set(a) | set(b)
    return {k: (b.get(k), a.get(k)) for k in sorted(keys) if b.get(k) != a.get(k)}


# ---------------------------------------------------------------------------------------------- groups
def g_plan(a):
    d = make_tree(os.path.join(a.work, "plan"))
    before = flash(d)
    rc, out, err = run(["plan", "--json"], d, a.qemu, a.sbx, strace=True)
    j = doc(out)
    check("plan.rc", rc == 0, "rc %d %s" % (rc, err[-400:]))
    check("plan.slot", j is not None and j["slot"] == 1 and j["booted"] == 0 and j["mtd"] == 6 and j["blocks"] == 128 and
          j["refused"] == [] and j["mode"] == "plan" and j["part"]["ecc"] is True, str(j)[:300])
    check("plan.flash_unchanged", flash(d) == before)
    # qemu -strace prints to stderr: no write / pwrite / ioctl / unlink / rename on anything but fd 1
    bad = []
    for line in err.splitlines():
        m = re.search(r"\b(write|pwrite64|ioctl|unlinkat|unlink|renameat2?|ftruncate|fallocate)\((\d+)", line)
        if m and not (m.group(1) == "write" and m.group(2) == "1"):
            bad.append(line.strip())
        m = re.search(r'\bopen(?:at)?\((?:[^,"]*,)?"([^"]+)",(\S+)', line)
        if m and ("O_WRONLY" in m.group(2) or "O_RDWR" in m.group(2)) and not m.group(1).endswith(".lock"):
            bad.append(line.strip())
    opens = [l for l in err.splitlines() if re.search(r"\bopen(at)?\(", l) and "flash.img" in l]
    check("plan.strace_sees", len(opens) >= 1 and any("write(1," in l for l in err.splitlines()),
          "the probe saw no open of flash.img / no write to fd 1: it is not measuring")
    check("plan.read_only", not bad, "; ".join(bad[:4]))
    rc, out, err = run(["plan"], d, a.qemu, a.sbx)
    check("plan.text", rc == 0 and "image1 (mtd6" in out and "nothing is written without --go" in out, out[-300:])


def g_run(a):
    d = make_tree(os.path.join(a.work, "run"))
    before = flash(d)
    rc, out, err = run(["run", "--go", "--json", "--patterns", "full"], d, a.qemu, a.sbx)
    after = flash(d)
    j = doc(out)
    check("run.rc", rc == 0, "rc %d %s" % (rc, err[-400:]))
    check("run.doc", j is not None and j["verdict"] == "passed" and j["result"]["blocks_ok"] == 128 and
          j["result"]["blocks_failed"] == 0 and j["result"]["end_state"] == "erased" and j["env"]["invalidated"] is True and
          j["env"]["retired"] is False and j["result"]["ecc_off_units"] == 0, str(j)[:400])
    check("run.slot_erased", after[S1:S1 + S1SZ] == b"\xff" * S1SZ)
    check("run.outside_same", outside_same(before, after, S1, S1SZ))
    check("run.env_delta", env_delta(before, after) == {"image1_is_valid": ("1", "0")}, str(env_delta(before, after)))
    check("run.uboot_boots_running", uboot_boots(uboot_env(after)) == "0")
    prog = open(os.path.join(d, "flash.prog"), "rb").read()
    check("run.programmed_once", max(prog[S1 // 16:(S1 + S1SZ) // 16]) == 0,
          "an erased slot has no programmed unit at the end")
    rc, out, err = run(["status", "--json"], d, a.qemu, a.sbx)
    js = doc(out)
    check("run.status", rc == 0 and js is not None and js["state"] == "done" and js["verdict"] == "passed", "rc %d" % rc)
    # now the slot is erased and invalid; a second test of it is allowed (not retired) — and passes again
    rc, out, err = run(["run", "--go", "--json", "--patterns", "quick"], d, a.qemu, a.sbx)
    check("run.again", rc == 0 and doc(out)["verdict"] == "passed", "rc %d" % rc)
    now = flash(d)
    rc, out, err = run(["run", "--json"], d, a.qemu, a.sbx)
    check("run.needs_go", rc == 2 and flash(d) == now, "rc %d" % rc)


REFUSALS = [
    ("starts_target", dict(env={"committed_image": "1"}), ["starts_target"]),
    ("start_unset", dict(env={"committed_image": None}), ["start_unset"]),
    ("running_invalid", dict(env={"image0_is_valid": "0"}), ["running_invalid"]),
    ("retired", dict(env={"flash_bad": "image1:4"}), ["retired"]),
    ("ram_boot", dict(mounts="rootfs / rootfs rw 0 0\n"), ["ram_boot"]),
    ("no_mtdparts", dict(cmdline="console=ttyLTQ0,115200 init=/etc/preinit\n"),
     ["no_uboot_mtdparts", "running_unknown", "no_slot"]),
    ("running_unknown", dict(cmdline=CMD0.replace("7424k(linux),8192k(image1)", "7424k(image0),8192k(linux)")),
     ["running_unknown", "no_slot"]),
    ("mtd1", dict(mtd=MTD_IMAGE0[:6] + [(6, "image1", 0x40000, 0x800000)]), ["mtd1", "window"]),
    ("mtd0", dict(mtd=MTD_IMAGE0[:6] + [(6, "image1", 0x0, 0x800000)]), ["mtd0", "mtd1", "window"]),
    ("window", dict(mtd=MTD_IMAGE0[:6] + [(6, "image1", 0x900000, 0x700000)]), ["window"]),
    ("env", dict(env_bad=True), ["env"]),
]


def g_refuse(a):
    def one(item):
        name, kw, want = item
        d = make_tree(os.path.join(a.work, "refuse_" + name), **kw)
        before = flash(d)
        rc, out, err = run(["run", "--go", "--json"], d, a.qemu, a.sbx)
        j = doc(out)
        got = j["refused"] if j else None
        return [("refuse.%s" % name, rc == 3 and got == want and flash(d) == before,
                 "rc %d refused %s want %s %s" % (rc, got, want, err[-200:]))]
    for res in test_slots.pmap(one, REFUSALS, label="ft_refuse"):
        for n, c, det in res:
            check(n, c, det)
    # the booted slot asked by number
    d = make_tree(os.path.join(a.work, "refuse_booted"))
    before = flash(d)
    rc, out, err = run(["run", "--go", "--json", "--slot", "0"], d, a.qemu, a.sbx)
    j = doc(out)
    check("refuse.booted", rc == 3 and j and "booted" in j["refused"] and flash(d) == before, "rc %d %s" % (rc, j and j["refused"]))
    # busy: another test holds the lock
    d = make_tree(os.path.join(a.work, "refuse_busy"))
    before = flash(d)
    lf = open(os.path.join(d, "var/lock/omng_flash_test.lock"), "w")
    fcntl.flock(lf, fcntl.LOCK_EX)
    rc, out, err = run(["run", "--go", "--json"], d, a.qemu, a.sbx)
    rc_s, _, _ = run(["status"], d, a.qemu, a.sbx)
    lf.close()
    j = doc(out)
    check("refuse.busy", rc == 3 and j and j["refused"] == ["busy"] and flash(d) == before, "rc %d" % rc)


B = lambda k, off=0: S1 + k * BLK + off
FAULTS = [
    ("erase_fail", "erase_fail %d\n" % B(3), "quick", [3], "erase_failed"),
    ("prog_fail", "prog_fail %d\n" % B(10), "quick", [10], "program_failed"),
    ("stuck1", "stuck1 %d 3\n" % B(20, 77), "full", [20], "read_back_differs"),
    ("stuck0", "stuck0 %d 6\n" % B(30, 5), "quick", [30], "not_blank"),
    ("ecc", "ecc %d\n" % B(40, 32), "quick", [40], "ecc_corrected"),
    ("alias", "alias %d %d\n" % (B(50), B(51)), "full", [50, 51], "read_back_differs"),
    ("latch", "latch %d\n" % B(60), "quick", [60], "error_latch"),
    ("read_fail", "read_fail %d\n" % B(70), "quick", [70], "read_failed"),
    ("two", "erase_fail %d\nstuck1 %d 0\n" % (B(0), B(127, 9)), "quick", [0, 127], None),
]


def g_fault(a):
    def one(item):
        name, faults, pats, blocks, why = item
        d = make_tree(os.path.join(a.work, "fault_" + name), faults=faults)
        before = flash(d)
        rc, out, err = run(["run", "--go", "--json", "--patterns", pats], d, a.qemu, a.sbx)
        after = flash(d)
        j = doc(out)
        env = uboot_env(after)
        out_r = []
        failed = [f["block"] for f in j["result"]["failed"]] if j else None
        want_bad = "image1:" + ",".join(str(b) for b in blocks)
        out_r.append(("fault.%s.rc" % name, rc == 1, "rc %d %s" % (rc, err[-300:])))
        out_r.append(("fault.%s.blocks" % name, failed == blocks and (why is None or all(why in f["why"] for f in j["result"]["failed"])),
                      "failed %s" % (j and j["result"]["failed"])))
        out_r.append(("fault.%s.retired" % name, env is not None and env.get("flash_bad") == want_bad and
                      env.get("image1_is_valid") == "0" and j["env"]["retired"] is True, "env flash_bad %s" % (env and env.get("flash_bad"))))
        out_r.append(("fault.%s.boots_running" % name, uboot_boots(env) == "0", ""))
        out_r.append(("fault.%s.outside_same" % name, outside_same(before, after, S1, S1SZ), ""))
        delta = env_delta(before, after)
        out_r.append(("fault.%s.env_delta" % name, delta == {"image1_is_valid": ("1", "0"), "flash_bad": (None, want_bad)}, str(delta)))
        # retired: a second run refuses
        rc2, out2, _ = run(["run", "--go", "--json"], d, a.qemu, a.sbx)
        out_r.append(("fault.%s.stays_retired" % name, rc2 == 3 and doc(out2)["refused"] == ["retired"], "rc %d" % rc2))
        return out_r
    for res in test_slots.pmap(one, FAULTS, label="ft_fault"):
        for n, c, det in res:
            check(n, c, det)

    # slow: informational only
    d = make_tree(os.path.join(a.work, "fault_slow"), faults="slow %d 900\n" % B(80))
    rc, out, err = run(["run", "--go", "--json", "--patterns", "quick"], d, a.qemu, a.sbx)
    j = doc(out)
    check("fault.slow", rc == 0 and j["result"]["slow_blocks"] == 1 and j["result"]["erase_ms_max"] == 900, "rc %d" % rc)
    # the W25Q128: no ECC, no latch — the same ECC event is invisible, and the document says what it cannot see
    d = make_tree(os.path.join(a.work, "fault_w25"), status=ST_W25, faults="ecc %d\nlatch %d\n" % (B(40, 32), B(41)))
    rc, out, err = run(["run", "--go", "--json", "--patterns", "quick"], d, a.qemu, a.sbx)
    j = doc(out)
    check("fault.w25q128.blind", rc == 0 and j["part"]["ecc"] is False and j["part"]["error_latch"] is False and
          j["cannot_detect"] == ["weak_cells", "corrected_bits", "program_erase_errors"], "rc %d %s" % (rc, j and j["cannot_detect"]))
    d = make_tree(os.path.join(a.work, "fault_w25_stuck"), status=ST_W25, faults="stuck1 %d 2\n" % B(9, 1))
    rc, out, err = run(["run", "--go", "--json", "--patterns", "quick"], d, a.qemu, a.sbx)
    check("fault.w25q128.read_back", rc == 1 and [f["block"] for f in doc(out)["result"]["failed"]] == [9], "rc %d" % rc)
    rc, out, err = run(["run", "--go", "--patterns", "quick"], make_tree(os.path.join(a.work, "fault_w25_txt"), status=ST_W25),
                       a.qemu, a.sbx)
    check("fault.w25q128.text", rc == 0 and "cannot report weak or corrected bits" in out, out[-300:])
    # the invalidation cannot be written: NOTHING is erased
    d = make_tree(os.path.join(a.work, "fault_env1"), faults="env_fail 1\n")
    before = flash(d)
    rc, out, err = run(["run", "--go", "--json"], d, a.qemu, a.sbx)
    j = doc(out)
    check("fault.env_invalidate", rc == 2 and flash(d) == before and j["verdict"] == "not_started" and
          "env_invalidate" in j["errors"], "rc %d" % rc)
    # the retirement cannot be written: rc 2, the slot invalid, the block named
    d = make_tree(os.path.join(a.work, "fault_env2"), faults="env_fail 2\nerase_fail %d\n" % B(5))
    rc, out, err = run(["run", "--go", "--json", "--patterns", "quick"], d, a.qemu, a.sbx)
    after = flash(d)
    j = doc(out)
    env = uboot_env(after)
    check("fault.env_retire", rc == 2 and "env_retire" in j["errors"] and env.get("image1_is_valid") == "0" and
          "flash_bad" not in env and uboot_boots(env) == "0", "rc %d" % rc)


def g_cut(a):
    """a power cut after the N-th operation of a FAILING quick run (so the retirement transaction is in the sequence)"""
    faults = "erase_fail %d\n" % B(3)
    # operations: 1 env (invalidate) + 128 erase + 127 program (block 3 skipped) + 128 erase + 1 env (retire) = 385
    total = 1 + 128 + 127 + 128 + 1
    d0 = make_tree(os.path.join(a.work, "cut_ref"), faults=faults)
    before = flash(d0)
    stride = max(1, a.cut_stride)
    ns = sorted(set(list(range(1, total + 1, stride)) + [1, 2, 129, 130, 256, 257, total - 1, total]))

    def one(n):
        d = make_tree(os.path.join(a.work, "cut_%03d" % n), faults=faults + "cut_after %d\n" % n)
        rc, out, err = run(["run", "--go", "--json", "--patterns", "quick"], d, a.qemu, a.sbx)
        after = flash(d)
        env = uboot_env(after)
        r = []
        r.append(rc == 99)
        r.append(uboot_boots(env) == "0")                                  # U-Boot boots the running slot
        r.append(outside_same(before, after, S1, S1SZ))                     # its bytes and U-Boot's unchanged
        r.append(env is not None and env.get("image1_is_valid") == "0")    # n >= 1: the first transaction landed
        rs, _, _ = run(["status"], d, a.qemu, a.sbx)
        r.append(rs == 5)                                                  # the document says running; nobody holds the lock
        # the re-run: it finishes and retires the slot (or, cut after the retirement landed, refuses it as retired)
        open(os.path.join(d, "ft_faults"), "w").write(faults)
        rc2, out2, _ = run(["run", "--go", "--json", "--patterns", "quick"], d, a.qemu, a.sbx)
        j2 = doc(out2)
        env2 = uboot_env(flash(d))
        retired_before = n == total
        r.append((rc2 == 3 and j2["refused"] == ["retired"]) if retired_before else
                 (rc2 == 1 and env2.get("flash_bad") == "image1:3"))
        r.append(uboot_boots(env2) == "0" and outside_same(before, flash(d), S1, S1SZ))
        shutil.rmtree(d, ignore_errors=True)
        return n, r
    names = ["died", "boots_running", "running_untouched", "slot_invalid", "status_died", "rerun", "rerun_safe"]
    bad = {k: [] for k in names}
    for n, r in test_slots.pmap(one, ns, label="ft_cut"):
        for k, ok in zip(names, r):
            if not ok:
                bad[k].append(n)
    for k in names:
        check("cut.%s" % k, not bad[k], "failing cut points %s" % bad[k][:12])
    check("cut.points", len(ns) >= (total // stride), "%d cut points of %d operations" % (len(ns), total))


def g_mips(a):
    if not a.mips or not a.omng:
        return
    d = make_tree(os.path.join(a.work, "mips"))
    env = dict(os.environ, QEMU_CPU=os.environ.get("QEMU_CPU", "34Kf"))
    # the real applet reads the HOST's /proc and has no /usr/sbin/omng: it must refuse, never write
    p = subprocess.run([a.qemu, a.omng, "flash_test", "plan", "--json"], capture_output=True, text=True, env=env, cwd=d)
    j = doc(p.stdout)
    check("mips.plan_refuses_on_host", p.returncode == 3 and j is not None and j["refused"], "rc %d %s" % (p.returncode, p.stderr[-200:]))
    p = subprocess.run([a.qemu, a.mips, "nonsense"], capture_output=True, text=True, env=env, cwd=d)
    check("mips.usage", p.returncode == 2 and "usage: flash_test" in p.stderr)
    p = subprocess.run([a.qemu, a.mips, "run"], capture_output=True, text=True, env=env, cwd=d)
    check("mips.run_needs_go", p.returncode == 2 and "add --go" in p.stderr)


CANARY = "ZZFTCANARY8401"


def json_only(a):
    """a failing run's document (a canary planted in the env's credentials and calibration: never echoed) for test-status-json"""
    out = os.path.join(a.status_json, "flash_test")
    os.makedirs(out, exist_ok=True)
    env = {"goi_config": CANARY + "calib", "nSerial": CANARY, "nPassword": CANARY + "pw"}
    d = make_tree(os.path.join(a.work, "json"), faults="erase_fail %d\n" % B(3), env=env)
    rc, txt, err = run(["run", "--go", "--json", "--patterns", "quick"], d, a.qemu, a.sbx)
    ok = rc == 1 and doc(txt) is not None
    if ok:
        open(os.path.join(out, "flash_test.json"), "w").write(txt)
        open(os.path.join(out, "flash_test.canaries"), "w").write(CANARY + "\n")
    print("%s flash_test status-json fixture (rc %d)" % ("PASS" if ok else "FAIL", rc))
    return 0 if ok else 1


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--sbx", required=True)
    ap.add_argument("--mips")
    ap.add_argument("--omng")
    ap.add_argument("--qemu", default="qemu-mips-static")
    ap.add_argument("--work", required=True)
    ap.add_argument("--only")
    ap.add_argument("--cut-stride", type=int, default=1)
    ap.add_argument("--json-only", action="store_true")
    ap.add_argument("--status-json")
    a = ap.parse_args()
    if not os.path.isfile(a.sbx) or not shutil.which(a.qemu):
        print("BROKEN PROBE: %s or %s missing" % (a.sbx, a.qemu))
        return 2
    os.makedirs(a.work, exist_ok=True)
    if a.json_only:
        return json_only(a)
    groups = [("plan", g_plan), ("run", g_run), ("refuse", g_refuse), ("fault", g_fault), ("cut", g_cut), ("mips", g_mips)]
    only = set(a.only.split(",")) if a.only else None
    for name, fn in groups:
        if only and name not in only:
            continue
        fn(a)
        flush()
    print("ft_sbx: %d checks, %d failed" % (results["n"], results["fail"]))
    return 1 if results["fail"] else 0


if __name__ == "__main__":
    sys.exit(main())
