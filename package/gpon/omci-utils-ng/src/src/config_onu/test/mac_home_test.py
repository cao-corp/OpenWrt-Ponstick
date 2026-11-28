#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
r"""mac_home_test.py --rootfs ROOT --script FILE --stub FILE --say FILE --omng BUILD/MIPS/OMNG --work DIR [--only RE] [-v] [--keep]
                   [--real --board-d BOARD.D/02_NETWORK --u90 UCI-DEFAULTS/90-GPON-NETWORK]
— THE MACs' ONE HOME (N3: a tester's r682 note "network.@device[0].macaddr wins over network.lct.macaddr", and its second reader's
probes, made suite cases): the REAL migration table (files/gpon_config_migrate, row 10 -> `omng config_onu mac_home`, the image's
MIPS omng) RUN through its uci-defaults caller with the image's own busybox sh + uci under qemu (migrate_test.py's box), on the
/etc/config/network shapes an older image or an owner leaves, for BOTH interfaces (lct on lct0, host on host). Made-up MACs only.
Per case, after the first run (V = the case's EXPECTED `uci` reads — `uci -q get`, including the @device[N] indices the rule keeps):
  V  every expected read; a key expected absent is absent
  D  no anonymous `config device` naming lct0 or host is left, and no section naming either twice (the file, as uci reads it)
  L  each expected log phrase present (and counted where the case says how often); none of the case's MACs in the log (D12:
     the line names options, never a value); never "not in force" (N4: a removed copy is described by what it held)
  N  a case expected to change nothing leaves the file BYTE-identical and logs nothing
  I  a second run leaves the file byte-identical and logs no change (a refused plan's reason may be said again)
  C  no uncommitted delta left in /tmp/.uci
  X  exit status 0 of both runs
--real (N4: the second reader's real_box probe): the image's own first boot and four kept shapes in the image box (real() below),
  B  the migrated file == what the image's `uci` makes of the same file by the rule (uci_rule_ops, an independent model), byte
     for byte; plus X, L, I as above; a generation that did not make lct0's and host's device sections is a BROKEN PROBE.
The resolver's pick before and after (lct's: unchanged in every shape; host's: N3.md §2) is the host unit test's (co_test.c
test_mac_home G1-G16: the same resolver code over the same shapes). rc 0 all pass · 1 a check failed · 2 broken probe."""
import argparse, os, re, shutil, struct, sys, tempfile, zlib

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "..", "..", "tools"))
import migrate_test as MT  # noqa: E402

A, B, H, I = "02:aa:bb:cc:dd:01", "02:aa:bb:cc:dd:02", "02:aa:bb:cc:dd:09", "02:aa:bb:cc:dd:0a"
MACS = (A, B, H, I, "02:00:00:00:00:11", "02:00:00:00:00:12")
# config_generate's own order (package/base-files bin/config_generate): the static network, then per board.json network (lct,
# host, host6) `add network device` + name + macaddr BEFORE `delete network.$1; set network.$1='interface'`
LO = ("config interface 'loopback'\n\toption device 'lo'\n\toption proto 'static'\n\toption ipaddr '127.0.0.1'\n"
      "\toption netmask '255.0.0.0'\n\nconfig globals 'globals'\n\toption ula_prefix 'fd00:1:2::/48'\n\n")
LCT = ("config interface 'lct'\n\toption device 'lct0'\n\toption proto 'static'\n\toption ipaddr '192.168.1.1'\n"
       "\toption netmask '255.255.255.0'\n")
HOST = "config interface 'host'\n\toption device 'host'\n\toption proto 'none'\n"
HOST6 = "\nconfig interface 'host6'\n\toption device '@host'\n\toption proto 'none'\n"
OPTS = ["mtu '1500'", "mtu6 '1500'", "txqueuelen '1000'", "ipv6 '1'", "promisc '0'", "rpfilter 'loose'", "acceptlocal '0'",
        "igmpversion '2'", "mldversion '1'", "neighreachabletime '30000'", "neighgcstaletime '60'", "dadtransmits '1'",
        "multicast '1'", "sendredirects '1'"]


def dev(nd, mac=None, extra=""):
    return "config device\n\toption name '%s'\n%s%s\n" % (nd, extra, "\toption macaddr '%s'\n" % mac if mac else "")


def ifmac(v):
    return "\toption macaddr '%s'\n" % v


