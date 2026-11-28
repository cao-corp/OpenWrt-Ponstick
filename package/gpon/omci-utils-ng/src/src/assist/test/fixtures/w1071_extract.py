#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""w1071_extract.py — writes fixtures/w1071_<name>.json from a CORPUS RUN of OUR omcid under the default policy (TASKS #689, W1066):
the end state the assistant reads on the unit when no persona is selected — omcid's own record of the requests it answered done
and only stored (omcid.json `persona`, STATUS_SCHEMA §24), its Service Map, and its OMCI recording (the ring omci_trace reads) —
for assist_test.py's W1071 scenarios (a stored request counts as refused for the self-repair findings).

The run: tools/corpus/corpus_run.py run --image head on a tree that has persona.accepted[].last_s (W1071), one tester session
(port_scoping/tester_logs/<session>, scrubbed by tester_report.py; the OLT-G vendor id put back from corpus_labels.json), its
`gpon.onu.*` as the report had it or edited in a copy of the report (--corpus): what OUR omcid answers that OLT's recorded frames.

Per case: `persona` (`cells` — the answer rule's row `unsupported`, answer_rule_cells —, accepted_unapplied, accepted[] —
last_s made relative to omcid's newest MIB reset), `service_map`
(omcid's document, its volatile header dropped), `mib` (omci_stats.json mib: resets, uploads — times relative likewise),
`last_errors` (omci_stats.json, relative), `trace` (the newest 300 records — the assistant's TRACE_LAST — reduced to what
diagnose.uc trace_norm reads: every downstream request, the upstream answers that failed or answer a Create of ME 47 / 171; the
attributes of the downstream Creates of ME 47 / 171 and Sets of ME 171 / 262 only; clock_s relative), `gpon` (the options the
case ran with that the assistant reads), `source`.

usage: w1071_extract.py --run DIR --session S --name NAME [--uni-type pptp|veip] [--veip-layout L] [--pon-slot N]
                        [--omci-trace MIPS_OMCI_TRACE]
       (re-run only when the corpus run is redone; the fixtures are committed. The ring is decoded by OUR omci_trace --json under
       qemu-mips-static -cpu 34Kf)
"""
import argparse
import json
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
NG = os.path.abspath(os.path.join(HERE, "../../../.."))
TRACE_LAST = 300                 # diagnose.uc TRACE_LAST: the records the assistant reads on the unit
UNI_CREATE = (47, 171)


# W1334 §5.6 (part R2a): the assistant reads the answer rule from its row, persona.cells[id=unsupported].in_force.value
# (default · refuse · success). A recorded document of an image before r684 states it as `accept` (default · strict ·
# promiscuous: omcid_profile.c ACC_W, the same rule) — written here as the row, so a fixture holds the form the assistant reads
ACCEPT_AS_RULE = {"default": "default", "strict": "refuse", "promiscuous": "success"}


def answer_rule_cells(per):
    """the persona's `cells` the assistant reads of the answer rule: its own row `unsupported` (a document of r684 on), else the
    row of an older document's `accept`"""
    for c in per.get("cells") or []:
        if c.get("id") == "unsupported":
            return [c]
    return [{"id": "unsupported", "in_force": {"class": "diagnostic", "value": ACCEPT_AS_RULE[per["accept"]], "hex": None,
                                               "from": "module" if per.get("name") is None else "model"}}]


def keep(r):
    """trace_norm's selection (diagnose.uc): every downstream request; an upstream answer that failed or answers a UNI Create"""
    if r["dir"] == "down":
        return True
    res = r.get("result")
    return (r["type"] == 4 and r["class"] in UNI_CREATE) or (isinstance(res, int) and res not in (0, 6))


def reduce(r, t0):
    o = {"seq": r["seq"], "clock_s": r["clock_s"] - t0, "dir": r["dir"], "tci": r.get("tci"), "type": r["type"],
         "class": r["class"], "inst": r["inst"], "result": r.get("result")}
    if r["dir"] == "down" and r["type"] == 9:
        o["mask"] = r.get("mask")
    if r["dir"] == "down" and ((r["type"] == 4 and r["class"] in UNI_CREATE) or (r["type"] == 8 and r["class"] in (171, 262))):
        o["attrs"] = [{"index": a["index"], "value": a.get("value"), "raw": a.get("raw")} for a in r.get("attrs") or []
                      if isinstance(a, dict) and isinstance(a.get("index"), int)]
    return o


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--run", required=True, help="corpus_run.py's --out (it holds work/<session>/)")
    ap.add_argument("--session", required=True)
    ap.add_argument("--name", required=True)
    ap.add_argument("--uni-type", default="veip")
    ap.add_argument("--veip-layout", default=None)
    ap.add_argument("--pon-slot", default=None)
    ap.add_argument("--omci-trace", default=os.path.join(NG, "build/mips/omci_trace"))
    a = ap.parse_args()
    box = os.path.join(a.run, "work", a.session, "ours", "var/run/omci-ng")
    om = json.load(open(os.path.join(box, "omcid.json")))["omcid"]
    st = json.load(open(os.path.join(box, "omci_stats.json")))["omci_stats"]
    sm = json.load(open(os.path.join(box, "service_map.json")))
    t0 = st["mib"]["last_reset_s"]
    p = subprocess.run(["qemu-mips-static", "-cpu", "34Kf", a.omci_trace, "--json", "--last", str(TRACE_LAST), "--file",
                        os.path.join(box, "omci.log")], capture_output=True, timeout=120)
    if p.returncode != 0:
        print("w1071_extract: omci_trace rc %d: %s" % (p.returncode, p.stderr.decode(errors="replace")[:300]), file=sys.stderr)
        return 2
    tr = json.loads(p.stdout)
    per = om["persona"]
    acc = [dict(x, last_s=x["last_s"] - t0) for x in per["accepted"]]
    fx = {"source": {"session": a.session, "run": "tools/corpus/corpus_run.py run --image head (OUR omcid, the default policy)",
                     "uni_type": a.uni_type, "veip_layout": a.veip_layout, "pon_slot": a.pon_slot, "ring_records": len(tr["records"]),
                     "clock": "relative to omcid's newest MIB reset (omci_stats.json mib.last_reset_s)"},
          "gpon": {k: v for k, v in (("uni_type", a.uni_type), ("veip_layout", a.veip_layout), ("pon_slot", a.pon_slot))
                   if v is not None},
          "persona": {"name": per["name"], "label": per["label"], "oem": per["oem"], "not_applied": per["not_applied"],
                      "cells": answer_rule_cells(per), "ignored": per["ignored"], "not_delivered": per["not_delivered"],
                      "accepted_unapplied": per["accepted_unapplied"], "accepted": acc},
          "mib": {"resets": st["mib"]["resets"], "uploads": st["mib"]["uploads"],
                  "last_upload_s": st["mib"]["last_upload_s"] - t0},
          "last_errors": [dict(e, clock_s=e["clock_s"] - t0) for e in st.get("last_errors") or []],
          "service_map": {k: v for k, v in sm.items() if k not in ("pid", "updated_s", "compiled_ms", "mib_gen")},
          "trace": [reduce(r, t0) for r in tr["records"] if keep(r)]}
    out = os.path.join(HERE, "w1071_%s.json" % a.name)
    json.dump(fx, open(out, "w"), indent=1, sort_keys=True)
    open(out, "a").write("\n")
    print("w1071_extract: %s (%d records, %d stored requests)" % (out, len(fx["trace"]), len(acc)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
