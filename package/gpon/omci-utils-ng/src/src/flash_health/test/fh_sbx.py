#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""fh_sbx.py — `omng flash_health` as a PROGRAM under qemu over FAKE door trees (TASKS #607 item 2).

    fh_sbx.py --sbx <flash_health.sbx> --mips <flash_health> --omng <omng> --strip <omng_strip> --qemu Q --work DIR
              [--only sbx,mips,schema,d12]
    fh_sbx.py --json-only --sbx <flash_health.sbx> --qemu Q --work DIR --status-json DIR   (the test-status-json fixture)

A tree is what the program reads on the unit, written here: sys/kernel/debug/spi-falcon/flash_health/{status,unique_id,eccsr},
proc/mounts, proc/mtd, sys/class/mtd/mtdN/offset, sys/bus/spi/devices/spi0.0/spi-nor/{partname,sfdp}. The status texts are the door's
(patch 918's format strings; the S25FL128S one is the spare's own, r650 2026-10-13); the eccsr file is 999,424 bytes with
PLANTED units (ECCDI runs in the JFFS2 overlay, an EECCD unit in the kernel area, an ECCDI|EECCD unit, an EECC unit in image1).
Groups (each prints PASS/FAIL <name>; the mutation runner keys on the names):
  sbx.*     the FH_SANDBOX build, cwd = the tree (it reads every path under ".": hermetic) + ./fh_faults: -EBUSY on status /
            unique_id / eccsr, -EIO units (the door's rule: a read stops short before one, the read starting at one fails),
            errnos, a truncated eccsr. EVERY expected count is recomputed by this file's own model (model_scan()) from the
            planted bytes, never read back from fh_core.c. Every exit code (0 / 1 / 2) is asserted per scenario.
  mips.*    the REAL program on the spare tree via qemu -L (the tree is complete, so no path falls back to the host):
            the same counts as the model; READ-ONLY (O_RDONLY opens only, no write but fd 1, no mount/ioctl/unlink/rename/
            mkdir); STREAMING (every eccsr pread64 asks <= 4096 bytes, each unit read once); usage; `omng flash_health`
  schema.*  every document validates against the golden schema (status_check.py, tool flash_health) with the canary
  d12.*     unique_id (class personal) is gone after status_check --strip-personal and after omng_strip (MIPS, what the
            logger runs) without consent, kept with --keep-personal; the two strippers print the same document
rc 0 all passed · 1 a check failed · 2 BROKEN PROBE (a tool or input missing: nothing was measured).
LIMITS: the trees are files, not the kernel's debugfs: the door's -EBUSY / -EIO / short-read behaviour is the sandbox's
emulation of patch 918's read() (re-derived from its text), not the driver itself; the spare's eccsr is synthetic (its real
1,842 ECCDI units are not in the repo); the real program cannot be given faults (static binary): its group runs the happy path.
"""
import argparse, json, os, re, shutil, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
COMMON = os.path.join(HERE, "..", "..", "common")
STATUS_CHECK = os.path.join(COMMON, "status_check.py")
SCHEMA = os.path.join(COMMON, "status_schema_v1.json")
CANARY = "ZZFHCANARY6071"
results = {"fail": 0, "n": 0}

MIN, END, UNIT = 0xC0000, 0x1000000, 16
UNITS = (END - MIN) // UNIT                     # 999424
UID128 = "0123456789abcdef0123456789abcdef"
UID64 = "d1a2b3c4e5f60718"

ST_SPARE = ("part s25fl128s1\njedec 0120184d0180\nsr1 0x00\nsr2 0x00\ncr1 0x02\nerr_latch p_err=0 e_err=0\necc supported\n")
ST_W25 = ("part w25q128\njedec ef4018\nsr1 0x00\nsr2 0x02\nsr3 0x60\n"
          "err_latch unsupported (no program/erase error latch on this part)\necc unsupported (no internal ECC on this part)\n")
ST_UNKNOWN = ("part unknown\njedec 012018030000\nerr_latch unsupported (part not recognised)\n"
              "ecc unsupported (part not recognised)\n")
# W1129: a Macronix c22018 (patch 918's format strings filled in) and the SFDP space MX25L12845G's datasheet publishes
# (rev 1.8 pp. 83-94, Tables 16-19), transcribed where the decoder reads it, every other byte 0xFF
ST_MX = ("part mx25l128xx\njedec c22018\nsr1 0x00\nscur 0x01\nsfdp present\nerr_latch p_err=0 e_err=0\n"
         "ecc unsupported (no internal ECC on this part)\n")
ST_MX05 = ("part mx25l128xx\njedec c22018\nsr1 0x00\nscur 0x00\nsfdp absent\n"
           "err_latch unsupported (no SFDP: MX25L12805D, no fail flags)\necc unsupported (no internal ECC on this part)\n")


def sfdp_45g():
    b = bytearray(b"\xff" * 512)
    b[0:32] = bytes([0x53, 0x46, 0x44, 0x50, 0x06, 0x01, 0x02, 0xFF,       # "SFDP", rev 1.6, NPH 02h (Table 16)
                     0x00, 0x06, 0x01, 0x10, 0x30, 0x00, 0x00, 0xFF,       # JEDEC 1.6, 16 DWORDs at 30h
                     0xC2, 0x00, 0x01, 0x04, 0x10, 0x01, 0x00, 0xFF,       # Macronix 1.0, 4 DWORDs at 110h
                     0x84, 0x00, 0x01, 0x02, 0xC0, 0x00, 0x00, 0xFF])      # 4-byte instructions 1.0, 2 DWORDs at C0h
    b[0x30:0x44] = bytes([0xE5, 0x20, 0xF9, 0xFF, 0xFF, 0xFF, 0xFF, 0x07, 0x44, 0xEB, 0x08, 0x6B, 0x08, 0x3B, 0x04, 0xBB,
                          0xFE, 0xFF, 0xFF, 0xFF])                         # Table 17: 32h F9h, 38h-3Bh, 40h FEh
    b[0x6A] = 0x29                                                         # QER 010b (SR1 bit 6), p. 89
    b[0x110:0x118] = bytes([0x00, 0x36, 0x00, 0x27, 0x9D, 0xF9, 0xC0, 0x64])  # Table 19: F99Dh = suspend 1/1
    return bytes(b)


# W1434 ZC: a part the door does not know — the GigaDevice GD25Q64 (8 MiB) of a Zyxel PMG3000-D20B: patch 918's unknown-part
# lines with the 6-byte RDID a 3-byte-ID part repeats; spi-nor's copy of its SFDP space in sysfs. The SFDP is SYNTHETIC, written
# here from JESD216's layout (rev 1.6; the basic table 16 DWORDs at 30h: 1-1-2/1-2-2/1-4-4/1-1-4, 64 Mbit, 1-1-4 6Bh / 8 clocks,
# QER 110b; a vendor table id C8h, 3 DWORDs at 90h), every other byte 0xFF.
ST_GD = ("part unknown\njedec c84017c84017\nerr_latch unsupported (part not recognised)\n"
         "ecc unsupported (part not recognised)\n")


def sfdp_gd(n=160):
    b = bytearray(b"\xff" * n)
    b[0:24] = bytes([0x53, 0x46, 0x44, 0x50, 0x06, 0x01, 0x01, 0xFF, 0x00, 0x06, 0x01, 0x10, 0x30, 0x00, 0x00, 0xFF,
                     0xC8, 0x00, 0x01, 0x03, 0x90, 0x00, 0x00, 0xFF])
    b[0x30:0x3C] = bytes([0xE5, 0x20, 0xF1, 0xFF, 0xFF, 0xFF, 0xFF, 0x03, 0x44, 0xEB, 0x08, 0x6B])
    b[0x6A] = 0x6F                                                         # DWORD15 bits 22:20 = 110b
    return bytes(b)


# our image booted from image0 (U-Boot names the booting slot "linux"); (idx, name, offset, size)
MTD_IMAGE0 = [(0, "uboot", 0, 0x40000), (1, "uboot_env", 0x40000, 0x80000), (2, "linux", 0xC0000, 0x740000),
              (3, "rootfs", 0x300000, 0x500000), (4, "rootfs_data", 0x780000, 0x80000), (5, "image1", 0x800000, 0x800000)]
# the same image on an 8 MiB part (no image1): the chip ends at 0x800000
MTD_8M = [(0, "uboot", 0, 0x40000), (1, "uboot_env", 0x40000, 0x80000), (2, "linux", 0xC0000, 0x740000),
          (3, "rootfs", 0x300000, 0x500000), (4, "rootfs_data", 0x780000, 0x80000)]
MTD_IMAGE1 = [(0, "uboot", 0, 0x40000), (1, "uboot_env", 0x40000, 0x80000), (2, "image0", 0xC0000, 0x740000),
              (3, "linux", 0x800000, 0x800000), (4, "rootfs", 0xA00000, 0x600000), (5, "rootfs_data", 0xF00000, 0x100000)]


def U(addr):
    return (addr - MIN) // UNIT


# PLANTED ECC status: (flash address, units, ECCSR[2:0])
PLANTS = [(0x784000, 64, 1),        # an ECCDI run: the JFFS2 overlay (rootfs_data), multi-pass programmed
          (0x784400, 1, 3),         # ECCDI|EECCD right after it (a new run: another value)
          (0x790000, 3, 1),         # a second ECCDI run
          (0x200000, 1, 2),         # EECCD (a corrected single-bit error) in the kernel area of image0
          (0x900000, 1, 4)]         # EECC in image1 (outside the image0-booted "linux")
EIO_SPARE = [(U(0x500000), U(0x500000) + 1)]   # two units whose 16 copies disagree (inside rootfs)


def eccsr_bytes(plants=PLANTS):
    b = bytearray(UNITS)
    for addr, n, v in plants:
        for i in range(n):
            b[U(addr) + i] = v
    return bytes(b)


def check(name, cond, detail=""):
    results["n"] += 1
    if cond:
        print("PASS %s" % name)
    else:
        results["fail"] += 1
        print("FAIL %s %s" % (name, str(detail)[:900]))


def broken(msg):
    print("BROKEN PROBE: " + msg)
    sys.exit(2)


# ------------------------------------------------------------------------------------------------ the independent model
def model_scan(data, u0, u1, eio=(), mtds=(), cap=4096):
    """what the scan must report for the units [u0, u1) of data, with the -EIO unit ranges eio ([(a, b)] inclusive),
    reading as the program does (<= cap units a read, the door's short read before a bad unit, -EIO at one)"""
    bad = set()
    for a, b in eio:
        bad.update(range(a, b + 1))
    m = dict(units=0, unreadable=0, eccdi=0, eeccd=0, eecc=0, ecc_events=[], unreadable_units=[], runs=[], reads=0)
    parts = []
    for idx, name, off, size in sorted(mtds):
        lo, hi = max(off, MIN), min(off + size, END)
        if lo >= hi:
            continue
        a, b = (lo - MIN) // UNIT, (hi - MIN + UNIT - 1) // UNIT
        a, b = max(a, u0), min(b, u1)
        if a >= b:
            continue
        parts.append(dict(mtd=idx, name=name, offset=off, size=size, units_planned=b - a, units=0, unreadable=0, eccdi=0,
                          eeccd=0, eecc=0, _a=a, _b=b))
    run_open = False
    u = u0
    while u < u1:
        n = min(cap, u1 - u)
        m["reads"] += 1
        if u in bad:
            m["unreadable"] += 1
            if len(m["unreadable_units"]) < 32:
                m["unreadable_units"].append(MIN + u * UNIT)
            for p in parts:
                if p["_a"] <= u < p["_b"]:
                    p["unreadable"] += 1
            run_open = False
            u += 1
            continue
        stop = next((x for x in range(u, u + n) if x in bad), u + n)
        for x in range(u, stop):
            v = data[x] & 7
            m["units"] += 1
            for p in parts:
                if p["_a"] <= x < p["_b"]:
                    p["units"] += 1
            if not v:
                run_open = False
                continue
            for bit, k in ((1, "eccdi"), (2, "eeccd"), (4, "eecc")):
                if v & bit:
                    m[k] += 1
                    for p in parts:
                        if p["_a"] <= x < p["_b"]:
                            p[k] += 1
            if v & 6 and len(m["ecc_events"]) < 32:
                m["ecc_events"].append({"addr": MIN + x * UNIT, "eccsr": v})
            r = m["runs"]
            if run_open and r[-1]["eccsr"] == v and r[-1]["_next"] == x:
                r[-1]["units"] += 1
                r[-1]["_next"] = x + 1
            elif len(r) < 64:
                r.append({"addr": MIN + x * UNIT, "units": 1, "eccsr": v, "_next": x + 1})
                run_open = True
            else:
                run_open = False
        u = stop
    for r in m["runs"]:
        del r["_next"]
    for p in parts:
        del p["_a"], p["_b"]
    m["partitions"] = parts
    return m


def model_range(mode, mtds):
    if mode == "all":                           # the door's window, cut at the last partition's end (the chip's)
        end = min(END, max([off + size for _, _, off, size in mtds if size] or [END]))
        return 0, (end - MIN + UNIT - 1) // UNIT
    for idx, name, off, size in mtds:
        if name == "linux":
            return (max(off, MIN) - MIN) // UNIT, (min(off + size, END) - MIN + UNIT - 1) // UNIT
    return None


# ------------------------------------------------------------------------------------------------ the trees
def write_tree(root, *, status=ST_SPARE, uid=UID128, door=True, debugfs=True, mounts=True, eccsr=None, mtds=MTD_IMAGE0,
               proc_mtd=True, sysfs="s25fl128s1", sysfs_dev="spi0.0", faults=None, canary=True, sfdp=None,
               nor_sfdp=None):
    shutil.rmtree(root, ignore_errors=True)
    os.makedirs(os.path.join(root, "proc"))
    os.makedirs(os.path.join(root, "sys/bus/spi/devices"))
    os.makedirs(os.path.join(root, "sys/class/mtd"))
    os.makedirs(os.path.join(root, "sys/kernel/debug"))
    if mounts:
        lines = ["proc /proc proc rw,nosuid,nodev,noexec,noatime 0 0", "sysfs /sys sysfs rw,nosuid,nodev,noexec,noatime 0 0"]
        if debugfs:
            lines.append("debugfs /sys/kernel/debug debugfs rw,nosuid,nodev,noexec,noatime 0 0")
        open(os.path.join(root, "proc/mounts"), "w").write("\n".join(lines) + "\n")
    if door:
        d = os.path.join(root, "sys/kernel/debug/spi-falcon/flash_health")
        os.makedirs(d)
        st = status + ("note %s\n" % CANARY if canary else "")
        open(os.path.join(d, "status"), "w").write(st)
        if uid is not None:
            open(os.path.join(d, "unique_id"), "w").write(uid + "\n")
        open(os.path.join(d, "eccsr"), "wb").write(eccsr if eccsr is not None else eccsr_bytes())
        if sfdp is not None:                     # W1129: Macronix c22018 only (the door refuses it on every other part)
            open(os.path.join(d, "sfdp"), "wb").write(sfdp)
    if proc_mtd:
        txt = "dev:    size   erasesize  name\n" + "".join('mtd%d: %08x 00010000 "%s"\n' % (i, s, n) for i, n, o, s in mtds)
        open(os.path.join(root, "proc/mtd"), "w").write(txt)
        for i, n, o, s in mtds:
            os.makedirs(os.path.join(root, "sys/class/mtd/mtd%d" % i))
            open(os.path.join(root, "sys/class/mtd/mtd%d/offset" % i), "w").write("%d\n" % o)
    if sysfs is not None:
        os.makedirs(os.path.join(root, "sys/bus/spi/devices", sysfs_dev, "spi-nor"))
        open(os.path.join(root, "sys/bus/spi/devices", sysfs_dev, "spi-nor/partname"), "w").write(sysfs + "\n")
        if nor_sfdp is not None:                 # spi-nor's copy of the SFDP space (a sysfs binary attribute)
            open(os.path.join(root, "sys/bus/spi/devices", sysfs_dev, "spi-nor/sfdp"), "wb").write(nor_sfdp)
    if faults:
        open(os.path.join(root, "fh_faults"), "w").write("".join("%s\n" % f for f in faults))


def qenv(extra=None):
    e = dict(os.environ)
    e.setdefault("QEMU_CPU", "34Kf")
    e.update(extra or {})
    return e


def run_sbx(a, root, *args, json_out=True):
    argv = [shutil.which(a.qemu), a.sbx] + (["--json"] if json_out else []) + list(args)
    p = subprocess.run(argv, cwd=root, capture_output=True, text=True, timeout=300, env=qenv())
    try:
        return json.loads(p.stdout), p
    except ValueError:
        return None, p


def sec(d):
    return (d or {}).get("flash_health") or {}


DOCS = []


def scan_matches(name, s, want, extra=""):
    got = {k: s.get(k) for k in want}
    check("sbx.%s.scan" % name, got == want, {"diff": {k: (got[k], want[k]) for k in want if got[k] != want[k]}})


def scenario(a, name, want_rc, *, args=(), tree=None, check_fn=None):
    root = os.path.join(a.work, "sbx_" + name)
    write_tree(root, **(tree or {}))
    d, p = run_sbx(a, root, *args)
    check("sbx.%s.rc" % name, d is not None and p.returncode == want_rc, (p.returncode, p.stderr[-300:], p.stdout[:200]))
    if d is not None:
        DOCS.append(("sbx." + name, p.stdout))
        if check_fn:
            check_fn(sec(d))
    return d


def g_sbx(a):
    data = eccsr_bytes()

    def spare_none(s):
        check("sbx.spare_none.fields", s.get("available") is True and s.get("reason") is None and s.get("supported") is True
              and s.get("part") == "s25fl128s1" and s.get("jedec") == "0120184d0180" and s.get("sysfs_part") == "s25fl128s1"
              and s.get("part_match") is True and s.get("registers") == {"sr1": 0, "sr2": 0, "sr3": None, "cr1": 2, "scur": None}
              and s.get("err_latch") == {"supported": True, "p_err": False, "e_err": False, "reason": None}
              and s.get("ecc") == {"supported": True, "reason": None} and s.get("unique_id") == UID128
              and s.get("unique_id_bits") == 128 and s.get("sfdp") is None and s.get("scan") is None, s)
        # the canary is an unknown status key: counted, never echoed
        check("sbx.spare_none.unknown_key", s.get("errors") == ["status_unknown_key"], s.get("errors"))
    scenario(a, "spare_none", 0, check_fn=spare_none)

    for mode in ("linux", "all"):
        u0, u1 = model_range(mode, MTD_IMAGE0)
        want = model_scan(data, u0, u1, EIO_SPARE, MTD_IMAGE0)
        want.update(mode=mode, start=MIN + u0 * UNIT, end=MIN + u1 * UNIT, units_planned=u1 - u0, done=True,
                    ecc_events_truncated=False, unreadable_truncated=False, runs_truncated=False, busy_retries=0)

        def chk(s, want=want, mode=mode):
            scan_matches("spare_" + mode, s.get("scan") or {}, want)
            check("sbx.spare_%s.ok" % mode, s.get("supported") is True and (s.get("scan") or {}).get("ms") is not None, s.get("errors"))
        scenario(a, "spare_" + mode, 0, args=("--scan", mode), tree=dict(faults=["eio %d %d" % e for e in EIO_SPARE]),
                 check_fn=chk)

    # the slot booted is image1: "linux" is the upper 8 MiB
    u0, u1 = model_range("linux", MTD_IMAGE1)
    want = model_scan(data, u0, u1, (), MTD_IMAGE1)
    want.update(start=0x800000, end=0x1000000)
    scenario(a, "image1_linux", 0, args=("--scan", "linux"), tree=dict(mtds=MTD_IMAGE1),
             check_fn=lambda s: scan_matches("image1_linux", s.get("scan") or {}, want))

    # -EBUSY: retried and counted (status 3 + unique_id 2; eccsr 5)
    def busy(s):
        sc = s.get("scan") or {}
        check("sbx.busy.retried", s.get("busy_retries") == 5 and sc.get("busy_retries") == 5 and sc.get("done") is True and
              s.get("part") == "s25fl128s1" and s.get("unique_id") == UID128, (s.get("busy_retries"), sc.get("busy_retries")))
    scenario(a, "busy", 0, args=("--scan", "linux"), tree=dict(faults=["status_busy 3", "uid_busy 2", "ecc_busy 5"]),
             check_fn=busy)
    scenario(a, "busy_forever", 2, args=("--scan", "linux"), tree=dict(faults=["ecc_busy 100000"]),
             check_fn=lambda s: check("sbx.busy_forever.err", "scan_busy" in s.get("errors", []) and
                                      (s.get("scan") or {}).get("done") is False and
                                      (s.get("scan") or {}).get("busy_retries") == 150, s.get("scan")))
    scenario(a, "status_busy_forever", 2, tree=dict(faults=["status_busy 100000"]),
             check_fn=lambda s: check("sbx.status_busy_forever.err", s.get("errors") == ["status_busy"] and
                                      s.get("available") is True and s.get("part") is None and s.get("busy_retries") == 150,
                                      s))
    scenario(a, "uid_busy_forever", 2, tree=dict(faults=["uid_busy 100000"]),
             check_fn=lambda s: check("sbx.uid_busy_forever.err", "unique_id_busy" in s.get("errors", []) and
                                      s.get("unique_id") is None and s.get("part") == "s25fl128s1", s))
    # -EIO: more than the limit stops the scan
    lim = U(0x400000)
    scenario(a, "eio_limit", 2, args=("--scan", "linux"), tree=dict(faults=["eio %d %d" % (lim, lim + 4999)]),
             check_fn=lambda s: check("sbx.eio_limit.err", "scan_unreadable_limit" in s.get("errors", []) and
                                      (s.get("scan") or {}).get("unreadable") == 4097 and
                                      (s.get("scan") or {}).get("unreadable_truncated") is True and
                                      (s.get("scan") or {}).get("done") is False, s.get("scan")))
    # eccsr refuses although status said "ecc supported"; another errno; a file shorter than the range
    scenario(a, "ecc_refused", 2, args=("--scan", "linux"), tree=dict(faults=["ecc_errno 122"]),
             check_fn=lambda s: check("sbx.ecc_refused.err", "scan_refused" in s.get("errors", []), s.get("errors")))
    scenario(a, "ecc_errno", 2, args=("--scan", "linux"), tree=dict(faults=["ecc_errno 22"]),
             check_fn=lambda s: check("sbx.ecc_errno.err", "scan_read" in s.get("errors", []), s.get("errors")))
    scenario(a, "ecc_short", 2, args=("--scan", "all"), tree=dict(eccsr=bytes(1000)),
             check_fn=lambda s: check("sbx.ecc_short.err", "scan_short" in s.get("errors", []) and
                                      (s.get("scan") or {}).get("units") == 1000, s.get("scan")))
    # a smaller per-read cap (the door may return less than asked): the same counts
    u0, u1 = model_range("linux", MTD_IMAGE0)
    want = model_scan(data, u0, u1, EIO_SPARE, MTD_IMAGE0, cap=1000)
    scenario(a, "cap1000", 0, args=("--scan", "linux"),
             tree=dict(faults=["ecc_cap 1000"] + ["eio %d %d" % e for e in EIO_SPARE]),
             check_fn=lambda s: scan_matches("cap1000", s.get("scan") or {}, {k: want[k] for k in
                                             ("units", "unreadable", "eccdi", "eeccd", "eecc", "ecc_events", "runs", "reads",
                                              "partitions", "unreadable_units")}))

    # the live unit's W25Q128: registers + unique ID; no ECC, no latch -> exit 1
    def w25(s):
        check("sbx.w25.fields", s.get("available") is True and s.get("supported") is False and s.get("part") == "w25q128" and
              s.get("registers") == {"sr1": 0, "sr2": 2, "sr3": 96, "cr1": None, "scur": None} and
              s.get("err_latch") == {"supported": False, "p_err": None, "e_err": None,
                                     "reason": "no program/erase error latch on this part"} and
              s.get("ecc") == {"supported": False, "reason": "no internal ECC on this part"} and
              s.get("unique_id") == UID64 and s.get("unique_id_bits") == 64 and s.get("part_match") is True, s)
    scenario(a, "w25_none", 1, tree=dict(status=ST_W25, uid=UID64, sysfs="w25q128"), check_fn=w25)
    scenario(a, "w25_linux", 1, args=("--scan", "linux"), tree=dict(status=ST_W25, uid=UID64, sysfs="w25q128",
                                                                    faults=["ecc_errno 122"]),
             check_fn=lambda s: check("sbx.w25_linux.unsupported", "scan_unsupported" in s.get("errors", []) and
                                      (s.get("scan") or {}).get("reads") == 0 and (s.get("scan") or {}).get("done") is False,
                                      s.get("scan")))
    # an unknown part: no unique-ID read, no match verdict
    scenario(a, "unknown_part", 1, tree=dict(status=ST_UNKNOWN, sysfs="s25fl129p0"),
             check_fn=lambda s: check("sbx.unknown_part.fields", s.get("part") == "unknown" and s.get("unique_id") is None and
                                      s.get("part_match") is None and "part_unknown" in s.get("errors", []) and
                                      s.get("registers") == {"sr1": None, "sr2": None, "sr3": None, "cr1": None, "scur": None}, s))
    # absent: debugfs not mounted · mounted without the door · the mounts table unreadable
    scenario(a, "no_debugfs", 1, tree=dict(door=False, debugfs=False),
             check_fn=lambda s: check("sbx.no_debugfs.reason", s.get("available") is False and
                                      s.get("reason") == "debugfs_not_mounted" and s.get("part") is None and
                                      s.get("errors") == ["debugfs_not_mounted"], s))
    scenario(a, "no_door", 1, tree=dict(door=False),
             check_fn=lambda s: check("sbx.no_door.reason", s.get("reason") == "no_door" and s.get("errors") == ["no_door"], s))
    scenario(a, "no_mounts", 1, tree=dict(door=False, mounts=False),
             check_fn=lambda s: check("sbx.no_mounts.reason", s.get("reason") == "no_door" and
                                      s.get("errors") == ["no_door", "mounts_unreadable"], s))
    scenario(a, "no_permission", 2, tree=dict(faults=["status_errno 13"]),
             check_fn=lambda s: check("sbx.no_permission.reason", s.get("available") is False and
                                      s.get("reason") == "no_permission", s))
    # malformed status · part mismatch with spi-nor · no "linux" partition · spi-nor found by listing · no /proc/mtd
    scenario(a, "malformed", 2, tree=dict(status="part s25fl128s1\njedec 0120184d0180\necc maybe\n"),
             check_fn=lambda s: check("sbx.malformed.err", "status_malformed" in s.get("errors", []) and s.get("part") is None, s))
    scenario(a, "mismatch", 2, tree=dict(sysfs="w25q128"),
             check_fn=lambda s: check("sbx.mismatch.err", "part_mismatch" in s.get("errors", []) and
                                      s.get("part_match") is False, s))
    scenario(a, "no_linux", 2, args=("--scan", "linux"), tree=dict(mtds=[m for m in MTD_IMAGE0 if m[1] != "linux"]),
             check_fn=lambda s: check("sbx.no_linux.err", "no_linux_partition" in s.get("errors", []) and
                                      (s.get("scan") or {}).get("start") is None, s.get("scan")))
    scenario(a, "sysfs_listing", 0, tree=dict(sysfs_dev="spi1.0"),
             check_fn=lambda s: check("sbx.sysfs_listing", s.get("sysfs_part") == "s25fl128s1" and s.get("part_match") is True, s))
    scenario(a, "no_sysfs", 0, tree=dict(sysfs=None),
             check_fn=lambda s: check("sbx.no_sysfs", s.get("sysfs_part") is None and s.get("part_match") is None and
                                      "sysfs_part_missing" in s.get("errors", []), s))
    want_all = model_scan(data, 0, UNITS, (), ())
    scenario(a, "no_proc_mtd", 0, args=("--scan", "all"), tree=dict(proc_mtd=False),
             check_fn=lambda s: check("sbx.no_proc_mtd", "no_mtd" in s.get("errors", []) and
                                      (s.get("scan") or {}).get("partitions") == [] and
                                      (s.get("scan") or {}).get("eccdi") == want_all["eccdi"], s.get("scan")))
    # W1129, Macronix c22018 (spi-nor names no part: no sysfs partname). The door refuses its unique_id (-EOPNOTSUPP: 122 on MIPS):
    # not an error. The SFDP space is read and decoded; with SFDP the SCUR fail flags are the error latch.
    mxt = dict(status=ST_MX, uid=None, sysfs=None, sfdp=sfdp_45g(), faults=["uid_errno 122"])

    def mx(s):
        f = s.get("sfdp") or {}
        check("sbx.mx.fields", s.get("part") == "mx25l128xx" and s.get("jedec") == "c22018" and s.get("supported") is False and
              s.get("registers") == {"sr1": 0, "sr2": None, "sr3": None, "cr1": None, "scur": 1} and
              s.get("err_latch") == {"supported": True, "p_err": False, "e_err": False, "reason": None} and
              s.get("ecc") == {"supported": False, "reason": "no internal ECC on this part"} and s.get("unique_id") is None and
              s.get("errors") == ["status_unknown_key", "sysfs_part_missing"], s)
        check("sbx.mx.sfdp", f.get("present") is True and f.get("revision") == "1.6" and f.get("headers") == 3 and
              [t.get("id") for t in f.get("tables", [])] == [0xff00, 0xffc2, 0xff84] and f.get("bfpt_dwords") == 16 and
              f.get("read_1_1_4") is True and f.get("op_1_1_4") == 0x6B and f.get("dummy_1_1_4") == 8 and f.get("qer") == 2 and
              f.get("four_byte_table") is True and f.get("suspend") is True and f.get("published_match") == "MX25L12845G" and
              f.get("bytes") == " ".join(sfdp_45g()[i:i + 4].hex() for i in range(0, 512, 4)) and
              not re.search(r"[0-9a-fA-F]{32}", f.get("bytes") or ""), {k: f.get(k) for k in ("revision", "headers", "qer", "published_match")})
    scenario(a, "mx", 1, tree=mxt, check_fn=mx)
    # the MX25L12805D: no SFDP (its idle bus reads FF), no fail flags
    scenario(a, "mx05", 1, tree=dict(mxt, status=ST_MX05, sfdp=b"\xff" * 512),
             check_fn=lambda s: check("sbx.mx05.fields", (s.get("sfdp") or {}).get("present") is False and
                                      (s.get("sfdp") or {}).get("published_match") is None and
                                      s.get("err_latch", {}).get("supported") is False and
                                      "sfdp_mismatch" not in s.get("errors", []), s))
    # the status says present, the file has no signature (or the reverse): the two reads disagree -> exit 2
    scenario(a, "mx_mismatch", 2, tree=dict(mxt, sfdp=b"\x00" * 512),
             check_fn=lambda s: check("sbx.mx_mismatch.err", "sfdp_mismatch" in s.get("errors", []), s.get("errors")))
    # -EBUSY on the sfdp file: retried; for ever: an error; a file too short to hold a header: an error
    scenario(a, "mx_sfdp_busy", 1, tree=dict(mxt, faults=["uid_errno 122", "sfdp_busy 4"]),
             check_fn=lambda s: check("sbx.mx_sfdp_busy.retried", s.get("busy_retries") == 4 and
                                      (s.get("sfdp") or {}).get("published_match") == "MX25L12845G", s.get("busy_retries")))
    scenario(a, "mx_sfdp_busy_forever", 2, tree=dict(mxt, faults=["uid_errno 122", "sfdp_busy 100000"]),
             check_fn=lambda s: check("sbx.mx_sfdp_busy_forever.err", "sfdp_busy" in s.get("errors", []) and
                                      s.get("sfdp") is None, s.get("errors")))
    scenario(a, "mx_sfdp_short", 2, tree=dict(mxt, sfdp=b"SFDP"),
             check_fn=lambda s: check("sbx.mx_sfdp_short.err", "sfdp_read" in s.get("errors", []) and s.get("sfdp") is None,
                                      s.get("errors")))
    # a part without an sfdp line never reads the file (the spare's tree has none: an attempt would be sfdp_read)
    scenario(a, "no_sfdp_line", 0, tree=dict(sfdp=sfdp_45g()),
             check_fn=lambda s: check("sbx.no_sfdp_line", s.get("sfdp") is None and "sfdp_read" not in s.get("errors", []),
                                      s.get("errors")))

    # W1434 ZC: the GD25Q64. Registers not read (null, never "absent" or "healthy"), its SFDP from spi-nor's copy (size, the
    # quad-enable bit's place), the scan window ending at the 8 MiB chip's end, exit 1 (not every register readable)
    gdt = dict(status=ST_GD, uid=None, sysfs="gd25q64", nor_sfdp=sfdp_gd(), mtds=MTD_8M)
    u0, u1 = model_range("all", MTD_8M)

    def gd(s):
        f = s.get("sfdp") or {}
        sc = s.get("scan") or {}
        check("sbx.gd.fields", s.get("part") == "unknown" and s.get("jedec") == "c84017c84017" and
              s.get("sysfs_part") == "gd25q64" and s.get("part_match") is None and s.get("supported") is False and
              s.get("registers") == {"sr1": None, "sr2": None, "sr3": None, "cr1": None, "scur": None} and
              s.get("err_latch") == {"supported": False, "p_err": None, "e_err": None, "reason": "part not recognised"} and
              s.get("ecc") == {"supported": False, "reason": "part not recognised"} and s.get("unique_id") is None and
              s.get("errors") == ["status_unknown_key", "part_unknown", "scan_unsupported"], s)
        check("sbx.gd.sfdp", f.get("present") is True and f.get("source") == "spi-nor" and f.get("revision") == "1.6" and
              f.get("headers") == 2 and [t.get("id") for t in f.get("tables", [])] == [0xff00, 0xffc8] and
              f.get("bfpt_dwords") == 16 and f.get("density") == 8 << 20 and f.get("qer") == 6 and
              f.get("read_1_1_2") is True and f.get("read_1_1_4") is True and f.get("op_1_1_4") == 0x6B and
              f.get("quad_enable") == {"register": "sr2", "bit": 1, "from": "spi-nor default", "set": None} and
              f.get("published_match") is None and f.get("suspend") is None and
              f.get("bytes") == " ".join(sfdp_gd()[i:i + 4].hex() for i in range(0, 160, 4)), f)
        check("sbx.gd.scan", sc.get("start") == MIN + u0 * UNIT and sc.get("end") == 0x800000 == MIN + u1 * UNIT and
              sc.get("units_planned") == u1 - u0 and sc.get("reads") == 0 and sc.get("done") is False and
              [p.get("name") for p in sc.get("partitions", [])] == ["linux", "rootfs", "rootfs_data"], sc)
    scenario(a, "gd", 1, args=("--scan", "all"), tree=gdt, check_fn=gd)
    root = os.path.join(a.work, "sbx_gd_text")
    write_tree(root, **gdt)
    d, p = run_sbx(a, root, json_out=False)
    check("sbx.gd.text", p.returncode == 1 and "spi-nor found gd25q64" in p.stdout and
          "registers       : not read (the kernel's health door does not know this part)" in p.stdout and
          "8192 KiB (spi-nor's copy, read at start-up)" in p.stdout and
          "quad enable     : sr2 bit 1 (spi-nor's default for this part's SFDP), not read" in p.stdout and
          "Macronix" not in p.stdout and "MX25" not in p.stdout, (p.returncode, p.stdout[:900]))
    # no SFDP copy (spi-nor read none): nothing claimed, no error; a copy too short for a header: an error
    scenario(a, "gd_no_sfdp", 1, tree=dict(gdt, nor_sfdp=None),
             check_fn=lambda s: check("sbx.gd_no_sfdp", s.get("sfdp") is None and
                                      s.get("errors") == ["status_unknown_key", "part_unknown"], s.get("errors")))
    scenario(a, "gd_sfdp_short", 2, tree=dict(gdt, nor_sfdp=b"SFDP"),
             check_fn=lambda s: check("sbx.gd_sfdp_short.err", "sfdp_read" in s.get("errors", []) and s.get("sfdp") is None,
                                      s.get("errors")))
    # the copy found through the device listing (not spi0.0) too
    scenario(a, "gd_listing", 1, tree=dict(gdt, sysfs_dev="spi1.0"),
             check_fn=lambda s: check("sbx.gd_listing", (s.get("sfdp") or {}).get("source") == "spi-nor" and
                                      s.get("sysfs_part") == "gd25q64", s.get("sfdp")))
    # a part the door KNOWS keeps the door's record only: spi-nor's copy is never read for it (the measured parts read as before)
    scenario(a, "w25_nor_sfdp", 1, tree=dict(status=ST_W25, uid=UID64, sysfs="w25q128", nor_sfdp=sfdp_gd()),
             check_fn=lambda s: check("sbx.w25_nor_sfdp.same", s.get("sfdp") is None and
                                      s.get("registers") == {"sr1": 0, "sr2": 2, "sr3": 96, "cr1": None, "scur": None}, s))
    # a Macronix door SFDP beside a spi-nor copy: the door's is the one read
    scenario(a, "mx_nor_sfdp", 1, tree=dict(mxt, sysfs="mx25l128xx", nor_sfdp=sfdp_gd()),
             check_fn=lambda s: check("sbx.mx_nor_sfdp.door", (s.get("sfdp") or {}).get("source") == "door" and
                                      (s.get("sfdp") or {}).get("published_match") == "MX25L12845G" and
                                      (s.get("sfdp") or {}).get("quad_enable") == {"register": "sr1", "bit": 6, "from": "sfdp",
                                                                                   "set": False}, s.get("sfdp")))

    # the p_err latch set (a failed program U-Boot left)
    scenario(a, "p_err", 0, tree=dict(status=ST_SPARE.replace("sr1 0x00", "sr1 0x40").replace("p_err=0", "p_err=1")),
             check_fn=lambda s: check("sbx.p_err", s.get("err_latch", {}).get("p_err") is True and
                                      s.get("registers", {}).get("sr1") == 64, s.get("err_latch")))

    # the human summary
    root = os.path.join(a.work, "sbx_text")
    write_tree(root, faults=["eio %d %d" % e for e in EIO_SPARE])
    d, p = run_sbx(a, root, "--scan", "linux", json_out=False)
    check("sbx.text", p.returncode == 0 and p.stdout.startswith("flash health") and "spi-nor agrees" in p.stdout and
          "ECCDI 68" in p.stdout and "EECCD 2" in p.stdout and "2 unreadable" in p.stdout, (p.returncode, p.stdout[:600]))
    # usage: nothing on stdout, rc 2
    for args in (["--scan", "bogus"], ["--bogus"], ["--scan"], ["--json", "x"]):
        d, p = run_sbx(a, root, *args, json_out=False)
        check("sbx.usage_%s" % "_".join(re.sub(r"\W", "", x) for x in args),
              p.returncode == 2 and not p.stdout and "usage: flash_health" in p.stderr, (p.returncode, p.stdout[:80]))
    leaks = [n for n, txt in DOCS if CANARY in txt]
    check("sbx.no_echo", DOCS and not leaks, leaks)


# ------------------------------------------------------------------------------------------------ the real program
def strace_lines(err):
    return [l for l in err.splitlines() if re.match(r"^\d+ \w+\(", l)]


def g_mips(a):
    q = shutil.which(a.qemu)
    root = os.path.join(a.work, "mips_spare")
    write_tree(root, canary=False)
    data = eccsr_bytes()
    env = qenv({"QEMU_LD_PREFIX": root})
    p = subprocess.run([q, "-strace", a.mips, "--json", "--scan", "all"], cwd=root, capture_output=True, text=True, timeout=300,
                       env=env)
    try:
        d = json.loads(p.stdout)
    except ValueError:
        d = None
    s = sec(d)
    want = model_scan(data, 0, UNITS, (), MTD_IMAGE0)
    check("mips.runs", p.returncode == 0 and s.get("supported") is True and s.get("part_match") is True and
          s.get("errors") == [], (p.returncode, s.get("errors"), p.stderr[-300:]))
    sc = s.get("scan") or {}
    check("mips.counts", {k: sc.get(k) for k in ("units", "eccdi", "eeccd", "eecc", "ecc_events", "runs", "partitions", "reads")}
          == {k: want[k] for k in ("units", "eccdi", "eeccd", "eecc", "ecc_events", "runs", "partitions", "reads")},
          {k: (sc.get(k), want[k]) for k in ("units", "eccdi", "eeccd", "eecc", "reads")})
    sl = strace_lines(p.stderr)
    opens = [l for l in sl if re.search(r" open(at)?\(", l)]
    rw = [l for l in opens if re.search(r"O_(WRONLY|RDWR|CREAT|TRUNC|APPEND)", l)]
    writes = [l for l in sl if re.search(r" (write|writev|pwrite64|pwritev)\(", l) and not re.search(r" (write|writev)\(1,", l)]
    forbidden = [l for l in sl if re.search(r" (unlink|unlinkat|rename|renameat2?|mkdir|mkdirat|ftruncate64|truncate64|"
                                            r"fsync|sync|mount|umount2?|chmod|fchmod|ioctl|socket|connect|bind)\(", l)]
    check("mips.readonly", d is not None and opens and not rw and not writes and not forbidden,
          {"rw": rw[:2], "writes": writes[:2], "forbidden": forbidden[:2]})
    ecc_fd = None
    for l in opens:
        m = re.search(r'open(?:at)?\((?:AT_FDCWD,)?"([^"]+)".*\) = (\d+)', l)
        if m and m.group(1).endswith("/flash_health/eccsr"):
            ecc_fd = m.group(2)
    preads = [l for l in sl if re.search(r" pread64\(%s," % ecc_fd, l)] if ecc_fd else []
    sizes = [int(re.search(r"pread64\(\d+,0x[0-9a-f]+,(\d+),", l).group(1)) for l in preads]
    got = [int(re.search(r"\) = (-?\d+)", l).group(1)) for l in preads]
    check("mips.streaming", preads and max(sizes) <= 4096 and sum(got) == UNITS and len(preads) == want["reads"],
          {"preads": len(preads), "max": max(sizes) if sizes else None, "sum": sum(got)})
    if d is not None:
        DOCS.append(("mips.runs", p.stdout))
    for args in (["--scan", "x"], ["--bogus"]):
        p = subprocess.run([q, a.mips] + args, cwd=root, capture_output=True, text=True, timeout=60, env=env)
        check("mips.usage_%s" % "_".join(re.sub(r"\W", "", x) for x in args), p.returncode == 2 and not p.stdout and
              "usage: flash_health" in p.stderr, (p.returncode, p.stdout[:80]))
    if a.omng:
        p = subprocess.run([q, a.omng, "flash_health", "--json"], cwd=root, capture_output=True, text=True, timeout=60, env=env)
        try:
            d = json.loads(p.stdout)
        except ValueError:
            d = None
        check("mips.omng_dispatch", p.returncode == 0 and d and d.get("tool") == "flash_health" and
              sec(d).get("unique_id") == UID128, (p.returncode, p.stdout[:160]))


def g_schema(a):
    if not DOCS:
        check("schema.docs", False, "no document to validate")
        return
    for name, txt in DOCS:
        f = os.path.join(a.work, "doc_%s.json" % re.sub(r"\W", "_", name))
        open(f, "w").write(txt)
        p = subprocess.run([sys.executable, STATUS_CHECK, "--tool", "flash_health", "--canary", CANARY, f],
                           capture_output=True, text=True)
        check("schema.%s" % name, p.returncode == 0, p.stdout[-500:])


def g_d12(a):
    """unique_id leaves the unit only with consent: both strippers, both modes"""
    root = os.path.join(a.work, "d12")
    write_tree(root, canary=False)
    d, p = run_sbx(a, root)
    if d is None:
        check("d12.doc", False, p.stderr[-300:])
        return
    f = os.path.join(a.work, "d12.json")
    open(f, "w").write(p.stdout)
    sc = subprocess.run([sys.executable, STATUS_CHECK, "--strip-personal", "--tool", "flash_health", f], capture_output=True,
                        text=True)
    kp = subprocess.run([sys.executable, STATUS_CHECK, "--strip-personal", "--keep-personal", "--tool", "flash_health", f],
                        capture_output=True, text=True)
    check("d12.status_check.no_consent", sc.returncode == 0 and UID128 not in sc.stdout and
          '"unique_id"' not in sc.stdout and '"part": "s25fl128s1"' in sc.stdout.replace('":"', '": "'), sc.stdout[:300])
    check("d12.status_check.consent", kp.returncode == 0 and UID128 in kp.stdout, kp.stdout[:300])
    if a.strip:
        q = shutil.which(a.qemu)
        st = subprocess.run([q, a.strip, SCHEMA, "flash_health", f], capture_output=True, text=True, timeout=60, env=qenv())
        try:
            same = json.loads(st.stdout) == json.loads(sc.stdout)
        except ValueError:
            same = False
        check("d12.omng_strip.no_consent", st.returncode == 0 and UID128 not in st.stdout and same,
              (st.returncode, st.stdout[:300], st.stderr[-200:]))


def json_only(a):
    root = os.path.join(a.work, "json")
    write_tree(root, faults=["eio %d %d" % e for e in EIO_SPARE])
    d, p = run_sbx(a, root, "--scan", "all")
    if d is None or p.returncode != 0:
        broken("the sandbox produced no document: rc %d %s" % (p.returncode, p.stderr[-300:]))
    out = os.path.join(a.status_json, "flash_health")
    os.makedirs(out, exist_ok=True)
    open(os.path.join(out, "flash_health.json"), "w").write(p.stdout)
    open(os.path.join(out, "flash_health.canaries"), "w").write(CANARY + "\n")
    print("fh_sbx: wrote %s" % os.path.join(out, "flash_health.json"))
    return 0


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--sbx", required=True)
    ap.add_argument("--mips")
    ap.add_argument("--omng")
    ap.add_argument("--strip")
    ap.add_argument("--qemu", required=True)
    ap.add_argument("--work", required=True)
    ap.add_argument("--only", default="")
    ap.add_argument("--json-only", action="store_true")
    ap.add_argument("--status-json")
    a = ap.parse_args()
    for k in ("sbx", "mips", "omng", "strip", "work", "status_json"):
        if getattr(a, k):
            setattr(a, k, os.path.abspath(getattr(a, k)))
    if not shutil.which(a.qemu):
        broken("qemu %s not found" % a.qemu)
    for f in [a.sbx] + ([a.mips] if a.mips else []):
        if not os.path.isfile(f):
            broken("%s missing" % f)
    os.makedirs(a.work, exist_ok=True)
    if a.json_only:
        if not a.status_json:
            broken("--json-only needs --status-json")
        return json_only(a)
    only = set(x for x in a.only.split(",") if x)
    if not only or "sbx" in only:
        g_sbx(a)
    if not only or "mips" in only:
        if not a.mips:
            broken("--mips missing")
        g_mips(a)
    if not only or "schema" in only:
        g_schema(a)
    if not only or "d12" in only:
        g_d12(a)
    print("fh_sbx: %d checks, %d failed" % (results["n"], results["fail"]))
    return 1 if results["fail"] else 0


if __name__ == "__main__":
    sys.exit(main())