def gen(dl, il, dh, ih):
    """r682's shape: config_generate's sections (dl / dh: the device sections' MACs, None = none) + 90-gpon-network's copies"""
    return LO + dev("lct0", dl) + LCT + (ifmac(il) if il else "") + "\n" + dev("host", dh) + HOST + (ifmac(ih) if ih else "") + HOST6


LCT_KEPT = "LCT MAC: its setting is the device section network.lct0_dev (named after its port)"
HOST_KEPT = "Host MAC: its setting is the device section network.host_dev (named after its port)"
CASES = [
    # (name, network text, {key: expected `uci -q get` (None = absent)}, [log phrases], noop)
    ("fresh_r684", gen(A, None, H, None),
     {"network.lct0_dev": "device", "network.lct0_dev.macaddr": A, "network.host_dev.macaddr": H,
      "network.@device[0].name": "lct0", "network.@device[1].name": "host", "network.@device[0].macaddr": A,
      "network.lct.macaddr": None, "network.host.macaddr": None},
     [LCT_KEPT + ".", HOST_KEPT + "."], False),
    ("r682_equal", gen(A, A, H, H),
     {"network.lct0_dev.macaddr": A, "network.host_dev.macaddr": H, "network.lct.macaddr": None, "network.host.macaddr": None},
     [LCT_KEPT + "; network.lct.macaddr, a copy of the same address, removed.",
      HOST_KEPT + "; network.host.macaddr, a copy of the same address, removed."], False),
    # N4 (N3's second reader, N2): the copies that differ — the host's was r682's IP-host filter and its ethaddr (the env's
    # ethaddr = the host copy here: the reset sentence for host; not for lct, whose copy it does not hold)
    ("tester_differ", gen(A, B, H, I),
     {"network.lct0_dev.macaddr": A, "network.host_dev.macaddr": H, "network.lct.macaddr": None, "network.host.macaddr": None,
      "network.@device[0].name": "lct0", "network.@device[1].name": "host"},
     [LCT_KEPT + ". network.lct.macaddr held a different address than the one the module uses (its device section's) and was "
      "removed. To use it, set network.lct0_dev.macaddr.",
      HOST_KEPT + ". network.host.macaddr held a different address than the one the module uses (its device section's) and was "
      "removed. To use it, set network.host_dev.macaddr. The boot loader's ethaddr still holds it: a reset to defaults starts "
      "from it."], False),
    ("home_empty", LO + dev("lct0") + LCT + ifmac(B) + "\n" + dev("host") + HOST + ifmac(I),
     {"network.lct0_dev.macaddr": B, "network.host_dev.macaddr": I, "network.lct.macaddr": None, "network.host.macaddr": None},
     ["the value of network.lct.macaddr, which was in force, moved into it",
      "the value of network.host.macaddr, which was in force, moved into it"], False),
    ("home_unusable", gen("00:00:00:00:00:00", B, "01:00:5e:00:00:01", I),
     {"network.lct0_dev.macaddr": B, "network.host_dev.macaddr": I, "network.lct.macaddr": None, "network.host.macaddr": None},
     ["which was in force, moved into it"], False),
    ("nothing_usable", gen("ff:ff:ff:ff:ff:ff", "00:00:00:00:00:00", None, "02-aa-bb-cc-dd-0a"),
     {"network.lct0_dev.macaddr": "ff:ff:ff:ff:ff:ff", "network.host_dev.macaddr": None, "network.lct.macaddr": None,
      "network.host.macaddr": None}, ["network.lct.macaddr, which held no usable address, removed."], False),
    # the reader's many_opts: a device section with 14 more options (the old 16-op queue's overflow) + both copies
    ("many_options", LO + dev("lct0", A, "".join("\toption %s\n" % o for o in OPTS) + "\tlist ipv6_addr 'x'\n") + LCT + ifmac(B)
     + "\n" + dev("host", H, "".join("\toption %s\n" % o for o in OPTS)) + HOST + ifmac(I),
     dict({"network.lct0_dev.macaddr": A, "network.host_dev.macaddr": H, "network.lct.macaddr": None,
           "network.host.macaddr": None, "network.lct0_dev.ipv6_addr": "x"},
          **{"network.lct0_dev.%s" % o.split()[0]: o.split()[1].strip("'") for o in OPTS},
          **{"network.host_dev.%s" % o.split()[0]: o.split()[1].strip("'") for o in OPTS}),
     [LCT_KEPT, HOST_KEPT], False),
    # the reader's two_secs, for both netdevs: netifd applies the LAST; the earlier ones go
    ("two_sections_each", LO + dev("lct0", "02:00:00:00:00:11") + dev("host", "02:00:00:00:00:12") + LCT + "\n" + HOST + "\n"
     + dev("lct0", A) + dev("host", H),
     {"network.lct0_dev.macaddr": A, "network.host_dev.macaddr": H, "network.@device[0].name": "lct0",
      "network.@device[1].name": "host", "network.@device[2]": None},
     ["1 more device section for lct0, which the network service ignored, removed",
      "1 more device section for host, which the network service ignored, removed"], False),
    # no device section (LuCI's Devices tab removed it / older than r604): nothing made — netifd reads the interfaces' options
    ("no_device_section", LO + LCT + ifmac(B) + "\toption mtu '1400'\n\n" + HOST + ifmac(I),
     {"network.lct.macaddr": B, "network.host.macaddr": I, "network.lct0_dev": None, "network.host_dev": None}, [], True),
    # the name lct0_dev taken by another section: lct left as it is (said why), host still done
    ("name_taken", LO + "config interface 'lct0_dev'\n\toption proto 'none'\n\n" + dev("lct0", A) + LCT + ifmac(B) + "\n"
     + dev("host", H) + HOST + ifmac(I),
     {"network.lct.macaddr": B, "network.lct0_dev": "interface", "network.host_dev.macaddr": H, "network.host.macaddr": None},
     ["LCT MAC left where it is: a section named lct0_dev exists that is not the device section of lct0.", HOST_KEPT], False),
    # N4 (N3's second reader, N1): a section ALREADY CALLED <netdev>_dev that is a device section of the netdev but not the
    # last one (netifd's), for both: it is one of the sections netifd ignores — deleted, the last one renamed into the name
    ("named_other_dev", LO + "config device 'lct0_dev'\n\toption name 'lct0'\n\toption macaddr '02:00:00:00:00:11'\n\n"
     + dev("lct0", A) + LCT + "\nconfig device 'host_dev'\n\toption name 'host'\n\toption macaddr '02:00:00:00:00:12'\n\n" + HOST
     + "\nconfig device 'myhost'\n\toption name 'host'\n\toption macaddr '%s'\n" % H,
     {"network.lct0_dev.macaddr": A, "network.host_dev.macaddr": H, "network.myhost": None, "network.@device[0].name": "lct0",
      "network.@device[1].name": "host", "network.@device[2]": None},
     [LCT_KEPT + "; 1 more device section for lct0, which the network service ignored, removed.",
      HOST_KEPT + "; 1 more device section for host, which the network service ignored, removed."], False),
    # an interrupted earlier run: an atomic commit killed before its rename leaves the old file and its temp file beside it,
    # and an earlier `uci set` left a pending delta — the next run commits the delta and the plan in ONE transaction
    ("interrupted", gen(A, B, H, I),
     {"network.lct0_dev.macaddr": A, "network.host_dev.macaddr": H, "network.lct.macaddr": None, "network.host.macaddr": None,
      "network.lct.mtu": "1480"}, [LCT_KEPT, HOST_KEPT], False),
]
PRE = {"interrupted": {"etc/config/.network.uci-1a2b3c": "config device\n\toption name 'lct0'\n",
                       "tmp/.uci/network": "network.lct.mtu='1480'\n"}}
