#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""delivery_check.py - TASKS #717 (W1187): THE OWNER'S DELIVERY CHOICE, JUDGED BY WHAT THE ROUTER RECEIVES. For every recorded
corpus line with a unicast service of one operator VLAN V (the Service Map's services[].delivery.olt_vid) - delivered with no
owner setting, or NOT delivered because the router's own bridge port's VLAN filter refuses V while the service sits on the
router's bridge (`chosen`: its reason no_vlan_match or module_ip_host; W1334 part V1: thaad r682's tvlan 20:20 written and in
force while the router's port refused VLAN 20 - before V1 such a service was never exercised, so the instrument never saw the
case) - and every owner choice the Connection page offers - none (automatic), untagged (gpon.onu.uvlan V), tagged (tvlan V:V),
another VLAN N (tvlan N:V) - the session is replayed through a build's omcid by the corpus runner (corpus_run.py, the choice set over the session's
recorded configuration), and the END STATE the fake driver holds (the GPE's VLAN tables) is walked by the chip forwarding model
(tools/frame_walk: first match, as the GPE) to the frames the router RECEIVES downstream for V and to what its frames in the
chosen form become upstream. Each run is compared with the choice, and with what omcid's own Service Map says (the setting's
local.*.placed / reason, the service's delivery {choice, by} and router.vid):

  OK      the router receives V exactly in the chosen form (and only in it), its frames in that form reach V, and the map says
          the setting is in force with that delivery, by the owner (none: the map's delivery is the walk's, by the engine)
  HONEST  the walk does not deliver the choice and the map says the setting is NOT in force, with its reason (a line where the
          choice cannot be put in force: said, never claimed)
  FAIL    any other combination - above all a map saying "in force" while the walk delivers something else (W1187: kytech's
          tvlan 2132:2132, 2026-11-09), or a walk that delivers while the map says not in force

THE EXIT RULE, judged with no owner setting (W1334 part V2, omcid_place.h R8: every VLAN a unicast service of the router's
bridge carries leaves at the router's port, unless held back or impossible - said by name): in every `none` run, each unicast
service of the router's bridge with one operator VLAN V that the map does NOT deliver is judged too (`none!`): HONEST when its
reason is one the exit rule names (EXIT_REASONS: held back - module_ip_host / needs_phone / mgmt_vlan -, cannot be done -
duplicate_upstream / router_filter) and the walk does not deliver V; FAIL when the map gives another reason (no_vlan_match:
the case the rule closes - thaad's VLAN 20 on the base) or the walk delivers V while the map says not. A service the map calls
`unknown` is said, not judged (the map cannot tell). A delivered one is the `none` judgement above (tagged V both ways, by the
engine, for a VLAN the module admitted as for any other).

    delivery_check.py run   --trees T --out DIR [--corpus DIR] [--jobs N] [--image LABEL] [SESSION…]
                            replay (T/<image>, prepared by corpus_run.py prepare; default image head) every session that has a
                            corpus golden (tools/corpus/goldens) unless SESSIONs are named, then judge
    delivery_check.py check --out DIR [SESSION…]       judge the runs already in DIR (no qemu)
    delivery_check.py selftest                          the judge's mutants on built-in walk results (no qemu), ~1 s
    common: --json FILE (every verdict) · --show (every run's walk lines, not only FAILs)

OUT layout: OUT/<choice>/<session>.json (corpus_run's result) with <choice> = none, or untagged_V / tagged_V / vlan_N_V; the
choice runs are made for every V the `none` run's map names.
Exit: 0 every run OK or HONEST · 1 a FAIL · 2 BROKEN (a run missing, a walk that could not read the state, a service whose GEMs
the walk does not know) · 3 usage. Every qemu run is the caller's to wrap: port_scoping/scripts/host_guard.sh -- delivery_check.py run ….
LIMITS: the runner's (the fake driver is not the GPE; QoS not modelled) and the walk's (frame_walk H-EXT-ORDER and its other
hypotheses are INFERENCE, the field layouts DATA - W963 §6; first match between two non-default rules is DATA, W966). The
downstream class is a single-tagged frame of V at priority 0 and the upstream one the router's form at priority 0 (a row
keyed on another priority is not exercised). N is the first VID from 3001 up that no table of the session names. A service
with several operator VLANs, or one another unicast service shares, has no delivery.olt_vid and is not exercised (the page
offers it no choice either)."""
import argparse, concurrent.futures, glob, json, os, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
REPO_DEFAULT = os.path.abspath(os.path.join(HERE, "..", "..", ".."))
FW_DIR = os.path.join(HERE, "..", "frame_walk")
sys.dont_write_bytecode = True
sys.path.insert(0, FW_DIR)
sys.path.insert(0, HERE)
import fw_input  # noqa: E402
import frame_walk  # noqa: E402

RUNNER = os.path.join(HERE, "corpus_run.py")
CHOICES = ("none", "untagged", "tagged", "vlan")
UNTAGGED = "untagged"
ROUTER_LAN = 0   # the GPE LAN port of the module's Ethernet port, the router's (another LAN index is the module's own IP host)


def jload(path):
    with open(path, encoding="utf-8") as f:
        return json.load(f)


def walk_state(res):
    """frame_walk-state/1 from a run's end state (corpus_gate.walk_state's: vlan_hw + the decoded bridge table and bits)"""
    import corpus_gate   # (imported late: it loads the runner)
    return corpus_gate.walk_state(res)


# ------------------------------------------------------------------------------------------------------------- the judge
def form_of(tags):
    """a frame's tag stack (frame_walk [[vid, pcp], …]) as the router sees it: 'untagged' (no tag, or one priority tag: VID 0,
    IEEE 802.1Q), a VID (one tag), 'double' (two)"""
    if not tags or (len(tags) == 1 and tags[0][0] == 0):
        return UNTAGGED
    return tags[0][0] if len(tags) == 1 else "double"


def walk_service(fw, gems, vid, router_form):
    """(down, up): down = the set of forms the router receives for a single-tagged frame of operator VID `vid` from each of the
    service's GEMs (a frame dropped: 'dropped'); up = the set of outer VIDs the router's frames in `router_form` (UNTAGGED or a
    VID) reach the service's GEMs with ('none' when they reach none of them). None = the walk has no such class (BROKEN)"""
    down, up, seen_d, seen_u = set(), set(), False, False
    want_up = [] if router_form == UNTAGGED else [router_form]
    for c in fw["classes"]:
        if c["da"] != "bc":
            continue
        tin = [t[0] for t in c["tags_in"]]
        if c["dir"] == "down" and c["gem"] in gems and tin == [vid]:
            seen_d = True
            lans = [d for d in c["dests"] if d["to"] == "lan" and d["lan"] == ROUTER_LAN]
            if not lans:
                down.add("dropped")
            for d in lans:
                down.add(form_of(d["tags"]))
        if c["dir"] == "up" and c["lan"] == ROUTER_LAN and tin == want_up:
            seen_u = True
            hit = [d for d in c["dests"] if d["to"] == "gem" and d["gem"] in gems]
            if not hit:
                up.add("none")
            for d in hit:
                up.add(d["tags"][0][0] if d["tags"] else UNTAGGED)
    if not seen_d or not seen_u:
        return None
    return down, up


def service_of(sm, vid):
    """the map's service whose delivery keys on operator VID `vid`"""
    for s in (sm or {}).get("services") or []:
        d = s.get("delivery") or {}
        if d.get("olt_vid") == vid and s.get("role") == "unicast":
            return s
    return None


def setting_of(sm, choice, vid, n):
    """the map's local record of the owner's setting for this choice: (placed, reason) - None when the map has none"""
    lo = (sm or {}).get("local") or {}
    if choice == "untagged":
        u = lo.get("untag")
        if isinstance(u, dict) and u.get("olt_vid") == vid:
            return bool(u.get("placed")), u.get("reason")
        return None
    rv = vid if choice == "tagged" else n
    for t in lo.get("tvlan") or []:
        if t.get("olt_vid") == vid and t.get("router_vid") == rv:
            return bool(t.get("placed")), t.get("reason")
    return None


def judge(choice, vid, n, res):
    """-> (verdict, lines). verdict OK / HONEST / FAIL / BROKEN"""
    sm = res.get("service_map")
    s = service_of(sm, vid)
    if s is None:
        return "BROKEN", ["the map names no unicast service of operator VLAN %s" % vid]
    gems = {g.get("id") for g in s.get("gem_ports") or [] if isinstance(g, dict)} or set(s.get("gems") or [])
    want = {"none": None, "untagged": UNTAGGED, "tagged": vid, "vlan": n}[choice]
    try:
        st = fw_input.normalise(walk_state(res))
        fw = frame_walk.run(st, sensitivity=False, probe_vids=[v for v in (vid, n) if isinstance(v, int)])
    except Exception as e:   # a state the walk cannot read
        return "BROKEN", ["the walk could not read the end state: %s" % e]
    if fw.get("broken"):
        return "BROKEN", ["the walk: %s" % "; ".join(fw["broken"])]
    d = s.get("delivery") or {}
    rvid = (s.get("router") or {}).get("vid")
    lines = []
    if choice == "none":
        r = walk_service(fw, gems, vid, UNTAGGED if d.get("choice") == "untagged" else rvid)
        if r is None:
            return "BROKEN", ["the walk has no class for VLAN %s / the router's %s" % (vid, rvid)]
        down, up = r
        lines.append("walk: down %s -> %s · router %s -> up %s; map: delivery %s by %s, router.vid %s" % (
            vid, sorted(map(str, down)), rvid, sorted(map(str, up)), d.get("choice"), d.get("by"), rvid))
        if d.get("choice") in ("none", None):
            return "OK", lines
        form = UNTAGGED if d.get("choice") == "untagged" else rvid
        ok = down == {form} and up == {vid} and d.get("by") == "engine"
        if not ok:
            lines.append("FAIL: the map's delivery (%s, router.vid %s, by %s) is not what the router receives" % (
                d.get("choice"), rvid, d.get("by")))
        return ("OK" if ok else "FAIL"), lines
    r = walk_service(fw, gems, vid, want)
    if r is None:
        return "BROKEN", ["the walk has no class for VLAN %s / the router's %s" % (vid, want)]
    down, up = r
    delivers = down == {want} and up == {vid}
    st_rec = setting_of(sm, choice, vid, n)
    placed, reason = st_rec if st_rec else (False, None)
    lines.append("walk: down %s -> %s · router %s -> up %s; map: setting placed %s reason %s · delivery %s by %s, "
                 "router.vid %s" % (vid, sorted(map(str, down)), want, sorted(map(str, up)), placed, reason, d.get("choice"),
                                    d.get("by"), rvid))
    if delivers:
        good = placed and d.get("choice") == choice and d.get("by") == "owner" and rvid == want
        if not good:
            lines.append("FAIL: the router receives the choice, but the map says otherwise")
        return ("OK" if good else "FAIL"), lines
    if placed:
        lines.append("FAIL: the map says the setting is IN FORCE, and the router does not receive VLAN %s as %s" % (vid, want))
        return "FAIL", lines
    if not reason:
        lines.append("FAIL: not delivered, and the map gives no reason")
        return "FAIL", lines
    if d.get("by") == "owner":
        lines.append("FAIL: not delivered, and the service's delivery says `by owner`")
        return "FAIL", lines
    return "HONEST", lines


# ---------------------------------------------------------------------------------------------------------------- the runs
# sessions exercised besides the goldens: the line that exposed W1187 (its image r679 has no IMAGES row, so it has no golden —
# it runs on --image's tree like every other session here)
EXTRA_SESSIONS = ("2026-11-09_r679_kytech_tagged",)


def golden_sessions():
    return sorted(set(os.path.basename(p)[:-5] for p in glob.glob(os.path.join(HERE, "goldens", "*.json"))) |
                  set(EXTRA_SESSIONS))


def vids_named(res):
    """every VID a table of the end state names (the walk's own enumeration, + the map's)"""
    try:
        m = frame_walk.Model(fw_input.normalise(walk_state(res)))
        return set(m.vids())
    except Exception:
        return set()


def free_vid(res):
    used = vids_named(res)
    for s in ((res.get("service_map") or {}).get("services") or []):
        for k in ("us", "ds"):
            for p in s.get(k) or []:
                used.update(x for x in (p.get("router_vid"), p.get("olt_vid")) if isinstance(x, int))
    n = 3001
    while n in used:
        n += 1
    return n


def run_one(a, sess, tag, sets):
    out = os.path.join(a.out, tag)
    os.makedirs(out, exist_ok=True)
    cmd = [sys.executable, RUNNER, "run", "--repo", a.repo, "--trees", a.trees, "--corpus", a.corpus, "--out", out,
           "--image", a.image, "--jobs", "1"] + sum([["--set", x] for x in sets], []) + [sess]
    with open(os.path.join(out, sess + ".log"), "w") as log:
        rc = subprocess.run(cmd, stdout=log, stderr=subprocess.STDOUT).returncode
    return rc


# W1334 part V1: a service the owner's choice can be made effective for although the `none` run does not deliver it - it sits
# on the router's bridge and the router's own port's VLAN filter refuses its VLAN (no subscriber-side port admits it, or the OLT
# ends it at the module's IP host): an owner's uvlan / tvlan for it must reach the router, or the map must say why not
REFUSED_AT_ROUTER = ("no_vlan_match", "module_ip_host")
# W1334 part V2: the reasons the exit rule gives a service of the router's bridge it does not deliver (held back / cannot be done)
EXIT_REASONS = ("module_ip_host", "needs_phone", "mgmt_vlan", "duplicate_upstream", "router_filter")


def exit_unreached(sm):
    """the `none` run's unicast services of the router's bridge with one operator VLAN that the map does not deliver: [(V, s)]"""
    lan = (sm.get("lan") or {}).get("bridge")
    out = []
    for s in sm.get("services") or []:
        v = (s.get("delivery") or {}).get("olt_vid")
        if (s.get("role") == "unicast" and isinstance(v, int) and lan is not None and s.get("bridge") == lan and
                s.get("delivered") != "yes"):
            out.append((v, s))
    return out


def judge_exit(vid, s, res):
    """W1334 part V2: a service of the router's bridge the `none` run does not deliver -> (verdict, lines)"""
    if s.get("delivered") == "unknown":
        return "OK", ["delivered unknown: the map cannot tell (not judged)"]
    gems = {g.get("id") for g in s.get("gem_ports") or [] if isinstance(g, dict)} or set(s.get("gems") or [])
    try:
        st = fw_input.normalise(walk_state(res))
        fw = frame_walk.run(st, sensitivity=False, probe_vids=[vid])
    except Exception as e:
        return "BROKEN", ["the walk could not read the end state: %s" % e]
    if fw.get("broken"):
        return "BROKEN", ["the walk: %s" % "; ".join(fw["broken"])]
    r = walk_service(fw, gems, vid, vid)
    if r is None:
        return "BROKEN", ["the walk has no class for VLAN %s" % vid]
    down, up = r
    lines = ["walk: down %s -> %s · router %s -> up %s; map: not delivered, reason %s" % (
        vid, sorted(map(str, down)), vid, sorted(map(str, up)), s.get("reason"))]
    if down == {vid} and up == {vid}:
        lines.append("FAIL: the router receives VLAN %s tagged both ways, and the map says it is not delivered" % vid)
        return "FAIL", lines
    if s.get("reason") not in EXIT_REASONS:
        lines.append("FAIL: no exit at the router's port, and the map names no reason it is held back or cannot be done")
        return "FAIL", lines
    return "HONEST", lines


def chosen(sm, s):
    """is the unicast service `s` of the `none` run's map one the choice runs exercise: delivered, or refused at the router's own
    port while on its bridge (REFUSED_AT_ROUTER)?"""
    if s.get("role") != "unicast":
        return False
    if s.get("delivered") == "yes":
        return True
    lan = (sm.get("lan") or {}).get("bridge")
    return s.get("delivered") == "no" and s.get("reason") in REFUSED_AT_ROUTER and lan is not None and s.get("bridge") == lan


def plan_of(a, sess):
    """the choice runs of a session from its `none` run: [(tag, choice, V, N, sets)]"""
    p = os.path.join(a.out, "none", sess + ".json")
    if not os.path.exists(p):
        return []
    res = jload(p)
    n = free_vid(res)
    out = []
    sm = res.get("service_map") or {}
    for s in sm.get("services") or []:
        d = s.get("delivery") or {}
        v = d.get("olt_vid")
        if not isinstance(v, int) or not chosen(sm, s):
            continue
        out += [("untagged_%d" % v, "untagged", v, n, ["uvlan=%d" % v, "tvlan="]),
                ("tagged_%d" % v, "tagged", v, n, ["uvlan=", "tvlan=%d:%d" % (v, v)]),
                ("vlan_%d_%d" % (n, v), "vlan", v, n, ["uvlan=", "tvlan=%d:%d" % (n, v)])]
    return out


def cmd_run(a):
    names = a.sessions or golden_sessions()
    with concurrent.futures.ThreadPoolExecutor(max_workers=a.jobs) as ex:
        list(ex.map(lambda s: run_one(a, s, "none", ["uvlan=", "tvlan="]), names))
        jobs = [(s, t, sets) for s in names for (t, _c, _v, _n, sets) in plan_of(a, s)]
        list(ex.map(lambda j: run_one(a, j[0], j[1], j[2]), jobs))
    return cmd_check(a, names)


def cmd_check(a, names=None):
    names = names or a.sessions or sorted(os.path.basename(p)[:-5] for p in glob.glob(os.path.join(a.out, "none", "*.json")))
    if not names:
        print("delivery_check: BROKEN PROBE: no run to judge in %s (no none/<session>.json)" % a.out)
        return 2
    rows, worst = [], 0
    for sess in names:
        p = os.path.join(a.out, "none", sess + ".json")
        if not os.path.exists(p):
            rows.append({"session": sess, "choice": "none", "vid": None, "verdict": "BROKEN", "lines": ["no run"]})
            continue
        base = jload(p)
        vs = sorted({(s.get("delivery") or {}).get("olt_vid") for s in ((base.get("service_map") or {}).get("services") or [])
                     if isinstance((s.get("delivery") or {}).get("olt_vid"), int) and s.get("role") == "unicast" and
                     s.get("delivered") == "yes"})   # (`none` judges what the engine delivers; the choice runs: plan_of)
        if not vs:
            rows.append({"session": sess, "choice": "none", "vid": None, "verdict": "OK",
                         "lines": ["no unicast service of one operator VLAN: nothing to choose"]})
        for v in vs:
            v_, lines = judge("none", v, None, base)
            rows.append({"session": sess, "choice": "none", "vid": v, "verdict": v_, "lines": lines})
        for v, s in exit_unreached(base.get("service_map") or {}):   # W1334 part V2: the exit rule
            v_, lines = judge_exit(v, s, base)
            rows.append({"session": sess, "choice": "none!", "vid": v, "verdict": v_, "lines": lines})
        for tag, choice, v, n, _sets in plan_of(a, sess):
            q = os.path.join(a.out, tag, sess + ".json")
            if not os.path.exists(q):
                rows.append({"session": sess, "choice": tag, "vid": v, "verdict": "BROKEN", "lines": ["no run (%s)" % q]})
                continue
            v_, lines = judge(choice, v, n, jload(q))
            rows.append({"session": sess, "choice": tag, "vid": v, "verdict": v_, "lines": lines})
    for r in rows:
        if r["verdict"] in ("FAIL", "BROKEN") or a.show:
            print("%-44s %-16s %-7s %s" % (r["session"], r["choice"], r["verdict"], r["lines"][0] if r["lines"] else ""))
            for l in r["lines"][1:]:
                print("    " + l)
        worst = max(worst, {"OK": 0, "HONEST": 0, "FAIL": 1, "BROKEN": 2}[r["verdict"]])
    cnt = {k: sum(1 for r in rows if r["verdict"] == k) for k in ("OK", "HONEST", "FAIL", "BROKEN")}
    print("delivery_check: %d run(s) over %d session(s): OK %d · HONEST %d · FAIL %d · BROKEN %d" % (
        len(rows), len(names), cnt["OK"], cnt["HONEST"], cnt["FAIL"], cnt["BROKEN"]))
    if a.json:
        with open(a.json, "w") as f:
            json.dump(rows, f, indent=1)
    return worst


# ------------------------------------------------------------------------------------------------------------- selftest
def _fw(down_tags, up_tags, vid, router_form):
    """a frame_walk result with one service GEM 7: a downstream class of VID `vid` and an upstream class of `router_form`"""
    up_in = [] if router_form == UNTAGGED else [[router_form, 0]]
    return {"classes": [
        {"dir": "down", "gem": 7, "da": "bc", "tags_in": [[vid, 0]],
         "dests": [{"to": "lan", "lan": 0, "tags": t} for t in down_tags]},
        {"dir": "up", "gem": None, "lan": 0, "da": "bc", "tags_in": up_in,
         "dests": [{"to": "gem", "gem": 7, "tags": t} for t in up_tags]}], "broken": []}


def selftest():
    fails = 0
    cases = [
        # (name, choice, walk down, walk up, setting (placed, reason), delivery, router.vid, expected verdict)
        ("tagged delivered, said", "tagged", [[[2132, 0]]], [[[2132, 0]]], (True, "in_force"), ("tagged", "owner"), 2132, "OK"),
        ("kytech r679: in force, router gets VID 0", "tagged", [[[0, 0]]], [[[2132, 0]]], (True, "in_force"),
         ("untagged", "owner"), "untagged", "FAIL"),
        ("tagged not delivered, said", "tagged", [[[0, 0]]], [[[2132, 0]]], (False, "not_received"), ("untagged", "engine"),
         "untagged", "HONEST"),
        ("not delivered, no reason", "tagged", [[[0, 0]]], [[[2132, 0]]], (False, None), ("untagged", "engine"), "untagged",
         "FAIL"),
        ("delivered, map says not", "tagged", [[[2132, 0]]], [[[2132, 0]]], (False, "write_failed"), ("tagged", "engine"),
         2132, "FAIL"),
        ("two forms downstream", "tagged", [[[2132, 0]], []], [[[2132, 0]]], (True, "in_force"), ("tagged", "owner"), 2132,
         "FAIL"),
        ("untagged delivered", "untagged", [[]], [[[2132, 0]]], (True, "in_force"), ("untagged", "owner"), "untagged", "OK"),
        ("upstream lost", "vlan", [[[3001, 0]]], [], (True, "in_force"), ("vlan", "owner"), 3001, "FAIL"),
        ("none: map says untagged, router gets 2132", "none", [[[2132, 0]]], [[[2132, 0]]], None, ("untagged", "engine"),
         "untagged", "FAIL"),
        ("none: priority tag = untagged", "none", [[[0, 0]]], [[[2132, 0]]], None, ("untagged", "engine"), "untagged", "OK"),
        # W1334 part V1 (thaad r682): the router's own port refuses the service's VLAN
        ("thaad r682: in force, the router's port drops it", "tagged", [], [[[2132, 0]]], (True, "filter_refuses"),
         ("none", "owner"), None, "FAIL"),
        ("router's port refuses, said not in force", "tagged", [], [[[2132, 0]]], (False, "filter_refuses"), ("none", "engine"),
         None, "HONEST"),
        ("router's port admits it, delivered", "tagged", [[[2132, 0]]], [[[2132, 0]]], (True, "in_force"), ("tagged", "owner"),
         2132, "OK"),
    ]
    global walk_state, fw_input, frame_walk
    saved = (walk_state, fw_input.normalise, frame_walk.run)
    try:
        for name, choice, down, up, st, dl, rv, exp in cases:
            want = {"none": None, "untagged": UNTAGGED, "tagged": 2132, "vlan": 3001}[choice]
            rform = (UNTAGGED if dl[0] == "untagged" else rv) if choice == "none" else want
            fw = _fw(down, up, 2132, rform)
            local = {}
            if st is not None:
                rec = {"olt_vid": 2132, "placed": st[0], "reason": st[1]}
                if choice == "untagged":
                    local["untag"] = rec
                else:
                    rec["router_vid"] = 2132 if choice == "tagged" else 3001
                    local["tvlan"] = [rec]
            res = {"service_map": {"local": local, "services": [{"role": "unicast", "gem_ports": [{"id": 7}],
                                                                  "delivery": {"olt_vid": 2132, "choice": dl[0], "by": dl[1]},
                                                                  "router": {"vid": rv}}]}}
            walk_state = lambda r: {}                         # noqa: E731
            fw_input.normalise = lambda s: s
            frame_walk.run = lambda s, sensitivity=False, probe_vids=(), fw=fw: fw
            got, lines = judge(choice, 2132, 3001, res)
            ok = got == exp
            fails += not ok
            print("%s %-42s %s (want %s)%s" % ("ok  " if ok else "FAIL", name, got, exp, "" if ok else ": " + "; ".join(lines)))
        # W1334 part V2: a service of the router's bridge the `none` run does not deliver (judge_exit)
        for name, down, up, reason, delivered, exp in [
                ("exit: no exit, no reason (thaad r674 base)", [], [[[2132, 0]]], "no_vlan_match", "no", "FAIL"),
                ("exit: cannot be done, said", [], [[[2132, 0]]], "router_filter", "no", "HONEST"),
                ("exit: held back, said", [], [], "mgmt_vlan", "no", "HONEST"),
                ("exit: said not, but the walk delivers", [[[2132, 0]]], [[[2132, 0]]], "duplicate_upstream", "no", "FAIL"),
                ("exit: unknown, not judged", [], [], "unknown", "unknown", "OK")]:
            fw = _fw(down, up, 2132, 2132)
            sv = {"role": "unicast", "gem_ports": [{"id": 7}], "delivered": delivered, "reason": reason,
                  "delivery": {"olt_vid": 2132}}
            walk_state = lambda r: {}                         # noqa: E731
            fw_input.normalise = lambda s: s
            frame_walk.run = lambda s, sensitivity=False, probe_vids=(), fw=fw: fw
            got, lines = judge_exit(2132, sv, {"service_map": {}})
            ok = got == exp
            fails += not ok
            cases.append(None)
            print("%s %-42s %s (want %s)%s" % ("ok  " if ok else "FAIL", name, got, exp, "" if ok else ": " + "; ".join(lines)))
        ok = [v for v, _s in exit_unreached({"lan": {"bridge": 0}, "services": [
            {"role": "unicast", "bridge": 0, "delivered": "no", "delivery": {"olt_vid": 20}},
            {"role": "unicast", "bridge": 1, "delivered": "no", "delivery": {"olt_vid": 50}},
            {"role": "unicast", "bridge": 0, "delivered": "yes", "delivery": {"olt_vid": 10}},
            {"role": "multicast", "bridge": 0, "delivered": "no", "delivery": {"olt_vid": 60}}]})] == [20]
        fails += not ok
        cases.append(None)
        print("%s %-42s" % ("ok  " if ok else "FAIL", "exit: only the router's bridge, unicast, not delivered"))
    finally:
        walk_state, fw_input.normalise, frame_walk.run = saved
    # W1334 part V1: the choice runs are planned for a service the router's own port refuses on its bridge, never for one on
    # another bridge or refused for another reason (the plan read from a `none` run's map; no qemu)
    import tempfile
    with tempfile.TemporaryDirectory() as td:
        os.makedirs(os.path.join(td, "none"))
        svc = lambda i, v, dl, rs, br: {"id": i, "role": "unicast", "bridge": br, "delivered": dl, "reason": rs,  # noqa: E731
                                        "delivery": {"olt_vid": v}}
        res = {"service_map": {"lan": {"bridge": 0}, "services": [
            svc("bp:0x0001", 10, "yes", None, 0), svc("bp:0x0002", 20, "no", "no_vlan_match", 0),
            svc("bp:0x0003", 30, "no", "module_ip_host", 0), svc("bp:0x0007", 50, "no", "module_ip_host", 1),
            svc("bp:0x0008", 60, "no", "needs_uni", 0)]}}
        with open(os.path.join(td, "none", "s.json"), "w") as f:
            json.dump(res, f)
        global free_vid
        saved_fv = free_vid
        free_vid = lambda r: 3001   # noqa: E731
        try:
            got = sorted({v for (_t, _c, v, _n, _s) in plan_of(argparse.Namespace(out=td), "s")})
        finally:
            free_vid = saved_fv
        ok = got == [10, 20, 30]
        fails += not ok
        cases.append(None)
        print("%s %-42s %s (want [10, 20, 30])" % ("ok  " if ok else "FAIL", "plan: the router's port refuses it", got))
    print("delivery_check selftest: %d case(s), %d failure(s)" % (len(cases), fails))
    return 1 if fails else 0


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0], epilog=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    r = sub.add_parser("run")
    r.add_argument("--trees", required=True)
    r.add_argument("--image", default="head")
    r.add_argument("--corpus", default=os.path.join(REPO_DEFAULT, "port_scoping", "tester_logs"))
    r.add_argument("--repo", default=REPO_DEFAULT)
    r.add_argument("--jobs", type=int, default=4)
    c = sub.add_parser("check")
    for p in (r, c):
        p.add_argument("--out", required=True)
        p.add_argument("--json")
        p.add_argument("--show", action="store_true")
        p.add_argument("sessions", nargs="*")
    sub.add_parser("selftest")

    def usage_error(msg, p=ap):
        p.print_usage(sys.stderr)
        print("delivery_check: %s" % msg, file=sys.stderr)
        sys.exit(3)
    for p in (ap, r, c):
        p.error = (lambda msg, p=p: usage_error(msg, p))
    a = ap.parse_args(argv)
    if a.cmd == "selftest":
        return selftest()
    if a.cmd == "run":
        if not os.path.isdir(os.path.join(a.trees, a.image)):
            print("delivery_check: usage: --trees %s has no prepared %s tree (corpus_run.py prepare)" % (a.trees, a.image))
            return 3
        return cmd_run(a)
    return cmd_check(a)


if __name__ == "__main__":
    sys.exit(main())
