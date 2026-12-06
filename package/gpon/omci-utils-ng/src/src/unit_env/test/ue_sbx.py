#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""ue_sbx.py — `omng unit_env` end to end (W841, TASKS #639): the RELEASE omng (and the test-only cut build) run under qemu
(binfmt) in a user-namespace chroot per case — a file-backed synthetic redundant U-Boot env at /dev/envfile, /etc/config,
/etc/omci-ng, /etc/optic, a fake flash-health door (the chip's unique ID), the image's busybox as /bin/tar. Synthetic values
only (gen_vectors.make_goi: FAKE calibrations; invented serials, MACs, passwords) — never a unit's data (D12).

  ue_sbx.py --omng build/mips/omng --cut build/mips/unit_env_cut --root <image rootfs (busybox)> \\
            --status-check src/common/status_check.py [--sfp build/mips/sfp_i2c.sbx] --work <dir>

Cases (every name starts with "sbx:"; ue_mutate.py keys on them):
  snapshot      written with the chip line, compare-first (a second run leaves the file's inode and mtime), the chip line kept
                across runs, runtime variables left out, 0600, a damaged env -> rc 1
  writethrough  `omng config_onu reload` (its switchasc knob, after the owner changed gpon.onu.asc since the last reload — the
                intent record, W1410 UART; the verb left the shipped program with W908 F-F) changes asc0
                -> the snapshot follows (the chip line kept); a no-op run writes nothing
  plan          read-only (the whole tree byte-identical after), the document valid, no VALUE of either module in it
  same          the module's own archive after LCT / console / bootdelay / olt_type / anchor changes: all back in the env and the
                configuration; mib_file (W1189: no reader on this firmware) never written; the calibration files untouched; a
                second restore writes nothing (idempotent)
  other         a synthetic other module's archive (its calibration, tables, MACs, identity, credential record, undo file,
                fw_env.config in it): none of it installed — the module keeps its own — while its settings ARE applied;
                the report says so; Q4 default (identity kept) and asked (--identity, and the one-shot request file)
  old           an archive without a snapshot (an image before W841): configuration-sourced rows only
  damaged       an archive whose snapshot fails its checksum: treated as none, reported "damaged"
  conflict      the snapshot's olt_type / asc0 against the restored configuration: the env's value applied, reported;
                its mib_file (W1189: no reader) neither applied nor a conflict
  envsafe       the env's two copies disagree (U-Boot and fw_env would pick different ones): the files are restored, the env is
                NOT written, the report says why, rc 0
  errors        usage (rc 2), a missing / broken archive (rc 1, nothing changed)
  sysupgrade    the IMAGE's /sbin/sysupgrade with our /lib/upgrade/unit_env.sh: -l lists the snapshot, -b refreshes a stale one
                into the archive, -r FILE and -r - (stdin) run the restore through platform_restore_backup; without omng,
                sysupgrade's own tar
  uimenu        (W846, #639) the expert menu file follows the RESTORED gpon.ui.expert: installed from luci-app-gpon's template
                (whole file, 0644), removed in simple mode (also when the option is absent), LuCI's menu cache dropped, nothing
                done by a plan; without the template a stale file removed and "no_template" reported
  migrate       (W922, TASKS #657 D2 step 4) a restore runs THE migration table /usr/libexec/omci-ng/gpon_config_migrate once,
                after the restored files and the env are in place (a recording stub here — the table itself is
                `make test-config_onu-migrate`); a plan runs nothing; an image without the script restores as before
  zones         (W1005) an r669 backup (firewall4's stock zone lists, `option zone 'lan'` on lct) restored: the restore's
                `omng config_onu fw_zones` lists lct in zone lan and host in zone wan, lct keeps its address and loses its
                interface-side zone; a plan changes nothing (the rules: common/omng_fwzone.h; the image-level proof gate 2ku)
  cut           the restore of the other module's archive cut at EVERY step (exit 99), then run again: this module's own data
                intact at every cut, the env old or new, and the final state equal to one clean run
  own_cycle     (W876, the r660 spare procedure W852 §6 C) the module's own backup → port_scoping/scripts/foreign_archive.py →
                restore → the SHUTDOWN (K15config_onu stop: config_onu init against the running engine) → the boot's credential
                chain (--sfp: sfp_i2c's fake-EEPROM build -d yes, config_onu init, sfp_i2c -g) → the own backup restored, shut down,
                booted: the running engine holds what each restore wrote, the stop changes nothing a stop-less boot would not
                (a second box), the env EXACTLY as before the cycle (three units: the spare's shape with stock's unusable gateway —
                its removal the one declared difference —, a configured LOID + PLOAM password, a PLOAM password only the env
                holds), the report and its plain lines, a second restore writing nothing, `sfp_i2c -R image` / `-R bogus`
exit 0 all PASS · 1 a case FAILED · 2 BROKEN PROBE
"""
import argparse, hashlib, json, os, re, shutil, stat, struct, subprocess, sys, tarfile, zlib

sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "config_onu", "test"))
from gen_vectors import make_goi, members  # noqa: E402
import ident_test as ue_ident  # noqa: E402  (sfp_encode, a2_image: sfp_i2c's stored-image codec and layout)
from image_box import run_root  # noqa: E402  (W929: THE image box; on the path ident_test set: omci-utils-ng/tools)
sys.path.insert(0, HERE)
import ue_vectors  # noqa: E402

ENVSZ, C1, IMG = 0x10000, 0x40000, 0x80000
FAILS = []
CHECKS = [0]


def check(cond, name, detail=""):
    CHECKS[0] += 1
    if not cond:
        FAILS.append(name)
        print("FAIL %s %s" % (name, detail))
    return cond


# ---------------------------------------------------------------------------------------------------- the env file
def env_image(pairs, flags=(1, 0), second=None):
    def area(ps):
        d = b"".join(("%s=%s" % kv).encode("latin1") + b"\0" for kv in ps) + b"\0"
        assert len(d) <= ENVSZ - 5
        return d.ljust(ENVSZ - 5, b"\0")
    img = bytearray(b"\xff" * IMG)
    for i, (off, fl) in enumerate(((0, flags[0]), (C1, flags[1]))):
        d = area(second if (second is not None and i == 1) else pairs)
        img[off:off + ENVSZ] = struct.pack(">I", zlib.crc32(d) & 0xffffffff) + bytes([fl]) + d
    return bytes(img)


def env_read(path, scheme="inc"):
    """the copy the readers select -> (dict, raw area). scheme "bool" (NOR, the units): U-Boot 2011.12's rule, and fw_env's
    boolean rule must agree (else None); "inc" (a regular file: uenv / fw_env use the INCREMENTAL counter there — what the
    release omng does with the chroot's /dev/envfile): the newer counter, 255 -> 0 wrapping"""
    b = open(path, "rb").read()
    cps = []
    for off in (0, C1):
        im = b[off:off + ENVSZ]
        cps.append((zlib.crc32(im[5:]) & 0xffffffff == struct.unpack(">I", im[:4])[0], im[4], im[5:]))
    (c0, f0, d0), (c1, f1, d1) = cps
    if c0 and c1 and scheme == "inc":
        sel = 1 if (f0 == 255 and f1 == 0) else 0 if ((f1 == 255 and f0 == 0) or f0 >= f1) else 1
    elif c0 and c1:
        ub = 0 if (f0, f1) == (1, 0) else 1
        fw = 0 if (f0 == 1 and f1 == 0) else 1 if (f0 == 0 and f1 == 1) else 0
        if ub != fw and d0 != d1:
            return None, None
        sel = ub
    elif c0 or c1:
        sel = 0 if c0 else 1
    else:
        return None, None
    d = cps[sel][2]
    kv = {}
    for e in d.split(b"\0\0")[0].split(b"\0"):
        k, _, v = e.decode("latin1").partition("=")
        if k and k not in kv:
            kv[k] = v
    return kv, d


# ---------------------------------------------------------------------------------------------------- the modules
def uci_member(seed, name="etc/config/goi_config"):
    for n, data in members(seed):
        if n == name:
            return data if isinstance(data, bytes) else data.encode()
    raise SystemExit("BROKEN PROBE: no member %s" % name)


NPW = lambda s: " ".join("0x%02x" % ord(c) for c in s)   # noqa: E731  (sfp_i2c's token form)

UNITS = {
    "A": dict(seed=1, uid="0a0a0a0a0a0a0a0a0a0a0a0a0a0a0a0a", gserial="fakea0000001", mac="02:00:00:00:a0:00",
              lctmac="02:00:00:00:a2:00", serial="FAKEA0000001", npw=NPW("AAAAAAAAAA"), loid=None),
    "B": dict(seed=2, uid="0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b", gserial="fakeb0000002", mac="02:00:00:00:b0:00",
              lctmac="02:00:00:00:b2:00", serial="FAKEB0000002", npw=NPW("BBBBBBBBBB"), loid="FAKELOIDB0001"),
}
FLASHARGS = "setenv bootargs console=ttyLTQ0,115200 rootfstype=squashfs,jffs2 maxvpes=1 maxtcs=1"
ADDMISC = ("setenv bootargs ${bootargs} ethaddr=${ethaddr} machtype=${machtype} vpe1_load_addr=0x83f00000 vpe1_mem=1M mem=63M "
           "${mtdparts}")


def unit_env(u, **over):
    U = UNITS[u]
    pairs = [("ver", "U-Boot 2011.12-lantiq-gpon-1.2.24"), ("bootdelay", "3"), ("baudrate", "115200"),
             ("flashargs", FLASHARGS), ("addmisc", ADDMISC), ("committed_image", "0"), ("image0_is_valid", "1"),
             ("image1_is_valid", "1"), ("max_kernel_size", "210000"), ("ethaddr", U["mac"]), ("ipaddr", "192.168.1.1"),
             ("netmask", "255.255.255.0"), ("asc0", "1"), ("goi_config", make_goi(U["seed"])), ("gSerial", U["gserial"]),
             ("nSerial", U["serial"]), ("nPassword", U["npw"]), ("sfp_a0_low_128", "FAKEA0BLOCK" + u * 20),
             ("reboottry", "0"), ("rebootcause", "3")]
    if U["loid"]:
        pairs.append(("omci_loid", U["loid"]))
    d = dict(pairs)
    for k, v in over.items():
        if v is None:
            d.pop(k, None)
        else:
            d[k] = v
    return list(d.items())


def network_text(u, ip="192.168.1.1", mask="255.255.255.0", gw=None):
    U = UNITS[u]
    g = "\toption gateway '%s'\n" % gw if gw else ""
    return ("\nconfig interface 'lct'\n\toption device 'lct0'\n\toption ifname 'lct0'\n\toption proto 'static'\n"
            "\toption ipaddr '%s'\n\toption netmask '%s'\n%s\toption macaddr '%s'\n\toption zone 'lan'\n\n"
            "config interface 'host'\n\toption device 'host'\n\toption proto 'dhcp'\n\toption macaddr '%s'\n\n"
            "config device\n\toption name 'lct0'\n\toption macaddr '%s'\n\n"
            "config device\n\toption name 'host'\n\toption macaddr '%s'\n" % (ip, mask, g, U["lctmac"], U["mac"], U["lctmac"],
                                                                         U["mac"]))


def gpon_text(u, extra="", goi_import=False):
    U = UNITS[u]
    imp = ("\nconfig gpon 'goi'\n\toption overwrite '1'\n\toption goivalue '%s'\n" % make_goi(U["seed"])) if goi_import else ""
    return ("\nconfig gpon 'onu'\n\toption nSerial '%s'\n\toption uni_type 'veip%s'\n%s\n"
            "config gpon 'ploam'\n\toption nPassword '0x30 0x30 0x30 0x30 0x30 0x30 0x30 0x30 0x30 0x30'\n\n"
            "config gpon 'default'\n\toption olt_type '0'\n%s" % (U["serial"], u, extra, imp))


class Box:
    def __init__(self, a, name):
        self.a, self.R = a, os.path.join(a.work, name)

    def build(self, u, env=None, network=None, gpon=None, envimg=None, addip=False):
        R = self.R
        if os.path.lexists(R):
            shutil.rmtree(R)
        for d in ("etc/config", "etc/omci-ng", "etc/optic", "dev", "proc", "tmp", "var/lock", "var/run/omci-ng", "bin",
                  "usr/sbin", "usr/libexec/omci-ng", "sys/kernel/debug/spi-falcon/flash_health"):
            os.makedirs(os.path.join(R, d))
        os.chmod(os.path.join(R, "tmp"), 0o1777)
        open(os.path.join(R, "dev/null"), "w").close()
        # a boot of a slot whose boot_imageN runs addip hands the env's address as ip= (lct.sh takes it); the others do not
        self.put("proc/cmdline", "console=ttyLTQ0,115200 rootfstype=squashfs,jffs2%s ethaddr=%s\n"
                 % (" ip=192.168.1.10::192.168.1.254:255.255.255.0::host:none" if addip else "", UNITS[u]["mac"]))
        open(os.path.join(R, "proc/mtd"), "w").write(
            'dev:    size   erasesize  name\nmtd0: 00040000 00010000 "uboot"\nmtd1: 00080000 00010000 "uboot_env"\n')
        self.put("etc/fw_env.config", "/dev/envfile 0x0 0x10000 0x10000\n/dev/envfile 0x40000 0x10000 0x10000\n")
        open(os.path.join(R, "dev/envfile"), "wb").write(envimg or env_image(env or unit_env(u)))
        self.put("sys/kernel/debug/spi-falcon/flash_health/unique_id", UNITS[u]["uid"] + "\n")
        self.put("etc/peterpon_release", 'PETERPON_NAME="Peter-Pon"\nPETERPON_REVISION="rSBX"\n')
        self.put("etc/config/network", network or network_text(u))
        self.put("etc/config/gpon", gpon or gpon_text(u))
        seed = UNITS[u]["seed"]
        for n, data in members(seed):
            self.put(n, data)
        self.put("etc/optic/.goi_recovered", "")
        self.put("etc/omci-ng/cred_change.state", "FAKE-CRED-RECORD-" + u + "\n", 0o600)
        self.put("etc/omci-ng/sfp_a0_original", "sfp_a0_original 1\nFAKEA0ORIG" + u + "\n")
        # files that travel: a user rules file (0600 in the archive), a link to it, the per-OLT memory, the EEPROM options
        self.put("etc/omci-ng/rules.d/50-user.rules", "# user rules of " + u + "\n", 0o600)
        os.symlink("50-user.rules", os.path.join(R, "etc/omci-ng/rules.d/latest.rules"))
        self.put("etc/omci-ng/olt_memory.json", '{"module":"%s"}\n' % u, 0o600)
        self.put("etc/config/sfp_eeprom", "\nconfig sfp_eeprom 'default'\n\toption eeprom '1'\n\toption a0_vendor_pn 'PN%s'\n" % u,
                 0o640)
        shutil.copy(self.a.omng, os.path.join(R, "usr/sbin/omng"))
        shutil.copy(self.a.cut, os.path.join(R, "usr/sbin/unit_env_cut"))
        shutil.copy(os.path.join(self.a.root, "bin/busybox"), os.path.join(R, "bin/busybox"))
        for b in ("tar", "sh"):
            os.symlink("busybox", os.path.join(R, "bin", b))
        os.symlink("omng", os.path.join(R, "usr/sbin/config_onu"))
        return self

    def put(self, rel, data, mode=None):
        p = os.path.join(self.R, rel)
        os.makedirs(os.path.dirname(p), exist_ok=True)
        open(p, "wb" if isinstance(data, bytes) else "w").write(data)
        if mode is not None:
            os.chmod(p, mode)

    def get(self, rel):
        p = os.path.join(self.R, rel)
        return open(p, "rb").read() if os.path.lexists(p) else None

    def run(self, *argv, env=None, prog="/usr/sbin/omng"):
        e = {"PATH": "/usr/sbin:/usr/bin:/sbin:/bin", "QEMU_CPU": os.environ.get("QEMU_CPU", "34Kf")}
        if env:
            e.update(env)
        p = run_root(self.R, [prog] + list(argv), kill_after=120, env=e, host_devs=(), text=False)
        return p.returncode, p.stdout.decode("latin1"), p.stderr.decode("latin1")

    def env(self, scheme="inc"):
        return env_read(os.path.join(self.R, "dev/envfile"), scheme)[0]

    def envraw(self):
        return open(os.path.join(self.R, "dev/envfile"), "rb").read()

    def uci(self, pkg):
        """{sec.opt: value} of a UCI file, by a small independent parser (named + anonymous by type/name)"""
        t = self.get("etc/config/" + pkg)
        out, sec, n = {}, None, {}
        for line in (t or b"").decode().splitlines():
            w = line.strip().split(None, 2)
            if not w:
                continue
            if w[0] == "config":
                typ = w[1].strip("'\"")
                if len(w) > 2:
                    sec = w[2].strip("'\"")
                else:
                    n[typ] = n.get(typ, -1) + 1
                    sec = "@%s[%d]" % (typ, n[typ])
            elif w[0] == "option" and sec:
                out["%s.%s" % (sec, w[1].strip("'\""))] = w[2].strip("'\"") if len(w) > 2 else ""
        return out

    def tree(self, skip=("tmp", "proc", "sys", "usr", "bin", "opt", "var", ".qemu")):   # (.qemu: the image box's mount point)
        h = {}
        for dp, dn, fn in os.walk(self.R):
            rel = os.path.relpath(dp, self.R)
            if rel.split(os.sep)[0] in skip:
                continue
            for f in fn:
                p = os.path.join(dp, f)
                st = os.lstat(p)
                h[os.path.join(rel, f)] = (hashlib.sha256(open(p, "rb").read() if stat.S_ISREG(st.st_mode)
                                                          else os.readlink(p).encode()).hexdigest(), st.st_ino, st.st_mtime_ns)
        return h

    def archive(self, out, members_=None, drop=(), patch=None):
        """a sysupgrade -b style archive (relative member names, files only) of this box's /etc"""
        names = members_ or [r for r in sorted(self.tree()) if r.startswith("etc/") and r != "etc/peterpon_release"]
        with tarfile.open(out, "w:gz") as t:
            for r in names:
                if r in drop:
                    continue
                p = os.path.join(self.R, r)
                ti = tarfile.TarInfo(r)
                ti.mtime = 1700000000
                if os.path.islink(p):
                    ti.type, ti.linkname, ti.mode = tarfile.SYMTYPE, os.readlink(p), 0o777
                    t.addfile(ti)
                    continue
                data = self.get(r)
                if patch and r in patch:
                    data = patch[r](data)
                ti.size, ti.mode = len(data), stat.S_IMODE(os.stat(p).st_mode)
                import io
                t.addfile(ti, io.BytesIO(data))
        return out


def values_of(*units):
    vals = set()
    for u in units:
        for k, v in unit_env(u):
            if len(v) >= 6 and k not in ("ver", "flashargs", "addmisc", "bootdelay", "max_kernel_size"):
                vals.add(v)
                if k == "goi_config":
                    vals.add(v[30:60])
        vals.add(UNITS[u]["uid"])
    return vals


def no_values(text, units, name):
    leaks = [v[:24] for v in values_of(*units) if v in text]
    return check(not leaks, name, "values in the output: %s" % leaks)


def validate(a, doc_text, tool, name):
    p = os.path.join(a.work, "doc.json")
    open(p, "w").write(doc_text)
    # canaries: credentials and identifiers planted in the inputs (both modules' serials, the LOID, the PLOAM password, the chip
    # IDs) — none may appear anywhere in a unit_env document (it names variables, never their values)
    can = []
    for u in UNITS.values():
        can += ["--canary", u["serial"], "--canary", u["uid"], "--canary", u["gserial"]]
    can += ["--canary", UNITS["B"]["loid"], "--canary", "BBBBBBBBBB"]
    r = subprocess.run([sys.executable, a.status_check, "--tool", tool] + can + [p], stdout=subprocess.PIPE,
                       stderr=subprocess.STDOUT)
    return check(r.returncode == 0, name, r.stdout.decode()[-600:])


def report(box):
    """the restore report's section, None when there is none (or the file is not a unit_env document)"""
    t = box.get("etc/omci-ng/restore_report.json")
    try:
        return json.loads(t)["unit_env"] if t else None
    except (ValueError, KeyError, TypeError):
        return None


def link_of(p):
    return os.readlink(p) if os.path.islink(p) else None


def row(rep, name):
    for r in rep["env"]:
        if r["name"] == name:
            return r
    return None


# ---------------------------------------------------------------------------------------------------- cases
def case_snapshot(a):
    b = Box(a, "snap").build("A")
    rc, out, err = b.run("unit_env", "snapshot")
    check(rc == 0 and "written" in out, "sbx:snapshot.rc", out + err)
    s = b.get("etc/omci-ng/unit_env.snapshot")
    check(s is not None and s.startswith(b"# omng unit_env snapshot 1\n# image rSBX\n# chip 128 "), "sbx:snapshot.header",
          (s or b"")[:80])
    st = os.stat(os.path.join(b.R, "etc/omci-ng/unit_env.snapshot"))
    check(stat.S_IMODE(st.st_mode) == 0o600, "sbx:snapshot.mode", oct(st.st_mode))
    check(b"\nreboottry " not in s and b"\nrebootcause " not in s, "sbx:snapshot.no_runtime")
    check(("\ngoi_config %s\n" % make_goi(1)).encode() in s, "sbx:snapshot.calibration")
    chip = [l for l in s.split(b"\n") if l.startswith(b"# chip ")][0]
    # the hash is sha256(salt || the ID's bytes): recomputed here
    _, _, bits, salt, hsh = chip.decode().split()
    want = hashlib.sha256(bytes.fromhex(salt) + bytes.fromhex(UNITS["A"]["uid"])).hexdigest()
    check(bits == "128" and hsh == want, "sbx:snapshot.chip_hash")
    check(UNITS["A"]["uid"].encode() not in s, "sbx:snapshot.no_raw_id")
    rc, out, _ = b.run("unit_env", "snapshot")
    st2 = os.stat(os.path.join(b.R, "etc/omci-ng/unit_env.snapshot"))
    check(rc == 0 and "unchanged" in out and (st2.st_ino, st2.st_mtime_ns) == (st.st_ino, st.st_mtime_ns),
          "sbx:snapshot.compare_first", out)
    # an env change -> a new text, the SAME chip line (no new salt for the same chip)
    open(os.path.join(b.R, "dev/envfile"), "wb").write(env_image(unit_env("A", bootdelay="4")))
    rc, out, _ = b.run("unit_env", "snapshot")
    s2 = b.get("etc/omci-ng/unit_env.snapshot")
    check(rc == 0 and b"\nbootdelay 4\n" in s2 and chip in s2, "sbx:snapshot.chip_kept", out)
    # another chip under the same file: a new salt and hash
    b.put("sys/kernel/debug/spi-falcon/flash_health/unique_id", UNITS["B"]["uid"] + "\n")
    b.run("unit_env", "snapshot")
    s3 = b.get("etc/omci-ng/unit_env.snapshot")
    check(chip not in s3, "sbx:snapshot.chip_rehashed")
    # no door: written without a fresh fingerprint, the file's line kept
    os.unlink(os.path.join(b.R, "sys/kernel/debug/spi-falcon/flash_health/unique_id"))
    open(os.path.join(b.R, "dev/envfile"), "wb").write(env_image(unit_env("A", bootdelay="6")))
    rc, out, _ = b.run("unit_env", "snapshot")
    s4 = b.get("etc/omci-ng/unit_env.snapshot")
    chip3 = [l for l in s3.split(b"\n") if l.startswith(b"# chip ")][0]
    check(rc == 0 and chip3 in s4 and b"\nbootdelay 6\n" in s4, "sbx:snapshot.no_door_keeps_line", out)
    # an unreadable env: rc 1, the file untouched
    open(os.path.join(b.R, "dev/envfile"), "wb").write(b"\xff" * IMG)
    rc, out, _ = b.run("unit_env", "snapshot")
    check(rc == 1 and b.get("etc/omci-ng/unit_env.snapshot") == s4, "sbx:snapshot.env_unreadable", "rc=%d" % rc)
    rc, _, _ = b.run("unit_env", "snapshot", "--json")
    check(rc == 2, "sbx:snapshot.usage")


def case_writethrough(a):
    # W1410 UART: a Save & Apply switches the console only on the owner's CHANGE of gpon.onu.asc (config_onu's intent record) —
    # a first reload records the console off, then the owner ticks it
    b = Box(a, "wt").build("A", gpon=gpon_text("A"))
    b.run("config_onu", "reload")
    b.run("unit_env", "snapshot")
    s0 = b.get("etc/omci-ng/unit_env.snapshot")
    chip = [l for l in s0.split(b"\n") if l.startswith(b"# chip ")][0]
    b.put("etc/config/gpon", gpon_text("A", "\toption asc '1'\n"))
    rc, out, err = b.run("config_onu", "reload")
    e = b.env()
    s1 = b.get("etc/omci-ng/unit_env.snapshot")
    check(e and e.get("asc0") == "0", "sbx:writethrough.env_written", "rc=%d %s %s" % (rc, out, err))
    check(b"\nasc0 0\n" in s1 and chip in s1, "sbx:writethrough.follows", s1[:300])
    st = os.stat(os.path.join(b.R, "etc/omci-ng/unit_env.snapshot"))
    b.run("config_onu", "reload")                       # nothing to write: the snapshot is not rewritten either
    st2 = os.stat(os.path.join(b.R, "etc/omci-ng/unit_env.snapshot"))
    check((st.st_ino, st.st_mtime_ns) == (st2.st_ino, st2.st_mtime_ns), "sbx:writethrough.noop")
    # no snapshot yet: the first write creates one (without a chip line until `unit_env snapshot` runs)
    os.unlink(os.path.join(b.R, "etc/omci-ng/unit_env.snapshot"))
    b.put("etc/config/gpon", gpon_text("A", "\toption asc '0'\n"))
    b.run("config_onu", "reload")
    s2 = b.get("etc/omci-ng/unit_env.snapshot")
    check(s2 is not None and b"\n# chip none\n" in s2 and b"\nasc0 1\n" in s2, "sbx:writethrough.creates", (s2 or b"")[:200])


def make_archive_of(a, u, mutate_env=None, name=None, drop=(), patch=None, extra_network=None, goi_import=False, gpon_extra="",
                    gpon=None):
    """unit u's backup, made the way the image makes one: its snapshot refreshed, then /etc packed"""
    if gpon is None and (goi_import or gpon_extra):
        gpon = gpon_text(u, gpon_extra, goi_import=goi_import)
    b = Box(a, "src_" + (name or u)).build(u, env=mutate_env, network=extra_network, gpon=gpon)
    rc, out, err = b.run("unit_env", "snapshot")
    if rc != 0:
        raise SystemExit("BROKEN PROBE: the source box's snapshot failed: %s %s" % (out, err))
    if u == "B":           # what a -o (overlay) archive or a careless one also carries
        b.put("etc/omci-ng/uboot_undo", "# omng uboot_undo 1\ncommitted_image=1\n", 0o600)
        b.put("etc/omci-ng/restore_report.json", "{}\n")
        b.put("etc/fw_env.config", "/dev/mtd9 0x0 0x10000 0x10000\n")
        b.put("etc/config/ubootenv", "config ubootenv\n\toption dev '/dev/mtd9'\n")
        b.put("etc/omci-ng/ploam_emergency_stop_state", "1\n")   # TASKS #632 (b): B's OLT had stopped B (O7)
    return b, b.archive(os.path.join(a.work, "arch_%s.tgz" % (name or u)), drop=drop, patch=patch)


def restore(box, arch, *extra, prog="/usr/sbin/omng", env=None):
    shutil.copy(arch, os.path.join(box.R, "tmp/backup.tar.gz"))
    args = ["unit_env", "restore", "--archive", "/tmp/backup.tar.gz"] + list(extra)
    if prog != "/usr/sbin/omng":
        args = args[1:]
    return box.run(*args, prog=prog, env=env)


def case_plan(a):
    _, arch = make_archive_of(a, "B")
    b = Box(a, "plan").build("A")
    b.run("unit_env", "snapshot")
    shutil.copy(arch, os.path.join(b.R, "tmp/backup.tar.gz"))
    before = b.tree()
    rc, out, err = b.run("unit_env", "plan", "--archive", "/tmp/backup.tar.gz", "--json")
    check(rc == 0, "sbx:plan.rc", out[-300:] + err[-300:])
    check(b.tree() == before, "sbx:plan.read_only")
    check(not [x for x in os.listdir(os.path.join(b.R, "tmp")) if x.startswith("unit_env.")], "sbx:plan.no_tmp_left")
    validate(a, out, "unit_env", "sbx:plan.schema")
    no_values(out, ("A", "B"), "sbx:plan.no_values")
    d = json.loads(out)["unit_env"]
    check(d["verb"] == "plan" and d["result"] == "planned" and not d["unit"]["same"], "sbx:plan.content", str(d)[:300])
    rc, txt, _ = b.run("unit_env", "plan", "--archive", "/tmp/backup.tar.gz")
    check(rc == 0 and "another one" in txt, "sbx:plan.text", txt[:300])
    no_values(txt, ("A", "B"), "sbx:plan.text_no_values")
    rc, inv, _ = b.run("unit_env", "plan", "--json")
    check(rc == 0, "sbx:plan.inventory_rc")
    validate(a, inv, "unit_env_vars", "sbx:plan.inventory_schema")
    no_values(inv, ("A",), "sbx:plan.inventory_no_values")
    names = {v["name"]: v for v in json.loads(inv)["unit_env_vars"]["vars"]}
    check(names.get("goi_config", {}).get("other_module") == "never" and names.get("reboottry", {}).get("in_snapshot") is False,
          "sbx:plan.inventory_content")
    # Q4 (W848): another module's identity is what its archive's configuration says, at the next start
    check(names.get("nSerial", {}).get("other_module") == "from_backup" and
          names.get("nPassword", {}).get("other_module") == "from_backup", "sbx:plan.inventory_identity_q4",
          str({k: names.get(k) for k in ("nSerial", "nPassword")}))


def case_same(a):
    src, arch = make_archive_of(a, "A", name="A_same")
    # the module after the backup: another LCT address (configuration AND env), console on, bootdelay, an env-only override,
    # a version anchor, a gateway
    env = unit_env("A", ipaddr="192.168.1.77", netmask="255.255.0.0", gatewayip="192.168.1.254", asc0="0", bootdelay="1",
                   olt_type="2", mib_file="data/later.ini", nOntVersion="LATERVER")
    b = Box(a, "same").build("A", env=env, network=network_text("A", ip="192.168.1.77", mask="255.255.0.0", gw="192.168.1.254"),
                             addip=True)
    goi_before = b.get("etc/config/goi_config"), b.get("etc/optic/goi_table_vapd_bd.csv")
    rc, out, err = restore(b, arch, "--json")
    check(rc == 0, "sbx:same.rc", out[-400:] + err[-400:])
    validate(a, out, "unit_env", "sbx:same.schema")
    no_values(out, ("A",), "sbx:same.no_values")
    e = b.env()
    check(e.get("ipaddr") == "192.168.1.1" and e.get("netmask") == "255.255.255.0" and "gatewayip" not in e,
          "sbx:same.lct_env", str({k: e.get(k) for k in ("ipaddr", "netmask", "gatewayip")}))
    n = b.uci("network")
    check(n.get("lct.ipaddr") == "192.168.1.1" and "lct.gateway" not in n, "sbx:same.lct_config")
    check(e.get("asc0") == "1", "sbx:same.console", e.get("asc0"))
    check(e.get("bootdelay") == "3", "sbx:same.bootdelay")
    check("olt_type" not in e and "nOntVersion" not in e, "sbx:same.env_only_settings")
    # W1189 (§2 G5): no reader on this firmware — a restore never writes it, whatever the snapshot says
    check(e.get("mib_file") == "data/later.ini", "sbx:same.no_reader_untouched", str(e.get("mib_file")))
    check(e.get("goi_config") == make_goi(1) and e.get("nSerial") == UNITS["A"]["serial"] and e.get("ethaddr") == UNITS["A"]["mac"],
          "sbx:same.own_kept")
    check(e.get("committed_image") == "0" and e.get("max_kernel_size") == "210000", "sbx:same.boot_untouched")
    check((b.get("etc/config/goi_config"), b.get("etc/optic/goi_table_vapd_bd.csv")) == goi_before, "sbx:same.calibration_files")
    r = report(b)
    check(r and r["unit"]["same"] and r["unit"]["calibration"] == "match" and r["unit"]["chip"] == "match" and
          r["result"] == "ok" and r["env_write"]["written"], "sbx:same.report", str(r)[:400])
    s = b.get("etc/omci-ng/unit_env.snapshot")
    check(s and b"\nipaddr 192.168.1.1\n" in s and b"olt_type" not in s, "sbx:same.snapshot_refreshed")
    raw = b.envraw()
    rc, out, _ = restore(b, arch, "--json")
    d = json.loads(out)["unit_env"] if rc == 0 else {}
    check(rc == 0 and b.envraw() == raw and not d["env_write"]["written"] and d["env_write"]["changes"] == 0,
          "sbx:same.idempotent", str(d.get("env_write")))
    # a slot WITHOUT addip: the configuration's address is what it runs on; the env's (the other slot's) is put back as the
    # snapshot had it — never the configuration's (the source's env said .1 here, the env now .66)
    b2 = Box(a, "same_noaddip").build("A", env=unit_env("A", ipaddr="192.168.1.66"),
                                      network=network_text("A", ip="192.168.1.77"))
    rc, out, _ = restore(b2, arch, "--json")
    e2 = b2.env()
    check(rc == 0 and e2.get("ipaddr") == "192.168.1.1" and b2.uci("network").get("lct.ipaddr") == "192.168.1.1",
          "sbx:same.noaddip_from_snapshot", str(e2.get("ipaddr")))
    b3 = Box(a, "same_noaddip2").build("A", env=unit_env("A", ipaddr="192.168.1.66"))
    _, arch_ip10 = make_archive_of(a, "A", name="A_ip10", mutate_env=unit_env("A", ipaddr="192.168.1.10"))
    rc, out, _ = restore(b3, arch_ip10, "--json")
    check(rc == 0 and b3.env().get("ipaddr") == "192.168.1.10" and b3.uci("network").get("lct.ipaddr") == "192.168.1.1",
          "sbx:same.noaddip_env_not_config", str(b3.env().get("ipaddr")))


def other_expectations(a, b, tag, ident):
    e = b.env()
    A, B = UNITS["A"], UNITS["B"]
    check(e.get("goi_config") == make_goi(1) and e.get("gSerial") == A["gserial"] and e.get("ethaddr") == A["mac"] and
          e.get("sfp_a0_low_128", "").endswith("A" * 20), "sbx:%s.factory_kept" % tag)
    check(e.get("nSerial") == A["serial"] and e.get("nPassword") == A["npw"] and "omci_loid" not in e,
          "sbx:%s.env_identity_kept" % tag)
    check(e.get("olt_type") == "2" and e.get("asc0") == "0" and e.get("bootdelay") == "7" and "mib_file" not in e,
          "sbx:%s.settings_applied" % tag, str({k: e.get(k) for k in ("olt_type", "mib_file", "asc0", "bootdelay")}))
    check(e.get("committed_image") == "0" and e.get("image1_is_valid") == "1", "sbx:%s.boot_untouched" % tag)
    check(b.get("etc/config/goi_config") == uci_member(1), "sbx:%s.calibration_file" % tag)
    check(b.get("etc/optic/goi_table_vapd_bd.csv") == uci_member(1, "etc/optic/goi_table_vapd_bd.csv") and
          b.get("etc/optic/.goi_recovered") == b"", "sbx:%s.calibration_tables" % tag)
    check(b.get("etc/omci-ng/cred_change.state") == b"FAKE-CRED-RECORD-A\n" and b.get("etc/omci-ng/uboot_undo") is None and
          b.get("etc/omci-ng/sfp_a0_original").endswith(b"A\n"), "sbx:%s.records_kept" % tag)
    # TASKS #632 (b): the O7 latch is the module's own — another module's stop never comes with its backup
    check(b.get("etc/omci-ng/ploam_emergency_stop_state") is None, "sbx:%s.o7_latch_not_taken" % tag)
    check(b.get("etc/fw_env.config").startswith(b"/dev/envfile") and b.get("etc/config/ubootenv") is None,
          "sbx:%s.fw_env_kept" % tag)
    n = b.uci("network")
    check(n.get("lct.macaddr") == A["lctmac"] and n.get("host.macaddr") == A["mac"] and
          n.get("@device[0].macaddr") == A["lctmac"] and n.get("@device[1].macaddr") == A["mac"], "sbx:%s.macs_kept" % tag, str(n))
    check(n.get("lct.ipaddr") == "192.168.1.5", "sbx:%s.network_applied" % tag)
    g = b.uci("gpon")
    check(g.get("onu.uni_type") == "veipB", "sbx:%s.gpon_applied" % tag)
    # the archive's STAGED calibration import never travels (config_onu's update would write it into this module's env)
    check("goi.goivalue" not in g and "goi.overwrite" not in g and b"goivalue" not in (b.get("etc/config/gpon") or b""),
          "sbx:%s.import_dropped" % tag)
    rp = os.path.join(b.R, "etc/omci-ng/rules.d/50-user.rules")
    check(b.get("etc/omci-ng/rules.d/50-user.rules") == b"# user rules of B\n" and stat.S_IMODE(os.stat(rp).st_mode) == 0o600 and
          link_of(os.path.join(b.R, "etc/omci-ng/rules.d/latest.rules")) == "50-user.rules" and
          b.get("etc/omci-ng/olt_memory.json") == b'{"module":"B"}\n' and b.uci("sfp_eeprom").get("default.a0_vendor_pn") == "PNB" and
          stat.S_IMODE(os.stat(os.path.join(b.R, "etc/config/sfp_eeprom")).st_mode) == 0o640,
          "sbx:%s.travelling_files" % tag)
    check(stat.S_IMODE(os.stat(os.path.join(b.R, "etc/omci-ng")).st_mode) == b.mode_before, "sbx:%s.dir_mode_kept" % tag)
    # Q4 (W848): ANOTHER module's GPON identity is restored, always: the archive's configuration (ident = what it held there)
    # with the credentials its module held only in the env copied in; the env itself keeps this module's (env_identity_kept)
    want = {"onu.nSerial": B["serial"], "onu.omci_loid": B["loid"], "onu.ploam_password": "BBBBBBBBBB",
            "onu.ploam_password_fmt": "text"}
    want.update(ident)
    check(all(g.get(k) == v for k, v in want.items()), "sbx:%s.identity_restored" % tag,
          str({k: v for k, v in g.items() if k.startswith("onu.")}))
    r = report(b)
    check(r and not r["unit"]["same"] and r["unit"]["calibration"] == "differ" and r["unit"]["chip"] == "differ",
          "sbx:%s.report_unit" % tag, str(r and r["unit"]))
    check(r and set(r["files"]["kept_own"]) >= {"/etc/config/goi_config", "/etc/optic", "/etc/omci-ng/cred_change.state",
                                                "/etc/omci-ng/uboot_undo", "/etc/fw_env.config"}, "sbx:%s.report_kept" % tag)
    check(r and "network.lct.macaddr" in r["files"]["edited"] and "gpon.goi.goivalue" in r["files"]["edited"],
          "sbx:%s.report_edited" % tag)
    check(r and r["identity"] == {"restored": True, "refused": None}, "sbx:%s.report_identity" % tag, str(r and r.get("identity")))
    s = b.get("etc/omci-ng/unit_env.snapshot")
    want = hashlib.sha256  # the snapshot describes THIS module: its calibration and its chip
    check(s and ("\ngoi_config %s\n" % make_goi(1)).encode() in s and ("\ngSerial %s\n" % A["gserial"]).encode() in s,
          "sbx:%s.snapshot_is_this_module" % tag)
    del want


def case_other(a):
    net_b = network_text("B", ip="192.168.1.5")
    envb = unit_env("B", mib_file="data/b.ini", asc0="0", bootdelay="7", olt_type="2")
    # other: B's LOID and PLOAM password live only in its env (the snapshot); other_cfg: B's configuration holds its own
    # (which the restore installs as they are — the env copies never override them)
    cfg = "\toption omci_loid 'CFGLOIDB0002'\n\toption ploam_password 'B2B2B2B2B2'\n\toption ploam_password_fmt 'text'\n"
    for tag, extra, ident in (("other", "", {}),
                              ("other_cfg", cfg, {"onu.omci_loid": "CFGLOIDB0002", "onu.ploam_password": "B2B2B2B2B2"})):
        _, arch = make_archive_of(a, "B", name="B_" + tag, mutate_env=envb, extra_network=net_b, goi_import=True,
                                  gpon_extra=extra)
        b = Box(a, tag).build("A")
        b.run("unit_env", "snapshot")
        os.chmod(os.path.join(b.R, "etc/omci-ng"), 0o751)      # a mode no archive entry carries: it must stay
        b.mode_before = 0o751
        rc, out, err = restore(b, arch, "--json")
        check(rc == 0, "sbx:%s.rc" % tag, out[-300:] + err[-300:])
        validate(a, out, "unit_env", "sbx:%s.schema" % tag)
        no_values(out, ("A", "B"), "sbx:%s.no_values" % tag)
        other_expectations(a, b, tag, ident)
        # no collision notice anywhere (Q4: the user's choice) — the text output and the log line
        rc, txt, _ = restore(b, arch)
        check(rc == 0 and "GPON identity: the backup's" in txt and "fibre" not in txt and "WARNING" not in txt,
              "sbx:%s.no_notice" % tag, txt[-400:])


def network_homes(u, lct=None, host=None):
    """the r684 shape (N3): the migration table's homes, config_generate's device sections renamed in place after their ports
    (network.lct0_dev, network.host_dev), no interface copies — the MACs given (default: the unit's)"""
    U = UNITS[u]
    return ("\nconfig device 'lct0_dev'\n\toption name 'lct0'\n\toption macaddr '%s'\n\n"
            "config interface 'lct'\n\toption device 'lct0'\n\toption proto 'static'\n\toption ipaddr '192.168.1.1'\n"
            "\toption netmask '255.255.255.0'\n\toption zone 'lan'\n\n"
            "config device 'host_dev'\n\toption name 'host'\n\toption macaddr '%s'\n\n"
            "config interface 'host'\n\toption device 'host'\n\toption proto 'dhcp'\n" % (lct or U["lctmac"], host or U["mac"]))


def network_copies_only(u):
    """a configuration with no `config device` section (older than r604, or LuCI's Devices tab removed them): the interfaces'
    own macaddr are the MACs in force"""
    U = UNITS[u]
    return ("\nconfig interface 'lct'\n\toption device 'lct0'\n\toption proto 'static'\n\toption ipaddr '192.168.1.5'\n"
            "\toption netmask '255.255.255.0'\n\toption macaddr '%s'\n\n"
            "config interface 'host'\n\toption device 'host'\n\toption proto 'dhcp'\n\toption macaddr '%s'\n" % (U["lctmac"], U["mac"]))


def case_other_named(a):
    """N3 (the r682 tester note's second reader, D3): ANOTHER module's archive restored on THIS module whose MAC homes the migration
    already NAMED (network.lct0_dev / host_dev, this module's custom MACs in them). Until N3 an archive's anonymous `config device`
    matched only an anonymous section here: no match -> the archive's MAC deleted, not replaced by this module's -> the derivation;
    this module's custom MACs were lost. Now each archive section THE resolver reads (its home, else its interface's copy) takes the
    MAC THE resolver reads here; every other MAC option takes its match's (a device section by its `name`) or goes."""
    A = UNITS["A"]
    CL, CH = "02:00:00:00:a2:77", "02:00:00:00:a0:77"      # this module's custom MACs (not its derivation)
    # named_target also carries a third netdev's `config device` (anonymous in the archive, a section of another name here):
    # matched by its `name`, it takes this module's MAC
    shapes = (("named_target", network_text("B", ip="192.168.1.5") +
               "\nconfig device\n\toption name 'lan9'\n\toption macaddr '02:00:00:00:b9:00'\n",
               {"@device[0].macaddr": CL, "@device[1].macaddr": CH, "lct.macaddr": None, "host.macaddr": None,
                "@device[2].macaddr": "02:00:00:00:a9:77"}),
              ("named_both", network_homes("B"),
               {"lct0_dev.macaddr": CL, "host_dev.macaddr": CH, "lct.macaddr": None, "host.macaddr": None}),
              ("copies_only", network_copies_only("B"),
               {"lct.macaddr": CL, "host.macaddr": CH, "@device[0].macaddr": None}))
    for tag, net_b, want in shapes:
        _, arch = make_archive_of(a, "B", name="B_" + tag, extra_network=net_b)
        b = Box(a, "named_" + tag).build("A", network=network_homes("A", lct=CL, host=CH) +
                                          "\nconfig device 'lan9dev'\n\toption name 'lan9'\n\toption macaddr '02:00:00:00:a9:77'\n")
        b.run("unit_env", "snapshot")
        rc, out, err = restore(b, arch, "--json")
        check(rc == 0, "sbx:named.%s.rc" % tag, out[-300:] + err[-300:])
        no_values(out, ("A", "B"), "sbx:named.%s.no_values" % tag)
        n = b.uci("network")
        got = {k: n.get(k) for k in want}
        check(got == want, "sbx:named.%s.this_modules_macs" % tag, "got %s, want %s" % (got, want))
        check(not any(v in (b.get("etc/config/network") or b"").decode() for v in (UNITS["B"]["mac"], UNITS["B"]["lctmac"],
                                                                                 "02:00:00:00:b9:00")),
              "sbx:named.%s.no_archive_mac" % tag)
        e = b.env()
        check(e.get("ethaddr") == A["mac"], "sbx:named.%s.ethaddr_kept" % tag, str(e.get("ethaddr")))


def a2_text(serial8, loid=b"TGTLOIDA0001", lpwd=b"TGTPWA01", mode=1):
    """a synthetic stored A2 image in sfp_i2c's text form (ue_vectors.py's layout and encoder)"""
    img = bytearray((i * 7 + 3) & 0xff for i in range(640))
    img[0:40] = bytes(range(1, 41))
    img[95] = sum(img[0:95]) & 0xff
    def field(off, ln, data):
        img[off:off + ln] = data.ljust(ln, b"\0")[:ln]
    field(512, 20, b"TGTEQUIP")
    field(532, 4, b"TGTV")
    field(191, 24, loid)
    field(215, 12, lpwd)
    img[232] = mode
    field(233, 8, serial8)
    return img, ue_vectors.enc(bytes(img), 45)


def case_other_exact(a):
    """Q4 (W848): ANOTHER module's archive leaves EXACTLY the backup's identity — what the target holds and the backup has not is
    removed (env nPassword, the LOID pair, the stored A2 image's identity fields), a backup without a serial takes the target's
    factory serial; the calibration, MACs and factory class stay the target's"""
    A = UNITS["A"]
    img, a2 = a2_text(b"ISPA\x12\x34\x56\x78")
    tenv = unit_env("A", nSerial="ISPA12345678", omci_loid="TGTLOIDA0001", omci_lpwd="TGTPWA01", sfp_a2_info=a2)
    # the backup: B's LOID (env only), no PLOAM password anywhere, no serial anywhere (neither its configuration nor its env)
    envb = unit_env("B", nSerial=None, nPassword=None)
    gp = ("\nconfig gpon 'onu'\n\toption uni_type 'veipB'\n\n"
          "config gpon 'ploam'\n\toption nPassword '0x30 0x30 0x30 0x30 0x30 0x30 0x30 0x30 0x30 0x30'\n")
    _, arch = make_archive_of(a, "B", name="B_exact", mutate_env=envb, gpon=gp)
    b = Box(a, "other_exact").build("A", env=tenv)
    b.run("unit_env", "snapshot")
    before = b.env()
    rc, out, err = restore(b, arch, "--json")
    check(rc == 0, "sbx:other_exact.rc", out[-300:] + err[-300:])
    validate(a, out, "unit_env", "sbx:other_exact.schema")
    e = b.env()
    check("nPassword" not in e and "omci_lpwd" not in e, "sbx:other_exact.lacking_removed",
          str({k: k in e for k in ("nPassword", "omci_loid", "omci_lpwd")}))
    check(e.get("omci_loid") == "TGTLOIDA0001", "sbx:other_exact.loid_left_for_config_onu")   # the backup has a LOID: init writes it
    check(e.get("nSerial") == A["serial"], "sbx:other_exact.serial_factory", str(e.get("nSerial")))
    want = bytearray(img)
    want[512:536] = bytes(24)
    want[191:227] = bytes(36)
    want[232] = 0
    want[233:241] = b"FAKE\xa0\x00\x00\x01"   # the factory serial FAKEA0000001: 4 characters + 4 bytes of hex
    check(e.get("sfp_a2_info") == ue_vectors.enc(bytes(want), 45), "sbx:other_exact.a2_fields_reset")
    for k in ("goi_config", "gSerial", "ethaddr", "sfp_a0_low_128", "committed_image", "image0_is_valid", "image1_is_valid"):
        check(e.get(k) == before.get(k), "sbx:other_exact.kept_%s" % k)
    check(b.get("etc/config/goi_config") == uci_member(1), "sbx:other_exact.calibration_file")
    g = b.uci("gpon")
    check(g.get("onu.omci_loid") == UNITS["B"]["loid"] and "onu.nSerial" not in g and "onu.ploam_password" not in g,
          "sbx:other_exact.config_is_backup", str({k: v for k, v in g.items() if k.startswith("onu.")}))
    r = report(b)
    check(r and r["identity"] == {"restored": True, "refused": None}, "sbx:other_exact.report", str(r and r.get("identity")))
    no_values(out, ("A", "B"), "sbx:other_exact.no_values")
    # a stored A2 image sfp_i2c's codec would not write the same way: refused, NOTHING restored
    a2nc = ue_vectors.enc(bytes(img), 48)
    b2 = Box(a, "other_exact_nc").build("A", env=unit_env("A", sfp_a2_info=a2nc))
    b2.run("unit_env", "snapshot")
    tree = b2.tree()
    raw = b2.envraw()
    rc, out, _ = restore(b2, arch, "--json")
    d = json.loads(out)["unit_env"] if out.strip() else {}
    after = b2.tree()
    check(rc == 1 and b2.envraw() == raw and after == tree, "sbx:other_exact.refused_nothing_restored", "rc=%d" % rc)
    check(d.get("identity", {}).get("refused") == "a2_not_canonical", "sbx:other_exact.refused_reported", str(d.get("identity")))


FOREIGN_ARCHIVE = os.path.join(HERE, "..", "..", "..", "..", "port_scoping", "scripts", "foreign_archive.py")
INST = 0x3D0                                          # struct sfp_i2c_instance (W472 fakedev.c): data[] at offset 1


def a2_own(mode=0, creds=None):
    """this module's stored A2 image (ident_test.a2_image's layout): the serial FAKEA0000001's 8 bytes, the given credentials"""
    img = bytearray(ue_ident.a2_image(creds=creds, mode=mode))
    img[233:241] = b"FAKE\xa0\x00\x00\x01"
    return bytes(img)


def eeprom_box(a, name, env, network, gpon, addip):
    """a Box with the boot's credential chain: sfp_i2c's sandbox build (the W472 fake EEPROM device) and config_onu (the release
    omng's applet)"""
    b = Box(a, name).build("A", env=env, network=network, gpon=gpon, addip=addip)
    for d in ("cfg/w472/state", "cfg/w472/canned"):
        os.makedirs(os.path.join(b.R, d), exist_ok=True)
    for f in ("dev/sfp_eeprom0", "dev/sfp_eeprom1"):
        open(os.path.join(b.R, f), "w").close()
    shutil.copy(a.sfp, os.path.join(b.R, "usr/sbin/sfp_i2c"))
    os.chmod(os.path.join(b.R, "usr/sbin/sfp_i2c"), 0o755)
    return b


def run_chain(b, steps, tag):
    """each argv in the box (the programs see /proc-less chroot, a bind-mounted /dev/null); BROKEN when one cannot run"""
    rcs = []
    for argv in steps:
        p = run_root(b.R, argv, kill_after=120, text=False,
                     env={"PATH": "/usr/sbin:/usr/bin:/sbin:/bin", "QEMU_CPU": os.environ.get("QEMU_CPU", "34Kf")})
        if p.returncode in (97, 124, 137):     # (97: the box's /dev/null bind failed — image_box)
            raise SystemExit("BROKEN PROBE: the %s step %s could not run (rc %d)" % (tag, " ".join(argv), p.returncode))
        rcs.append(p.returncode)
    return rcs


def boot_chain(b):
    """a cold boot's credential chain, in the image's order: S11 `sfp_i2c -d yes` (the stored A0 / A2 into the EEPROM the driver
    zeroed at insmod), S23 `config_onu init` (the configured identity into the A2 image), S24 onu.sh's `sfp_i2c -g` (the A2
    image's credentials mirrored into the env). /var/run is RAM."""
    for m in (0, 1):
        open(os.path.join(b.R, "cfg/w472/state/inst%d.bin" % m), "wb").write(bytes(INST))
    shutil.rmtree(os.path.join(b.R, "var/run/omci-ng"), ignore_errors=True)
    os.makedirs(os.path.join(b.R, "var/run/omci-ng"))
    return run_chain(b, (["/usr/sbin/sfp_i2c", "-d", "yes"], ["/usr/sbin/config_onu", "init"],
                         ["/usr/sbin/sfp_i2c", "-g"]), "boot")


def stop_chain(b):
    """W876: the SHUTDOWN half — /etc/rc.d/K15config_onu stop: the init script's stop_service runs `config_onu init` against
    the RUNNING engine (nothing reloaded: the fake EEPROM keeps what this boot loaded and what was written since). Its field
    writes go through `sfp_i2c -s`, each storing the LIVE A2 image into the env (the r660 spare, 2026-10-22: this step put the
    other module's identity fields back over the restored image)"""
    return run_chain(b, (["/usr/sbin/config_onu", "init"],), "stop")


def tar_patch(src, dst, member, fn):
    """a copy of the gzip tar src with member's bytes replaced by fn(bytes) (every other member byte for byte)"""
    import io
    with tarfile.open(src) as ti, tarfile.open(dst, "w:gz") as to:
        hit = False
        for m in ti.getmembers():
            data = ti.extractfile(m).read() if m.isfile() else None
            if m.name.lstrip("./") == member and data is not None:
                data, hit = fn(data), True
                m.size = len(data)
            to.addfile(m, io.BytesIO(data) if data is not None else None)
    if not hit:
        raise SystemExit("BROKEN PROBE: %s has no member %s" % (src, member))
    return dst


def live_a2(b):
    """the fake EEPROM's live A2h (W472 fakedev: struct sfp_i2c_instance, data[] at offset 1)"""
    return open(os.path.join(b.R, "cfg/w472/state/inst1.bin"), "rb").read()[1:641]


def stored_a2(e):
    v = e.get("sfp_a2_info") or ""
    import base64
    return base64.b64decode(v[v.index("@"):].replace("@====@", "").replace("@", "")) if "@" in v else b""


# W876: the A2 identity bytes (sfp_img.c sfp_a2_identity_copy: fields 6-10, 11 inside 9, and the auth mode A2[232])
A2_IDENT = list(range(512, 536)) + list(range(233, 241)) + list(range(191, 227)) + [232]


def case_own_cycle(a):
    """W876 (the r660 spare procedure, W852 §6 C): this module's own backup, then ANOTHER module's archive made from it by
    port_scoping/scripts/foreign_archive.py (the bench tool) restored, the SHUTDOWN (K15config_onu stop = `config_onu init`
    against the running engine) and the boot, then the own backup restored, shut down and booted — the env ends EXACTLY as
    before the cycle (the credentials, the A2 image), the one declared difference an LCT gateway that is no address of the LCT
    subnet (stock's 192.168.2.0 beside 192.168.1.10/24: lct.sh drops it, the backup's configuration has none, the restore
    removes it from the env and says so). In BOTH directions the restore leaves the running engine holding the identity it
    wrote (engine_synced), so the stop stores what the restore wrote: the env after restore + stop + boot equals the env after
    restore + boot (a second box, no stop). Three units: the spare's shape (no PLOAM password, no LOID, stock's gateway), a
    configured LOID + PLOAM password, and a PLOAM password only the env holds (an ISP-provisioned stock unit)."""
    if not a.sfp or not os.path.exists(a.sfp) or not os.path.exists(FOREIGN_ARCHIVE):
        check(False, "sbx:own_cycle.harness", "BROKEN PROBE: --sfp (build/mips/sfp_i2c.sbx) or %s missing" % FOREIGN_ARCHIVE)
        return
    a0 = bytearray(640)
    a0[0:20] = bytes([3, 4, 1]) + b"\x00" * 3 + b"\x80" + bytes(13)
    a0[20:36] = b"FAKEVENDOR".ljust(16, b" ")
    a0t = ue_ident.sfp_encode("sfp_a0_low_128", bytes(a0))
    cfg = "\toption omci_loid 'OWNLOIDA0001'\n\toption omci_lpwd 'OWNPWA01'\n\toption ploam_password 'OWNPWAAAAA'\n"
    units = (
        ("spare", dict(nPassword=None, gatewayip="192.168.2.0", ipaddr="192.168.1.10"), a2_own(), "", "192.168.1.10", None,
         {"gatewayip"}),
        ("cfgcred", dict(nPassword=None, gatewayip="192.168.1.254"), a2_own(), cfg, "192.168.1.1", "192.168.1.254", set()),
        ("envonly", dict(gatewayip="192.168.1.254"), a2_own(), "", "192.168.1.1", "192.168.1.254", set()),
    )

    def engine_synced(b, t, step):
        e = b.env()
        lv, st = live_a2(b), stored_a2(e)
        bad = [i for i in A2_IDENT if len(st) < 640 or lv[i] != st[i]]
        check(not bad, "sbx:%s.engine_synced_%s" % (t, step), "live A2 identity bytes differ from the stored image at %s" % bad[:8])
        r = report(b)
        check(r is not None and r.get("eeprom") == "synced", "sbx:%s.report_eeprom_%s" % (t, step), str(r and r.get("eeprom")))

    for tag, over, a2, gextra, ip, gw, declared in units:
        t = "own_cycle_" + tag
        env = unit_env("A", sfp_a2_info=ue_ident.sfp_encode("sfp_a2_info", a2), sfp_a0_low_128=a0t, **over)
        b = eeprom_box(a, t, env, network_text("A", ip=ip, gw=gw), gpon_text("A", gextra), True)
        ref = eeprom_box(a, t + "_ref", env, network_text("A", ip=ip, gw=gw), gpon_text("A", gextra), True)
        boot_chain(b)
        boot_chain(ref)
        e0 = b.env()
        b.run("unit_env", "snapshot")
        ref.run("unit_env", "snapshot")
        own = b.archive(os.path.join(a.work, t + "_own.tgz"))
        foreign = os.path.join(a.work, t + "_foreign.tgz")
        # cfgcred: the other module had NO LOID pair (--no-loid: none planted in its snapshot; this module's own taken out of
        # its configuration below) while this one has one — the restore resets the A2 LOID fields and no config_onu init
        # writes them again: what a stop storing the running engine's image would bring back
        r = subprocess.run([sys.executable, FOREIGN_ARCHIVE, own, foreign] + (["--no-loid"] if tag == "cfgcred" else []),
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        if not check(r.returncode == 0, "sbx:%s.foreign_archive" % t, r.stdout.decode()[-300:]):
            continue
        if tag == "cfgcred":
            foreign = tar_patch(foreign, os.path.join(a.work, t + "_foreign_noloid.tgz"), "etc/config/gpon",
                                lambda d: b"".join(l for l in d.splitlines(True) if b"omci_loid" not in l and b"omci_lpwd" not in l))
        # ---- another module's archive: restore, (stop,) boot
        rc, out, err = restore(b, foreign, "--json")
        check(rc == 0 and report(b) and not report(b)["unit"]["same"] and report(b)["identity"]["restored"],
              "sbx:%s.foreign_restored" % t, out[-300:] + err[-300:])
        engine_synced(b, t, "foreign")
        stop_chain(b)
        boot_chain(b)
        e1 = b.env()
        restore(ref, foreign, "--json")
        boot_chain(ref)
        e1r = ref.env()
        diff = sorted(k for k in set(e1) | set(e1r) if e1.get(k) != e1r.get(k))
        check(not diff, "sbx:%s.foreign_stop_harmless" % t, "restore+stop+boot vs restore+boot differ: %s" % diff)
        # the control: the foreign identity reached the env (else "back as before" says nothing)
        check(e1.get("nSerial") != e0.get("nSerial") and e1.get("sfp_a2_info") != e0.get("sfp_a2_info"),
              "sbx:%s.foreign_took" % t, str({k: (k in e0, k in e1) for k in ("nSerial", "nPassword", "omci_loid")}))
        # ---- this module's own archive: restore, stop, boot
        rc, out, err = restore(b, own, "--json")
        rep = report(b)
        check(rc == 0 and rep and rep["unit"]["same"] and rep["identity"] == {"restored": True, "refused": None} and
              rep["result"] == "ok", "sbx:%s.own_restored" % t, out[-400:] + err[-300:])
        validate(a, out, "unit_env", "sbx:%s.schema" % t)
        no_values(out, ("A", "B"), "sbx:%s.no_values" % t)
        engine_synced(b, t, "own")
        stop_chain(b)
        es = b.env()
        diff = sorted(k for k in ("nPassword", "omci_loid", "omci_lpwd", "nSerial") if es.get(k) != e0.get(k))
        bad = [i for i in A2_IDENT if stored_a2(es)[i:i + 1] != stored_a2(e0)[i:i + 1]]
        check(not bad, "sbx:%s.stop_keeps_restored_a2" % t, "the stop stored other identity bytes: %s (env %s)" % (bad[:8], diff))
        boot_chain(b)
        e2 = b.env()
        diff = sorted(k for k in set(e0) | set(e2) if e0.get(k) != e2.get(k))
        check(set(diff) == declared, "sbx:%s.env_as_before" % t, "differs: %s (declared %s)" % (diff, sorted(declared)))
        if declared:
            g = row(rep, "gatewayip") if rep else None
            check(g is not None and g["reason"] == "gateway_unusable" and "gatewayip" not in e2, "sbx:%s.gateway_declared" % t,
                  str(g))
            rc, txt, _ = restore(b, own)
            check(rc == 0 and "LCT gateway: not put back into the boot loader settings; it is not an address in the LCT subnet"
                  in txt, "sbx:%s.gateway_said" % t, txt[-400:])
        # a second restore of the same backup writes nothing more
        raw = b.envraw()
        rc, out, _ = restore(b, own, "--json")
        d = json.loads(out)["unit_env"] if rc == 0 and out.strip() else {}
        check(rc == 0 and b.envraw() == raw and d.get("env_write", {}).get("changes") == 0, "sbx:%s.idempotent" % t,
              str(d.get("env_write")))
        if tag == "spare":
            # `sfp_i2c -R image` itself (the restore's call when it INSTALLED a whole image): every stored byte but the unit's
            # own run-time ones into the live A2h, nothing into the env; a bad argument is a usage error (rc 2)
            st = stored_a2(b.env())
            fp = os.path.join(b.R, "cfg/w472/state/inst1.bin")
            live = bytearray(open(fp, "rb").read())
            live[1 + 0] ^= 0xff                          # a threshold byte the stored image holds otherwise
            for i in range(96, 106):
                live[1 + i] ^= 0x5a                      # the DDM words: the unit's own run-time bytes
            open(fp, "wb").write(live)
            envraw = b.envraw()
            rcs = run_chain(b, (["/usr/sbin/sfp_i2c", "-R", "image"],), "reload")
            lv = live_a2(b)
            check(rcs == [0] and len(st) >= 640 and lv[0] == st[0] and all(lv[i] == live[1 + i] for i in range(96, 106)) and
                  b.envraw() == envraw, "sbx:%s.reload_image_keeps_runtime" % t, "rc %s" % rcs)
            rcs = run_chain(b, (["/usr/sbin/sfp_i2c", "-R", "bogus"],), "reload")
            check(rcs == [2], "sbx:%s.reload_usage" % t, "rc %s" % rcs)


def case_old(a):
    _, arch = make_archive_of(a, "A", name="A_old", drop=("etc/omci-ng/unit_env.snapshot",))
    env = unit_env("A", ipaddr="192.168.1.77", asc0="0", mib_file="data/keep.ini")
    b = Box(a, "old").build("A", env=env, gpon=gpon_text("A"), addip=True)
    rc, out, err = restore(b, arch, "--json")
    check(rc == 0, "sbx:old.rc", out[-300:] + err[-300:])
    d = json.loads(out)["unit_env"] if rc == 0 else {}
    e = b.env()
    check(d.get("archive", {}).get("snapshot") == "absent" and d["unit"]["same"] and d["unit"]["basis"] == "calibration",
          "sbx:old.unit_by_calibration_file", str(d.get("unit")))
    check(e.get("ipaddr") == "192.168.1.1" and e.get("asc0") == "1", "sbx:old.config_rows", str(e.get("ipaddr")))
    check(e.get("mib_file") == "data/keep.ini", "sbx:old.settings_untouched")
    # another module's old archive: decided by its calibration file alone
    _, archb = make_archive_of(a, "B", name="B_old", drop=("etc/omci-ng/unit_env.snapshot",))
    b2 = Box(a, "old_other").build("A")
    rc, out, _ = restore(b2, archb, "--json")
    d = json.loads(out)["unit_env"] if rc == 0 else {}
    check(rc == 0 and not d["unit"]["same"] and b2.get("etc/config/goi_config") == uci_member(1) and
          b2.uci("network").get("lct.macaddr") == UNITS["A"]["lctmac"], "sbx:old.other_by_calibration_file", str(d.get("unit")))


def case_damaged(a):
    def damage(data):
        return data.replace(b"\nbootdelay 3\n", b"\nbootdelay 9\n")
    _, arch = make_archive_of(a, "A", name="A_dmg", patch={"etc/omci-ng/unit_env.snapshot": damage})
    b = Box(a, "damaged").build("A", env=unit_env("A", bootdelay="2"))
    rc, out, _ = restore(b, arch, "--json")
    d = json.loads(out)["unit_env"] if rc == 0 else {}
    check(d.get("archive", {}).get("snapshot") == "damaged" and d["unit"]["same"], "sbx:damaged.reported", str(d.get("archive")))
    check(b.env().get("bootdelay") == "2", "sbx:damaged.not_applied")


def case_conflict(a):
    envs = unit_env("A", mib_file="data/env.ini", olt_type="2", asc0="1")
    gp = gpon_text("A", "\toption mib_file 'data/uci.ini'\n\toption asc '1'\n").replace("option olt_type '0'", "option olt_type '1'")
    src = Box(a, "src_conf").build("A", env=envs, gpon=gp)
    src.run("unit_env", "snapshot")
    arch = src.archive(os.path.join(a.work, "arch_conf.tgz"))
    b = Box(a, "conflict").build("A", env=unit_env("A", asc0="0"))
    rc, out, _ = restore(b, arch, "--json")
    d = json.loads(out)["unit_env"] if rc == 0 else {}
    e = b.env()
    check(e.get("olt_type") == "2" and e.get("asc0") == "1" and "mib_file" not in e, "sbx:conflict.env_wins",
          str({k: e.get(k) for k in ("olt_type", "mib_file", "asc0")}))
    check(set(d.get("conflicts", [])) >= {"olt_type", "asc0"} and "mib_file" not in d.get("conflicts", []),
          "sbx:conflict.reported", str(d.get("conflicts")))


def case_envsafe(a):
    _, arch = make_archive_of(a, "A", name="A_es")
    env = unit_env("A", ipaddr="192.168.1.77")
    # both copies valid with flags (1,1) and different data: U-Boot boots copy 1, fw_env reads copy 0
    img = env_image(env, flags=(1, 1), second=unit_env("A", ipaddr="192.168.1.88"))
    b = Box(a, "envsafe").build("A", envimg=img, network=network_text("A", ip="192.168.1.77"))
    # the cut build with UE_FORCE_BOOLEAN: the file env with the NOR flag scheme the units use (a regular file is INCREMENTAL,
    # where (1,1) is not a disagreement — omng_envsafe.h judges BOOLEAN pairs only)
    rc, out, _ = restore(b, arch, "--json", prog="/usr/sbin/unit_env_cut", env={"UE_FORCE_BOOLEAN": "1"})
    d = json.loads(out)["unit_env"] if rc == 0 else {}
    check(rc == 0 and b.envraw() == img, "sbx:envsafe.env_not_written", "rc=%d" % rc)
    check(d.get("result") == "env_refused" and d["env_write"]["error"] is not None and "U-Boot" in (d["env_write"]["why"] or ""),
          "sbx:envsafe.reported", str(d.get("env_write")))
    check(b.uci("network").get("lct.ipaddr") == "192.168.1.1", "sbx:envsafe.files_restored")
    # the snapshot describes the copy U-Boot BOOTS (copy 1 here), not the one fw_env would edit
    sn = b.get("etc/omci-ng/unit_env.snapshot") or b""
    check(b"\nipaddr 192.168.1.88\n" in sn, "sbx:envsafe.snapshot_booted_copy")


def case_errors(a):
    b = Box(a, "errors").build("A")
    before = b.tree()
    check(b.run("unit_env", "restore")[0] == 2, "sbx:errors.usage_restore")
    check(b.run("unit_env", "bogus")[0] == 2, "sbx:errors.usage_verb")
    check(b.run("unit_env", "plan", "--identity")[0] == 2, "sbx:errors.usage_plan")
    check(b.run("unit_env", "restore", "--archive", "/tmp/none.tgz", "--identity")[0] == 2, "sbx:errors.usage_identity")
    check(b.run("unit_env", "restore", "--archive", "/tmp/none.tgz")[0] == 1, "sbx:errors.missing")
    b.put("tmp/junk.tgz", b"this is not a gzip file\n")
    check(b.run("unit_env", "restore", "--archive", "/tmp/junk.tgz")[0] == 1, "sbx:errors.broken")
    after = b.tree()
    after.pop("tmp/junk.tgz", None)
    check(after == before, "sbx:errors.nothing_changed")


def sysupgrade_box(a, name, u="A", **kw):
    """a box with the image's OWN sysupgrade, its /lib/functions*, /lib/upgrade/* and keep.d, our /lib/upgrade/unit_env.sh
    (src/unit_env/files/unit_env-upgrade.sh, what the package installs) and every busybox applet; /etc/config/ kept by a keep.d
    line (the image keeps it through its packages' conffiles lists, which this box has not got)"""
    b = Box(a, name).build(u, **kw)
    R, I = b.R, a.root
    for d in ("sbin", "lib/functions", "lib/upgrade/keep.d", "usr/share/libubox", "etc/rc.d", "etc/init.d", "usr/bin"):
        os.makedirs(os.path.join(R, d), exist_ok=True)
    shutil.copy(os.path.join(I, "sbin/sysupgrade"), os.path.join(R, "sbin/sysupgrade"))
    shutil.copy(os.path.join(I, "lib/functions.sh"), os.path.join(R, "lib/functions.sh"))
    for d, pat in (("lib/functions", ".sh"), ("lib/upgrade", ".sh"), ("lib/upgrade/keep.d", "")):
        for f in os.listdir(os.path.join(I, d)):
            src = os.path.join(I, d, f)
            if f.endswith(pat) and os.path.isfile(src):
                shutil.copy(src, os.path.join(R, d, f))
    shutil.copy(os.path.join(I, "usr/share/libubox/jshn.sh"), os.path.join(R, "usr/share/libubox/jshn.sh"))
    b.put("lib/upgrade/keep.d/zz-test-conffiles", "/etc/config/\n")
    b.put("dev/zero", b"\0" * 65536)        # tar_print_member pads with dd if=/dev/zero (no device nodes in a user namespace)
    shutil.copy(a.upgrade_sh, os.path.join(R, "lib/upgrade/unit_env.sh"))
    shutil.copy(a.platform_sh, os.path.join(R, "lib/upgrade/platform.sh"))
    # every busybox applet link the image has (this busybox has no --install), at the image's paths
    n = 0
    for d in ("bin", "sbin", "usr/bin", "usr/sbin"):
        for f in os.listdir(os.path.join(I, d)):
            src = os.path.join(I, d, f)
            if os.path.islink(src) and os.readlink(src).endswith("busybox") and not os.path.lexists(os.path.join(R, d, f)):
                os.symlink("/bin/busybox", os.path.join(R, d, f))
                n += 1
    if n < 50 or not os.path.lexists(os.path.join(R, "bin/gzip")):
        raise SystemExit("BROKEN PROBE: the busybox applet links were not made (%d)" % n)
    return b


def case_sysupgrade(a):
    # BACKUP through the image's sysupgrade: the hook refreshes a STALE snapshot first, the archive carries it
    b = sysupgrade_box(a, "su_backup")
    b.run("unit_env", "snapshot")
    open(os.path.join(b.R, "dev/envfile"), "wb").write(env_image(unit_env("A", bootdelay="8", mib_file="data/su.ini")))
    rc, out, err = b.run("-c", "sysupgrade -l", prog="/bin/sh")
    check(rc == 0 and "/etc/omci-ng/unit_env.snapshot" in out.split(), "sbx:sysupgrade.list", out[-300:] + err[-300:])
    rc, out, err = b.run("-c", "sysupgrade -b /tmp/backup.tgz", prog="/bin/sh")
    p = os.path.join(b.R, "tmp/backup.tgz")
    snap = None
    if rc == 0 and os.path.exists(p):
        with tarfile.open(p) as t:
            for m in t.getmembers():
                if m.name.endswith("etc/omci-ng/unit_env.snapshot"):
                    snap = t.extractfile(m).read()
    check(snap is not None and b"\nbootdelay 8\n" in snap and b"\nmib_file data/su.ini\n" in snap, "sbx:sysupgrade.backup_fresh",
          "rc=%d %s %s" % (rc, out[-200:], err[-300:]))
    # RESTORE through the image's sysupgrade -> platform_restore_backup -> omng unit_env restore: another module's archive
    _, arch = make_archive_of(a, "B", name="B_su", mutate_env=unit_env("B", bootdelay="7"))
    r = sysupgrade_box(a, "su_restore")
    r.run("unit_env", "snapshot")
    shutil.copy(arch, os.path.join(r.R, "tmp/backup.tar.gz"))
    rc, out, err = r.run("-c", "sysupgrade -r /tmp/backup.tar.gz", prog="/bin/sh")
    rep = report(r)
    check(rc == 0 and rep is not None and not rep["unit"]["same"], "sbx:sysupgrade.restore_hook", "rc=%d %s %s" % (rc, out, err))
    check(r.get("etc/config/goi_config") == uci_member(1) and r.env().get("bootdelay") == "7" and
          r.uci("network").get("lct.macaddr") == UNITS["A"]["lctmac"], "sbx:sysupgrade.restore_applied")
    # stdin (sysupgrade -r -)
    r2 = sysupgrade_box(a, "su_stdin")
    shutil.copy(arch, os.path.join(r2.R, "tmp/backup.tar.gz"))
    rc, out, err = r2.run("-c", "sysupgrade -r - < /tmp/backup.tar.gz", prog="/bin/sh")
    check(rc == 0 and report(r2) is not None and r2.get("etc/config/goi_config") == uci_member(1), "sbx:sysupgrade.restore_stdin",
          "rc=%d %s %s" % (rc, out, err))
    # without omng: platform.sh's tar path (W839's: the calibration paths kept, nothing else of the unit)
    r3 = sysupgrade_box(a, "su_noomng")
    os.rename(os.path.join(r3.R, "usr/sbin/omng"), os.path.join(r3.R, "usr/sbin/omng.off"))
    shutil.copy(arch, os.path.join(r3.R, "tmp/backup.tar.gz"))
    rc, out, err = r3.run("-c", "sysupgrade -r /tmp/backup.tar.gz", prog="/bin/sh")
    check(rc == 0 and r3.uci("gpon").get("onu.uni_type") == "veipB" and r3.get("etc/omci-ng/restore_report.json") == b"{}\n" and
          r3.get("etc/config/goi_config") == uci_member(1), "sbx:sysupgrade.fallback_tar",
          "rc=%d %s %s" % (rc, out, err))


def state(b):
    """files by content (the report left out; the snapshot without its chip line — each box drew its own salt — and that line
    proven to name THIS module's chip) + the env"""
    t = b.tree()
    t.pop("etc/omci-ng/restore_report.json", None)
    f = {k: v[0] for k, v in t.items()}
    s = b.get("etc/omci-ng/unit_env.snapshot")
    if s is not None:
        lines = s.split(b"\n")
        chip = [l for l in lines if l.startswith(b"# chip ")]
        ok = len(chip) == 1 and chip[0] != b"# chip none"
        if ok:
            _, _, bits, salt, h = chip[0].decode().split()
            ok = hashlib.sha256(bytes.fromhex(salt) + bytes.fromhex(UNITS["A"]["uid"])).hexdigest() == h
        f["etc/omci-ng/unit_env.snapshot"] = (hashlib.sha256(b"\n".join(l for l in lines if not l.startswith(b"# chip "))
                                                            ).hexdigest(), "chip ok" if ok else "chip NOT this module")
    return f, b.env()



# W846 (TASKS #639, the residual W844 found): Simple / Expert mode's menu half is a FILE outside every backup — the restore must
# make it follow the restored gpon.ui.expert, as luci-app-gpon's ui_mode_set and its uci-defaults 97_luci-gpon-ui-mode do (the
# paths below are theirs: UI_MENU / UI_MENU_TEMPLATE)
UI_MENU, UI_TEMPLATE = "usr/share/luci/menu.d/luci-app-gpon-expert.json", "usr/share/peterpon/menu.d/luci-app-gpon-expert.json"
UI_TEMPLATE_TEXT = '{ "admin/gpon/expert_page": { "title": "Expert page" } }\n'


def case_uimenu(a):
    def ui(expert):
        return lambda d: d + ("\nconfig ui 'ui'\n\toption expert '%s'\n" % expert).encode()
    _, arch1 = make_archive_of(a, "A", name="A_ui1", patch={"etc/config/gpon": ui("1")})
    _, arch0 = make_archive_of(a, "A", name="A_ui0", patch={"etc/config/gpon": ui("0")})
    _, archn = make_archive_of(a, "A", name="A_uin")
    b = Box(a, "uimenu").build("A")
    b.put(UI_TEMPLATE, UI_TEMPLATE_TEXT)
    os.makedirs(os.path.join(b.R, os.path.dirname(UI_MENU)), exist_ok=True)
    b.put("tmp/luci-indexcache.0123abcd.json", "{}")
    # the plan (a dry run): nothing created
    shutil.copy(arch1, os.path.join(b.R, "tmp/backup.tar.gz"))
    rc, out, _ = b.run("unit_env", "plan", "--archive", "/tmp/backup.tar.gz", "--json")
    d = json.loads(out)["unit_env"] if rc == 0 else {}
    check(rc == 0 and d.get("ui_menu") == "not_run" and b.get(UI_MENU) is None, "sbx:uimenu.plan_nothing", out[-200:])
    # an archive in expert mode: the menu file installed (the template's bytes), LuCI's cached menu tree dropped
    rc, out, err = restore(b, arch1, "--json")
    r = report(b) or {}
    check(rc == 0 and r.get("ui_menu") == "expert" and b.get(UI_MENU) == UI_TEMPLATE_TEXT.encode(), "sbx:uimenu.expert_installed",
          "rc=%d %s %s" % (rc, str(r.get("ui_menu")), err[-200:]))
    check(b.get("tmp/luci-indexcache.0123abcd.json") is None, "sbx:uimenu.cache_dropped")
    st = os.stat(os.path.join(b.R, UI_MENU))
    check(stat.S_IMODE(st.st_mode) == 0o644 and not [n for n in os.listdir(os.path.dirname(os.path.join(b.R, UI_MENU)))
                                                      if ".tmp" in n], "sbx:uimenu.whole_file")
    validate(a, out, "unit_env", "sbx:uimenu.schema")
    # an archive in simple mode: the file removed
    rc, out, _ = restore(b, arch0, "--json")
    check(rc == 0 and (report(b) or {}).get("ui_menu") == "simple" and b.get(UI_MENU) is None, "sbx:uimenu.simple_removed")
    # an archive without the option (simple by default): the file removed too
    restore(b, arch1, "--json")
    rc, out, _ = restore(b, archn, "--json")
    check(rc == 0 and (report(b) or {}).get("ui_menu") == "simple" and b.get(UI_MENU) is None, "sbx:uimenu.absent_is_simple")
    # expert asked, luci-app-gpon not installed (no template): nothing installed, a stale file removed, said so
    os.unlink(os.path.join(b.R, UI_TEMPLATE))
    b.put(UI_MENU, "stale\n")
    rc, out, _ = restore(b, arch1, "--json")
    check(rc == 0 and (report(b) or {}).get("ui_menu") == "no_template" and b.get(UI_MENU) is None, "sbx:uimenu.no_template")


def case_migrate(a):
    mark = lambda d: d + b"\nconfig gpon 'ploam'\n\toption nPassword '0x51 0x58 0x43 0x41 0x4e 0x41 0x52 0x59 0x37 0x37'\n"
    _, arch = make_archive_of(a, "A", name="A_mig", patch={"etc/config/gpon": mark})
    b = Box(a, "migrate").build("A")
    b.put("usr/libexec/omci-ng/gpon_config_migrate",
          "#!/bin/sh\n/bin/busybox cat /etc/config/gpon > /tmp/migrate.saw\necho run >> /tmp/migrate.runs\nexit 0\n", 0o755)
    shutil.copy(arch, os.path.join(b.R, "tmp/backup.tar.gz"))
    rc, out, _ = b.run("unit_env", "plan", "--archive", "/tmp/backup.tar.gz", "--json")
    check(rc == 0 and b.get("tmp/migrate.runs") is None, "sbx:migrate.plan_nothing", out[-200:])
    rc, out, err = restore(b, arch, "--json")
    saw = b.get("tmp/migrate.saw") or b""
    check(rc == 0 and b.get("tmp/migrate.runs") == b"run\n", "sbx:migrate.ran_once",
          "rc=%d runs=%r %s" % (rc, b.get("tmp/migrate.runs"), err[-200:]))
    check(b"option nPassword '0x51 0x58" in saw and saw == b.get("etc/config/gpon"), "sbx:migrate.after_install",
          "the table saw another /etc/config/gpon than the restored one")
    # an image without the table: the restore as before
    os.unlink(os.path.join(b.R, "usr/libexec/omci-ng/gpon_config_migrate"))
    rc, out, err = restore(b, arch, "--json")
    check(rc == 0 and b.get("tmp/migrate.runs") == b"run\n", "sbx:migrate.absent_is_nothing", "rc=%d %s" % (rc, err[-200:]))


FW_STOCK = ("config defaults\n\toption input 'REJECT'\n\toption output 'ACCEPT'\n\toption forward 'REJECT'\n\n"
            "config zone\n\toption name 'lan'\n\tlist network 'lan'\n\toption input 'ACCEPT'\n\toption output 'ACCEPT'\n"
            "\toption forward 'ACCEPT'\n\nconfig zone\n\toption name 'wan'\n\tlist network 'wan'\n\tlist network 'wan6'\n"
            "\toption input 'REJECT'\n\toption output 'ACCEPT'\n\toption forward 'DROP'\n")


def case_zones(a):
    """W1005: a backup made by an image up to r669 (firewall4's stock zone lists, `option zone 'lan'` on lct — network_text) is
    restored, then the restore runs `omng config_onu fw_zones`: the zones list the module's interfaces, lct carries no zone and
    keeps its address; a plan changes nothing"""
    src = Box(a, "src_zones").build("A")
    rc, out, err = src.run("unit_env", "snapshot")
    if rc != 0:
        raise SystemExit("BROKEN PROBE: the source box's snapshot failed: %s %s" % (out, err))
    src.put("etc/config/firewall", FW_STOCK)
    arch = src.archive(os.path.join(a.work, "arch_zones.tgz"))
    b = Box(a, "zones").build("A")
    b.put("etc/config/firewall", FW_STOCK.replace("list network 'lan'", "list network 'lct'")
          .replace("\tlist network 'wan'\n\tlist network 'wan6'\n", "\tlist network 'host'\n"))
    shutil.copy(arch, os.path.join(b.R, "tmp/backup.tar.gz"))
    rc, out, _ = b.run("unit_env", "plan", "--archive", "/tmp/backup.tar.gz", "--json")
    check(rc == 0 and b"'lct'" in (b.get("etc/config/firewall") or b""), "sbx:zones.plan_nothing", out[-200:])
    rc, out, err = restore(b, arch, "--json")
    fw = (b.get("etc/config/firewall") or b"").decode("latin-1")
    net = (b.get("etc/config/network") or b"").decode("latin-1")
    lists = re.findall(r"option name '(\w+)'\n((?:\tlist network '\w+'\n)*)", fw)
    got = {z: re.findall(r"'(\w+)'", l) for z, l in lists}
    check(rc == 0 and got.get("lan") == ["lct"] and got.get("wan") == ["host"], "sbx:zones.lists_named",
          "rc=%d zones %r %s" % (rc, got, err[-200:]))
    lct = re.search(r"config interface 'lct'\n((?:\t.*\n)*)", net)
    check(bool(lct) and "zone" not in lct.group(1) and "option ipaddr '192.168.1.1'" in lct.group(1), "sbx:zones.lct_kept",
          lct.group(1) if lct else net[:300])


def case_cut(a):
    net_b = network_text("B", ip="192.168.1.5")
    envb = unit_env("B", mib_file="data/b.ini", asc0="0", bootdelay="7")
    _, arch = make_archive_of(a, "B", name="B_cut", mutate_env=envb, extra_network=net_b)
    ref = Box(a, "cut_ref").build("A")
    ref.run("unit_env", "snapshot")
    pre_files, pre_env = state(ref)
    rc, out, err = restore(ref, arch, prog="/usr/sbin/unit_env_cut")
    if rc != 0:
        check(False, "sbx:cut.reference", out + err)
        return
    final_files, final_env = state(ref)
    installed = report(ref)["files"]["installed"]
    own = [r for r in pre_files if r.startswith(("etc/config/goi_config", "etc/optic/", "etc/omci-ng/cred_change",
                                                 "etc/fw_env.config", "etc/omci-ng/sfp_a0"))]
    k, cuts = 1, 0
    while k < 200:
        b = Box(a, "cut").build("A")
        b.run("unit_env", "snapshot")
        rc, out, _ = restore(b, arch, prog="/usr/sbin/unit_env_cut", env={"UE_CUT_AT": str(k)})
        if rc == 0:
            break
        if not check(rc == 99, "sbx:cut.exit", "step %d rc %d %s" % (k, rc, out)):
            break
        cuts += 1
        files, env = state(b)
        check(all(files.get(r) == pre_files[r] for r in own), "sbx:cut.own_intact", "step %d" % k)
        check(env in (pre_env, final_env), "sbx:cut.env_old_or_new", "step %d" % k)
        rc, out, err = restore(b, arch)
        f2, e2 = state(b)
        check(rc == 0 and e2 == final_env, "sbx:cut.env_converges", "step %d" % k)
        diff = sorted(r for r in set(f2) | set(final_files) if f2.get(r) != final_files.get(r))
        check(not diff, "sbx:cut.files_converge", "step %d: %s" % (k, diff[:6]))
        k += 1
    # every step was cut: each file installed, before / after the env transaction, the EEPROM sync (W876), the configuration's
    # retired options (W922), the snapshot, the report
    check(cuts == installed + 5 and installed >= 2, "sbx:cut.steps", "%d cut points, %d files" % (cuts, installed))
    print("sbx: cut at %d steps, each run again to the reference state" % cuts)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--omng", required=True)
    ap.add_argument("--cut", required=True)
    ap.add_argument("--root", required=True)
    ap.add_argument("--status-check", required=True)
    ap.add_argument("--work", required=True)
    ap.add_argument("--upgrade-sh", required=True, help="src/unit_env/files/unit_env-upgrade.sh (/lib/upgrade/unit_env.sh)")
    ap.add_argument("--platform-sh", required=True,
                    help="target/linux/lantiq/falcon/base-files/lib/upgrade/platform.sh with W841's platform_restore_backup")
    ap.add_argument("--sfp", default="", help="build/mips/sfp_i2c.sbx (the W472 fake EEPROM build): case own_cycle's boot chain")
    ap.add_argument("--only", default="")
    a = ap.parse_args()
    a.status_check = os.path.abspath(a.status_check)
    a.upgrade_sh = os.path.abspath(a.upgrade_sh)
    a.platform_sh = os.path.abspath(a.platform_sh)
    a.sfp = os.path.abspath(a.sfp) if a.sfp else ""
    if "omng unit_env restore" not in open(a.platform_sh).read():
        print("FAIL sbx:platform_sh %s does not hand the restore to omng unit_env (apply "
              "port_scoping/a4_specs/W841_inner_unit_env.patch to the openwrt tree)" % a.platform_sh)
        return 1
    for p in (a.omng, a.cut, a.upgrade_sh, os.path.join(a.root, "bin/busybox"), os.path.join(a.root, "sbin/sysupgrade")):
        if not os.path.exists(p):
            print("BROKEN PROBE: %s missing" % p)
            return 2
    if os.path.lexists(a.work):
        shutil.rmtree(a.work)
    os.makedirs(a.work)
    # positive control of the harness: the chroot runs the program at all
    b = Box(a, "probe").build("A")
    rc, out, err = b.run("unit_env", "plan")
    if rc != 0 or "goi_config" not in out:
        print("BROKEN PROBE: omng did not run in the chroot: rc %d %s %s" % (rc, out[:200], err[:200]))
        return 2
    cases = [case_snapshot, case_writethrough, case_plan, case_same, case_uimenu, case_migrate, case_zones, case_other, case_other_named,
             case_other_exact, case_old, case_damaged, case_conflict,
             case_envsafe, case_errors, case_sysupgrade, case_cut, case_own_cycle]
    for c in cases:
        if a.only and a.only not in c.__name__:
            continue
        n = len(FAILS)
        c(a)
        print("sbx: %-18s %s" % (c.__name__[5:], "PASS" if len(FAILS) == n else "FAIL"))
    print("ue_sbx: %d/%d checks passed" % (CHECKS[0] - len(FAILS), CHECKS[0]))
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
