#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""recording_mine.py - W1446 part RM (TASKS #871): RE-MINE what we already hold for three kinds of data no tool read before.

    recording_mine.py sources                       every recording of an ORIGINAL ONT this machine holds (and which are absent)
    recording_mine.py gets    [--json OUT]          (1) each recording's Get answers per (class, instance, attribute), and every
                                                    attribute whose answered value differs from the same ONT's uploaded one
    recording_mine.py reads   [--json OUT]          (2) what OLTs READ, per OLT maker, across the filed sessions of OUR module
                                                    (port_scoping/tester_logs) and the recordings: the attributes Got, and the
                                                    pointer attributes of a Create / Set whose value names an id the ONT uploaded
                                                    — against decision_values.py's list
    recording_mine.py notify  [--json OUT]          (3) what an ONT SENDS BY ITSELF (alarm 16, AVC 17, test result 27) and the
                                                    alarm table a Get all alarms walks (11 / 12), per recording / session
    recording_mine.py olt-reads [--write]           (1) the Get answers of the shipped models' recordings as `olt_reads`
                                                    statements (src `recording …`, tag DATA): printed, or written into
                                                    tools/corpus/olt_reads/<model>.json (a recording outranks an INFERENCE /
                                                    "same" statement; a DATA statement of the same key stays and a differing
                                                    value is reported)
    recording_mine.py selftest                      the parsers on synthetic frames

INPUTS. A RAW recording (`seq t up|down len 0x.. <48 hex bytes>`: omci_trace --raw, pcap2rec.py, log2rec, ptinlog2rec.py,
bcmlog2rec.py) — a pcap / pcapng is converted with pcap2rec.py first; the filed sessions of OUR module are their scrubbed text
traces (run-omci_trace / run-omci_first .scrubbed.txt: `#n t=… down OLT>ONU tci=… <Type> request class C … inst 0x…
mask 0x…` and its `attr N Name = value` lines). Attribute sizes: oem_answer_diff.layout() (omcid's descriptors + the library's
classes). PRIVACY: the output names classes, instances of QoS / UNI entities, attributes and counts; it never prints an identity
or credential value (serial, password, LOID, MAC, IP, Alloc-ID, Port-ID: PRIVATE below), and a recording's OLT-G vendor id is a
maker code (4 letters, no operator). LIMITS: a Get answer is paired with its request by TCI (the first answer after it); an
extended (0x0B) frame is counted, never decoded; a session whose OLT maker neither the labels nor an OLT-G frame give counts as
`unknown`; the pointer pass names a Create / Set attribute whose descriptor name says pointer (or whose format is PTR) and whose
value is an id the same session's ONT uploaded."""
import argparse, collections, glob, json, os, re, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
TREE = os.path.abspath(os.path.join(HERE, "..", "..", ".."))
OU = os.path.join(TREE, "omci-utils-ng")
sys.path.insert(0, HERE)
import oem_answer_diff as oad   # noqa: E402  (layout, split_attrs, RAW)

KEEP = os.path.expanduser("~/ma5671a_scratch_keep")
# (label, the shipped model it is the original of | None, path spec, kind, what it is)
SOURCES = [
    ("fgw6", "fgw6", "repo:firmware_stash/ptin/captures/derived/2026-02-08_ptin_fgw6/run-omci_trace.txt", "recording",
     "MEO's FGW6 on a PTIN OLT (W1062, pcap2rec)"),
    ("gr141dg", "gr141dg", "keep:testers/jpatriarca/2026-11-12/meo-gr141dg-omci.pcapng", "recording",
     "MEO's GR141DG on a PTIN OLT (W1235, a tester's capture)"),
    ("gr241", "gr241", "repo:firmware_stash/ptin/captures/derived/2026-11-09_meo_gr241_notjones/run-omci_trace.txt", "recording",
     "MEO's GR241 on a PTIN OLT (W1443 GD: its omcid debug log, bcmlog2rec)"),
    ("ptin_ont7sfu_bl", "ptin_ont7sfu_bl", "repo:device_backup/live_ont_own_2026-12-03/onfibre/decoded/recording-omci_trace.txt",
     "recording", "the household's ONT7-SFU on its line, 2026-12-03 (its log table, ptinlog2rec)"),
    ("g010g_r", "g010g_r", "repo:omci-utils-ng/tools/corpus/mecmgr_sweep/m1_created/run-omci_trace.txt", "vendor_tool",
     "CIG's MecMgr AOCK38 executed on an ISAM session feed (W1171: the OEM's code, not a unit on a line)"),
    ("g010s_a_issue10", None, "repo:firmware_stash/omci_public/hwti_G-010S-A/omci_issue10.rec", "recording",
     "a Nokia G-010S-A on a line (public issue log, log2rec)"),
    ("g010s_a_issue6", None, "repo:firmware_stash/omci_public/hwti_G-010S-A/log_issue6.rec", "recording",
     "a Nokia G-010S-A on a line (public issue log)"),
    ("laz_capture", None, "keep:testers/laz/omci_recording.pcap", "recording", "a tester's capture (laz) of an ONT on his line"),
    ("hw_issue119", None, "repo:firmware_stash/omci_public/huawei_ont_dumps/hw_issue119.rec", "recording",
     "a Huawei HGU on a line (public capture)"),
]
# every other public .rec of an ONT (the omci_public folder): read for (2) and (3) only
PUBLIC_GLOB = "firmware_stash/omci_public/**/*.rec"
TESTER_LOGS = os.path.join(TREE, "port_scoping", "tester_logs")
LABELS = os.path.join(HERE, "corpus_labels.json")