# the boot loader's environment of a case (a file-backed redundant env behind /etc/fw_env.config, as uboot-envtools reads it): the
# reset sentence of a removed address is said only when ethaddr holds exactly it (N4)
ENV = {"tester_differ": {"ethaddr": I.upper()}, "interrupted": {"ethaddr": "02:11:22:33:44:55"}}
NEVER = ("not in force",)    # N4: the old line's claim about a copy that WAS the host's filter on r682
# a phrase's exact count in the first run's log (N4: the reset sentence for the host copy ethaddr holds — not for lct's, not when
# ethaddr holds another address)
COUNT = {"tester_differ": [("still holds it", 1)], "interrupted": [("still holds it", 0), ("held a different address", 2)]}
KEYS_ALWAYS = ("network.lct0_dev", "network.host_dev")


def uci_reads(d, keys):
    txt = "".join("echo '@@ %s'; uci -q get %s; echo \"@rc $?\"; " % (k, k) for k in keys)
    p = MT.box_sh(d, txt + "exit 0\n")
    out, cur, val = {}, None, []
    for l in p.stdout.splitlines():
        m = re.match(r"^@@ (\S+)$", l)
        if m:
            cur, val = m.group(1), []
            continue
        m = re.match(r"^@rc (\d+)$", l)
        if m and cur:
            out[cur] = "\n".join(val) if m.group(1) == "0" else None
            cur = None
            continue
        if cur:
            val.append(l)
    if len(out) != len(keys):
        raise MT.Broken("mac_home_test: BROKEN PROBE: uci reads in the box failed (%r)" % p.stderr[-200:])
    return out


