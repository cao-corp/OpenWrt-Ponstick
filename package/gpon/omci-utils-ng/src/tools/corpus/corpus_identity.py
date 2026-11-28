#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""corpus_identity.py - W1080 (TASKS #685): THE IDENTITY-ONLY REPLAY. Does the module work itself out when the user types only
the identity? Every recorded OLT session is replayed into a build's omcid twice by the corpus runner (corpus_run.py) - once under
the unit's own configuration (`--config unit`: the report's `uci show gpon.onu.*`, nothing else) and once with ONLY the identity
(`--config identity`: the image's shipped /etc/config/gpon + the report's identity texts and credentials; every service and layout
option the tester set - uvlan, tvlan, mgmt_vlan, uni_type, veip_layout, pon_slot, ip_hosts, mib_file, omcc_version, tm_option, …
- left at the image default, each listed) - and both end states are scored on WHAT REACHES THE CUSTOMER'S ROUTER:

  provisioned   the services omcid's Service Map holds (var/run/omci-ng/service_map.json at the session's end: every bridge
                port service the OLT's provisioning made, unicast / broadcast / multicast)
  delivered     those the Service Map itself calls delivered ("yes": omcid's own claim)
  reach         the unicast services a router on the module's Ethernet port (GPE LAN 0) reaches BOTH WAYS in the chip model
                (tools/frame_walk over the end state's tables, never omcid's claim), as "F>O" pairs: F sent upstream arrives at
                one of the service's GEM ports tagged O (an operator tag of the service) AND O from that GEM arrives at LAN 0
                as F. F / O are `untagged`, `prio` (priority-tagged) or a VID; a router sending untagged takes a priority-tagged
                frame back as its own (802.1Q: VID 0 carries no VLAN - INFERENCE about the router), so that mix is one shape.
  probed        (W1127) the VLANs the tester's working line used — every VID of the unit run's F>O pairs + its management
                VLAN — walked BY NUMBER in both runs (frame_walk probe_vids); without it a VLAN no identity-only rule names falls
                into the walk's one "other" class and is never seen
  answers the OLT acts on   (W1127) unit run vs identity-only run, from both runs' Get answers and MIB upload records
                (worker.json `replies`): the OMCC version (ONU2-G a2), Huawei MEs 350 / 373 (result + content), the identity the
                OLT matches (ONU-G vendor id / version, ONU2-G equipment id, software image version). Values never written
                (salted digests, "value A -> value B") but the OMCC version
  answers≠rec   the frames whose result code differs from the one the unit sent the OLT in the recording (the replay feeds the
                OLT's RECORDED requests: a growing number means the real OLT would have seen another dialogue - see LIMITS)

THE SERIAL (W1095): both sides carry the session's serial maker code (corpus_run.py serial_of: a synthetic serial, the code
kept), so omcid runs under the persona STACK the cloned serial names, as on the unit; the record's `serial` is the code, each
side's `persona` the device / stack omcid.json named, and the table's `serial (stack)` column shows both.

THE INTERNET SERVICE: corpus_labels.json's `internet` member for the tester (the row's own text, with its source), else the
tester's own uvlan / tvlan (the operator-side VIDs they name), else none is marked. Matched against the UNIT run's unicast services.
"untagged router reaches the internet" counts a marked service with an untagged>O pair whose O the unit's own run carries.

THE #685 VERDICT, per session (`verdict_685`):
  worked unattended          every target reaches the router identity-only with an F>O pair the unit's own run also carries
                             (the operator tag O of the tester's WORKING line is what the OLT accepts; the targets: the marked
                             internet service(s) the unit's run delivers, else every unicast service it delivers to the router.
                             W1127: a management VLAN the module terminates is NOT a target — an owner feature, `owner_features`:
                             terminated / passes to the router / does not reach it, identity-only) — `targets_ok` per side
  the user had to set X      a target does not: X = the smallest set of reset options that, put back (`--keep`, one more
                             replay each: every option alone, then — where none alone restores a target — every pair), restores
                             it; alternatives joined by "|"; `router_alternative` = the pairs the identity-only run carries with
                             the operator tag the line needs (the router could send those instead); "more than two options" when
                             no tried set restores it
  not measured               a side did not run, the report holds no configuration, or the unit's own run delivers nothing
A session whose reset options omcid never reads must score the same in both modes: `control` says SAME or NOISE (a NOISE is a
runner fault, not a finding).