# never printed / never stated (identity, credentials, a line's own numbers, the OLT's own)
PRIVATE_CLASSES = {7, 131, 134, 136, 137, 148, 157, 340, 65530}
PRIVATE_ATTRS = {(256, 1), (256, 2), (256, 3), (256, 10), (256, 11), (257, 1), (257, 3), (6, 3), (6, 5), (6, 9), (262, 1),
                 (268, 1), (2, 1)}
# live state: stated as "live", never as a value (the reading of one moment)
LIVE_ATTRS = {(263, 10), (263, 13), (263, 14), (257, 10), (11, 6), (11, 7), (256, 8), (329, 2), (6, 7), (264, 1), (82, 2),
              (90, 2), (90, 8), (90, 9), (90, 10), (90, 11), (90, 12)}   # (82 / 90: the video UNI / ANI states and RF levels)
PM_CLASSES = {24, 51, 52, 89, 267, 271, 272, 296, 312, 321, 322, 334, 341, 343, 344, 345, 425, 426}   # G.988 PM history data
MT_REQ = {4: "create", 6: "delete", 8: "set", 9: "get", 11: "get_all_alarms", 12: "get_all_alarms_next", 13: "mib_upload",
          14: "mib_upload_next", 15: "mib_reset", 18: "test", 24: "sync_time", 25: "reboot", 26: "get_next", 28: "get_current",
          29: "set_table"}
NOTIFY = {16: "alarm", 17: "avc", 27: "test_result"}
# a RAW line: oem_answer_diff's form, and omci_trace --raw's own rings (an upstream frame of 44 bytes: no MIC)
RAWL = re.compile(r"^(\d+) (\d+) (up|down) (\d+) 0x[0-9a-f]{2} ((?:[0-9a-f]{2}){40,48})(?: \[secret\])?$")
# the ONT-made classes whose uploaded ids an OLT's pointer may name (the T-CONTs, queues, schedulers, the ANI, the UNIs and their
# UNI-G, the cards): a pointer whose value is one of their uploaded ids is the OLT using the upload's value
POINTED = {5, 6, 11, 262, 263, 264, 277, 278, 329, 53, 82, 90, 91, 98, 134}


class Broken(Exception):
    pass


def resolve(spec):
    if spec.startswith("repo:"):
        return os.path.join(TREE, spec[5:])
    if spec.startswith("keep:"):
        return os.path.join(KEEP, spec[5:])
    raise Broken("a path is repo: or keep: (%s)" % spec)


_TMP = []


def raw_of(path):
    """a RAW recording's path (a pcap / pcapng converted by pcap2rec.py into a temporary file)"""
    if not path.endswith((".pcap", ".pcapng")):
        return path
    if not _TMP:
        _TMP.append(tempfile.mkdtemp(prefix="recmine."))
    out = os.path.join(_TMP[0], os.path.basename(path) + ".rec")
    if not os.path.isfile(out):
        r = subprocess.run([sys.executable, "-I", os.path.join(HERE, "pcap2rec.py"), path, out, "--clock", "zero"],
                           capture_output=True, text=True)
        if r.returncode not in (0, 1) or not os.path.isfile(out):
            raise Broken("pcap2rec could not read %s (rc %d)" % (os.path.basename(path), r.returncode))
    return out


