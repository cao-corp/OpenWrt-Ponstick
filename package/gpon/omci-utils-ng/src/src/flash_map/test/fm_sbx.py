#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""fm_sbx.py — `omng flash_map` as a PROGRAM under qemu over a FAKE NOR flash, with U-Boot and the boot modelled HERE (W950).

    fm_sbx.py --sbx <flash_map.sbx> --qemu Q --work DIR [--ft-sbx <flash_test.sbx>] [--only GROUPS] [--cut-stride N]

THE UNIT. ./flash.img is the 16 MiB NOR (program = AND, erase = 0xFF) with the env's two copies at 0x40000 / 0x80000 in U-Boot's
format (CRC-32 + flag + data; ft_sbx.py's env_image / uboot_env — the flash_test sandbox's own model, imported), the spare's
boot chain (select_image, boot_imageN, kernelN_from_sf, addmtdpartsN, kernelN_offs, imageN_addr: DATA, device_backup/spare/), our
image in image0 (a uImage with a valid header CRC, an EROFS superblock, kernel + rootfs = SPAN bytes) and an old image in image1.

THE BOOT (boot()): U-Boot's copy selection (ft_sbx.uboot_env) and select_image (committed_image, imageN_is_valid; the boot-once
mailbox as an argument), then what boot_imageN does: the kernel read at kernelN_offs, the partition table from addmtdpartsN — and
the start is GOOD only when the uImage there is our image byte for byte AND the table's "linux" starts at that same offset (a kernel
from one slot over another slot's table would mount a foreign rootfs). The kernel's table (proc/mtd, sys/class/mtd/*/offset,
proc/cmdline) is then generated from that table with mtdsplit's children (kernel, rootfs, rootfs_data at linux + SPAN), and
preinit runs `flash_map preinit` on it (a `rebooted` file = it restarted: boot again). mount_root is modelled on rootfs_data:
a JFFS2 starting with the cleanmarker and the node of sysupgrade.tgz = THOSE settings restored (extracted and compared); the
0xdeadc0de mark = default settings; anything else = the old overlay kept.

Nothing below trusts the program's report for a safety property: every verdict is recomputed from the flash file.
Groups (PASS/FAIL <name>; fm_mutate.py keys on the names):
  show.*     the map on two slots (from image0 and image1), the single layout, an unsupported env (W1238: its slots listed from
             the kernel's partitions, from_kernel, the same parts the backup reads)
  copy.*     image0 -> image1 and image1 -> image0, with and without settings: the bytes, the settings JFFS2, the rest erased,
             the env (only the target's valid flag moved), U-Boot still starts the running slot; status; the refusals; a failed
             program; a POWER CUT after every operation, then a re-run that finishes
  layout.*   grow, the single conversion, shrink (runtime + both preinit starts), the factory layout from single and from a grown
             layout; refusals; a POWER CUT after every operation of the runtime half and of each preinit start
  room.*     the settings a shrink carries against the new overlay (refused at run, withdrawn at start 1, never written past it
             at start 2), a start 2 / start 1 that fails a write gives the change up at once, no settings file left behind
  backup.*   the tar stream (members in order, every byte, SHA256SUMS, manifest.json), --raw, --sums, --plan; single layout
  oneslot.*  flash_test on the single layout: refused, nothing written
rc 0 all passed · 1 a check failed · 2 BROKEN PROBE.
LIMITS: power cuts fall BETWEEN operations (a half-erased / half-programmed block is the part's; the target slot's invalid flag and
the stash's CRC make either harmless, and uenv's CRC-last write protocol is proven by test-uenv-fault); the JFFS2 mount is modelled
(the real kernel's deadc0de erase and fstools' restore are OpenWrt's, the bytes are proven equal to mtd's by test-flash_map-jffs2).
"""
import argparse, binascii, fcntl, hashlib, io, json, os, re, shutil, struct, subprocess, sys, tarfile, zlib

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "flash_test", "test"))
import ft_sbx  # noqa: E402  (the flash_test sandbox's env model: env_image / env_parse / uboot_env)

FLASH = 16 << 20
B = 0x10000
ENV0, ENV1, ENVSZ = 0x40000, 0x80000, 0x10000
S0 = 0xC0000
FACT = 0x800000
SPAN = 0x690000                 # kernel + rootfs: rootfs_data at S0 + SPAN (the spare's table: rootfs_data @0x750000)
KOFF = 0x1F0000                 # the rootfs starts at slot + KOFF
MP = "setenv mtdparts mtdparts=sflash:256k(uboot)ro,512k(uboot_env),"
PREINIT_MOUNTS = "/dev/root / erofs ro,relatime 0 0\nproc /proc proc rw,nosuid,nodev,noexec,noatime 0 0\ntmpfs /tmp tmpfs rw,nosuid,nodev,noatime 0 0\n"
CM = bytes.fromhex("19852003 0000000c f060dc98".replace(" ", ""))
EOFM = bytes.fromhex("deadc0de")
results = {"fail": 0, "n": 0}


def check(name, cond, detail=""):
    results["n"] += 1
    if cond:
        print("PASS %s" % name)
    else:
        results["fail"] += 1
        print("FAIL %s%s" % (name, (" — " + str(detail)[:400]) if detail else ""))
    sys.stdout.flush()
    return cond


# ---------------------------------------------------------------------------------------------- the images
def be32(v):
    return struct.pack(">I", v & 0xffffffff)


def make_image(tag, span=SPAN):
    """a uImage (header CRC valid, MIPS kernel) + an EROFS superblock at KOFF: span bytes, deterministic per tag"""
    body = ft_sbx.slot_bytes(tag, span)
    ks = KOFF - 64 - 0x1000
    name = ("Peter-Pon r950 OpenWrt 6.18.1" if tag.startswith("ours") else "MIPS OpenWrt Linux-3.10.108").encode().ljust(32, b"\0")
    hdr = bytearray(struct.pack(">IIIIIII", 0x27051956, 0, 1700000000, ks, 0x80002000, 0x80002000, 0) +
                    bytes([5, 5, 2, 3]) + name)
    hdr[4:8] = be32(binascii.crc32(bytes(hdr)))
    img = bytearray(body)
    img[0:64] = hdr
    sb = bytearray(64)
    used_blocks = (span - KOFF) >> 12
    struct.pack_into("<I", sb, 0, 0xE0F5E1E2)
    sb[12] = 12
    struct.pack_into("<I", sb, 36, used_blocks)
    img[KOFF + 1024:KOFF + 1024 + 64] = sb
    return bytes(img)


OURS = make_image("ours-r950")
OLD1 = make_image("old-r940")


def base_env(layout=("two", FACT), committed="0", v0="1", v1="1", extra=None):
    kind, b = layout
    sel = ft_sbx.SELECT_IMAGE
    pairs = [("bootcmd", "run flash_flash"), ("flash_flash", "run select_image boot_image"), ("select_image", sel),
             ("boot_image", "run boot_image${c_img};"),
             ("boot_image0", "run kernel0_from_sf flashargs addmtdparts0 addmisc && bootm ${ram_addr};run kernel0_from_sf_std flashargs addmtdparts0 addmisc && bootm ${ram_addr}"),
             ("boot_image1", "run kernel1_from_sf flashargs addip addmtdparts1 addmisc && bootm ${ram_addr};run kernel1_from_sf_std flashargs addip addmtdparts1 addmisc && bootm ${ram_addr}"),
             ("kernel0_from_sf", "sf probe 0 104000000;sf read ${ram_addr} ${kernel0_offs} ${max_kernel_size}"),
             ("kernel1_from_sf", "sf probe 0 104000000;sf read ${ram_addr} ${kernel1_offs} ${max_kernel_size}"),
             ("kernel0_from_sf_std", "sf probe 0;sf read ${ram_addr} ${kernel0_offs} ${max_kernel_size}"),
             ("kernel1_from_sf_std", "sf probe 0;sf read ${ram_addr} ${kernel1_offs} ${max_kernel_size}"),
             ("kernel0_offs", "0xC0000"), ("image0_addr", "0xB00C0000"), ("max_kernel_size", "210000"),
             ("committed_image", committed), ("image0_is_valid", v0), ("image1_is_valid", v1),
             ("env_offs", "0x40000"), ("env_offs_redund", "0x80000"), ("goi_config", "ZZCALIBRATION0123"),
             ("nSerial", "HWTC00000000"), ("ethaddr", "02:00:00:00:00:01"), ("ipaddr", "192.168.1.10")]
    if kind == "single":
        mp = MP + "15616k(linux)"
        pairs += [("addmtdparts0", mp), ("addmtdparts1", mp), ("kernel1_offs", "0xC0000"), ("image1_addr", "0xB00C0000")]
    else:
        a, c = (b - S0) // 1024, (FLASH - b) // 1024
        pairs += [("addmtdparts0", MP + "%dk(linux),%dk(image1)" % (a, c)), ("addmtdparts1", MP + "%dk(image0),%dk(linux)" % (a, c)),
                  ("kernel1_offs", "0x%X" % b), ("image1_addr", "0x%X" % (0xB0000000 + b))]
    d = dict(pairs)
    for k, v in (extra or {}).items():
        if v is None:
            d.pop(k, None)
        else:
            d[k] = v
    return list(d.items())


def overlay_bytes(n, clean_every=0):
    """an old JFFS2 overlay: blocks of 'data' (a cleanmarker + nodes), every clean_every-th block clean"""
    out = bytearray()
    for k in range(n // B):
        if clean_every and k % clean_every == clean_every - 1:
            out += CM + b"\xff" * (B - 12)
        else:
            out += CM + ft_sbx.slot_bytes("ov%d" % k, B - 12)
    return bytes(out)


def make_flash(layout=("two", FACT), running=0, env_pairs=None, overlay_clean_every=7, image1=None):
    kind, b = layout
    f = bytearray(b"\xff" * FLASH)
    f[0:0x40000] = ft_sbx.slot_bytes("uboot", 0x40000)
    end0 = FLASH if kind == "single" else b
    f[S0:S0 + SPAN] = OURS
    f[S0 + SPAN:end0] = overlay_bytes(end0 - S0 - SPAN, overlay_clean_every)
    if kind == "two":
        img1 = OURS if running == 1 else (image1 if image1 is not None else OLD1)
        f[b:b + len(img1)] = img1
        if running == 1:
            f[b + SPAN:FLASH] = overlay_bytes(FLASH - b - SPAN, overlay_clean_every)
    pairs = env_pairs if env_pairs is not None else base_env(layout, committed=str(running))
    f[ENV0:ENV0 + ENVSZ] = ft_sbx.env_image(pairs, 1)
    f[ENV1:ENV1 + ENVSZ] = ft_sbx.env_image(pairs, 0)
    return f


# ---------------------------------------------------------------------------------------------- the boot
def mp_parse(v):
    """addmtdpartsN's value -> [(name, off, size)] or None"""
    m = re.match(r"^setenv mtdparts mtdparts=sflash:(.*)$", v or "")
    if not m:
        return None
    off, out = 0, []
    for p in m.group(1).split(","):
        mm = re.match(r"^(\d+)k\(([a-z0-9_]+)\)(ro)?$", p)
        if not mm:
            return None
        size = int(mm.group(1)) * 1024
        out.append((mm.group(2), off, size))
        off += size
    return out if off == FLASH else None


def boot(f, mailbox=None):
    """-> dict(ok, slot, why, table, env) — what U-Boot starts and whether that start is good (see the docstring)"""
    env = ft_sbx.uboot_env(bytes(f))
    if env is None:
        return dict(ok=False, why="no valid env copy")
    c = env.get("committed_image", "")
    if mailbox in ("0", "1"):
        c = mailbox
    if c == "0" and env.get("image0_is_valid") == "0":
        c = "1"
    if c == "1" and env.get("image1_is_valid") == "0":
        c = "0"
    if env.get("image0_is_valid") == "0" and env.get("image1_is_valid") == "0":
        c = "_err"
    if c not in ("0", "1"):
        return dict(ok=False, why="select_image: %s" % c, env=env)
    try:
        ko = int(env.get("kernel%s_offs" % c, ""), 16)
    except ValueError:
        return dict(ok=False, why="kernel%s_offs unreadable" % c, env=env)
    table = mp_parse(env.get("addmtdparts%s" % c))
    if table is None:
        return dict(ok=False, why="addmtdparts%s unparsable" % c, env=env)
    lin = [t for t in table if t[0] == "linux"]
    if len(lin) != 1 or lin[0][1] != ko:
        return dict(ok=False, why="kernel at 0x%x but the table's linux at %s" % (ko, lin), env=env)
    if bytes(f[ko:ko + SPAN]) != OURS:
        return dict(ok=False, why="the slot at 0x%x does not hold our image" % ko, env=env)
    return dict(ok=True, slot=int(c), kernel=ko, table=table, env=env, why="")


def write_tree(d, f, bt, mounts="/dev/root /rom erofs ro,relatime 0 0\n"):
    """the kernel's view of a good start (bt from boot()) into the tree d, and the flash"""
    for sub in ("proc", "etc", "etc/omci-ng", "sbin", "var/lock", "var/run/omci-ng", "dev", "tmp"):
        os.makedirs(os.path.join(d, sub), exist_ok=True)
    rows = []
    for name, off, size in bt["table"]:
        rows.append((name, off, size))
        if name == "linux":
            rows.append(("kernel", off, KOFF))
            rows.append(("rootfs", off + KOFF, size - KOFF))
            rows.append(("rootfs_data", off + SPAN, size - SPAN))
    if os.path.isdir(os.path.join(d, "sys")):
        shutil.rmtree(os.path.join(d, "sys"))
    w = lambda p, t: open(os.path.join(d, p), "w").write(t)
    w("proc/mtd", "dev:    size   erasesize  name\n" + "".join('mtd%d: %08x 00010000 "%s"\n' % (i, s, n) for i, (n, o, s) in enumerate(rows)))
    for i, (n, o, s) in enumerate(rows):
        os.makedirs(os.path.join(d, "sys/class/mtd/mtd%d" % i), exist_ok=True)
        w("sys/class/mtd/mtd%d/offset" % i, "%d\n" % o)
    mp = bt["env"]["addmtdparts%d" % bt["slot"]].split("mtdparts=", 1)[1]
    w("proc/cmdline", "console=ttyLTQ0,115200 rootfstype=erofs mtdparts=%s init=/etc/preinit\n" % mp)
    w("proc/mounts", mounts)
    w("etc/fw_env.config", "flash.img 0x40000 0x10000 0x10000\nflash.img 0x80000 0x10000 0x10000\n")
    open(os.path.join(d, "slog.kmsg"), "a").close()       # slog's no-logd fallback appends to an EXISTING file (as /dev/kmsg is)
    open(os.path.join(d, "flash.img"), "wb").write(bytes(f))
    return rows


def flash(d):
    return bytearray(open(os.path.join(d, "flash.img"), "rb").read())


def jffs2_settings(region):
    """mount_root's view of rootfs_data: ('restored', bytes) / ('default', None) / ('kept', None) / ('broken', why)"""
    if region[:4] == EOFM:
        return ("default", None)
    if region[:12] != CM:
        return ("kept", None)
    data, size, name_ok = {}, None, False
    for b in range(0, len(region), B):
        k = region[b:b + B]
        if k[:4] == EOFM:
            break
        if k[:12] != CM:
            return ("kept", None) if not data else ("broken", "block %d" % (b // B))
        o = 12
        while o + 12 <= B and k[o:o + 2] == b"\x19\x85":
            typ, tot = struct.unpack(">HI", k[o + 2:o + 8])
            if typ == 0xE001:
                name_ok = k[o + 40:o + 40 + k[o + 28]] == b"sysupgrade.tgz"
            elif typ == 0xE002:
                isize, = struct.unpack(">I", k[o + 28:o + 32])
                off, cs = struct.unpack(">II", k[o + 44:o + 52])
                size = isize
                data[off] = bytes(k[o + 68:o + 68 + cs])
            o += (tot + 3) & ~3
    if not name_ok or size is None:
        return ("kept", None)
    blob = b"".join(data[k] for k in sorted(data))
    return ("restored", blob[:size]) if len(blob) == size else ("broken", "short file")


# ---------------------------------------------------------------------------------------------- the program
class Unit:
    def __init__(self, a, name, f, archive=None, force=None):
        """force=N: the unit runs slot N whatever U-Boot would pick now (a state reached earlier: a mailbox start, a flag
        changed since the start)"""
        self.a = a
        self.d = os.path.join(a.work, name)
        if os.path.exists(self.d):
            shutil.rmtree(self.d)
        os.makedirs(self.d)
        self.archive = archive if archive is not None else ft_sbx.slot_bytes("settings-" + name, 23456)
        self.f = f
        if force is None:
            self.bt = boot(f)
            assert self.bt["ok"], self.bt
        else:
            env = ft_sbx.uboot_env(bytes(f))
            self.bt = dict(ok=True, slot=force, kernel=int(env["kernel%d_offs" % force], 16), env=env,
                           table=mp_parse(env["addmtdparts%d" % force]))
        write_tree(self.d, f, self.bt)
        self.stub()

    def stub(self, rc=0):
        open(os.path.join(self.d, "settings.src"), "wb").write(self.archive)
        p = os.path.join(self.d, "sbin/sysupgrade")
        open(p, "w").write("#!/bin/sh\n[ \"$1\" = -b ] || exit 2\ncat %s/settings.src > \"$2\"\nexit %d\n" % (self.d, rc))
        os.chmod(p, 0o755)

    def run(self, args, faults="", timeout=600):
        open(os.path.join(self.d, "fm_faults"), "w").write(faults)
        for x in ("rebooted",):
            p = os.path.join(self.d, x)
            if os.path.exists(p):
                os.unlink(p)
        env = dict(os.environ, OMNG_ENVSAFE_FILE_BASE="0", QEMU_CPU=os.environ.get("QEMU_CPU", "34Kf"))
        p = subprocess.run([self.a.qemu, self.a.sbx] + args, cwd=self.d, capture_output=True, text=True, env=env, timeout=timeout)
        return p.returncode, p.stdout, p.stderr

    def doc(self, out):
        try:
            return json.loads(out)["flash_map"]
        except Exception:
            return None

    def flash(self):
        return flash(self.d)

    def reboot(self, mailbox=None, preinit=True, faults="", max_boots=4):
        """U-Boot + the kernel table + preinit (until it no longer restarts) -> the boot() of the last start"""
        for _ in range(max_boots):
            f = self.flash()
            bt = boot(f, mailbox)
            if not bt["ok"]:
                return bt
            # PREINIT's view: before 80_mount_root the flash root is mounted at / (mount_root moves it to /rom later)
            write_tree(self.d, f, bt, mounts=PREINIT_MOUNTS)
            if not preinit:
                write_tree(self.d, f, bt)
                return bt
            # ... and read-only: the image's /etc (W969 S6 — the unit snapshot's directory made read-only for the run)
            rd = os.path.join(self.d, "etc/omci-ng")
            os.chmod(rd, 0o555)
            try:
                rc, out, err = self.run(["preinit"], faults=faults)
            finally:
                os.chmod(rd, 0o755)
            self.preinit_out = getattr(self, "preinit_out", "") + out + err
            write_tree(self.d, self.flash(), bt)
            faults = ""
            bt["preinit_rc"] = rc
            if rc == 99:
                bt["cut"] = True
                continue
            if not os.path.exists(os.path.join(self.d, "rebooted")):
                return bt
        return dict(ok=False, why="preinit restarted %d times" % max_boots)

    def settings_now(self):
        f = self.flash()
        rd = [r for r in open(os.path.join(self.d, "proc/mtd")).read().splitlines() if '"rootfs_data"' in r]
        bt = boot(f)
        lin = [t for t in bt["table"] if t[0] == "linux"][0]
        return jffs2_settings(bytes(f[lin[1] + SPAN:lin[1] + lin[2]]))

    def env(self):
        return ft_sbx.uboot_env(bytes(self.flash()))


def outside_same(before, after, lo, hi):
    return before[:ENV0] == after[:ENV0] and before[ENV0 + ENVSZ:ENV1] == after[ENV0 + ENVSZ:ENV1] and \
        before[ENV1 + ENVSZ:lo] == after[ENV1 + ENVSZ:lo] and before[hi:] == after[hi:]


def env_delta(b, a):
    eb, ea = ft_sbx.uboot_env(bytes(b)), ft_sbx.uboot_env(bytes(a))
    return {k: (eb.get(k), ea.get(k)) for k in sorted(set(eb) | set(ea)) if eb.get(k) != ea.get(k)}


# ---------------------------------------------------------------------------------------------- groups
def g_show(a):
    u = Unit(a, "show0", make_flash())
    rc, out, err = u.run(["show", "--json"])
    j = u.doc(out)
    m = j and j["map"]
    check("show.rc", rc == 0 and m is not None, err[-300:])
    if not m:
        return
    names = [p["name"] for p in m["partitions"]]
    check("show.two", m["layout"]["kind"] == "two" and m["layout"]["boundary"] == FACT and m["layout"]["factory"] is True and
          m["running"] == 0 and names == ["uboot", "uboot_env", "image0", "image1"] and m["fit"]["image_span"] == SPAN and
          m["partitions"][2]["running"] is True and m["partitions"][2]["mtd"] == 2 and m["partitions"][3]["mtd"] == 6 and
          m["layout"]["table_matches"] is True and [x.get("from_kernel") for x in m["partitions"][2:]] == [False, False],
          json.dumps(m)[:600])
    check("show.range", m["fit"]["boundary_min"] == 0x7A0000 and m["fit"]["boundary_max"] == 0x920000, m["fit"])
    check("show.refusals_none", m["refused"]["copy"] == [] and m["refused"]["single"] == [] and
          [r["code"] for r in m["refused"]["factory"]] == ["same"], m["refused"])
    # image1 running
    u = Unit(a, "show1", make_flash(running=1))
    rc, out, err = u.run(["show", "--json"])
    m = (u.doc(out) or {}).get("map")
    check("show.image1", m and m["running"] == 1 and m["partitions"][3]["running"] is True and
          [r["code"] for r in m["refused"]["single"]] == ["not_image0", "start_not_image0"], m and m["refused"])
    # single
    u = Unit(a, "shows", make_flash(("single", FLASH)))
    rc, out, err = u.run(["show", "--json"])
    m = (u.doc(out) or {}).get("map")
    check("show.single", m and m["layout"]["kind"] == "single" and [p["name"] for p in m["partitions"]] == ["uboot", "uboot_env", "image0", "image1"] and
          m["partitions"][2]["size"] == 15616 * 1024 and m["partitions"][3].get("alias_of") == "image0" and
          [r["code"] for r in m["refused"]["copy"]] == ["single_slot"], m)
    # unsupported: a select_image without the validity logic
    u = Unit(a, "showu", make_flash(env_pairs=base_env(extra={"addmtdparts1": MP + "7424k(image0),8192k(linux),0k(x)"})))
    rc, out, err = u.run(["show", "--json"])
    m = (u.doc(out) or {}).get("map")
    check("show.unsupported", m and m["layout"]["kind"] == "unsupported" and m["layout"]["why"] == "addmtdparts1" and
          "layout_unsupported" in [r["code"] for r in m["refused"]["copy"]], m and m["layout"])
    # W1238: a layout this tool does not know still shows the slots, as the kernel's table has them (booted image0: mtd2 "linux"
    # at S0, mtd6 "image1" at FACT — write_tree's rows), each marked from_kernel; the backup reads exactly those parts. The image
    # span stays unknown on such a layout (it is measured inside a slot the env declares), as fit.image_span says
    parts = (m or {}).get("partitions") or []
    want = [("uboot", 0, 0x40000, 0, None), ("uboot_env", 0x40000, 0x80000, 1, None), ("image0", S0, FACT - S0, 2, True),
            ("image1", FACT, FLASH - FACT, 6, True)]
    got = [(x.get("name"), x.get("offset"), x.get("size"), x.get("mtd"), x.get("from_kernel")) for x in parts]
    check("show.unsupported_slots", got == want and parts[2].get("running") is True and parts[3].get("running") is False and
          parts[2].get("image_span") is None and m["fit"]["image_span"] is None, (got, parts[2:]))
    rc, out, err = u.run(["backup", "--plan", "--json"])
    try:
        bp = [(x["name"], x["offset"], x["size"]) for x in json.loads(out)["flash_map"]["backup"]["parts"]]
    except Exception:
        bp = None
    check("show.unsupported_backup_same", rc == 0 and bp is not None and sorted(bp) == sorted(g[:3] for g in got), (bp, got))
    rc, out, err = u.run(["show"])
    check("show.unsupported_text", rc == 0 and "from the kernel's partitions: image0 7424 KiB, image1 8192 KiB" in out, out)


def copy_ok(u, before, src, dst, dst_size, archive, name):
    after = u.flash()
    check(name + ".bytes", bytes(after[dst:dst + SPAN]) == OURS)
    st, data = jffs2_settings(bytes(after[dst + SPAN:dst + dst_size]))
    if archive is None:
        check(name + ".settings", st == "default", st)
    else:
        check(name + ".settings", st == "restored" and data == archive, st)
    n = (len(archive) if archive else 0)
    # after the settings blocks + the EOF block every byte is erased
    jl = 0
    k = dst + SPAN
    while after[k:k + 4] != EOFM and k < dst + dst_size:
        k += B
    check(name + ".rest_erased", k < dst + dst_size and after[k + B:dst + dst_size] == b"\xff" * (dst + dst_size - k - B))
    check(name + ".outside", outside_same(before, after, dst, dst + dst_size))
    dl = env_delta(before, after)
    check(name + ".env", dl == {} or set(dl) == {"image%d_is_valid" % (0 if dst == S0 else 1)} and dl[list(dl)[0]][1] == "1", dl)
    bt = boot(after)
    check(name + ".uboot_running", bt["ok"] and bt["kernel"] == src, bt.get("why"))
    bt2 = boot(after, mailbox="0" if dst == S0 else "1")
    check(name + ".target_boots", bt2["ok"] and bt2["kernel"] == dst, bt2.get("why"))


def g_copy(a):
    u = Unit(a, "copy0", make_flash())
    before = u.flash()
    rc, out, err = u.run(["copy", "plan", "--json"])
    check("copy.plan", rc == 0 and u.flash() == before and u.doc(out)["job"]["refused"] == [], err[-200:])
    rc, out, err = u.run(["copy", "run", "--json"])
    check("copy.needs_go", rc == 2 and u.flash() == before)
    rc, out, err = u.run(["copy", "run", "--go", "--json"])
    j = u.doc(out)
    check("copy.rc", rc == 0 and j and j["job"]["state"] == "done" and j["job"]["target"] == 1 and
          j["job"]["settings"]["bytes"] == len(u.archive) and j["job"]["verify"]["source_sha256"] == j["job"]["verify"]["target_sha256"],
          (rc, err[-300:], out[-500:]))
    copy_ok(u, before, S0, FACT, FLASH - FACT, u.archive, "copy.0to1")
    rc, out, err = u.run(["status", "--json"])
    check("copy.status", rc == 0 and json.loads(out)["flash_map"]["job"]["state"] == "done", (rc, out[-200:]))
    # from image1 to the SMALLER image0
    u = Unit(a, "copy1", make_flash(running=1))
    before = u.flash()
    rc, out, err = u.run(["copy", "run", "--go", "--json"])
    check("copy.1to0.rc", rc == 0, (rc, err[-300:]))
    copy_ok(u, before, FACT, S0, FACT - S0, u.archive, "copy.1to0")
    # without settings: the 0xdeadc0de block (a fresh flash's)
    u = Unit(a, "copyns", make_flash())
    before = u.flash()
    rc, out, err = u.run(["copy", "run", "--go", "--no-settings", "--json"])
    check("copy.nosettings.rc", rc == 0, (rc, err[-300:]))
    copy_ok(u, before, S0, FACT, FLASH - FACT, None, "copy.nosettings")
    # the settings archive cannot be made: refused, nothing written
    u = Unit(a, "copyarch", make_flash())
    u.stub(rc=1)
    before = u.flash()
    rc, out, err = u.run(["copy", "run", "--go", "--json"])
    j = u.doc(out)
    check("copy.archive_fail", rc == 3 and j and [r["code"] for r in j["job"]["refused"]] == ["settings"] and u.flash() == before, (rc, out[-300:]))
    # refusals
    REF = [("single", dict(layout=("single", FLASH)), ["single_slot"]),
           ("starts_target", dict(env_pairs=base_env(committed="1")), ["starts_target"]),
           ("start_unset", dict(env_pairs=base_env(committed="2")), ["start_unset"]),
           ("retired", dict(env_pairs=base_env(extra={"flash_bad": "image1:4"})), ["retired"]),
           ("pending", dict(env_pairs=base_env(extra={"pp_layout": "shrink:800000:1:100:00000000"})), ["pending"]),
           ("reset_pending", dict(env_pairs=base_env(extra={"pp_reset": "0"})), ["pending"]),
           ("running_invalid", dict(env_pairs=base_env(v0="0")), None),
           ("unsupported", dict(env_pairs=base_env(extra={"bootcmd": "run select_image boot_image"})), ["layout_unsupported", "span_unknown"])]
    for name, kw, want in REF:
        f = make_flash(**kw)
        # starts_target / start_unset / running_invalid: image0 runs although U-Boot would now pick image1 or the env names no
        # slot (a state reached since the start)
        u = Unit(a, "copyref_" + name, f, force=0 if name in ("starts_target", "start_unset", "running_invalid") else None)
        if name == "running_invalid":
            want = ["running_invalid"]
        before = u.flash()
        rc, out, err = u.run(["copy", "run", "--go", "--json"])
        j = u.doc(out)
        got = [r["code"] for r in j["job"]["refused"]] if j else None
        check("copy.refuse.%s" % name, rc == 3 and got == want and u.flash() == before, (rc, got, err[-200:]))
    # busy: flash_test's lock and another job's
    for lk in ("omng_flash_test.lock", "omng_flash_map.lock", "unit_env_envtest.lock"):
        u = Unit(a, "copybusy", make_flash())
        before = u.flash()
        lf = open(os.path.join(u.d, "var/lock", lk), "w")
        fcntl.flock(lf, fcntl.LOCK_EX)
        rc, out, err = u.run(["copy", "run", "--go", "--json"])
        lf.close()
        j = u.doc(out)
        check("copy.refuse.busy.%s" % lk.split(".")[0], rc == 3 and j and [r["code"] for r in j["job"]["refused"]] == ["busy"] and
              u.flash() == before, (rc, out[-200:]))
    # a program that fails in the target: rc 1, the target stays not bootable, image0 starts
    u = Unit(a, "copyfault", make_flash())
    rc, out, err = u.run(["copy", "run", "--go", "--json"], faults="prog_fail 0x%x\n" % (FACT + 5 * B))
    after = u.flash()
    e = ft_sbx.uboot_env(bytes(after))
    j = u.doc(out)
    check("copy.fault", rc == 2 and e["image1_is_valid"] == "0" and boot(after)["ok"] and boot(after)["kernel"] == S0 and
          boot(after, mailbox="1")["kernel"] == S0 and j and j["job"]["phase"] == "copy" and
          "writing block 5 of image1" in (j["job"]["error"] or ""), (rc, out[-300:]))
    # a bit that does not program, silently: the block's read-back sees it at once
    u = Unit(a, "copystuck", make_flash())
    sa = next(9 * B + i for i in range(B) if not OURS[9 * B + i] & 1)      # a byte whose bit 0 the copy must clear
    rc, out, err = u.run(["copy", "run", "--go", "--json"], faults="stuck 0x%x\n" % (FACT + sa))
    after = u.flash()
    j = u.doc(out)
    check("copy.stuck", rc == 2 and ft_sbx.uboot_env(bytes(after))["image1_is_valid"] == "0" and j and j["job"]["phase"] == "copy" and
          "writing block 9 of image1" in (j["job"]["error"] or ""), (rc, out[-300:]))
    # a cell that read right when written and changed before the end (a disturb): only the final comparison sees it
    u = Unit(a, "copydisturb", make_flash())
    rc, out, err = u.run(["copy", "run", "--go", "--json"], faults="disturb 0x%x\n" % (FACT + 7 * B + 100))
    after = u.flash()
    j = u.doc(out)
    check("copy.disturb", rc == 2 and ft_sbx.uboot_env(bytes(after))["image1_is_valid"] == "0" and j and j["job"]["phase"] == "verify"
          and "differs" in (j["job"]["error"] or "") and boot(after, mailbox="1")["kernel"] == S0, (rc, out[-300:]))
    # power cuts
    cut_matrix(a, "copy", lambda: Unit(a, "copycut", make_flash()), ["copy", "run", "--go", "--json"], verify_copy)


def verify_copy(u, name):
    """after a cut: image0 starts; image1 starts only if it holds the copy; a re-run finishes"""
    f = u.flash()
    bt = boot(f)
    ok = check(name + ".boots_running", bt["ok"] and bt["kernel"] == S0, bt.get("why"))
    e = ft_sbx.uboot_env(bytes(f))
    if e and e.get("image1_is_valid") == "1":
        ok &= check(name + ".valid_means_copied", bytes(f[FACT:FACT + SPAN]) == OURS)
    rc, out, err = u.run(["copy", "run", "--go", "--json"])
    ok &= check(name + ".rerun", rc == 0 and bytes(u.flash()[FACT:FACT + SPAN]) == OURS and
                ft_sbx.uboot_env(bytes(u.flash()))["image1_is_valid"] == "1", (rc, out[-300:]))
    return ok


def cut_matrix(a, tag, mk, args, verify):
    """a POWER CUT after every operation k = 1, 2, … of `args` (fm_faults cut_after k): verify(unit, name) after each"""
    k, all_ok, stride = 1, True, a.cut_stride
    while k < 2000:
        u = mk()
        rc, out, err = u.run(args, faults="cut_after %d\n" % k)
        if rc != 99:
            check("%s.cut.ran_out" % tag, rc == 0 and k > 1, "rc %d after %d cuts" % (rc, k))
            # with a stride: every operation of the last 12 too (the env transactions sit at the end of every job); the uncut
            # run's operation count is the sandbox's ./fm_ops
            try:
                nops = int(open(os.path.join(u.d, "fm_ops")).read())
            except (OSError, ValueError):
                nops = 0
            check("%s.cut.ops_known" % tag, nops >= 1, "no ./fm_ops from the uncut run")
            for kk in range(max(1, nops - 11), nops + 1):
                if kk % stride == 1 % stride and stride > 1 or stride == 1:
                    continue                                     # already cut above
                u = mk()
                rc2, out2, err2 = u.run(args, faults="cut_after %d\n" % kk)
                if rc2 == 99 and not verify(u, "%s.cut%d" % (tag, kk)):
                    all_ok = False
            break
        if not verify(u, "%s.cut%d" % (tag, k)):
            all_ok = False
        k += stride
    check("%s.cut.all" % tag, all_ok and k > 1, "k %d" % k)


def g_layout(a):
    # GROW: image1 at 9 MiB
    u = Unit(a, "grow", make_flash())
    before = u.flash()
    rc, out, err = u.run(["layout", "plan", "--boundary", "%d" % (0x900000 // 1024), "--json"])
    j = u.doc(out)
    check("layout.grow.plan", rc == 0 and j["job"]["op"] == "grow" and u.flash() == before, (rc, out[-300:]))
    rc, out, err = u.run(["layout", "run", "--go", "--boundary", "%d" % (0x900000 // 1024), "--json"])
    j = u.doc(out)
    after = u.flash()
    check("layout.grow.rc", rc == 0 and j["job"]["state"] == "restart_needed", (rc, err[-300:], out[-300:]))
    check("layout.grow.erased", after[FACT:0x900000] == b"\xff" * (0x900000 - FACT))
    check("layout.grow.outside", outside_same(before, after, FACT, 0x900000))
    dl = env_delta(before, after)
    check("layout.grow.env", set(dl) == {"addmtdparts0", "addmtdparts1", "kernel1_offs", "image1_addr", "image1_is_valid"} and
          dl["kernel1_offs"][1] == "0x900000" and dl["image1_addr"][1] == "0xB0900000" and dl["image1_is_valid"][1] == "0", dl)
    bt = u.reboot()
    check("layout.grow.boots", bt["ok"] and bt["kernel"] == S0 and [t for t in bt["table"] if t[0] == "linux"][0][2] == 0x900000 - S0, bt.get("why"))
    check("layout.grow.overlay_kept", u.settings_now()[0] == "kept")
    rc, out, err = u.run(["show", "--json"])
    m = u.doc(out)["map"]
    check("layout.grow.show", m["layout"]["boundary"] == 0x900000 and m["layout"]["table_matches"] is True, m["layout"])
    rc, out, err = u.run(["copy", "run", "--go", "--json"])
    check("layout.grow.copy", rc == 0 and bytes(u.flash()[0x900000:0x900000 + SPAN]) == OURS and
          boot(u.flash(), mailbox="1")["kernel"] == 0x900000, (rc, out[-300:]))
    # SHRINK back to the factory layout from the grown one (two starts)
    shrink_flow(a, u, FACT, "layout.shrink")
    # SINGLE and back
    u = Unit(a, "single", make_flash())
    before = u.flash()
    rc, out, err = u.run(["layout", "run", "--go", "--single", "--json"])
    after = u.flash()
    check("layout.single.rc", rc == 0, (rc, err[-300:], out[-300:]))
    e = ft_sbx.uboot_env(bytes(after))
    check("layout.single.env", e["addmtdparts0"] == e["addmtdparts1"] == MP + "15616k(linux)" and e["kernel1_offs"] == "0xC0000" and
          e["image1_addr"] == "0xB00C0000" and e["image1_is_valid"] == "1" and e["committed_image"] == "0", e)
    check("layout.single.erased", after[FACT:] == b"\xff" * (FLASH - FACT))
    for mb in (None, "0", "1"):
        bt = boot(after, mailbox=mb)
        check("layout.single.boots.%s" % mb, bt["ok"] and bt["kernel"] == S0, bt.get("why"))
    bt = u.reboot()
    rc, out, err = u.run(["show", "--json"])
    m = u.doc(out)["map"]
    check("layout.single.show", m["layout"]["kind"] == "single" and m["layout"]["table_matches"] is True, m["layout"])
    rc, out, err = u.run(["copy", "run", "--go", "--json"])
    check("layout.single.no_copy", rc == 3, rc)
    shrink_flow(a, u, FACT, "layout.single_back")
    # refusals
    REF = [("not_image0", make_flash(running=1), ["--single"], ["not_image0", "start_not_image0"]),
           ("start_not_image0", make_flash(env_pairs=base_env(committed="1")), ["--single"], ["start_not_image0"]),
           ("start_unset", make_flash(env_pairs=base_env(committed="2")), ["--single"], ["start_unset"]),
           ("same", make_flash(), ["--factory"], ["same"]),
           ("unaligned", make_flash(), ["--boundary", "%d" % (0x908000 // 1024)], ["boundary"]),
           ("no_fit", make_flash(), ["--boundary", "%d" % (0x930000 // 1024)], ["no_fit"]),
           ("pending", make_flash(env_pairs=base_env(extra={"pp_reset": "0"})), ["--single"], ["pending"])]
    for name, f, opt, want in REF:
        # committed 1 (or no slot) with image0 running: U-Boot's normal pick is image1 now (committed_image moved since the start)
        u = Unit(a, "lref_" + name, f, force=0 if name in ("start_not_image0", "start_unset") else None)
        before = u.flash()
        rc, out, err = u.run(["layout", "run", "--go"] + opt + ["--json"])
        j = u.doc(out)
        got = [r["code"] for r in j["job"]["refused"]] if j else None
        check("layout.refuse.%s" % name, rc == 3 and got == want and u.flash() == before, (rc, got, err[-200:]))
    # the env says a layout the kernel does not run (changed, not restarted): every job refuses
    u = Unit(a, "lref_table", make_flash())
    u.run(["layout", "run", "--go", "--boundary", "%d" % (0x900000 // 1024)])
    before = u.flash()
    rc, out, err = u.run(["copy", "run", "--go", "--json"])
    j = u.doc(out)
    check("layout.refuse.restart_needed", rc == 3 and "restart_needed" in [r["code"] for r in j["job"]["refused"]] and u.flash() == before,
          (rc, out[-300:]))
    # power cuts: grow, single
    cut_matrix(a, "layout.grow", lambda: Unit(a, "growcut", make_flash()),
               ["layout", "run", "--go", "--boundary", "%d" % (0x900000 // 1024), "--json"],
               lambda u, n: verify_layout(u, n, ("two", FACT), ("two", 0x900000), ["--boundary", "%d" % (0x900000 // 1024)]))
    cut_matrix(a, "layout.single", lambda: Unit(a, "singlecut", make_flash()), ["layout", "run", "--go", "--single", "--json"],
               lambda u, n: verify_layout(u, n, ("two", FACT), ("single", FLASH), ["--single"]))
    # power cuts: shrink, in the runtime half and in each preinit start
    shrink_cuts(a)


def layout_of(env):
    if env["addmtdparts0"] == MP + "15616k(linux)":
        return ("single", FLASH)
    return ("two", int(env["kernel1_offs"], 16))


def verify_layout(u, name, old, new, opt):
    """after a cut: image0 starts (under every mailbox), the env is the old or the new layout, and a re-run reaches the new one"""
    f = u.flash()
    ok = True
    for mb in (None, "1"):
        bt = boot(f, mailbox=mb)
        ok &= check(name + ".boots.%s" % mb, bt["ok"] and bt["kernel"] == S0, bt.get("why"))
    e = ft_sbx.uboot_env(bytes(f))
    ok &= check(name + ".layout", layout_of(e) in (old, new), layout_of(e))
    ok &= check(name + ".overlay_kept", jffs2_settings(bytes(f[S0 + SPAN:S0 + SPAN + B]))[0] == "kept")
    if layout_of(e) == old:
        rc, out, err = u.run(["layout", "run", "--go"] + opt + ["--json"])
        ok &= check(name + ".rerun", rc == 0 and layout_of(ft_sbx.uboot_env(bytes(u.flash()))) == new, (rc, out[-300:]))
    return ok


def shrink_flow(a, u, b, name):
    """the shrink on unit u (running image0) to image1 at b: the runtime half, then the starts; the settings arrive"""
    before = u.flash()
    old = layout_of(ft_sbx.uboot_env(bytes(before)))
    u.archive = ft_sbx.slot_bytes(name, 31000)
    u.stub()
    rc, out, err = u.run(["layout", "run", "--go", "--boundary", "%d" % (b // 1024), "--json"])
    j = u.doc(out)
    after = u.flash()
    check(name + ".rc", rc == 0 and j["job"]["op"] == "shrink" and j["job"]["state"] == "restart_needed", (rc, err[-300:], out[-300:]))
    dl = env_delta(before, after)
    check(name + ".runtime_env", set(dl) <= {"image1_is_valid", "pp_layout"} and "pp_layout" in dl, dl)
    check(name + ".runtime_flash", outside_same(before, after, FLASH, FLASH), "the runtime half wrote the flash")
    check(name + ".file", open(os.path.join(u.d, ".pp_layout/settings.tgz"), "rb").read() == u.archive)
    # every pending job refuses now
    rc2, out2, _ = u.run(["copy", "run", "--go", "--json"])
    check(name + ".pending_refuses", rc2 == 3)
    snap = os.path.join(u.d, "etc/omci-ng/unit_env.snapshot")
    snap_before = open(snap).read() if os.path.exists(snap) else None
    check(name + ".snapshot_runtime", snap_before is not None and "\npp_layout " in snap_before,
          "the runtime half's env write did not refresh the unit snapshot (the write-through)")
    open(os.path.join(u.d, "slog.kmsg"), "w").close()
    u.preinit_out = ""
    bt = u.reboot()
    # W969 S6: preinit writes the env with /etc read-only — it must not try to refresh the snapshot there (no false warning);
    # the next env write after the start refreshes it (copy_after below)
    sk = open(os.path.join(u.d, "slog.kmsg")).read() if os.path.exists(os.path.join(u.d, "slog.kmsg")) else ""
    check(name + ".preinit_no_snapshot", "could not be updated" not in sk + u.preinit_out and
          (open(snap).read() if os.path.exists(snap) else None) == snap_before, (sk + u.preinit_out)[-300:])
    f = u.flash()
    e = ft_sbx.uboot_env(bytes(f))
    check(name + ".boots", bt["ok"] and bt["kernel"] == S0, bt.get("why"))
    check(name + ".env_final", "pp_layout" not in e and layout_of(e) == ("two", b) and e["image1_is_valid"] == "0", e.get("pp_layout"))
    st, data = jffs2_settings(bytes(f[S0 + SPAN:b]))
    check(name + ".settings_restored", st == "restored" and data == u.archive, st)
    k = S0 + SPAN
    while f[k:k + 4] != EOFM and k < b:
        k += B
    check(name + ".overlay_rest_erased", k < b and f[k + B:b] == b"\xff" * (b - k - B))
    km = open(os.path.join(u.d, "kmsg")).read() if os.path.exists(os.path.join(u.d, "kmsg")) else ""
    check(name + ".kmsg", "flash layout changed" in km, km[-300:])
    rc, out, err = u.run(["copy", "run", "--go", "--json"])
    check(name + ".copy_after", rc == 0 and bytes(u.flash()[b:b + SPAN]) == OURS, (rc, out[-300:]))
    snap_after = open(snap).read() if os.path.exists(snap) else ""
    check(name + ".snapshot_refreshed", "\npp_layout " not in snap_after and "\nimage1_is_valid 1\n" in snap_after,
          "the first env write after the start did not refresh the unit snapshot")


def verify_shrink(u, name, old, b):
    """after a cut anywhere in a shrink: image0 starts; uncut starts then end with either the new layout + the settings, or
    the old layout with the old overlay untouched (the change withdrawn)"""
    ok = True
    for mb in (None, "1"):
        bt = boot(u.flash(), mailbox=mb)
        ok &= check(name + ".boots.%s" % mb, bt["ok"] and bt["kernel"] == S0, bt.get("why"))
    bt = u.reboot()
    f = u.flash()
    e = ft_sbx.uboot_env(bytes(f))
    ok &= check(name + ".final_boot", bt["ok"] and bt["kernel"] == S0, bt.get("why"))
    lay = layout_of(e)
    if "pp_layout" in e:
        ok &= check(name + ".marker_gone", False, e["pp_layout"])
    elif lay == ("two", b):
        st, data = jffs2_settings(bytes(f[S0 + SPAN:b]))
        ok &= check(name + ".settings", st == "restored" and data == u.archive, st)
    else:
        ok &= check(name + ".withdrawn", lay == old and jffs2_settings(bytes(f[S0 + SPAN:S0 + SPAN + B]))[0] == "kept", lay)
    return ok


def shrink_cuts(a):
    archive = ft_sbx.slot_bytes("shrinkcut", 30000)

    def grown():
        f = make_flash(("two", 0x900000), env_pairs=base_env(("two", 0x900000), v1="0"))
        return f

    def single():
        return make_flash(("single", FLASH))

    for tag, mk, old in (("grown", grown, ("two", 0x900000)), ("single", single, ("single", FLASH))):
        args = ["layout", "run", "--go", "--factory", "--json"]
        # the runtime half
        cut_matrix(a, "layout.shrink_%s.runtime" % tag, lambda: Unit(a, "shc_" + tag, mk(), archive=archive), args,
                   lambda u, n: verify_shrink(u, n, old, FACT))

        # preinit start 1 and start 2: cut at every operation of each
        for start in (1, 2):
            k, all_ok = 1, True
            while k < 400:
                u = Unit(a, "shp_%s_%d" % (tag, start), mk(), archive=archive)
                rc, out, err = u.run(args)
                assert rc == 0, (rc, err[-300:])
                if start == 2:
                    # start 1 uncut: it restarts; boot into start 2 (U-Boot + the table) without running preinit
                    f = u.flash()
                    bt = boot(f)
                    write_tree(u.d, f, bt, mounts=PREINIT_MOUNTS)
                    rc, out, err = u.run(["preinit"])
                    assert os.path.exists(os.path.join(u.d, "rebooted")), "start 1 did not restart"
                f = u.flash()
                bt = boot(f)
                if not check("layout.shrink_%s.p%d.cut%d.boots" % (tag, start, k), bt["ok"] and bt["kernel"] == S0, bt.get("why")):
                    all_ok = False
                    break
                write_tree(u.d, f, bt, mounts=PREINIT_MOUNTS)
                rc, out, err = u.run(["preinit"], faults="cut_after %d\n" % k)
                if rc != 99:
                    check("layout.shrink_%s.p%d.cut.ran_out" % (tag, start), rc == 0 and k > 1, "rc %d k %d" % (rc, k))
                    break
                if not verify_shrink(u, "layout.shrink_%s.p%d.cut%d" % (tag, start, k), old, FACT):
                    all_ok = False
                k += a.cut_stride
            check("layout.shrink_%s.p%d.cut.all" % (tag, start), all_ok and k > 1)
        # the single layout's stash went only into clean blocks of the old overlay: withdraw after the stash, see the overlay
    u = Unit(a, "shwd", single(), archive=archive)
    before = u.flash()
    u.run(["layout", "run", "--go", "--factory"])
    f = u.flash()
    bt = boot(f)
    write_tree(u.d, f, bt, mounts=PREINIT_MOUNTS)
    u.run(["preinit"], faults="env_fail 1\n")       # the start-1 env write fails after the stash was written
    after = u.flash()
    changed = [o for o in range(S0 + SPAN, FLASH, B) if before[o:o + B] != after[o:o + B]]
    clean = all(ft_sbx and (before[o:o + 12] == CM and before[o + 12:o + B] == b"\xff" * (B - 12) or before[o:o + B] == b"\xff" * B)
                for o in changed)
    check("layout.shrink_single.stash_in_clean_blocks", len(changed) == 1 and clean, [hex(o) for o in changed])
    # the archive went missing from the overlay: the change is withdrawn at the next start, nothing else touched
    u = Unit(a, "shmiss", make_flash(("two", 0x900000), env_pairs=base_env(("two", 0x900000), v1="0")), archive=archive)
    u.run(["layout", "run", "--go", "--factory"])
    os.unlink(os.path.join(u.d, ".pp_layout/settings.tgz"))
    before = u.flash()
    bt = u.reboot()
    after = u.flash()
    e = ft_sbx.uboot_env(bytes(after))
    check("layout.shrink.missing_withdrawn", bt["ok"] and "pp_layout" not in e and layout_of(e) == ("two", 0x900000) and
          outside_same(before, after, FLASH, FLASH), e.get("pp_layout"))
    # a phase-2 marker on a start that still runs the OLD table (U-Boot did not take the new layout): nothing is written
    f = make_flash(env_pairs=base_env(extra={"pp_layout": "shrink:7a0000:2:30000:00000000", "image1_is_valid": "0"}))
    u = Unit(a, "pold", f)
    e = ft_sbx.uboot_env(bytes(f))
    pairs = base_env(("two", 0x7A0000), v1="0", extra={"pp_layout": "shrink:7a0000:2:30000:00000000"})
    g = bytearray(u.flash())
    g[ENV0:ENV0 + ENVSZ] = ft_sbx.env_image(pairs, 1)
    g[ENV1:ENV1 + ENVSZ] = ft_sbx.env_image(pairs, 0)
    open(os.path.join(u.d, "flash.img"), "wb").write(bytes(g))     # the env says 0x7A0000; the kernel table is the factory one
    rc, out, err = u.run(["preinit"])
    check("layout.shrink.phase2_old_table", rc == 0 and u.flash() == g, "preinit wrote the flash on a table that is not the new layout")
    # a RAM boot (an initramfs root, no /dev/root) with a pending marker: preinit does nothing
    u = Unit(a, "pram", make_flash(env_pairs=base_env(v1="0", extra={"pp_layout": "shrink:7a0000:1:30000:00000000"})))
    open(os.path.join(u.d, "proc/mounts"), "w").write("rootfs / rootfs rw 0 0\n")
    before = u.flash()
    rc, out, err = u.run(["preinit"])
    check("layout.preinit_ram_boot", rc == 0 and u.flash() == before, "preinit acted on a RAM boot")
    # no marker: preinit reads the env and writes nothing
    u = Unit(a, "pnone", make_flash())
    before = u.flash()
    rc, out, err = u.run(["preinit"])
    check("layout.preinit_idle", rc == 0 and u.flash() == before and not os.path.exists(os.path.join(u.d, "rebooted")))


def kmsg_of(u):
    p = os.path.join(u.d, "kmsg")
    return open(p).read() if os.path.exists(p) else ""


def start2_ready(a, name, archive):
    """a grown unit whose shrink to the factory layout ran its runtime half and its start 1 (uncut): the next start is start 2"""
    u = Unit(a, name, make_flash(("two", 0x900000), env_pairs=base_env(("two", 0x900000), v1="0")), archive=archive)
    rc, out, err = u.run(["layout", "run", "--go", "--factory"])
    assert rc == 0, (rc, err[-300:])
    f = u.flash()
    write_tree(u.d, f, boot(f), mounts=PREINIT_MOUNTS)
    u.run(["preinit"])
    assert os.path.exists(os.path.join(u.d, "rebooted")), "start 1 did not restart"
    f = u.flash()
    write_tree(u.d, f, boot(f), mounts=PREINIT_MOUNTS)
    return u


def g_room(a):
    """W1034 F2 / F8 (W1039): the settings a shrink carries must fit the new overlay with their restore, a start that cannot
    finish gives the change up at once (no marker left to block every flash job), a withdrawn shrink leaves no settings file"""
    G9 = ("two", 0x900000)
    bmin = S0 + SPAN + 5 * B                         # the slider's minimum: the span + 5 overlay blocks
    big = ft_sbx.slot_bytes("room-big", 258000)       # its JFFS2 image is 6 blocks: one more than that overlay
    # 1. the runtime half refuses (the plan cannot know the archive's size: it offers the boundary)
    u = Unit(a, "room_refused", make_flash(G9, env_pairs=base_env(G9, v1="0")), archive=big)
    before = u.flash()
    rc, out, err = u.run(["layout", "plan", "--boundary", "%d" % (bmin // 1024), "--json"])
    check("room.plan_smallest", rc == 0, (rc, out[-200:]))
    rc, out, err = u.run(["layout", "run", "--go", "--boundary", "%d" % (bmin // 1024), "--json"])
    j = u.doc(out)
    got = [r["code"] for r in j["job"]["refused"]] if j else None
    check("room.refused", rc == 3 and got == ["no_fit"] and u.flash() == before and
          not os.path.exists(os.path.join(u.d, ".pp_layout/settings.tgz")), (rc, got, err[-200:]))
    # ... and a boundary with room for it (5 + 8 + 3 = 16 blocks of overlay) goes through to the settings restored
    b16 = S0 + SPAN + 16 * B
    rc, out, err = u.run(["layout", "run", "--go", "--boundary", "%d" % (b16 // 1024), "--json"])
    bt = u.reboot()
    e = u.env()
    st, data = jffs2_settings(bytes(u.flash()[S0 + SPAN:b16]))
    check("room.big_fits", rc == 0 and bt["ok"] and "pp_layout" not in e and layout_of(e) == ("two", b16) and st == "restored" and
          data == big, (rc, st, e.get("pp_layout")))
    # 1b. the copy into a 7-block image1 overlay (image1 at 9 MiB): the same rule — 31,000 bytes go, 258,000 are refused
    for tag, arch, want in (("small", ft_sbx.slot_bytes("room-copy", 31000), 0), ("big", big, 3)):
        u = Unit(a, "room_copy_" + tag, make_flash(G9), archive=arch)
        before = u.flash()
        rc, out, err = u.run(["copy", "run", "--go", "--json"])
        j = u.doc(out)
        got = [r["code"] for r in j["job"]["refused"]] if j else None
        check("room.copy_%s" % tag, rc == want and (got == [] if want == 0 else (got == ["no_fit"] and u.flash() == before)),
              (rc, got, err[-200:]))
    # 2. a marker written without the rule (r671): start 1 withdraws, the old layout and overlay stay, the file goes
    u = Unit(a, "room_old_marker", make_flash(G9, env_pairs=base_env(G9, v1="0", extra={
        "pp_layout": "shrink:%x:1:%d:%08x" % (bmin, len(big), zlib.crc32(big))})))
    os.makedirs(os.path.join(u.d, ".pp_layout"), exist_ok=True)
    open(os.path.join(u.d, ".pp_layout/settings.tgz"), "wb").write(big)
    before = u.flash()
    bt = u.reboot()
    after = u.flash()
    e = ft_sbx.uboot_env(bytes(after))
    check("room.old_marker_withdrawn", bt["ok"] and "pp_layout" not in e and layout_of(e) == G9 and
          outside_same(before, after, FLASH, FLASH) and "too big" in kmsg_of(u), (e.get("pp_layout"), kmsg_of(u)[-300:]))
    check("room.withdrawn_file_removed", not os.path.exists(os.path.join(u.d, ".pp_layout/settings.tgz")) and
          not os.path.exists(os.path.join(u.d, ".pp_layout")))
    # 3. start 2 of such a marker (the new layout already in place, the stash at the end of the flash): never past the
    # partition's end; default settings; the marker goes
    pairs = base_env(("two", bmin), v1="0", extra={"pp_layout": "shrink:%x:2:%d:%08x" % (bmin, len(big), zlib.crc32(big))})
    f = make_flash(("two", bmin), env_pairs=pairs)
    count = (len(big) + B - 32 - 1) // (B - 32)
    for k in range(count):
        h = struct.pack(">IIIIIII", 0x50504c53, 2, k, count, len(big), zlib.crc32(big), bmin)
        blk = h + struct.pack(">I", zlib.crc32(h)) + big[k * (B - 32):(k + 1) * (B - 32)]
        o = FLASH - (k + 1) * B
        f[o:o + B] = blk + b"\xff" * (B - len(blk))
    u = Unit(a, "room_p2", f)
    before = u.flash()
    u.preinit_out = ""
    bt = u.reboot()
    after = u.flash()
    e = ft_sbx.uboot_env(bytes(after))
    check("room.p2_not_past_end", after[bmin:] == before[bmin:], "start 2 wrote past the settings partition")
    check("room.p2_defaults", bt["ok"] and "pp_layout" not in e and jffs2_settings(bytes(after[S0 + SPAN:bmin]))[0] == "default" and
          "do not fit" in kmsg_of(u), (e.get("pp_layout"), kmsg_of(u)[-300:]))
    # 4. a start 2 that fails a write gives up at once: the end mark alone, the marker gone, the next start writes nothing
    small = ft_sbx.slot_bytes("room-small", 31000)
    for tag, fault in (("prog", "prog_fail 0x%x\n" % (S0 + SPAN + B)), ("erase", "erase_fail 0x%x\n" % (FACT - 2 * B))):
        u = start2_ready(a, "room_p2_" + tag, small)
        rc, out, err = u.run(["preinit"], faults=fault)
        f = u.flash()
        e = ft_sbx.uboot_env(bytes(f))
        st = jffs2_settings(bytes(f[S0 + SPAN:FACT]))[0]
        check("room.p2_%s_gives_up" % tag, rc == 0 and "pp_layout" not in e and layout_of(e) == ("two", FACT) and st == "default" and
              "default settings" in kmsg_of(u), (rc, e.get("pp_layout"), st, kmsg_of(u)[-300:]))
        before = u.flash()
        bt = u.reboot()
        rc, out, err = u.run(["copy", "plan", "--json"])
        j = u.doc(out)
        check("room.p2_%s_then_idle" % tag, bt["ok"] and u.flash() == before and j and "pending" not in
              [r["code"] for r in j["job"]["refused"]], (bt.get("why"), j and j["job"]["refused"]))
    # 5. the runtime half's marker write fails: no change, and no settings file left in the overlay for nothing to remove
    u = Unit(a, "room_rt_env", make_flash(G9, env_pairs=base_env(G9, v1="0")), archive=small)
    before = u.flash()
    rc, out, err = u.run(["layout", "run", "--go", "--factory", "--json"], faults="env_fail 1\n")
    e = u.env()
    check("room.runtime_env_fail_no_file", rc != 0 and "pp_layout" not in e and u.flash() == before and
          not os.path.exists(os.path.join(u.d, ".pp_layout/settings.tgz")), (rc, e.get("pp_layout"), err[-200:]))
    # 6. start 1's env write fails (after the stash): withdrawn at once, the file goes
    u = Unit(a, "room_p1_env", make_flash(G9, env_pairs=base_env(G9, v1="0")), archive=small)
    u.run(["layout", "run", "--go", "--factory"])
    f = u.flash()
    write_tree(u.d, f, boot(f), mounts=PREINIT_MOUNTS)
    rc, out, err = u.run(["preinit"], faults="env_fail 1\n")
    e = u.env()
    check("room.p1_env_withdrawn", rc == 0 and "pp_layout" not in e and layout_of(e) == G9 and
          not os.path.exists(os.path.join(u.d, ".pp_layout/settings.tgz")) and
          jffs2_settings(bytes(u.flash()[S0 + SPAN:S0 + SPAN + B]))[0] == "kept", (e.get("pp_layout"), kmsg_of(u)[-300:]))


def g_backup(a):
    u = Unit(a, "backup", make_flash())
    f = u.flash()
    p = subprocess.run([a.qemu, a.sbx, "backup"], cwd=u.d, capture_output=True,
                       env=dict(os.environ, OMNG_ENVSAFE_FILE_BASE="0", QEMU_CPU="34Kf"))
    check("backup.rc", p.returncode == 0, p.stderr[-300:])
    try:
        t = tarfile.open(fileobj=io.BytesIO(p.stdout), mode="r:")
        mem = t.getmembers()
        names = [m.name for m in mem]
        body = {m.name: t.extractfile(m).read() for m in mem}
    except Exception as ex:
        check("backup.tar", False, ex)
        return
    check("backup.order", names == ["uboot_env.bin", "uboot.bin", "image0.bin", "image1.bin", "SHA256SUMS", "manifest.json"], names)
    want = {"uboot_env.bin": f[0x40000:0xC0000], "uboot.bin": f[0:0x40000], "image0.bin": f[S0:FACT], "image1.bin": f[FACT:]}
    check("backup.bytes", all(body[k] == bytes(v) for k, v in want.items()))
    sums = dict((l.split("  ")[1], l.split("  ")[0]) for l in body["SHA256SUMS"].decode().splitlines())
    check("backup.sums", all(sums[k] == hashlib.sha256(bytes(v)).hexdigest() for k, v in want.items()), sums)
    man = json.loads(body["manifest.json"])["backup"]
    live = [x for x in man["parts"] if x.get("live")]
    check("backup.manifest", man["layout"] == "two" and man["running"] == 0 and len(live) == 1 and live[0]["name"] == "image0" and
          live[0]["image_sha256"] == hashlib.sha256(OURS).hexdigest(), man)
    check("backup.size", len(p.stdout) % 512 == 0 and len(p.stdout) >= FLASH - 0x40000 + 0x40000)
    p2 = subprocess.run([a.qemu, a.sbx, "backup", "--part", "uboot_env", "--raw"], cwd=u.d, capture_output=True,
                        env=dict(os.environ, OMNG_ENVSAFE_FILE_BASE="0", QEMU_CPU="34Kf"))
    check("backup.raw", p2.returncode == 0 and p2.stdout == bytes(f[0x40000:0xC0000]))
    rc, out, err = u.run(["backup", "--sums", "--part", "image1", "--json"])
    s = json.loads(out)["flash_map"]["sums"]
    check("backup.sums_json", rc == 0 and s == [{"name": "image1", "size": FLASH - FACT, "sha256": hashlib.sha256(bytes(f[FACT:])).hexdigest()}], s)
    rc, out, err = u.run(["backup", "--plan", "--json"])
    pl = json.loads(out)["flash_map"]["backup"]
    check("backup.plan", rc == 0 and [x["name"] for x in pl["parts"]] == ["uboot_env", "uboot", "image0", "image1"] and
          pl["parts"][2]["live"] is True and pl["command"] == "/usr/sbin/omng flash_map backup", pl)
    for bad in (["backup", "--part", "nope"], ["backup", "--raw"], ["backup", "--json"], ["backup", "--plan"], ["backup", "--go"]):
        rc, out, err = u.run(bad)
        check("backup.usage.%s" % "_".join(x.strip("-") for x in bad[1:]), rc == 2 and out == "", (rc, out[:80]))
    check("backup.no_write", u.flash() == f)
    # single layout
    u = Unit(a, "backups", make_flash(("single", FLASH)))
    p = subprocess.run([a.qemu, a.sbx, "backup"], cwd=u.d, capture_output=True,
                       env=dict(os.environ, OMNG_ENVSAFE_FILE_BASE="0", QEMU_CPU="34Kf"))
    t = tarfile.open(fileobj=io.BytesIO(p.stdout), mode="r:")
    names = [m.name for m in t.getmembers()]
    check("backup.single", p.returncode == 0 and names == ["uboot_env.bin", "uboot.bin", "image0.bin", "SHA256SUMS", "manifest.json"] and
          t.getmember("image0.bin").size == 15616 * 1024, names)


def g_oneslot(a):
    if not a.ft_sbx:
        return
    u = Unit(a, "oneslot_ft", make_flash(("single", FLASH)))
    # flash_test's sandbox reads ./ft_faults and ./flash.prog
    open(os.path.join(u.d, "flash.prog"), "wb").write(b"\x01" * (FLASH // 16))
    open(os.path.join(u.d, "ft_faults"), "w").write("")
    before = u.flash()
    env = dict(os.environ, OMNG_ENVSAFE_FILE_BASE="0", QEMU_CPU="34Kf")
    p = subprocess.run([a.qemu, a.ft_sbx, "run", "--go", "--json"], cwd=u.d, capture_output=True, text=True, env=env)
    try:
        ref = json.loads(p.stdout)["flash_test"]["refused"]
    except Exception:
        ref = None
    check("oneslot.flash_test", p.returncode == 3 and ref and "single_slot" in ref and u.flash() == before, (p.returncode, ref))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--sbx", required=True)
    ap.add_argument("--ft-sbx")
    ap.add_argument("--qemu", default="qemu-mips-static")
    ap.add_argument("--work", required=True)
    ap.add_argument("--only", default="show,copy,layout,room,backup,oneslot")
    ap.add_argument("--cut-stride", type=int, default=1)
    a = ap.parse_args()
    a.sbx = os.path.abspath(a.sbx)
    if a.ft_sbx:
        a.ft_sbx = os.path.abspath(a.ft_sbx)
    os.makedirs(a.work, exist_ok=True)
    a.work = os.path.abspath(a.work)
    G = {"show": g_show, "copy": g_copy, "layout": g_layout, "room": g_room, "backup": g_backup, "oneslot": g_oneslot}
    for g in a.only.split(","):
        G[g](a)
    print("fm_sbx: %d checks, %d failed" % (results["n"], results["fail"]))
    if results["n"] == 0:
        print("BROKEN PROBE: no check ran")
        return 2
    return 1 if results["fail"] else 0


if __name__ == "__main__":
    sys.exit(main())