def device_names(d):
    """every `config device` section's (section name, anonymous, name option), as uci reads the file"""
    p = MT.box_sh(d, "uci -q show network; exit 0\n")
    secs, names = {}, {}
    for l in p.stdout.splitlines():
        m = re.match(r"^network\.([^.=]+)=device$", l)
        if m:
            secs[m.group(1)] = True
        m = re.match(r"^network\.([^.=]+)\.name='?([^']*)'?$", l)
        if m:
            names[m.group(1)] = m.group(2)
    return [(s, s.startswith("@") or s.startswith("cfg"), names.get(s)) for s in secs]


def logs(d):
    t = ""
    for f in ("tmp/logger.out", "dev/kmsg"):
        p = os.path.join(d, f)
        if os.path.exists(p):
            t += open(p).read()
    return t


# the U-Boot environment of a box: uboot-envtools' redundant layout (two 64-KiB copies at 0 and 256 KiB of a 512-KiB file, CRC32
# + flag 1 active / 0 obsolete, as on the unit's mtd1), read by omng through /etc/fw_env.config
ENV_CONFIG = "/tmp/envfile 0x0 0x10000 0x10000\n/tmp/envfile 0x40000 0x10000 0x10000\n"


def env_image(path, pairs):
    data = b"".join(("%s=%s" % kv).encode() + b"\0" for kv in sorted(pairs.items())) + b"\0"
    data = data.ljust(0x10000 - 5, b"\0")
    img = bytearray(b"\xff" * 0x80000)
    for base, flag in ((0, 1), (0x40000, 0)):
        img[base:base + 0x10000] = struct.pack(">I", zlib.crc32(data) & 0xffffffff) + bytes([flag]) + data
    os.makedirs(os.path.dirname(path), exist_ok=True)
    open(path, "wb").write(img)


# ------------------------------------------------------------------------------------------- --real: the image's own generation
# N4 (N3's second reader's real_box probe, made a suite case): the REAL first boot — the image's board_detect + config_generate,
# OUR board.d 02_network and uci-defaults 90-gpon-network, then 96_gpon_config_migrate -> the table -> THIS omng — and three
# kept-r682 shapes + the duplicate-home shape, each compared BYTE FOR BYTE with what the image's own `uci` makes of the same file
# by the rule's documented operations, computed here from the shape by an independent model (uci_rule_ops): rename the last
# `config device` naming the netdev to <netdev>_dev, delete the others, move a usable copy into a home without a usable MAC,
# delete the copy. The image box (tools/image_box.py): the image's /lib /bin /sbin /usr read-only, this omng and this table bound
# over the image's, a private /etc (the image's, then ours), /proc/cmdline a file (ethaddr REAL_ETH), no /dev/log (every line
# in the box's /dev/kmsg file). Made-up MACs only.
REAL_ETH = "02:11:22:33:44:50"
K1 = """# a comment the owner wrote
config interface 'loopback'
\toption device 'lo'
\toption proto 'static'
\toption ipaddr '127.0.0.1/8'

config globals 'globals'
\toption ula_prefix 'fd00:1:2::/48'

config device
\toption name 'lct0'
\toption macaddr '02:aa:00:00:00:01'

config interface 'lct'
\toption device 'lct0'
\toption proto 'static'
\toption ip6assign '60'
\toption macaddr '02:aa:00:00:00:02'
\toption ipaddr '192.168.1.10'
\toption netmask '255.255.255.0'

config device
\toption name 'host'
\toption macaddr '02:bb:00:00:00:01'
\tlist ipv6 'x y'

config interface 'host'
\toption device 'host'
\toption proto 'none'
\toption macaddr '02:bb:00:00:00:02'

config interface 'host6'
\toption device '@host'
\toption proto 'none'
"""
# K1 the tester's shape (anonymous homes, both copies differ, a comment, a list); its env's ethaddr = the host copy
# K2 the lct copy equal, the host copy differs (an owner's), the env's ethaddr another address: no reset sentence
# K3 host's home without a MAC (the copy moves in) and a quoted value with a quote
# K4 a section already called <netdev>_dev that netifd ignores (the last one is another), both netdevs
K2 = K1.replace("02:aa:00:00:00:02", "02:aa:00:00:00:01").replace("\tlist ipv6 'x y'\n", "")
K3 = K1.replace("\toption macaddr '02:bb:00:00:00:01'\n\tlist ipv6 'x y'\n", "\toption mtu '1500'\n").replace(
    "option ula_prefix 'fd00:1:2::/48'", "option ula_prefix 'fd00:1:2::/48'\n\toption x 'it'\\''s'")
