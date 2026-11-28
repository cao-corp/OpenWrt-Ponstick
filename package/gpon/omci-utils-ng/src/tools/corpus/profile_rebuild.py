#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""profile_rebuild.py - W1203 (W1189 §5 T2, TASKS #734): THE REBUILD BENCHMARK. Can a device be rebuilt from an OEM ONT's own
recording with ONLY the editor's surface — the owner's options of what the OLT sees (gpon.onu: the identity texts, the OMCC
version) and the rows of a CUSTOM PROFILE (gpon.@profile.* — `list answer`, `attr`, `class`, `cell`, `policy`, `fact`: the
section corpus_run.py writes for --profile-item, gpon.onu.persona naming it), their grammar as `help profile` gives it
(PROFILE_FIELDS + the row grammar: omng_prof_rows) — and no source, no shipped entry? NOT GATED: the recordings are private (git-ignored stashes and household sessions); results stay outside the
repository.

Per RECORDING (an OEM ONT's own session with an oem_answer_diff ledger), every ARM is one replay of the WHOLE recording by
corpus_run.py (`run --household <session> --config identity --no-trim`, its library without the device under test) scored by
oem_answer_diff.py against the OEM's answers (OPEN = a difference no ledger row accepts):
  family    the device removed, only the identity + its family in force (W1334 §5.5: the family is a run-time layer — the
            serial of one of its maker codes, else its first other model by name: family_arm()): the family-only baseline
  wrong     the same with ANOTHER family (the control, control_of(): the same differences as `family` = BROKEN PROBE — a scorer
            that cannot tell two stacks apart measures nothing; strictly worse = the control holds; BETTER = CONTROL INVERTED,
            reported: the scorer discriminates, but the family's applied facts are further from the OEM — DATA 2026-11-10, the
            G-010G-R: the cig stack, every fact provisional, 187 OPEN; the huawei stack 58)
  hand      the shipped library as it is (the hand-made device in force, or the stack alone where the library has no device)
  rebuild   family + the rows the REBUILDER proposed, round after round
THE REBUILDER (agent-like, mechanical): reads the current arm's OPEN differences and proposes, from the OEM's own answers only,
the surface's changes — a result the OEM answers -> `answer CLASS.ACTION=RESULT`; an attribute the OEM's Get answer leaves
out / adds -> `attr CLASS.N=absent / present`; a label value (ONU-G vendor / version, ONU2-G equipment id, ME 7 version) -> its
gpon.onu option; ONU2-G's OMCC version -> gpon.onu.omcc_version; ONU-G's traffic management option -> `cell 256.4=N`; a class
we upload and the OEM does not (and none of whose instances it uploads) -> `class CLASS=absent` — then (--policy-search), for
what stays OPEN, every word of every slot of the answer policy, each behaviour on and off and each word of `unsupported`
(`policy NAME=WORD`, the vocabulary of common/profile_fields.h PROFILE_POLICY) and each fact kind the family states applied and
set aside (`fact +family.KIND / -family.KIND`), each tried alone, those that help tried together. A change is kept only when the
recording's OPEN count drops (greedy).
EVERY RESIDUAL IS CLASSED: per unit (a value of this unit: the ledger's rows — never OPEN) · needs a fact kind (expressible by an
import, not by the editor: the MIB template's instances / layouts / values, the upload's shape, ME 7's image states, the
self-test's readings, ME 287's ME list) · needs code (nothing a profile carries reaches it).

    profile_rebuild.py run --trees T --out DIR --recording NAME [--rounds N] [--policy-search] [--session DIR]
                           [--final-session DIR] [--jobs N]
                           --session: the rounds on another session (the FGW6's provisioning cut: 77 s a replay instead of 38
                           minutes); --final-session: then every arm on the whole recording, concurrently (--jobs)
    profile_rebuild.py score --out DIR [--recording NAME]           the table of an existing run (DIR/<NAME>/…)
    profile_rebuild.py list                                         the recordings it knows and where it looks for them
    profile_rebuild.py selftest                                     the rebuilder's proposals and the classes on synthetic
                                                                    differences (no run)
Every qemu run belongs inside port_scoping/scripts/host_guard.sh (the caller's). Exit: 0 measured · 2 BROKEN PROBE (a session
absent, an arm that did not run, the control not worse) · 3 usage.
LIMITS: the replay feeds the OLT's RECORDED requests (an OLT that would ask otherwise is not modelled); the rebuilder only
proposes what a difference names directly — a fix that needs two coordinated rows, or a policy word whose effect shows only
with another row, is found only by --policy-search's one-at-a-time trial; a whole-recording run of the FGW6 takes ~38 minutes, so its
rounds are few."""
import argparse, json, os, re, shutil, subprocess, sys, tempfile, time

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.path.abspath(os.path.join(HERE, "..", ".."))
REPO = os.path.dirname(TOP)
KEEP = os.path.expanduser("~/ma5671a_scratch_keep/agents")
sys.dont_write_bytecode = True


class Broken(Exception):
    pass


def _load(name):
    import importlib.util
    spec = importlib.util.spec_from_file_location(name, os.path.join(HERE, name + ".py"))
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


def big():
    cr = _load("corpus_run")
    return cr.big_of(REPO)


def _status_check():
    """THE host reader of a status directory (omci-utils-ng/src/common/status_check.py)"""
    import importlib.util
    spec = importlib.util.spec_from_file_location("status_check_rb", os.path.join(TOP, "src", "common", "status_check.py"))
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


# the recordings: a session directory (BUILD.txt + run-omci_trace.txt), its ledger, the device the library holds for it (None =
# the stack alone is the hand-made answer), its family and a wrong one (the control)
RECORDINGS = {
    "ptin_fgw6": {"session": os.path.join(KEEP, "W1064", "sessions", "2026-02-08_ptin_fgw6_persona"),
                  "prov": os.path.join(KEEP, "W1064", "sessions", "2026-02-08_ptin_fgw6_persona_prov"),
                  "ledger": "oem_ledgers/ptin_fgw6.json", "device": "fgw6", "stack": "broadcom", "wrong": "huawei",
                  "about": "MEO's FGW6 (Altice Labs GR141IG) on a PTIN OLT, 12,098 requests (W1062 / W1064)"},
    "huawei_hgu_issue119": {"rec": "firmware_stash/omci_public/huawei_ont_dumps/hw_issue119.rec",
                            "build": "gpon.onu.nSerial='HWTC********'\ngpon.onu.vendor_id='HWTC'\n"
                                     "gpon.onu.equipment_id='HG8145V5'\n",
                            "ledger": "oem_ledgers/huawei_hgu_issue119.json", "device": None, "stack": "huawei",
                            "wrong": "zte", "about": "a Huawei HGU on a Huawei OLT in extended OMCI (RTL960x issue 119; W1163)"},
    "cig_g010gr": {"session": os.path.join(KEEP, "W1171", "sessions", "2026-11-06_r677_sudo_mecmgr"),
                   "ledger": "oem_ledgers/cig_g010gr.json", "device": "g010g_r", "stack": "cig", "wrong": "huawei",
                   "about": "the Nokia G-010G-R (CIG MecMgr) answering sudo's ISAM session (W1171)"},
}

# what the surface can set (PROFILE_FIELDS' homes) — the rebuilder proposes nothing else
LABEL_OPT = {(256, 1): ("vendor_id", 4), (257, 1): ("equipment_id", 20), (256, 2): ("ont_version", 14)}
ACTIONS = {"create", "delete", "set", "get", "get_next", "get_current_data", "set_table", "test"}
ACT_ALIAS = {"get_current": "get_current_data"}
# (W1334 §5.5 "The fact kinds", part O3: the KINDs a switch names are profile_fields.h PROFILE_FACTS' switch rows and the cell
# rows, read through THE one host reader of that header, tools/profile_fields_src.py switch_kinds() — no list here)


def session_dir(rec, out):
    """the replayable session directory of a recording (built from its .rec where it has none) -> path"""
    r = RECORDINGS[rec]
    if r.get("session"):
        if not os.path.isfile(os.path.join(r["session"], "run-omci_trace.txt")):
            raise Broken("%s: the session %s is absent (private: the stash of W1062 / W1171)" % (rec, r["session"]))
        return r["session"]
    src = os.path.join(big(), r["rec"])
    if not os.path.isfile(src):
        raise Broken("%s: the recording %s is absent (private: firmware_stash)" % (rec, src))
    d = os.path.join(out, "sessions", "2026-01-01_" + rec)
    os.makedirs(d, exist_ok=True)
    shutil.copyfile(src, os.path.join(d, "run-omci_trace.txt"))
    open(os.path.join(d, "BUILD.txt"), "w").write(r["build"])
    return d


def text_of(hexs):
    """an attribute's hex -> the option text (NULs and trailing blanks dropped), or None when it is no text"""
    try:
        b = bytes.fromhex(hexs).rstrip(b"\x00").rstrip(b" ")
    except ValueError:
        return None
    if not b or any(c < 0x20 or c > 0x7e for c in b) or "'" in b.decode():
        return None
    return b.decode()


def detail_oem(detail):
    """the OEM side of a difference's detail ("… X vs Y": the OEM first)"""
    m = re.search(r"(?:^|: )([0-9a-fx]+) vs ([0-9a-fx]+)$", detail or "")
    return (m.group(1), m.group(2)) if m else (None, None)


def propose(open_rows, have):
    """the surface's changes the OPEN differences name directly -> {option: value} (lists as ' '-joined items); `have` = the
    options in force (a list item already there is not proposed again)"""
    sets, lists = {}, {}
    # a class the OEM uploads at least one instance of is not absent (an extra INSTANCE is the template's: a fact kind)
    oem_has = {o.get("class") for o in open_rows if o["kind"] in ("upload_missing", "upload_value", "upload_attr")}

    def add(k, item):
        cur = set((have.get(k) or "").split()) | lists.get(k, set())
        if item not in cur:
            lists.setdefault(k, set()).add(item)
    for o in open_rows:
        k, cls, attr, act, det = o["kind"], o.get("class"), o.get("attr"), ACT_ALIAS.get(o.get("action"), o.get("action")), \
            o.get("detail") or ""
        oem, ours = detail_oem(det)
        if k == "result" and act in ACTIONS and cls is not None and oem is not None:
            r = int(oem[:2], 16) if len(oem) > 2 else int(oem)
            if 0 <= r <= 7 or r == 9:
                add("@answer", "%d.%s=%d" % (cls, act, r))
        elif k == "mask" and cls is not None and oem is not None and act == "get":
            try:
                mo, mu = int(oem, 16) & 0xffff, int(ours, 16) & 0xffff
            except ValueError:
                continue
            for n in range(1, 17):
                bit = 1 << (16 - n)
                if (mu & bit) and not (mo & bit):
                    add("@attr", "%d.%d=absent" % (cls, n))
                elif (mo & bit) and not (mu & bit):
                    add("@attr", "%d.%d=present" % (cls, n))
        elif k in ("value", "upload_value") and (cls, attr) in LABEL_OPT and oem:
            t = text_of(oem)
            if t:
                sets[LABEL_OPT[(cls, attr)][0]] = t
        elif k in ("value", "upload_value") and cls == 7 and attr == 1 and oem:
            t = text_of(oem)
            m = re.search(r"0x([0-9a-f]{4})", det)
            inst = int(m.group(1), 16) if m else 0
            if t:
                sets["omcid_version2" if inst == 1 else "omcid_version"] = t
        elif k in ("value", "upload_value") and cls == 257 and attr == 2 and oem:
            sets["omcc_version"] = str(int(oem, 16))
        elif k in ("value", "upload_value") and cls == 256 and attr == 4 and oem:
            add("@cell", "256.4=%d" % int(oem, 16))   # (the traffic management option: the custom profile's cell 256.4)
        elif k == "upload_extra" and cls is not None and cls not in (2, 256, 257) and cls not in oem_has:
            add("@class", "%d=absent" % cls)
    out = dict(sets)
    for k, items in lists.items():
        out[k] = " ".join(sorted(set((have.get(k) or "").split()) | items))
    return out


def residual_class(o):
    """an OPEN difference after the rebuild -> its class (see the docstring): one the rebuilder can name a surface change for
    (tried and not kept, or not reached); one only an import's fact can carry; else code"""
    k, cls, attr = o["kind"], o.get("class"), o.get("attr")
    # the upload is the template's (DATA 2026-11-10, the FGW6's cut: class 160 / 297 / 65529=absent in force, the three MEs
    # still uploaded) — whatever row the editor has, an upload difference needs an import's template
    if k in ("upload_missing", "upload_attr", "upload_count", "upload_shape", "upload_value", "upload_extra"):
        return "needs a fact kind"
    if propose([o], {}):
        return "the editor could express it (tried, not kept)"
    if k in ("test_value", "test_layout"):
        return "needs a fact kind"
    if cls == 7 and attr in (2, 3, 4):
        return "needs a fact kind"
    if cls == 287:
        return "needs a fact kind"
    return "needs code"


class Arm:
    """one recording's replays: each arm a corpus_run.py run of the session + oem_answer_diff.py over it"""
    def __init__(self, rec, out, trees, session, ledger, jobs):
        self.rec, self.out, self.trees, self.session, self.ledger, self.jobs = rec, out, trees, session, ledger, jobs
        self.name = "household:" + os.path.basename(os.path.normpath(session))

    def start(self, arm, sets=None, library=None):
        d = os.path.join(self.out, arm)
        if os.path.isdir(d):
            shutil.rmtree(d)
        cmd = [sys.executable, "-I", os.path.join(HERE, "corpus_run.py"), "run", "--trees", self.trees, "--image", "head",
               "--repo", REPO, "--out", d, "--household", self.session, "--config", "identity", "--no-trim", "--jobs", "1"]
        for k, v in sorted((sets or {}).items()):
            if k.startswith("@"):      # a list of the owner's custom profile: one item each (corpus_run's u_corpus section)
                cmd += sum((["--profile-item", "%s=%s" % (k[1:], it)] for it in v.split()), [])
            else:
                cmd += ["--set", "%s=%s" % (k, v)]
        if library:
            cmd += ["--library", library]
        f = open(d + ".log", "w")
        return {"arm": arm, "d": d, "sets": sets or {}, "t0": time.time(), "log": f,
                "p": _load("corpus_run").spawn_tied(cmd + [self.name], stdout=f, stderr=subprocess.STDOUT)}

    def finish(self, h):
        h["p"].wait()
        h["log"].close()
        arm, d = h["arm"], h["d"]
        res = os.path.join(d, self.name.replace(":", "_") + ".json")
        try:
            r = json.load(open(res))
        except (OSError, ValueError):
            raise Broken("%s %s: no result (%s)" % (self.rec, arm, d + ".log"))
        if r.get("verdict") != "RUN":
            raise Broken("%s %s: %s" % (self.rec, arm, r.get("verdict")))
        w = os.path.join(d, "work", self.name.replace(":", "_"), "worker.json")
        js = d + ".adiff.json"
        with open(d + ".adiff.txt", "w") as f:
            rc = subprocess.run([sys.executable, "-I", os.path.join(HERE, "oem_answer_diff.py"), "diff", "--worker", w,
                                 "--recording", os.path.join(self.session, "run-omci_trace.txt"), "--ledger", self.ledger,
                                 "--json", js, "--show", "100000"], stdout=f, stderr=subprocess.STDOUT).returncode
        if rc not in (0, 1):
            raise Broken("%s %s: oem_answer_diff rc %d (%s)" % (self.rec, arm, rc, d + ".adiff.txt"))
        a = json.load(open(js))
        a["persona"] = r.get("persona")
        a["run_s"] = round(time.time() - h["t0"])
        a["sets"] = h["sets"]
        a["session"] = self.name
        # THE ROWS AS omcid JUDGED THEM (W1334 part R3b): the replay's owner.json, through status_check's one reader — each row
        # of the arm's custom profile by place and state (no value); an arm whose items omcid did not read at all is BROKEN —
        # until R3b the rows were r683's options, which omcid reads no more, so no arm changed anything and none said so
        ow, _pid, _f = _status_check().owner_of_dir(os.path.join(d, "work", self.name.replace(":", "_"), "ours", "var", "run",
                                                                 "omci-ng"))
        a["owner_rows"] = [{"uci": c.get("uci"), "n": c.get("n"), "state": c.get("state")} for c in (ow or {}).get("changes") or []
                           if str(c.get("uci") or "").startswith("gpon.%s." % _load("corpus_run").PROFILE_SECTION)]
        want = sum(len(v.split()) for k, v in h["sets"].items() if k.startswith("@"))
        if want and len(a["owner_rows"]) != want:
            raise Broken("%s %s: the replay's omcid shows %d of the custom profile's %d item(s) as read (%s)" % (
                self.rec, arm, len(a["owner_rows"]), want, d + ".log"))
        json.dump(a, open(js, "w"), indent=1)
        states = __import__("collections").Counter(x["state"] for x in a["owner_rows"])
        print("profile_rebuild: %s %-26s OPEN %5d  (%d requests paired, %.0f s) persona %s%s" % (
            self.rec, arm, len(a["open"]), a["pairs"], a["run_s"], (r.get("persona") or {}).get("name") or
            "-/" + str((r.get("persona") or {}).get("stack")),
            ("; its rows " + ", ".join("%s %d" % kv for kv in sorted(states.items()))) if states else ""), flush=True)
        return a

    def cached(self, arm, sets):
        js = os.path.join(self.out, arm) + ".adiff.json"
        try:
            a = json.load(open(js))
        except (OSError, ValueError):
            return None
        if a.get("sets") == (sets or {}) and a.get("session") == self.name and isinstance(a.get("open"), list):
            print("profile_rebuild: %s %-26s OPEN %5d  (kept from the earlier run)" % (self.rec, arm, len(a["open"])),
                  flush=True)
            return a
        return None

    def replay(self, arm, sets=None, library=None):
        return self.cached(arm, sets) or self.finish(self.start(arm, sets, library))

    def many(self, todo):
        """[(arm, sets, library)] replayed self.jobs at a time -> {arm: result}"""
        out, run, q = {}, [], []
        for t in todo:
            c = self.cached(t[0], t[1])
            if c is not None:
                out[t[0]] = c
            else:
                q.append(t)
        while q or run:
            while q and len(run) < max(1, self.jobs):
                run.append(self.start(*q.pop(0)))
            h = run.pop(0)
            out[h["arm"]] = self.finish(h)
        return out


def policy_trials(cur, lib, stack):
    """THE POLICY SEARCH's trials from the rows so far: [(arm, change, word)] — every word of every slot of the answer policy,
    each behaviour on and off, each word of `unsupported` (the custom profile's `list policy`, NAME=WORD, each name once), and
    each fact kind the family states set aside and applied (`list fact`, -family.KIND / +family.KIND). The vocabulary is THE
    one reader's (tools/profile_fields_src.py vocabulary(): common/profile_fields.h PROFILE_POLICY)"""
    sys.path.insert(0, os.path.dirname(HERE))
    import profile_fields_src   # noqa: E402
    voc = profile_fields_src.vocabulary()
    pol = dict(x.split("=", 1) for x in (cur.get("@policy") or "").split())
    words = [(s, w) for s, ws in voc["slots"] for w in ws] + [(b, w) for b in voc["behaviours"] for w in ("on", "off")] + \
        [("unsupported", w) for w in voc["unsupported"]]
    out = [("policy_%s_%s" % (s, w), {"@policy": " ".join(sorted("%s=%s" % kv for kv in dict(pol, **{s: w}).items()))},
            "policy %s=%s" % (s, w)) for s, w in words if pol.get(s) != w]
    facts = set((cur.get("@fact") or "").split())
    out += [("fact_%s_%s" % ("on" if sg == "+" else "off", w), {"@fact": " ".join(sorted(facts | {sg + "family." + w}))},
             "fact %sfamily.%s" % (sg, w)) for w in stack_fact_words(lib, stack) for sg in ("+", "-")
            if sg + "family." + w not in facts and ("-" if sg == "+" else "+") + "family." + w not in facts]
    return out


def cmd_run(a):
    rec = a.recording
    if rec not in RECORDINGS:
        raise Broken("no recording %s (profile_rebuild.py list)" % rec)
    r = RECORDINGS[rec]
    out = os.path.join(a.out, rec)
    os.makedirs(out, exist_ok=True)
    session = a.session or session_dir(rec, out)
    ledger = os.path.join(HERE, r["ledger"])
    lib = json.load(open(os.path.join(a.trees, "head", "omci-utils-ng", "build", "personas.json")))
    if r["device"]:
        # (library format 4: the device's entry and the model it names leave together)
        mid = next((d.get("model") for d in lib["devices"] if d.get("name") == r["device"]), None)
        lib_wo = dict(lib, devices=[d for d in lib["devices"] if d.get("name") != r["device"]],
                      models=[m for m in lib.get("models", []) if m.get("id") != mid])
        if len(lib_wo["devices"]) == len(lib["devices"]):
            raise Broken("%s: the library holds no device %s" % (rec, r["device"]))
    else:
        lib_wo = lib
    lp = os.path.join(out, "personas_without_device.json")
    json.dump(lib_wo, open(lp, "w"))
    arm = Arm(rec, out, a.trees, session, ledger, a.jobs)
    fam = family_arm(lib_wo, r["stack"])
    res = {"recording": rec, "about": r["about"], "arms": {}}
    res["session"] = arm.name
    res["arms"].update(arm.many([("family", fam, lp), ("wrong", family_arm(lib_wo, r["wrong"]), lp), ("hand", r.get("hand"),
                                                                                                      None)]))
    res["control"] = control_of(res, r)
    if res["control"].startswith("BROKEN"):
        json.dump(res, open(os.path.join(out, "rebuild.json"), "w"), indent=1)
        raise Broken(res["control"])
    # the rebuild: greedy rounds of the rebuilder's proposals
    cur, best = dict(fam), res["arms"]["family"]
    rounds = []
    for k in range(1, a.rounds + 1):
        prop = propose(best["open"], cur)
        new = {x: y for x, y in prop.items() if cur.get(x) != y}
        if not new:
            rounds.append({"round": k, "proposed": {}, "kept": False, "why": "nothing the surface can express is named"})
            break
        trial = dict(cur, **new)
        t = arm.replay("rebuild_%d" % k, trial, lp)
        kept = len(t["open"]) < len(best["open"])
        rounds.append({"round": k, "proposed": new, "open": len(t["open"]), "kept": kept})
        if kept:
            cur, best = trial, t
        else:
            # one change at a time: keep each that helps on its own, then all of those together
            singles = arm.many([("rebuild_%d_%s" % (k, x), dict(cur, **{x: y}), lp) for x, y in sorted(new.items())])
            good = {x: y for x, y in sorted(new.items()) if len(singles["rebuild_%d_%s" % (k, x)]["open"]) < len(best["open"])}
            for x in good:
                rounds.append({"round": k, "single": x, "open": len(singles["rebuild_%d_%s" % (k, x)]["open"]), "kept": True})
            if not good:
                break
            t = arm.replay("rebuild_%d_kept" % k, dict(cur, **good), lp) if len(good) > 1 else \
                singles["rebuild_%d_%s" % (k, next(iter(good)))]
            if len(t["open"]) < len(best["open"]):
                cur, best = dict(cur, **good), t
    if a.policy_search:
        # every word of the answer policy and each fact the family states, tried ALONE from the rows so far (concurrently);
        # the ones that lower the count alone are then tried together (a policy name once: the first) and kept if the whole
        # still beats the best
        trials = policy_trials(cur, lib, r["stack"])
        got = arm.many([(n, dict(cur, **ch), lp) for n, ch, _w in trials])
        good = [(n, ch, w) for n, ch, w in trials if len(got[n]["open"]) < len(best["open"])]
        for n, ch, w in trials:
            rounds.append({"search": w, "open": len(got[n]["open"]), "kept_alone": (n, ch, w) in good})
        if good:
            pol = dict(x.split("=", 1) for x in (cur.get("@policy") or "").split())
            facts = set((cur.get("@fact") or "").split())
            named = set()
            for n, ch, w in good:
                kind, item = w.split(" ", 1)
                if kind == "policy":
                    nm, wd = item.split("=", 1)
                    if nm not in named:
                        pol[nm] = wd
                        named.add(nm)
                elif item[1:] not in {f[1:] for f in facts}:
                    facts.add(item)
            merged = dict(cur)
            if pol:
                merged["@policy"] = " ".join(sorted("%s=%s" % kv for kv in pol.items()))
            if facts:
                merged["@fact"] = " ".join(sorted(facts))
            t = got[good[0][0]] if len(good) == 1 else arm.replay("search_kept", merged, lp)
            if len(t["open"]) < len(best["open"]):
                rounds.append({"search": "together", "rows": {k: v for k, v in merged.items() if v != cur.get(k)},
                               "open": len(t["open"]), "kept": True})
                cur, best = merged, t
    res["rebuild"] = {"rows": cur, "open": len(best["open"]), "rounds": rounds}
    res["arms"]["rebuild"] = best
    res["residuals"] = classify_residuals(best["open"], cur)
    if a.final_session:
        # the rounds ran on a cut of the recording: the WHOLE recording's numbers, every arm (W1189 §5 T2 scores the whole)
        fin = Arm(rec, os.path.join(out, "final"), a.trees, a.final_session, ledger, a.jobs)
        os.makedirs(fin.out, exist_ok=True)
        res["cut"] = {"session": arm.name, "arms": {k: {"open": len(v["open"]), "pairs": v["pairs"]}
                                                    for k, v in res["arms"].items()}}
        res["session"] = fin.name
        res["arms"] = fin.many([("family", fam, lp), ("wrong", family_arm(lib_wo, r["wrong"]), lp), ("hand", r.get("hand"), None),
                                ("rebuild", cur, lp)])
        res["residuals"] = classify_residuals(res["arms"]["rebuild"]["open"], cur)
        res["rebuild"]["open"] = len(res["arms"]["rebuild"]["open"])
        res["control"] = control_of(res, r) + " (whole recording)"
    json.dump(res, open(os.path.join(out, "rebuild.json"), "w"), indent=1)
    print_table(res)
    return 2 if res["control"].startswith("BROKEN") else 0


def stack_fact_words(lib, stack):
    """the fact kinds the family STATES (a switch of any other has nothing to switch): the persona document's facts[] of scope
    family lists the same — what an agent sees with `get profile:`; the kinds a switch may name are THE vocabulary's
    (profile_fields_src.switch_kinds(), W1334 §5.5 "The fact kinds")"""
    st = next((x for x in lib.get("families") or [] if x.get("name") == stack), {})
    sys.path.insert(0, os.path.dirname(HERE))
    import profile_fields_src   # noqa: E402  (THE host reader of src/common/profile_fields.h)
    return [w for w in profile_fields_src.switch_kinds() if w in st]


def family_arm(lib, family):
    """the options that put `family` in force with no device of the recording (W1334 §5.5: the family is a run-time layer — the
    model's own, else the one the unit's serial names; never the owner's choice): the serial of the family's first maker code,
    else (a family no serial names) its first other model by name"""
    st = next((x for x in lib.get("families") or [] if x.get("name") == family), None)
    if st is None:
        raise Broken("the library has no family %s" % family)
    if st.get("maker_codes"):
        return {"nSerial": st["maker_codes"][0] + "C0DE0001"}
    mods = {m.get("id"): m for m in lib.get("models", [])}
    host = next((d["name"] for d in lib["devices"] if (mods.get(d.get("model")) or {}).get("family") == family), None)
    if host is None:
        raise Broken("family %s: no serial names it and no other model of the library does — no family-only arm" % family)
    return {"persona": host}


def control_of(res, r):
    """the control (W1189 §5 T2): the wrong stack against the family. EQUAL = BROKEN PROBE (the scorer does not tell two stacks
    apart: nothing it says about a rebuild means anything); the wrong one strictly worse = the control holds; the wrong one
    BETTER = CONTROL INVERTED — the scorer discriminates, but the family's applied facts are further from the OEM than another
    family's (a stack whose facts are all provisional answers by the default policy): reported, the measurement goes on"""
    w, f = len(res["arms"]["wrong"]["open"]), len(res["arms"]["family"]["open"])
    if w == f and res["arms"]["wrong"]["open"] == res["arms"]["family"]["open"]:
        return "BROKEN PROBE: the wrong stack (%s) and the family (%s) score the same %d OPEN, difference for difference" % (
            r["wrong"], r["stack"], f)
    if w > f:
        return "the control holds: the wrong stack (%s) scores %d OPEN against the family's (%s) %d" % (r["wrong"], w, r["stack"], f)
    return ("CONTROL INVERTED: the wrong stack (%s) scores %d OPEN, the family (%s) %d — the scorer tells them apart, but the "
            "family's applied facts are further from the OEM's answers" % (r["wrong"], w, r["stack"], f))


def classify_residuals(open_rows, cur):
    out = {}
    for o in open_rows:
        c = residual_class(o)
        b = out.setdefault(c, {"n": 0, "by_kind": {}})
        b["n"] += 1
        kk = "%s %s" % (o["kind"], o.get("class"))
        b["by_kind"][kk] = b["by_kind"].get(kk, 0) + 1
    return out


def print_table(res):
    print("== %s — %s (%s)" % (res["recording"], res["about"], res.get("session")))
    if res.get("cut"):
        print("  the rounds ran on %s: %s" % (res["cut"]["session"], ", ".join(
            "%s %d" % (k, v["open"]) for k, v in sorted(res["cut"]["arms"].items()))))
    for k in ("family", "wrong", "hand", "rebuild"):
        x = res["arms"].get(k)
        if x:
            print("  %-8s OPEN %5d   (%s)" % (k, len(x["open"]), ", ".join("%s %d" % kv for kv in sorted(
                __import__("collections").Counter(o["kind"] for o in x["open"]).items()))))
    print("  control: %s" % res.get("control"))
    if res.get("rebuild"):
        print("  the rebuild's rows: %s" % json.dumps(res["rebuild"]["rows"], sort_keys=True))
        for c, b in sorted(res.get("residuals", {}).items()):
            print("  residual %-40s %4d  %s" % (c, b["n"], ", ".join("%s x%d" % kv for kv in sorted(b["by_kind"].items(),
                                                                                                 key=lambda x: -x[1])[:8])))


def cmd_score(a):
    for rec in ([a.recording] if a.recording else sorted(RECORDINGS)):
        p = os.path.join(a.out, rec, "rebuild.json")
        if os.path.isfile(p):
            res = json.load(open(p))
            if (res.get("arms") or {}).get("rebuild"):    # the classes as THIS scorer draws them
                res["residuals"] = classify_residuals(res["arms"]["rebuild"]["open"], (res.get("rebuild") or {}).get("rows"))
            print_table(res)
    return 0


def selftest():
    fails = []

    def expect(what, ok):
        print("  %-4s %s" % ("ok" if ok else "FAIL", what))
        if not ok:
            fails.append(what)
    rows = [{"kind": "result", "class": 287, "attr": None, "detail": "4 vs 0", "action": "get"},
            {"kind": "result", "class": 287, "attr": None, "detail": "040000 vs 008000", "action": "get_next"},
            {"kind": "mask", "class": 263, "attr": None, "detail": "0xf000 vs 0xf800", "action": "get"},
            {"kind": "value", "class": 256, "attr": 2, "detail": "attribute 2: 334e54524757313333307230323000 vs 00", "action": "get"},
            {"kind": "value", "class": 257, "attr": 2, "detail": "attribute 2: 86 vs a0", "action": "get"},
            {"kind": "upload_extra", "class": 65529, "attr": None, "detail": "ME 65529 0x0000: we upload it, the OEM does not",
             "action": "mib_upload_next"},
            {"kind": "upload_missing", "class": 350, "attr": None, "detail": "ME 350 0x0000: the OEM uploads it, we do not",
             "action": "mib_upload_next"},
            {"kind": "content", "class": 65300, "attr": None, "detail": "00 vs 01", "action": "set"}]
    p = propose(rows, {})
    expect("a result -> the custom profile's answer per action (get 4, get_next 4)",
           "287.get=4" in p.get("@answer", "") and "287.get_next=4" in p.get("@answer", ""))
    expect("a mask the OEM narrows -> its attr N=absent", p.get("@attr") == "263.5=absent")
    expect("ONU-G version -> ont_version text, ONU2-G OMCC -> omcc_version",
           p.get("ont_version") == "3NTRGW1330r020" and p.get("omcc_version") == "134")
    expect("an uploaded class the OEM lacks -> its class absent", p.get("@class") == "65529=absent")
    expect("nothing proposed for what the surface cannot carry (a missing ME, a content difference)",
           set(p) == {"@answer", "@attr", "ont_version", "omcc_version", "@class"})
    expect("a row in force is not proposed again", "@class" not in propose(rows, {"@class": "65529=absent"}))
    tm = propose([{"kind": "value", "class": 256, "attr": 4, "detail": "attribute 4: 01 vs 00", "action": "get"}], {})
    expect("ONU-G's traffic management option -> the custom profile's cell 256.4 (gpon.onu.tm_option is read no more)",
           tm == {"@cell": "256.4=1"})
    # (W1334 part R3b) what reaches the replay: a list of the custom profile as corpus_run's --profile-item, one per item, an
    # option of gpon.onu as --set — never an r683 option (persona_answer / persona_class / tm_option: omcid reads none of them)
    arm = Arm("x", "/nonexistent", "/t", "/s/2026-01-01_x", "/l", 1)
    cmd = []

    class Tied:
        def spawn_tied(self, c, **_k):
            cmd.extend(c)
            return None
    global _load
    keep_load = _load
    _load = lambda name: Tied()
    try:
        import tempfile
        with tempfile.TemporaryDirectory() as d:
            arm.out = d
            arm.start("a", {"@answer": "287.get=4 287.get_next=4", "@class": "65529=absent", "ont_version": "V1"})
    finally:
        _load = keep_load
    pi = [cmd[i + 1] for i, x in enumerate(cmd) if x == "--profile-item"]
    st = [cmd[i + 1] for i, x in enumerate(cmd) if x == "--set"]
    expect("a replay gets the lists as --profile-item LIST=ITEM and the options as --set (%s / %s)" % (pi, st),
           pi == ["answer=287.get=4", "answer=287.get_next=4", "class=65529=absent"] and st == ["ont_version=V1"])
    pt = policy_trials({"@policy": "unsupported=refuse"}, {"families": []}, "none")
    expect("the policy search tries every word of the policy, each name once, never the word in force",
           pt and all(ch["@policy"].count("unsupported=") == 1 for _n, ch, _w in pt) and
           "policy unsupported=refuse" not in [w for _n, _c, w in pt] and "policy unsupported=success" in [w for _n, _c, w in pt])
    ext = rows + [{"kind": "upload_extra", "class": 5, "attr": None, "detail": "ME 5 0x0101: we upload it", "action": "x"},
                  {"kind": "upload_missing", "class": 5, "attr": None, "detail": "ME 5 0x0180: the OEM uploads it", "action": "x"}]
    expect("a class the OEM uploads an instance of is never proposed absent (an extra instance is the template's)",
           "5=absent" not in propose(ext, {}).get("@class", ""))
    cl = classify_residuals(rows, {})
    expect("residuals: what the surface names -> the editor could; the upload (missing / extra) -> needs a fact kind; content -> code",
           cl.get("the editor could express it (tried, not kept)", {}).get("n") == 5 and
           cl.get("needs a fact kind", {}).get("n") == 2 and cl.get("needs code", {}).get("n") == 1)
    print("profile_rebuild selftest: %d failed" % len(fails))
    return 1 if fails else 0


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0], formatter_class=argparse.RawDescriptionHelpFormatter,
                                 epilog=__doc__.split("\n\n", 1)[1])
    ap.add_argument("cmd", choices=("run", "score", "list", "selftest"))
    ap.add_argument("--trees", default=None)
    ap.add_argument("--out", default=None)
    ap.add_argument("--recording", default=None)
    ap.add_argument("--session", default=None, help="the session directory to replay instead of the recording's own (e.g. "
                    "the FGW6's provisioning cut)")
    ap.add_argument("--rounds", type=int, default=3)
    ap.add_argument("--final-session", default=None, help="after the rounds on --session (a cut), replay every arm on this "
                    "session (the whole recording) for the numbers")
    ap.add_argument("--policy-search", action="store_true")
    ap.add_argument("--jobs", type=int, default=1)

    def usage_error(msg):
        ap.print_usage(sys.stderr)
        print("profile_rebuild: %s" % msg, file=sys.stderr)
        sys.exit(3)
    ap.error = usage_error
    a = ap.parse_args(argv)
    try:
        if a.cmd == "selftest":
            return selftest()
        if a.cmd == "list":
            for k, r in sorted(RECORDINGS.items()):
                print("%-22s %s\n%24s%s" % (k, r["about"], "", r.get("session") or os.path.join(big(), r["rec"])))
            return 0
        if not a.out:
            usage_error("--out DIR is required")
        a.out = os.path.abspath(a.out)
        if os.path.commonpath([a.out, REPO]) == REPO:
            usage_error("--out %s is inside the repository: the recordings are private (D12)" % a.out)
        if a.cmd == "score":
            return cmd_score(a)
        if not a.trees or not a.recording:
            usage_error("run needs --trees T and --recording NAME")
        a.trees = os.path.abspath(a.trees)
        if a.session:
            a.session = os.path.abspath(a.session)
        if a.final_session:
            a.final_session = os.path.abspath(a.final_session)
        return cmd_run(a)
    except Broken as e:
        print("profile_rebuild: BROKEN PROBE: %s" % e)
        return 2


if __name__ == "__main__":
    sys.exit(main())
