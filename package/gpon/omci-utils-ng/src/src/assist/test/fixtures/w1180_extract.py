#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""w1180_extract.py — writes fixtures/w1180_anime4000_isp.json (TASKS #754, W1180) from anime4000's SCRUBBED r679 report on his
ISP line (port_scoping/tester_logs/2026-11-08_r679_anime4000_isp, tester_report.py's output; no identity value survives the
scrub): the documents assist_test.py's W1180 scenarios diagnose — an OLT that provisions BOTH UNI kinds, the module on the VEIP
layout.

What the unit's OWN documents say (tick 0600, the newest slow tick — DATA, copied, never retyped):
  `service_map`  omcid's Service Map (r679's omcid): the VEIP set bp:0xe102 / 0xe103 / 0xe104 (VLANs 500 / 400 / 209) delivered,
                 the Ethernet-UNI-1 set bp:0x1102 (VLAN 500, GEM 263) / 0x1103 (VLAN 209, GEM 284) / 0x110b absent_uni, no;
  `persona`      omcid.json persona (the default policy's record: ME 171 0x0101-0x0104 Creates stored, result 3; its answer
                 rule as the row the assistant reads, w1071_extract.answer_rule_cells);
  `mib`, `last_errors`  omci_stats.json (times made relative to its newest MIB reset, as w1071_extract.py does);
  `trace`        run-omci_trace (the TEXT recording, deduplicated by record number), its newest 300 records (diagnose.uc
                 TRACE_LAST) reduced as w1071_extract.py reduces them: every downstream request, the upstream answers that
                 failed or answer a Create of ME 47 / 171, the attributes of the downstream Creates of ME 47 / 171 only;
  `gpon`         the report's uci gpon.onu options the assistant reads (BUILD).
The ONE value this file derives: each placed-nowhere unicast service's `traffic` — what W1180's omcid writes there (STATUS_SCHEMA
§39) — from the same tick's `per-GEM traffic (gpegtcg <i>)` section joined to `/proc/driver/onu/gpe_gem_port` (port id -> index):
its GEM ports' rx_frames / tx_frames are totals since the driver loaded, so 0 there is 0 since any first read (`not_seen`,
arrived 0, sent 0); a non-zero total would be written `seen`. since_s / checked_s: the map's compile second (its `updated_s`) and
the tick's uptime, relative to the MIB reset like every other time here.