def frames(path):
    """[(seq, 'up' | 'down', bytes)] of a RAW recording; extended frames counted apart"""
    out, ext = [], 0
    for line in open(raw_of(path), encoding="utf-8", errors="replace"):
        m = RAWL.match(line.strip())
        if not m:
            continue
        b = bytes.fromhex(m.group(5)) + bytes(48)
        b = b[:48]
        if len(b) < 40:
            continue
        if b[3] != 0x0A:
            ext += 1
            continue
        out.append((int(m.group(1)), m.group(3), b))
    return out, ext


def mt(b):
    return b[2] & 0x1F, bool(b[2] & 0x40), bool(b[2] & 0x20)   # action, AR, AK


def cls_inst(b):
    return b[4] << 8 | b[5], b[6] << 8 | b[7]


def first_upload(fr, lay):
    """{(class, inst): {attr: bytes | None}} and the ids by class of the FIRST complete baseline MIB upload (None: none)"""
    cnt, recs = None, []
    for _s, d, b in fr:
        a, ar, ak = mt(b)
        if d == "down" and a == 15 and cnt is not None and len(recs) < cnt:
            cnt, recs = None, []
        if d != "up" or not ak:
            continue
        if a == 13 and (cnt is None or len(recs) < cnt):
            cnt, recs = b[8] << 8 | b[9], []
        elif a == 14 and cnt is not None and len(recs) < cnt:
            recs.append(b)
            if len(recs) == cnt:
                break
    if cnt is None or len(recs) < cnt:
        return None, {}
    _order, mes = oad.upload_of(lay, recs)
    ids = collections.defaultdict(set)
    for c, i in mes:
        ids[c].add(i)
    return mes, ids


def get_answers(fr, lay):
    """[(seq, class, inst, attr, bytes)] of every Get answered result 0 (or 9: the attributes it carried) — paired by TCI"""
    pend, out = {}, []
    for s, d, b in fr:
        a, ar, ak = mt(b)
        if a != 9:
            continue
        tci = b[0] << 8 | b[1]
        if d == "down" and ar:
            pend[tci] = (s, b)
        elif d == "up" and ak and tci in pend:
            s0, q = pend.pop(tci)
            c, i = cls_inst(b)
            res, mask = b[8], b[9] << 8 | b[10]
            if res not in (0, 9) or not mask:
                continue
            for n, v in oad.split_attrs(lay, c, mask, b[11:36]):
                if v is not None:
                    out.append((s0, c, i, n, v))
    return out


_DESC = []
LIVE_NAME = re.compile(r"operational state|signal level|power level|level$|temperature|voltage|bias|up ?time|counter|"
                       r"current|received|transmitted|rx |tx |measured|sensed type|arc interval", re.I)


def live(c, a):
    """live state, stated as "live": the moment's reading (LIVE_ATTRS, or a descriptor name that says so)"""
    if (c, a) in LIVE_ATTRS:
        return True
    if not _DESC:
        _DESC.append(desc())
    x = _DESC[0].get(c, {}).get(a)
    return bool(x and LIVE_NAME.search(x.get("name", "")) and not re.search(r"pointer|ptr|threshold", x.get("name", ""), re.I))


def stateable(c, a):
    """an attribute whose value may be printed and stated (no identity, credential, line number or OLT value)"""
    return c not in PRIVATE_CLASSES and (c, a) not in PRIVATE_ATTRS


def pm_class(c):
    """a PM history data class (never stated: counters) — the G.988 PM classes and the vendor counters in that range"""
    return c in PM_CLASSES


def cmd_sources(a):
    rows = []
    for label, model, spec, kind, what in SOURCES:
        p = resolve(spec)
        rows.append({"label": label, "model": model, "kind": kind, "present": os.path.isfile(p), "what": what})
    pub = sorted(glob.glob(os.path.join(TREE, PUBLIC_GLOB), recursive=True))
    named = {resolve(s[2]) for s in SOURCES}
    for p in pub:
        if p not in named:
            rows.append({"label": os.path.relpath(p, os.path.join(TREE, "firmware_stash", "omci_public")), "model": None,
                         "kind": "recording", "present": True, "what": "a public recording (omci_public)"})
    for r in rows:
        print("%-44s %-16s %-11s %s  %s" % (r["label"], r["model"] or "-", r["kind"], "ok" if r["present"] else "ABSENT",
                                           r["what"]))
    return rows


