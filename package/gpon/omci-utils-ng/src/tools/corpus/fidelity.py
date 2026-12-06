#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""fidelity.py — W1446 part FT (TASKS #871): per shipped model, how much of the ORIGINAL ONT the module really holds, GRADED BY
EVIDENCE (never by coverage; no score) — the generated document `fidelity.json` beside this tool (interface I1 of REL/r695/R695.md).

    fidelity.py DEVICE [--json OUT]           one device's entry, with its facts
    fidelity.py --all [--json OUT] [--absent-ok]   every shipped device: the table, then a comparison with fidelity.json
    fidelity.py --all --write [--absent-ok]   rewrite fidelity.json (never by hand)
    fidelity.py --check [--absent-ok]         the make row: rc 1 when fidelity.json is not what the data gives now — a grade that
                                              changed while its data did not is named as such
    fidelity.py --selftest                    the RULE's steps and traps on synthetic facts (no build)

THE FACTS of a device (each read from ONE home):
- SOURCE, the strongest source of what the OLT reads — the reference's kind in oem_upload_refs.json: `recording` (a recorded session
  of the real ONT) · `firmware` (a firmware decode or walk: kinds decode / walk, and vendor_tool — the OEM's own daemon run offline on
  a feed, not a real unit) · `text` (the OEM's own MIB template: kind text, or kind none beside a model text) · `identity` (nothing
  else). `display` (the real ONT's own display) is not a reference kind today: it shows in a statement's src, never here.
- LINE: `matched` where the device's transcription (tools/corpus/olt_reads/<device>.json) carries `line.matched` — a recorded
  olt_setup_diff.py SAME SET-UP, with its source; else `runs` where a FILED SESSION of the corpus (port_scoping/tester_logs) ran the
  model chosen by the identity the owner typed (his original's: INFERENCE), in O5, with a service delivered (scan_corpus); else
  `none`. A model chosen by its NAME counts only where a corpus label names the owner's original ONT (none does). No hand-kept
  member (the device entry's `lines`) is read. fidelity.json carries the sessions (`line_sessions`) and, for `none`, the scan's
  own reasons in one line (`line_why`: the sessions that named the model and why each did not count, the masked personas).
- KNOWN / INFERRED / UNIT_OWN / UNKNOWN (W1446 FT3: four counts): the decision values of decision_values.py's LIST (the classes the
  model presents at its own port type in the mode in force with no OLT, at the instances decision_values probes, 131 / 133 only
  where stated), each SIDE counted once per class.attribute (upload, Get; 262.in_use upload only). The UPLOAD side is READ from
  the model's evidence marks where they exist (oem_upload_diff.evidence_marks via decision_values.upload_side: fixed → known, DATA;
  own → the unit's own; unread → the statement), else from the recording or the statement. known = DATA (a recording's byte, a
  fixed mark, a statement tagged DATA or untagged — part ZL's first form) · inferred = a statement tagged INFERENCE · unit_own =
  identity, per-unit configuration, live or run-time state (a mark `own`, a statement `live` / `per_unit`, the LIVE rows on a side
  the original does not fix, the ruled 7.x): no model can state it, the module's own answer is the right one · unknown = not
  stated (or a recording's byte it could not show). Only unknown and inferred feed the asks. The worst instance decides a
  class.attribute's side (unit_own < known < inferred < unknown: the unit's own is no gap). The OEM's side only — ours is decision_values.py's.
- DISTANCE: the largest of the device's own-port-type rows in oem_upload_distance.json (0 where none); a kind `none` reference
  measures instances only (INSTANCES ONLY).
- ZERO BYTES: the upload bytes that go out as zero because nothing fixes them — the daemon's own count (persona.json presented[]
  value_unknown of the uploaded entries) of the build above, as oem_upload_diff.py prints `ours ZERO-FILLED`.
THE RULE (grade_of; written once, here — the coordinator's ruling, W1446 FT2):
  3  a recording of the real ONT's upload AND of its Get answers (an olt_reads statement read from a recording), and LINE matched;
  2  a recording of the real upload, OR a firmware decode / the ONT's own MIB text with its binary that gives the record list within
     the bound (not instances only) AND states every UPLOAD-side deciding value of the original list (DATA or INFERENCE);
  1  less (identity only, instances only, an upload-side deciding value unknown, the record list past the bound).
  The values OLTs read by a Get (decision_values.GET_READ, W1446 RM) count in known / inferred / unknown and feed the asks, never
  the grade. A decode never reaches 3. SMALL = at most 3 records (the largest own-port-type distance of a model a recorded line has
  carried service on: gr141dg 3, fgw6 2, g010g_r 1, the household 0, zte_f601 0 — register of 2026-12-03).
THE ASKS (ASKS below, curated from the records): one concrete action on the original ONT (or on this module) with its exact commands,
a doc slug (docs/improve-a-model/<slug>, part DOC), the family it applies to; `settles` = the unknown or inferred class.attributes of
the devices that carry it that the action reads (computed); a device carries at most 3, the ones that settle the most of ITS values;
an ask that settles nothing of a device's is not given to it. `private`: the action's output carries the unit's serial or a
credential (every OMCI log or MIB dump does) — handed over as a FILE on the module's page (scrubbed if it parses as OMCI, SEALED
otherwise), never pasted into an issue.
Exit: 0 · 1 --check: fidelity.json differs from the data · 2 BROKEN PROBE (a build, a statement document, a reference absent without
--absent-ok) · 3 usage.
LIMITS: the mode evaluated is the one in force with no OLT (or the reference's); a class.attribute is judged at decision_values.py's
probe ids only; a private reference (a recording) absent on this machine carries the device's stored entry (--absent-ok)."""
import argparse
import collections
import hashlib
import json
import os
import sys
import tempfile
import shutil
import types

HERE = os.path.dirname(os.path.abspath(__file__))
TREE = os.path.abspath(os.path.join(HERE, "..", "..", ".."))
OUT = "fidelity.json"
SMALL = 3
UNKNOWN_ATTRS_MAX = 40
ASKS_MAX = 3
ORDER = {"own": 0, "known": 1, "inferred": 2, "unknown": 3}

# ---------------------------------------------------------------------------------------------------------------- THE ASKS
# id -> where / family / cmds / doc / devices / covers (the classes the action reads: None = every class an upload or a Get carries)
ASKS = {
    "dlink-omcicli-logfile": {
        "where": "original", "private": True, "family": "Realtek omci_app (D-Link)",
        "cmds": ["omcicli set logfile 3", "(move the fibre to the gateway; 3 minutes after it registers, copy the log file under /tmp)"],
        "doc": "dlink-dpn-fx3060v", "covers": None, "devices": ["dlink_dpn_fx3060v"],
        "src": "bin/omcicli usage ('logfile : log omci msg to file (defautl at /tmp)'); W1221 §7.4; docs/improve-a-model/dlink-dpn-fx3060v"},
    "dlink-omcicli-mib-get": {
        "where": "original", "private": True, "family": "Realtek omci_app (D-Link)",
        "cmds": ["omcicli mib get 256", "omcicli mib get 257", "omcicli mib get 262", "omcicli mib get 277", "omcicli mib get 6"],
        "doc": "dlink-dpn-fx3060v", "covers": [256, 257, 262, 277, 6], "devices": ["dlink_dpn_fx3060v"],
        "src": "bin/omcicli usage ('mib get : get all MIB or any single ME class'); W1443 GD §2.2; the D-Link page"},
    "realtek-omcicli-logfile": {
        "where": "original", "private": True, "family": "Realtek omci_app",
        "cmds": ["omcicli set logfile 3", "(move the fibre to the ONT; 3 minutes after it registers, copy the log file under /tmp)"],
        "doc": "realtek", "covers": None,
        "devices": ["leox_lxt_010s_h", "sercomm_fg1000r", "technicolor_afm0003tim"],
        "src": "bin/omcicli usage on the Leox, FG1000R and AFM0003TIM images (W1446 FT §2: 'logfile : log omci msg to file')"},
    "realtek-omcicli-mib-get": {
        "where": "original", "private": True, "family": "Realtek omci_app",
        "cmds": ["omcicli mib get 256", "omcicli mib get 257", "omcicli mib get 262", "omcicli mib get 263",
                 "omcicli mib get 277", "omcicli mib get 278", "omcicli mib get 11", "omcicli mib get 6"],
        "doc": "realtek", "covers": [256, 257, 262, 263, 277, 278, 11, 6],
        "devices": ["leox_lxt_010s_h", "sercomm_fg1000r", "technicolor_afm0003tim"],
        "src": "bin/omcicli usage on the three images ('mib get : get all MIB or any single ME class')"},
    "econet-omci-pkt-save": {
        "where": "original", "private": True, "family": "EcoNet omci V2.2.4 (Skyworth)",
        "cmds": ["omci set pkt_save2file_mode 1", "omci set pkt_save2file_en 1",
                 "(pull the fibre out and plug it back in; wait until the ONT is registered)", "ls /tmp/omci*.pcapng   (copy the files)"],
        "doc": "skyworth-mitrastar", "covers": None, "devices": ["cwtc_sk_g7220", "cwtc_gn630v"],
        "src": "W1222 §8 (the daemon's own command line /userfs/bin/omci)"},
    "econet-omci-show-pkt": {
        "where": "original", "private": True, "family": "EcoNet omci V2.2.4 (Skyworth)", "cmds": ["omci show pkt"],
        "doc": "skyworth-mitrastar", "covers": [256, 257, 263, 262, 277, 278, 11, 329, 5, 6],
        "devices": ["cwtc_sk_g7220", "cwtc_gn630v"],
        "src": "W1222 §8: 'Dump me pkt; NO arg dump all' (that pkt belongs to show: INFERENCE there)"},
    "nokia-omcimgr-mibdisplay": {
        "where": "original", "private": True, "family": "Nokia omciMgr",
        "cmds": ["omcli omciMgr setmibdisplay true", "(unplug the fibre and plug it back in; 2 minutes after it registers:)",
                 "logread", "omcli omciMgr setmibdisplay false"],
        "doc": "nokia-g010g-d", "covers": None, "devices": ["g010g_d"],
        "src": "W1444 G4 §4: the command word and its replies @0x107990-0x107a90, the upload print 0x18d303-0x18d366 (omcli's "
               "forwarding: INFERENCE)"},
    "ptin-bl-buga-log": {
        "where": "original", "private": True, "family": "PT Inovação / BroadLight",
        "cmds": ["cd /ptin_B/bin", "./buga 0 100   (once, before the fibre: it must print Enable Log)",
                 "(move the fibre to the ONT; 3 minutes after Standby -> Operational:)", "./buga 0 913"],
        "doc": "ptin-ont7", "covers": None, "sides": ["get"], "devices": ["ptin_ont7sfu_bl"],
        "src": "W1442 HT §10.1 (a): the log carries every Get answer the ONT sent, not the MIB upload; docs/improve-a-model/ptin-ont7"},
}


# ---------------------------------------------------------------------------------------------------------------- THE RULE
def small(distance):
    return distance <= SMALL


def grade_of(f):
    """THE RULE (the coordinator's ruling, W1446 FT2) over a device's facts -> 1 | 2 | 3:
    3  a recording of the real ONT's upload AND of its Get answers (a statement read from a recording), and line matched;
    2  a recording of the real upload — OR a firmware decode / the ONT's own MIB text with its binary that gives the record list
       within the distance bound (not instances only) AND states every UPLOAD-side deciding value of the original list (what an
       OLT takes from the upload; DATA or INFERENCE);
    1  less (instances only, identity only, an upload-side deciding value unknown, the record list past the bound).
    The values OLTs read by a Get (W1446 RM's additions) count in known / inferred / unknown and feed the asks — never the grade."""
    if f["source"] == "recording":
        return 3 if (f["line"] == "matched" and f["get_recorded"] > 0) else 2
    if f["source"] in ("firmware", "text") and not f["instances_only"] and small(f["distance"]) and f["upload_unknown"] == 0 \
            and f["upload_stated"] > 0:
        return 2
    return 1


# ---------------------------------------------------------------------------------------------------------------- the facts
def _mod(name, path):
    import importlib.util
    if name in sys.modules:
        return sys.modules[name]
    spec = importlib.util.spec_from_file_location(name, path)
    m = importlib.util.module_from_spec(spec)
    sys.modules[name] = m
    spec.loader.exec_module(m)
    return m


def dv_mod():
    return _mod("decision_values", os.path.join(HERE, "decision_values.py"))


def source_of(ref, model_has_text):
    k = ref.get("kind")
    if k == "recording":
        return "recording"
    if k in ("decode", "walk", "vendor_tool"):
        return "firmware"
    if k == "text" or (k == "none" and model_has_text):
        return "text"
    return "identity"


def side_status(v, tag):
    """a value on one side -> known | inferred | own (live / per unit: the unit's own) | unknown | None (not counted: absent)"""
    if v is None or v in ("n/a", "absent"):
        return None
    if v in ("live", "per_unit"):
        return "own"
    if v == "unknown":
        return "unknown"
    return "inferred" if tag == "INFERENCE" else "known"


def worst(a, b):
    if a is None:
        return b
    if b is None:
        return a
    return a if ORDER[a] >= ORDER[b] else b


class Ctx:
    def __init__(self, tree, scratch, absent_ok):
        self.tree, self.absent_ok = tree, absent_ok
        dv = dv_mod()
        self.dv = dv
        self.oud = dv.oud_mod()
        try:
            self.octx = self.oud.Ctx(tree, scratch, 2)
        except self.oud.Broken as e:
            raise dv.Broken(str(e))
        ns = types.SimpleNamespace(tree=tree, oud=self.oud, ctx=self.octx)
        ns.statements = lambda d, r: dv.Run.statements(ns, d, r)
        self.ns = ns
        self.dist = json.load(open(os.path.join(HERE, "oem_upload_distance.json"), encoding="utf-8"))["rows"]

    def runs(self):
        if not hasattr(self, "_runs"):
            self._runs = scan_corpus(self.tree)
        return self._runs

    def facts(self, device):
        dv, oud, ctx = self.dv, self.oud, self.octx
        md = dv.Run.model(self.ns, device)
        mode = md["modes"][0]
        b = md["builds"][mode]
        onu = {"persona": device, "uni_type": md["uni"]}
        bn = oud.one_build(ctx, "ft %s %s" % (device, b[0]), onu, b[4])
        if bn["rc"] != 0 or bn["persona"] != device or bn["mode"] != mode:
            raise dv.Broken("%s %s: the build: rc %d, persona %s, mode %s" % (device, b[0], bn["rc"], bn["persona"], bn["mode"]))
        lay = ctx.layout(device)
        ours = dv.values_of(bn["records"], lay)
        fixed, how = oud.fixed_values(ctx, device, md["ref"])
        fx = oud.fixed_compare(fixed, bn["records"], lay) if fixed is not None else None
        oem = None
        if md["read"]:
            try:
                ref = oud.reference(ctx, device, md["m"], md["src_model"], b, onu)
            except oud.Absent as e:
                raise AbsentRef(str(e))
            if not ref.get("other_mode"):
                oem = dv.values_of(ref["records"], lay)
        ors = md["ors"]
        try:
            marks = dv.evidence_marks(oud, ctx, self.tree, device, md["ref"], mode, lay)
        except (oud.Broken, KeyError, ValueError, IndexError) as e:
            raise dv.Broken("%s: its evidence's upload marks: %s" % (device, e))
        from_ev, conflicts, agree, writers = 0, [], 0, []
        ids = collections.defaultdict(set)
        for c, i in ours:
            ids[c].add(i)
        named = collections.defaultdict(set)
        for (c, a, i, mm) in ors:
            if i is not None and (mm is None or mm == mode):
                named[c].add(i)
        per = {}                               # (class, attr) -> [upload status, get status]
        for c in sorted({x[0] for x in dv.DV}):
            attrs = dv.dv_attrs(c, ors, md["src_model"])
            if c in dv.PROBE_ALWAYS:
                ids[c] |= dv.PROBE_ALWAYS[c]
            for i in dv.picks(c, ids[c], named[c]):
                for a in attrs:
                    st = dv.stated(ors, c, a, i, mode)
                    tag = st["tag"] if st else ""
                    if (c, a) in dv.RULED and not st:
                        per[(c, a)] = [worst(per.get((c, a), [None, None])[0], "own"),
                                       worst(per.get((c, a), [None, None])[1], "own")]
                        continue                    # (identity and live state, the ruling: the unit's own)
                    mk = dv.mark_of(marks, c, i, a)
                    if oem is not None and c != 131:
                        rv = oem.get((c, i))
                        if rv is None or a not in rv:
                            up = None
                        elif st and st["upload"] in ("live", "per_unit"):
                            up = "own"
                        else:
                            up = "known" if rv[a] is not None else "unknown"
                    else:
                        upv, etag, frm, cf = dv.upload_side(st, mk)
                        up = side_status(upv, etag)
                        if frm == "evidence":
                            from_ev += 1
                            agree += 1 if st and st["upload"] not in ("unknown",) else 0
                        if frm == "writer":
                            writers.append("%d.%d@0x%04x" % (c, a, i))
                        if cf:
                            conflicts.append("%d.%d@0x%04x: %s" % (c, a, i, cf))
                    if dv.is_live(c, a):
                        # (a LIVE row, FT3: the unit's own on each side, except a side the original fixes — a statement's hex
                        #  where the reference is not read, or the evidence's fixed byte: then known)
                        up_fixed = (bool(st and dv.HEX.match(st["upload"] or "")) and oem is None) or bool(mk and mk[0] == "fixed")
                        up = (side_status("00", tag if not (mk and mk[0] == "fixed") else "DATA") if up_fixed else "own")
                        gs = side_status(st["get"], tag) if st and dv.HEX.match(st["get"] or "") else "own"
                        cur = per.get((c, a), [None, None])
                        per[(c, a)] = [worst(cur[0], up), worst(cur[1], gs)]
                        continue
                    if (c, a) in dv.TABLE:
                        up = None                   # (a table attribute is never uploaded: its Get side alone)
                    g = st["get"] if st else "unknown"
                    if g == "same":
                        gs = None if up is None else (up if up in ("unknown", "own") else side_status("00", tag if oem is None else
                                                                                               (tag or "DATA")))
                    else:
                        gs = side_status(g, tag)
                    k = (c, a)
                    cur = per.get(k, [None, None])
                    per[k] = [worst(cur[0], up), worst(cur[1], gs)]
        # 262.in_use (upload only)
        if oem is not None:
            u = dv.in_use_of(oem)
            use = "unknown" if u is None else "known"
        else:
            st = dv.stated(ors, 262, dv.IN_USE, None, mode)
            use = side_status(st["upload"] if st else "unknown", st["tag"] if st else "")
        if ids[262]:
            per[(262, dv.IN_USE)] = [use, None]
        cnt = {"upload": collections.Counter(), "get": collections.Counter()}
        for k, (u, g) in per.items():
            if u:
                cnt["upload"][u] += 1
            if g:
                cnt["get"][g] += 1
        unk = sorted(("%d.%s" % k for k, (u, g) in per.items() if (u in ("unknown", "inferred") or g in ("unknown", "inferred"))),
                     key=attr_key)
        # the ORIGINAL list's upload side (what an OLT takes from the upload): the grade's deciding values
        orig = [(k, u) for k, (u, g) in per.items() if k not in dv.GET_READ and u is not None]
        get_rec = sum(1 for (c, a, i, mm), v in ors.items()
                      if str(v.get("src", "")).startswith("recording") and v.get("get") not in (None, "unknown"))
        rows = [(k, v) for k, v in self.dist.items() if k.split(" ")[0] == device]
        own = [v for k, v in rows if len(k.split(" ")) == 2 and k.split(" ")[1].split(":")[0] == md["uni"]]   # (DEVICE BUILD only)
        instances_only = md["ref"]["kind"] == "none"
        dev = json.load(open(os.path.join(self.tree, "omci-utils-ng", "src", "presets", "devices.d", device + ".json"),
                             encoding="utf-8"))
        tdoc = json.load(open(os.path.join(self.tree, dv.OLT_READS_DIR, device + ".json"), encoding="utf-8"))
        lm = (tdoc.get("line") or {}).get("matched")
        runs = self.runs()[0].get(device, [])
        line = "matched" if lm else ("runs" if runs else "none")
        has_text = bool((md["src_model"].get("mib") or {}).get("file")) or isinstance(md["m"].get("mib"), str)
        f = {"source": source_of(md["ref"], has_text), "line": line,
             "known": cnt["upload"]["known"] + cnt["get"]["known"],
             "inferred": cnt["upload"]["inferred"] + cnt["get"]["inferred"],
             "unit_own": cnt["upload"]["own"] + cnt["get"]["own"],
             "unknown": cnt["upload"]["unknown"] + cnt["get"]["unknown"],
             "get": {k: cnt["get"][k] for k in ("known", "inferred", "own", "unknown")},
             "upload": {k: cnt["upload"][k] for k in ("known", "inferred", "own", "unknown")},
             "marks": marks["how"], "from_evidence": from_ev, "statements_agreeing": agree, "conflicts": conflicts,
             "writers": sorted(set(writers), key=lambda x: attr_key(x.split("@")[0])),
             "upload_open": sorted({"%d.%s" % k for k, (u, g) in per.items() if u == "unknown" and k not in dv.GET_READ}, key=attr_key),
             "zero_bytes": bn["zeros"], "unknown_attrs": unk,
             "open_sides": {"%d.%s" % k: [x for x, v in zip(("upload", "get"), uv) if v in ("unknown", "inferred")]
                            for k, uv in per.items() if any(v in ("unknown", "inferred") for v in uv)}, "distance": max(own) if own else 0,
             "instances_only": instances_only, "mode": mode, "port": md["uni"],
             "fixed": fx, "fixed_how": how,
             "upload_unknown": sum(1 for k, u in orig if u == "unknown"), "upload_stated": sum(1 for k, u in orig if u != "unknown"),
             "sides": {"%d.%s" % k: v for k, v in per.items()},
             "get_recorded": get_rec, "runs_sessions": runs, "line_why": line_why(device, runs, line, self.runs()[1])}
        return f


def scan_corpus(tree):
    """`runs`, derived from the filed sessions (port_scoping/tester_logs): ({device: [session]}, {device: why-not}) — a session counts
    where the model was in force CHOSEN BY THE IDENTITY the owner typed (persona.base.by / persona.rule `identity`: the owner typed
    his original ONT's identity, which the model's match list names — INFERENCE: the typed identity is the original's), the line in
    O5 (SUMMARY) and at least one service delivered (service_map.scrubbed.json `delivered: yes`). A model chosen by the owner's NAME
    counts only where a corpus label names the owner's original ONT — none does today. The second map says, per model a session
    named but did not count, which sessions and why; `masked` lists the sessions whose persona name the scrub replaced (they name
    no model, so the corpus cannot tell what they ran)."""
    import glob, re
    root = os.path.join(tree, "port_scoping", "tester_logs")
    rx = re.compile(r'"persona":\{"v":\d+,"model_key":"[0-9a-f]*","name":"([^"]+)".*?"base":\{"by":"([a-z_]+)"')
    rx2 = re.compile(r'"persona":\{"name":"([^"]+)".{0,4000}?"rule":"([a-z_]+)"', re.S)
    out = collections.defaultdict(list)
    seen = collections.defaultdict(list)
    masked = []
    for d in sorted(os.listdir(root)) if os.path.isdir(root) else []:
        p = os.path.join(root, d)
        if not os.path.isdir(p):
            continue
        last = None
        for f in sorted(glob.glob(os.path.join(p, "[0-9][0-9][0-9][0-9].scrubbed.txt"))):
            t = open(f, errors="replace").read()
            for m in list(rx.finditer(t)) + list(rx2.finditer(t)):
                last = (m.group(1), m.group(2))
        if not last:
            continue
        if last[0].startswith("<"):
            masked.append(d)
            continue
        try:
            sm = json.load(open(os.path.join(p, "service_map.scrubbed.json")))
            delivered = sum(1 for x in sm.get("services") or [] if x.get("delivered") == "yes")
        except (OSError, ValueError):
            delivered = 0
        o5 = False
        try:
            o5 = "first tick in O5:" in open(os.path.join(p, "SUMMARY.txt"), errors="replace").read()
        except OSError:
            pass
        why = [w for w, bad in (("chosen by %s, not by the identity" % last[1], last[1] != "identity"),
                                ("never in O5", not o5), ("no service delivered", not delivered)) if bad]
        if why:
            seen[last[0]].append("%s (%s)" % (d, ", ".join(why)))
        else:
            out[last[0]].append(d)
    return dict(out), {"seen": dict(seen), "masked": masked}


def line_why(device, runs, line, scan):
    """one line: why LINE reads `none` (the corpus's own reasons), else null"""
    if line != "none":
        return None
    seen, masked = scan["seen"].get(device, []), scan["masked"]
    s = "no filed session ran it chosen by the identity, in O5, with a service delivered"
    if seen:
        s += "; named by " + "; ".join(seen[:3]) + (" and %d more" % (len(seen) - 3) if len(seen) > 3 else "")
    else:
        s += "; no filed session names it"
    if masked:
        s += "; %d session(s) whose persona name the scrub masked name no model (%s)" % (
            len(masked), ", ".join(masked[:3]) + (", ..." if len(masked) > 3 else ""))
    return s


class AbsentRef(Exception):
    pass


def attr_key(s):
    c, a = s.split(".")
    return (int(c), int(a) if a.isdigit() else 99)


def entry_of(f, asks):
    return {"grade": grade_of(f), "line": f["line"],
            # (W1446 FT2: the filed sessions LINE was read from, and why it reads `none`, both from the corpus scan)
            "line_sessions": f.get("runs_sessions") or [], "line_why": f.get("line_why"), "source": f["source"], "known": f["known"], "inferred": f["inferred"],
            # (W1446 FT3: the unit's own or live — identity, per-unit configuration, run-time state: no model can state it and
            #  the module's own answer is the right one; never an ask)
            "unit_own": f["unit_own"], "unknown": f["unknown"], "zero_bytes": f["zero_bytes"], "unknown_attrs": f["unknown_attrs"][:UNKNOWN_ATTRS_MAX],
            "asks": asks,
            # (W1446 FT, the coordinator's addition: the upload bytes the ORIGINAL's firmware fixes by its evidence's own marks, and
            #  how many ours sends equal / otherwise — null where the family's evidence marks none; a DIFFERS lowers no grade)
            "fixed_bytes": f["fixed"]["fixed"] if f.get("fixed") else None,
            "fixed_equal": f["fixed"]["equal"] if f.get("fixed") else None,
            "fixed_differs": f["fixed"]["differs"] if f.get("fixed") else None,
            "fixed_differs_attrs": sorted({x.split("@")[0] for x in f["fixed"]["differs_at"]}, key=attr_key)[:UNKNOWN_ATTRS_MAX]
            if f.get("fixed") else []}


def ask_settles(ask, f):
    """the device's open class.attributes the ask reads: its classes (`covers`), on its sides (`sides`: the PT Inovação log carries
    the Get answers, never the upload — W1442 HT §10.1)"""
    cov, sides = ask["covers"], ask.get("sides") or ["upload", "get"]
    op = f.get("open_sides") or {a: ["upload", "get"] for a in f["unknown_attrs"]}
    return [a for a in f["unknown_attrs"] if (cov is None or int(a.split(".")[0]) in cov) and set(op.get(a, [])) & set(sides)]


def choose_asks(facts):
    """{device: [ask id]} (≤ ASKS_MAX, the most of ITS values first) and {ask id: I1 ask} (settles = the union over its devices)"""
    per, table = {}, {}
    for d, f in facts.items():
        cand = []
        for aid, ask in ASKS.items():
            if d not in ask["devices"]:
                continue
            s = ask_settles(ask, f)
            if s:
                cand.append((-len(s), aid, s))
        cand.sort()
        per[d] = [aid for _n, aid, _s in cand[:ASKS_MAX]]
    for aid, ask in ASKS.items():
        users = [d for d, a in per.items() if aid in a]
        if not users:
            continue
        sett = sorted({x for d in users for x in ask_settles(ask, facts[d])},
                      key=attr_key)
        table[aid] = {"where": ask["where"], "family": ask["family"], "cmds": ask["cmds"], "doc": ask["doc"], "settles": sett,
                      # (W1446 FT2: its output carries the unit's serial or a credential — handed over as a FILE on the module's
                      #  page, scrubbed if it parses as OMCI, SEALED otherwise, never pasted into an issue)
                      "private": bool(ask.get("private"))}
    return per, table


def document(facts):
    per, table = choose_asks(facts)
    return {"format": 1,
            "about": "W1446 part FT: generated by omci-utils-ng/tools/corpus/fidelity.py --all --write (never by hand): per shipped "
                     "device the grade by evidence (3 measured on the real ONT and matched on a line · 2 a recording of the real "
                     "upload, or a firmware decode stating every upload-side value an OLT decides on · 1 partly known), its line (with "
                     "the filed sessions it was read from, or why it reads none), source, the "
                     "decision values known / inferred / unknown (both sides), the upload bytes sent as zero, the class.attributes "
                     "unknown or inferred, and at most three asks.",
            "devices": {d: entry_of(f, per[d]) for d, f in sorted(facts.items())},
            "asks": dict(sorted(table.items()))}


# ---------------------------------------------------------------------------------------------------------------- selftest
def selftest():
    fails = []

    def check(what, got, want):
        print("%s %s" % ("ok  " if got == want else "FAIL", what))
        if got != want:
            fails.append("%s: %r, expected %r" % (what, got, want))
    base = {"source": "firmware", "line": "none", "known": 60, "inferred": 10, "unknown": 5,
            "get": {"known": 30, "inferred": 5, "unknown": 5}, "distance": 0, "instances_only": False,
            "upload_unknown": 0, "upload_stated": 40, "get_recorded": 0}

    def g(**kw):
        f = json.loads(json.dumps(base))
        for k, v in kw.items():
            f[k] = v
        return grade_of(f)
    check("step 2: a firmware decode within the bound stating every UPLOAD-side deciding value is 2 (Get values unknown)", g(), 2)
    check("step 1: the same decode with ONE upload-side deciding value unknown is 1", g(upload_unknown=1), 1)
    check("trap — the values OLTs read by a Get never change the grade: 500 Get values unknown, still 2",
          g(unknown=500, get={"known": 0, "inferred": 0, "unknown": 500}), 2)
    check("trap — coverage never raises: 500 known and one upload-side value unknown is 1", g(known=500, upload_unknown=1), 1)
    check("trap — a decode never reaches 3, even matched on a line with Get answers recorded", g(line="matched", get_recorded=9), 2)
    check("step 3: a recording of the upload AND of Get answers, matched on a line, is 3",
          g(source="recording", line="matched", get_recorded=1), 3)
    check("step 3 needs the line: the same recording, a line that only runs it, is 2",
          g(source="recording", line="runs", get_recorded=1), 2)
    check("step 3 needs the Get answers: a recording of the upload alone, matched, is 2",
          g(source="recording", line="matched", get_recorded=0), 2)
    check("step 2: a recording of the real upload is 2 whatever is unknown", g(source="recording", upload_unknown=9), 2)
    check("trap — a decode's record list past the bound is 1", g(distance=SMALL + 1), 1)
    check("the bound itself is within", g(distance=SMALL), 2)
    check("trap — instances only is 1", g(instances_only=True), 1)
    check("trap — identity only is 1 even with nothing unknown", g(source="identity"), 1)
    check("trap — a decode that states no upload-side value is 1, never 2", g(upload_stated=0), 1)
    check("the ONT's own MIB text with its binary, stating every upload-side value, is 2", g(source="text"), 2)
    check("source: a vendor tool (the OEM's daemon run offline) is firmware, never a recording",
          source_of({"kind": "vendor_tool"}, False), "firmware")
    check("source: kind none beside a model text is text, without one identity",
          (source_of({"kind": "none"}, True), source_of({"kind": "none"}, False)), ("text", "identity"))
    check("a statement's side: DATA known, INFERENCE inferred, unknown; live / per_unit the unit's own (FT3), absent not counted",
          (side_status("01", "DATA"), side_status("01", "INFERENCE"), side_status("unknown", ""), side_status("live", "DATA"),
           side_status("per_unit", ""), side_status("absent", "")),
          ("known", "inferred", "unknown", "own", "own", None))
    check("FT3: the unit's own is no gap: an instance known beside it decides, an inferred or unknown one too",
          (worst("own", "inferred"), worst("known", "own"), worst("own", "unknown"), worst("own", "own")),
          ("inferred", "known", "unknown", "own"))
    check("the worst instance decides a class.attribute", worst(worst("known", "inferred"), "known"), "inferred")
    facts = {"a": dict(base, unknown_attrs=["257.13", "277.6", "11.8"],
                       open_sides={"257.13": ["upload", "get"], "277.6": ["get"], "11.8": ["upload"]}),
             "b": dict(base, unknown_attrs=[])}
    saved = dict(ASKS)
    try:
        ASKS.clear()
        ASKS.update({"x": {"where": "original", "private": True, "family": "f", "cmds": ["c"], "doc": "x", "covers": [277], "devices": ["a", "b"]},
                     "y": {"where": "original", "private": True, "family": "f", "cmds": ["c"], "doc": "y", "covers": None, "devices": ["a"]}})
        per, table = choose_asks(facts)
        check("asks: the one that settles the most of the device's values first; none for a device with nothing unknown",
              (per["a"], per["b"]), (["y", "x"], []))
        check("asks: settles = the covered unknown attributes of the devices that carry it", table["x"]["settles"], ["277.6"])
        ASKS["y"]["sides"] = ["get"]
        per, table = choose_asks(facts)
        check("asks: a Get-only source (a log of answers) settles only the open Get sides", table["y"]["settles"],
              ["257.13", "277.6"])
    finally:
        ASKS.clear()
        ASKS.update(saved)
    check("every ask has where / family / cmds / doc and names shipped-device-looking names",
          all(set(a) >= {"where", "family", "cmds", "doc", "covers", "devices"} and a["where"] in ("original", "module")
              and a["cmds"] for a in ASKS.values()), True)
    print("selftest: %s" % ("PASS" if not fails else "FAIL (%d)" % len(fails)))
    return 0 if not fails else 1


# ---------------------------------------------------------------------------------------------------------------- main
def line_of(d, e, f):
    fx = "fixed %s / equal %s / DIFFERS %s%s" % (e["fixed_bytes"], e["fixed_equal"], e["fixed_differs"],
                                                (" (" + ", ".join(e["fixed_differs_attrs"]) + ")") if e.get("fixed_differs_attrs")
                                                else "") if e.get("fixed_bytes") is not None else "fixed -"
    ev = ""
    if f and f.get("marks"):
        ev = " · evidence: %d upload sides read (%d statement(s) agreeing)%s%s" % (
            f["from_evidence"], f["statements_agreeing"],
            (", a writer over it: " + ", ".join(f["writers"])) if f.get("writers") else "",
            (", CONFLICT " + "; ".join(f["conflicts"][:4]) + (" …" if len(f["conflicts"]) > 4 else "")) if f["conflicts"] else "")
    return ("%-24s %d  %-7s %-9s known %3d · inferred %3d · own %3d · unknown %3d · zero bytes %5d · distance %s%s · %s · asks %s%s"
            % (d, e["grade"], e["line"], e["source"], e["known"], e["inferred"], e["unit_own"], e["unknown"], e["zero_bytes"],
               f["distance"] if f else "-", " (instances)" if f and f["instances_only"] else "", fx, ", ".join(e["asks"]) or "-", ev))


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0], formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("device", nargs="?")
    ap.add_argument("--all", action="store_true")
    ap.add_argument("--check", action="store_true")
    ap.add_argument("--write", action="store_true")
    ap.add_argument("--json")
    ap.add_argument("--absent-ok", action="store_true")
    ap.add_argument("--tree", default=TREE)
    ap.add_argument("--selftest", action="store_true")
    try:
        a = ap.parse_args(argv)
    except SystemExit as e:
        return 3 if e.code else 0
    if a.selftest:
        return selftest()
    modes = [bool(a.device), a.all, a.check]
    if sum(modes) != 1 or (a.write and not a.all):
        print("fidelity: one DEVICE, --all or --check (--write with --all)", file=sys.stderr)
        return 3
    tree = os.path.abspath(a.tree)
    outp = os.path.join(tree, "omci-utils-ng", "tools", "corpus", OUT)
    try:
        stored = json.load(open(outp, encoding="utf-8"))
    except (OSError, ValueError):
        stored = None
    scratch = tempfile.mkdtemp(prefix="ft.", dir=os.environ.get("TMPDIR"))
    facts, carried = {}, []
    dv = dv_mod()
    try:
        ctx = Ctx(tree, scratch, a.absent_ok)
        names = ctx.oud.shipped(ctx.octx)
        devices = [a.device] if a.device else names
        if a.device and a.device not in names:
            raise dv.Broken("%s is no shipped device" % a.device)
        for d in devices:
            try:
                facts[d] = ctx.facts(d)
            except AbsentRef as e:
                if not a.absent_ok:
                    raise dv.Broken(str(e))
                carried.append(d)
    except dv.Broken as e:
        print("fidelity: BROKEN PROBE — %s" % e)
        return 2
    finally:
        shutil.rmtree(scratch, ignore_errors=True)
    if carried:
        if not stored or any(d not in stored.get("devices", {}) for d in carried):
            print("fidelity: BROKEN PROBE — %s: the reference is absent here and fidelity.json holds no entry to carry" %
                  ", ".join(carried))
            return 2
    if a.device:
        doc = document(facts)
        e = doc["devices"][a.device]
        print(line_of(a.device, e, facts[a.device]))
        print("  unknown or inferred: %s" % (", ".join(e["unknown_attrs"]) or "none"))
        for aid in e["asks"]:
            print("  ask %s (%s): %s" % (aid, doc["asks"][aid]["where"], " ; ".join(doc["asks"][aid]["cmds"])))
        if a.json:
            json.dump({"entry": e, "facts": facts[a.device]}, open(a.json, "w"), indent=1)
        return 0
    doc = document(facts)
    for d in carried:   # (a private reference absent here: its stored entry stands, asks recomputed with its stored attributes)
        doc["devices"][d] = stored["devices"][d]
    for d in sorted(doc["devices"]):
        print(line_of(d, doc["devices"][d], facts.get(d)) + ("  [carried: reference absent]" if d in carried else ""))
    for d in sorted(facts):
        if not facts[d].get("fixed"):
            print("fixed bytes not marked: %s — %s" % (d, facts[d].get("fixed_how")))
    for aid, ask in doc["asks"].items():
        print("ask %s · %s · %s · settles %d: %s" % (aid, ask["where"], ask["family"], len(ask["settles"]),
                                                   ", ".join(ask["settles"])))
    if a.json:
        json.dump({"document": doc, "facts": facts}, open(a.json, "w"), indent=1)
    if a.write:
        with open(outp + ".tmp", "w", encoding="utf-8") as fh:
            json.dump(doc, fh, indent=1, ensure_ascii=False)
            fh.write("\n")
        os.replace(outp + ".tmp", outp)
        print("fidelity: %d devices written to %s" % (len(doc["devices"]), outp))
        return 0
    if stored is None:
        print("fidelity: no %s to compare with (write it with --all --write)" % OUT)
        return 1 if a.check else 0
    bad = []
    for d in sorted(set(doc["devices"]) | set(stored.get("devices", {}))):
        new, old = doc["devices"].get(d), stored.get("devices", {}).get(d)
        if new == old:
            continue
        if new and old and {k: v for k, v in new.items() if k != "grade"} == {k: v for k, v in old.items() if k != "grade"}:
            bad.append("%s: the grade changed (%s -> %s) while its data did not — the RULE changed" % (d, old["grade"],
                                                                                                  new["grade"]))
        else:
            bad.append("%s: its data moved (stored %s, now %s) — rewrite with --all --write" % (
                d, json.dumps(old, ensure_ascii=False)[:160] if old else None, json.dumps(new, ensure_ascii=False)[:160]))
    if doc["asks"] != stored.get("asks"):
        bad.append("the asks table differs from the stored one — rewrite with --all --write")
    for b in bad:
        print("fidelity: " + b)
    print("fidelity: %s (%d devices)" % ("HOLDS" if not bad else "DIFFERS", len(doc["devices"])))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