K4 = K2.replace("config device\n\toption name 'lct0'\n", "config device 'lct0_dev'\n\toption name 'lct0'\n\toption macaddr "
                "'02:aa:00:00:00:09'\n\nconfig device 'mylct'\n\toption name 'lct0'\n").replace(
    "config device\n\toption name 'host'\n", "config device 'host_dev'\n\toption name 'host'\n\toption macaddr "
    "'02:bb:00:00:00:09'\n\nconfig device\n\toption name 'host'\n")
REAL_SHAPES = [
    # (name, network text, the env's ethaddr, [log phrases], [(phrase, exact count)])
    ("K1_tester", K1, "02:BB:00:00:00:02",
     ["LCT MAC: its setting is the device section network.lct0_dev (named after its port). network.lct.macaddr held a "
      "different address", "To use it, set network.host_dev.macaddr. The boot loader's ethaddr still holds it"],
     [("still holds it", 1), ("held a different address", 2)]),
    ("K2_owner_host", K2, "02:cc:00:00:00:01",
     ["network.lct.macaddr, a copy of the same address, removed.", "network.host.macaddr held a different address"],
     [("still holds it", 0)]),
    ("K3_moved", K3, None, ["the value of network.host.macaddr, which was in force, moved into it"], []),
    ("K4_named_dup", K4, None, ["1 more device section for lct0, which the network service ignored, removed",
                                "1 more device section for host, which the network service ignored, removed"], []),
]


def uci_parse(text):
    """the sections of an /etc/config file in order: [{type, name (None = anonymous), opts {k: v}}] (option lines only)"""
    secs = []
    for line in text.splitlines():
        m = re.match(r"^config (\S+)(?: '([^']*)')?\s*$", line)
        if m:
            secs.append({"type": m.group(1), "name": m.group(2), "opts": {}})
            continue
        m = re.match(r"^\s+option (\S+) '((?:[^']|'\\'')*)'\s*$", line)
        if m and secs:
            secs[-1]["opts"][m.group(1)] = m.group(2).replace("'\\''", "'")
    return secs


def mac_usable(v):
    if not v or not re.match(r"^([0-9A-Fa-f]{2}:){5}[0-9A-Fa-f]{2}$", v):
        return False
    b = bytes(int(x, 16) for x in v.split(":"))
    return any(b) and not b[0] & 1


def uci_rule_ops(text):
    """THE RULE as `uci` commands (independent of the C plan): per (interface, netdev) of ours"""
    secs, ops = uci_parse(text), []

    def ref(s):
        if s["name"]:
            return s["name"]
        return "@device[%d]" % [x for x in secs if x["type"] == "device"].index(s)
    for iface, nd in (("lct", "lct0"), ("host", "host")):
        devs = [s for s in secs if s["type"] == "device" and s["opts"].get("name") == nd]
        if not devs:
            continue
        home = nd + "_dev"
        named = [s for s in secs if s["name"] == home]
        if named and not (named[0]["type"] == "device" and named[0]["opts"].get("name") == nd):
            continue
        last = devs[-1]
        for s in reversed(devs[:-1]):
            ops.append("uci -q delete network.%s" % ref(s))
            secs.remove(s)
        if last["name"] != home:
            ops.append("uci -q rename network.%s=%s" % (ref(last), home))
            last["name"] = home
        it = [s for s in secs if s["name"] == iface and s["type"] == "interface"]
        copy = it[0]["opts"].get("macaddr") if it else None
        if copy is not None:
            if not mac_usable(last["opts"].get("macaddr")) and mac_usable(copy):
                ops.append("uci -q set network.%s.macaddr='%s'" % (home, copy))
            ops.append("uci -q delete network.%s.macaddr" % iface)
    return ops + ["uci -q commit network"]


