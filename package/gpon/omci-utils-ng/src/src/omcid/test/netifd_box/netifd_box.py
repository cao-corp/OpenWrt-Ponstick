#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""netifd_box.py — OUR omcid's IP-host requests (ME 134 / 347) against the IMAGE's own netifd, in one box (r684 part IH3).

    netifd_box.py --policy [--root IMAGE_ROOT] [--netifd-src DIR]
    netifd_box.py --harness ELF [--root IMAGE_ROOT] [--work DIR] [-v]
    netifd_box.py --mutants [--root IMAGE_ROOT] [--work DIR] [--make-vars "K=V …"]
    netifd_box.py --selftest

WHY. omcid hands the OLT's IP-host addressing to netifd as a dynamic interface (`ubus call network add_dynamic`). netifd
reads those options with blobmsg_parse over its own policy tables and DROPS an option of another type without a word, and
its dhcp.sh drops a client id that is not hex text with a log line. Until r684 omcid sent ipaddr as a string (netifd reads an
array: a static address was never applied) and the ONT identifier as text (never sent as the DHCP client id). The unit test
(omcid_test_uni.c) checks what omcid hands its glue; nothing checked what netifd made of it. This does, twice:

--policy   THE TABLE (src/omcid/omcid_net_ops.h omcid_net_keys[]: every option omcid sends, its kind, the protos it rides)
           against netifd's OWN tables, read from the source of the netifd the image ships (build_dir/<arch>/netifd-<version>,
           the version from the image's apk database): an interface option ("*") from interface.c iface_attrs, a static
           option from proto.c proto_ip_attributes (proto-static.c's config_params), a script proto's option from the image's
           /lib/netifd/proto/<proto>.sh proto_config_add_* lines. STR must meet BLOBMSG_TYPE_STRING, LIST BLOBMSG_TYPE_ARRAY;
           an option the proto does not read at all, or a proto the image lacks, fails too. No qemu.
--harness  THE BOX: one omci-utils-ng/tools/image_box.py box (the image's lib bin sbin usr, its own network namespace with a
           dummy netdev `host`, /etc/config/network with interface host on it) running the image's ubusd, logd and netifd
           (its own proto scripts, busybox udhcpc) and test/netifd_box/harness.c — omcid's builders (omcid_net_cfg.c) and
           its libubus glue (sysglue/ubus_glue.c), the daemon's own code, linked into one small MIPS program — which sends:
             A  ME 134 static 10.99.99.2/24 gw 10.99.99.1 -> `network.interface.omci_host status`: the address, mask 24, the
                default route via 10.99.99.1
             B  ME 134 DHCP, ONT identifier "omci-client-0001" (text) -> netifd's dhcp.sh starts the image's udhcpc: its
                command line (/proc/<pid>/cmdline in the box) carries `-x 0x3d:00<the identifier as hex>`, and logd holds no
                "ignoring invalid clientid"
             C  ME 347 static 2001:db8::5, prefix 2001:db8:1::/64, router 2001:db8::1, DNS 2001:db8::53 ->
                `network.interface.omci_host6 status`: the address, the prefix, the default route, the DNS server
           udhcpc is the REAL one: it runs and broadcasts DISCOVERs on the dummy (nobody answers), which is all case B reads.
           A, B and C each start on a fresh interface (the forms alone). THE SEQUENCES (r684 part IH4: netifd turns a live
           dynamic interface's reload into its removal; the glue sends a changed add as remove, then add once the object has
           left ubusd, and an equal one not at all), each in ONE harness process from no interface, REPS times:
             D  static .2 -> .3: up with .3 alone        E  static -> DHCP: no address left, ONE udhcpc sending the id
             F  DHCP -> DHCP, another id: ONE udhcpc with the new id      G  address, then mask, then gateway: all three
             H  the same DHCP request twice: udhcpc's pid unchanged      I  ME 347 static -> another prefix: the new one alone
             J  three Sets back to back (static .2, .3, DHCP): the last
           THE LOST CONNECTION (r684 RV2, the review's LATER-1: a changed add is remove, wait, add — the add lived only in the
           glue's current slot and a lost connection to ubusd dropped it, leaving NO interface), static .2 -> .3 with the
           harness's `hold` keeping the glue still from the moment its remove is sent until the box says go:
             K  the HOST restarts the box's ubusd meanwhile (image_box.start_ubusd, the one sanctioned start; 1 s after the
                window opened, so netifd has answered and torn the interface down — the glue then reads the answer and the removal
                before the end of the connection): up with .3 alone, the harness's `reconnected` line present (the connection
                really went), and every window restarted
             M  the same with netifd STOPPED (SIGSTOP) before the remove, continued after the restart and the glue let go once
                netifd is back on the new ubusd and done with that remove: the remove is still unanswered when the glue reads the
                end of its connection (its abort of a call in flight); up with .3 alone
             L  the box restarts netifd meanwhile (go at once, before the new netifd publishes `network`): up with .3 alone
--mutants  each mutant of MUTANTS (a needle of omcid_net_ops.h / omcid_net_cfg.c / sysglue/ubus_glue.c replaced in a copy of
           src/omcid) is built into its own harness (make NETBOX_SRC=<copy> NETBOX_BIN=<file>) and run through the box on its
           cases: each must FAIL the case(s) named; a mutant the box passes is a test that does not bite.