usage: w1180_extract.py [--logs DIR]     (re-run only when the report changes; the fixture is committed)
"""
import argparse
import json
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from w1071_extract import answer_rule_cells     # noqa: E402  (the answer rule's row, one translation for both extractors)

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.path.abspath(os.path.join(HERE, "../../../../.."))
LOGS = os.path.join(TOP, "port_scoping/tester_logs")
SESSION = "2026-11-08_r679_anime4000_isp"
TICK = "0600.scrubbed.txt"
TRACE_LAST = 300
UNI_CREATE = (47, 171)
GPON_KEYS = ("uni_type", "veip_layout", "pon_slot")
ACTIONS = {"Create": 4, "Delete": 6, "Set": 8, "Get": 9, "Get all alarms": 11, "Get all alarms next": 12, "MIB upload": 13,
           "MIB upload next": 14, "MIB reset": 15, "Alarm": 16, "Attribute value change": 17, "Test": 18,
           "Synchronize time": 24, "Reboot": 25, "Get next": 26, "Test result": 27, "Set table": 29}
LINE = re.compile(r"^#(\d+) t=(\d+)s (up|down) \S+ tci=0x([0-9a-f]+) (.+?) (?:request|response|notification)\s*class (\d+)"
                  r"(?: \([^)]*\))? inst 0x([0-9a-f]+)(?: mask 0x[0-9a-f]+)?(?: result (\d+))?")
ATTR = re.compile(r"^\s+attr (\d+) .*? = (\S+)\s*$")
GEMTCG = re.compile(r"^gem idx=(\d+) port_id=(\d+) rx_bytes=\d+ tx_bytes=\d+ rx_frames=(\d+) tx_frames=(\d+) errorcode=(-?\d+)")


def section(text, name):
    m = re.search(r"^===== omci-ng %s \(tool [^\n]*=====\n(\{.*)$" % re.escape(name), text, re.M)
    return json.loads(m.group(1)) if m else None


def num(v):
    try:
        return int(v, 16) if v.startswith("0x") else int(v)
    except ValueError:
        return None


def trace_records(path):
    """the TEXT recording -> omci_trace --json-like records (seq, clock_s, dir, tci, type, class, inst, result, attrs)"""
    recs, cur = {}, None
    for l in open(path, encoding="utf-8"):
        m = LINE.match(l)
        if m:
            seq, t, d, tci, what, cls, inst, res = m.groups()
            ty = ACTIONS.get(what.strip())
            cur = None
            if ty is None:
                continue
            cur = {"seq": int(seq), "clock_s": int(t), "dir": d, "tci": int(tci, 16), "type": ty, "class": int(cls),
                   "inst": int(inst, 16), "result": int(res) if res is not None else None, "attrs": []}
            recs[cur["seq"]] = cur
            continue
        a = ATTR.match(l) if cur else None
        if a and cur["dir"] == "down" and cur["type"] == 4 and cur["class"] in UNI_CREATE:
            v = num(a.group(2))
            if v is not None:
                cur["attrs"].append({"index": int(a.group(1)), "value": v})
        elif not l.startswith(" "):
            cur = None if not l.strip() else cur
    return [recs[k] for k in sorted(recs)]


def keep(r):
    if r["dir"] == "down":
        return True
    res = r.get("result")
    return (r["type"] == 4 and r["class"] in UNI_CREATE) or (isinstance(res, int) and res not in (0, 6))


def reduce(r, t0):
    o = {k: r[k] for k in ("seq", "dir", "tci", "type", "class", "inst", "result")}
    o["clock_s"] = r["clock_s"] - t0
    if r["dir"] == "down" and r["type"] == 4 and r["class"] in UNI_CREATE:
        o["attrs"] = r["attrs"]
    return o


def gem_frames(text):
    """the tick's gpegtcg section: port id -> (rx_frames, tx_frames) for the reads that answered errorcode 0"""
    out = {}
    m = re.search(r"^===== per-GEM traffic \(gpegtcg <i>\) =====\n(.*?)^=====", text, re.M | re.S)
    for l in (m.group(1).splitlines() if m else []):
        g = GEMTCG.match(l)
        if g and int(g.group(5)) == 0:
            out[int(g.group(2))] = (int(g.group(3)), int(g.group(4)))
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--logs", default=LOGS)
    a = ap.parse_args()
    d = os.path.join(a.logs, SESSION)
    text = open(os.path.join(d, TICK), encoding="utf-8").read()
    up = float(re.search(r"^# pon_watch snapshot \S+ tick=\d+ uptime=([0-9.]+)", text, re.M).group(1))
    sm_doc = section(text, "service_map.json")
    om = section(text, "omcid.json")["omcid"]
    st = section(text, "omci_stats.json")["omci_stats"]
    t0 = st["mib"]["last_reset_s"]
    sm = {k: v for k, v in sm_doc.items() if k not in ("pid", "compiled_ms", "mib_gen", "updated_s")}
    frames = gem_frames(text)
    derived = []
    for s in sm["services"]:
        if s.get("role") != "unicast" or s.get("absent_uni") is not True or s.get("delivered") != "no" or not s.get("gems"):
            continue
        got = [frames.get(g) for g in s["gems"]]
        if any(x is None for x in got):
            tr = {"state": "unknown", "reason": "read_failed", "forwarded": None, "arrived": None, "sent": None,
                  "since_s": None, "checked_s": None, "channels": None}
        else:
            rx, tx = sum(x[0] for x in got), sum(x[1] for x in got)
            tr = {"state": "seen" if rx or tx else "not_seen", "reason": None, "forwarded": None, "arrived": rx, "sent": tx,
                  "since_s": sm_doc["updated_s"] - t0, "checked_s": int(up) - t0, "channels": None}
        s["traffic"] = tr
        derived.append({"service": s["id"], "gems": s["gems"], "frames": got})
    allrecs = trace_records(os.path.join(d, "run-omci_trace.scrubbed.txt"))
    trace = [reduce(r, t0) for r in allrecs[-TRACE_LAST:] if keep(r)]
    per = om["persona"]
    persona = {k: per[k] for k in ("accepted_unapplied", "ignored", "label", "name", "not_applied", "not_delivered", "oem")}
    persona["cells"] = answer_rule_cells(per)
    persona["accepted"] = [dict(x, last_s=x["last_s"] - t0) for x in per["accepted"]]
    gpon = {}
    for l in open(os.path.join(d, "BUILD.scrubbed.txt"), encoding="utf-8"):
        m = re.match(r"^gpon\.onu\.(\w+)='([^']*)'$", l.strip())
        if m and m.group(1) in GPON_KEYS:
            gpon[m.group(1)] = m.group(2)
    fx = {"source": {"session": SESSION, "tick": TICK, "ring_records": len(allrecs[-TRACE_LAST:]),
                     "clock": "relative to omcid's newest MIB reset (omci_stats.json mib.last_reset_s)",
                     "traffic_derived": derived,
                     "note": "the unit's own documents (r679 omcid); `traffic` of the placed-nowhere services derived from the "
                             "same tick's gpegtcg totals (W1180's omcid's member)"},
          "gpon": gpon,
          "mib": {"resets": st["mib"]["resets"], "uploads": st["mib"]["uploads"],
                  "last_upload_s": st["mib"]["last_upload_s"] - t0},
          "last_errors": [dict(e, clock_s=e["clock_s"] - t0) for e in st.get("last_errors") or []],
          "persona": persona, "service_map": sm, "trace": trace}
    out = os.path.join(HERE, "w1180_anime4000_isp.json")
    with open(out, "w", encoding="utf-8") as f:
        json.dump(fx, f, indent=1, sort_keys=True)
        f.write("\n")
    print("w1180_extract: %s (%d trace records, %d placed-nowhere services: %s)" % (
        out, len(trace), len(derived), ", ".join("%s %s" % (x["service"], x["frames"]) for x in derived)))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
