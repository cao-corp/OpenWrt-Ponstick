#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""qos_census.py — W1440 S4A (TASKS #865): THE CENSUS of what OLTs do with the QoS entities (T-CONT 262, priority queue 277,
traffic scheduler 278) and of how each OEM's ONT lays them out. Read-only: nothing is replayed or built here.

    qos_census.py [--invariant FILE] [--household-goldens DIR] [--json OUT] [--repo R]

SECTIONS (markdown tables on stdout; --json the same rows):
  sessions   every recorded session corpus_run.py's inventory knows (port_scoping/tester_logs), its whole recording read with the
             harness's own reader (omcid_exec_diff.parse_recording; each request paired with its answer by TCI): per MIB-reset
             round the T-CONTs holding an Alloc-ID AT ONCE (ME 262 attribute 1 Sets the module answered success or that have no
             answer in the ring; 0x00ff / 0xffff = none), their ordinals among the T-CONTs the module uploaded; every Set of
             262 / 277 / 278 by attribute with its answers; every Create / Delete of 262 / 277 / 278; GEM CTP Creates whose
             attribute 4 equals attribute 2; Sets of ME 350 attribute 2 (Huawei's traffic management option); Creates of any
             other class at an instance id the module uploaded as a QoS entity. OLT maker = corpus_labels.json's `olt_vendor`.
  snapshots  every complete MIB document a session's report holds (corpus_run.mib_docs; the unit's MIB viewer: each ME's
             values, its difference from the template, the OLT Sets the recording shows on it): T-CONTs holding an Alloc-ID,
             queues whose attribute 6 or 7 differs from the template (re-homed), every attribute of 262 / 277 / 278 that
             differs, the OLT's Sets by attribute, QoS MEs the OLT created, the schedulers' policies, the TM option in force.
  replay     --invariant FILE (qos_invariant.py check --json): per replayed session the facts of its end state — the traffic
             management option the module PRESENTED (its upload's ONU-G attribute 4), the T-CONTs holding an Alloc-ID at the
             feed's end, each upstream CTP's queue as an ORDINAL among its egress port's queues by priority, attribute 4 = 2,
             a CTP naming a queue of another T-CONT.
  household  --household-goldens DIR (the corpus gate's household goldens): request counts by class from the ANSWER goldens'
             request headers (no attribute, no value: a header holds none) and the driver T-CONTs the end state holds.
  oem        every device of oem_upload_refs.json: from its OEM record list where it holds bytes (text: the OEM's MIB text;
             vendor_tool / recording: the first upload's records), else its ids (walk, decode — plus the decode's capacity
             facts), else the model's own text or rows (kind none): T-CONTs, upstream / downstream queues, queues per T-CONT,
             schedulers, the scheduler tree's depth, downstream queues per UNI, the traffic management option.
  pointers   the attributes that name a 262 / 277 / 278 instance, from omcid's descriptor table (src/omcid/me_desc: PTR
             attributes + 277 attribute 6), the MIB viewer's G.988 link table (src/mib/mib.uc PTR / SAME_ID) and the 16 OEM
             class decodes (src/presets/oem_tables: an attribute or class whose NAME names a T-CONT, queue or scheduler).
PRIVACY: no Port-ID, Alloc-ID, ONU-ID, serial, MAC or address value is read into the output — counts, ordinals, class numbers,
attribute numbers and QoS / equipment instance ids only; a private reference (big:, keep:) gives counts only.
LIMITS: an older recording prints no attribute line for some requests (a Create body, a Set's value): those are counted by
mask, their values `not printed`. A ring that wrapped starts mid-session. The text census cannot tell a T-CONT the OLT
never uses upstream from one it does."""
import argparse
import collections
import glob
import importlib.util
import json
import os
import re
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
REPO_DEFAULT = os.path.abspath(os.path.join(HERE, "..", "..", ".."))
NONE_ALLOC = (0x00ff, 0xffff)
QOS = (262, 277, 278)
UPL = re.compile(r"uploads ME (\d+)(?: \((?:[^()]|\([^()]*\))*\))? inst 0x([0-9a-f]+)")
RESULT = re.compile(r"result (\d+)")
ATTR = re.compile(r"^attr (\d+) (.*?) = (.*)$")
PRIVATE = ("big:", "keep:")


def _mod(name, path):
    if name in sys.modules:
        return sys.modules[name]
    spec = importlib.util.spec_from_file_location(name, path)
    m = importlib.util.module_from_spec(spec)
    sys.modules[name] = m
    spec.loader.exec_module(m)
    return m


def attrs_of(mask):
    return [n for n in range(1, 17) if mask & (0x8000 >> (n - 1))]


# ------------------------------------------------------------------------------------------------------------ sessions
def census_recording(path, oxd):
    """one recording -> {rounds, max_at_once, max_ordinals, sets, creates, deletes, ctp, me350, linked, frames}"""
    recs = sorted(oxd.parse_recording(path), key=lambda r: r["seq"])
    pend = {}
    out = {"frames": len(recs), "rounds": 0, "max_at_once": 0, "max_ordinals": None, "max_round_upload": None,
           "sets": collections.Counter(), "creates": collections.Counter(), "deletes": collections.Counter(),
           "ctp": collections.Counter(), "me350": collections.Counter(), "linked": collections.Counter(),
           "upload_262": None}
    rnd = {"alloc": {}, "up": collections.defaultdict(set)}
    rounds = [rnd]
    seen_up = collections.defaultdict(set)

    def apply(req, res):
        nonlocal rnd
        act, cls, inst, mask, attrs = req
        ok = res is None or res == 0
        tag = "ok" if res == 0 else "no answer" if res is None else "result %d" % res
        if act == "MIB reset":
            rnd = {"alloc": {}, "up": collections.defaultdict(set)}
            rounds.append(rnd)
            return
        if act == "Set" and cls in QOS:
            for n in attrs_of(mask):
                out["sets"][(cls, n, tag)] += 1
            if cls == 262 and mask & 0x8000 and ok:
                v = attrs.get(1)
                if v is None:
                    rnd["alloc"][inst] = "not printed"   # (counted as holding one: the Set wrote SOME Alloc-ID)
                else:
                    try:
                        rnd["alloc"][inst] = int(v, 0) not in NONE_ALLOC
                    except ValueError:
                        rnd["alloc"][inst] = "masked"
                held = sorted(i for i, a in rnd["alloc"].items() if a)
                if len(held) > out["max_at_once"]:
                    out["max_at_once"] = len(held)
                    shown = sorted(rnd["up"].get(262) or seen_up.get(262) or [])
                    out["max_ordinals"] = [shown.index(i) if i in shown else "0x%04x" % i for i in held]
                    out["max_round_upload"] = bool(rnd["up"].get(262))
        elif act == "Set" and cls == 268:
            for n in attrs_of(mask):
                out["ctp"][("set attr %d" % n, tag)] += 1
        elif act == "Set" and cls == 350 and mask & 0x4000:
            out["me350"][("set attr 2", tag)] += 1
        elif act in ("Create", "Delete") and cls in QOS:
            out["creates" if act == "Create" else "deletes"][(cls, tag)] += 1
        if act == "Create" and cls == 268:
            out["ctp"][("create", tag)] += 1
            a2, a4, a3 = attrs.get(2), attrs.get(4), attrs.get(3)
            try:
                a2, a4, a3 = (None if x is None else int(x, 0) for x in (a2, a4, a3))
            except ValueError:
                a2 = a4 = None                       # (a masked or unparsable value: counted as not printed)
            if a2 is None or a4 is None:
                out["ctp"][("create attr 2/4 not printed", "")] += 1
            else:
                eq = a2 == a4
                out["ctp"][("create attr 4 = attr 2" if eq else "create attr 4 != attr 2", "")] += 1
                if a3 is not None and a3 & 1:
                    out["ctp"][("upstream create attr 4 = attr 2" if eq else "upstream create attr 4 != attr 2", "")] += 1
        if act == "Create" and cls not in QOS + (268,):
            ids = set().union(*[seen_up.get(c, set()) for c in QOS])
            if inst in ids:
                kinds = [str(c) for c in QOS if inst in seen_up.get(c, set())]
                out["linked"][(cls, "/".join(kinds))] += 1

    for r in recs:
        if r["dir"] == "down":
            m = oxd.REQ.match(r["text"])
            if not m:
                continue
            attrs = {}
            for line in r["attrs"]:
                a = ATTR.match(line)
                if a:
                    attrs[int(a.group(1))] = a.group(3).split()[0] if a.group(3).strip() else ""
            pend[r["tci"]] = (m.group("act"), int(m.group("cls")), int(m.group("inst"), 16), int(m.group("mask") or "0", 16),
                              attrs)
            if m.group("act") == "MIB reset":
                apply(pend.pop(r["tci"]), None)
            continue
        u = UPL.search(r["text"])
        if u:
            c, i = int(u.group(1)), int(u.group(2), 16)
            rnd["up"][c].add(i)
            seen_up[c].add(i)
            continue
        req = pend.pop(r["tci"], None)
        if req:
            m = RESULT.search(r["text"])
            apply(req, int(m.group(1)) if m else None)
    for req in pend.values():
        apply(req, None)
    out["rounds"] = len(rounds)
    out["upload_262"] = len(seen_up.get(262) or [])
    return out


def sessions(repo):
    cr = _mod("qc_corpus_run", os.path.join(repo, "omci-utils-ng", "tools", "corpus", "corpus_run.py"))
    oxd = _mod("qc_oxd", os.path.join(repo, "omci-utils-ng", "tools", "omcid_exec_diff", "omcid_exec_diff.py"))
    labels = cr.load_labels(os.path.join(repo, "omci-utils-ng", "tools", "corpus", "corpus_labels.json"))
    inv = cr.inventory(os.path.join(repo, "port_scoping", "tester_logs"), [])
    rows = []
    for i in inv:
        lab = cr.label_for(i["session"], labels) or {}
        row = {"session": i["session"], "olt": lab.get("olt_vendor") or "?", "recording": bool(i["recording"])}
        if i["recording"]:
            row.update(census_recording(i["recording"], oxd))
        rows.append(row)
    return rows


def rehome_kind(m, d, by):
    """how a queue whose attribute 6 / 7 differs from the template now sits: attribute 7 (its scheduler) named by where that
    scheduler hangs — none, a scheduler of the queue's own T-CONT (attribute 6's high half), another T-CONT's, one with no
    T-CONT, no such scheduler; attribute 6 changed is said apart"""
    a = m.get("attrs") or {}
    v7 = (a.get("7") or {}).get("v")
    tcont = ((a.get("6") or {}).get("v") or 0) >> 16
    sc = {x["inst"]: x for x in by[278]}

    def root_tcont(s):
        seen = set()
        while s in sc and s not in seen:
            seen.add(s)
            p = ((sc[s].get("attrs") or {}).get("2") or {}).get("v")
            if p in (None, 0, 0xffff) or p not in sc:
                return ((sc[s].get("attrs") or {}).get("1") or {}).get("v")
            s = p
        return None
    kind = "attr 6 changed, " if "6" in d else ""
    if "7" not in d:
        return kind + "attr 7 as the template"
    old = int(d["7"]["raw"], 16) if isinstance(d["7"], dict) and d["7"].get("raw") else None
    was = "from its own T-CONT's scheduler" if old in sc and root_tcont(old) == tcont else \
        "from no scheduler" if old in (None, 0, 0xffff) else "from another scheduler"
    if v7 in (None, 0, 0xffff):
        now = "to no scheduler (on its T-CONT directly)"
    elif v7 not in sc:
        now = "to 0x%04x: no such scheduler" % v7
    else:
        rt = root_tcont(v7)
        now = "to a scheduler of its own T-CONT" if rt == tcont else "to a scheduler of no T-CONT" if rt in (None, 0, 0xffff) \
            else "to a scheduler of ANOTHER T-CONT"
    return kind + "attr 7 " + was + " " + now


def snapshot_doc(j):
    """one MIB document (the unit's MIB viewer: every ME's values, its template difference and its OLT history) -> facts"""
    mes = [m for m in j.get("mes") or [] if m.get("class") in QOS]
    by = collections.defaultdict(list)
    for m in mes:
        by[m["class"]].append(m)
    tc = sorted(m["inst"] for m in by[262])
    held = []
    for m in by[262]:
        v = ((m.get("attrs") or {}).get("1") or {}).get("v")
        if isinstance(v, int) and v not in NONE_ALLOC:
            held.append(m["inst"])
    out = {"template": os.path.basename(((j.get("template") or {}).get("path") or "-")), "tm_option": j.get("tm_option"),
           "tconts": len(tc), "held": len(held), "held_ordinals": [tc.index(i) for i in sorted(held)],
           "diff": collections.Counter(), "olt_sets": collections.Counter(), "olt_created": collections.Counter(),
           "rehomed": 0, "rehome_kind": collections.Counter(), "policies": collections.Counter()}
    for m in mes:
        c = m["class"]
        d = ((m.get("template") or {}).get("diff") or {})
        for n in d:
            out["diff"][(c, int(n))] += 1
        if c == 277 and ("6" in d or "7" in d):
            out["rehomed"] += 1
            out["rehome_kind"][rehome_kind(m, d, by)] += 1
        if m.get("origin") == "olt":
            out["olt_created"][c] += 1
        for h in m.get("history") or []:
            if h.get("from") == "olt" and h.get("type") == "Set":
                for n in attrs_of(h.get("mask") or 0):
                    out["olt_sets"][(c, n)] += 1
        if c == 278:
            out["policies"][((m.get("attrs") or {}).get("3") or {}).get("v")] += 1
    return out


def snapshots(repo):
    """every inventory session's complete MIB documents (corpus_run.mib_docs: the gate's own reader)"""
    cr = _mod("qc_corpus_run", os.path.join(repo, "omci-utils-ng", "tools", "corpus", "corpus_run.py"))
    labels = cr.load_labels(os.path.join(repo, "omci-utils-ng", "tools", "corpus", "corpus_labels.json"))
    rows = []
    for i in cr.inventory(os.path.join(repo, "port_scoping", "tester_logs"), []):
        docs = cr.mib_docs(i)
        if not docs:
            continue
        facts = [snapshot_doc(json.loads(docs[b][1])["mib"]) for b in sorted(docs)]
        best = max(facts, key=lambda f: f["held"])
        row = {"session": i["session"], "olt": (cr.label_for(i["session"], labels) or {}).get("olt_vendor") or "?",
               "docs": len(facts), "templates": sorted({f["template"] for f in facts}),
               "tm_options": sorted({str(f["tm_option"]) for f in facts}), "held_max": best["held"],
               "held_ordinals": best["held_ordinals"], "tconts": best["tconts"],
               "rehomed_max": max(f["rehomed"] for f in facts), "diff": collections.Counter(),
               "olt_sets": collections.Counter(), "olt_created": collections.Counter(), "policies": collections.Counter(),
               "rehome_kind": collections.Counter()}
        for f in facts:
            for k in ("diff", "olt_sets", "olt_created", "policies", "rehome_kind"):
                for kk, n in f[k].items():
                    row[k][kk] = max(row[k][kk], n)
        rows.append(row)
    return rows


# ------------------------------------------------------------------------------------------------------------ household
def household(gdir):
    rows = []
    for f in sorted(glob.glob(os.path.join(gdir, "household_*.json"))):
        g = json.load(open(f))
        name = os.path.basename(f)[:-5]
        row = {"session": name, "driver_tconts_valid": sum(1 for t in (g.get("tconts") or {}).values() if t.get("valid") == "1"),
               "counts": collections.Counter()}
        af = os.path.join(gdir, "answers", name + ".json")
        if os.path.isfile(af):
            for a in json.load(open(af)).get("answers") or []:
                h = bytes.fromhex(a[1])
                act, cls = h[0] & 0x1f, h[2] << 8 | h[3]
                if cls in QOS + (268, 350) and act in (4, 6, 8):
                    row["counts"][(cls, {4: "create", 6: "delete", 8: "set"}[act], "result %s" % a[2])] += 1
        rows.append(row)
    return rows


# ------------------------------------------------------------------------------------------------------------ the OEMs
def layout(repo):
    d = json.load(open(os.path.join(repo, "omci-utils-ng", "src", "omcid", "me_desc", "omcid751_me.json")))["classes"]
    return {c: [(a["n"], a["size"]) for a in d[str(c)]["attrs"]] for c in (256, 262, 277, 278)}


def ini_instances(text, mode=None):
    """{(class, inst): [value tokens]} of a MIB text in `mode` ([common] + [mode …] naming it; a '?' line is not uploaded)"""
    out, use = {}, True
    for raw in text.split("\n"):
        line = raw.split("#", 1)[0].strip()
        if line.startswith("["):
            w = line.strip("[]").split()
            use = w[:1] == ["common"] or (w[:1] == ["mode"] and (mode is None or mode in w[1:]))
            continue
        if not use or not line:
            continue
        tok = line.split()
        if tok[0][:1] == "?":
            continue
        if tok[0][:1] == "*":
            tok = ([tok[0][1:]] if len(tok[0]) > 1 else []) + tok[1:]
        if len(tok) < 2 or not tok[0][:1].isdigit():
            continue
        try:
            out[(int(tok[0], 0), int(tok[1], 0))] = tok[2:]
        except ValueError:
            continue
    return out


def ini_values(inst):
    """{class: {inst: {attr: int}}} for 256 attr 4, 262, 277 attrs 6/7, 278 attrs 1/2 (positional tokens)"""
    out = collections.defaultdict(dict)
    want = {256: (4,), 262: (1, 3), 277: (6, 7), 278: (1, 2, 3)}
    for (c, i), tok in inst.items():
        if c not in want:
            continue
        v = {}
        for n in want[c]:
            if n - 1 < len(tok):
                try:
                    v[n] = int(tok[n - 1], 0)
                except ValueError:
                    pass
        out[c][i] = v
    return out


def record_values(recs, lay):
    """{class: {inst: {attr: int}}} from upload records (class, inst, mask, 26 bytes)"""
    out = collections.defaultdict(dict)
    for c, i, mask, vals in recs:
        if c not in lay:
            out[c].setdefault(i, {})
            continue
        d, off = out[c].setdefault(i, {}), 0
        for n, size in lay[c]:
            if not mask & (0x8000 >> (n - 1)):
                continue
            if vals is None or off + size > len(vals):
                break
            if size <= 4:
                d[n] = int.from_bytes(vals[off:off + size], "big")
            off += size
    return out


def shape(v, ids_only=False):
    """the QoS layout of {class: {inst: {attr: v}}}"""
    tc = sorted(v.get(262, {}))
    q = v.get(277, {})
    us = sorted(i for i in q if i & 0x8000)
    ds = sorted(i for i in q if not i & 0x8000)
    sc = v.get(278, {})
    out = {"tconts": len(tc), "us_queues": len(us), "ds_queues": len(ds), "schedulers": len(sc)}
    tm = (v.get(256, {}).get(0) or {}).get(4)
    out["tm_option"] = tm
    # the pointer values a boundary has to read right: an instance AT ID 0 (a pointer of 0 then names it, not null) and
    # T-CONT ids that are also queue ids (a GEM CTP's attribute 4 then cannot tell the two by value)
    out["id_0"] = [c for c in QOS if 0 in v.get(c, {})]
    out["tcont_ids_also_queue_ids"] = len(set(tc) & set(q))
    out["ds_queue_ids"] = "0x%04x..0x%04x" % (ds[0], ds[-1]) if ds else "-"
    if ids_only or not any(6 in q[i] for i in q):
        out["values"] = "ids only"
        return out
    per = collections.Counter((q[i][6] >> 16) for i in us if 6 in q[i])
    out["queues_per_tcont"] = dict(collections.Counter(per.get(t, 0) for t in tc)) if tc else {}
    out["us_queue_parent_not_a_tcont"] = sum(n for t, n in per.items() if t not in tc)
    out["us_queues_on_scheduler"] = sum(1 for i in us if q[i].get(7) not in (None, 0, 0xffff) and q[i][7] in sc)
    dper = collections.Counter((q[i][6] >> 16) for i in ds if 6 in q[i])
    out["ds_queues_per_uni"] = {"0x%04x" % k: n for k, n in sorted(dper.items())}

    def chain(s):
        """the scheduler and those above it (attribute 2), up to the root or a loop"""
        out = [s]
        while sc.get(out[-1], {}).get(2) in sc and sc[out[-1]][2] not in out:
            out.append(sc[out[-1]][2])
        return out
    us_sc = [s for s in sc if sc[chain(s)[-1]].get(1) in tc]
    ds_sc = [s for s in sc if s not in us_sc]
    out["scheduler_depth"] = max((len(chain(s)) for s in us_sc), default=0)
    out["ds_scheduler_depth"] = max((len(chain(s)) for s in ds_sc), default=0)
    out["schedulers_per_tcont"] = dict(collections.Counter(collections.Counter(sc[chain(s)[-1]].get(1) for s in us_sc)
                                                           .get(t, 0) for t in tc))
    out["ds_schedulers"] = len(ds_sc)
    pol = collections.Counter(sc[s].get(3) for s in sc)
    out["scheduler_policies"] = {str(k): n for k, n in sorted(pol.items(), key=lambda kv: str(kv[0]))}
    return out


def oems(repo, scratch):
    oud = _mod("qc_oud", os.path.join(repo, "omci-utils-ng", "tools", "corpus", "oem_upload_diff.py"))
    refs = json.load(open(os.path.join(repo, "omci-utils-ng", "tools", "corpus", "oem_upload_refs.json")))["devices"]
    presets = os.path.join(repo, "omci-utils-ng", "src", "presets")
    lay = layout(repo)
    cr = _mod("qc_corpus_run", os.path.join(repo, "omci-utils-ng", "tools", "corpus", "corpus_run.py"))
    big = cr.big_of(repo)
    rows = []
    for dev, r in refs.items():
        # (W1462 FV2: the device and model as the compiler holds them — a build variant expanded, a delta model flattened)
        src_dev, model = _mod("qc_lib_dist", os.path.join(presets, "lib_dist.py")).source_device(dev, presets)
        mib = model.get("mib") or {}
        row = {"device": dev, "kind": r["kind"]}
        path, private = None, False
        if r.get("path"):
            for pre, base in (("repo:", repo), ("big:", big), ("keep:", os.path.expanduser("~/ma5671a_scratch_keep"))):
                if r["path"].startswith(pre):
                    path, private = os.path.join(base, r["path"][len(pre):]), pre in PRIVATE
        row["private"] = private
        try:
            if r["kind"] == "text":
                text = open(path, encoding="utf-8").read()
                modes = sorted({m for line in text.split("\n") if line.startswith("[mode") for m in line.strip("[]").split()[1:]})
                row["from"] = "the OEM's MIB text"
                row["modes"] = {}
                for m in modes or [None]:
                    inst = ini_instances(text, m)
                    if r.get("code"):
                        cp = os.path.join(repo, r["code"][len("repo:"):])
                        for k, v in ini_instances(open(cp, encoding="utf-8").read()).items():
                            inst.setdefault(k, v)
                    row["modes"][m or "-"] = shape(ini_values(inst))
            elif r["kind"] in ("vendor_tool", "recording"):
                if not os.path.isfile(path):
                    row["from"] = "ABSENT on this machine (%s)" % r["path"].split(":")[0]
                    rows.append(row)
                    continue
                if path.endswith((".pcap", ".pcapng")):
                    out = os.path.join(scratch, "ref_%s.rec" % dev)
                    p2r = os.path.join(repo, "omci-utils-ng", "tools", "corpus", "pcap2rec.py")
                    rr = subprocess.run([sys.executable, "-I", p2r, path, out, "--clock", "zero"], capture_output=True,
                                        text=True)
                    if rr.returncode not in (0, 1) or not os.path.isfile(out):
                        raise ValueError("pcap2rec rc %d" % rr.returncode)
                    path = out
                cnt, recs = oud.trace_upload(path)
                row["from"] = "the OEM's first upload (%d records)" % cnt
                row["modes"] = {"-": shape(record_values(recs, lay))}
            elif r["kind"] in ("walk", "decode"):
                if r["kind"] == "walk":
                    up = json.load(open(path))["upload"]["records"]
                    recs = [(x["class"], int(x["inst"], 16), int(x["mask"], 16), None) for x in up]
                else:
                    ev = json.load(open(path))
                    recs = [(c, i, mk, None) for c, i, mk in ev["upload_records"]]
                    row["capacity"] = {k: v for k, v in (ev.get("capacity") or {}).items() if k != "src"}
                row["from"] = "the OEM's record list (%s: ids, no bytes)" % r["kind"]
                row["modes"] = {"-": shape(record_values(recs, {}), ids_only=True)}
            else:
                if mib.get("file") and not mib.get("classes"):
                    text = open(os.path.join(presets, "persona", mib["file"]), encoding="utf-8").read()
                    row["from"] = "the model's text (kind none: no OEM record list)"
                    row["modes"] = {"-": shape(ini_values(ini_instances(text)))}
                else:
                    ids = collections.defaultdict(dict)
                    for cl in mib.get("classes") or []:
                        if cl.get("class") in QOS + (256,) and isinstance(cl.get("ids"), list):
                            for i in cl["ids"]:
                                ids[cl["class"]][i] = {}
                    row["from"] = "the model's rows (kind none: ids only)"
                    row["modes"] = {"-": shape(ids, ids_only=True)}
        except (OSError, ValueError, KeyError) as e:
            row["from"] = "UNREADABLE: %s" % e
        if private:                                  # (a private reference gives counts only: its ids are not printed)
            for sh in (row.get("modes") or {}).values():
                if "ds_queues_per_uni" in sh:
                    sh["ds_queues_per_uni"] = {"UNI %d" % (k + 1): n for k, n in enumerate(sh["ds_queues_per_uni"].values())}
                if sh.get("ds_queue_ids"):
                    sh["ds_queue_ids"] = "(private: not printed)"
        rows.append(row)
    return rows


# ------------------------------------------------------------------------------------------------------------ the pointer surface
NAME_QOS = re.compile(r"t-?cont|queue|\bpq|pq\b|pqptr|priq|sched|related ?port|traffic ?manag|tm_?opt", re.I)


def pointers(repo):
    desc = json.load(open(os.path.join(repo, "omci-utils-ng", "src", "omcid", "me_desc", "omcid751_me.json")))["classes"]
    out = {"descriptor": [], "viewer": [], "oem": []}
    for c, v in sorted(desc.items(), key=lambda kv: int(kv[0])):
        for a in v["attrs"]:
            if a["fmt"] == "PTR" or (c == "277" and a["n"] == 6):
                out["descriptor"].append([int(c), v.get("name"), a["n"], a["name"], a["fmt"], a["size"]])
    txt = open(os.path.join(repo, "omci-utils-ng", "src", "mib", "mib.uc"), encoding="utf-8").read()
    m = re.search(r"const PTR = \{(.*?)\n\};", txt, re.S)
    for c, body in re.findall(r"'(\d+)': \[((?:\s*\[ \d+, [^\]]+ \],?)+)\s*\]", m.group(1)):
        for n, to in re.findall(r"\[ (\d+), ([^\]]+?) \]", body):
            out["viewer"].append([int(c), int(n), to.strip().strip("'")])
    s = re.search(r"const SAME_ID = \{(.*?)\};", txt, re.S)
    out["viewer_same_id"] = re.findall(r"'(\d+)': \[ ([\d, ]+) \]", s.group(1))
    hits = collections.defaultdict(set)
    for f in sorted(glob.glob(os.path.join(repo, "omci-utils-ng", "src", "presets", "oem_tables", "*.json"))):
        d = json.load(open(f))
        oem = os.path.basename(f).split("_")[0]
        for t in d.get("tables") or []:
            c = t["class"]
            if NAME_QOS.search(t.get("name") or "") and c not in QOS:
                hits[(c, t.get("name"), 0, "(the class name)", t.get("created_by"))].add(oem)
            for a in t.get("attrs") or []:
                if NAME_QOS.search(a.get("name") or ""):
                    hits[(c, t.get("name"), a.get("n"), a.get("name"), "w" if a.get("write") else "r")].add(oem)
    out["oem"] = [list(k) + [sorted(v)] for k, v in sorted(hits.items(), key=lambda kv: (kv[0][0], kv[0][2], kv[0][1]))]
    return out


# ------------------------------------------------------------------------------------------------------------ output
def fmt_counter(c):
    def key(k):
        return " ".join(str(x) for x in k if x != "") if isinstance(k, tuple) else str(k)
    return ", ".join("%s ×%d" % (key(k), n) for k, n in sorted(c.items(), key=str)) or "-"


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0], formatter_class=argparse.RawDescriptionHelpFormatter,
                                 epilog=__doc__.split("\n\n", 1)[1])
    ap.add_argument("--invariant", default="", help="qos_invariant.py check --json of a corpus replay")
    ap.add_argument("--household-goldens", default="")
    ap.add_argument("--json", default="")
    ap.add_argument("--repo", default=REPO_DEFAULT)
    ap.add_argument("--section", action="append", choices=("sessions", "snapshots", "replay", "household", "oem", "pointers"))
    a = ap.parse_args(argv)
    repo = os.path.abspath(a.repo)
    want = set(a.section or ("sessions", "snapshots", "replay", "household", "oem", "pointers"))
    doc = {}
    if "sessions" in want:
        doc["sessions"] = rows = sessions(repo)
        print("## sessions (%d; recordings read whole)\n" % len(rows))
        print("| session | OLT | frames | rounds | T-CONTs with an Alloc-ID at once (max) | their ordinals | 277 / 278 / 262 Sets "
              "(class attr answer ×n) | Creates / Deletes of 262/277/278 | 268 | 350 attr 2 | Creates at a QoS id |")
        print("|---|---|---|---|---|---|---|---|---|---|---|")
        for r in rows:
            if not r["recording"]:
                print("| %s | %s | no recording | | | | | | | | |" % (r["session"], r["olt"]))
                continue
            print("| %s | %s | %d | %d | %d | %s%s | %s | %s / %s | %s | %s | %s |" % (
                r["session"], r["olt"], r["frames"], r["rounds"], r["max_at_once"], r["max_ordinals"],
                "" if r["max_round_upload"] or r["max_ordinals"] is None else " (upload of another round)",
                fmt_counter(r["sets"]), fmt_counter(r["creates"]), fmt_counter(r["deletes"]), fmt_counter(r["ctp"]),
                fmt_counter(r["me350"]), fmt_counter(r["linked"])))
    if "snapshots" in want:
        doc["snapshots"] = sr = snapshots(repo)
        print("\n## MIB documents (%d sessions with one; each attribute count is the largest over the session's documents)\n"
              % len(sr))
        print("| session | OLT | docs | template | TM option | T-CONTs with an Alloc-ID (max) | their ordinals | 277 re-homed "
              "(attr 6/7 differs from the template): how | attributes differing from the template (class attr ×MEs) | OLT Sets "
              "recorded on the MEs (class attr ×n) | QoS MEs the OLT created | 278 policies (attr 3: ×MEs) |")
        print("|---|---|---|---|---|---|---|---|---|---|---|---|")
        for r in sr:
            print("| %s | %s | %d | %s | %s | %d of %d | %s | %d%s | %s | %s | %s | %s |" % (
                r["session"], r["olt"], r["docs"], ", ".join(r["templates"]), "/".join(r["tm_options"]), r["held_max"],
                r["tconts"], r["held_ordinals"], r["rehomed_max"],
                ": " + fmt_counter(r["rehome_kind"]) if r["rehome_kind"] else "", fmt_counter(r["diff"]), fmt_counter(r["olt_sets"]),
                fmt_counter(r["olt_created"]), fmt_counter(r["policies"])))
    if "replay" in want and a.invariant:
        inv = json.load(open(a.invariant))
        doc["replay"] = inv["sessions"]
        print("\n## replay facts (%s)\n" % os.path.basename(a.invariant))
        print("| session | verdict | TM option presented | T-CONTs with an Alloc-ID at the end | ordinals | upstream CTPs: "
              "queue ordinal (of n) by priority | attr 4 = attr 2 | CTP naming another T-CONT's queue |")
        print("|---|---|---|---|---|---|---|---|")
        for r in inv["sessions"]:
            f = r.get("facts") or {}
            if not f:
                print("| %s | %s | | | | | | |" % (r["session"], r["verdict"][:60]))
                continue
            qo = collections.Counter("%s/%s" % (c.get("queue_ord"), c.get("queues_of_port")) for c in f["ctps"])
            print("| %s | %s | %s | %d | %s | %s | %d | %d |" % (
                r["session"], r["verdict"][:40], f.get("tm_presented"), f["tconts_assigned"], f["assigned_ordinals"],
                ", ".join("%s ×%d" % kv for kv in sorted(qo.items())) or "-",
                sum(1 for c in f["ctps"] if c.get("ptr_eq_tcont")), sum(1 for c in f["ctps"] if c.get("cross_tcont"))))
    if "household" in want and a.household_goldens:
        doc["household"] = hh = household(a.household_goldens)
        print("\n## household (%d sessions; the gate's household goldens: headers and driver state only)\n" % len(hh))
        print("| session | driver T-CONTs valid at the end | requests by class (class action answer ×n) |")
        print("|---|---|---|")
        for r in hh:
            print("| %s | %d | %s |" % (r["session"], r["driver_tconts_valid"], fmt_counter(r["counts"])))
    if "oem" in want:
        with tempfile.TemporaryDirectory(prefix="qos_census.") as tmp:
            doc["oem"] = ol = oems(repo, tmp)
        print("\n## OEM layouts (%d devices)\n" % len(ol))
        print("| device | source | mode | T-CONTs | US queues | DS queues | schedulers | queues per T-CONT {n: T-CONTs} | "
              "US queues whose parent is no T-CONT | US queues on a scheduler | US scheduler depth | schedulers per T-CONT | "
              "DS schedulers (depth) | DS queues per UNI | policies | TM option | id 0 held by | T-CONT ids also queue ids | "
              "DS queue ids |")
        print("|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|")
        for r in ol:
            for m, s in (r.get("modes") or {"-": {}}).items():
                print("| %s | %s%s | %s | %s | %s | %s | %s | %s | %s | %s | %s | %s | %s | %s | %s | %s | %s | %s | %s |" % (
                    r["device"], r.get("from"), " (private: counts)" if r.get("private") else "", m, s.get("tconts", ""),
                    s.get("us_queues", ""), s.get("ds_queues", ""), s.get("schedulers", ""),
                    s.get("queues_per_tcont", s.get("values", "")), s.get("us_queue_parent_not_a_tcont", ""),
                    s.get("us_queues_on_scheduler", ""), s.get("scheduler_depth", ""), s.get("schedulers_per_tcont", ""),
                    "%s (%s)" % (s["ds_schedulers"], s["ds_scheduler_depth"]) if "ds_schedulers" in s else "",
                    s.get("ds_queues_per_uni", ""), s.get("scheduler_policies", ""), s.get("tm_option", ""),
                    s.get("id_0") or "-", s.get("tcont_ids_also_queue_ids", ""), s.get("ds_queue_ids", "")))
            if r.get("capacity"):
                print("|  | capacity (the decode) | | %s |" % json.dumps(r["capacity"], sort_keys=True))
    if "pointers" in want:
        doc["pointers"] = p = pointers(repo)
        print("\n## pointer surface\n\nomcid's descriptor table (PTR attributes + 277 attr 6):\n")
        for x in p["descriptor"]:
            print("- %d %s attr %d %s (%s, %d B)" % tuple(x))
        print("\nthe MIB viewer's G.988 links (src/mib/mib.uc PTR):", "; ".join("%d.%d->%s" % tuple(x) for x in p["viewer"]))
        print("\nthe viewer's same-id belonging (SAME_ID):", "; ".join("%s->%s" % x for x in p["viewer_same_id"]))
        print("\nOEM decodes, attributes / classes whose name names a T-CONT, queue or scheduler (class, table, attr, name, "
              "access, OEMs):\n")
        for x in p["oem"]:
            print("- %s" % (x,))
    if a.json:
        json.dump(jsonable(doc), open(a.json, "w"), indent=1, sort_keys=True)
    return 0


def jsonable(x):
    """tuple keys (the counters') joined with '|'"""
    if isinstance(x, dict):
        return {("|".join(str(p) for p in k) if isinstance(k, tuple) else str(k)): jsonable(v) for k, v in x.items()}
    if isinstance(x, (list, tuple, set)):
        return [jsonable(v) for v in x]
    return x


if __name__ == "__main__":
    sys.exit(main())