def mine_gets(label, path, persona):
    lay = oad.layout(persona or "fgw6")
    fr, ext = frames(path)
    up, _ids = first_upload(fr, lay)
    gets = get_answers(fr, lay)
    by = collections.OrderedDict()
    for s, c, i, n, v in gets:
        by.setdefault((c, i, n), []).append((s, v))
    differ = []
    for (c, i, n), vals in by.items():
        u = (up or {}).get((c, i), {}).get(n)
        last = vals[-1][1]
        if u is not None and u != vals[0][1] and not live(c, n) and not pm_class(c):
            differ.append({"class": c, "inst": i, "attr": n, "first_get_seq": vals[0][0],
                           "upload": None if not stateable(c, n) else u.hex(),
                           "get": None if not stateable(c, n) else vals[0][1].hex()})
    return {"label": label, "frames": len(fr), "extended": ext, "upload": up is not None,
            "onu_made": sorted("%d #0x%04x" % k for k in (up or {})),
            "gets": len(gets), "attrs": [{"class": c, "inst": i, "attr": n, "values": sorted({v.hex() for _s, v in vals}),
                                          "seq": vals[0][0], "upload": ((up or {}).get((c, i), {}).get(n) or b"").hex() or None}
                                         for (c, i, n), vals in by.items()],
            "get_differs_from_upload": differ}


def cmd_gets(a):
    out = []
    for label, model, spec, kind, what in SOURCES:
        p = resolve(spec)
        if not os.path.isfile(p):
            print("%s: ABSENT" % label)
            continue
        r = mine_gets(label, p, model)
        r["kind"], r["model"] = kind, model
        out.append(r)
        print("%-18s frames %5d (extended %d) · upload %s · Get answers %d (%d attributes) · Get differs from upload: %d" % (
            label, r["frames"], r["extended"], "yes" if r["upload"] else "NONE", r["gets"], len(r["attrs"]),
            len(r["get_differs_from_upload"])))
        for d in r["get_differs_from_upload"]:
            print("    %d.%d #0x%04x  upload %s  get %s  (seq %d)" % (d["class"], d["attr"], d["inst"],
                                                                     d["upload"] or "(private)", d["get"] or "(private)",
                                                                     d["first_get_seq"]))
    if a.json:
        json.dump(out, open(a.json, "w"), indent=1)
    return out


# ------------------------------------------------------------------------------------------------ (2) what OLTs read
TXT_REQ = re.compile(r"^#(\d+) t=\S+ down OLT>ONU tci=0x[0-9a-f]+ (.+?) request class (\d+)(?: \([^)]*\))? inst (0x[0-9a-f]+)"
                     r"(?: mask (0x[0-9a-f]+))?")
TXT_ATTR = re.compile(r"^\s+attr (\d+) (.+?) = (.*)$")
TXT_UPL = re.compile(r"uploads ME (\d+) \([^)]*\) inst (0x[0-9a-f]+)")
TXT_TYPES = {"Get": "get", "Set": "set", "Create": "create", "Delete": "delete", "Get next": "get_next", "Test": "test",
             "Get current data": "get_current", "Get all alarms": "get_all_alarms", "Get all alarms next": "get_all_alarms_next"}


def desc():
    d = json.load(open(os.path.join(OU, "src", "omcid", "me_desc", "omcid751_me.json")))
    out = {}
    for c, v in d["classes"].items():
        out[int(c)] = {x["n"]: x for x in v["attrs"]}
    return out


def is_ptr(dsc, c, n, name=""):
    x = dsc.get(c, {}).get(n)
    return bool((x and x.get("fmt") == "PTR") or re.search(r"pointer|ptr", name or (x or {}).get("name", ""), re.I))


def session_txt(path):
    """a filed session's scrubbed text trace -> [(kind, class, inst, mask | None, {attr: (name, value text)})], uploaded ids"""
    reqs, ids, cur = [], collections.defaultdict(set), None
    for line in open(path, encoding="utf-8", errors="replace"):
        m = TXT_REQ.match(line)
        if m:
            kind = TXT_TYPES.get(m.group(2).replace("MIB ", "").strip(), m.group(2).strip().lower())
            cur = [kind, int(m.group(3)), int(m.group(4), 16), int(m.group(5), 16) if m.group(5) else None, {}]
            reqs.append(cur)
            continue
        u = TXT_UPL.search(line)
        if u:
            ids[int(u.group(1))].add(int(u.group(2), 16))
            cur = None
            continue
        t = TXT_ATTR.match(line)
        if t and cur is not None:
            cur[4][int(t.group(1))] = (t.group(2), t.group(3).strip())
        elif not line.startswith(" "):
            cur = None
    return reqs, ids


