#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""gpon_boot_xdiff.py — does the native bring-up hand the GPON drivers the same IOCTL STREAM, byte for byte, as today's boot
scripts? (W889, TASKS #657 step B; W884 §5.3 "L2". L1, the script-level stream, is vendor_init_equiv.py --native.)

usage: gpon_boot_xdiff.py [--ref-rev REV] [--old-rev R | --old-dir D] [--native-from DIR | --shim] [--case RX] [--all]
                          (pin --ref-rev / --old-rev to the commits BEFORE the change once it is committed: HEAD moves)
                          [--work DIR] [-v]
       gpon_boot_xdiff.py --selftest [--ref-rev REV] [--work DIR]

WHY: L1 sees driver WORDS (the box's stubs log argv); the driver sees BYTES — the CLI text with its trailing space, config_apply's
SET structs and laser tables, the sfp_eeprom requests. L2 runs REAL code on both sides below one fake driver and compares those
bytes in their boot order.
HOW: vendor_init_equiv's box (a copy of the staging rootfs under qemu-mips, unshare + chroot) booting the WHOLE GPON chain in rc.d
order (vie_native's runner: every GPON S link as procd runs it; the image's real uboot-tools on a FILE env), but with the four
driver-facing programs REAL instead of logging stubs — built by tools/gpon_boot_xdiff/gbx.mk from each side's own sources:
  onu, optic, config_onu   the shipped applet sources as standalone programs + tools/gpon_boot_xdiff/gbx_dev.c, ONE fake
                           /dev/onu0 + /dev/optic0 for all three (-Wl,--wrap open/close/ioctl): every ioctl on those fds is one
                           line of /out/ioctl.log (CLI text in brackets, trailing space visible; typed requests with every payload
                           byte; config_apply's table rows whole); config_onu is NOT the sandbox build (its gpon_cli is the
                           shipped path) and has MTD switch 0;
  sfp_i2c                  build/mips/sfp_i2c.sbx (its device seam is W472's fakedev.c: the mod_sfp_i2c ABI, plus its own
                           onu / optic / i2c ioctls), whose log is symlinked to the same /out/ioctl.log — so the one file is the
                           boot's ordered ioctl stream across /dev/onu0, /dev/optic0, /dev/sfp_eeprom0|1 and /dev/i2c-0.
REFERENCE = today's scripts (vie_native's: --old-rev, default the openwrt checkout's HEAD; --old-dir) + the programs built from
omci-utils-ng at --ref-rev (default HEAD; `git archive` into the work dir, this tool's gbx.mk + gbx_dev.c copied in);
NEW = the working tree's native pair (or --native-from DIR's, or --shim: the selftest's shim) + the programs of the working tree.
Replies are fixtures both sides read (FIX below: the CLI answers, nothing for typed reads = zeros); the recorder is stateless,
so a word sent from its own process (reference) and from one process (native) gets the same answer.
COMPARED: (1) the ioctl stream, every line, in order (fakedev's pid/tid and fd numbers normalised; the sender column dropped);
(2) the U-Boot env image, both copies; (3) every file under /etc /tmp /sys + /dev/kmsg (vie_native's rules: init.d / rc.d are
L1's axis, the random cred_change salt and pids normalised, kmsg as kernel lines + the syslog messages as a multiset). The ONLY
declarations are those that reach a driver byte or a file L2 reads: D-12 (W908 F-J, #658: the lct step is the Save & Apply's
LCT MAC code, which reads the port's row back — one `lanpmcg N` right before the `lan_port_mac_cfg_set N …` of the same
port, new-only), D-14 (W908 — RETIRED by W1036: the LCT port is netifd's device again, `device` else `ifname`, and the "neither
… nor …" line lct.sh's own, so lct_ifname_only / lct_none compare equal; its code declares nothing without the W908 line), D-23
(W1036: the lct step ends with the env's ipaddr / netmask / gatewayip made equal to network.lct — the new side's "Setting …" lines
new-only, the env's CURRENT copies compared without those three variables, the Save & Apply record not compared), D-11 (boot.json / boot.steps new-only), D-9 (a failed gtccs
logged without the password words — syslog), D-1 "never globbed" (a CLI text whose words the reference's shell expanded
against / — vie_native.glob_equiv word by word: npw_glob), and with --all vie_native's per-case ones (D-7: the pin requests as a
multiset in the two `pin_cfg.sh disabled` cases; the `ip=` glob cases' lct address), and on every case vie_native's D3_NAMES
(W927: each side's /etc/config under its own option names — the reference stock2's, a native side the 7.5.1 names it reads —,
compared under the reference's; case d3_distinct), and D-17 (W949: where the reference's env holds ploam_emergency_stop_state
and the new side logs that it moved it — that one line new-only, /etc/omci-ng/ploam_emergency_stop_state holding the old
reader's value, the env's current copy the reference's without the variable; the other copy and the flags are the writes'
order, not compared), and D-20 (W1000: the boot without an LCT address — the reference's misspelled `[lct.sh] Invaild ip
address …` line and the new side's `[config_onu] No LCT address …` line, one for one; declared only where the reference HAS the
lct.sh line — a native reference's own config_onu line is compared as it is), and D-31 (W1433 AU3, vie_native.d31's
pair: lct.sh's `Setting Lct Proto back to static ... uci set network.lct.proto=static`, which set nothing, and the new side's
`[config_onu] The LCT interface's protocol is <proto>, not static: left as configured.` line, as many times on each side; the
reference's text is the same in a script and a native reference, so it is declared for both), and D-21 (W1023 — W1020 O3; W1026, vie_native.d21
— the ONE model, L1 calls it too: the onu step's gtccs / gtci / psmcs / gpei / gpe_tod_nmea_cfg_set CLI texts with every empty or
refused option at the registry's default, equal only where the new text is exactly that rule over the case's configuration and the
reference's those values with the empty ones dropped; each refusal's syslog line and boot.refused row new-only, confirmed by the new
config_onu's key_check — cases omcid.sh:no_onu, omcid.sh:no_gpon, d3_distinct), D-28 (W1291: E1, the i2c-0 check and its record
gone, the banks from the census — d28_stream), and D-26 (W1169, RETIRED with W1291 — W1182:
sfp_i2c's EEPROM check says what it saw in one syslog line and its record sfp_i2c.hw_eeprom gains ` acks=<hex>`; declared only
where the reference has neither, each line the form of the record's verdict, at most one per `-d yes`, the record the
reference's text + exactly that token; the box's i2c-0 cannot be addressed, so every case is `nobus` and the scan of
0x51..0x57 is not exercised here — sbx_diff's `W1169 scan` is its axis), and D-27 (W1238 / W1243 S5, DEVIATIONS §G "the EEPROM
serves correct checksums", SFP-CC; W1255: r682's bless failed every boot case on it): `sfp_i2c -d yes` loads its EEPROM images
with their checksums the sums of their bytes (the built-in defaults: stock2's A0 CC_BASE / CC_EXT 00 / 00 and A2 CC_DMI ff), so a
`set` load pair may differ ONLY at A0 63 / 95, A2 95 with the new side's bytes the sums (sbx_diff's SFP-CC rule), and the run record
sfp_i2c.br (compared as text) only at its base's CC_BASE, the new one the sum — per line; any other byte stays a difference.
And D-29 (DEVIATIONS §G "MAC one home"; vie_native.d29_files — the ONE model, L1 calls it too; GX1: r684's trial failed case
lct.sh:nomac_flash on it): the reference's lct.sh copied the LCT MAC into network.lct.macaddr and a flash boot with ip= committed
it to /etc/config/network; the new boot writes no copy. Declared only where the reference's lct section holds exactly ONE
`option macaddr` line the new one lacks, the files otherwise equal, its value the MAC the reference's ioctl stream wrote with
`lan_port_mac_cfg_set` (handed to the model in its stub-stream words: L2 runs the real onu); the uncommitted delta alike
(tmp/.uci/network holding only network.lct.macaddr lines, the new side none) — any other shape stays a difference.
And D-33 (W1437 SO2; DEVIATIONS §B B64, §G "start offset option"; vie_native.d33_word / d33_files — the ONE model): the knob
phase's start-offset knob writes the option's word, or the option table's default (gpon_keys.h .def) over the box's driver
default (off), and logs ONE line — declared only where the reference has none: that syslog line once (each side's whole kmsg
view, also where a case does not compare it), its text the knob's for the new side's configuration (its place is L1's axis,
vie_native.d33_stream), and the parameter file holding exactly that word; any other count, text or value stays a difference.
And D-34 (W1441 LP, TASKS #868; DEVIATIONS §G "The native bring-up"; vie_native.d34_stream — the ONE model, L1 calls it too): the
lan step's `lanpcs` CLI text for LAN port 0 under sgmii_mode auto carries THE host lane's duplex / flow / speed / autoneg words
(omci-utils-ng src/common/omng_host_lane.h, read by the model) where lan.sh's auto decode sent `0 0 0` and `3` — that one line pair,
every other byte the reference's, declared only where the new stream holds the rewritten text exactly as often.
And D-35 (W1457 UC, TASKS #835): `config_onu init` starts the migration table's read-only mode (gpon_config_migrate
--report-retired, detached: it changes no file, no env and no driver byte) and it says each RETIRED option the configuration still
sets in one syslog line — new-only (the box's cases set stock2's retired options: omci_iop_mask, …). Declared only where the
reference has none, each line once (x1) and naming an option the new side's configuration file holds; a line that may not have
landed before the box's snapshot (the report runs beside the bring-up) is no difference.
D-2 (no /dev/optic0) is L1's new-only case, not run here.
Anything else that differs is a FAIL.
FIRST RESULT: port_scoping/a4_specs/W889_native_bringup_proof.md §7.
CASES: L2_CASES (base, env shapes that change driver arguments, a flash ip=, a recovered goi_config, the env copies differing) or
--all (every vie_native case).
--selftest — the controls follow the REFERENCE's shape (W919). A SCRIPT reference (the suites' pinned pre-switch 30d6b5b9): c1 the
reference against itself PASSES; c2 against the SHIM (today's scripts in the native order, vie_native_shim/) PASSES; m1 the shim's
`onu` without the CLI's trailing space, m2 its `optic` with the laser-table mutant (both built from the WORKING tree: a pre-W917
revision has no cli_join.c), m3 the shim with N before O, m4 the shim's lan.sh with a word changed each FAIL, and (W1026, when the
working tree is native) d21: the working tree's three D-21 cases PASS with D-21 and FAIL without it (W1182: the PASS half is
what makes the FAIL D-21's — r679's record read "landed" while the cases failed either way; the model's own controls are
vie_native's c6), and d28: case base PASSES with D-28 and FAILS without it, and d27 alike for D-27 (both shapes also run d27u:
D-27's model on synthetic pairs — a data byte beside the sums, a sum that is not one, another reply or minor are refused), and d29:
case lct.sh:nomac_flash PASSES with D-29 and FAILS without it, and d29m: vie_native's own D-29 mutant (its c4 row: the working
tree's gpon committing ANOTHER LCT MAC copy into network.lct) FAILS that case — D-29 is no wider than the copy. A NATIVE reference
(the default HEAD since #657 B; the shim needs the retired scripts there): c1 the reference against itself, no declaration,
PASSES; c2 the same WITH the declarations over EVERY case PASSES (a declaration fires per case; none may fire on one side alone);
and each must FAIL, the reference changed in ONE place: m1 `onu` + `config_onu` rebuilt from the reference's sources without the CLI's trailing
space (-DGPON_MUTANT_JOIN_NO_SPACE on the one CLI join, lib/gpon/cli_join.c, which gbx.mk compiles into both: a byte L1 cannot
see), m2 `optic` + `config_onu` with the laser-table mutant (-DOPTIC_MUTANT_TABLE: table row bytes; the native boot runs
config_apply in process), m3 the reference's gpon running the lan stage before the chain (order), m4 its lan stage dropped.
The suites run BOTH shapes (port_scoping/suites/luci_mutants.tsv: the pinned script reference and a pinned native one) — W1025:
with the script one alone, a declaration that fired on one side of a native reference (D-20) failed every case of a default run
and no suite saw it. A
probe that cannot see a trailing space is a BROKEN PROBE, not a pass.
FILES the native boot writes about itself: boot.json / boot.steps are compared with their clock fields normalised (start_ms, ms,
pid, uptime_s, updated_s — BOOT_DOCS); D-11 (new-only) applies only when the reference has none.
FIX is fakedev_reply.h's /fix protocol (gbx_dev.c, W919): no per-process counter (.seq, @N, epoch) — refused at import.
Exit: 0 PASS · 1 a case differs · 2 BROKEN PROBE (a build failed, an empty ioctl log on the reference — the fake recorded nothing,
a run timed out, a selftest control did not land) · 3 usage.
LIMITATIONS: the fake driver answers every CLI with the fixture text and every typed read with zeros — branches keyed on a driver
REPLY are covered only for the replies FIX gives; what the real mod_onu / mod_optic DO with the bytes is not modelled. The EEPROM
monitor daemon (`sfp_i2c -a`) is not started (procd is not run): its start sequence's ioctls are outside both streams (W884 C8:
its race with S27 is unchanged by design). Everything else the boot runs is vie_native's box (stubs for logger, ubus, ip, omng's
goi_normalise — so config_apply reads the un-normalised goi_defaults on BOTH sides). The reference programs are built from
--ref-rev's sources with THIS tree's gbx.mk/gbx_dev.c: a reference revision whose src/omng/tool.mk lists differ builds what that
revision lists. Run under port_scoping/scripts/host_guard.sh (qemu).
"""
import argparse, fcntl, hashlib, os, re, shutil, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
ONG = os.path.dirname(HERE)                                  # omci-utils-ng
REPO = os.path.dirname(ONG)
sys.path.insert(0, os.path.join(REPO, "port_scoping", "scripts"))
import vendor_init_equiv as v      # noqa: E402
import vie_native as n             # noqa: E402

GBX = os.path.join(HERE, "gpon_boot_xdiff")
FIX = {
    "cli/default.txt": "errorcode=0 ",
    "cli/onu.onu_los_pin_cfg_get.txt": "errorcode=0 pin=5 ",
    "cli/onu.gtc_serial_number_get.txt": "errorcode=0 serial_number=HWTC00000001 ",
    "cli/onu.lanplvcg.txt": "errorcode=0 enable=0 vlan=0 ",
}
# fakedev_reply.h's per-process counters would answer the reference (a process per word) and the native side (one process)
# differently by construction: a FIX entry using one is refused (W919)
for _k, _x in FIX.items():
    if _k.endswith(".seq") or _k == "epoch" or (_k.startswith("force/") and "@" in _x):
        raise SystemExit("gpon_boot_xdiff: FIX %s uses a per-process counter (.seq / @N / epoch) — not for this tool" % _k)
L2_CASES = ("base", "npw_env", "npw_glob", "estop1", "olt_env2", "olt_uci1", "sgmii_1", "sgmii_3", "synce_absent",
            "serial_env", "env_copies_differ", "env_dg_1", "flash_ip", "recover_goi.sh:fresh", "lct.sh:ip02", "lct.sh:cidr_keep",
            "onu.sh:o1_on", "pin_cfg.sh:los_pin_7", "load_ocal.sh:tod_pps", "load_ocal.sh:bert", "shutdown_goi", "sfp_eeprom.sh:eeprom0",
            # W922 (TASKS #657 D2 step 1): the configured serial / password over different env anchors (vie_native D2_CASES)
            "d2_cfg_serial", "d2_cfg_serial12", "d2_cfg_ploam", "d2_cfg_ploam_hex", "d2_cfg_loid_ploam", "d2_cfg_none")


# the selftest's script mutants of the reference's native gpon (an ORDER change and a dropped stage: each moves ioctls)
NATIVE_SELFTEST_MUTATIONS = (
    ("m3 the lan stage before the chain",
     r"boot\(\) \{\n\t\$CO boot chain --at-boot 1000>&-\n\tGPON_BOOT=1\n",
     "boot() {\n\t$CO boot lan --at-boot 1000>&-\n\t$CO boot chain --at-boot 1000>&-\n"),
    ("m4 the lan stage dropped", r'\[ -z "\$GPON_BOOT" \] \|\| \$CO boot lan --at-boot 1000>&-', ":"),
)


def broken(msg):
    print("BROKEN PROBE: gpon_boot_xdiff: " + msg)
    sys.exit(2)


def toolchain():
    p = subprocess.run(["make", "-s", "--no-print-directory", "-C", ONG, "-f", "Makefile", "--eval",
                        "print-tc:\n\t@echo $(TOOLCHAIN)", "print-tc"], capture_output=True, text=True,
                       env={k: x for k, x in os.environ.items() if k not in ("MAKEFLAGS", "MFLAGS", "MAKELEVEL")})
    tc = p.stdout.strip().splitlines()[-1] if p.stdout.strip() else ""
    if p.returncode != 0 or not os.path.isdir(tc):
        broken("cannot read the toolchain from omci-utils-ng's Makefile: %s" % (p.stdout + p.stderr)[-400:])
    return tc


def tree_lock(tree):
    """an exclusive flock held while a tree's files are written or built (W1182): two runs of this tool at once (the suites run
    gpon_boot_xdiff.selftest and gpon_boot_xdiff.native.selftest side by side) share the default --work and the working tree's
    build/mips — the lock serialises the builds of ONE tree; builds of different trees still overlap. The caller closes it."""
    d = os.path.join(tree, "build")
    os.makedirs(d, exist_ok=True)
    f = open(os.path.join(d, ".gbx_build.lock"), "a+")
    fcntl.flock(f, fcntl.LOCK_EX)
    return f


def build(tree, out, extra=()):
    """gbx-bins of an omci-utils-ng tree into out.<key>/ -> {name: path}. An out dir is ONE tree's with ONE flag set: make judges
    freshness by timestamps alone, so a dir another tree (or another --ref-rev, or a mutant flag) filled keeps that tree's
    programs whenever they are newer than this tree's sources — 2026-10-27: bin_ref/sfp_i2c, copied from --ref-rev 4db60b04's
    build at 18:59, stayed in a --ref-rev 710f3113 run (its source sfp_i2c.sbx dated 10-24) and the reference chain ran a
    post-#663 sfp_i2c: 5 identity cases FAILED on the reference side. out/.tree names the tree + flags; another one empties out/.
    W1182 (2026-11-09): the dir NAME carries the key as well (out.<sha1 of tree + flags>), so two runs at once never share one.
    With the one name `bin_ref`, gpon_boot_xdiff.native.selftest (--ref-rev 9e3703c4) emptied and refilled the dir while
    gpon_boot_xdiff.selftest (--ref-rev 710f3113) ran its cases from it: its c2 then ran a native-era `onu` (gtccs with every
    option) under the pinned scripts and DID NOT LAND in both traced luci-mutants runs (2026-11-07, 2026-11-09), while the row run
    alone passed. The build itself runs under tree_lock."""
    key = os.path.realpath(tree) + "\n" + " ".join(extra) + "\n"
    out = "%s.%s" % (out, hashlib.sha1(key.encode()).hexdigest()[:12])
    lk = tree_lock(tree)
    try:
        return _build(tree, out, extra, key)
    finally:
        lk.close()


def _build(tree, out, extra, key):
    stamp = os.path.join(out, ".tree")
    try:
        same = open(stamp).read() == key
    except OSError:
        same = False
    if not same:
        shutil.rmtree(out, ignore_errors=True)
    tc = toolchain()
    env = {k: x for k, x in os.environ.items() if k not in ("MAKEFLAGS", "MFLAGS", "MAKELEVEL")}
    cmd = ["make", "-C", tree, "-f", "Makefile", "-f", os.path.join(tree, "tools/gpon_boot_xdiff/gbx.mk"), "gbx-bins",
           "GBX_OUT=" + out, "TOOLCHAIN=" + tc, "STAGING_DIR=" + os.path.dirname(tc), "BIG=" + REPO,
           "SFP_FAKEDEV=" + os.path.join(REPO, "port_scoping/omci_utils/sandbox_w472/fakedev.c")] + list(extra)
    p = subprocess.run(cmd, capture_output=True, text=True, env=env)
    if p.returncode != 0:
        broken("gbx build in %s failed:\n%s" % (tree, (p.stdout + p.stderr)[-1500:]))
    bins = {k: os.path.join(out, k) for k in ("onu", "optic", "config_onu", "sfp_i2c")}
    for k, p2 in bins.items():
        if not os.path.isfile(p2):
            broken("the build made no %s" % p2)
    with open(stamp, "w") as f:
        f.write(key)
    return bins


def ref_tree_src(rev, work):
    """omci-utils-ng at rev, exported into work/ref_src/<sha12>/ (+ this tool's gbx.mk / gbx_dev.c) -> the tree dir"""
    rp = subprocess.run(["git", "-C", REPO, "rev-parse", "--verify", rev + "^{commit}"], capture_output=True, text=True)
    if rp.returncode != 0:
        broken("--ref-rev %s: not a commit of %s" % (rev, REPO))
    sha = rp.stdout.strip()[:12]
    base = os.path.join(work, "ref_src", sha)
    tree = os.path.join(base, "omci-utils-ng")
    os.makedirs(os.path.dirname(base), exist_ok=True)
    # W1182: extracted under a lock into a private dir, then renamed into place — a second run at once never builds from a
    # half-extracted tree; the copies below are written under the tree's build lock (a concurrent make reads gbx.mk)
    with open(os.path.join(os.path.dirname(base), ".extract.lock"), "a+") as xl:
        fcntl.flock(xl, fcntl.LOCK_EX)
        if not os.path.isdir(tree):
            a = subprocess.run(["git", "-C", REPO, "archive", sha, "omci-utils-ng"], capture_output=True)
            if a.returncode != 0:
                broken("git archive %s: %s" % (rev, a.stderr.decode(errors="replace")))
            import io, tarfile
            tmp = base + ".part"
            shutil.rmtree(tmp, ignore_errors=True)
            shutil.rmtree(base, ignore_errors=True)
            os.makedirs(tmp)
            tarfile.open(fileobj=io.BytesIO(a.stdout)).extractall(tmp)
            os.rename(tmp, base)
    lk = tree_lock(tree)
    try:
        d = os.path.join(tree, "tools/gpon_boot_xdiff")
        os.makedirs(d, exist_ok=True)
        for f in ("gbx.mk", "gbx_dev.c"):
            shutil.copyfile(os.path.join(GBX, f), os.path.join(d, f))
        # the recorder's reply rules are tests/fakedev_reply.h (W919): THIS tree's, so both sides answer by one rule set
        os.makedirs(os.path.join(tree, "tests"), exist_ok=True)
        shutil.copyfile(os.path.join(ONG, "tests/fakedev_reply.h"), os.path.join(tree, "tests/fakedev_reply.h"))
    finally:
        lk.close()
    return tree


FAKEDEV_RX = re.compile(r"^pid=\d+ tid=\d+ ")


def norm_log(text):
    """the ordered ioctl stream: gbx lines without the sender column; fakedev lines without pid/tid and fd numbers"""
    out = []
    for l in text.splitlines():
        if FAKEDEV_RX.match(l):
            l = FAKEDEV_RX.sub("sfp_i2c-dev ", l)
            l = re.sub(r" -> -?\d+$", " -> FD", l) if l.startswith("sfp_i2c-dev open ") else l
            l = re.sub(r"fd=\d+", "fd=N", l)
            out.append(l)
        else:
            out.append(l.split("\t#")[0])
    return out


def cli_words(l):
    """`onu cli [a b ]` -> the stub-line form `onu <a> <b>` glob_equiv compares; any other record unchanged"""
    m = re.fullmatch(r"(onu|optic) cli \[(.*)\]", l)
    if not m:
        return l
    return m.group(1) + "".join(" <%s>" % w for w in m.group(2).split(" ") if w)


def install(b, bins):
    box = b["box"]
    for k, p in bins.items():
        if k == "config_onu":
            continue           # apply_side installs it
        dst = os.path.join(box, "usr/sbin", k)            # TASKS #657 D1: OpenWrt's layout (W941: the box's only copy)
        if os.path.lexists(dst):
            os.unlink(dst)
        shutil.copyfile(p, dst)
        os.chmod(dst, 0o755)
    v.ref_vendor_links(box)  # a pre-D1 reference build calls /opt/lantiq/bin/<name>: a link to the same program
    for d in ("out", "fix/cli", "fix/ior", "fix/force", "cfg/w472/state", "cfg/w472/canned"):
        p = os.path.join(box, d)
        shutil.rmtree(p, ignore_errors=True) if d in ("out", "cfg/w472/state") else None
        os.makedirs(p, exist_ok=True)
    for rel, txt in FIX.items():
        v.write(box, "fix/" + rel, txt)
    lg = os.path.join(box, "cfg/w472/ioctl.log")
    if os.path.lexists(lg):
        os.unlink(lg)
    os.symlink("/out/ioctl.log", lg)
    for dv in ("onu0", "optic0", "sfp_eeprom0", "sfp_eeprom1", "i2c-0"):
        p = os.path.join(box, "dev", dv)
        if not os.path.exists(p):
            open(p, "w").close()


# boot.json / boot.steps (config_onu boot's record, cb_main.c D-11): the clock readings differ per run, so they are normalised —
# boot.steps' `<stage> <id> <result> <start_ms> <ms> <rc>` keeps stage, id, result and rc; boot.json keeps every field but the
# step's start_ms / ms and the status envelope's pid / uptime_s / updated_s. A step added, dropped, reordered or with another
# result or rc still differs. W1023: boot.json's refused[] (the driver options the registry's validator refused, cb_steps.c cb_opt)
# is new: an EMPTY one is the reference's absence of the key, so `,"refused":[]` is dropped on both sides — a refusal still differs.
BOOT_DOCS = {
    "tmp/run/omci-ng/boot.steps": lambda s: re.sub(r"^(\S+ \S+ \S+) \d+ \d+ (-?\d+)$", r"\1 T MS \2", s, flags=re.M),
    "tmp/run/omci-ng/boot.json": lambda s: re.sub(r'"(start_ms|ms|pid|uptime_s|updated_s)":\d+', r'"\1":N',
                                                  s.replace(',"refused":[]', '')),
    # the retired EEPROM-check record (W1169's D-26): read as TEXT, so D-28 can tell it is gone
    n.D26_REC: lambda s: s,
}
# D-27 (W1238, W1243 S5; DEVIATIONS §G "the EEPROM serves correct checksums", marker SFP-CC; W1255): `sfp_i2c -d yes` loads every
# EEPROM image with its checksums RIGHT — the built-in defaults carry the sums of their bytes (stock2's .rodata images: A0 CC_BASE /
# CC_EXT 00 / 00, A2 CC_DMI ff), a stored image's wrong sum is corrected in the copy it loads. sbx_diff's SFP-CC rule, here at the
# boot's level: a `set` load pair (same minor, count, start 0, reply) may differ ONLY at the checksum bytes (A0 63 / 95, A2 95), and
# the new side holds there the sum of its own bytes (an in-range image — sums right — loads as stored, so nothing differs). The
# per-boot run record sfp_i2c.br carries A0[0..63] as its base: it may differ only at base[63] (CC_BASE), the new one the sum of
# base[0..62]. Applied per line; any other byte, a wrong new sum or a shifted stream stays a difference. L1 (vie_native) stubs
# sfp_i2c: this axis is L2's alone.
D27_REC = "tmp/run/omci-ng/sfp_i2c.br"
BOOT_DOCS[D27_REC] = lambda s: s
D27_LOAD = re.compile(r"^(sfp_i2c-dev SFP([01]) cmd=82845300 nr=0\(set\) ctrl\.len=\d+ count=\d+ start=0 data=\[)([0-9a-f ]*)(\].*)$")
D27_CC = {0: (63, 95), 1: (95,)}
D27_MODE = None        # the selftest's d27 control only: "off" = no D-27 (case base must FAIL)


# D-28 (W1291, DEVIATIONS §G "A bank shares its address with nobody" items (1)-(3), (7); vie_native.d28_stream is L1's half): the
# EEPROM is set up ONCE (E0) and from mod_sfp_i2c's census of the router's bus, never from the module's own i2c-0:
#   · E1 (the chain's second `-d yes`, `-e N`, `-P enable`: from the reference's second /dev/i2c-0 open through its
#     processing_enable and the closes after it) is dropped from the reference — only where the new stream opens no i2c-0;
#   · E0's i2c-0 check (its open, its I2C ioctls) is dropped from the reference;
#   · the reference `-P enable`'s "is it loaded?" read (a get of 640 bytes of each instance right before processing_enable) is
#     dropped — the driver keeps the flag now (W1291 item 6);
#   · every addr_set is taken out of both and held to its own property: the new side sets SFP0 0xd0 then SFP1 0xd1 (no census in
#     the box: both banks LISTEN), the reference SFP0 0x50; the /dev/sfp_eeprom opens go with them (ours opens instance 1 sooner).
# Any other shape stays a difference.
D28_MODE = None        # the selftest's d28 control only: "off" = no D-28 (case base must FAIL)
D28_ADDR = re.compile(r"^sfp_i2c-dev SFP([01]) cmd=80015302 nr=2\(addr_set\) ctrl\.len=\d+ val=([0-9a-f]{2}) ")


# D-29 (DEVIATIONS §G "MAC one home"; vie_native.d29_files is THE model, L1 calls it too): the reference's lct.sh copied the LCT
# MAC into network.lct.macaddr, which its later `uci commit network` (a flash boot with ip=) wrote into /etc/config/network; the
# new boot writes no copy. d29_files reads the MAC the reference programmed from the stub stream's `onu <lan_port_mac_cfg_set> …`
# words; L2 runs the REAL onu (no argv line), so the reference's ioctl lines carrying that verb are handed over in those words —
# the bytes the driver got, and nothing else of the stream. Declared only where d29_files declares (the reference HAS the copy,
# the new lct section none, the rest equal).
D29_MODE = None        # the selftest's d29 control only: "off" = no D-29 (case lct.sh:nomac_flash must FAIL)
# D-35 (W1457 UC): the retired-option report's syslog line (gpon_config_migrate report_retired: "The setting CFG.SEC.OPT [(LABEL)] is
# set, but this firmware does not read it: WHY." / "... . Now: PLACE.") — group 1 the option
D35_KMSG = r"config_onu The setting ([a-z_]+\.[A-Za-z0-9_@\[\]-]+\.[A-Za-z0-9_]+) (?:\([^)]*\) )?is set, but this firmware does not " \
           r"read it[.:] .* x\d+"


def d35_holds(files, key):
    """the new side's configuration holds option key (CFG.SEC.OPT): /etc/config/CFG has `option OPT` / `list OPT` in section
    SEC"""
    cfg, sec, opt = key.split(".", 2)
    text = files.get("etc/config/" + cfg)
    if not isinstance(text, str):
        return False
    cur = None
    for ln in text.splitlines():
        m = re.match(r"\s*config\s+\S+(?:\s+'?([^'\s]+)'?)?", ln)
        if m:
            cur = m.group(1)
            continue
        if cur == sec and re.match(r"\s*(?:option|list)\s+%s\s" % re.escape(opt), ln):   # (a list option: one line too)
            return True
    return False
D29_IOCTL = re.compile(r"onu cli \[lan_port_mac_cfg_set (\d+)((?: 0x[0-9a-fA-F]{2}){6}) \]")


def d29_words(ioctl):
    """the reference ioctl stream's LAN_PORT MAC writes in vie_native's stub-stream words (d29_files' input)"""
    out = []
    for l in ioctl:
        m = D29_IOCTL.fullmatch(l)
        if m:
            out.append("onu <lan_port_mac_cfg_set> <%s>%s" % (m.group(1), "".join(" <%s>" % w for w in m.group(2).split())))
    return out


def d28_stream(ri, ni):
    """-> (ri, ni, [differences], declared?)"""
    if D28_MODE == "off" or any("open /dev/i2c-0" in l for l in ni):
        return ri, ni, [], False
    opens = [k for k, l in enumerate(ri) if l.startswith("sfp_i2c-dev open /dev/i2c-0 ")]
    if not opens:
        return ri, ni, [], False
    ri = list(ri)
    if len(opens) == 2:                                    # E1: the second set-up, whole
        a = opens[1]
        pe = [k for k in range(a, len(ri)) if "nr=12(processing_enable)" in ri[k]]
        if pe:
            b = pe[0] + 1
            while b < len(ri) and ri[b] == "sfp_i2c-dev close fd=N":
                b += 1
            ri = ri[:a] + ri[b:]
    ri = [l for l in ri if not (l.startswith("sfp_i2c-dev open /dev/i2c-0 ") or l.startswith("sfp_i2c-dev I2C cmd="))]
    g640 = re.compile(r"^sfp_i2c-dev SFP[01] cmd=c2845301 nr=1\(get\) .*count=640 start=0 ")
    drop = set()                                           # the old -P enable's read of both instances before processing_enable
    for p in (k for k, l in enumerate(ri) if "nr=12(processing_enable)" in l):
        if p >= 2 and g640.match(ri[p - 1]) and g640.match(ri[p - 2]):
            drop |= {p - 1, p - 2}
    ri = [l for k, l in enumerate(ri) if k not in drop]
    nset = [(m.group(1), m.group(2)) for m in map(D28_ADDR.match, ni) if m]
    d = [] if nset == [("0", "d0"), ("1", "d1")] else ["D-28: the new side's addr_sets %r (want SFP0 d0, SFP1 d1: no census)" % nset]
    # the addr_sets out of both, and the device opens with them (ours opens /dev/sfp_eeprom1 earlier, for its addr_set: where a
    # descriptor is opened is not the behaviour compared)
    ri = [l for l in ri if not (D28_ADDR.match(l) or l.startswith("sfp_i2c-dev open /dev/sfp_eeprom"))]
    ni = [l for l in ni if not (D28_ADDR.match(l) or l.startswith("sfp_i2c-dev open /dev/sfp_eeprom"))]
    return ri, ni, d, True


def d27_right(d, minor):
    """the image's checksum bytes are the sums of its bytes (SFF-8472: CC_BASE 0..62, CC_EXT 64..94; A2 CC_DMI 0..94)"""
    return len(d) >= 96 and d[95] == sum(d[64 if minor == 0 else 0:95]) & 0xff and (minor == 1 or d[63] == sum(d[0:63]) & 0xff)


def d27_line(x, y):
    """one ioctl line pair -> True where it is ONE load differing only at the checksum bytes, the new one right"""
    mx, my = D27_LOAD.match(x), D27_LOAD.match(y)
    if not mx or not my or mx.group(1) != my.group(1) or mx.group(4) != my.group(4):
        return False
    minor = int(mx.group(2))
    try:
        dx, dy = bytes.fromhex(mx.group(3)), bytes.fromhex(my.group(3))
    except ValueError:
        return False
    diff = {i for i in range(min(len(dx), len(dy))) if dx[i] != dy[i]}
    return len(dx) == len(dy) and bool(diff) and diff <= set(D27_CC[minor]) and d27_right(dy, minor)


def d27_stream(ri, ni):
    """-> (ri with each declared load line replaced by its new counterpart, how many); a stream of another length: none"""
    if D27_MODE == "off" or len(ri) != len(ni):
        return ri, 0
    out = list(ri)
    k = 0
    for i, (x, y) in enumerate(zip(ri, ni)):
        if x != y and d27_line(x, y):
            out[i] = y
            k += 1
    return out, k


def d27_rec(o, nw):
    """the two sfp_i2c.br texts -> True where they differ ONLY at base[63], the new one sum(base[0..62])"""
    po, pn = n.rec_text(o), n.rec_text(nw)
    if po is None or pn is None or po == pn:
        return False
    a, b = po.rstrip("\n").split(" "), pn.rstrip("\n").split(" ")
    if len(a) != 8 or len(b) != 8 or a[:7] != b[:7] or a[0] != "sfp_i2c_br" or po.endswith("\n") != pn.endswith("\n"):
        return False
    try:
        ba, bb = bytes.fromhex(a[7]), bytes.fromhex(b[7])
    except ValueError:
        return False
    return (len(ba) == len(bb) == 64 and {i for i in range(64) if ba[i] != bb[i]} == {63}
            and bb[63] == sum(bb[0:63]) & 0xff)


def d27_controls():
    """the model's own controls on synthetic pairs: each must hold, or D-27 is a BROKEN PROBE"""
    a0 = bytearray(range(1, 97)) + bytearray(160)
    a0[63], a0[95] = 0, 0
    good = bytearray(a0)
    good[63], good[95] = sum(good[0:63]) & 0xff, sum(good[64:95]) & 0xff
    line = lambda m, d, rc="rc=0": ("sfp_i2c-dev SFP%d cmd=82845300 nr=0(set) ctrl.len=644 count=%d start=0 data=[%s] -> %s"
                                    % (m, len(d), " ".join("%02x" % c for c in d), rc))
    other = bytearray(good)
    other[62] ^= 1
    other[63] = sum(other[0:63]) & 0xff                      # right sums, but a DATA byte moved too
    wrong = bytearray(good)
    wrong[95] ^= 0x10                                         # only a checksum byte, but not the sum
    rec = lambda base: "text:sfp_i2c_br 1 BOOT 0 0 25 -1 %s\n" % bytes(base[:64]).hex()      # (as the box returns a text file)
    cases = (("the default's sums corrected", d27_line(line(0, a0), line(0, good)), True),
             ("a data byte beside the sums", d27_line(line(0, a0), line(0, other)), False),
             ("a checksum byte that is not the sum", d27_line(line(0, a0), line(0, wrong)), False),
             ("another reply", d27_line(line(0, a0), line(0, good, "rc=-1")), False),
             ("another minor", d27_line(line(0, a0), line(1, good)), False),
             ("the record's CC_BASE corrected", d27_rec(rec(a0), rec(good)), True),
             ("the record with a data byte moved", d27_rec(rec(a0), rec(other)), False))
    bad = [x for x, got, want in cases if got != want]
    return not bad, bad


def run_side(ctx, tag, case, bins, raw):
    name, files, links, removes, opts = case
    b = n.get_box(ctx.root)
    b["skip"] = ctx.union
    tree = ctx.ref_tree if tag == "ref" else ctx.new_tree
    outside = ctx.ref_out if tag == "ref" else ctx.new_out
    n.apply_side(b, tree, ctx.union, outside, dict(files), links, removes, bins["config_onu"])
    if "gpon_append" in opts:
        with open(os.path.join(b["box"], "etc/config/gpon"), "a") as f:
            f.write(opts["gpon_append"])
    if "gpon_onu" in opts:
        n.gpon_onu_lines(b["box"], opts["gpon_onu"])
    install(b, bins)
    for rel in removes:        # a case that removes a device node removes it after install() made them
        if rel.startswith("dev/") and os.path.lexists(os.path.join(b["box"], rel)):
            os.unlink(os.path.join(b["box"], rel))
    names = {rel.split("/")[-1] for rel in tree if rel.startswith("etc/init.d/")} | set(outside)
    act = opts.get("action", "boot")
    if isinstance(act, dict):
        act = act["ref" if raw else tag]
    res = n.run_side(b, tree, names, act, False, timeout=600)
    for rel, f in BOOT_DOCS.items():     # the native boot's own documents: timing fields normalised, everything else compared
        q = os.path.join(b["box"], rel)
        if rel in res["files"] and os.path.isfile(q):
            with open(q, "rb") as fh:
                res["files"][rel] = "text:" + f(fh.read().decode("latin1"))
    lg = os.path.join(b["box"], "out/ioctl.log")
    res["ioctl"] = norm_log(open(lg, errors="replace").read()) if os.path.exists(lg) else []
    for rel in files:
        if rel.split("/")[0] not in ("tmp", "sys", "proc", "dev", "w532", "w889", "var", "etc"):
            p = os.path.join(b["box"], rel)
            if os.path.isfile(p) or os.path.islink(p):
                os.unlink(p)
    v.etc_scrub(b["box"], b["etc_base"])
    return res


def env_vars(copy):
    """one env copy as (crc_ok, flag, {name: value}) — the order of the variables in the image dropped"""
    c = copy.get("content") if isinstance(copy, dict) else None
    kv = dict(x.split("=", 1) for x in c.split("\n") if "=" in x) if isinstance(c, str) else c
    return copy.get("crc_ok") if isinstance(copy, dict) else None, copy.get("flag") if isinstance(copy, dict) else None, kv


def env_vars_equal(ref, new, loid):
    """W922 step 2 (d2_env): both env copies hold the same variables with the same values, the same flag and CRC verdict — in
    any order; `loid` = variables the new side holds and the reference does not (a LOID beside a PLOAM password keeps its
    anchors), each with exactly that value"""
    if not isinstance(ref, list) or not isinstance(new, list) or len(ref) != len(new):
        return False
    for a, b in zip(ref, new):
        ca, fa, ka = env_vars(a)
        cb, fb, kb = env_vars(b)
        if ca != cb or fa != fb or not isinstance(ka, dict) or not isinstance(kb, dict):
            return False
        kb = dict(kb)
        for k, v in loid.items():
            if k in ka or kb.get(k) != v:
                return False
            kb.pop(k)
        if ka != kb:
            return False
    return True


def check(ctx, case, bins_ref, bins_new, raw, verbose):
    import io, difflib
    buf = io.StringIO()
    tout = sys.stdout if isinstance(sys.stdout, v._ThreadOut) else None
    if tout is not None:
        tout.tl.buf = buf
    try:
        name = case[0]
        ref = run_side(ctx, "ref", case, bins_ref, raw)
        new = run_side(ctx, "new", case, bins_new, raw)
        for side, r in (("reference", ref), ("new", new)):
            if r["timed_out"]:
                print("  BROKEN %s: the %s side's %s timed out" % (name, side, r["timed_out"]))
                return name, ["BROKEN"], buf.getvalue()
        act = case[4].get("action", "boot")
        if not ref["ioctl"] and act in ("boot", "shutdown"):
            # a boot (or the K15 stop: config_onu init) that reaches no driver = the fake was not reached; a manual restart /
            # reload legitimately sends nothing (both sides compared all the same)
            print("  BROKEN %s: the reference recorded NO ioctl (the fake device was not reached)" % name)
            return name, ["BROKEN"], buf.getvalue()
        d, note = [], ""
        k28 = False
        opts = case[4]
        ri, ni = list(ref["ioctl"]), list(new["ioctl"])
        if opts.get("float") and not raw:
            # D-7 (vie_native's two `pin_cfg.sh disabled` cases): the pin requests at another place — same multiset
            fx = r"(onu|optic) cli \[(optic_pin_cfg_set|onu_los_pin_cfg_[gs]et)( [^\]]*)?\]"
            if sorted(l for l in ri if re.fullmatch(fx, l)) != sorted(l for l in ni if re.fullmatch(fx, l)):
                d.append("floating pin requests (D-7) differ")
            ri = [l for l in ri if not re.fullmatch(fx, l)]
            ni = [l for l in ni if not re.fullmatch(fx, l)]
            note += " (D-7: pin requests compared as a multiset)"
        if not raw:
            # D-12 (W908 F-J): the native lct step reads the LCT row back before it writes it — a `lanpmcg N` the reference
            # lacks, ONLY directly before the same port's write, is the declared read; anything else stays a difference
            k = [i for i, l in enumerate(ni) if re.fullmatch(r"onu cli \[lanpmcg (\d+) \]", l) and i + 1 < len(ni)
                 and ni[i + 1].startswith("onu cli [lan_port_mac_cfg_set %s " % l.split()[3])]
            if k and not any(l.startswith("onu cli [lanpmcg ") for l in ri):
                ni = [l for i, l in enumerate(ni) if i not in set(k)]
                note += " (D-12: the lct step's %d read-back(s) before the filter write)" % len(k)
            # D-28 (W1291): one EEPROM set-up, from the census (see d28_stream)
            ri, ni, d28d, k28 = d28_stream(ri, ni)
            d += d28d
            if k28:
                note += " (D-28: E1 and the i2c-0 check gone, the banks from the census)"
            # D-27 (W1238 SFP-CC): the EEPROM loads with their checksum bytes the sums of their bytes — that byte alone, per line
            ri, k27 = d27_stream(ri, ni)
            if k27:
                note += " (D-27: %d EEPROM load(s) with right checksums)" % k27
            # D-34 (W1441 LP; vie_native.d34_stream — the ONE model, on the CLI text): LAN port 0's lanpcs under sgmii_mode auto
            # is THE host lane — the reference's line rewritten in place only where the new stream holds the result as often
            ri, k34 = n.d34_stream(ri, ni, n.D34_L2)
            if k34:
                note += " (D-34: LAN port 0's lanpcs on the host lane)"
        # (W1026: D4_WORDS — gtccs without / with the vendor default's ten words where 7.5.1's scan rejected both — is RETIRED:
        # since W1023's O3 the new gtccs is complete, so it never fired; that line is D-21's below)
        d21o = {}
        if not raw:
            # D-21 (W1023 — W1020 O3; vie_native.d21, the ONE model): the onu step's driver arguments through THE option
            # validator — an empty or refused value is the registry's default, a refusal named once. A line pair of gtccs / gtci /
            # psmcs / gpei / gpe_tod_nmea_cfg_set compares equal only where the new line is exactly that rule applied to the
            # case's configuration and the reference line those values with the empty ones dropped; the refusals' syslog lines
            # and boot.refused are accounted below
            def cli(l):
                m = re.fullmatch(r"onu cli \[([a-z_]+)((?: [^ \]]+)*) \]", l)
                return (m.group(1), m.group(2).split()) if m and m.group(1) in n.D21_ARGS else None
            io = [(k, cli(l)) for k, l in enumerate(ri) if cli(l)]
            inn = [(k, cli(l)) for k, l in enumerate(ni) if cli(l)]
            texts = [re.sub(r"^\[config_onu\] (.*) x\d+$", r"\1", m) for m in n.kmsg_view(new["files"].get("dev/kmsg", ""),
                     [n.logger_join(l) for l in new["stream"]])[1] if m.startswith("[config_onu] ")]
            raw_k = str(new["files"].get("dev/kmsg", ""))
            texts = sorted((t for t in texts if n.D21_TEXT.fullmatch(t)), key=raw_k.find)   # (the view is sorted: the log's order)
            if [x[1][0] for x in io] == [x[1][0] for x in inn]:
                done, acc, text = n.d21([(io[k][1][0], io[k][1][1], inn[k][1][1]) for k in range(len(io))], texts,
                                        n.d21_cfg(ref["files"]), bins_new["config_onu"])
                if done:
                    ri = list(ri)
                    for k in done:
                        ri[io[k][0]] = ni[inn[k][0]]
                    d21o["_d21"] = (len(done), acc, text)
                    note += " (D-21: %d onu line(s) under the validator's defaults, %d refusal(s) named)" % (len(done), len(acc))
        nd_txt = "lct_mac_cfg_set: network.lct.device is not set"
        # D-14 is a script -> native declaration: a reference that ALREADY says "is not set" (a native reference, since #657 B)
        # has nothing to declare, and applying it would strip that line from the new side alone (W919)
        ref_d14 = nd_txt in str(ref["files"].get("dev/kmsg", "")) or any(nd_txt in l for l in ref["stream"])
        if opts.get("d14") and not raw and not ref_d14 and (nd_txt in str(new["files"].get("dev/kmsg", "")) or
                                                            any(nd_txt in l for l in new["stream"])):
            # D-14 (W908): network.lct.ifname is no longer read — the reference's ifname-only filter write has no counterpart
            # (the new side writes NO LAN_PORT filter without network.lct.device, and says so: declared only where it does — the
            # shim runs today's omcid.sh); any filter write the new side sends stays a difference
            r14 = [l for l in ri if l.startswith("onu cli [lan_port_mac_cfg_set ")]
            if not any(l.startswith("onu cli [lan_port_mac_cfg_set ") for l in ni):
                ri = [l for l in ri if l not in r14]
                note += " (D-14: %d ifname-only filter write(s) reference-only)" % len(r14)
        if ri != ni:
            # D-1 (no globbing), at the byte level: a CLI text whose words the reference's shell expanded against / —
            # `X cli [w1 w2 ]` compared word by word, a new word holding * ? [ against the run of reference words it matches
            g = [] if raw else n.d1_glob_absorb(ri, ni, cli_words)
            if g:
                note = " (D-1 no-glob: %d CLI text(s) the reference expanded against /)" % len(g)
            else:
                d.append("ioctl stream")
        # files: L1's rules (vie_native.compare) — /dev/kmsg as the kernel-facility lines in order + the syslog lines that no
        # stream `logger` line mirrors (the box's logger is a stub, config_onu logs in process); the console is L1's axis
        fo = {k: x for k, x in ref["files"].items() if k not in ("@rcd", "dev/console.w889")}
        fn = {k: x for k, x in new["files"].items() if k not in ("@rcd", "dev/console.w889")}
        if not raw:
            for k in opts.get("files_skip", []):      # a vie_native case's declared files (onu0_absent: W898 F6's copies)
                fo.pop(k, None)
                fn.pop(k, None)
            # D-11 (W888 §8 N9): boot.json / boot.steps (and D-10's boot_incomplete) are the native's own documents — new-only
            for k in ("tmp/run/omci-ng/boot.json", "tmp/run/omci-ng/boot.steps", "tmp/run/omci-ng/boot_incomplete"):
                if k not in fo:
                    fn.pop(k, None)
        fo["dev/kmsg"] = n.kmsg_view(fo.get("dev/kmsg", "") if raw else n.d9(fo.get("dev/kmsg", "")),
                                     [n.logger_join(l) if raw else n.d9(n.logger_join(l)) for l in ref["stream"]])
        fn["dev/kmsg"] = n.kmsg_view(fn.get("dev/kmsg", ""), [n.logger_join(l) for l in new["stream"]])
        if not raw:
            for k in opts.get("files_skip", []):      # (after the kmsg views: they rebuild dev/kmsg from the streams too)
                fo.pop(k, None)
                fn.pop(k, None)
        if not raw and (opts.get("float") or opts.get("ip_glob")):
            # vie_native's per-case declarations, their file side: D-7 (the box's flat sysfs export file; the syslog copies
            # of the moved pin lines as a multiset already) · D-1 ip= glob (the lct address and its log lines)
            for side in (fo, fn):
                for k in [k for k in side if k.startswith("sys/class/gpio/") or (opts.get("ip_glob") and k in (
                        "etc/config/network", "tmp/.uci/network"))]:
                    side.pop(k)
                if opts.get("ip_glob"):
                    side["dev/kmsg"] = (side["dev/kmsg"][0], [m for m in side["dev/kmsg"][1] if not re.fullmatch(
                        r"\[(lct\.sh|config_onu)\] .*(ip address|LCT address|LCT gateway|Setting).* x\d+", m)])
            note += " (declared: %s)" % ("D-7" if opts.get("float") else "D-1 ip= glob")
        nd = [m for m in fn["dev/kmsg"][1] if re.fullmatch(
            r"\[onu\] lct_mac_cfg_set: network\.lct\.device is not set - LAN_PORT filter NOT set x\d+", m)] \
            if not raw and opts.get("d14") and not ref_d14 else []
        if nd:
            # D-14, the syslog side (declared only where the new side HAS its line — the shim runs today's omcid.sh): the
            # reference's "neither … nor ifname" line (lct_none) goes; the new side's ONE "is not set" line goes
            if nd != ["[onu] lct_mac_cfg_set: network.lct.device is not set - LAN_PORT filter NOT set x1"]:
                d.append("D-14: the new side's one \"network.lct.device is not set\" line (%s)" % nd)
            fn["dev/kmsg"] = (fn["dev/kmsg"][0], [m for m in fn["dev/kmsg"][1] if m not in nd])
            fo["dev/kmsg"] = (fo["dev/kmsg"][0], [m for m in fo["dev/kmsg"][1] if not re.fullmatch(
                r"\[onu\] lct_mac_cfg_set: neither .* x\d+", m)])
        if not raw and opts.get("d2_anchor") and "option nSerial" not in str(fn.get("etc/config/gpon", "")):
            # (declared only where the new side has the new shape — no nSerial read into the configuration — as D-14)
            # W922 step 2 (vie_native D2_ANCHOR_SHAPES): the reference read this case's unusable env nSerial into
            # /etc/config/gpon and logged it; the new side leaves the configuration blank — the reference's line and option go,
            # and the Save & Apply record (which says whether the serial is configured) is compared on neither side
            # (compared as UCI content: the reference's commit rewrote the file, so its comments went — the new side's file is
            # the shipped one, untouched)
            fo["etc/config/gpon"] = re.sub(r"\n\toption nSerial '[^'\n]*'", "", fo.get("etc/config/gpon", ""))
            for side in (fo, fn):
                side.pop("tmp/run/omci-ng/config_onu.intent", None)
                if isinstance(side.get("etc/config/gpon"), str):
                    side["etc/config/gpon"] = "\n".join(ln for ln in side["etc/config/gpon"].splitlines()
                                                        if ln.strip() and not ln.lstrip().startswith("#"))
            fo["dev/kmsg"] = (fo["dev/kmsg"][0], [m for m in fo["dev/kmsg"][1]
                                                  if not m.startswith("[config_onu] Identity anchor: GPON serial ")])
            note += " (W922: an unusable env serial is not read into the configuration)"
        if not raw and opts.get("d2_env"):
            # W922 step 2 (vie_native D2_CASES): the anchors' writer moved from the onu step's `sfp_i2c -g` to `config_onu init`
            for side in (fo, fn):
                side.pop("tmp/run/omci-ng/sfp_i2c.env", None)          # sfp_i2c's own env-write counter
                side["dev/kmsg"] = (side["dev/kmsg"][0], [m for m in side["dev/kmsg"][1] if not (
                    re.match(r"sfp_i2c(\[N\])?:? U-Boot environment written \(get-gpon-sn\): ", m) or
                    m.startswith("[config_onu] U-Boot environment: ") and " updated from /etc/config/gpon." in m)])
            note += " (W922: the env anchors written by config_onu init, compared as variables)"
        if opts.get("d2_source") and not raw and "tmp/run/omci-ng/cred_change.json" in fn:
            # W922 (vie_native D2_CASES): the PLOAM password from the configuration ("settings") where the reference read the env
            # copy the EEPROM round trip had just written ("env") — the one word mapped, everything else compared
            k = "tmp/run/omci-ng/cred_change.json"
            if '"source":"settings"' in fn[k] and '"source":"env"' in fo.get(k, ""):
                fn[k] = fn[k].replace('"source":"settings"', '"source":"env"')
                note += " (W922: cred_change ploam.source settings = the reference's env)"
        if d21o:
            # D-21's file side: each accounted refusal's ONE syslog line, and boot.refused (new-only, exactly those rows)
            gone = {"[config_onu] %s x1" % t for t in d21o["_d21"][1]}
            fn["dev/kmsg"] = (fn["dev/kmsg"][0], [m for m in fn["dev/kmsg"][1] if m not in gone])
            n.d21_files(fo, fn, d21o, console=False)
        if not raw and n.d4_default(fo, fn):
            note += " (W922 step 4: the credential check's vendor-default wording = the reference's, D4_DEFAULT / D4_NONE)"
        # D-20 (W1000, vie_native's): the LCT no-address line reworded — a script -> native declaration, so declared only where
        # the REFERENCE has lct.sh's misspelled line and the new side its config_onu line (as vie_native.d20; D-14 / D-17 alike):
        # the two go together, one for one (a count that differs is a difference). A NATIVE reference (the default HEAD since
        # #657 B) already says the config_onu line: nothing to declare — W1025: declaring on the new side alone stripped its line
        # and left the reference's, so every no-ip= case FAILED (the native --selftest's c2 caught it; the suites ran only the
        # script reference's)
        if not raw:
            r20 = [m for m in fo.get("dev/kmsg", ((), ()))[1] if re.fullmatch(n.D20_KMSG[0], m)]
            n20 = [m for m in fn.get("dev/kmsg", ((), ()))[1] if re.fullmatch(n.D20_KMSG[1], m)]
            if n20 and r20:
                if len(r20) != len(n20):
                    d.append("D-20: the LCT address line, %d in the reference and %d in the new stream" % (len(r20), len(n20)))
                fo["dev/kmsg"] = (fo["dev/kmsg"][0], [m for m in fo["dev/kmsg"][1] if m not in r20])
                fn["dev/kmsg"] = (fn["dev/kmsg"][0], [m for m in fn["dev/kmsg"][1] if m not in n20])
                note += " (D-20: the LCT address line reworded)"
        # D-31 (W1433 AU3, vie_native's): the LCT protocol line — lct.sh's "Setting Lct Proto back to static ... uci set
        # network.lct.proto=static", which set nothing, is config_onu's line saying the protocol is left as configured. The
        # reference's text is the SAME in a script and a native reference (the native step kept it under [lct.sh]), so unlike D-20
        # it is declared for both shapes: where the reference has the old line and the new side the new one, as many times
        if not raw:
            r31 = [m for m in fo.get("dev/kmsg", ((), ()))[1] if re.fullmatch(n.D31_KMSG[0], m)]
            n31 = [m for m in fn.get("dev/kmsg", ((), ()))[1] if re.fullmatch(n.D31_KMSG[1], m)]
            if n31 and r31:
                times = lambda ms: sum(int(m.rsplit(" x", 1)[1]) for m in ms)
                if times(r31) != times(n31):
                    d.append("D-31: the LCT protocol line, %d in the reference and %d in the new stream" % (times(r31), times(n31)))
                fo["dev/kmsg"] = (fo["dev/kmsg"][0], [m for m in fo["dev/kmsg"][1] if m not in r31])
                fn["dev/kmsg"] = (fn["dev/kmsg"][0], [m for m in fn["dev/kmsg"][1] if m not in n31])
                note += " (D-31: the LCT protocol line reworded)"
        # D-25 (W1154, vie_native's): the knob phase's host path limit line (mod_onu's host_shaper) is new-only — declared only
        # where the reference has none, ONE line once (the knob runs once per boot); a second one stays a difference
        if not raw and "dev/kmsg" in fn:
            r25 = [m for m in fo.get("dev/kmsg", ((), ()))[1] if re.fullmatch(n.D25_KMSG, m)]
            n25 = [m for m in fn["dev/kmsg"][1] if re.fullmatch(n.D25_KMSG, m)]
            if n25 and not r25:
                if len(n25) != 1 or not n25[0].endswith(" x1"):
                    d.append("D-25: the host path limit line, %s in the new stream" % n25)
                fn["dev/kmsg"] = (fn["dev/kmsg"][0], [m for m in fn["dev/kmsg"][1] if m not in n25])
                note += " (D-25: the host path limit line)"
        # D-35 (W1457 UC; the docstring): the retired settings still set, said at config_onu's start — new-only, declared only
        # where the reference has none of the lines, each once and naming an option the new configuration holds
        if not raw and "dev/kmsg" in fn:
            r35 = [m for m in fo.get("dev/kmsg", ((), ()))[1] if re.fullmatch(D35_KMSG, m)]
            n35 = [m for m in fn["dev/kmsg"][1] if re.fullmatch(D35_KMSG, m)]
            if n35 and not r35:
                bad = [m for m in n35 if not m.endswith(" x1") or not d35_holds(fn, re.fullmatch(D35_KMSG, m).group(1))]
                if bad:
                    d.append("D-35: the retired-option report's line(s) %s: not once, or an option the configuration lacks" % bad)
                fn["dev/kmsg"] = (fn["dev/kmsg"][0], [m for m in fn["dev/kmsg"][1] if m not in n35])
                note += " (D-35: the retired settings still set, said at config_onu's start)"
        # D-33 (W1437 SO2, vie_native's — the ONE model: d33_word / d33_text / d33_files): the start-offset knob writes the option's
        # word or the option table's default over the box's driver default and logs ONE line — declared only where the reference
        # has none: that syslog line once (read from each side's WHOLE /dev/kmsg view, also where a case does not compare it —
        # onu0_absent; its place is L1's axis, as D-25's), its text the knob's for the new side's configuration; then that copy
        # leaves the compared view and the parameter file holding exactly that word is read as the reference's
        if not raw:
            def k33s(side, conv):
                view = n.kmsg_view(conv(side["files"].get("dev/kmsg", "")), [conv(n.logger_join(l)) for l in side["stream"]])
                return [m for m in view[1] if re.fullmatch(n.D33_KMSG, m)]
            r33, n33 = k33s(ref, n.d9), k33s(new, lambda x: x)
            if n33 and not r33:
                word, opt = n.d33_word(fn)
                k33 = "[onu] %s x1" % n.d33_text(word, opt)
                if n33 != [k33]:
                    d.append("D-33: the start offset line, %s in the new syslog (want the knob's for this configuration, once)"
                             % n33)
                else:
                    if "dev/kmsg" in fn:
                        fn["dev/kmsg"] = (fn["dev/kmsg"][0], [m for m in fn["dev/kmsg"][1] if m != k33])
                    n.d33_files(fo, fn, word)
                    note += " (D-33: the start offset knob's line and its write)"
        if not raw:
            if k28:
                # D-28, the file side: the i2c-0 check's per-boot record and the old "is it loaded?" marker file are gone with
                # it (W1291: the driver keeps `loaded`) — dropped from the reference only where the new side has neither
                for f in (n.D26_REC, "tmp/run/omci-ng/sfp_i2c.loaded"):
                    if f not in fn:
                        fo.pop(f, None)
            # D-27, the file side: sfp_i2c.br's base (A0[0..63]) with its CC_BASE the sum of its bytes — that byte alone
            if D27_MODE != "off" and d27_rec(fo.get(D27_REC), fn.get(D27_REC)):
                fn[D27_REC] = fo[D27_REC]
                note += " (D-27: the run record's CC_BASE)"
            # D-29 (vie_native.d29_files): lct.sh's network.lct.macaddr copy — the reference's alone, its value the MAC it programmed
            d29 = n.d29_files(fo, fn, d29_words(ref["ioctl"])) if D29_MODE != "off" else None
            if d29:
                note += " (D-29: lct.sh's network.lct.macaddr copy — %s)" % d29
        # D-23 (W1036, vie_native's): the lct step ends with the env's ipaddr / netmask / gatewayip made equal to network.lct —
        # declared only where the new side says so ("Setting …" / "Removing Gateway …" in its syslog) and the reference does not:
        # those lines go, the env's CURRENT copies compare without the three variables (each line's value checked), and the
        # Save & Apply record (config_onu's own file; its LCT keys left) is not compared
        d23 = []
        if not raw:
            for side in (fo, fn):
                side.pop("tmp/run/omci-ng/config_onu.intent", None)
            # (read from each side's RAW syslog file and its stream: a case's own declarations — ip_glob, files_skip — may have
            # dropped the syslog view's copies; the real config_onu logs to syslog, the box's stub stream may carry logger lines)
            core = n.D23_KMSG[:-len(r" x\d+")]
            def lines23(side):
                raw_k = str(side["files"].get("dev/kmsg", ""))
                got = ["<" + m.group(0) + ">" for m in re.finditer(core, raw_k)]
                return got + [l for l in side["stream"] if re.fullmatch(n.D23_LINE, l)]
            n23 = lines23(new)
            if n23 and not lines23(ref):
                d23 = n23
                if "dev/kmsg" in fn:
                    fn["dev/kmsg"] = (fn["dev/kmsg"][0], [m for m in fn["dev/kmsg"][1] if not re.fullmatch(n.D23_KMSG, m)])
                note += " (D-23: the env's LCT address made equal to network.lct)"
        strip23 = (lambda t: "\n".join(l for l in t.split("\n") if l.partition("=")[0] not in n.D23_VARS)) if d23 else (lambda t: t)
        # D-17 (W949, vie_native's): declared only where the reference's env holds the O7 latch AND the new side says it moved
        # it (as D-14: a reference that already moves it has no variable left, so nothing is declared) — the one line goes, the
        # new file must hold the old reader's value, and the env's current copy must be the reference's without the variable
        d17 = None
        if not raw and any(re.fullmatch(n.D17_KMSG, m) for m in fn.get("dev/kmsg", ((), ()))[1]):   # (files_skip may drop it)
            d17 = n.d17_value(ref)
        if d17 is not None:
            moved = [m for m in fn["dev/kmsg"][1] if re.fullmatch(n.D17_KMSG, m)]
            if len(moved) != 1:
                d.append("D-17: the new side's one \"emergency stop moved\" line (%d)" % len(moved))
            fn["dev/kmsg"] = (fn["dev/kmsg"][0], [m for m in fn["dev/kmsg"][1] if m not in moved])
            got = fn.pop("etc/omci-ng/ploam_emergency_stop_state", None)
            if "etc/omci-ng/ploam_emergency_stop_state" in fo:
                d.append("D-17: the reference has the latch file")
            if got not in (d17 + "\n", hashlib.md5((d17 + "\n").encode()).hexdigest()):
                d.append("D-17: the latch file holds %r, the env said %r" % (got, d17))
            co_, cn_ = n.env_current(ref["env"]), n.env_current(new["env"])
            want = strip23("\n".join(l for l in co_["content"].split("\n") if l.partition("=")[0] != n.D17_ENV))
            if not (cn_["crc_ok"] and strip23(cn_["content"]) == want):
                d.append("D-17: the new env's current copy is not the reference's without %s" % n.D17_ENV)
            note += " (D-17: the O7 latch moved from the env to its file, %s)" % d17
        elif d23:
            co_, cn_ = n.env_current(ref["env"]), n.env_current(new["env"])
            if opts.get("d2_env"):            # W922 step 2's variables-in-any-order rule, the three LCT variables left out
                s23 = lambda env: [dict(c, content=strip23(c["content"])) for c in env]
                if not env_vars_equal(s23([co_]), s23([cn_]), opts.get("d2_loid", {})) and not \
                        env_vars_equal(s23([dict(co_, flag=cn_["flag"])]), s23([cn_]), opts.get("d2_loid", {})):
                    d.append("D-23: the new env's current copy differs from the reference's beyond ipaddr / netmask / gatewayip")
            elif not (cn_["crc_ok"] and strip23(cn_["content"]) == strip23(co_["content"])):
                d.append("D-23: the new env's current copy differs from the reference's beyond ipaddr / netmask / gatewayip")
            nv = dict(l.partition("=")[::2] for l in cn_["content"].split("\n") if "=" in l)
            for m in d23:
                g = re.search(r"Setting (IP Address|Netmask|Gateway IP Address): ([0-9.]+)\.>", m)
                if g and nv.get({"IP Address": "ipaddr", "Netmask": "netmask", "Gateway IP Address": "gatewayip"}[g.group(1)]) != \
                        g.group(2):
                    d.append("D-23: %r but the env holds another value" % m)
        elif ref["env"] != new["env"] and not (not raw and opts.get("d2_env") and env_vars_equal(ref["env"], new["env"],
                                                                                                opts.get("d2_loid", {}))):
            d.append("env image")
        if fo != fn:
            d.append("files")
        print("  %-4s %-28s %4d/%4d ioctls  %s%s" % ("ok" if not d else "FAIL", name, len(ref["ioctl"]), len(new["ioctl"]),
                                                    "byte-identical" if not d else "DIFFERS: " + ", ".join(d), note))
        if d or verbose:
            if ref["ioctl"] != new["ioctl"]:
                for l in list(difflib.unified_diff(ref["ioctl"], new["ioctl"], lineterm="", n=1))[:80]:
                    print("      " + l[:400])
            elif verbose:
                print("      " + "\n      ".join(l[:200] for l in ref["ioctl"]))
            for k in sorted(set(fo) | set(fn)):
                if fo.get(k) != fn.get(k):
                    print("    file %s: ref %s | new %s" % (k, str(fo.get(k))[:200], str(fn.get(k))[:200]))
                    if isinstance(fo.get(k), str) and isinstance(fn.get(k), str) and k.startswith("etc/"):
                        for ln in list(difflib.unified_diff(fo[k].splitlines(), fn[k].splitlines(), lineterm="", n=0))[2:12]:
                            print("      " + ln[:200])
                    if k == "dev/kmsg" and isinstance(fo.get(k), tuple) and isinstance(fn.get(k), tuple):
                        # the syslog messages each side has and the other lacks (the 200-character cut above hides them)
                        print("      kmsg kernel lines equal: %s" % (fo[k][0] == fn[k][0]))
                        for m in fo[k][1]:
                            if m not in fn[k][1]:
                                print("      kmsg ref-only: %s" % m[:300])
                        for m in fn[k][1]:
                            if m not in fo[k][1]:
                                print("      kmsg new-only: %s" % m[:300])
            if ref["env"] != new["env"]:
                print("    env ref %s\n    env new %s" % (ref["env"], new["env"]))
        return name, d, buf.getvalue()
    finally:
        if tout is not None:
            tout.tl.buf = None


def run_cases(ctx, bins_ref, bins_new, only=None, all_=False, raw=False, verbose=False, quiet=False):
    sys.path.insert(0, HERE)
    import test_slots
    cases, _ = n.all_cases()
    if not all_:
        cases = [c for c in cases if c[0] in L2_CASES]
    cases = [c for c in cases if not c[4].get("new_only")]
    if only:
        cases = [c for c in cases if re.fullmatch(only, c[0])]
    if not cases:
        broken("zero cases ran (filter %r)" % only)
    real = sys.stdout
    sys.stdout = v._ThreadOut(real)
    try:
        res = test_slots.pmap(lambda c: check(ctx, c, bins_ref, bins_new, raw, verbose), cases, rss_mb=250, label="gbx")
    finally:
        sys.stdout = real
        n.cleanup_boxes()
    fails = []
    for name, d, text in res:
        if not quiet or d:
            sys.stdout.write(text)
        if "BROKEN" in d:
            sys.stdout.write(text)
            broken("case %s" % name)
        if d:
            fails.append("%s: %s" % (name, ", ".join(d)))
    return fails


def trees(a):
    if a.old_dir:
        ref_tree, ref_out = v.work_tree(a.old_dir), n.outside_for_dir(a.old_dir)
    else:
        ref_tree, ref_out = v.git_tree(a.old_rev), n.outside_for_rev(a.old_rev)
    ref_tree.pop("@rcd", None)
    new_tree, new_out = v.work_tree(), n.outside_for_dir(v.OWRT)
    if a.native_from:      # vie_native's: the staged pair + W888 §6 items 3-4 simulated (printed)
        new_tree, new_out, notes = n.native_from(new_tree, new_out, a.native_from)
        for x in notes:
            print("[gpon_boot_xdiff] " + x)
    return ref_tree, ref_out, new_tree, new_out


def main():
    ap = argparse.ArgumentParser(description="L2: the native bring-up's ioctl stream vs today's (W889)")
    ap.add_argument("--ref-rev", default="HEAD", help="omci-utils-ng revision of the reference programs (outer repo)")
    ap.add_argument("--old-rev", default="HEAD", help="openwrt revision of the reference init scripts")
    ap.add_argument("--old-dir")
    ap.add_argument("--native-from")
    ap.add_argument("--shim", action="store_true")
    ap.add_argument("--case")
    ap.add_argument("--all", action="store_true")
    ap.add_argument("--selftest", action="store_true")
    ap.add_argument("--work", default=os.path.join(ONG, "build/scratch/gpon_boot_xdiff"))
    ap.add_argument("--root", default=v.RFS)
    ap.add_argument("-v", action="store_true")
    a = ap.parse_args()
    work = os.path.abspath(a.work)
    os.makedirs(work, exist_ok=True)
    ref_tree, ref_out, new_tree, new_out = trees(a)
    ref_src = ref_tree_src(a.ref_rev, work)
    bins_ref = build(ref_src, os.path.join(work, "bin_ref"))
    if a.selftest:
        # The controls follow the REFERENCE's shape (W919, #658). A NATIVE reference (etc/init.d/gpon + gpon_early: the default
        # HEAD since #657 B, which made the shim controls BROKEN — the shim needs the retired scripts): every control runs the
        # reference's own native pair, and each mutant is the reference changed in ONE place (its programs rebuilt from its own
        # sources with a mutant flag, or its gpon script edited). A SCRIPT reference (the suites' pinned pre-switch 30d6b5b9):
        # the shim controls, unchanged — they prove the declarations of the script -> native comparison.
        ok = True

        def ctl(label, ctx, bref, bnew, must_fail, only=None, raw=False, all_=False):
            f = run_cases(ctx, bref, bnew, only=only, all_=all_, raw=raw, quiet=True)
            landed = bool(f) if must_fail else not f
            print("[gpon_boot_xdiff] %s must %s: %s" % (label, "FAIL" if must_fail else "PASS",
                                                      "landed" if landed else "DID NOT LAND"))
            for x in f[:6]:
                print("    " + x)
            return landed
        # d27u (W1255): D-27's model on synthetic pairs — the checksum bytes made the sums are declared; a data byte beside
        # them, a checksum that is not the sum, another reply or minor, a record with a data byte moved are not
        good27, bad27 = d27_controls()
        print("[gpon_boot_xdiff] d27u D-27's model on its synthetic pairs: %s" %
              ("landed" if good27 else "DID NOT LAND (%s)" % "; ".join(bad27)))
        ok &= good27
        if n.is_native(ref_tree):
            if not os.path.isfile(os.path.join(ref_src, "lib/gpon/cli_join.c")):
                broken("--selftest on a native reference needs --ref-rev at or after W917 (lib/gpon/cli_join.c: the one CLI join "
                       "m1 mutates)")

            def same(tree):
                return n.Ctx(a.root, ref_tree, tree, ref_out, ref_out, None, None, False, False)
            ok &= ctl("c1 the reference against itself, no declaration", same(ref_tree), bins_ref, bins_ref, False, raw=True)
            # (over EVERY case: a declaration fires per case — D-14 fired one-sided in lct_ifname_only / lct_none)
            ok &= ctl("c2 the reference against itself WITH the declarations, every case (none may fire on one side alone)",
                      same(ref_tree), bins_ref, bins_ref, False, all_=True)
            m1 = build(ref_src, os.path.join(work, "bin_m1"), ["GBX_ONU_FL=-DGPON_MUTANT_JOIN_NO_SPACE"])
            ok &= ctl("m1 onu + config_onu without the CLI's trailing space", same(ref_tree), bins_ref,
                      dict(bins_ref, onu=m1["onu"], config_onu=m1["config_onu"]), True, only="base")
            m2 = build(ref_src, os.path.join(work, "bin_m2"), ["GBX_OPTIC_FL=-DOPTIC_MUTANT_TABLE"])
            ok &= ctl("m2 optic + config_onu with the laser-table mutant", same(ref_tree), bins_ref,
                      dict(bins_ref, optic=m2["optic"], config_onu=m2["config_onu"]), True, only="recover_goi.sh:fresh|base")
            for label, rx, rep in NATIVE_SELFTEST_MUTATIONS:
                mt = n.mutate(ref_tree, "etc/init.d/gpon", rx, rep)
                if mt is None:
                    broken("%s: the pattern is not in the reference's etc/init.d/gpon" % label)
                ok &= ctl(label, same(mt), bins_ref, bins_ref, True, only="base")
        else:
            shim = n.shim_tree(ref_tree, ref_out)
            sho = shim["@outside"]

            def vs(tree):
                return n.Ctx(a.root, ref_tree, tree, ref_out, sho if tree is not ref_tree else ref_out, None, None, False,
                             False)
            ok &= ctl("c1 the reference against itself", vs(ref_tree), bins_ref, bins_ref, False, raw=True)
            ok &= ctl("c2 the reference against the shim", vs(shim), bins_ref, bins_ref, False)
            # (the working tree's programs: a pre-W917 reference revision has no lib/gpon/cli_join.c for the flag to reach)
            m1 = dict(bins_ref, onu=build(ONG, os.path.join(work, "bin_m1"), ["GBX_ONU_FL=-DGPON_MUTANT_JOIN_NO_SPACE"])["onu"])
            ok &= ctl("m1 the shim's onu without the CLI's trailing space", vs(shim), bins_ref, m1, True, only="base")
            m2 = dict(bins_ref, optic=build(ONG, os.path.join(work, "bin_m2"), ["GBX_OPTIC_FL=-DOPTIC_MUTANT_TABLE"])["optic"])
            ok &= ctl("m2 the shim's optic with the laser-table mutant", vs(shim), bins_ref, m2, True,
                      only="recover_goi.sh:fresh|base")
            for label, rel, rx, rep in (("m3 the shim with N before O",) + n.NATIVE_MUTATIONS[0][1:4],
                                        ("m4 the shim's lan.sh with an argument word changed",) + n.NATIVE_MUTATIONS[3][1:4]):
                mt = n.mutate(shim, rel, rx, rep)
                if mt is None:
                    broken("%s: the pattern is not in %s" % (label, rel))
                ok &= ctl(label, vs(mt), bins_ref, bins_ref, True, only="base")
            if n.is_native(new_tree):
                # d21 (W1026): the working tree's native boot without D-21 must FAIL exactly the cases D-21 declares (its
                # model's own controls — a default the registry does not give, an unconfirmed refusal — are vie_native's c6)
                bins_new = build(ONG, os.path.join(work, "bin_new"))
                ctx_new = n.Ctx(a.root, ref_tree, new_tree, ref_out, new_out, None, None, False, False)
                # W1182: and the SAME cases WITH D-21 must PASS — else "fails without it" says nothing about D-21 (r679's
                # release record: the three cases failed either way, on W1169's then-undeclared EEPROM check lines, and the
                # control read "landed")
                on_all = run_cases(ctx_new, bins_ref, bins_new, only=n.D21_CONTROLS[0][1] + "|base", all_=True, quiet=True)
                on = [x for x in on_all if not x.startswith("base: ")]
                n.D21_MODE = "off"
                try:
                    f = run_cases(ctx_new, bins_ref, bins_new, only=n.D21_CONTROLS[0][1], all_=True, quiet=True)
                finally:
                    n.D21_MODE = None
                need = len(n.D21_CONTROLS[0][1].split("|"))
                good = not on and len(f) == need
                print("[gpon_boot_xdiff] d21 the working tree's %d D-21 cases must PASS with it and FAIL without it: %s" %
                      (need, "landed" if good else "DID NOT LAND (%d fail with D-21, %d of %d without)" % (len(on), len(f), need)))
                for x in on[:6]:
                    print("    with D-21: " + x)
                ok &= good
                # d28 (W1298 §9): case base (the reference's i2c-0 check, E1 and its record; ours LISTEN d0 / d1) must PASS with
                # D-28 (the run above) and FAIL without it
                global D28_MODE
                D28_MODE = "off"
                try:
                    f = run_cases(ctx_new, bins_ref, bins_new, only="base", quiet=True)
                finally:
                    D28_MODE = None
                b_on = [x for x in on_all if x.startswith("base: ")]
                print("[gpon_boot_xdiff] d28 case base must PASS with D-28 and FAIL without it: %s" %
                      ("landed" if f and not b_on else "DID NOT LAND (with: %s; without: %s)" % (b_on or "pass", f or "pass")))
                ok &= bool(f) and not b_on
                # d27 (W1255): case base (the built-in default images: no stored A0 / A2 in the box's env) must PASS with D-27
                # (the run above) and FAIL without it — the reference (710f3113, before W1238) loads stock2's sums 00 / 00 / ff
                global D27_MODE
                D27_MODE = "off"
                try:
                    f = run_cases(ctx_new, bins_ref, bins_new, only="base", quiet=True)
                finally:
                    D27_MODE = None
                print("[gpon_boot_xdiff] d27 case base must PASS with D-27 and FAIL without it: %s" %
                      ("landed" if f and not b_on else "DID NOT LAND (with: %s; without: %s)" % (b_on or "pass", f or "pass")))
                ok &= bool(f) and not b_on
                # d29 (GX1): case lct.sh:nomac_flash (a flash boot with ip=: the reference's lct.sh commits its network.lct.macaddr
                # copy) must PASS with D-29 and FAIL without it — W1182: the PASS half is what makes the FAIL D-29's
                global D29_MODE
                c29 = r"lct\.sh:nomac_flash"
                on29 = run_cases(ctx_new, bins_ref, bins_new, only=c29, all_=True, quiet=True)
                D29_MODE = "off"
                try:
                    f = run_cases(ctx_new, bins_ref, bins_new, only=c29, all_=True, quiet=True)
                finally:
                    D29_MODE = None
                print("[gpon_boot_xdiff] d29 case lct.sh:nomac_flash must PASS with D-29 and FAIL without it: %s" %
                      ("landed" if f and not on29 else "DID NOT LAND (with: %s; without: %s)" % (on29 or "pass", f or "pass")))
                ok &= bool(f) and not on29
                # d29m (vie_native's c4 row for D-29, the same mutant): the declaration is narrow — the working tree's boot
                # committing ANOTHER LCT MAC copy into network.lct must still FAIL the case D-29 was declared for
                m29 = [x for x in n.NATIVE_REAL_MUTATIONS if x[0].startswith("D-29:")]
                if len(m29) != 1:
                    broken("d29m: vie_native.NATIVE_REAL_MUTATIONS holds %d D-29 rows (want 1)" % len(m29))
                label, rel, rx, rep, case = m29[0]
                mt = n.mutate(new_tree, rel, rx, rep)
                if mt is None:
                    broken("d29m %s: the pattern is not in the working tree's %s" % (label, rel))
                ok &= ctl("d29m " + label, n.Ctx(a.root, ref_tree, mt, ref_out, new_out, None, None, False, False), bins_ref,
                          bins_new, True, only=re.escape(case), all_=True)
        print("[gpon_boot_xdiff] selftest %s" % ("PASS: every control landed" if ok else "FAIL"))
        sys.exit(0 if ok else 2)
    if a.shim:
        new_tree, new_out = n.shim_tree(ref_tree, ref_out), None
        new_out = new_tree["@outside"]
        bins_new = bins_ref
    else:
        if not n.is_native(new_tree):
            print("BROKEN PROBE: gpon_boot_xdiff: the new tree has no etc/init.d/gpon + gpon_early (--native-from DIR, --shim)")
            sys.exit(2)
        bins_new = build(ONG, os.path.join(work, "bin_new"))
    ctx = n.Ctx(a.root, ref_tree, new_tree, ref_out, new_out, None, None, False, a.v)
    fails = run_cases(ctx, bins_ref, bins_new, only=a.case, all_=a.all, verbose=a.v)
    if fails:
        print("[gpon_boot_xdiff] FAIL:\n  " + "\n  ".join(fails))
        sys.exit(1)
    print("[gpon_boot_xdiff] PASS: every case's ioctl stream, env image and files byte-identical (reference %s + omci-utils-ng %s,"
          " new %s)" % (a.old_dir or a.old_rev, a.ref_rev, "the shim" if a.shim else "the working tree"))
    sys.exit(0)


if __name__ == "__main__":
    import signal
    for _sig in (signal.SIGTERM, signal.SIGHUP, signal.SIGINT):
        signal.signal(_sig, lambda s, _f: sys.exit(128 + s))
    main()
