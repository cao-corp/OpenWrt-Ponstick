#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""cb_box_test.py --co build/mips/config_onu.vie --busybox BUSYBOX --tree OPENWRT_DIR --work DIR [--control-co BIN]
— `config_onu boot` RUN in a box (TASKS #657 step B, W888; the W898 review's F1 / F3 / F4 / F6 / F8 / N4 / N9).

A user-namespace chroot (`unshare -rm -n`, qemu-mips via binfmt) holding the image's busybox, config_onu's VIE build (its driver
CLI = the box's /usr/sbin/{onu,optic}, its log lines also in /tmp/.w532cmd) and logging STUBS for every program the stages
run (onu, optic, sfp_i2c — `-g` prints `nSerial=HWTCF1F1F1F1` —, gpio_setup.sh, omng, uci, ip, ifup, ubus); /etc/config from
gpon-stack-config's files plus a network file; /proc and /dev as files. The U-Boot env named by /etc/fw_env.config is /dev/mtd1 =
a bind mount of /dev/null, a CHARACTER device: config_onu's MTD rule refuses every env-writing child there (the VIE build has
the MTD switch off) — the condition of W898 F1.
Cases (each a fresh box):
  refuse     `boot chain` without --at-boot / --force: rc 2, the reason on stderr, nothing run (F8)
  normal     both device nodes: the chain's stream (optic_mode_set … config_apply … ploam_init … gpei; no `sfp_i2c -d yes`:
             the early stage sets the EEPROM up once, W1291), and
             `sfp_i2c -g` RUN although the guard refuses, its serial registered (`onu gtcsns HWTCF1F1F1F1`) (F1); boot.json
             valid (status_check.py --tool boot), complete; no boot_incomplete
  nooptic    no /dev/optic0 (wait 500 ms): no optic verb, no PON verb (N skipped after O); boot_incomplete
             names the reason; boot.json: O and N skipped, complete false; rc 1; omcid.sh then logs why and starts no omcid; the
             lan stage still runs (`lani` …) (F4), and, with no `ip=` on the command line, its LCT step logs the one config_onu
             line naming the address it keeps (D-20)
  noonu      no /dev/onu0 (wait 500 ms): one err line, every step runs (F6)
  lct_proto  W1433 (D-31): network.lct.proto 'dhcp', then unset: the lan stage's LCT step leaves the protocol alone (no
             `uci set network.lct.proto`), says so in one config_onu line naming it, and still commits network — never lct.sh's
             "Setting Lct Proto back to static ... uci set network.lct.proto=static", which named a change it never made
  crash_i    step I's child dies on SIGSEGV: N still runs (gpei in the stream), boot.json I crashed, rc 1 (F3)
  hang_o     step O's child hangs past its bound (5 s): stopped, N skipped, boot_incomplete (F4); no `omng goi_normalise` child
             runs (W908 F-B: the normaliser is in process, nothing is bound, so N4's unbind is gone)
  omcid_ok   omcid.sh with no boot_incomplete: its procd instance is opened (the marker branch is inert)
  gtccs_n3   `gtccs` answered errorcode=-1: the line logged names the verb and the reply; the planted PLOAM password words reach
             the driver but no log, console or kmsg line (N3); boot.json carries no canary (status_check --canary)
  cfg_wins   W922 (TASKS #657 D2): a CONFIGURED gpon.onu.nSerial (16-hex notation) and gpon.onu.ploam_password are what
             gtcsns / gtccs carry — not `-g`'s serial, not the vendor default (the EEPROM and env writes are refused in this
             box: the configuration alone decides); `-g` is not run at all (step 2: it only prints)
  cfg_bad    W922: a configured serial / password the driver cannot take falls to the chain (-g's serial — the onu step's own
             -g, step I leaves a configured value alone —; the env is unreadable here, so the vendor default, ten 0x30: step 4
             retired gpon.ploam.nPassword, whose shipped value it was — a value planted in that option is NOT read)
  ploam_bad  W1023 (W1020 O3): gpon.ploam.rogue_msg_repeat_upstream_reset '4' (7.5.1's gtc_cfg_set refuses it with -5 and
             stores nothing), ploam_timeout_1 'x1' (no number) and ploam_timeout_2 absent: gtccs still carries the configured
             password (the canary) and every other value, the two refused ones replaced by the registry's defaults (3, 11000) and
             the absent one by its default (100); one daemon.err line per refusal names the option, the value and the rule;
             boot.json refused[] holds exactly the two (status_check valid, no canary)
  record     W1434 ZA: a board whose sticks.json row names a calibration RECORD (T&W's: /proc/mtd's "uboot" holds that boot
             loader's banner, SECTION_EGIS a synthetic record of port_scoping/scripts/pmg3000_sim.py), no stamp: step R alone
             (CB_TEST_ONLY=R) writes the five files == pmg3000_sim.goi_files with the env path's modes, the stamp, one line naming
             the record, R ok, no fw_printenv pipeline; a second boot reads nothing (the stamp)
  record_bad a damaged record (its CRC), the boot loader's defaults over an erased block (no archive), no SECTION_EGIS on the
             map: R failed, NOTHING written (the shipped goi_config byte for byte, no table, no stamp), one line saying why
  env_path   the MA5671A's path (no board row: the default) without the stamp: step R runs the env pipeline as before
             (`Recovering goi_config from U-Boot.`; the box has no fw_printenv, so R fails), no record is read, nothing written
  (the canary: every other case plants a CONFIGURED hex PLOAM password whose ten words are the canary — N3: they reach `gtccs`
             and no log line; until W922 step 4 the canary sat in gpon.ploam.nPassword, the fallback this box's unreadable env
             used)
  (normal: this box's env cannot be read, so step I's id_anchor does not ask the EEPROM for a serial — W922 step 2 asks only
             a readable one — and the onu step's own `-g` registers it, as before: F1)
--only CASE,… runs only those cases; --keep-status DIR (make test-config_onu-boot-json, a test-status-json producer) copies the
  normal run's boot.json to DIR/boot/boot.json and the nooptic run's to DIR/boot/boot.incomplete.json (status_check --all
  validates both), with the planted PLOAM password words as boot.canaries — each copied only when status_check passed it here.
--control-co BIN (optional): the same `normal` box with an OLDER config_onu.vie (vie/mkref.py, e.g. W888's first commit) must NOT
  run `sfp_i2c -g` — proves the box's guard really refuses (the F1 control). Run under port_scoping/scripts/host_guard.sh.
rc 0 every case passed · 1 a case failed · 2 BROKEN (a box could not be built or run)."""
import argparse, json, os, shutil, subprocess, sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "..", "tools"))
from image_box import run_root  # noqa: E402  (W929: THE image box)
SIM_DIR = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "..", "..", "port_scoping", "scripts")

HERE = os.path.dirname(os.path.abspath(__file__))
STATUS_CHECK = os.path.abspath(os.path.join(HERE, "../../../common/status_check.py"))
STUB = r'''#!/bin/sh
n=${0##*/}
echo "$n $*" >> /stub.log
case "$n $1" in
"sfp_i2c -g") echo "nSerial=HWTCF1F1F1F1" ;;
"onu gtccs") [ -e /fail_gtccs ] && echo "errorcode=-1" || echo "errorcode=0" ;;
onu*|optic*) echo "errorcode=0" ;;
esac
exit 0
'''
NETWORK = """
config interface 'loopback'
	option device 'lo'
	option proto 'static'
	option ipaddr '127.0.0.1'
	option netmask '255.0.0.0'

config interface 'lct'
	option device 'lct0'
	option proto 'static'
	option ipaddr '192.168.1.1'
	option netmask '255.255.255.0'
	option macaddr '1a:2b:3c:4d:5f:0d'
"""
# W922 step 4: the canary is a configured PLOAM password (hex notation), whose ten words gtccs carries as these two halves
CANARY_HEX = "c1c2c3c4c5c6c7c8c9ca"
CANARY = ("0xc1 0xc2 0xc3 0xc4 0xc5", "0xc6 0xc7 0xc8 0xc9 0xca")
VENDOR_DEFAULT = "0x30 0x30 0x30 0x30 0x30 0x30 0x30 0x30 0x30 0x30"
CMDLINE = "console=ttyLTQ0,115200 mem=63M panic=10 ethaddr=1a:2b:3c:4d:5f:0b\n"
OMCID_T = r'''procd_open_instance() { echo "procd_open_instance $*" >> /stub.log; }
procd_set_param() { :; }
procd_close_instance() { echo "procd_close_instance" >> /stub.log; }
procd_send_signal() { :; }
logger() { echo "logger $*" >> /stub.log; }
uci() { :; }
. /etc/init.d/omcid.sh
start_service
'''


class Broken(Exception):
    pass


def build(R, a, optic=True, onu=True, pw_canary=True):
    shutil.rmtree(R, ignore_errors=True)
    for d in ("bin", "sbin", "usr/sbin", "usr/bin", "usr/libexec/omci-ng", "etc/config", "etc/init.d", "etc/optic", "dev", "proc",
              "tmp", "var/run", "var/lock", "sys"):
        os.makedirs(os.path.join(R, d))
    shutil.copy(a.busybox, os.path.join(R, "bin/busybox"))
    os.chmod(os.path.join(R, "bin/busybox"), 0o755)
    for l in ("sh", "cat", "echo", "env"):
        os.symlink("busybox", os.path.join(R, "bin", l))
    for p in ("usr/sbin/onu", "usr/sbin/optic", "usr/sbin/sfp_i2c", "usr/sbin/gpio_setup.sh",
              "usr/sbin/omng", "sbin/uci", "sbin/ip", "sbin/ifup", "bin/ubus"):
        with open(os.path.join(R, p), "w") as f:
            f.write(STUB)
        os.chmod(os.path.join(R, p), 0o755)
    shutil.copy(a.co, os.path.join(R, "usr/sbin/config_onu"))
    os.chmod(os.path.join(R, "usr/sbin/config_onu"), 0o755)
    cfg = os.path.join(a.tree, "package/gpon/gpon-stack-config/files/etc/config")
    for n in os.listdir(cfg):
        shutil.copy(os.path.join(cfg, n), os.path.join(R, "etc/config", n))
    open(os.path.join(R, "etc/config/network"), "w").write(NETWORK)
    # the canary (W922 step 4): a CONFIGURED PLOAM password in hex notation — the chain hands its ten words to `gtccs`; they
    # must reach the driver and nothing else. Until step 4 it was planted in gpon.ploam.nPassword (the fallback this box's
    # unreadable env used: /dev/mtd1 = /dev/null), an option no reader reads any more
    if pw_canary:
        onu_opts(R, "\toption ploam_password_fmt 'hex'\n\toption ploam_password '%s'\n" % CANARY_HEX)
    shutil.copy(os.path.join(a.tree, "package/gpon/gpon-stack-config/files/etc/init.d/omcid.sh"), os.path.join(R, "etc/init.d"))
    open(os.path.join(R, "t_omcid.sh"), "w").write(OMCID_T)
    open(os.path.join(R, "etc/fw_env.config"), "w").write("/dev/mtd1 0x0 0x10000 0x10000\n/dev/mtd1 0x40000 0x10000 0x10000\n")
    open(os.path.join(R, "etc/optic/.goi_recovered"), "w").close()       # step R: nothing to recover
    for n in ("null", "mtd1", "kmsg", "console"):
        open(os.path.join(R, "dev", n), "w").close()
    if optic:
        open(os.path.join(R, "dev/optic0"), "w").close()
    if onu:
        open(os.path.join(R, "dev/onu0"), "w").close()
    open(os.path.join(R, "proc/cmdline"), "w").write(CMDLINE)
    open(os.path.join(R, "proc/mtd"), "w").write('dev:    size   erasesize  name\nmtd1: 00080000 00010000 "uboot_env"\n')


def onu_opts(R, lines):
    """W922: options added to /etc/config/gpon's 'onu' section"""
    g = os.path.join(R, "etc/config/gpon")
    t = open(g).read()
    if t.count("config gpon 'onu'\n") != 1:
        raise Broken("the gpon config has no single 'onu' section")
    open(g, "w").write(t.replace("config gpon 'onu'\n", "config gpon 'onu'\n" + lines))


def run(R, argv, env=None, timeout=300):
    e = {"PATH": "/usr/sbin:/usr/bin:/sbin:/bin", "QEMU_CPU": "34Kf"}
    e.update(env or {})
    # THE image box (W929): the host's /dev/null bound onto the root's dev/null AND dev/mtd1 (a char device config_onu's mtd
    # guard accepts); a bind that fails ends the box with rc 97 before the program runs
    p = run_root(R, argv, kill_after=timeout, env=e, host_devs=("null", ("mtd1", "/dev/null")))
    if p.returncode == 97:
        raise Broken("the box's /dev/mtd1 char device could not be made (rc %d): %s" % (p.returncode, p.stderr[-300:]))
    return p.returncode, p.stdout, p.stderr


def rd(R, rel):
    p = os.path.join(R, rel)
    return open(p, errors="replace").read() if os.path.exists(p) else None


def main():
    ap = argparse.ArgumentParser()
    for o in ("co", "busybox", "tree", "work"):
        ap.add_argument("--" + o, required=True)
    ap.add_argument("--control-co")
    ap.add_argument("--only", default="", help="cases to run, comma-separated (refuse,normal,nooptic,noonu,crash_i,hang_o,"
                                               "lct_proto,gtccs_n3,cfg_wins,cfg_bad,ploam_bad,record,record_bad,env_path,control); default all")
    ap.add_argument("--keep-status", help="a status-json directory: the normal run's boot.json -> boot/boot.json and the "
                                          "nooptic run's -> boot/boot.incomplete.json, + boot/boot.canaries")
    a = ap.parse_args()
    only = set(x for x in a.only.split(",") if x)

    def wanted(case):
        return not only or case in only

    def keep(R, name):
        """this run's boot.json (already validated by schema_ok) into the status-json fixtures, with the planted canaries"""
        if not a.keep_status:
            return
        d = os.path.join(a.keep_status, "boot")
        os.makedirs(d, exist_ok=True)
        shutil.copy(os.path.join(R, "var/run/omci-ng/boot.json"), os.path.join(d, name))
        open(os.path.join(d, "boot.canaries"), "w").write("\n".join(CANARY) + "\n")
    for f in (a.co, a.busybox):
        if not os.path.isfile(f):
            print("cb_box_test: BROKEN: no %s" % f)
            return 2
    R = os.path.join(os.path.abspath(a.work), "root")
    fails = []
    n = 0

    def ok(case, cond, what):
        nonlocal n
        n += 1
        print("  %-9s %-4s %s" % (case, "ok" if cond else "FAIL", what))
        if not cond:
            fails.append("%s: %s" % (case, what))

    def schema_ok(R):
        doc = rd(R, "var/run/omci-ng/boot.json")
        if doc is None:
            return False, None
        p = subprocess.run([sys.executable, STATUS_CHECK, "--tool", "boot", "--canary", CANARY[0], "--canary", CANARY[1],
                            os.path.join(R, "var/run/omci-ng/boot.json")], capture_output=True, text=True)
        if p.returncode:
            print(p.stdout[-600:] + p.stderr[-600:])
        return p.returncode == 0, json.loads(doc)["boot"]

    def step(doc, i):
        return next((s for s in (doc or {}).get("steps", []) if s["id"] == i), {})

    try:
        if wanted('refuse'):
            # F8
            build(R, a)
            rc, out, err = run(R, ["/usr/sbin/config_onu", "boot", "chain"])
            ok("refuse", rc == 2 and "--force" in err and rd(R, "stub.log") is None, "no --at-boot: rc %d, refused, nothing run" % rc)
            rc, out, err = run(R, ["/usr/sbin/config_onu", "boot", "lan"])
            ok("refuse", rc == 2, "lan without --at-boot: rc %d" % rc)
        if wanted('normal'):
            # normal + F1
            build(R, a)
            rc, out, err = run(R, ["/usr/sbin/config_onu", "boot", "chain", "--at-boot"])
            log = rd(R, "stub.log") or ""
            for want in ("optic optic_mode_set 2", "optic config_apply",
                         "sfp_i2c -g", "onu gtcsns HWTCF1F1F1F1", "onu ploam_init", "onu gpei"):
                ok("normal", want in log, "stream has `%s`" % want)
            # W1291: the chain sets no EEPROM up (E1 gone) — the early stage does, or the monitor when that loaded nothing (W1298 B2)
            for unwanted in ("sfp_i2c -d yes", "sfp_i2c -P enable", "sfp_i2c -e"):
                ok("normal", unwanted not in log, "stream has no `%s` (E1 gone)" % unwanted)
            # W908 (#658 F-B): the goi normaliser runs inside step O — no `omng goi_normalise` child, no bind mount
            ok("normal", "goi_normalise" not in log, "no goi_normalise child (in process since W908)")
            good, doc = schema_ok(R)
            ok("normal", good, "boot.json valid (status_check --tool boot)")
            if good:
                keep(R, "boot.json")
            ok("normal", doc is not None and doc["complete"] and [s["id"] for s in doc["steps"]] == ["R", "I", "O", "N"],
               "boot.json complete, the chain steps in order")
            ok("normal", rd(R, "var/run/omci-ng/boot_incomplete") is None, "no boot_incomplete")
            ok("normal", doc is not None and doc.get("refused") == [], "boot.json refused[] empty: the shipped values all pass")
            ok("normal", all(step(doc, i).get("result") in ("ok", "failed") for i in ("R", "I", "O", "N")),
               "no step crashed / stopped / skipped (results %s)" % [step(doc, i).get("result") for i in ("R", "I", "O", "N")])
            rc2, _, _ = run(R, ["/bin/sh", "/t_omcid.sh"])
            ok("omcid_ok", "procd_open_instance" in (rd(R, "stub.log") or ""), "omcid.sh opens its instance with no boot_incomplete")
        if wanted('nooptic'):
            # F4: no /dev/optic0
            build(R, a, optic=False)
            rc, out, err = run(R, ["/usr/sbin/config_onu", "boot", "chain", "--at-boot"], {"CB_TEST_WAIT_MS": "500"})
            log = rd(R, "stub.log") or ""
            ok("nooptic", rc == 1, "the stage exits 1 (rc %d)" % rc)
            ok("nooptic", "optic " not in log and "onu ploam_init" not in log and "onu gpei" not in log and "sfp_i2c -g" not in log,
               "no optic verb and no PON verb (N skipped after O)")
            ok("nooptic", "sfp_i2c" not in log, "the chain runs no sfp_i2c: the early stage set the EEPROM up (W1291)")
            mk = rd(R, "var/run/omci-ng/boot_incomplete") or ""
            ok("nooptic", "optic.sh" in mk and "optic0" in mk, "boot_incomplete says why: %r" % mk.strip())
            good, doc = schema_ok(R)
            ok("nooptic", good and not doc["complete"] and step(doc, "O").get("result") == "skipped"
               and step(doc, "N").get("result") == "skipped", "boot.json: O and N skipped, complete false")
            if good:
                keep(R, "boot.incomplete.json")
            open(os.path.join(R, "stub.log"), "w").close()
            run(R, ["/bin/sh", "/t_omcid.sh"])
            log = rd(R, "stub.log") or ""
            ok("nooptic", "procd_open_instance" not in log and "omcid not started" in log, "omcid.sh logs why and starts no omcid")
            rc, out, err = run(R, ["/usr/sbin/config_onu", "boot", "lan", "--at-boot"])
            log = rd(R, "stub.log") or ""
            ok("nooptic", "onu lani" in log and "onu lanpe 0" in log, "the lan stage still runs")
            # D-20 (W1000): no ip= on this box's command line (a RAM / image0 boot): one config_onu line naming the address kept
            vl = rd(R, "tmp/.w532cmd") or ""
            ok("nooptic", "logger <-t> <[config_onu]> <No LCT address on the kernel command line: keeping 192.168.1.1>" in vl
               and "Invaild" not in vl and "[lct.sh]> <Inv" not in vl, "no ip=: the LCT step says it keeps network.lct.ipaddr (D-20)")
        if wanted('noonu'):
            # F6: no /dev/onu0
            build(R, a, onu=False)
            rc, out, err = run(R, ["/usr/sbin/config_onu", "boot", "chain", "--at-boot"], {"CB_TEST_WAIT_MS": "500"})
            log, vl = rd(R, "stub.log") or "", rd(R, "tmp/.w532cmd") or ""
            ok("noonu", "/dev/onu0 did not appear" in vl, "one err line for /dev/onu0")
            ok("noonu", "onu ploam_init" in log and "onu gpei" in log and rd(R, "var/run/omci-ng/boot_incomplete") is None,
               "every step runs; no boot_incomplete")
        if wanted('lct_proto'):
            # D-31 (W1433 AU3 SC-1): a protocol other than static is the owner's — kept, and the line says so
            for proto, words in (("dhcp", "The LCT interface's protocol is dhcp, not static: left as configured."),
                                 (None, "The LCT interface has no protocol set (not static): left as configured.")):
                build(R, a)
                net = NETWORK.replace(
                    "\toption device 'lct0'\n\toption proto 'static'\n",
                    "\toption device 'lct0'\n" + ("\toption proto '%s'\n" % proto if proto else ""))
                if net.count("option proto") != 1 + bool(proto):
                    raise Broken("lct_proto: the network file was not rewritten")
                open(os.path.join(R, "etc/config/network"), "w").write(net)
                run(R, ["/usr/sbin/config_onu", "boot", "lan", "--at-boot"])
                log, vl = rd(R, "stub.log") or "", rd(R, "tmp/.w532cmd") or ""
                what = proto or "unset"
                ok("lct_proto", "logger <-t> <[config_onu]> <%s>" % words in vl, "proto %s: the line says it is left (%s)" % (what, words))
                ok("lct_proto", "proto=static" not in vl and "Setting Lct Proto" not in vl,
                   "proto %s: no line naming a change to static" % what)
                ok("lct_proto", "network.lct.proto" not in log, "proto %s: the protocol is not touched" % what)
                ok("lct_proto", "uci commit network" in log, "proto %s: network still committed (the vendor's commit)" % what)
        if wanted('crash_i'):
            # F3: a crash in step I
            build(R, a)
            rc, out, err = run(R, ["/usr/sbin/config_onu", "boot", "chain", "--at-boot"], {"CB_TEST_CRASH": "I"})
            log = rd(R, "stub.log") or ""
            good, doc = schema_ok(R)
            ok("crash_i", rc == 1 and step(doc, "I").get("result") == "crashed" and step(doc, "I").get("rc") == 139,
               "I crashed (rc 139), the stage exits 1")
            ok("crash_i", "onu gpei" in log, "N still runs")
        if wanted('hang_o'):
            # F4 + N4: O stopped at its bound
            build(R, a)
            rc, out, err = run(R, ["/usr/sbin/config_onu", "boot", "chain", "--at-boot"], {"CB_TEST_HANG": "O", "CB_TEST_BOUND": "5"})
            log = rd(R, "stub.log") or ""
            good, doc = schema_ok(R)
            ok("hang_o", step(doc, "O").get("result") == "timeout" and step(doc, "N").get("result") == "skipped",
               "O timeout, N skipped (%s / %s)" % (step(doc, "O").get("result"), step(doc, "N").get("result")))
            ok("hang_o", "goi_normalise" not in log and "onu gpei" not in log, "nothing to unbind (W908); no PON verb")
            ok("hang_o", "did not end in time" in (rd(R, "var/run/omci-ng/boot_incomplete") or ""), "boot_incomplete says why")
        if wanted('gtccs_n3'):
            # N3: a failed gtccs names the verb and the reply, never the PLOAM password words (syslog stub log, console, kmsg)
            build(R, a)
            open(os.path.join(R, "fail_gtccs"), "w").close()
            run(R, ["/usr/sbin/config_onu", "boot", "chain", "--at-boot"])
            log = rd(R, "stub.log") or ""
            seen = "".join(rd(R, p) or "" for p in ("tmp/.w532cmd", "dev/console", "dev/kmsg"))
            ok("gtccs_n3", ("onu gtccs 3600000 5 9 10 " in log) and all(c in log for c in CANARY),
               "the password words reach the driver (the stub's argv)")
            ok("gtccs_n3", "onu gtccs failed: errorcode=-1" in seen, "the failure is logged: `onu gtccs failed: errorcode=-1`")
            ok("gtccs_n3", not any(c in seen for c in CANARY), "no password word in syslog / console / kmsg")
        if wanted('cfg_wins'):
            # W922 step 1: the configuration is what the driver gets (synthetic values)
            build(R, a, pw_canary=False)
            onu_opts(R, "\toption nSerial '434e46470a0b0c0d'\n\toption ploam_password ' CFG PW1'\n")
            run(R, ["/usr/sbin/config_onu", "boot", "chain", "--at-boot"])
            log = rd(R, "stub.log") or ""
            ok("cfg_wins", "sfp_i2c -g" not in log, "no `sfp_i2c -g` at all (W922 step 2: it only prints, the serial is configured)")
            ok("cfg_wins", "onu gtcsns CNFG0A0B0C0D" in log and "onu gtcsns HWTCF1F1F1F1" not in log,
               "gtcsns carries the configured serial, not the stored EEPROM's")
            ok("cfg_wins", "onu gtccs 3600000 5 9 10 255 3 255 3 0 11000 100 0 0x20 0x43 0x46 0x47 0x20 0x50 0x57 0x31 0x00 0x00" in log
               and VENDOR_DEFAULT not in log, "gtccs carries the configured password's ten bytes, not the vendor default")
            seen = "".join(rd(R, p) or "" for p in ("tmp/.w532cmd", "dev/console", "dev/kmsg"))
            ok("cfg_wins", "Using ploam serial number: CNFG0A0B0C0D" in seen, "the boot's log line names the serial it registers")
        if wanted('cfg_bad'):
            build(R, a, pw_canary=False)
            onu_opts(R, "\toption nSerial 'AB=CD'\n\toption ploam_password 'TOOLONGPASSWD'\n")
            # W922 step 4: a value planted in the RETIRED option must not be read (until step 4 it was the fallback here)
            g = os.path.join(R, "etc/config/gpon")
            t = open(g).read()
            open(g, "w").write(t + "\nconfig gpon 'ploam'\n\toption nPassword '%s'\n" % " ".join(CANARY))
            run(R, ["/usr/sbin/config_onu", "boot", "chain", "--at-boot"])
            log = rd(R, "stub.log") or ""
            ok("cfg_bad", "onu gtcsns HWTCF1F1F1F1" in log and log.count("sfp_i2c -g") == 1,
               "an unusable configured serial: the onu step's -g serial, as before (step I leaves the configured text alone)")
            ok("cfg_bad", ("onu gtccs 3600000 5 9 10 255 3 255 3 0 11000 100 0 " + VENDOR_DEFAULT) in log
               and not any(c in log for c in CANARY),
               "an unusable configured password: the vendor default (the env is unreadable), never the retired gpon.ploam.nPassword")
        if wanted('ploam_bad'):
            build(R, a)
            g = os.path.join(R, "etc/config/gpon")
            t0 = open(g).read()
            t1 = (t0.replace("option rogue_msg_repeat_upstream_reset '3'", "option rogue_msg_repeat_upstream_reset '4'")
                  .replace("option ploam_timeout_1 '11000'", "option ploam_timeout_1 'x1'")
                  .replace("\toption ploam_timeout_2 '100'\n", ""))
            if t1.count("'4'") < 1 or "'x1'" not in t1 or "ploam_timeout_2" in t1.split("config gpon 'gtc'")[0]:
                raise Broken("ploam_bad: the shipped gpon file's ploam section is not the one this case edits")
            open(g, "w").write(t1)
            run(R, ["/usr/sbin/config_onu", "boot", "chain", "--at-boot"])
            log = rd(R, "stub.log") or ""
            ok("ploam_bad", ("onu gtccs 3600000 5 9 10 255 3 255 3 0 11000 100 0 " + CANARY[0]) in log,
               "gtccs carries the configured password and every value: the refused ones as 3 / 11000, the absent one as 100")
            vl = rd(R, "tmp/.w532cmd") or ""
            ok("ploam_bad", 'gpon.ploam.rogue_msg_repeat_upstream_reset: "4" is not a number from 1 to 3; this start-up uses 3'
               in vl, "the repeat count's refusal is one named line")
            ok("ploam_bad", 'gpon.ploam.ploam_timeout_1: "x1" is not a number' in vl and "ploam_timeout_2" not in vl,
               "the timer's refusal is named; the absent option is not a refusal")
            good, doc = schema_ok(R)
            ref = [(r["key"], r["value"], r["used"]) for r in (doc or {}).get("refused", [])]
            ok("ploam_bad", good and sorted(ref) == [("gpon.ploam.ploam_timeout_1", "x1", "11000"),
                                                    ("gpon.ploam.rogue_msg_repeat_upstream_reset", "4", "3")],
               "boot.json refused[] = exactly the two (got %s)" % ref)
        if wanted('record') or wanted('record_bad') or wanted('env_path'):
            # W1434 ZA: the calibration record block (step R on a board whose row names one)
            sys.path.insert(0, os.path.abspath(SIM_DIR))
            import pmg3000_sim as S
            shipped = open(os.path.join(a.tree, "package/gpon/gpon-stack-config/files/etc/config/goi_config"), "rb").read()
            files = ("etc/optic/goi_table_laser_ref_base.csv", "etc/optic/goi_table_laser_ref.csv", "etc/optic/goi_table_vapd_bd.csv",
                     "etc/optic/goi_age", "etc/config/goi_config")

            def tw_box(record, egis=True):
                build(R, a)
                os.unlink(os.path.join(R, "etc/optic/.goi_recovered"))
                rows = ['mtd0: 00060000 00010000 "uboot"', 'mtd1: 00010000 00010000 "uboot_env"', 'mtd2: 00720000 00010000 "linux"']
                if egis:
                    rows.append('mtd3: 00010000 00010000 "SECTION_EGIS"')
                    open(os.path.join(R, "dev/mtd3"), "wb").write(record)
                open(os.path.join(R, "proc/mtd"), "w").write("dev:    size   erasesize  name\n" + "\n".join(rows) + "\n")
                open(os.path.join(R, "dev/mtd0"), "wb").write(S.boot_part(S.VER_2014))

            def r_only():
                return run(R, ["/usr/sbin/config_onu", "boot", "chain", "--at-boot"], {"CB_TEST_ONLY": "R"})

            def nothing_written(case):
                ok(case, open(os.path.join(R, "etc/config/goi_config"), "rb").read() == shipped
                   and not any(os.path.exists(os.path.join(R, f)) for f in files[:4])
                   and not os.path.exists(os.path.join(R, "etc/optic/.goi_recovered")),
                   "nothing written: the shipped goi_config, no table, no stamp")
        if wanted('record'):
            tgz = S.egis_tar(4)
            tw_box(S.egis_block(tgz))
            rc, out, err = r_only()
            vl = rd(R, "tmp/.w532cmd") or ""
            good, doc = schema_ok(R)
            ok("record", step(doc, "R").get("result") == "ok", "R ok (%s, rc %d)" % (step(doc, "R").get("result"), rc))
            want = S.goi_files(tgz)
            got = {f: open(os.path.join(R, f), "rb").read() for f in files if os.path.exists(os.path.join(R, f))}
            ok("record", got == want, "the five files == pmg3000_sim.goi_files (differing: %s)" %
               sorted(f for f in files if got.get(f) != want.get(f)))
            modes = {f: os.stat(os.path.join(R, f)).st_mode & 0o777 for f in got}
            ok("record", modes == {f: (0o644 if f.endswith(".csv") else 0o755) for f in files}, "the env path's modes %s" % modes)
            ok("record", os.path.exists(os.path.join(R, "etc/optic/.goi_recovered")), "the stamp")
            ok("record", "Recovering goi_config from SECTION_EGIS." in vl and
               "Laser calibration read from SECTION_EGIS (its APD table built from Tref and VAPD_bd_ref)." in vl
               and "from U-Boot" not in vl and "No laser calibration" not in vl, "the record's lines, not the env's")
            ok("record", "fw_printenv" not in (rd(R, "stub.log") or "") + err, "no fw_printenv pipeline")
            open(os.path.join(R, "tmp/.w532cmd"), "w").close()
            open(os.path.join(R, "dev/mtd3"), "wb").write(b"\xff" * 65536)      # the record gone: a second boot must not look
            r_only()
            ok("record", "recover_goi" not in (rd(R, "tmp/.w532cmd") or "") and
               {f: open(os.path.join(R, f), "rb").read() for f in files} == want, "a second boot reads nothing (the stamp)")
        if wanted('record_bad'):
            good_blk = S.egis_block(S.egis_tar(4))
            bad = bytearray(good_blk)
            bad[200] ^= 1
            for label, blk, egis, words in (
                    ("a damaged record", bytes(bad), True, "the calibration record SECTION_EGIS has a checksum that does not match"),
                    ("the boot loader's defaults over an erased block", S.egis_reinit(b"\xff" * 65536), True,
                     "the calibration record SECTION_EGIS holds no calibration archive"),
                    ("no SECTION_EGIS on the map", b"", False, "the calibration record SECTION_EGIS is not on this flash")):
                tw_box(blk, egis)
                rc, out, err = r_only()
                vl = rd(R, "tmp/.w532cmd") or ""
                good, doc = schema_ok(R)
                ok("record_bad", step(doc, "R").get("result") == "failed", "%s: R failed (%s)" % (label, step(doc, "R").get("result")))
                lines = [ln for ln in vl.split("\n") if "No laser calibration read" in ln]
                ok("record_bad", len(lines) == 1 and words in lines[0] and lines[0].rstrip("> ").endswith("Nothing was written."),
                   "%s: one line saying why: %r" % (label, lines))
                ok("record_bad", "from U-Boot" not in vl and "fw_printenv" not in (rd(R, "stub.log") or "") + err,
                   "%s: the env pipeline not run (the row names the record)" % label)
                nothing_written("record_bad")
        if wanted('env_path'):
            build(R, a)
            os.unlink(os.path.join(R, "etc/optic/.goi_recovered"))
            open(os.path.join(R, "dev/mtd3"), "wb").write(S.egis_block(S.egis_tar(4)))   # a record on the flash, not named by the map
            rc, out, err = r_only()
            vl = rd(R, "tmp/.w532cmd") or ""
            good, doc = schema_ok(R)
            ok("env_path", "Recovering goi_config from U-Boot." in vl and "SECTION_EGIS" not in vl and "No laser calibration" not in vl,
               "the env pipeline's line, no record read")
            ok("env_path", step(doc, "R").get("result") == "failed", "R failed: the box has no fw_printenv (%s)" % step(doc, "R").get("result"))
            nothing_written("env_path")
        if wanted('control'):
            # the F1 control: an older build that skipped -g on the guard's refusal
            if a.control_co:
                a2 = argparse.Namespace(**vars(a))
                a2.co = a.control_co
                build(R, a2)
                run(R, ["/usr/sbin/config_onu", "boot", "chain"])
                log = rd(R, "stub.log") or ""
                ok("control", "sfp_i2c -g" not in log and "onu ploam_init" in log,
                   "the older build skips `sfp_i2c -g` in this box: the guard really refuses here")
    except Broken as e:
        print("cb_box_test: BROKEN: %s" % e)
        return 2
    if n == 0:
        print("cb_box_test: BROKEN: no case ran (--only %r)" % a.only)
        return 2
    print("cb_box_test: %d checks, %d failed" % (n, len(fails)))
    for f in fails:
        print("  FAIL " + f)
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