def real(a):
    out = []
    sys.path.insert(0, os.path.join(HERE, "..", "..", "..", "tools"))
    import image_box
    with image_box.ImageBox(a.rootfs, work=a.work, proc=False,
                            extra_binds=[(a.omng, "/usr/sbin/omng"), (a.script, "/usr/libexec/omci-ng/gpon_config_migrate")]) as b:
        shutil.copytree(os.path.join(a.rootfs, "etc"), b.p("etc"), symlinks=True, dirs_exist_ok=True)
        for f in ("etc/config/network", "etc/board.json"):
            if os.path.lexists(b.p(f)):
                os.remove(b.p(f))
        b.write("etc/board.d/02_network", open(a.board_d).read(), 0o755)
        b.write("etc/uci-defaults/90-gpon-network", open(a.u90).read(), 0o755)
        b.write("etc/uci-defaults/96_gpon_config_migrate", open(a.stub).read(), 0o755)
        b.write("etc/config/gpon", "config gpon 'onu'\n")
        b.write("etc/fw_env.config", ENV_CONFIG)
        b.write("proc/cmdline", "console=ttyLTQ0,115200 ethaddr=%s\n" % REAL_ETH)
        b.write("tmp/sysinfo/board_name", "huawei,ma5671a\n")
        b.write("tmp/sysinfo/model", "SFP - Huawei MA5671A\n")
        for dd in ("tmp/.uci", "var/run", "var/lock"):
            os.makedirs(b.p(dd), exist_ok=True)
        env_image(b.p("tmp/envfile"), {"ethaddr": REAL_ETH})

        def sh(cmd):
            r = b.run(cmd, timeout=300)
            if r.returncode is None:
                raise MT.Broken("mac_home_test: BROKEN PROBE: the real box timed out on %r" % cmd[:80])
            return r

        def netf():
            return open(b.p("etc/config/network")).read()

        def kmsg_reset():
            b.write("dev/kmsg", "")

        # A — the generation
        kmsg_reset()
        r = sh("/bin/board_detect >/dev/null 2>&1 && /bin/config_generate >/dev/null 2>&1 && "
               "( cd /etc/uci-defaults && . ./90-gpon-network ) >/dev/null 2>&1; uci -q commit; echo gen=$?")
        gen = netf() if os.path.exists(b.p("etc/config/network")) else ""
        secs = uci_parse(gen)
        anon = [s for s in secs if s["type"] == "device" and not s["name"]]
        if len(anon) != 2 or "gen=0" not in r.stdout:
            raise MT.Broken("mac_home_test: BROKEN PROBE: the real generation did not make lct0's and host's device sections "
                            "(%s; %d anonymous device sections)" % (r.stdout.strip()[-80:], len(anon)))
        r1 = sh("cd /etc/uci-defaults && sh ./96_gpon_config_migrate; echo rc=$?")
        mig, log1 = netf(), open(b.p("dev/kmsg")).read()
        kmsg_reset()
        r2 = sh("/usr/libexec/omci-ng/gpon_config_migrate; echo rc=$?")
        mig2, log2 = netf(), open(b.p("dev/kmsg")).read()
        b.write("etc/config/network", gen)
        sh("; ".join(uci_rule_ops(gen)))
        ref = netf()
        MT.check(out, "real A X exit", "rc=0" in r1.stdout and "rc=0" in r2.stdout, (r1.stdout + r1.stderr)[-200:])
        MT.check(out, "real A B the migrated file == the image's uci by the rule, byte for byte", mig == ref and mig != gen,
                 "\n--- ours\n%s--- uci\n%s" % (mig, ref))
        MT.check(out, "real A V the homes named, nothing else changed",
                 "config device 'lct0_dev'" in mig and "config device 'host_dev'" in mig and
                 mig.replace("config device 'lct0_dev'", "config device").replace("config device 'host_dev'", "config device")
                 == gen, mig)
        MT.check(out, "real A L both homes said", "LCT MAC: its setting is the device section network.lct0_dev" in log1 and
                 "Host MAC: its setting is the device section network.host_dev" in log1, log1[-400:])
        MT.check(out, "real A I a second run changes and says nothing", mig2 == mig and "MAC" not in log2, log2[-300:])
        if a.verbose:
            out.append("  real A generated:\n    " + gen.replace("\n", "\n    "))
        # K — the kept-r682 shapes
        for name, text, eth, phrases, counts in REAL_SHAPES:
            shutil.rmtree(b.p("tmp/.uci"), ignore_errors=True)
            os.makedirs(b.p("tmp/.uci"))
            if eth:
                env_image(b.p("tmp/envfile"), {"ethaddr": eth})
            else:
                env_image(b.p("tmp/envfile"), {"ethaddr": REAL_ETH})
            b.write("etc/config/network", text)
            kmsg_reset()
            r1 = sh("/usr/libexec/omci-ng/gpon_config_migrate; echo rc=$?")
            mig, log1 = netf(), open(b.p("dev/kmsg")).read()
            kmsg_reset()
            r2 = sh("/usr/libexec/omci-ng/gpon_config_migrate; echo rc=$?")
            mig2, log2 = netf(), open(b.p("dev/kmsg")).read()
            b.write("etc/config/network", text)
            sh("; ".join(uci_rule_ops(text)))
            ref = netf()
            n = "real " + name
            MT.check(out, "%s X exit" % n, "rc=0" in r1.stdout and "rc=0" in r2.stdout, (r1.stdout + r1.stderr)[-200:])
            MT.check(out, "%s B == the image's uci by the rule, byte for byte" % n, mig == ref and mig != text,
                     "\n--- ours\n%s--- uci\n%s" % (mig, ref))
            for ph in phrases:
                MT.check(out, "%s L %r" % (n, ph[:48]), ph in log1, log1[-600:])
            for ph, k in counts:
                MT.check(out, "%s L %r x%d" % (n, ph, k), log1.count(ph) == k, "%d: %s" % (log1.count(ph), log1[-600:]))
            MT.check(out, "%s L no MAC value, never %r" % (n, NEVER), not re.search(r"[0-9a-f]{2}(:[0-9a-f]{2}){5}", log1.lower())
                     and not any(w in log1 for w in NEVER), log1[-400:])
            MT.check(out, "%s I a second run changes and says nothing" % n, mig2 == mig and "MAC" not in log2, log2[-300:])
            if a.verbose:
                out.append("  %s log: %s" % (n, " | ".join(l for l in log1.splitlines() if "MAC" in l)[:600]))
    return out


