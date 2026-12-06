#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""cb_vectors.py --busybox BUSYBOX --tree OPENWRT_DIR --work DIR --out FILE — the expected values of `config_onu boot`'s PURE
rules (boot/cb_pure.c), computed by the SCRIPTS' OWN LINES (TASKS #657 step B, W884 §5.1, W888).

WHY: cb_pure.c re-implements shell lines (falcon_cut_f2, falcon_board_name, falcon_sgmii_mode, falcon_olt_type_get, the
emergency-stop read, onu.sh's SPTC serial, the onu() / optic() failure rules, lct.sh's `ip=` parse, and the argument lists of
gtcsns / gtccs / gtci / psmcs / gpei / lanpcs). A test that states the expected values by hand would only restate cb_pure.c.
Here every expected value is what the script's text — extracted from the gpon-stack-config files of --tree at --scripts-rev,
not copied —
prints when the image's busybox runs it (`sh`, `awk`, `grep`, `cut`, `sed`, `tr` all busybox applets: a scratch bin dir of
links, PATH = only that dir). boot/test/cb_test.c then runs cb_pure.c on the same inputs and compares.

HOW: each case is a directory of input files; ONE busybox sh run walks them all (qemu-user via binfmt for a MIPS busybox: run
this under port_scoping/scripts/host_guard.sh). Its working directory is an EMPTY directory, so a glob character in a value
matches nothing and stays literal — the rule cb_pure.c implements (#CLONE-DELTA(native bring-up) D-1: no glob). Inputs that
reach an `echo $v` with a first word -n / -e / -E (echo's option reading, not modelled, D-1) are marked `echo_opt` and checked
only where the scripts' result cannot depend on it.
OUTPUT: one line per vector, tab-separated, every field hex-encoded ("-" = absent): kind, inputs…, expected.
The case corpus: lct.sh's `ip=` command lines of port_scoping/scripts/vendor_init_equiv.py (LCT_IPS + its extra lct cases,
copied below on 2026-10-24) and its ENV_SHAPES (values with '=', empty, several lines), plus the shapes W884 §5.1 names.
Every script — lib/falcon.sh included — is read from --scripts-rev (default SCRIPTS_REV, openwrt 30d6b5b9, the tree just
before the switch-over): the rules cb_pure.c re-implements are THOSE lines. (Until W908 lib/falcon.sh was read from the working
tree; W911 trimmed it — falcon_cut_f2 went with its last shell caller — and D3 removes it.)
rc 0 written · 2 BROKEN (a script text not found, busybox missing, a case without output).
"""
import argparse, os, re, shutil, subprocess, sys

# the openwrt revision just before the native bring-up's switch-over (TASKS #657 step B): the last that carries onu.sh, optic.sh,
# lan.sh and lct.sh — pinned, never moved (the same reference as vendor_init_equiv.py --native and gpon_boot_xdiff.py)
SCRIPTS_REV = "30d6b5b9"

# vendor_init_equiv.py LCT_IPS (2026-10-24) + its ip_twice / ip_eq / ip_last / ip_bare shapes and the W880 reset file
LCT_IPS = [
    None, "192.168.1.10:192.168.1.2:192.168.1.254:255.255.255.0::lct0:off",
    "192.168.1.10:192.168.1.2:192.168.1.254:255.255.255.0:host-1_x:lct0:off",
    "10.0.0.1::10.0.0.254:255.0.0.0", "10.0.0.1", "10.0.0.1:", "10.0.0.1:::", ":::", "", "1.2.3.4:5.6.7.8:9.10.11.12",
    "254.254.254.254:x:254.1.1.1:255.255.255.255", "255.1.1.1:x:1.1.1.255:256.0.0.0", "0.0.0.0:x:0.0.0.0:0.0.0.0",
    "010.001.1.1:x:08.8.8.8:0255.255.0.0", "1.2.3:x:1.2.3.4.5:1..2.3", ".1.2.3:x:1.2.3.4.:1.2.3.4..",
    "1234.1.1.1:x:1.2.3.04:255.255.255.0",
    "-n", "-n:1.2.3.4", "-e", "a*:x", "1.2.3.4*:x:1.2.3.4:255.255.255.0", "[1]:x:?:*", "1.2.3.4\\t:x", "a\\nb",
    "1.2.3.4:x:1.2.3.4:255.255.255.0\ttab", "a$HOME:x:`id`:$(id)", "é.1.1.1:x:1.1.1.1:255.255.255.0",
    "1.2.3.[4]:x:1.2.3.1:255.255.255.0", "1.2.3.4=5:x",
]
CMDLINE = ("console=ttyLTQ0,115200 mem=63M maxvpes=1 maxtcs=1 vpe1_load_addr=0x83f00000 vpe1_mem=1M panic=10 "
           "init=/etc/preinit active_bank=A ethaddr=1A:2B:3C:4D:5F:0B machtype=SFP\n")
ENV_TEXTS = ["", "X=", "X=1", "X=AB=CD", "X=0x31=x=y", "X=1==", "noequals", "X=a=b\nsecond=line", "X=2\nX=3", "X=-n",
             "X=*", "X=?", "X=[1]", "X=\\t", "X= 1", "X=1 ", "X=sgmii", "X=sgmii_fast", "X=serdes", "X=serdes_noaneg",
             "X=sgmii_fast_auto", "X=0", "X=2", "X=3", "X=4", "X=5", "X=6", "X=true", "X=junk"]
REPLIES = ["errorcode=0", "errorcode=0 a=1", "errorcode=-1", "errorcode=-1 x", "errorcode=0\nmore", "errorcode=-1\nmore x",
           "", "errorcode", "errorcode=", "errorcode=00", "errorcode=0=1", "x=1", "-1", "errorcode=-5\ttab", "* x",
           "errorcode=1\\x", "Error 0", " errorcode=0", "errorcode=0 "]


def broken(m):
    print("cb_vectors: BROKEN: " + m)
    sys.exit(2)


def fn_text(src, name):
    m = re.search(r"(?ms)^%s\(\) \{\n.*?^\}\n" % re.escape(name), src)
    if not m:
        broken("function %s not found" % name)
    return m.group(0)


def line_text(src, rx):
    m = re.search(rx, src, re.M)
    if not m:
        broken("line %r not found" % rx)
    return m.group(0)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--busybox", required=True)
    ap.add_argument("--tree", required=True)
    ap.add_argument("--work", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--scripts-rev", default=SCRIPTS_REV,
                    help="the openwrt revision a script absent from --tree is read from (default %s)" % SCRIPTS_REV)
    a = ap.parse_args()
    if not os.path.isfile(a.busybox):
        broken("no busybox at %s" % a.busybox)

    def rd(p):
        # every script from SCRIPTS_REV, the openwrt revision just before the switch-over (TASKS #657 step B, W888 §9 — the
        # reference of vendor_init_equiv --native / gpon_boot_xdiff): the rules cb_pure.c re-implements are THOSE lines (W908: the
        # working tree's lib/falcon.sh is trimmed, then removed, D3)
        r = subprocess.run(["git", "-C", a.tree, "show", "%s:package/gpon/gpon-stack-config/files/%s" % (a.scripts_rev, p)],
                           capture_output=True)
        if r.returncode != 0:
            broken("%s is not in %s at %s: %s" % (p, a.tree, a.scripts_rev, r.stderr.decode(errors="replace").strip()))
        return r.stdout.decode("utf-8")
    falcon, onu, optic, lan, lct = rd("lib/falcon.sh"), rd("etc/init.d/onu.sh"), rd("etc/init.d/optic.sh"), \
        rd("etc/init.d/lan.sh"), rd("etc/init.d/lct.sh")

    shutil.rmtree(a.work, ignore_errors=True)
    bindir, cases, empty = (os.path.join(a.work, d) for d in ("bin", "cases", "empty"))
    for d in (bindir, cases, empty):
        os.makedirs(d)
    for ap_ in ("sh", "awk", "grep", "cut", "sed", "tr", "cat", "printf", "echo", "tail"):
        os.symlink(os.path.abspath(a.busybox), os.path.join(bindir, ap_))

    vec = []        # (kind, [inputs], casedir)

    def case(kind, inputs, files):
        d = os.path.join(cases, "%04d" % len(vec))
        os.makedirs(d)
        with open(os.path.join(d, "kind"), "w") as f:
            f.write(kind)
        for n, v in files.items():
            if v is not None:
                with open(os.path.join(d, n), "wb") as f:
                    f.write(v.encode("utf-8"))
        vec.append((kind, inputs, d))

    for t in ENV_TEXTS:
        case("cutf2", [t], {"env_X": t + "\n" if t else ""})
        case("sgmii", [t], {"env_X": t + "\n" if t else ""})
        case("estop", [t], {"env_X": t + "\n" if t else ""})
    for ip in LCT_IPS + ["1.2.3.4:x:1.2.3.254:255.255.255.0 ip=5.6.7.8"]:
        cl = CMDLINE if ip is None else CMDLINE.replace("panic=10", "panic=10 ip=" + ip)
        case("ip", [cl, None], {"cmdline": cl})
    for extra in (CMDLINE.replace("panic=10", "panic=10 ip"), CMDLINE.rstrip("\n") + " ip=1.2.3.4:x:1.2.3.1:255.255.255.0\n"):
        case("ip", [extra, None], {"cmdline": extra})
    for rf in ("192.168.1.1:192.168.1.2::255.255.255.0:::off\n", "  10.0.0.1:x  \nsecond\n", "\n"):
        cl = CMDLINE.replace("panic=10", "panic=10 ip=192.168.1.10:192.168.1.2:192.168.2.0:255.255.255.0:::off")
        case("ip", [cl, rf], {"cmdline": cl, "reset_ip": rf})
    for cl in (CMDLINE, CMDLINE.replace("ethaddr=1A:2B:3C:4D:5F:0B", "ethaddr="),
               CMDLINE.replace("ethaddr=1A:2B:3C:4D:5F:0B ", ""), CMDLINE + "ethaddr=aa:bb:cc:dd:ee:ff\n",
               CMDLINE.replace("ethaddr=1A:2B:3C:4D:5F:0B", "ethaddr=1:2"), "ethaddr=a:b:c:d:e:f:g h=1\n"):
        case("serial", [cl], {"cmdline": cl})
    CPU = "system type\t\t: SoC\nmachine\t\t\t: SFP - Huawei MA5671A\ncpu model\t\t: MIPS 34Kc V5.6\n"
    for cl, cpu, model in ((CMDLINE, CPU, None), (CMDLINE + "boardname=easy98000\n", CPU, None),
                           ("x boardname=SFP y\n", None, None), ("boardname\n", CPU, None),
                           ("a=1 myboardname=easy98035xyz=2\n", CPU, None), (CMDLINE, None, "SFP - Huawei MA5671A"),
                           (CMDLINE, "machine: none\n", "MDU two"), (CMDLINE, "machine\t: \n", None),
                           (CMDLINE, "machine\t\t: MDU board\n", None), (CMDLINE, "x  :  machine  : sfp\n", None),
                           (CMDLINE, None, None), (CMDLINE, "machine\t: easy98035synce1588 a\n", None),
                           (CMDLINE, CPU.replace("SFP", "  SFP"), None), (CMDLINE, "machine\t: A\nmachine\t: B\n", None)):
        case("board", [cl, cpu, model], {"cmdline": cl, "cpuinfo": cpu, "model": model})
    for fv in (None, "0\n", "1", "2\n", "3\n", " 1 \n", "junk\n", "", "\n2\n", "1\t\n"):
        for ev in (None, "olt_type=2\n", "olt_type=\n", "olt_type=7\n", "olt_type=a b\n"):
            for uv in (None, "", "1", "0"):
                case("olt", [fv, ev, uv], {"olt_type": fv, "env_olt_type": ev, "uci_olt": uv})
    for ev in (None, "nPassword=0x31 0x32\n", "nPassword=\n", "nPassword=a=b\n", "noequals\n"):
        for uv in (None, "", "0x30 0x30 0x30 0x30 0x30 0x30 0x30 0x30 0x30 0x30", "x"):
            case("pw", [ev, uv], {"env_nPassword": ev, "uci_pw": uv})
    for r in REPLIES:
        case("onufail", [r], {"reply": r + "\n"})
        case("opticfail", [r], {"reply": r})
    # argument lists: (words of each variable); a value with blanks, a tab, a newline, an empty one, a glob character
    VALS = ["1", "", "0x30 0x30 0x30 0x30 0x30 0x30 0x30 0x30 0x30 0x30", " a\tb\nc ", "*", "11000"]
    for i, v in enumerate(VALS):
        w = VALS[(i + 1) % len(VALS)]
        files = {"v_" + n: v for n in ("nRogueMsgIdUpstreamReset", "nRogueMsgRepeatUpstreamReset", "nRogueMsgIdDeviceReset",
                                        "nRogueMsgRepeatDeviceReset", "nRogueEnable", "nT01", "nT02",
                                        "bDlosEnable", "bDlosInversion", "nDlosWindowSize", "nDlosTriggerThreshold",
                                        "nLaserGap", "nLaserOffset", "nLaserEnEndExt", "nLaserEnStartExt", "ePower",
                                        "bUNI_PortEnable0", "bUNI_PortEnable1", "bUNI_PortEnable2", "bUNI_PortEnable3",
                                        "nPeNumber", "nSerial", "pport", "lanpe", "phy_addr", "port_mux", "port_mode",
                                        "clk_delay", "autoneg_mode")}
        files["v_nPassword"] = w
        files["env_ploam_emergency_stop_state"] = "ploam_emergency_stop_state=%s\n" % ("1" if i % 2 else "x")
        files["olt_type"] = "%d\n" % (i % 3)
        files["v_fw"] = "falcon_gpe_fw.bin"
        case("args", [v, w, str(i % 2), str(i % 3)], files)

    pre = ("set -u 2>/dev/null; set +u\nCASE=\n"
           "fw_printenv() { [ -f \"$CASE/env_$1\" ] && cat \"$CASE/env_$1\"; return 0; }\n"
           "config_load() { :; }\n"
           "config_get() { eval \"$1=\\${CFG_$2_$3:-\\${4}}\"; }\n")
    sub = lambda t: (t.replace("/proc/cmdline", "$CASE/cmdline").replace("/proc/cpuinfo", "$CASE/cpuinfo")
                     .replace("/proc/device-tree/model", "$CASE/model").replace("/etc/omci-ng/olt_type", "$CASE/olt_type")
                     .replace("/var/run/omci-ng/unit_env_reset.ip", "$CASE/reset_ip"))
    for n in ("falcon_cut_f2", "falcon_board_name", "falcon_sgmii_mode", "falcon_olt_type_get",
              "falcon_ploam_emergency_stop_state_get"):
        pre += sub(fn_text(falcon, n))
    for n in ("lct_ip_plain", "lct_ip_fields", "lct_ip4"):
        pre += fn_text(lct, n)
    m = re.search(r"(?ms)^\tlocal ip=\$\(awk.*?^\tlct_ip4 netmask[^\n]*\n", lct)
    if not m:
        broken("lct.sh's ip= block not found")
    pre += "ipblock() {\n" + sub(m.group(0)) + "\tprintf '%s|%s|%s' \"$ipaddr\" \"$gateway\" \"$netmask\"\n}\n"
    pre += ("serialblock() {\n" + sub(line_text(onu, r"^\t+ethaddr=\$\(awk[^\n]*\n")) +
            line_text(onu, r"^\t+nSerial=\$\(echo \$ethaddr[^\n]*\n") + "\tprintf '%s' \"$nSerial\"\n}\n")
    m = re.search(r"(?ms)^\tnPassword=\$\(fw_printenv nPassword.*?^\tfi\n", onu)
    if not m:
        broken("onu.sh's nPassword lines not found")
    pre += "pwblock() {\n" + m.group(0) + "\tprintf '%s' \"$nPassword\"\n}\n"
    # the wrappers' failure rules: the script's own lines from `status=` to the failure test
    m = re.search(r"(?ms)^\tstatus=\$\{result%% \*\}\n(.*?)^\tif \[ \"\$key\" == \"errorcode\" -a \"\$val\" != \"0\" \]; then\n", optic)
    if not m:
        broken("optic.sh's optic() failure rule not found")
    pre += ("opticrule() {\n\tresult=$(cat \"$CASE/reply\")\n\tstatus=${result%% *}\n" + m.group(1) +
            "\tif [ \"$key\" == \"errorcode\" -a \"$val\" != \"0\" ]; then printf 1; else printf 0; fi\n}\n")
    if 'if [ "$status" != "errorcode=0" ]; then' not in onu:
        broken("onu.sh's onu() failure rule not found")
    pre += ("onurule() {\n\tresult=`cat \"$CASE/reply\"`\n\tstatus=${result%% *}\n"
            "\tif [ \"$status\" != \"errorcode=0\" ]; then printf 1; else printf 0; fi\n}\n")
    lines = [line_text(onu, r"^\tonu gtcsns [^\n]*\n"), line_text(onu, r"^\tonu gtccs [^\n]*\n"),
             line_text(onu, r"^\tonu gtci [^\n]*\n"), line_text(onu, r"^\tonu psmcs [^\n]*\n"),
             line_text(onu, r"^\tonu gpei [^\n]*\n"), line_text(lan, r"^\tonu lanpcs [^\n]*\n")]
    pre += ("argsblock() {\n\tfor f in \"$CASE\"/v_*; do n=${f##*/v_}; v=$(cat \"$f\"; echo .); eval \"$n=\\${v%.}\"; done\n"
            "\tmax_frame_size=1518; invtx=0; invrx=0\n" +
            "".join(sub(l).replace("\tonu ", "\tprintf '%s ' ").rstrip("\n") + "; printf '\\n'\n" for l in lines) + "}\n")
    pre += ("for CASE in \"$1\"/*; do\n"
            "\tread -r kind < \"$CASE/kind\"\n"
            "\tcase $kind in\n"
            "\tcutf2) x=$(fw_printenv X 2>&-); falcon_cut_f2 x \"$x\"; printf '%s' \"$x\" ;;\n"
            "\tsgmii) fw_printenv() { [ -f \"$CASE/env_X\" ] && sed 's/^X=/sgmii_mode=/' \"$CASE/env_X\"; return 0; }; "
            "printf '%s' \"$(falcon_sgmii_mode)\" ;;\n"
            "\testop) fw_printenv() { [ -f \"$CASE/env_X\" ] && sed 's/^X=/ploam_emergency_stop_state=/' \"$CASE/env_X\"; "
            "return 0; }; printf '%s' \"$(falcon_ploam_emergency_stop_state_get)\" ;;\n"
            "\tip) ipblock ;;\n"
            "\tserial) serialblock ;;\n"
            "\tboard) printf '%s' \"$(falcon_board_name)\" ;;\n"
            "\tolt) fw_printenv() { [ -f \"$CASE/env_$1\" ] && cat \"$CASE/env_$1\"; return 0; }; unset CFG_default_olt_type; "
            "[ -f \"$CASE/uci_olt\" ] && CFG_default_olt_type=$(cat \"$CASE/uci_olt\"); printf '%s' \"$(falcon_olt_type_get)\" ;;\n"
            "\tpw) unset CFG_ploam_nPassword; [ -f \"$CASE/uci_pw\" ] && CFG_ploam_nPassword=$(cat \"$CASE/uci_pw\"); pwblock ;;\n"
            "\tonufail) onurule ;;\n"
            "\topticfail) opticrule ;;\n"
            "\targs) fw_printenv() { [ -f \"$CASE/env_$1\" ] && cat \"$CASE/env_$1\"; return 0; }; argsblock ;;\n"
            "\tesac > \"$CASE/out\"\n"
            "\tfw_printenv() { [ -f \"$CASE/env_$1\" ] && cat \"$CASE/env_$1\"; return 0; }\n"
            "done\n")
    script = os.path.join(a.work, "vectors.sh")
    with open(script, "w") as f:
        f.write(pre)
    env = {"PATH": os.path.abspath(bindir), "HOME": "/nonexistent", "QEMU_CPU": "34Kf"}
    r = subprocess.run([os.path.join(bindir, "sh"), os.path.abspath(script), os.path.abspath(cases)], cwd=empty, env=env,
                       capture_output=True, timeout=600)
    if r.returncode != 0:
        broken("busybox sh rc %d: %s" % (r.returncode, r.stderr.decode(errors="replace")[:400]))
    hx = lambda v: "-" if v is None else (v.encode("utf-8").hex() or "")
    out = []
    for kind, inputs, d in vec:
        p = os.path.join(d, "out")
        if not os.path.isfile(p):
            broken("case %s (%s) has no output" % (d, kind))
        exp = open(p, "rb").read().hex()
        out.append("\t".join([kind] + [hx(v) for v in inputs] + [exp]))
    with open(a.out, "w") as f:
        f.write("\n".join(out) + "\n")
    print("cb_vectors: %d vectors from the scripts' own lines (busybox %s) -> %s" % (len(out), a.busybox, a.out))


if __name__ == "__main__":
    main()