--selftest the policy reader on synthetic sources (a right table passes; ipaddr as STR, an option the proto does not read, a
           missing proto script each fail) and the case verdicts on planted box outputs (each case's failure mode caught).

EXIT 0 every check holds · 1 a check failed (named) · 2 BROKEN PROBE (no image root / netifd source / qemu box, netifd never
answered, the interface host never came up, udhcpc never started — nothing measured is never a pass) · 3 usage.
LIMITATIONS: qemu-user on the host, not the unit (the bench measured the two defects with the same netifd on the spare); no DHCP
server answers, so a lease (and what the OLT's DHCP server makes of option 61) is not exercised — the request's bytes are the
axis; the request is omcid's builders + glue in a harness, not the whole daemon: an OLT Set reaching the builders is the unit
test's (omcid_test_uni.c) and cli_xdiff's script_uci.txt; the policy check reads C tables with a pattern (a policy built
another way would read as absent: an absent option FAILS, never passes); netifd's validators (ip4addr, netmask, …) are not
modelled — the box's address checks cover the values this sends.
"""
import json, os, re, shutil, subprocess, sys, tempfile, threading, time

HERE = os.path.dirname(os.path.abspath(__file__))
OMNG = os.path.abspath(os.path.join(HERE, "..", "..", "..", ".."))           # omci-utils-ng/
SRC = os.path.join(OMNG, "src", "omcid")
sys.path.insert(0, os.path.join(OMNG, "tools"))
TOP = os.path.dirname(OMNG)
DEF_ROOT = os.path.join(TOP, "openwrt-build/openwrt/build_dir/target-mips_24kc_musl/root-lantiq")
TABLE_H = os.path.join(SRC, "omcid_net_ops.h")

KIND_TYPE = {"STR": "STRING", "LIST": "ARRAY"}
ADD_TYPE = {"string": "STRING", "int": "INT32", "boolean": "BOOL", "array": "ARRAY"}

# the box's cases (one value each: the verdicts below read them)
V4 = ("10.99.99.2", "255.255.255.0", "10.99.99.1", 24)
CID = "omci-client-0001"
V6 = ("2001:db8::5", "2001:db8:1::/64", "2001:db8::1", "2001:db8::53")
V6_PFX2 = "2001:db8:2::/64"
CID1, CID2 = "ont-one", "ont-two"
CASES = "A B C D E F G H I J K L M"
# each sequence this many times in one box: the replacement waits for an EVENT (netifd's object leaving ubusd), so its result
# must not move with timing — five runs, each under different qemu scheduling and teardown lengths (a running udhcpc's kill or
# none), show it does not; one run of a sequence that worked by parity or by a race would have to fail one of five
REPS = 5

# the mutants: (name, file under src/omcid, needle, replacement, the case(s) that must fail, the cases run)
MUTANTS = [
    # r684 IH3: the forms
    ("ipaddr_as_string", "omcid_net_ops.h",
     '[OMCID_NK_IPADDR]    = { "ipaddr",    OMCID_NET_LIST, "static" },',
     '[OMCID_NK_IPADDR]    = { "ipaddr",    OMCID_NET_STR,  "static" },', "A", "A"),
    ("clientid_as_text", "omcid_net_cfg.c", "\t\t\tcid_hex(c->cid, nd + 7);",
     "\t\t\tmemcpy(c->cid, nd + 7, 25);\n\t\t\tc->cid[25] = 0;\n\t\t\t(void)cid_hex;", "B", "B"),
    ("clientid_no_type_byte", "omcid_net_cfg.c",
     "\tout[k++] = '0';                                  /* the type byte: 0 */\n\tout[k++] = '0';\n", "", "B", "B"),
    # r684 IH4: a changed add without the remove first — the parity failure (D: two Sets end with no interface; G, three
    # Sets, ends up — the parity, run beside it to show it)
    ("changed_add_without_remove", "sysglue/ubus_glue.c", "\tforget_last(r);\n\tF.add_after = true;",
     "\tforget_last(r);\n\treturn send_call(now, false, 0);\n\tF.add_after = true;", "D", "D G"),
    # r684 IH4: the add sent as soon as netifd answered the remove, not once the object has left ubusd
    ("add_before_dropped", "sysglue/ubus_glue.c",
     "\t\t\tif (!F.gone && !late)\n\t\t\t\treturn;\n\t\t\tint present = iface_present(F.cur, NULL);",
     "\t\t\tint present = 0;", "D", "D E F"),
    # r684 RV2: the request a lost connection interrupts is dropped, not put back (K: the add after the remove never sent);
    # an add for a netifd not yet back on the restarted ubusd dropped, not waited for (K: the glue reconnects first)
    ("lost_request_dropped", "sysglue/ubus_glue.c", "\tif (held)\n\t\trequeue(F.cur_remove && !F.add_after);\n",
     "\t(void)held;\n", "M", "K M"),
    ("absent_netifd_dropped", "sysglue/ubus_glue.c", "\t\tif (up <= 0) {\n\t\t\trequeue(false);",
     "\t\tif (up == 0)\n\t\t\treturn false;\n\t\tif (up < 0) {\n\t\t\trequeue(false);", "K", "K L"),
]
NEEDLES_IN = {"MUTANTS": ("omcid_net_ops.h", "omcid_net_cfg.c", "ubus_glue.c")}


class Broken(Exception):
    pass


# ------------------------------------------------------------------------------------------------------- the policy
def read_table(text):
    """omcid_net_ops.h -> [(KEY, name, 'STR'|'LIST', [protos])] in enum order; Broken when a key has no row or none was read"""
    m = re.search(r"enum\s+omcid_net_key\s*\{(.*?)\}", text, re.S)
    if not m:
        raise Broken("no enum omcid_net_key in the table header")
    keys = [k for k in re.findall(r"OMCID_NK_(\w+)", m.group(1)) if k != "N"]
    rows = {k: (n, kind, protos.split()) for k, n, kind, protos in re.findall(
        r'\[OMCID_NK_(\w+)\]\s*=\s*\{\s*"([^"]+)"\s*,\s*OMCID_NET_(STR|LIST)\s*,\s*"([^"]*)"\s*\}', text)}
    if not keys or not rows:
        raise Broken("the table header has no keys or no rows")
    missing = [k for k in keys if k not in rows]
    if missing:
        raise Broken("keys without a row in omcid_net_keys[]: %s" % ", ".join(missing))
    return [(k,) + rows[k] for k in keys]


def read_policy(text, array):
    """a C blobmsg_policy array -> {name: TYPE} (designated `.name = "x", .type = BLOBMSG_TYPE_Y` or positional)"""
    m = re.search(r"\b%s\s*\[[^\]]*\]\s*=\s*\{(.*?)\n\};" % re.escape(array), text, re.S)
    if not m:
        return None
    out = {}
    for e in re.finditer(r'\{\s*(?:\.name\s*=\s*)?"([^"]+)"\s*,\s*(?:\.type\s*=\s*)?BLOBMSG_TYPE_(\w+)', m.group(1)):
        out[e.group(1)] = e.group(2)
    return out


def read_script(text, proto):
    """a netifd proto script -> {name: TYPE} from its proto_<proto>_init_config's proto_config_add_* lines"""
    m = re.search(r"proto_%s_init_config\s*\(\)\s*\{(.*?)\n\}" % re.escape(proto), text, re.S)
    if not m:
        return None
    out = {}
    for kind, args in re.findall(r"^\s*proto_config_add_(string|int|boolean|array)\s+(.*)$", m.group(1), re.M):
        for tok in args.split():
            out[tok.strip("'\"").split(":")[0]] = ADD_TYPE[kind]
    return out


def netifd_src_of(root):
    db = os.path.join(root, "lib/apk/db/installed")
    if not os.path.isfile(db):
        raise Broken("no apk database in the image root (%s)" % db)
    m = re.search(r"^P:netifd\nV:(\S+)", open(db, errors="replace").read(), re.M)
    if not m:
        raise Broken("the image's apk database has no netifd package")
    ver = re.sub(r"-r\d+$", "", m.group(1))
    d = os.path.join(os.path.dirname(root), "netifd-" + ver)
    if not os.path.isfile(os.path.join(d, "proto.c")):
        raise Broken("the source of the image's netifd %s is not in the build tree (%s)" % (ver, d))
    return d


def policy_findings(table_text, nsrc_read, script_read):
    """[(ok, line)] for every (option, proto) of the table. nsrc_read(file) -> text of a netifd source file;
    script_read(proto) -> the image's proto script text or None"""
    out = []
    rows = read_table(table_text)
    iface = read_policy(nsrc_read("interface.c"), "iface_attrs")
    ipattr = read_policy(nsrc_read("proto.c"), "proto_ip_attributes")
    if not iface or not ipattr:
        raise Broken("netifd's iface_attrs / proto_ip_attributes not read (interface.c / proto.c)")
    static_ok = (re.search(r"\.config_params\s*=\s*&proto_ip_attr\b", nsrc_read("proto-static.c")) and
                 re.search(r"proto_ip_attr\s*=\s*\{[^}]*\.params\s*=\s*proto_ip_attributes", nsrc_read("proto.c"), re.S))
    if not static_ok:
        raise Broken("proto-static.c does not read proto_ip_attr / proto_ip_attributes: the static proto's options unknown")
    for key, name, kind, protos in rows:
        want = KIND_TYPE[kind]
        for p in protos:
            if p == "*":
                pol, where = iface, "interface.c iface_attrs"
            elif p == "static":
                pol, where = dict(iface, **ipattr), "proto.c proto_ip_attributes (+ iface_attrs)"
            else:
                t = script_read(p)
                if t is None:
                    out.append((False, "%-10s %-7s the image has no proto %s (/lib/netifd/proto/%s.sh)" % (name, p, p, p)))
                    continue
                sp = read_script(t, p)
                if sp is None:
                    out.append((False, "%-10s %-7s %s.sh has no proto_%s_init_config" % (name, p, p, p)))
                    continue
                pol, where = dict(iface, **sp), "%s.sh proto_config_add_* (+ iface_attrs)" % p
            got = pol.get(name)
            if got is None:
                out.append((False, "%-10s %-7s %-4s netifd does not read it (%s)" % (name, p, kind, where)))
            else:
                out.append((got == want, "%-10s %-7s %-4s %s: BLOBMSG_TYPE_%s%s" % (name, p, kind, where, got,
                                                                                  "" if got == want else
                                                                                  "  <- omcid sends %s" % want)))
    return out


def run_policy(root, nsrc):
    nsrc = nsrc or netifd_src_of(root)
    rd = lambda f: open(os.path.join(nsrc, f), errors="replace").read() if os.path.isfile(os.path.join(nsrc, f)) else ""

    def script(p):
        q = os.path.join(root, "lib/netifd/proto", p + ".sh")
        return open(q, errors="replace").read() if os.path.isfile(q) else None
    res = policy_findings(open(TABLE_H).read(), rd, script)
    print("netifd_box policy: netifd source %s" % nsrc)
    for ok, line in res:
        print("  %s %s" % ("ok  " if ok else "FAIL", line))
    bad = [l for ok, l in res if not ok]
    print("netifd_box policy: %d option/proto pairs, %d wrong" % (len(res), len(bad)))
    return 1 if bad else 0


# ---------------------------------------------------------------------------------------------------------- the box
NETWORK = """config interface 'loopback'
\toption device 'lo'
\toption proto 'static'
\tlist ipaddr '127.0.0.1/8'

config interface 'host'
\toption device 'host'
\toption proto 'none'
"""

INNER = r'''
set -u
mkdir -p /var/run/ubus /var/state /var/lock /tmp/run
/sbin/logd -S 64 & L=$!
ubus -t 30 wait_for log || { echo "BOX: logd did not publish"; exit 97; }
/sbin/netifd -S 2>/tmp/netifd.err & N=$!
ubus -t 60 wait_for network || { echo "BOX: netifd did not publish"; exit 97; }
i=0; while [ $i -lt 90 ]; do ubus call network.interface.host status 2>/dev/null | grep -q '"up": true' && break; sleep 1; i=$((i+1)); done
ubus call network.interface.host status | grep -q '"up": true' || { echo "BOX: interface host never came up"; exit 96; }
i=0; while [ $i -lt 90 ]; do h=$(ubus call network get_proto_handlers 2>/dev/null); case "$h" in *'"dhcp"'*'"dhcpv6"'*) break;; esac; sleep 1; i=$((i+1)); done
echo "handlers: $(ubus call network get_proto_handlers | grep -o '"[a-z0-9]*": {' | tr -d '":{ ' | tr '\n' ' ')"
st() {  # status of interface $1 into $2, once $3 (a fixed string) is in it or 40 s passed
  i=0; while [ $i -lt 40 ]; do ubus call network.interface.$1 status > $2 2>/dev/null; grep -qF "$3" $2 && return 0; sleep 1; i=$((i+1)); done; return 1
}
want() { case " $CASES " in *" $1 "*) return 0;; esac; return 1; }
gone() {  # until netifd has no interface $1 (at most 30 s)
  i=0; while [ $i -lt 30 ] && ubus list network.interface.$1 >/dev/null 2>&1; do sleep 1; i=$((i+1)); done
}
udh() {  # every udhcpc of the box: "<pid> <its option 61, - when none>"
  for f in /proc/[0-9]*/cmdline; do
    if tr '\000' '\n' < $f 2>/dev/null | grep -qx udhcpc; then
      p=${f#/proc/}; p=${p%%/*}
      x=$(tr '\000' '\n' < $f 2>/dev/null | awk 'p && /^0x3d:/ { print; exit } { p = ($0 == "-x") }')
      echo "$p ${x:--}"
    fi
  done
}
ufor() {  # until a udhcpc sends option 61 = $1 (at most 60 s), then 2 s more (a second one would show)
  i=0; while [ $i -lt 60 ]; do udh | grep -q " 0x3d:$1\$" && { sleep 2; return 0; }; sleep 1; i=$((i+1)); done; return 1
}
# A: ME 134 static
if want A; then
/tmp/h v4static @V4IP@ @V4MASK@ @V4GW@ > /tmp/A.out 2>&1; echo "A-RC=$?"
st omci_host /tmp/A.status '"nexthop": "@V4GW@"'
# A, B and C each on a FRESH interface (the forms alone); replacements are the sequences below
ubus call network.interface.omci_host remove
gone omci_host
fi
# B: ME 134 DHCP + a text ONT identifier: the udhcpc netifd starts
if want B; then
/tmp/h v4dhcp '@CID@' > /tmp/B.out 2>&1; echo "B-RC=$?"
i=0; found=; while [ $i -lt 60 ] && [ -z "$found" ]; do
  for f in /proc/[0-9]*/cmdline; do
    tr '\000' '\n' < $f 2>/dev/null | grep -qx 'udhcpc' && tr '\000' '\n' < $f | grep -qx '/lib/netifd/dhcp.script' && { tr '\000' '\n' < $f > /tmp/B.cmdline; found=1; break; }
  done
  [ -n "$found" ] || { sleep 1; i=$((i+1)); }
done
sleep 2
logread > /tmp/B.log
fi
# C: ME 347 static
if want C; then
/tmp/h v6static @V6ADDR@ @V6PFX@ @V6GW@ @V6DNS@ > /tmp/C.out 2>&1; echo "C-RC=$?"
st omci_host6 /tmp/C.status '"@V6DNS@"'
fi
# THE SEQUENCES (r684 part IH4): each in ONE harness process (one glue, as in the daemon), starting from no interface, @REPS@
# times. D static .2 -> .3 · E static -> DHCP · F DHCP -> DHCP, another id · G address, mask, gateway in three Sets · H the
# same DHCP request twice (udhcpc's pid before / after) · I ME 347 static, another prefix · J Sets back to back (a burst)
r=1; while [ $r -le @REPS@ ]; do
  if want D; then
    /tmp/h rm4 -- v4static 10.99.99.2 255.255.255.0 10.99.99.1 -- v4static 10.99.99.3 255.255.255.0 10.99.99.1 > /tmp/S.D.$r.out 2>&1; echo "S-D-$r-RC=$?"
    st omci_host /tmp/S.D.$r.status '"address": "10.99.99.3"'
  fi
  if want E; then
    /tmp/h rm4 -- v4static 10.99.99.2 255.255.255.0 10.99.99.1 -- v4dhcp @CID1@ > /tmp/S.E.$r.out 2>&1; echo "S-E-$r-RC=$?"
    ufor 00@CID1H@; udh > /tmp/S.E.$r.udh; ubus call network.interface.omci_host status > /tmp/S.E.$r.status 2>/dev/null
    ip -4 addr show dev host > /tmp/S.E.$r.ip 2>&1
  fi
  if want F; then
    /tmp/h rm4 -- v4dhcp @CID1@ -- v4dhcp @CID2@ > /tmp/S.F.$r.out 2>&1; echo "S-F-$r-RC=$?"
    ufor 00@CID2H@; udh > /tmp/S.F.$r.udh
  fi
  if want G; then
    /tmp/h rm4 -- v4static 10.99.0.5 0.0.0.0 -- v4static 10.99.0.5 255.255.0.0 -- v4static 10.99.0.5 255.255.0.0 10.99.0.1 > /tmp/S.G.$r.out 2>&1; echo "S-G-$r-RC=$?"
    st omci_host /tmp/S.G.$r.status '"nexthop": "10.99.0.1"'
  fi
  if want H; then
    rm -f /tmp/H.go
    /tmp/h rm4 -- v4dhcp @CID1@ -- wait /tmp/H.go -- v4dhcp @CID1@ > /tmp/S.H.$r.out 2>&1 &
    P=$!
    i=0; while [ $i -lt 120 ] && ! grep -q '^step 2 answered' /tmp/S.H.$r.out; do sleep 1; i=$((i+1)); done
    ufor 00@CID1H@; udh > /tmp/S.H.$r.udh1
    touch /tmp/H.go; wait $P; echo "S-H-$r-RC=$?"
    sleep 3; udh > /tmp/S.H.$r.udh2
  fi
  if want I; then
    /tmp/h rm6 -- v6static @V6ADDR@ @V6PFX@ @V6GW@ @V6DNS@ -- v6static @V6ADDR@ @V6PFX2@ @V6GW@ @V6DNS@ > /tmp/S.I.$r.out 2>&1; echo "S-I-$r-RC=$?"
    st omci_host6 /tmp/S.I.$r.status '"@V6PFX2A@"'
  fi
  if want J; then
    /tmp/h rm4 -- burst -- v4static 10.99.99.2 255.255.255.0 10.99.99.1 -- v4static 10.99.99.3 255.255.255.0 -- v4dhcp @CID2@ -- settle > /tmp/S.J.$r.out 2>&1; echo "S-J-$r-RC=$?"
    ufor 00@CID2H@; udh > /tmp/S.J.$r.udh; ubus call network.interface.omci_host status > /tmp/S.J.$r.status 2>/dev/null
  fi
  # K / L (r684 RV2): static .2 -> .3, the glue held still from its remove until go — K: the host restarts ubusd (it watches
  # /tmp/K.win: run_box's restarter), L: netifd restarted here
  if want K; then
    rm -f /tmp/K.go
    /tmp/h rm4 -- v4static 10.99.99.2 255.255.255.0 10.99.99.1 -- hold /tmp/K.win /tmp/K.go -- v4static 10.99.99.3 255.255.255.0 10.99.99.1 > /tmp/S.K.$r.out 2>&1; echo "S-K-$r-RC=$?"
    st omci_host /tmp/S.K.$r.status '"address": "10.99.99.3"'
    mv /tmp/K.restarted /tmp/S.K.$r.restarted 2>/dev/null
  fi
  if want M; then
    rm -f /tmp/K.go /tmp/M.go /tmp/M.stopped
    /tmp/h rm4 -- v4static 10.99.99.2 255.255.255.0 10.99.99.1 -- wait /tmp/M.stopped -- hold /tmp/K.win /tmp/M.go -- v4static 10.99.99.3 255.255.255.0 10.99.99.1 > /tmp/S.M.$r.out 2>&1 &
    P=$!
    i=0; while [ $i -lt 120 ] && ! grep -q '^step 2 answered' /tmp/S.M.$r.out; do sleep 1; i=$((i+1)); done
    kill -STOP $N && touch /tmp/M.stopped
    i=0; while [ $i -lt 120 ] && [ ! -e /tmp/K.go ]; do sleep 1; i=$((i+1)); done
    # netifd continued, back on the new ubusd and done with the remove it held before the glue goes on (the glue's reconnect
    # racing netifd's own re-registration is not this case's axis: the part record's residual)
    kill -CONT $N && echo "M-CONT-$r"
    ubus -t 30 wait_for network.interface.host >/dev/null 2>&1; gone omci_host
    touch /tmp/M.go
    wait $P; echo "S-M-$r-RC=$?"
    st omci_host /tmp/S.M.$r.status '"address": "10.99.99.3"'
    mv /tmp/K.restarted /tmp/S.M.$r.restarted 2>/dev/null
  fi
  if want L; then
    rm -f /tmp/L.go /tmp/L.win
    /tmp/h rm4 -- v4static 10.99.99.2 255.255.255.0 10.99.99.1 -- hold /tmp/L.win /tmp/L.go -- v4static 10.99.99.3 255.255.255.0 10.99.99.1 > /tmp/S.L.$r.out 2>&1 &
    P=$!
    i=0; while [ $i -lt 120 ] && [ ! -e /tmp/L.win ]; do sleep 1; i=$((i+1)); done
    sleep 1
    kill $N && wait $N 2>/dev/null && echo "L-RESTART-$r"
    /sbin/netifd -S 2>>/tmp/netifd.err & N=$!
    touch /tmp/L.go
    wait $P; echo "S-L-$r-RC=$?"
    st omci_host /tmp/S.L.$r.status '"address": "10.99.99.3"'
  fi
  r=$((r+1))
done
logread > /tmp/log.txt
ps w > /tmp/ps.txt
kill $N $L 2>/dev/null          # the box's ubusd is the host's to stop (start_ubusd: the box's close)
echo BOX-DONE
'''


def inner_script(reps):
    s = INNER
    for k, v in (("@V4IP@", V4[0]), ("@V4MASK@", V4[1]), ("@V4GW@", V4[2]), ("@CID@", CID), ("@V6ADDR@", V6[0]),
                 ("@V6PFX@", V6[1]), ("@V6GW@", V6[2]), ("@V6DNS@", V6[3]), ("@V6PFX2A@", V6_PFX2.split("/")[0]),
                 ("@V6PFX2@", V6_PFX2), ("@CID1H@", CID1.encode().hex()), ("@CID2H@", CID2.encode().hex()),
                 ("@CID1@", CID1), ("@CID2@", CID2), ("@REPS@", str(reps))):
        s = s.replace(k, v)
    return s


def jload(text):
    try:
        return json.loads(text or "")
    except ValueError:
        return None


def udh_lines(text):
    """the box's udhcpc list -> [(pid, option 61 or '-')]"""
    return [tuple(l.split()[:2]) for l in (text or "").splitlines() if len(l.split()) >= 2]


def v4addrs(st):
    return [(x.get("address"), x.get("mask")) for x in (st or {}).get("ipv4-address", [])]


def verdicts(out, cases=CASES, reps=REPS):
    """out: the box's files by name ('stdout', 'A.status', 'S.D.1.status', …; missing = '') -> [(case, ok, what)];
    Broken when the box measured nothing"""
    so = out.get("stdout", "")
    if "BOX-DONE" not in so:
        raise Broken("the box did not finish: " + (so.strip().splitlines() or ["(no output)"])[-1])
    cases = cases.split()
    rc = dict(re.findall(r"^([ABC])-RC=(\d+)$", so, re.M))
    src = dict(((c, int(n)), v) for c, n, v in re.findall(r"^S-([D-M])-(\d+)-RC=(\d+)$", so, re.M))
    r = []
    if "A" in cases:
        a = jload(out.get("A.status"))
        r.append(("A", rc.get("A") == "0", "A: the request was answered by netifd (harness rc %s)" % rc.get("A")))
        addrs = v4addrs(a)
        r.append(("A", (V4[0], V4[3]) in addrs, "A: omci_host carries %s/%d (got %r)" % (V4[0], V4[3], addrs)))
        hops = [x.get("nexthop") for x in (a or {}).get("route", []) if x.get("target") == "0.0.0.0"]
        r.append(("A", V4[2] in hops, "A: the default route via %s (got %r)" % (V4[2], hops)))
    if "B" in cases:
        r.append(("B", rc.get("B") == "0", "B: the request was answered by netifd (harness rc %s)" % rc.get("B")))
        argv = [l for l in out.get("B.cmdline", "").splitlines()]
        if not argv:
            raise Broken("case B: netifd started no udhcpc (nothing to read the client id from)")
        want = "0x3d:00" + CID.encode().hex()
        xs = [argv[i + 1] for i, a_ in enumerate(argv[:-1]) if a_ == "-x" and argv[i + 1].lower().startswith("0x3d:")]
        r.append(("B", xs == [want], "B: udhcpc's option 61 is `-x %s` (got %r)" % (want, xs)))
        warn = [l for l in out.get("B.log", "").splitlines() if "ignoring invalid clientid" in l]
        r.append(("B", not warn, "B: netifd's dhcp.sh took the client id (no 'ignoring invalid clientid'; got %r)" % warn[:1]))
    if "C" in cases:
        c = jload(out.get("C.status")) or {}
        r.append(("C", rc.get("C") == "0", "C: the request was answered by netifd (harness rc %s)" % rc.get("C")))
        a6 = [x.get("address") for x in c.get("ipv6-address", [])]
        r.append(("C", V6[0] in a6, "C: omci_host6 carries %s (got %r)" % (V6[0], a6)))
        p, ln = V6[1].split("/")
        pf = [(x.get("address"), x.get("mask")) for x in c.get("ipv6-prefix", [])]
        r.append(("C", (p, int(ln)) in pf, "C: the on-link prefix %s (got %r)" % (V6[1], pf)))
        h6 = [x.get("nexthop") for x in c.get("route", []) if x.get("target") == "::"]
        r.append(("C", V6[2] in h6, "C: the default route via %s (got %r)" % (V6[2], h6)))
        r.append(("C", V6[3] in c.get("dns-server", []), "C: the DNS server %s (got %r)" % (V6[3], c.get("dns-server"))))
    id1, id2 = "0x3d:00" + CID1.encode().hex(), "0x3d:00" + CID2.encode().hex()
    # THE SEQUENCES: one check per run, every expectation of the run in it (a run is right or it is not)
    for n in range(1, reps + 1):
        f = lambda k: out.get("S.%s.%d.%s" % (k[0], n, k[1:]), "")
        if "D" in cases:
            ad = v4addrs(jload(f("Dstatus")))
            r.append(("D", src.get(("D", n)) == "0" and ad == [("10.99.99.3", 24)],
                      "D%d: static .2 then .3 -> up with 10.99.99.3/24 alone (rc %s, got %r)" % (n, src.get(("D", n)), ad)))
        if "E" in cases:
            st, u = jload(f("Estatus")) or {}, udh_lines(f("Eudh"))
            left = "10.99.99.2" in f("Eip")
            r.append(("E", src.get(("E", n)) == "0" and st.get("proto") == "dhcp" and not v4addrs(st) and not left and
                      [x for _p, x in u] == [id1],
                      "E%d: static then DHCP -> proto dhcp, no address left from the static one, ONE udhcpc sending %s "
                      "(rc %s, proto %r, addresses %r, on host %s, udhcpc %r)" % (n, id1, src.get(("E", n)), st.get("proto"),
                                                                                 v4addrs(st), "10.99.99.2" if left else "none", u)))
        if "F" in cases:
            u = udh_lines(f("Fudh"))
            r.append(("F", src.get(("F", n)) == "0" and [x for _p, x in u] == [id2],
                      "F%d: DHCP then DHCP with another id -> ONE udhcpc, sending %s (rc %s, got %r)" % (n, id2, src.get(("F", n)), u)))
        if "G" in cases:
            st = jload(f("Gstatus")) or {}
            hops = [x.get("nexthop") for x in st.get("route", []) if x.get("target") == "0.0.0.0"]
            r.append(("G", src.get(("G", n)) == "0" and v4addrs(st) == [("10.99.0.5", 16)] and hops == ["10.99.0.1"],
                      "G%d: address, then mask, then gateway -> up with 10.99.0.5/16 via 10.99.0.1 (rc %s, got %r via %r)"
                      % (n, src.get(("G", n)), v4addrs(st), hops)))
        if "H" in cases:
            u1, u2 = udh_lines(f("Hudh1")), udh_lines(f("Hudh2"))
            r.append(("H", src.get(("H", n)) == "0" and len(u1) == 1 and u1 == u2 and u1[0][1] == id1,
                      "H%d: the same DHCP request twice -> the same ONE udhcpc, not restarted (rc %s, before %r, after %r)"
                      % (n, src.get(("H", n)), u1, u2)))
        if "I" in cases:
            st = jload(f("Istatus")) or {}
            pf = [(x.get("address"), x.get("mask")) for x in st.get("ipv6-prefix", [])]
            p2, l2 = V6_PFX2.split("/")
            r.append(("I", src.get(("I", n)) == "0" and pf == [(p2, int(l2))],
                      "I%d: ME 347 static, then another prefix -> %s alone (rc %s, got %r)" % (n, V6_PFX2, src.get(("I", n)), pf)))
        if "K" in cases:
            ad = v4addrs(jload(f("Kstatus")))
            again = "reconnected after" in f("Kout") and "ubusd restarted" in f("Krestarted")
            r.append(("K", src.get(("K", n)) == "0" and ad == [("10.99.99.3", 24)] and again,
                      "K%d: ubusd restarted between the remove and the add -> the glue reconnects and omci_host is up with "
                      "10.99.99.3/24 alone (rc %s, restarted + reconnected %s, got %r)" % (n, src.get(("K", n)), again, ad)))
        if "M" in cases:
            ad = v4addrs(jload(f("Mstatus")))
            again = "reconnected after" in f("Mout") and "ubusd restarted" in f("Mrestarted") and ("M-CONT-%d" % n) in so
            r.append(("M", src.get(("M", n)) == "0" and ad == [("10.99.99.3", 24)] and again,
                      "M%d: ubusd restarted while netifd (stopped) had not answered the remove -> the glue reconnects and "
                      "omci_host is up with 10.99.99.3/24 alone (rc %s, restarted + reconnected + continued %s, got %r)"
                      % (n, src.get(("M", n)), again, ad)))
        if "L" in cases:
            ad = v4addrs(jload(f("Lstatus")))
            again = ("L-RESTART-%d" % n) in so
            r.append(("L", src.get(("L", n)) == "0" and ad == [("10.99.99.3", 24)] and again,
                      "L%d: netifd restarted between the remove and the add -> omci_host is up with 10.99.99.3/24 alone "
                      "(rc %s, netifd restarted %s, got %r)" % (n, src.get(("L", n)), again, ad)))
        if "J" in cases:
            st, u = jload(f("Jstatus")) or {}, udh_lines(f("Judh"))
            r.append(("J", src.get(("J", n)) == "0" and st.get("proto") == "dhcp" and not v4addrs(st) and
                      [x for _p, x in u] == [id2],
                      "J%d: three Sets back to back (static .2, .3, DHCP) -> the last: ONE udhcpc sending %s, no address "
                      "(rc %s, proto %r, %r, udhcpc %r)" % (n, id2, src.get(("J", n)), st.get("proto"), v4addrs(st), u)))
    return r


class Restarter(threading.Thread):
    """case K's other half, on the HOST: each time the harness opens its window (box /tmp/K.win), 1 s later (netifd's 100-ms
    remove timer and its teardown run meanwhile) the box's ubusd is stopped and started again through image_box.start_ubusd —
    the one sanctioned start — then /tmp/K.restarted says so and /tmp/K.go lets the harness go on"""
    def __init__(self, box, ubusd, log):
        super().__init__(daemon=True)
        self.box, self.ubusd, self.log, self.n, self.err = box, ubusd, log, 0, None
        self.halt = threading.Event()

    def run(self):
        from image_box import start_ubusd
        win, go = self.box.p("tmp/K.win"), self.box.p("tmp/K.go")
        while not self.halt.is_set():
            if not os.path.exists(win):
                time.sleep(0.05)
                continue
            time.sleep(1)
            try:
                self.box.stop(self.ubusd)
                self.ubusd = start_ubusd(self.box, log=self.log)
                self.n += 1
                open(self.box.p("tmp/K.restarted"), "w").write("ubusd restarted %d\n" % self.n)
            except Exception as e:          # the harness must not wait for a go that never comes: said as BROKEN after the run
                self.err = "case K: the box's ubusd could not be started again: %s" % e
            os.unlink(win)
            open(go, "w").close()


def run_box(root, harness, work, verbose=False, cases=CASES, reps=REPS):
    """the cases through one box -> (rc, [(case, ok, what)])"""
    from image_box import ImageBox, BoxBroken, start_ubusd
    os.makedirs(work, exist_ok=True)
    for p, what in ((root + "/sbin/netifd", "the image's netifd"), (root + "/sbin/ubusd", "the image's ubusd"),
                    (root + "/sbin/logd", "the image's logd"), (root + "/lib/netifd/proto/dhcp.sh", "the image's dhcp.sh"),
                    (harness, "the harness (make build/mips/netifd_box_harness)")):
        if not os.path.exists(p):
            raise Broken("%s missing (%s)" % (what, p))
    ip = shutil.which("ip", path=os.environ.get("PATH", "") + ":/usr/sbin:/sbin")
    if not ip:
        raise Broken("no host `ip` (the dummy netdev of the box)")
    try:
        with ImageBox(root, netns=True, work=work, prefix="netifd_box.") as b:
            b.write("etc/config/network", NETWORK)
            shutil.copy(harness, b.p("tmp/h"))
            os.chmod(b.p("tmp/h"), 0o755)
            ud = start_ubusd(b, log=os.path.join(work, "box.ubusd.log"))     # THE ubusd start: returned once it answers
            rs = Restarter(b, ud, os.path.join(work, "box.ubusd.log"))
            rs.start()
            try:
                r = b.run(inner_script(reps), timeout=3600, env={"CASES": cases},
                          pre="%s link add host address 02:00:00:00:13:40 type dummy && %s link set host up && %s link set lo up"
                              % (ip, ip, ip))
            finally:
                rs.halt.set()
                rs.join(10)
            if rs.err:
                raise Broken(rs.err)
            out = {"stdout": r.stdout or ""}
            for f in sorted(os.listdir(b.p("tmp"))):
                if f.startswith(("A.", "B.", "C.", "S.")) or f in ("log.txt", "ps.txt", "netifd.err"):
                    q = b.p("tmp/" + f)
                    if os.path.isfile(q):
                        out[f] = open(q, errors="replace").read()
            for f, t in out.items():
                open(os.path.join(work, "box." + f.replace("/", "_")), "w").write(t)
            if verbose:
                print(r.stdout, r.stderr[-2000:] if r.stderr else "")
            if r.returncode is None:
                raise Broken("the box timed out")
            if r.returncode in (96, 97):
                raise Broken(r.stdout.strip().splitlines()[-1] if r.stdout.strip() else "box set-up failed")
    except BoxBroken as e:
        raise Broken(str(e))
    res = verdicts(out, cases, reps)
    return (0 if all(ok for _c, ok, _w in res) else 1), res


def print_res(tag, res):
    for case, ok, what in res:
        print("  %s %s" % ("ok  " if ok else "FAIL", what))
    print("%s: %d checks, %d failed" % (tag, len(res), sum(1 for _c, ok, _w in res if not ok)))


# -------------------------------------------------------------------------------------------------------- mutants
def run_mutants(root, work, make_vars):
    os.makedirs(work, exist_ok=True)
    missed = []
    for name, f, old, new, case, cases in MUTANTS:
        text = open(os.path.join(SRC, f)).read()
        if text.count(old) != 1:
            raise Broken("mutant %s: its needle occurs %d times in %s (stale)" % (name, text.count(old), f))
        mdir = os.path.join(work, name)
        shutil.rmtree(mdir, ignore_errors=True)
        msrc = os.path.join(mdir, "src", "omcid")
        os.makedirs(os.path.join(msrc, "sysglue"))
        os.makedirs(os.path.join(mdir, "src", "common"))
        for g in os.listdir(SRC):
            if g.endswith((".h", ".c")) and (g.startswith("omcid_net_") or g.endswith(".h")):
                shutil.copy(os.path.join(SRC, g), msrc)
        for g in os.listdir(os.path.join(SRC, "sysglue")):
            shutil.copy(os.path.join(SRC, "sysglue", g), os.path.join(msrc, "sysglue"))
        for g in os.listdir(os.path.join(OMNG, "src", "common")):
            if g.endswith(".h"):
                shutil.copy(os.path.join(OMNG, "src", "common", g), os.path.join(mdir, "src", "common"))
        open(os.path.join(msrc, f), "w").write(text.replace(old, new))
        binp = os.path.join(mdir, "harness")
        r = subprocess.run(["make", "--no-print-directory", "-C", OMNG] + make_vars.split() +
                           ["NETBOX_SRC=" + msrc, "NETBOX_BIN=" + binp, binp], capture_output=True, text=True)
        if r.returncode or not os.path.isfile(binp):
            raise Broken("mutant %s does not build:\n%s" % (name, (r.stdout + r.stderr)[-1500:]))
        try:
            rc, res = run_box(root, binp, os.path.join(mdir, "box"), cases=cases)
        except Broken as e:
            raise Broken("mutant %s: %s" % (name, e))
        failed = sorted({c for c, ok, _w in res if not ok})
        bit = all(c in failed for c in case.split())
        print("  %s mutant %-22s failed %s (must fail %s)" % ("ok  " if bit else "MISS", name, ",".join(failed) or "nothing",
                                                              case))
        if not bit:
            missed.append(name)
    print("netifd_box mutants: %d, %d not caught" % (len(MUTANTS), len(missed)))
    return 1 if missed else 0


# -------------------------------------------------------------------------------------------------------- selftest
ST_TABLE = '''enum omcid_net_key { OMCID_NK_DEVICE, OMCID_NK_IPADDR, OMCID_NK_CLIENTID, OMCID_NK_DNS, OMCID_NK_N };
static const struct omcid_net_keydef omcid_net_keys[OMCID_NK_N] = {
	[OMCID_NK_DEVICE]    = { "device",    OMCID_NET_STR,  "*" },
	[OMCID_NK_IPADDR]    = { "ipaddr",    OMCID_NET_LIST, "static" },
	[OMCID_NK_CLIENTID]  = { "clientid",  OMCID_NET_STR,  "dhcp" },
	[OMCID_NK_DNS]       = { "dns",       OMCID_NET_LIST, "*" },
};'''
ST_SRC = {
    "interface.c": '''static const struct blobmsg_policy iface_attrs[IFACE_ATTR_MAX] = {
	[IFACE_ATTR_DEVICE] = { .name = "device", .type = BLOBMSG_TYPE_STRING },
	[IFACE_ATTR_DNS] = { .name = "dns", .type = BLOBMSG_TYPE_ARRAY },
};''',
    "proto.c": '''static const struct blobmsg_policy proto_ip_attributes[__OPT_MAX] = {
	[OPT_IPADDR] = { .name = "ipaddr", .type = BLOBMSG_TYPE_ARRAY },
	[OPT_NETMASK] = { .name = "netmask", .type = BLOBMSG_TYPE_STRING },
};
const struct uci_blob_param_list proto_ip_attr = {
	.n_params = __OPT_MAX,
	.params = proto_ip_attributes,
};''',
    "proto-static.c": "static struct proto_handler static_proto = {\n\t.config_params = &proto_ip_attr,\n};",
}
ST_DHCP = '''proto_dhcp_init_config() {
	proto_config_add_string 'ipaddr:ipaddr'
	proto_config_add_string clientid
	proto_config_add_array 'sendopts:list(string)'
}'''
ST_OUT = {"stdout": "A-RC=0\nB-RC=0\nC-RC=0\nBOX-DONE\n",
          "A.status": json.dumps({"ipv4-address": [{"address": V4[0], "mask": V4[3]}],
                                  "route": [{"target": "0.0.0.0", "mask": 0, "nexthop": V4[2]}]}),
          "B.cmdline": "udhcpc\n-p\n/var/run/udhcpc-host.pid\n-s\n/lib/netifd/dhcp.script\n-x\n0x3d:00%s\n-R\n" % CID.encode().hex(),
          "B.log": "Fri daemon.notice netifd: omci_host (9): udhcpc: started\n",
          "C.status": json.dumps({"ipv6-address": [{"address": V6[0], "mask": 128}],
                                  "ipv6-prefix": [{"address": V6[1].split("/")[0], "mask": int(V6[1].split("/")[1])}],
                                  "route": [{"target": "::", "mask": 0, "nexthop": V6[2]}], "dns-server": [V6[3]]})}

# one run of every sequence, right (the planted answer the verdicts must pass)
_I1, _I2 = "0x3d:00" + CID1.encode().hex(), "0x3d:00" + CID2.encode().hex()
ST_SEQ = {"stdout": "".join("S-%s-1-RC=0\n" % c for c in "DEFGHIJKLM") + "L-RESTART-1\nM-CONT-1\nBOX-DONE\n",
          "S.D.1.status": json.dumps({"ipv4-address": [{"address": "10.99.99.3", "mask": 24}]}),
          "S.E.1.status": json.dumps({"proto": "dhcp", "ipv4-address": []}), "S.E.1.udh": "311 %s\n" % _I1,
          "S.E.1.ip": "2: host: <BROADCAST,NOARP,UP,LOWER_UP>\n",
          "S.F.1.udh": "491 %s\n" % _I2,
          "S.G.1.status": json.dumps({"ipv4-address": [{"address": "10.99.0.5", "mask": 16}],
                                      "route": [{"target": "0.0.0.0", "mask": 0, "nexthop": "10.99.0.1"}]}),
          "S.H.1.udh1": "600 %s\n" % _I1, "S.H.1.udh2": "600 %s\n" % _I1,
          "S.I.1.status": json.dumps({"ipv6-prefix": [{"address": V6_PFX2.split("/")[0], "mask": 64}]}),
          "S.J.1.status": json.dumps({"proto": "dhcp", "ipv4-address": []}), "S.J.1.udh": "700 %s\n" % _I2,
          "S.K.1.status": json.dumps({"ipv4-address": [{"address": "10.99.99.3", "mask": 24}]}),
          "S.K.1.out": "opt device=@host\nstep 2 answered in 900 ms\nreconnected after 3 ms\nstep 4 answered in 2100 ms\n",
          "S.K.1.restarted": "ubusd restarted 1\n",
          "S.L.1.status": json.dumps({"ipv4-address": [{"address": "10.99.99.3", "mask": 24}]}),
          "S.M.1.status": json.dumps({"ipv4-address": [{"address": "10.99.99.3", "mask": 24}]}),
          "S.M.1.out": "step 2 answered in 100 ms\nreconnected after 2 ms\nstep 5 answered in 2100 ms\n",
          "S.M.1.restarted": "ubusd restarted 2\n"}


def selftest():
    bad, n = [], [0]

    def chk(c, what):
        n[0] += 1
        if not c:
            bad.append(what)
    rd = lambda f: ST_SRC.get(f, "")
    pol = lambda t, s=ST_DHCP: policy_findings(t, rd, lambda p: s if p == "dhcp" else None)
    chk(all(ok for ok, _ in pol(ST_TABLE)), "a right table passes")
    chk(not all(ok for ok, _ in pol(ST_TABLE.replace('"ipaddr",    OMCID_NET_LIST', '"ipaddr",    OMCID_NET_STR'))),
        "ipaddr as STR fails")
    chk(not all(ok for ok, _ in pol(ST_TABLE.replace('"dns",       OMCID_NET_LIST, "*"', '"dnsx",      OMCID_NET_LIST, "*"'))),
        "an option netifd does not read fails")
    chk(not all(ok for ok, _ in pol(ST_TABLE.replace('"clientid",  OMCID_NET_STR,  "dhcp"', '"clientid",  OMCID_NET_STR,  "dhcp6x"'))),
        "a proto the image lacks fails")
    chk(not all(ok for ok, _ in pol(ST_TABLE, ST_DHCP.replace("proto_config_add_string clientid", "proto_config_add_array clientid"))),
        "a script option of another type fails")
    for what, fn in (("a key without a row is BROKEN",
                      lambda: policy_findings(ST_TABLE.replace('[OMCID_NK_DNS]', '[OMCID_NK_DNZ]'), rd, lambda p: ST_DHCP)),
                     ("netifd tables not read is BROKEN", lambda: policy_findings(ST_TABLE, lambda f: "", lambda p: ST_DHCP))):
        try:
            fn()
            chk(False, what)
        except Broken:
            chk(True, what)
    chk(all(ok for _c, ok, _w in verdicts(ST_OUT, "A B C", 1)), "the planted right box output passes")
    chk(all(ok for _c, ok, _w in verdicts(ST_SEQ, "D E F G H I J K L M", 1)), "the planted right sequences pass")
    for case, k, v in (("D", "S.D.1.status", ""),                                            # no interface (the parity)
                       ("D", "S.D.1.status", json.dumps({"ipv4-address": [{"address": "10.99.99.2", "mask": 24},
                                                                          {"address": "10.99.99.3", "mask": 24}]})),
                       ("E", "S.E.1.ip", "inet 10.99.99.2/24 scope global host\n"),        # the static address left
                       ("E", "S.E.1.udh", ""),                                             # no DHCP client
                       ("F", "S.F.1.udh", "491 %s\n492 %s\n" % (_I1, _I2)),               # two clients
                       ("F", "S.F.1.udh", "491 %s\n" % _I1),                              # the old id
                       ("G", "S.G.1.status", json.dumps({"ipv4-address": [{"address": "10.99.0.5", "mask": 16}]})),
                       ("H", "S.H.1.udh2", "601 %s\n" % _I1),                             # restarted
                       ("I", "S.I.1.status", json.dumps({"ipv6-prefix": [{"address": "2001:db8:1::", "mask": 64}]})),
                       ("J", "S.J.1.udh", ""),
                       ("D", "stdout", ST_SEQ["stdout"].replace("S-D-1-RC=0", "S-D-1-RC=1")),
                       ("K", "S.K.1.status", ""),                                          # the add lost: no interface
                       ("K", "S.K.1.status", json.dumps({"ipv4-address": [{"address": "10.99.99.2", "mask": 24}]})),
                       ("K", "S.K.1.out", "step 4 answered in 900 ms\n"),                # the connection never went
                       ("K", "S.K.1.restarted", ""),                                       # ubusd never restarted
                       ("L", "S.L.1.status", ""),
                       ("L", "stdout", ST_SEQ["stdout"].replace("L-RESTART-1\n", "")),   # netifd never restarted
                       ("M", "S.M.1.status", ""),
                       ("M", "S.M.1.restarted", ""),
                       ("M", "stdout", ST_SEQ["stdout"].replace("M-CONT-1\n", ""))):      # netifd never continued
        o = dict(ST_SEQ)
        o[k] = v
        res = verdicts(o, "D E F G H I J K L M", 1)
        chk(any(c == case and not ok for c, ok, _w in res), "a planted %s failure (%s) is caught" % (case, k))
    for case, edit in (("A", ("A.status", ST_OUT["A.status"].replace(V4[0], "0.0.0.0"))),
                       ("A", ("A.status", ST_OUT["A.status"].replace(V4[2], "10.0.0.9"))),
                       ("B", ("B.cmdline", ST_OUT["B.cmdline"].replace("0x3d:00", "0x3d:ff"))),
                       ("B", ("B.cmdline", ST_OUT["B.cmdline"].replace("0x3d:00", "0x3d:"))),
                       ("B", ("B.log", "dhcp: host: ignoring invalid clientid value\n")),
                       ("C", ("C.status", ST_OUT["C.status"].replace(V6[3], "2001:db8::54"))),
                       ("C", ("stdout", ST_OUT["stdout"].replace("C-RC=0", "C-RC=1")))):
        o = dict(ST_OUT)
        o[edit[0]] = edit[1]
        res = verdicts(o, "A B C", 1)
        chk(any(c == case and not ok for c, ok, _w in res), "a planted %s failure (%s) is caught" % (case, edit[0]))
    for k in ("B.cmdline", "stdout"):
        o = dict(ST_OUT)
        o[k] = "" if k == "B.cmdline" else "A-RC=0\n"
        try:
            verdicts(o, "A B C", 1)
            chk(False, "%s missing is BROKEN" % k)
        except Broken:
            chk(True, "%s missing is BROKEN" % k)
    for b in bad:
        print("  FAIL selftest: " + b)
    print("netifd_box selftest: %d of %d right" % (n[0] - len(bad), n[0]))
    return 1 if bad else 0


# ------------------------------------------------------------------------------------------------------------ main
def main(argv):
    a = argv[1:]
    if not a or a[0] in ("-h", "--help"):
        print(__doc__)
        return 0 if a else 3
    mode, root, nsrc, harness, work, make_vars, verbose = None, DEF_ROOT, None, None, None, "", False
    while a:
        x = a.pop(0)
        if x in ("--policy", "--mutants", "--selftest"):
            mode = x[2:]
        elif x == "--harness" and a:
            mode, harness = "box", os.path.abspath(a.pop(0))
        elif x == "--root" and a:
            root = os.path.abspath(a.pop(0))
        elif x == "--netifd-src" and a:
            nsrc = os.path.abspath(a.pop(0))
        elif x == "--work" and a:
            work = os.path.abspath(a.pop(0))
        elif x == "--make-vars" and a:
            make_vars = a.pop(0)
        elif x == "-v":
            verbose = True
        else:
            print("netifd_box: unknown argument %r (--help)" % x, file=sys.stderr)
            return 3
    if mode is None:
        print("netifd_box: name a mode: --policy, --harness ELF, --mutants or --selftest", file=sys.stderr)
        return 3
    try:
        if mode == "selftest":
            return selftest()
        if mode == "policy":
            return run_policy(root, nsrc)
        made = work is None
        work = work or tempfile.mkdtemp(prefix="netifd_box_")
        if mode == "box":
            rc, res = run_box(root, harness, work, verbose)
            print_res("netifd_box", res)
        else:
            rc = run_mutants(root, work, make_vars)
        if made and rc == 0:
            shutil.rmtree(work, ignore_errors=True)
        return rc
    except Broken as e:
        print("netifd_box: BROKEN PROBE: %s" % e)
        return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv))
