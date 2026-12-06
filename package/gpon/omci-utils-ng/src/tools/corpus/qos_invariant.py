#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""qos_invariant.py — W1440 S4A (TASKS #865) THE END-STATE INVARIANT of the QoS presentation, checked over a corpus replay:

    every upstream GEM port sits on a queue whose egress port is the T-CONT its CTP names, and that T-CONT holds the
    Alloc-ID the OLT wrote.

    qos_invariant.py check --out RUNDIR [SESSION…] [--json FILE] [--repo R]
    qos_invariant.py selftest

RUNDIR is corpus_run.py's `run --out` directory (its <session>.json end states and work/<session>/). Nothing is replayed here:
the tool reads what the replay left.
THE OLT'S SIDE — the frames the replay FED omcid (work/<s>/ours/fix/feed/NNNN.bin, the harness's own files; file N is the N-th of
worker.json's `replies`, in feed order, and each is checked against the request header recorded there) with omcid's answer to each: a Create / Set of ME 268 (GEM port
network CTP: attribute 1 Port-ID, 2 T-CONT pointer, 3 direction, 4 the upstream traffic management pointer) and a Set of ME 262
attribute 1 (Alloc-ID) are applied when omcid answered success (a refused write is counted, never applied); a Delete removes, a
MIB reset empties. Attribute sizes and the set-by-create list from omcid's descriptor tables (src/omcid/me_desc). An Alloc-ID of
0x00ff / 0xffff is "none assigned" (G.988 9.2.2).
THE MODULE'S SIDE — the replay's driver end state, as the corpus runner reads it: its `gems` (Port-ID -> gpix) and `tables`
(the US GEM port table 0x21, row gpix: w1[31] valid, w0[7:0] the egress queue — qos_hw put_us, src/qos_hw/qh.c) and `tconts`
(slot -> Alloc-ID, valid, reg / pre egress port) from the fake driver's CHIP STATE (omcid_exec_diff/omcidev_core.h); the
egress queues — which the fake driver does not model — from the request log in order (work/<s>/ours/out/ioctl.log,
FIO_GPE_EGRESS_QUEUE_CREATE {index, egress port, scheduler input} / _DELETE {index}, up to the teardown line the worker
recorded). A queue's T-CONT is the FIRST valid driver T-CONT whose reg or pre egress port is the queue's egress port: qos_hw's
own rule (qh.c w_queues), so this check and the unit's QoS reader resolve a GEM port alike.
PER UPSTREAM CTP (direction bit 0) at the feed's end: its Port-ID in the driver, its US row valid, its queue created, the queue's
egress port held by a valid T-CONT, and that T-CONT's Alloc-ID = the one the OLT wrote to the ME the CTP's attribute 2 names.
A CTP whose T-CONT the OLT gave no Alloc-ID is `olt-unassigned` (said, never a violation: the OLT left it so).
VERDICTS (one line per session): CLEAN n (n upstream GEM ports, each bound as the OLT asked) · VIOLATION (each failing CTP by
its ORDINAL among the upstream CTPs and the reason) · NOTHING TO CHECK (no upstream CTP at the feed's end — not a pass) ·
NOT JUDGED (the runner did not RUN it, or a --replay second pass: its feed is not the first-pass files) · BROKEN PROBE (the run
holds no state, the feed files are missing or contradict the replies, a request log is missing).
Exit: 0 no violation and no broken probe · 1 a violation · 2 a broken probe (and no violation) · 3 usage.
PRIVACY: Port-ID and Alloc-ID VALUES are never printed or written: CTPs by ordinal, T-CONT / queue MEs by their QoS instance id,
driver T-CONTs by slot. --json adds per session the facts the S4A census reads (counts, ordinals, ids of QoS MEs only).
LIMITS: the upstream path beyond the queue (its scheduler path, shaper, meter) is not judged; the fake driver grants nothing,
so "the T-CONT holds the Alloc-ID" is the driver's table, not a grant on the line."""
import argparse
import glob
import json
import os
import re
import shutil
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
REPO_DEFAULT = os.path.abspath(os.path.join(HERE, "..", "..", ".."))
ME_DESC = os.path.join(REPO_DEFAULT, "omci-utils-ng", "src", "omcid", "me_desc", "omcid751_me.json")
NONE_ALLOC = (0x00ff, 0xffff)                 # G.988 9.2.2: the default "no Alloc-ID assigned" (GPON / XG-PON)
ACT_CREATE, ACT_DELETE, ACT_SET, ACT_UPLOAD, ACT_UPLOAD_NEXT, ACT_RESET = 4, 6, 8, 13, 14, 15
EQ_CREATE, EQ_DELETE = "FIO_GPE_EGRESS_QUEUE_CREATE", "FIO_GPE_EGRESS_QUEUE_DELETE"
IOCTL = re.compile(r"^\d+ (onu|optic|sfp) req=0x([0-9a-f]+) size=(\d+) len=(\d+)(?: in=([0-9a-f]*))?")
OLT_CLASSES = (256, 262, 268, 277, 278)


class Broken(Exception):
    pass


def safe(n):
    return n.replace(":", "_").replace("/", "_")      # = corpus_run.safe (the runner's file names)


# ------------------------------------------------------------------------------------------------------------ descriptors
def layouts(path=ME_DESC):
    """{class: [(attr n, size, set_by_create)]} for the classes this check decodes (omcid's 7.5.1 descriptor table)"""
    d = json.load(open(path, encoding="utf-8"))["classes"]
    out = {}
    for c in OLT_CLASSES:
        out[c] = [(a["n"], a["size"], a["prop"][2:3] == "S") for a in d[str(c)]["attrs"]]
    return out


def values(lay, cls, content, mask=None):
    """{attr n: int | bytes} from a Create body (mask None: the set-by-create attributes in order) or a Set / upload body
    (the masked attributes in order); an attribute past the content's end is left out"""
    out, off = {}, 0
    for n, size, sbc in lay[cls]:
        if (mask is None and not sbc) or (mask is not None and not mask & (0x8000 >> (n - 1))):
            continue
        if off + size > len(content):
            break
        b = content[off:off + size]
        out[n] = int.from_bytes(b, "big") if size <= 4 else b
        off += size
    return out


def frame_parts(b):
    """(mt, class, instance, content) of a baseline (0x0a) or extended (0x0b) frame as fed (tci first)"""
    if len(b) < 8:
        raise Broken("a fed frame of %d bytes" % len(b))
    if b[3] == 0x0b:
        n = int.from_bytes(b[8:10], "big")
        return b[2], int.from_bytes(b[4:6], "big"), int.from_bytes(b[6:8], "big"), bytes(b[10:10 + n])
    return b[2], int.from_bytes(b[4:6], "big"), int.from_bytes(b[6:8], "big"), bytes(b[8:40])


# ------------------------------------------------------------------------------------------------------------ the OLT side
def olt_side(work, lay):
    """the OLT's QoS writes as omcid accepted them, at the feed's end -> {tconts: {me: alloc|None}, ctps: {me: {attr: v}},
    refused: {kind: n}, uploaded: {class: [inst]}, tm_presented: int|None, frames: n}"""
    wj = os.path.join(work, "worker.json")
    if not os.path.isfile(wj):
        raise Broken("no worker.json in %s" % work)
    w = json.load(open(wj))
    # the replies are in FEED order — file NNNN is the NNNN-th reply: a frame the runner inserted (corpus_run upload_tail's
    # synthetic upload-next, fed_from) shifts every later file, while a reply's `k` keeps the recorded index
    replies = dict(enumerate(w.get("replies") or []))
    feed = sorted(glob.glob(os.path.join(work, "ours", "fix", "feed", "[0-9][0-9][0-9][0-9].bin")))
    if not feed:
        raise Broken("no fed frames under %s/ours/fix/feed" % work)
    tconts, ctps, refused = {}, {}, {}
    uploaded, tm, up_left = {}, None, 0
    checked = 0
    for path in feed:
        k = int(os.path.basename(path)[:4])
        b = open(path, "rb").read()
        r = replies.get(k)
        if r is None:
            continue                                 # (fed after the run's end: never answered — not part of the end state)
        if r.get("req") and r["req"] != b[2:8].hex():
            raise Broken("fed frame %d is %s, the reply recorded for it answers %s" % (k, b[2:8].hex(), r["req"]))
        checked += 1
        mt, cls, inst, content = frame_parts(b)
        act = mt & 0x1f
        ok = (r.get("result") or "").lower() == "00"
        rep = bytes.fromhex(r.get("reply") or "")
        if act == ACT_RESET:
            if ok:
                tconts, ctps, uploaded, tm = {}, {}, {}, None
            continue
        if act == ACT_UPLOAD and len(rep) >= 8:
            uploaded, up_left = {}, int.from_bytes(rep[6:8], "big")
            continue
        if act == ACT_UPLOAD_NEXT and up_left > 0 and len(rep) >= 12:
            up_left -= 1
            uc, ui, um = (int.from_bytes(rep[i:i + 2], "big") for i in (6, 8, 10))
            uploaded.setdefault(uc, []).append(ui)
            if uc == 256 and um & 0x1000:
                tm = values(lay, 256, rep[12:38], um).get(4)
            continue
        if cls not in (262, 268):
            continue
        if act == ACT_SET:
            mask = int.from_bytes(content[0:2], "big")
            v = values(lay, cls, content[2:], mask)
            if not ok:
                refused["%d set" % cls] = refused.get("%d set" % cls, 0) + 1
                continue
            if cls == 262 and 1 in v:
                tconts[inst] = None if v[1] in NONE_ALLOC else v[1]
            elif cls == 268 and inst in ctps:
                ctps[inst].update(v)
        elif act == ACT_CREATE and cls == 268:
            if not ok:
                refused["268 create"] = refused.get("268 create", 0) + 1
                continue
            ctps[inst] = values(lay, 268, content)
        elif act == ACT_DELETE and ok:
            (ctps if cls == 268 else tconts).pop(inst, None)
    if not checked:
        raise Broken("no fed frame of %s was answered" % work)
    return {"tconts": tconts, "ctps": ctps, "refused": refused, "uploaded": uploaded, "tm_presented": tm,
            "frames": checked}


# ------------------------------------------------------------------------------------------------------------ the module's side
def load_abi_ids(repo):
    """{request name: id} of the two queue requests (the ORACLE-derived ABI table the corpus runner reads)"""
    out = {}
    try:
        d = json.load(open(os.path.join(repo, "port_scoping", "oracle_751", "abi_onu_751.json")))
    except (OSError, ValueError) as e:
        raise Broken("the ABI table: %s" % e)
    for tbl in d.values():
        for e in (tbl or {}).get("entries") or []:
            if e.get("name") in (EQ_CREATE, EQ_DELETE):
                out[e["name"]] = int(e["idHex"], 16)
    if len(out) != 2:
        raise Broken("the ABI table names %d of the two queue requests" % len(out))
    return out


def queues(work, ids, n_term=None, n_from=None):
    """{queue index: (egress port, scheduler input)} the request log leaves (CREATE sets, DELETE drops), in order"""
    log = os.path.join(work, "ours", "out", "ioctl.log")
    if not os.path.isfile(log):
        raise Broken("no request log %s" % log)
    lines = open(log, encoding="latin-1").read().splitlines()
    lines = (lines[:n_term] if n_term else lines)[n_from or 0:]
    out = {}
    for l in lines:
        m = IOCTL.match(l)
        if not m or m.group(1) != "onu" or not m.group(5):
            continue
        req, inb = int(m.group(2), 16), bytes.fromhex(m.group(5))
        if req == ids[EQ_CREATE] and len(inb) >= 12:
            out[int.from_bytes(inb[0:4], "big")] = (int.from_bytes(inb[4:8], "big"), int.from_bytes(inb[8:12], "big"))
        elif req == ids[EQ_DELETE] and len(inb) >= 4:
            out.pop(int.from_bytes(inb[0:4], "big"), None)
    return out


def driver_side(res, work, ids):
    """(tconts {slot: (alloc, valid, reg, pre)}, gems {id: (gpix, dir)}, us rows {gpix: (valid, queue)}, queues)"""
    tc = {}
    for s, t in (res.get("tconts") or {}).items():
        reg, pre = (int(x, 16) for x in t["epn"].split("/"))
        tc[int(s)] = (int(t["alloc"]), int(t["valid"]), reg, pre)
    gems = {int(g): (v["gpix"], v["dir"]) for g, v in (res.get("gems") or {}).items()}
    us = {}
    for key, words in (res.get("tables") or {}).items():
        t, row = key.split(":")
        if int(t, 16) == 0x21:
            w = [int(x, 16) for x in words.split()] + [0, 0]
            us[int(row)] = (w[1] >> 31, w[0] & 0xff)
    try:
        wk = json.load(open(os.path.join(work, "worker.json")))
    except (OSError, ValueError) as e:
        raise Broken("worker.json: %s" % e)
    n_from = (((res.get("run") or {}).get("replay") or {}).get("build_from"))
    return tc, gems, us, queues(work, ids, wk.get("ioctl_lines_at_term"), n_from)


def tcont_of_port(tc, epn):
    """qos_hw's rule (src/qos_hw/qh.c w_queues): the first valid driver T-CONT whose reg or pre egress port is epn"""
    for s in range(32):
        t = tc.get(s)
        if t and t[1] and (t[2] == epn or t[3] == epn):
            return s
    return None


# ------------------------------------------------------------------------------------------------------------ the check
def judge(res, work, lay, ids):
    """one session -> {verdict, checked, violations [(ordinal, reason)], notes, facts}"""
    out = {"session": res.get("session"), "violations": [], "notes": {}, "facts": {}}
    if res.get("verdict") != "RUN":
        out["verdict"] = "NOT JUDGED (the runner: %s)" % (res.get("verdict") or "no verdict")[:80]
        return out
    if (res.get("run") or {}).get("replay"):
        out["verdict"] = "NOT JUDGED (a --replay second pass: the fed files are the first pass's)"
        return out
    olt = olt_side(work, lay)
    tc, gems, us, qs = driver_side(res, work, ids)
    ctps = olt["ctps"]
    upstream = sorted(i for i, v in ctps.items() if v.get(3, 0) & 1)
    # facts the census reads (QoS ids, ordinals, counts — never a Port-ID / Alloc-ID value)
    shown = sorted(olt["uploaded"].get(262) or [])
    assigned = sorted(i for i, a in olt["tconts"].items() if a is not None)
    by_port = {}
    for q, (epn, sbin) in qs.items():
        by_port.setdefault(epn, []).append((sbin & 7, q))
    ctp_facts = []
    for o, i in enumerate(upstream):
        # attribute 4 as the OLT wrote it: equal to attribute 2 (the engine reads that as "the T-CONT's first queue",
        # omcid_me_datapath.c omcid_gemctp_us_queue — and a T-CONT id and a queue id may be the same number, so the
        # number alone cannot tell), else a queue id; the queue the GEM port GOT is the driver's US row (rank among the
        # queues of its egress port by priority: the scheduler input's leaf, omcid_api_qos.c priority_queue_create)
        v = ctps[i]
        f = {"ord": o, "tcont": v.get(2), "ptr_eq_tcont": v.get(4) == v.get(2)}
        g = gems.get(v.get(1))
        row = us.get(g[0]) if g else None
        if row and row[0] and row[1] in qs:
            q = row[1]
            epn, sbin = qs[q]
            ranks = sorted(by_port.get(epn, []))
            f.update({"hw_queue": q, "queue_prio": sbin & 7, "queue_ord": ranks.index((sbin & 7, q)),
                      "queues_of_port": len(ranks)})
        p4 = v.get(4)
        if p4 is not None and p4 != v.get(2) and (p4 & 0xff) in qs and v.get(2) is not None:
            f["cross_tcont"] = qs[p4 & 0xff][0] != (v[2] & 0xff)       # (engine ids: egress port = T-CONT id & 0xff)
        ctp_facts.append(f)
    out["facts"] = {"tconts_shown": len(shown), "tconts_assigned": len(assigned),
                    "assigned_ordinals": [shown.index(i) if i in shown else "id 0x%04x (not uploaded)" % i for i in assigned],
                    "assigned_ids": ["0x%04x" % i for i in assigned], "ctps": ctp_facts, "tm_presented": olt["tm_presented"],
                    "refused": olt["refused"], "frames": olt["frames"]}
    if olt["refused"]:
        out["notes"]["refused writes"] = olt["refused"]
    if not upstream:
        out["verdict"] = ("NOTHING TO CHECK (no GEM port CTP at the feed's end; %d frames fed)" % olt["frames"] if not ctps else
                          "NOTHING TO CHECK (none of the %d GEM port CTPs at the feed's end carries upstream)" % len(ctps))
        return out
    unassigned = 0
    for o, i in enumerate(upstream):
        v = ctps[i]
        port, tme = v.get(1), v.get(2)
        if tme not in olt["tconts"] or olt["tconts"][tme] is None:
            unassigned += 1
            continue
        want = olt["tconts"][tme]
        g = gems.get(port)
        if g is None:
            out["violations"].append((o, "its GEM port is not in the driver"))
            continue
        row = us.get(g[0])
        if not row or not row[0]:
            out["violations"].append((o, "no valid upstream GEM port table row (gpix %d)" % g[0]))
            continue
        q = row[1]
        if q not in qs:
            out["violations"].append((o, "its queue %d was never created (or was deleted)" % q))
            continue
        epn = qs[q][0]
        s = tcont_of_port(tc, epn)
        if s is None:
            out["violations"].append((o, "queue %d sits on egress port %d, which no driver T-CONT holding an Alloc-ID serves "
                                         "(the CTP names T-CONT 0x%04x)" % (q, epn, tme)))
            continue
        if tc[s][0] != want:
            other = [m for m, a in olt["tconts"].items() if a == tc[s][0]]
            out["violations"].append((o, "queue %d -> egress port %d -> driver T-CONT %d, whose Alloc-ID is %s — not the one "
                                         "the OLT wrote to T-CONT 0x%04x, which the CTP names" % (
                                             q, epn, s, "the one of T-CONT 0x%04x" % other[0] if other else
                                             "none the OLT wrote", tme)))
    checked = len(upstream) - unassigned
    if unassigned:
        out["notes"]["olt-unassigned"] = unassigned
    out["checked"] = checked
    if out["violations"]:
        out["verdict"] = "VIOLATION %d of %d" % (len(out["violations"]), checked)
    elif not checked:
        out["verdict"] = "NOTHING TO CHECK (every upstream CTP's T-CONT has no Alloc-ID from the OLT)"
    else:
        out["verdict"] = "CLEAN %d" % checked
    return out


def check(rundir, sessions, repo, json_out=None, quiet=False):
    lay = layouts(os.path.join(repo, "omci-utils-ng", "src", "omcid", "me_desc", "omcid751_me.json"))
    ids = load_abi_ids(repo)
    files = sorted(glob.glob(os.path.join(rundir, "*.json")))
    if sessions:
        want = {safe(s) for s in sessions}
        files = [f for f in files if os.path.basename(f)[:-5] in want]
        if len(files) != len(want):
            print("qos_invariant: %d of the %d session(s) have no end state in %s" % (len(want) - len(files), len(want),
                                                                                      rundir), file=sys.stderr)
            return 3
    if not files:
        print("qos_invariant: no end state (*.json) in %s — the corpus runner's --out directory?" % rundir, file=sys.stderr)
        return 3
    rows, rc_v, rc_b = [], 0, 0
    for f in files:
        try:
            res = json.load(open(f))
        except ValueError as e:
            res = {"session": os.path.basename(f)[:-5], "verdict": None}
            r = {"session": res["session"], "verdict": "BROKEN PROBE: %s" % e, "violations": []}
            rows.append(r)
            rc_b = 1
            continue
        if not isinstance(res, dict) or "session" not in res:
            continue                                 # (not an end state: a runner's other file)
        work = os.path.join(rundir, "work", safe(res["session"]))
        try:
            r = judge(res, work, lay, ids)
        except (Broken, OSError, ValueError, KeyError) as e:
            r = {"session": res["session"], "verdict": "BROKEN PROBE: %s" % e, "violations": []}
        rows.append(r)
        if r["violations"]:
            rc_v = 1
        if r["verdict"].startswith("BROKEN"):
            rc_b = 1
        if not quiet:
            notes = "; ".join("%s %s" % (k, v) for k, v in sorted(r.get("notes", {}).items()))
            print("%-44s %s%s" % (r["session"], r["verdict"], "  (%s)" % notes if notes else ""))
            for o, why in r["violations"]:
                print("    upstream CTP #%d: %s" % (o, why))
    tally = {}
    for r in rows:
        k = re.match(r"[A-Z ]+[A-Z]", r["verdict"]).group(0)
        tally[k] = tally.get(k, 0) + 1
    if not quiet:
        print("qos_invariant: %d session(s): %s" % (len(rows), " · ".join("%s %d" % kv for kv in sorted(tally.items()))))
    if json_out:
        json.dump({"rundir": rundir, "sessions": rows}, open(json_out, "w"), indent=1, sort_keys=True, default=str)
    return 1 if rc_v else 2 if rc_b else 0


# ------------------------------------------------------------------------------------------------------------ the selftest
def _frame(tci, act, cls, inst, content):
    c = bytes(content)[:32].ljust(32, b"\0")
    return tci.to_bytes(2, "big") + bytes([0x40 | act, 0x0a]) + cls.to_bytes(2, "big") + inst.to_bytes(2, "big") + c + \
        b"\0\0\0\x28" + b"\0" * 4


def _plant(root, name, frames, tconts, gems, rows, qlog, results=None, req_lie=None):
    """a synthetic run directory session: frames [(act, cls, inst, content)], driver tconts {slot: (alloc, valid, reg, pre)},
    gems {id: gpix}, rows {gpix: queue | None (invalid)}, qlog [(queue, epn)]"""
    work = os.path.join(root, "work", name)
    os.makedirs(os.path.join(work, "ours", "fix", "feed"))
    os.makedirs(os.path.join(work, "ours", "out"))
    replies = []
    for k, (act, cls, inst, content) in enumerate(frames):
        b = _frame(0x100 + k, act, cls, inst, content)
        open(os.path.join(work, "ours", "fix", "feed", "%04d.bin" % k), "wb").write(b)
        req = b[2:8].hex() if req_lie is None or k != req_lie else "490a01000000"
        rep = bytes([0x20 | act, 0x0a]) + cls.to_bytes(2, "big") + inst.to_bytes(2, "big") + bytes([(results or {}).get(k, 0)])
        replies.append({"k": k, "seq": k, "req": req, "result": "%02x" % (results or {}).get(k, 0), "reply": rep.hex()})
    json.dump({"replies": replies, "ioctl_lines_at_term": None}, open(os.path.join(work, "worker.json"), "w"))
    with open(os.path.join(work, "ours", "out", "ioctl.log"), "w") as fh:
        fh.write("0 BACKEND selftest\n")
        for n, (q, epn) in enumerate(qlog):
            fh.write("%d onu req=0x800c0407 size=12 len=12 in=%08x%08x%08x\n" % (n + 1, q, epn, (epn << 3)))
    res = {"session": name, "verdict": "RUN",
           "tconts": {str(s): {"alloc": str(a), "valid": str(v), "epn": "0x%x/0x%x" % (r, p)}
                      for s, (a, v, r, p) in tconts.items()},
           "gems": {str(g): {"gpix": x, "dir": 3, "enc": 0, "mc": 0, "omci": 0} for g, x in gems.items()},
           "tables": {"0x21:%d" % x: ("%08x %08x" % (0x00400000 | q, 0x80000000) if q is not None else "%08x" % 0x00400000)
                      for x, q in rows.items()}}
    json.dump(res, open(os.path.join(root, name + ".json"), "w"))


def selftest(repo):
    def ctp(port, tcont, d, pq):
        return port.to_bytes(2, "big") + tcont.to_bytes(2, "big") + bytes([d]) + pq.to_bytes(2, "big") + b"\0\0" + \
            b"\xff\xff" + b"\0\0"

    A, B = 0x111, 0x222                                    # synthetic Alloc-IDs (no line's)
    base = [(ACT_RESET, 2, 0, b""),
            (ACT_SET, 262, 0x8000, b"\x80\x00" + A.to_bytes(2, "big")),
            (ACT_SET, 262, 0x8001, b"\x80\x00" + B.to_bytes(2, "big")),
            (ACT_CREATE, 268, 0x0001, ctp(0x501, 0x8000, 3, 0x8000)),
            (ACT_CREATE, 268, 0x0002, ctp(0x502, 0x8001, 3, 0x8008)),
            (ACT_CREATE, 268, 0x0003, ctp(0x503, 0x8000, 2, 0x0000))]          # downstream only: not checked
    tc_ok = {0: (A, 1, 0, 0x7f), 1: (B, 1, 1, 0x7f), 31: (0xff, 0, 0x7f, 0x3f)}
    gems = {0x501: 0, 0x502: 1, 0x503: 2}
    qlog = [(0, 0), (8, 1)]
    cases = [
        ("clean", dict(frames=base, tconts=tc_ok, gems=gems, rows={0: 0, 1: 8}, qlog=qlog), "CLEAN 2"),
        # THE PLANTED WRONG BINDING of the brief: CTP 2's queue rebound to a queue on an egress port whose driver T-CONT
        # holds no Alloc-ID
        ("no-alloc", dict(frames=base, tconts={**tc_ok, 2: (0xff, 0, 2, 0x7f)}, gems=gems, rows={0: 0, 1: 16},
                          qlog=qlog + [(16, 2)]), "VIOLATION 1 of 2|#1: queue 16 sits on egress port 2, which no driver T-CONT"),
        ("other-tcont", dict(frames=base, tconts=tc_ok, gems=gems, rows={0: 8, 1: 8}, qlog=qlog), "VIOLATION 1 of 2|#0: queue 8 -> egress port 1 -> driver T-CONT 1, whose Alloc-ID is the one of T-CONT 0x8001"),
        ("no-row", dict(frames=base, tconts=tc_ok, gems=gems, rows={0: 0, 1: None}, qlog=qlog), "VIOLATION 1 of 2|#1: no valid upstream GEM port table row"),
        ("queue-deleted", dict(frames=base, tconts=tc_ok, gems=gems, rows={0: 0, 1: 8}, qlog=qlog), "VIOLATION 1 of 2|#1: its queue 8 was never created"),
        ("alloc-refused", dict(frames=base, tconts=tc_ok, gems=gems, rows={0: 0, 1: 8}, qlog=qlog, results={2: 9}),
         "CLEAN 1"),
        ("downstream-only", dict(frames=base[:3] + base[5:], tconts=tc_ok, gems=gems, rows={}, qlog=qlog),
         "NOTHING TO CHECK"),
        ("lying-feed", dict(frames=base, tconts=tc_ok, gems=gems, rows={0: 0, 1: 8}, qlog=qlog, req_lie=3), "BROKEN PROBE"),
    ]
    tmp = tempfile.mkdtemp(prefix="qos_invariant_selftest.")
    bad = 0
    try:
        for name, kw, want in cases:
            _plant(tmp, name, **kw)
            if name == "queue-deleted":
                with open(os.path.join(tmp, "work", name, "ours", "out", "ioctl.log"), "a") as fh:
                    fh.write("9 onu req=0x80040408 size=4 len=4 in=00000008\n")
        rc = check(tmp, [], repo, json_out=os.path.join(tmp, "out.json"), quiet=True)
        got = {r["session"]: r for r in json.load(open(os.path.join(tmp, "out.json")))["sessions"]}
        for name, _kw, want in cases:
            v = got.get(name, {}).get("verdict", "missing")
            want, _s, why = want.partition("|")
            whys = ["#%d: %s" % (o, w) for o, w in got.get(name, {}).get("violations") or []]
            ok = v.startswith(want) and (not why or any(w.startswith(why) for w in whys)) and len(whys) == (1 if why else 0)
            bad += not ok
            print("selftest %-16s %-5s %s%s" % (name, "ok" if ok else "FAIL", v[:100], "" if ok else "  (wanted %s)" % want))
        if got["clean"].get("notes"):
            print("selftest clean           FAIL  notes %s" % got["clean"]["notes"])
            bad += 1
        f = got["clean"]["facts"]
        okf = f["tconts_assigned"] == 2 and [c.get("queue_ord") for c in f["ctps"]] == [0, 0] and \
            [c.get("hw_queue") for c in f["ctps"]] == [0, 8] and not any(c.get("cross_tcont") for c in f["ctps"])
        print("selftest %-16s %-5s assigned %d, queue ordinals %s" % ("facts", "ok" if okf else "FAIL", f["tconts_assigned"],
                                                                     [c.get("queue_ord") for c in f["ctps"]]))
        bad += not okf
        okrc = rc == 1
        print("selftest %-16s %-5s rc %d (a violation outranks a broken probe)" % ("rc", "ok" if okrc else "FAIL", rc))
        bad += not okrc
        txt = open(os.path.join(tmp, "out.json")).read()
        leak = [x for x in ("%d" % A, "%d" % B, "%d" % 0x501, "%d" % 0x502) if re.search(r"\b%s\b" % x, txt)]
        print("selftest %-16s %-5s %s" % ("privacy", "FAIL" if leak else "ok", "values in the JSON: %s" % leak if leak else
                                          "no Alloc-ID / Port-ID value in the JSON"))
        bad += bool(leak)
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    print("qos_invariant selftest: %s" % ("PASS" if not bad else "FAIL (%d)" % bad))
    return 0 if not bad else 1


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0], formatter_class=argparse.RawDescriptionHelpFormatter,
                                 epilog=__doc__.split("\n\n", 1)[1])
    ap.add_argument("cmd", choices=("check", "selftest"))
    ap.add_argument("sessions", nargs="*")
    ap.add_argument("--out", default=None, help="the corpus runner's run directory (its <session>.json + work/)")
    ap.add_argument("--json", default="")
    ap.add_argument("--repo", default=REPO_DEFAULT)

    def usage_error(msg):
        ap.print_usage(sys.stderr)
        print("qos_invariant: %s" % msg, file=sys.stderr)
        sys.exit(3)
    ap.error = usage_error
    # an unknown option is NAMED: argparse reports the missing positional first and hides it (help_sweep's clause B)
    for x in (sys.argv[1:] if argv is None else argv):
        if x.startswith("-") and x.split("=", 1)[0] not in ("-h", "--help", "--out", "--json", "--repo"):
            usage_error("unknown option %s" % x)
    a = ap.parse_intermixed_args(argv)
    if a.cmd == "selftest":
        if a.sessions or a.out:
            ap.error("selftest takes no session and no --out")
        return selftest(os.path.abspath(a.repo))
    if not a.out or not os.path.isdir(a.out):
        ap.error("check needs --out RUNDIR (the corpus runner's --out)")
    return check(os.path.abspath(a.out), a.sessions, os.path.abspath(a.repo), a.json or None)


if __name__ == "__main__":
    sys.exit(main())
