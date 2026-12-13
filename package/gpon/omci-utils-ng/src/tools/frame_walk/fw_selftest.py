#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""fw_selftest — the frame walk's mutation selftest: every mutant must CHANGE the verdict it targets (and the unmutated fixture
must show the opposite — the positive control), every broken input must exit 2, a failed --expect must exit 1, and the base
fixtures must reproduce the walks' recorded verdicts. Exit 0 all held · 1 a check failed.

Fixtures (`fixtures/*.state.json`) are five real read-backs (tester_logs, scrubbed) frozen as frame_walk-state/1 documents, and
(W1334 part K) three corpus_identity end states of anime4000's two-point plan (corpus_gate.walk_state of the replays), and
(W1451 QQ3) two corpus_run end states with the owner's outer tag in force (kytech r682, thaad r674), and (W1451 R5) one with
the router's VLAN carried inside the operator's (a Huawei line of 2026-12-07, tvlan 100:1001.100).
"""
import copy
import json
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import fw_input  # noqa: E402
import frame_walk  # noqa: E402

FAILS = []
N = [0]


def ok(cond, what):
    N[0] += 1
    print("%s  %s" % ("PASS" if cond else "FAIL", what))
    if not cond:
        FAILS.append(what)


def fx(name):
    return fw_input.normalise(fw_input.load(os.path.join(HERE, "fixtures", name + ".state.json")))


def cls(res, dirn, src, frame, da="bc"):
    return [c for c in res["classes"] if c["dir"] == dirn and c["src"] == src and c["frame"] == frame and c["da"] == da]


def gems_up(res, lan, frame):
    out = set()
    for c in cls(res, "up", "lan %d" % lan, frame):
        out |= {d["gem"] for d in c["dests"] if d["to"] == "gem"}
    return out


def lan_down(res, gem, frame):
    out = set()
    for c in cls(res, "down", "gem %d" % gem, frame):
        out |= {"%d:%s" % (d["lan"], frame_walk.tags_desc(d["tags"])) for d in c["dests"] if d["to"] == "lan"}
    return out


def fids(res):
    return {f["id"] for f in res["findings"]}


def rc_of(args):
    p = subprocess.run([sys.executable, os.path.join(HERE, "frame_walk.py")] + args, stdout=subprocess.DEVNULL,
                       stderr=subprocess.DEVNULL)
    return p.returncode


def tmpjson(obj):
    f = tempfile.NamedTemporaryFile("w", suffix=".json", delete=False)
    json.dump(obj, f)
    f.close()
    return f.name


def main():
    # ---------------------------------------------------------------- base fixtures: the walks' recorded verdicts
    meo = fx("meo_r660_4320")
    r = frame_walk.run(meo)
    ok(gems_up(r, 0, "vid 10") >= {315, 319} and gems_up(r, 0, "vid 12") >= {315, 319},
       "MEO base: upstream VID 10 and VID 12 each reach GEM 315 AND GEM 319")
    ok(lan_down(r, 319, "vid 724") == {"0:10"} and lan_down(r, 315, "vid 724") == {"0:10"},
       "MEO base: downstream 724 -> LAN VID 10 from both GEM 315 and GEM 319 (first match)")
    ok({"DUP_UPSTREAM", "UNREACHABLE_RULE", "NO_RETURN_PATH"} <= fids(r), "MEO base: DUP_UPSTREAM + UNREACHABLE_RULE + NO_RETURN_PATH")
    ani = fx("anime4000_r660_0300")
    ra = frame_walk.run(ani)
    ok(gems_up(ra, 0, "vid 400") == {283} and gems_up(ra, 0, "vid 500") == {264}, "anime4000 base: 400 -> GEM 283 only, 500 -> GEM 264 only")
    ok("DUP_UPSTREAM" not in fids(ra), "anime4000 base: no duplicate upstream")
    dan = fx("daniil_r660_0264")
    rd = frame_walk.run(dan)
    ok(gems_up(rd, 0, "untagged") == {540} and lan_down(rd, 540, "vid 2007") == {"0:untagged"},
       "Daniil base: untagged <-> GEM 540 VID 2007")
    wk = fx("wacke_r653_0300")
    rw = frame_walk.run(wk)
    ok(gems_up(rw, 0, "vid 6") == {261} and "4:untagged" in lan_down(rw, 261, "vid 4015"),
       "Wacke base: 6 -> GEM 261 (47); DS 4015 -> LAN 4 untagged")

    # ---------------------------------------------------------------- W1334 parts K1 / K2: one router port, ONE bridge
    # (anime4000's two-point plan replayed with the identity only: UNI-1's bridge 0 — GEMs 263 / 284 —, the VEIP's bridge 4 —
    # GEMs 264 / 283 / 285 —, the broadcast GEM 2046 in both)
    tk = fx("anime4000_r677_twopoint_k")
    rk = frame_walk.run(tk)
    ok(gems_up(rk, 0, "vid 500") == {264} and gems_up(rk, 0, "vid 400") == {283} and gems_up(rk, 0, "vid 209") == {285},
       "two points K (11-06): the VEIP's three services up, one GEM each (500 -> 264, 400 -> 283, 209 -> 285)")
    ok(lan_down(rk, 264, "vid 500") == {"0:500"} and lan_down(rk, 283, "vid 400") == {"0:400"} and
       lan_down(rk, 285, "vid 209") == {"0:209"}, "two points K (11-06): ... and down to LAN 0 as sent")
    ok("DUP_UPSTREAM" not in fids(rk), "two points K (11-06): no duplicate upstream")
    ok(not lan_down(rk, 263, "vid 500") and not lan_down(rk, 284, "vid 209"),
       "two points K (11-06): UNI-1's GEMs 263 / 284 reach no LAN downstream (its bridge is not the router's)")
    tb = fx("anime4000_r677_twopoint_base")
    rb = frame_walk.run(tb)
    ok(not gems_up(rb, 0, "vid 400") and gems_up(rb, 0, "vid 500") == {263},
       "two points base (11-06, the old fallback to UNI-1): VLAN 400 reaches no GEM, 500 goes to UNI-1's GEM 263")
    th = fx("anime4000_voip_twopoint_base")
    rh = frame_walk.run(th)
    ok(lan_down(rh, 263, "vid 500") == {"0:500"} and lan_down(rh, 284, "vid 209") == {"0:209"} and
       263 not in gems_up(rh, 0, "vid 500") and 284 not in gems_up(rh, 0, "vid 209"),
       "two points base (10-16, the half service): UNI-1's GEMs 263 / 284 reach LAN 0 downstream, nothing goes up to them")
    m = copy.deepcopy(tk)                        # the half service put back: LAN 0's slot of bridge 0 naming UNI-1's port
    m["bridges"][0]["slots"][0] = 0
    m["bridges"][0]["flood_mask"] |= 1
    rm = frame_walk.run(m)
    ok(lan_down(rm, 263, "vid 500") == {"0:500"} and not lan_down(rk, 263, "vid 500"),
       "mutant K2 (bridge 0's LAN slot naming bp 0 again): GEM 263 reaches LAN 0 downstream (K: no LAN)")

    # ---------------------------------------------------------------- W1451 QQ3: the owner's outer tag, two tags at the router
    # (corpus_run end states of a translating line — kytech r682, tvlan 200.1057:1057 — and a transparent one — thaad r674, the
    # module's own ME 171 at the router point, tvlan 200.10:10): what reaches the GEM upstream, what reaches the LAN downstream
    def up_tags(res, lan, frame):
        out = set()
        for c in cls(res, "up", "lan %d" % lan, frame):
            out |= {"%d:%s" % (d["gem"], frame_walk.tags_desc(d["tags"])) for d in c["dests"] if d["to"] == "gem"}
        return out
    ko = fx("kytech_r682_outer")
    rko = frame_walk.run(ko)
    ok(up_tags(rko, 0, "vid 200/1057") == {"291:1057"} and lan_down(rko, 291, "vid 1057") == {"0:200/1057"},
       "outer kytech: the router's 200/1057 reaches GEM 291 as 1057 (the outer taken off); the OLT's 1057 reaches LAN 0 as "
       "200/1057")
    ok(up_tags(rko, 0, "vid 1057") == set() and up_tags(rko, 0, "vid 200") == set(),
       "outer kytech: the router's single-tagged 1057 meets the OLT's own rows (dropped on this line), a lone 200 goes nowhere")
    tho = fx("thaad_r674_outer")
    rto = frame_walk.run(tho)
    ok(up_tags(rto, 0, "vid 200/10") == {"1418:10", "2698:10", "3997:10"} and lan_down(rto, 1418, "vid 10") == {"0:200/10"},
       "outer thaad (transparent, the module's ME 171): 200/10 up as 10 to the three GEMs of VLAN 10 (the line's own "
       "duplication); 10 down as 200/10")
    m = copy.deepcopy(ko)                        # mutant: the push of 200 taken out of LAN 0's egress set
    for e in m["vlan_hw"]["ext_vlans"]:
        if any(u["by"] == "lan_egress" for u in e["used_by"]):
            e["rules"] = [x for x in e["rules"] if not (x["filter"]["outer"].get("vid") == 1057 and x["filter"]["tags"] == [1]
                                                       and x["to"].get("added") == 1)]
    rm = frame_walk.run(m)
    ok(lan_down(rm, 291, "vid 1057") != {"0:200/1057"}, "mutant outer-push (kytech, the push rule removed): 1057 no longer "
       "reaches LAN 0 inside 200")
    m = copy.deepcopy(ko)                        # mutant: the pop's inner VID filter moved off 1057
    for e in m["vlan_hw"]["ext_vlans"]:
        if any(u["by"] == "lan_ingress" for u in e["used_by"]):
            for x in e["rules"]:
                if x["filter"]["outer"].get("vid") == 200 and x["filter"]["inner"].get("vid") == 1057:
                    x["filter"]["inner"]["vid"] = 1058
    rm = frame_walk.run(m)
    ok(up_tags(rm, 0, "vid 200/1057") != {"291:1057"}, "mutant outer-pop (kytech, the pop keyed on 1058): 200/1057 no longer "
       "reaches GEM 291 as 1057")

    # ---------------------------------------------------------------- the router's VLAN inside the operator's (tvlan R:S.R)
    #@ W1451 R5 (TASKS #822 option 1): the corpus_run end state of the Huawei line of 2026-12-07 (no VLAN operation of the OLT's at
    #@ the router point: the module's own ME 171), tvlan 100:1001.100
    # the router's single-tagged 100 reaches the operator inside 1001 (on every GEM: this line's ANI ports filter only frames that
    # ENTER through them — the same set the router's 1001 reaches with or without the setting); the operator's 1001/100 reaches
    # the router as 100 from the service's GEM (1805) only
    no = fx("sa_huawei_r702_nested")
    rno = frame_walk.run(no)
    ok(up_tags(rno, 0, "vid 100") == {"1549:1001/100", "1805:1001/100", "2957:1001/100"} and
       up_tags(rno, 0, "vid 100") == {g.replace(":1001", ":1001/100") for g in up_tags(rno, 0, "vid 1001")},
       "nested sa: the router's 100 reaches the GEMs as 1001/100 — the GEMs its 1001 reaches")
    ok(lan_down(rno, 1805, "vid 1001/100") == {"0:100"} and lan_down(rno, 2957, "vid 1001/100") == set() and
       lan_down(rno, 1549, "vid 1001/100") == set(),
       "nested sa: the operator's 1001/100 reaches LAN 0 as 100 from GEM 1805; the GEMs of 101 / 99 drop it")
    ok(up_tags(rno, 0, "vid 1001/100") == {"1549:1001/100", "1805:1001/100", "2957:1001/100"} and
       up_tags(rno, 0, "vid 101") == {"1549:101", "1805:101", "2957:101"} and lan_down(rno, 2957, "vid 101") == {"0:101"},
       "nested sa: the router's own 1001/100 still goes up as it is; 101 crosses unchanged both ways")
    m = copy.deepcopy(no)                        # mutant: the push of 1001 taken out of LAN 0's ingress set
    for e in m["vlan_hw"]["ext_vlans"]:
        if any(u["by"] == "lan_ingress" for u in e["used_by"]):
            e["rules"] = [x for x in e["rules"] if not (x["filter"]["outer"].get("vid") == 100 and x["filter"]["tags"] == [1]
                                                       and x["to"].get("added") == 1)]
    rm = frame_walk.run(m)
    ok("1805:1001/100" not in up_tags(rm, 0, "vid 100"), "mutant nested-push (the push rule removed): 100 no longer reaches "
       "GEM 1805 inside 1001")
    m = copy.deepcopy(no)                        # mutant: the downstream removal keyed on inner 101
    for e in m["vlan_hw"]["ext_vlans"]:
        if any(u["by"] == "lan_egress" for u in e["used_by"]):
            for x in e["rules"]:
                if x["filter"]["outer"].get("vid") == 1001 and x["filter"]["inner"].get("vid") == 100:
                    x["filter"]["inner"]["vid"] = 101
    rm = frame_walk.run(m)
    ok(lan_down(rm, 1805, "vid 1001/100") != {"0:100"}, "mutant nested-pop (the removal keyed on inner 101): 1001/100 no longer "
       "reaches LAN 0 as 100")

    # ---------------------------------------------------------------- probe_vids (W1127): a named VID is its own class
    other = rd["other_vid"]
    pv = 3901 if other != 3901 else 3902
    rp = frame_walk.run(dan, sensitivity=False, probe_vids=[pv])
    ok(pv not in rd["vids"] and pv in rp["vids"] and rp["other_vid"] == other and
       any(c["frame"].startswith("vid %d" % pv) and not c["other_vid"] for c in rp["classes"]) and
       not any(c["frame"].startswith("vid %d" % pv) for c in rd["classes"]),
       "probe_vids: an unmentioned VID becomes its own (non-other) class; without it, it has none")
    ok(gems_up(rp, 0, "untagged") == gems_up(rd, 0, "untagged"), "probe_vids: the other classes walk as before")

    # ---------------------------------------------------------------- mutant (i): an ANI port's tagging filter removed
    m = copy.deepcopy(ani)
    for b in m["vlan_hw"]["bridge_ports"]:
        if b["idx"] == 10:                       # the voice p-mapper port (filter {400})
            b["egress_filter"] = None
            b["egress_untagged_drop"] = 0
    rm = frame_walk.run(m)
    ok(gems_up(rm, 0, "vid 500") == {264, 283}, "mutant i (anime4000 bp 10 egress filter removed): VID 500 now ALSO reaches GEM 283")
    ok("DUP_UPSTREAM" in fids(rm), "mutant i: DUP_UPSTREAM appears (flooding)")
    m = copy.deepcopy(meo)                       # the same on MEO: filters on both mapper ports kept, but bp 4's removed
    for b in m["vlan_hw"]["bridge_ports"]:
        if b["idx"] == 4:
            b["egress_filter"] = None
    rm = frame_walk.run(m)
    ok(gems_up(rm, 0, "vid 4000") & {312, 313, 314, 315} and not gems_up(r, 0, "vid 4000"),
       "mutant i' (MEO bp 4 egress filter removed): an unlisted VID now leaks to GEM 312-315 (base: dropped)")

    # ---------------------------------------------------------------- mutant (ii): a DS ext-VLAN row reordered
    m = copy.deepcopy(meo)
    for e in m["vlan_hw"]["ext_vlans"]:
        if any(u["by"] == "lan_egress" for u in e["used_by"]):
            rows = {x["row"]: x for x in e["rules"]}
            a, b = rows[64], rows[65]
            a["row"], b["row"] = 65, 64
            e["rules"].sort(key=lambda x: x["row"])
    rm = frame_walk.run(m)
    ok(lan_down(rm, 319, "vid 724") == {"0:12"}, "mutant ii (MEO egress rows 64/65 swapped): DS 724 -> LAN VID 12 (base 10)")
    nr = [f for f in rm["findings"] if f["id"] == "NO_RETURN_PATH"]
    ok(any(f["frame"] == "vid 10" for f in nr) and not any(f["frame"] == "vid 12" for f in nr),
       "mutant ii: NO_RETURN_PATH moves from VID 12 to VID 10")
    m = copy.deepcopy(dan)                       # Daniil: the strip row moved behind a keep-default of the same tag count
    for e in m["vlan_hw"]["ext_vlans"]:
        if any(u["by"] == "lan_egress" for u in e["used_by"]):
            for x in e["rules"]:
                if x["filter"]["outer"].get("vid") == 2007:
                    x["filter"]["default"] = True
                if x["filter"]["outer"].get("vid") == 1:
                    x["filter"]["outer"]["vid"] = None     # VID 1 row becomes a catch-all keep — now matched first
    rm = frame_walk.run(m)
    ok(lan_down(rm, 540, "vid 2007") != {"0:untagged"}, "mutant ii' (Daniil: a catch-all ahead of the strip row): DS 2007 no longer untagged")

    # ---------------------------------------------------------------- mutant (iii): the LAN port's interworking index elsewhere
    m = copy.deepcopy(ani)
    m["vlan_hw"]["lan_ports"][0]["interworking"]["bridge_port"] = 0      # back to the UNI-1 bridge (pre-A3 state)
    rm = frame_walk.run(m)
    ok(gems_up(rm, 0, "vid 400") == set() and gems_up(rm, 0, "vid 500") == {263},
       "mutant iii (anime4000 LAN 0 -> bp 0): voice 400 stranded upstream, 500 -> GEM 263 (the UNI-1 mapper)")
    m = copy.deepcopy(meo)
    m["vlan_hw"]["lan_ports"][0]["interworking"]["bridge_port"] = 9      # a void row
    rm = frame_walk.run(m)
    ok("VOID_LAN_ENTRY" in fids(rm) and not gems_up(rm, 0, "vid 10"), "mutant iii' (MEO LAN 0 -> void bp 9): VOID_LAN_ENTRY, nothing upstream")
    m = copy.deepcopy(meo)
    m["vlan_hw"]["lan_ports"][0]["interworking"]["option"] = 1
    rm = frame_walk.run(m)
    ok(bool(rm["broken"]), "mutant iii'' (interworking_option 1): BROKEN (not modelled), never a verdict")

    # ---------------------------------------------------------------- the sensitivity machinery
    ok(any(s["hyp"] == "H-SPLIT-ANI" for c in r["classes"] if c["dir"] == "down" for s in c["sensitive_to"]),
       "sensitivity: MEO downstream classes name H-SPLIT-ANI (with ANI->ANI flooding they would loop upstream)")
    m = copy.deepcopy(meo)
    m["bridges"] = None
    rm = frame_walk.run(m)
    ok(not rm["supplement"]["bridges"] and "H-FLOOD-DOMAIN" not in rm["walked_alternatives"],
       "no bridge table: the flood domain is bridge_index and its alternative is not walked")
    m = copy.deepcopy(meo)
    for v in m["bp_bits"].values():
        v["learning_enable"] = 1
    rm = frame_walk.run(m)
    dup = [f for f in rm["findings"] if f["id"] == "DUP_UPSTREAM"]
    ok(dup and all("learned" in f["known_unicast"] for f in dup),
       "learning on (MEO all ports): DUP_UPSTREAM's known-unicast verdict becomes 'one of these ports'")

    # ---------------------------------------------------------------- exit codes (run without a pipe)
    base = os.path.join(HERE, "fixtures", "meo_r660_4320.state.json")
    ok(rc_of([base]) == 0, "rc 0 on a readable state")
    good = tmpjson({"up": [{"lan": 0, "frame": "vid 10", "reaches": [315, 319]}]})
    bad = tmpjson({"up": [{"lan": 0, "frame": "vid 10", "reaches": [315], "paths": 1}]})
    ok(rc_of([base, "--expect", good]) == 0, "rc 0 when every --expect row holds")
    ok(rc_of([base, "--expect", bad]) == 1, "rc 1 when an --expect row fails (paths 2 vs 1)")
    st = json.load(open(base))
    st["vlan_hw"]["errors"] = ["transport:gpetr"]
    ok(rc_of([tmpjson(st)]) == 2, "rc 2 BROKEN PROBE: the vlan_hw walk reported errors")
    st = json.load(open(base))
    st["vlan_hw"]["ext_vlans"][0]["end_seen"] = False
    ok(rc_of([tmpjson(st)]) == 2, "rc 2 BROKEN PROBE: an ext-VLAN set without its end bit")
    ok(rc_of([tmpjson({"hello": 1})]) == 2, "rc 2 BROKEN PROBE: not a vlan_hw document")
    ok(rc_of([os.path.join(HERE, "no_such_file")]) == 2, "rc 2 BROKEN PROBE: unreadable input")
    st = json.load(open(base))
    del st["vlan_hw"]["lan_ports"][0]["interworking"]
    ok(rc_of([tmpjson(st)]) == 2, "rc 2 BROKEN PROBE: a field the model reads is missing")
    ok(rc_of(["--help"]) == 0, "--help rc 0")
    ok(rc_of([]) == 2, "no input: rc 2 (usage)")
    print("%d checks, %d failed" % (N[0], len(FAILS)))
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
