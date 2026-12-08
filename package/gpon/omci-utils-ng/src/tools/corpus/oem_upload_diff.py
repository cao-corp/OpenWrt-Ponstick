#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""oem_upload_diff.py — W1440 S0 (TASKS #865) THE MEASURE: how far the MIB upload a shipped device presents is from its OEM's,
record for record — by name and, where the identity applies the device, by identity.

    oem_upload_diff.py DEVICE [--tree T] [--json OUT] [--jobs N] [--absent-ok] [-v]
    oem_upload_diff.py --all [--tree T] [--json OUT] [--jobs N] [--absent-ok] [--register FILE] [--write-register]
    oem_upload_diff.py --candidate EXPORT [--tree T] [--json OUT] [--jobs N] [-v]
    oem_upload_diff.py --selftest [--tree T]

HOW: the tree's library (src/presets) is compiled to a scratch directory (decode_compile_check's _write_lib); every build is the
daemon's host build — decode_compile_check's harness (omcid_mibdump, src/omcid/mibequiv/mibdump.c) over a unit root laid by
profile_roundtrip.make_root, with `--lan-mode 15`: the LAN port configured as a unit's bring-up leaves it (without it ME 11's
init hides the PPTP and a PPTP build uploads one record fewer than a unit — W1440 S0's finding, mibdump.c). Per device: every
mode its model states (the kept OLT laid by profile_roundtrip.olt_for, the mode read back from the persona document) x both
port types (pptp, veip), BY NAME (gpon.onu.persona) and, for a device with a match list, BY IDENTITY (gpon.onu.vendor_id +
equipment_id: its first match). Our records are the dump's `upload` lines (mibdump_rows.upload_records).
THE REFERENCE: oem_upload_refs.json beside this tool — per device its KIND and where the OEM's record list is (that file's
`about`); `text` builds the OEM's own MIB template in the model's place (the model's persona text replaced in the root), so
the reference carries the same omcid family's split. A `recording` whose path is a .json is an OEM ONT's own omcid debug log
read by bcmlog2rec.py (W1443 part GD: the GR241): its records are rebuilt from the log's upload-next answers, each uploaded ME's
instance id from the entry's `ids` document (the firmware's creation order: bcmlog_upload), an attribute the log printed with
unknown bytes (`??`) is never compared (a record left with only such differences reads VALUE-UNKNOWN), and an answer the
syslog lost is placed by its neighbours with its siblings' mask and no bytes. A `none` device compares the instance SET its
model states (its rows in force in the mode, or its text) with ours: NOT MEASURED, labelled so.
THE COMPARISON (per build): the records are grouped by instance (class, id). An instance on one side only: its records are
MISSING (the OEM's) or EXTRA (ours). A shared instance: records of equal mask pair first, the rest pair in order as
MASK/SPLIT-DIFFERS, the surplus is MISSING / EXTRA. A pair of equal mask is EQUAL, VALUE-UNKNOWN (the reference holds no bytes,
or an attribute's size is unknown — oem_answer_diff.layout; OUR side's zeros are apart: `ours ZERO-FILLED N B`, the daemon's count
of the bytes of the shown instances it uploads that no row value or class default gives — persona.json presented[] — printed
when not 0, never in the distance), VALUE-DIFFERS (an attribute differs), or LEDGERED (every differing
attribute an upload_value row of the model's OEM ledger covers — the accepted difference's one home; not distance, listed).
`order`: the paired records out of the OEM's order (their count minus the longest run in it). DISTANCE = missing + extra +
mask/split-differs + value-differs. by-identity: `same` (the identity build's record list equals the by-name one, byte for
byte), `differs` (its own line follows), `not applied (X)` (the identity puts X in force: the device is by name only), `-` (no
match list).
FIXED BYTES (W1446 FT): a walk / decode reference holds no record bytes, so its records read VALUE-UNKNOWN — but its evidence may
FIX bytes (fixed_values: the household's per-byte code constants `c`; Huawei's K attributes with the instance document's values;
ZTE's settled attributes). Each build line then adds `FIXED by the firmware N B: equal M, DIFFERS D`, our upload's bytes at those
attributes (`-v`: the class.attribute@instance of every D) — D on an instance the module holds is the module's own value going out
where the firmware fixes another; on a shown-only entry, a zero where it fixes a byte. Families whose evidence marks no byte are
named by fidelity.py.
--all: the table over every shipped device, then the RATCHET REGISTER oem_upload_distance.json (beside this tool): {"rows":
{"DEVICE BUILD": N, "DEVICE BUILD by-identity": N, "DEVICE BUILD instances": N, "DEVICE BUILD fixed-differs": N}} — a by-name
distance, an identity build's that differs, a not-measured build's instance distance, the fixed bytes ours sends otherwise. Every non-zero number has its row; a number that GROWS, a NEW one, one that
went LOWER (write the register: the gain is locked in) and a STALE row (its number reached 0, or the build is gone) read FAIL.
The register is written only by --write-register, never by hand.
--candidate EXPORT (W1441 part TX): a candidate's export document (tools/corpus/candidate_profile.py build) installed as the
local profile `omng profile import` lays (candidate_profile.installed), built BY ITS NAME in every mode x port type of its
based_on device, measured against that device's reference — never by identity (a local profile is never automatic); the line
reads "DEVICE (candidate x_NAME)". Exit as for a DEVICE. A private reference absent on this machine reads ABSENT (rc
2) unless --absent-ok (then its rows are carried, not judged).
Exit (DEVICE): 0 every build of the model's own port type (its service point; both where it states none) at distance 0 and
by-identity same or not applied · 1 otherwise (a build not measured too; the other port type is measured, never this verdict).
(--all): 0 the register holds · 1 it does not. 2 BROKEN PROBE (a build that failed or put another device / mode in force, a
reference absent or unreadable, a device the reference table lacks or an entry naming none) · 3 usage.
Output names classes, counts and — for a reference in the repository — instance ids; for a private reference (a recording)
counts only. No value is printed.
LIMITS: the host build's fake device answers every measured value (serial, MAC, levels): such a value differs from a recording
unless the model's ledger states it. A recording's FIRST complete upload is the reference (later ones are not compared). A
`text` reference is our engine building the OEM's text: the OEM daemon's own class rules are taken as ours (the same omcid
family), and its code instances the build cannot make (a class our engine lacks) are not in it. The extended (0x0B) upload is
not compared. The Get side is not measured here (oem_answer_diff.py)."""
import argparse
import bisect
import collections
import concurrent.futures
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import threading

HERE = os.path.dirname(os.path.abspath(__file__))
TREE = os.path.abspath(os.path.join(HERE, "..", "..", ".."))
REFS = "oem_upload_refs.json"
REGISTER = "oem_upload_distance.json"
LAN_MODE = ("--lan-mode", "15")   # a unit's bring-up default (lan.sh / config_onu cb_sgmii_decode: TBI_AUTODETECT)
KINDS = ("walk", "decode", "vendor_tool", "recording", "text", "none")
BYTES_KINDS = ("vendor_tool", "recording", "text")
PRIVATE = ("big:", "keep:")


class Broken(Exception):
    pass


class Absent(Exception):
    pass


_MOD_LOCK = threading.Lock()


def _mod(name, path):
    """a module loaded once — under a lock: the builds run in threads, and a second thread took the module half loaded
    (registered in sys.modules before its code ran: `cr.big_of` absent, the --all run of 2026-12-01 W1440 S3J)"""
    import importlib.util
    with _MOD_LOCK:
        if name in sys.modules:
            return sys.modules[name]
        spec = importlib.util.spec_from_file_location(name, path)
        m = importlib.util.module_from_spec(spec)
        sys.modules[name] = m
        try:
            spec.loader.exec_module(m)
        except BaseException:
            del sys.modules[name]
            raise
        return m


# ------------------------------------------------------------------------------------------------------------ the context
class Ctx:
    """the tree's tools (decode_compile_check, profile_roundtrip, mibdump_rows, oem_answer_diff, lib_dist), the compiled
    library, the harness and the scratch directory"""

    def __init__(self, tree, scratch, jobs):
        self.tree, self.scratch, self.jobs = tree, scratch, jobs
        sys.path.insert(0, os.path.join(tree, "omci-utils-ng", "src", "presets"))
        self.dcc = _mod("oud_dcc", os.path.join(tree, "port_scoping", "scripts", "decode_compile_check.py"))
        self.prt = self.dcc._mod("dcc_prt", os.path.join(tree, self.dcc.PROFILE_RT))
        self.mr = self.dcc._mod("dcc_mibdump_rows", os.path.join(tree, self.dcc.MIBDUMP_ROWS))
        self.oad = _mod("oud_oad", os.path.join(tree, "omci-utils-ng", "tools", "corpus", "oem_answer_diff.py"))
        self.lib_dist = _mod("lib_dist", os.path.join(tree, "omci-utils-ng", "src", "presets", "lib_dist.py"))
        # (loaded HERE, before any worker thread: _mod registers a module before it has run, so a second thread asking for it
        #  mid-load got a module without its functions — `big_of` missing at --jobs 4, W1440 S1's find)
        self.cr = _mod("oud_corpus_run", os.path.join(tree, "omci-utils-ng", "tools", "corpus", "corpus_run.py"))
        self.presets = os.path.join(tree, "omci-utils-ng", "src", "presets")
        self.libdir = os.path.join(scratch, "lib")
        try:
            self.lib = self.dcc._write_lib(self.lib_dist, self.presets, self.libdir)
        except self.lib_dist.Refused as e:
            raise Broken("the library does not compile: %s" % e)
        try:
            self.binary = self.dcc.harness(tree, jobs)
            _cr, self.s2 = self.prt.stock2_dir()
        except (self.dcc.Broken, self.prt.Broken) as e:
            raise Broken(str(e))
        self.refs = load_refs(tree)
        self._lay = {}
        self._text_ref = {}
        import threading
        self._text_lock = threading.Lock()   # (two port types' builds share one text reference: built once, never twice at once)

    def layout(self, device):
        if device not in self._lay:
            self._lay[device] = self.oad.layout(persona=device)
        return self._lay[device]


def load_refs(tree):
    p = os.path.join(tree, "omci-utils-ng", "tools", "corpus", REFS)
    try:
        d = json.load(open(p, encoding="utf-8"))
    except (OSError, ValueError) as e:
        raise Broken("the reference table %s: %s" % (p, e))
    devs = d.get("devices")
    if d.get("format") != 1 or not isinstance(devs, dict):
        raise Broken("the reference table: format 1 with a devices object expected")
    for name, r in devs.items():
        if r.get("kind") not in KINDS or not r.get("src"):
            raise Broken("the reference table: %s needs a kind (%s) and its src" % (name, ", ".join(KINDS)))
        if (r["kind"] != "none") != bool(r.get("path")):
            raise Broken("the reference table: %s: a path exactly where the kind holds a record list" % name)
        bad = sorted(set(r) - {"kind", "path", "modes", "ledger", "code", "ids", "src"})
        if bad:
            raise Broken("the reference table: %s: unknown key(s) %s" % (name, ", ".join(bad)))
        if bool(r.get("ids")) != (r["kind"] == "recording" and str(r.get("path", "")).endswith(".json")):
            raise Broken("the reference table: %s: `ids` exactly where the reference is a recording's omcid log session "
                         "(bcmlog2rec.py's .json)" % name)
    return devs


def resolve(ctx, spec):
    """a reference path `repo:` | `big:` | `keep:` -> (absolute path, private?)"""
    for pre, base in (("repo:", ctx.tree), ("big:", None), ("keep:", os.path.expanduser("~/ma5671a_scratch_keep"))):
        if spec.startswith(pre):
            if base is None:
                base = ctx.cr.big_of(ctx.tree)
            return os.path.join(base, spec[len(pre):]), pre in PRIVATE
    raise Broken("a reference path is repo:, big: or keep: (%s)" % spec)


# ------------------------------------------------------------------------------------------------------------ the builds
def shipped(ctx):
    """[device name] of the library's model devices (src/presets/devices.d and the build variants they list — a label device of
    labels.json carries no OEM model of its own), in the compiled library's order"""
    own = {d["name"] for d in ctx.lib_dist.source(ctx.presets, labels=False)[0]}   # (W1462 FV2: a variant has no file)
    return [d["name"] for d in ctx.lib["devices"] if d["name"] in own]


def model_of(ctx, device):
    dev = [d for d in ctx.lib["devices"] if d["name"] == device]
    if len(dev) != 1 or not dev[0].get("model"):
        raise Broken("%s is no device with a model in the compiled library" % device)
    m = [x for x in ctx.lib["models"] if x["id"] == dev[0]["model"]][0]
    # (W1462 FV2: the source's device and model AS THE COMPILER HOLDS THEM — a build variant expanded, a delta model flattened)
    src_dev, src_model = ctx.lib_dist.source_device(device, ctx.presets)
    return dev[0], m, src_dev, src_model


def modes_of(ctx, m):
    """(the mode list a kept OLT chooses among, [build mode name | None], [the mode's name for the rows | None])"""
    ml = m.get("modes") or []
    if not ml and m.get("oem_tables"):
        tab = json.load(open(os.path.join(ctx.libdir, "oem_tables", m["oem_tables"]["sha256"] + ".json"), encoding="utf-8"))
        ml = tab.get("modes") or []
    if len(ml) > 1:
        return ml, [x["name"] for x in ml], [x["name"] for x in ml]
    return ml, [None], [ml[0]["name"] if ml else None]


def one_build(ctx, label, onu, olt, swap=None, lan=True, local=None):
    """a unit root (make_root) + the harness -> {rc, persona, mode, count, records, err}; `swap` {persona file: text}; `lan`
    False: the harness's LAN port left unconfigured (the selftest's control of the ME 11 finding); `local` an installed local
    profile document (W1441 part TX: a candidate, candidate_profile.installed) laid in etc/omci-ng/models"""
    root = os.path.join(ctx.scratch, "roots", label.replace(":", "_").replace(" ", "_"))
    ctx.prt.make_root(root, ctx.lib, onu, {}, ctx.s2, tables=os.path.join(ctx.libdir, "oem_tables"), olt=olt)
    if local:
        with open(os.path.join(root, "etc", "omci-ng", "models", local["device"]["name"] + ".json"), "w",
                  encoding="utf-8") as fh:
            json.dump(local, fh)
    for f, text in (swap or {}).items():
        with open(os.path.join(root, "usr", "share", "omci-ng", "persona", f), "w", encoding="utf-8") as fh:
            fh.write(text)
    pj = os.path.join(root, "persona.json")
    try:
        rc, lines, err = ctx.dcc._dump(ctx.binary, root, pj, extra=LAN_MODE if lan else ())
    except ctx.dcc.Broken as e:
        raise Broken(str(e))
    try:
        pd = json.load(open(pj)).get("persona") or {}
    except (OSError, ValueError):
        pd = {}
    got_mode = (pd.get("mode") or {}).get("name") if pd else "?"
    # (W1440 S3J: OUR zero-filled bytes — the shown instances' bytes no row value or class default gives, the daemon's own count,
    # persona.json presented[].value_unknown of those it uploads; never a pair's VALUE-UNKNOWN, which is the REFERENCE's lack)
    zeros = sum(e.get("value_unknown") or 0 for e in pd.get("presented") or [] if e.get("uploaded"))
    cnt, recs = ctx.mr.upload_records(lines)
    return {"rc": rc, "persona": ctx.dcc._one_line(lines, "persona"), "mode": got_mode, "count": cnt, "records": recs,
            "zeros": zeros,
            "path": ctx.dcc._one_line(lines, "path"),
            "err": ctx.dcc._one_line(lines, "error") or (err.strip()[-300:] if rc else None),
            "mes": {(c, i) for c, i in ctx.mr.mes(lines)}}


def plan(ctx, device):
    """the builds of one device: [(label, port, mode name, rows mode, olt, identity?)]"""
    dev, m, _sd, _sm = model_of(ctx, device)
    ml, names, rows_modes = modes_of(ctx, m)
    out = []
    for uni in ctx.dcc.PORTS:
        for k, name in enumerate(names):
            label = uni if name is None else "%s:%s" % (uni, name)
            olt = None
            if name is not None:
                olt = ctx.prt.olt_for(ml, k)
                if olt is None:
                    raise Broken("%s %s: no OLT puts mode %s in force" % (device, label, name))
            out.append((label, uni, name, rows_modes[k], olt))
    return dev, m, out


def identity_of(src_dev):
    mt = src_dev.get("match") or []
    if not mt or not mt[0].get("vendor_id") or not mt[0].get("equipment_id_prefix"):
        return None
    return {"vendor_id": mt[0]["vendor_id"], "equipment_id": mt[0]["equipment_id_prefix"]}


# ------------------------------------------------------------------------------------------------------------ the references
def trace_upload(path):
    """the FIRST complete baseline upload of a RAW trace: (announced, [(class, inst, mask, values)]) — an MIB upload answer
    (action 13, AK) announces the count, the upload-next answers (action 14, AK) after it are its records until the count;
    a MIB reset (15) before the count ends that upload unfinished (the next one is read)"""
    import re
    raw = re.compile(r"^(\d+) (\d+) (up|down) (\d+) 0x[0-9a-f]{2} ([0-9a-f]{96})(?: \[secret\])?$")
    cnt, recs = None, []
    for line in open(path, encoding="utf-8", errors="replace"):
        mm = raw.match(line.strip())
        if not mm:
            continue
        b = bytes.fromhex(mm.group(5))
        if len(b) < 40 or b[3] != 0x0A:
            continue
        act, up = b[2] & 0x1F, mm.group(3) == "up"
        if not up and act == 15 and cnt is not None and len(recs) < cnt:
            cnt, recs = None, []
        if not up or not b[2] & 0x20:
            continue
        if act == 13 and (cnt is None or len(recs) < cnt):
            cnt, recs = b[8] << 8 | b[9], []
        elif act == 14 and cnt is not None and len(recs) < cnt:
            c = b[8:40]
            recs.append((c[0] << 8 | c[1], c[2] << 8 | c[3], c[4] << 8 | c[5], bytes(c[6:32])))
            if len(recs) == cnt:
                return cnt, recs
    raise Broken("%s holds no complete baseline MIB upload" % os.path.basename(path))


class RefVal(bytes):
    """a reference record's 26 value bytes whose attributes in `unknown` the recording could not show (their bytes are zero
    here and never compared): a bcmlog2rec session's `??` bytes"""
    unknown = frozenset()


def bcmlog_upload(path, ids_path):
    """THE UPLOAD OF AN OEM ONT'S OWN omcid DEBUG LOG (W1443 part GD: the MEO GR241's; bcmlog2rec.py's oem_session.json) ->
    (announced, [(class, inst, mask, RefVal | None)], gaps). The log prints each upload-next answer's attributes (number, offset in
    the content, size, value) and the table entry it answers, never the entry's instance id: the k-th uploaded ME of a class takes
    the k-th id of that class in `ids_path` (the firmware's creation order). A record per upload-next answer, in the log's order,
    its mask the attributes it printed. An upload-next answer the syslog LOST (a command number the log lacks) is placed by its
    neighbours: the commands between two answered ones belong to the entries between theirs that no command answered, one
    command per fragment of the class's other entries; its mask is theirs at that fragment when they all agree, its values None
    (VALUE-UNKNOWN). Anything else that does not fit — a class without ids, a count that differs, a gap that cannot be placed —
    is Broken. `gaps`: the number of records so placed"""
    try:
        doc = json.load(open(path, encoding="utf-8"))
        idd = json.load(open(ids_path, encoding="utf-8"))
        up = doc["session"]["mib_upload"]
        reqs = [r for r in doc["session"]["requests"] if r.get("type") == "MIB Upload Next"]
    except (OSError, ValueError, KeyError, TypeError) as e:
        raise Broken("the omcid log session %s or its ids %s: %s" % (os.path.basename(path), os.path.basename(ids_path), e))
    ents = up.get("entries") or []
    per = collections.defaultdict(list)
    for e in ents:
        per[e["class"]].append(e)
    inst = {}
    for c, es in per.items():
        ids = ((idd.get("classes") or {}).get(str(c)) or {}).get("ids")
        if c is None or not isinstance(ids, list) or len(ids) != len(es):
            raise Broken("the omcid log session: class %s uploads %d ME(s), its ids name %s" % (
                c, len(es), len(ids) if isinstance(ids, list) else "none"))
        for e in es:
            inst[e["entry"]] = ids[e["ordinal"] - 1]
    cnt = up.get("count")
    done = {}
    for r in reqs:
        o = r.get("oem") or {}
        if o.get("kind") != "upload_next" or o.get("entry") is None or o.get("answer_lost"):
            continue
        # (the command an answer answers is the one its OWN count names — omcid prints `count <remaining>`, the announced count
        #  minus the command number — never its header's: a header whose lines were lost may carry a later command's answer; the
        #  GR241 session in the stash, written before bcmlog2rec's DONE pairing, holds command 103's under 101's header)
        if not isinstance(cnt, int) or not isinstance(o.get("remaining"), int) or not 0 < o["remaining"] <= cnt:
            raise Broken("the omcid log session: an upload-next answer without its count (announced %s)" % cnt)
        k = cnt - o["remaining"]
        if k in done:
            raise Broken("the omcid log session: two answers name upload command %d" % k)
        done[k] = (o["entry"], o.get("frag"), o.get("attrs") or {})
    if not done:
        raise Broken("the omcid log session: its upload announces %s commands and answers none" % cnt)

    def rec(entry, attrs):
        c = ents[entry]["class"]
        mask, buf, unk = 0, bytearray(26), set()
        for n, a in attrs.items():
            n, at, sz, v = int(n), a["offset"] - 6, a["size"], a["value"] or ""
            if not 1 <= n <= 16 or at < 0 or at + sz > 26 or len(v) != 2 * sz:
                raise Broken("the omcid log session: entry %d attribute %s does not fit its record" % (entry, n))
            mask |= 0x8000 >> (n - 1)
            if "?" in v:
                unk.add(n)
            else:
                buf[at:at + sz] = bytes.fromhex(v)
        val = RefVal(bytes(buf))
        val.unknown = frozenset(unk)
        return (c, inst[entry], mask, val)
    frags = collections.defaultdict(lambda: collections.defaultdict(set))   # class -> fragment -> {mask}
    for e_, f_, at_ in done.values():
        frags[ents[e_]["class"]][f_].add(rec(e_, at_)[2])
    seq = [(e_, f_) for e_ in range(len(ents)) for f_ in sorted(frags[ents[e_]["class"]])]   # every (entry, fragment) in order
    pos = {x: n for n, x in enumerate(seq)}
    out, gaps, k = [], 0, 0
    while k < cnt:
        if k in done:
            e_, _f, at_ = done[k]
            out.append(rec(e_, at_))
            k += 1
            continue
        j = k
        while j < cnt and j not in done:
            j += 1
        lo = pos.get(done[k - 1][:2], -2) if k else -1
        hi = pos.get(done[j][:2], -2) if j < cnt else len(seq)
        if lo == -2 or hi == -2:
            raise Broken("the omcid log session: commands %d-%d are lost beside an answer of no known fragment" % (k, j - 1))
        fill = []
        for e_, f_ in seq[lo + 1:hi]:
            fs = frags[ents[e_]["class"]][f_]
            if len(fs) != 1:
                raise Broken("the omcid log session: entry %d's lost answer — its class's fragment %s has %d masks" % (
                    e_, f_, len(fs)))
            fill.append((ents[e_]["class"], inst[e_], next(iter(fs)), None))
        if len(fill) != j - k:
            raise Broken("the omcid log session: commands %d-%d are lost and the entries between their neighbours need %d" % (
                k, j - 1, len(fill)))
        out += fill
        gaps += len(fill)
        k = j
    return cnt, out, gaps


def text_instances(text, mode):
    """{(class, instance)} a MIB text uploads in `mode` (its [common] and the [mode ...] sections naming it; a '?' line is never
    uploaded; the loader's id reading: decode_compile_check._c_int)"""
    import re
    dcc = sys.modules["oud_dcc"]
    out, use = set(), True
    for raw in text.split("\n"):
        line = raw.split("#", 1)[0].strip()
        if line.startswith("["):
            w = line.strip("[]").split()
            use = w[:1] == ["common"] or (w[:1] == ["mode"] and mode in w[1:])
            continue
        if not use or len(line) < 2:
            continue
        tok = line.split()
        hid = tok[0][:1] == "?"
        if tok[0][:1] in ("*", "?"):
            tok = [tok[0][1:]] + tok[1:] if len(tok[0]) > 1 else tok[1:]
        if len(tok) < 2 or not re.match(r"^[0-9]", tok[0]):
            continue
        c, i = dcc._c_int(tok[0]), dcc._c_int(tok[1])
        if c is not None and i is not None and (c | i) and not hid:
            out.add((c, i))
    return out


def rows_instances(ctx, src_model, mode):
    """{(class, instance)} the model's rows state UPLOADED in `mode`: a list row's ids (decode_compile_check.row_withholds), a
    `parent` row's one per instance of its parent's list rows (its except_ids aside) — INFERENCE: a companion's id is its
    parent's, the reading cmp.py of MA used"""
    dcc = ctx.dcc
    rows = (src_model.get("mib") or {}).get("classes") or []
    out = set()
    for r in rows:
        if r.get("modes") and mode not in r["modes"]:
            continue
        if isinstance(r.get("ids"), list):
            out |= {(r["class"], i) for i in r["ids"] if not dcc.row_withholds(r, i, mode)}
        elif r.get("ids") == "parent":
            for p in r.get("parents") or []:
                for i in dcc.stated_ids(src_model, mode, p["class"]) - set(p.get("except_ids") or []):
                    if not dcc.row_withholds(r, i, mode):
                        out.add((r["class"], i))
    return out


def reference(ctx, device, m, src_model, build, by_name_onu):
    """the OEM's upload for one build -> {"kind", "records": [(c, i, mask, values | None)]} | {"kind": "none", "instances": set}
    | {"kind", "other_mode": [modes]}; Absent where a private reference is not on this machine"""
    r = ctx.refs[device]
    label, uni, name, rmode, olt = build
    if r.get("modes") and rmode not in r["modes"]:
        return {"kind": r["kind"], "other_mode": r["modes"]}
    if r["kind"] == "none":
        mf = (src_model.get("mib") or {}).get("file")
        if mf:
            text = open(os.path.join(ctx.presets, "persona", mf), encoding="utf-8").read()
            inst = text_instances(text, rmode)
            if not (src_model.get("mib") or {}).get("classes"):
                return {"kind": "none", "instances": inst, "of": "the model's text"}
            # (W1443 part GD: rows beside a text — the rows of 262 / 277 / 278 are what the OLT is shown in place of the text's
            #  QoS lines, which then run engine-internal; any other row restates a text instance)
            rows = rows_instances(ctx, src_model, rmode)
            shown = {c for c, _i in rows} & {262, 277, 278}
            return {"kind": "none", "instances": {k for k in inst if k[0] not in shown} | rows,
                    "of": "the model's text and the rows beside it"}
        return {"kind": "none", "instances": rows_instances(ctx, src_model, rmode), "of": "the model's rows"}
    path, private = resolve(ctx, r["path"])
    if not os.path.isfile(path):
        if private:
            raise Absent("%s: its reference %s is not on this machine (private)" % (device, r["path"]))
        raise Broken("%s: its reference %s does not exist" % (device, r["path"]))
    if r["kind"] == "walk":
        up = json.load(open(path, encoding="utf-8"))["upload"]
        recs = [(x["class"], int(x["inst"], 16), int(x["mask"], 16), None) for x in sorted(up["records"], key=lambda x: x["seq"])]
        if up.get("count") is not None and up["count"] != len(recs):
            raise Broken("%s: the walk counts %s and lists %d records" % (device, up["count"], len(recs)))
        return {"kind": "walk", "records": recs, "private": private}
    if r["kind"] == "decode":
        ev = json.load(open(path, encoding="utf-8"))
        up = ev.get("upload_records")
        if isinstance(up, dict):   # (one list a mode of the model: W1441 part HW, the Huawei front end)
            if rmode not in up:
                raise Broken("%s: its decode %s holds no upload for mode %s (it holds %s)" % (device, r["path"], rmode,
                                                                                          sorted(up)))
            up = up[rmode]
        if not isinstance(up, list):
            raise Broken("%s: its decode %s holds no upload_records list" % (device, r["path"]))
        return {"kind": "decode", "records": [(c, i, mk, None) for c, i, mk in up], "private": private}
    if r["kind"] == "recording" and path.endswith(".json"):
        ids_path, _p = resolve(ctx, r["ids"])
        _cnt, recs, _gaps = bcmlog_upload(path, ids_path)
        return {"kind": r["kind"], "records": recs, "private": private}
    if r["kind"] in ("vendor_tool", "recording"):
        if path.endswith((".pcap", ".pcapng")):
            out = os.path.join(ctx.scratch, "ref_%s.rec" % device)
            with ctx._text_lock:   # (the two port types' builds share the conversion)
                if not os.path.isfile(out):
                    p2r = os.path.join(ctx.tree, "omci-utils-ng", "tools", "corpus", "pcap2rec.py")
                    rr = subprocess.run([sys.executable, "-I", p2r, path, out, "--clock", "zero"], capture_output=True,
                                        text=True)
                    if rr.returncode not in (0, 1) or not os.path.isfile(out):
                        raise Broken("%s: pcap2rec could not read its capture (rc %d)" % (device, rr.returncode))
            path = out
        try:
            cnt, recs = trace_upload(path)
        except Broken as e:
            raise Broken("%s: its reference %s: %s" % (device, r["path"], e))
        return {"kind": r["kind"], "records": recs, "private": private}
    # text: the OEM's template built by our engine in the model's place (the model's persona text replaced in the root), at
    # the model's own port type — the one whose build loads the model's text (`path persona:<text>`); a build of the other port
    # type loads the module's own template, so a swap there would compare our build with itself
    mf = m.get("mib") if isinstance(m.get("mib"), str) else None
    if not mf:
        raise Broken("%s: a text reference needs a model with a MIB text" % device)
    with ctx._text_lock:
        return text_reference(ctx, device, name, olt, src_model, mf, path, r, private)


def text_reference(ctx, device, name, olt, src_model, mf, path, r, private):
    """the `text` kind's build, once per (device, mode) — under ctx._text_lock"""
    uni_ref = "veip" if (src_model.get("service_point") or {}).get("class") == 329 else "pptp"
    key = (device, name)
    if key in ctx._text_ref:
        return ctx._text_ref[key]
    text = open(path, encoding="utf-8").read()
    onu = {"persona": device, "uni_type": uni_ref}
    tag = "%s %s ref" % (device, name or "-")
    b = one_build(ctx, tag, onu, olt, swap={mf: text})
    if r.get("code"):
        cpath, _p = resolve(ctx, r["code"])
        add = []
        for line in open(cpath, encoding="utf-8"):
            t = line.split("#", 1)[0].split()
            if len(t) >= 2 and t[0][:1].isdigit():
                k = (ctx.dcc._c_int(t[0]), ctx.dcc._c_int(t[1]))
                if k not in b["mes"]:
                    add.append(line.split("#", 1)[0].rstrip() + "\n")
        if add:
            b = one_build(ctx, tag, onu, olt, swap={mf: text + "\n" + "".join(add)})
    want = "persona:" + (mf[:-4] if mf.endswith(".ini") else mf)
    if b["rc"] != 0 or b["persona"] != device or b["mode"] != name or b["path"] != want:
        raise Broken("%s %s: the OEM text did not build in the model's place (rc %d, persona %s, mode %s, template %s — %s "
                     "expected: %s)" % (device, name, b["rc"], b["persona"], b["mode"], b["path"], want, b["err"]))
    ctx._text_ref[key] = {"kind": "text", "records": b["records"], "private": private, "port": uni_ref}
    return ctx._text_ref[key]


# ------------------------------------------------------------------------------------------------------------ the comparison
def compare(oem, ours, lay=None, ledger=None, device=None, Point=None, classify=None):
    """record for record (the module's docstring) -> {counts…, "detail": {column: [(class, inst)]}, "ledgered_rows": {}}"""
    def by_inst(recs):
        d = collections.OrderedDict()
        for pos, (c, i, mk, v) in enumerate(recs):
            d.setdefault((c, i), []).append((mk, v, pos))
        return d
    O, U = by_inst(oem), by_inst(ours)
    res = collections.Counter()
    det = collections.defaultdict(list)
    rows_hit = collections.Counter()
    pairs = []   # (oem position, our position)
    for k in O:
        if k not in U:
            res["missing"] += len(O[k])
            det["missing"] += [k] * len(O[k])
    for k in U:
        if k not in O:
            res["extra"] += len(U[k])
            det["extra"] += [k] * len(U[k])
    for k in O:
        if k not in U:
            continue
        orecs, urecs = list(O[k]), list(U[k])
        exact = []
        for o in list(orecs):
            u = next((x for x in urecs if x[0] == o[0]), None)
            if u is not None:
                exact.append((o, u))
                orecs.remove(o)
                urecs.remove(u)
        for o, u in exact:
            pairs.append((o[2], u[2]))
            col = value_verdict(k, o[0], o[1], u[1], lay, ledger, Point, classify, rows_hit)
            res[col] += 1
            det[col].append(k)
        for o, u in zip(orecs, urecs):
            pairs.append((o[2], u[2]))
            res["mask"] += 1
            det["mask"].append(k)
        n = min(len(orecs), len(urecs))
        if len(orecs) > n:
            res["missing"] += len(orecs) - n
            det["missing"] += [k] * (len(orecs) - n)
        if len(urecs) > n:
            res["extra"] += len(urecs) - n
            det["extra"] += [k] * (len(urecs) - n)
    pairs.sort(key=lambda p: p[1])
    res["order"] = len(pairs) - lis([p[0] for p in pairs])
    res["oem"], res["ours"] = len(oem), len(ours)
    res["common"] = len(set(O) & set(U))
    res["distance"] = res["missing"] + res["extra"] + res["mask"] + res["value"]
    return {"counts": res, "detail": det, "ledgered_rows": dict(rows_hit)}


def value_verdict(k, mask, ov, uv, lay, ledger, Point, classify, rows_hit):
    """equal / unknown / value / ledgered for a pair of equal mask"""
    if ov is None:
        return "unknown"
    if lay is None:
        return "equal" if ov == uv else "value"
    a, b = _split(lay, k[0], mask, ov), _split(lay, k[0], mask, uv)
    if a is None or b is None:
        return "unknown"
    unk = getattr(ov, "unknown", frozenset())   # (a recording's attribute it could not show: never compared — RefVal)
    diffs = [n for (n, x), (_n, y) in zip(a, b) if x != y and n not in unk]
    if not diffs:
        return "unknown" if unk else "equal"
    if ledger and Point and classify:
        pts = [Point("upload_value", k[0], n, "", action="mib_upload_next", inst=k[1], ours=dict(b)[n]) for n in diffs]
        cl, hits = classify(pts, ledger)
        if all(row for _p, row in cl):
            for _p, row in cl:
                rows_hit[row] += 1
            return "ledgered"
    return "value"


def _split(lay, cls, mask, vals):
    sp = sys.modules["oud_oad"].split_attrs(lay, cls, mask, vals) if "oud_oad" in sys.modules else None
    if sp is None or any(v is None for _n, v in sp):
        return None
    return sp


def lis(seq):
    """the length of the longest strictly increasing subsequence"""
    tails = []
    for x in seq:
        j = bisect.bisect_left(tails, x)
        if j == len(tails):
            tails.append(x)
        else:
            tails[j] = x
    return len(tails)


def compare_instances(oem_inst, ours):
    u = {(c, i) for c, i, _m, _v in ours}
    return {"oem": len(oem_inst), "ours": len(u), "common": len(oem_inst & u), "missing": len(oem_inst - u),
            "extra": len(u - oem_inst), "distance": len(oem_inst - u) + len(u - oem_inst),
            "detail": {"missing": sorted(oem_inst - u), "extra": sorted(u - oem_inst)}}


# ------------------------------------------------------------------------------------------------------------ fixed bytes
def text_lines(text, mode):
    """[(class, instance, [token])] of a MIB text's lines uploaded in `mode` — oem_upload_diff.text_instances's reading, with tokens
    (quotes group, escapes kept for text_value)"""
    out, use = [], True
    for raw in text.split("\n"):
        line = raw.split("#", 1)[0].strip()
        if line.startswith("["):
            w = line.strip("[]").split()
            use = w[:1] == ["common"] or (w[:1] == ["mode"] and mode in w[1:])
            continue
        if not use or len(line) < 2:
            continue
        tok, cur, q = [], None, None
        for ch in line:
            if q:
                if ch == q:
                    q = None
                else:
                    cur += ch
            elif ch in "\"'":
                q, cur = ch, cur or ""
            elif ch.isspace():
                if cur is not None:
                    tok.append(cur)
                cur = None
            else:
                cur = (cur or "") + ch
        if cur is not None:
            tok.append(cur)
        if not tok:
            continue
        hid = tok[0][:1] == "?"
        if tok[0][:1] in ("*", "?"):
            tok = [tok[0][1:]] + tok[1:] if len(tok[0]) > 1 else tok[1:]
        if len(tok) < 2 or not re.match(r"^[0-9]", tok[0]) or hid:
            continue
        try:
            c = (int(tok[0], 8) if re.fullmatch(r"0[0-7]+", tok[0]) else int(tok[0], 0)) & 0xffff
            i = (int(tok[1], 8) if re.fullmatch(r"0[0-7]+", tok[1]) else int(tok[1], 0)) & 0xffff
        except ValueError:
            continue
        if c | i:
            out.append((c, i, tok[2:]))
    return out


def text_value(t, size):
    """a text token -> the attribute's bytes (hex): a number as strtol(t, 0, 0) reads it, else the string (\\s a space, \\0 a NUL),
    zero-padded / cut to the size"""
    if re.fullmatch(r"-?(0[xX][0-9a-fA-F]+|[0-9]+)", t):
        v = int(t, 8) if re.fullmatch(r"-?0[0-7]+", t) else int(t, 0)
        return (v & ((1 << (8 * size)) - 1)).to_bytes(size, "big").hex()
    s = t.replace("\\s", " ").replace("\\0", "\0")
    return (s.encode("latin-1", "replace") + b"\0" * size)[:size].hex()


def evidence_marks(ctx, spec, lay, mode=None, text=None):
    """W1446 FT3: the ONE reader of a model's upload marks -> {"how": str | None, "inst": {(c, i): {a: (kind, hex | None)}},
    "cls": {c: {a: (kind, hex)}}}, kind fixed (the firmware fixes it: its bytes) · own (identity, per-unit configuration, live or
    run-time state: the unit's own) · unread (not read). spec: the evidence document (repo: / big: / keep:); text: the MIB text
    path(s) instead (the text, then its `code` instances). mode: the model's mode (Huawei: its OLT types; a text: its sections);
    None = every variant, where they agree. The families, each in its front end's own form:
      upload.records[].sources (the household's walk, the Realtek trio since FB-R): per byte c = a code constant / a default-row
        byte no writer changes before an upload, u = identity / live / run-time, n = not read — an attribute is fixed where every
        byte is c, unread where one is n, else own;
      record_kinds (Huawei, W1441 HB): K the creation record's bytes — fixed with the instance document's record_values (in the
        mode's OLT types, where they agree); I identity · L live · R run-time — own; U not read, KU (a K attribute with bytes not
        read) and a K without a value (no instance document) — unread; and the instance document's qos_values (W1441 HQ: the
        262 / 277 / 278 creation records as the OLT reads them) — fixed, but the first T-CONT's 262.1, which the upload writes
        (qos_alloc_id_src; the ONU-ID in mode huawei, HE §0.4) — own;
      record_settled (ZTE F6600P): each attribute settled against the provenance run, at every instance — fixed;
      a MIB TEXT: every byte of a text line is what the firmware loads — the line's token for the attribute (a number as strtol
        reads it, a string with the loader's \\s / \\0 escapes, padded to the size); an attribute past the line's last token is
        unread. The text evidence's per-unit notes (per_unit_in_text) name no decision value outside class 7 (W1446 FT3 §1)."""
    out = {"how": None, "inst": collections.defaultdict(dict), "cls": collections.defaultdict(dict)}
    if text:
        for n_, p in enumerate(text):
            path, _priv = resolve(ctx, p)
            for c, i, tok in text_lines(open(path, encoding="utf-8").read(), mode):
                if n_ and (c, i) in out["inst"]:
                    continue                # (a code instance the text already holds: the text's line)
                for a, sz in sorted((lay.get(c) or {}).items()):
                    out["inst"][(c, i)][a] = ("fixed", text_value(tok[a - 1], sz)) if a <= len(tok) else ("unread", None)
        out["how"] = "the MIB text (every byte of its line is what the firmware loads)"
        return out
    path, _priv = resolve(ctx, spec)
    try:
        ev = json.load(open(path, encoding="utf-8"))
    except (OSError, ValueError) as e:
        raise Broken("its evidence %s: %s" % (spec, e))
    up = ev.get("upload")
    if isinstance(up, dict) and isinstance(up.get("records"), list) and up["records"] and isinstance(up["records"][0], dict) \
            and "sources" in up["records"][0]:
        for x in up["records"]:
            c, i, mk = x["class"], int(x["inst"], 16), int(x["mask"], 16)
            b, src = bytes.fromhex(x["bytes"]), x["sources"]
            o = 0
            for n in range(1, 17):
                if not mk & (0x8000 >> (n - 1)):
                    continue
                sz = (lay.get(c) or {}).get(n)
                if sz is None:
                    break
                s = src[o:o + sz]
                if len(s) == sz and set(s) == {"c"} and o + sz <= len(b):
                    out["inst"][(c, i)][n] = ("fixed", b[o:o + sz].hex())
                elif "n" in s or len(s) < sz:
                    out["inst"][(c, i)][n] = ("unread", None)
                else:
                    out["inst"][(c, i)][n] = ("own", None)
                o += sz
        out["how"] = "upload.records sources (c fixed · u own · n not read)"
        return out
    kinds = ev.get("record_kinds")
    if isinstance(kinds, dict):
        ipath = path[:-len(".evidence.json")] + ".instances.json" if path.endswith(".evidence.json") else None
        modes = []
        if ipath and os.path.isfile(ipath):
            inst = json.load(open(ipath, encoding="utf-8"))
            want = (ev.get("modes") or {}).get(mode) if (mode and isinstance(ev.get("modes"), dict)) else None
            modes = [m for m in inst.get("modes") or [] if want is None or m.get("olt_type") in want]
        rvs = [m.get("record_values") or {} for m in modes]
        qvs = [m.get("qos_values") or {} for m in modes]
        for cs, attrs in kinds.items():
            if not isinstance(attrs, dict):
                continue
            ids = set()
            for rv in rvs:
                ids |= set((rv.get(cs) or {}).keys())
            for a, k in attrs.items():
                c, a = int(cs), int(a)
                if k in ("I", "L", "R"):
                    out["cls"][c][a] = ("own", None)
                    continue
                out["cls"][c][a] = ("unread", None)       # (U, KU, and a K whose bytes no instance document holds)
                if k != "K":
                    continue
                for i in ids:
                    vals = {(rv.get(cs) or {}).get(i, {}).get(str(a)) for rv in rvs if i in (rv.get(cs) or {})}
                    if len(vals) == 1 and None not in vals:
                        out["inst"][(c, int(i))][a] = ("fixed", vals.pop())
        if qvs and all(qvs):
            first = min((int(i) for q in qvs for i in (q.get("262") or {})), default=None)
            for cs in sorted({k for q in qvs for k in q}):
                ids = set()
                for q in qvs:
                    ids |= set((q.get(cs) or {}).keys())
                for i in ids:
                    attrs = set()
                    for q in qvs:
                        attrs |= set(((q.get(cs) or {}).get(i) or {}).keys())
                    for a in attrs:
                        if (int(cs), int(a), int(i)) == (262, 1, first):
                            out["inst"][(262, first)][1] = ("own", None)   # (the upload writes it: qos_alloc_id_src)
                            continue
                        vals = {((q.get(cs) or {}).get(i) or {}).get(a) for q in qvs if i in (q.get(cs) or {})}
                        if len(vals) == 1 and None not in vals:
                            out["inst"][(int(cs), int(i))][int(a)] = ("fixed", vals.pop())
        out["how"] = "record_kinds (K fixed with record_values · I / L / R own · U not read) + qos_values"
        return out
    settled = ev.get("record_settled")
    if isinstance(settled, dict):
        for ca, v in settled.items():
            c, a = ca.split(".")
            out["cls"][int(c)][int(a)] = ("fixed", v["v"])
        out["how"] = "record_settled (each attribute settled against the provenance run)"
    return out


def fixed_values(ctx, device, r):
    """W1446 part FT: the bytes the ORIGINAL's firmware FIXES -> ({(class, inst): {attr: hex}} | {"by_class": {class: {attr:
    hex}}}, how) or (None, why not) — a view of evidence_marks (W1446 FT3: one reader), its `fixed` marks over every variant, for a
    walk / decode reference. Families that mark no byte (EcoNet, MOS, CIG, the G-010G-D, a Huawei model without its instance
    document) — (None, why)."""
    if r.get("kind") not in ("walk", "decode") or not r.get("path"):
        return None, "the reference is not a firmware walk / decode"
    try:
        mk = evidence_marks(ctx, r["path"], ctx.layout(device))
    except Broken as e:
        raise Broken("%s: %s" % (device, e))
    if not mk["how"]:
        return None, "the evidence marks no fixed byte"
    if mk["cls"] and not mk["inst"] and all(k == "fixed" for d in mk["cls"].values() for k, _v in d.values()):
        return {"by_class": {c: {a: v for a, (_k, v) in d.items()} for c, d in mk["cls"].items()}}, mk["how"]
    out = {}
    for (c, i), d in mk["inst"].items():
        f = {a: v for a, (k, v) in d.items() if k == "fixed"}
        if f:
            out[(c, i)] = f
    if not out:
        return None, "the evidence marks no fixed byte (%s)" % mk["how"]
    return out, mk["how"]


def fixed_compare(fixed, recs, lay):
    """our upload records against the fixed bytes -> {"fixed", "equal", "differs", "differs_at": [c.a@inst]} (bytes)"""
    ours = collections.defaultdict(dict)
    for c, i, mk, v in recs:
        if v is None:
            continue
        for n, b in sys.modules["oud_oad"].split_attrs(lay, c, mk, v) or []:
            if b is not None:
                ours[(c, i)][n] = b
    want = {}
    if "by_class" in fixed:
        for (c, i), d in ours.items():
            for a, v in fixed["by_class"].get(c, {}).items():
                want[(c, i, a)] = v
    else:
        for (c, i), d in fixed.items():
            for a, v in d.items():
                want[(c, i, a)] = v
    n = eq = df = 0
    at = []
    for (c, i, a), v in sorted(want.items()):
        b = ours.get((c, i), {}).get(a)
        if b is None:
            continue
        fb = bytes.fromhex(v)
        k = min(len(fb), len(b))
        d = sum(1 for x in range(k) if fb[x] != b[x])
        n += k
        df += d
        eq += k - d
        if d:
            at.append("%d.%d@0x%04x" % (c, a, i))
    return {"fixed": n, "equal": eq, "differs": df, "differs_at": at}


# ------------------------------------------------------------------------------------------------------------ one device
def measure(ctx, device, cand=None):
    """every build of one device -> [build result]; cand (W1441 part TX): a candidate's installed local profile — built BY ITS
    NAME in the device's place (the device its based_on), measured against the device's reference; never by identity (a local
    profile is never automatic)"""
    if device not in ctx.refs:
        raise Broken("%s: the reference table (%s) has no entry for it" % (device, REFS))
    dev, m, builds = plan(ctx, device)
    _d, _m, src_dev, src_model = model_of(ctx, device)
    ident = identity_of(src_dev)
    r = ctx.refs[device]
    ledger = None
    if r.get("ledger"):
        ledger = ctx.oad.load_ledger(os.path.join(ctx.tree, "omci-utils-ng", "tools", "corpus", "oem_ledgers", r["ledger"]))
    lay = ctx.layout(device) if r["kind"] in BYTES_KINDS else None
    fixed, fixed_how = fixed_values(ctx, device, r)

    who = cand["device"]["name"] if cand else device

    def job(b):
        label, uni, name, rmode, olt = b
        onu = {"persona": who, "uni_type": uni}
        bn = one_build(ctx, "%s %s" % (who, label), onu, olt, local=cand)
        if bn["rc"] != 0 or bn["persona"] != who or bn["mode"] != name:
            raise Broken("%s %s by name: rc %d, persona %s, mode %s (%s laid): %s" % (
                who, label, bn["rc"], bn["persona"], bn["mode"], name, bn["err"]))
        bi = None
        if ident and not cand:
            bi = one_build(ctx, "%s %s id" % (device, label), dict(ident, uni_type=uni), olt)
            if bi["rc"] != 0:
                raise Broken("%s %s by identity: rc %d: %s" % (device, label, bi["rc"], bi["err"]))
        try:
            ref = reference(ctx, device, m, src_model, b, onu)
        except Absent as e:
            ref = {"kind": r["kind"], "absent": str(e)}
        return b, bn, bi, ref
    with concurrent.futures.ThreadPoolExecutor(max(1, ctx.jobs)) as ex:
        done = list(ex.map(job, builds))
    out = []
    for (label, uni, name, rmode, olt), bn, bi, ref in done:
        sp = (src_model.get("service_point") or {}).get("class")
        res = {"device": device if not cand else "%s (candidate %s)" % (device, who), "build": label, "kind": ref["kind"],
               "automatic": bool(ident) and dev.get("evidence") == "model" and not cand,
               "ours_count": len(bn["records"]), "own": sp not in (11, 329) or uni == ("veip" if sp == 329 else "pptp"),
               "zeros": bn["zeros"]}
        if bi is None:
            res["identity"] = "-"
        elif bi["persona"] != device:
            res["identity"] = "not applied (%s)" % (bi["persona"] or "-")
        elif bi["records"] == bn["records"] and bi["mode"] == bn["mode"]:
            res["identity"] = "same"
        else:
            res["identity"] = "differs"
        cmp_kw = dict(lay=lay, ledger=ledger, device=device, Point=ctx.oad.Point, classify=ctx.oad.classify)
        if ref.get("absent"):
            res["absent"] = ref["absent"]
        elif ref.get("other_mode"):
            res["other_mode"] = ref["other_mode"]
        elif ref["kind"] == "none":
            res["instances"] = compare_instances(ref["instances"], bn["records"])
            res["instances"]["of"] = ref["of"]
            if res["identity"] == "differs":
                res["identity_instances"] = compare_instances(ref["instances"], bi["records"])
                res["identity_instances"]["of"] = ref["of"]
        else:
            res["private"] = ref.get("private", False)
            if ref.get("port"):
                res["kind"] = "text@" + ref["port"]   # (the OEM text built at the model's own port type)
            res["cmp"] = compare(ref["records"], bn["records"], **cmp_kw)
            if res["identity"] == "differs":
                res["identity_cmp"] = compare(ref["records"], bi["records"], **cmp_kw)
        if res["identity"] == "differs":
            res["identity_count"] = len(bi["records"])
        if fixed is not None:
            res["fixed"] = fixed_compare(fixed, bn["records"], ctx.layout(device))
            res["fixed"]["how"] = fixed_how
        out.append(res)
    return out


# ------------------------------------------------------------------------------------------------------------ the lines
def fmt_counts(c):
    s = "OEM %d · ours %d · EQUAL %d · VALUE-UNKNOWN %d · VALUE-DIFFERS %d" % (
        c["oem"], c["ours"], c["equal"], c["unknown"], c["value"])
    if c["ledgered"]:
        s += " (ledgered %d)" % c["ledgered"]
    return s + " · MASK/SPLIT-DIFFERS %d · MISSING %d · EXTRA %d · order %d · common instances %d · distance %d" % (
        c["mask"], c["missing"], c["extra"], c["order"], c["common"], c["distance"])


def fmt_inst(x):
    return "NOT MEASURED (no OEM record list: the instance set of %s) · OEM instances %d · ours %d · common %d · missing %d · " \
           "extra %d · instance distance %d" % (x["of"], x["oem"], x["ours"], x["common"], x["missing"], x["extra"],
                                                x["distance"])


def ids_text(ks, private):
    by = collections.defaultdict(list)
    for c, i in ks:
        by[c].append(i)
    if private:
        return " ".join("%d:%d" % (c, len(v)) for c, v in sorted(by.items()))
    out = []
    for c, v in sorted(by.items()):
        rs = []
        for x in sorted(set(v)):
            if rs and x == rs[-1][1] + 1:
                rs[-1][1] = x
            else:
                rs.append([x, x])
        out.append("%d #%s%s" % (c, ",".join("0x%04x" % p if p == q else "0x%04x-0x%04x" % (p, q) for p, q in rs),
                                  "" if len(v) == len(set(v)) else " (%d records)" % len(v)))
    return "; ".join(out)


def lines_of(res, verbose=False):
    out = []
    for r in res:
        head = "%s %s by name:" % (r["device"], r["build"])
        if r.get("absent"):
            out.append("%s ABSENT — %s · by-identity %s" % (head, r["absent"], r["identity"]))
            continue
        if r.get("other_mode"):
            out.append("%s NOT MEASURED (the %s reference is of mode %s) · ours %d · by-identity %s" % (
                head, r["kind"], "/".join(r["other_mode"]), r["ours_count"], r["identity"]))
            continue
        if "instances" in r:
            out.append("%s %s · by-identity %s" % (head, fmt_inst(r["instances"]), r["identity"]))
            if r.get("identity_instances"):
                out.append("%s %s by identity: ours %d records · %s" % (r["device"], r["build"], r["identity_count"],
                                                                      fmt_inst(r["identity_instances"])))
            if verbose:
                for col in ("missing", "extra"):
                    if r["instances"]["detail"][col]:
                        out.append("    %s: %s" % (col, ids_text(r["instances"]["detail"][col], False)))
            continue
        out.append("%s [%s] %s%s%s · by-identity %s" % (head, r["kind"], fmt_counts(r["cmp"]["counts"]),
                                                       " · ours ZERO-FILLED %d B" % r["zeros"] if r.get("zeros") else "",
                                                       " · FIXED by the firmware %d B: equal %d, DIFFERS %d" % (
                                                           r["fixed"]["fixed"], r["fixed"]["equal"], r["fixed"]["differs"])
                                                       if r.get("fixed") else "", r["identity"]))
        if verbose and r.get("fixed") and r["fixed"]["differs_at"]:
            out.append("    fixed bytes that differ: %s" % ", ".join(r["fixed"]["differs_at"]))
        if r.get("identity_cmp"):
            out.append("%s %s by identity: [%s] %s" % (r["device"], r["build"], r["kind"], fmt_counts(r["identity_cmp"]["counts"])))
        if verbose:
            for col in ("missing", "extra", "mask", "value", "unknown", "ledgered"):
                if r["cmp"]["detail"].get(col):
                    out.append("    %s: %s" % (col, ids_text(r["cmp"]["detail"][col], r.get("private"))))
            if r["cmp"]["ledgered_rows"]:
                out.append("    ledger rows (attribute hits): %s" % ", ".join("%s %d" % kv for kv in sorted(r["cmp"]["ledgered_rows"].items())))
    return out


def numbers(res):
    """{register key: number} of the non-zero numbers of a run (absent references aside)"""
    out = {}
    for r in res:
        k = "%s %s" % (r["device"], r["build"])
        if "cmp" in r:
            n = r["cmp"]["counts"]["distance"]
            if n:
                out[k] = n
            if r.get("identity_cmp") and r["identity_cmp"]["counts"]["distance"]:
                out[k + " by-identity"] = r["identity_cmp"]["counts"]["distance"]
            if r.get("fixed") and r["fixed"]["differs"]:
                out[k + " fixed-differs"] = r["fixed"]["differs"]   # (W1446 FT: bytes the firmware fixes that ours sends otherwise)
        elif "instances" in r:
            if r["instances"]["distance"]:
                out[k + " instances"] = r["instances"]["distance"]
            if r.get("identity_instances") and r["identity_instances"]["distance"]:
                out[k + " by-identity instances"] = r["identity_instances"]["distance"]
    return out


def device_ok(res):
    """THE DEVICE'S VERDICT, over the builds of its model's own port type (its service point; both where it states none — the
    other port type's builds are measured and registered, never this verdict: the OEM's UNI is its own)"""
    own = [r for r in res if r["own"]]
    return bool(own) and all("cmp" in r and r["cmp"]["counts"]["distance"] == 0 and r["identity"] != "differs" for r in own)


def register_check(reg, got, carried):
    """-> [(verdict, key, registered, measured)] of every row that does not hold"""
    bad = []
    for k in sorted(set(reg) | set(got)):
        if k.split(" ")[0] in carried:
            continue
        a, b = reg.get(k), got.get(k)
        if a is None:
            bad.append(("NEW", k, None, b))
        elif b is None:
            bad.append(("STALE", k, a, 0))
        elif b > a:
            bad.append(("GROWN", k, a, b))
        elif b < a:
            bad.append(("LOWER", k, a, b))
    return bad


def summary(res):
    """the table's summary over each device's own port type: devices at distance 0 (device_ok), not measured (no build
    compared record for record), the three largest distances (a device's largest build)"""
    per = collections.OrderedDict()
    for r in res:
        per.setdefault(r["device"], [])
        if r["own"]:
            per[r["device"]].append(r)
    zero = [d for d, rs in per.items() if device_ok(rs)]
    unmeasured = [d for d, rs in per.items() if all("cmp" not in r for r in rs)]
    best = []
    for d, rs in per.items():
        ds = [r["cmp"]["counts"]["distance"] for r in rs if "cmp" in r]
        if ds:
            best.append((max(ds), d))
    best.sort(reverse=True)
    return {"devices": len(per), "distance_0": zero, "not_measured": unmeasured,
            "largest": [{"device": d, "distance": n} for n, d in best[:3]]}


def jsonable(res):
    def conv(x):
        if isinstance(x, dict):
            return {str(k): conv(v) for k, v in x.items()}
        if isinstance(x, (list, tuple, set)):
            return [conv(v) for v in (sorted(x) if isinstance(x, set) else x)]
        if isinstance(x, bytes):
            return None
        return x
    out = []
    for r in res:
        r = dict(r)
        for key in ("cmp", "identity_cmp"):
            if key in r:
                r[key] = {"counts": dict(r[key]["counts"]), "ledgered_rows": r[key]["ledgered_rows"]}
        for key in ("instances", "identity_instances"):
            if key in r:
                r[key] = {k: v for k, v in r[key].items() if k != "detail"}
        out.append(conv(r))
    return out


# ------------------------------------------------------------------------------------------------------------ the selftest
def selftest(tree, jobs):
    """(1) the comparison's columns, each planted alone in a synthetic pair; (2) the household reproduction (MA §6): by name
    OEM 126, ours 184 (ME 11 included), 99 extra, 41 missing, 77 common instances; by identity 32 records; and the same planted
    differences on the household's own lists"""
    fails = []

    def check(what, got, want):
        if got != want:
            fails.append("%s: %r, expected %r" % (what, got, want))
        print("%s %s" % ("ok  " if got == want else "FAIL", what))
    base = [(2, 0, 0x8000, b"\0" * 26), (5, 0x101, 0xf000, b"\1" * 26), (6, 0x101, 0xf000, b"\2" * 26),
            (6, 0x101, 0x0f00, b"\3" * 26), (7, 0, 0xfc00, b"\4" * 26)]
    c0 = compare(base, list(base))["counts"]
    check("the same list: distance 0, order 0, every record EQUAL", (c0["distance"], c0["order"], c0["equal"]), (0, 0, 5))
    c = compare(base, base + [(11, 0x101, 0xfffe, b"\0" * 26)])["counts"]
    check("a planted extra record reads EXTRA 1 (distance 1)", (c["extra"], c["missing"], c["distance"]), (1, 0, 1))
    c = compare(base, base[:1] + base[2:])["counts"]
    check("a planted missing record reads MISSING 1 (distance 1)", (c["missing"], c["extra"], c["distance"]), (1, 0, 1))
    c = compare(base, base[:4] + [(7, 0, 0xf800, b"\4" * 26)])["counts"]
    check("a planted mask difference reads MASK/SPLIT-DIFFERS 1 (distance 1)", (c["mask"], c["missing"], c["extra"]), (1, 0, 0))
    c = compare(base, [base[1], base[0]] + base[2:])["counts"]
    check("a planted order difference reads order 1, distance 0", (c["order"], c["distance"]), (1, 0))
    c = compare(base, base[:3] + [(6, 0x101, 0x0f00, b"\5" * 26)] + base[4:])["counts"]
    check("a planted value difference reads VALUE-DIFFERS 1 (bytes held)", (c["value"], c["distance"]), (1, 1))
    c = compare([(a, b_, m, None) for a, b_, m, _v in base], base)["counts"]
    check("a reference without bytes reads VALUE-UNKNOWN, never EQUAL", (c["unknown"], c["equal"], c["distance"]), (5, 0, 0))
    c = compare(base, base[:2] + [(6, 0x101, 0xff00, b"\2" * 26)] + base[4:])["counts"]
    check("a split difference (two OEM records, one of ours) reads MASK 1 + MISSING 1", (c["mask"], c["missing"]), (1, 1))
    # an omcid log session (bcmlog_upload, W1443 part GD): three queues of two fragments, the 2nd queue's answers lost, the 3rd's
    # first answer printed under the 2nd's header (its own count names it), one attribute printed with unknown bytes
    def ans(cmd_hdr, remaining, entry, frag, attrs):
        return {"type": "MIB Upload Next", "mask": cmd_hdr, "oem": {"kind": "upload_next", "remaining": remaining,
                                                                     "entry": entry, "frag": frag, "attrs": attrs}}
    a1 = {"1": {"offset": 6, "size": 1, "value": "00"}, "2": {"offset": 7, "size": 2, "value": "0100"}}
    a2 = {"13": {"offset": 6, "size": 8, "value": "??00" + "??" * 6}}
    sess = {"session": {"mib_upload": {"count": 6, "entries": [{"entry": n, "class": 277, "ordinal": n + 1, "attrs": {}}
                                                               for n in range(3)]},
                        "requests": [ans(0, 6, 0, 1, a1), ans(1, 5, 0, 2, a2), ans(2, 2, 2, 1, a1), ans(5, 1, 2, 2, a2)]}}
    sd = tempfile.mkdtemp(prefix="oud_bcm.", dir=os.environ.get("TMPDIR"))
    try:
        sp, ip = os.path.join(sd, "s.json"), os.path.join(sd, "ids.json")
        json.dump(sess, open(sp, "w"))
        json.dump({"classes": {"277": {"ids": [0x8000, 0x8001, 0x8002]}}}, open(ip, "w"))
        cnt, recs, gaps = bcmlog_upload(sp, ip)
        check("an omcid log session: records by the answer's own count, ids by ordinal, the lost queue placed with its siblings' "
              "masks and no bytes", (cnt, gaps, [(c_, i_, m_, v_ is None) for c_, i_, m_, v_ in recs]),
              (6, 2, [(277, 0x8000, 0xc000, False), (277, 0x8000, 0x0008, False), (277, 0x8001, 0xc000, True),
                      (277, 0x8001, 0x0008, True), (277, 0x8002, 0xc000, False), (277, 0x8002, 0x0008, False)]))
        _mod("oud_oad", os.path.join(HERE, "oem_answer_diff.py"))   # (the attribute split value_verdict reads)
        # FIXED BYTES (W1446 FT): the household's own case, synthetically — 133 #0 attributes 1-4 fixed zero by the firmware, ours
        # sends attribute 4 = 0x0102 (the module's own value): 2 bytes DIFFER at 133.4, the rest equal; a class-wide statement
        # (ZTE's form) applies at every instance of the class
        lay133 = {133: {1: 2, 2: 2, 3: 2, 4: 2}}
        fx = fixed_compare({(133, 0): {1: "0000", 2: "0000", 3: "0000", 4: "0000"}},
                           [(133, 0, 0xf000, bytes.fromhex("0000000000000102") + b"\0" * 18)], lay133)
        check("fixed bytes: the module's own value where the firmware fixes another reads DIFFERS, at its attribute",
              (fx["fixed"], fx["equal"], fx["differs"], fx["differs_at"]), (8, 6, 2, ["133.4@0x0000"]))
        fx = fixed_compare({"by_class": {133: {4: "0102"}}}, [(133, 0, 0xf000, bytes.fromhex("0000000000000102") + b"\0" * 18),
                                                             (133, 1, 0x1000, bytes.fromhex("0000") + b"\0" * 24)], lay133)
        check("fixed bytes: a class-wide statement holds at every instance", (fx["fixed"], fx["differs"], fx["differs_at"]),
              (4, 2, ["133.4@0x0001"]))
        lay13 = {277: {1: 1, 2: 2, 13: 8}}
        ours = [(277, 0x8000, 0x0008, bytes.fromhex("0200020002000200") + b"\0" * 18),
                (277, 0x8000, 0xc000, bytes.fromhex("000101") + b"\0" * 23)]
        c = compare(recs[:2], ours, lay=lay13)["counts"]
        check("an attribute the log printed with unknown bytes is never compared (VALUE-UNKNOWN), a known one that differs is "
              "(VALUE-DIFFERS)", (c["unknown"], c["value"]), (1, 1))
        json.dump({"classes": {"277": {"ids": [0x8000, 0x8001]}}}, open(ip, "w"))
        try:
            bcmlog_upload(sp, ip)
            check("an ids document that names fewer ids than the class uploads is BROKEN", "accepted", "broken")
        except Broken:
            check("an ids document that names fewer ids than the class uploads is BROKEN", "broken", "broken")
    finally:
        shutil.rmtree(sd, ignore_errors=True)
    # (2) the household, through the real builds
    scratch = tempfile.mkdtemp(prefix="oud_selftest.", dir=os.environ.get("TMPDIR"))
    try:
        ctx = Ctx(tree, scratch, jobs)
        # (W1445 part OC2: the household's reference is now its private RECORDING, on this machine alone; these clauses measure
        #  the household's builds against its WALK — in every checkout, and the one whose records hold no bytes, VALUE-UNKNOWN)
        ctx.refs["ptin_ont7sfu_bl"] = dict(ctx.refs["ptin_ont7sfu_bl"], kind="walk",
                                           path="repo:port_scoping/a4_specs/W1417_data/ptin_ont7sfu_bl_3FE7SW00000089.evidence.json")
        # the ledger: a value difference an upload_value row covers reads LEDGERED (not distance), one it does not VALUE-DIFFERS
        lay = {7: {n: 2 for n in range(1, 17)}}
        rec_o, rec_u = [(7, 1, 0xc000, b"\0\1\0\2" + b"\0" * 22)], [(7, 1, 0xc000, b"\0\3\0\2" + b"\0" * 22)]
        row = [{"id": "planted", "kind": ["upload_value"], "classes": [7], "attrs": [1], "why": "w", "source": "s"}]
        kw = dict(lay=lay, Point=ctx.oad.Point, classify=ctx.oad.classify)
        a = compare(rec_o, rec_u, ledger=row, **kw)
        b = compare(rec_o, rec_u, ledger=[dict(row[0], attrs=[2])], **kw)["counts"]
        check("a value difference its ledger row covers reads LEDGERED (distance 0), one it does not VALUE-DIFFERS",
              (a["counts"]["ledgered"], a["counts"]["distance"], a["ledgered_rows"], b["value"], b["distance"]),
              (1, 0, {"planted": 1}, 1, 1))
        measure_cache = [measure(ctx, "ptin_ont7sfu_bl")]
        r = [x for x in measure_cache[0] if x["build"] == "pptp"][0]
        c = r["cmp"]["counts"]
        # (the audit's absolute figures — OEM 126 · ours 184 · extra 99 · missing 41 · common 77 — were reproduced by this clause
        #  until W1440 S2 changed what the model uploads; the register holds the model's number now, and what stays true whatever
        #  the model presents is the reference's size and the harness's LAN port)
        check("household by name: the walk's reference holds 126 records and the build is measured against it",
              (c["oem"], c["ours"] > 0, c["common"] > 0), (126, True, True))
        onu = {"persona": "ptin_ont7sfu_bl", "uni_type": "pptp"}
        on = one_build(ctx, "selftest lan on", onu, None)["records"]
        off = one_build(ctx, "selftest lan off", onu, None, lan=False)["records"]
        check("household by name: ME 11 #0x0101 uploaded with the LAN port configured, and left out without it (one record less)",
              ((11, 0x101) in {(x[0], x[1]) for x in on}, (11, 0x101) in {(x[0], x[1]) for x in off}, len(on) - len(off)),
              (True, False, 1))
        # by identity: the household's model is by name only since W1439 part RG (no identity applies it: the build made with its
        # identity typed puts no model in force), and a model an identity DOES apply (the G-010G-R) gets its identity build
        # made and judged — "same" or "differs", never "-" (MA §6's 32-record by-identity upload was this model while automatic)
        check("household by identity: no identity applies it (by name only)", r["identity"], "not applied (-)")
        g = [x for x in measure(ctx, "g010g_r") if x["build"] == "pptp:alu"][0]
        check("an automatic model (g010g_r) gets its by-identity build made and judged", g["identity"] in ("same", "differs"), True)
        # the planted differences on the household's own lists
        dev, m, builds = plan(ctx, "ptin_ont7sfu_bl")
        _d, _m, _sd, src_model = model_of(ctx, "ptin_ont7sfu_bl")
        b = [x for x in builds if x[0] == "pptp"][0]
        ref = reference(ctx, "ptin_ont7sfu_bl", m, src_model, b, {"persona": "ptin_ont7sfu_bl", "uni_type": "pptp"})
        ours = one_build(ctx, "selftest household", {"persona": "ptin_ont7sfu_bl", "uni_type": "pptp"}, None)["records"]
        r0 = compare(ref["records"], ours)
        k0 = r0["counts"]
        k = compare(ref["records"], ours + [(65000, 1, 0x8000, b"\0" * 26)])["counts"]
        check("household + a planted extra: EXTRA +1", (k["extra"] - k0["extra"], k["distance"] - k0["distance"]), (1, 1))
        # a shared instance of one record on each side whose masks paired (the walk holds no bytes: VALUE-UNKNOWN)
        one = collections.Counter((c, i) for c, i, _m, _v in ours) + collections.Counter((c, i) for c, i, _m, _v in ref["records"])
        pick = next(x for x in r0["detail"]["unknown"] if one[x] == 2)
        n = next(n for n, x in enumerate(ours) if (x[0], x[1]) == pick)
        k = compare(ref["records"], ours[:n] + ours[n + 1:])["counts"]
        check("household − one shared record (%d #0x%04x): MISSING +1" % pick,
              (k["missing"] - k0["missing"], k["distance"] - k0["distance"]), (1, 1))
        k = compare(ref["records"], ours[:n] + [(pick[0], pick[1], ours[n][2] ^ 0x0001, ours[n][3])] + ours[n + 1:])["counts"]
        check("household with that record's mask changed: MASK/SPLIT-DIFFERS +1",
              (k["mask"] - k0["mask"], k["distance"] - k0["distance"]), (1, 1))
        k = compare(ref["records"], ours[1:] + ours[:1])["counts"]
        check("household with its first record moved last: order +1, distance unchanged",
              (k["order"] - k0["order"], k["distance"] - k0["distance"]), (1, 0))
    except (Broken, Absent) as e:
        fails.append("BROKEN: %s" % e)
        print("FAIL BROKEN: %s" % e)
    finally:
        shutil.rmtree(scratch, ignore_errors=True)
    print("selftest: %s" % ("PASS" if not fails else "FAIL (%d)" % len(fails)))
    return 0 if not fails else 1


# ------------------------------------------------------------------------------------------------------------ main
def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0], formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("device", nargs="?")
    ap.add_argument("--all", action="store_true")
    ap.add_argument("--tree", default=TREE)
    ap.add_argument("--json")
    ap.add_argument("--jobs", type=int, default=4)
    ap.add_argument("--register")
    ap.add_argument("--write-register", action="store_true")
    ap.add_argument("--absent-ok", action="store_true")
    ap.add_argument("--scratch")
    ap.add_argument("--selftest", action="store_true")
    ap.add_argument("--candidate")
    ap.add_argument("-v", action="store_true")
    try:
        a = ap.parse_args(argv)
    except SystemExit as e:
        return 3 if e.code else 0
    tree = os.path.abspath(a.tree)
    if a.selftest:
        return selftest(tree, a.jobs)
    cand = None
    if a.candidate:
        if a.device or a.all:
            print("oem_upload_diff: --candidate FILE alone (its device is its based_on)", file=sys.stderr)
            return 3
        try:
            cp = _mod("oud_candidate", os.path.join(HERE, "candidate_profile.py"))
            exp = json.load(open(a.candidate, encoding="utf-8"))
            cand = cp.installed(exp)
            a.device = (exp.get("based_on") or {}).get("name")
        except (OSError, ValueError, KeyError) as e:
            print("oem_upload_diff: --candidate %s: %s" % (a.candidate, e), file=sys.stderr)
            return 3
    if bool(a.device) == bool(a.all) or (a.write_register and not a.all) or (a.register and not a.all):
        print("oem_upload_diff: one DEVICE or --all (--register / --write-register with --all only)", file=sys.stderr)
        return 3
    scratch = a.scratch or tempfile.mkdtemp(prefix="oud.", dir=os.environ.get("TMPDIR"))
    os.makedirs(scratch, exist_ok=True)
    try:
        ctx = Ctx(tree, scratch, a.jobs)
        names = shipped(ctx)
        missing = sorted(set(names) - set(ctx.refs))
        stray = sorted(set(ctx.refs) - set(names))
        if missing or stray:
            raise Broken("the reference table (%s): %s%s" % (REFS, "no entry for %s" % ", ".join(missing) if missing else "",
                                                             "; entries naming no shipped device: %s" % ", ".join(stray)
                                                             if stray else ""))
        devices = names if a.all else [a.device]
        res = []
        for d in devices:
            res += measure(ctx, d, cand)
    except (Broken, Absent) as e:
        print("oem_upload_diff: BROKEN PROBE — %s" % e)
        return 2
    finally:
        if not a.scratch:
            shutil.rmtree(scratch, ignore_errors=True)
    for ln in lines_of(res, a.v):
        print(ln)
    absent = sorted({r["device"] for r in res if r.get("absent")})
    doc = {"format": 1, "results": jsonable(res)}
    rc = 0
    if a.all:
        sm = summary(res)
        doc["summary"] = sm
        print("summary (each device's own port type): %d devices · at distance 0: %s · not measured (instances only): %d (%s) · largest: %s" % (
            sm["devices"], ", ".join(sm["distance_0"]) or "none", len(sm["not_measured"]), ", ".join(sm["not_measured"]),
            ", ".join("%s %d" % (x["device"], x["distance"]) for x in sm["largest"])))
        regp = a.register or os.path.join(tree, "omci-utils-ng", "tools", "corpus", REGISTER)
        got = numbers(res)
        if a.write_register:
            if absent:
                print("oem_upload_diff: --write-register refused: the reference of %s is absent here" % ", ".join(absent))
                return 2
            with open(regp + ".tmp", "w", encoding="utf-8") as f:
                json.dump({"format": 1, "about": "W1440 S0: the ratchet register of oem_upload_diff.py --all (written by "
                           "--write-register, never by hand): per build the non-zero distance of its upload from the OEM's "
                           "(`DEVICE BUILD`), an identity build's that differs (`… by-identity`), a not-measured build's "
                           "instance distance (`… instances`), the bytes the firmware fixes that ours sends otherwise "
                           "(`… fixed-differs`, W1446 FT). A number may not grow; a row leaves at 0.",
                           "rows": dict(sorted(got.items()))}, f, indent=1)
                f.write("\n")
            os.replace(regp + ".tmp", regp)
            print("register: %d rows written to %s" % (len(got), regp))
        else:
            try:
                reg = json.load(open(regp, encoding="utf-8")).get("rows") or {}
            except (OSError, ValueError) as e:
                print("oem_upload_diff: BROKEN PROBE — the register %s: %s" % (regp, e))
                return 2
            bad = register_check(reg, got, set(absent) if a.absent_ok else set())
            for v, k, was, now in bad:
                print("register %s: %s — registered %s, measured %s" % (v, k, was, now))
            print("register: %s (%d rows, %d measured non-zero)" % ("HOLDS" if not bad else "FAIL", len(reg), len(got)))
            rc = 1 if bad else 0
    else:
        rc = 0 if device_ok(res) else 1
    if a.json:
        with open(a.json, "w", encoding="utf-8") as f:
            json.dump(doc, f, indent=1)
    if absent and not a.absent_ok:
        print("oem_upload_diff: BROKEN PROBE — the reference of %s is absent on this machine (--absent-ok carries it)" %
              ", ".join(absent))
        return 2
    return rc


if __name__ == "__main__":
    sys.exit(main())