THE KPI (W1127, TASKS #704: `kpi` per session; totals.kpi per FILE, per BOOT and per LINE — a boot / line takes the WORST class of
its measured sessions, the others listed): one class each, best first —
  solved from OMCI           worked unattended AND every answer the OLT acts on is the same in both runs
  unverified (answer-sensitive)  worked unattended, but such an answer differs (or was not read: BROKEN PROBE at exit)
  solved at run time from frames the line carries   0 by construction today: the replay has no frame input (#704 step 4)
  router-side alternative    a lost target a router tagging the line's operator tag reaches identity-only (probed walk)
  needs data no one sends    neither
  not measurable             out of the denominator, listed by why: no OMCI recording the replay can use · no configuration in
                             the report (no BUILD: the unit run is not the unit's) · no provisioning reaching the router · reset
                             loop · the frame walk could not read a side · BROKEN PROBE · settings changed, not recorded (W1334
                             T37: corpus_run's settings record — a setting changed before the exchange, its value in no record,
                             so both sides ran settings the line did not run); corpus_labels.json `unmeasurable` names
                             the why where the scorer cannot read it (each with its source)
BOOT = the run id's suffix (pon_watch.c: the first 8 hex of the kernel's boot_id; the report's SUMMARY `run:` line, a household
capture's name). LINE = corpus_labels.json `lines` / `line`, else the tester row.

    corpus_identity.py run      --out DIR [--trees T | --repo R] [--jobs N] [--household-goldens DIR | --no-household]
                                [--no-bisect] [SESSION…]
                                prepare R's COMMITTED HEAD (git archive) into DIR/trees unless --trees names a prepared tree
                                (T/head), run DIR/unit and DIR/identity over every session (default: the corpus + the household
                                captures named by --household-goldens' files), then the bisection (DIR/keep/<KEY> and
                                DIR/keep/<A>+<B>: see the verdict), then score
    corpus_identity.py bisect   --out DIR --trees T [--jobs N] [--household-goldens DIR | --no-household]
                                only the --keep runs DIR still lacks (after a scorer change), then score
    corpus_identity.py score    --out DIR [--json FILE] [--table FILE]     score existing runs (DIR/unit, DIR/identity, DIR/keep/*)
    corpus_identity.py profile  --out D --profile EXPORT SESSION [--trees T | --repo R]
                                W1203 (W1189 §1.7 intake, tools/corpus/profile_intake.py step 4): the contributor's own session
                                replayed twice — `unit` = his report's options alone (--config unit), `profile` = the same with
                                his EXPORT imported BY THE PRODUCT'S IMPORTER: the replayed tree's own MIPS `omng profile import
                                EXPORT --install-only` (its omcid the loader) in an image box whose unit is the session's
                                options, and the one file it installs (/etc/omci-ng/models/x_<name>.json) laid at that path in
                                the replay; every option of what the OLT sees removed, the trial's one write: persona =
                                x_<name> — scored like a unit / identity pair; the profile's replay must RUN the imported model
                                (its persona record: name x_<name>, local true), else NOT not-worse; D/profile_check.json =
                                {session, unit, profile, not_worse, why, kpi, answers_acted_on}: not_worse = every service the
                                unit's run delivers to the router reaches it with the profile, by the same F>O pair; anything
                                not measurable is NOT not-worse (never a silent pass). Exit 0 not worse · 1 worse / not
                                measurable / the applet refuses the export · 2 BROKEN PROBE (the applet or its box cannot
                                run: the image's root-lantiq, qemu) · 3 usage
    corpus_identity.py selftest [--live --trees T]                         the scorer's mutants on the stored fixtures (no qemu,
                                ~2 s); --live also replays the fixture session (qemu, ~3 min): a mutant SETTING must change the
                                count, and the fixtures must still be what the build gives (--write-fixtures re-pins them)
Results: DIR/identity_only.json (format corpus_identity/1: sorted keys, no times - two runs of one commit diff clean) and
DIR/identity_only.md (the table). ⛔ D12: identity values are never written (kept options are NAMED; reset values appear only for
options omcid reads); the household sessions' results stay under --out, which is refused inside the repository while household
sessions are in the run (exit 3). Every qemu run is the caller's to wrap: `port_scoping/scripts/host_guard.sh -- …`.
Exit: 0 scored · 2 BROKEN PROBE (a runner failed, a session BROKEN, a NOISE control, a session's answers not read, a fixture
missing) · 1 selftest: a mutant passed · 3 usage.
LIMITS: the corpus runner's (tools_doc corpus_run row) and the frame walk's (W963 §6); above all, the replay feeds the OLT's
RECORDED requests: an OLT that would provision differently, or stop, given another MIB upload or other answers (a VEIP the
default layout lacks, an OMCC version) is not modelled - answers≠rec and the answer-sensitive class are the warning, not a
correction; the acted-on list is closed (DATA only: ONU2-G's vendor product code is out — it moves with the MIB template and no
data shows an OLT acting on it). The router-side alternative assumes the line accepts the operator tag the tester's run used,
whoever tags it. The internet mark is only
as good as the label's text; a tvlan naming several VIDs marks all of them. Credentials never reach a replay in either mode (the
reports' scrub blanks them), so a line that needs the LOID to be provisioned at all is scored on the provisioning it got. The
bisection stops at pairs. LAN 0 is taken as the router's port."""
import argparse, copy, glob, hashlib, importlib.util, json, os, re, shutil, subprocess, sys, time

HERE = os.path.dirname(os.path.abspath(__file__))
REPO_DEFAULT = os.path.abspath(os.path.join(HERE, "..", "..", ".."))
FW_DIR = os.path.join(HERE, "..", "frame_walk")
FIXTURES = os.path.join(HERE, "identity_fixtures")
sys.dont_write_bytecode = True
sys.path.insert(0, FW_DIR)
import fw_input  # noqa: E402
import frame_walk  # noqa: E402


def _load(name):
    spec = importlib.util.spec_from_file_location(name, os.path.join(HERE, name + ".py"))
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


CR = _load("corpus_run")
CG = _load("corpus_gate")
RUNNER = os.path.join(HERE, "corpus_run.py")
FORMAT = "corpus_identity/1"
ROUTER_LAN = 0     # the module's one Ethernet UNI (GPE LAN port 0); LAN 4 is the module's own IP host (DATA: every walk, W963)
HOUSEHOLD_DEFAULT = CG.HOUSEHOLD_DEFAULT


class Usage(Exception):
    pass


def jload(p):
    with open(p) as f:
        return json.load(f)


# ------------------------------------------------------------------------------------------------------------ the scoring
def norm(t):
    """a walk frame / tag text or a Service Map VID -> 'untagged' | 'prio' | 'N'"""
    if t is None or t == "untagged":
        return "untagged"
    if isinstance(t, int):
        return "prio" if t == 0 else str(t)
    t = str(t).strip()
    if t.startswith("untagged"):
        return "untagged"
    if t.startswith("prio"):
        return "prio"
    m = re.match(r"^(?:vid )?(\d+)", t)
    if m:
        return "prio" if m.group(1) == "0" else m.group(1)
    return t


def walk_of(res, probe=()):
    """{gem: frame_walk service row} of a run's end state, or (None, why) when the walk cannot read it; `probe` = VIDs walked as
    their own classes (W1127: the VLANs the line needed, which no rule of the identity-only state may name)"""
    try:
        st = fw_input.normalise(CG.walk_state(res))
        r = frame_walk.run(st, sensitivity=False, probe_vids=sorted({int(v) for v in probe}))
    except Exception as e:      # an input error of any kind is a walk that did not run (said, never a verdict)
        return None, "%s: %s" % (type(e).__name__, e)
    if r.get("broken"):
        return None, "; ".join(r["broken"])
    return {s["gem"]: s for s in r["services"]}, None


def router_shapes(svc, walk, accept=()):
    """the (router frame, operator tag) pairs that carry the service BOTH ways, as "R>O" (see the head comment): R sent on LAN 0
    arrives at one of the service's GEMs tagged O (an operator tag of the service, or one of `accept`: the operator tags the
    tester's working line used — W1127's router-side alternative), and O from that GEM arrives at LAN 0 as R"""
    olts = {norm(p.get("olt_vid")) for k in ("us", "ds") for p in svc.get(k) or []} | {norm(x) for x in accept}
    up, down = set(), set()
    for g in svc.get("gems") or []:
        w = walk.get(g) or {}
        for u in w.get("up") or []:
            if u.get("lan") == ROUTER_LAN and not u.get("other_vid") and norm(u.get("gem_frame")) in olts:
                up.add((norm(u.get("frame")), norm(u.get("gem_frame"))))
        for d in w.get("down") or []:
            if d.get("lan") == ROUTER_LAN and not d.get("other_vid") and norm(d.get("frame")) in olts:
                down.add((norm(d.get("lan_frame")), norm(d.get("frame"))))
    # a router that sends untagged takes a priority-tagged frame back as its own (802.1Q: VID 0 carries no VLAN) — INFERENCE
    # about the router, so an untagged / prio mix is one shape (sudo's line: untagged up, VID 0 down)
    down |= {({"untagged": "prio", "prio": "untagged"}[r], o) for r, o in down if r in ("untagged", "prio")}
    return sorted("%s>%s" % p for p in up & down)


def vid_passes(walk, vid):
    """the GEMs a VID crosses untranslated BOTH ways between LAN 0 and the GEM (W1127: does a management VLAN reach the router
    when the module does not terminate it) -> sorted GEM ids"""
    v, out = norm(vid), set()
    for g, w in (walk or {}).items():
        up = any(u.get("lan") == ROUTER_LAN and norm(u.get("frame")) == v and norm(u.get("gem_frame")) == v
                 for u in w.get("up") or [])
        down = any(d.get("lan") == ROUTER_LAN and norm(d.get("frame")) == v and norm(d.get("lan_frame")) == v
                   for d in w.get("down") or [])
        if up and down:
            out.add(g)
    return sorted(out)


def summarise(res, probe=None):
    """one run's end state -> the scored view (counts + per service). probe (W1127) = {"vids": VIDs the walk names as their own
    classes, "olts": operator tags a `reach_alt` pair may carry} — the VLANs the tester's working line used"""
    if not res or res.get("verdict") != "RUN":
        return {"verdict": str((res or {}).get("verdict") or "no end state")[:240]}
    sm = res.get("service_map") or {}
    if not isinstance(sm, dict) or "unparseable" in sm:
        return {"verdict": "BROKEN PROBE: no readable Service Map"}
    probe = probe or {}
    walk, wwhy = walk_of(res, probe.get("vids") or ())
    svcs = []
    for s in sorted(sm.get("services") or [], key=lambda x: str(x.get("id"))):
        ani = s.get("ani") or {}
        row = {"id": s.get("id"), "role": s.get("role"), "delivered": s.get("delivered"),
               "olt_vids": sorted({norm(p.get("olt_vid")) for k in ("us", "ds") for p in s.get(k) or []}),
               "map_router_vids": sorted({norm(p.get("router_vid")) for k in ("us", "ds") for p in s.get(k) or []}),
               "mapper": ani.get("inst") if ani.get("class") == 130 else None}
        uni = s.get("role") == "unicast"
        row["reach"] = router_shapes(s, walk) if walk is not None and uni else (None if walk is None else [])
        if probe.get("olts") and walk is not None and uni:
            # the pairs a router could send when it knows the line's operator tag (the walk carries O, the Service Map does
            # not name it): what the router-side alternative reads
            row["reach_alt"] = sorted(set(router_shapes(s, walk, probe["olts"])) - set(row["reach"]))
        svcs.append(row)
    loc = sm.get("local") or {}
    uni = [s for s in svcs if s["role"] == "unicast"]
    out = {"verdict": "RUN", "walk": "ok" if walk is not None else "BROKEN: " + str(wwhy)[:200], "services": svcs,
           "provisioned": len(svcs), "unicast": len(uni), "delivered": sum(1 for s in svcs if s["delivered"] == "yes"),
           "reach": sum(1 for s in uni if s["reach"]) if walk is not None else None,
           "mgmt": {"vid": loc.get("mgmt_vid"), "delivered": loc.get("mgmt_delivered")},
           "answers_differ": len(((res.get("run") or {}).get("result_mismatch")) or []),
           # W1095: the persona omcid ran under (the serial's maker code chooses the stack; never a serial value)
           "persona": {k: (res.get("persona") or {}).get(k) for k in ("name", "stack", "maker_code")}}
    if probe.get("vids") and walk is not None:
        out["vid_passes"] = {str(v): vid_passes(walk, v) for v in sorted({int(x) for x in probe["vids"]})}
    return out


# ---- W1127 (TASKS #704): THE ANSWERS THE OLT ACTS ON. The replay feeds the OLT's RECORDED requests, so an OLT that would react to
# another answer (re-provision, reset the MIB, refuse) is not modelled: a session whose identity-only run ANSWERS differently in
# what an OLT is known to act on is not "worked unattended" but UNVERIFIED. The closed list (DATA only): the OMCC version (ONU2-G
# attr 2: Huawei OLTs reset the MIB on 0xa0 / 0x86 — W946, Laz's 2026-11-04 runs, fs_r647), the Huawei proprietary MEs 350 / 373
# (their Gets answered 4 before every reset of the loop — W1105 §1d), and the identity the owner types and the OLT matches (ONU-G
# vendor id / version, ONU2-G equipment id, the software image version). NOT in it: ONU2-G's vendor product code — it moves with
# the MIB template (every VEIP session's identity-only run answers another one, W1127) and no data shows an OLT acting on it.
# Read from every Get answer and MIB upload record of
# both runs (the runner's worker.json `replies`). D12: values are kept as digests salted per process (equal within one scoring,
# never a value in a file) except the OMCC version; a difference is printed as "value A" / "value B".
ACTED_ON = {7: {1: "software image version"}, 256: {1: "ONU-G vendor id", 2: "ONU-G version"},
            257: {1: "ONU2-G equipment id", 2: "ONU2-G OMCC version"}}
ACTED_ON_WHOLE = {350: "Huawei ME 350", 373: "Huawei ME 373"}     # no descriptor: the whole answer (result + content)
ACTED_ON_SHOWN = {(257, 2)}                                         # values printed (not identity)


_SALT = os.urandom(16)


def _dig(val):
    return hashlib.sha1(_SALT + bytes(val)).hexdigest()[:12]


def _tok(cls, attr, val):
    return ("0x" + val.hex()) if (cls, attr) in ACTED_ON_SHOWN else "h" + _dig(val)


def acted_on_of(replies):
    """{"cls:inst:attr" | "cls:inst:get|upload": [value tokens]} from a run's answers (hex from the message type, TCI dropped)"""
    lay, out = CG.me_layout(), {}

    def put(k, t):                                               # first-appearance order (the replies' order is the feed's)
        v = out.setdefault(k, [])
        if t not in v:
            v.append(t)

    def attrs(b, o, cls, inst, mask, end):
        for n in range(1, 17):
            if not mask & (0x8000 >> (n - 1)):
                continue
            if n not in lay.get(cls, {}):
                return
            size = lay[cls][n][0]
            if n in ACTED_ON.get(cls, {}) and o + size <= end:
                put("%d:%d:%d" % (cls, inst, n), _tok(cls, n, bytes(b[o:o + size])))
            o += size

    for r in replies or []:
        try:
            b = bytes.fromhex(r.get("reply") or "")
        except ValueError:
            continue
        if len(b) < 9:
            continue
        act, ext = b[0] & 0x1f, b[1] == 0x0b
        c0 = 8 if ext else 6
        end = min(len(b), c0 + int.from_bytes(b[6:8], "big")) if ext else min(len(b), c0 + 32)
        if act == 0x09:                                           # Get
            cls, inst = int.from_bytes(b[2:4], "big"), int.from_bytes(b[4:6], "big")
            if cls in ACTED_ON_WHOLE:
                put("%d:%d:get" % (cls, inst), "r%d:h%s" % (b[c0], _dig(b[c0:end])))
            elif cls in ACTED_ON:
                if b[c0]:
                    put("%d:%d:result" % (cls, inst), "r%d" % b[c0])
                attrs(b, c0 + (7 if ext else 3), cls, inst, int.from_bytes(b[c0 + 1:c0 + 3], "big"),
                      end if ext else min(len(b), c0 + 28))
        elif act == 0x0e:                                         # MIB upload next: one record (baseline) or several
            o = c0
            while o + 6 <= end:
                cls, inst = int.from_bytes(b[o:o + 2], "big"), int.from_bytes(b[o + 2:o + 4], "big")
                if o > c0 and cls == 0 and inst == 0:
                    break
                mask = int.from_bytes(b[o + 4:o + 6], "big")
                if cls in ACTED_ON_WHOLE:
                    put("%d:%d:upload" % (cls, inst), "h" + _dig(b[o:end]))
                    break                                         # no layout: nothing past it can be located
                if cls in ACTED_ON:
                    attrs(b, o + 6, cls, inst, mask, end)
                nxt = CG._zero_attrs(bytearray(b), o + 6, cls, mask, end)
                if not ext or nxt is None:
                    break
                o = nxt
    return dict(sorted(out.items()))


def acted_on_name(key):
    c, i, a = key.split(":")
    if a.isdigit():
        return "%s (ME %s inst %s)" % (ACTED_ON[int(c)][int(a)], c, i)
    if a == "result":
        return "ME %s inst %s Get result" % (c, i)
    return "%s inst %s (%s answer)" % (ACTED_ON_WHOLE[int(c)], i, "Get" if a == "get" else "MIB upload")


def answers_compare(unit_res, ident_res):
    """the answers the OLT acts on, unit run vs identity-only run -> {"read", "compared", "differ": [{what, unit, identity}]}
    (values only where ACTED_ON_SHOWN allows; a key one side never answered counts as a difference)"""
    ua, ia = (unit_res or {}).get("acted_on"), (ident_res or {}).get("acted_on")
    if ua is None or ia is None:
        return {"read": False, "why": "the run's answers were not read (%s)" % (
            "unit" if ua is None and ia is not None else "identity" if ia is None and ua is not None else "both sides")}
    def show(toks, letter):
        out = []
        for x in toks:
            m = re.fullmatch(r"r(\d+)(?::(h[0-9a-f]+))?", x)
            if x.startswith("0x"):
                out.append(x)
            elif m:
                out.append("result %s" % m.group(1) + (", content %s" % letter[m.group(2)] if m.group(2) else ""))
            else:
                out.append("value %s" % letter[x])           # a digest: the value itself is never written
        return out or ["not answered"]
    diff = []
    for k in sorted(set(ua) | set(ia)):
        u, i = ua.get(k) or [], ia.get(k) or []
        if set(u) != set(i):
            hs = []
            for h in (h for x in u + i for h in re.findall(r"h[0-9a-f]+", x)):
                if h not in hs:
                    hs.append(h)
            letter = {h: chr(ord("A") + n) if n < 26 else "#%d" % n for n, h in enumerate(hs)}
            diff.append({"what": acted_on_name(k), "unit": show(u, letter), "identity": show(i, letter)})
    return {"read": True, "compared": len(set(ua) | set(ia)), "differ": diff}


def setting_vids(uci):
    """the operator-side VIDs the tester's own uvlan / tvlan name (omng_intent.c's grammar: uvlan N | u; tvlan
    router[@p]:operator[@q],…)"""
    out = []
    u = (uci.get("uvlan") or "").strip()
    if re.match(r"^\d+$", u):
        out.append(("uvlan", u))
    for grp in (uci.get("tvlan") or "").split(","):
        _r, colon, o = grp.partition(":")
        o = o.split("@")[0].strip()
        if colon and re.match(r"^\d+$", o):
            out.append(("tvlan", o))
    return out


def internet_of(label, uci, unit):
    """which of the unit run's unicast services is the internet: {marked_by, spec, services}"""
    spec = (label or {}).get("internet")
    by = "label" if spec else None
    uni = [s for s in unit.get("services") or [] if s["role"] == "unicast"]
    if spec:
        k, v = next(iter(spec.items()))
        want = norm(v)
        if k == "olt_vid":
            hit = [s for s in uni if want in s["olt_vids"]]
        elif k == "router_vid":
            hit = [s for s in uni if want in s["map_router_vids"]]
        elif k == "vid":
            hit = [s for s in uni if want in s["olt_vids"] or want in s["map_router_vids"]]
        elif k == "mapper":
            hit = [s for s in uni if s["mapper"] == v]
        else:
            hit = []
            by = "label (unknown member %r)" % k
        return {"marked_by": by, "spec": spec, "services": sorted(s["id"] for s in hit)}
    vids = setting_vids(uci)
    if vids:
        want = {v for _k, v in vids}
        hit = [s for s in uni if want & set(s["olt_vids"])]
        return {"marked_by": "setting:" + "+".join(sorted({k for k, _v in vids})), "spec": {"olt_vid": sorted(want)},
                "services": sorted(s["id"] for s in hit)}
    return {"marked_by": None, "spec": None, "services": []}


def targets_of(unit, inet):
    """the services the verdict asks about: the internet's, else every unicast service the unit's run delivers to the router.
    W1127: the management VLAN is NOT a target — it is an owner feature (a host on the module, at the owner's request: Wacke's
    4015, his future TR-069 server), listed apart (`owner_features`), never in the denominator"""
    reaching = {s["id"] for s in unit.get("services") or [] if s["role"] == "unicast" and s["reach"]}
    # a marked service the tester's own run does not deliver to the router cannot be lost identity-only: not a target
    return sorted(t for t in inet["services"] if t in reaching) if inet["services"] else sorted(reaching)


def focus(pairs, spec):
    """W1127: the pairs of a MARKED internet service that carry what the mark names (`internet` spec: olt_vid -> the operator tag,
    router_vid -> the router frame, vid -> either side; mapper / none -> every pair), so a pair on ANOTHER VLAN of the same service
    never credits it (Laz 2026-11-04: bp:0x0004 carries 3346 and 3348; his line needed untagged>3346, and 3348>3348 alone had passed
    it); None when the mark names nothing the unit's pairs carry (no restriction: a mark is never made unsatisfiable)"""
    if not spec:
        return None
    k, v = next(iter(spec.items()))
    want = {norm(x) for x in (v if isinstance(v, list) else [v])}
    side = {"olt_vid": (1,), "router_vid": (0,), "vid": (0, 1)}.get(k)
    if side is None:
        return None
    got = {x for x in pairs if any(x.split(">")[i] in want for i in side)}
    return got or None


def target_ok(unit, other, t, spec=None):
    """does target t (a service id) reach the router in `other` as in `unit`: a service with a (router frame, operator tag) pair
    the unit's run also carries (the operator tag the tester's WORKING line used is what the OLT accepts); `spec` = the internet
    mark when t is the marked service (only the pairs it names count: focus)"""
    o = next((s for s in other.get("services") or [] if s["id"] == t), None)
    u = next(s for s in unit.get("services") or [] if s["id"] == t)
    up = set(u.get("reach") or [])
    up = focus(up, spec) or up
    return bool(set((o or {}).get("reach") or []) & up)


def works(unit, other, targets, specs=None):
    """-> (every target ok, [lost targets], {target: the pairs `other` carries with an operator tag the unit's run used — what
    the router could send instead: the walk's pairs on the service's own tags + (W1127) those on the probed operator tags});
    `specs` = {target: the internet mark} (focus)"""
    lost, alt = [], {}
    for t in targets:
        sp = (specs or {}).get(t)
        if target_ok(unit, other, t, sp):
            continue
        lost.append(t)
        u = next(s for s in unit["services"] if s["id"] == t)
        o = next((s for s in other.get("services") or [] if s["id"] == t), None) or {}
        up = set(u.get("reach") or [])
        uo = {p.split(">")[1] for p in (focus(up, sp) or up)}
        got = sorted(p for p in set(o.get("reach") or []) | set(o.get("reach_alt") or []) if p.split(">")[1] in uo)
        if got:
            alt[t] = got
    return not lost, lost, alt


def view_of(s):
    """the compared part of a summary (the control: identity == unit when nothing omcid reads was reset)"""
    if s.get("verdict") != "RUN":
        return s.get("verdict")
    return {"services": [{k: x.get(k) for k in ("id", "role", "delivered", "reach", "reach_alt", "olt_vids", "map_router_vids")}
                         for x in s["services"]], "mgmt": s["mgmt"]}


# ---- W1127 (TASKS #704): THE KPI CLASSES, best first. A session, a boot or a line is in exactly one; a boot / line takes the WORST
# class of its measured sessions (its sessions' classes are listed beside it when they differ).
# (W1131: "conditional" — omcid's passive trial over the candidate VLANs — is gone with the trial: omcid chooses no VLAN for the
# router's untagged frames any more)
KPI = ("solved from OMCI", "unverified (answer-sensitive)", "solved at run time from frames the line carries",
       "router-side alternative", "needs data no one sends")
NOT_MEASURABLE = "not measurable"
KPI_WHY = {
    KPI[0]: "identity-only, every target reaches the router as on the tester's line, and every answer the OLT acts on is the same",
    KPI[1]: "it passes in the replay, but an answer the OLT acts on differs (the replay feeds the recorded requests: the OLT's "
            "reaction to another answer is not modelled)",
    KPI[2]: "a run-time mechanism solves it from recorded / data-backed frames, its controls passing (the replay has no frame "
            "input yet: TASKS #704 step 4 — always 0 today)",
    KPI[3]: "the module cannot work it out, but a router tagging the line's VLAN itself reaches the service identity-only",
    KPI[4]: "neither: the information is on no frame the replay holds (an owner setting stays)"}
NM_CLASSES = ("no OMCI recording the replay can use", "no configuration in the report", "no provisioning reaching the router",
              "reset loop", "the frame walk could not read a side", "BROKEN PROBE", CR.SETTINGS_APART)


def label_lines(name, labels):
    """-> (line, unmeasurable label {class, source} or None) from corpus_labels.json (W1127)"""
    row = CR.label_for(name, labels) or {}
    line = next((x["line"] for x in row.get("lines") or [] if re.search(x["sessions"], name)), None)
    um = next(({"class": x["class"], "source": x.get("source")} for x in row.get("unmeasurable") or []
               if re.search(x["sessions"], name)), None)
    return line or row.get("line") or row.get("tester") or ("unlabelled: " + name), um


def boot_of(name, res):
    """the boot a session was recorded in: pon_watch names its run <UTC start>-<the first 8 hex digits of
    /proc/sys/kernel/random/boot_id> (pon_watch.c, the daemon's run directory), so two reports of ONE boot share the suffix (two
    logger runs, or one report sent twice). Read from the report's SUMMARY `run:` line, a household capture's own name; None =
    unknown (the session then counts as its own boot)"""
    m = re.search(r"\d{8}T\d{6}Z-([0-9a-f]{8})$", name)
    if name.startswith("household:") and m:
        return m.group(1)
    inp = (res or {}).get("inputs") or {}
    for p in (inp.get("recording"), inp.get("mib")):
        sm = os.path.join(os.path.dirname(p), "SUMMARY.txt") if p else None
        if sm and os.path.isfile(sm):
            m = re.search(r"^run: \d{8}T\d{6}Z-([0-9a-f]{8})\b", open(sm, errors="replace").read(), re.M)
            if m:
                return m.group(1)
    return None


def probe_of(unit):
    """the VLANs the tester's working line needed, probed by number in every walk of the session (W1127): every VID of the unit
    run's (router frame, operator tag) pairs + the management VLAN the unit terminates; `olts` = the operator tags alone"""
    pairs = [p for s in unit.get("services") or [] for p in s.get("reach") or []]
    olts = sorted({p.split(">")[1] for p in pairs if p.split(">")[1].isdigit()}, key=int)
    vids = {int(x) for p in pairs for x in p.split(">") if x.isdigit()}
    mg = unit.get("mgmt") or {}
    if mg.get("delivered") and str(mg.get("vid") or "").isdigit():
        vids.add(int(mg["vid"]))
    return {"vids": sorted(vids), "olts": olts}


def not_measurable(rec, cls, why, um):
    rec["verdict_685"] = {"verdict": "not measured", "why": why}
    rec["kpi"] = {"class": NOT_MEASURABLE, "sub": um["class"] if um else cls, "why": why}
    if um:
        rec["kpi"]["label"] = um.get("source")
        rec["kpi"]["scorer_saw"] = cls
    return rec


def score_session(name, unit_res, ident_res, keep_res, labels):
    """one session -> its record (no identity value in it)"""
    unit0 = summarise(unit_res)
    probe = probe_of(unit0) if unit0.get("verdict") == "RUN" else {"vids": [], "olts": []}
    # both sides walk the same classes (the probed VIDs too), so a difference is never the probe's
    unit = summarise(unit_res, probe) if probe["vids"] else unit0
    ident = summarise(ident_res, probe)
    cfg = (ident_res or {}).get("config") or {}
    label = CR.label_for(name, labels) or {}
    line, um = label_lines(name, labels)
    uci = ((unit_res or {}).get("inputs") or {}).get("uci") or {}
    rec = {"session": name, "household": name.startswith("household:"), "tester": label.get("tester"),
           "olt_vendor": label.get("olt_vendor"), "unit": unit, "identity": ident, "line": line,
           "boot": boot_of(name, unit_res or ident_res), "probed_vids": probe["vids"],
           "serial": (((unit_res or {}).get("run") or {}).get("serial") or {}).get("code"),
           "config": {"kept": cfg.get("kept", []), "rules_dropped": cfg.get("rules_dropped", []),
                      "reset": [{"key": r["key"], "omcid_reads": r.get("omcid_reads"),
                                 **({"value": r["value"]} if r.get("omcid_reads") else {})} for r in cfg.get("reset", [])]}}
    if unit.get("verdict") != "RUN" or ident.get("verdict") != "RUN":
        rec["internet"] = None
        why = "unit: %s · identity: %s" % (unit.get("verdict"), ident.get("verdict"))
        return not_measurable(rec, "BROKEN PROBE" if "BROKEN" in why else NM_CLASSES[0], why, um)
    st = (unit_res or {}).get("settings") or {}
    if st.get("state") == CR.SETTINGS_APART:
        # W1334 T37: a setting changed before the exchange and the report records only THAT it changed: both sides ran the
        # report's start settings, which the line did not run
        rec["internet"] = None
        return not_measurable(rec, NM_CLASSES[6], "%s before the exchange: %s (%s)" % (
            CR.SETTINGS_APART, ", ".join(st.get("not_recorded") or []), ", ".join(st.get("kinds") or [])), um)
    if not uci:
        # the report carries no `uci show gpon` (no BUILD): the unit side is not what the unit ran, so nothing compares
        rec["internet"] = None
        return not_measurable(rec, NM_CLASSES[1], "the report holds no gpon configuration (no BUILD): the unit run is not the "
                              "unit's", um)
    inet = internet_of(label, uci, unit)
    rec["internet"] = dict(inet, unit={t: next(s["reach"] for s in unit["services"] if s["id"] == t) for t in inet["services"]},
                           identity={t: next((s["reach"] for s in ident["services"] if s["id"] == t), None)
                                     for t in inet["services"]})
    if unit["reach"] is None or ident["reach"] is None:
        return not_measurable(rec, NM_CLASSES[4], "the frame walk could not read a side (unit %s · identity %s)" % (
            unit["walk"], ident["walk"]), um)
    read_reset = sorted(r["key"] for r in cfg.get("reset", []) if r.get("omcid_reads"))
    if not read_reset:
        rec["control"] = "SAME" if view_of(unit) == view_of(ident) else "NOISE"
    # W1127: the owner features — what the module terminates for the owner (a management VLAN), never a service target
    mg = unit.get("mgmt") or {}
    if mg.get("delivered"):
        v, im = str(mg.get("vid")), ident.get("mgmt") or {}
        gp = (ident.get("vid_passes") or {}).get(v) or []
        rec["owner_features"] = {"mgmt": {
            "vid": mg.get("vid"), "unit": "terminated on the module",
            "identity": "terminated on the module" if im.get("delivered") and str(im.get("vid")) == v else (
                "passes to the router (GEM %s)" % ",".join(map(str, gp)) if gp else "does not reach the router")}}
    rec["answers_acted_on"] = answers_compare(unit_res, ident_res)
    tg = targets_of(unit, inet)
    if not tg:
        return not_measurable(rec, NM_CLASSES[2], "no service reaches the router with the tester's settings either" + (
            "" if not inet["marked_by"] else " (the %s mark names %s)" % (inet["marked_by"], inet["services"] or "no service")),
            um)
    specs = {t: inet.get("spec") for t in tg if t in (inet.get("services") or [])}
    ok, lost, alt = works(unit, ident, tg, specs)
    rec["targets"] = tg
    rec["targets_ok"] = {"unit": len(tg), "identity": len(tg) - len(lost)}
    ans = rec["answers_acted_on"]
    if ok:
        rec["verdict_685"] = {"verdict": "worked unattended"}
        if ans.get("read") and not ans["differ"]:
            rec["kpi"] = {"class": KPI[0]}
        else:
            rec["kpi"] = {"class": KPI[1], "why": "; ".join("%s: %s -> %s" % (d["what"], ",".join(d["unit"]),
                                                                               ",".join(d["identity"]))
                                                             for d in ans.get("differ") or []) or ans.get("why")}
        return rec
    # which reset option, put back ALONE (a --keep run), restores each lost target; where none does, which PAIR (a
    # `--keep A --keep B` run, keep/<A>+<B>) — the smallest set that restores it is named, its alternatives joined by "|"
    tried, by_size = [], {t: {} for t in lost}
    for k in sorted(keep_res or {}, key=lambda x: (x.count("+"), x)):
        parts = k.split("+")
        if not all(x in read_reset for x in parts):
            continue
        ks = summarise(keep_res[k], probe)
        tried.append(k)
        okr = ks.get("verdict") == "RUN" and ks.get("reach") is not None
        rec["targets_ok"]["keep:" + k] = sum(1 for t in tg if okr and target_ok(unit, ks, t, specs.get(t)))
        if "owner_features" in rec:
            km = ks.get("mgmt") or {}
            rec["owner_features"]["mgmt"]["keep:" + k] = bool(okr and km.get("delivered") and str(km.get("vid")) ==
                                                              str(mg.get("vid")))
        for t in lost:
            if okr and target_ok(unit, ks, t, specs.get(t)):
                by_size[t].setdefault(len(parts), []).append(k)
    restored = {t: by_size[t][min(by_size[t])] if by_size[t] else [] for t in lost}
    whole = all(restored[t] for t in lost)
    need = sorted({"|".join(restored[t]) for t in lost if restored[t]})
    v = {"verdict": "the user had to set %s" % (" + ".join(need) if whole else "?" if not tried else
                                                " + ".join(need + ["more than %s" % (
                                                    "one option" if not any("+" in k for k in tried) else "two options")])),
         "had_to_set": need if whole else [], "restored_by": restored, "tried": tried, "lost": lost}
    if alt:
        v["router_alternative"] = alt
    if not tried:
        v["why"] = "no --keep run for this session's reset options (%s)" % (read_reset or "none omcid reads")
    elif not whole:
        v["why"] = "no tried option set restores %s" % ", ".join(t for t in lost if not restored[t])
    rec["verdict_685"] = v
    # W1127: per lost target, the class a run-time mechanism or the router could still reach; the session takes the worst
    per = {t: lost_class(next(s for s in unit["services"] if s["id"] == t), alt.get(t)) for t in lost}
    worst = max(per.values(), key=lambda x: KPI.index(x["class"]))
    rec["kpi"] = {"class": worst["class"], "why": worst["why"], "per_target": per}
    if ans.get("differ"):       # said beside the class: the identity-only run would also answer the OLT differently
        rec["kpi"]["why"] += "; and an answer the OLT acts on differs (%s)" % "; ".join(
            "%s %s -> %s" % (d["what"], ",".join(d["unit"]), ",".join(d["identity"])) for d in ans["differ"])
    return rec


def lost_class(u, alt_pairs):
    """a target identity-only does not reach -> {class, why}: ROUTER-SIDE ALTERNATIVE when the identity-only run carries a pair
    on the line's operator tag (`alt_pairs`); else NEEDS DATA NO ONE SENDS"""
    if alt_pairs:
        return {"class": KPI[3], "why": "a router sending %s reaches it identity-only" % ",".join(alt_pairs)}
    return {"class": KPI[4], "why": "operator tag %s: in nothing the identity-only state carries, and not reached by a router "
            "tagging it" % ",".join(sorted({p.split(">")[1] for p in u.get("reach") or []}))}


def pair_needs(doc):
    """{"A+B": [session…]}: for every session with a lost target no single --keep run restored, each pair of its reset
    options omcid reads (the second bisection pass)"""
    need = {}
    for n, r in doc["sessions"].items():
        v = r["verdict_685"]
        if not v["verdict"].startswith("the user had to set") or v.get("had_to_set") or not v.get("tried"):
            continue
        keys = sorted(x["key"] for x in r["config"]["reset"] if x.get("omcid_reads"))
        for i, a in enumerate(keys):
            for b in keys[i + 1:]:
                need.setdefault(a + "+" + b, []).append(n)
    return need


def load_runs(out):
    """{mode: {session: result}} from out/unit, out/identity and out/keep/<KEY>"""
    def one(d, answers=False):
        r = {}
        for f in sorted(glob.glob(os.path.join(d, "*.json"))):
            try:
                x = jload(f)
            except ValueError:
                continue
            if isinstance(x, dict) and "session" in x:
                r[x["session"]] = x
                # W1127: the answers the OLT acts on, from the worker's whole answers (absent = not read: never a pass)
                w = os.path.join(d, "work", CR.safe(x["session"]), "worker.json")
                if answers and x.get("verdict") == "RUN" and os.path.isfile(w):
                    try:
                        x["acted_on"] = acted_on_of(jload(w).get("replies"))
                    except ValueError:
                        pass
        return r
    runs = {"unit": one(os.path.join(out, "unit"), True), "identity": one(os.path.join(out, "identity"), True), "keep": {}}
    for d in sorted(glob.glob(os.path.join(out, "keep", "*"))):
        if os.path.isdir(d):
            runs["keep"][os.path.basename(d)] = one(d)
    return runs


def tree_commit(out, trees=None):
    for p in ([os.path.join(trees, "head", "COMMIT")] if trees else []) + [os.path.join(out, "trees", "head", "COMMIT")]:
        if os.path.isfile(p):
            return open(p).read().strip()
    return None


def kpi_rollup(sess, by):
    """W1127: the KPI per file, per boot or per line -> {"counts": {class: n}, "groups": {group: {class, sessions, mixed}}}; a
    group takes the WORST class of its measured sessions (KPI order), NOT_MEASURABLE only when none of them is measured"""
    groups = {}
    for n, r in sorted(sess.items()):
        g = n if by == "file" else (r.get("boot") or "session:" + n) if by == "boot" else r.get("line") or n
        groups.setdefault(g, []).append((n, r["kpi"]["class"]))
    out = {}
    for g, xs in sorted(groups.items()):
        meas = [c for _n, c in xs if c != NOT_MEASURABLE]
        cls = max(meas, key=KPI.index) if meas else NOT_MEASURABLE
        out[g] = {"class": cls, "sessions": [n for n, _c in xs], "mixed": sorted(set(meas), key=KPI.index)
                  if len(set(meas)) > 1 else []}
    counts = {c: sum(1 for x in out.values() if x["class"] == c) for c in KPI + (NOT_MEASURABLE,)}
    return {"counts": counts, "measured": sum(counts[c] for c in KPI), "groups": out}


def score(out, labels, commit=None):
    runs = load_runs(out)
    names = sorted(set(runs["unit"]) | set(runs["identity"]))
    sess = {}
    for n in names:
        keep = {k: v.get(n) for k, v in runs["keep"].items() if n in v}
        sess[n] = score_session(n, runs["unit"].get(n), runs["identity"].get(n), keep, labels)
    tot = {"sessions": len(sess), "measured": 0, "worked_unattended": 0, "had_to_set": {}, "not_measured": 0,
           "noise": sorted(n for n, r in sess.items() if r.get("control") == "NOISE"),
           "internet_marked": sum(1 for r in sess.values() if (r.get("internet") or {}).get("services")),
           "untagged_router_reaches_internet": {"unit": 0, "identity": 0}, "targets": {"unit": 0, "identity": 0}}
    for m in ("unit", "identity"):
        tot[m] = {k: sum((r[m].get(k) or 0) for r in sess.values() if r[m].get("verdict") == "RUN")
                  for k in ("provisioned", "unicast", "delivered", "reach")}
        tot[m]["mgmt_delivered"] = sum(1 for r in sess.values() if (r[m].get("mgmt") or {}).get("delivered"))
    for r in sess.values():
        v = r["verdict_685"]["verdict"]
        if v == "not measured":
            tot["not_measured"] += 1
            continue
        tot["measured"] += 1
        tot["targets"]["unit"] += r["targets_ok"]["unit"]
        tot["targets"]["identity"] += r["targets_ok"]["identity"]
        if v == "worked unattended":
            tot["worked_unattended"] += 1
        else:
            key = v[len("the user had to set "):]
            tot["had_to_set"][key] = tot["had_to_set"].get(key, 0) + 1
        # an untagged router reaches the internet: an untagged>O pair with an operator tag O the tester's working line used
        inet = r.get("internet") or {}
        for m in ("unit", "identity"):
            if any(x.startswith("untagged>") and x.split(">")[1] in {p.split(">")[1] for p in inet["unit"].get(t) or []}
                   for t, sh in (inet.get(m) or {}).items() for x in sh or []):
                tot["untagged_router_reaches_internet"][m] += 1
    # W1127: the KPI (per file / boot / line), the unmeasurable sessions by why, the owner features — none in the denominator
    tot["kpi"] = {by: kpi_rollup(sess, by) for by in ("file", "boot", "line")}
    nm = {}
    for n, r in sorted(sess.items()):
        if r["kpi"]["class"] == NOT_MEASURABLE:
            nm.setdefault(r["kpi"]["sub"], []).append(n)
    tot["not_measurable"] = nm
    tot["owner_features"] = {n: r["owner_features"] for n, r in sorted(sess.items()) if r.get("owner_features")}
    return {"format": FORMAT, "commit": commit, "identity_keys": list(CR.IDENTITY_KEYS), "router_lan": ROUTER_LAN,
            "kpi_classes": {c: KPI_WHY[c] for c in KPI}, "totals": tot, "sessions": sess}


def fmt_reach(s):
    if s.get("verdict") != "RUN":
        return "NOT RUN"
    return "%s/%s" % (s["reach"] if s["reach"] is not None else "?", s["unicast"]) + (" +mgmt" if s["mgmt"]["delivered"] else "")


def serial_cell(r):
    """W1095: the table's `serial (stack)` cell — the serial's maker code and the persona stack omcid ran under (the identity
    side's, else the unit side's)"""
    ps = ((r["identity"].get("persona") or {}).get("stack") or (r["unit"].get("persona") or {}).get("stack"))
    return "%s (%s)" % (r.get("serial") or "-", ps or "-")


def kpi_cell(r):
    k = r["kpi"]
    if k["class"] == NOT_MEASURABLE:
        return "not measurable: %s" % k["sub"]
    return k["class"] + (" — %s" % k["why"] if k.get("why") else "")


def acted_cell(r):
    a = r.get("answers_acted_on")
    if not a:
        return "-"
    if not a.get("read"):
        return "not read"
    if not a["differ"]:
        return "same (%d)" % a["compared"]
    return "; ".join("%s %s -> %s" % (d["what"], ",".join(d["unit"]), ",".join(d["identity"])) for d in a["differ"])


def table(doc):
    t = doc["totals"]
    k = t["kpi"]
    o = ["# Identity-only corpus replay (corpus_identity.py, W1080 / W1127) - commit %s" % doc["commit"], "",
         "## The KPI (TASKS #704): a file, a boot or a line in exactly one class; a boot / line takes the worst class of its "
         "measured sessions. Not measurable, the owner features (a management VLAN the module terminates) and nothing else "
         "stay out of the denominator.", "",
         "| | measured | " + " | ".join(KPI) + " | not measurable |", "|---|---|" + "---|" * (len(KPI) + 1)]
    for by, name in (("file", "files"), ("boot", "boots"), ("line", "lines")):
        o.append("| %s | %d | %s | %d |" % (name, k[by]["measured"], " | ".join(str(k[by]["counts"][c]) for c in KPI),
                                           k[by]["counts"][NOT_MEASURABLE]))
    o += ["", "Classes: " + " · ".join("**%s** = %s" % (c, doc["kpi_classes"][c]) for c in KPI), "",
          "## Per line", "", "| line | class | sessions (boots) | the classes inside |", "|---|---|---|---|"]
    for g, x in k["line"]["groups"].items():
        boots = {doc["sessions"][n].get("boot") or n for n in x["sessions"]}
        o.append("| %s | %s | %d (%d) | %s |" % (g, x["class"], len(x["sessions"]), len(boots), ", ".join(x["mixed"]) or "-"))
    o += ["", "## Not measurable (out of the denominator)", ""]
    for c, ns in sorted(t["not_measurable"].items()):
        o.append("- **%s** (%d): %s" % (c, len(ns), ", ".join(ns)))
    o += ["", "## Owner features (out of the denominator)", ""]
    for n, f in t["owner_features"].items():
        m = f.get("mgmt") or {}
        o.append("- %s: management VLAN %s — with the settings %s; identity-only %s" % (n, m.get("vid"), m.get("unit"),
                                                                                       m.get("identity")))
    if not t["owner_features"]:
        o.append("- none")
    o += ["", "## Per session", "",
          "reach = unicast services a router on LAN 0 reaches both ways (frame walk) / unicast services provisioned; internet "
          "shapes = the router frames that reach the marked internet service; answers≠rec = result codes unlike the unit's "
          "recorded ones (unit / identity); answers the OLT acts on = unit run -> identity-only run; probed = the VLANs the "
          "line needed, walked by number.", "",
          "| session | line | boot | OLT | serial (stack) | services (unicast) | reach with settings | reach identity-only "
          "| internet: settings -> identity | answers≠rec | answers the OLT acts on | probed | KPI class | #685 verdict "
          "| reset (omcid reads) |", "|---|" * 15]
    for n, r in sorted(doc["sessions"].items()):
        u, i = r["unit"], r["identity"]
        inet = r.get("internet") or {}
        ish = "; ".join("%s: %s -> %s" % (x, ",".join(inet["unit"][x]) or "-", ",".join(inet["identity"][x] or []) or "-")
                        for x in inet.get("services") or []) or ("(%s names none)" % inet["marked_by"]
                                                                 if inet.get("marked_by") else "-")
        v = r["verdict_685"]
        vt = v["verdict"] + ((" (router alt: %s)" % "; ".join("%s %s" % (a, ",".join(x)) for a, x in
                                                               v["router_alternative"].items())) if v.get("router_alternative")
                             else "") + (" [control %s]" % r["control"] if r.get("control") else "")
        rs = ", ".join(x["key"] for x in r["config"]["reset"] if x.get("omcid_reads")) or "-"
        o.append("| %s | %s | %s | %s | %s | %s | %s | %s | %s | %s | %s | %s | %s | %s | %s |" % (
            n, r.get("line") or "-", r.get("boot") or "-", r.get("olt_vendor") or "?", serial_cell(r),
            "%s (%s)" % (u.get("provisioned", "-"), u.get("unicast", "-")), fmt_reach(u), fmt_reach(i), ish,
            "%s/%s" % (u.get("answers_differ", "-"), i.get("answers_differ", "-")), acted_cell(r),
            ",".join(map(str, r.get("probed_vids") or [])) or "-", kpi_cell(r), vt, rs))
    o += ["", "**Totals (W1080's axis)**: %d sessions, %d measured: %d worked unattended; had to set %s; %d not measured. "
          "Targets reached identity-only: %d of %d. Reach (unit / identity): %s / %s of %s / %s unicast. Untagged router "
          "reaches the internet: %d / %d. Noise controls: %s." % (
              t["sessions"], t["measured"], t["worked_unattended"],
              ", ".join("%s x%d" % kv for kv in sorted(t["had_to_set"].items())) or "nothing", t["not_measured"],
              t["targets"]["identity"], t["targets"]["unit"],
              t["unit"]["reach"], t["identity"]["reach"], t["unit"]["unicast"], t["identity"]["unicast"],
              t["untagged_router_reaches_internet"]["unit"], t["untagged_router_reaches_internet"]["identity"],
              ", ".join(t["noise"]) or "none")]
    return "\n".join(o) + "\n"


def write_results(doc, out, json_path=None, table_path=None):
    jp = json_path or os.path.join(out, "identity_only.json")
    tp = table_path or os.path.join(out, "identity_only.md")
    with open(jp, "w") as f:
        f.write(json.dumps(doc, indent=1, sort_keys=True) + "\n")
    with open(tp, "w") as f:
        f.write(table(doc))
    return jp, tp


# ------------------------------------------------------------------------------------------------------------------- run
def inside_repo(path, repo):
    p, r = os.path.realpath(path), os.path.realpath(repo)
    return p == r or p.startswith(r + os.sep)


def household_dirs(hg):
    out = []
    for g in sorted(glob.glob(os.path.join(hg, "*.json"))) if hg and os.path.isdir(hg) else []:
        try:
            rec = jload(g)["inputs"]["recording"]
        except (ValueError, KeyError, TypeError):
            continue
        d = os.path.dirname(rec)
        if os.path.isdir(d) and d not in out:
            out.append(d)
    return out


def runner(args, log):
    os.makedirs(os.path.dirname(log), exist_ok=True)
    with open(log, "w") as lg:
        pr = CR.spawn_tied([sys.executable, "-I", RUNNER] + args, stdout=lg, stderr=subprocess.STDOUT)
        pr.wait()
    return pr.returncode


def cmd_run(a, labels):
    hh = [] if a.no_household else household_dirs(a.household_goldens)
    if hh and inside_repo(a.out, a.repo):
        raise Usage("--out %s is inside the repository and the run holds household sessions (D12: their results stay out "
                    "of the repository) — pick a scratch directory, or --no-household" % a.out)
    os.makedirs(a.out, exist_ok=True)
    trees = a.trees
    if not trees:
        trees = os.path.join(a.out, "trees")
        if os.path.isdir(os.path.join(trees, "head")):
            shutil.rmtree(os.path.join(trees, "head"))
        rc = runner(["prepare", "--trees", trees, "--labels", "head", "--repo", a.repo], os.path.join(a.out, "prepare.log"))
        if rc != 0:
            print("corpus_identity: BROKEN PROBE: corpus_run prepare rc %d (%s)" % (rc, os.path.join(a.out, "prepare.log")))
            return 2
    hargs = sum((["--household", d] for d in hh), [])
    com = ["--trees", trees, "--image", "head", "--repo", a.repo, "--jobs", str(a.jobs)] + hargs
    worst = 0
    for mode in ("unit", "identity"):
        d = os.path.join(a.out, mode)
        if os.path.isdir(d):
            shutil.rmtree(d)
        t0 = time.time()
        rc = runner(["run", "--config", mode, "--out", d] + com + a.sessions, d + ".log")
        print("corpus_identity: %s run rc %d, %.0f s" % (mode, rc, time.time() - t0), flush=True)
        worst = max(worst, rc)
    kd = os.path.join(a.out, "keep")
    if os.path.isdir(kd):
        shutil.rmtree(kd)
    if not a.no_bisect:
        worst = max(worst, bisect(a.out, labels, com))
    return finish(a.out, labels, trees, worst)


def profile_verdict(rec):
    """W1203: a scored unit / profile pair -> (not_worse, why) — not worse = every target of the unit's run reaches the router
    with the profile by an F>O pair the unit's run carries; not measurable / BROKEN = not shown, so False"""
    k = rec.get("kpi") or {}
    if k.get("class") == NOT_MEASURABLE:
        return False, "not measurable: %s" % (k.get("why") or k.get("sub"))
    v = rec.get("verdict_685") or {}
    tok = rec.get("targets_ok") or {}
    if v.get("verdict") == "worked unattended":
        ans = rec.get("answers_acted_on") or {}
        extra = ("; an answer the OLT acts on differs: %s" % "; ".join(
            "%s %s -> %s" % (d["what"], ",".join(d["unit"]), ",".join(d["identity"])) for d in ans.get("differ") or [])
                 if ans.get("differ") else "" if ans.get("read") else "; the answers the OLT acts on were not read")
        return True, "every service the unit's run delivers reaches the router with the profile (%d of %d)%s" % (
            tok.get("identity", 0), tok.get("unit", 0), extra)
    return False, "with the profile %d of the %d service(s) the unit's run delivers reach the router (lost: %s)" % (
        tok.get("identity", 0), tok.get("unit", 0), ", ".join(map(str, v.get("lost") or [])) or "?")


# THE PRODUCT'S IMPORTER (W1334 part R3b): an export is installed exactly as a unit installs it — `omng profile import FILE
# --install-only --json`, the tree's own MIPS build, in an image box (tools/image_box.py: the image's libraries, the tree's
# library over /usr/share/omci-ng, the tree's omcid as THE LOADER at /usr/sbin/omcid) — and the one file it writes
# (/etc/omci-ng/models/x_<name>.json) is what the replay installs at the same path. Never a file this tool writes itself (until
# R3b the profile mode copied the pair into r682 / r683's directory, which omcid no longer reads, and died there).
FAKE_ENV = "#!/bin/sh\necho bootdelay=3\n"     # the boot loader's settings: no credential of any unit (the reports hold none)


class AppletRefused(Exception):
    """the applet's import refuses the export (its rc 3 / 4): the reason, in the applet's words"""


class AppletBroken(Exception):
    """the applet could not be run, or answered outside its contract"""


def image_rootfs(big):
    """the image root whose libraries the MIPS programs run on (the profile suite's PF_ROOTFS)"""
    return os.path.join(big, "openwrt-build", "openwrt", "build_dir", "target-mips_24kc_musl", "root-lantiq")


def applet_install(export, omng, omcid, top, onu, work, rootfs):
    """THE PRODUCT'S IMPORT of `export` into a scratch unit: `omng profile import EXPORT --install-only --json` (omng = a MIPS
    build; omcid = THE LOADER the applet runs: a MIPS build, or a stand-in script; top = the omci-utils-ng tree whose library
    build/ and templates src/presets/persona are the unit's /usr/share/omci-ng; onu = the unit's gpon.onu options, which the
    applet's credential scan reads) -> (name, the installed file copied to WORK/installed/<name>.json, the answer).
    AppletRefused: the applet refuses it (rc 3: the file, its size, the loader; rc 4: the credential scan); AppletBroken: it
    could not run, or its answer is outside its contract (src/profile/pf.h)"""
    sys.path.insert(0, os.path.join(HERE, ".."))
    from image_box import ImageBox, BoxBroken
    for what, p in (("the applet (MIPS omng)", omng), ("the loader (omcid)", omcid),
                    ("the library", os.path.join(top, "build", "personas.json")),
                    ("the image's root", os.path.join(rootfs, "bin", "busybox"))):
        if not os.path.exists(p):
            raise AppletBroken("%s is absent: %s" % (what, p))
    if os.path.isdir(work):
        shutil.rmtree(work)
    lib = os.path.join(work, "lib")
    os.makedirs(lib)
    shutil.copyfile(os.path.join(top, "build", "personas.json"), os.path.join(lib, "personas.json"))
    for sub in ("oem_tables", "mib_rows"):
        if os.path.isdir(os.path.join(top, "build", sub)):
            shutil.copytree(os.path.join(top, "build", sub), os.path.join(lib, sub))
    shutil.copytree(os.path.join(top, "src", "presets", "persona"), os.path.join(lib, "persona"))
    fw = os.path.join(work, "fw_printenv")
    with open(fw, "w") as f:
        f.write(FAKE_ENV)
    os.chmod(fw, 0o755)
    os.makedirs(os.path.join(work, "box"))
    try:
        box = ImageBox(rootfs, extra_binds=[(omng, "/usr/sbin/omng"), (omcid, "/usr/sbin/omcid"), (lib, "/usr/share/omci-ng"),
                                            (fw, "/usr/sbin/fw_printenv")], work=os.path.join(work, "box"), netns=True)
    except BoxBroken as e:
        raise AppletBroken("no image box: %s" % e)
    try:
        # (a value UCI cannot hold in one quoted word — a quote, a line break — is left out: the scan reads the unit's
        #  credentials, which a report never holds)
        lines = ["config gpon 'onu'"] + ["\toption %s '%s'" % (k, v) for k, v in sorted(onu.items())
                                         if not re.search(r"['\n]", str(v))]
        box.write("etc/config/gpon", "\n".join(lines) + "\n")
        os.makedirs(box.p("etc/omci-ng"), exist_ok=True)
        if os.path.isdir(os.path.join(rootfs, "etc", "mibs")):
            shutil.copytree(os.path.join(rootfs, "etc", "mibs"), box.p("etc/mibs"), dirs_exist_ok=True)
        with open(export, encoding="utf-8", errors="replace") as f:
            box.write("tmp/import.ontprofile.json", f.read())
        r = box.run("/usr/sbin/omng profile import /tmp/import.ontprofile.json --install-only --json", timeout=300)
        try:
            ans = json.loads(r.stdout) if (r.stdout or "").strip() else None
        except ValueError:
            ans = None
        why = (ans or {}).get("error") or (r.stderr or "").strip()[-300:]
        if r.returncode in (3, 4):
            raise AppletRefused(why)
        name = (ans or {}).get("name") if isinstance(ans, dict) else None
        if r.returncode != 0 or not isinstance(ans, dict) or ans.get("ok") is not True or \
                not re.match(r"^x_[a-z0-9_]+$", str(name)) or ans.get("file") != "/etc/omci-ng/models/%s.json" % name:
            raise AppletBroken("omng profile import --install-only answered rc %s: %s (%s)" % (
                r.returncode, (r.stdout or "").strip()[:300], why))
        got = box.p(ans["file"].lstrip("/"))
        if not os.path.isfile(got):
            raise AppletBroken("the applet says it installed %s, and the unit holds no such file" % ans["file"])
        os.makedirs(os.path.join(work, "installed"))
        dst = os.path.join(work, "installed", name + ".json")
        shutil.copyfile(got, dst)
        return name, dst, ans
    finally:
        box.close()


def profile_replay_args(uci, onu_b, xname, installed):
    """the profile run's corpus_run arguments: the unit's options (`uci`) less every option of what the OLT sees (`onu_b` is
    what is left), the trial's one write (src/profile/pf.h: an import types gpon.onu.persona = the installed name, nothing
    else) and the file the applet installed, laid where it installed it -> (unset, sets, args)"""
    onu_b = dict(onu_b, persona=xname)
    unset = sorted(k for k in uci if k not in onu_b)
    sets = ["%s=%s" % (k, v) for k, v in sorted(onu_b.items()) if uci.get(k) != v]
    return unset, sets, sum((["--unset", k] for k in unset), []) + sum((["--set", x] for x in sets), []) + \
        ["--local-profile", installed]


def profile_not_run(pres, xname):
    """why the profile's replay did NOT run the imported model, or None: its run record's persona must name it and be an
    installed model (base.local) — a replay that ran another model measured that model"""
    pe = (pres or {}).get("persona") or {}
    if pres and pres.get("verdict") == "RUN" and (pe.get("name") != xname or pe.get("local") is not True):
        return "the profile's replay ran %s (an installed model: %s), not the imported %s" % (pe.get("name"), pe.get("local"),
                                                                                             xname)
    return None


def cmd_profile(a, labels):
    """W1203 (W1189 §1.7): the contributor's session replayed with his export imported — D/profile_check.json"""
    if len(a.sessions) != 1:
        raise Usage("profile wants exactly one SESSION (the contributor's report directory name)")
    if not a.profile or not os.path.isfile(a.profile):
        raise Usage("profile wants --profile EXPORT (an export document, <name>.ontprofile.json)")
    s = a.sessions[0]
    try:
        doc = jload(a.profile)
    except (OSError, ValueError) as e:
        raise Usage("--profile %s is not JSON: %s" % (a.profile, e))
    if not isinstance(doc, dict) or doc.get("format") != 4 or doc.get("kind") != "export":
        raise Usage("--profile %s is not a profile export (format 4, kind export)" % a.profile)
    hh = [] if a.no_household else household_dirs(a.household_goldens)
    if s.startswith("household:") and inside_repo(a.out, a.repo):
        raise Usage("--out %s is inside the repository and the session is a household one (D12)" % a.out)
    os.makedirs(a.out, exist_ok=True)
    res_path = os.path.join(a.out, "profile_check.json")
    if os.path.exists(res_path):
        os.unlink(res_path)
    RT = _load("profile_roundtrip")
    # the session first (cheap; nothing built or prepared for a session the corpus lacks): a replay that cannot run shows nothing,
    # so the answer is NOT not-worse, with its reason in the result file the intake reads
    inv = {i["session"]: i for i in CR.inventory(os.path.join(a.repo, "port_scoping", "tester_logs"), hh)}
    if s not in inv:
        why = "the corpus holds no session %s (a report filed under port_scoping/tester_logs, or household:<capture>)" % s
        json.dump({"session": s, "unit": None, "profile": None, "not_worse": False, "why": why}, open(res_path, "w"), indent=1,
                  sort_keys=True)
        print("corpus_identity: %s" % why)
        return 1

    def broken(why):
        json.dump({"session": s, "unit": None, "profile": None, "not_worse": False, "why": "BROKEN PROBE: " + why},
                  open(res_path, "w"), indent=1, sort_keys=True)
        print("corpus_identity: BROKEN PROBE: %s" % why)
        return 2
    try:
        binary = RT.build(os.path.join(a.out, "profile_rt"))
    except RT.Broken as e:
        return broken(str(e))
    trees = a.trees
    if not trees:
        trees = os.path.join(a.out, "trees")
        if os.path.isdir(os.path.join(trees, "head")):
            shutil.rmtree(os.path.join(trees, "head"))
        rc = runner(["prepare", "--trees", trees, "--labels", "head", "--repo", a.repo], os.path.join(a.out, "prepare.log"))
        if rc != 0:
            return broken("corpus_run prepare rc %d (%s)" % (rc, os.path.join(a.out, "prepare.log")))
    tree = os.path.join(trees, "head")
    top = os.path.join(tree, "omci-utils-ng")
    big = CR.big_of(a.repo)
    # THE PRODUCT'S IMPORTER of the replayed tree: its own MIPS omng and omcid (the loader), built in the prepared tree
    mk = os.path.join(a.out, "applet_build.log")
    with open(mk, "w") as f:
        r = subprocess.run(["make", "-C", top, "-j4", "BIG=" + big, "build/mips/omng", "build/mips/omcid"], stdout=f,
                           stderr=subprocess.STDOUT)
    if r.returncode != 0:
        return broken("the tree's applet and loader did not build (make rc %d, %s)" % (r.returncode, mk))
    # the session's unit configuration (the runner's --config unit), the options of what the OLT sees removed
    reads = CR.omcid_reads(tree)
    uci, _r, _rec = CR.config_of(inv[s], "unit", (), (), None, reads)
    _rc, out, _e = RT.run(binary, ["olt-keys"], "olt-keys")
    olt = set(out.split())
    if not olt:
        return broken("profile_rt olt-keys printed no key")
    onu_b = {k: v for k, v in uci.items() if "gpon.onu." + k not in olt}
    try:
        xname, installed, _ans = applet_install(os.path.abspath(a.profile), os.path.join(top, "build", "mips", "omng"),
                                                os.path.join(top, "build", "mips", "omcid"), top, onu_b,
                                                os.path.join(a.out, "applet"), image_rootfs(big))
    except AppletRefused as e:
        json.dump({"session": s, "unit": None, "profile": None, "not_worse": False,
                   "why": "the applet's import refuses the export: %s" % e}, open(res_path, "w"), indent=1, sort_keys=True)
        print("corpus_identity: the applet's import refuses the export: %s" % e)
        return 1
    except AppletBroken as e:
        return broken(str(e))
    unset, sets, pargs = profile_replay_args(uci, onu_b, xname, installed)
    hargs = sum((["--household", d] for d in hh), []) if s.startswith("household:") else []
    com = ["--trees", trees, "--image", "head", "--repo", a.repo, "--jobs", "1", "--config", "unit"] + hargs
    for mode, extra in (("unit", []), ("identity", pargs)):
        d = os.path.join(a.out, mode)
        if os.path.isdir(d):
            shutil.rmtree(d)
        t0 = time.time()
        rc = runner(["run", "--out", d] + com + extra + [s], d + ".log")
        print("corpus_identity: %s run rc %d, %.0f s" % ("profile" if mode == "identity" else mode, rc, time.time() - t0),
              flush=True)
    runs = load_runs(a.out)
    ures, pres = runs["unit"].get(s), runs["identity"].get(s)
    rec = score_session(s, ures, pres, {}, labels)
    ok, why = profile_verdict(rec)
    pe = (pres or {}).get("persona") or {}
    miss = profile_not_run(pres, xname)
    if miss:
        ok, why = False, miss
    out_doc = {"session": s, "profile": {"name": xname, "based_on": (doc.get("based_on") or {}).get("name"),
                                         "replay": rec.get("identity"), "persona": pe},
               "unit": {"replay": rec.get("unit"), "persona": (ures or {}).get("persona")},
               "not_worse": ok, "why": why, "kpi": rec.get("kpi"), "answers_acted_on": rec.get("answers_acted_on"),
               "targets": rec.get("targets"), "targets_ok": rec.get("targets_ok"),
               "changes": {"unset": unset, "set": [x.split("=", 1)[0] for x in sets]}}
    json.dump(out_doc, open(res_path, "w"), indent=1, sort_keys=True, default=str)
    print("corpus_identity: profile %s on %s: %s — %s" % (xname, s, "NOT WORSE" if ok else "WORSE / NOT SHOWN", why))
    return 0 if ok else 1


def bisect(out, labels, com):
    """the --keep runs a failing session still lacks: every reset option omcid reads alone, then (where no single one restored a
    lost target) every pair of them; a run already present for a session is not repeated -> the worst rc"""
    kd, worst = os.path.join(out, "keep"), 0

    def missing(need):
        return {k: [n for n in v if not os.path.isfile(os.path.join(kd, k, CR.safe(n) + ".json"))] for k, v in need.items()}
    doc = score(out, labels)
    need = {}
    for n, r in doc["sessions"].items():
        if r["verdict_685"]["verdict"].startswith("the user had to set"):
            for x in r["config"]["reset"]:
                if x.get("omcid_reads"):
                    need.setdefault(x["key"], []).append(n)
    for k, v in sorted(missing(need).items()):
        if v:
            worst = max(worst, keep_run(kd, k, v, com))
    for k, v in sorted(missing(pair_needs(score(out, labels))).items()):
        if v:
            worst = max(worst, keep_run(kd, k, v, com))
    return worst


def finish(out, labels, trees, worst):
    doc = score(out, labels, tree_commit(out, trees))
    jp, tp = write_results(doc, out)
    print(table(doc))
    print("corpus_identity: %s · %s" % (jp, tp))
    broken = [n for n, r in doc["sessions"].items() if "BROKEN" in str(r["unit"].get("verdict")) + str(
        r["identity"].get("verdict"))]
    # W1127: a measured session whose answers were not read cannot be told solved from unverified — the probe did not run
    broken += ["answers not read: " + n for n, r in doc["sessions"].items()
               if (r.get("answers_acted_on") or {}).get("read") is False]
    if worst == 2 or broken or doc["totals"]["noise"]:
        print("corpus_identity: BROKEN PROBE: %s" % ("; ".join(["runner rc 2"] * (worst == 2) + broken + [
            "NOISE " + n for n in doc["totals"]["noise"]])))
        return 2
    return 0


def cmd_bisect(a, labels):
    """`bisect`: the --keep runs an existing run directory still lacks (after a scorer change), then score"""
    if not a.trees or not os.path.isfile(os.path.join(a.trees, "head", "vh_host")):
        raise Usage("bisect needs --trees T with the prepared T/head the run was made with")
    if not os.path.isdir(os.path.join(a.out, "identity")):
        raise Usage("%s holds no identity/ run (corpus_identity.py run --out DIR)" % a.out)
    hh = [] if a.no_household else household_dirs(a.household_goldens)
    if hh and inside_repo(a.out, a.repo):
        raise Usage("--out %s is inside the repository and the run holds household sessions" % a.out)
    com = ["--trees", a.trees, "--image", "head", "--repo", a.repo, "--jobs", str(a.jobs)] + sum(
        (["--household", d] for d in hh), [])
    return finish(a.out, labels, a.trees, bisect(a.out, labels, com))


def keep_run(kd, k, sessions, com):
    """one `--config identity --keep …` run of `sessions` into kd/<k> (k = "A" or "A+B") -> its rc"""
    d = os.path.join(kd, k)
    t0 = time.time()
    keeps = sum((["--keep", x] for x in k.split("+")), [])
    rc = runner(["run", "--config", "identity"] + keeps + ["--out", d] + com + sorted(sessions), d + ".log")
    print("corpus_identity: identity + %s run (%d sessions) rc %d, %.0f s" % (k, len(sessions), rc, time.time() - t0),
          flush=True)
    return rc


def cmd_score(a, labels):
    doc = score(a.out, labels, tree_commit(a.out, a.trees))
    if not doc["sessions"]:
        raise Usage("%s holds no unit/ or identity/ run (corpus_identity.py run --out DIR)" % a.out)
    write_results(doc, a.out, a.json or None, a.table or None)
    print(table(doc))
    return 0


# -------------------------------------------------------------------------------------------------------------- selftest
FIX_SESSION = "2026-10-23_r660_wacke_veip"       # a tester session: tvlan + mgmt_vlan set by hand, both read by omcid
FIX_KEEPS = ("mgmt_vlan", "tvlan")              # the mutant SETTINGS: identity-only + ONE of the tester's options put back
FIX_MOVES = {"tvlan": "target", "mgmt_vlan": "owner"}   # W1127: what each one moves — the internet target / the owner feature
FIX_MODES = ("unit", "identity") + tuple("keep_" + k for k in FIX_KEEPS)
FIX_KEYS = ("session", "verdict", "service_map", "vlan_hw", "tables", "config")


def fixture_of(res):
    """the part of a run the scorer reads, without the inputs (identity values) — `run.result_mismatch` and `inputs.uci`
    reduced to what the scorer uses (the uvlan / tvlan the internet mark may read)"""
    f = {k: res.get(k) for k in FIX_KEYS}
    f["run"] = {"result_mismatch": ((res.get("run") or {}).get("result_mismatch")) or []}
    f["inputs"] = {"uci": {k: v for k, v in ((res.get("inputs") or {}).get("uci") or {}).items() if k in ("uvlan", "tvlan")}}
    if isinstance(f.get("config"), dict):           # a reset value only where omcid reads the option (as score_session)
        f["config"] = dict(f["config"], reset=[{k: v for k, v in x.items() if k != "value" or x.get("omcid_reads")}
                                               for x in f["config"].get("reset") or []])
    return f


def moved(r, k):
    """does the --keep run of FIX_KEEPS option k move what it should (FIX_MOVES) -> a text ending MOVES or STILL"""
    if FIX_MOVES[k] == "target":
        to = r.get("targets_ok") or {}
        a, b = to.get("identity"), to.get("keep:" + k)
        return "targets ok identity-only %s, identity + %s %s (of %s): %s" % (a, k, b, to.get("unit"),
                                                                             "MOVES" if b is not None and a != b else "STILL")
    om = (r.get("owner_features") or {}).get("mgmt") or {}
    a, b = om.get("identity") == "terminated on the module", om.get("keep:" + k)
    return "management VLAN terminated identity-only %s, identity + %s %s: %s" % (a, k, b,
                                                                                 "MOVES" if b is not None and a != b else "STILL")


def w1127_mutants(F, labels, expect):
    """W1127 (TASKS #704): the answer-sensitive flag, the KPI classes, the roll-ups, boot / line / unmeasurable — on synthetic
    answers and the stored fixtures; each mutant must move the score"""
    import tempfile

    def get257(omcc, eq=b"EQUIPMENT-X"):                       # a baseline Get answer of ONU2-G attributes 1 + 2
        c = (bytes([0]) + (0xc000).to_bytes(2, "big") + eq.ljust(20, b"\0") + bytes([omcc])).ljust(32, b"\0")
        return {"k": 1, "req": "490a01010000", "reply": (bytes([0x29, 0x0a, 0x01, 0x01, 0, 0]) + c).hex()}
    up = {"k": 2, "req": "4e0a00020000", "reply": (bytes([0x2e, 0x0a, 0, 2, 0, 0]) + (bytes([1, 1, 0, 0, 0x40, 0, 0xa0])
                                                                                        ).ljust(32, b"\0")).hex()}
    hw = {"k": 3, "req": "490a015e0000", "reply": (bytes([0x29, 0x0a, 0x01, 0x5e, 0, 0, 4]).ljust(38, b"\0")).hex()}
    a86 = acted_on_of([get257(0x86)])
    expect("acted_on: a Get of ONU2-G gives its OMCC version in clear and its equipment id as a digest only (%s)" % a86["257:0:2"],
           sorted(a86) == ["257:0:1", "257:0:2"] and a86["257:0:2"] == ["0x86"] and "EQUIPMENT" not in json.dumps(a86))
    expect("acted_on: a MIB upload record and a Huawei ME 350 Get are read", acted_on_of([up])["257:0:2"] == ["0xa0"] and
           acted_on_of([hw])["350:0:get"][0].startswith("r4:"))

    def with_ans(res, replies):
        x = copy.deepcopy(res)
        x["acted_on"] = acted_on_of(replies)
        return x
    U = F["unit"]
    r_same = score_session(FIX_SESSION, with_ans(U, [get257(0x86)]), with_ans(U, [get257(0x86)]), {}, labels)
    r_omcc = score_session(FIX_SESSION, with_ans(U, [get257(0x86)]), with_ans(U, [get257(0x85)]), {}, labels)
    r_eq = score_session(FIX_SESSION, with_ans(U, [get257(0x86)]), with_ans(U, [get257(0x86, b"OTHER-EQ")]), {}, labels)
    r_hw = score_session(FIX_SESSION, with_ans(U, [hw]), with_ans(U, []), {}, labels)
    r_nr = score_session(FIX_SESSION, with_ans(U, [get257(0x86)]), U, {}, labels)
    expect("answer-sensitive: equal answers -> solved from OMCI; the OMCC version moved -> unverified, named (%s)" %
           r_omcc["kpi"].get("why"), r_same["kpi"]["class"] == KPI[0] and r_omcc["kpi"]["class"] == KPI[1] and
           "0x86 -> 0x85" in r_omcc["kpi"]["why"] and r_same["verdict_685"]["verdict"] == r_omcc["verdict_685"]["verdict"]
           == "worked unattended")
    expect("answer-sensitive: another equipment id / a Huawei ME 350 answer gone -> unverified; never the value (%s)" %
           r_eq["kpi"].get("why"), r_eq["kpi"]["class"] == KPI[1] and r_hw["kpi"]["class"] == KPI[1] and
           "EQUIPMENT" not in json.dumps(r_eq) and "OTHER-EQ" not in json.dumps(r_eq) and "value A -> value B" in
           r_eq["kpi"]["why"])
    expect("answer-sensitive: answers not read on a side -> unverified, never a pass", r_nr["kpi"]["class"] == KPI[1] and
           r_nr["answers_acted_on"]["read"] is False)
    m = copy.deepcopy(U)
    m["inputs"] = {"uci": {}}
    r = score_session(FIX_SESSION, m, F["identity"], {}, labels)
    expect("not measurable: a report without its configuration (no BUILD)", r["kpi"]["class"] == NOT_MEASURABLE and
           r["kpi"]["sub"] == "no configuration in the report")
    # focus: a pair on ANOTHER VLAN of the marked internet service never credits it (Laz: 3346 needed, 3348 shared)
    su = {"services": [{"id": "t", "reach": ["untagged>3346", "3348>3348"]}]}
    si = {"services": [{"id": "t", "reach": ["3346>3346", "3348>3348"]}]}
    okf, lostf, altf = works(su, si, ["t"], {"t": {"olt_vid": ["3346"]}})
    expect("focus: the internet mark's VLAN must be reached (3348>3348 shared, untagged>3346 lost -> router alt 3346>3346); "
           "without a mark any shared pair counts", target_ok(su, si, "t") and not okf and lostf == ["t"] and
           altf == {"t": ["3346>3346"]} and target_ok(su, si, "t", {"mapper": 1}) and
           target_ok(su, si, "t", {"olt_vid": 999}))
    # the lost-target classes
    c1 = lost_class({"reach": ["untagged>47"]}, ["47>47"])
    c2 = lost_class({"reach": ["6>47"]}, ["47>47"])
    c4 = lost_class({"reach": ["untagged>41"]}, None)
    expect("lost_class: a tagging router reaches it -> router-side alternative; nothing -> needs data",
           (c1["class"], c2["class"], c4["class"]) == (KPI[3], KPI[3], KPI[4]))
    # the roll-ups: a group takes its worst measured class; not measurable only when nothing in it is measured
    ss = {"a": {"boot": "b1", "line": "L", "kpi": {"class": KPI[0]}}, "b": {"boot": "b1", "line": "L", "kpi": {"class": KPI[3]}},
          "c": {"boot": None, "line": "M", "kpi": {"class": NOT_MEASURABLE}},
          "d": {"boot": "b2", "line": "L", "kpi": {"class": NOT_MEASURABLE}}}
    fb, bb, lb = (kpi_rollup(ss, x) for x in ("file", "boot", "line"))
    expect("kpi_rollup: per file / boot / line, worst class, mixtures listed", fb["measured"] == 2 and bb["groups"]["b1"]["class"]
           == KPI[3] and bb["groups"]["b1"]["mixed"] == [KPI[0], KPI[3]] and bb["counts"][NOT_MEASURABLE] == 2 and
           "session:c" in bb["groups"] and lb["groups"]["L"]["class"] == KPI[3] and lb["groups"]["M"]["class"] ==
           NOT_MEASURABLE and lb["measured"] == 1)
    with tempfile.TemporaryDirectory() as td:
        with open(os.path.join(td, "SUMMARY.txt"), "w") as fh:
            fh.write("label: -\nrun: 20261101T204430Z-22b65e10   consent: x\n")
        expect("boot_of: the run id's boot suffix (SUMMARY / a household capture's name), None when unknown",
               boot_of("x", {"inputs": {"recording": os.path.join(td, "run-omci_trace.txt")}}) == "22b65e10" and
               boot_of("household:20261026T033003Z-29a35465", None) == "29a35465" and boot_of("x", {}) is None)
    bad = [x for r in labels.get("testers") or [] for x in r.get("unmeasurable") or [] if x.get("class") not in NM_CLASSES
           or not x.get("source")]
    expect("labels: every `unmeasurable` names a known class and its source", not bad)
    expect("labels: lines per tester (CTC and CU two lines; a label's `lines` first)",
           label_lines("2026-11-03_r674_daniil_friend_cu", labels)[0] != label_lines("2026-11-03_r674_daniil_friend_ctc",
                                                                                      labels)[0] ==
           label_lines("2026-10-24_daniil_friend_cn", labels)[0] and
           label_lines("2026-11-05_r674_kytech_nokia", labels)[0].startswith("kytech"))


def selftest(a, labels):
    fails, passes = [], []

    def expect(what, ok):
        (passes if ok else fails).append(what)
        print("  %s %s" % ("ok  " if ok else "FAIL", what))

    # 0. THE PROFILE MODE (W1334 part R3b): the replay installs the applet's own file, at the path it installed it, and types
    #    the trial's one write; a run whose record names another model, or not an installed one, is not the profile's
    u = {"vendor_id": "ABCD", "equipment_id": "E", "persona": "fgw6", "uvlan": "12"}
    un, se, pa = profile_replay_args(u, {"uvlan": "12", "persona": "fgw6"}, "x_a", "/w/applet/installed/x_a.json")
    expect("profile: the identity's options out, persona = the installed name, the applet's file in (%s)" % pa,
           un == ["equipment_id", "vendor_id"] and se == ["persona=x_a"] and
           pa[-2:] == ["--local-profile", "/w/applet/installed/x_a.json"] and pa.count("--local-profile") == 1)
    run_rec = {"verdict": "RUN", "persona": {"name": "x_a", "local": True}}
    expect("profile: a replay that ran the imported model is the profile's; another model, or a shipped one, is not",
           profile_not_run(run_rec, "x_a") is None and
           profile_not_run(dict(run_rec, persona={"name": "fgw6", "local": False}), "x_a") and
           profile_not_run(dict(run_rec, persona={"name": "x_a", "local": False}), "x_a") and
           profile_not_run(dict(run_rec, persona={"name": "x_a"}), "x_a"))
    # 1. pure helpers on known answers
    expect("norm: walk / map texts", [norm(x) for x in ("untagged", "untagged pppoe", "prio-tagged", "vid 47", "47", 0, 2007,
                                                        None)] == ["untagged", "untagged", "prio", "47", "47", "prio",
                                                                   "2007", "untagged"])
    expect("setting_vids: uvlan + tvlan's operator side", setting_vids({"uvlan": "2007", "tvlan": "6:47,10@2:12@3,7:u"}) ==
           [("uvlan", "2007"), ("tvlan", "47"), ("tvlan", "12")])
    svc = {"gems": [5], "us": [{"olt_vid": 100}]}

    def wk(lan_frame, gem_frame="100"):
        return {5: {"up": [{"lan": 0, "frame": "untagged", "gem_frame": gem_frame, "other_vid": False}],
                    "down": [{"lan": 0, "frame": "vid 100", "lan_frame": lan_frame, "other_vid": False}]}}
    expect("router_shapes: a round trip, untagged up / VID 0 down is one router shape, a mismatch none",
           router_shapes(svc, wk("untagged")) == ["untagged>100"] and router_shapes(svc, wk("prio")) == ["untagged>100"] and
           router_shapes(svc, wk("7")) == [] and router_shapes(svc, wk("untagged", "untagged")) == [])
    # 2. the configuration modes (corpus_run.config_of): identity keeps exactly the identity keys (+ --keep)
    info = {"uci": {"vendor_id": "X", "equipment_id": "Y", "uvlan": "7", "uni_type": "veip", "trackip1": "z"},
            "rules_uci": {"main": {"a": "1"}}}
    uci, rules, rec = CR.config_of(info, "identity", (), (), {"olt_fw_download": "pretend"}, {"uvlan", "uni_type"})
    expect("config identity: identity kept + image defaults, the rest reset", uci == {"vendor_id": "X", "equipment_id": "Y",
           "olt_fw_download": "pretend"} and rules == {} and sorted(x["key"] for x in rec["reset"]) ==
           ["trackip1", "uni_type", "uvlan"] and rec["kept"] == ["equipment_id", "vendor_id"])
    uci, _r, rec = CR.config_of(info, "identity", ("uvlan",), ("uni_type=pptp",), {}, set())
    expect("config identity --keep / --set", uci.get("uvlan") == "7" and uci.get("uni_type") == "pptp" and "uvlan" in rec["kept"])
    uci, rules, _rec = CR.config_of(info, "unit", (), (), None, None)
    expect("config unit: the report's options alone", uci == info["uci"] and rules == info["rules_uci"])
    # W1189 / W1203: a tree whose omcid reads no gpon.onu.mod_omcid replays the unit the upgrade's migration leaves — before the
    # mode filters: the switch at '1' keeps the versions (identity mode too), any other value takes them with it
    mi = dict(info, uci=dict(info["uci"], mod_omcid="1", omcid_version="V1"))
    u1, _r, r1 = CR.config_of(mi, "identity", (), (), {}, {"vendor_id"})
    mi0 = dict(info, uci=dict(info["uci"], mod_omcid="0", omcid_version="V1"))
    u0, _r, r0 = CR.config_of(mi0, "unit", (), (), None, {"vendor_id"})
    uo, _r, ro = CR.config_of(mi0, "unit", (), (), None, {"vendor_id", "mod_omcid"})
    expect("config migration: switch 1 keeps the version (identity mode), switch 0 drops it, a tree reading the switch "
           "migrates nothing", u1.get("omcid_version") == "V1" and "mod_omcid" not in u1 and
           r1.get("migrated") == ["mod_omcid"] and "omcid_version" not in u0 and
           r0.get("migrated") == ["mod_omcid", "omcid_version"] and uo.get("mod_omcid") == "0" and "migrated" not in ro)
    uu, _r, ru = CR.config_of(dict(info, uci=dict(info["uci"], vendor_id="X")), "unit", (), ("persona=x_a",), None, None,
                              ("vendor_id",))
    expect("config --unset / --set (W1203, T1's replay): the option gone, the set one there, both named",
           "vendor_id" not in uu and uu.get("persona") == "x_a" and ru["unset"] == ["vendor_id"] and ru["set"] == ["persona"])
    # W1203: a library device's template (omcid.json mib.template "persona:fgw6", r679) is never a file the harness lays out;
    # the owner's base choice comes back from omcid's document when the scrubbed `uci show` dropped it
    expect("harness template: a file name kept, a persona: name -> the default",
           CR.harness_template({"template": "data_4g_8q.ini"})[0] == "data_4g_8q.ini" and
           CR.harness_template({"template": "persona:fgw6"})[0] == CR.HARNESS_DEFAULT_MIB and
           CR.harness_template({})[0] == CR.HARNESS_DEFAULT_MIB)
    ri = {"uci": {"uvlan": "7"}}
    CR.restore_persona(ri, "fgw6")
    rk = {"uci": {"persona": "g010g_r"}}
    CR.restore_persona(rk, "fgw6")
    expect("persona restore: the document's base option fills an absent option, never overrides one",
           ri["uci"].get("persona") == "fgw6" and ri.get("restored") == ["persona"] and rk["uci"]["persona"] == "g010g_r" and
           "restored" not in rk)
    # W1203: the profile mode's verdict (profile_intake.py step 4): every target reached = not worse; a lost target or a
    # session that cannot be measured = NOT not-worse (never a silent pass)
    pv_ok = profile_verdict({"verdict_685": {"verdict": "worked unattended"}, "targets_ok": {"unit": 2, "identity": 2},
                             "answers_acted_on": {"read": True, "differ": []}})
    pv_lost = profile_verdict({"verdict_685": {"verdict": "the user had to set uvlan", "lost": ["bp:0x1"]},
                               "targets_ok": {"unit": 2, "identity": 1}, "kpi": {"class": KPI[3]}})
    pv_nm = profile_verdict({"kpi": {"class": NOT_MEASURABLE, "why": "unit: BROKEN PROBE"}})
    expect("profile verdict: every target -> not worse; a lost one / not measurable -> not",
           pv_ok[0] is True and pv_lost[0] is False and "bp:0x1" in pv_lost[1] and pv_nm[0] is False and
           "not measurable" in pv_nm[1])
    expect("persona record: version 2 (the maker code from stack.serial_maker_code) and version 1",
           CR.persona_record({"v": 2, "name": "fgw6", "base": {"by": "owner"}, "stack": {"name": "broadcom",
                                                                                        "serial_maker_code": "PTIN"}})
           ["maker_code"] == "PTIN" and
           CR.persona_record({"name": None, "rule": "default", "stack": {"name": "huawei"}, "serial": {"maker_code": "HWTC"}})
           ["maker_code"] == "HWTC" and CR.persona_record(None) is None)
    expect("config usage: --keep outside identity refused", CR.check_config_args("unit", ["uvlan"], []) is not None and
           CR.check_config_args("identity", ["vendor_id"], []) is not None and CR.check_config_args("identity", [], ["x"])
           is not None and CR.check_config_args("identity", ["uvlan"], ["uvlan=3"]) is None)
    sys.path.insert(0, os.path.join(HERE, ".."))
    import gpon_keys_src
    rows = {r["key"][len("gpon.onu."):] for r in gpon_keys_src.read(os.path.join(HERE, "..", "..", "src", "common", "gpon_keys.h"))
            if r["key"].startswith("gpon.onu.")}
    expect("every IDENTITY_KEYS name is a gpon_keys.h row", all(k in rows for k in CR.IDENTITY_KEYS))
    # 3. the fixtures: a real session, unit / identity / the mutant setting, from one build (--write-fixtures: replayed first)
    if a.live and a.write_fixtures:
        rc = live(a, labels, None, expect)
        if rc:
            return rc
    fx = {m: os.path.join(FIXTURES, "%s.%s.json" % (CR.safe(FIX_SESSION), m)) for m in FIX_MODES}
    if not all(os.path.isfile(p) for p in fx.values()):
        print("corpus_identity selftest: BROKEN PROBE: fixtures missing (%s): selftest --live --write-fixtures" %
              ", ".join(p for p in fx.values() if not os.path.isfile(p)))
        return 2
    F = {m: jload(p) for m, p in fx.items()}
    pin = F["unit"].get("expect") or {}
    keeps = {k: F["keep_" + k] for k in FIX_KEEPS}
    r0 = score_session(FIX_SESSION, F["unit"], F["identity"], keeps, labels)
    expect("fixture: unit run reaches the router (%s)" % fmt_reach(r0["unit"]), (r0["unit"].get("reach") or 0) > 0)
    expect("fixture: the pinned verdict holds (%s; %s)" % (r0["verdict_685"]["verdict"], r0["kpi"]["class"]),
           r0["verdict_685"]["verdict"] == pin.get("verdict") and r0.get("targets_ok") == pin.get("targets_ok") and
           r0["kpi"]["class"] == pin.get("kpi"))
    for k in FIX_KEEPS:
        expect("A MUTANT SETTING CHANGES THE COUNT: %s" % moved(r0, k), moved(r0, k).endswith("MOVES"))
    # 3b. W1334 T37: the settings in force when the exchange began (corpus_run's synthetic reports) reach the identity-only
    # mode, and a change the report records only as a fact makes the session not measurable (the fixture session's scores
    # carrying the synthetic report's settings record) — each case with its mutant: the runner reading the start's settings
    # again, a boot line read as a change
    import tempfile
    with tempfile.TemporaryDirectory() as tmp:
        def t36(case, mutant=""):
            CR.SETTINGS_MUTANT = mutant
            try:
                i = CR.session_info(CR.settings_fixture(os.path.join(tmp, mutant or "base"), case), case)
            finally:
                CR.SETTINGS_MUTANT = ""
            u = dict(F["unit"], settings=i["settings"])
            k = score_session(FIX_SESSION, u, F["identity"], keeps, labels)["kpi"]
            return (CR.config_of(i, "identity", (), (), {}, None)[0].get("vendor_id"),
                    k.get("sub") if k["class"] == NOT_MEASURABLE else k["class"])
        for case, mutant, name, want in (
                ("recorded", "settings-at-build", "a recorded change before the exchange -> the identity mode runs its value",
                 ("ZTEG", r0["kpi"]["class"])),
                ("fact", "settings-at-build", "a change recorded only as a fact -> not measurable, listed apart",
                 ("ALCL", CR.SETTINGS_APART)),
                ("unchanged", "settings-boot-lines", "no change -> BUILD's identity, scored as before", ("ALCL", r0["kpi"]["class"]))):
            got = t36(case)
            expect("settings: %s %s" % (name, got), got == want)
            expect("settings: MUTANT %s caught (%s)" % (mutant, case), t36(case, mutant) != want)
    expect("fixture: the --keep runs name the settings (%s)" % r0["verdict_685"]["verdict"],
           r0["verdict_685"].get("had_to_set") == pin.get("had_to_set") ==
           [k for k in FIX_KEEPS if FIX_MOVES[k] == "target"])
    # W1127: the management VLAN is an owner feature, never a target; the needed VLANs are probed by number
    om = (r0.get("owner_features") or {}).get("mgmt") or {}
    expect("W1127 mgmt: out of the targets, listed as an owner feature (%s / %s)" % (om.get("unit"), om.get("identity")),
           "mgmt" not in (r0.get("targets") or []) and om.get("unit") == "terminated on the module" and
           om.get("identity", "").startswith("passes to the router"))
    expect("W1127 probe: the line's VLANs walked by number (%s), the router-side alternative found (%s)" % (
        r0.get("probed_vids"), r0["kpi"].get("why")), r0["kpi"]["class"] == KPI[3] and "47" in str(r0.get("probed_vids")))
    global probe_of
    keep_probe = probe_of
    probe_of = lambda unit: {"vids": [], "olts": []}                # noqa: E731  (the mutant: no probe)
    try:
        rn = score_session(FIX_SESSION, F["unit"], F["identity"], keeps, labels)
    finally:
        probe_of = keep_probe
    expect("mutant: no VLAN probed -> the router-side alternative and the owner feature's reach vanish (%s; %s)" % (
        rn["kpi"]["class"], rn["owner_features"]["mgmt"]["identity"]),
        rn["kpi"]["class"] == KPI[4] and rn["owner_features"]["mgmt"]["identity"] == "does not reach the router")
    r1 = score_session(FIX_SESSION, F["unit"], F["identity"], {FIX_KEEPS[0]: keeps[FIX_KEEPS[0]]}, labels)
    expect("mutant: one --keep run missing -> no single setting named for the target it would restore",
           r1["verdict_685"].get("had_to_set") == [] and "more than one option" in r1["verdict_685"]["verdict"])
    # 4. the scorer's mutants — each must move the score
    r = score_session(FIX_SESSION, F["unit"], F["unit"], {}, labels)
    expect("mutant identity == unit -> worked unattended", r["verdict_685"]["verdict"] == "worked unattended")
    m = copy.deepcopy(F["unit"])
    for s in (m.get("service_map") or {}).get("services") or []:
        for k in ("us", "ds"):
            s[k] = [dict(p, olt_vid=4093) for p in s.get(k) or []]      # no GEM carries 4093: nothing reaches the router
    expect("mutant: the operator tags moved -> reach drops", summarise(m)["reach"] < r0["unit"]["reach"])
    m = copy.deepcopy(F["unit"])
    m["verdict"] = "BROKEN PROBE: x"
    expect("mutant: a side not run -> not measured", score_session(FIX_SESSION, m, F["identity"], {}, labels)["verdict_685"]
           ["verdict"] == "not measured")
    # W1095: the serial's maker code and the persona stack reach the record (the runner gives both sides the session's serial)
    m = copy.deepcopy(F["unit"])
    m.setdefault("run", {})["serial"] = {"code": "HWTC", "where": "uci", "factory_code": "HWTC", "placed": []}
    m["persona"] = {"name": None, "stack": "huawei", "maker_code": "HWTC"}
    rs = score_session(FIX_SESSION, m, m, {}, labels)
    expect("serial: the record names the code and each side's stack (W1095)", rs.get("serial") == "HWTC" and
           rs["unit"]["persona"]["stack"] == "huawei" and rs["identity"]["persona"]["stack"] == "huawei" and
           serial_cell(rs) == "HWTC (huawei)" and serial_cell(r0) == "%s (-)" % (r0.get("serial") or "-"))
    lab2 = copy.deepcopy(labels)
    for row in lab2["testers"]:
        if CR.re.search(row["sessions"], FIX_SESSION):
            row["internet"] = {"olt_vid": 4093}
    r = score_session(FIX_SESSION, F["unit"], F["identity"], {}, lab2)
    expect("mutant: a label naming no service -> marked, no service", r["internet"]["marked_by"] == "label" and
           r["internet"]["services"] == [])
    m = copy.deepcopy(F["identity"])
    m["config"] = dict(m.get("config") or {}, reset=[dict(x, omcid_reads=False) for x in (m.get("config") or {}).get("reset", [])])
    r = score_session(FIX_SESSION, F["unit"], m, {}, labels)
    expect("mutant: nothing omcid reads reset but the score moved -> control NOISE", r.get("control") == "NOISE")
    d1 = json.dumps(score_session(FIX_SESSION, F["unit"], F["identity"], {}, labels), sort_keys=True)
    d2 = json.dumps(score_session(FIX_SESSION, copy.deepcopy(F["unit"]), copy.deepcopy(F["identity"]), {}, labels),
                    sort_keys=True)
    expect("stable: two scorings are byte-identical", d1 == d2)
    w1127_mutants(F, labels, expect)
    vals = [v for k, v in (F["identity"].get("inputs") or {}).get("uci", {}).items() if k in CR.IDENTITY_KEYS]
    expect("D12: the fixtures carry no identity value", not vals and all(
        k not in CR.IDENTITY_KEYS for f in F.values() for k in (f.get("inputs") or {}).get("uci", {})))
    import tempfile
    with tempfile.TemporaryDirectory() as td:     # a household golden whose capture directory exists (this one)
        with open(os.path.join(td, "household_x.json"), "w") as fh:
            json.dump({"inputs": {"recording": os.path.join(HERE, "corpus_run.py")}}, fh)
        ns = argparse.Namespace(no_household=False, household_goldens=td, out=os.path.join(HERE, "identity_out_refused"),
                                repo=REPO_DEFAULT)
        try:
            cmd_run(ns, labels)
            refused = False
        except Usage:
            refused = not os.path.exists(ns.out)
    expect("D12: an --out inside the repository is refused when household sessions are in the run", refused)
    rc = 0
    if a.live and not a.write_fixtures:
        rc = live(a, labels, F, expect)
    print("corpus_identity selftest: %d passed, %d failed%s" % (len(passes), len(fails),
                                                             (": " + "; ".join(fails)) if fails else ""))
    return 1 if fails else rc


def live(a, labels, F, expect):
    """replay the fixture session (unit / identity / identity + each FIX_KEEPS option) on a prepared tree; each mutant setting
    must move the count and the stored fixtures must be what this build gives (or are re-pinned with --write-fixtures)"""
    if not a.trees or not os.path.isfile(os.path.join(a.trees, "head", "vh_host")):
        print("corpus_identity selftest --live: BROKEN PROBE: --trees T with a prepared T/head (corpus_run.py prepare)")
        return 2
    out = a.out or os.path.join(a.trees, "..", "identity_selftest")
    com = ["--trees", a.trees, "--image", "head", "--repo", a.repo, "--jobs", "3", FIX_SESSION]
    got = {}
    for m, extra in [("unit", ["--config", "unit"]), ("identity", ["--config", "identity"])] + [
            ("keep_" + k, ["--config", "identity", "--keep", k]) for k in FIX_KEEPS]:
        d = os.path.join(out, m)
        shutil.rmtree(d, ignore_errors=True)
        rc = runner(["run", "--out", d] + extra + com, d + ".log")
        p = os.path.join(d, CR.safe(FIX_SESSION) + ".json")
        if rc != 0 or not os.path.isfile(p):
            print("corpus_identity selftest --live: BROKEN PROBE: the %s run rc %d (%s.log)" % (m, rc, d))
            return 2
        got[m] = fixture_of(jload(p))
    r = score_session(FIX_SESSION, got["unit"], got["identity"], {k: got["keep_" + k] for k in FIX_KEEPS}, labels)
    for k in FIX_KEEPS:
        expect("LIVE: a mutant setting changes the count: %s" % moved(r, k), moved(r, k).endswith("MOVES"))
    if a.write_fixtures:
        os.makedirs(FIXTURES, exist_ok=True)
        for f in glob.glob(os.path.join(FIXTURES, "%s.*.json" % CR.safe(FIX_SESSION))):
            os.unlink(f)
        got["unit"]["expect"] = {"verdict": r["verdict_685"]["verdict"], "had_to_set": r["verdict_685"].get("had_to_set"),
                                 "targets_ok": r.get("targets_ok"), "kpi": r["kpi"]["class"],
                                 "commit": tree_commit(out, a.trees)}
        for m, f in got.items():
            with open(os.path.join(FIXTURES, "%s.%s.json" % (CR.safe(FIX_SESSION), m)), "w") as fh:
                fh.write(json.dumps(f, indent=1, sort_keys=True) + "\n")
        print("corpus_identity selftest --live: fixtures written to %s (commit %s)" % (FIXTURES,
                                                                                      got["unit"]["expect"]["commit"]))
        return 0
    for m in got:
        expect("LIVE: the %s fixture is what this build gives" % m,
               view_of(summarise(got[m])) == view_of(summarise(F[m])))
    return 0


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0], formatter_class=argparse.RawDescriptionHelpFormatter,
                                 epilog=__doc__.split("\n\n", 1)[1])
    ap.add_argument("cmd", choices=("run", "score", "bisect", "profile", "selftest"))
    ap.add_argument("sessions", nargs="*")
    ap.add_argument("--out", default=None)
    ap.add_argument("--repo", default=REPO_DEFAULT)
    ap.add_argument("--trees", default=None)
    ap.add_argument("--jobs", type=int, default=3)
    ap.add_argument("--household-goldens", default=HOUSEHOLD_DEFAULT)
    ap.add_argument("--no-household", action="store_true")
    ap.add_argument("--no-bisect", action="store_true", help="run: no --keep runs (the verdict then names no setting)")
    ap.add_argument("--json", default="")
    ap.add_argument("--table", default="")
    ap.add_argument("--labels-file", default=os.path.join(HERE, "corpus_labels.json"))
    ap.add_argument("--profile", default=None, help="profile: the export document the session is replayed with (W1203)")
    ap.add_argument("--live", action="store_true", help="selftest: also replay the fixture session (qemu)")
    ap.add_argument("--write-fixtures", action="store_true", help="selftest --live: re-pin the fixtures from this build")

    def usage_error(msg):
        ap.print_usage(sys.stderr)
        print("corpus_identity: %s" % msg, file=sys.stderr)
        sys.exit(3)
    ap.error = usage_error
    a = ap.parse_intermixed_args(argv)
    a.repo = os.path.abspath(a.repo)
    for k in ("out", "trees", "profile"):
        if getattr(a, k):
            setattr(a, k, os.path.abspath(getattr(a, k)))
    try:
        labels = jload(a.labels_file)
    except (OSError, ValueError) as e:
        print("corpus_identity: BROKEN PROBE: labels %s: %s" % (a.labels_file, e))
        return 2
    try:
        if a.cmd == "selftest":
            if a.write_fixtures and not a.live:
                raise Usage("--write-fixtures needs --live")
            return selftest(a, labels)
        if not a.out:
            raise Usage("--out DIR is required for %s" % a.cmd)
        return {"run": cmd_run, "bisect": cmd_bisect, "score": cmd_score, "profile": cmd_profile}[a.cmd](a, labels)
    except Usage as e:
        usage_error(str(e))


if __name__ == "__main__":
    sys.exit(main())
