#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""uboot_e2e.py — config_onu's U-Boot page verbs (TASKS #497: uboot_state / uboot_set / uboot_undo) end to end, on the SHIPPED
binary (build/mips/config_onu -> omng, as `make release` builds it), in a user-namespace chroot under qemu (binfmt) — the
cred_test.py method: a FILE-backed synthetic redundant env (sandbox/mkenv_ng.py: fake values only, D12; /etc/fw_env.config
points at /dev/envfile, never an MTD), a fake /proc/mtd, and sparse fake slot partitions (/dev/mtd2 = image0 with our uImage,
/dev/mtd5 = "linux" = image1 with a stock uImage), so config_onu's own slot checker computes the facts.

Cases (a fresh root each; after each step the env file is re-parsed):
  state_stock2_slot       uboot_state: a slot named "MIPS OpenWrt Linux-3.10.108" (stock2) is kind stock
  state_peterpon_slot     uboot_state: a slot named "Peter-Pon r606 OpenWrt 6.12.94" (ours since #531) is kind ours
  state_utf8_name         uboot_state: a UTF-8 image name reads back as its characters (W908 F-Q: the page's JSON escaper is
                          omng_status.c's; its own escaped each byte >= 0x7f on its own, so "é" came back as "Ã©")
  state_json              uboot_state: JSON; both copies CRC-good and identical; U-Boot's active copy; the base hash equal to an
                          independent Python zlib.crc32 of the 21 base names; slot 0 ours / slot 1 stock with 64+ih_size; no undo
  set_one                 bootdelay 3 -> 4: rc 0, read back, NO other variable changed, UNDO_FILE mode 0600 = "bootdelay=3"
  one_batch               flashargs + bootdelay + delete mib_file in ONE file: rc 0, all three read back, and the other env copy
                          still holds the ORIGINAL data (one write; two writes would leave a half-new copy)
  undo_roundtrip          set_one, then uboot_undo: bootdelay 3 again, UNDO_FILE gone; a second uboot_undo = rc 4
  undo_multi              one_batch, then uboot_undo: mib_file comes back (a delete-only name restored by undo)
  nothing                 bootdelay=3 (unchanged): rc 1, the env file byte-identical, no UNDO_FILE
  refuse_bootcmd          bootcmd outside the allow-list: rc 2, env byte-identical, no UNDO_FILE
  refuse_npassword        a credential delete (nPassword): rc 2, nPassword present, env byte-identical
  refuse_sf_erase         flashargs with ";sf erase 0 40000": rc 2 + "finding error script_template:flashargs"
  refuse_base             a stale base hash: rc 2 "base mismatch"
  refuse_mib_set          mib_file SET (delete-only): rc 2
  refuse_bootdelay_delete bootdelay deleted (set-only): rc 2
  refuse_mks_small        max_kernel_size 100000 < both kernels: rc 2 + mks_small:0 and mks_small:1
  set_mks_0x              (W1186) max_kernel_size=0x300000 (U-Boot's 0x form, read by its simple_strtoul): rc 0, read back as typed
  refuse_mks_0X           (W1186) max_kernel_size=0X300000 (U-Boot's `sf read` refuses an uppercase X): rc 2 + mks_format
  write_fail              an env the writer refuses (two config lines on one copy, uenv difference 7): rc 3, UNDO_FILE removed
  undo_refused_kept       an UNDO_FILE whose values fail validation: rc 2, the file kept
  undo_bad_name           an UNDO_FILE naming bootcmd: rc 2
  state_erased_slot0      uboot_state with an erased image0: kind "empty", ok false
  state_retired_slot1     (W840) env flash_bad names image1: the slot is reported not bootable, reason "retired", whatever it holds
  refuse_valid_retired    (W840) marking a retired slot valid: rc 2 + valid_bad:1, the env byte-identical
  switch_retired          (W840) `config_onu switch` to a slot flash_bad names: the env byte-identical (committed_image unchanged)
  switch_not_retired      (W840) the control: flash_bad names the OTHER slot, and switch commits image0 as before
  switch_busy_map / switch_busy_test  (W1039) a flash_map job / a flash test holds its lock: rc 1, said on stderr, the env
                          byte-identical (a switch never commits a copy its job has not verified)
  refuse_retry_without_std  (W735) uboot_set boot_image1 with the retry half but no kernel1_from_sf_std: rc 2 + sf_fallback:1
  sf_fast                 (W735) uboot_sf fast: rc 0; kernel0/1_from_sf `sf probe 0 104000000;…`, kernel0/1_from_sf_std = the stock
                          text, boot_image0/1 = each slot's own run with the retry half; NOTHING else changed; ONE write (the other
                          copy = the original data); NO undo file; then the env RUN by the hush model (below) in every scenario
  sf_fast_mks_0x          (W1186) sf_fast on an env holding max_kernel_size=0x400000 (a tester's unit: the bring-up's uboot_sf was
                          refused with mks_format): the same writes, max_kernel_size kept as it was
  sf_twice                uboot_sf fast twice: the second is rc 1 "nothing" and leaves the env file byte-identical
  sf_fast_only            uboot_sf fast-only: only kernel0/1_from_sf change
  sf_stock_back           uboot_sf fast, then stock: the env is the original, name for name
  sf_keeps_page_undo      an undo file the U-Boot page left is not touched by uboot_sf
  sf_refuse_custom / sf_refuse_verify / sf_refuse_usage   an edited kernel0_from_sf, verify=n, an unknown mode: rc 2, the env file
                          byte-identical, no undo file
  (W1453 BD: `config_onu uboot_defaults MODE`, what 95_uboot_sf_fast runs (`fast`) once per image — W735's batch + bootdelay 3 -> 1; the RAM boot
  that writes nothing is the script's /rom test, in uboot_hook_test.py's ram_boot case)
  defaults_first_boot     the stock env (bootdelay 3, the 25 MHz read): rc 0; W735's six names as sf_fast AND bootdelay 1, read
                          back; NOTHING else changed; ONE write (the other copy = the original data); no undo file; the hush model
  defaults_bd_only        the 100 MHz read already there (an upgrade after W735): rc 0, only bootdelay 3 -> 1, one write
  defaults_twice          defaults_first_boot, then again: rc 1 "nothing (bootdelay=1 kept…", the env file byte-identical
  defaults_kept_0 / _1 / _2 / _5 / _03 / _absent / _garbage   the 100 MHz read there and bootdelay 0, 1, 2, 5, 03, none, "3 s": rc 1,
                          a line naming what was found ("bootdelay=5 kept", "unset", "malformed" — never the raw bytes of a
                          malformed value), the env file byte-identical
  defaults_bd5_stock_sf   bootdelay 5 on the stock env: rc 0, W735's six names written, bootdelay 5 kept and said so
  defaults_garbage_stock_sf  a malformed bootdelay on the stock env: rc 2 (cu_validate's bootdelay_format holds the WHOLE batch,
                          as it does for uboot_sf), the env file byte-identical
  defaults_refuse_custom / defaults_refuse_verify   an env uboot_sf refuses, bootdelay 3: rc 2, the env file byte-identical
                          (bootdelay is not written alone)
  defaults_fast_only      W735's veto word in the script (`uboot_defaults fast-only`): the two kernelN_from_sf lines + bootdelay 1,
                          one write
  defaults_refuse_usage   no mode: rc 2 "usage", the env file byte-identical
  defaults_write_fail     an env the writer refuses (two config lines on one copy): rc 3, the env file byte-identical, no undo file
  THE HUSH MODEL (class Hush): U-Boot 2011.12's hush as far as these scripts use it, written from the vendor source
  (uboot_falcon/common/hush.c run_list_real: after a pipe whose `&&` failed or whose `||` succeeded, every following pipe is skipped
  up to and INCLUDING the next `;`-terminated one; main.c do_run → parse_string_outer → 1 when the last pipe run failed;
  cmd_bootm.c: bootm RETURNS 1 on bad magic / header CRC / data CRC, and does not return when it boots). Scenarios per slot: good
  (the 100 MHz read is right: ONE read, the same commands as stock), bad100 (the 100 MHz read is corrupt: bootm returns, the
  retry reads at 25 MHz and boots), probe100 (the 100 MHz probe fails: the first bootm is skipped, the retry boots), bad_all (every
  read corrupt: boot_imageN returns 1, as stock would). In every boot: the kernel of the slot's OWN offset, and the bootargs of the
  stock env's boot. The model's own control: on the stock env, good boots with one read at 25 MHz; `false && a || b` runs
  neither a nor b (2011.12's rule, not bash's).

usage: uboot_e2e.py --co <config_onu> --src <src/config_onu> --work <abs dir ending in /build/scratch/config_onu_uboot> [--only RE]
                    [--keep]
rc 0 all PASS · 1 a FAIL · 2 BROKEN PROBE (the chroot could not run the binary, or the synthetic env does not parse)
"""
import argparse, fcntl, json, os, re, shutil, stat, struct, subprocess, sys, zlib
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "tools"))
from image_box import run_root  # noqa: E402  (W929: THE image box)

sys.dont_write_bytecode = True
BASE_NAMES = ["bootdelay", "baudrate", "committed_image", "image0_is_valid", "image1_is_valid", "max_kernel_size", "flashargs",
              "addmisc", "boot_image0", "boot_image1", "kernel0_from_sf", "kernel1_from_sf", "kernel0_from_sf_std",
              "kernel1_from_sf_std", "mib_file", "omci_iop_mask", "ploam_emergency_stop_state", "asc0", "ram_addr", "kernel0_offs",
              "kernel1_offs"]
# a spare-like synthetic env on top of mkenv_ng's defaults (fake identity values)
ENV = ["flashargs=setenv bootargs console=ttyLTQ0,115200 rootfstype=squashfs,jffs2 maxvpes=1 maxtcs=1",
       "addmisc=setenv bootargs ${bootargs} ethaddr=${ethaddr} machtype=${machtype} ignore_loglevel "
       "vpe1_load_addr=0x83f00000 vpe1_mem=1M mem=63M ${mtdparts}",
       "addip=setenv bootargs ${bootargs} ip=${ipaddr}:${serverip}:${gatewayip}:${netmask}:${hostname}:${netdev}:off",
       "addmtdparts0=setenv mtdparts mtdparts=sflash:256k(uboot)ro,512k(uboot_env),7424k(linux),8192k(image1)",
       "addmtdparts1=setenv mtdparts mtdparts=sflash:256k(uboot)ro,512k(uboot_env),7424k(image0),8192k(linux)",
       "boot_image0=run kernel0_from_sf flashargs addmtdparts0 addmisc && bootm ${ram_addr}",
       "boot_image1=run kernel1_from_sf flashargs addip addmtdparts1 addmisc && bootm ${ram_addr}",
       "kernel0_from_sf=sf probe 0;sf read ${ram_addr} ${kernel0_offs} ${max_kernel_size}",
       "kernel1_from_sf=sf probe 0;sf read ${ram_addr} ${kernel1_offs} ${max_kernel_size}",
       "bootdelay=3", "baudrate=115200", "max_kernel_size=300000", "ram_addr=80F00000", "kernel0_offs=0xC0000",
       "kernel1_offs=0x800000", "machtype=SFP", "bootcmd=run flash_flash", "mib_file=data_1v_8q.ini"]
UNDO = "etc/omci-ng/uboot_undo"
OURS_K, STOCK_K = 0x27f1c7, 0x127f49          # ih_size of the fake kernels (64 + these = the uImage sizes)


def parse_env(path):
    """-> (the current copy's kv, the OTHER copy's data bytes). A FILE-backed env is written with fw_env's INCREMENTAL flag
    counter (uenv.h: regular files), so the current copy is the good one with the larger counter (255 -> 0 wrap) — the
    rule cred_test.py reads with; U-Boot's boolean NOR rule applies to the real mtd1 only"""
    d = open(path, "rb").read()
    copies = []
    for base in (0, 0x40000):
        crc = struct.unpack(">I", d[base:base + 4])[0]
        body = d[base + 5:base + 0x10000]
        copies.append((zlib.crc32(body) & 0xffffffff == crc, d[base + 4], body))
    good = [i for i in (0, 1) if copies[i][0]]
    if not good:
        return None, None
    act = good[0]
    if len(good) == 2 and ((copies[1][1] - copies[0][1]) & 0xff) < 0x80 and copies[1][1] != copies[0][1]:
        act = 1
    kv = {}
    for e in copies[act][2].split(b"\0\0")[0].split(b"\0"):
        k, _, v = e.decode("latin1").partition("=")
        if k:
            kv[k] = v
    return kv, copies[1 - act][2]


def uimage(ksize, name):
    h = bytearray(64)
    struct.pack_into(">IIIIIIIBBBB", h, 0, 0x27051956, 0, 0x5f000000, ksize, 0x80002000, 0x80002000, 0, 5, 5, 2, 3)
    nb = name.encode()                     # bytes, not characters: a UTF-8 name is longer than its len()
    h[32:32 + len(nb)] = nb
    struct.pack_into(">I", h, 4, zlib.crc32(bytes(h)) & 0xffffffff)
    return bytes(h)


def slot_file(path, size, ksize, name, erased=False):
    """a sparse partition: the uImage header, the kernel's last 4 KiB, a squashfs superblock and its last 4 KiB (the reads the
    checker makes); the holes read as zeros, which is not erased flash"""
    with open(path, "wb") as f:
        f.truncate(size)
        if erased:
            f.seek(0)
            f.write(b"\xff" * 4096)
            return
        f.write(uimage(ksize, name))
        f.seek(64 + ksize - 4096)
        f.write(b"\x11" * 4096)
        used = 0x200000
        sb = bytearray(64)
        sb[0:4] = b"hsqs"
        struct.pack_into("<I", sb, 40, used)
        f.seek(64 + ksize)
        f.write(sb)
        f.seek(64 + ksize + used - 4096)
        f.write(b"\x22" * 4096)


def build_root(R, a, sc):
    if os.path.lexists(R):
        shutil.rmtree(R)
    for d in ("etc/config", "dev", "proc", "tmp", "var/lock", "usr/sbin", "usr/libexec/omci-ng"):
        os.makedirs(os.path.join(R, d))
    shutil.copy(a.co, os.path.join(R, "usr/sbin/config_onu"))
    os.chmod(os.path.join(R, "usr/sbin/config_onu"), 0o755)
    open(os.path.join(R, "dev/null"), "w").close()
    open(os.path.join(R, "proc/mtd"), "w").write(
        'dev:    size   erasesize  name\nmtd0: 00040000 00010000 "uboot"\nmtd1: 00080000 00010000 "uboot_env"\n'
        'mtd2: 00740000 00010000 "image0"\nmtd5: 00800000 00010000 "linux"\nmtd6: 00300000 00010000 "rootfs"\n')
    slot_file(os.path.join(R, "dev/mtd2"), 0x740000, OURS_K, "MIPS OpenWrt Linux-6.12.94", erased=sc.get("erased0", False))
    slot_file(os.path.join(R, "dev/mtd5"), 0x800000, STOCK_K, sc.get("name1", "SFP_7.5.3"))
    subprocess.run([sys.executable, a.mkenv, os.path.join(R, "dev/envfile")] + ENV + sc.get("envx", []), check=True)
    cfg = sc.get("fwcfg", "/dev/envfile 0x0 0x10000 0x10000\n/dev/envfile 0x40000 0x10000 0x10000\n")
    open(os.path.join(R, "etc/fw_env.config"), "w").write(cfg)
    open(os.path.join(R, "etc/config/gpon"), "w").write("config gpon 'onu'\n\toption mib_file 'auto.ini'\n")
    if "undo" in sc:
        os.makedirs(os.path.join(R, "etc/omci-ng"))
        open(os.path.join(R, UNDO), "w").write(sc["undo"])


def run(R, args):
    os.environ.setdefault("QEMU_CPU", "34Kf")          # musl is -mdsp: qemu's default CPU traps (the Makefile exports it too)
    return run_root(R, ["/usr/sbin/config_onu"] + args)


def base_of(kv):
    s = "".join(("%s=%s\n" % (n, kv[n])) if n in kv else ("%s\n" % n) for n in BASE_NAMES)
    return "%08x" % (zlib.crc32(s.encode()) & 0xffffffff)


class Ctx:
    def __init__(self, R):
        self.R, self.why = R, []
        self.envf = os.path.join(R, "dev/envfile")

    def env(self):
        return parse_env(self.envf)

    def raw(self):
        return open(self.envf, "rb").read()

    def co(self, *args):
        p = run(self.R, list(args))
        if p.returncode in (90, 124, 137, 126, 127):
            raise RuntimeError("config_onu %s could not run (rc %d): %s" % (" ".join(args), p.returncode, p.stderr[-300:]))
        return p

    def batch(self, text, base=None):
        open(os.path.join(self.R, "tmp/chg"), "w").write(text)
        kv, _ = self.env()
        return self.co("uboot_set", "/tmp/chg", base or base_of(kv))

    def want(self, cond, what):
        if not cond:
            self.why.append(what)

    def undo_text(self):
        p = os.path.join(self.R, UNDO)
        return open(p).read() if os.path.exists(p) else None

    def undo_mode(self):
        p = os.path.join(self.R, UNDO)
        return stat.S_IMODE(os.stat(p).st_mode) if os.path.exists(p) else None


def same_except(c, k0, k1, names):
    for k in set(k0) | set(k1):
        if k not in names and k0.get(k) != k1.get(k):
            c.want(False, "%s changed (not in the batch)" % k)


def refused(c, text, rc, must=(), base=None, keep_var=None):
    r0 = c.raw()
    p = c.batch(text, base)
    c.want(p.returncode == rc, "rc %d (want %d): %s" % (p.returncode, rc, p.stdout.strip()[:300]))
    c.want(p.stdout.startswith("refused:"), "no 'refused:' line: %r" % p.stdout[:200])
    for m in must:
        c.want(m in p.stdout, "%r not in the output: %r" % (m, p.stdout[:400]))
    c.want(c.raw() == r0, "the env file changed")
    c.want(c.undo_text() is None, "an undo file was written")
    if keep_var:
        c.want(keep_var in c.env()[0], "%s is gone" % keep_var)


def case_state_json(c):
    p = c.co("uboot_state")
    c.want(p.returncode == 0, "rc %d" % p.returncode)
    j = json.loads(p.stdout)
    kv, _ = c.env()
    c.want(j["readable"] and j["redundant"] and all(x["crc_ok"] for x in j["copies"]), "copies %s" % j.get("copies"))
    c.want(j["identical"] is True, "identical %s" % j["identical"])
    c.want([x["active"] for x in j["copies"]] == [True, False], "U-Boot boots copy 0 for flags (1,0) (mkenv_ng writes 1/0): %s" % j["copies"])
    c.want(j["base"] == base_of(kv), "base %s, python %s" % (j["base"], base_of(kv)))
    s0, s1 = j["slots"]
    c.want(s0["present"] and s0["ok"] and s0["kind"] == "ours" and s0["kernel"] == 64 + OURS_K and s0["dev"] == "mtd2", "slot0 %s" % s0)
    c.want(s1["present"] and s1["ok"] and s1["kind"] == "stock" and s1["kernel"] == 64 + STOCK_K and s1["dev"] == "mtd5" and
           s1["size"] == 0x800000, "slot1 %s" % s1)
    # W1189 (spec §2 G5): the U-Boot variables mib_file / omci_iop_mask are no longer read, so the page needs no UCI facts to
    # compare them with — the member is gone (the box's gpon.onu.mib_file must not reappear in the JSON)
    c.want("luci" not in j, "a luci member %s" % j.get("luci"))
    c.want(j["undo"] == {"present": False}, "undo %s" % j["undo"])
    c.want(0 < j["used"] < j["total"] == 0x10000 - 5, "used/total %s/%s" % (j["used"], j["total"]))


def case_state_stock2_slot(c):
    """stock2's own uImage name is an OpenWrt name of the 3.10 lineage (the spare's image1, r591): it is stock, not ours"""
    j = json.loads(c.co("uboot_state").stdout)
    s1 = j["slots"][1]
    c.want(s1["present"] and s1["ok"] and s1["kind"] == "stock", "slot1 (MIPS OpenWrt Linux-3.10.108) %s" % s1)


def case_state_peterpon_slot(c):
    """since #531 our uImage is named "Peter-Pon rNNN OpenWrt 6.12.x": it is ours"""
    j = json.loads(c.co("uboot_state").stdout)
    s1 = j["slots"][1]
    c.want(s1["present"] and s1["ok"] and s1["kind"] == "ours", "slot1 (Peter-Pon r606 OpenWrt 6.12.94) %s" % s1)


def case_state_utf8_name(c):
    p = c.co("uboot_state")
    c.want(p.returncode == 0 and "\\u00c3" not in p.stdout, "rc %d, a byte-wise escape in %r" % (p.returncode, p.stdout[:400]))
    s1 = json.loads(p.stdout)["slots"][1]
    c.want(s1["present"] and s1["name"] == "Peter-Pon \u00e9 r606", "slot1 %r" % s1)


def case_state_erased_slot0(c):
    j = json.loads(c.co("uboot_state").stdout)
    s0 = j["slots"][0]
    c.want(s0["present"] and not s0["ok"] and s0["kind"] == "empty" and s0["reason"] == "empty", "slot0 %s" % s0)


def case_state_retired_slot1(c):
    j = json.loads(c.co("uboot_state").stdout)
    s1 = j["slots"][1]
    c.want(s1["present"] and not s1["ok"] and s1["kind"] == "bad" and s1["reason"] == "retired", "slot1 %s" % s1)
    c.want(j["slots"][0]["ok"], "slot0 %s" % j["slots"][0])


def case_switch(c, retired):
    r0 = c.raw()
    p = c.co("switch")
    kv, _ = c.env()
    if retired:
        c.want(c.raw() == r0, "the env file changed (rc %d)" % p.returncode)
    else:
        c.want(kv.get("committed_image") == "0" and kv.get("image0_is_valid") == "1", "switch did not commit image0: %s" %
               {k: kv.get(k) for k in ("committed_image", "image0_is_valid")})


def case_switch_busy(c, lock):
    r0 = c.raw()
    with open(os.path.join(c.R, "var/lock", lock), "w") as f:
        fcntl.flock(f, fcntl.LOCK_EX)                 # the job's lock (flash_map / flash_test take it exclusively)
        p = c.co("switch")
    c.want(p.returncode == 1 and "flash job" in p.stderr, "rc %d stderr %r" % (p.returncode, p.stderr[-200:]))
    c.want(c.raw() == r0, "the env file changed while a flash job held the slots")


def case_set_one(c):
    k0, _ = c.env()
    p = c.batch("bootdelay=4\n")
    k1, _ = c.env()
    c.want(p.returncode == 0 and p.stdout.startswith("written bootdelay"), "rc %d %r" % (p.returncode, p.stdout))
    c.want(k1.get("bootdelay") == "4", "bootdelay %r" % k1.get("bootdelay"))
    same_except(c, k0, k1, {"bootdelay"})
    c.want(c.undo_text() == "# omng uboot_undo 1\nbootdelay=3\n", "undo %r" % c.undo_text())
    c.want(c.undo_mode() == 0o600, "undo mode %s" % (oct(c.undo_mode()) if c.undo_mode() is not None else "(no file)"))
    return k0


def case_set_mks_0x(c):
    k0, _ = c.env()
    p = c.batch("max_kernel_size=0x300000\n")
    k1, _ = c.env()
    c.want(p.returncode == 0 and p.stdout.startswith("written max_kernel_size"), "rc %d %r" % (p.returncode, p.stdout))
    c.want(k1.get("max_kernel_size") == "0x300000", "max_kernel_size %r" % k1.get("max_kernel_size"))
    same_except(c, k0, k1, {"max_kernel_size"})


def case_one_batch(c):
    k0, _ = c.env()
    d0 = c.raw()
    fl = "setenv bootargs console=ttyLTQ0,115200 rootfstype=squashfs,jffs2"
    p = c.batch("flashargs=%s\nbootdelay=5\nmib_file\n" % fl)
    k1, other = c.env()
    c.want(p.returncode == 0, "rc %d %r" % (p.returncode, p.stdout))
    c.want(k1.get("flashargs") == fl and k1.get("bootdelay") == "5" and "mib_file" not in k1, "values %r" % {
        k: k1.get(k) for k in ("flashargs", "bootdelay", "mib_file")})
    same_except(c, k0, k1, {"flashargs", "bootdelay", "mib_file"})
    orig = [d0[b + 5:b + 0x10000] for b in (0, 0x40000)]
    c.want(other in orig and orig[0] == orig[1], "the other copy is not the original data (more than one write?)")
    u = c.undo_text() or ""
    c.want("flashargs=setenv bootargs console=ttyLTQ0,115200 rootfstype=squashfs,jffs2 maxvpes=1 maxtcs=1\n" in u and
           "bootdelay=3\n" in u and "mib_file=data_1v_8q.ini\n" in u, "undo %r" % u)
    return k0


def case_undo_roundtrip(c):
    k0 = case_set_one(c)
    p = c.co("uboot_undo")
    k2, _ = c.env()
    c.want(p.returncode == 0, "undo rc %d %r" % (p.returncode, p.stdout))
    c.want(k2.get("bootdelay") == "3", "bootdelay after undo %r" % k2.get("bootdelay"))
    same_except(c, k0, k2, set())
    c.want(c.undo_text() is None, "undo file still there")
    c.want(c.co("uboot_undo").returncode == 4, "second undo not rc 4")


def case_undo_multi(c):
    k0 = case_one_batch(c)
    p = c.co("uboot_undo")
    k2, _ = c.env()
    c.want(p.returncode == 0, "undo rc %d %r" % (p.returncode, p.stdout))
    same_except(c, k0, k2, set())
    c.want(k2.get("mib_file") == "data_1v_8q.ini", "mib_file not restored")


def case_nothing(c):
    r0 = c.raw()
    p = c.batch("bootdelay=3\n")
    c.want(p.returncode == 1 and p.stdout.strip() == "nothing", "rc %d %r" % (p.returncode, p.stdout))
    c.want(c.raw() == r0, "env changed")
    c.want(c.undo_text() is None, "undo written")


def case_write_fail(c):
    p = c.batch("bootdelay=4\n")
    c.want(p.returncode == 3 and p.stdout.startswith("failed:"), "rc %d %r" % (p.returncode, p.stdout))
    c.want(c.undo_text() is None, "the undo file was not removed after the failed write")


def case_undo_refused_kept(c):
    p = c.co("uboot_undo")
    c.want(p.returncode == 2 and "mks_small" in p.stdout, "rc %d %r" % (p.returncode, p.stdout))
    c.want(c.undo_text() is not None, "the refused undo file was deleted")


# ------------------------------------------------------------------------------------------------ W735: the hush model
STD = "sf probe 0;sf read ${ram_addr} ${kernel%d_offs} ${max_kernel_size}"
FAST = "sf probe 0 104000000;sf read ${ram_addr} ${kernel%d_offs} ${max_kernel_size}"


def RUN(s, ip, k="kernel%d_from_sf"):
    return ("run " + k + " flashargs%s addmtdparts%d addmisc && bootm ${ram_addr}") % (s, " addip" if ip else "", s)


class Booted(Exception):
    pass


class Hush:
    """U-Boot 2011.12 hush, the subset boot_imageN uses (see the module docstring for the source lines). scenario: good | bad100 |
    probe100 | bad_all. Records every command run (self.trace) and the reads (rate, offset)."""

    def __init__(self, env, scenario):
        self.env, self.sc, self.trace, self.reads = dict(env), scenario, [], []
        self.probed, self.ram = None, None

    def sub(self, w):
        out, i = "", 0
        while i < len(w):
            if w.startswith("${", i) and "}" in w[i:]:
                j = w.index("}", i)
                out += self.env.get(w[i + 2:j], "")
                i = j + 1
            else:
                out += w[i]
                i += 1
        return out

    @staticmethod
    def pipes(text):
        """[(words, followup)] — `;` SEQ, `&&` AND, `||` OR; the last pipe SEQ (parse_stream_outer's done_pipe(PIPE_SEQ))"""
        out, cur, i = [], "", 0
        while i < len(text):
            for tok, f in (("&&", "AND"), ("||", "OR"), (";", "SEQ")):
                if text.startswith(tok, i):
                    out.append((cur.split(), f))
                    cur, i = "", i + len(tok)
                    break
            else:
                cur += text[i]
                i += 1
        out.append((cur.split(), "SEQ"))
        return out

    def run_list(self, text):
        """run_list_real: rcode of the last pipe RUN (0 when none ran)"""
        rcode, skip, flag_skip = 0, False, True
        for words, follow in self.pipes(text):
            if skip and flag_skip:
                if follow == "SEQ":
                    flag_skip = False
                continue
            flag_skip, skip = True, False
            if not words:
                continue
            rcode = self.cmd([self.sub(w) for w in words])
            if (rcode == 0 and follow == "OR") or (rcode != 0 and follow == "AND"):
                skip = True
        return rcode

    def run_string(self, text):          # parse_string_outer(FLAG_EXIT_FROM_LOOP): 1 when the last pipe run failed
        return 1 if self.run_list(text) != 0 else 0

    def cmd(self, a):
        self.trace.append(" ".join(a))
        if a[0] == "run":
            for n in a[1:]:
                if n not in self.env:
                    return 1                         # "## Error: \"%s\" not defined"
                if self.run_string(self.env[n]):
                    return 1
            return 0
        if a[0] == "setenv":
            if len(a) > 2:
                self.env[a[1]] = " ".join(a[2:])
            else:
                self.env.pop(a[1], None)
            return 0
        if a[0] == "false":
            return 1
        if a[0] == "true":
            return 0
        if a[:2] == ["sf", "probe"]:
            hz = int(a[3], 0) if len(a) > 3 else 50000000
            fast = hz >= 100000001                   # spi_setup_slave: EBU 100 MHz / 1
            if fast and self.sc == "probe100":
                return 1                             # "Failed to initialize SPI flash" (flash stays NULL: never probed before)
            self.probed = "100" if fast else "25"
            return 0
        if a[:2] == ["sf", "read"]:
            if self.probed is None:
                return 1                             # "No SPI flash selected"
            off = int(a[3], 16)
            self.reads.append((self.probed, off))
            bad = self.sc == "bad_all" or (self.sc == "bad100" and self.probed == "100")
            self.ram = (off, not bad)
            return 0
        if a[0] == "bootm":
            if self.ram is None or not self.ram[1]:
                return 1                             # "Bad Data CRC" → "ERROR: can't get kernel image!" → return 1
            raise Booted((self.ram[0], self.env.get("bootargs")))
        return -1                                    # unknown command: run_pipe_real returns -1

    def boot(self, slot):
        try:
            rc = self.cmd(["run", "boot_image%d" % slot])
            return ("returned", rc)
        except Booted as b:
            return ("booted",) + b.args[0]


def hush_check(c, kv, k0):
    """run the env kv (after uboot_sf fast) and the original k0 in the model; c.want() every property"""
    m = Hush({}, "good")                             # the model's control: 2011.12's && / || rule
    m.env = {"a": "setenv A 1", "b": "setenv B 1"}
    m.run_list("false && run a || run b")
    c.want("A" not in m.env and "B" not in m.env, "hush model control: `false && a || b` ran %s" % m.trace)
    offs = {0: int(kv["kernel0_offs"], 16), 1: int(kv["kernel1_offs"], 16)}
    for s in (0, 1):
        ref = Hush(k0, "good")
        r0 = ref.boot(s)
        c.want(r0[:2] == ("booted", offs[s]) and ref.reads == [("25", offs[s])], "stock env slot %d: %s %s" % (s, r0, ref.reads))
        for sc in ("good", "bad100", "probe100", "bad_all"):
            h = Hush(kv, sc)
            r = h.boot(s)
            if sc == "bad_all":
                c.want(r == ("returned", 1), "slot %d %s: %s (want boot_image%d to return 1, as stock)" % (s, sc, r, s))
                continue
            c.want(r[:2] == ("booted", offs[s]), "slot %d %s: %s, reads %s (want slot %d's own kernel)" % (s, sc, r, h.reads, s))
            c.want(len(r) > 2 and r[2] == r0[2], "slot %d %s: bootargs %r, stock %r" % (s, sc, r[2] if len(r) > 2 else None, r0[2]))
            want_reads = {"good": [("100", offs[s])], "bad100": [("100", offs[s]), ("25", offs[s])],
                          "probe100": [("25", offs[s])]}[sc]
            c.want(h.reads == want_reads, "slot %d %s: reads %s, want %s" % (s, sc, h.reads, want_reads))
            if sc == "good":
                c.want(len(h.trace) == len(ref.trace), "slot %d good path: %d commands, stock %d (%s)" % (
                    s, len(h.trace), len(ref.trace), h.trace))


def case_sf_fast(c):
    k0, _ = c.env()
    d0 = c.raw()
    p = c.co("uboot_sf", "fast")
    k1, other = c.env()
    c.want(p.returncode == 0 and p.stdout.startswith("written "), "rc %d %r" % (p.returncode, p.stdout))
    want = {"kernel0_from_sf": FAST % 0, "kernel1_from_sf": FAST % 1, "kernel0_from_sf_std": STD % 0,
            "kernel1_from_sf_std": STD % 1,
            "boot_image0": RUN(0, False) + ";" + RUN(0, False, "kernel%d_from_sf_std"),
            "boot_image1": RUN(1, True) + ";" + RUN(1, True, "kernel%d_from_sf_std")}
    for k, v in want.items():
        c.want(k1.get(k) == v, "%s = %r" % (k, k1.get(k)))
    same_except(c, k0, k1, set(want))
    orig = [d0[b + 5:b + 0x10000] for b in (0, 0x40000)]
    c.want(other in orig and orig[0] == orig[1], "the other copy is not the original data (more than one write?)")
    c.want(c.undo_text() is None, "uboot_sf wrote an undo file: %r" % c.undo_text())
    hush_check(c, k1, k0)
    return k0


def case_sf_twice(c):
    case_sf_fast(c)
    r1 = c.raw()
    p = c.co("uboot_sf", "fast")
    c.want(p.returncode == 1 and p.stdout.strip() == "nothing", "second run rc %d %r" % (p.returncode, p.stdout))
    c.want(c.raw() == r1, "the second run changed the env file")


def case_sf_fast_only(c):
    k0, _ = c.env()
    p = c.co("uboot_sf", "fast-only")
    k1, _ = c.env()
    c.want(p.returncode == 0, "rc %d %r" % (p.returncode, p.stdout))
    want = {"kernel0_from_sf": FAST % 0, "kernel1_from_sf": FAST % 1}
    for k, v in want.items():
        c.want(k1.get(k) == v, "%s = %r" % (k, k1.get(k)))
    same_except(c, k0, k1, set(want))


def case_sf_stock_back(c):
    k0 = case_sf_fast(c)
    p = c.co("uboot_sf", "stock")
    k2, _ = c.env()
    c.want(p.returncode == 0, "rc %d %r" % (p.returncode, p.stdout))
    c.want(k2 == k0, "uboot_sf stock did not restore the original env: %s" % sorted(
        k for k in set(k0) | set(k2) if k0.get(k) != k2.get(k)))


def case_sf_keeps_page_undo(c):
    u0 = c.undo_text()
    p = c.co("uboot_sf", "fast")
    c.want(p.returncode == 0, "rc %d %r" % (p.returncode, p.stdout))
    c.want(c.undo_text() == u0, "the page's undo file changed: %r" % c.undo_text())


def sf_refused(c, args, must):
    r0 = c.raw()
    p = c.co("uboot_sf", *args)
    c.want(p.returncode == 2 and p.stdout.startswith("refused:"), "rc %d %r" % (p.returncode, p.stdout))
    c.want(must in p.stdout, "%r not in %r" % (must, p.stdout))
    c.want(c.raw() == r0, "the env file changed")
    c.want(c.undo_text() is None, "an undo file was written")


# ------------------------------------------------------------------------------------------------ W1453 BD: uboot_defaults
FAST_ENV = ["kernel0_from_sf=" + FAST % 0, "kernel1_from_sf=" + FAST % 1, "kernel0_from_sf_std=" + STD % 0,
            "kernel1_from_sf_std=" + STD % 1, "boot_image0=" + RUN(0, False) + ";" + RUN(0, False, "kernel%d_from_sf_std"),
            "boot_image1=" + RUN(1, True) + ";" + RUN(1, True, "kernel%d_from_sf_std")]
SF_WANT = {"kernel0_from_sf": FAST % 0, "kernel1_from_sf": FAST % 1, "kernel0_from_sf_std": STD % 0, "kernel1_from_sf_std": STD % 1,
           "boot_image0": RUN(0, False) + ";" + RUN(0, False, "kernel%d_from_sf_std"),
           "boot_image1": RUN(1, True) + ";" + RUN(1, True, "kernel%d_from_sf_std")}


def defaults_written(c, want, said=None, mode="fast"):
    """uboot_defaults: rc 0, exactly `want` written and read back, one write, no undo file"""
    k0, _ = c.env()
    d0 = c.raw()
    p = c.co("uboot_defaults", mode)
    k1, other = c.env()
    last = p.stdout.strip().splitlines()[-1] if p.stdout.strip() else ""
    c.want(p.returncode == 0 and last.startswith("written ") and all(n in last for n in want), "rc %d %r" % (p.returncode, p.stdout))
    if said:
        c.want(said in p.stdout, "%r not said: %r" % (said, p.stdout))
    for k, v in want.items():
        c.want(k1.get(k) == v, "%s = %r (want %r)" % (k, k1.get(k), v))
    same_except(c, k0, k1, set(want))
    orig = [d0[b + 5:b + 0x10000] for b in (0, 0x40000)]
    c.want(other in orig and orig[0] == orig[1], "the other copy is not the original data (more than one write?)")
    c.want(c.undo_text() is None, "uboot_defaults wrote an undo file: %r" % c.undo_text())
    return k0, k1


def case_defaults_first_boot(c):
    k0, k1 = defaults_written(c, dict(SF_WANT, bootdelay="1"))
    hush_check(c, k1, k0)


def case_defaults_twice(c, mode="fast"):
    defaults_written(c, dict(SF_WANT, bootdelay="1"))
    r1 = c.raw()
    p = c.co("uboot_defaults", mode)
    c.want(p.returncode == 1 and p.stdout.strip().startswith("nothing (bootdelay=1 kept"), "second run rc %d %r" % (p.returncode, p.stdout))
    c.want(c.raw() == r1, "the second run changed the env file")


def defaults_kept(c, said, mode="fast"):
    r0 = c.raw()
    p = c.co("uboot_defaults", mode)
    c.want(p.returncode == 1 and p.stdout.strip().startswith("nothing (") and said in p.stdout, "rc %d %r (want rc 1 + %r)" % (
        p.returncode, p.stdout, said))
    c.want("3 s" not in p.stdout, "the malformed value's bytes reached the output: %r" % p.stdout)
    c.want(c.raw() == r0, "the env file changed")
    c.want(c.undo_text() is None, "an undo file was written")


def defaults_refused(c, must, bd="3", mode="fast"):
    r0 = c.raw()
    p = c.co("uboot_defaults", mode)
    c.want(p.returncode == 2 and "refused:" in p.stdout and must in p.stdout, "rc %d %r (want rc 2 + %r)" % (p.returncode, p.stdout, must))
    c.want(c.raw() == r0, "the env file changed")
    c.want(c.env()[0].get("bootdelay") == bd, "bootdelay %r" % c.env()[0].get("bootdelay"))
    c.want(c.undo_text() is None, "an undo file was written")


def case_defaults_write_fail(c, mode="fast"):
    r0 = c.raw()
    p = c.co("uboot_defaults", mode)
    c.want(p.returncode == 3 and p.stdout.strip().splitlines()[-1].startswith("failed:"), "rc %d %r" % (p.returncode, p.stdout))
    c.want(c.raw() == r0, "the env file changed after a failed write (partial state)")
    c.want(c.undo_text() is None, "an undo file was written")


def case_undo_bad_name(c):
    p = c.co("uboot_undo")
    c.want(p.returncode == 2 and "bootcmd" in p.stdout, "rc %d %r" % (p.returncode, p.stdout))


CASES = [
    ("state_json", {}, case_state_json),
    ("state_stock2_slot", {"name1": "MIPS OpenWrt Linux-3.10.108"}, case_state_stock2_slot),
    ("state_peterpon_slot", {"name1": "Peter-Pon r606 OpenWrt 6.12.94"}, case_state_peterpon_slot),
    ("state_utf8_name", {"name1": "Peter-Pon \u00e9 r606"}, case_state_utf8_name),
    ("state_erased_slot0", {"erased0": True}, case_state_erased_slot0),
    ("state_retired_slot1", {"envx": ["flash_bad=image1:3"]}, case_state_retired_slot1),
    ("refuse_valid_retired", {"envx": ["flash_bad=image1:3", "image1_is_valid=0"]},
     lambda c: refused(c, "image1_is_valid=1\n", 2, ["finding error valid_bad:1"])),
    ("switch_retired", {"envx": ["flash_bad=image0:5", "committed_image=1"]}, lambda c: case_switch(c, True)),
    ("switch_not_retired", {"envx": ["flash_bad=image1:5", "committed_image=1"]}, lambda c: case_switch(c, False)),
    ("switch_busy_map", {"envx": ["committed_image=1"]}, lambda c: case_switch_busy(c, "omng_flash_map.lock")),
    ("switch_busy_test", {"envx": ["committed_image=1"]}, lambda c: case_switch_busy(c, "omng_flash_test.lock")),
    ("set_one", {}, case_set_one),
    ("one_batch", {}, case_one_batch),
    ("undo_roundtrip", {}, case_undo_roundtrip),
    ("undo_multi", {}, case_undo_multi),
    ("nothing", {}, case_nothing),
    ("refuse_bootcmd", {}, lambda c: refused(c, "bootcmd=run x\n", 2, ["bootcmd"])),
    ("refuse_npassword", {}, lambda c: refused(c, "nPassword\n", 2, ["nPassword"], keep_var="nPassword")),
    ("refuse_sf_erase", {}, lambda c: refused(c, "flashargs=setenv bootargs console=ttyLTQ0,115200 ;sf erase 0 40000\n", 2,
                                               ["finding error script_template:flashargs"])),
    ("refuse_base", {}, lambda c: refused(c, "bootdelay=4\n", 2, ["base mismatch"], base="00000000")),
    ("refuse_mib_set", {}, lambda c: refused(c, "mib_file=x.ini\n", 2, ["may only be removed"])),
    ("refuse_bootdelay_delete", {}, lambda c: refused(c, "bootdelay\n", 2, ["may not be removed"])),
    ("refuse_mks_small", {}, lambda c: refused(c, "max_kernel_size=100000\n", 2,
                                                ["finding error mks_small:0", "finding error mks_small:1"])),
    ("set_mks_0x", {}, case_set_mks_0x),
    ("refuse_mks_0X", {}, lambda c: refused(c, "max_kernel_size=0X300000\n", 2, ["finding error mks_format"])),
    ("write_fail", {"fwcfg": "/dev/envfile 0x0 0x10000 0x10000\n/dev/envfile 0x0 0x10000 0x10000\n"}, case_write_fail),
    ("undo_refused_kept", {"undo": "# omng uboot_undo 1\nmax_kernel_size=100000\n"}, case_undo_refused_kept),
    ("undo_bad_name", {"undo": "bootcmd=run x\n"}, case_undo_bad_name),
    ("refuse_retry_without_std", {}, lambda c: refused(
        c, "boot_image1=%s\n" % (RUN(1, True) + ";" + RUN(1, True, "kernel%d_from_sf_std")), 2, ["finding error sf_fallback:1"])),
    ("sf_fast", {}, case_sf_fast),
    ("sf_fast_mks_0x", {"envx": ["max_kernel_size=0x400000"]}, case_sf_fast),
    ("sf_twice", {}, case_sf_twice),
    ("sf_fast_only", {}, case_sf_fast_only),
    ("sf_stock_back", {}, case_sf_stock_back),
    ("sf_keeps_page_undo", {"undo": "# omng uboot_undo 1\nbootdelay=3\n"}, case_sf_keeps_page_undo),
    ("sf_refuse_custom", {"envx": ["kernel0_from_sf=sf probe 0;sf read ${ram_addr} ${kernel0_offs} 300000"]},
     lambda c: sf_refused(c, ["fast"], "kernel0_from_sf")),
    ("sf_refuse_verify", {"envx": ["verify=n"]}, lambda c: sf_refused(c, ["fast"], "verify is off")),
    ("sf_refuse_usage", {}, lambda c: sf_refused(c, ["100"], "usage")),
    ("defaults_first_boot", {}, case_defaults_first_boot),
    ("defaults_bd_only", {"envx": FAST_ENV}, lambda c: defaults_written(c, {"bootdelay": "1"})),
    ("defaults_twice", {}, case_defaults_twice),
    ("defaults_kept_0", {"envx": FAST_ENV + ["bootdelay=0"]}, lambda c: defaults_kept(c, "bootdelay=0 kept")),
    ("defaults_kept_1", {"envx": FAST_ENV + ["bootdelay=1"]}, lambda c: defaults_kept(c, "bootdelay=1 kept")),
    ("defaults_kept_2", {"envx": FAST_ENV + ["bootdelay=2"]}, lambda c: defaults_kept(c, "bootdelay=2 kept")),
    ("defaults_kept_5", {"envx": FAST_ENV + ["bootdelay=5"]}, lambda c: defaults_kept(c, "bootdelay=5 kept")),
    ("defaults_kept_03", {"envx": FAST_ENV + ["bootdelay=03"]}, lambda c: defaults_kept(c, "bootdelay=03 kept")),
    ("defaults_kept_absent", {"envx": FAST_ENV + ["bootdelay="]}, lambda c: defaults_kept(c, "bootdelay unset")),
    ("defaults_kept_garbage", {"envx": FAST_ENV + ["bootdelay=3 s"]}, lambda c: defaults_kept(c, "bootdelay malformed")),
    ("defaults_bd5_stock_sf", {"envx": ["bootdelay=5"]}, lambda c: defaults_written(c, SF_WANT, "bootdelay=5 kept")),
    ("defaults_garbage_stock_sf", {"envx": ["bootdelay=3x"]}, lambda c: defaults_refused(c, "bootdelay_format", "3x")),
    ("defaults_refuse_custom", {"envx": ["kernel0_from_sf=sf probe 0;sf read ${ram_addr} ${kernel0_offs} 300000"]},
     lambda c: defaults_refused(c, "kernel0_from_sf")),
    ("defaults_refuse_verify", {"envx": ["verify=n"]}, lambda c: defaults_refused(c, "verify is off")),
    ("defaults_fast_only", {}, lambda c: defaults_written(c, {"kernel0_from_sf": FAST % 0, "kernel1_from_sf": FAST % 1,
                                                               "bootdelay": "1"}, mode="fast-only")),
    ("defaults_refuse_usage", {}, lambda c: defaults_refused(c, "usage", mode="")),
    ("defaults_write_fail", {"fwcfg": "/dev/envfile 0x0 0x10000 0x10000\n/dev/envfile 0x0 0x10000 0x10000\n"}, case_defaults_write_fail),
]


def main():
    ap = argparse.ArgumentParser()
    for k in ("co", "src", "work"):
        ap.add_argument("--" + k, required=True)
    ap.add_argument("--only", default="")
    ap.add_argument("--keep", action="store_true")
    a = ap.parse_args()
    a.work = os.path.abspath(a.work)
    if not re.search(r"/build/scratch/config_onu_uboot(_mut/[A-Za-z0-9_-]+/run)?$", a.work):
        print("uboot_e2e: refusing work dir %r" % a.work)
        return 2
    a.mkenv = os.path.join(a.src, "sandbox", "mkenv_ng.py")
    for f in (a.co, a.mkenv):
        if not os.path.isfile(f):
            print("uboot_e2e: BROKEN PROBE: missing %s" % f)
            return 2
    os.makedirs(a.work, exist_ok=True)
    fails = n = 0
    for name, sc, fn in CASES:
        if a.only and not re.search(a.only, name):
            continue
        n += 1
        R = os.path.join(a.work, "root")
        build_root(R, a, sc)
        c = Ctx(R)
        if c.env()[0] is None:
            print("uboot_e2e: BROKEN PROBE: the synthetic env does not parse")
            return 2
        try:
            fn(c)
        except RuntimeError as e:
            print("%-24s BROKEN %s" % (name, e))
            print("uboot_e2e: BROKEN PROBE")
            return 2
        except (ValueError, KeyError, TypeError) as e:
            c.why.append("exception %r" % e)
        v = "FAIL" if c.why else "PASS"
        fails += bool(c.why)
        print("%-24s %s %s" % (name, v, "; ".join(c.why)[:600]))
        if not a.keep:
            shutil.rmtree(R, ignore_errors=True)
    print("uboot_e2e: %d cases, %d FAIL" % (n, fails))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