def raw_reqs(path, persona=None):
    """a RAW recording -> the same request list (Get masks; Set / Create attribute values by the layout), uploaded ids, the
    OLT-G vendor id an OLT Set carried (None: none)"""
    lay = oad.layout(persona or "fgw6")
    dsc = desc()
    fr, _ext = frames(path)
    _up, ids = first_upload(fr, lay)
    reqs, vendor = [], None
    for _s, d, b in fr:
        a, ar, ak = mt(b)
        if d != "down" or not ar:
            continue
        c, i = cls_inst(b)
        kind = MT_REQ.get(a, "action%d" % a)
        mask, attrs = None, {}
        if a in (9, 8, 28):
            mask = b[8] << 8 | b[9]
        if a == 8:
            for n, v in oad.split_attrs(lay, c, mask, b[10:36]):
                if v is not None:
                    attrs[n] = ((dsc.get(c, {}).get(n) or {}).get("name", ""), "0x" + v.hex())
            if c == 131 and mask & 0x8000 and 1 in attrs:
                vendor = bytes.fromhex(attrs[1][1][2:])[:4].decode("latin1", "replace")
        elif a == 4:
            sbc = [n for n, x in sorted(dsc.get(c, {}).items()) if len(x.get("prop", "")) > 2 and x["prop"][2] == "S"]
            m2 = 0
            for n in sbc:
                m2 |= 0x8000 >> (n - 1)
            if sbc:
                for n, v in oad.split_attrs(lay, c, m2, b[8:40]):
                    if v is not None:
                        attrs[n] = ((dsc.get(c, {}).get(n) or {}).get("name", ""), "0x" + v.hex())
        reqs.append([kind, c, i, mask, attrs])
    return reqs, ids, vendor


def int_of(v):
    try:
        return int(v, 0)
    except (TypeError, ValueError):
        return None


def tally(reqs, ids, dsc):
    """{"get": Counter((class, attr)), "names_upload": Counter((class, attr, pointed class)), "acts": Counter((kind, class))}"""
    get, names, acts = collections.Counter(), collections.Counter(), collections.Counter()
    for kind, c, i, mask, attrs in reqs:
        acts[(kind, c)] += 1
        if kind in ("get",) and mask:
            for n in range(1, 17):
                if mask & (0x8000 >> (n - 1)):
                    get[(c, n)] += 1
        if kind in ("create", "set"):
            for n, (name, val) in attrs.items():
                v = int_of(val)
                if v is None or v in (0, 0xFFFF) or not is_ptr(dsc, c, n, name):
                    continue   # (a null pointer names nothing)
                hit = [pc for pc, s in ids.items() if v in s and pc in POINTED]
                for pc in hit:
                    names[(c, n, pc)] += 1
    return {"get": get, "names_upload": names, "acts": acts}


def dv_list():
    sys.path.insert(0, HERE)
    import decision_values as dv
    return {(c, a): name for c, a, name, _why, _cond in dv.DV}


