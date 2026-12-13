#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""sid_test.py — `omng stick_id` on SYNTHETIC trees: the three verdicts, the safety line, the documents (TASKS #640, W847).

    sid_test.py --host <build/host/sid_host> --mips <build/mips/stick_id> --omng <build/mips/omng> --qemu Q --work DIR
                [--tester-logs DIR] [--real DIR] [--only maker,board,eeprom,user,corpus,pin,mips,d12,fuzz]
    sid_test.py --host H --work DIR --only maker,board,eeprom,user,corpus       (the mutation runner: host core only)
    sid_test.py --json-only --mips M --qemu Q --work W --status-json DIR         (common/tool.mk's test-status-json fixture)

A TREE is what the applet reads under --root: proc/cmdline (U-Boot's mtdparts=), mod_sfp_i2c's proc/driver/sfp_i2c/stats (its
census of the router's I2C bus, W1291) and chip_a0; the env is a fw_printenv-format text the host core reads (--env-text) — in
mips.* the applet gets the same variables as an env IMAGE through the env layer (--env-config) and the U-Boot partition at
<tree>/dev/mtd0 (a symlink), as on the unit (W1352: the applet has no --uboot / --env-text). U-Boot: fw_zyxel.bin's first 384 KiB
(the `tw` row: tracked in the repo), the git-ignored device_backup dumps (the `sps` row; SKIPPED without them), or synthetic bytes.
EXPECTATIONS are written here from STICK_IDENTIFICATION.md §1.5 / §5 (the design's table), never read back from the program.
Groups (each check prints PASS/FAIL <name>; sid_mutate.py keys on the names):
  maker.*   the maker rows: Huawei factory (gSerial HWTC + swlog), probably (one of them; the live unit's shape), two swlog_N
            = still ONE mark, a G-010S-P env (LOID keys, no sfp_a0_low_128) = probably Nokia, the same keys on an MA5671A
            with a user's LOID (sfp_a0_low_128 present) = not a mark, FS (no factory mark) = unknown, conflicting marks = no
            label, gSerial of another vendor (listed, not counted), a swlog without a V…R… version, the env unreadable
  user.*    USER-class values never decide: an MA5671A-looking env made only of user values (nSerial HWTC, a Huawei MAC, the
            EEPROM text HUAWEI/MA5671A, Huawei image names, the Huawei preboot) reads unknown; the values are SHOWN (codes,
            OUI, EEPROM text decoded from the stored A0h image, preboot class)
  board.*   S1 x S2: certain, likely (either alone), conflicting (two rows), unknown; mtdparts in hex, a '-' size, two
            mtdparts= words (the last wins), unparsable; fits per EEPROM variant; the `cig` row certain +
            converted_layout (its U-Boot, the sps map) on a REAL G-010S-A U-Boot when SID_CIG_UBOOT names one (a tester dump, never in the tree — W1175);
            W1183: a CONVERTED G-010S-A (g010sa.sh's env: port_scoping/scripts/g010sa_sim.py's model of the A, with the
            tool's writes and install.sh's) reads certain + converted from either slot and in the way back's stage 1, and
            each missing piece of the conversion (the boot counter's reset, kernel1_offs, addmtdparts1) leaves it
            converted_layout (TASKS #890: the board by its U-Boot, this firmware's map; the r702 report that raised it, by its
            own env), the map missing leaves it likely; the converted env on another board's U-Boot or with no U-Boot never
            decides. The cig U-Boot
            is the real one when SID_CIG_UBOOT names it (host AND mips), else a synthetic one with its banner and the row's
            sha256 given to the host core (sid_host --uboot-sha; host only — the applet takes no such input)
  eeprom.*  mod_sfp_i2c's census (W1291): 0x50 occupied = chip, free = emulated, unknown = undecided, not run / not measured (W1307 F-C1) / no view = not_measured;
            0x51 occupied said; the chip's A0h valid or not (chip_valid); the collision guard's contention = safety collision;
            a stats view without census lines = an error; the model per verdict and maker
  corpus.*  every committed tester BUILD.scrubbed.txt (port_scoping/tester_logs) whose report holds the whole env: its env and
            mtdparts through the core; the maker and EEPROM verdicts pinned per report in test/corpus_pins.json (the design's
            table, §1.5, by hand; `--pin DIR` adds a report's row with the core's evidence — TASKS #715), the board `likely`
  pin.*     `--pin` on synthetic reports (its own tester_logs and pins file under --work): a Huawei and a G-010S-P report each
            pinned on what the core establishes (maker, vendor, board, the unit's name) and held by the corpus check; a second
            pin agrees; a conflicting maker and a row naming another vendor refuse; the vendor field is load-bearing
  mips.*    the applet under qemu = the host core (cost aside) on every scenario; the env layer path (a redundant file image,
            U-Boot's selection) = the text path; READ-ONLY by `qemu -strace` (no open for writing but the env lock, no write
            but fd 1, no ioctl / unlink / rename / mkdir); usage rc 2; `omng stick_id`; the text summary
  d12.*     status_check (the golden schema, canaries planted in the env: the serial digits, the MAC's tail, the PLOAM
            password, goi_config, the LOID pair, never echoed); without consent every personal field is gone (status_check AND
            omng_strip, the logger's), with consent kept; the TEXT summary carries no personal value
  fuzz.*    the host core over mutated inputs (ASan/UBSan abort on a memory error)
rc 0 all passed · 1 a check failed · 2 BROKEN PROBE (a tool or an input missing: nothing was measured).
--pin DIR [--pins FILE] (TASKS #715): pins ONE report — rc 0 pinned (a row appended holding what the core established: maker,
vendor, board, the unit's name — any stick our image runs on; or an existing row agrees; or no whole env: nothing to pin) ·
1 REFUSED (the existing row disagrees, a conflicting maker or board — a person decides —, BUILD files that disagree) · 2 BROKEN
PROBE.
LIMITS: the trees are files; on the unit the env is mtd1 and U-Boot /dev/mtd0 — the mips group reads a file image through the
same env layer, not the mtd ioctls. The maker pins of the corpus are the testers' SCRUBBED envs (a scrubbed gSerial reads as
"present, vendor unreadable"). One G-010S-P sample exists (§6): its row is that unit's env.
"""
import argparse, base64, glob, hashlib, json, os, random, re, shutil, struct, subprocess, sys, zlib

HERE = os.path.dirname(os.path.abspath(__file__))
NG = os.path.abspath(os.path.join(HERE, "..", "..", ".."))
TOP = os.path.dirname(NG)
COMMON = os.path.join(NG, "src", "common")
sys.path.insert(0, COMMON)
import status_check as SC  # noqa: E402

STATUS_CHECK = os.path.join(COMMON, "status_check.py")
SCHEMA = os.path.join(COMMON, "status_schema_v1.json")
RESULTS = {"fail": 0, "n": 0, "failed": []}
COST = ("cost_ms",)
SPS_MAP = "mtdparts=sflash:256k(uboot)ro,512k(uboot_env),7424k(image0),8192k(linux)"
TW_MAP = ("mtdparts=sflash:384k(Boot)ro,64k(Env),3648k(ImageA),3648k(ImageB),0x60000(Config),0x10000(SECTION_EGIS),"
          "2624k@1472k(rootfs)")
CIG_MAP = "mtdparts=sflash:256k(uboot)ro,512k(uboot_env),6144k(image0),6144k(image1),1024k(configfs),2112k(logfs),64k(ri),64k(sfp),64k(ribackup)"
# canaries: values that must never appear in any document (status_check fails on them anywhere outside a secret field)
CAN = {"gserial": "C4A7E1B2", "nserial": "D5B8F2C3", "mac": "ab:cd:ef", "npw": "NPWCANARY91", "goi": "GOICANARY77",
       "loid": "LOIDCANARY5", "lpwd": "LPWCAN3"}
SWLOG = "2018-07-09 09:08:16 Software successfully upgraded. Source version: V8R017C00S201. Target version: V8R017C00S207"
PREBOOT_SPS_A = ("gpio input 105;gpio input 106;gpio input 107;gpio input 108;gpio set 3;gpio set 109;gpio set 110;"
                 "gpio clear 423;gpio clear 422;gpio clear 325;gpio clear 402;gpio clear 424")
PREBOOT_SPS_B = "gpio set 3;gpio input 2;gpio input 105;gpio input 106;gpio input 107;gpio input 108"
PREBOOT_G010SP = "gpio intput 100;gpio input 105;gpio input 106;gpio input 107;gpio input 108;gpio set 3"


def check(name, cond, detail=""):
    RESULTS["n"] += 1
    if cond:
        print("PASS %s" % name)
    else:
        RESULTS["fail"] += 1
        RESULTS["failed"].append(name)
        print("FAIL %s %s" % (name, str(detail)[:700]))
    return cond


def broken(msg):
    print("BROKEN PROBE: %s" % msg)
    sys.exit(2)


def a0_image(vendor="HUAWEI", pn="MA5671A"):
    """the env's stored A0h image as sfp_i2c stores it (sfp_encode): 640 bytes, vendor name at 20..35, PN at 40..55"""
    b = bytearray(640)
    b[0:3] = b"\x03\x04\x01"
    b[20:36] = vendor.encode().ljust(16, b" ")
    b[40:56] = pn.encode().ljust(16, b" ")
    out = "begin-base64 644 sfp_a0_low_128 "
    for i in range(0, len(b), 45):
        out += "@" + base64.b64encode(bytes(b[i:i + 45])).decode()
    return out + "@====@"


def env_base(**over):
    """an env with every non-identity key a MA5671A-family env carries + the canaries in the keys that must never leak"""
    e = {"bootdelay": "1", "ver": "U-Boot 2011.12-lantiq-gpon-1.2.24 (Nov 03 2014 - 22:46:28)",
         "addmtdparts0": "setenv mtdparts " + SPS_MAP.replace("image0", "linux").replace("(linux)", "(image1)"),
         "nPassword": "0x30 " + CAN["npw"], "goi_config": CAN["goi"], "committed_image": "0", "sfp_a2_info": "x"}
    e.update(over)
    return {k: v for k, v in e.items() if v is not None}


def env_text(env):
    return "".join("%s=%s\n" % (k, v) for k, v in env.items())


def env_image(env, envsize=0x10000, flag=1):
    data = b"".join(("%s=%s" % (k, v)).encode("latin1") + b"\0" for k, v in env.items()) + b"\0"
    data = data.ljust(envsize - 5, b"\0")
    return struct.pack(">I", zlib.crc32(data) & 0xffffffff) + bytes([flag]) + data


def g010sa_sim():
    """W1183: the simulated G-010S-A of port_scoping/scripts (its env, the tool's select_image and maps) — the model
    g010sa_convert_test.py runs the conversion tool on; BROKEN when the tree lacks it (as fw_zyxel.bin)"""
    d = os.path.join(TOP, "port_scoping", "scripts")
    if not os.path.isfile(os.path.join(d, "g010sa_sim.py")):
        broken("port_scoping/scripts/g010sa_sim.py (the simulated G-010S-A) is missing at %s" % d)
    sys.path.insert(0, d)
    import g010sa_sim
    return g010sa_sim


def converted_env(G, phase="installed", **over):
    """the A's env after g010sa.sh convert (its ONE fw_setenv -s transaction) and install.sh (our image on image1, committed);
    phase "restoring" = the way back's stage 1 has run from our image (addmtdparts0 = Nokia's map, image0 = the A's)"""
    e = dict(G.CIG_ENV)
    e.update({"select_image": G.SELECT_CONVERTED, "addmtdparts0": "setenv mtdparts " + G.MA_MAP0,
              "addmtdparts1": "setenv mtdparts " + G.MA_MAP1, "kernel1_offs": "0x800000", "committed_image": "1",
              "image1_is_valid": "1", "boot_fail": "1"})
    if phase == "restoring":
        e.update({"addmtdparts0": "setenv mtdparts " + G.NOKIA_MAP0, "image0_is_valid": "1", "committed_image": "0"})
    e.update(over)
    return {k: v for k, v in e.items() if v is not None}


def tree(work, name, cmdline=None, census=None, chip=None, contention=(0, 0), stats=None, foreign=(0, 0)):
    """census: (a0, a2) verdicts as mod_sfp_i2c's stats view prints them ("free" / "occupied" / "unknown"), "notrun" = a module
    that took none, "notmeasured" = one whose own drive did not reach the pins (W1307 F-C1); stats: the whole view's text instead;
    chip: the A0h bytes the census read (256)"""
    r = os.path.join(work, "t", name)
    shutil.rmtree(r, ignore_errors=True)
    for d in ("proc/driver/sfp_i2c",):
        os.makedirs(os.path.join(r, d), exist_ok=True)
    if cmdline is not None:
        open(os.path.join(r, "proc/cmdline"), "w").write("rootfstype=squashfs,jffs2 ethaddr=" + "e8:68:19:" + CAN["mac"] +
                                                          " machtype=SFP " + cmdline + "\n")
    if census is not None and stats is None:
        if census in ("notrun", "notmeasured"):
            stats = ("engine: tc\nhost_census: %s\nhost_a0: unknown acks 0 naks 0\nhost_a2: unknown acks 0 naks 0\n" %
                     ("not run" if census == "notrun" else "not measured"))
        else:
            stats = ("engine: tc\nstate: present\nhost_census: ran\nhost_a0: %s acks 2 naks 0\nhost_a2: %s acks 0 naks 3\n"
                     "host_tries: 3 lost 0 busy 0 stuck 0\nhost_a0_read: %s\nloaded: 1 1\n" %
                     (census[0], census[1], "yes" if chip else "no"))
        stats += "contention: %d %d\nforeign_ack: %d %d\n" % (contention + foreign)
    if stats is not None:
        open(os.path.join(r, "proc/driver/sfp_i2c/stats"), "w").write(stats)
    if chip is not None:
        open(os.path.join(r, "proc/driver/sfp_i2c/chip_a0"), "wb").write(bytes(chip))
    return r


FREE, OCC = ("free", "free"), ("occupied", "free")


CHIP_SN = b"SERIALQZ3CANARY1"     # the chip's serial (A0h 68-83): personal (TASKS #886) — on the unit, never in a stripped report


def chip_image(valid=True, vendor=b"FENGHUA", pn=b"GPONSFPSTICK", br=13, diag=0x68, compl=0x03, oui=b"\x00\x90\x65",
               rev=b"1A", date=b"190305", cc=True, ext=True):
    """valid: the identifier 03h 04h (False: byte 0 is not 03h — no module data); cc / ext: CC_BASE / CC_EXT right (both summed
    here)"""
    b = bytearray(256)
    b[0], b[1], b[2] = (0x03 if valid else 0x55), 0x04, 0x01
    b[12], b[92], b[94] = br, diag, compl      # W1451 EE: the bit rate, diagnostic type, SFF-8472 compliance the chip states
    b[20:36] = vendor.ljust(16, b" ")
    b[37:40] = oui
    b[40:56] = pn.ljust(16, b" ")
    b[56:60] = rev.ljust(4, b" ")
    b[68:84] = CHIP_SN
    b[84:92] = date.ljust(8, b" ")
    b[63] = (sum(b[:63]) & 0xFF) ^ (0 if cc else 0xFF)
    b[95] = (sum(b[64:95]) & 0xFF) ^ (0 if ext else 0xFF)
    return b


class Runner:
    def __init__(self, a):
        self.a = a
        self.n = 0
        self.uboot = {}
        z = os.path.join(TOP, "fw_zyxel.bin")
        if not os.path.isfile(z):
            broken("fw_zyxel.bin (tracked, the `tw` row's U-Boot) is missing at %s" % z)
        p = os.path.join(a.work, "uboot_tw.bin")
        open(p, "wb").write(open(z, "rb").read()[:384 * 1024])
        self.uboot["tw"] = p
        rng = random.Random(7)
        p = os.path.join(a.work, "uboot_syn.bin")
        open(p, "wb").write(bytes(rng.getrandbits(8) for _ in range(0x10000)) + b"U-Boot 2099.01-x (Jan 01 2099 - 00:00:00)\0" +
                            b"\xff" * 0x2fd6)
        self.uboot["syn"] = p
        # W1183: a synthetic G-010S-A U-Boot — random bytes with its release banner; scenarios on it give the host core the
        # cig row's sha256 (the real bytes are a tester's, never in the tree)
        p = os.path.join(a.work, "uboot_cig_syn.bin")
        open(p, "wb").write(bytes(rng.getrandbits(8) for _ in range(0x10000)) +
                            b"U-Boot 2015.04-lantiq-gpon-1.3.6.1 (Feb 07 2018 - 17:12:06)\0" + b"\xff" * 0x2fc4)
        self.uboot["cig_syn"] = p
        self.uboot["sps"] = None
        if a.real and os.path.isfile(os.path.join(a.real, "mtd0_uboot.bin")):
            self.uboot["sps"] = os.path.abspath(os.path.join(a.real, "mtd0_uboot.bin"))   # read in place, never copied
        # W1175: a G-010S-A's U-Boot exists only in a tester's private dump (never in the repository): SID_CIG_UBOOT names its mtd0
        self.uboot["cig"] = None
        if os.environ.get("SID_CIG_UBOOT") and os.path.isfile(os.environ["SID_CIG_UBOOT"]):
            self.uboot["cig"] = os.path.abspath(os.environ["SID_CIG_UBOOT"])                 # read in place, never copied

    def env_file(self, env):
        self.n += 1
        p = os.path.join(self.a.work, "env_%d.txt" % self.n)
        open(p, "w", encoding="utf-8").write(env_text(env) if isinstance(env, dict) else env)
        return p

    def env_dir(self, env_txt):
        """a directory holding the env text file's variables as a redundant env image pair + its fw_env.config, RELATIVE device
        paths (the env layer keeps a device path in 96 bytes: run with cwd = the directory); a missing file = images that do not
        exist (the env unreadable)"""
        self.n += 1
        d = os.path.join(self.a.work, "e%d" % self.n)
        os.makedirs(d, exist_ok=True)
        if os.path.isfile(env_txt):
            env = {}
            for line in open(env_txt, encoding="utf-8").read().split("\n"):
                k, eq, v = line.partition("=")
                if eq and k:
                    env[k] = v
            open(os.path.join(d, "env0.bin"), "wb").write(env_image(env, flag=0))
            open(os.path.join(d, "env1.bin"), "wb").write(env_image(env, flag=1))
        open(os.path.join(d, "fw_env.config"), "w").write("env0.bin 0x0 0x10000 0x10000\nenv1.bin 0x0 0x10000 0x10000\n")
        return d

    def host(self, root, uboot=None, env=None, json_out=True, sha=None, extra=()):
        args = [self.a.host, "--root", root] + list(extra)
        if uboot:
            args += ["--uboot", uboot]
        if sha:
            args += ["--uboot-sha", sha]
        if env is not None:
            args += ["--env-text", env]
        if json_out:
            args.append("--json")
        p = subprocess.run(args, capture_output=True, text=True, timeout=120)
        if p.returncode != 0:
            return None, p
        if not json_out:
            return p.stdout, p
        try:
            return json.loads(p.stdout), p
        except ValueError:
            return None, p

    def mips(self, root, uboot=None, env=None, json_out=True, extra=(), strace=False, binary=None, cwd=None):
        """the applet as the unit runs it (W1352: it has no --uboot / --env-text): the U-Boot partition at <root>/dev/mtd0 (a
        SYMLINK to the file — a real dump is read in place, never copied; none = no partition), the env text given as an env
        IMAGE read through the env layer (--env-config, a redundant pair, both copies this env)"""
        dev = os.path.join(root, "dev", "mtd0")
        os.makedirs(os.path.dirname(dev), exist_ok=True)
        if os.path.lexists(dev):
            os.unlink(dev)
        if uboot:
            os.symlink(os.path.abspath(uboot), dev)
        cmd = [shutil.which(self.a.qemu)] + (["-strace"] if strace else []) + [binary or self.a.mips] + list(extra)
        cmd += ["--root", root]
        if env is not None:
            cwd = self.env_dir(env)
            cmd += ["--env-config", "fw_env.config", "--env-lock", "fw_printenv.lock"]
        if json_out:
            cmd.append("--json")
        p = subprocess.run(cmd, capture_output=True, text=True, timeout=300, env=qenv(), cwd=cwd)
        if not json_out:
            return p.stdout, p
        try:
            return json.loads(p.stdout), p
        except ValueError:
            return None, p


def qenv():
    return dict(os.environ, QEMU_CPU=os.environ.get("QEMU_CPU", "34Kf"))


def S(d):
    return (d or {}).get("stick_id", {})


def strip_cost(d):
    s = json.loads(json.dumps(S(d)))
    for k in COST:
        s.pop(k, None)
    s.get("board", {}).get("uboot", {}).pop("dev", None)
    return s


SCEN = []            # (name, tree kwargs, uboot key, env) — every scenario runs on the host core, mips.same_doc reruns them


def scen(R, name, uboot=None, env=None, sha=None, **tk):
    """sha: the U-Boot partition's sha256 given to the HOST core (sid_host --uboot-sha) — such a scenario is host only"""
    root = tree(R.a.work, name, **tk)
    ef = R.env_file(env) if env is not None else None
    ub = R.uboot.get(uboot) if uboot else None
    if not sha:
        SCEN.append((name, root, ub, ef))
    d, p = R.host(root, ub, ef, sha=sha)
    if d is None:
        check("%s.runs" % name, False, p.stderr[-400:])
    return d


def maker(d):
    m = S(d).get("maker", {})
    return m.get("verdict"), m.get("vendor"), [x["id"] for x in m.get("marks", [])]


# ------------------------------------------------------------------------------------------------ maker / user
def g_maker(R):
    sps = dict(cmdline=SPS_MAP, census=FREE)
    d = scen(R, "huawei_factory", env=env_base(gSerial="HWTC" + CAN["gserial"], swlog_0=SWLOG, recordPointer="1",
                                                 sfp_a0_low_128=a0_image()), **sps)
    check("maker.huawei_factory", maker(d) == ("factory", "HWTC", ["gserial", "swlog"]) and
          S(d)["maker"]["name"] == "Huawei" and S(d)["maker"]["gserial_vendor"] == "HWTC" and
          S(d)["maker"]["swlog_version"] == "V8R017C00S201", maker(d))
    d = scen(R, "huawei_gserial_only", env=env_base(gSerial="HWTC" + CAN["gserial"], sfp_a0_low_128=a0_image()), **sps)
    check("maker.probably_gserial", maker(d) == ("probably", "HWTC", ["gserial"]), maker(d))
    d = scen(R, "huawei_swlog_only", env=env_base(swlog_0=SWLOG, sfp_a0_low_128=a0_image()), **sps)
    check("maker.probably_swlog", maker(d) == ("probably", "HWTC", ["swlog"]), maker(d))
    d = scen(R, "huawei_two_swlogs", env=env_base(swlog_0=SWLOG, swlog_1=SWLOG.replace("S201", "S207"),
                                                    sfp_a0_low_128=a0_image()), **sps)
    check("maker.two_swlogs_one_mark", maker(d) == ("probably", "HWTC", ["swlog"]) and S(d)["maker"]["swlog_entries"] == 2,
          maker(d))
    # the G-010S-P env (the dump's KEYS; values synthetic): LOID keys, no stored A0h image, ALCL serial, Source Photonics MAC
    g = env_base(omci_loid=CAN["loid"], omci_lpwd=CAN["lpwd"], nSerial="ALCL" + CAN["nserial"],
                 ethaddr="00:06:b5:" + CAN["mac"], image0_version="3FE56853AOPD39", image_name="openwrt-lantiq-falcon-SFP",
                 preboot=PREBOOT_G010SP)
    d = scen(R, "g010sp", env=g, cmdline=SPS_MAP, census=OCC)
    s = S(d)
    check("maker.g010sp_probably_nokia", maker(d) == ("probably", "ALCL", ["omci_loid"]) and s["maker"]["name"] == "Nokia" and
          s["maker"]["aka"] == "Alcatel-Lucent", maker(d))
    check("board.g010sp_fits", s.get("board", {}).get("fits") == ["Nokia G-010S-P"] and "built_for" not in s["board"] and
          s["eeprom"]["verdict"] == "chip" and s["safety"] == "ok",
          (s.get("board", {}).get("fits"), s.get("eeprom"), s.get("safety")))
    check("user.g010sp_shown", s["user_set"]["nserial_vendor"] == "ALCL" and s["user_set"]["mac_oui"] == "00:06:B5" and
          s["user_set"]["mac_oui_name"] == "Source Photonics" and s["user_set"]["preboot"] == "g010sp" and
          s["user_set"]["eeprom_vendor"] is None, s.get("user_set"))
    d = scen(R, "ma5671a_user_loid", env=env_base(gSerial="HWTC" + CAN["gserial"], omci_loid=CAN["loid"], omci_lpwd=CAN["lpwd"],
                                                    sfp_a0_low_128=a0_image()), **sps)
    check("maker.user_loid_not_a_mark", maker(d) == ("probably", "HWTC", ["gserial"]), maker(d))
    d = scen(R, "fs", env=env_base(nSerial="HWTC" + CAN["nserial"], image0_version="FS v5", image1_version="FS v5",
                                     preboot=PREBOOT_SPS_B, sfp_a0_low_128=a0_image("HUAWEI", "MA5671B")),
             cmdline=SPS_MAP.replace("image0", "linux").replace("(linux)", "(image1)"), census=FREE)
    check("maker.fs_unknown", maker(d) == ("unknown", None, []) and S(d)["user_set"]["nserial_vendor"] == "HWTC" and
          S(d)["user_set"]["preboot"] == "sps_b", (maker(d), S(d).get("user_set")))
    d = scen(R, "conflicting", env=env_base(gSerial="HWTC" + CAN["gserial"], omci_loid=CAN["loid"]), **sps)
    check("maker.conflicting", maker(d) == ("conflicting", None, ["gserial", "omci_loid"]) and S(d)["maker"]["name"] is None,
          maker(d))
    d = scen(R, "gserial_other", env=env_base(gSerial="ALCL" + CAN["gserial"], sfp_a0_low_128=a0_image()), **sps)
    check("maker.gserial_other_vendor", maker(d) == ("unknown", None, []) and S(d)["maker"]["gserial_unexpected"] is True and
          S(d)["maker"]["gserial_vendor"] == "ALCL", (maker(d), S(d).get("maker")))
    d = scen(R, "gserial_scrubbed", env=env_base(gSerial="<vendor-sn>", sfp_a0_low_128=a0_image()), **sps)
    check("maker.gserial_unreadable_counts", maker(d) == ("probably", "HWTC", ["gserial"]) and
          S(d)["maker"]["gserial_vendor"] is None, maker(d))
    d = scen(R, "swlog_garbage", env=env_base(swlog_0="2018 Software successfully upgraded. Source version: ????",
                                                swlog_x=SWLOG, sfp_a0_low_128=a0_image()), **sps)
    check("maker.swlog_needs_version", maker(d) == ("unknown", None, []) and S(d)["maker"]["swlog_entries"] == 1, maker(d))
    root = tree(R.a.work, "env_unreadable", **sps)
    SCEN.append(("env_unreadable", root, None, os.path.join(R.a.work, "no-env.txt")))
    d, _ = R.host(root, None, os.path.join(R.a.work, "no-env.txt"))
    check("maker.env_unreadable", d is not None and maker(d) == ("unknown", None, []) and "env_unreadable" in S(d)["errors"] and
          S(d)["env"]["readable"] is False and S(d)["user_set"]["preboot"] is None, S(d).get("errors"))
    # USER-class values never decide (STICK_IDENTIFICATION.md §5 rule 4)
    u = env_base(nSerial="HWTC" + CAN["nserial"], ethaddr="e8:68:19:" + CAN["mac"], image_name="huawei_ma5671a_full",
                 image0_version="V8R017C00S201", image1_version="V8R017C00S207", preboot=PREBOOT_SPS_A,
                 sfp_a0_low_128=a0_image())
    d = scen(R, "user_only", env=u, **sps)
    s = S(d)
    check("user.values_never_decide", maker(d) == ("unknown", None, []), maker(d))
    check("user.values_shown", s["user_set"] == {"nserial_vendor": "HWTC", "nserial_vendor_name": "Huawei", "mac_oui": "E8:68:19",
                                                  "mac_oui_name": "Huawei", "eeprom_vendor": "HUAWEI",
                                                  "eeprom_part_number": "MA5671A",
                                                  "chip_vendor": None, "chip_pn": None, "chip_oui": None, "chip_rev": None,
                                                  "chip_date": None, "chip_sn": None, "image_name": "huawei_ma5671a_full",
                                                  "image0_version": "V8R017C00S201", "image1_version": "V8R017C00S207",
                                                  "preboot": "sps_a"}, s.get("user_set"))
    # the text summary (what the logger's BUILD section stores as printed) carries no personal value
    planted = {"nSerial": "QZ9X" + CAN["nserial"], "image_name": "IMGNAMEQZ7", "image0_version": "IMGVERQZ8",
               "image1_version": "IMGVERQZ9"}
    root = tree(R.a.work, "user_text", cmdline=SPS_MAP, census=FREE)
    t, p = R.host(root, None, R.env_file(env_base(gSerial="HWTC" + CAN["gserial"], sfp_a0_low_128=a0_image("VENDQZ5", "PNQZ6"),
                                                  **planted)), json_out=False)
    leak = [x for x in list(planted.values()) + ["QZ9X", "VENDQZ5", "PNQZ6", CAN["gserial"]] if t and x in t]
    check("user.text_no_personal", t is not None and not leak and "Maker:   probably Huawei" in t, (leak, (t or p.stderr)[:300]))
    d = scen(R, "user_oddities", env=env_base(nSerial="PT", ethaddr="zz:68:19:00:00:00", preboot="gpio set 3",
                                                sfp_a0_low_128="not base64 at all"), **sps)
    s = S(d)
    check("user.unreadable_values_null", s["user_set"]["nserial_vendor"] is None and s["user_set"]["mac_oui"] is None and
          s["user_set"]["preboot"] == "other" and s["user_set"]["eeprom_vendor"] is None and
          "eeprom_image_undecodable" in s["errors"], s.get("user_set"))


# ------------------------------------------------------------------------------------------------ board
def g_board(R):
    e = env_base(gSerial="HWTC" + CAN["gserial"], sfp_a0_low_128=a0_image())
    rec = FREE
    if R.uboot["sps"]:
        d = scen(R, "sps_certain", uboot="sps", env=e, cmdline=SPS_MAP, census=rec)
        b = S(d).get("board", {})
        check("board.sps_certain", b.get("verdict") == "certain" and b.get("id") == "sps" and b["uboot"]["match"] == "sps" and
              b["flash_map"]["match"] == "sps" and b["uboot"]["release"] == "2011.12-lantiq-gpon-1.2.24" and
              b["uboot"]["bytes"] == 262144 and b["fits"] == ["Huawei MA5671A", "FS GPON-ONU-34-20BI"], b)
        d = scen(R, "sps_uboot_only", uboot="sps", env=e, cmdline="console=ttyLTQ0", census=rec)
        b = S(d).get("board", {})
        check("board.sps_uboot_only_likely", b.get("verdict") == "likely" and b.get("id") == "sps" and
              b["flash_map"]["source"] == "none" and b["flash_map"]["match"] is None, b)
        d = scen(R, "sps_uboot_tw_map", uboot="sps", env=e, cmdline=TW_MAP, census=rec)
        b = S(d).get("board", {})
        check("board.conflicting", b.get("verdict") == "conflicting" and b.get("id") is None and b["uboot"]["match"] == "sps" and
              b["flash_map"]["match"] == "tw" and b["fits"] == [], b)
    else:
        print("SKIP board.sps_* (no device_backup dump: --real) — the tw row covers S1 below")
    d = scen(R, "tw_certain", uboot="tw", env=e, cmdline=TW_MAP, census=rec)
    b = S(d).get("board", {})
    check("board.tw_certain", b.get("verdict") == "certain" and b.get("id") == "tw" and
          b["uboot"]["release"] == "2011.12-lantiq-gpon-1.2.16-svn24575" and b["flash_map"]["sizes_k"] ==
          [384, 64, 3648, 3648, 384, 64, 2624], b)
    d = scen(R, "tw_uboot_sps_map", uboot="tw", env=e, cmdline=SPS_MAP, census=rec)
    check("board.conflicting_tw_sps", S(d)["board"]["verdict"] == "conflicting", S(d).get("board"))
    d = scen(R, "sps_map_only", env=e, cmdline=SPS_MAP, census=rec)
    b = S(d).get("board", {})
    check("board.sps_map_only_likely", b.get("verdict") == "likely" and b.get("id") == "sps" and b["uboot"]["read"] is False and
          "uboot_open_failed" in S(d)["errors"], b)
    d = scen(R, "sps_map_hex", env=e, census=rec,
             cmdline="mtdparts=sflash:0x40000(uboot)ro,0x80000(uboot_env),0x740000(linux),8M(image1)")
    check("board.mtdparts_hex", S(d)["board"]["verdict"] == "likely" and S(d)["board"]["flash_map"]["sizes_k"] ==
          [256, 512, 7424, 8192], S(d).get("board"))
    d = scen(R, "sps_map_last_wins", env=e, census=rec, cmdline=TW_MAP + " " + SPS_MAP)
    check("board.mtdparts_last_wins", S(d)["board"]["flash_map"]["match"] == "sps", S(d)["board"]["flash_map"])
    d = scen(R, "map_rest", env=e, census=rec, cmdline="mtdparts=sflash:256k(uboot)ro,512k(uboot_env),7424k(linux),-(image1)")
    check("board.mtdparts_rest_no_match", S(d)["board"]["verdict"] == "unknown" and
          S(d)["board"]["flash_map"]["sizes_k"] == [256, 512, 7424, None], S(d).get("board"))
    d = scen(R, "map_bad", env=e, census=rec, cmdline="mtdparts=sflash:256q(uboot)")
    check("board.mtdparts_unparsable", S(d)["board"]["verdict"] == "unknown" and "mtdparts_unparsable" in S(d)["errors"] and
          S(d)["board"]["flash_map"]["source"] == "none", (S(d).get("board"), S(d).get("errors")))
    d = scen(R, "unknown_board", uboot="syn", env=e, census=rec, cmdline="mtdparts=sflash:1024k(boot),15360k(rest)")
    b = S(d).get("board", {})
    check("board.unknown", b.get("verdict") == "unknown" and b.get("id") is None and b["uboot"]["read"] is True and
          b["uboot"]["release"] == "2099.01-x" and b["models"] == [], b)
    if R.uboot["cig"]:
        d = scen(R, "cig_certain", uboot="cig", env=env_base(), census=OCC, cmdline=CIG_MAP)
        b = S(d).get("board", {})
        check("board.cig_certain", b.get("verdict") == "certain" and b.get("id") == "cig" and b["uboot"]["match"] == "cig" and
              b["flash_map"]["match"] == "cig" and b["uboot"]["release"] == "2015.04-lantiq-gpon-1.3.6.1" and
              b["uboot"]["bytes"] == 262144 and b["fits"] == ["Nokia G-010S-A"], b)
        d = scen(R, "cig_uboot_sps_map", uboot="cig", env=env_base(), census=OCC, cmdline=SPS_MAP)
        # TASKS #890: the G-010S-A's U-Boot with this firmware's map (its converted layout) is no conflict
        check("board.cig_uboot_sps_map_converted_layout", S(d)["board"]["verdict"] == "converted_layout" and
              S(d)["board"]["id"] == "cig", S(d).get("board"))
    else:
        print("SKIP board.cig_certain (no G-010S-A U-Boot: SID_CIG_UBOOT) — the map-only row below covers the cig table")
    d = scen(R, "cig_map", env=env_base(), census=OCC, cmdline=CIG_MAP)
    b = S(d).get("board", {})
    check("board.cig_likely", b.get("verdict") == "likely" and b.get("id") == "cig" and b["fits"] == ["Nokia G-010S-A"], b)
    g_converted(R)
    d = scen(R, "no_cmdline", env=e, census=rec)
    check("board.no_cmdline", "cmdline_unreadable" in S(d)["errors"] and S(d)["board"]["verdict"] == "unknown",
          S(d).get("errors"))
    d = scen(R, "fits_unmeasured", env=e, cmdline=SPS_MAP)
    check("board.fits_all_when_unmeasured", S(d)["board"]["fits"] == ["Huawei MA5671A", "Nokia G-010S-P", "FS GPON-ONU-34-20BI"],
          S(d).get("board"))


def g_converted(R):
    """W1183: the G-010S-A after g010sa.sh convert — certain + converted, and every piece of the conversion load-bearing"""
    G = g010sa_sim()
    sticks = json.load(open(os.path.join(NG, "src", "stick_id", "sticks.json"), encoding="utf-8"))
    cig_sha = [b for b in sticks["boards"] if b["id"] == "cig"][0]["uboot_sha256"][0]
    chip = OCC
    ma0, ma1 = "mtdparts=" + G.MA_MAP0.split("mtdparts=", 1)[1], "mtdparts=" + G.MA_MAP1.split("mtdparts=", 1)[1]
    real = R.uboot["cig"] is not None
    ub, sha = ("cig", None) if real else ("cig_syn", cig_sha)
    if not real:
        print("NOTE board.cig_converted_*: no G-010S-A U-Boot (SID_CIG_UBOOT) — a synthetic one with the row's sha256, host only")

    def B(name, env, cmdline, **kw):
        d = scen(R, "conv_" + name, uboot=ub, sha=sha, env=env, cmdline=cmdline, census=chip, **kw)
        return S(d).get("board", {}), d

    b, d = B("image1", converted_env(G), ma1)
    check("board.cig_converted", b.get("verdict") == "certain" and b.get("id") == "cig" and b.get("converted") is True and
          b["uboot"]["match"] == "cig" and b["flash_map"]["match"] == "cig" and b["flash_map"]["sizes_k"] == [256, 512, 7424, 8192]
          and b.get("model") == "Nokia G-010S-A" and b["uboot"]["release"] == "2015.04-lantiq-gpon-1.3.6.1", b)
    b, _ = B("image0", converted_env(G, committed_image="0"), ma0)
    check("board.cig_converted_image0", b.get("verdict") == "certain" and b.get("converted") is True and b.get("id") == "cig", b)
    b, _ = B("restoring", converted_env(G, phase="restoring"), ma1)
    check("board.cig_converted_restoring", b.get("verdict") == "certain" and b.get("converted") is True, b)
    for nm, env in (("no_reset", converted_env(G, select_image=G.SELECT_MA)),
                    ("kernel1", converted_env(G, kernel1_offs="0x6C0000")),
                    ("addmtdparts1", converted_env(G, addmtdparts1="setenv mtdparts " + G.NOKIA_MAP1)),
                    ("no_select", converted_env(G, select_image=None))):
        # TASKS #890: without one of the conversion's boot settings the map is still this firmware's layout on the board the
        # U-Boot names (converted another way) — converted_layout, never a conflict; `converted` stays g010sa.sh's own
        b, _ = B(nm, env, ma1)
        check("board.cig_converted_needs_" + nm, b.get("verdict") == "converted_layout" and b.get("converted") is False and
              b.get("id") == "cig" and b["uboot"]["match"] == "cig" and b["flash_map"]["match"] == "sps" and
              b.get("model") == "Nokia G-010S-A", b)
    # TASKS #890: the report that raised it (a G-010S-A converted by another way, r702): its own env and command line with the
    # row's U-Boot — converted_layout, and the summary line says what it is
    rep = os.path.join(R.a.tester_logs or "", "2026-12-07_r702_cn_friend7_g010sa", "BUILD.scrubbed.txt")
    if os.path.isfile(rep):
        renv, rcmd = corpus_env(rep)
        root = tree(R.a.work, "conv_cn_friend7", cmdline=rcmd, census=chip)
        d, _ = R.host(root, R.uboot[ub], R.env_file(renv), sha=sha)
        b = S(d).get("board", {})
        check("board.cig_converted_layout_report", b.get("verdict") == "converted_layout" and b.get("id") == "cig" and
              b.get("converted") is False and b.get("model") == "Nokia G-010S-A", b)
        t, _ = R.host(root, R.uboot[ub], R.env_file(renv), json_out=False, sha=sha)
        check("board.cig_converted_layout_text", t is not None and t.startswith("Board:   CIG (Nokia G-010S-A)") and
              "- converted_layout (U-Boot matches; the flash map is this firmware's layout, as after the G-010S-A layout conversion (g010sa.sh), with "
              "other boot settings)" in t and "conflicting" not in t.split("\n", 1)[0], t)
    else:
        check("board.cig_converted_layout_report_present", False, rep)
    b, _ = B("other_map", converted_env(G), "mtdparts=sflash:256k(uboot)ro,512k(uboot_env),6144k(image0),9472k(linux)")
    check("board.cig_converted_needs_map", b.get("verdict") == "likely" and b.get("converted") is False and
          b.get("id") == "cig" and b["flash_map"]["match"] is None, b)
    b, _ = B("stock", dict(G.CIG_ENV), "mtdparts=" + G.NOKIA_MAP0.split("mtdparts=", 1)[1])
    check("board.cig_unconverted_certain", b.get("verdict") == "certain" and b.get("converted") is False and
          b["flash_map"]["match"] == "cig", b)
    # the converted env never decides by itself: no U-Boot, or another board's U-Boot
    d = scen(R, "conv_no_uboot", env=converted_env(G), cmdline=ma1, census=chip)
    b = S(d).get("board", {})
    check("board.converted_env_without_uboot", b.get("verdict") == "likely" and b.get("id") == "sps" and
          b.get("converted") is False, b)
    d = scen(R, "conv_tw_uboot", uboot="tw", env=converted_env(G), cmdline=ma1, census=chip)
    b = S(d).get("board", {})
    check("board.converted_env_other_uboot", b.get("verdict") == "conflicting" and b.get("converted") is False, b)
    # the summary says how it knows
    root = tree(R.a.work, "conv_text", cmdline=ma1, census=chip)
    t, _ = R.host(root, R.uboot[ub], R.env_file(converted_env(G)), json_out=False, sha=sha)
    check("board.cig_converted_text", t is not None and "CIG (Nokia G-010S-A)" in t and "- certain (U-Boot matches; the flash "
          "map and the boot settings are those of the G-010S-A layout conversion (g010sa.sh))" in t and
          "Model:   Nokia G-010S-A" in t, t)


# ------------------------------------------------------------------------------------------------ eeprom
def g_eeprom(R):
    """W1291: the EEPROM verdict is mod_sfp_i2c's census of the router's I2C bus, nothing else"""
    e = env_base(gSerial="HWTC" + CAN["gserial"], sfp_a0_low_128=a0_image())
    for name, kw, verdict, basis, census, safety in (
            ("occupied", dict(census=OCC), "chip", "census", {"a0": "occupied", "a2": "free"}, "ok"),
            ("free", dict(census=FREE), "emulated", "census", {"a0": "free", "a2": "free"}, "ok"),
            ("unknown", dict(census=("unknown", "unknown")), "undecided", "census", {"a0": "unknown", "a2": "unknown"}, "ok"),
            ("a2_occupied", dict(census=("occupied", "occupied")), "chip", "census", {"a0": "occupied", "a2": "occupied"}, "ok"),
            ("not_run", dict(census="notrun"), "not_measured", "none", None, "unknown"),
            ("not_measured", dict(census="notmeasured"), "not_measured", "census", None, "unknown"),
            ("no_view", dict(), "not_measured", "none", None, "unknown"),
            ("collision", dict(census=FREE, contention=(1, 0), foreign=(2, 0)), "emulated", "census",
             {"a0": "free", "a2": "free"}, "collision"),
            ("collision_a2", dict(census=OCC, contention=(0, 1), foreign=(0, 2)), "chip", "census", {"a0": "occupied", "a2": "free"},
             "collision"),
            ("contention_alone", dict(census=FREE, contention=(1, 0)), "emulated", "census", {"a0": "free", "a2": "free"}, "ok"),
            ("contention_other_bank", dict(census=FREE, contention=(1, 0), foreign=(0, 2)), "emulated", "census",
             {"a0": "free", "a2": "free"}, "ok")):
        d = scen(R, "ee_" + name, env=e, cmdline=SPS_MAP, **kw)
        ee = S(d).get("eeprom", {})
        got = (ee.get("verdict"), ee.get("basis"), ee.get("census"), S(d).get("safety"))
        check("eeprom.%s" % name, got == (verdict, basis, census, safety), got)
    # TASKS #893 b: chip_valid = module data by the identifier alone; chip_cc_ok = both checksums right — two facts, each its own
    for name, chip, want, cc in (("chip_valid", chip_image(True), True, True), ("chip_invalid", chip_image(False), False, True),
                                 ("chip_badcc", chip_image(True, cc=False), True, False),
                                 ("chip_badext", chip_image(True, ext=False), True, False), ("chip_none", None, None, None)):
        d = scen(R, "ee_" + name, env=e, cmdline=SPS_MAP, census=OCC, chip=chip)
        ee = S(d)["eeprom"]
        check("eeprom.%s" % name, ee.get("chip_valid") is want and ee.get("chip_cc_ok") is cc and "chip_cc_ok" in ee, ee)
    # TASKS #783 + #886: the chip's six vendor fields on a chip board, user class; absent on a chip-less one; the serial only in
    # user_set.chip_sn (shown on the unit) and gone from the document stripped without consent
    CHIP_KEYS = ("chip_vendor", "chip_pn", "chip_oui", "chip_rev", "chip_date", "chip_sn")
    d = scen(R, "ee_chip_text", env=e, cmdline=SPS_MAP, census=OCC, chip=chip_image(True))
    us = S(d).get("user_set", {})
    check("eeprom.chip_text", tuple(us.get(k) for k in CHIP_KEYS) ==
          ("FENGHUA", "GPONSFPSTICK", "00:90:65", "1A", "190305", CHIP_SN.decode()), us)
    rest = json.loads(json.dumps(d))
    S(rest)["user_set"].pop("chip_sn", None)
    check("eeprom.chip_serial_only_chip_sn", "QZ3CANARY" not in json.dumps(rest), us)
    nc = SC.strip_personal(json.loads(json.dumps(d)), "stick_id", keep_personal=False)
    check("eeprom.chip_text_personal", not any(x in json.dumps(nc) for x in ("FENGHUA", "GPONSFPSTICK", "00:90:65", "190305",
                                                                              "QZ3CANARY")), S(nc).get("user_set"))
    d = scen(R, "ee_chip_text_blank", env=e, cmdline=SPS_MAP, census=OCC, chip=chip_image(True, oui=b"\0\0\0", rev=b"", date=b""))
    us = S(d).get("user_set", {})
    check("eeprom.chip_text_blank", [us.get(k, 0) for k in ("chip_oui", "chip_rev", "chip_date")] == [None] * 3, us)
    d = scen(R, "ee_chip_text_chipless", env=e, cmdline=SPS_MAP, census=FREE, chip=chip_image(True))
    us = S(d).get("user_set", {})
    check("eeprom.chip_text_chipless", all(k in us and us[k] is None for k in CHIP_KEYS), us)
    ee = S(d).get("eeprom", {})
    check("eeprom.chip_bytes_chipless", [ee.get(k, 0) for k in ("chip_br", "chip_diag", "chip_sff8472")] == [None] * 3, ee)
    # W1451 EE: what the chip STATES to the router (raw A0h bytes 12 / 92 / 94), in the document and in the logger's text line —
    # whether a router reads the live readings at A2h at all rests on them
    for name, kw, words in (("ddm", dict(), "declares digital diagnostics: a router may read"),
                            ("no_ddm", dict(diag=0x00), "declares no digital diagnostics"),
                            ("no_compl", dict(compl=0), "declares no digital diagnostics")):
        img = chip_image(True, **kw)
        d = scen(R, "ee_chip_bytes_" + name, env=e, cmdline=SPS_MAP, census=OCC, chip=img)
        ee = S(d).get("eeprom", {})
        check("eeprom.chip_bytes_%s" % name, (ee.get("chip_br"), ee.get("chip_diag"), ee.get("chip_sff8472")) ==
              (img[12], img[92], img[94]), ee)
        t, p = R.host(tree(R.a.work, "ee_chip_text_" + name, cmdline=SPS_MAP, census=OCC, chip=img), None, R.env_file(e),
                      json_out=False)
        line = next((x for x in (t or "").splitlines() if x.startswith("EEPROM:")), "")
        check("eeprom.chip_text_line_%s" % name, words in line and "1300 MBd" in line and "0x%02x" % img[92] in line, line or
              (p.stderr[-300:] if p else None))
    t, p = R.host(tree(R.a.work, "ee_chip_text_invalid", cmdline=SPS_MAP, census=OCC, chip=chip_image(False)), None,
                  R.env_file(e), json_out=False)
    line = next((x for x in (t or "").splitlines() if x.startswith("EEPROM:")), "")
    check("eeprom.chip_text_line_invalid", "without valid module data" in line and "declares" not in line, line)
    t, p = R.host(tree(R.a.work, "ee_chip_text_badcc", cmdline=SPS_MAP, census=OCC, chip=chip_image(True, cc=False)), None,
                  R.env_file(e), json_out=False)
    line = next((x for x in (t or "").splitlines() if x.startswith("EEPROM:")), "")
    check("eeprom.chip_text_line_badcc", "with module data, checksum wrong" in line and "valid module data" not in line, line)
    d = scen(R, "ee_stats_no_census", env=e, cmdline=SPS_MAP, stats="engine: tc\nstate: present\n")
    check("eeprom.stats_without_census", "sfp_stats_no_census" in S(d)["errors"] and S(d)["eeprom"]["verdict"] == "not_measured",
          S(d).get("errors"))
    # the env never moves the verdict (W1060's "undetermined" from a missing stored image is gone): a G-010S-P's env + free = emulated
    g = env_base(ethaddr="00:06:b5:" + CAN["mac"], nSerial="ALCL" + CAN["nserial"])
    d = scen(R, "ee_env_never_decides", env=g, cmdline=SPS_MAP, census=FREE)
    check("eeprom.env_never_decides", S(d)["eeprom"]["verdict"] == "emulated", S(d).get("eeprom"))
    d = scen(R, "ee_unmeasured_fits", env=g, cmdline=SPS_MAP, census=("unknown", "unknown"))
    check("eeprom.unmeasured_fits_every_model", sorted(S(d)["board"]["fits"]) == sorted(S(d)["board"]["models"]),
          S(d).get("board", {}).get("fits"))
    d = scen(R, "ee_free_fits", env=e, cmdline=SPS_MAP, census=FREE)
    check("eeprom.free_fits_emulated_models", "Nokia G-010S-P" not in S(d)["board"]["fits"] and
          "Huawei MA5671A" in S(d)["board"]["fits"], S(d).get("board", {}).get("fits"))
    # the model (W1169): HWTC marks + emulated -> the MA5671A (maker); a chip + no marks -> the only fit, the G-010S-P (eeprom);
    # emulated + no marks -> MA5671A and FS both fit, no model
    for name, env, kw, model, basis in (
            ("model_huawei", e, dict(census=FREE), "Huawei MA5671A", "maker"),
            ("model_chip", env_base(), dict(census=OCC), "Nokia G-010S-P", "eeprom"),
            ("model_two_fit", env_base(sfp_a0_low_128=a0_image()), dict(census=FREE), None, None),
            ("model_g010sp_marks", env_base(omci_version="3FE56853BOPD09"), dict(census=OCC), "Nokia G-010S-P", "maker"),
            ("model_g010sp_unmeasured", env_base(omci_version="3FE56853BOPD09"), dict(census=("unknown", "unknown")),
             "Nokia G-010S-P", "maker"),
            # census unknown: every model fits, so only a MARK could name one — a version without the marker's prefix is none
            # (W1291 moved it off census FREE, where the G-010S-P never fits and the case could not tell a mark from none)
            ("model_cloned_version_is_no_mark", env_base(omci_version="V5R022C00S378"), dict(census=("unknown", "unknown")),
             None, None)):
        d = scen(R, "ee_" + name, env=env, cmdline=SPS_MAP, **kw)
        b = S(d).get("board", {})
        check("eeprom.w1169_%s" % name, (b.get("model"), b.get("model_basis")) == (model, basis),
              (b.get("model"), b.get("model_basis"), S(d).get("maker")))


# ------------------------------------------------------------------------------------------------ corpus
# the maker / EEPROM verdict per tester report: corpus_pins.json (TASKS #715: rows by hand from the design's table, rows added by
# `sid_test.py --pin DIR` — which tester_report.py --file runs — with the core's own evidence)
PINS_FILE = os.path.join(HERE, "corpus_pins.json")


def corpus_pins(path=PINS_FILE):
    """[(compiled match, row)] in file order (the FIRST matching row decides); a malformed file is BROKEN PROBE"""
    try:
        rows = json.load(open(path, encoding="utf-8"))["pins"]
        return [(re.compile(r["match"]), r) for r in rows if r["maker"]]
    except (OSError, ValueError, KeyError, TypeError, re.error) as e:
        broken("%s: %s" % (path, e))


def pin_of(tag, pins):
    return next((r for rx, r in pins if rx.search(tag)), None)


def corpus_env(path):
    t = open(path, encoding="utf-8", errors="replace").read()
    m = re.search(r"^===== fw_printenv \(whole environment[^\n]*\n(.*?)(?=^===== )", t, re.M | re.S)
    c = re.search(r"^===== /proc/cmdline =====\n([^\n]*)", t, re.M)
    if not m or "=" not in m.group(1):
        return None, None
    return m.group(1), (c.group(1) if c else "")


def g_corpus(R):
    if not R.a.tester_logs or not os.path.isdir(R.a.tester_logs):
        check("corpus.present", False, "no --tester-logs directory")
        return
    files = sorted(glob.glob(os.path.join(R.a.tester_logs, "*", "*BUILD.scrubbed.txt")))
    pins = corpus_pins(R.a.pins)
    n = 0
    for f in files:
        env, cmd = corpus_env(f)
        if env is None:
            continue
        tag = os.path.basename(os.path.dirname(f))
        row = pin_of(tag, pins)
        if row is None:
            check("corpus.%s.pinned" % tag, False, "a tester report with an env but no pin: file it with "
                  "`port_scoping/scripts/tester_report.py --file` (or `make test-stick_id-pin SID_PIN=%s`)" % tag)
            continue
        n += 1
        corpus_row_check(R, "corpus.%s" % tag, tag, row, env, cmd)
        # (W1291: no EEPROM pin — the verdict is mod_sfp_i2c's census of the router's bus, which no env can stand in for)
    check("corpus.measured", n >= 10, "only %d tester envs found" % n)


def row_expect(row):
    """what a corpus row pins: (maker verdict, maker vendor, board verdict, board id) — the vendor named by the row (`vendor`),
    HWTC for a factory / probably row that names none (the rows written before the r682 tester intake: every one is a Huawei
    stick's), none for an unknown maker; the board `likely sps` unless the row names another (row_board)"""
    want = row["maker"]
    return (want, row.get("vendor", "HWTC") if want in ("factory", "probably") else None) + row_board(row)


def corpus_row_check(R, name, tag, row, env, cmd):
    """the host core over one report's env must give what its row pins (row_expect), and the unit's name when the row names it
    (W1169 `model`) -> True when both hold"""
    got, p = corpus_verdicts(R, tag, env, cmd)
    exp = row_expect(row)
    ok = check(name, got == exp, (got, exp, (p.stderr or "")[-200:]))
    if "model" in row:                                  # W1169: the name the unit is called by
        m = (R.last_doc or {}).get("board", {}).get("model")
        ok = check(name + ".model", m == row["model"], (m, row["model"])) and ok
    return ok


def corpus_verdicts(R, tag, env, cmd):
    """the host core over one report's env: ((maker verdict, vendor, board verdict, board id), the process) — and the core's own
    document as R.last_doc"""
    root = tree(R.a.work, "corpus_" + tag, cmdline=cmd)
    d, p = R.host(root, None, R.env_file(env))
    R.last_doc = S(d)
    got = (S(d).get("maker", {}).get("verdict"), S(d).get("maker", {}).get("vendor"), S(d).get("board", {}).get("verdict"),
           S(d).get("board", {}).get("id"))
    return got, p


def mark_keys(env):
    """the env keys the reference table's factory marks read (sticks.json marks[].key; a key ending in `_` is a prefix)"""
    marks = json.load(open(os.path.join(HERE, "..", "sticks.json")))["marks"]
    names = [ln.split("=", 1)[0] for ln in env.splitlines() if "=" in ln]
    return sorted({k for k in names for m in marks if m.get("key") and (k == m["key"] or (m["key"].endswith("_") and k.startswith(m["key"])))})


def row_board(row):
    """the board a corpus row expects: (verdict, id) — `likely sps` unless a row by hand says otherwise with its `why` (a report
    whose env carries no factory mark cannot name its board: `"board": "unknown"`, 2026-11-08 — Daniil's friend's third unit)"""
    b = (row or {}).get("board", "likely sps").split()
    return (b[0], b[1] if len(b) > 1 else None)


def pin_report(a):
    """TASKS #715: `--pin DIR` — compute the maker verdict of ONE tester report (port_scoping/tester_logs/DIR) with the host
    core, show it and the env keys it rests on, and pin it: a row already matching must pin the same (row_expect, and its model
    when it names one; else REFUSED, rc 1: a human decides whether the core or the pin is wrong); with none, a row for exactly
    this directory is appended to the pins file (--pins, default corpus_pins.json) holding WHAT THE CORE ESTABLISHED — the maker
    verdict, its vendor (factory / probably), the board when it is not `likely sps`, the unit's name when the document gives one —
    so the corpus check holds the row whatever stick it is (the r682 intake, 2026-11-25: a Nokia G-010S-P's report was refused,
    "the corpus check holds HWTC only", because an automatic row named no vendor and the check reads a missing one as HWTC).
    REFUSED (rc 1) only where the identification itself established nothing a row can hold: a `conflicting` maker or board
    (the marks disagree — a person decides, with a `why`), several BUILD files that disagree. No EEPROM verdict (W1291: the
    census of the router's bus, never an env). A report without a whole env needs no pin (rc 0)."""
    R = Runner(a)
    R.last_doc = {}
    d = os.path.join(a.tester_logs, a.pin)
    files = sorted(glob.glob(os.path.join(d, "*BUILD.scrubbed.txt")))
    if not os.path.isdir(d):
        broken("--pin %s: no such tester_logs directory" % a.pin)
    pins = corpus_pins(a.pins)
    seen = set()
    if not files:
        # a report whose logger rotated BUILD.txt out (W1462 IN11: DS8's OMCC 176 report) holds no env at all: say so, as the
        # BUILD-without-env case below does, so `tester_report --file`'s "pinned: stick_id" is never a silent vacuous pass
        print("pin %s: the report holds no BUILD.scrubbed.txt — no env, no stick_id pin needed" % a.pin)
    for f in files:
        env, cmd = corpus_env(f)
        if env is None:
            print("pin %s: %s holds no whole env — no stick_id pin needed" % (a.pin, os.path.basename(f)))
            continue
        got, p = corpus_verdicts(R, a.pin, env, cmd)
        if got[0] is None:
            broken("the host core printed no document for %s: rc %s %s" % (f, p.returncode, (p.stderr or "")[-300:]))
        mk = R.last_doc.get("maker", {}) or {}
        model = (R.last_doc.get("board", {}) or {}).get("model")
        ev = {"marks": [m.get("text") for m in mk.get("marks") or []], "gserial_vendor": mk.get("gserial_vendor"),
              "swlog_entries": mk.get("swlog_entries"), "env_keys": mark_keys(env), "board": "%s %s" % (got[2], got[3])}
        print("pin %s: maker %s (vendor %s), board %s %s, model %s — rests on: marks %s; env keys %s; gSerial vendor %s; "
              "swlog entries %s" % (a.pin, got[0], got[1], got[2], got[3], model, ev["marks"] or "none",
                                    ev["env_keys"] or "none", ev["gserial_vendor"], ev["swlog_entries"]))
        seen.add((got, model, json.dumps(ev, sort_keys=True)))
        why = []
        if got[0] not in ("factory", "probably", "unknown"):
            why.append("maker verdict %r" % got[0])
        if got[2] == "conflicting":
            why.append("board verdict %r" % got[2])
        if why:
            print("pin %s: REFUSED — the identification established nothing a row can hold: %s (a row by hand, with its why)"
                  % (a.pin, "; ".join(why)))
            return 1
    if not seen:
        return 0
    if len(seen) > 1:
        print("pin %s: REFUSED — its BUILD files disagree: %s" % (a.pin, sorted(x[:2] for x in seen)))
        return 1
    got, model, evj = seen.pop()
    row = pin_of(a.pin, pins)
    if row is not None:
        if row_expect(row) == got and row.get("model", model) == model:
            print("pin %s: already pinned by row %r (%s) — agrees" % (a.pin, row["match"], got[0]))
            return 0
        print("pin %s: REFUSED — row %r pins %s, the core says %s: a human decides which is wrong"
              % (a.pin, row["match"], row_expect(row) + (row.get("model"),), got + (model,)))
        return 1
    new = {"match": "^%s$" % re.escape(a.pin), "maker": got[0], "filed": a.pin, "evidence": json.loads(evj)}
    if got[0] in ("factory", "probably"):
        new["vendor"] = got[1]
    if got[2:] != ("likely", "sps"):
        new["board"] = " ".join(x for x in got[2:] if x)
    if model is not None:
        new["model"] = model
    if row_expect(new) != got:                  # the row must hold what was computed (a board id with a blank, a new field)
        print("pin %s: REFUSED — a row cannot hold %s" % (a.pin, got))
        return 1
    doc = json.load(open(a.pins, encoding="utf-8"))
    doc["pins"].append(new)
    tmp = a.pins + ".tmp"
    with open(tmp, "w", encoding="utf-8") as fh:
        fh.write(json.dumps(doc, indent=1, ensure_ascii=False) + "\n")
    os.replace(tmp, a.pins)
    print("pin %s: row added to %s (maker %s%s)" % (a.pin, os.path.relpath(a.pins, TOP), got[0],
                                                    ", vendor %s" % got[1] if "vendor" in new else ""))
    return 0


def g_pin(R):
    """TASKS #715 / the r682 intake (2026-11-25): `--pin` on SYNTHETIC reports (a tester_logs directory and a pins file of the
    group's own under --work; the real corpus_pins.json is never written): a Huawei stick and a Nokia G-010S-P are each pinned on
    what the core establishes — maker, vendor, board, the unit's name — and the corpus check then holds both rows; a second pin
    agrees; a row naming another vendor, a conflicting maker, refuse; the vendor is load-bearing (an ALCL report's row without it
    fails the corpus check: the pre-r684 automatic row's shape, the cause of the refusal)."""
    logs = os.path.join(R.a.work, "pin_logs")
    pins = os.path.join(R.a.work, "pin_pins.json")
    shutil.rmtree(logs, ignore_errors=True)
    os.makedirs(logs)
    with open(pins, "w", encoding="utf-8") as fh:
        json.dump({"about": "sid_test g_pin", "pins": []}, fh)

    def report(tag, env):
        d = os.path.join(logs, tag)
        os.makedirs(d)
        with open(os.path.join(d, "BUILD.scrubbed.txt"), "w", encoding="utf-8") as fh:
            fh.write("===== fw_printenv (whole environment; synthetic) =====\n%s\n===== /proc/cmdline =====\nroot=x %s\n"
                     "===== end =====\n" % ("\n".join("%s=%s" % kv for kv in env.items()), SPS_MAP))

    def pin(tag):
        b = argparse.Namespace(**vars(R.a))
        b.pin, b.tester_logs, b.pins = tag, logs, pins
        # pin_report makes its OWN Runner, whose file counter starts again: in the shared work directory it would write
        # env_1.txt … over the scenarios' own (mips.text_summary then read the last pinned report's env as SCEN[0]'s)
        b.work = os.path.join(R.a.work, "pin_work")
        os.makedirs(b.work, exist_ok=True)
        import io as _io, contextlib
        out = _io.StringIO()
        with contextlib.redirect_stdout(out):
            rc = pin_report(b)
        return rc, out.getvalue()

    def rows():
        return json.load(open(pins, encoding="utf-8"))["pins"]

    hw = env_base(gSerial="HWTC" + CAN["gserial"], swlog_0=SWLOG, sfp_a0_low_128=a0_image())
    nk = env_base(omci_version="3FE56853BOPD09", nSerial="ALCL" + CAN["nserial"])
    report("2099-01-01_r999_huawei", hw)
    report("2099-01-02_r999_nokia", nk)
    report("2099-01-03_r999_conflict", env_base(gSerial="HWTC" + CAN["gserial"], omci_loid=CAN["loid"]))
    report("2099-01-04_r999_nokia_b", nk)
    rc, out = pin("2099-01-01_r999_huawei")
    r = rows()[-1] if rows() else {}
    check("pin.huawei", rc == 0 and (r.get("maker"), r.get("vendor"), r.get("board")) == ("factory", "HWTC", None), (rc, r, out[-300:]))
    rc, out = pin("2099-01-02_r999_nokia")
    r = rows()[-1] if rows() else {}
    check("pin.g010sp_pinned", rc == 0 and (r.get("maker"), r.get("vendor")) == ("probably", "ALCL") and
          r.get("model") == "Nokia G-010S-P" and "REFUSED" not in out, (rc, r, out[-400:]))
    before = open(pins, "rb").read()
    rc, out = pin("2099-01-02_r999_nokia")
    check("pin.again_agrees", rc == 0 and "agrees" in out and open(pins, "rb").read() == before, (rc, out[-300:]))
    rc, out = pin("2099-01-03_r999_conflict")
    check("pin.conflicting_refused", rc == 1 and "REFUSED" in out and open(pins, "rb").read() == before, (rc, out[-300:]))
    doc = json.load(open(pins, encoding="utf-8"))
    doc["pins"].append({"match": "^2099\\-01\\-04_r999_nokia_b$", "maker": "probably", "vendor": "HWTC", "why": "a wrong row"})
    with open(pins, "w", encoding="utf-8") as fh:
        json.dump(doc, fh)
    rc, out = pin("2099-01-04_r999_nokia_b")
    check("pin.other_vendor_refused", rc == 1 and "REFUSED" in out and "a human decides" in out, (rc, out[-300:]))
    # the corpus check over the pinned rows (the same function g_corpus runs): both hold
    held = [rw for rw in rows() if "filed" in rw]
    for rw in held:
        env, cmd = corpus_env(os.path.join(logs, rw["filed"], "BUILD.scrubbed.txt"))
        corpus_row_check(R, "pin.corpus_holds.%s" % rw["filed"], rw["filed"], rw, env, cmd)
    check("pin.corpus_rows", len(held) == 2, [rw.get("filed") for rw in held])
    # NEGATIVE CONTROL — the vendor is load-bearing: the G-010S-P's row without it (the automatic row's shape before the r682
    # intake) is read as HWTC and fails; a mutant that drops `vendor` from new rows is caught here and by pin.g010sp_pinned
    env, cmd = corpus_env(os.path.join(logs, "2099-01-02_r999_nokia", "BUILD.scrubbed.txt"))
    nk_row = [rw for rw in held if rw["filed"] == "2099-01-02_r999_nokia"]
    old_shape = {k: v for k, v in (nk_row[0] if nk_row else {}).items() if k != "vendor"}
    got, _ = corpus_verdicts(R, "2099-01-02_r999_nokia", env, cmd)
    check("pin.vendor_load_bearing", bool(old_shape) and row_expect(old_shape) != got and row_expect(nk_row[0]) == got,
          (got, old_shape and row_expect(old_shape)))


# ------------------------------------------------------------------------------------------------ mips
def strace_lines(err):
    return [l for l in err.splitlines() if re.match(r"^\d+ \w+\(", l)]


def g_mips(R):
    bad = []
    for name, root, ub, ef in SCEN:
        dh, _ = R.host(root, ub, ef)
        dm, pm = R.mips(root, ub, ef)
        if dm is None or pm.returncode != 0 or strip_cost(dm) != strip_cost(dh):
            bad.append((name, pm.returncode, pm.stderr[-200:]))
        th, _ = R.host(root, ub, ef, json_out=False)
        tm, pt = R.mips(root, ub, ef, json_out=False)
        if pt.returncode != 0 or th != tm:
            bad.append((name, "text", pt.returncode))
    check("mips.same_doc", not bad and len(SCEN) > 20, bad[:4])
    # the env layer: a redundant image (copy 1 newer by U-Boot's rule: flags 0/1) = the same verdicts as the text
    env = env_base(gSerial="HWTC" + CAN["gserial"], swlog_0=SWLOG, sfp_a0_low_128=a0_image(), ethaddr="e8:68:19:" + CAN["mac"])
    old = env_base(sfp_a0_low_128=a0_image())
    w = R.a.work
    open(os.path.join(w, "env0.bin"), "wb").write(env_image(old, flag=0))
    open(os.path.join(w, "env1.bin"), "wb").write(env_image(env, flag=1))
    cfg = os.path.join(w, "fw_env.config")
    # RELATIVE device paths (run with cwd = the work dir): the env layer keeps a device path in 96 bytes (uenv_dev.path)
    open(cfg, "w").write("env0.bin 0x0 0x10000 0x10000\nenv1.bin 0x0 0x10000 0x10000\n")
    lock = os.path.join(w, "fw_printenv.lock")
    root = tree(w, "uenv", cmdline=SPS_MAP, census=FREE)
    ub = R.uboot["sps"] or R.uboot["tw"]
    du, pu = R.mips(root, ub, None, extra=["--env-config", cfg, "--env-lock", lock], strace=True, cwd=w)
    dt, _ = R.mips(root, ub, R.env_file(env))
    su, st = strip_cost(du), strip_cost(dt)
    if su:
        su["env"].pop("entries", None)
    if st:
        st["env"].pop("entries", None)
    diff = sorted(k for k in set(su or {}) | set(st or {}) if (su or {}).get(k) != (st or {}).get(k))
    check("mips.uenv_path", du is not None and pu.returncode == 0 and su == st and S(du)["maker"]["verdict"] == "factory",
          (pu.returncode, pu.stderr[-300:] if du is None else [(k, (su or {}).get(k), (st or {}).get(k)) for k in diff]))
    sl = strace_lines(pu.stderr)
    opens = [l for l in sl if re.search(r" open(at)?\(", l)]
    rw = [l for l in opens if re.search(r"O_(WRONLY|RDWR|CREAT|TRUNC|APPEND)", l) and "fw_printenv.lock" not in l]
    writes = [l for l in sl if re.search(r" (write|writev|pwrite64|pwritev)\((\d+)", l) and not re.search(r" (write|writev)\(1,", l)]
    forbidden = [l for l in sl if re.search(r" (ioctl|unlink|unlinkat|rename|renameat2?|mkdir|mkdirat|ftruncate64|truncate64|"
                                            r"fsync|mount|umount2?|chmod|fchmod)\(", l)]
    check("mips.readonly", du is not None and len(sl) > 10 and not rw and not writes and not forbidden and
          any("env1.bin" in l for l in opens), {"rw": rw[:3], "writes": writes[:3], "forbidden": forbidden[:3], "n": len(sl)})
    rcs = []
    for args in (["--bogus"], ["--root"], ["x"]):
        p = subprocess.run([shutil.which(R.a.qemu), R.a.mips] + args, capture_output=True, text=True, timeout=60, env=qenv())
        rcs.append((args, p.returncode, p.stdout == "", "usage: stick_id" in p.stderr))
    check("mips.usage", all(rc == 2 and e and u for _, rc, e, u in rcs), rcs)
    name, root, ub, ef = SCEN[0]
    do, po = R.mips(root, ub, ef, binary=R.a.omng, extra=["stick_id"])
    dm, _ = R.mips(root, ub, ef)
    check("mips.omng_dispatch", do is not None and strip_cost(do) == strip_cost(dm), po.stderr[-300:])
    t, _ = R.mips(root, ub, ef, json_out=False)
    check("mips.text_summary", t.startswith("Board:   ") and "EEPROM:  " in t and "Maker:   factory: Huawei" in t and
          "never decides" in t, t[:600])


# ------------------------------------------------------------------------------------------------ d12
PERSONAL_PLANT = {"nSerial": "QZ9X" + CAN["nserial"], "image_name": "IMGNAMEQZ7", "image0_version": "IMGVERQZ8",
                  "image1_version": "IMGVERQZ9", "sfp_a0_low_128": None}


def g_d12(R):
    env = env_base(gSerial="HWTC" + CAN["gserial"], swlog_0=SWLOG, ethaddr="e8:68:19:" + CAN["mac"],
                   omci_loid=CAN["loid"], omci_lpwd=CAN["lpwd"], nSerial=PERSONAL_PLANT["nSerial"],
                   image_name=PERSONAL_PLANT["image_name"], image0_version=PERSONAL_PLANT["image0_version"],
                   image1_version=PERSONAL_PLANT["image1_version"], sfp_a0_low_128=a0_image("VENDQZ5", "PNQZ6"))
    # the chip's own texts (user class, TASKS #783) carry two more personal plants: a chip board (census occupied)
    root = tree(R.a.work, "d12", cmdline=SPS_MAP, census=OCC, chip=chip_image(True, b"CHIPVQZ4", b"CHIPPQZ2"))
    ub = R.uboot["sps"] or R.uboot["tw"]
    ef = R.env_file(env)
    d, p = R.mips(root, ub, ef)
    if d is None:
        check("d12.doc", False, p.stderr[-300:])
        return
    f = os.path.join(R.a.work, "d12_doc.json")
    open(f, "w").write(p.stdout)
    canaries = [CAN["gserial"], CAN["nserial"], CAN["mac"], CAN["npw"], CAN["goi"], CAN["loid"], CAN["lpwd"]]
    errs = SC.validate_doc(d, "stick_id", canaries)
    check("d12.schema_canaries", not errs, errs[:4])
    # D40 (user 2026-11-17, W1335): the nSerial's 4-letter maker code is diagnostic — KEPT without consent (asserted below);
    # the personal plants are the user-class texts: image names / versions, the stored EEPROM's and the chip's (its serial too)
    planted = ["IMGNAMEQZ7", "IMGVERQZ8", "IMGVERQZ9", "VENDQZ5", "PNQZ6", "CHIPVQZ4", "CHIPPQZ2", CHIP_SN.decode()]
    check("d12.personal_present_on_unit", all(x in p.stdout for x in planted), [x for x in planted if x not in p.stdout])
    nc = SC.strip_personal(json.loads(p.stdout), "stick_id", keep_personal=False)
    nct = json.dumps(nc)
    check("d12.strip_no_consent", not any(x in nct for x in planted) and S(nc)["maker"]["verdict"] == "factory" and
          S(nc)["board"]["verdict"] in ("certain", "likely") and S(nc)["user_set"].get("mac_oui") == "E8:68:19" and
          S(nc)["user_set"].get("nserial_vendor") == "QZ9X",
          ([x for x in planted if x in nct], S(nc)["user_set"].get("nserial_vendor")))
    kc = json.dumps(SC.strip_personal(json.loads(p.stdout), "stick_id", keep_personal=True))
    check("d12.strip_consent_keeps", all(x in kc for x in planted), [x for x in planted if x not in kc])
    strip = os.path.join(os.path.dirname(R.a.mips), "omng_strip")
    if os.path.exists(strip):
        q = subprocess.run([shutil.which(R.a.qemu), strip, SCHEMA, "stick_id", f], capture_output=True, text=True, timeout=60,
                           env=qenv())
        try:
            same = json.loads(q.stdout) == nc
        except ValueError:
            same = False
        check("d12.omng_strip_no_consent", q.returncode == 0 and not any(x in q.stdout for x in planted) and same,
              (q.returncode, q.stdout[:300], q.stderr[-200:]))
    else:
        check("d12.omng_strip_present", False, strip)
    t, pt = R.mips(root, ub, ef, json_out=False)
    leak = [x for x in planted + canaries if x in t]
    check("d12.text_summary_diagnostic_only", pt.returncode == 0 and not leak and "Maker:   factory: Huawei" in t, (leak, t[:400]))


def g_fuzz(R):
    name, root, ub, ef = SCEN[0]
    p = subprocess.run([R.a.host, "--fuzz", "3000", "--root", root, "--env-text", ef] + (["--uboot", ub] if ub else []),
                       capture_output=True, text=True, timeout=600)
    check("fuzz.host_core", p.returncode == 0 and "fuzz ok 3000" in p.stdout, (p.returncode, p.stderr[-400:]))


def json_only(a):
    R = Runner(a)
    env = env_base(gSerial="HWTC" + CAN["gserial"], swlog_0=SWLOG, ethaddr="e8:68:19:" + CAN["mac"], omci_loid=CAN["loid"],
                   sfp_a0_low_128=a0_image(), nSerial="HWTC" + CAN["nserial"])
    root = tree(a.work, "json", cmdline=SPS_MAP, census=FREE)
    d, p = R.mips(root, R.uboot["tw"], R.env_file(env))
    if d is None or p.returncode != 0:
        broken("the applet printed no document: rc %s %s" % (p.returncode, p.stderr[-300:]))
    out = os.path.join(a.status_json, "stick_id")
    os.makedirs(out, exist_ok=True)
    open(os.path.join(out, "stick_id.json"), "w").write(p.stdout)
    can = [CAN["gserial"], CAN["nserial"], CAN["mac"], CAN["npw"], CAN["goi"], CAN["loid"]]
    open(os.path.join(out, "stick_id.canaries"), "w").write("".join(c + "\n" for c in can))
    errs = SC.validate_doc(d, "stick_id", can)
    print("%s schema.status_json %s" % ("PASS" if not errs else "FAIL", errs[:3]))
    return 0 if not errs else 1


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--host")
    ap.add_argument("--mips")
    ap.add_argument("--omng")
    ap.add_argument("--qemu", default="qemu-mips-static")
    ap.add_argument("--work", required=True)
    ap.add_argument("--tester-logs")
    ap.add_argument("--real")
    ap.add_argument("--only")
    ap.add_argument("--json-only", action="store_true")
    ap.add_argument("--status-json")
    ap.add_argument("--pin", metavar="DIR", help="pin ONE tester report's stick_id verdict (TASKS #715; needs --host, --tester-logs)")
    ap.add_argument("--pins", default=PINS_FILE, help="the corpus pins file (default test/corpus_pins.json; the pin group writes its own)")
    a = ap.parse_args()
    a.work = os.path.abspath(a.work)
    os.makedirs(a.work, exist_ok=True)
    # W912: every scenario path goes through a SHORT symlink, so the verdict does not depend on where the tree lives — in a git
    # worktree the work dir is long enough that stick_id's 160-byte --uboot buffer (g_dev) cut `<root>/no-uboot` to a directory
    # prefix (open() of a directory succeeds, so mips said uboot_too_big where the host said uboot_open_failed: mips.same_doc)
    link = "/tmp/sid_test.%d" % os.getpid()
    if os.path.lexists(link):
        os.unlink(link)
    os.symlink(a.work, link)
    import atexit
    atexit.register(lambda: os.path.lexists(link) and os.unlink(link))
    a.work = link
    if a.pin:
        if not a.host or not os.access(a.host, os.X_OK) or not a.tester_logs:
            broken("--pin needs --host and --tester-logs")
        return pin_report(a)
    if a.json_only:
        if not (a.mips and a.status_json):
            broken("--json-only needs --mips and --status-json")
        return json_only(a)
    groups = (a.only or "maker,board,eeprom,user,corpus,pin,mips,d12,fuzz").split(",")
    if not a.host or not os.access(a.host, os.X_OK):
        broken("no host core (--host)")
    if any(g in groups for g in ("mips", "d12")) and (not a.mips or not shutil.which(a.qemu)):
        broken("the mips groups need --mips and qemu")
    R = Runner(a)
    if any(g in groups for g in ("mips", "fuzz")):             # they rerun the scenarios: build them first
        groups = list(dict.fromkeys(["maker", "board", "eeprom"] + groups))
    if "maker" in groups or "user" in groups:
        g_maker(R)
    if "board" in groups:
        g_board(R)
    if "eeprom" in groups:
        g_eeprom(R)
    if "corpus" in groups:
        g_corpus(R)
    if "pin" in groups:
        g_pin(R)
    if "mips" in groups:
        g_mips(R)
    if "d12" in groups:
        g_d12(R)
    if "fuzz" in groups:
        g_fuzz(R)
    if RESULTS["n"] == 0:
        broken("no check ran")
    print("sid_test: %d checks, %d FAIL%s" % (RESULTS["n"], RESULTS["fail"],
                                             (" (" + ", ".join(RESULTS["failed"][:12]) + ")") if RESULTS["fail"] else ""))
    return 1 if RESULTS["fail"] else 0


if __name__ == "__main__":
    sys.exit(main())
