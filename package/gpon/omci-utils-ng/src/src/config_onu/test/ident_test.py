#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""ident_test.py — config_onu's identity rules (DECISIONS.md D17, TASKS #462, W510), end to end.

Runs build/mips/config_onu (the shipped build: MTD switch 1, sfp_img.c linked) under qemu-mips in a
chroot, the guard_test.sh method: `unshare -rm -n`, the host's /dev/null bind-mounted for the children, a FILE-backed
U-Boot env (mkenv_ng.py: never an MTD), argrec standing in for /usr/sbin/sfp_i2c AND /bin/ubus (it appends
"<name> [arg]..." to /cfg/stub.log; /cfg/argrec-t.out is omcid's ubus reply, /cfg/argrec<arg1>.rc an exit code to play) and
omcidstub for /etc/init.d/omcid.sh (it plays procd's restart on the fake /proc: /proc/7777 becomes /proc/7778), a
plain-directory /proc (a fake omcid is /proc/7777/exe -> the omcid path) with omcid's status document
/var/run/omci-ng/omcid.json (its pid 7777 and the reload interface of TASKS #620, or an older omcid's without it), and a
syslog listener on /dev/log. Every case states what must be spawned (omcid hand-overs included), what
/etc/config/gpon must hold afterwards, the exit code and the log lines.

What it proves (IMPL_CONFIG_ONU.md §10):
  · the EEPROM identity follows the configured values with NO mib_customized / nSerial gate, "\\0" decoded to 0x00
    padding (the argv sfp_i2c receives), "\\xHH" decoded, values that cannot be written refused;
  · a field is written only when omcid would present something else (unchanged value = no write; a default install
    over an empty field writes nothing: the wire stays SPGA / SPGMAC);
  · `reload` writes the EEPROM identity only when it changed, and hands over to a running omcid once;
  · (the upgrade migration, verb identity_migrate, is gone — W908, D2: an old-format file is applied as it is);
  · TASKS #465 (W518) / #620: `apply_rules` prints the declaration LuCI parses; `reload` persists (W922: the credentials'
    env anchors itself — no `sfp_i2c -g` any more), then hands over to omcid with ONE `ubus call omcid reload` (credentials
    when the driver answers) — omcid decides and re-registers in-process (its own tests); an
    omcid without the reload interface is PROCESS-restarted when a reregister rule fired against /tmp/config.orig; ubusd
    unreachable -> SIGHUP (sandbox build: recorded); an unreadable gpon file hands nothing over; `omcid_restart` =
    `ubus call omcid reregister` (0 / 1 / 2); `omcid_restart_process` = the monitor's process restart (stall capture
    first); (`iop_hold` and the recipe request went with the recipe executor, TASKS #672).
Synthetic values only (D12): the EEPROM image and the env are generated here.

usage: ident_test.py --bin <config_onu> --sbx <config_onu.sbx> --argrec <co_argrec> --omcidstub <co_omcidstub>
                     --work <abs dir ending in /config_onu_ident> --src <src/config_onu> [--only NAME,...] [--keep]
       (each case runs in its own <work>/root/<name>, cases in parallel under tools/test_slots.py's pool — TASKS #512;
       --keep keeps those roots; OMNG_TEST_SLOTS=1 runs them one by one in CASES order)
rc 0 every case PASS · 1 a case FAILED · 2 BROKEN PROBE (the harness could not run a case, or the control failed)
"""
import argparse, fcntl, os, re, shutil, socket, struct, subprocess, sys, threading, time, zlib

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "tools"))
import test_slots  # noqa: E402  (TASKS #512: the cases run in parallel, one root each, under the machine-wide pool)
from image_box import run_root  # noqa: E402  (W929: THE image box — a case root's program, killed after 60 s)
_CWD_LOCK = threading.Lock()                     # Syslog binds by a relative name after a chdir: the cwd is per PROCESS
B64 = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/"
OMCID = "/usr/sbin/omcid"
EID_OLD = "MA5671A-G1" + "\\0" * 11          # stock2's shipped default text (literal backslash-zero)
ONT_OLD = "CC4.A" + "\\0" * 8


def sfp_encode(name, data):
    """byte-for-byte sfp_img.c sfp_encode (stock fn_402f78): the env value sfp_i2c stores"""
    out = ["begin-base64 644 %s " % name]
    n = len(data)
    for i in range(0, n, 3):
        if i % 45 == 0:
            out.append("@")
        b0 = data[i]
        h1, h2 = i + 1 < n, i + 2 < n
        b1 = data[i + 1] if h1 else 0
        b2 = data[i + 2] if h2 else 0
        out.append(B64[b0 >> 2] + B64[((b0 & 3) << 4) | (b1 >> 4)] + (B64[((b1 & 15) << 2) | (b2 >> 6)] if h1 else "=")
                   + (B64[b2 & 63] if h2 else "="))
    out.append("@====@")
    return "".join(out)


def a2_sn(sn, base=None):
    """an A2 image (a2_image() by default) with the GPON serial bytes A2[233..240] (W922)"""
    img = bytearray(base if base is not None else a2_image())
    img[233:241] = sn
    return bytes(img)


def a2_image(equip=None, vendor=None, at512=None, creds=None, mode=None, at191=None):
    """a synthetic 640-byte A2 image (a non-zero header so it looks loaded), with the identity bytes given; creds =
    (loid, lpwd, ploam_password) stored as `config_onu init`'s three writes leave them (TASKS #495): LOID A2[191..214],
    LOID password A2[215..226], PLOAM password A2[191..200] over the LOID's head, auth mode A2[232] (1, 1, 2)"""
    img = bytearray((i * 7 + 1) & 0xff for i in range(640))
    img[512:536] = bytes(24)
    if at512 is not None:
        img[512:512 + len(at512)] = at512
    if equip is not None:
        img[512:532] = equip.ljust(20, b"\0")
    if vendor is not None:
        img[532:536] = vendor.ljust(4, b"\0")
    if creds is not None:
        for (off, ln, m), v in zip(((191, 24, 1), (215, 12, 1), (191, 10, 2)), creds):
            if v:
                img[off:off + ln] = v.encode()[:ln].ljust(ln, b"\0")
                img[232] = m
    if at191 is not None:                                          # raw bytes at A2[191] (a hex PLOAM password)
        img[191:191 + len(at191)] = at191
    if mode is not None:                                           # force the auth-mode byte A2[232]
        img[232] = mode
    return bytes(img)


# what `config_onu apply_rules` must print (REBOOT_ON_CONFIG_REPORT.md §6, I1) — the page parses exactly this. (W1334 part O3:
# the nine identity options it retired are no rows; a custom profile's options are typed by the section's name, never listed)
APPLY_RULES = """omng-apply 1
gpon.onu.uni_type change reregister
gpon.onu.mib_file change reregister
gpon.onu.omcc_version change reregister
gpon.onu.pon_slot change reregister
gpon.onu.veip_layout change reregister
gpon.onu.ip_hosts change reregister
gpon.onu.olt_fw_download change reregister
gpon.onu.olt_fw_version change live
gpon.onu.power_saving change live
gpon.onu.olt_image_sink change live
gpon.onu.vendor_id change reregister
gpon.onu.equipment_id change reregister
gpon.onu.ont_version change reregister
gpon.onu.omcid_version change reregister
gpon.onu.omcid_version2 change reregister
gpon.onu.persona change reregister
gpon.onu.omci_loid change reregister
gpon.onu.omci_lpwd change reregister
gpon.onu.omci_log_level change live
gpon.onu.omci_log_to_console change live
gpon.onu.failsafe_delay change next_boot
gpon.onu.omci_record change live
gpon.onu.mgmt_vlan change live
sfp_eeprom.default.allow_host_boot_env change live
sfp_eeprom.default.a0_vendor_name change live
sfp_eeprom.default.a0_vendor_oui change live
sfp_eeprom.default.a0_vendor_pn change live
sfp_eeprom.default.a0_vendor_rev change live
sfp_eeprom.default.a0_vendor_sn change live
sfp_eeprom.default.a0_date_code change live
sfp_eeprom.default.a0_br_nominal change live
sfp_eeprom.default.write_protect change live
sfp_eeprom.default.a0_source change live
network.lct.device change reregister
gpon.onu.nSerial change reregister
gpon.onu.ploam_password change reregister
gpon.onu.ploam_password_fmt change reregister
gpon.onu.uvlan change live
gpon.onu.tvlan change live
gpon.onu.mc_vlan change live
cap reregister
"""


def uq(v):
    """a value in uci's own quoting: 'x', every ' written as '\\'' (libuci uci_print_value; ucf's put_escaped)"""
    return "'" + v.replace("'", "'\\''") + "'"


def uci_file(opts):
    lines = ["config gpon 'onu'"]
    for k, v in opts.items():
        lines.append("\toption %s %s" % (k, uq(v)))
    return "\n".join(lines) + "\n"


def intent_anchor_lines(opts):
    """TASKS #621 Step 4: the intent record's version-anchor lines config_onu writes for this configuration (act_val: crc32 and
    length of the RAW value, i.e. as the uci file holds it)"""
    out = b""
    for k in ("ont_version", "omcid_version"):
        v = (opts or {}).get(k, "").encode()
        out += b"gpon.onu.%s=v:%08x:%d\n" % (k.encode(), zlib.crc32(v), len(v))
    return out


def write_intent_anchors(R, opts):
    """the record as the last init / reload left it (appended to a case's own intent file, unless that file sets them)"""
    if opts is None:
        return
    p = os.path.join(R, "var/run/omci-ng/config_onu.intent")
    os.makedirs(os.path.dirname(p), exist_ok=True)
    old = open(p, "rb").read() if os.path.exists(p) else b""
    if b"gpon.onu.ont_version=" in old:
        return
    open(p, "wb").write(old + intent_anchor_lines(opts))


def uci_show(opts):
    return "gpon.onu=gpon\n" + "".join("gpon.onu.%s=%s\n" % (k, uq(v)) for k, v in opts.items())


# TASKS #574: the identity and credential variables of the U-Boot env (an init also writes rebootcause / reboottry: those
# are not the configuration's and stay out of this set)
CRED_VARS = ("nSerial", "omci_loid", "omci_lpwd", "nPassword", "nOntVersion", "nOmcidVersion", "sfp_a2_info", "goi_config")


def env_vars(path):
    """the current copy of the FILE-backed redundant env (mkenv_ng.py layout: copies at 0 and 0x40000, 64 KiB each,
    CRC32 + flag byte; the newer flag wins) -> {name: value}; None when neither copy is valid"""
    d = open(path, "rb").read()
    best = None
    for base in (0, 0x40000):
        crc = int.from_bytes(d[base:base + 4], "big")
        body = d[base + 5:base + 0x10000]
        if zlib.crc32(body) & 0xffffffff != crc:
            continue
        flag = d[base + 4]
        if best is None or (((flag - best[0]) & 0xff) < 0x80 and flag != best[0]):
            best = (flag, body)
    if best is None:
        return None
    kv = {}
    for e in best[1].split(b"\0\0")[0].split(b"\0"):
        k, _, v = e.decode("latin1").partition("=")
        if k:
            kv[k] = v
    return kv


def read_onu(path):
    """the options of section onu in a uci file (single-quoted values, as ucf writes them: '\\'' is a quote)"""
    out, cur = {}, None
    for ln in open(path, encoding="latin-1").read().splitlines():
        m = re.match(r"\s*config\s+(\S+)\s+'?([^']*)'?", ln)
        if m:
            cur = m.group(2)
            continue
        m = re.match(r"\s*option\s+(\S+)\s+'(.*)'\s*$", ln)
        if m and cur == "onu":
            out[m.group(1)] = m.group(2).replace("'\\''", "'")
    return out


def read_section(path, name):
    """the options of the named uci section (any type) -> {opt: value}, or None if the section is absent"""
    out, cur, seen = {}, None, False
    for ln in open(path, encoding="latin-1").read().splitlines():
        m = re.match(r"\s*config\s+(\S+)\s+'?([^']*)'?", ln)
        if m:
            cur = m.group(2)
            if cur == name:
                seen = True
            continue
        m = re.match(r"\s*option\s+(\S+)\s+'(.*)'\s*$", ln)
        if m and cur == name:
            out[m.group(1)] = m.group(2).replace("'\\''", "'")
    return out if seen else None


# TASKS #604: /etc/config/network as 02_network + 90-gpon-network generate it on this board (device keys, host6 on @host;
# W1005: no interface-side zone — the zones' network lists name the interfaces, FW_BASE). Synthetic addresses only.
NET_BASE = (
    "config interface 'loopback'\n\toption device 'lo'\n\toption proto 'static'\n"
    "\toption ipaddr '127.0.0.1'\n\toption netmask '255.0.0.0'\n\n"
    "config interface 'lct'\n\toption device 'lct0'\n\toption proto 'static'\n"
    "\toption ipaddr '192.168.1.1'\n\toption netmask '255.255.255.0'\n\n"
    "config interface 'host'\n\toption device 'host'\n\toption proto 'none'\n\n"
    "config interface 'host6'\n\toption device '@host'\n\toption proto 'none'\n")


def FW(wan=("host", "host6"), lan=("lct",), extra=""):
    """W1005: firewall4's stock zones with the module's interfaces in their network lists (what 90-gpon-network leaves)"""
    li = lambda xs: "".join("\tlist network '%s'\n" % x for x in xs)
    return ("config defaults\n\toption input 'REJECT'\n\toption output 'ACCEPT'\n\toption forward 'REJECT'\n\n"
            "config zone\n\toption name 'lan'\n" + li(lan) + "\toption input 'ACCEPT'\n\toption output 'ACCEPT'\n"
            "\toption forward 'ACCEPT'\n\n"
            "config zone\n\toption name 'wan'\n" + li(wan) + "\toption input 'REJECT'\n\toption output 'ACCEPT'\n"
            "\toption forward 'DROP'\n" + extra)


FW_BASE = FW()


def zone_networks(path, zname):
    """the `network` entries of the firewall zone named zname (list and option forms, blank-split as fw4 does), or None"""
    secs, cur = [], None
    for ln in open(path, encoding="latin-1").read().splitlines():
        if re.match(r"\s*config\s+", ln):
            cur = {"type": ln.split()[1], "name": None, "net": []}
            secs.append(cur)
            continue
        m = re.match(r"\s*(option|list)\s+(\S+)\s+'(.*)'\s*$", ln)
        if m and cur is not None:
            if m.group(2) == "name":
                cur["name"] = m.group(3)
            elif m.group(2) == "network":
                cur["net"] += m.group(3).split()
    for z in secs:
        if z["type"] == "zone" and z["name"] == zname:
            return z["net"]
    return None


def MGMT(device="@host", proto="dhcp", zone=None):
    """a network.mgmt interface stanza for seeding the EXISTS cases"""
    s = "\nconfig interface 'mgmt'\n"
    for k, val in (("device", device), ("proto", proto), ("zone", zone)):
        if val is not None:
            s += "\toption %s '%s'\n" % (k, val)
    return s


def strip_mgmt(text):
    """remove the `config interface 'mgmt'` section (the user-deletion the reconciler must heal)"""
    out, skip = [], False
    for ln in text.splitlines(keepends=True):
        if re.match(r"\s*config\s+interface\s+'mgmt'", ln):
            skip = True
            continue
        if skip and re.match(r"\s*config\s", ln):
            skip = False
        if not skip:
            out.append(ln)
    return "".join(out)


def BIG_GOI(n):
    """#493: a goi section whose goivalue is n bytes (the OPEN-BIGGPON shape: a pasted goi_config)"""
    return "\nconfig gpon 'goi'\n\toption goivalue '" + "A" * n + "'\n"


DEFAULT = {"iopmask": "1", "vendor_id": "SPGA", "equipment_id": "SPGMAC", "ont_version": "CC4.A"}
FRESH = {"iopmask": "1"}
# TASKS #574 (W727): an identity + every credential, set (synthetic values)
CRED_SET = dict(DEFAULT, nSerial="SYNT12345678", omci_loid="SYNTLOID01", omci_lpwd="SYNTLPW1",
                ploam_password="SYNTPLOAM1", omcid_version="SYNTOMCI1")
CRED_ENV = ["nOntVersion=CC4.A", "nOmcidVersion=SYNTOMCI1"]      # the version anchors as the config names them   # TASKS #559: the shipped config holds NO identity — a fresh flash takes it from the anchor
# TASKS #620: config_onu restarts no omcid for a setting — it hands over to omcid's reload (DESIGN_NATIVE_CONFIG §4.4), and
# omcid re-registers in-process (src/omcid, its own tests). What config_onu spawns for it:
def UB(method, js):
    return "ubus [-t] [60] [call] [omcid] [%s] [%s]" % (method, js)


RELOAD = UB("reload", '{"by":"config_onu","credentials":false}')
RELOAD_CRED = UB("reload", '{"by":"config_onu","credentials":true}')




def REREG(by):
    return UB("reregister", '{"by":"%s"}' % by)


PRESTART = "omcid.sh [restart]"            # a PROCESS restart (the monitor's; an omcid without the reload interface)
# TASKS #621 Step 4: the reload's driver-knob phase as the sandbox records it (the FIO_ONU_CLI / FIO_OPTIC_CLI recorder, and the
# processes it starts) — filtered out of every reload case but the knobs=True ones
KNOB_RX = re.compile(r"(onu \[(onutms|gtc_watchdog_[gs]et|onu_los_pin_cfg_[gs]et|lanpmcg|lan_port_mac_cfg_set|lanplvc[gs])\].*"
                     r"|optic \[optic_pin_cfg_[gs]et\].*|ip \[link\].*|gpio_setup\.sh .*)")
KNOBS_DEFAULT = ["onu [onutms] [ignore_ploam_rx_loss_enable=0]", "onu [gtc_watchdog_get]", "onu [gtc_watchdog_set] [0]",
                 "optic [optic_pin_cfg_get]", "optic [optic_pin_cfg_set] [255] [255]", "onu [lanplvcg] [0]",
                 "onu [lanplvcs] [0] [0] [0]"]
EN1, EN0 = "errorcode=0 enable=1 \n", "errorcode=0 enable=0 \n"
# TASKS #605 (W872): the module parameter the discovery power stepping knob writes, and `config_onu knobs`' own driver calls
SNPC = "/sys/module/mod_onu/parameters/sn_power_cycling"
SNPC_BOOT_SPAWNS = ["onu [gtc_watchdog_set] [0]"]
# W1154: the module parameter of mod_onu's host path limit (DEVIATIONS B54) — config_onu's knob, after gpei and at every Save & Apply
HSHP = "/sys/module/mod_onu/parameters/host_shaper"
SPARE_LIKE = bytes([0x00, 0x0f, 0xfd, 0x0f, 0xfe])   # the spare's A2[512..516] shape (BENCH_LOG): first byte 0 = no id

# ---- TASKS #465 Phase 2 (W762): the GPON serial / PLOAM password applied live. config_onu.sbx's typed calls read and write a
# file model of the driver (/cfg/onu.ioctl.<id>: the serial / password shadows, the PLOAM state), and log each call — never
# its bytes — as "onu [ioctl] [<id>] [<len>]"; argrec replays `sfp_i2c -g`'s stdout from /cfg/argrec-g.out. Synthetic values.
SNG = "onu [ioctl] [0x40080314] [8]"         # the probe: does the driver answer (W762; #620: then -g and the credentials)
GET = "sfp_i2c [-g]"
SN_OLD, SN_NEW = b"SYNT" + bytes.fromhex("00000001"), b"SYNT" + bytes.fromhex("12345678")
PW_OLD, PW_NEW = b"OLDPLOAM01", b"NEWPLOAM01"


def toks(b):
    """env nPassword as sfp_i2c -g writes it"""
    return " ".join("0x%02x" % x for x in b)


# /etc/config/gpon's `ploam` section as shipped (the seven numbers onu.sh hands `onu gtccs` before the password)
PLOAM_SEC = ("\nconfig gpon 'ploam'\n\toption nPassword '%s'\n\toption ploam_timeout_1 '11000'\n\toption ploam_timeout_2 '100'\n"
             "\toption rogue_msg_id_upstream_reset '255'\n\toption rogue_msg_repeat_upstream_reset '3'\n"
             "\toption rogue_msg_id_device_reset '255'\n\toption rogue_msg_repeat_device_reset '3'\n\toption rogue_msg_enable '0'\n"
             % toks(b"0" * 10))


def drv(sn=SN_OLD, pw=PW_OLD, state=5):
    """the driver model: its serial and password shadows and the PLOAM state {curr, prev, ms} (big-endian u32 x3)"""
    f = {"/cfg/onu.ioctl.40080314": sn, "/cfg/onu.ioctl.400a0316": pw}
    if state is not None:
        f["/cfg/onu.ioctl.400c0604"] = struct.pack(">III", state, 4, 1000)
    return f


def live(name, gpon, env, files, spawns, rc=0, gout="nSerial=SYNT12345678\n", **kw):
    """a reload of a Save & Apply that changed the serial and/or password (orig = DEFAULT), on the sandbox build"""
    f = dict(files)
    onu = {"onuleg.out": EN1}                       # the line is enabled unless the case says otherwise
    onu.update(kw.pop("onu", {}))
    if gout is not None:
        f["/cfg/argrec-g.out"] = gout.encode()
    return dict(dict(name=name, verb="reload", gpon=gpon, orig=DEFAULT, a2=a2_image(), sbx=True, extra=PLOAM_SEC, envx=env,
                     files=f, spawns=spawns, rc=rc, onu=onu), **kw)


ENV_NEW = ["nSerial=SYNT12345678", "nPassword=" + toks(PW_NEW)]     # what -g leaves after the EEPROM writes
ENV_OLD_SN = ["nSerial=SYNT00000001", "nPassword=" + toks(PW_NEW)]
G_SN = dict(DEFAULT, nSerial="SYNT12345678")
G_PW = dict(DEFAULT, ploam_password="NEWPLOAM01")
G_BOTH = dict(DEFAULT, nSerial="SYNT12345678", ploam_password="NEWPLOAM01")
NO_PW_LOG = ["NEWPLOAM01", "OLDPLOAM01", "0x4e 0x45", "4e45"]       # a password never reaches the log, in any notation

# name, verb, gpon options, env extras, a2 image (None = no sfp_a2_info), omcid running, config.orig options (reload),
# expected spawns (list of stub.log lines), expected rc, expected gpon after (dict of key: value, None = absent),
# log substrings that must appear, extra files {path: bytes}
# TASKS #583 (W740): what the stall capture must (not) write; the synthetic /proc is stall_proc() below
STALL_RING = bytes(range(64))
STALL_HAS = ["# omcid stall capture: Restart requested (monitor-omcid_stuck)", "# pid 7777",
             "00400000-00493000 r-xp", "77d24000-77d2c000 r-xp", "[stack]", "== 2 thread(s)", "-- thread 7777 (omcid)",
             "state S · cpu 0 · policy 1 rt_priority 40 · utime 125 stime 37 ticks", "wchan futex_wait_queue",
             "ShdPnd:\t0000000000004000", "syscall 4238 0x77c51a10", "pc lib_hook.so+0x3f00", "futex_wait_queue+0x6c/0xa0",
             "user stack: 16 bytes read above sp", "omcid+0x100 lib_hook.so+0x3abc", "-- thread 7778 (tPipe_0)",
             "syscall running", "== 2 open descriptor(s)", "3 -> socket:[123]", "== OMCI recording: 64 bytes copied"]
STALL_LACKS = ["12345678", "deadbeef", "DEADBEEF"]

CASES = [
    # ---- control: the harness sees a spawn at all (else every "0 spawns" below would be vacuous). It uses a STOCK path
    #      (a new GPON SN on reload -> sfp_i2c -i8), so no identity mutant can silence it (ident_mutate.py)
    dict(name="control_write", verb="reload", gpon=dict(DEFAULT, nSerial="SYNT12345678"), orig=DEFAULT, a2=a2_image(),
         spawns=["sfp_i2c [-i8] [-s] [SYNT12345678]"]),
    # ---- apply: defaults write nothing (the wire stays what omcid sends on its own)
    dict(name="default_noimage", verb="init", gpon=DEFAULT, a2=None, spawns=[]),
    dict(name="default_emptyfield", verb="init", gpon=DEFAULT, a2=a2_image(), spawns=[]),
    dict(name="default_sparelike", verb="init", gpon=DEFAULT, a2=a2_image(at512=SPARE_LIKE), spawns=[]),
    # ---- apply: no gate (no nSerial, no mib_customized), both fields, decoded argv
    # envx nSerial= : no serial anywhere, so the identity is written with NO nSerial gate (D17) — and the TASKS #559
    # anchor does not populate gpon.onu.nSerial (which would otherwise defeat the nserial_gate mutant, ident_mutate.py)
    dict(name="set_both_no_gate", verb="init", gpon=dict(DEFAULT, vendor_id="TEST", equipment_id="BENCHEQUIP01"),
         a2=a2_image(), envx=["nSerial="], spawns=["sfp_i2c [-i7] [-s] [TEST]", "sfp_i2c [-i6] [-s] [BENCHEQUIP01]"],
         logs=["Setting Vendor ID: TEST.", "Setting Equipment ID: BENCHEQUIP01."]),
    dict(name="decode_nul_padding", verb="init", gpon=dict(DEFAULT, equipment_id=EID_OLD), a2=a2_image(),
         spawns=["sfp_i2c [-i6] [-s] [MA5671A-G1]"]),
    dict(name="decode_hex", verb="init", gpon=dict(DEFAULT, equipment_id="EQ\\x41\\x5c1"), a2=a2_image(),
         spawns=["sfp_i2c [-i6] [-s] [EQA\\1]"]),
    # #526 IO11 (W681): \xHH in the OTHER field the stick writes through sfp_i2c (the vendor id, -i7), upper and lower
    # case hex, the decoded bytes are what sfp_i2c receives
    dict(name="decode_hex_vendor", verb="init", gpon=dict(DEFAULT, vendor_id="\\x48\\x57T\\x43"), a2=a2_image(),
         spawns=["sfp_i2c [-i7] [-s] [HWTC]"]),          # (the log line names the value as configured, escapes and all)
    dict(name="decode_hex_lower", verb="init", gpon=dict(DEFAULT, equipment_id="\\x6d\\x61\\x35\\x36"), a2=a2_image(),
         spawns=["sfp_i2c [-i6] [-s] [ma56]"]),
    # ---- apply: unchanged value = no write (the stored image already presents it)
    dict(name="unchanged_both", verb="init", gpon=dict(DEFAULT, vendor_id="TEST", equipment_id="BENCHEQUIP01"),
         a2=a2_image(equip=b"BENCHEQUIP01", vendor=b"TEST"), spawns=[]),
    dict(name="unchanged_padded_text", verb="init", gpon=dict(DEFAULT, equipment_id="BENCHEQUIP01\\0\\0\\0"),
         a2=a2_image(equip=b"BENCHEQUIP01"), spawns=[]),
    dict(name="unchanged_literal_5c30", verb="init", gpon=dict(DEFAULT, equipment_id="MA5671A-G1" + "\\x5c0" * 5),
         a2=a2_image(equip=b"MA5671A-G1" + b"\\0" * 5), spawns=[]),
    dict(name="explicit_default_over_other", verb="init", gpon=DEFAULT,
         a2=a2_image(equip=b"OLDEQUIP", vendor=b"OLDV"),
         spawns=["sfp_i2c [-i7] [-s] [SPGA]", "sfp_i2c [-i6] [-s] [SPGMAC]"]),
    # TASKS #559: at INIT the identity anchor keeps a non-empty EEPROM field (identity must survive a fresh flash, whose
    # config is blank = read as empty), so the empty -> omcid-default CLEAR is exercised on the RELOAD path — how LuCI
    # applies it, and where the anchor (init-only) does not run. id_apply_field writes "" and omcid re-reads the field (#620).
    dict(name="empty_clears_to_default", verb="reload", gpon=dict(DEFAULT, vendor_id=""), orig=DEFAULT, 
         a2=a2_image(vendor=b"OLDV"), omcid=True, spawns=["sfp_i2c [-i7] [-s] []", RELOAD],
         logs=["Setting Vendor ID: (empty: omcid's default)."]),
    dict(name="empty_over_empty", verb="init", gpon=dict(DEFAULT, vendor_id="", equipment_id=""), a2=a2_image(),
         spawns=[]),
    # ---- apply: refused values (logged, nothing written)
    dict(name="refuse_too_long", verb="init", gpon=dict(DEFAULT, vendor_id="ABCDE"), a2=a2_image(), spawns=[],
         logs=["Vendor ID not applied: it is 5 bytes long, the field holds 4."]),
    dict(name="refuse_byte_after_nul", verb="init", gpon=dict(DEFAULT, equipment_id="AB\\0CD"), a2=a2_image(),
         spawns=[], logs=["Equipment ID not applied: a byte other than \\0 follows a \\0"]),
    dict(name="env_unreadable_apply", verb="init", gpon=dict(DEFAULT, vendor_id="TEST"), a2=a2_image(), env="missing",
         spawns=[], logs=["Vendor ID not applied: the U-Boot environment (the stored EEPROM image) cannot be read."]),
    # ---- reload: the EEPROM identity written when it changed, then ONE hand-over to omcid (TASKS #620: omcid decides)
    dict(name="reload_vendor_handover", verb="reload", gpon=dict(DEFAULT, vendor_id="TEST"), orig=DEFAULT,
         a2=a2_image(), omcid=True, spawns=["sfp_i2c [-i7] [-s] [TEST]", RELOAD],
         ),
    dict(name="reload_nochange_handover", verb="reload", gpon=DEFAULT, orig=DEFAULT, a2=a2_image(), omcid=True,
         spawns=[RELOAD]),
    # TASKS #666 / #672 (W975): the identity's coherence at selection — an OMCC version omcid would not present as configured
    # is refused (exit 1, one line naming the list); omcid is still asked to reload; a known one passes in silence
    dict(name="reload_omcc_incoherent", verb="reload", gpon=dict(DEFAULT, omcc_version="200"), orig=DEFAULT, a2=a2_image(),
         omcid=True, spawns=[RELOAD], rc=1,
         logs=["Identity not applied as configured: OMCC version '200' is not one the module presents as configured",
               # TASKS #707: what the stock firmware sent for it, and that omcid ignores it (not "tells the OLT 0x82")
               "the original firmware sent 130 (0x82) for any other code", "The GPON service ignores it, as if the field were empty"]),
    dict(name="reload_omcc_coherent", verb="reload", gpon=dict(DEFAULT, omcc_version="128"), orig=DEFAULT, a2=a2_image(),
         omcid=True, spawns=[RELOAD], rc=0, logs_absent=["OMCC version"]),
    dict(name="reload_version_handover", verb="reload", gpon=dict(DEFAULT, ont_version="NEWVER"), orig=DEFAULT,
         a2=a2_image(), omcid=True, spawns=[RELOAD]),
    dict(name="reload_version_same_bytes", verb="reload", gpon=dict(DEFAULT, ont_version="CC4.A\\0\\0"), orig=DEFAULT,
         a2=a2_image(), omcid=True, spawns=[RELOAD]),
    # (TASKS #621 Step 4: with no baseline nothing can name the keys that changed — omcid reads them all when it starts)
    dict(name="reload_omcid_stopped", verb="reload", gpon=dict(DEFAULT, vendor_id="TEST"), orig=DEFAULT, a2=a2_image(),
         omcid=False, spawns=["sfp_i2c [-i7] [-s] [TEST]"], logs_absent=["Settings omcid applies"]),
    # ---- TASKS #620: the hand-over. omcid re-reads UCI + the env itself and decides (omcid_reload.c, its unit test t_rl_plan);
    #      config_onu persists, refreshes the env (-g) when a LOID / credential was written, and asks ONCE
    # a previous process's document (its pid is not the running omcid's) does not decide the hand-over: the running omcid of
    # this package has the reload interface (W908, D1 #658 — until then a document without it, or a stale one, left omcid alone)
    dict(name="reload_stale_doc_asked", verb="reload", gpon=dict(DEFAULT, uni_type="veip"), orig=DEFAULT, a2=a2_image(),
         omcid=True, omcid_doc="stale", spawns=[RELOAD], logs_absent=["omcid has no reload interface"]),
    # ubusd unreachable: SIGHUP (sandbox build: recorded, never a real signal), the credentials left to the boot
    dict(name="reload_ubus_fails_hup", verb="reload", gpon=dict(DEFAULT, uni_type="veip"), orig=DEFAULT, a2=a2_image(),
         omcid=True, sbx=True, files={"/cfg/argrec-t.rc": b"4"}, spawns=[SNG, RELOAD, "kill [-HUP] [7777]"],
         logs=["ubus call omcid reload FAILED (exit 4): SIGHUP sent to omcid, which reloads without a reply."]),
    # the network package too (network.lct.device is declared reregister; the init script reloads on a network commit)
    dict(name="reload_network_only", verb="reload", gpon=DEFAULT, orig=DEFAULT, a2=a2_image(), omcid=True, spawns=[RELOAD]),
    dict(name="reload_nserial_ignored", verb="reload", gpon=dict(DEFAULT, nSerial="SYNT12345678"), orig=DEFAULT,
         a2=a2_image(), omcid=True, spawns=["sfp_i2c [-i8] [-s] [SYNT12345678]", RELOAD],
         after={"vendor_id": "SPGA", "equipment_id": "SPGMAC", "ont_version": "CC4.A"}),
    # ---- W922 (TASKS #657 D2 step 3): the A2 serial is a VIEW of the configuration — a reload writes it when the STORED image's
    #      bytes differ from the configured serial's, whatever the env's nSerial says (until W922 the env was compared)
    dict(name="reload_sn_view_holds", verb="reload", gpon=dict(DEFAULT, nSerial="SYNT12345678"), orig=DEFAULT,
         a2=a2_sn(b"SYNT" + bytes.fromhex("12345678")), envx=["nSerial=SYNT00000001"], spawns=[]),
    dict(name="reload_sn_view_repair", verb="reload", gpon=dict(DEFAULT, nSerial="SYNT12345678"),
         orig=dict(DEFAULT, nSerial="SYNT12345678"), a2=a2_sn(b"HOST" + bytes.fromhex("0badcafe")),
         envx=["nSerial=SYNT12345678"], spawns=["sfp_i2c [-i8] [-s] [SYNT12345678]"]),
    # ---- load: the SN no longer overwrites the identity values
    dict(name="load_keeps_identity", verb="load", gpon=DEFAULT, a2=a2_image(), spawns=[],
         after={"vendor_id": "SPGA", "equipment_id": "SPGMAC", "nSerial": "HWTC12345678"}),
    # ==== TASKS #559: the identity ANCHOR — cmd_init copies the flash-surviving identity (env nSerial / nOntVersion /
    #      nOmcidVersion, and the stored EEPROM A2 vendor/equipment) into a BLANK config, so a fresh flash is never
    #      blank and omcid presents the real identity. (a) env/EEPROM carry an identity -> copied in; id_apply writes
    #      nothing (config == EEPROM); the dropped HG8240H5 default is NEVER applied (no default, no fallback).
    dict(name="anchor_fresh_from_env", verb="init", gpon=FRESH,
         a2=a2_image(equip=b"BENCHEQUIP01", vendor=b"TEST"), envx=["nOntVersion=168D.A", "nOmcidVersion=V5R020C10S202"],
         spawns=[],
         after={"vendor_id": "TEST", "equipment_id": "BENCHEQUIP01", "ont_version": "168D.A",
                "omcid_version": "V5R020C10S202", "nSerial": "HWTC12345678"},
         logs=["Identity anchor: GPON serial 'HWTC12345678'", "Identity anchor: vendor_id 'TEST'",
               "Identity anchor: equipment_id 'BENCHEQUIP01'", "Identity anchor: ont_version '168D.A'",
               "Identity anchor: omcid_version 'V5R020C10S202'"],
         logs_absent=["HG8240H5"]),
    # (b) env/EEPROM carry NO identity (nSerial deleted, A2 fields zero, no version anchors) -> the config stays blank ->
    #     omcid presents its OWN built-in identity. No anchor line, no HG8240H5.
    dict(name="anchor_fresh_env_empty", verb="init", gpon=FRESH, a2=a2_image(), envx=["nSerial="], spawns=[],
         after={"vendor_id": None, "equipment_id": None, "ont_version": None, "omcid_version": None, "nSerial": None},
         logs_absent=["HG8240H5", "Identity anchor"]),
    # the anchor NEVER clobbers a value the user set (config stays authoritative, D17): a config vendor_id is kept though
    # the stored EEPROM differs, and id_apply then REPAIRS the EEPROM to it (the drift-repair is unchanged)
    dict(name="anchor_keeps_user_value", verb="init", gpon=dict(FRESH, vendor_id="MINE"), a2=a2_image(vendor=b"OLDV"),
         spawns=["sfp_i2c [-i7] [-s] [MINE]"], after={"vendor_id": "MINE"},
         logs_absent=["Identity anchor: vendor_id"]),
    # ---- W908 (#658 D2): no upgrade migration any more — the verb `identity_migrate` (and 96_gpon_identity that ran it) is
    #      gone with every old-format rule; a pre-D17 file (mib_customized, stock's default triple) is applied AS IT IS: its
    #      values are the configured identity (keep-settings upgrades are supported from r604, already in this format)
    dict(name="old_format_not_migrated", verb="init",
         gpon={"mib_customized": "0", "vendor_id": "HWTC", "equipment_id": EID_OLD, "ont_version": ONT_OLD},
         a2=a2_image(), spawns=["sfp_i2c [-i7] [-s] [HWTC]", "sfp_i2c [-i6] [-s] [MA5671A-G1]"],
         after={"mib_customized": "0", "vendor_id": "HWTC", "equipment_id": EID_OLD, "ont_version": ONT_OLD},
         logs_absent=["Identity migration", "old format"]),
    # ==== TASKS #493 (W722): a big /etc/config/gpon. OPEN-BIGGPON (diffrun.sh) found that with a ~71 KB file the identity
    #      migration's commit (gone with W908) failed SILENTLY; any file config_onu can read commits now (the buffers grow), and
    #      a commit or a read that still fails REFUSES the identity — logged, rc != 0, no EEPROM write.
    # past the 192 KiB first read buffer: the file is still READ (the configured value is applied)
    dict(name="big_read_applies", verb="init", extra=BIG_GOI(300000), gpon=dict(DEFAULT, vendor_id="TEST"),
         a2=a2_image(), spawns=["sfp_i2c [-i7] [-s] [TEST]"], logs=["Setting Vendor ID: TEST."]),
    # the anchor's own commit fails (it read the EEPROM's vendor id into a config that lacks one): nothing is applied
    # — else id_apply would CLEAR the EEPROM field the anchor could not record
    dict(name="anchor_commit_fails", verb="init", lock_sh=True, gpon=FRESH, a2=a2_image(vendor=b"OLDV"), spawns=[],
         rc=1, same_file=True, logs=["Identity anchor not saved"]),
    # a file config_onu cannot read (a parse error): every option reads as absent, so nothing is applied from it
    dict(name="unreadable_gpon", verb="init", extra="bogus line\n", gpon=dict(DEFAULT, vendor_id="TEST"),
         a2=a2_image(vendor=b"OLDV"), spawns=[], rc=1, same_file=True,
         logs=["Identity not applied: /etc/config/gpon cannot be read"]),
    # TASKS #574 (W727): `reload` with a gpon file it cannot read. Every gpon option then reads as absent, and /tmp/config.orig
    # (the config before this Save) holds the real values, so every "changed?" test said yes and the reload CLEARED the
    # GPON SN (-i8 ''), the LOID, the LOID password and the PLOAM password in the EEPROM, cleared the version anchors in the
    # env and restarted omcid (DATA: this case on the r627 C1 binary). Now: one error line, rc 1, nothing written at all.
    dict(name="reload_unreadable_creds", verb="reload", extra="bogus line\n", gpon=CRED_SET, orig=CRED_SET, 
         envx=CRED_ENV, a2=a2_image(), omcid=True, spawns=[], rc=1, same_file=True, env_same=True, env_creds_same=True,
         logs=["Settings not applied: /etc/config/gpon cannot be read"]),
    # the same with no /etc/config/gpon at all (removed): a missing file is not "every option cleared" either
    dict(name="reload_missing_gpon", verb="reload", gpon=None, orig=CRED_SET, 
         envx=CRED_ENV, a2=a2_image(), omcid=True, spawns=[], rc=1, env_same=True, env_creds_same=True,
         logs=["Settings not applied: /etc/config/gpon cannot be read"]),
    # init on the same file: it never clears (stock: init writes a credential only when it is set), and the identity is
    # refused (W722) — so nothing at all is written; pinned so a change to init's credential steps cannot start clearing
    dict(name="init_unreadable_creds", verb="init", extra="bogus line\n", gpon=CRED_SET, envx=CRED_ENV,
         a2=a2_image(), spawns=[], rc=1, same_file=True, env_creds_same=True,
         logs=["Identity not applied: /etc/config/gpon cannot be read"]),
    # control for the two above: the same values READABLE, same basis -> nothing changed, nothing written, rc 0 (so their
    # "no spawn" is the refusal, not a configuration that would write nothing anyway)
    # (TASKS #621 Step 4: "same" is now the TARGET's — the env and the stored A2 image hold what the config names, as a boot
    # leaves them — not a baseline's)
    dict(name="reload_readable_creds_same", verb="reload", gpon=CRED_SET, orig=CRED_SET,
         envx=CRED_ENV + ["nSerial=SYNT12345678", "nPassword=" + toks(b"SYNTPLOAM1"), "omci_loid=SYNTLOID01",
                          "omci_lpwd=SYNTLPW1"],      # W922: the anchors as config_onu writes them for CRED_SET
         # W922 step 3: the stored serial is CRED_SET's too (the EEPROM view of a consistent unit)
         a2=a2_sn(b"SYNT" + bytes.fromhex("12345678"), a2_image(creds=("SYNTLOID01", "SYNTLPW1", "SYNTPLOAM1"))), omcid=True,
         spawns=[RELOAD], rc=0, same_file=True, env_same=True),
    # ==== TASKS #465 (W518): what a Save & Apply does. The omcid start record ("rec") is what omcid.sh started omcid
    #      with; "orig" is /tmp/config.orig (the config before this Save). Identity fields match the stored EEPROM.
    dict(name="apply_rules_decl", verb="apply_rules", gpon=DEFAULT, a2=a2_image(), spawns=[], stdout=APPLY_RULES,
         same_file=True),
    dict(name="norec_orig_basis", verb="reload", gpon=dict(DEFAULT, omcc_version="163"), orig=DEFAULT, a2=a2_image(),
         omcid=True, spawns=[RELOAD]),
    dict(name="fold_one_handover", verb="reload",
         gpon=dict(DEFAULT, vendor_id="TEST", uni_type="veip", omcc_version="163", pon_slot="2"), orig=DEFAULT,
         a2=a2_image(), omcid=True, spawns=["sfp_i2c [-i7] [-s] [TEST]", RELOAD],
         ),
    dict(name="identity_decoded_same", verb="reload", gpon=dict(DEFAULT, ont_version="CC4.A\\0\\0"), orig=DEFAULT,
         a2=a2_image(), omcid=True, spawns=[RELOAD]),
    dict(name="identity_drift_repaired", verb="reload", gpon=DEFAULT, orig=DEFAULT, 
         a2=a2_image(vendor=b"OLDV"), omcid=True, spawns=["sfp_i2c [-i7] [-s] [SPGA]", RELOAD]),
    dict(name="loid_sync_then_reload", verb="reload", gpon=dict(DEFAULT, omci_loid="SYNTLOID01"), orig=DEFAULT,
         a2=a2_image(), omcid=True,
         spawns=["sfp_i2c [-i9] [-s] [SYNTLOID01]", RELOAD]),
    # D38 (2026-10-18, superseding D22's <set>): the credentials are logged in clear inside the unit — one word, or hex digits
    # + " (hex)" when the text has a space / quote / comma (cred_shown); the logger's export strips them (W818)
    dict(name="loid_logged", verb="reload", gpon=dict(DEFAULT, omci_loid="SYNTLOID01"), orig=DEFAULT,
         a2=a2_image(), omcid=True,
         spawns=["sfp_i2c [-i9] [-s] [SYNTLOID01]", RELOAD], logs=["Setting LOID: SYNTLOID01."]),
    dict(name="loid_logged_init", verb="init", gpon=dict(DEFAULT, omci_loid="SYNTLOID01"), a2=a2_image(),
         spawns=["sfp_i2c [-i9] [-s] [SYNTLOID01]"], logs=["Setting LOID: SYNTLOID01."]),
    dict(name="loid_space_logged_hex", verb="reload", gpon=dict(DEFAULT, omci_loid="SYNT LOID"), orig=DEFAULT,
         a2=a2_image(), omcid=True,
         spawns=["sfp_i2c [-i9] [-s] [SYNT LOID]", RELOAD], logs=["Setting LOID: 53594e54204c4f4944 (hex)."],
         logs_absent=["SYNT LOID"]),
    dict(name="lpwd_sync_then_reload", verb="reload", gpon=dict(DEFAULT, omci_lpwd="SYNTPW"), orig=DEFAULT,
         a2=a2_image(), omcid=True, spawns=["sfp_i2c [-i10] [-s] [SYNTPW]", RELOAD],
         logs=["Setting LOID Password: SYNTPW."]),
    # ---- TASKS #495: init leaves the credentials alone when the stored image already holds them as configured
    dict(name="init_creds_stored_nowrite", verb="init",
         gpon=dict(DEFAULT, omci_loid="SYNTLOID01", omci_lpwd="SYNTPW", ploam_password="SYNTPLOAM1"),
         a2=a2_image(creds=("SYNTLOID01", "SYNTPW", "SYNTPLOAM1")), spawns=[],
         logs=["LOID and passwords: the stored EEPROM image already holds them as configured; not written again."]),
    dict(name="init_creds_pw_changed_writes", verb="init",
         gpon=dict(DEFAULT, omci_loid="SYNTLOID01", omci_lpwd="SYNTPW", ploam_password="SYNTPLOAM2"),
         a2=a2_image(creds=("SYNTLOID01", "SYNTPW", "SYNTPLOAM1")),
         spawns=["sfp_i2c [-i9] [-s] [SYNTLOID01]", "sfp_i2c [-i10] [-s] [SYNTPW]", "sfp_i2c [-i11] [-s] [SYNTPLOAM2]"]),
    dict(name="init_creds_mode_wrong_writes", verb="init",
         gpon=dict(DEFAULT, omci_loid="SYNTLOID01", omci_lpwd="SYNTPW", ploam_password="SYNTPLOAM1"),
         a2=a2_image(creds=("SYNTLOID01", "SYNTPW", "SYNTPLOAM1"), mode=1),     # fields right, auth mode 1 instead of 2
         spawns=["sfp_i2c [-i9] [-s] [SYNTLOID01]", "sfp_i2c [-i10] [-s] [SYNTPW]", "sfp_i2c [-i11] [-s] [SYNTPLOAM1]"]),
    # ---- the PLOAM password's Text / Hex notation (gpon.onu.ploam_password_fmt; co_pure.h): which sfp_i2c call carries it,
    # and the value in the log lines (D38) — the debug exec lines included (vlandebug 1)
    dict(name="ploam_hex_nul_uses_X", verb="reload",
         gpon=dict(DEFAULT, ploam_password="31:32:00:34:00:00:00:00:FF:01", ploam_password_fmt="hex", vlandebug="1"),
         orig=dict(DEFAULT, vlandebug="1"), a2=a2_image(), omcid=True,
         spawns=["sfp_i2c [-i11] [-X] [3132003400000000ff01]", RELOAD], logs=["Setting Ploam Password: 3132003400000000ff01 (hex).",
                                                                '-X \"3132003400000000ff01\"']),
    dict(name="ploam_hex_short_nowrite", verb="reload", gpon=dict(DEFAULT, ploam_password="53594e5450573031", ploam_password_fmt="hex"),
         orig=DEFAULT, a2=a2_image(), omcid=True, spawns=[RELOAD], rc=0, logs=["not valid (hex is neither 20 hex digits (10 bytes) nor 0x followed by 1 to 19"]),
    dict(name="ploam_hex_trailing_nul_uses_s", verb="reload",
         gpon=dict(DEFAULT, ploam_password="53 59 4E 54 50 57 30 31 00 00", ploam_password_fmt="hex"),
         orig=DEFAULT, a2=a2_image(), omcid=True, spawns=["sfp_i2c [-i11] [-s] [SYNTPW01]", RELOAD],
         logs=["Setting Ploam Password: SYNTPW01."]),
    dict(name="ploam_text_symbols_untrimmed", verb="reload", gpon=dict(DEFAULT, ploam_password=" a$`'\" b "),
         orig=DEFAULT, a2=a2_image(), omcid=True, spawns=["sfp_i2c [-i11] [-s] [ a$`'\" b ]", RELOAD],
         logs=["Setting Ploam Password: 206124602722206220 (hex)."], logs_absent=["a$`"]),
    # adding a space at the end of the text IS a change (the option is compared untrimmed)
    dict(name="ploam_text_trailing_space_is_a_change", verb="reload", gpon=dict(DEFAULT, ploam_password="SYNTPW "),
         orig=dict(DEFAULT, ploam_password="SYNTPW"), a2=a2_image(), omcid=True,
         spawns=["sfp_i2c [-i11] [-s] [SYNTPW ]", RELOAD]),
    # only the notation changed (the same digits, now meant as text): a change
    dict(name="ploam_fmt_change_alone", verb="reload", gpon=dict(DEFAULT, ploam_password="3132333435"),
         orig=dict(DEFAULT, ploam_password="3132333435", ploam_password_fmt="hex"), a2=a2_image(), omcid=True,
         spawns=["sfp_i2c [-i11] [-s] [3132333435]", RELOAD]),
    dict(name="ploam_invalid_text_nowrite", verb="init", gpon=dict(DEFAULT, ploam_password="SYNTPW01234"), a2=a2_image(),
         spawns=[], logs=["PLOAM password not written: the configured value is not valid (text is longer than 10 characters)."],
         logs_absent=["SYNTPW01234"]),
    dict(name="ploam_bad_fmt_nowrite", verb="init", gpon=dict(DEFAULT, ploam_password="SYNTPW", ploam_password_fmt="base64"),
         a2=a2_image(), spawns=[], logs=["(ploam_password_fmt is neither text nor hex)"]),
    # #495 with a hex password: the stored image already holds its 10 bytes (a 0x00 inside) in mode 2 -> init writes nothing
    dict(name="init_creds_stored_hex_nowrite", verb="init",
         gpon=dict(DEFAULT, ploam_password="3132003400000000ff01", ploam_password_fmt="hex"),
         a2=a2_image(at191=bytes.fromhex("3132003400000000ff01"), mode=2), spawns=[],
         logs=["LOID and passwords: the stored EEPROM image already holds them as configured; not written again."]),
    # init's own password write (apply_ploam_password) logs the value too (D38)
    dict(name="init_ploam_value_logged", verb="init", gpon=dict(DEFAULT, ploam_password="SYNTPW0102"), a2=a2_image(),
         spawns=["sfp_i2c [-i11] [-s] [SYNTPW0102]"], logs=["Setting Ploam Password: SYNTPW0102."]),
    dict(name="init_ploam_hex_tail_logged", verb="init",
         gpon=dict(DEFAULT, ploam_password="3132003400000000ff01", ploam_password_fmt="hex", vlandebug="1"), a2=a2_image(),
         spawns=["sfp_i2c [-i11] [-X] [3132003400000000ff01]"],
         logs=["Setting Ploam Password: 3132003400000000ff01 (hex).", '-X \"3132003400000000ff01\"']),
    dict(name="init_creds_hex_differs_writes", verb="init",
         gpon=dict(DEFAULT, ploam_password="3132003400000000ff02", ploam_password_fmt="hex"),
         a2=a2_image(at191=bytes.fromhex("3132003400000000ff01"), mode=2), spawns=["sfp_i2c [-i11] [-X] [3132003400000000ff02]"]),
    dict(name="init_loid_only_stored_nowrite", verb="init", gpon=dict(DEFAULT, omci_loid="SYNTLOID01"),
         a2=a2_image(creds=("SYNTLOID01", "", "")), spawns=[]),
    # (TASKS #621 Step 4: equal to the STORED image — which -g mirrors into omci_loid — not only to the env copy)
    dict(name="loid_equal_env_nothing", verb="reload", gpon=dict(DEFAULT, omci_loid="SYNTLOID01"), orig=DEFAULT,
         envx=["omci_loid=SYNTLOID01"], a2=a2_image(creds=("SYNTLOID01", None, None)), omcid=True, spawns=[RELOAD]),
    # D21 (W534): the dual-VLAN options feed only /tmp/dual_vlan.conf, which nothing reads — omcid ignores them (its resolver reads none)
    dict(name="dual_vlan_handover", verb="reload",
         gpon=dict(DEFAULT, dual_vlan="1", vlan_mapper_map="100:1,200:2", dual_vlan_mapper_list="8001"),
         orig=DEFAULT, a2=a2_image(), omcid=True, spawns=[RELOAD]),
    dict(name="iopmask_off_handover", verb="reload", gpon=dict(DEFAULT, iopmask="0"), orig=DEFAULT, 
         a2=a2_image(), omcid=True, spawns=[RELOAD]),
    # TASKS #517: omcid reads gpon.onu.veip_layout itself (#619) and re-registers for it (#620, its plan)
    dict(name="veip_layout_handover", verb="reload", gpon=dict(DEFAULT, uni_type="veip", veip_layout="prx126"),
         orig=dict(DEFAULT, uni_type="veip"), a2=a2_image(), omcid=True,
         spawns=[RELOAD]),
    dict(name="iopmask_on_live", verb="reload", gpon=DEFAULT, orig=dict(DEFAULT, iopmask="0"), 
         a2=a2_image(), omcid=True, spawns=[RELOAD]),
    dict(name="live_keys_handover", verb="reload",
         gpon=dict(DEFAULT, omci_log_level="7", omci_log_to_console="1", failsafe_delay="30"), orig=DEFAULT, 
         a2=a2_image(), omcid=True, spawns=[RELOAD]),
    # TASKS #486 P5 item 3 (DECISIONS D14/D17 amendment): the image's library writes the software version into ME 7
    # answers; omcid re-registers for it (D34, #620 — its plan); no program patch (the drop-in keeps it: co_test / the sandbox)
    dict(name="omcid_version_live", verb="reload", gpon=dict(DEFAULT, omcid_version="V1R2C3"),
         orig=DEFAULT, a2=a2_image(), omcid=True, spawns=[RELOAD]),
    # ---- W908 (#658, one way, user 2026-10-25): `omcid_restart` (= `ubus call omcid reregister`, which LuCI's Re-register Now
    #      calls itself) and `omcid_restart_later` (detached, no caller since #620 / #622) are gone: a usage error, nothing run
    dict(name="i2_restart_retired", verb=["omcid_restart"], gpon=DEFAULT, a2=a2_image(), omcid=True, spawns=[], rc=2,
         same_file=True),
    dict(name="i2_later_retired", verb=["omcid_restart_later", "1", "olt-fw-activate"], gpon=DEFAULT, a2=a2_image(),
         omcid=True, spawns=[], rc=2, same_file=True),
    # W908 (#658): the verbs whose work `init`, `reload` or the boot does in process (stock2's and the retired scripts') left
    # the shipped program — a usage error, nothing run, nothing written; config_onu.sbx keeps them as test entry points
    *[dict(name="retired_" + v, verb=v, gpon=DEFAULT, a2=a2_image(), spawns=[], rc=2, same_file=True, env_same=True)
      for v in ("mod", "ignore", "disable", "switchasc", "initasc", "rebootcause", "rebootnum", "reboot", "pins", "knobs",
                "lct_vlan", "lct_mac", "identity_migrate",
                "iop_hold")],   # (TASKS #672, W975: iop_hold — LuCI's "Run now" / the assistant asked it before a recipe run)
    dict(name="retired_lct_gw", verb=["lct_gw", "192.168.1.10", "255.255.255.0", "192.168.1.1"], gpon=DEFAULT, a2=a2_image(),
         spawns=[], rc=2, stdout="", same_file=True, env_same=True),
    # W908: `config_onu mac NAME` — the unit's MAC for the shell (board.d, the uci-defaults; falcon_mac_get until then): the
    # kernel command line's ethaddr + the port's offset on octet 5 (host 0, lan1 1, lct* 2, wan 3; minus on fe / ff), lower
    # case; a zero / multicast / malformed ethaddr derives from the vendor base (omng_mac_unit)
    dict(name="mac_host", verb=["mac", "host"], gpon=DEFAULT, a2=a2_image(), spawns=[], same_file=True, env_same=True,
         files={"/proc/cmdline": b"root=/dev/mtdblock7 ethaddr=1A:2B:3C:4D:5F:0B machtype=SFP\n"},
         stdout="1a:2b:3c:4d:5f:0b\n"),
    dict(name="mac_lct0", verb=["mac", "lct0"], gpon=DEFAULT, a2=a2_image(), spawns=[],
         files={"/proc/cmdline": b"root=/dev/mtdblock7 ethaddr=1a:2b:3c:4d:5f:0b machtype=SFP\n"}, stdout="1a:2b:3c:4d:61:0b\n"),
    dict(name="mac_wan_fe", verb=["mac", "wan"], gpon=DEFAULT, a2=a2_image(), spawns=[],
         files={"/proc/cmdline": b"ethaddr=02:11:22:33:fe:55\n"}, stdout="02:11:22:33:fb:55\n"),
    dict(name="mac_lan1_zero", verb=["mac", "lan1"], gpon=DEFAULT, a2=a2_image(), spawns=[],
         files={"/proc/cmdline": b"ethaddr=00:00:00:00:00:00\n"}, stdout="ac:9a:96:00:01:00\n"),
    dict(name="mac_no_ethaddr", verb=["mac", "lct"], gpon=DEFAULT, a2=a2_image(), spawns=[],
         files={"/proc/cmdline": b"root=/dev/mtdblock7\n"}, stdout="ac:9a:96:00:02:00\n"),
    dict(name="mac_unknown_port", verb=["mac", "eth0"], gpon=DEFAULT, a2=a2_image(), spawns=[], rc=2, stdout=""),
    # ---- the monitor's PROCESS restart (TASKS #620: a hung omcid answers no ubus): `omcid_restart_process [by]` =
    #      omcid.sh restart + a new pid within 15 s; the new omcid cycles the line itself; the stall labels capture first
    dict(name="pr_restarted", verb=["omcid_restart_process"], gpon=DEFAULT, a2=a2_image(), omcid=True, proc_stall=True,
         no_stall=True, spawns=[PRESTART], rc=0,
         logs=["Restart requested (config_onu omcid_restart_process): omcid restarted (pid 7777 -> 7778)"]),
    dict(name="pr_fifo_label", verb=["omcid_restart_process", "monitor-fifo_overflow"], gpon=DEFAULT, a2=a2_image(),
         omcid=True, spawns=[PRESTART], rc=0, logs=["Restart requested (monitor-fifo_overflow): omcid restarted"],
         stall=dict(has=["# omcid stall capture: Restart requested (monitor-fifo_overflow)"])),
    # ---- TASKS #583 (W740): the monitor's stall restarts save what omcid was doing BEFORE it is stopped; nothing else does
    dict(name="pr_stall_capture", verb=["omcid_restart_process", "monitor-omcid_stuck"], gpon=DEFAULT, a2=a2_image(),
         omcid=True, proc_stall=True, spawns=[PRESTART], rc=0,
         logs=["Restart requested (monitor-omcid_stuck): what omcid (pid 7777) was doing is saved in "
               "/var/run/omci-ng/omcid_stall.txt", "Restart requested (monitor-omcid_stuck): omcid restarted"],
         stall=dict(has=STALL_HAS, lacks=STALL_LACKS, trace=True)),
    dict(name="pr_failed", verb=["omcid_restart_process"], gpon=DEFAULT, a2=a2_image(), omcid=True, stub_mode="none",
         spawns=[PRESTART], rc=2, logs=["omcid restart FAILED (/etc/init.d/omcid.sh restart exit 0; no new omcid process"]),
    dict(name="pr_not_running", verb=["omcid_restart_process"], gpon=DEFAULT, a2=a2_image(), omcid=False, spawns=[], rc=1,
         logs=["omcid is not running, so it uses the saved settings when it next starts."]),
    # a requester's label outside [A-Za-z0-9._-] (at most 32) is never logged: the verb's own name stands in
    dict(name="pr_bad_label", verb=["omcid_restart_process", "a b;c"], gpon=DEFAULT, a2=a2_image(), omcid=True,
         spawns=[PRESTART], rc=0, logs=["Restart requested (config_onu omcid_restart_process): omcid restarted"],
         logs_absent=["a b;c"]),
    dict(name="i2_capture_label", verb=["omcid_capture", "monitor-omcid_stuck"], gpon=DEFAULT, a2=a2_image(), omcid=True,
         proc_stall=True, spawns=[], rc=0, stdout="/var/run/omci-ng/omcid_stall.txt\n",
         stall=dict(has=["# omcid stall capture: Restart requested (monitor-omcid_stuck)"])),
    # the start record retired with config_onu's restart (TASKS #620): the verb is gone, nothing written; since W855 an unknown
    # verb is a usage error (rc 2, named on stderr) — it exited 0 silently before
    dict(name="omcid_record_retired", verb="omcid_record", gpon=dict(DEFAULT, uni_type="veip"), a2=a2_image(), spawns=[],
         rc=2, no_file="/var/run/omci-ng/omcid_start", same_file=True),
    dict(name="i2_capture_verb", verb=["omcid_capture"], gpon=DEFAULT, a2=a2_image(), omcid=True, proc_stall=True, spawns=[],
         rc=0, stdout="/var/run/omci-ng/omcid_stall.txt\n",
         stall=dict(has=["# omcid stall capture: config_onu omcid_capture"] + STALL_HAS[1:],
                    lacks=STALL_LACKS, trace=True)),
    dict(name="i2_capture_not_running", verb=["omcid_capture"], gpon=DEFAULT, a2=a2_image(), omcid=False, spawns=[], rc=1,
         no_stall=True),
    # ---- TASKS #465 Phase 2 (W762) / #620: a changed serial / PLOAM password. config_onu persists it (W922: the EEPROM image
    #      and the env anchors itself — no `sfp_i2c -g`), probes the driver and asks omcid's reload WITH credentials:
    #      omcid compares the next boot's values with the driver's and sets the differing ones INSIDE its re-registration's
    #      line-off window (omcid_reload.c omcid_cred_plan / omcid_cred_set; every W762 outcome — O7, the state / line
    #      unreadable, not off, not enabled, the set not kept, the forms, the uci fallback — is omcid_test t_rereg_cred's)
    live("live_sn_handover", G_SN, ENV_OLD_SN, drv(pw=PW_NEW), ["sfp_i2c [-i8] [-s] [SYNT12345678]", SNG, RELOAD_CRED],
         omcid=True, drv_after={"40080314": SN_OLD}, logs_absent=["applied live", "SYNT12345678\""]),
    live("live_pw_handover", G_PW, ENV_NEW, drv(sn=SN_NEW), [SNG, RELOAD_CRED], omcid=True, logs_absent=NO_PW_LOG,
         a2=a2_image(creds=(None, None, "NEWPLOAM01"))),
    live("live_both_handover", G_BOTH, ENV_NEW, drv(), [SNG, RELOAD_CRED], omcid=True, logs_absent=NO_PW_LOG,
         a2=a2_sn(b"SYNT" + bytes.fromhex("12345678"), a2_image(creds=(None, None, "NEWPLOAM01")))),   # W922: the view holds both
    # no driver (no /cfg/onu.ioctl.*): the probe only — no credentials (the shipped binary off the unit, the W467 sandbox)
    live("live_no_driver", G_SN, ENV_OLD_SN, {}, ["sfp_i2c [-i8] [-s] [SYNT12345678]", SNG, RELOAD], omcid=True,
         logs_absent=["applied live"]),
    # W922 (TASKS #657 D2 step 2): a failing `sfp_i2c -g` held the credentials back until W922 (its env mirror was what omcid
    # read); no -g runs any more — omcid reads the configured values itself, and the env anchor is written by config_onu
    live("live_g_fails", G_SN, ENV_OLD_SN, dict(drv(pw=PW_NEW), **{"/cfg/argrec-g.rc": b"3"}),
         ["sfp_i2c [-i8] [-s] [SYNT12345678]", SNG, RELOAD_CRED], omcid=True,
         logs_absent=["not applied live"]),
    # omcid not running: nobody applies them live — said once
    live("live_not_running", G_SN, ENV_OLD_SN, drv(pw=PW_NEW), ["sfp_i2c [-i8] [-s] [SYNT12345678]", SNG], omcid=False,
         logs=["GPON serial / PLOAM password not applied live: omcid is not running; the next boot applies them."]),
    # ==== TASKS #621 Step 4 (W798): ONE Save & Apply transaction — persist -> driver knobs -> omcid -> recipe — reconciling
    #      against the targets (no /tmp/config.orig is read: the cases below carry none)
    # the phase order, in the sandbox's recorder: the EEPROM write (persist), the knobs (stubs answer nothing: every knob that
    # reads a target finds none and writes), ONE omcid reload
    dict(name="tx_order", verb="reload", gpon=dict(DEFAULT, vendor_id="TEST"), a2=a2_image(), omcid=True, sbx=True,
         knobs=True, spawns=["sfp_i2c [-i7] [-s] [TEST]"] + KNOBS_DEFAULT + [SNG, RELOAD]),
    # reconcile: every target already holds the wanted value (the driver getters answer it) -> the knobs only READ (onutms is
    # a pure store with no getter: re-applied)
    dict(name="tx_knobs_quiet", verb="reload", gpon=DEFAULT, a2=a2_image(), omcid=True, sbx=True, knobs=True,
         onu={"gtc_watchdog_get.out": "errorcode=0 enable=0 \n", "lanplvcg.out": "errorcode=0 enable=0 vlan=0 \n"},
         files={"/cfg/optic.optic_pin_cfg_get.out": b"errorcode=0 tx_disable_pin=255 tx_fault_pin=255 \n"},
         spawns=["onu [onutms] [ignore_ploam_rx_loss_enable=0]", "onu [gtc_watchdog_get]", "optic [optic_pin_cfg_get]",
                 "onu [lanplvcg] [0]", SNG, RELOAD], logs_absent=["Unignoring rx loss message", "LCT VLAN"]),
    # F5: the LCT MAC filter follows the configuration — the driver's row (lanpmcg) differs from the resolved MAC: rewritten with
    # lct.sh's verb; equal: only read
    dict(name="tx_lct_mac_rewritten", verb="reload", gpon=DEFAULT, a2=a2_image(), omcid=True, sbx=True, knobs=True,
         network="config interface 'lct'\n\toption device 'lct0'\n\toption macaddr '1a:2b:3c:4d:5f:99'\n",
         onu={"lanpmcg.out": 'errorcode=0 pport=0 mac_addr="26 43 60 77 95 13" \n'},
         spawns=KNOBS_DEFAULT[:5] + ["onu [lanpmcg] [0]",
                                     "onu [lan_port_mac_cfg_set] [0] [0x1a] [0x2b] [0x3c] [0x4d] [0x5f] [0x99]"]
         + KNOBS_DEFAULT[5:] + [SNG, RELOAD], logs=["LCT MAC filter (LAN port 0) set to the LCT MAC 1a:2b:3c:4d:5f:99."]),
    dict(name="tx_lct_mac_same", verb="reload", gpon=DEFAULT, a2=a2_image(), omcid=True, sbx=True, knobs=True,
         network="config interface 'lct'\n\toption device 'lct0'\n\toption macaddr '1a:2b:3c:4d:5f:99'\n",
         onu={"lanpmcg.out": 'errorcode=0 pport=0 mac_addr="26 43 60 77 95 153" \n'},
         spawns=KNOBS_DEFAULT[:5] + ["onu [lanpmcg] [0]"] + KNOBS_DEFAULT[5:] + [SNG, RELOAD], logs_absent=["LCT MAC filter"]),
    # W1036 (R2 #3): the LCT port is the device NETIFD uses — with no netifd answering (this harness), netifd's own rule over the
    # configuration: device, else ifname. A restored vendor archive names lct by `ifname` only: its LAN_PORT filter is read back
    # and written (W908 to r671 read network.lct.device only, and such a unit lost its filter at every boot)
    dict(name="tx_lct_mac_ifname_netifd_rule", verb="reload", gpon=DEFAULT, a2=a2_image(), omcid=True, sbx=True, knobs=True,
         network="config interface 'lct'\n\toption ifname 'lct0'\n\toption macaddr '1a:2b:3c:4d:5f:99'\n",
         onu={"lanpmcg.out": 'errorcode=0 pport=0 mac_addr="26 43 60 77 95 13" \n'},
         spawns=KNOBS_DEFAULT[:5] + ["onu [lanpmcg] [0]",
                                     "onu [lan_port_mac_cfg_set] [0] [0x1a] [0x2b] [0x3c] [0x4d] [0x5f] [0x99]"]
         + KNOBS_DEFAULT[5:] + [SNG, RELOAD], logs=["LCT MAC filter (LAN port 0) set to the LCT MAC 1a:2b:3c:4d:5f:99."]),
    # TASKS #605 (W872): mod_onu's discovery power stepping (sn_power_cycling, DEVIATIONS B51) — config_onu's knob, at boot
    # (`config_onu knobs`, onu.sh S24) and in every Save & Apply; only '1' is on, absent / anything else is off and written
    dict(name="snpc_boot_absent", verb="knobs", gpon=DEFAULT, a2=a2_image(), sbx=True,
         files={SNPC: b"1\n"}, spawns=SNPC_BOOT_SPAWNS, files_after={SNPC: b"0\n"},
         logs=["Discovery power stepping off: gpon.onu.sn_power_cycling is 'absent'"]),
    dict(name="snpc_boot_on", verb="knobs", gpon=dict(DEFAULT, sn_power_cycling="1"), a2=a2_image(), sbx=True,
         files={SNPC: b"0\n"}, spawns=SNPC_BOOT_SPAWNS, files_after={SNPC: b"1\n"},
         logs=["Discovery power stepping on (until the OLT assigns an ONU-ID the launch power steps full, -3 dB, -6 dB): "
               "gpon.onu.sn_power_cycling is '1'"]),
    dict(name="snpc_boot_other", verb="knobs", gpon=dict(DEFAULT, sn_power_cycling="yes"), a2=a2_image(), sbx=True,
         files={SNPC: b"1\n"}, spawns=SNPC_BOOT_SPAWNS, files_after={SNPC: b"0\n"},
         logs=["Discovery power stepping off: gpon.onu.sn_power_cycling is 'yes'"]),
    dict(name="snpc_boot_noparam", verb="knobs", gpon=dict(DEFAULT, sn_power_cycling="1"), a2=a2_image(), sbx=True,
         spawns=SNPC_BOOT_SPAWNS, files_after={SNPC: None},
         logs=["Discovery power stepping: " + SNPC + " absent (mod_onu not loaded, or a driver without this setting); "
               "left alone"]),
    # a Save & Apply reconciles: the parameter already holds the wanted value -> neither written nor logged
    dict(name="snpc_reload_same", verb="reload", gpon=dict(DEFAULT, sn_power_cycling="1"), a2=a2_image(), omcid=True, sbx=True,
         knobs=True, files={SNPC: b"1\n"}, spawns=KNOBS_DEFAULT + [SNG, RELOAD], files_after={SNPC: b"1\n"},
         logs_absent=["Discovery power stepping"]),
    dict(name="snpc_reload_on", verb="reload", gpon=dict(DEFAULT, sn_power_cycling="1"), a2=a2_image(), omcid=True, sbx=True,
         knobs=True, files={SNPC: b"0\n"}, spawns=KNOBS_DEFAULT + [SNG, RELOAD], files_after={SNPC: b"1\n"},
         logs=["Discovery power stepping on"]),
    dict(name="snpc_reload_off", verb="reload", gpon=DEFAULT, a2=a2_image(), omcid=True, sbx=True,
         knobs=True, files={SNPC: b"Y\n"}, spawns=KNOBS_DEFAULT + [SNG, RELOAD], files_after={SNPC: b"0\n"},
         logs=["Discovery power stepping off: gpon.onu.sn_power_cycling is 'absent'"]),
    # W1154: mod_onu's host path limit (host_shaper, DEVIATIONS B54): only '1' limits, at host_shaper_rate (kbit/s, x 125 = the
    # driver's bytes/s) / host_shaper_burst (bytes), an absent or refused value 7.5.1's 512 kbit/s / 2048 bytes; absent / anything
    # else = "off" (no limit), and off is written
    dict(name="hshp_boot_absent", verb="knobs", gpon=DEFAULT, a2=a2_image(), sbx=True,
         files={HSHP: b"64000,2048\n"}, spawns=SNPC_BOOT_SPAWNS, files_after={HSHP: b"off\n"},
         logs=["Host path limit off (what the OLT sends the module's own IP host is not limited): "
               "gpon.onu.host_shaper is 'absent'"]),
    dict(name="hshp_boot_on_default", verb="knobs", gpon=dict(DEFAULT, host_shaper="1"), a2=a2_image(), sbx=True,
         files={HSHP: b"off\n"}, spawns=SNPC_BOOT_SPAWNS, files_after={HSHP: b"64000,2048\n"},
         logs=["Host path limit on, 512 kbit/s, burst 2048 bytes: gpon.onu.host_shaper is '1'"]),
    dict(name="hshp_boot_on_values", verb="knobs",
         gpon=dict(DEFAULT, host_shaper="1", host_shaper_rate="100000", host_shaper_burst="20000"), a2=a2_image(), sbx=True,
         files={HSHP: b"off\n"}, spawns=SNPC_BOOT_SPAWNS, files_after={HSHP: b"12500000,20000\n"},
         logs=["Host path limit on, 100000 kbit/s, burst 20000 bytes: gpon.onu.host_shaper is '1'"]),
    dict(name="hshp_boot_max", verb="knobs",
         gpon=dict(DEFAULT, host_shaper="1", host_shaper_rate="2500000", host_shaper_burst="16777215"), a2=a2_image(), sbx=True,
         files={HSHP: b"off\n"}, spawns=SNPC_BOOT_SPAWNS, files_after={HSHP: b"312500000,16777215\n"},
         logs=["Host path limit on, 2500000 kbit/s, burst 16777215 bytes"]),
    dict(name="hshp_boot_refused", verb="knobs",
         gpon=dict(DEFAULT, host_shaper="1", host_shaper_rate="19", host_shaper_burst="16777216"), a2=a2_image(), sbx=True,
         files={HSHP: b"off\n"}, spawns=SNPC_BOOT_SPAWNS, files_after={HSHP: b"64000,2048\n"},
         logs=["Host path limit: gpon.onu.host_shaper_rate: ", "; 512 kbit/s is used instead",
               "Host path limit: gpon.onu.host_shaper_burst: ", "; 2048 bytes is used instead",
               "Host path limit on, 512 kbit/s, burst 2048 bytes"]),
    dict(name="hshp_boot_other", verb="knobs", gpon=dict(DEFAULT, host_shaper="yes", host_shaper_rate="1000"), a2=a2_image(),
         sbx=True, files={HSHP: b"125000,2048\n"}, spawns=SNPC_BOOT_SPAWNS, files_after={HSHP: b"off\n"},
         logs=["Host path limit off (what the OLT sends the module's own IP host is not limited): "
               "gpon.onu.host_shaper is 'yes'"]),
    dict(name="hshp_boot_noparam", verb="knobs", gpon=dict(DEFAULT, host_shaper="1"), a2=a2_image(), sbx=True,
         spawns=SNPC_BOOT_SPAWNS, files_after={HSHP: None},
         logs=["Host path limit: " + HSHP + " absent (mod_onu not loaded, or a driver without this setting); left alone"]),
    # a Save & Apply reconciles: the parameter already holds the wanted value -> neither written nor logged
    dict(name="hshp_reload_same", verb="reload", gpon=DEFAULT, a2=a2_image(), omcid=True, sbx=True,
         knobs=True, files={HSHP: b"off\n"}, spawns=KNOBS_DEFAULT + [SNG, RELOAD], files_after={HSHP: b"off\n"},
         logs_absent=["Host path limit"]),
    dict(name="hshp_reload_on", verb="reload", gpon=dict(DEFAULT, host_shaper="1", host_shaper_rate="8000"), a2=a2_image(),
         omcid=True, sbx=True, knobs=True, files={HSHP: b"off\n"}, spawns=KNOBS_DEFAULT + [SNG, RELOAD],
         files_after={HSHP: b"1000000,2048\n"}, logs=["Host path limit on, 8000 kbit/s, burst 2048 bytes"]),
    dict(name="hshp_reload_off", verb="reload", gpon=DEFAULT, a2=a2_image(), omcid=True, sbx=True,
         knobs=True, files={HSHP: b"64000,2048\n"}, spawns=KNOBS_DEFAULT + [SNG, RELOAD], files_after={HSHP: b"off\n"},
         logs=["Host path limit off (what the OLT sends the module's own IP host is not limited): "
               "gpon.onu.host_shaper is 'absent'"]),
    # F6: the LCT VLAN at boot (lct.sh's `config_onu lct_vlan`): the driver's lanplvcg vs network.lct.vlan / vlan_id
    dict(name="tx_lct_vlan_verb", verb="lct_vlan", gpon=DEFAULT, a2=a2_image(), sbx=True,
         network="config interface 'lct'\n\toption device 'lct0'\n\toption vlan '1'\n\toption vlan_id '7'\n",
         onu={"lanplvcg.out": "errorcode=0 enable=0 vlan=0 \n"},
         spawns=["onu [lanplvcg] [0]", "onu [lanplvcs] [0] [1] [7]"], logs=["Setting LCT VLAN: 7."]),
    # F9: the LOS pin BY NAME (`los` the second section: the old positional @pin[2] read missed it)
    dict(name="tx_pins_by_name", verb=["pins", "tx", "los"], gpon=dict(DEFAULT, disable_rx_los_status="1"), a2=a2_image(),
         sbx=True,
         files={"/etc/config/sfp_pins": b"config pin\n\toption name 'tx_disable'\n\toption pin '9'\n\n"
                                         b"config pin\n\toption name 'los'\n\toption pin '7'\n"},
         onu={"onu_los_pin_cfg_get.out": "errorcode=0 pin=7 \n"},
         spawns=["optic [optic_pin_cfg_set] [9] [255]", "onu [onu_los_pin_cfg_get]", "onu [onu_los_pin_cfg_set] [-1]"],
         logs=["[pin_cfg]: Disabling rx_los status ..."]),
    # credentials: a CLEAR only when the user REMOVED a credential (the intent record says it was set): with no record, an
    # absent ploam_password is also a unit whose ISP password lives only in the EEPROM / env (W523 class) — nothing is cleared
    dict(name="tx_cred_absent_no_record_kept", verb="reload", gpon=DEFAULT,
         a2=a2_image(creds=(None, None, "ISPPLOAM01")), envx=["nPassword=" + toks(b"ISPPLOAM01")], omcid=True,
         spawns=[RELOAD], env_creds_same=True),
    dict(name="tx_cred_removed_cleared", verb="reload", gpon=DEFAULT, a2=a2_image(creds=(None, None, "OLDPLOAM01")),
         envx=["nPassword=" + toks(b"OLDPLOAM01")], omcid=True,
         files={"/var/run/omci-ng/config_onu.intent": b"gpon.onu.nSerial=unset\ngpon.onu.omci_loid=unset\n"
                                                      b"gpon.onu.omci_lpwd=unset\ngpon.onu.ploam_password=set\n"},
         spawns=["sfp_i2c [-i11] [-s] []", RELOAD], logs=["Clearing Ploam Password."]),
    dict(name="tx_loid_removed_cleared", verb="reload", gpon=DEFAULT, a2=a2_image(creds=("OLDLOID001", None, None)),
         envx=["omci_loid=OLDLOID001"], omcid=True,
         files={"/var/run/omci-ng/config_onu.intent": b"gpon.onu.omci_loid=set\n"},
         spawns=["sfp_i2c [-i9] [-s] []", RELOAD], logs=["Clearing LOID."]),
    # the shared A2[191..226]: a changed PLOAM password on a LOID + password unit is that write alone; a changed LOID rewrites
    # the PLOAM password after it (the image `init` leaves), the LOID password untouched (not configured)
    dict(name="tx_pw_change_alone", verb="reload", gpon=dict(DEFAULT, omci_loid="SYNTLOID01", ploam_password="NEWPLOAM02"),
         a2=a2_image(creds=("SYNTLOID01", None, "SYNTPLOAM1")), omcid=True,
         spawns=["sfp_i2c [-i11] [-s] [NEWPLOAM02]", RELOAD]),
    dict(name="tx_loid_change_then_pw", verb="reload", gpon=dict(DEFAULT, omci_loid="NEWLOID00234", ploam_password="SYNTPLOAM1"),
         a2=a2_image(creds=("SYNTLOID01", None, "SYNTPLOAM1")), omcid=True,
         spawns=["sfp_i2c [-i9] [-s] [NEWLOID00234]", "sfp_i2c [-i11] [-s] [SYNTPLOAM1]", RELOAD]),
    dict(name="tx_loid_change_hidden_by_pw", verb="reload",
         gpon=dict(DEFAULT, omci_loid="NEWLOID002", ploam_password="SYNTPLOAM1"),
         a2=a2_image(creds=("SYNTLOID01", None, "SYNTPLOAM1")), omcid=True, spawns=[RELOAD]),
    # Reboot Once is an action: the pair this boot last acted on (the intent record) equal -> no second reboot
    dict(name="tx_reboot_once_not_again", verb="reload", gpon=dict(DEFAULT, rebootdirect="1", rebootwait="60"), a2=a2_image(),
         omcid=True, files={"/var/run/omci-ng/config_onu.intent": (
             "gpon.onu.rebootdirect=v:%08x:1\ngpon.onu.rebootwait=v:%08x:2\n"
             % (zlib.crc32(b"1"), zlib.crc32(b"60"))).encode()},
         spawns=[RELOAD], logs_absent=["Reboot enabled"]),
    # TASKS #672 (W975): no phase 4 any more — the VLAN recipe request (`ubus call omcid recipe.request`) went with the recipe
    # executor; a reload with the old switch still set asks omcid for its reload alone (no recipe line: the filter below that
    # took it out of every other case went too, so a recipe request anywhere fails that case's spawns)
    dict(name="tx_no_recipe_request", verb="reload", gpon=DEFAULT, a2=a2_image(), omcid=True, sbx=True,
         spawns=[SNG, RELOAD], logs_absent=["VLAN rules"]),
    # the LCT address into the env only on a boot that took it from the env (`ip=`): a RAM boot's volatile configuration is
    # not the next boot's
    # #418 under the transaction: the LCT address reaches the env when the USER changed it since the last init / reload (the
    # intent record — the env is every slot's `ip=`, not this boot's configuration: a RAM boot's generated default or a slot
    # booted without addip must not be persisted by an unrelated Save); a configuration that merely differs from the env, or
    # no record at all, writes nothing
    dict(name="tx_lct_addr_changed", verb="reload", gpon=DEFAULT, a2=a2_image(), omcid=True,
         network="config interface 'lct'\n\toption device 'lct0'\n\toption ipaddr '192.168.1.77'\n\toption netmask '255.255.255.0'\n"
                 "\toption gateway '192.168.2.0'\n",
         files={"/var/run/omci-ng/config_onu.intent": b"network.lct.ipaddr=v:%08x:12\nnetwork.lct.netmask=v:%08x:13\n"
                                                      b"network.lct.gateway=v:%08x:11\n"
                                                      % (zlib.crc32(b"192.168.1.10"), zlib.crc32(b"255.255.255.0"),
                                                         zlib.crc32(b"192.168.2.0"))},
         # W861: the configured (and the env's) gateway 192.168.2.0 is no host of the new subnet: removed in the same write
         spawns=[RELOAD], env_after={"ipaddr": "192.168.1.77", "gatewayip": None},
         logs=["Setting IP Address: 192.168.1.77.",
               "Gateway IP Address 192.168.2.0 not used: it is outside the LCT subnet.", "Removing Gateway IP Address."]),
    dict(name="tx_lct_addr_unchanged_kept", verb="reload", gpon=DEFAULT, a2=a2_image(), omcid=True,
         network="config interface 'lct'\n\toption device 'lct0'\n\toption ipaddr '192.168.1.77'\n\toption netmask '255.255.255.0'\n"
                 "\toption gateway '192.168.2.0'\n",
         files={"/var/run/omci-ng/config_onu.intent": b"network.lct.ipaddr=v:%08x:12\nnetwork.lct.netmask=v:%08x:13\n"
                                                      b"network.lct.gateway=v:%08x:11\n"
                                                      % (zlib.crc32(b"192.168.1.77"), zlib.crc32(b"255.255.255.0"),
                                                         zlib.crc32(b"192.168.2.0"))},
         # W1036 (R5 #1): network.lct is the ONE source — the env follows it at every apply, not only after a change (until
         # W1036 these two cases pinned "unchanged / no record = the env's .10 kept", the address "Start this one" moved to)
         spawns=[RELOAD], env_after={"ipaddr": "192.168.1.77", "gatewayip": None},
         logs=["Setting IP Address: 192.168.1.77.", "Gateway IP Address 192.168.2.0 not used: it is outside the LCT subnet."]),
    # the env already equal to network.lct: nothing is written (apply_lct_net writes only what differs)
    dict(name="tx_lct_addr_equal_nowrite", verb="reload", gpon=DEFAULT, a2=a2_image(), omcid=True,
         network="config interface 'lct'\n\toption device 'lct0'\n\toption ipaddr '192.168.1.77'\n\toption netmask '255.255.255.0'\n",
         envx=["ipaddr=192.168.1.77", "netmask=255.255.255.0", "gatewayip="],
         spawns=[RELOAD], env_after={"ipaddr": "192.168.1.77", "netmask": "255.255.255.0", "gatewayip": None},
         logs_absent=["Setting IP Address", "Setting Netmask", "Gateway IP Address"]),
    dict(name="tx_lct_addr_no_record", verb="reload", gpon=DEFAULT, a2=a2_image(), omcid=True, no_intent=True,
         network="config interface 'lct'\n\toption device 'lct0'\n\toption ipaddr '192.168.1.77'\n\toption netmask '255.255.255.0'\n"
                 "\toption gateway '192.168.2.0'\n",
         spawns=[RELOAD], env_after={"ipaddr": "192.168.1.77", "gatewayip": None}, logs=["Setting IP Address: 192.168.1.77."]),
    # the version anchors (TASKS #559) follow a USER change (the intent record), never "the configured value differs from the
    # env": a unit whose env has no nOntVersion keeps it absent through an unrelated Save (W798: the reconcile-against-env first
    # cut wrote the shipped default there — cred_test ploam_invalid_nowrite); a change since the last init / reload anchors;
    # no record = no evidence of a change = nothing written
    dict(name="tx_anchor_default_not_pinned", verb="reload", gpon=DEFAULT, a2=a2_image(), omcid=True, spawns=[RELOAD],
         env_after={"nOntVersion": None, "nOmcidVersion": None}, logs_absent=["Anchoring"]),
    dict(name="tx_anchor_user_change", verb="reload", gpon=dict(DEFAULT, ont_version="NEWVER"), orig=DEFAULT, a2=a2_image(),
         omcid=True, spawns=[RELOAD], env_after={"nOntVersion": "NEWVER"}, logs=["Anchoring ONT version in the U-Boot environment"]),
    dict(name="tx_anchor_no_record", verb="reload", gpon=dict(DEFAULT, ont_version="NEWVER"), no_intent=True, a2=a2_image(),
         omcid=True, spawns=[RELOAD], env_after={"nOntVersion": None}, logs_absent=["Anchoring"]),
    # ==== TASKS #604 (W779 §5.1): the management-VLAN netifd reconciler (apply_mgmt_vlan). gpon.onu.mgmt_vlan is the
    #      single source of truth; network.mgmt is a projection reconciled on every reload and at boot. Synthetic only.
    # a valid VID, no network.mgmt yet -> created (device @host, proto dhcp, firewall zone wan); then the self-heal:
    # delete the section and rerun -> recreated identically
    dict(name="mgmt_create_and_selfheal", verb="reload", gpon=dict(DEFAULT, mgmt_vlan="100"), orig=DEFAULT,
         a2=a2_image(), omcid=False, spawns=[], network=NET_BASE,
         network_after={"__section__": "present", "device": "@host", "proto": "dhcp", "zone": None},
         heal_delete=True, wan_after=["host", "host6", "mgmt"],
         logs=["Management VLAN 100: created interface mgmt (device @host, proto dhcp, firewall zone wan)",
               "Firewall zones: zone wan lists mgmt."]),
    # created at BOOT (verb init) when mgmt_vlan is already set but network.mgmt is absent (a preset profile / lost iface)
    dict(name="mgmt_create_at_boot", verb="init", gpon=dict(DEFAULT, mgmt_vlan="200"), a2=a2_image(), spawns=[],
         network=NET_BASE, network_after={"__section__": "present", "device": "@host", "proto": "dhcp", "zone": None},
         wan_after=["host", "host6", "mgmt"], logs=["Management VLAN 200: created interface mgmt"]),
    # EXISTS and already correct -> no change, no log (idempotent: the reconcile writes nothing -> fires no netifd reload)
    dict(name="mgmt_noop_when_correct", verb="reload", gpon=dict(DEFAULT, mgmt_vlan="100"), orig=DEFAULT,
         a2=a2_image(), omcid=False, spawns=[], network=NET_BASE + MGMT(), firewall=FW(wan=("host", "host6", "mgmt")),
         network_after={"__section__": "present", "device": "@host", "proto": "dhcp", "zone": None},
         wan_after=["host", "host6", "mgmt"], logs_absent=["created interface mgmt", "repaired interface mgmt", "Firewall zones"]),
    # EXISTS with the WRONG device and a user-chosen static proto -> device fixed to @host, zone ensured, proto KEPT
    dict(name="mgmt_fix_device_keep_proto", verb="reload", gpon=dict(DEFAULT, mgmt_vlan="100"), orig=DEFAULT,
         a2=a2_image(), omcid=False, spawns=[], network=NET_BASE + MGMT(device="host", proto="static", zone="wan"),
         network_after={"__section__": "present", "device": "@host", "proto": "static", "zone": None},
         logs=["Management VLAN 100: repaired interface mgmt (device @host); its addressing (proto) was left as configured."]),
    # EXISTS, correct device, not in the wan zone's list -> listed there (W1005), proto untouched
    dict(name="mgmt_fix_zone_keep_proto", verb="reload", gpon=dict(DEFAULT, mgmt_vlan="100"), orig=DEFAULT,
         a2=a2_image(), omcid=False, spawns=[], network=NET_BASE + MGMT(device="@host", proto="static", zone=None),
         network_after={"__section__": "present", "device": "@host", "proto": "static", "zone": None},
         wan_after=["host", "host6", "mgmt"], logs=["Firewall zones: zone wan lists mgmt."]),
    # W1005: an older image's interface-side `option zone 'wan'` on mgmt -> deleted, mgmt listed in zone wan instead
    dict(name="mgmt_legacy_zone_option", verb="reload", gpon=dict(DEFAULT, mgmt_vlan="100"), orig=DEFAULT,
         a2=a2_image(), omcid=False, spawns=[], network=NET_BASE + MGMT(zone="wan"),
         network_after={"__section__": "present", "device": "@host", "proto": "dhcp", "zone": None},
         wan_after=["host", "host6", "mgmt"],
         logs=["Firewall zones: zone wan lists mgmt. interface mgmt no longer names its zone itself (was 'wan')."]),
    # W1005: the owner moved mgmt into a zone of their own -> left there (not re-added to wan), no log
    dict(name="mgmt_owner_zone_kept", verb="reload", gpon=dict(DEFAULT, mgmt_vlan="100"), orig=DEFAULT,
         a2=a2_image(), omcid=False, spawns=[], network=NET_BASE + MGMT(),
         firewall=FW(extra="\nconfig zone\n\toption name 'opsmgmt'\n\tlist network 'mgmt'\n\toption input 'REJECT'\n"),
         network_after={"__section__": "present", "device": "@host", "proto": "dhcp", "zone": None},
         wan_after=["host", "host6"], logs_absent=["Firewall zones"]),
    # W1005: mgmt cleared while the wan zone lists it -> the interface AND its list entry go
    dict(name="mgmt_clear_drops_list_entry", verb="reload", gpon=DEFAULT, orig=dict(DEFAULT, mgmt_vlan="100"),
         a2=a2_image(), omcid=False, spawns=[], network=NET_BASE + MGMT(), firewall=FW(wan=("host", "host6", "mgmt")),
         network_after={"__section__": "absent"}, wan_after=["host", "host6"],
         logs=["Management VLAN cleared: removed interface mgmt", "Firewall zones: zone wan no longer lists mgmt (no such interface)."]),
    # W1005: no firewall package -> mgmt still created, nothing else touched (no interface-side zone either)
    dict(name="mgmt_no_firewall_package", verb="reload", gpon=dict(DEFAULT, mgmt_vlan="100"), orig=DEFAULT,
         a2=a2_image(), omcid=False, spawns=[], network=NET_BASE, firewall=None,
         network_after={"__section__": "present", "device": "@host", "proto": "dhcp", "zone": None},
         logs=["Management VLAN 100: created interface mgmt"], logs_absent=["Firewall zones"]),
    # mgmt_vlan cleared while network.mgmt exists -> removed (idempotent)
    dict(name="mgmt_clear_removes", verb="reload", gpon=DEFAULT, orig=dict(DEFAULT, mgmt_vlan="100"),
         a2=a2_image(), omcid=False, spawns=[], network=NET_BASE + MGMT(),
         network_after={"__section__": "absent"},
         logs=["Management VLAN cleared: removed interface mgmt (and its wan firewall membership)."]),
    # mgmt_vlan unset and no network.mgmt -> nothing happens (no churn when the feature is unused)
    dict(name="mgmt_unset_noop", verb="reload", gpon=DEFAULT, orig=DEFAULT, a2=a2_image(), omcid=False, spawns=[],
         network=NET_BASE, network_after={"__section__": "absent"}, wan_after=["host", "host6"],
         logs_absent=["interface mgmt", "Management VLAN", "Firewall zones"]),
    # an invalid VID while network.mgmt exists -> left UNCHANGED, the reason logged (never a broken interface)
    dict(name="mgmt_invalid_vid_untouched", verb="reload", gpon=dict(DEFAULT, mgmt_vlan="5000"), orig=DEFAULT,
         a2=a2_image(), omcid=False, spawns=[], network=NET_BASE + MGMT(device="@host", proto="static", zone="wan"),
         network_after={"__section__": "present", "device": "@host", "proto": "static", "zone": "wan"},
         logs=["Management VLAN not applied: \"5000\" is not a VLAN ID (1-4094); interface mgmt left unchanged."]),
    # a non-numeric VID -> same: untouched, reason logged
    dict(name="mgmt_nonnumeric_vid", verb="reload", gpon=dict(DEFAULT, mgmt_vlan="abc"), orig=DEFAULT,
         a2=a2_image(), omcid=False, spawns=[], network=NET_BASE,
         network_after={"__section__": "absent"},
         logs=["Management VLAN not applied: \"abc\" is not a VLAN ID (1-4094)"]),
    # boundary: VID 4094 is valid, 4095 is not
    dict(name="mgmt_vid_4094_ok", verb="reload", gpon=dict(DEFAULT, mgmt_vlan="4094"), orig=DEFAULT,
         a2=a2_image(), omcid=False, spawns=[], network=NET_BASE,
         network_after={"__section__": "present", "device": "@host", "proto": "dhcp", "zone": None},
         logs=["Management VLAN 4094: created interface mgmt"]),
]


class Syslog:
    """a datagram listener bound at <root>/dev/log by a RELATIVE name (sun_path is 108 bytes)"""
    def __init__(self, devdir):
        with _CWD_LOCK:
            cwd = os.getcwd()
            os.chdir(devdir)
            try:
                self.s = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)
                self.s.bind("log")
            finally:
                os.chdir(cwd)
        self.s.settimeout(0.2)
        self.lines, self.stop = [], False
        self.t = threading.Thread(target=self.run, daemon=True)
        self.t.start()

    def run(self):
        while not self.stop:
            try:
                self.lines.append(self.s.recv(4096).decode("latin-1").rstrip("\0"))
            except socket.timeout:
                pass
            except OSError:
                return

    def close(self):
        time.sleep(0.3)
        self.stop = True
        self.t.join(2)
        self.s.close()


def build_root(R, c, a, mkenv):
    if os.path.lexists(R):
        shutil.rmtree(R)
    for d in ("etc/config", "etc/init.d", "etc/mibs", "dev", "proc", "tmp", "var/lock", "var/run", "cfg",
              "usr/sbin", "usr/libexec/omci-ng"):
        os.makedirs(os.path.join(R, d))
    shutil.copy(a.sbx if c.get("sbx") else a.bin, os.path.join(R, "usr/sbin/config_onu"))
    shutil.copy(a.argrec, os.path.join(R, "usr/sbin/sfp_i2c"))
    os.makedirs(os.path.join(R, "bin"))
    shutil.copy(a.argrec, os.path.join(R, "bin/ubus"))           # TASKS #620: `ubus call omcid …`
    shutil.copy(a.omcidstub, os.path.join(R, "etc/init.d/omcid.sh"))
    for p in ("usr/sbin/config_onu", "usr/sbin/sfp_i2c", "bin/ubus", "etc/init.d/omcid.sh"):
        os.chmod(os.path.join(R, p), 0o755)
    open(os.path.join(R, "dev/null"), "w").close()               # the bind target
    open(os.path.join(R, "proc/mtd"), "w").write(
        'dev:    size   erasesize  name\nmtd0: 00040000 00010000 "uboot"\nmtd1: 00080000 00010000 "uboot_env"\n')
    if c.get("omcid"):
        os.makedirs(os.path.join(R, "proc/7777"))
        os.symlink(OMCID, os.path.join(R, "proc/7777/exe"))
        if c.get("proc_stall"):
            stall_proc(R)
    os.makedirs(os.path.join(R, "proc/42"))                      # a non-omcid process
    os.symlink("/bin/busybox", os.path.join(R, "proc/42/exe"))
    if c["gpon"] is not None:                                    # None (#574): no /etc/config/gpon at all
        open(os.path.join(R, "etc/config/gpon"), "w").write(uci_file(c["gpon"]) + c.get("extra", ""))
    if "network" in c:                                           # TASKS #604: /etc/config/network for the mgmt reconciler
        open(os.path.join(R, "etc/config/network"), "w").write(c["network"])
        if c.get("firewall", FW_BASE) is not None:               # W1005: the zones' network lists (None: no firewall package)
            open(os.path.join(R, "etc/config/firewall"), "w").write(c.get("firewall", FW_BASE))
    if "orig" in c:
        open(os.path.join(R, "tmp/config.orig"), "w").write(uci_show(c["orig"]))
    envargs = list(c.get("envx", []))
    if c.get("a2") is not None:
        envargs.append("sfp_a2_info=" + sfp_encode("sfp_a2_info", c["a2"]))
    subprocess.run([sys.executable, mkenv, os.path.join(R, "dev/envfile")] + envargs, check=True)
    envdev = "/dev/envfile" if c.get("env") != "missing" else "/dev/no_such_env"
    open(os.path.join(R, "etc/fw_env.config"), "w").write("%s 0x0 0x10000 0x10000\n%s 0x40000 0x10000 0x10000\n"
                                                           % (envdev, envdev))
    for p, data in c.get("files", {}).items():
        os.makedirs(os.path.dirname(os.path.join(R, p.lstrip("/"))), exist_ok=True)
        open(os.path.join(R, p.lstrip("/")), "wb").write(data)
    write_intent_anchors(R, c.get("orig", c.get("gpon")) if c.get("verb") == "reload" and not c.get("no_intent") else None)
    now = int(time.clock_gettime(time.CLOCK_MONOTONIC))          # qemu-user passes CLOCK_MONOTONIC to the host
    if c.get("omcid") or c.get("omcid_doc"):                    # TASKS #620: omcid's status document (STATUS_SCHEMA §24)
        os.makedirs(os.path.join(R, "var/run/omci-ng"), exist_ok=True)
        open(os.path.join(R, "var/run/omci-ng/omcid.json"), "w").write(omcid_doc(c, now))
    if "reset_ago" in c:
        open(os.path.join(R, "tmp/last_mib_reset"), "w").write("%d\n" % (now - c["reset_ago"]))
    if "stub_mode" in c:
        open(os.path.join(R, "cfg/omcid_stub.mode"), "w").write(c["stub_mode"])
    for name, text in c.get("onu", {}).items():                # the sandbox FIO_ONU_CLI answers
        open(os.path.join(R, "cfg/onu." + name), "w").write(text)


# TASKS #583 (W740): a synthetic /proc/7777 for the stall capture (co_stall_sys.c reads it as it would the kernel's):
# two threads (one blocked in a futex with a user stack, one running), the maps, descriptors, a sparse `mem` whose bytes
# at the blocked thread's sp hold two DATA words (0x12345678, 0xdeadbeef: never to be written out) between two CODE
# addresses (omcid text, lib_hook.so text), and a fake recording ring


def stall_proc(R):
    P = os.path.join(R, "proc/7777")
    open(os.path.join(P, "cmdline"), "wb").write(b"/usr/sbin/omcid\0-d\0003\0")
    open(os.path.join(P, "maps"), "w").write(
        "00400000-00493000 r-xp 00000000 1f:04 812        /usr/sbin/omcid\n"
        "004a2000-004a8000 rw-p 00092000 1f:04 812        /usr/sbin/omcid\n"
        "77d24000-77d2c000 r-xp 00003000 00:10 18611      /opt/lantiq/lib/lib_hook.so\n"
        "7fc4e000-7fc6f000 rw-p 00000000 00:00 0          [stack]\n")
    for tid, comm, stat, sysc, wchan in (
            ("7777", "omcid", "S 1 7777 7777 0 -1 4194624 300 0 0 0 125 37 0 0 -41 -5 10 0 1500 9000000 600 4294967295 "
             "4194304 4800000 2147480000 0 0 0 0 0 0 0 0 0 -1 0 40 1 0 0 0", "4238 0x77c51a10 0x80 0x2 0x0 0x0 0x0 0x7fc6e9d0 "
             "0x77d24f00", "futex_wait_queue"),
            ("7778", "tPipe_0", "R 1 7777 7777 0 -1 4194624 30 0 0 0 9 2 0 0 15 -5 10 0 1500 9000000 600 4294967295 "
             "4194304 4800000 2147480000 0 0 0 0 0 0 0 0 0 -1 1 0 0 0 0 0", "running", "0")):
        T = os.path.join(P, "task", tid)
        os.makedirs(T)
        open(os.path.join(T, "comm"), "w").write(comm + "\n")
        open(os.path.join(T, "stat"), "w").write("%s (%s) %s\n" % (tid, comm, stat))
        open(os.path.join(T, "syscall"), "w").write(sysc + "\n")
        open(os.path.join(T, "wchan"), "w").write(wchan)
        open(os.path.join(T, "status"), "w").write("Name:\t%s\nSigPnd:\t0000000000000000\nShdPnd:\t0000000000004000\n"
                                                   "SigBlk:\t0000000000004000\nCpus_allowed_list:\t0\n"
                                                   "voluntary_ctxt_switches:\t445\nnonvoluntary_ctxt_switches:\t0\n" % comm)
        if tid == "7777":
            open(os.path.join(T, "stack"), "w").write("[<0>] futex_wait_queue+0x6c/0xa0\n[<0>] __futex_wait+0x90/0x13c\n")
    os.makedirs(os.path.join(P, "fd"))
    os.symlink("/dev/null", os.path.join(P, "fd/0"))
    os.symlink("socket:[123]", os.path.join(P, "fd/3"))
    with open(os.path.join(P, "mem"), "wb") as f:              # sparse: only the bytes at sp are written
        f.seek(0x7fc6e9d0)
        f.write(struct.pack(">4I", 0x12345678, 0x00400100, 0xDEADBEEF, 0x77D24ABC))
    os.makedirs(os.path.join(R, "var/run/omci-ng"), exist_ok=True)
    open(os.path.join(R, "var/run/omci-ng/omci.log"), "wb").write(STALL_RING)   # omcid's log (TASKS #632 N2.6)



def run_verb(R, verb):
    args = verb if isinstance(verb, list) else [verb]
    return run_root(R, ["/usr/sbin/config_onu"] + args)


def omcid_doc(c, now):
    """omcid's /var/run/omci-ng/omcid.json as omcid_cfg_render writes it (the parts config_onu reads: the envelope's pid, the
    reload interface, the re-registrations). omcid_doc: "new" (default) · "stale" (a previous process's pid). (W908: "old", an
    omcid without the reload interface, went with config_onu's branches for it — D1, #658)"""
    kind = c.get("omcid_doc", "new")
    pid = 1234 if kind == "stale" else 7777
    sec = '{"version":1,"config":"uci","identity":{"cp_hw_ver_sync":false}'
    last = "null"
    if "doc_last_ago" in c:
        last = '{"mono_s":%d,"by":"config_onu","reasons":["uni_type"],"ms":812,"result":"ok","line":"cycled",' \
               '"credentials":null}' % (now - c["doc_last_ago"])
    sec += (',"interface":{"reload":1,"ubus":true},"start":{"kind":"boot","line_cycled":false},'
            '"reregistrations":{"count":%d,"active":%s,"last":%s},"last_reload":null'
            % (1 if "doc_last_ago" in c else 0, "true" if c.get("doc_active") else "false", last))
    if "cycle_reset_ago" in c:                  # TASKS #632 N2.3: omcid's recipe triggers (pol_trig_json's shape, the reset)
        ago = c["cycle_reset_ago"]
        sec += (',"session":{"ploam_state":5,"ploam_prev":4,"since_mono_ms":1},"recipe_cycle":{"resets":1,"resets_extended":0,'
                '"last_reset_mono_ms":%s,"olt_identified":false,"olts":0}' % ("null" if ago is None else (now - ago) * 1000 + 250))
    sec += "}"
    return ('{"schema":"omci-ng/1","tool":"omcid","version":"omci-utils-ng omcid 1","pid":%d,"omcid":%s,"uptime_s":5,'
            '"updated_s":%d}\n' % (pid, sec, now))


# W1036 (R2 #3): the LCT device is asked of netifd (co_knobs.c co_lct_device) wherever the LCT MAC is resolved — a READ, in
# almost every reload; left out of the spawns compared here (diffrun.sh lct_mac_netifd / reload_lct_ifname pin it and its use)
NETIFD_Q = "ubus [-t] [5] [call] [network.interface.lct] [status]"


def stub_lines(R):
    """the spawn log; a sandbox FIO_ONU_CLI line loses its leading time stamp, and a run of `onu [onuleg]` (the restart's
    250 ms poll) is one line; netifd's LCT status query (NETIFD_Q) is dropped"""
    p = os.path.join(R, "cfg/stub.log")
    out = []
    for ln in (open(p, encoding="latin-1").read().splitlines() if os.path.exists(p) else []):
        ln = re.sub(r"^\d+ ((?:onu|optic) \[)", r"\1", ln)
        if ln == NETIFD_Q:
            continue
        if not (ln == "onu [onuleg]" and out and out[-1] == ln):
            out.append(ln)
    return out


def one(c, a, mkenv, R):
    build_root(R, c, a, mkenv)
    gp = os.path.join(R, "etc/config/gpon")
    before = open(gp, "rb").read() if os.path.exists(gp) else None
    env_before = open(os.path.join(R, "dev/envfile"), "rb").read()
    cred_before = env_vars(os.path.join(R, "dev/envfile"))
    log = Syslog(os.path.join(R, "dev"))
    lk = None
    if c.get("lock_sh"):                               # #493: another reader holds the file (a commit cannot lock it)
        lk = open(os.path.join(R, "etc/config/gpon"), "rb")
        fcntl.flock(lk, fcntl.LOCK_SH)
    try:
        p = run_verb(R, c["verb"])
        if c.get("settle_spawn"):                      # TASKS #622: a DETACHED worker (omcid_restart_later) outlives the verb:
            t_end = time.time() + c["settle_spawn"][1]  # wait (bounded) for its spawn before the logs and spawns are read
            while time.time() < t_end and not any(c["settle_spawn"][0] in ln for ln in stub_lines(R)):
                time.sleep(0.2)
            time.sleep(0.3)
    finally:
        log.close()
        if lk:
            lk.close()
    if p.returncode == 90:
        return "BROKEN", "cannot bind /dev/null in the namespace"
    why = []
    want_rc = c.get("rc", 0)
    if p.returncode != want_rc:
        why.append("rc %d (want %d; out %r err %r)" % (p.returncode, want_rc, p.stdout[-300:], p.stderr[-300:]))
    if "stdout" in c and p.stdout != c["stdout"]:
        why.append("stdout %r (want %r)" % (p.stdout[-600:], c["stdout"][-600:]))
    if "stdout_re" in c and not re.search(c["stdout_re"], p.stdout):
        why.append("stdout %r does not match %r" % (p.stdout, c["stdout_re"]))
    if c.get("no_file") and os.path.lexists(os.path.join(R, c["no_file"].lstrip("/"))):
        why.append("%s was written" % c["no_file"])
    sp_ = os.path.join(R, "var/run/omci-ng/omcid_stall.txt")
    if "stall" in c:                                   # TASKS #583: what the capture wrote
        txt = open(sp_, encoding="utf-8", errors="replace").read() if os.path.exists(sp_) else None
        if txt is None:
            why.append("no omcid_stall.txt")
        else:
            for k in c["stall"].get("has", []):
                if k not in txt:
                    why.append("omcid_stall.txt lacks %r" % k)
            for k in c["stall"].get("lacks", []):
                if k in txt:
                    why.append("omcid_stall.txt holds %r (a data word)" % k)
        if c["stall"].get("trace"):
            tp = os.path.join(R, "var/run/omci-ng/omcid_stall.trace")
            if not os.path.exists(tp) or open(tp, "rb").read() != STALL_RING:
                why.append("the recording was not copied byte for byte")
            elif os.stat(tp).st_mode & 0o077:
                why.append("the recording copy is readable by others (%o)" % os.stat(tp).st_mode)
    if c.get("no_stall") and os.path.exists(sp_):
        why.append("an omcid_stall.txt was written for a restart that is not a stall")
    for k, v in c.get("drv_after", {}).items():       # W762: the driver model's shadows after the run
        fp = os.path.join(R, "cfg/onu.ioctl." + k)
        got_b = open(fp, "rb").read() if os.path.exists(fp) else None
        if got_b != v:
            why.append("driver %s holds %r (want %r)" % (k, got_b, v))
    got = stub_lines(R)
    if c["verb"] == "reload" and not c.get("knobs"):
        # TASKS #621 Step 4: the reload's driver-knob phase (co_knobs.c) is its own cases' axis (knobs=True); elsewhere its
        # lines are taken out so a case states what IT is about
        got = [ln for ln in got if not KNOB_RX.fullmatch(ln)]
    c["_seen"] = got
    if got != c["spawns"]:
        why.append("spawns %r (want %r)" % (got, c["spawns"]))
    after_bytes = open(gp, "rb").read() if os.path.exists(gp) else None
    if c.get("same_file") and after_bytes != before:
        why.append("/etc/config/gpon changed")
    if c.get("env_same") and open(os.path.join(R, "dev/envfile"), "rb").read() != env_before:     # #574
        why.append("the U-Boot env changed")
    if c.get("env_creds_same"):                        # #574: no identity / credential variable changed
        ea = env_vars(os.path.join(R, "dev/envfile"))
        if cred_before is None or ea is None:
            why.append("the env cannot be parsed (before %s, after %s)" % (cred_before is not None, ea is not None))
        else:
            moved = [k for k in CRED_VARS if cred_before.get(k) != ea.get(k)]
            if moved:
                why.append("env identity/credential variables changed: %s" % moved)
    if c["gpon"] is None and after_bytes is not None:
        why.append("/etc/config/gpon was created")
    for path, want in c.get("files_after", {}).items():    # TASKS #621 Step 4: a file's content after the run (None = absent)
        fp = os.path.join(R, path.lstrip("/"))
        got_f = open(fp, "rb").read() if os.path.exists(fp) else None
        if got_f != want:
            why.append("%s holds %r (want %r)" % (path, got_f, want))
    if c.get("env_after"):                                 # TASKS #621 Step 4: U-Boot variables after the run (None = absent)
        ea = env_vars(os.path.join(R, "dev/envfile")) or {}
        for k, v in c["env_after"].items():
            if ea.get(k) != v:
                why.append("env %s = %r (want %r)" % (k, ea.get(k), v))
    onu = read_onu(gp) if after_bytes is not None else {}
    for k, v in c.get("after", {}).items():
        if onu.get(k) != v:
            why.append("%s = %r (want %r)" % (k, onu.get(k), v))
    for sub in c.get("logs", []):
        if not any(sub in ln for ln in log.lines):
            why.append("no log line containing %r (got %r)" % (sub, log.lines[-6:]))
    for sub in c.get("logs_absent", []):
        if any(sub in ln for ln in log.lines):
            why.append("a log line contains %r" % sub)
    if c.get("then"):                                  # a second verb on the result, e.g. `init` after a migration
        os.remove(os.path.join(R, "cfg/stub.log")) if os.path.exists(os.path.join(R, "cfg/stub.log")) else None
        mid = open(os.path.join(R, "etc/config/gpon"), "rb").read()
        p2 = run_verb(R, c["then"])
        if p2.returncode != 0:
            why.append("then %s: rc %d" % (c["then"], p2.returncode))
        g2 = [ln for ln in stub_lines(R) if ln.startswith(("sfp_i2c [-i6]", "sfp_i2c [-i7]", "omcid.sh"))]
        if g2:
            why.append("then %s: identity spawns %r (want none: the migrated file presents what the EEPROM holds)"
                       % (c["then"], g2))
        if c.get("then_same_file") and open(os.path.join(R, "etc/config/gpon"), "rb").read() != mid:
            why.append("then %s: /etc/config/gpon changed (not idempotent)" % c["then"])

    # TASKS #604: the network.mgmt reconciler. `network_after` is {opt: value|None, "__section__": "present"|"absent"}
    # checked against /etc/config/network's mgmt section. `heal_delete` re-runs the verb after deleting the mgmt section
    # (a user deletion under Network->Interfaces) and re-checks network_after — the self-heal.
    def check_net(tag):
        np = os.path.join(R, "etc/config/network")
        sec = read_section(np, "mgmt") if os.path.exists(np) else None
        exp = c["network_after"]
        if exp.get("__section__") == "absent":
            if sec is not None:
                why.append("%snetwork.mgmt present %r (want absent)" % (tag, sec))
            return
        if sec is None:
            why.append("%snetwork.mgmt absent (want present)" % tag)
            return
        for k, v in exp.items():
            if k == "__section__":
                continue
            if v is None and k in sec:
                why.append("%snetwork.mgmt.%s = %r (want absent)" % (tag, k, sec[k]))
            elif v is not None and sec.get(k) != v:
                why.append("%snetwork.mgmt.%s = %r (want %r)" % (tag, k, sec.get(k), v))
    def check_wan(tag):                                # W1005: zone wan's network list
        fp = os.path.join(R, "etc/config/firewall")
        got = zone_networks(fp, "wan") if os.path.exists(fp) else None
        if got != c["wan_after"]:
            why.append("%sfirewall zone wan lists %r (want %r)" % (tag, got, c["wan_after"]))
    if "network_after" in c:
        check_net("")
        if "wan_after" in c:
            check_wan("")
        if c.get("heal_delete"):                       # delete the section, run again: it must come back
            np = os.path.join(R, "etc/config/network")
            open(np, "w").write(strip_mgmt(open(np, encoding="latin-1").read()))
            if read_section(np, "mgmt") is not None:
                why.append("heal: strip_mgmt did not remove the section (BROKEN PROBE)")
            else:
                p2 = run_verb(R, c["verb"])
                if p2.returncode != c.get("rc", 0):
                    why.append("heal rerun: rc %d (want %d)" % (p2.returncode, c.get("rc", 0)))
                check_net("after deletion: ")
                if "wan_after" in c:
                    check_wan("after deletion: ")
    return ("FAIL", "; ".join(why)) if why else ("PASS", "")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--bin", required=True)
    ap.add_argument("--argrec", required=True)
    ap.add_argument("--omcidstub", required=True)
    ap.add_argument("--sbx", required=True, help="config_onu.sbx (the sandbox build) for the sbx=True cases")
    ap.add_argument("--work", required=True)
    ap.add_argument("--src", required=True)
    ap.add_argument("--only", default="")
    ap.add_argument("--keep", action="store_true")
    a = ap.parse_args()
    a.work = os.path.abspath(a.work)
    if not a.work.endswith("/config_onu_ident") and not re.search(r"/config_onu_ident_mut/[a-z0-9_]+/work$", a.work):
        print("ident_test: refusing work dir %r" % a.work)
        return 2
    mkenv = os.path.join(a.src, "sandbox", "mkenv_ng.py")
    for f in (a.bin, a.sbx, a.argrec, a.omcidstub, mkenv):
        if not os.path.isfile(f):
            print("ident_test: BROKEN PROBE: missing %s" % f)
            return 2
    os.makedirs(a.work, exist_ok=True)
    only = set(x for x in a.only.split(",") if x)
    sel = [c for c in CASES if not (only and c["name"] not in only and c["name"] != "control_write")]
    # TASKS #512: every case in its own root (<work>/root/<name>: nothing else is shared — the syslog socket, the env
    # FILE, the fake /proc and the stub log all live in it), at most the pool's size at once; the verdicts are printed
    # afterwards in CASES order and a BROKEN case ends the output where the serial loop stopped
    if os.path.lexists(os.path.join(a.work, "root")):
        shutil.rmtree(os.path.join(a.work, "root"))
    os.makedirs(os.path.join(a.work, "root"))
    res = test_slots.pmap(lambda c: one(c, a, mkenv, os.path.join(a.work, "root", c["name"])), sel, rss_mb=150,
                          label="co_ident")
    fails = n = 0
    for c, (v, why) in zip(sel, res):
        n += 1
        print("%-34s %s %s" % (c["name"], v, why))
        if v == "BROKEN":
            print("ident_test: BROKEN PROBE")
            return 2
        if c["name"] == "control_write" and not any(ln.startswith("sfp_i2c ") for ln in c.get("_seen", [])):
            print("ident_test: BROKEN PROBE (the control saw no sfp_i2c spawn: a '0 spawns' verdict would be vacuous)")
            return 2
        fails += v != "PASS"
    if not a.keep:
        shutil.rmtree(os.path.join(a.work, "root"), ignore_errors=True)
    print("ident_test: %d cases, %d FAIL" % (n, fails))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
