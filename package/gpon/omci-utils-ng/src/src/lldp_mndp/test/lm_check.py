#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""lm_check.py — `omng lldp_mndp` and its service, checked from outside (TASKS #789, W1337).

USAGE  lm_check.py --frames build/host/lm_frames --omng build/mips/omng --init src/lldp_mndp/files/lldp_mndp.init
                   --image <the image's root-lantiq> [--parts H,Q,I] [-v]
       (--omng may be a standalone build of the applet: a program not named `omng` is run without the applet name)

PARTS (every check has a NAME; a failure prints `FAIL <name>: what`; lm_mutate.py asserts on the names)
  H  host frames: lm_frames (lm_core.c on the host, ASan/UBSan) over four input sets; each pcap decoded by tcpdump (-vv: its LLDP
     printer, the IPv4 header and UDP checksums) AND by this file's own decoders (LLDP per IEEE 802.1AB; MNDP per the public
     descriptions lm.h cites — written apart from lm_core.c, so a builder mistake that both share is only one the description
     shares). Expected values are computed here from the inputs. Plus lm_dev_ok's table.
  Q  the REAL program under qemu, in the image's userland (omci-utils-ng/tools/image_box.py), in a network namespace of its own
     with two veth pairs — lct0 (192.168.1.1/24) and host — and IPv6 off, tcpdump on both peers: `once --dev lct0` puts one
     LLDPDU and one MNDP datagram on lct0's peer and NOTHING on host's; `run --dev lct0` sends a round at start,
     the shutdown LLDPDU (TTL 0) at SIGTERM and exits 0; --dev host / host6 / mgmt / br-lan / eth0 / lct4 / '' and no --dev are
     refused with rc 2 and nothing is sent anywhere. The announced values are the box's own: uname's hostname,
     /tmp/sysinfo/model, /usr/lib/os-release NAME / PRETTY_NAME (written into the box here), the device's MAC / address / ifIndex.
  I  the init script under the image's busybox sh + /lib/functions.sh + /sbin/uci, procd stubbed (each call prints its
     arguments): gpon.onu.lldp_mndp absent / 0 / '' / yes / '1 1' -> start_service opens NO instance (nothing runs, nothing is
     sent); 1 and ' 1 ' -> one instance, command `/usr/sbin/omng lldp_mndp run --dev <network.lct.device>`; the reload trigger
     names gpon.
EXIT 0 PASS · 1 a check failed · 2 BROKEN PROBE (a tool, the image or the box missing; a capture that saw nothing at all)
LIMITATIONS: emulation, not the unit: the veths stand in for mod_onu_netdev's lct0 / host (why lct0 cannot reach the fibre is the
  driver's netdev table, lm.h — DATA, not something this test can run); procd is stubbed in I (the arguments it is handed, not that
  it starts the program); the MNDP decoder shares its source (the public description) with the builder.