def cmd_reads(a):
    dsc = desc()
    labels = json.load(open(LABELS))
    sys.path.insert(0, HERE)
    by_maker = collections.defaultdict(lambda: {"sessions": 0, "get": collections.Counter(),
                                               "names_upload": collections.Counter(), "acts": collections.Counter()})
    srcs = []
    for sdir in sorted(glob.glob(os.path.join(TESTER_LOGS, "*"))):
        tr = [p for p in (os.path.join(sdir, "run-omci_trace.scrubbed.txt"), os.path.join(sdir, "run-omci_first.scrubbed.txt"))
              if os.path.isfile(p)]
        if not tr:
            continue
        name = os.path.basename(sdir)
        row = None
        for r in labels.get("testers") or []:
            if re.search(r["sessions"], name):
                row = r
                break
        maker = (row or {}).get("olt_vendor") or "unknown"
        reqs, ids = [], collections.defaultdict(set)
        for p in tr:
            rq, ii = session_txt(p)
            reqs += rq
            for k, v in ii.items():
                ids[k] |= v
        t = tally(reqs, ids, dsc)
        srcs.append({"source": name, "kind": "our module (filed session)", "maker": maker,
                     "requests": len(reqs)})
        agg = by_maker[maker]
        agg["sessions"] += 1
        for k in ("get", "names_upload", "acts"):
            agg[k].update(t[k])
    named = set()
    for label, model, spec, kind, what in SOURCES:
        p = resolve(spec)
        named.add(p)
        if not os.path.isfile(p):
            continue
        reqs, ids, vendor = raw_reqs(p, model)
        t = tally(reqs, ids, dsc)
        maker = vendor if vendor and re.fullmatch(r"[A-Z]{4}", vendor) else "unknown"
        srcs.append({"source": label, "kind": kind, "maker": maker, "requests": len(reqs)})
        agg = by_maker[maker]
        agg["sessions"] += 1
        for k in ("get", "names_upload", "acts"):
            agg[k].update(t[k])
    for p in sorted(glob.glob(os.path.join(TREE, PUBLIC_GLOB), recursive=True)):
        if p in named:
            continue
        try:
            reqs, ids, vendor = raw_reqs(p)
        except (Broken, OSError, ValueError):
            continue
        if not reqs:
            continue
        t = tally(reqs, ids, dsc)
        maker = vendor if vendor and re.fullmatch(r"[A-Z]{4}", vendor) else "unknown"
        srcs.append({"source": os.path.relpath(p, TREE), "kind": "public recording", "maker": maker, "requests": len(reqs)})
        agg = by_maker[maker]
        agg["sessions"] += 1
        for k in ("get", "names_upload", "acts"):
            agg[k].update(t[k])
    dvl = dv_list()
    allget, allnames, makers_of = collections.Counter(), collections.Counter(), collections.defaultdict(set)
    for mk, agg in by_maker.items():
        allget.update(agg["get"])
        for (c, n), k in agg["get"].items():
            makers_of[(c, n)].add(mk)
        for (c, n, pc), k in agg["names_upload"].items():
            allnames[(c, n, pc)] += k
            makers_of[("ptr", c, n)].add(mk)
    print("sources: %d (%s)" % (len(srcs), ", ".join("%s %d" % kv for kv in sorted(collections.Counter(
        s["kind"] for s in srcs).items()))))
    for mk in sorted(by_maker):
        agg = by_maker[mk]
        print("OLT maker %-8s sessions %3d · Get of %d class.attr · pointer-to-upload uses %d" % (
            mk, agg["sessions"], len(agg["get"]), len(agg["names_upload"])))
    read_not_listed = sorted(((c, n) for (c, n) in allget if (c, n) not in dvl and not pm_class(c)), key=lambda k: -allget[k])
    listed_never_read = sorted(k for k in dvl if k not in allget)
    print("\nREAD by an OLT, not in decision_values' list (class.attr: Gets, makers):")
    for k in read_not_listed:
        print("  %d.%d %s: %d (%s)" % (k[0], k[1], (dsc.get(k[0], {}).get(k[1]) or {}).get("name", "?"), allget[k],
                                       ",".join(sorted(makers_of[k]))))
    print("\nNAMED by an OLT's Create / Set as a pointer to an uploaded id (class.attr -> uploaded class: uses):")
    for (c, n, pc), k in sorted(allnames.items(), key=lambda kv: -kv[1]):
        print("  %d.%d %s -> %d: %d (%s)" % (c, n, (dsc.get(c, {}).get(n) or {}).get("name", "?"), pc, k,
                                            ",".join(sorted(makers_of[("ptr", c, n)]))))
    print("\nIN decision_values' list, never Got by any OLT in these sources:")
    for k in listed_never_read:
        print("  %d.%d %s" % (k[0], k[1], dvl[k]))
    js = {"sources": srcs, "by_maker": {mk: {"sessions": v["sessions"],
                                             "get": {"%d.%d" % k: n for k, n in sorted(v["get"].items())},
                                             "names_upload": {"%d.%d>%d" % k: n for k, n in sorted(v["names_upload"].items())}}
                                        for mk, v in sorted(by_maker.items())},
          "read_not_listed": ["%d.%d" % k for k in read_not_listed], "listed_never_read": ["%d.%d" % k for k in listed_never_read],
          "pointers": {"%d.%d>%d" % k: n for k, n in sorted(allnames.items())}}
    if a.json:
        json.dump(js, open(a.json, "w"), indent=1)
    return js


