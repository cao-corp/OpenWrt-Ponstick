#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""profile_test.py — `omng profile` (W1189 §1.7, §1.8) run as the unit runs it: our omng in an image box (tools/image_box.py: the
image's busybox, ucode, uci, sysupgrade under qemu), OMNG_PROFILE_ROOT=/w holding the unit's files.

    profile_test.py --omng build/mips/omng --rootfs <root-lantiq> --library build/personas.json --persona-dir src/presets/persona
                    [--work DIR] [--groups a,b] [--agent-uc FILE --assist-dir DIR] [-v]

THE UNIT of the box (synthetic canaries, never a unit's value): /w/etc/config/gpon (serial, PLOAM password, LOID pair), the boot
loader's settings through a fake /w/usr/sbin/fw_printenv (the same values + a MAC, an address, the factory serial), the EEPROM's
identity (/w/var/run/omci-ng/sfp_i2c.json: the A0h serial), an interface's MAC (/w/sys/class/net/lct0/address); omcid's answer
to `ubus call omcid profile_export` from /w/answer.json through a fake /bin/ubus (omcid's own method is package C2's); THE
LOADER `omcid --check-profile` is a stand-in at /w/usr/sbin/omcid until package C2 builds it (it takes a file unless it holds
LOADER_REFUSES, and refuses a device file that names its template by `mib`: ONE file, the template inline).

GROUPS
  roundtrip  every device of the shipped library: omcid's answer = the entry (every member, provenance and selection included)
             -> export (rc 0; the allow-list; evidence provisional; x_ name; the line and verdict) -> import --install-only -> the
             installed file == the entry folded (name x_, evidence provisional, oem / match / lines / operators / evidence_from /
             provenance out, the template inline as mib_text byte for byte: ONE file) -> list -> remove. A ROWS MODEL (its
             model has `mib_rows` in the library's index) answers with its compiled rows document inline (mib_rows_text, the
             file of mib_rows/ beside the library, byte for byte) and its file carries them the same way; a model stating
             `leaves` carries them (W1334 part O6b: the export's two debts closed, their rule deleted)
  privacy    W1189 §5 T5: a credential planted in the equipment ID, in a template row (the PLOAM password as hex of its ASCII), in
             the label (the LOID, the A0h serial), a MAC in a class default, the serial as base64 in a get value, ANOTHER unit's
             serial in an imported template — each refused (rc 4) naming the field, no form of any value in the output; W1334 part
             P1c: a credential SPELLED (the identity grammar's byte escape in a cell, a change's to, the label; the A0h serial's bytes as
             characters; a JSON escape inside the rows document) refused by the export and by `scan FILE` on the same file, and
             FS.com's env names learned; controls: a clean export passes, a short value is reported as not searched, an
             unreadable source refuses (fail closed)
  refusals   an unknown field, a bad row, a fifth profile, a file over the cap, the loader's refusal, a different profile under a
             name installed, a model a setting uses removed — the model setting or a custom profile's base, the answer naming it
             (rc 3); a shipped name lands as x_<name>; removing an absent one is no error; --plan of the module's own export: the
             one owner value that differs (the identity's own comparison), never delivery or a credential
  omcid      no omcid object (rc 6), an omcid without profile_export (rc 6); W1446 ED1 `doc NAME` (the editor's document: omcid's
             resolve under that name through the allow-list writer; origin; a NAME outside the grammar)
  trial      the trial through a stand-in journal (OMNG_PROFILE_AGENT): the argv (try profile:<full path> --keep-if-held --note
             import <name> --json and no other word: an import types no owner option), the reply, a refusal (rc 5), no journal
             installed (rc 5); then the journal's revert (omng profile remove) leaves no file
  journal    the REAL journal (agent.uc, when it takes profile: — package A): import -> a trial (the file installed, the base set,
             EVERY OTHER OPTION AS IT WAS) -> agent.uc revert -> every option back, the file removed. NOT RUN (said, never a pass)
             with an agent.uc without it
  keep       /etc/omci-ng/models in `sysupgrade -l` and `sysupgrade -b`, and through `sysupgrade --restore-backup` (omng
             unit_env restore) onto ANOTHER module (port_scoping/scripts/restore_calibration_check.py's boxes): the files arrive
             byte for byte, and hold none of the archive's module's values
  upgrade    W1334 part O6b: an installed ROWS model IN FORCE (the shipped G-010G-D's document, installed and chosen by
             gpon.onu.persona) across a keep-settings upgrade onto the same image (the `sysupgrade -b` archive — the list a
             keep-settings upgrade carries — extracted into a fresh box, then the first boot's 96_gpon_config_migrate) and a
             restore from its own backup (the file removed first; `sysupgrade --restore-backup`, which runs the same cleaner
             through omng unit_env restore): the file byte for byte and the model IN FORCE after both — judged by THE loader and
             resolver (this tree's host omcid_mibdump on the box's root: its model in force), its MIB equal to before; the r682
             /etc/omci-ng/profiles pair planted beside it removed (the control that the cleaner ran). CONTROL (the mutant, in the
             group): the cleaner's profile row aimed at models/ — the model is then gone and not in force
  try        `try FILE` (a draft through a stand-in journal: the journal's words — a scalar, an unset option, a list item by item —
             + --keep-if-held + the note; --dry-run and --i-understand passed on; the journal's reply as it is; an option outside
             the identity refused, rc 3, the journal never asked; an empty draft refused; a key of a custom profile the model
             setting does not name refused, naming both, the journal never asked)
  choose     the REAL journal choosing an installed model (agent.uc `try profile:x_NAME`, as an agent calls it) on a unit whose
             owner set the OMCC version, a port type and a label: the base alone changes, every owner option stays; the revert
             restores every option. NOT RUN (said) with an agent.uc without profile:
  plan       W1432 §5 (part P1b): THE PLAN AGAINST THE STATUS, on THIS tree's MIPS omcid (--omcid) in a box of its own: the
             plan made BEFORE the install (the loader's one-shot resolving the candidate) == the status's cells[] rows with `same`
             false AFTER the install and the choice (this tree's host profile_rt resolve on the same files), member for member —
             the common cells alone, a SHAPE case (the owner's port type unlike the model's service point, a slot, the IP hosts
             equal and not listed), a model stating no 257.2 under a family that does — each the same with omcid "running on
             older files" (a stand-in answering stale documents); a case under its floor of rows is a BROKEN PROBE; then each
             refusal by name (a fifth document, the loader's, the attach's, the settings unreadable, the library not loaded)
Exit 0 every run group passed · 1 a check failed · 2 BROKEN PROBE (no box, no library, a group that could not run its fixture).
"""
import argparse, base64, copy, glob, json, os, re, shlex, shutil, socket, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ONG = os.path.abspath(os.path.join(HERE, "..", "..", ".."))
TOP = os.path.dirname(ONG)
sys.path.insert(0, os.path.join(ONG, "tools"))
from image_box import ImageBox, BoxBroken  # noqa: E402

sys.dont_write_bytecode = True
GROUPS = ("roundtrip", "privacy", "refusals", "omcid", "older", "trial", "journal", "keep", "upgrade", "try", "choose",
          "plan", "foreign")

# ------------------------------------------------------------------------------------------------------------ the unit
SERIAL = "ZQTC6A97629B"
PW = "ZQPWDCANAR"
PW_ENV = " ".join("0x%02x" % b for b in PW.encode())
LOID = "ZQLOIDCANARY77"
LOID_SP = "ZQ LOIDBETA72"         # W1334 part P1c: a LOID with a blank, as the boot loader's settings may hold one (the env)
LPWD = "ZQLPWD8811"
FS_LPWD, FS_PLOAM = "ZQFSPW4455", "ZQFSPL6677"   # (P1c) the env names FS.com's firmware uses: onu_loid_password, onu_ploam
MAC = "1a:2b:3c:4d:5f:0b"
MAC2 = "02:11:22:33:44:55"
ADDR = "192.0.2.77"
ADDR2 = "198.51.100.9"            # an interface's address (/proc/net/fib_trie)
# W1433 part AU1: two addresses on an interface of the box's own network namespace, read from the KERNEL's /proc/net (its files
# state size 0 — procfs makes their text at the read)
ADDR_K4, ADDR_K6 = "203.0.113.41", "2001:db8:5::41"
A0SN = "ZQA0SN445566"
A0SN_BYTES = b"ZQ\xe9A0SN7788"   # W1334 part M7 (a0): an INVENTED A0h serial holding a byte 0x80-0xff (EEPROM bytes)
FACTORY = "HWTC0000AA11"
# W1446 ED1 (4): the unit's own card values (gpon.onu.unit_cell) — a cardholder's actual equipment id (text) and a circuit pack's serial
# (bytes: a zero byte inside), invented
CARD_EQ = "ZQCARDEQUIP77"
CARD_SN = b"ZQ\x00\x01CRDS"
CANARIES = [SERIAL, SERIAL[4:], PW, PW.encode().hex(), LOID, LPWD, MAC, MAC.replace(":", ""), MAC2, A0SN, FACTORY, ADDR, ADDR2,
            ADDR_K4, ADDR_K6, CARD_EQ, CARD_SN.hex()]
FIB_TRIE = """Main:
  +-- 0.0.0.0/0 3 0 5
     +-- 127.0.0.0/8 2 0 2
        |-- 127.0.0.1
           /32 host LOCAL
     |-- %s
        /32 host LOCAL
Local:
""" % ADDR2
IF_INET6 = "fe80000000000000182b3cfffe4d5f0b 03 40 20 80     lct0\n00000000000000000000000000000001 01 80 10 80       lo\n"

GPON_CONFIG = """
config onu 'onu'
	option nSerial '%s'
	option ploam_password '%s'
	option ploam_password_fmt 'text'
	option omci_loid '%s'
	option omci_lpwd '%s'
	option uvlan '10'
	option omcc_version '160'
	list unit_cell '5.257.5=%s'
	list unit_cell '6.257.3=ZQ\\x00\\x01CRDS'
	list unit_cell '6.257.5=ZQVN'

config ploam 'ploam'
""" % (SERIAL, PW, LOID, LPWD, CARD_EQ)
ENV_TXT = "bootdelay=3\nnSerial=%s\nnPassword=%s\nomci_loid=%s\nomci_lpwd=%s\nethaddr=%s\nipaddr=%s\ngSerial=%s\n" % (
    SERIAL, PW_ENV, LOID, LPWD, MAC, ADDR, FACTORY)

FAKE_FW_PRINTENV = r'''#!/bin/sh
echo "fw_printenv $*" >> /w/calls.log
[ -f /w/env.broken ] && exit 1
E=/w/env.txt
if [ $# -eq 0 ]; then cat $E; exit 0; fi
for n in "$@"; do l=$(grep "^$n=" $E) || exit 1; echo "$l"; done
'''
FAKE_UBUS = r'''#!/bin/sh
# ubus -t S call OBJ METHOD JSON: omcid's profile_export from /w/answer.json (no object: /w/ubus.down; no method: no answer)
[ "$1" = -t ] && shift 2
echo "ubus $*" >> /w/calls.log
[ "$1" = call ] || exit 2
[ -f /w/ubus.down ] && exit 4
[ "$2" = omcid ] && [ "$3" = profile_export ] && [ -f /w/answer.json ] && { cat /w/answer.json; exit 0; }
[ "$2" = omcid ] && [ "$3" = reload ] && { echo '{"result":"ok","dry_run":true,"reregistered":false}'; exit 0; }
exit 253
'''
# THE LOADER's stand-in (package C2 builds `omcid --check-profile`): takes a device file unless it holds LOADER_REFUSES; a
# device file naming its template by `mib` is refused (ONE file: the template inline); --library-names for config_onu's validator
# (the journal group)
FAKE_OMCID = r'''#!/bin/sh
echo "omcid $*" >> /w/calls.log
case "$1" in
--check-profile)
	f=$2
	grep -q LOADER_REFUSES "$f" && { echo '{"ok":false,"error":"device x_fgw6: behaviour LOADER_REFUSES is not one of its words","name":null,"devices":0,"stacks":0,"local":[]}'; exit 1; }
	grep -q '"mib":' "$f" && { echo '{"ok":false,"error":"mib: a profile document carries its template inline (mib_text)"}'; exit 1; }
	[ "$3" = --resolve ] && { echo '{"ok":true,"error":null,"name":"x","devices":1,"stacks":0,"local":[],"persona":{"v":2,"cells":[]},"owner":{"changes":[],"changes_n":0}}'; exit 0; }
	echo '{"ok":true,"error":null,"name":"x","devices":1,"stacks":0,"local":[]}'; exit 0;;
--profile-export)
	[ "$2" = --persona ] && [ -f /w/answer.json ] && { cat /w/answer.json; exit 0; }
	exit 1;;   # (W1446 ED1: `omng profile doc NAME` asks omcid --profile-export --persona NAME)
--library-names)
	for d in fgw6 g010g_r zte_f601 ma5671a_own; do echo "d $d"; done
	for f in /w/etc/omci-ng/models/x_*.json; do [ -f "$f" ] && { n=${f##*/}; echo "d ${n%.json}"; }; done
	exit 0;;   # (W1372, W1334 §5.5: the devices alone — a family is no owner's choice, omcid prints no stack line)
esac
exit 2
'''
# a stand-in journal (OMNG_PROFILE_AGENT): what agent.uc's profile:FILE does with the applet — install through --install-only —
# and the answer it gives; /w/agent.refuse makes it refuse as an open experiment would
FAKE_AGENT = r'''#!/bin/sh
echo "agent $*" >> /w/calls.log
[ -f /w/agent.refuse ] && { echo '{"ok":false,"code":"experiment-open","error":"experiment E3 is open: confirm or revert it first"}'; exit 6; }
[ -f /w/agent.fail ] && { echo '{"ok":false,"code":"internal","error":"the journal could not write its record"}'; exit 6; }
f=${2#profile:}
/usr/sbin/omng profile import "$f" --install-only --json > /w/agent.install 2>&1 || { echo '{"ok":false,"code":"failed","error":"omng profile import: refused"}'; exit 6; }
echo '{"ok":true,"code":"applied","id":"E7","trial":{"revert_in_s":300,"keep_if_held":true}}'
'''
# a stand-in journal for `omng profile try` (W1230): records its words, answers as agent.uc try --json does
FAKE_TRY_AGENT = r'''#!/bin/sh
echo "agent $*" >> /w/calls.log
case " $* " in *" --dry-run "*) echo '{"ok":true,"code":"dry-run","changes":[],"costs":{"reregistrations":1}}'; exit 0;; esac
echo '{"ok":true,"code":"applied","id":"E9","trial":{"revert_in_s":300,"keep_if_held":true}}'
'''
FAKE_CONFIG_ONU = r'''#!/bin/sh
echo "config_onu $*" >> /w/calls.log
case "$1" in key_check) exec /usr/sbin/omng config_onu key_check;; key_facts) shift; exec /usr/sbin/omng config_onu key_facts "$@";; esac
exit 0
'''
FAKE_INIT = "#!/bin/sh\necho \"init $*\" >> /w/calls.log\n"


class Checks:
    def __init__(self, verbose):
        self.n = self.bad = 0
        self.group = None
        self.v = verbose
        self.not_run = []

    def __call__(self, ok, name, detail=""):
        self.n += 1
        if not ok:
            self.bad += 1
            print("  FAIL %s: %s %s" % (self.group, name, str(detail)[:700]))
        elif self.v:
            print("  ok   %s: %s" % (self.group, name))
        return ok


class Broken(Exception):
    pass


class Sbx:
    """one image box with our omng at /usr/sbin/omng, the fake ubus at /bin/ubus and the unit under /w"""

    def __init__(self, a, binds=()):
        self.a = a
        fu = os.path.join(a.work, "fake_ubus.sh")
        with open(fu, "w") as f:
            f.write(FAKE_UBUS)
        os.chmod(fu, 0o755)
        try:
            self.box = ImageBox(a.rootfs, extra_binds=[(a.omng, "/usr/sbin/omng"), (fu, "/bin/ubus")] + list(binds), work=a.work,
                                netns=True)
        except BoxBroken as e:
            raise Broken(str(e))
        self.w = self.box.p("w")
        for d in ("etc/config", "etc/omci-ng", "tmp", "usr/sbin", "var/run/omci-ng", "sys/class/net/lct0", "proc", "out"):
            os.makedirs(os.path.join(self.w, d), exist_ok=True)
        self.put("etc/config/gpon", GPON_CONFIG)
        self.put("env.txt", ENV_TXT)
        self.put("calls.log", "")
        self.put("proc/uptime", "87.50 10.00\n")
        self.put("sys/class/net/lct0/address", MAC2 + "\n")
        self.put("proc/net/fib_trie", FIB_TRIE)
        self.put("proc/net/if_inet6", IF_INET6)
        self.put("var/run/omci-ng/sfp_i2c.json", json.dumps({"tool": "sfp_i2c", "sfp_i2c": {"identity": {"vendor_sn": A0SN,
                                                                                                         "gpon_sn": SERIAL}}}))
        self.put("etc/openwrt_release", "DISTRIB_ID='OpenWrt'\nDISTRIB_REVISION='r681-test'\n")
        for n, t in (("usr/sbin/fw_printenv", FAKE_FW_PRINTENV), ("usr/sbin/omcid", FAKE_OMCID),
                     ("usr/sbin/agent_standin", FAKE_AGENT), ("usr/sbin/config_onu", FAKE_CONFIG_ONU),
                     ("usr/sbin/try_standin", FAKE_TRY_AGENT)):
            self.put(n, t, 0o755)

    def put(self, rel, text, mode=None):
        p = os.path.join(self.w, rel)
        os.makedirs(os.path.dirname(p), exist_ok=True)
        with open(p, "wb" if isinstance(text, bytes) else "w") as f:
            f.write(text)
        if mode is not None:
            os.chmod(p, mode)
        return p

    def get(self, rel):
        try:
            return open(os.path.join(self.w, rel), errors="replace").read()
        except OSError:
            return None

    def exists(self, rel):
        return os.path.exists(os.path.join(self.w, rel))

    def rm(self, rel):
        p = os.path.join(self.w, rel)
        if os.path.isdir(p):
            shutil.rmtree(p)
        elif os.path.exists(p):
            os.unlink(p)

    def env(self, extra=None):
        e = {"OMNG_PROFILE_ROOT": "/w"}
        e.update(extra or {})
        return e

    def pf(self, *args, env=None, timeout=180, pre=None):
        """omng profile ARGS -> (rc, stdout, stderr, the JSON reply or None); pre: a HOST shell snippet in the box's namespaces
        before the command (ImageBox.run's: the network namespace's interfaces)"""
        r = self.box.run("/usr/sbin/omng profile " + " ".join(shlex.quote(x) for x in args), timeout=timeout, env=self.env(env),
                         pre=pre)
        if r.returncode is None:
            raise Broken("omng profile %s timed out" % " ".join(args))
        j = None
        if "--json" in args and r.stdout.strip():
            try:
                j = json.loads(r.stdout)
            except ValueError:
                j = None
        return r.returncode, r.stdout, r.stderr, j

    def sh(self, cmd, env=None, timeout=180, pre=None):
        return self.box.run(cmd, timeout=timeout, env=self.env(env), pre=pre)

    def uci(self, key):
        r = self.sh("uci -c /w/etc/config -t /w/tmp/.uci -q get %s" % shlex.quote(key))
        return r.stdout.strip() if r.returncode == 0 else None

    def calls(self):
        return self.get("calls.log") or ""

    def close(self):
        self.box.close()


# ------------------------------------------------------------------------------------------------------------ fixtures
# W1334 §5.5 (library format 4): a device is its ENTRY + the MODEL it names. This test handles a device as ONE dict — its
# entry's and its model's members together (as the library's host view, lib_dist.views) — and splits it where a document holds
# the two apart (omcid's answer, an export, an installed profile)
ENTRY = ("name", "label", "oem", "evidence", "evidence_from", "match", "lines", "operators", "router_advice", "model")


def split(dev):
    """one device dict -> (its entry, its model): the entry names the model, the model's id is the device's name"""
    e = {k: v for k, v in dev.items() if k in ENTRY}
    m = {k: v for k, v in dev.items() if k not in ENTRY}
    e.setdefault("model", dev["name"])
    m.setdefault("id", dev["name"])
    return e, m


def library(a):
    try:
        lib = json.load(open(a.library))
    except (OSError, ValueError) as e:
        raise Broken("the library %s: %s" % (a.library, e))
    if lib.get("format") != 4 or not lib.get("devices"):
        raise Broken("the library is not format 4 or holds no device")
    mods = {m.get("id"): m for m in lib.get("models", [])}
    MODEL_OF.update({e["name"]: e.get("model") for e in lib["devices"]})
    lib["devices"] = [dict({k: v for k, v in e.items() if k != "model"},
                           **{k: v for k, v in mods.get(e.get("model"), {}).items() if k != "id"}) for e in lib["devices"]]
    return lib


def template(a, name):
    try:
        return open(os.path.join(a.persona_dir, name), encoding="utf-8").read()
    except OSError as e:
        raise Broken("template %s: %s" % (name, e))


MODEL_OF = {}   # a device's model id (library format 4: the entry names it; library() merges the two and drops the join)


def rows_text(a, model_id):
    """a rows model's compiled rows document, the text of mib_rows/<id>.json beside the library (what omcid's export carries)"""
    try:
        return open(os.path.join(os.path.dirname(a.library), "mib_rows", model_id + ".json"), encoding="utf-8").read()
    except OSError as e:
        raise Broken("the rows of %s: %s" % (model_id, e))


def lay_values(text, values):
    """W1462 FV2: a build variant's `mib_values` laid over its base's text — THE host reading of the loader's laying
    (lib_dist.lay_values, one home): what omcid's export carries inline for a variant"""
    sys.path.insert(0, os.path.join(ONG, "src", "presets"))
    import lib_dist   # noqa: E402
    return lib_dist.lay_values(text, values)


def inline(a, dev, m):
    """the model m of device dev as a profile document carries it (W1334 part O6b): its template and its rows inline (W1462 FV2:
    a build variant's values laid over its base's text — never `mib_values` itself, nor a device's builds: the shipped library's)"""
    for k in ("mib_values", "builds", "build_of", "build"):
        m.pop(k, None)
    if dev.get("mib"):
        m["mib_text"] = lay_values(template(a, dev["mib"]), dev.get("mib_values") or [])
    if m.pop("mib_rows", None):
        txt = m["mib_rows_text"] = rows_text(a, MODEL_OF[dev["name"]])
        evs = {r.get("evidence") for r in json.loads(txt)["instances"]["rows"]}
        m["rows_in_force"] = [e for e in ("model", "provisional") if e in evs]   # (by name: every class it has)
    m.pop("mib", None)


def answer_of(a, dev):
    """omcid's profile_export answer for a unit whose base is dev and no change: the entry as it is (every member — the writer
    must drop what is no field), its template and rows inline"""
    e, m = split(copy.deepcopy(dev))
    inline(a, dev, m)
    return {"device": e, "model": m, "based_on": {"name": dev["name"], "key": None, "label": dev.get("label")}, "changes": []}


def is_text(k):
    return k in ("about", "note", "src") or (len(k) > 4 and k.endswith("_src"))


def strip_text(x):
    if isinstance(x, dict):
        return {k: strip_text(v) for k, v in x.items() if not is_text(k)}
    if isinstance(x, list):
        return [strip_text(v) for v in x]
    return x


def folded(a, dev):
    """the installed local profile a device's export must become (W1189 §1.2 LOCAL PROFILES): ONE file, its template inline"""
    n = dev["name"] if dev["name"].startswith("x_") else "x_" + dev["name"]
    # (W1443 PF: provisional_in_force does not travel — the owner's own profile consents by being his, and the loader refuses the
    # member on a local profile; W1446 FL: nor does fidelity — the library's own statement of its device, which the installed copy
    # reaches through its based_on)
    d = {k: strip_text(v) for k, v in dev.items() if not is_text(k) and k not in ("oem", "match", "lines", "operators",
                                                                                     "evidence", "evidence_from", "name",
                                                                                     "mib_text", "provisional_in_force",
                                                                                     "fidelity", "builds", "build_of", "build",
                                                                                     "mib_values")}
    d["name"] = n
    inline(a, dev, d)
    d["evidence"] = "provisional"
    e, m = split(d)
    e["model"] = m["id"] = n
    return n, {"device": e, "model": m}


def omcid_doc():
    om = {"session": {"ploam_state": 5, "ploam_prev": 4, "since_mono_ms": 1500},
          "olt": {"known": True, "vendor_id": "48575443", "equipment_id": None, "version": "4d41353630300000000000000000"}}
    return {"schema": "omci-ng/1", "tool": "omcid", "pid": 555, "omcid": om, "uptime_s": 80, "updated_s": 80}


def status_docs(s, persona=None):
    """omcid's documents as the unit holds them (W1408: the daemon's omcid.json, the identity's persona.json beside it)"""
    s.put("var/run/omci-ng/omcid.json", json.dumps(omcid_doc()))
    if persona is not None:
        s.put("var/run/omci-ng/persona.json", json.dumps({"schema": "omci-ng/1", "tool": "omcid", "pid": 555,
                                                         "persona": persona, "uptime_s": 80, "updated_s": 80}))
    s.put("var/run/omci-ng/omci_stats.json", json.dumps({"tool": "omci_stats", "omci_stats": {
        "page": {"created_s": 20}, "mib": {"resets": 1, "last_reset_s": 30, "uploads": 2}}}))
    s.put("var/run/omci-ng/service_map.json", json.dumps({"tool": "service_map", "v": 1, "services": [
        {"id": "bp:0x1103", "purpose": "internet", "delivered": "yes"}, {"id": "mc:0x0001", "purpose": "tv", "delivered": "no"}]}))


ALLOW = {"name", "label", "evidence", "mib_text", "cells", "ident_pad", "cp_hw_ver_sync",
         "iop_mask", "module_mib", "uni_type", "veip_layout", "pon_slot", "ip_hosts", "sink_classes", "router_point", "me_types",
         "test_readings", "ext_lengths", "refusals", "unsupported", "policy", "known_classes", "success_classes", "absent_classes",
         "classes", "fixed_answers", "dying_gasp", "family", "router_advice", "oem_tables",   # W1299: the OEM table named
         "model", "id",   # W1334 §5.5: the entry names its model, the model's id
         "mib_rows_text", "rows_in_force", "leaves",   # W1334 part O6b: a rows model's rows inline and the classes of them in
                                                         # force; the facts of its family the model leaves

         "modes", "mib_not_known"}   # W1344: a device's own modes (an OEM table's travel with it), the modes whose MIB is not known


def ident_render(b):
    """omng_ident.h omng_ident_render: what omcid's cells[] value holds for a byte field (trailing 0x00 dropped; a byte outside
    0x20..0x7e and the backslash as \\xNN)"""
    b = b.rstrip(b"\0")
    return "".join(chr(c) if 0x20 <= c <= 0x7e and c != 0x5c else "\\x%02x" % c for c in b)


def leaked(*texts):
    """the canaries (in the forms the scan searches) any of texts holds"""
    t = "\n".join(texts).lower()
    return [c for c in CANARIES if c.lower() in t]


# ------------------------------------------------------------------------------------------------------------ groups
def g_roundtrip(a, C, lib):
    s = Sbx(a)
    try:
        status_docs(s)
        n = 0
        for dev in lib["devices"]:
            name = dev["name"]
            s.put("answer.json", json.dumps(answer_of(a, dev)))
            want_name, want = folded(a, dev)
            f = "/w/tmp/%s.ontprofile.json" % name
            cmd = ("cd /w/out && /usr/sbin/omng profile export --json --operator MEO --country PT --out {f} > e.json 2> e.err; "
                   "echo $? > e.rc; /usr/sbin/omng profile import {f} --install-only --json > i.json 2> i.err; echo $? > i.rc; "
                   "rm -f inst.json; cp /w/etc/omci-ng/models/{n}.json inst.json; "
                   "/usr/sbin/omng profile list --json > l.json; /usr/sbin/omng profile remove {n} --json > r.json; echo $? > r.rc"
                   ).format(f=f, n=want_name)
            r = s.sh(cmd)
            if r.returncode is None:
                raise Broken("the round trip of %s timed out" % name)
            ers, irc, rrc = s.get("out/e.rc").strip(), s.get("out/i.rc").strip(), s.get("out/r.rc").strip()
            try:
                ej, ij, lj = json.loads(s.get("out/e.json")), json.loads(s.get("out/i.json")), json.loads(s.get("out/l.json"))
            except (TypeError, ValueError):
                C(False, "%s: replies" % name, (s.get("out/e.json") or "")[:300] + (s.get("out/e.err") or "")[:300] +
                  (s.get("out/i.err") or "")[:300])
                continue
            exp = json.loads(ej.get("text") or "{}")
            d = exp.get("device", {})
            ok_export = (ers == "0" and ej.get("ok") and ej.get("refused") is None and set(d) | set(exp.get("model", {})) <= ALLOW and
                         d.get("model") == want_name and exp.get("model", {}).get("id") == want_name and
                         d.get("evidence") == "provisional" and d.get("name") == want_name and
                         s.get("tmp/%s.ontprofile.json" % name) == ej.get("text") and exp.get("format") == 4 and
                         exp.get("kind") == "export" and exp.get("made_with") == "r681-test" and
                         exp.get("based_on", {}).get("name") == name and exp["line"]["operator"] == "MEO" and
                         exp["line"]["olt"]["vendor"] == "HWTC" and exp["verdict"]["o5"] is True and
                         exp["verdict"]["held_s"] == 86 and exp["verdict"]["mib_uploads"] == 2 and
                         exp["verdict"]["services"] == [{"kind": "internet", "delivered": True}, {"kind": "tv", "delivered": False}])
            if not C(ok_export, "%s: export (allow-list, x_ name, provisional, the line, the verdict)" % name,
                     (s.get("out/e.json") or "")[:400] + (s.get("out/e.err") or "")[-400:]):
                continue
            inst = s.get("out/inst.json")
            try:
                got = json.loads(inst) if inst else None
            except ValueError:
                got = None
            pair = {"device": got.get("device"), "model": got.get("model")} if got else None
            ok_inst = (irc == "0" and ij.get("code") == "installed" and got and got.get("format") == 4 and pair == want)
            C(ok_inst, "%s: import --install-only = the entry and its model folded" % name,
              json.dumps(got if got else None)[:300] + " / " + (s.get("out/i.err") or "")[:300])
            lp = [p for p in lj.get("profiles", []) if p.get("name") == want_name]
            C([p["name"] for p in lj.get("profiles", [])] == [want_name] and lp[0].get("grade") == "provisional" and
              lp[0].get("named_by") == [] and lp[0].get("label") == dev.get("label"),
              "%s: list names it (its label, grade provisional, no setting uses it)" % name, json.dumps(lj)[:300])
            C(rrc == "0" and not s.exists("etc/omci-ng/models/%s.json" % want_name) and
              os.listdir(os.path.join(s.w, "etc/omci-ng/models")) == [], "%s: remove leaves no file" % name)
            n += 1
        C(n == len(lib["devices"]), "every shipped device made the round trip (%d of %d)" % (n, len(lib["devices"])))
        print("  roundtrip: %d devices exported, imported, listed and removed" % n)
    finally:
        s.close()


def b64_at(text, k):
    return base64.b64encode(b"Q" * k + text.encode() + b"zz").decode()


def b64_bytes_at(raw, k):
    return base64.b64encode(b"Q" * k + raw + b"zz").decode()


def g_privacy(a, C, lib):
    s = Sbx(a)
    try:
        status_docs(s)
        fgw6 = [d for d in lib["devices"] if d["name"] == "fgw6"]
        base = fgw6[0] if fgw6 else lib["devices"][0]

        def planted(mutate):
            ans = answer_of(a, base)
            dev = dict(ans["device"], **ans["model"])   # (the device's members together; the document holds them apart)
            mutate(dev)
            ans["device"], ans["model"] = split(dev)
            return ans

        def ml(d, line):
            d["mib_text"] = (d.get("mib_text") or "256 0 PTIN 1\n") + line + "\n"
            return d["mib_text"].count("\n")

        cases = []
        cases.append(("a credential in the equipment ID (the serial)", lambda d: d.setdefault("cells", {}).__setitem__(
            "257.1", {"text": SERIAL}), "model.cells.257.1.text"))
        holder = {}

        def tmpl(d):
            holder["line"] = ml(d, "65530 0 " + PW.encode().hex())
        cases.append(("a credential in a template row (the PLOAM password as hex of its ASCII)", tmpl, None))
        cases.append(("a credential in the label (the LOID)", lambda d: d.__setitem__("label", "copy " + LOID), "device.label"))
        cases.append(("the A0h serial in the label", lambda d: d.__setitem__("label", "sn " + A0SN), "device.label"))
        cases.append(("a MAC of this unit in a class default", lambda d: d.setdefault("classes", []).append(
            {"class": 134, "default": "1A-2B-3C-4D-5F-0B"}), "model.classes"))
        cases.append(("the serial as base64 in a get value", lambda d: d.setdefault("classes", []).append(
            {"class": 256, "get": b64_at(SERIAL, 1)}), "model.classes"))
        cases.append(("the LOID password in the family field", lambda d: d.__setitem__("family", LPWD), "model.family"))
        cases.append(("an interface's address in the label", lambda d: d.__setitem__("label", "at " + ADDR2), "device.label"))
        # W1446 ED1 (4): the unit's own card values (gpon.onu.unit_cell) are searched as the serial is — a text one in the label, a
        # serial of bytes (a zero byte inside) as hex in a template row
        cases.append(("a card value of this unit (gpon.onu.unit_cell) in the label", lambda d: d.__setitem__("label", "card " + CARD_EQ),
                      "device.label"))

        def card_tmpl(d):
            holder["line"] = ml(d, "65530 0 0x" + CARD_SN.hex())
        cases.append(("a card serial of this unit (bytes, a zero byte inside) as hex in a template row", card_tmpl, None))
        # W1446 IDR: a DERIVED card value is the unit's own — the card-identity derivation lays the GPON serial's wire bytes (6.3)
        # or the MAC (a card field) on every card: a document holding either is refused as the serial / the MAC are

        def der_serial(d):
            holder["line"] = ml(d, "6 384 248 1 0x" + (SERIAL[:4].encode() + bytes.fromhex(SERIAL[4:])).hex())
        cases.append(("a derived card serial (the GPON serial's wire bytes) as hex in a card line", der_serial, None))

        def der_mac(d):
            holder["line"] = ml(d, "6 257 48 1 0x" + MAC.replace(":", ""))
        cases.append(("a card value derived from the MAC, as hex in a card line", der_mac, None))
        for what, mut, field in cases:
            s.put("answer.json", json.dumps(planted(mut)))
            rc, out, err, j = s.pf("export", "--json")
            want = field or ("model.mib_text line %d" % holder["line"])
            got = ((j or {}).get("refused") or {}).get("field") or ""
            C(rc == 4 and j and j.get("ok") is False and j.get("text") is None and got.startswith(want),
              "refused, field named: " + what, "rc=%s field=%r want %r %s" % (rc, got, want, err[-300:]))
            C(not leaked(out, err), "no value in the refusal: " + what, leaked(out, err))
        kernel_files(s, C, planted)
        # W1334 part M7 (a0): the A0h serial is EEPROM BYTES carried as characters (sfp_daemon.c json_esc: a byte outside
        # 0x20-0x7e is the character U+00XX) — an INVENTED serial holding the byte 0xe9: its bytes as hex in a template row and
        # as base64 in a get value are found (lib/json jv_bytes reads the needle; read as TEXT, 0xe9 would be c3 a9 and both miss)
        a0b = A0SN_BYTES.decode("latin-1")
        s.put("var/run/omci-ng/sfp_i2c.json", json.dumps({"tool": "sfp_i2c", "sfp_i2c": {"identity": {"vendor_sn": a0b,
                                                                                                         "gpon_sn": SERIAL}}}))
        for what, mut, field in (
                ("the A0h serial with a byte 0x80-0xff, as hex in a template row",
                 lambda d: holder.__setitem__("line", ml(d, "65530 0 " + A0SN_BYTES.hex())), None),
                ("the A0h serial with a byte 0x80-0xff, as base64 in a get value",
                 lambda d: d.setdefault("classes", []).append({"class": 256, "get": b64_bytes_at(A0SN_BYTES, 1)}), "model.classes")):
            s.put("answer.json", json.dumps(planted(mut)))
            rc, out, err, j = s.pf("export", "--json")
            want = field or ("model.mib_text line %d" % holder["line"])
            got = ((j or {}).get("refused") or {}).get("field") or ""
            C(rc == 4 and j and j.get("ok") is False and got.startswith(want), "refused, field named: " + what,
              "rc=%s field=%r want %r %s" % (rc, got, want, err[-300:]))
        s.put("var/run/omci-ng/sfp_i2c.json", json.dumps({"tool": "sfp_i2c", "sfp_i2c": {"identity": {"vendor_sn": A0SN,
                                                                                                         "gpon_sn": SERIAL}}}))
        # ANOTHER unit's serial in an imported template: the import's scan
        ans = answer_of(a, base)
        s.put("answer.json", json.dumps(ans))
        rc, out, err, j = s.pf("export", "--json", "--out", "/w/tmp/clean.json")
        C(rc == 0 and j and j["ok"] and j["refused"] is None, "a clean export passes", out[:300] + err[-300:])
        C({"value": "the PLOAM password", "why": "one character repeated (the vendor default): nothing secret to search for"}
          not in (j or {}).get("not_scannable", []), "a real PLOAM password is searched, not skipped")
        doc = json.loads(s.get("tmp/clean.json"))
        doc["model"]["mib_text"] = (doc["model"].get("mib_text") or "") + "6 0x0101 ALCLF8E5D6C2\n"
        s.put("tmp/other.json", json.dumps(doc))
        rc, out, err, j = s.pf("import", "/w/tmp/other.json", "--plan", "--json")
        C(rc == 4 and ((j or {}).get("refused") or {}).get("field", "").startswith("model.mib_text line") and
          "serial" in ((j or {}).get("refused") or {}).get("why", ""), "another unit's serial in an imported template: refused",
          out[:300] + err[-200:])
        C(not os.listdir(os.path.join(s.w, "etc/omci-ng")) or not s.exists("etc/omci-ng/models"), "a refused import installs nothing")
        # W1334 part P1d: import scans the file FIRST — a member named by this unit's LOID (a member this firmware does not know) is
        # refused by the scan, named by its place; the reader, which names an unknown member by its text, never speaks first
        for what, name in (("as it is", LOID), ("its first letter as \\u", "\\u%04x%s" % (ord(LOID[0]), LOID[1:]))):
            s.put("tmp/keyed.json", '{"format":4,"kind":"export","%s":1,"device":{"name":"x_k"},"model":{}}' % name)
            rc, out, err, j = s.pf("import", "/w/tmp/keyed.json", "--plan", "--json")
            got = ((j or {}).get("refused") or {}).get("field") or ""
            C(rc == 4 and got == "the name of a member in the file" and not leaked(out, err),
              "P1d import scans first: a member named by this unit's LOID (%s) is refused by the scan, no value in the reply" % what,
              "rc=%s field=%r leaked=%s %s" % (rc, got, leaked(out, err), (out + err)[-300:]))
        # W1334 part P1c: A CREDENTIAL IS KNOWN BY ITS BYTES — the unit's values spelled as an export's text can carry them, the
        # applet's own export and `scan FILE` on the same file (the second reader's case: the env's LOID with a blank, a cell or a
        # change holding it in the identity grammar). Each must refuse naming the member; the file written by hand must too
        s.put("env.txt", ENV_TXT.replace("omci_loid=" + LOID, "omci_loid=" + LOID_SP))
        # (the rows document's own JSON spells the password's first letter Z: the export's text holds \\u005a)
        rows_doc = ('{"format":"model-instances-1","id":"x_t","texts":{"provisional":"2 0\\n65530 0 \\u%04x%s\\n"}}' %
                    (ord(PW[0]), PW[1:]))
        for what, mut, chg, field in (
                ("the LOID with a blank as \\x20 in a cell", lambda d: d.setdefault("cells", {}).__setitem__(
                    "257.1", {"text": LOID_SP.replace(" ", "\\x20")}), None, "model.cells.257.1.text"),
                ("the LOID with a blank as \\x20 in a change's to", lambda d: None,
                 {"field": "257.1", "from": "GR141IG", "to": LOID_SP.replace(" ", "\\x20")}, "changes[0].to"),
                ("the LOID password with one letter as \\x in the label", lambda d: d.__setitem__(
                    "label", "copy \\x%02x%s" % (ord(LPWD[0]), LPWD[1:])), None, "device.label"),
                ("the A0h serial's bytes as characters (U+00XX) in the label", lambda d: d.__setitem__(
                    "label", "sn " + A0SN_BYTES.decode("latin-1")), None, "device.label"),
                ("the PLOAM password in the rows document (JSON inside the export's JSON)", lambda d: d.__setitem__(
                    "mib_rows_text", rows_doc), None, "model.mib_rows_text")):
            if "A0h" in what:
                s.put("var/run/omci-ng/sfp_i2c.json", json.dumps({"tool": "sfp_i2c", "sfp_i2c": {"identity": {
                    "vendor_sn": A0SN_BYTES.decode("latin-1"), "gpon_sn": SERIAL}}}))
            ans = planted(mut)
            if chg:
                ans["changes"] = [chg]
            s.put("answer.json", json.dumps(ans))
            rc, out, err, j = s.pf("export", "--json")
            got = ((j or {}).get("refused") or {}).get("field") or ""
            C(rc == 4 and j and j.get("text") is None and got.startswith(field) and "this unit's own value" in
              ((j or {}).get("refused") or {}).get("why", ""), "P1c spelled, export refused, field named: " + what,
              "rc=%s field=%r want %r %s" % (rc, got, field, err[-300:]))
            # the same document as a file somebody sent: `scan FILE`
            doc = {"format": 4, "kind": "export", "made_with": "r684-test", "device": dict(ans["device"], name="x_t"),
                   "model": dict(ans["model"], id="x_t"), "based_on": ans["based_on"], "changes": ans["changes"]}
            s.put("tmp/spelled.json", json.dumps(doc))
            rc, out, err, j = s.pf("scan", "/w/tmp/spelled.json", "--json")
            got = ((j or {}).get("refused") or {}).get("field") or ""
            C(rc == 4 and got.startswith(field), "P1c spelled, scan FILE refused, field named: " + what,
              "rc=%s field=%r want %r" % (rc, got, field))
            s.put("var/run/omci-ng/sfp_i2c.json", json.dumps({"tool": "sfp_i2c", "sfp_i2c": {"identity": {
                "vendor_sn": A0SN, "gpon_sn": SERIAL}}}))
        # the names FS.com's firmware keeps the credentials under in the boot loader's settings (a unit flashed from it): learned
        s.put("env.txt", ENV_TXT + "onu_loid_password=%s\nonu_ploam=%s\n" % (FS_LPWD, FS_PLOAM))
        for what, val in (("FS.com's onu_loid_password", FS_LPWD), ("FS.com's onu_ploam", FS_PLOAM)):
            s.put("answer.json", json.dumps(planted(lambda d, v=val: d.__setitem__("label", "fs " + v))))
            rc, out, err, j = s.pf("export", "--json")
            got = ((j or {}).get("refused") or {}).get("field") or ""
            C(rc == 4 and got == "device.label", "P1c learned from the boot loader's settings: " + what,
              "rc=%s field=%r %s" % (rc, got, err[-200:]))
        s.put("env.txt", ENV_TXT)
        s.put("answer.json", json.dumps(answer_of(a, base)))
        # a short value is said, never silently skipped
        s.put("etc/config/gpon", GPON_CONFIG.replace(LPWD, "ab12"))
        s.put("env.txt", ENV_TXT.replace(LPWD, "ab12"))
        rc, out, err, j = s.pf("export", "--json")
        C(rc == 0 and {"value": "the LOID password", "why": "shorter than 6 characters: too short to search for"} in
          (j or {}).get("not_scannable", []) and "not searched" in err, "a short value is reported as not searched",
          json.dumps((j or {}).get("not_scannable"))[:300])
        s.put("etc/config/gpon", GPON_CONFIG)
        s.put("env.txt", ENV_TXT)
        # fail closed: the boot loader's settings unreadable -> no export
        s.put("env.broken", "")
        rc, out, err, j = s.pf("export", "--json")
        C(rc == 1 and j and "boot loader" in j.get("error", ""), "an unreadable source refuses the scan (fail closed)", out[:300])
        s.rm("env.broken")
        # scan FILE: the same check over any file
        s.put("tmp/t.ini", "256 0 PTIN 1\n6 0 x " + MAC.upper() + "\n")
        rc, out, err, j = s.pf("scan", "/w/tmp/t.ini", "--json")
        C(rc == 4 and j and j["refused"]["field"] == "the file line 2", "scan FILE: a template line holding this unit's MAC",
          out[:300])
        rc, out, err, j = s.pf("scan", "/w/tmp/clean.json", "--json")
        C(rc == 0 and j and j["ok"], "scan FILE: the clean export passes", out[:300])
    finally:
        s.close()



def g_foreign(a, C, lib):
    """W1446 part RP (TASKS #871): `scan FILE` — THE SHARE'S SEARCH, the one gh_issue runs over the foreign session the logger
    exported and over a model report before either leaves. The clean session is the REAL export of a planted foreign session
    (src/gh_issue/test/foreign_scrubbed.txt: the patched logger's `--scrub-omci` output): it passes; each of this unit's
    values planted into it, in the spellings the views know, is refused with the kind named and no value in the answer"""
    fix = os.path.join(ONG, "src", "gh_issue", "test", "foreign_scrubbed.txt")
    clean = open(fix).read()
    s = Sbx(a)
    try:
        status_docs(s)
        s.put("tmp/session.txt", clean)
        rc, out, err, j = s.pf("scan", "/w/tmp/session.txt", "--json")
        C(rc == 0 and j and j["ok"], "foreign: the logger's export of a foreign session passes the Share's search",
          out[:300] + err[-300:])
        for what, line in (("this unit's GPON serial", "      attr 1 Equipment id = \"" + SERIAL + "\""),
                           ("its serial's hex tail", "      [hex: 0002290a0101000000" + SERIAL[4:].lower() + "]"),
                           ("its PLOAM password as hex", "      attr 9 x = 0x" + PW.encode().hex()),
                           ("its LOID", "#7 t=6s down OLT>ONU note " + LOID),
                           ("its MAC", "      attr 2 MAC address = " + MAC.replace(":", "-").upper()),
                           ("its address", "      attr 4 IP = " + ADDR)):
            s.put("tmp/session.txt", clean + line + "\n")
            rc, out, err, j = s.pf("scan", "/w/tmp/session.txt", "--json")
            r = (j or {}).get("refused") or {}
            C(rc == 4 and j and j.get("ok") is False and r.get("why"), "foreign: refused, the kind named: " + what,
              "rc=%s %s" % (rc, out[:300]))
            C(not leaked(out, err), "foreign: no value in the refusal: " + what, leaked(out, err))
    finally:
        s.close()

def kernel_files(s, C, planted):
    """W1433 part AU1: the unit's addresses are the KERNEL's files, which state size 0 (procfs makes their text at the read): a
    reader sized by stat() read none of them, and an export holding this unit's own address passed. Here /w/proc/net is the box's
    own /proc/self/net, with ADDR_K4 / ADDR_K6 on an interface of the box's network namespace — the size and the text proven first
    (else BROKEN PROBE: the case would not be the one it says). Then the rule for a needle source: one that is there and cannot be
    read whole REFUSES (fail closed, never "nothing to search for"); one that is not there holds no value (a kernel without IPv6
    has no if_inet6)"""
    pre = ("ip link add au1 type dummy && ip link set au1 up && ip addr add %s/32 dev au1 && ip -6 addr add %s/128 dev au1 nodad"
           % (ADDR_K4, ADDR_K6))
    net, files = os.path.join(s.w, "proc/net"), os.path.join(s.w, "proc/net.files")
    os.rename(net, files)
    os.symlink("/proc/self/net", net)
    try:
        r = s.sh("ls -lnL /w/proc/net/fib_trie /w/proc/net/if_inet6; cat /w/proc/net/fib_trie /w/proc/net/if_inet6", pre=pre)
        sizes = [l.split()[4] for l in r.stdout.splitlines() if l.startswith("-") and len(l.split()) > 4]
        k6 = "".join("%02x" % b for b in socket.inet_pton(socket.AF_INET6, ADDR_K6))
        if r.returncode != 0 or sizes != ["0", "0"] or ADDR_K4 not in r.stdout or k6 not in r.stdout:
            raise Broken("the kernel's /proc/net in the box: rc %s sizes %s, the two addresses listed %s/%s: %s" % (
                r.returncode, sizes, ADDR_K4 in r.stdout, k6 in r.stdout, (r.stdout + r.stderr)[-300:]))
        for what, val in (("an IPv4 address of this unit (/proc/net/fib_trie, size 0)", ADDR_K4),
                          ("an IPv6 address of this unit (/proc/net/if_inet6, size 0)", ADDR_K6)):
            s.put("answer.json", json.dumps(planted(lambda d, v=val: d.__setitem__("label", "at " + v))))
            rc, out, err, j = s.pf("export", "--json", pre=pre)
            got = ((j or {}).get("refused") or {}).get("field") or ""
            C(rc == 4 and got == "device.label" and not leaked(out, err), "AU1 the kernel's files read to their end: " + what,
              "rc=%s field=%r %s" % (rc, got, (out + err)[-300:]))
    finally:
        os.unlink(net)
        os.rename(files, net)
    # a source that is there and cannot be read: the export refuses, naming it
    s.put("answer.json", json.dumps(planted(lambda d: None)))
    for name in ("fib_trie", "if_inet6"):
        p = os.path.join(net, name)
        keep = open(p).read()
        os.unlink(p)
        os.makedirs(p)
        rc, out, err, j = s.pf("export", "--json")
        C(rc == 1 and j and j.get("ok") is False and "/proc/net/" + name in j.get("error", "") and "searched" in j.get("error", ""),
          "AU1 a needle source that cannot be read refuses the export (fail closed): /proc/net/" + name, (out + err)[-300:])
        os.rmdir(p)
        if name == "if_inet6":
            rc, out, err, j = s.pf("export", "--json")
            C(rc == 0 and j and j.get("ok"), "AU1 no /proc/net/if_inet6 (a kernel without IPv6): no address of that kind, the "
              "export passes", (out + err)[-300:])
        s.put("proc/net/" + name, keep)


def export_file(s, a, dev, name="t.json"):
    s.put("answer.json", json.dumps(answer_of(a, dev)))
    rc, out, err, j = s.pf("export", "--json", "--out", "/w/tmp/" + name)
    if rc != 0:
        raise Broken("export of %s failed: %s %s" % (dev["name"], out[:200], err[-300:]))
    return json.loads(s.get("tmp/" + name))


def g_refusals(a, C, lib):
    s = Sbx(a)
    try:
        status_docs(s)
        devs = {d["name"]: d for d in lib["devices"]}
        base = devs.get("fgw6") or lib["devices"][0]
        doc = export_file(s, a, base)

        def try_import(mut, *flags):
            d = copy.deepcopy(doc)
            mut(d)
            s.put("tmp/x.json", json.dumps(d))
            return s.pf("import", "/w/tmp/x.json", *flags, "--json")

        rc, out, err, j = try_import(lambda d: d["device"].__setitem__("secret_field", 1), "--plan")
        C(rc == 3 and "secret_field" in (j or {}).get("error", ""), "an unknown field: refused, named", out[:300])
        # W1334 §5.6 (part O6b): the family's switches are folded into the model document — r683's stack rows are a member this
        # firmware does not know
        rc, out, err, j = try_import(lambda d: d.__setitem__("stack_rows", ["-family.refusals"]), "--plan")
        C(rc == 3 and "does not know: stack_rows" in (j or {}).get("error", "") and
          not s.exists("etc/omci-ng/models/x_fgw6.json"), "an export carrying r683's stack rows: refused, named, nothing "
          "installed", out[:300])
        rc, out, err, j = try_import(lambda d: d["model"].__setitem__("policy", {"behaviours": ["LOADER_REFUSES"]}), "--install-only")
        C(rc == 3 and "is not one of its words" in (j or {}).get("error", "") and not s.exists("etc/omci-ng/models/x_fgw6.json"),
          "the loader's refusal: rc 3, its words, nothing installed", out[:300])
        big = copy.deepcopy(doc)
        # (one KiB past the applet's cap, read from pf.h: PF_FILE_MAX)
        cap_kib = int(re.search(r"#define PF_FILE_MAX \((\d+)u \* 1024u\)", open(os.path.join(HERE, "..", "pf.h")).read()).group(1))
        big["device"]["label"] = "x" * ((cap_kib + 1) * 1024)
        s.put("tmp/big.json", json.dumps(big))
        rc, out, err, j = s.pf("import", "/w/tmp/big.json", "--plan", "--json")
        C(rc == 3 and "larger" in (j or {}).get("error", ""), "a file over the cap: refused", out[:300])
        # a shipped name lands in the x_ space; the plan of the module's own export: this unit's one value that differs from its
        # model's (GPON_CONFIG's OMCC version 160 against the model's own cell), never delivery or a credential
        own = copy.deepcopy(doc)
        own["device"]["name"] = "fgw6"
        s.put("tmp/own.json", json.dumps(own))
        rc, out, err, j = s.pf("import", "/w/tmp/own.json", "--plan", "--json")
        ids = [r.get("id") for r in (j or {}).get("overrides") or []]
        C(rc == 0 and j["name"] == "x_fgw6" and j["base"] == "fgw6" and j["grade"] == "provisional" and ids == [] and
          j.get("checks") == [] and "--check-profile" in s.calls() and "--resolve" in s.calls(),
          "the plan of the module's own export: the loader's one-shot asked to resolve it (--resolve), its answer projected (the "
          "stand-in resolves nothing: group plan proves the projection on the real one)", out[:600] + err[-300:])
        C(rc == 0 and "changes" not in j and not [k for k in ("uvlan", "nSerial", "ploam", "loid", "lpwd") if k in out],
          "the plan: no change list (the trial writes the base alone), never delivery or a credential", out[:400])
        rc, out, err, _ = s.pf("import", "/w/tmp/own.json", "--plan")
        C(rc == 0 and out.startswith("a trial of x_fgw6") and "no other setting changes" in out,
          "--plan (plain): what the trial does, each override by its name", out[:400])
        # four profiles, then a fifth
        names = []
        for i in range(4):
            d = copy.deepcopy(doc)
            d["device"]["name"] = "x_p%d" % i
            s.put("tmp/p%d.json" % i, json.dumps(d))
            rc, out, err, j = s.pf("import", "/w/tmp/p%d.json" % i, "--install-only", "--json")
            names.append(rc)
        d = copy.deepcopy(doc)
        d["device"]["name"] = "x_p4"
        s.put("tmp/p4.json", json.dumps(d))
        rc, out, err, j = s.pf("import", "/w/tmp/p4.json", "--install-only", "--json")
        C(names == [0, 0, 0, 0] and rc == 3 and "4 profiles" in (j or {}).get("error", "") and
          not s.exists("etc/omci-ng/models/x_p4.json"), "a fifth profile: refused, nothing written", out[:300])
        # the same file again: unchanged; another under that name: refused
        rc, out, err, j = s.pf("import", "/w/tmp/p0.json", "--install-only", "--json")
        C(rc == 0 and (j or {}).get("code") == "unchanged", "the same profile again: unchanged", out[:200])
        d = copy.deepcopy(doc)
        d["device"]["name"] = "x_p0"
        d["device"]["label"] = "another"
        s.put("tmp/p0b.json", json.dumps(d))
        rc, out, err, j = s.pf("import", "/w/tmp/p0b.json", "--install-only", "--json")
        C(rc == 3 and "remove it first" in (j or {}).get("error", ""), "a different profile under an installed name: refused",
          out[:300])
        # W1446 ED1: --replace (the editor's save) writes over the profile of that name — the four-profile cap still holding
        rc, out, err, j = s.pf("import", "/w/tmp/p0b.json", "--install-only", "--replace", "--json")
        C(rc == 0 and (j or {}).get("code") == "installed" and '"another"' in (s.get("etc/omci-ng/models/x_p0.json") or ""),
          "--replace: the profile of that name written over (four installed)", out[:300])
        rc, out, err, j = s.pf("import", "/w/tmp/p4.json", "--install-only", "--replace", "--json")
        C(rc == 3 and "4 profiles" in (j or {}).get("error", "") and not s.exists("etc/omci-ng/models/x_p4.json"),
          "--replace of a name not installed: a fifth, refused", out[:300])
        rc, out, err, j = s.pf("import", "/w/tmp/p0b.json", "--replace", "--json")
        C(rc == 2, "--replace without --install-only: usage", out[:200] + err[-200:])
        # remove: refused while a setting uses it — the model setting, a custom profile's base — the answer naming which
        U = "uci -c /w/etc/config -t /w/tmp/.uci"
        s.sh(U + " set gpon.onu.persona=x_p1 && " + U + " set gpon.u_mine=profile && " + U + " set gpon.u_mine.base=x_p2 && " +
             U + " set gpon.u_two=profile && " + U + " set gpon.u_two.base=x_p1 && " + U + " commit gpon")
        rc, out, err, j = s.pf("remove", "x_p1", "--json")
        C(rc == 3 and (j or {}).get("code") == "in-use" and j.get("named_by") == ["gpon.onu.persona", "gpon.u_two.base"] and
          "gpon.onu.persona and gpon.u_two.base" in j.get("error", "") and s.exists("etc/omci-ng/models/x_p1.json"),
          "remove of the model in use: refused, naming the model setting and the custom profile's base", out[:300])
        rc, out, err, j = s.pf("remove", "x_p2", "--json")
        C(rc == 3 and (j or {}).get("named_by") == ["gpon.u_mine.base"] and s.exists("etc/omci-ng/models/x_p2.json"),
          "remove of a custom profile's base: refused, naming it", out[:300])
        rc, out, err, j = s.pf("list", "--json")
        nb = {p["name"]: p["named_by"] for p in (j or {}).get("profiles") or []}
        C(rc == 0 and nb.get("x_p1") == ["gpon.onu.persona", "gpon.u_two.base"] and nb.get("x_p2") == ["gpon.u_mine.base"] and
          nb.get("x_p3") == [] and j["max"] == 4, "list: what uses each installed model", out[:400])
        s.sh(U + " delete gpon.u_mine && " + U + " delete gpon.u_two && " + U + " delete gpon.onu.persona && " + U + " commit gpon")
        rc, out, err, j = s.pf("remove", "x_p2", "--json")
        C(rc == 0 and (j or {}).get("code") == "removed" and not s.exists("etc/omci-ng/models/x_p2.json"),
          "remove once nothing uses it", out[:200])
        rc, out, err, j = s.pf("remove", "x_none", "--json")
        C(rc == 0 and (j or {}).get("code") == "absent", "remove of an absent profile: no error (a revert repeats it)", out[:200])
        rc, out, err, _ = s.pf("remove", "Bad")
        C(rc == 2, "remove: a name that is no local profile's is a usage error", err[-200:])
    finally:
        s.close()


def g_omcid(a, C, lib):
    s = Sbx(a)
    try:
        status_docs(s)
        s.put("ubus.down", "")
        rc, out, err, j = s.pf("export", "--json")
        C(rc == 6 and (j or {}).get("code") == "omcid-down" and j.get("refused") is None, "no omcid: rc 6", out[:200])
        s.rm("ubus.down")
        rc, out, err, j = s.pf("export", "--json")
        C(rc == 6 and (j or {}).get("code") == "omcid-old", "an omcid without profile_export: rc 6", out[:200])
        # W1446 ED1: `doc NAME` — omcid's resolve under that name through the allow-list writer, no scan; an omcid that cannot
        # resolve it: refused; a NAME outside the grammar: usage
        rc, out, err, j = s.pf("doc", "fgw6", "--json")
        C(rc == 1 and (j or {}).get("ok") is False, "doc: omcid resolves nothing -> failed", out[:200] + err[-200:])
        dev = lib["devices"][0]
        s.put("answer.json", json.dumps(answer_of(a, dev)))
        rc, out, err, j = s.pf("doc", dev["name"], "--json")
        d = json.loads((j or {}).get("text") or "null") if rc == 0 else None
        C(rc == 0 and j.get("origin") == "library" and isinstance(d, dict) and d.get("format") == 4 and
          d.get("kind") == "export" and isinstance(d.get("model"), dict) and "omcid --profile-export --persona " + dev["name"]
          in (s.get("calls.log") or ""), "doc NAME: the export document of omcid's resolve under that name", out[:300] + err[-200:])
        rc, out, err, j = s.pf("doc", "x_my_ont", "--json")
        C(rc == 0 and j.get("origin") == "imported", "doc x_…: origin imported", out[:200])
        rc, out, err, j = s.pf("doc", "bad name!", "--json")
        C(rc == 2, "doc: a NAME outside the grammar: usage", out[:200] + err[-200:])
    finally:
        s.close()


def g_older(a, C, lib):
    """W1334 Part 4: an installed profile an earlier firmware made (format 3) — the listing names it, refused, with the loader's
    one plain reason (persona.json persona.library.local[], matched by its FILE: a refused profile has no name)"""
    s = Sbx(a)
    why = "made by an earlier firmware: make it again on this one"
    try:
        status_docs(s, {"library": {"file": "/usr/share/omci-ng/personas.json", "loaded": True, "error": None, "devices": 1,
                                    "stacks": 0, "local": [{"file": "x_old.json", "name": None, "loaded": False, "error": why}]}})
        s.put("etc/omci-ng/models/x_old.json", json.dumps({"format": 3, "device": {"name": "x_old", "label": "Old box",
                                                                                     "label_values": {"sw_version": "V1"}}}))
        rc, out, err, j = s.pf("list", "--json")
        row = next((p for p in (j or {}).get("profiles") or [] if p.get("name") == "x_old"), None)
        C(rc == 0 and row is not None and row.get("loaded") is False and row.get("error") == why,
          "the listing names an earlier firmware's profile refused, with the one plain reason", out[:300])
    finally:
        s.close()


def g_trial(a, C, lib):
    s = Sbx(a)
    try:
        status_docs(s)
        base = [d for d in lib["devices"] if d["name"] == "fgw6"] or lib["devices"][:1]
        export_file(s, a, base[0], "t.json")
        env = {"OMNG_PROFILE_AGENT": "/w/usr/sbin/agent_standin"}
        s.put("calls.log", "")
        rc, out, err, j = s.pf("import", "/w/tmp/t.json", "--json", env=env)
        argv = [l for l in s.calls().splitlines() if l.startswith("agent ")]
        C(rc == 0 and j and j["ok"] and j["experiment"] == "E7" and j["revert_in_s"] == 300 and j["name"] == "x_fgw6",
          "the trial's reply: the experiment and its revert time", out[:300] + err[-300:])
        C(argv == ["agent try profile:/w/tmp/t.json --keep-if-held --note import x_fgw6 --json"],
          "the journal is asked once: try profile:<full path> --keep-if-held --note import <name>", argv)
        C(s.exists("etc/omci-ng/models/x_fgw6.json"), "the journal installed it through --install-only")
        # the journal's revert: omng profile remove (after the base went back)
        rc, out, err, j = s.pf("remove", "x_fgw6", "--json")
        C(rc == 0 and os.listdir(os.path.join(s.w, "etc/omci-ng/models")) == [],
          "the revert's remove leaves no file")
        # a refusal of the journal: rc 5 with its words
        s.put("agent.refuse", "")
        rc, out, err, j = s.pf("import", "/w/tmp/t.json", "--json", env=env)
        C(rc == 5 and "E3 is open" in (j or {}).get("error", ""), "the journal refuses: rc 5, its reason", out[:300])
        # W1334 part O9 (b): the journal's own code where an owner acts on it (an experiment open), else trial-failed — the
        # reply's members the same either way
        C(rc == 5 and (j or {}).get("code") == "experiment-open" and
          sorted(j) == ["code", "error", "experiment", "name", "ok", "revert_in_s"],
          "the journal refuses: its code experiment-open passed as it gave it, the reply's members unchanged", out[:300])
        s.rm("agent.refuse")
        s.put("agent.fail", "")
        rc, out, err, j = s.pf("import", "/w/tmp/t.json", "--json", env=env)
        C(rc == 5 and (j or {}).get("code") == "trial-failed" and "could not write its record" in (j or {}).get("error", "") and
          sorted(j) == ["code", "error", "experiment", "name", "ok", "revert_in_s"],
          "the journal fails otherwise: trial-failed, its words in error, the reply's members unchanged", out[:300])
        s.rm("agent.fail")
        # no journal installed at all
        rc, out, err, j = s.pf("import", "/w/tmp/t.json", "--json")
        C(rc == 5 and (j or {}).get("code") == "no-trials" and "--install-only" in j.get("error", ""),
          "no journal: rc 5, says how to install without a trial", out[:300])
    finally:
        s.close()


def g_journal(a, C, lib):
    au = a.agent_uc or os.path.join(ONG, "src/agent/agent.uc")
    text = open(au).read() if os.path.exists(au) else ""
    if "profile_expand" not in text:
        C.not_run.append("journal: %s has no profile: target (package A, W1195) — the real journal's trial is NOT RUN" % au)
        return
    assist = a.assist_dir or os.path.join(ONG, "src/assist")
    s = Sbx(a)
    try:
        status_docs(s)
        os.makedirs(os.path.join(s.w, "usr/share/omci-ng/agent"), exist_ok=True)
        shutil.copy(au, os.path.join(s.w, "usr/share/omci-ng/agent/agent.uc"))
        os.makedirs(os.path.join(s.w, "assist"), exist_ok=True)
        for f in os.listdir(assist):
            if f.endswith((".uc", ".json")):
                shutil.copy(os.path.join(assist, f), os.path.join(s.w, "assist", f))
        s.put("etc/config/omci_agent", "config agent 'main'\n\toption enabled '0'\n")
        s.put("etc/init.d/omci_agent", FAKE_INIT, 0o755)
        s.put("proc/sys/kernel/random/boot_id", "abcdef12-3456-7890-abcd-ef1234567890\n")
        base = [d for d in lib["devices"] if d["name"] == "fgw6"] or lib["devices"][:1]
        doc = export_file(s, a, base[0], "t.json")
        s.put("tmp/t.json", json.dumps(doc))
        env = {"OMNG_AGENT_ROOT": "/w", "OMCI_ASSIST_LIB": "/w/assist", "OMNG_AGENT_SELF": "/usr/sbin/omng"}
        U = "uci -c /w/etc/config -t /w/tmp/.uci"
        before = sorted(s.sh(U + " show gpon").stdout.splitlines())
        rc, out, err, j = s.pf("import", "/w/tmp/t.json", "--json", env=env)
        C(rc == 0 and j and j["ok"] and j["experiment"], "the real journal starts the trial", out[:400] + err[-600:])
        during = sorted(s.sh(U + " show gpon").stdout.splitlines())
        C(s.exists("etc/omci-ng/models/x_fgw6.json") and s.uci("gpon.onu.persona") == "x_fgw6" and
          [l for l in during if not l.startswith("gpon.onu.persona=")] == [l for l in before if not l.startswith("gpon.onu.persona=")],
          "the trial: the file installed, the base set, EVERY OTHER OPTION AS IT WAS (an import types no owner option)",
          "\n".join(sorted(set(before) ^ set(during))))
        exp = (j or {}).get("experiment") or "E1"
        r = s.sh("/usr/bin/ucode /w/usr/share/omci-ng/agent/agent.uc revert %s --i-understand --json" % exp, env=env)
        after = sorted(s.sh(U + " show gpon").stdout.splitlines())
        C(r.returncode == 0 and after == before and not s.exists("etc/omci-ng/models/x_fgw6.json") and
          os.listdir(os.path.join(s.w, "etc/omci-ng/models")) == [], "the journal's revert: every option back, the file removed",
          r.stdout[:400] + r.stderr[-400:] + "\n" + "\n".join(sorted(set(before) ^ set(after))))
    finally:
        s.close()


def g_keep(a, C, lib):
    """/etc/omci-ng/models across sysupgrade -b and the restore onto another module"""
    sys.path.insert(0, os.path.join(TOP, "port_scoping", "scripts"))
    try:
        import restore_calibration_check as rcc
    except Exception as e:  # noqa: BLE001 — any import failure is a broken probe of this group
        raise Broken("restore_calibration_check.py cannot be imported: %s" % e)
    rcc.RFS = a.rootfs
    work = tempfile.mkdtemp(prefix="pf_keep_", dir=a.work)
    files = rcc.tree_files()
    bins = {"config_onu": a.omng, "optic": a.omng, "omng": a.omng}
    vb, va = rcc.make_goi(202), rcc.make_goi(101)
    B = rcc.Box(work, "B", files, rcc.ENV_BASE + [("ethaddr", "e8:68:19:00:00:0b"), ("goi_config", vb), ("nSerial", SERIAL),
                                                  ("nPassword", PW_ENV)], bins)
    A = rcc.Box(work, "A", files, rcc.ENV_BASE + [("ethaddr", "e8:68:19:00:00:0a"), ("goi_config", va),
                                                  ("nSerial", "ZQAA00112233")], bins)
    base = [d for d in lib["devices"] if d["name"] == "fgw6"] or lib["devices"][:1]
    ans = answer_of(a, base[0])
    exp = dict({"format": 4, "kind": "export", "made_with": "r681-test"}, **folded(a, base[0])[1])
    exp.update({"based_on": ans["based_on"], "changes": [], "line": {"operator": None, "country": None, "olt": None},
                "verdict": {}})
    for box in (A, B):
        box.put("usr/sbin/omcid", FAKE_OMCID.replace("/w/", "/").encode(), 0o755)
        box.put("calls.log", b"")
    B.put("tmp/t.json", json.dumps(exp).encode())
    rc, out = B.run("omng profile import /tmp/t.json --install-only --json", "install on B")
    C(rc == 0 and '"installed"' in out, "B: the profile installed", out[-400:])
    rc, out = B.run("sysupgrade -l", "sysupgrade -l")
    C(rc == 0 and "/etc/omci-ng/models/x_fgw6.json" in out, "sysupgrade -l (the files a keep-settings upgrade and a backup "
      "carry) lists the profile", out[-400:])
    rc, out = B.run("sysupgrade -b /tmp/backup.tar.gz && tar -tzf /tmp/backup.tar.gz", "sysupgrade -b")
    C(rc == 0 and "etc/omci-ng/models/x_fgw6.json" in out, "sysupgrade -b: the archive carries the profile (ONE file: its "
      "template inline)", out[-600:])
    shutil.copyfile(B.p("tmp/backup.tar.gz"), A.p("tmp/backup.tar.gz"))
    rc, out = A.run("sysupgrade --restore-backup /tmp/backup.tar.gz", "sysupgrade -r on A")
    got, want = A.read("etc/omci-ng/models/x_fgw6.json"), B.read("etc/omci-ng/models/x_fgw6.json")
    C(rc == 0 and got is not None and got == want, "the restore onto ANOTHER module: the profile arrives byte for byte",
      out[-600:])
    try:
        rep = json.loads(A.read("etc/omci-ng/restore_report.json") or b"null")
    except ValueError:
        rep = None
    ue = (rep or {}).get("unit_env") or rep or {}
    C(isinstance(rep, dict) and (ue.get("unit") or {}).get("same") is False and
      not [p for p in (ue.get("files") or {}).get("kept_own", []) if "profiles" in p],
      "the restore ran through omng unit_env restore, judged ANOTHER module, and kept no profile back as this module's own",
      json.dumps(rep)[:400])
    t = (got or b"").decode(errors="replace")
    C(got and not leaked(t) and "e8:68:19:00:00:0b" not in t, "no credential of the archive's module with it")
    rc, out = A.run("omng profile list --json", "list on A")
    C(rc == 0 and '"x_fgw6"' in out, "A lists the restored profile", out[-300:])
    shutil.rmtree(work, ignore_errors=True)


def mibdump_bin():
    """this tree's host omcid_mibdump (its make rule) -> the binary"""
    r = subprocess.run(["make", "-s", "--no-print-directory", "-C", ONG, "build/host/omcid_mibdump"], capture_output=True,
                       text=True)
    p = os.path.join(ONG, "build", "host", "omcid_mibdump")
    if r.returncode or not os.path.isfile(p):
        raise Broken("omcid_mibdump did not build: %s" % (r.stdout + r.stderr).strip()[-400:])
    return p


def in_force(md, root):
    """the daemon's start on a unit root (omcid_mibdump --root): (its model in force, its MIB: the `me` lines); BROKEN when the
    library did not load"""
    r = subprocess.run([md, "--root", root], capture_output=True, text=True)
    lines = r.stdout.splitlines()
    lib = [l for l in lines if l.startswith("library ")]
    if r.returncode or not lib or lib[0].split()[1] != "1":
        raise Broken("omcid_mibdump on %s: rc %d, %s %s" % (root, r.returncode, (lib or ["no library line"])[0],
                                                             r.stderr.strip()[-300:]))
    per = next((l.split()[1] for l in lines if l.startswith("persona ")), None)
    return per, [l for l in lines if l.startswith("me ")]


def g_upgrade(a, C, lib):
    """an installed rows model in force across a keep-settings upgrade onto itself and a restore from its own backup"""
    sys.path.insert(0, os.path.join(TOP, "port_scoping", "scripts"))
    try:
        import restore_calibration_check as rcc
    except Exception as e:  # noqa: BLE001 — any import failure is a broken probe of this group
        raise Broken("restore_calibration_check.py cannot be imported: %s" % e)
    rcc.RFS = a.rootfs
    md = mibdump_bin()
    work = tempfile.mkdtemp(prefix="pf_upgrade_", dir=a.work)
    files = rcc.tree_files()
    bins = {"config_onu": a.omng, "optic": a.omng, "omng": a.omng}
    env = rcc.ENV_BASE + [("ethaddr", "e8:68:19:00:00:0b"), ("goi_config", rcc.make_goi(202)), ("nSerial", SERIAL),
                          ("nPassword", PW_ENV)]
    cleaner = open(os.path.join(ONG, "src", "config_onu", "files", "gpon_config_migrate"), "rb").read()
    stub = open(os.path.join(ONG, "src", "config_onu", "files", "96_gpon_config_migrate"), "rb").read()
    row = b"profile\tprofiles\t"
    if cleaner.count(row) != 1:
        raise Broken("the cleaner's profile row (%r) is not found exactly once" % row)
    mutant = cleaner.replace(row, b"profile\tmodels\t")

    def unit(name, clean):
        """a box of the image with THIS tree's omng, cleaner, library and its documents (the image the upgrade installs)"""
        u = rcc.Box(work, name, files, env, bins)
        u.put("usr/sbin/omcid", FAKE_OMCID.replace("/w/", "/").encode(), 0o755)
        u.put("calls.log", b"")
        u.put("usr/libexec/omci-ng/gpon_config_migrate", clean, 0o755)
        u.put("etc/uci-defaults/96_gpon_config_migrate", stub, 0o755)
        u.put("usr/share/omci-ng/personas.json", open(a.library, "rb").read())
        for sub in ("oem_tables", "mib_rows"):
            dst = u.p("usr/share/omci-ng/" + sub)
            shutil.rmtree(dst, ignore_errors=True)
            shutil.copytree(os.path.join(os.path.dirname(a.library), sub), dst)
        for t in glob.glob(os.path.join(a.persona_dir, "*.ini")):
            u.put("usr/share/omci-ng/persona/" + os.path.basename(t), open(t, "rb").read())
        return u

    base = [d for d in lib["devices"] if d["name"] == "g010g_d" and d.get("mib_rows")]
    if not base:
        raise Broken("the library has no G-010G-D with its rows model (the rows device this group installs)")
    name, doc = folded(a, base[0])
    exp = dict({"format": 4, "kind": "export", "made_with": "r684-test"}, **doc)
    exp.update({"based_on": {"name": base[0]["name"], "key": None, "label": base[0].get("label")}, "changes": [],
                "line": {"operator": None, "country": None, "olt": None}, "verdict": {}})
    rel = "etc/omci-ng/models/%s.json" % name
    U = unit("U", cleaner)
    U.put("tmp/t.json", json.dumps(exp).encode())
    U.put("etc/omci-ng/profiles/x_old.json", json.dumps({"format": 3, "device": {"name": "x_old", "label": "Old box"}}).encode())
    U.put("etc/omci-ng/profiles/x_old.ini", b"# r682's template beside its document\n")
    rc, out = U.run("omng profile import /tmp/t.json --install-only --json && uci set gpon.onu.persona=%s && uci commit gpon"
                    % name, "install and choose")
    want = U.read(rel)
    per, mib0 = in_force(md, U.root)
    C(rc == 0 and want and per == name and mib0, "before: the installed rows model %s is in force (THE loader and resolver on "
      "the unit's files), its MIB built" % name, "rc %s, model in force %s, %d MEs: %s" % (rc, per, len(mib0), out[-300:]))
    rc, out = U.run("sysupgrade -b /tmp/keep.tgz", "the keep-settings archive")
    if rc:
        raise Broken("sysupgrade -b: rc %d %s" % (rc, out[-300:]))

    def upgrade(name_, clean):
        v = unit(name_, clean)
        shutil.copyfile(U.p("tmp/keep.tgz"), v.p("tmp/keep.tgz"))
        r, o = v.run("tar -xzf /tmp/keep.tgz -C / && /etc/uci-defaults/96_gpon_config_migrate", "the upgraded image's first "
                     "boot")
        return v, r, o
    V, rc, out = upgrade("V", cleaner)
    got = V.read(rel)
    C(rc == 0 and got == want, "the keep-settings upgrade onto itself: the installed model arrives byte for byte", out[-400:])
    per, mib1 = in_force(md, V.root)
    C(per == name and mib1 == mib0, "... and it is IN FORCE after the upgrade, its MIB equal to before (%d MEs)" % len(mib0),
      "model in force %s, MIB %s" % (per, "equal" if mib1 == mib0 else "differs"))
    C(V.read("etc/omci-ng/profiles/x_old.json") is None and V.read("etc/omci-ng/profiles/x_old.ini") is None,
      "... and the r682 profiles pair beside it is removed (the control that the cleaner ran: the directory is its alone)")
    rc, out = V.run("sysupgrade -b /tmp/own.tgz && rm -f /%s && sysupgrade --restore-backup /tmp/own.tgz" % rel,
                    "the restore from its own backup")
    got = V.read(rel)
    C(rc == 0 and got == want, "the restore from its own backup (the file removed first): the model arrives byte for byte",
      out[-400:])
    per, mib2 = in_force(md, V.root)
    C(per == name and mib2 == mib0, "... and it is IN FORCE after the restore, its MIB equal to before",
      "model in force %s, MIB %s" % (per, "equal" if mib2 == mib0 else "differs"))
    W, rc, out = upgrade("W", mutant)
    per, _m = in_force(md, W.root)
    C(W.read(rel) is None and per != name, "CONTROL: a cleaner aimed at models/ empties it — the model is gone and not in force "
      "(the probe sees the loss)", "file %s, model in force %s" % ("kept" if W.read(rel) is not None else "gone", per))
    shutil.rmtree(work, ignore_errors=True)


def g_try(a, C, lib):
    s = Sbx(a)
    try:
        status_docs(s)
        env = {"OMNG_PROFILE_AGENT": "/w/usr/sbin/try_standin"}
        U = "uci -c /w/etc/config -t /w/tmp/.uci"
        s.sh(U + " set gpon.u_t=profile && " + U + " set gpon.onu.persona=u_t && " + U + " commit gpon")
        s.put("tmp/d.json", json.dumps({"gpon.onu.omcc_version": "162", "gpon.onu.uni_type": "",
                                        "gpon.u_t.answer": ["84.set.65535=0", "65530.get=0"]}))
        s.put("calls.log", "")
        rc, out, err, j = s.pf("try", "/w/tmp/d.json", "--json", env=env)
        argv = [l for l in s.calls().splitlines() if l.startswith("agent ")]
        C(rc == 0 and j and j.get("ok") is True and j.get("id") == "E9" and j.get("trial", {}).get("revert_in_s") == 300,
          "try: the journal's reply as it is", out[:300] + err[-300:])
        C(argv == ["agent try uci:gpon.onu.omcc_version=162 uci:gpon.onu.uni_type= uci:gpon.u_t.answer= "
                   "uci:gpon.u_t.answer+=84.set.65535=0 uci:gpon.u_t.answer+=65530.get=0 --keep-if-held "
                   "--note the ONT profile page --json"],
          "try: the journal's words — a scalar, an unset option, a list emptied then item by item — kept if the line holds",
          argv)
        s.put("calls.log", "")
        rc, out, err, j = s.pf("try", "/w/tmp/d.json", "--dry-run", "--i-understand", "--json", env=env)
        argv = [l for l in s.calls().splitlines() if l.startswith("agent ")]
        C(rc == 0 and j and j.get("code") == "dry-run" and len(argv) == 1 and argv[0].endswith(" --dry-run --i-understand --json"),
          "try --dry-run --i-understand: passed on, the dry run's reply", argv)
        # a key of a custom profile the model setting does not name: refused before the journal writes it (the preview's rule)
        s.put("tmp/other.json", json.dumps({"gpon.u_x.answer": ["84.set.65535=0"]}))
        s.put("calls.log", "")
        rc, out, err, j = s.pf("try", "/w/tmp/other.json", "--json", env=env)
        C(rc == 3 and j and "gpon.u_x.answer" in j.get("error", "") and "u_t" in j.get("error", "") and "agent " not in s.calls(),
          "try: a key of another custom profile is refused, naming both, and the journal is never asked", out[:300])
        s.put("tmp/own.json", json.dumps({"gpon.onu.persona": "u_x", "gpon.u_x.answer": ["84.set.65535=0"]}))
        s.put("calls.log", "")
        rc, out, err, j = s.pf("try", "/w/tmp/own.json", "--json", env=env)
        C(rc == 0 and "agent try uci:gpon.onu.persona=u_x" in s.calls(), "try: the draft's own model setting names the section: "
          "taken", out[:300] + s.calls()[-300:])
        s.put("tmp/bad.json", json.dumps({"gpon.onu.nSerial": SERIAL}))
        s.put("calls.log", "")
        rc, out, err, j = s.pf("try", "/w/tmp/bad.json", "--json", env=env)
        C(rc == 3 and j and "not an option of the identity" in j.get("error", "") and "agent " not in s.calls(),
          "try: an option outside the identity is refused and the journal is never asked", out[:300])
        s.put("tmp/empty.json", "{}")
        rc, out, err, j = s.pf("try", "/w/tmp/empty.json", "--json", env=env)
        C(rc == 3 and j and "nothing to try" in j.get("error", ""), "try: an empty draft is refused", out[:300])
    finally:
        s.close()


def g_choose(a, C, lib):
    """the agent choosing an installed model (try profile:x_NAME): the base alone changes, every owner option stays"""
    au = a.agent_uc or os.path.join(ONG, "src/agent/agent.uc")
    text = open(au).read() if os.path.exists(au) else ""
    if "profile_expand" not in text:
        C.not_run.append("choose: %s has no profile: target — the real journal's choice is NOT RUN" % au)
        return
    assist = a.assist_dir or os.path.join(ONG, "src/assist")
    # the option validator (config_onu key_check) asks the image's /usr/sbin/omcid for the library's names: the stand-in there
    # too, so the installed model (/w/etc/omci-ng/models) is a device of the library as on the unit
    fake = os.path.join(a.work, "omcid_names_%d.sh" % os.getpid())
    with open(fake, "w") as f:
        f.write(FAKE_OMCID)
    os.chmod(fake, 0o755)
    s = Sbx(a, binds=[(fake, "/usr/sbin/omcid")])
    try:
        status_docs(s)
        os.makedirs(os.path.join(s.w, "usr/share/omci-ng/agent"), exist_ok=True)
        shutil.copy(au, os.path.join(s.w, "usr/share/omci-ng/agent/agent.uc"))
        os.makedirs(os.path.join(s.w, "assist"), exist_ok=True)
        for f in os.listdir(assist):
            if f.endswith((".uc", ".json")):
                shutil.copy(os.path.join(assist, f), os.path.join(s.w, "assist", f))
        s.put("etc/config/omci_agent", "config agent 'main'\n\toption enabled '0'\n")
        s.put("etc/init.d/omci_agent", FAKE_INIT, 0o755)
        s.put("proc/sys/kernel/random/boot_id", "abcdef12-3456-7890-abcd-ef1234567890\n")
        U = "uci -c /w/etc/config -t /w/tmp/.uci"
        # the owner's settings: the OMCC version (160), a port type and a label — each stays his under the model chosen
        s.sh(U + " set gpon.onu.uni_type=veip && " + U + " set gpon.onu.vendor_id=MINE && " + U + " commit gpon")
        base = [d for d in lib["devices"] if d["name"] == "fgw6"] or lib["devices"][:1]
        doc = export_file(s, a, base[0], "t.json")
        doc["device"]["name"] = "x_kept"
        s.put("tmp/k.json", json.dumps(doc))
        rc, out, err, j = s.pf("import", "/w/tmp/k.json", "--install-only", "--json")
        if rc != 0:
            raise Broken("choose: the install failed (rc %s): %s" % (rc, (out + err)[-400:]))
        env = {"OMNG_AGENT_ROOT": "/w", "OMCI_ASSIST_LIB": "/w/assist", "OMNG_AGENT_SELF": "/usr/sbin/omng"}
        full = sorted(s.sh(U + " show gpon").stdout.splitlines())
        r = s.sh("/usr/bin/ucode /w/usr/share/omci-ng/agent/agent.uc try profile:x_kept --json", env=env)
        try:
            jt = json.loads(r.stdout)
        except ValueError:
            jt = None
        after = sorted(s.sh(U + " show gpon").stdout.splitlines())
        C(r.returncode == 0 and jt and jt.get("ok") is True and [c.get("target") for c in jt.get("changes") or []] ==
          ["uci:gpon.onu.persona"], "the agent's try profile:x_kept: one change, the base", r.stdout[:400] + r.stderr[-400:])
        C(s.uci("gpon.onu.persona") == "x_kept" and [l for l in after if not l.startswith("gpon.onu.persona=")] ==
          [l for l in full if not l.startswith("gpon.onu.persona=")],
          "the agent's choice: the base alone, every owner option stays (the OMCC version, the port type, the label)",
          "\n".join(sorted(set(full) ^ set(after))))
        exp = (jt or {}).get("id") or "E1"
        r = s.sh("/usr/bin/ucode /w/usr/share/omci-ng/agent/agent.uc revert %s --i-understand --json" % exp, env=env)
        C(r.returncode == 0 and sorted(s.sh(U + " show gpon").stdout.splitlines()) == full,
          "the revert restores every option", r.stdout[:300] + r.stderr[-300:])
    finally:
        s.close()


def profile_rt_bin(a):
    """this tree's host profile_rt (tools/corpus/profile_roundtrip.py build: THE resolver omcid runs, on a unit root)"""
    import importlib.util
    spec = importlib.util.spec_from_file_location("pr_for_profile_test", os.path.join(ONG, "tools", "corpus",
                                                                                      "profile_roundtrip.py"))
    pr = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(pr)
    try:
        return pr.build(os.path.join(a.work, "profile_rt"))
    except pr.Broken as e:
        raise Broken(str(e))


FAKE_FW_PRINTENV_ROOT = FAKE_FW_PRINTENV.replace("/w/", "/")
# a stand-in ubus for the "running on older files" state: omcid answers every call with an OLD document (another model, other
# values) — what a daemon that read the files before the change holds; the plan must not move (it asks no daemon)
FAKE_UBUS_STALE = r'''#!/bin/sh
[ "$1" = -t ] && shift 2
echo "ubus $*" >> /calls.log
[ -f /ubus.up ] || exit 4
[ "$2" = omcid ] && { cat /stale.json; exit 0; }
exit 253
'''


class PlanBox:
    """an image box with THIS tree's MIPS omcid at /usr/sbin/omcid and its library over /usr/share/omci-ng: the applet at root /
    (no OMNG_PROFILE_ROOT) asks the REAL loader's one-shot `omcid --check-profile STAGED --resolve`; the unit is the box's /etc"""

    def __init__(self, a, lib_dir, name):
        self.a, self.L = a, lib_dir
        d = os.path.join(a.work, "planbox_" + name)
        os.makedirs(d, exist_ok=True)
        fw, ub = os.path.join(d, "fw_printenv"), os.path.join(d, "ubus")
        for p, t in ((fw, FAKE_FW_PRINTENV_ROOT), (ub, FAKE_UBUS_STALE)):
            with open(p, "w") as f:
                f.write(t)
            os.chmod(p, 0o755)
        try:
            self.box = ImageBox(a.rootfs, extra_binds=[(a.omng, "/usr/sbin/omng"), (a.omcid, "/usr/sbin/omcid"),
                                                       (lib_dir, "/usr/share/omci-ng"), (fw, "/usr/sbin/fw_printenv"),
                                                       (ub, "/bin/ubus")], work=d, netns=True)
        except BoxBroken as e:
            raise Broken(str(e))
        self.box.write("env.txt", ENV_TXT)
        self.box.write("calls.log", "")
        os.makedirs(self.box.p("etc/omci-ng/models"), exist_ok=True)
        shutil.copytree(os.path.join(a.rootfs, "etc", "mibs"), self.box.p("etc/mibs"), dirs_exist_ok=True)
        self.gpon(GPON_CONFIG)

    def gpon(self, text):
        self.box.write("etc/config/gpon", text)
        self.text = text

    def pf(self, *args):
        r = self.box.run("/usr/sbin/omng profile " + " ".join(shlex.quote(x) for x in args), timeout=300)
        if r.returncode is None:
            raise Broken("omng profile %s timed out" % " ".join(args))
        try:
            j = json.loads(r.stdout) if "--json" in args and r.stdout.strip() else None
        except ValueError:
            j = None
        return r.returncode, r.stdout, r.stderr, j

    def close(self):
        self.box.close()


def lib_dir_for(a, broken=False):
    """the library as the image installs it under /usr/share/omci-ng (personas.json, persona/, oem_tables/, mib_rows/)"""
    d = os.path.join(a.work, "planlib_broken" if broken else "planlib")
    if os.path.isdir(d):
        return d
    os.makedirs(d)
    if broken:
        with open(os.path.join(d, "personas.json"), "w") as f:
            f.write("{}")
        return d
    shutil.copyfile(a.library, os.path.join(d, "personas.json"))
    for sub in ("oem_tables", "mib_rows"):
        src = os.path.join(os.path.dirname(a.library), sub)
        if os.path.isdir(src):
            shutil.copytree(src, os.path.join(d, sub))
    shutil.copytree(a.persona_dir, os.path.join(d, "persona"))
    return d


def onu_set(text, opts):
    """GPON_CONFIG's onu section with opts {option: value} set (each `option K 'V'` line replaced or added)"""
    lines = text.split("\n")
    for k, v in opts.items():
        lines = [l for l in lines if not re.match(r"^\s*option %s " % re.escape(k), l)]
        i = lines.index("config onu 'onu'") + 1
        lines.insert(i, "\toption %s '%s'" % (k, v))
    return "\n".join(lines)


def export_doc(a, dev, name=None, drop_cells=()):
    """an export document of the shipped device dev as the applet's writer leaves it (its template and rows inline), the
    cells of drop_cells left out of its model"""
    n, doc = folded(a, dev)
    doc = copy.deepcopy(doc)
    for c in drop_cells:
        (doc["model"].get("cells") or {}).pop(c, None)
    if name:
        doc["device"]["name"] = doc["device"]["model"] = doc["model"]["id"] = name
    e = dict({"format": 4, "kind": "export", "made_with": "r684-test"}, **doc)
    e.update({"based_on": {"name": dev["name"], "key": None, "label": dev.get("label")}, "changes": [],
              "line": {"operator": None, "country": None, "olt": None}, "verdict": {}})
    return e


def status_of(a, rt, pb, name, gpon_text):
    """THE status after the import and its trial: this tree's host resolver (profile_rt resolve) on a unit root holding the same
    library, templates and settings as the box, the installed file copied from the box, gpon.onu.persona = name (the one write)"""
    R = os.path.join(a.work, "planroot")
    shutil.rmtree(R, ignore_errors=True)
    shutil.copytree(pb.L, os.path.join(R, "usr/share/omci-ng"))
    shutil.copytree(os.path.join(a.rootfs, "etc", "mibs"), os.path.join(R, "etc/mibs"))
    shutil.copytree(pb.box.p("etc/omci-ng/models"), os.path.join(R, "etc/omci-ng/models"))
    os.makedirs(os.path.join(R, "etc/config"))
    with open(os.path.join(R, "etc/config/gpon"), "w") as f:
        f.write(onu_set(gpon_text, {"persona": name}))
    r = subprocess.run([rt, "resolve", "--root", R], capture_output=True, text=True)
    try:
        return json.loads(r.stdout)["persona"]
    except (ValueError, KeyError, TypeError):
        raise Broken("plan: profile_rt resolve on the unit root: rc %d %s" % (r.returncode, (r.stdout + r.stderr)[-400:]))


def g_plan(a, C, lib):
    """W1432 §5 (part P1b): THE PLAN AGAINST THE STATUS — the plan's overrides[] made BEFORE the install (THE loader's one-shot
    resolving the candidate) == the status's cells[] rows with `same` false AFTER the install and the choice (THE resolver on the
    unit's files), member for member, by id; with omcid stopped and with it "running on older files" (a daemon answering stale
    documents, a stale persona.json): the same plan. Cases: the common cells alone (two rows or more); a SHAPE case (the owner's
    port type unlike the model's service point, a slot set, the IP hosts EQUAL to what the layers give and so not listed); a
    model that states no 257.2 under a family that does. Then each refusal by name."""
    rt = profile_rt_bin(a)
    L = lib_dir_for(a)
    devs = {d["name"]: d for d in lib["devices"]}
    pb = PlanBox(a, L, "main")
    try:
        def plan_both(path, what):
            """the plan with omcid stopped, then "running on older files": the same document, or a FAIL"""
            for f in ("ubus.up", "stale.json", "var/run/omci-ng/persona.json"):
                if os.path.exists(pb.box.p(f)):
                    os.unlink(pb.box.p(f))
            rc, out, err, p1 = pb.pf("import", path, "--plan", "--json")
            if rc != 0 or not p1:
                C(False, "%s: the plan's overrides[] (before the install): there is no plan (rc %s)" % (what, rc), (out + err)[-500:])
                return None
            stale = json.dumps({"persona": {"v": 2, "name": "fgw6", "cells": [{"id": "vendor_id", "same": False, "owner": {},
                                                                                "model": {}}]}})
            pb.box.write("stale.json", stale)
            pb.box.write("ubus.up", "")
            pb.box.write("var/run/omci-ng/persona.json", stale)
            rc, out, err, p2 = pb.pf("import", path, "--plan", "--json")
            C(rc == 0 and p2 == p1, "%s: the plan with omcid running on older files == the plan with it stopped (it asks no "
              "daemon)" % what, (out + err)[-300:])
            return p1

        def case(what, dev, gpon_opts, drop_cells=(), floor=2, want=None, absent=()):
            """one proof case: (the plan, the status's same-false rows) — the plan BEFORE the install, the status AFTER"""
            pb.gpon(onu_set(GPON_CONFIG, gpon_opts))
            for f in os.listdir(pb.box.p("etc/omci-ng/models")):
                os.unlink(os.path.join(pb.box.p("etc/omci-ng/models"), f))
            doc = export_doc(a, devs[dev], drop_cells=drop_cells)
            pb.box.write("tmp/c.json", json.dumps(doc))
            plan = plan_both("/tmp/c.json", what)
            if plan is None:
                return None, None
            rc, out, err, j = pb.pf("import", "/tmp/c.json", "--install-only", "--json")
            if rc != 0:
                raise Broken("plan %s: the install failed: %s" % (what, (out + err)[-300:]))
            per = status_of(a, rt, pb, plan["name"], pb.text)
            if per.get("name") != plan["name"]:
                raise Broken("plan %s: the model in force is %s, not the installed %s" % (what, per.get("name"), plan["name"]))
            status = [{"id": c["id"], "owner": c.get("owner"), "model": c.get("model")} for c in per.get("cells") or []
                      if c.get("same") is False]
            ids = [r["id"] for r in plan.get("overrides") or []]
            if len(ids) < floor:
                raise Broken("plan %s: the plan names %d override(s) %s, under the case's floor of %d: it measures nothing" % (
                    what, len(ids), ids, floor))
            C(plan["overrides"] == status, "%s: the plan's overrides[] (before the install) == the status's cells[] rows with "
              "same false (after the install and the choice), member for member: %s" % (what, ", ".join(ids)),
              "plan %s\nstatus %s" % (json.dumps(plan["overrides"])[:900], json.dumps(status)[:900]))
            C(all((r.get("owner") or {}).get("store") == "unit" for r in plan["overrides"]), "%s: every override is the unit's "
              "(store unit: no custom profile is in force under the model the import names)" % what)
            if want:
                C(set(want) <= set(ids), "%s: the plan names %s" % (what, ", ".join(want)), ids)
            for x in absent:
                C(x not in ids, "%s: %s equal to what the layers give is not listed" % (what, x), ids)
            print("  plan %s: overrides %s" % (what, ", ".join(ids)))
            return plan, per

        # (1) THE COMMON CELLS ALONE: a vendor ID and an ONT version the model does not state so, an image-0 version (image 1
        # takes it, R3), the model's own equipment ID (the same: not listed)
        eq = ((devs["fgw6"].get("cells") or {}).get("257.1") or {}).get("text")
        o1 = {"vendor_id": "ZQXY", "ont_version": "ZQVER1", "omcid_version": "ZQSW0001"}
        if eq:
            o1["equipment_id"] = eq
        case("common cells", "fgw6", o1, floor=2, want=["vendor_id", "ont_version", "sw_version_0"],
             absent=("equipment_id",) if eq else ())
        # (2) THE SHAPE CASE: the model's own port type read from THE resolver (the precondition from data), the owner's the
        # other; a slot set; the IP hosts 1 — what the layers give with none stated (not listed)
        pb.gpon(GPON_CONFIG)
        for f in os.listdir(pb.box.p("etc/omci-ng/models")):
            os.unlink(os.path.join(pb.box.p("etc/omci-ng/models"), f))
        pb.box.write("tmp/c.json", json.dumps(export_doc(a, devs["fgw6"])))
        pb.pf("import", "/tmp/c.json", "--install-only", "--json")
        per0 = status_of(a, rt, pb, "x_fgw6", GPON_CONFIG)
        mu = next(((c.get("model") or {}).get("value") for c in per0.get("cells") or [] if c["id"] == "shape.uni_type"), None)
        if mu not in ("pptp", "veip"):
            raise Broken("plan: the model's port type is not known (%r): the shape case cannot be made" % mu)
        case("shape", "fgw6", {"uni_type": "veip" if mu == "pptp" else "pptp", "pon_slot": "3", "ip_hosts": "1"}, floor=2,
             want=["shape.uni_type", "shape.pon_slot"], absent=("shape.ip_hosts",))
        # (3) A MODEL THAT STATES NO 257.2 UNDER A FAMILY THAT DOES: the OMCC version 160 the unit sets against the family's
        fdev = next((n for n in ("hwtc_hg8240h", "hwtc_hg8120h", "hwtc_eg8010hv6", "hwtc_hg8245q2") if n in devs), None)
        if not fdev:
            raise Broken("plan: no shipped model states no 257.2 under the huawei family (the family case's device)")
        plan, per = case("family 257.2", fdev, {"omcc_version": "160"}, floor=1, want=["omcc"])
        om = next((r for r in (plan or {}).get("overrides") or [] if r["id"] == "omcc"), {})
        C((om.get("model") or {}).get("source") == "family", "family 257.2: the omcc row's model half is the family's (as the "
          "status shows it)", om)

        # (4) THE REFUSALS, by name — none writes anything
        pb.gpon(GPON_CONFIG)
        for f in os.listdir(pb.box.p("etc/omci-ng/models")):
            os.unlink(os.path.join(pb.box.p("etc/omci-ng/models"), f))
        good = export_doc(a, devs["fgw6"])
        for i in range(4):
            pb.box.write("tmp/p%d.json" % i, json.dumps(export_doc(a, devs["fgw6"], name="x_p%d" % i)))
            pb.pf("import", "/tmp/p%d.json" % i, "--install-only", "--json")
        pb.box.write("tmp/c.json", json.dumps(good))
        rc, out, err, j = pb.pf("import", "/tmp/c.json", "--plan", "--json")
        C(rc == 3 and "4 model documents are installed already" in (j or {}).get("error", "") and
          not os.path.exists(pb.box.p("etc/omci-ng/models/x_fgw6.json")),
          "refused: a fifth document, by name", out[:300] + err[-200:])
        for i in range(4):
            os.unlink(pb.box.p("etc/omci-ng/models/x_p%d.json" % i))
        bad = copy.deepcopy(good)
        bad["model"]["policy"] = {"behaviours": ["no_such_behaviour"]}
        pb.box.write("tmp/bad.json", json.dumps(bad))
        rc, out, err, j = pb.pf("import", "/tmp/bad.json", "--plan", "--json")
        C(rc == 3 and "no_such_behaviour" in (j or {}).get("error", ""), "refused: a document the loader refuses, its reason",
          out[:300])
        rdev = next((d for d in lib["devices"] if d["name"] == "g010g_d" and d.get("mib_rows")), None)
        if rdev:
            rows = export_doc(a, rdev)
            rows["model"]["rows_in_force"] = ["model"]
            pb.box.write("tmp/rows.json", json.dumps(rows))
            rc, out, err, j = pb.pf("import", "/tmp/rows.json", "--plan", "--json")
            C(rc == 3 and "rows_in_force" in (j or {}).get("error", ""), "refused: a document the ATTACH refuses (its rows "
              "naming an evidence class no row is), its reason", out[:300])
        else:
            C.not_run.append("plan: the attach refusal — no G-010G-D rows model in the library")
        # (W1334 part P1d: import scans the file FIRST — with the settings unreadable this unit's values cannot be learned, so the
        #  import fails closed before the loader is asked; the loader's own answer on the same settings is asked of omcid, on the
        #  device file the import installs: made first, with the settings readable, and taken out again)
        rc, out, err, j = pb.pf("import", "/tmp/c.json", "--install-only", "--json")
        inst = pb.box.p("etc/omci-ng/models/x_fgw6.json")
        made = rc == 0 and os.path.exists(inst)
        if made:
            shutil.copy(inst, pb.box.p("tmp/x_fgw6.json"))
            os.unlink(inst)
        C(made, "the device file for the loader's own check is made (import --install-only)", out[:300] + err[-200:])
        pb.gpon("config onu 'onu\n\toption broken\n")
        rc, out, err, j = pb.pf("import", "/tmp/c.json", "--plan", "--json")
        C(rc == 1 and "cannot be searched" in (j or {}).get("error", "") and "persona" not in out,
          "the settings unreadable: the import fails closed before the loader (its scan cannot learn this unit's values), no plan",
          out[:300])
        r = pb.box.run("/usr/sbin/omcid --check-profile /tmp/x_fgw6.json --resolve; echo RC=$?", timeout=120)
        C("RC=2" in r.stdout and "could not be checked" in r.stdout, "the settings unreadable: the loader's one-shot could not "
          "check it (omcid rc 2), no plan", r.stdout[-300:])
        pb.gpon(GPON_CONFIG)
        r = pb.box.run("/usr/sbin/omcid --check-profile /tmp/c.json --resolv; echo RC=$?", timeout=120)
        C("RC=2" in r.stdout, "omcid --check-profile FILE with another word: usage, rc 2", r.stdout[-200:])
        C(os.listdir(pb.box.p("etc/omci-ng/models")) == [], "no refusal and no plan installed anything")
    finally:
        pb.close()
    # the library not loaded (a box whose shipped library is no library)
    pb = PlanBox(a, lib_dir_for(a, broken=True), "nolib")
    try:
        pb.box.write("tmp/c.json", json.dumps(export_doc(a, devs["fgw6"])))
        rc, out, err, j = pb.pf("import", "/tmp/c.json", "--plan", "--json")
        C(rc == 3 and j and j.get("ok") is False and "persona" not in out, "refused: the library not loaded, no plan",
          out[:300] + err[-200:])
    finally:
        pb.close()


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--omng", required=True)
    ap.add_argument("--omcid", help="the MIPS omcid the plan group runs (default: build/mips/omcid of this tree)")
    ap.add_argument("--rootfs", required=True)
    ap.add_argument("--library", required=True)
    ap.add_argument("--persona-dir", required=True)
    ap.add_argument("--work")
    ap.add_argument("--groups")
    ap.add_argument("--agent-uc")
    ap.add_argument("--assist-dir")
    ap.add_argument("-v", action="store_true")
    try:
        a = ap.parse_args()
    except SystemExit as e:
        sys.exit(0 if e.code == 0 else 3)
    a.omng = os.path.abspath(a.omng)
    a.omcid = os.path.abspath(a.omcid or os.path.join(ONG, "build", "mips", "omcid"))
    groups = a.groups.split(",") if a.groups else list(GROUPS)
    if set(groups) - set(GROUPS):
        print("usage: unknown group(s) %s; known: %s" % (sorted(set(groups) - set(GROUPS)), ", ".join(GROUPS)))
        sys.exit(3)
    if not a.work:
        a.work = tempfile.mkdtemp(prefix="pf_test_")
    os.makedirs(a.work, exist_ok=True)
    a.work = os.path.abspath(a.work)
    C = Checks(a.v)
    try:
        lib = library(a)
        for g in groups:
            C.group = g
            n0, b0 = C.n, C.bad
            globals()["g_" + g](a, C, lib)
            print("%-10s %d checks, %d failed" % (g, C.n - n0, C.bad - b0))
    except Broken as e:
        print("BROKEN PROBE: %s" % e)
        sys.exit(2)
    for l in C.not_run:
        print("NOT RUN — " + l)
    print("profile_test: %d checks, %d failed%s" % (C.n, C.bad, (", %d group(s) not run" % len(C.not_run)) if C.not_run else ""))
    sys.exit(1 if C.bad else 0)


if __name__ == "__main__":
    main()