"""
import argparse, os, re, struct, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "..", "tools"))

FAILS = []
VERB = False


def fail(name, what):
    FAILS.append(name)
    print("FAIL %s: %s" % (name, what))


def ok(cond, name, what):
    if not cond:
        fail(name, what)
    elif VERB:
        print("ok   %s" % name)
    return cond


def broken(msg):
    print("BROKEN PROBE: %s" % msg)
    sys.exit(2)


# ------------------------------------------------------------------------------------------------ the reference decoders
def pcap_frames(path):
    b = open(path, "rb").read()
    if len(b) < 24:
        return []
    magic = struct.unpack("<I", b[:4])[0]
    e = "<" if magic in (0xa1b2c3d4, 0xa1b23c4d) else ">"
    out, o = [], 24
    while o + 16 <= len(b):
        _, _, incl, _ = struct.unpack(e + "IIII", b[o:o + 16])
        out.append(b[o + 16:o + 16 + incl])
        o += 16 + incl
    return out


def clean(s):
    """the announced form of a text: printable ASCII kept, every other byte '?', at most 127 bytes"""
    b = s.encode("utf-8", "surrogateescape")[:127]
    return "".join(chr(c) if 0x20 <= c < 0x7f else "?" for c in b)


def mac_s(b):
    return ":".join("%02x" % x for x in b)


def lldp_decode(f):
    """802.1AB: -> dict or raises ValueError naming the defect"""
    if f[0:6] != bytes.fromhex("0180c200000e"):
        raise ValueError("destination %s is not 01:80:c2:00:00:0e" % mac_s(f[0:6]))
    if f[12:14] != b"\x88\xcc":
        raise ValueError("Ethertype %s is not 88cc" % f[12:14].hex())
    o, tl, d = 14, [], {"src": mac_s(f[6:12]), "mgmt": []}
    while True:
        if o + 2 > len(f):
            raise ValueError("no End of LLDPDU TLV")
        h = struct.unpack(">H", f[o:o + 2])[0]
        t, n = h >> 9, h & 0x1ff
        v = f[o + 2:o + 2 + n]
        if len(v) != n:
            raise ValueError("TLV %d overruns the frame" % t)
        o += 2 + n
        tl.append(t)
        if t == 0:
            if n:
                raise ValueError("End TLV with length %d" % n)
            break
        if t == 1:
            if n != 7 or v[0] != 4:
                raise ValueError("Chassis ID not subtype 4 + MAC")
            d["chassis"] = mac_s(v[1:])
        elif t == 2:
            if v[0] != 5:
                raise ValueError("Port ID not subtype 5")
            d["port"] = v[1:].decode()
        elif t == 3:
            if n != 2:
                raise ValueError("TTL length %d" % n)
            d["ttl"] = struct.unpack(">H", v)[0]
        elif t == 5:
            d["sysname"] = v.decode()
        elif t == 6:
            d["sysdesc"] = v.decode()
        elif t == 8:
            sl = v[0]
            af, addr = v[1], v[2:1 + sl]
            rest = v[1 + sl:]
            if len(rest) < 6 or rest[0] != 2:
                raise ValueError("management address: interface numbering not ifIndex")
            ifn = struct.unpack(">I", rest[1:5])[0]
            ol = rest[5]
            if len(rest) != 6 + ol:
                raise ValueError("management address: OID length disagrees with the TLV length")
            want = {1: 4, 6: 6}.get(af)
            if want is None or len(addr) != want:
                raise ValueError("management address: family %d with %d bytes" % (af, len(addr)))
            d["mgmt"].append((af, ".".join(str(x) for x in addr) if af == 1 else mac_s(addr), ifn))
        else:
            raise ValueError("unexpected TLV type %d" % t)
    if tl[:3] != [1, 2, 3]:
        raise ValueError("the first three TLVs are %r, not Chassis, Port, TTL" % tl[:3])
    for t in set(tl):
        if t != 8 and tl.count(t) > 1:
            raise ValueError("TLV %d twice" % t)
    if any(f[o:]):
        raise ValueError("non-zero bytes after End")
    if len(f) < 60:
        raise ValueError("frame of %d bytes, under the Ethernet minimum" % len(f))
    d["tlvs"] = tl
    return d


def csum(b):
    if len(b) & 1:
        b += b"\0"
    s = sum(struct.unpack(">%dH" % (len(b) // 2), b))
    while s >> 16:
        s = (s & 0xffff) + (s >> 16)
    return s


def mndp_decode(f):
    """Ethernet broadcast / IPv4 / UDP 5678 / MNDP -> dict or raises ValueError"""
    if f[0:6] != b"\xff" * 6 or f[12:14] != b"\x08\x00":
        raise ValueError("not an Ethernet broadcast IPv4 frame")
    ip = f[14:34]
    if ip[0] != 0x45 or ip[9] != 17:
        raise ValueError("not a 20-byte IPv4 header carrying UDP")
    if csum(ip) != 0xffff:
        raise ValueError("IPv4 header checksum wrong")
    tot = struct.unpack(">H", ip[2:4])[0]
    if tot != len(f) - 14:
        raise ValueError("IPv4 total length %d, frame carries %d" % (tot, len(f) - 14))
    if ip[16:20] != b"\xff" * 4:
        raise ValueError("destination is not 255.255.255.255")
    udp = f[34:14 + tot]
    sp, dp, ul, uc = struct.unpack(">HHHH", udp[:8])
    if (sp, dp) != (5678, 5678) or ul != len(udp):
        raise ValueError("UDP ports %d->%d length %d" % (sp, dp, ul))
    if uc == 0 or csum(ip[12:20] + struct.pack(">BBH", 0, 17, ul) + udp) not in (0xffff, 0):
        raise ValueError("UDP checksum wrong")
    p = udp[8:]
    d = {"src_ip": ".".join(str(x) for x in ip[12:16]), "src": mac_s(f[6:12]), "hdr": p[0:2], "seq": struct.unpack(">H", p[2:4])[0],
         "tlv": {}}
    o = 4
    d["first"] = struct.unpack(">HH", p[4:8]) if len(p) >= 8 else None
    while o < len(p):
        if o + 4 > len(p):
            raise ValueError("truncated TLV header")
        t, n = struct.unpack(">HH", p[o:o + 4])
        v = p[o + 4:o + 4 + n]
        if len(v) != n:
            raise ValueError("TLV %d overruns" % t)
        if t in d["tlv"]:
            raise ValueError("TLV %d twice" % t)
        d["tlv"][t] = v
        o += 4 + n
    return d


# ------------------------------------------------------------------------------------------------ H
SETS = [
    # name, mac, ip, ifindex, uptime, ifname, hostname, model, platform, version, seq
    ("full", "02:11:22:33:44:55", "192.168.1.1", 3, 0x01020304, "lct0", "OpenWrt", "Huawei MA5671A", "OpenWrt",
     "Peter-Pon r684 (OpenWrt SNAPSHOT)", 7),
    ("noip", "02:aa:bb:cc:dd:ee", "-", 9, 61, "lct2", "stick", "Nokia G-010S-P", "OpenWrt", "Peter-Pon dev (OpenWrt SNAPSHOT)",
     65535),
    ("texts", "0e:00:00:00:00:01", "10.0.0.2", 2, 0, "lct0", "h" * 200, "a\x01b\x7fcé", "", "v" * 300, 0),
    ("empty", "02:00:00:00:00:02", "172.16.0.9", 4, 4294967295, "lct3", "", "", "", "", 1),
]


def expect(s):
    _, mac, ip, ifi, up, ifn, host, model, plat, ver, seq = s
    host, model, plat, ver = clean(host), clean(model), clean(plat), clean(ver)
    desc = ", ".join(x for x in (model, ver) if x)
    return dict(mac=mac, ip=None if ip == "-" else ip, ifindex=ifi, uptime=up, ifname=ifn, host=host, model=model, plat=plat,
                ver=ver, desc=desc, seq=seq)


def check_lldp(d, e, ttl, tag):
    ok(d["src"] == e["mac"] and d["chassis"] == e["mac"], "lldp-chassis", "%s: source %s chassis %s, want %s" % (tag, d["src"],
                                                                                                             d.get("chassis"), e["mac"]))
    ok(d.get("port") == e["ifname"], "lldp-port", "%s: port %r" % (tag, d.get("port")))
    ok(d.get("ttl") == ttl, "lldp-ttl", "%s: TTL %r, want %d" % (tag, d.get("ttl"), ttl))
    if ttl == 0:
        ok(d["tlvs"] == [1, 2, 3, 0], "lldp-shutdown", "%s: the shutdown LLDPDU carries %r" % (tag, d["tlvs"]))
        return
    ok(d.get("sysname", "") == e["host"], "lldp-sysname", "%s: %r want %r" % (tag, d.get("sysname"), e["host"]))
    ok(d.get("sysdesc", "") == e["desc"], "lldp-sysdesc", "%s: %r want %r" % (tag, d.get("sysdesc"), e["desc"]))
    want = ([(1, e["ip"], e["ifindex"])] if e["ip"] else []) + [(6, e["mac"], e["ifindex"])]
    ok(d["mgmt"] == want, "lldp-mgmt", "%s: management addresses %r, want %r" % (tag, d["mgmt"], want))


def check_mndp(d, e, tag, seq=None):
    t = d["tlv"]
    ok(d["src"] == e["mac"], "mndp-src", "%s: source MAC %s" % (tag, d["src"]))
    ok(d["src_ip"] == (e["ip"] or "0.0.0.0"), "mndp-ipsrc", "%s: IPv4 source %s" % (tag, d["src_ip"]))
    ok(d["hdr"] == b"\0\0", "mndp-header", "%s: header %s" % (tag, d["hdr"].hex()))
    if seq is not None:
        ok(d["seq"] == seq, "mndp-seq", "%s: sequence %d want %d" % (tag, d["seq"], seq))
    ok(t.get(1) == bytes.fromhex(e["mac"].replace(":", "")), "mndp-mac", "%s: MAC TLV %r" % (tag, t.get(1)))
    ok(t.get(5, b"").decode() == e["host"] and (5 in t) == bool(e["host"]), "mndp-identity", "%s: identity %r" % (tag, t.get(5)))
    ok(t.get(7, b"").decode() == e["ver"] and (7 in t) == bool(e["ver"]), "mndp-version", "%s: version %r" % (tag, t.get(7)))
    ok(t.get(8, b"").decode() == e["plat"] and (8 in t) == bool(e["plat"]), "mndp-platform", "%s: platform %r" % (tag, t.get(8)))
    if e["uptime"] is not None:
        ok(t.get(10) == struct.pack("<I", e["uptime"]), "mndp-uptime", "%s: uptime bytes %r, want %d little-endian" % (
            tag, t.get(10), e["uptime"]))
    else:
        ok(len(t.get(10, b"")) == 4, "mndp-uptime", "%s: uptime TLV %r" % (tag, t.get(10)))
    ok(t.get(12, b"").decode() == e["model"] and (12 in t) == bool(e["model"]), "mndp-board", "%s: board %r" % (tag, t.get(12)))
    ok(t.get(16, b"").decode() == e["ifname"], "mndp-ifname", "%s: interface %r" % (tag, t.get(16)))
    want_ip = bytes(int(x) for x in e["ip"].split(".")) if e["ip"] else None
    ok(t.get(17) == want_ip, "mndp-ipv4", "%s: IPv4 TLV %r want %r" % (tag, t.get(17), want_ip))
    ok(set(t) <= {1, 5, 7, 8, 10, 12, 16, 17}, "mndp-tlvset", "%s: TLV types %r" % (tag, sorted(t)))
    # Wireshark's heuristic (packet-mndp.c) takes a packet as MNDP only when its FIRST TLV is type 1, length 6
    ok(d["first"] == (1, 6), "mndp-first-mac", "%s: the first TLV is %r, not the MAC address (1, 6)" % (tag, d["first"]))


def tcpdump_text(pcap):
    r = subprocess.run(["tcpdump", "-r", pcap, "-vv", "-e", "-n"], capture_output=True, text=True, errors="replace")
    if r.returncode != 0:
        broken("tcpdump -r failed: %s" % r.stderr.strip()[:200])
    return r.stdout


def tcpdump_judge(txt, e, tag, shutdown=True):
    """tcpdump is the INDEPENDENT decoder: its LLDP printer and its IPv4 / UDP checksum verdicts"""
    for bad in ("[|lldp]", "malformed", "bad cksum", "bad udp cksum", "[|udp]", "invalid"):
        ok(bad not in txt.lower() if bad == "invalid" else bad not in txt, "tcpdump-clean", "%s: tcpdump says %r" % (tag, bad))
    ok("Subtype MAC address (4): %s" % e["mac"] in txt, "tcpdump-chassis", "%s: no chassis line for %s" % (tag, e["mac"]))
    ok("Subtype Interface Name (5): %s" % e["ifname"] in txt, "tcpdump-port", "%s: no port line" % tag)
    ok("TTL 120s" in txt, "tcpdump-ttl", "%s: no TTL 120s" % tag)
    if shutdown:
        ok("TTL 0s" in txt, "tcpdump-shutdown", "%s: no TTL 0s (shutdown LLDPDU)" % tag)
    if e["host"]:
        ok("System Name TLV (5), length %d: %s" % (len(e["host"]), e["host"]) in txt, "tcpdump-sysname", "%s: no system name" % tag)
    if e["ip"]:
        ok("AFI IPv4 (1): %s" % e["ip"] in txt, "tcpdump-mgmt", "%s: no IPv4 management address" % tag)
    ok("AFI 802 (6): %s" % e["mac"] in txt, "tcpdump-mgmt", "%s: no MAC management address" % tag)
    ok(re.search(r"%s\.5678 > 255\.255\.255\.255\.5678: \[udp sum ok\]" % re.escape(e["ip"] or "0.0.0.0"), txt) is not None,
       "tcpdump-udp", "%s: no checked UDP 5678 broadcast" % tag)


def part_h(frames, work):
    for s in SETS:
        e = expect(s)
        argv = [frames] + [str(x) for x in s[1:]]
        r = subprocess.run(argv, capture_output=True)
        if r.returncode != 0:
            fail("host-build", "%s: lm_frames rc %d %s" % (s[0], r.returncode, r.stderr.decode(errors="replace")[:200]))
            continue
        pcap = os.path.join(work, "h_%s.pcap" % s[0])
        open(pcap, "wb").write(r.stdout)
        fr = pcap_frames(pcap)
        if not ok(len(fr) == 3, "host-count", "%s: %d frames, want 3" % (s[0], len(fr))):
            continue
        try:
            check_lldp(lldp_decode(fr[0]), e, 120, s[0])
            check_lldp(lldp_decode(fr[2]), e, 0, s[0] + " shutdown")
        except ValueError as x:
            fail("lldp-decode", "%s: %s" % (s[0], x))
        try:
            check_mndp(mndp_decode(fr[1]), e, s[0], s[10])
        except ValueError as x:
            fail("mndp-decode", "%s: %s" % (s[0], x))
        tcpdump_judge(tcpdump_text(pcap), e, s[0])
    table = {"lct0": 1, "lct1": 1, "lct2": 1, "lct3": 1, "lct4": 0, "lct": 0, "lct00": 0, "host": 0, "host6": 0, "mgmt": 0,
             "br-lan": 0, "eth0": 0, "exc": 0, "dbc": 0, "LCT0": 0, "xlct0": 0}
    for name, want in table.items():
        r = subprocess.run([frames, "--dev", name], capture_output=True, text=True)
        ok(r.stdout.strip() == str(want), "guard-table", "lm_dev_ok(%r) = %r, want %d" % (name, r.stdout.strip(), want))


# ------------------------------------------------------------------------------------------------ Q
MODEL = "Huawei MA5671A"
OS_RELEASE = 'NAME="OpenWrt"\nPRETTY_NAME="Peter-Pon r684 (OpenWrt SNAPSHOT)"\nBUILD_ID="r0-test"\n'


def box_pre():
    return ('echo 1 > /proc/sys/net/ipv6/conf/default/disable_ipv6 && echo 1 > /proc/sys/net/ipv6/conf/all/disable_ipv6 && '
            'ip link add lct0 type veth peer name lctp && ip link add host type veth peer name hostp && '
            'for d in lct0 lctp host hostp; do ip link set $d up || exit 96; done && ip addr add 192.168.1.1/24 dev lct0 && '
            'ip -o link show dev lct0 > "$r/t/lct0.link" && '
            '(tcpdump -i lctp -U -n -w "$r/t/lct.pcap" >"$r/t/td_lct.log" 2>&1 &) && '
            '(tcpdump -i hostp -U -n -w "$r/t/host.pcap" >"$r/t/td_host.log" 2>&1 &) && '
            'n=0; while ! grep -q listening "$r/t/td_lct.log" 2>/dev/null || ! grep -q listening "$r/t/td_host.log" 2>/dev/null; do '
            'sleep 0.1; n=$((n+1)); [ $n -gt 100 ] && exit 95; done')


def box_case(image, prog, cmd):
    """one box: the veths, the captures, cmd (a shell line; $P = the program) -> (stdout, stderr, rc, lct frames, host frames, mac,
    ifindex, hostname)"""
    from image_box import ImageBox, BoxBroken
    rel = tempfile.NamedTemporaryFile("w", prefix="lm_os_release.", delete=False)
    rel.write(OS_RELEASE)
    rel.close()
    try:
        with ImageBox(image, netns=True, extra_binds=[(prog, "/usr/sbin/omng"), (rel.name, "/usr/lib/os-release")]) as b:
            b.write("t/.keep", "")
            b.write("tmp/sysinfo/model", MODEL + "\n")
            app = "lldp_mndp " if os.path.basename(prog) == "omng" else ""
            line = ("P='/usr/sbin/omng %s'; %s; echo \"rc=$?\"; cat /proc/sys/kernel/hostname > /t/hostname; sleep 1" % (app, cmd))
            r = b.run(line, pre=box_pre(), timeout=180)
            if r.returncode in (94, 95, 96, 97):
                broken("the box could not be set up (rc %d): %s" % (r.returncode, r.stderr[-300:]))
            rd = lambda f: open(b.p(f)).read().strip() if os.path.exists(b.p(f)) else ""
            lf = pcap_frames(b.p("t/lct.pcap")) if os.path.exists(b.p("t/lct.pcap")) else None
            hf = pcap_frames(b.p("t/host.pcap")) if os.path.exists(b.p("t/host.pcap")) else None
            if lf is None or hf is None:
                broken("a capture file is missing (tcpdump: %s / %s)" % (rd("t/td_lct.log"), rd("t/td_host.log")))
            m = re.match(r"(\d+): lct0@\S+ .* link/ether ([0-9a-f:]{17}) ", rd("t/lct0.link"))
            if not m:
                broken("lct0's index and MAC not read: %r" % rd("t/lct0.link"))
            return r.stdout, r.stderr, r.returncode, lf, hf, m.group(2), int(m.group(1)), rd("t/hostname")
    except BoxBroken as x:
        broken(str(x))
    finally:
        os.unlink(rel.name)


def ours(frames, mac):
    return [f for f in frames if mac_s(f[6:12]) == mac]


def q_expect(mac, ifindex, host):
    return dict(mac=mac, ip="192.168.1.1", ifindex=ifindex, uptime=None, ifname="lct0", host=clean(host), model=MODEL,
                plat="OpenWrt", ver="Peter-Pon r684 (OpenWrt SNAPSHOT)", desc=MODEL + ", Peter-Pon r684 (OpenWrt SNAPSHOT)")


def part_q(image, prog):
    # once
    out, err, rc, lf, hf, mac, ifi, host = box_case(image, prog, "$P once --dev lct0")
    ok("rc=0" in out, "q-once-rc", "once --dev lct0: %s %s" % (out.strip(), err.strip()[-200:]))
    ok(hf == [], "q-bridge", "once: %d frame(s) on the host device: %r" % (len(hf), [f[:16].hex() for f in hf]))
    lf = ours(lf, mac)
    if ok(len(lf) == 2, "q-once-count", "once: %d frames of ours on lct0, want 2" % len(lf)):
        e = q_expect(mac, ifi, host)
        try:
            check_lldp(lldp_decode(lf[0]), e, 120, "once")
            check_mndp(mndp_decode(lf[1]), e, "once", 0)
        except ValueError as x:
            fail("q-decode", "once: %s" % x)
    # run: a round at start, the shutdown LLDPDU at SIGTERM
    cmd = ("$P run --dev lct0 & p=$!; sleep 3; kill -TERM $p; wait $p")
    out, err, rc, lf, hf, mac, ifi, host = box_case(image, prog, cmd)
    ok("rc=0" in out, "q-run-rc", "run: %s %s" % (out.strip(), err.strip()[-200:]))
    ok(hf == [], "q-bridge", "run: %d frame(s) on the host device" % len(hf))
    lf = ours(lf, mac)
    kinds = ["lldp" if f[12:14] == b"\x88\xcc" else "mndp" if f[12:14] == b"\x08\x00" else "?" for f in lf]
    if ok(kinds == ["lldp", "mndp", "lldp"], "q-run-rounds",
          "run: frames %r, want a round at start and the shutdown LLDPDU at SIGTERM" % kinds):
        e = q_expect(mac, ifi, host)
        try:
            check_lldp(lldp_decode(lf[0]), e, 120, "run start")
            check_mndp(mndp_decode(lf[1]), e, "run start", 0)
            check_lldp(lldp_decode(lf[2]), e, 0, "run TERM")
        except ValueError as x:
            fail("q-decode", "run: %s" % x)
    # refusals: nothing sent anywhere
    bad = ["host", "host6", "mgmt", "br-lan", "eth0", "lct4", "''"]
    cmd = "; ".join("$P once --dev %s 2>>/t/err; echo \"%s=$?\"" % (d, d) for d in bad) + "; $P once 2>>/t/err; echo \"none=$?\""
    out, err, rc, lf, hf, mac, ifi, host = box_case(image, prog, cmd)
    for d in bad + ["none"]:
        ok("%s=2" % d in out, "q-guard", "--dev %s: %s" % (d, re.findall(r"^%s=\d+" % re.escape(d), out, re.M)))
    ok(ours(lf, mac) == [] and hf == [], "q-guard-silent", "refused runs sent %d + %d frames" % (len(ours(lf, mac)), len(hf)))


# ------------------------------------------------------------------------------------------------ I
DRIVER = r'''
. /lib/functions.sh
pa() { for a in "$@"; do echo "  [$a]"; done; }
procd_open_instance() { echo "procd_open_instance"; pa "$@"; }
procd_set_param() { echo "procd_set_param"; pa "$@"; }
procd_append_param() { echo "procd_append_param"; pa "$@"; }
procd_close_instance() { echo "procd_close_instance"; }
procd_add_reload_trigger() { echo "procd_add_reload_trigger"; pa "$@"; }
. /t/init
start_service; echo "start_rc=$?"
service_triggers
echo END
'''

ICASES = [
    # name, gpon onu options, network lct device (None = no network config), want the instance's --dev (None = no instance)
    ("absent", "", "lct0", None),
    ("zero", "\toption lldp_mndp '0'\n", "lct0", None),
    ("empty", "\toption lldp_mndp ''\n", "lct0", None),
    ("yes", "\toption lldp_mndp 'yes'\n", "lct0", None),
    ("two", "\toption lldp_mndp '1 1'\n", "lct0", None),
    ("on", "\toption lldp_mndp '1'\n", "lct0", "lct0"),
    ("blanks", "\toption lldp_mndp ' 1 '\n", "lct0", "lct0"),
    ("lct1", "\toption lldp_mndp '1'\n", "lct1", "lct1"),
    ("nodev", "\toption lldp_mndp '1'\n", None, "lct0"),     # no lct device stored: the default lct0 (W1433 AU10)
]


def part_i(image, init):
    from image_box import ImageBox, BoxBroken
    for name, opts, dev, want in ICASES:
        try:
            with ImageBox(image) as b:
                b.write("t/init", open(init).read())
                b.write("t/driver", DRIVER)
                b.write("etc/config/gpon", "config gpon 'onu'\n\toption mib_file 'auto.ini'\n%s" % opts)
                if dev is not None:
                    b.write("etc/config/network", "config interface 'lct'\n\toption device '%s'\n\toption proto 'static'\n" % dev)
                else:
                    b.write("etc/config/network", "")
                r = b.run("/bin/sh /t/driver", timeout=120)
        except BoxBroken as x:
            broken(str(x))
        if "END" not in r.stdout:
            broken("init driver %s did not reach its end: %s" % (name, (r.stdout + r.stderr)[-300:]))
        inst = "procd_open_instance" in r.stdout
        if want is None:
            ok(not inst, "init-off", "%s: an instance was opened with the option off:\n%s" % (name, r.stdout))
        else:
            cmd = re.search(r"procd_set_param\n  \[command\]\n((?:  \[.*\]\n)+)", r.stdout)
            got = re.findall(r"  \[(.*)\]", cmd.group(1)) if cmd else None
            ok(inst and got == ["/usr/sbin/omng", "lldp_mndp", "run", "--dev", want], "init-on",
               "%s: command %r, want omng lldp_mndp run --dev %s" % (name, got, want))
        trig = re.search(r"procd_add_reload_trigger\n((?:  \[.*\]\n)+)", r.stdout)
        ok(trig and "  [gpon]" in trig.group(1), "init-trigger", "%s: no reload trigger on gpon" % name)


def main():
    global VERB
    ap = argparse.ArgumentParser()
    ap.add_argument("--frames")
    ap.add_argument("--omng")
    ap.add_argument("--init")
    ap.add_argument("--image")
    ap.add_argument("--parts", default="H,Q,I")
    ap.add_argument("-v", action="store_true")
    a = ap.parse_args()
    VERB = a.v
    parts = set(a.parts.split(","))
    for tool in ("tcpdump",):
        if subprocess.run(["sh", "-c", "command -v %s" % tool], capture_output=True).returncode:
            broken("%s is not installed" % tool)
    work = tempfile.mkdtemp(prefix="lm_check.")
    if "H" in parts:
        if not a.frames or not os.access(a.frames, os.X_OK):
            broken("no lm_frames: %r" % a.frames)
        part_h(a.frames, work)
    if "Q" in parts or "I" in parts:
        if not a.image or not os.path.isfile(os.path.join(a.image, "bin/busybox")):
            broken("no image root: %r" % a.image)
    if "Q" in parts:
        if not a.omng or not os.path.isfile(a.omng):
            broken("no program: %r" % a.omng)
        part_q(a.image, os.path.abspath(a.omng))
    if "I" in parts:
        if not a.init or not os.path.isfile(a.init):
            broken("no init script: %r" % a.init)
        part_i(a.image, a.init)
    for f in os.listdir(work):
        os.unlink(os.path.join(work, f))
    os.rmdir(work)
    if FAILS:
        print("[lm_check] FAIL: %d check(s): %s" % (len(FAILS), " ".join(sorted(set(FAILS)))))
        return 1
    print("[lm_check] PASS: parts %s" % ",".join(sorted(parts)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