def one(a, case):
    name, net, want, phrases, noop = case
    out = []
    d = tempfile.mkdtemp(prefix="mh.", dir=a.work)
    try:
        MT.build_box(a.rootfs, d, a.say_text)
        shutil.copy2(a.omng, os.path.join(d, "usr/sbin/omng"))
        sp = os.path.join(d, "usr/libexec/omci-ng/gpon_config_migrate")
        shutil.copy2(a.script, sp)
        os.chmod(sp, 0o755)
        st = os.path.join(d, "etc/uci-defaults/96_gpon_config_migrate")
        shutil.copy2(a.stub, st)
        os.chmod(st, 0o755)
        open(os.path.join(d, "etc/config/network"), "w").write(net)
        open(os.path.join(d, "etc/config/gpon"), "w").write("config gpon 'onu'\n")
        for rel, text in PRE.get(name, {}).items():
            os.makedirs(os.path.join(d, os.path.dirname(rel)), exist_ok=True)
            open(os.path.join(d, rel), "w").write(text)
        if name in ENV:
            env_image(os.path.join(d, "tmp/envfile"), ENV[name])
            open(os.path.join(d, "etc/fw_env.config"), "w").write(ENV_CONFIG)
        r1 = MT.run_box(d, "/etc/uci-defaults/96_gpon_config_migrate")
        after1 = open(os.path.join(d, "etc/config/network")).read()
        log1 = logs(d)
        got = uci_reads(d, list(want) + [k for k in KEYS_ALWAYS if k not in want])
        devs = device_names(d)
        # the stub deletes itself after a run that succeeded (uci-defaults); the second run is the table's own path
        r2 = MT.run_box(d, "/usr/libexec/omci-ng/gpon_config_migrate")
        after2 = open(os.path.join(d, "etc/config/network")).read()
        log2 = logs(d)[len(log1):]
        MT.check(out, "%s X exit" % name, r1.returncode == 0 and r2.returncode == 0, "rc %d/%d" % (r1.returncode, r2.returncode))
        for k, v in want.items():
            MT.check(out, "%s V %s" % (name, k), got.get(k) == v, "got %r, want %r" % (got.get(k), v))
        bad = [x for x in devs if x[2] in ("lct0", "host") and x[1]]
        dup = [n for n in ("lct0", "host") if sum(1 for x in devs if x[2] == n) > 1]
        MT.check(out, "%s D one named home per netdev" % name, noop or name == "name_taken" or not (bad or dup),
                 "anonymous %s, twice %s" % (bad, dup))
        for ph in phrases:
            MT.check(out, "%s L %r" % (name, ph[:48]), ph in log1, log1[-400:])
        for ph, n in COUNT.get(name, ()):
            MT.check(out, "%s L %r x%d" % (name, ph, n), log1.count(ph) == n, "%d times: %s" % (log1.count(ph), log1[-600:]))
        MT.check(out, "%s L no MAC value" % name, not any(m in log1.lower() for m in MACS), "a MAC in the log")
        MT.check(out, "%s L never %r" % (name, NEVER), not any(w in log1 for w in NEVER), log1[-400:])
        if noop:
            MT.check(out, "%s N untouched" % name, after1 == net and "MAC" not in log1, "changed or logged: %r" % log1[-200:])
        # (a plan the rule refuses says why at every run of the table — first boot, restore — and changes nothing)
        MT.check(out, "%s I idempotent" % name, after2 == after1 and "its setting is" not in log2 and "removed" not in log2,
                 "second run: %r" % log2[-200:])
        MT.check(out, "%s C committed" % name, not MT.pending(d), "uncommitted: %s" % MT.pending(d))
        if a.verbose:
            out.append("  %-20s %s | %s" % (name, "FAIL" if any(o.startswith("FAIL") for o in out) else "ok",
                                            " | ".join(l for l in log1.splitlines() if "MAC" in l)[:300]))
            out.append("    " + after1.replace("\n", "\n    "))
        return out
    finally:
        if not a.keep:
            shutil.rmtree(d, ignore_errors=True)


