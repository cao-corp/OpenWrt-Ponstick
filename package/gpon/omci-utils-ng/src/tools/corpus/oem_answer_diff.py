#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""oem_answer_diff.py - TASKS #687 / #672 requirement (1) (W1064): OUR omcid's answers against the OEM ONT's OWN answers to the
same OLT session. The golden is not a run of ours: it is the operator's own ONT, recorded (an ONT's raw OMCI capture turned into
a recording by pcap2rec.py — W1062: MEO's FGW6 on a PTIN OLT). corpus_run.py replays the recording's downstream frames into our
omcid; this tool pairs every request with the OEM's answer (by TCI) and ours (the run's worker.json `replies`), and names each
difference, attribute by attribute — then classifies it against a LEDGER of the differences we accept, each with its reason and
source. "From the OLT point of view there should be no distinction" (user, 2026-11-03): an unledgered difference is a defect.

    oem_answer_diff.py diff --worker WORK/worker.json --recording REC --ledger LEDGER.json [--tx TXLOG] [--json OUT] [--show N]
                       [--expect-open REGISTER] [--persona DEVICE]
    oem_answer_diff.py selftest                           the classifier's mutants (synthetic frames, no run), < 1 s

WHAT IS COMPARED (per request, by message type):
  Get                 the result, the attribute mask, each attribute's value (sizes: omcid's descriptor table src/omcid/me_desc +
                      the persona library's classes — src/presets/ merged by lib_dist.merge() (W1189 §1.2), the run's own persona first
                      (worker.json `persona`; none recorded: the FGW6's); the padding past the attributes is not compared —
                      an OEM's may be uninitialised memory, W1062 §4.1); the optional / execution masks
  MIB upload          the command count
  MIB upload next     NOT per index, and UPLOAD BY UPLOAD (W1334 §5.3 M1b finding 1: never the union of a run's uploads, where a
                      record or a value only a later upload holds hid behind an earlier one's): an upload = a recorded MIB upload
                      request and the upload-next requests after it, up to the next MIB upload or reset; each side's records are
                      its answers to them (ours with those the runner FED past the recorded ones — `synthetic`, corpus_run's upload
                      tail), cut at the count that side's own MIB upload answer announced; each upload is rebuilt into {(class,
                      instance): {attribute: value}} per side and the two compared as SETS — an ME one side uploads and the other
                      not (upload_missing / upload_extra), an attribute value that differs (upload_value), an attribute only one
                      side uploads (upload_attr); the order and the split of an ME over several messages are reported once per
                      upload (upload_shape), never per message. A run of several uploads prints a line per upload; an OPEN upload
                      record is named by its upload's MIB upload request (`upload #N`)
  Get next            the 29 table bytes (content_getnext)
  anything else       the whole content (result + masks; content)
  ONU-INITIATED (W1159, TASKS #736): every message the OEM sent unasked (the recording's upstream frames with AR and AK clear:
                      Alarm 16, AVC 17, Test result 27) against OURS (the run's omci_tx.log beside worker.json - every frame our
                      omcid sent - or --tx): a Test result pairs by its TCI (the Test's), any other by (type, class, instance) in
                      order of occurrence. A Test result's readings (type + 2-byte value, ANI-G / ONU-G) are compared as a LIST
                      of types (test_layout) and value by value (test_value, attr = the reading's type); an Alarm's bitmap
                      (bytes 8-35; its sequence number is not compared) and an AVC's mask + values: notify_content; one the OEM
                      sent and we did not: notify_missing; one we sent and the OEM did not: notify_extra
A LEDGER row is ONE CAUSE, whatever request reads it (W1334 §5.8 T3: the unit's serial read by a Get and by the upload is one row):
{"id", "kind": [result|mask|value|exec|upload_count|upload_missing|upload_extra|upload_value|upload_attr|upload_shape|
content_getnext|content|test_layout|test_value|notify_content|notify_missing|notify_extra, ...] (a list; one kind may be written
alone), "classes": [..], "instances": [..] (the ME ids), "attrs": [..], "actions": [..] (an upload record's action is
mib_upload_next; an ONU-initiated difference's test_result, alarm or avc), "results": [[OEM, ours], ..] (the result-code pairs of
a `result` difference the row covers), "seqs": [..] (W1204: the recording's sequence numbers of the requests the row covers — two
causes of one kind on one class, e.g. a MIB data sync read before a worker ran and one read after a log lost writes, each pinned
to its own requests; never beside an upload_* kind, whose points belong to no one request), "ours": a class OUR value must be in
(r684 part IH2: `not_zero` — at least one non-zero byte; kinds value / upload_value only: a row accepting a per-unit value states
what that value never is, so a regression to it stays OPEN) — each absent = any —, "why", "source"}. A row of the kind `result` must name its `actions` and its `results`: keyed by class alone it would take another
cause's answer (a Create the OEM refuses for want of the action, under a row for this module's own instance ids). An unknown key is
refused (a misspelt key would widen the row). A difference takes the FIRST row that covers it; a row nothing matched is printed
UNUSED.
THE REGISTER (--expect-open; W1334 §5.3 M1b finding 2 — the MecMgr sweep's exit, mecmgr_sweep/open_rows.json): the differences
expected OPEN, {"format": 1, "about", "causes": {WORD: {"what", "closes"?}}, "rows": [{kind, action, class, inst, attr, seq,
upload, detail, cause, question?}]} — each row under a cause the register names, and a row whose cause names no part that closes
it carries the question that settles it. A debt register: a row leaves in the commit that closes it, never one added to pass.
Exit: 0 every difference ledgered (--expect-open: the OPEN set EQUALS the register) · 1 an OPEN difference (--expect-open: a NEW
difference the register lacks or a STALE row no difference matches) · 2 BROKEN PROBE (no request paired, an input unreadable or
refused, a fed upload answer that follows no recorded request) · 3 usage. LIMITS: the run's fake driver answers every measured
value (PM counters, optical levels, the unit's own serial / MAC are this unit's) — those differences are ledgered by class, never
zeroed; the OEM's upstream MICs are zero in a pcap2rec recording (W1062 §0) and the MIC is not compared; an ONU-initiated message
our replay could not have sent (an alarm of a state the fake driver does not model: a LAN link, an RF receiver) is a difference
like any other - ledgered by its reason; a run whose OEM recording holds ONU-initiated messages and that has no tx log is a BROKEN
PROBE (nothing to compare them with); an upload the OEM's side holds no paired record of is not compared; an upload record
carries no sequence number, so `seqs` cannot pin one (`instances` can)."""
import argparse, collections, json, os, re, sys

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.abspath(os.path.join(HERE, "..", "..", "src", "omcid"))
RAW = re.compile(r"^(\d+) (\d+) (up|down) (\d+) 0x[0-9a-f]{2} ([0-9a-f]{96})(?: \[secret\])?$")
NOTIFY = {16: "alarm", 17: "avc", 27: "test_result"}
ACT = {4: "create", 6: "delete", 8: "set", 9: "get", 11: "get_all_alarms", 12: "get_all_alarms_next", 13: "mib_upload",
       14: "mib_upload_next", 15: "mib_reset", 18: "test", 24: "sync_time", 25: "reboot", 26: "get_next", 28: "get_current",
       29: "set_table"}


class Broken(Exception):
    pass


# ONE difference: its kind, the class, the attribute (None: the whole answer), the detail text, the recording's sequence number of
# the request (None: an upload record or a message we sent unasked), the action, the ME's instance, (OEM result, our result) where the
# two answers' result codes are compared, the sequence number of the MIB upload request whose upload holds it (upload_* kinds), and
# OUR value's bytes where one value is compared (value / upload_value; None elsewhere — what a row's `ours` class tests)
Point = collections.namedtuple("Point", "kind cls attr detail seq action inst result upload ours", defaults=(None,) * 6)


def layout(persona="fgw6"):
    """{class: {attr: size}} from omcid's descriptor tables and the persona library's classes (W1189: lib_dist.merge()) — the OEM's
    own layout of a class omcid does not model: the named persona's first (the recording's OEM: the FGW6), then any other
    persona's that lays the class out (two personas may lay one class out differently — Huawei's 350 is not the FGW6's)"""
    lay = {}
    d = json.load(open(os.path.join(SRC, "me_desc", "omcid751_me.json")))
    for c, v in d["classes"].items():
        lay[int(c)] = {a["n"]: a["size"] for a in v["attrs"]}
    later = json.load(open(os.path.join(SRC, "me_desc", "omcid819_later.json")))
    for c, rows in (later.get("append") or {}).items():
        for a in rows:
            lay.setdefault(int(c), {})[a["n"]] = a["size"]
    sys.path.insert(0, os.path.join(SRC, "..", "presets"))
    import lib_dist                                  # W1189 §1.2: the source compiled, with its provenance
    lib = lib_dist.merge()
    # W1159: a persona with the behaviour dyn_pwr_later presents ME 336 in its later layout (omcid_me_equip.c
    # omcid_dyn_pwr_later); library format 4: a device = its entry + its model (lib_dist.views)
    me = [p for p in lib_dist.views(lib) if p.get("name") == persona]
    if me and "dyn_pwr_later" in ((me[0].get("policy") or {}).get("behaviours") or []):
        for c, v in (later.get("a4") or {}).items():
            lay[int(c)] = {a["n"]: a["size"] for a in v["attrs"]}
    ps = sorted(lib_dist.views(lib) + lib.get("families", []), key=lambda p: p.get("name") != persona)
    for p in ps:
        # W1297: of a class's OLT-release entries (`when`), the one that holds for no stated release (the last) lays it out —
        # the recordings' OLTs are not identified here
        done = set()
        for c in sorted(p.get("classes", []), key=lambda c: "when" in c):
            # (a class the named persona's OEM `replaces` — another class under omcid's number — takes its layout)
            if "attrs" in c and (c["class"] not in lay or (c.get("replaces") and p.get("name") == persona and
                                                           c["class"] not in done)):
                done.add(c["class"])
                lay[c["class"]] = {a["n"]: (4 if a.get("table") else a["size"]) for a in c["attrs"]}
            elif "attrs" in c and p.get("name") == persona and not c.get("replaces"):
                # W1334 §5.2.1 F2: a restatement of omcid's class by the device in force — a DERIVED class appends the
                # attributes omcid's class lacks (omcid_library.c: past omcid's last, never a table): the instrument reads
                # them by value, at the size the device states
                for a in c["attrs"]:
                    if a["n"] not in lay[c["class"]] and not a.get("table"):
                        lay[c["class"]][a["n"]] = a["size"]
    return lay


def split_attrs(lay, cls, mask, vals):
    """[(attr, bytes)] in attribute order; an attribute whose size is unknown ends the walk with (attr, None) and the rest"""
    out, o = [], 0
    sizes = lay.get(cls)
    for n in range(1, 17):
        if not mask & (0x8000 >> (n - 1)):
            continue
        if not sizes or n not in sizes:
            out.append((n, None))
            return out
        out.append((n, bytes(vals[o:o + sizes[n]])))
        o += sizes[n]
    return out


def records(path):
    recs = []
    for l in open(path, encoding="utf-8", errors="replace"):
        m = RAW.match(l.strip())
        if m:
            recs.append((int(m.group(1)), m.group(3), bytes.fromhex(m.group(5))))
    return recs


def pairs_of(recs, replies):
    """[(seq, request, oem answer, our answer)] — the OEM's answer: the first upstream record after the request with its TCI"""
    by_seq = {s: (d, b) for s, d, b in recs}
    ups = {}
    for s, d, b in recs:
        if d == "up" and b[2] & 0x20:
            ups.setdefault((b[0] << 8 | b[1]), []).append((s, b))
    out = []
    for r in replies:
        s = r.get("seq")
        if s is None or s not in by_seq or by_seq[s][0] != "down":
            continue
        req = by_seq[s][1]
        tci = req[0] << 8 | req[1]
        oem = next((b for us, b in ups.get(tci, []) if us > s), None)
        if oem is None or not r.get("reply"):
            continue
        ours = req[:2] + bytes.fromhex(r["reply"])
        out.append((s, req, oem, ours))
    return out


def diff_pair(lay, req, oem, ours):
    """the differences of one request's two answers: [Point] (kind, class, attr, detail, the request's instance, and the
    (OEM, ours) result pair where the result codes differ)"""
    act, cls, inst = req[2] & 0x1f, req[4] << 8 | req[5], req[6] << 8 | req[7]
    co, cu = oem[8:40], ours[8:40]
    d = []

    def pt(kind, attr, detail, result=None, ours=None):
        return Point(kind, cls, attr, detail, inst=inst, result=result, ours=ours)
    if req[3] == 0x0B:
        # W1159: an EXTENDED exchange - each answer's content by its own length (bytes 8-9; a raw line holds the first 38 of
        # it): the length is part of the answer, the bytes past it (the MIC, a line's padding) are not
        lo, lu = oem[8] << 8 | oem[9], ours[8] << 8 | ours[9]
        co, cu = oem[10:10 + lo], ours[10:10 + lu]
        if not co or not cu or co[0] != cu[0]:
            return [pt("result", None, "%s vs %s" % (co[:1].hex(), cu[:1].hex()), (co[0], cu[0]) if co and cu else None)]
        if act == 9:
            if co[1:7] != cu[1:7]:
                d.append(pt("mask", None, "%s vs %s" % (co[1:7].hex(), cu[1:7].hex())))
            mo = co[1] << 8 | co[2] if len(co) >= 3 else 0
            if co[1:3] == cu[1:3]:
                ao, au = dict(split_attrs(lay, cls, mo, co[7:])), dict(split_attrs(lay, cls, mo, cu[7:]))
                for n in sorted(set(ao) & set(au)):
                    if ao[n] is None or au[n] is None:
                        if co[7:] != cu[7:]:
                            d.append(pt("value", n, "attribute %d: size unknown, the bytes differ" % n))
                        break
                    if ao[n] != au[n]:
                        d.append(pt("value", n, "attribute %d: %s vs %s" % (n, ao[n].hex(), au[n].hex()), ours=au[n]))
        elif act != 14 and (lo != lu or co != cu):
            d.append(pt("content", None, "length %d %s vs length %d %s" % (lo, co[:8].hex(), lu, cu[:8].hex())))
        return d
    if act == 9:
        if co[0] != cu[0]:
            return [pt("result", None, "%d vs %d" % (co[0], cu[0]), (co[0], cu[0]))]
        mo, mu = co[1] << 8 | co[2], cu[1] << 8 | cu[2]
        if mo != mu:
            d.append(pt("mask", None, "0x%04x vs 0x%04x" % (mo, mu)))
        ao = dict(split_attrs(lay, cls, mo, co[3:28]))
        au = dict(split_attrs(lay, cls, mu, cu[3:28]))
        for n in sorted(set(ao) & set(au)):
            if ao[n] is None or au[n] is None:
                if co[3:28] != cu[3:28]:
                    d.append(pt("value", n, "attribute %d: size unknown, the bytes differ" % n))
                break
            if ao[n] != au[n]:
                d.append(pt("value", n, "attribute %d: %s vs %s" % (n, ao[n].hex(), au[n].hex()), ours=au[n]))
        if co[28:32] != cu[28:32]:
            d.append(pt("exec", None, "%s vs %s" % (co[28:32].hex(), cu[28:32].hex())))
    elif act == 13:
        if co[:2] != cu[:2]:
            d.append(pt("upload_count", None, "%d vs %d" % (co[0] << 8 | co[1], cu[0] << 8 | cu[1])))
    elif act == 14:
        pass                                  # an upload is compared as a whole, upload by upload (uploads_of, upload_cmp)
    elif act == 26:
        if co[:3] != cu[:3]:
            d.append(pt("result", None, "%s vs %s" % (co[:3].hex(), cu[:3].hex()), (co[0], cu[0])))
        elif co[3:32] != cu[3:32]:
            d.append(pt("content_getnext", None, "the table bytes differ"))
    else:
        if co[0] != cu[0]:
            d.append(pt("result", None, "%d vs %d" % (co[0], cu[0]), (co[0], cu[0])))
        elif co != cu:
            d.append(pt("content", None, "%s vs %s" % (co[:8].hex(), cu[:8].hex())))
    return d


def upload_of(lay, answers):
    """[(class, inst, mask)] in order and {(class, inst): {attr: bytes | None}} from the MIB-upload-next answers of ONE upload"""
    order, mes = [], {}
    for b in answers:
        c = b[8:40]
        cls, inst, mask = c[0] << 8 | c[1], c[2] << 8 | c[3], c[4] << 8 | c[5]
        if cls == 0 and inst == 0:
            continue
        order.append((cls, inst, mask))
        me = mes.setdefault((cls, inst), {})
        for n, v in split_attrs(lay, cls, mask, c[6:32]):
            me.setdefault(n, v)
    return order, mes


def announced(answer):
    """the command count a baseline MIB upload answer announces (None: no answer, or not a baseline one)"""
    return answer[8] << 8 | answer[9] if answer is not None and len(answer) >= 10 and answer[3] == 0x0A else None


def uploads_of(recs, pairs, replies):
    """THE UPLOADS OF A RUN, each on its own (W1334 §5.3 M1b finding 1: never their union — a record or a value only a later
    upload holds hid behind an earlier one's). An upload = a recorded MIB upload request (13) and the upload-next requests (14)
    after it, up to the next MIB upload or MIB reset (15). Per side, its records are the answers to those requests that pair (the
    OEM's and ours), ours followed by the answers to the requests the runner FED after the recorded ones (`synthetic`: the build
    announced more than the recorded module, corpus_run.upload_tail — W1334 §5.2.1 F1; each placed in the upload whose last
    recorded request it follows), cut at the count that side's own answer to the MIB upload request announced (an answer past it
    is not a record of that side's upload). -> [{"seq": the MIB upload request's sequence number (None: upload-next requests
    before any), "announced": (OEM, ours), "oem": [answer], "ours": [answer]}]"""
    pm = {s: (o, u) for s, r, o, u in pairs}
    ups, cur, at = [], None, {}
    for s, d, b in recs:
        if d != "down":
            continue
        act = b[2] & 0x1f
        if act == 13:
            o, u = pm.get(s, (None, None))
            cur = {"seq": s, "announced": (announced(o), announced(u)), "oem": [], "ours": [], "reqs": []}
            ups.append(cur)
        elif act == 15:
            cur = None
        elif act == 14:
            if cur is None:
                cur = {"seq": None, "announced": (None, None), "oem": [], "ours": [], "reqs": []}
                ups.append(cur)
            cur["reqs"].append(s)
            at[s] = cur
            if s in pm:
                cur["oem"].append(pm[s][0])
                cur["ours"].append(pm[s][1])
    seq_of_k = {r.get("k"): r.get("seq") for r in replies if not r.get("synthetic")}
    for r in replies:
        if r.get("synthetic") and r.get("reply") and r.get("req", "")[:2] in ("4e", "0e"):
            u = at.get(seq_of_k.get(r.get("k")))
            if u is None:
                raise Broken("a fed upload-next answer (k %s) follows no recorded upload-next request" % r.get("k"))
            u["ours"].append(b"\0\0" + bytes.fromhex(r["reply"]))
            u["fed"] = u.get("fed", 0) + 1
    for u in ups:
        no, nu = u["announced"]
        # (the counts before the cut — `upload` prints them: requests the recording holds, answers each side gave, those fed)
        u["asked"], u["answers"], u["fed"] = len(u["reqs"]), (len(u["oem"]), len(u["ours"])), u.get("fed", 0)
        u["oem"] = u["oem"][:no] if no is not None else u["oem"]
        u["ours"] = u["ours"][:nu] if nu is not None else u["ours"]
        del u["reqs"]
    return [u for u in ups if u["oem"] or u["ours"]]


def upload_cmp(lay, oem, ours, seq=None):
    """the differences of ONE upload, each side's records as a set: [Point]"""
    oo, om = upload_of(lay, oem)
    uo, um = upload_of(lay, ours)

    def pt(kind, k, attr, detail, ours=None):
        return Point(kind, k[0] if k else None, attr, detail, action="mib_upload_next", inst=k[1] if k else None, upload=seq,
                     ours=ours)
    d = []
    for k in sorted(set(om) - set(um)):
        d.append(pt("upload_missing", k, None, "ME %d 0x%04x: the OEM uploads it, we do not" % k))
    for k in sorted(set(um) - set(om)):
        d.append(pt("upload_extra", k, None, "ME %d 0x%04x: we upload it, the OEM does not" % k))
    for k in sorted(set(om) & set(um)):
        a, b = om[k], um[k]
        for n in sorted(set(a) | set(b)):
            if n not in a or n not in b:
                d.append(pt("upload_attr", k, n, "ME %d 0x%04x attribute %d: uploaded by %s only" %
                            (k[0], k[1], n, "the OEM" if n in a else "us")))
            elif a[n] is None or b[n] is None:
                d.append(pt("upload_value", k, n, "ME %d 0x%04x attribute %d: size unknown" % (k[0], k[1], n)))
            elif a[n] != b[n]:
                d.append(pt("upload_value", k, n, "ME %d 0x%04x attribute %d: %s vs %s" % (k[0], k[1], n, a[n].hex(),
                                                                                        b[n].hex()), ours=b[n]))
    if [x[:2] for x in oo] != [x[:2] for x in uo]:
        d.append(pt("upload_shape", None, None, "the order / split of the MEs over the messages differs (%d OEM messages, %d ours)"
                    % (len(oo), len(uo))))
    return d


def upload_diff(lay, uploads):
    """every upload of the run compared on its own: [Point], each carrying its upload's MIB upload request (`upload`)"""
    d = []
    for u in uploads:
        if u["oem"]:                          # an upload the OEM's side holds no record of is not compared (nothing paired)
            d += upload_cmp(lay, u["oem"], u["ours"], u["seq"])
    return d


def readings(c):
    """[(type, value)] of a Test result's content (type 0 ends the list)"""
    out = []
    for o in range(0, len(c) - 2, 3):
        if not c[o]:
            break
        out.append((c[o], c[o + 1] << 8 | c[o + 2]))
    return out


def tx_frames(path):
    """our omcid's sent frames in order (omci_tx.log: "k hex" per line)"""
    out = []
    for l in open(path, encoding="utf-8", errors="replace"):
        p = l.split()
        if len(p) == 2 and re.fullmatch(r"[0-9a-f]+", p[1]) and len(p[1]) >= 16:
            out.append(bytes.fromhex(p[1]))
    return out


def notify_diff(oem, ours):
    """the ONU-initiated messages, OEM (the recording's) vs ours: [Point]"""
    def key(b):
        return b[2] & 0x1f, b[4] << 8 | b[5], b[6] << 8 | b[7]

    def content(b):
        return b[10:10 + (b[8] << 8 | b[9])] if b[3] == 0x0B else b[8:40]
    d, used = [], set()
    ours_by_tci = {}
    for i, b in enumerate(ours):
        if key(b)[0] == 27:
            ours_by_tci.setdefault(b[0] << 8 | b[1], []).append(i)
    nth = {}
    for s, b in oem:
        mt, cls, inst = key(b)
        act = NOTIFY.get(mt, str(mt))

        def pt(kind, attr, detail):
            return Point(kind, cls, attr, detail, s, act, inst)
        if mt == 27:
            cand = [i for i in ours_by_tci.get(b[0] << 8 | b[1], []) if i not in used and key(ours[i]) == key(b)]
        else:
            k = nth.get((mt, cls, inst), 0)
            nth[(mt, cls, inst)] = k + 1
            same = [i for i, u in enumerate(ours) if key(u) == (mt, cls, inst)]
            cand = [same[k]] if k < len(same) else []
        if not cand:
            d.append(pt("notify_missing", None, "%s class %d 0x%04x: the OEM sent it, we did not" % (act, cls, inst)))
            continue
        u = ours[cand[0]]
        used.add(cand[0])
        co, cu = content(b), content(u)
        if mt == 27 and cls in (256, 263):
            ro, ru = readings(co), readings(cu)
            if [t for t, v in ro] != [t for t, v in ru]:
                d.append(pt("test_layout", None, "readings %s vs %s" % ([t for t, v in ro], [t for t, v in ru])))
            else:
                for (t, vo), (_t, vu) in zip(ro, ru):
                    if vo != vu:
                        d.append(pt("test_value", t, "type %d: 0x%04x vs 0x%04x" % (t, vo, vu)))
        elif mt == 16:
            if co[:28] != cu[:28]:
                d.append(pt("notify_content", None, "alarm bitmap %s vs %s" % (co[:28].hex(), cu[:28].hex())))
        elif co != cu:
            d.append(pt("notify_content", None, "%s vs %s" % (co[:8].hex(), cu[:8].hex())))
    for i, u in enumerate(ours):
        mt, cls, inst = key(u)
        if i not in used:
            act = NOTIFY.get(mt, str(mt))
            d.append(Point("notify_extra", cls, None, "%s class %d 0x%04x: we sent it, the OEM did not" % (act, cls, inst), None,
                           act, inst))
    return d


def row_takes(r, p):
    """does ledger row r cover difference p — every key the row states holds for it (`results` filters the differences that
    carry a result pair, the kind `result`; another kind carries none)"""
    return (p.kind in r["kind"] and
            ("classes" not in r or p.cls in r["classes"]) and
            ("attrs" not in r or p.attr in r["attrs"]) and
            ("actions" not in r or p.action in r["actions"]) and
            ("instances" not in r or p.inst in r["instances"]) and
            ("results" not in r or p.result is None or list(p.result) in r["results"]) and
            ("results" not in r or p.kind != "result" or p.result is not None) and
            ("seqs" not in r or p.seq in r["seqs"]) and
            ("ours" not in r or (p.ours is not None and VALUE_CLASSES[r["ours"]](p.ours))))


def classify(diffs, ledger):
    """[(Point, row id | None)] and the hit count per row id — a difference takes the FIRST row that covers it"""
    hits = {r["id"]: 0 for r in ledger}
    out = []
    for p in diffs:
        row = next((r["id"] for r in ledger if row_takes(r, p)), None)
        if row:
            hits[row] += 1
        out.append((p, row))
    return out, hits


KINDS = ("result", "mask", "value", "exec", "upload_count", "upload_missing", "upload_extra", "upload_value", "upload_attr",
         "upload_shape", "content_getnext", "content", "test_layout", "test_value", "notify_content", "notify_missing",
         "notify_extra")
ROW_KEYS = {"id", "kind", "classes", "attrs", "actions", "instances", "results", "seqs", "ours", "why", "source"}
# a row's `ours`: the class OUR value must be in for the row to take the difference (r684 part IH2) — a row that accepts a value
# per unit (the unit's MAC) states what that value never is, so a regression to it (a zero MAC: an IP host bound to nothing)
# stays OPEN instead of hiding under the row
VALUE_CLASSES = {"not_zero": lambda b: any(b)}


def _ints(v, lo, hi, none_ok=False):
    return isinstance(v, list) and v and all((x is None and none_ok) or (isinstance(x, int) and not isinstance(x, bool) and
                                                                       lo <= x <= hi) for x in v)


def load_ledger(path):
    """the ledger's rows, each its `kind` a list (one kind may be written alone); refused (Broken) where a row is not ONE CAUSE
    keyed tightly: an unknown key (a misspelt key would widen the row), a `result` kind without the `actions` and the (OEM, ours)
    `results` pairs it covers (W1334 §5.8 T3: a hardware row must never take another cause's refusal of the same class), `seqs`
    beside an upload_* kind (an upload record answers no one request)"""
    d = json.load(open(path, encoding="utf-8"))
    rows = d.get("rows")
    if d.get("format") != 1 or not isinstance(rows, list):
        raise Broken("%s: format 1 with a rows list expected" % path)
    ids = set()
    for r in rows:
        k = r.get("kind")
        k = [k] if isinstance(k, str) else k
        if (not isinstance(k, list) or not k or len(set(k)) != len(k) or any(x not in KINDS for x in k) or not r.get("id") or
                not r.get("why") or not r.get("source") or r["id"] in ids):
            raise Broken("%s: row %r needs a unique id, its kinds (known, none twice), why and source" % (path, r.get("id")))
        bad = sorted(set(r) - ROW_KEYS)
        if bad:
            raise Broken("%s: row %r: unknown key(s) %s (the keys: %s)" % (path, r["id"], ", ".join(bad), ", ".join(sorted(ROW_KEYS))))
        if "seqs" in r and (not _ints(r["seqs"], 0, 1 << 62) or any(x.startswith("upload_") for x in k)):
            raise Broken("%s: row %r: seqs is a non-empty list of the recording's sequence numbers, on kinds of one request "
                         "(never upload_*)" % (path, r["id"]))
        for key, lo, hi, nok in (("classes", 0, 0xFFFF, False), ("attrs", 1, 16, False), ("instances", 0, 0xFFFF, False)):
            if key in r and not _ints(r[key], lo, hi, nok):
                raise Broken("%s: row %r: %s is a non-empty list of numbers %d-%d" % (path, r["id"], key, lo, hi))
        if "actions" in r and (not isinstance(r["actions"], list) or not r["actions"] or
                               not all(isinstance(x, str) and x for x in r["actions"])):
            raise Broken("%s: row %r: actions is a non-empty list of action names" % (path, r["id"]))
        if "results" in r and (not isinstance(r["results"], list) or not r["results"] or
                               not all(isinstance(x, list) and len(x) == 2 and _ints(x, 0, 255) and x[0] != x[1]
                                       for x in r["results"])):
            raise Broken("%s: row %r: results is a non-empty list of differing [OEM, ours] result pairs" % (path, r["id"]))
        if "result" in k and not ("actions" in r and "results" in r):
            raise Broken("%s: row %r: a row of the kind result names the actions and the [OEM, ours] results it covers — "
                         "keyed by class alone it would take another cause's answer" % (path, r["id"]))
        if "results" in r and "result" not in k:
            raise Broken("%s: row %r: results without the kind result" % (path, r["id"]))
        if "ours" in r and (r["ours"] not in VALUE_CLASSES or any(x not in ("value", "upload_value") for x in k)):
            raise Broken("%s: row %r: ours is one of %s, on the kinds value / upload_value only (the differences that carry our "
                         "value)" % (path, r["id"], ", ".join(sorted(VALUE_CLASSES))))
        r["kind"] = k
        ids.add(r["id"])
    return rows


# ---- THE REGISTER: the differences expected OPEN, each with its cause (W1334 §5.3 M1b finding 2: the MecMgr sweep's exit)
REG_KEYS = ("kind", "action", "class", "inst", "attr", "seq", "upload", "detail")


def point_key(p):
    return (p.kind, p.action, p.cls, p.inst, p.attr, p.seq, p.upload, p.detail)


def load_register(path):
    """{key: row} of a register of OPEN differences: {"format": 1, "about", "causes": {WORD: {"what", "closes"?}}, "rows":
    [{kind, action, class, inst, attr, seq, upload, detail, cause, question?}]} — every row under a cause the register names; a
    row whose cause names no `closes` (the part that closes it) carries its own `question` (what settles it); no row twice"""
    d = json.load(open(path, encoding="utf-8"))
    causes, rows = d.get("causes"), d.get("rows")
    if d.get("format") != 1 or not isinstance(causes, dict) or not causes or not isinstance(rows, list):
        raise Broken("%s: format 1 with causes and a rows list expected" % path)
    for w, c in causes.items():
        if not isinstance(c, dict) or not c.get("what") or set(c) - {"what", "closes"}:
            raise Broken("%s: cause %r: {what, closes?} expected" % (path, w))
    out = {}
    for r in rows:
        if not isinstance(r, dict) or set(r) - set(REG_KEYS) - {"cause", "question"} or any(k not in r for k in REG_KEYS):
            raise Broken("%s: row %r: the keys %s, cause and question? expected" % (path, r, ", ".join(REG_KEYS)))
        if r.get("cause") not in causes:
            raise Broken("%s: row %r: its cause is not one the register names" % (path, r))
        if not causes[r["cause"]].get("closes") and not r.get("question"):
            raise Broken("%s: row %r: cause %s names no part that closes it, so the row carries its question" %
                         (path, r, r["cause"]))
        k = tuple(r[x] for x in REG_KEYS)
        if k in out:
            raise Broken("%s: row %r twice" % (path, r))
        out[k] = r
    return out


def register_cmp(opened, reg):
    """-> (NEW: the OPEN differences the register does not name, STALE: its rows no OPEN difference matches)"""
    keys = collections.Counter(point_key(p) for p in opened)
    return [p for p in opened if point_key(p) not in reg], [r for k, r in reg.items() if k not in keys]


def point_json(p):
    return {"kind": p.kind, "action": p.action, "class": p.cls, "inst": p.inst, "attr": p.attr, "seq": p.seq,
            "upload": p.upload, "detail": p.detail}


def run_diff(worker, rec, ledger_path, show=8, js=None, tx=None, expect_open=None, persona=None):
    w = json.load(open(worker))
    # the classes laid out by the persona the run answered as (worker.json `persona`, corpus_run's record of omcid.json) — W1171:
    # the G-010G-R's 65296 is not the FGW6's (attribute 10: 12 bytes, not 24); no persona recorded = the FGW6's first, as before;
    # `persona` (--persona, W1441 part TX): a library device named instead — an installed local profile (x_…) is in no library
    # this tool reads, so its run names the device it was built from
    lay = layout(persona or ((w.get("persona") or {}).get("name")) or "fgw6")
    replies = w.get("replies") or []
    recs = records(rec)
    pairs = pairs_of(recs, replies)
    if not pairs:
        raise Broken("no request of the run pairs with an answer of the recording")
    ledger = load_ledger(ledger_path)
    reg = load_register(expect_open) if expect_open else None
    diffs, per_req, equal = [], 0, 0
    for s, req, oem, ours in pairs:
        d = [x._replace(seq=s, action=ACT.get(req[2] & 0x1f, str(req[2] & 0x1f))) for x in diff_pair(lay, req, oem, ours)]
        if req[2] & 0x1f == 14:
            continue
        per_req += 1
        if d:
            diffs += d
        else:
            equal += 1
    uploads = uploads_of(recs, pairs, replies)
    up = upload_diff(lay, uploads)
    notif = [(s, b) for s, dd, b in recs if dd == "up" and not b[2] & 0x60]
    tx = tx or os.path.join(os.path.dirname(os.path.abspath(worker)), "ours", "out", "omci_tx.log")
    if os.path.isfile(tx):
        ours_n = [b for b in tx_frames(tx) if not b[2] & 0x60]
    elif notif:
        raise Broken("the recording holds %d ONU-initiated message(s) and there is no tx log to compare them with (%s)" %
                     (len(notif), tx))
    else:
        ours_n = []
    nd = notify_diff(notif, ours_n)
    cl, hits = classify(diffs + up + nd, ledger)
    opened = [p for p, r in cl if r is None]
    nup = sum(1 for s, r, o, u in pairs if r[2] & 0x1f == 14)
    nu = sum(1 for u in uploads if u["oem"])
    print("oem_answer_diff: %d requests paired (%s), %d other answers equal, %d differ on %d point(s); the upload: %d point(s)" % (
        len(pairs), "%d MIB upload next compared as one upload" % nup if nu <= 1 else
        "%d MIB upload next in %d uploads, each compared on its own" % (nup, nu), equal, per_req - equal, len(diffs), len(up)))
    if nu > 1:
        for u in uploads:
            if u["oem"]:
                print("  upload #%s: announced OEM %s, ours %s; records read OEM %d, ours %d; %d point(s)" % (
                    u["seq"], u["announced"][0], u["announced"][1], len(u["oem"]), len(u["ours"]),
                    sum(1 for p in up if p.upload == u["seq"])))
    for r in ledger:
        print("  %-5s %-28s %5d  %s" % ("used" if hits[r["id"]] else "UNUSED", r["id"], hits[r["id"]], r["why"][:90]))
    shown = {}
    for p in opened:
        k = (p.kind, p.cls, p.attr, p.action)
        shown[k] = shown.get(k, 0) + 1
        if shown[k] <= show:
            # (an upload record answers no one request: it is named by its upload's MIB upload request, `upload #N`)
            print("  OPEN %-15s %-18s class %-5s attr %-4s #%s  %s" % (p.kind, p.action, p.cls, p.attr, p.seq if p.upload is None
                                                                      else "None (upload #%s)" % p.upload, p.detail))
    print("  ONU-initiated messages: the OEM's %d, ours %d, %d difference(s)" % (len(notif), len(ours_n), len(nd)))
    rc = 1 if opened else 0
    if reg is not None:
        new, stale = register_cmp(opened, reg)
        for p in new:
            print("  NEW   %s" % json.dumps(point_json(p)))
        for r in stale:
            print("  STALE %s" % json.dumps(r))
        by = collections.Counter(r["cause"] for r in reg.values())
        print("oem_answer_diff: the register %s: %d row(s) (%s); %d NEW, %d STALE — %s" % (
            os.path.basename(expect_open), len(reg), ", ".join("%s %d" % kv for kv in sorted(by.items())), len(new), len(stale),
            "the OPEN set equals it" if not new and not stale else "the OPEN set DIFFERS from it"))
        rc = 1 if new or stale else 0
    print("oem_answer_diff: %d OPEN difference(s)" % len(opened))
    if js:
        json.dump({"pairs": len(pairs), "equal": equal, "differ": per_req - equal, "points": len(diffs), "upload_points": len(up),
                   "uploads": [{"seq": u["seq"], "announced": list(u["announced"]), "records": [len(u["oem"]), len(u["ours"])]}
                               for u in uploads],
                   "notify": {"oem": len(notif), "ours": len(ours_n), "points": len(nd)},
                   "ledger": hits, "open": [point_json(p) for p in opened]}, open(js, "w"), indent=1)
    return rc


# ------------------------------------------------------------------------------------------------------------ one upload
def mib_readout(path):
    """{(class, instance)} of a MIB read-out text (`Class ID = N` then `Instance ID = M` lines: omci_mib's dump)"""
    out, cur = set(), None
    for l in open(path, encoding="utf-8", errors="replace"):
        m = re.match(r"^Class ID\s+=\s+(\d+)", l)
        if m:
            cur = int(m.group(1))
            continue
        m = re.match(r"^Instance ID\s+=\s+(\d+)", l)
        if m and cur is not None:
            out.add((cur, int(m.group(1))))
            cur = None
    return out


def run_upload(worker, rec, ledger_path, seq=None, mib=None, js=None, show=400, persona=None):
    """ONE upload of a run (the last, or the one whose MIB upload request is `seq`) as `diff` compares it (uploads_of +
    upload_cmp + the ledger) with what a proof of it cites: each side's counts, the MEs of each side, the OLT's Creates of the
    run with both results and whether this upload holds each instance, and each OPEN point's side and whether its instance id
    is that of a 45 / 47 / 130 the OLT created (W1334 T12: until then a scratch script beside the tool, which drifted from it)"""
    w = json.load(open(worker))
    lay = layout(persona or ((w.get("persona") or {}).get("name")) or "fgw6")
    replies = w.get("replies") or []
    recs = records(rec)
    pairs = pairs_of(recs, replies)
    if not pairs:
        raise Broken("no request of the run pairs with an answer of the recording")
    ledger = load_ledger(ledger_path)
    ups = [u for u in uploads_of(recs, pairs, replies) if u["seq"] is not None]
    if not ups:
        raise Broken("the recording holds no MIB upload request with an upload after it")
    u = ups[-1] if seq is None else next((x for x in ups if x["seq"] == seq), None)
    if u is None:
        raise Broken("no upload at MIB upload request #%d (the run's: %s)" % (seq, ", ".join("#%d" % x["seq"] for x in ups)))
    if not u["oem"]:
        raise Broken("upload #%d: the OEM's side holds no paired record of it" % u["seq"])
    pts = upload_cmp(lay, u["oem"], u["ours"], u["seq"])
    cl, hits = classify(pts, ledger)
    om, um = upload_of(lay, u["oem"])[1], upload_of(lay, u["ours"])[1]
    readout = mib_readout(mib) if mib else None
    creates = [{"seq": s, "class": r[4] << 8 | r[5], "inst": r[6] << 8 | r[7], "oem_result": o[8], "our_result": x[8]}
               for s, r, o, x in pairs if r[2] & 0x1f == 4]
    for c in creates:
        k = (c["class"], c["inst"])
        c.update(in_oem_upload=k in om, in_our_upload=k in um)
        if readout is not None:
            c["in_our_mib"] = k in readout
    parents = sorted({c["inst"] for c in creates if c["class"] in (45, 47, 130)})
    created = {(c["class"], c["inst"]) for c in creates}
    downs = [s for s, d, b in recs if d == "down"]
    before = (sum(1 for s in downs if s < u["seq"]), sum(1 for s, r, o, x in pairs if s < u["seq"]))
    print("oem_answer_diff upload: %d upload(s) in the run (MIB upload requests %s); this one: #%d" % (
        len(ups), ", ".join("#%d" % x["seq"] for x in ups), u["seq"]))
    print("  announced: OEM %s, ours %s; upload-next answers: OEM %d (paired), ours %d (of them fed by the runner past the "
          "recorded requests: %d; in the whole run: %d) to %d recorded request(s); records read: OEM %d, ours %d" % (
              u["announced"][0], u["announced"][1], u["answers"][0], u["answers"][1], u["fed"],
              sum(1 for r in replies if r.get("synthetic")), u["asked"], len(u["oem"]), len(u["ours"])))
    print("  before it: %d request(s) in the recording, %d paired; the runner's upload tail: %s" % (
        before[0], before[1], w.get("upload_tail")))
    print("  as a set: OEM %d MEs, ours %d MEs; %d point(s), %d OPEN" % (len(om), len(um), len(pts),
                                                                         sum(1 for p, r in cl if r is None)))
    for r in ledger:
        if hits[r["id"]]:
            print("  used  %-28s %5d" % (r["id"], hits[r["id"]]))
    print("  the OLT's Creates (%d):" % len(creates))
    for c in creates[:show]:
        print("    #%-6d Create ME %5d 0x%04x: result OEM %d, ours %d; in this upload: OEM %s, ours %s%s" % (
            c["seq"], c["class"], c["inst"], c["oem_result"], c["our_result"], c["in_oem_upload"], c["in_our_upload"],
            "" if readout is None else "; in our MIB read-out: %s" % c["in_our_mib"]))
    print("  instance ids of the 45 / 47 / 130 the OLT created: %s" % (", ".join("0x%04x" % i for i in parents) or "none"))
    opened = []
    for p, r in cl:
        if r is not None:
            continue
        k = (p.cls, p.inst) if p.cls is not None else None
        o = {"kind": p.kind, "class": p.cls, "inst": p.inst, "attr": p.attr,
             "side": {"upload_missing": "OEM only", "upload_extra": "ours only"}.get(p.kind, "both (differs)"),
             "beside_created_parent": k is not None and k[1] in parents, "created_by_olt": k in created, "detail": p.detail}
        if readout is not None and k is not None:
            o["in_our_mib"] = k in readout
        opened.append(o)
        print("  OPEN %-15s class %-5s attr %-4s %-15s id-of-a-created-45/47/130 %-5s created-by-OLT %-5s %s%s" % (
            p.kind, p.cls, p.attr, o["side"], o["beside_created_parent"], o["created_by_olt"], p.detail,
            "" if "in_our_mib" not in o else "; in our MIB read-out: %s" % o["in_our_mib"]))
    print("oem_answer_diff upload: %d OPEN" % len(opened))
    if js:
        json.dump({"seq": u["seq"], "uploads": [x["seq"] for x in ups], "announced": list(u["announced"]),
                   "answers": list(u["answers"]), "asked": u["asked"], "fed": u["fed"],
                   "records": [len(u["oem"]), len(u["ours"])], "requests_before": before[0], "paired_before": before[1],
                   "upload_tail": w.get("upload_tail"), "mes": {"oem": len(om), "ours": len(um)}, "points": len(pts),
                   "ledger_hits": hits, "creates": creates, "parents": parents, "open": opened}, open(js, "w"), indent=1)
    return 1 if opened else 0


# ------------------------------------------------------------------------------------------------------------ selftest
def frame(tci, mt, cls, inst, content):
    c = bytes(content) + bytes(32 - len(content))
    return bytes([tci >> 8, tci & 0xff, mt, 0x0a, cls >> 8, cls & 0xff, inst >> 8, inst & 0xff]) + c + bytes(8)


def selftest():
    import shutil, tempfile
    lay = layout()
    bad = 0

    def expect(name, got, want):
        nonlocal bad
        ok = got == want
        bad += not ok
        print("selftest %-62s %s" % (name, "ok" if ok else "FAIL (got %r, want %r)" % (got, want)))
    req = frame(1, 0x49, 90, 0, b"\x41\x00")
    oem = frame(1, 0x29, 90, 0, b"\x00\x41\x00\x00\x19")
    expect("equal Get -> no difference", diff_pair(lay, req, oem, oem), [])
    # W1334 §5.2.1 F2: the device in force's DERIVED class is laid out — the G-010G-R's ME 7 attribute 5 (25 bytes), read by value
    expect("layout: a derived class's appended attribute (g010g_r ME 7 #5)", (layout("g010g_r")[7].get(5), lay[7].get(5)),
           (25, None))
    expect("Get, one attribute differs -> value 90/8",
           [x[:3] for x in diff_pair(lay, req, oem, frame(1, 0x29, 90, 0, b"\x00\x41\x00\x00\x1a"))], [("value", 90, 8)])
    expect("Get, the padding differs -> no difference",
           diff_pair(lay, req, oem, frame(1, 0x29, 90, 0, b"\x00\x41\x00\x00\x19\xee")), [])
    expect("Get, the result differs -> result only",
           [x[0] for x in diff_pair(lay, req, oem, frame(1, 0x29, 90, 0, b"\x04"))], ["result"])
    sreq = frame(2, 0x48, 65302, 0, b"\x80\x00\x02")
    expect("Set, the result differs -> result",
           [x[0] for x in diff_pair(lay, sreq, frame(2, 0x28, 65302, 0, b""), frame(2, 0x28, 65302, 0, b"\x04"))], ["result"])
    expect("Set, a mask differs -> content",
           [x[0] for x in diff_pair(lay, sreq, frame(2, 0x28, 65302, 0, b""), frame(2, 0x28, 65302, 0, b"\x00\x00\x00\x80"))],
           ["content"])
    up = lambda tci, cls, inst, mask, v: frame(tci, 0x2e, 2, 0, bytes([cls >> 8, cls & 0xff, inst >> 8, inst & 0xff, mask >> 8,
                                                                      mask & 0xff]) + v)
    a82, b82 = (82, 0x301, 0xf800, b"\x01\x01\x00\x00\x00"), (82, 0x301, 0xf800, b"\x00\x01\x00\x00\x00")
    a90, a329 = (90, 0, 0x8000, b"\x00"), (329, 0x101, 0x8000, b"\x00")

    def session(uploads):
        """a run of several uploads -> (recs, pairs, replies). Each upload: (OEM count, our count, [(OEM record, our record)],
        [our records fed past the recorded requests]) — the OLT asks the OEM's count"""
        recs, pairs, replies, s, tci = [], [], [], 0, 0x100
        for no, nu, rows, fed in uploads:
            tci += 1
            s += 1
            q = frame(tci, 0x4d, 2, 0, b"")
            ao, au = frame(tci, 0x2d, 2, 0, no.to_bytes(2, "big")), frame(tci, 0x2d, 2, 0, nu.to_bytes(2, "big"))
            recs.append((s, "down", q))
            pairs.append((s, q, ao, au))
            replies.append({"k": len(replies), "seq": s, "req": q[2:8].hex(), "reply": au[2:].hex()})
            for i, (ro, ru) in enumerate(rows):
                tci += 1
                s += 1
                q = frame(tci, 0x4e, 2, 0, i.to_bytes(2, "big"))
                recs.append((s, "down", q))
                pairs.append((s, q, up(tci, *ro), up(tci, *ru)))
                replies.append({"k": len(replies), "seq": s, "req": q[2:8].hex(), "reply": up(tci, *ru)[2:].hex()})
            k = len(replies) - 1
            for ru in fed:
                replies.append({"k": k, "seq": None, "req": "4e0a00020000", "reply": up(0, *ru)[2:].hex(), "synthetic": True})
        return recs, pairs, replies

    def upl(uploads):
        recs, pairs, replies = session(uploads)
        return upload_diff(lay, uploads_of(recs, pairs, replies))
    expect("upload: an ME each side alone -> missing + extra + shape",
           sorted(x.kind for x in upl([(2, 2, [(a82, a82), (a90, a329)], [])])), ["upload_extra", "upload_missing", "upload_shape"])
    expect("upload: a value differs -> upload_value 82/1", [x[:3] for x in upl([(1, 1, [(a82, b82)], [])])],
           [("upload_value", 82, 1)])
    # W1334 §5.2.1 F1: the tail the recorded OLT never asked, fed by the runner (synthetic): its records are ours
    expect("upload: an ME in our fed (synthetic) tail is not missing (our own extra ME stays)",
           sorted(x.kind for x in upl([(2, 3, [(a82, a82), (a90, (82, 0x302, 0xf800, b"\x01\x01\x00\x00\x00"))], [a90])])),
           ["upload_extra", "upload_shape"])
    # W1334 §5.3 M1b finding 1: UPLOAD BY UPLOAD — the last upload loses a record (and the next changes a value) that the first
    # holds; the union of the two (the reading this replaced) hides both: its control below must see neither
    two = [(2, 2, [(a82, a82), (a90, a90)], []), (2, 1, [(b82, b82), (a90, (0, 0, 0, b""))], [])]
    got = upl(two)
    expect("uploads: the last loses ME 90 -> upload_missing in the 2nd upload, nothing in the 1st",
           [(x.kind, x.cls, x.inst, x.upload) for x in got if x.kind != "upload_shape"], [("upload_missing", 90, 0, 4)])
    recs, pairs, replies = session(two)
    u = uploads_of(recs, pairs, replies)
    union = upload_cmp(lay, u[0]["oem"] + u[1]["oem"], u[0]["ours"] + u[1]["ours"])
    expect("uploads: the control - the union of the two uploads sees neither (its order aside)",
           [x.kind for x in union if x.kind != "upload_shape"], [])
    expect("uploads: a value only the 2nd upload holds differs -> upload_value there",
           [(x.kind, x.attr, x.upload) for x in upl([(1, 1, [(a82, a82)], []), (1, 1, [(a82, b82)], [])])],
           [("upload_value", 1, 3)])
    expect("uploads: each side cut at its own announced count (our answer past it is no record of ours)",
           [(x.kind, x.cls) for x in upl([(2, 1, [(a82, a82), (a90, a90)], [])]) if x.kind != "upload_shape"],
           [("upload_missing", 90)])
    expect("uploads: a fed answer goes to the upload whose last recorded request it follows",
           [(x.kind, x.upload) for x in upl([(1, 2, [(a82, a82)], [a90]), (1, 1, [(a82, a82)], [])])],
           [("upload_extra", 1), ("upload_shape", 1)])
    # W1334 T12: `upload` - ONE upload (the last by default) from the files a run leaves, with the counts a proof cites; the
    # OLT's Creates of the run (a 47 at 0x0301 makes 0x0301 a created parent's id; an 82 at 0x0301 is in both uploads)
    recs, pairs, replies = session([(2, 2, [(a82, a82), (a90, a90)], []),
                                    (2, 3, [(a82, b82), (a90, a90)], [(329, 0x301, 0x8000, b"\x00")])])
    cq = [(frame(0x200, 0x44, 47, 0x301, b""), frame(0x200, 0x24, 47, 0x301, b""), frame(0x200, 0x24, 47, 0x301, b"")),
          (frame(0x201, 0x44, 82, 0x301, b""), frame(0x201, 0x24, 82, 0x301, b"\x00"), frame(0x201, 0x24, 82, 0x301, b"\x03"))]
    tmpd = tempfile.mkdtemp(prefix="oad_")
    try:
        lines, rep2 = [], []
        for i, (q, o, _u) in enumerate(cq):              # the Creates first (sequence numbers 1-4), then the session (x2 + 10)
            lines += ["%d 0 down 48 0x00 %s" % (2 * i + 1, q.hex()), "%d 0 up 48 0x00 %s" % (2 * i + 2, o.hex())]
            rep2.append({"k": i, "seq": 2 * i + 1, "req": q[2:8].hex(), "reply": _u[2:].hex()})
        for s, q, o, _u in pairs:
            lines += ["%d 0 down 48 0x00 %s" % (2 * s + 10, q.hex()), "%d 0 up 48 0x00 %s" % (2 * s + 11, o.hex())]
        for r in replies:
            rep2.append(dict(r, k=r["k"] + 2, seq=None if r.get("seq") is None else 2 * r["seq"] + 10))
        rp, wp, lp, jp = (os.path.join(tmpd, x) for x in ("rec.txt", "worker.json", "l.json", "u.json"))
        open(rp, "w").write("\n".join(lines) + "\n")
        json.dump({"replies": rep2, "upload_tail": "asked"}, open(wp, "w"))
        json.dump({"format": 1, "rows": [{"id": "u82", "kind": "upload_value", "classes": [82], "attrs": [1], "why": "w",
                                          "source": "s"}]}, open(lp, "w"))
        import contextlib, io
        with contextlib.redirect_stdout(io.StringIO()):
            rc = run_upload(wp, rp, lp, js=jp)
        j = json.load(open(jp))
        expect("upload: the last upload, its counts (announced, answers, fed, records, MEs, points)",
               (rc, j["seq"], j["uploads"], j["announced"], j["answers"], j["fed"], j["records"], j["mes"], j["points"],
                j["requests_before"], j["paired_before"]),
               (1, 18, [12, 18], [2, 3], [2, 3], 1, [2, 3], {"oem": 2, "ours": 3}, 3, 5, 5))
        expect("upload: the ledger takes 82/1; the OPEN points with their side and created parent",
               (j["ledger_hits"], [(o["kind"], o["class"], o["side"], o["beside_created_parent"]) for o in j["open"]]),
               ({"u82": 1}, [("upload_extra", 329, "ours only", True), ("upload_shape", None, "both (differs)", False)]))
        expect("upload: the Creates, both results, held by this upload or not",
               [(c["class"], c["oem_result"], c["our_result"], c["in_oem_upload"], c["in_our_upload"]) for c in j["creates"]],
               [(47, 0, 0, False, False), (82, 0, 3, True, True)])
        with contextlib.redirect_stdout(io.StringIO()):
            rc1 = run_upload(wp, rp, lp, seq=12, js=jp)
        expect("upload: --seq picks the first upload (equal sides: nothing open)", (rc1, json.load(open(jp))["open"]), (0, []))
    finally:
        shutil.rmtree(tmpd, ignore_errors=True)

    def ledger_of(rows):
        tmpd = tempfile.mkdtemp(prefix="oad_")
        p = os.path.join(tmpd, "l.json")
        with open(p, "w") as f:
            json.dump({"format": 1, "rows": [dict({"why": "w", "source": "s"}, **r) for r in rows]}, f)
        try:
            return load_ledger(p)
        finally:
            shutil.rmtree(tmpd, ignore_errors=True)

    def refused(rows):
        try:
            ledger_of(rows)
            return False
        except Broken:
            return True
    led = ledger_of([{"id": "a", "kind": "value", "classes": [90], "attrs": [8]},
                     {"id": "b", "kind": "result", "actions": ["set"], "results": [[0, 4]]}])
    cl, hits = classify([Point("value", 90, 8, "", 1, "get"), Point("value", 90, 2, "", 1, "get"),
                         Point("result", 7, None, "", 2, "set", 0, (0, 4))], led)
    expect("ledger: class + attr match, an other attribute stays OPEN", [r for d, r in cl], ["a", None, "b"])
    # W1204: a row pinned to requests (`seqs`) covers those requests only; the next row (or OPEN) takes the others
    led2 = ledger_of([{"id": "lag", "kind": "value", "classes": [2], "attrs": [1], "seqs": [617]},
                      {"id": "loss", "kind": "value", "classes": [2], "attrs": [1], "seqs": [900, 901]}])
    cl2, _h2 = classify([Point("value", 2, 1, "", 617, "get"), Point("value", 2, 1, "", 901, "get"),
                         Point("value", 2, 1, "", 700, "get")], led2)
    expect("ledger: seqs pin a row to its requests, another request of the kind stays OPEN", [r for d, r in cl2],
           ["lag", "loss", None])
    # W1334 §5.8 T3: a row is ONE CAUSE whatever request reads it — its kinds a list (the upload and a Get of one value), and
    # keyed tightly: the queue ids of this module (a Get / Set MecMgr answers 5, our upload's extra queue) never take a Create
    # MecMgr refuses for its own cause (2 vs 0), another result pair, or another instance
    led3 = ledger_of([{"id": "serial", "kind": ["upload_value", "value"], "classes": [256], "attrs": [3]},
                      {"id": "ids", "kind": ["upload_extra", "result"], "classes": [277], "instances": [0x80],
                       "actions": ["mib_upload_next", "get", "set"], "results": [[5, 0]]}])
    cl3, _h3 = classify([Point("upload_value", 256, 3, "", None, "mib_upload_next", 0, None, 1), Point("value", 256, 3, "", 9, "get", 0),
                         Point("upload_extra", 277, None, "", None, "mib_upload_next", 0x80, None, 1),
                         Point("result", 277, None, "", 10, "get", 0x80, (5, 0)),
                         Point("result", 277, None, "", 11, "create", 0x80, (2, 0)),
                         Point("result", 277, None, "", 12, "set", 0x80, (5, 9)),
                         Point("result", 277, None, "", 13, "set", 0xf01, (5, 0)),
                         Point("result", 277, None, "", 14, "create", 0x80, (5, 0))], led3)
    expect("ledger: kinds a list; result keyed by action + pair + instance", [r for d, r in cl3],
           ["serial", "serial", "ids", "ids", None, None, None, None])
    expect("ledger: a wide key is refused - a result row without its actions or its pairs", [
        refused([{"id": "x", "kind": ["upload_missing", "result"], "classes": [277]}]),
        refused([{"id": "x", "kind": "result", "actions": ["get"]}]),
        refused([{"id": "x", "kind": "result", "results": [[5, 0]]}])], [True, True, True])
    expect("ledger: refused - an unknown key, results w/o the kind, an equal pair, a kind twice", [
        refused([{"id": "x", "kind": "value", "class": [90]}]),
        refused([{"id": "x", "kind": "value", "results": [[5, 0]]}]),
        refused([{"id": "x", "kind": "result", "actions": ["get"], "results": [[5, 5]]}]),
        refused([{"id": "x", "kind": ["value", "value"]}])], [True, True, True, True])
    # r684 part IH2: a row's `ours` value class — the unit's MAC row takes a non-zero MAC of ours, never a zero one (an IP host
    # bound to nothing); a value-less difference (the size unknown) is not taken either
    led4 = ledger_of([{"id": "mac", "kind": "upload_value", "classes": [134, 347], "attrs": [2], "ours": "not_zero"}])
    cl4, _h4 = classify([Point("upload_value", 134, 2, "", None, "mib_upload_next", 1, None, 1, bytes.fromhex("ac9a96000200")),
                         Point("upload_value", 134, 2, "", None, "mib_upload_next", 1, None, 1, bytes(6)),
                         Point("upload_value", 347, 2, "", None, "mib_upload_next", 2, None, 1, None)], led4)
    expect("ledger: ours not_zero takes a non-zero value, a zero one and none stay OPEN", [r for d, r in cl4], ["mac", None, None])
    rec4 = frame(3, 0x4e, 2, 0, b"\x00\x01")
    up4 = [(rec4, frame(3, 0x2e, 2, 0, b"\x00\x86\x00\x01\x40\x00" + bytes.fromhex("aabbccddeeff")),
            frame(3, 0x2e, 2, 0, b"\x00\x86\x00\x01\x40\x00" + bytes(6)))]
    pts4 = [p for p in upload_cmp(lay, [x[1] for x in up4], [x[2] for x in up4]) if p.kind == "upload_value"]
    expect("upload: an upload_value carries our value's bytes (the row's ours test reads them)",
           [(p.cls, p.inst, p.attr, p.ours) for p in pts4], [(134, 1, 2, bytes(6))])
    expect("ledger: ours unknown, or beside a kind that carries no value -> refused",
           [refused([dict({"id": "x", "kind": "upload_value"}, **row)]) for row in
            ({"ours": "nonzero"}, {"ours": "not_zero", "kind": ["upload_value", "upload_extra"]}, {"ours": 0})],
           [True, True, True])
    expect("ledger: seqs empty, not numbers, or beside an upload kind -> refused",
           [refused([dict({"id": "x", "kind": "value"}, **row)]) for row in
            ({"seqs": []}, {"seqs": ["617"]}, {"seqs": [1], "kind": ["value", "upload_value"]})], [True, True, True])
    # the register (--expect-open): equal -> nothing; a row that no longer occurs -> STALE; an OPEN it lacks -> NEW
    o1 = Point("result", 5, None, "2 vs 0", 16, "create", 0xf01, (2, 0))
    o2 = Point("content", 803, None, "0003 vs 0000", 730, "create", 0xf01)

    def reg_of(rows, causes=None):
        tmpd = tempfile.mkdtemp(prefix="oad_")
        p = os.path.join(tmpd, "r.json")
        with open(p, "w") as f:
            json.dump({"format": 1, "causes": causes or {"action": {"what": "w", "closes": "c"}, "alu-44": {"what": "w"}},
                       "rows": rows}, f)
        try:
            return load_register(p)
        except Broken:
            return None
        finally:
            shutil.rmtree(tmpd, ignore_errors=True)
    r1 = dict(point_json(o1), cause="action")
    r2 = dict(point_json(o2), cause="alu-44", question="q")
    reg = reg_of([r1, r2])
    expect("register: the OPEN set equal -> no NEW, no STALE", register_cmp([o1, o2], reg), ([], []))
    expect("register: a row that closed -> STALE, an OPEN it lacks -> NEW",
           [(len(n), [x["seq"] for x in s]) for n, s in [register_cmp([o2], reg), register_cmp([o1, o2, o1._replace(seq=17)],
                                                                                                 reg)]], [(0, [16]), (1, [])])
    expect("register: our answer changed (2 vs 7) -> NEW + STALE",
           tuple(len(x) for x in register_cmp([o1._replace(detail="2 vs 7"), o2], reg)), (1, 1))
    expect("register: refused - an unnamed cause, no question where no part closes it, a row twice",
           [reg_of([dict(r1, cause="other")]), reg_of([dict(r2, question="")]), reg_of([r1, r1])], [None, None, None])
    # W1159: an extended exchange compares each answer by its own content length (not the MIC / padding past it)
    xreq = bytes([0, 9, 0x44, 0x0b, 0x01, 0x24, 0x01, 0x01, 0, 2, 0, 0x13]) + bytes(36)
    xo = bytes([0, 9, 0x24, 0x0b, 0x01, 0x24, 0x01, 0x01, 0, 3, 4, 0, 0]) + b"\x12\x34\x56\x78" + bytes(31)
    expect("extended: the same answer, a MIC past it -> nothing",
           diff_pair(lay, xreq, xo, bytes([0, 9, 0x24, 0x0b, 0x01, 0x24, 0x01, 0x01, 0, 3, 4, 0, 0])), [])
    expect("extended: the OEM's result + execution mask vs ours result only -> content",
           [x[0] for x in diff_pair(lay, xreq, xo, bytes([0, 9, 0x24, 0x0b, 0x01, 0x24, 0x01, 0x01, 0, 1, 4]))], ["content"])
    # W1159: the ONU-initiated messages - a Test result by its TCI, an alarm by (type, class, instance) in order
    tr = lambda tci, rd: frame(tci, 0x1b, 263, 0x8001, b"".join(bytes([t, v >> 8, v & 0xff]) for t, v in rd))
    five = [(1, 0xa3), (3, 0x1318), (5, 0x424b), (9, 0x4394), (12, 0x22ae)]
    al = lambda seq, bm: frame(0, 0x10, 82, 0x301, bm + bytes(31 - len(bm)) + bytes([seq]))
    expect("notify: the same Test result -> nothing", notify_diff([(1, tr(7, five))], [tr(7, five)]), [])
    expect("notify: a sixth reading the OEM sends -> test_layout",
           [x[0] for x in notify_diff([(1, tr(7, five + [(7, 0x32c3)]))], [tr(7, five)])], ["test_layout"])
    expect("notify: a reading's value -> test_value on its type",
           [x[:3] for x in notify_diff([(1, tr(7, five))], [tr(7, [(1, 0xa4)] + five[1:])])], [("test_value", 263, 1)])
    expect("notify: a Test result of another TCI does not pair -> missing + extra",
           sorted(x[0] for x in notify_diff([(1, tr(7, five))], [tr(8, five)])), ["notify_extra", "notify_missing"])
    expect("notify: an alarm's sequence number is not compared, its bitmap is",
           [x[0] for x in notify_diff([(1, al(2, b"\x80")), (2, al(3, b"\x80"))], [al(9, b"\x80"), al(1, b"\x40")])],
           ["notify_content"])
    expect("notify: an alarm we never sent -> notify_missing, action alarm",
           [(x[0], x[5]) for x in notify_diff([(1, al(2, b"\x80"))], [])], [("notify_missing", "alarm")])
    print("oem_answer_diff selftest: %s" % ("PASS" if not bad else "FAIL (%d)" % bad))
    return 1 if bad else 0


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0], formatter_class=argparse.RawDescriptionHelpFormatter,
                                 epilog=__doc__.split("\n\n", 1)[1])
    ap.add_argument("cmd", choices=("diff", "upload", "selftest"))
    ap.add_argument("--worker")
    ap.add_argument("--recording")
    ap.add_argument("--ledger")
    ap.add_argument("--json", default="")
    ap.add_argument("--show", type=int, default=None, help="diff: OPEN lines per kind (8); upload: Create lines (400)")
    ap.add_argument("--seq", type=int, default=None, help="upload: the upload of the MIB upload request with this recording "
                    "sequence number (default: the last upload)")
    ap.add_argument("--mib", default=None, help="upload: our MIB read-out (omci_mib's dump) - each Create and OPEN point "
                    "says whether it holds the instance")
    ap.add_argument("--persona", default=None, help="the library device whose class layouts read the run (default: the run's "
                    "own persona; an installed local profile x_… names the device it was built from)")
    ap.add_argument("--tx", default=None, help="our omcid's sent frames (default: ours/out/omci_tx.log beside --worker)")
    ap.add_argument("--expect-open", default=None, metavar="REGISTER",
                    help="rc 0 iff the OPEN differences are exactly the register's rows (a NEW one or a STALE row: rc 1)")

    def usage_error(msg):
        ap.print_usage(sys.stderr)
        print("oem_answer_diff: %s" % msg, file=sys.stderr)
        sys.exit(3)
    ap.error = usage_error
    a = ap.parse_args(argv)
    if a.cmd == "selftest":
        if a.worker or a.recording or a.ledger or a.expect_open or a.seq is not None or a.mib:
            ap.error("selftest takes no input")
        return selftest()
    if not (a.worker and a.recording and a.ledger):
        ap.error("%s needs --worker, --recording and --ledger" % a.cmd)
    if a.cmd == "diff" and (a.seq is not None or a.mib):
        ap.error("--seq and --mib are upload's")
    if a.cmd == "upload" and (a.tx or a.expect_open):
        ap.error("--tx and --expect-open are diff's (upload compares one upload, no ONU-initiated message)")
    try:
        if a.cmd == "upload":
            return run_upload(a.worker, a.recording, a.ledger, a.seq, a.mib, a.json, 400 if a.show is None else a.show,
                              a.persona)
        return run_diff(a.worker, a.recording, a.ledger, 8 if a.show is None else a.show, a.json, a.tx, a.expect_open,
                        a.persona)
    except (Broken, OSError, ValueError, KeyError) as e:
        print("oem_answer_diff: BROKEN PROBE: %s" % e)
        return 2


if __name__ == "__main__":
    sys.exit(main())