# ------------------------------------------------------------------------------------------------ (3) what an ONT sends
def notify_raw(path):
    fr, _ext = frames(path)
    out, alarms = [], {"get_all_alarms": [], "next": 0}
    t0 = None
    for s, d, b in fr:
        a, ar, ak = mt(b)
        if d == "up" and not ar and not ak and a in NOTIFY:
            c, i = cls_inst(b)
            entry = {"seq": s, "type": NOTIFY[a], "class": c, "inst": i}
            if a == 16:
                bits = [k for k in range(224) if b[8 + k // 8] & (0x80 >> (k % 8))]
                entry["alarms"] = bits
            elif a == 17:
                entry["mask"] = "%04x" % (b[8] << 8 | b[9])
            out.append(entry)
        if d == "up" and ak and a == 11:
            alarms["get_all_alarms"].append(b[8] << 8 | b[9])
        if d == "up" and ak and a == 12:
            alarms["next"] += 1
    return out, alarms


def notify_txt(path):
    out = []
    pat = re.compile(r"^#(\d+) t=\S+ up ONU>OLT tci=0x[0-9a-f]+ (Alarm|Attribute value change|Test result)\b.*?class (\d+)"
                     r"(?: \([^)]*\))? inst (0x[0-9a-f]+)(.*)$")
    for line in open(path, encoding="utf-8", errors="replace"):
        m = pat.match(line)
        if m:
            out.append({"seq": int(m.group(1)), "type": {"Alarm": "alarm", "Attribute value change": "avc",
                                                        "Test result": "test_result"}[m.group(2)],
                        "class": int(m.group(3)), "inst": int(m.group(4), 16), "rest": m.group(5).strip()[:80]})
    return out


def cmd_notify(a):
    res = []
    for label, model, spec, kind, what in SOURCES:
        p = resolve(spec)
        if not os.path.isfile(p):
            continue
        n, al = notify_raw(p)
        res.append({"source": label, "kind": kind, "notifications": n, "alarm_table": al})
    for sdir in sorted(glob.glob(os.path.join(TESTER_LOGS, "*"))):
        p = os.path.join(sdir, "run-omci_trace.scrubbed.txt")
        if os.path.isfile(p):
            n = notify_txt(p)
            if n:
                res.append({"source": os.path.basename(sdir), "kind": "our module (filed session)", "notifications": n})
    for r in res:
        c = collections.Counter((x["type"], x["class"]) for x in r["notifications"])
        print("%-44s %-26s %s%s" % (r["source"][:44], r["kind"][:26], ", ".join("%s %d x%d" % (t, cl, k) for (t, cl), k in
                                                                               sorted(c.items())) or "none",
                                   "" if "alarm_table" not in r else " · get-all-alarms answers %s, next %d" % (
                                       r["alarm_table"]["get_all_alarms"], r["alarm_table"]["next"])))
    if a.json:
        json.dump(res, open(a.json, "w"), indent=1)
    return res


# ------------------------------------------------------------------------------------------------ (1) as olt_reads statements
def cmd_olt_reads(a):
    changed = {}
    for label, model, spec, kind, what in SOURCES:
        if not model:
            continue
        p = resolve(spec)
        if not os.path.isfile(p):
            print("%s: ABSENT (not stated)" % label)
            continue
        r = mine_gets(label, p, model)
        path = os.path.join(HERE, "olt_reads", model + ".json")
        doc = json.load(open(path, encoding="utf-8"))
        ors = doc.setdefault("olt_reads", {})
        add, keep, conflict = 0, 0, []
        rel = spec.split(":", 1)[1]
        for x in r["attrs"]:
            c, i, n = x["class"], x["inst"], x["attr"]
            if not stateable(c, n) or pm_class(c):
                continue
            if r["upload"] and "%d #0x%04x" % (c, i) not in r["onu_made"]:
                continue   # (an instance the OLT created: a Get of it reads back the OLT's own values — no statement of the ONT's)
            vals = x["values"]
            g = "live" if live(c, n) else (vals[0] if len(vals) == 1 else None)
            if g is None:
                g = "live"   # (the ONT answered it with more than one value in the session: a moving value)
            key = "%d.%d@0x%04x" % (c, n, i)
            old = ors.get(key) or ors.get("%d.%d" % (c, n))
            src = "recording (W1446 RM): %s, %s — the ONT's own Get answer, first at seq %d%s" % (
                what, rel if not rel.startswith(("testers/", "device_backup/", "firmware_stash/")) else os.path.basename(rel),
                x["seq"], "" if len(vals) == 1 else " (%d values in the session)" % len(vals))
            if old is not None:
                strong = old.get("tag") == "DATA" and old.get("get") not in (None, "same", "unknown")
                if strong:
                    if old.get("get") not in (g, "live", "per_unit") and g != "live":
                        conflict.append((key, old.get("get"), g))
                    keep += 1
                    continue
            if key in ors and ors[key].get("src", "").startswith("recording (W1446 RM)") and ors[key].get("get") == g:
                keep += 1
                continue
            ent = {"get": g, "src": src, "tag": "DATA"}
            if "upload" in (ors.get(key) or {}) and kind not in ("recording", "vendor_tool"):
                ent["upload"] = ors[key]["upload"]
            ors[key] = ent
            add += 1
        changed[model] = (add, keep, conflict)
        print("%-16s statements added / refreshed %d · kept (a DATA statement already there) %d · conflicts %d" % (
            model, add, keep, len(conflict)))
        for k, o, g in conflict:
            print("    CONFLICT %s: stated %s, the recording answers %s" % (k, o, g))
        if a.write and add:
            with open(path, "w", encoding="utf-8") as f:
                f.write(olt_reads_text(doc))
    return changed


def olt_reads_text(doc):
    """an olt-reads-1 document in the transcription's own layout: the head members two spaces in, one statement a line"""
    head = ["  %s: %s" % (json.dumps(k), json.dumps(v, ensure_ascii=False)) for k, v in doc.items() if k != "olt_reads"]
    rows = ["    %s: %s" % (json.dumps(k), json.dumps(v, ensure_ascii=False)) for k, v in doc["olt_reads"].items()]
    return "{\n" + ",\n".join(head + ['  "olt_reads": {\n' + ",\n".join(rows) + "\n  }"]) + "\n}\n"


def selftest():
    bad = 0

    def ok(why, got, want):
        nonlocal bad
        good = got == want
        bad += not good
        print("  %-4s %s%s" % ("PASS" if good else "FAIL", why, "" if good else ": got %r want %r" % (got, want)))

    lay = {263: {1: 1, 2: 2, 3: 2}}
    req = bytes.fromhex("0001490a01078001" + "e000" + "00" * 30 + "00000028" + "00000000")
    ans = bytes.fromhex("0001290a01078001" + "00" + "e000" + "01" + "000f" + "0030" + "00" * 20 + "00000028" + "00000000")
    fr = [(1, "down", req[:48]), (2, "up", ans[:48])]
    g = get_answers(fr, lay)
    ok("a Get answer is paired by TCI and split by the layout", [(c, i, n, v.hex()) for _s, c, i, n, v in g],
       [(263, 0x8001, 1, "01"), (263, 0x8001, 2, "000f"), (263, 0x8001, 3, "0030")])
    alarm = bytes.fromhex("0000100a000b0101" + "80" + "00" * 27 + "00000028" + "00000000")
    n, _al = notify_raw_frames([(3, "up", alarm[:48])])
    ok("an alarm the ONT sends unasked is listed with its bit numbers", [(x["type"], x["class"], x["alarms"]) for x in n],
       [("alarm", 11, [0])])
    reqs, ids = session_txt_lines([
        "#1 t=1s down OLT>ONU tci=0x0001 Get request class 263 (ANI-G) inst 0x8001 mask 0xe000",
        "#2 t=1s up ONU>OLT tci=0x0002 MIB upload next response class 2 (ONU data) inst 0x0000 uploads ME 262 (T-CONT) inst 0x8001 "
        "mask 0xe000",
        "#3 t=1s down OLT>ONU tci=0x0003 Create request class 268 (GEM port network CTP) inst 0x0123",
        "      attr 2 T-CONT pointer = 0x8001"])
    t = tally(reqs, ids, {268: {2: {"fmt": "PTR", "name": "T-CONT ptr"}}})
    ok("a text session: the Get mask's attributes and a pointer naming an uploaded id",
       (sorted(t["get"]), sorted(t["names_upload"])), ([(263, 1), (263, 2), (263, 3)], [(268, 2, 262)]))
    print("recording_mine selftest: %s" % ("PASSED" if not bad else "FAILED (%d)" % bad))
    return 1 if bad else 0


def notify_raw_frames(fr):
    tmp = tempfile.NamedTemporaryFile("w", suffix=".rec", delete=False)
    for s, d, b in fr:
        tmp.write("%d 0 %s 48 0x00 %s\n" % (s, d, (b + bytes(48))[:48].hex()))
    tmp.close()
    try:
        return notify_raw(tmp.name)
    finally:
        os.unlink(tmp.name)


def session_txt_lines(lines):
    tmp = tempfile.NamedTemporaryFile("w", suffix=".txt", delete=False)
    tmp.write("\n".join(lines) + "\n")
    tmp.close()
    try:
        return session_txt(tmp.name)
    finally:
        os.unlink(tmp.name)


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("cmd", choices=("sources", "gets", "reads", "notify", "olt-reads", "selftest"))
    ap.add_argument("--json")
    ap.add_argument("--write", action="store_true")
    a = ap.parse_args(argv)
    if a.cmd == "selftest":
        return selftest()
    try:
        {"sources": cmd_sources, "gets": cmd_gets, "reads": cmd_reads, "notify": cmd_notify, "olt-reads": cmd_olt_reads}[a.cmd](a)
    except Broken as e:
        print("recording_mine: BROKEN PROBE: %s" % e, file=sys.stderr)
        return 2
    return 0


if __name__ == "__main__":
    sys.exit(main())