def main():
    ap = argparse.ArgumentParser()
    for o in ("--rootfs", "--script", "--stub", "--say", "--omng", "--work"):
        ap.add_argument(o, required=True)
    ap.add_argument("--only")
    ap.add_argument("-v", "--verbose", action="store_true")
    ap.add_argument("--keep", action="store_true")
    ap.add_argument("--board-d", help="the image's board.d/02_network (ours) for the real generation (--real)")
    ap.add_argument("--u90", help="the image's uci-defaults/90-gpon-network (ours) for the real generation (--real)")
    ap.add_argument("--real", action="store_true", help="also run the real first boot + the kept-r682 shapes in the image box")
    a = ap.parse_args()
    need = [a.rootfs + "/bin/busybox", a.rootfs + "/sbin/uci", a.script, a.stub, a.say, a.omng]
    if a.real:
        need += [a.board_d or "--board-d", a.u90 or "--u90", a.rootfs + "/bin/config_generate", a.rootfs + "/bin/board_detect"]
    for p in need:
        if not os.path.exists(p):
            print("mac_home_test: BROKEN PROBE: %s missing" % p)
            return 2
    a.say_text = open(a.say).read()
    os.makedirs(a.work, exist_ok=True)
    n = fails = 0
    try:
        for c in CASES:
            if a.only and not re.search(a.only, c[0]):
                continue
            res = one(a, c)
            n += 1
            for l in res:
                print(l)
            fails += sum(1 for l in res if l.startswith("FAIL"))
        if a.real and (not a.only or re.search(a.only, "real")):
            res = real(a)
            n += 1
            for l in res:
                print(l)
            fails += sum(1 for l in res if l.startswith("FAIL"))
    except MT.Broken as e:
        print(e)
        return 2
    if not n:
        print("mac_home_test: BROKEN PROBE: no case ran")
        return 2
    print("mac_home_test: %d case(s), %d FAIL" % (n, fails))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
