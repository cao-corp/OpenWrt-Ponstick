#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""profile_intake.py — a tester's exported ONT profile -> a PROVISIONAL library entry, "works on 1 line" (TASKS #734; W1189 §1.7
"Intake"). Host only: never run on a unit, and an entry it writes is never chosen automatically (W1189 §1.4 R1: a provisional
device is chosen only by its name).

    profile_intake.py EXPORT --report <port_scoping/tester_logs/DIR> [--name NAME] [--out <src/presets>] [--omng <build/mips/omng>]
                      [--omcid <build/mips/omcid>] [--trees T] [--skip-replay] [--operator T] [--country CC]
    profile_intake.py --selftest [--omng <build/mips/omng>]

THE CHECKS, each the one rule there is for it — nothing re-implemented here:
  0. THE LIMITS (W1419 S3 (e), W1410 H), each refused BY NAME before anything runs: a model with MIB rows (`mib_rows_text`,
     `rows_in_force`: a model with rows enters the library from the documents its firmware decode wrote, never from an export —
     the refusal says whether the library holds that firmware's rows already); the PON slot or the IP hosts beside the model's
     own MIB text (the owner's value folded into the model: the library's source states none beside a text)
  1. the applet's own import — THE PRODUCT'S IMPORTER: `omng profile import EXPORT --install-only --json`, the MIPS build in an
     image box (corpus_identity.applet_install: the image's root-lantiq, THIS tree's library as the unit's /usr/share/omci-ng,
     --omcid at /usr/sbin/omcid as its loader): the caps, the allow-list reader (a member no export may hold is refused by
     name), THE LOADER (`omcid --check-profile` on the very file it installs), and its credential scan — here the SHAPES
     (another unit's serial, a MAC, encoded data): this host knows none of the tester's values; his own were searched on his
     unit when the export was made (the applet refuses an export before it writes one)
  2. tester_report.py's credential rule (port_scoping/scripts/tester_report.py credential_scan: every credential-named member, the
     scrubber's D38 list) over the export's text
  3. the line held: the export's verdict says O5 and at least one service reached the router
  4. the contributor's own recorded session replayed WITH the profile is not worse than his unit's own run: `corpus_identity.py
     profile --out D --profile EXPORT SESSION` (the export installed by the same importer, the replay running the imported
     model); --skip-replay writes the entry with "replay: not run" in its provenance — never a silent pass
  5. the entry joins the library: lib_dist.lift (every member of the export's model placed in the source, or refused by name)
     then lib_dist.source() (one name per entry, its engine known, its MIB text named, every cell in a state) and
     test_library's device_problems() / personal() over it. An export's router advice is compiled (no text): each row's `src`
     names the intake
THE ENTRY (W1334: the source's two parts, lib_dist.lift): <out>/devices.d/<NAME>.json (the device entry: evidence provisional,
`lines` = the contributor's one line, `operators`, provenance in `src` / `lines[0].src`: the report) + <out>/models/<NAME>.json
(the model document: the export's identity as cells — a coordinate the export does not state is NOT KNOWN — its service point,
its facts, the template out to <out>/persona/<NAME>.ini and named by `mib`). NAME:
--name, else the export's name without x_ (the x_ space is the units' local profiles'). PROMOTION to model / maker is a
reviewed commit: a second independent line, or an OEM recording whose oem_answer_diff.py has 0 OPEN — the tool prints what is
missing.
Exit 0 written · 1 refused (the check, in words; nothing is left written) · 2 BROKEN PROBE (a program missing, a step that cannot
run) · 3 usage. Every qemu run belongs inside port_scoping/scripts/host_guard.sh (the caller's).
LIMITS: the entry's template is the export's `mib_text` with the FILLER in the identity's fields of its 256 / 257 lines
(lib_dist.lift: the cells are the identity's one carrier), whatever those fields held; the shapes catch another unit's values by their form only (a credential with no recognisable form passes if the tester's
unit did not have it); the replay is corpus_identity's (its own LIMITS: the OLT's RECORDED requests); the LIMITS above are refused,
never lifted — a rows model gets into the library by its decode (lib_dist.py's lift says the same: a rows model is not lifted).
"""
import argparse, copy, json, os, re, shutil, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ONG = os.path.abspath(os.path.join(HERE, "..", ".."))
TOP = os.path.dirname(ONG)
PR = os.path.join(ONG, "src", "presets")
sys.dont_write_bytecode = True
sys.path.insert(0, PR)
sys.path.insert(0, os.path.join(TOP, "port_scoping", "scripts"))

NAME_RE = re.compile(r"^[a-z0-9][a-z0-9_]{0,38}$")


class Refused(Exception):
    pass


class Broken(Exception):
    pass


# ------------------------------------------------------------------------------------------------------------ step 1: the applet
def applet_import(export, omng, omcid, work):
    """THE PRODUCT'S IMPORT (`omng profile import EXPORT --install-only --json`, corpus_identity.applet_install: the MIPS applet
    in an image box, THIS tree's library as the unit's, `omcid` its loader; no unit values) -> the applet's answer
    {ok, code, name, file}, or Refused (rc 3 / 4: the applet's own reason) / Broken"""
    ci = _ci()
    try:
        _name, _file, ans = ci.applet_install(export, omng, omcid, ONG, {}, os.path.join(work, "applet"),
                                              ci.image_rootfs(TOP))
    except ci.AppletRefused as e:
        raise Refused("the module's own import refuses it: %s" % e)
    except ci.AppletBroken as e:
        raise Broken("omng profile import could not judge it: %s" % e)
    return ans


def _ci():
    import importlib.util
    spec = importlib.util.spec_from_file_location("corpus_identity_intake", os.path.join(HERE, "corpus_identity.py"))
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


# ------------------------------------------------------------------------------------------------------------ the LIMITS
# W1334 (W1419 S3 (e), W1410 H): what an export may hold that no library entry can be lifted from — each refused BY NAME, first
ROWS_MEMBERS = ("mib_rows", "mib_rows_text", "rows_in_force")


def limits(doc, library):
    """the intake's LIMITS over an export document: a model with MIB rows (its source is its firmware decode's documents: the
    library either holds them already, or must get them from a decode — never from an export); the PON slot or the IP hosts
    beside the model's own MIB text (the library's source states no owner's value beside a text, lib_dist.py). -> None, or
    Refused. (A member the export may not hold at all is the applet's to refuse — its allow-list, step 1 — and every member the
    model holds is placed by lib_dist.lift or refused by it, by name: nothing is dropped)"""
    m = doc.get("model") if isinstance(doc.get("model"), dict) else {}
    rows = [k for k in ROWS_MEMBERS if k in m]
    if rows:
        ref = (m.get("oem_tables") or {}).get("sha256")
        held = [mo.get("id") for mo in library.get("models") or []
                if ref and mo.get("mib_rows") and (mo.get("oem_tables") or {}).get("sha256") == ref]
        raise Refused("LIMIT: the export's model has MIB rows (%s): a model with rows enters the library from the documents its "
                      "firmware decode wrote, never from an export — %s" % (
                          ", ".join(rows), "the library holds that firmware's rows already (%s)" % ", ".join(sorted(set(held)))
                          if held else "the library holds no rows of its firmware: they need its decode"))
    shape = [k for k in ("pon_slot", "ip_hosts") if k in m]
    if shape and "mib_text" in m:
        raise Refused("LIMIT: the export carries %s beside its own MIB text — the owner's value folded into the model; the "
                      "library's source states no such value beside a model's text, so no entry can be made of it" %
                      " and ".join(shape))


# ------------------------------------------------------------------------------------------------------------ step 2: D38's rule
def credential_rule(text):
    import tester_report
    _, n = tester_report.credential_scan(text)
    if n:
        raise Refused("tester_report's credential rule finds %d credential value(s) in the export" % n)


# ------------------------------------------------------------------------------------------------------------ step 3: the line
def line_held(doc, op, cc):
    v = doc.get("verdict") or {}
    if v.get("o5") is not True:
        raise Refused("the export's line was not in O5 when it was made: no evidence the profile works on it")
    svcs = [s for s in v.get("services") or [] if s.get("delivered") is True]
    if not svcs:
        raise Refused("the export's line delivered no service to the router: no evidence the profile works on it")
    ln = doc.get("line") or {}
    op = op or ln.get("operator")
    cc = cc or ln.get("country")
    olt = ((ln.get("olt") or {}).get("vendor") or "")
    if not op or not cc:
        raise Refused("a line needs its operator and country (the export carries none: --operator / --country)")
    if not re.fullmatch(r"[A-Z]{2}", cc):
        raise Refused("the country must be two capital letters")
    if not re.fullmatch(r"[A-Za-z0-9]{4}", olt):
        raise Refused("the export does not name the OLT's vendor (4 characters): the line cannot be cited")
    return op, cc, olt, v, svcs


# ------------------------------------------------------------------------------------------------------------ step 4: the replay
def replay(export, session, trees, work):
    ci = os.path.join(HERE, "corpus_identity.py")
    out = os.path.join(work, "replay")
    cmd = [sys.executable, "-I", ci, "profile", "--out", out, "--profile", export, session] + (["--trees", trees] if trees else [])
    r = subprocess.run(cmd, capture_output=True, text=True)
    try:
        res = json.load(open(os.path.join(out, "profile_check.json")))
    except (OSError, ValueError):
        raise Broken("corpus_identity.py profile gave no profile_check.json (exit %d): %s" % (r.returncode, r.stdout[-300:]))
    if res.get("not_worse") is not True:
        raise Refused("the contributor's own session replayed with the profile is worse than his unit's run: %s" %
                      (res.get("why") or "no reason given"))
    return res


# ------------------------------------------------------------------------------------------------------------ step 5: the entry
def entry_of(doc, name, op, cc, olt, verdict, svcs, report, replayed):
    # (library format 4: the export holds the device's entry and its model; the entry is built from both together)
    dev = dict(copy.deepcopy(doc["device"]), **{k: v for k, v in copy.deepcopy(doc.get("model") or {}).items() if k != "id"})
    dev.pop("model", None)
    tmpl = dev.pop("mib_text", None)
    dev.pop("mib", None)
    dev["name"] = name
    if tmpl:
        dev["mib"] = name + ".ini"
    dev["evidence"] = "provisional"
    rel = os.path.relpath(os.path.abspath(report), TOP)
    made = doc.get("made_with") or "?"
    dev["lines"] = [{"operator": op, "country": cc, "olt_vendor": olt, "image": made[:16],
                     "src": "DATA: %s — the contributor's export (made with %s): O5 held %s s, %d service(s) delivered (%s); "
                            "replay: %s" % (rel, made, verdict.get("held_s"), len(svcs),
                                            ", ".join(sorted({s.get("kind") or "?" for s in svcs})), replayed)}]
    ops = list(dev.get("operators") or [])
    if op not in ops:
        ops.append(op)
    dev["operators"] = ops[:16]
    bo = doc.get("based_on") or {}
    dev["src"] = ("INTAKE (tools/corpus/profile_intake.py): the profile a tester exported from his unit — based on %s, %d change(s) "
                  "— filed as %s; provisional until a second independent line or an OEM recording proves it" % (
                      bo.get("label") or bo.get("name") or "no shipped device", len(doc.get("changes") or []), rel))
    # (an export carries the router advice as compiled — no text; the source's every advice row states its own src: W1334
    # part R3b, a real export of a shipped model with advice was refused by the library's checks for want of it)
    for ra in dev.get("router_advice") or []:
        if isinstance(ra, dict) and "src" not in ra:
            ra["src"] = "INTAKE: the contributor's exported profile states it (%s)" % rel
    return dev, tmpl


def write_entry(out, dev, tmpl):
    import lib_dist, test_library
    dd, md, pd = os.path.join(out, "devices.d"), os.path.join(out, "models"), os.path.join(out, "persona")
    pj, pm, pi = (os.path.join(dd, dev["name"] + ".json"), os.path.join(md, dev["name"] + ".json"),
                  os.path.join(pd, dev["name"] + ".ini"))
    if os.path.exists(pj) or os.path.exists(pm) or os.path.exists(pi):
        raise Refused("%s is a device of the library already" % dev["name"])
    probs = test_library.device_problems(dev, dev["name"], False) + ["%s at %s" % (r, p) for r, p, _ in test_library.personal(dev)]
    if probs:
        raise Refused("the entry does not pass the library's checks: " + "; ".join(probs[:4]))
    try:
        entry, model, tmpl = lib_dist.lift(*lib_dist.split_view(dev), "the contributor's exported profile states none "
                                           "(tools/corpus/profile_intake.py): the stock ONT's firmware or a recording of it settles "
                                           "it", mib_text=tmpl)
    except lib_dist.Refused as e:
        raise Refused("the entry has no form in the library's source: %s" % e)
    written = []
    for d_, p_, doc in ((dd, pj, entry), (md, pm, model)):
        os.makedirs(d_, exist_ok=True)
        with open(p_, "w") as f:
            f.write(json.dumps(doc, indent=1, ensure_ascii=False) + "\n")
        written.append(p_)
    if tmpl:
        os.makedirs(pd, exist_ok=True)
        with open(pi, "w") as f:
            f.write(tmpl)
        written.append(pi)
    try:
        lib_dist.source(out)
    except lib_dist.Refused as e:
        for p in written:
            os.unlink(p)
        raise Refused("the entry does not join the library: %s" % e)
    return written


def intake(a, export, work):
    try:
        text = open(export, encoding="utf-8").read()
        doc = json.loads(text)
    except (OSError, ValueError) as e:
        raise Refused("%s is not a readable export: %s" % (export, e))
    if not isinstance(doc, dict) or doc.get("kind") != "export" or doc.get("format") != 4:
        raise Refused("%s is not a profile export (format 4, kind export)" % export)
    name = a.name or re.sub(r"^x_", "", str((doc.get("device") or {}).get("name") or ""))
    if not NAME_RE.match(name) or name.startswith("x_"):
        raise Refused("the entry's name %r is not one a library device may have (a-z, 0-9, _; never x_…): --name" % name)
    try:
        library = json.load(open(os.path.join(ONG, "build", "personas.json")))
    except (OSError, ValueError) as e:
        raise Broken("this tree's library is not built (make -C omci-utils-ng library): %s" % e)
    limits(doc, library)
    plan = applet_import(export, a.omng, a.omcid, work)
    credential_rule(text)
    op, cc, olt, verdict, svcs = line_held(doc, a.operator, a.country)
    if a.skip_replay:
        replayed = "not run (--skip-replay)"
    else:
        r = replay(export, os.path.basename(os.path.normpath(a.report)), a.trees, work)
        replayed = "not worse than the unit's own run (%s)" % (r.get("why") or "corpus_identity")
    dev, tmpl = entry_of(doc, name, op, cc, olt, verdict, svcs, a.report, replayed)
    written = write_entry(a.out, dev, tmpl)
    return plan, dev, written


# ------------------------------------------------------------------------------------------------------------ selftest
def selftest(a):
    import lib_dist
    work = tempfile.mkdtemp(prefix="pf_intake_")
    ok = bad = 0

    def check(cond, what, detail=""):
        nonlocal ok, bad
        if cond:
            ok += 1
        else:
            bad += 1
            print("  FAIL %s %s" % (what, str(detail)[:400]))

    try:
        fgw6 = [d for d in lib_dist.device_views(PR) if d["name"] == "fgw6"][0]
        pr = os.path.join(work, "presets")
        shutil.copytree(PR, pr, ignore=shutil.ignore_patterns("__pycache__"))
        stand = os.path.join(work, "omcid_standin")
        with open(stand, "w") as f:
            f.write("#!/bin/sh\n[ \"$1\" = --check-profile ] || exit 2\ngrep -q LOADER_REFUSES \"$2\" && { echo "
                    "'{\"ok\":false,\"error\":\"is not one of its words\"}'; exit 1; }\necho '{\"ok\":true,\"error\":null}'\n")
        os.chmod(stand, 0o755)
        # (an export never carries evidence_from: the applet's import refuses the member — the selftest failed 9 of 11 on
        # master since W1208 gave fgw6 one, unseen because no suite runs it: W1334)
        dev = {k: v for k, v in fgw6.items() if not lib_dist.is_text(k) and k not in ("oem", "match", "lines", "operators", "mib",
                                                                                    "evidence_from")}
        dev["name"] = "x_mybox"
        dev["evidence"] = "provisional"
        # an export's template as r681-r683 wrote it: the identity in its 256 / 257 lines (lift writes the filler there)
        dev["mib_text"] = open(os.path.join(PR, "persona", fgw6["mib"])).read().replace("256 0 " + "\\0" * 4 + " ", "256 0 PTIN ", 1)
        ent, mod = lib_dist.split_view(dev)
        good = {"format": 4, "kind": "export", "made_with": "r681", "device": ent, "model": mod,
                "based_on": {"name": "fgw6", "key": None, "label": fgw6.get("label")}, "changes": [{"field": "ont_version",
                                                                                                    "from": "a", "to": "b"}],
                "line": {"operator": "MEO", "country": "PT", "olt": {"vendor": "PTIN", "version": "1"}},
                "verdict": {"o5": True, "held_s": 86400, "mib_uploads": 1, "mib_resets_24h": 0,
                            "services": [{"kind": "internet", "delivered": True}]}}
        report = os.path.join(TOP, "port_scoping", "tester_logs", "2026-11-09_r679_notjones_ptin")

        def run(doc, name=None, replay_res=None, tag="x", loader=None):
            p = os.path.join(work, tag + ".json")
            with open(p, "w") as f:
                f.write(json.dumps(doc))
            ns = argparse.Namespace(name=name, out=pr, omng=a.omng, omcid=loader or stand, operator=None, country=None,
                                    skip_replay=replay_res is None, trees=None, report=report)
            before = sum((sorted(os.listdir(os.path.join(pr, x))) for x in ("devices.d", "models", "persona")), [])
            global replay
            keep = replay
            if replay_res is not None:
                replay = lambda *x: (_ for _ in ()).throw(Refused("worse: " + replay_res["why"])) if not replay_res["not_worse"] \
                    else replay_res
            try:
                res = ("ok", intake(ns, p, os.path.join(work, "w_" + tag)))
            except Refused as e:
                res = ("refused", str(e))
            except Broken as e:
                res = ("broken", str(e))
            finally:
                replay = keep
            after = sum((sorted(os.listdir(os.path.join(pr, x))) for x in ("devices.d", "models", "persona")), [])
            return res, before, after

        (v, r), b0, a0 = run(good, tag="good")
        check(v == "ok", "a clean export becomes an entry", r)
        if v == "ok":
            e = json.load(open(os.path.join(pr, "devices.d", "mybox.json")))
            mo = json.load(open(os.path.join(pr, "models", "mybox.json")))
            check(e["name"] == "mybox" and e["evidence"] == "provisional" and len(e["lines"]) == 1 and
                  e["lines"][0]["operator"] == "MEO" and e["lines"][0]["olt_vendor"] == "PTIN" and e["model"] == "mybox" and
                  mo["mib"]["file"] == "mybox.ini" and "mib_text" not in e and "mib_text" not in mo and
                  "replay: not run" in e["lines"][0]["src"] and e["operators"] == ["MEO"],
                  "the entry: provisional, works on 1 line (cited), its model document and template beside it, unreplayed said",
                  json.dumps(e)[:400])
            import ident_cells
            got = open(os.path.join(pr, "persona", "mybox.ini")).read()
            check(got == ident_cells.fill(dev["mib_text"]) and got != dev["mib_text"],
                  "the template byte for byte, the identity's fields the filler (the export's held a vendor id)")
            m = {d["name"] for d in lib_dist.source(pr)[0]}
            check("mybox" in m, "the entry joins the library (lib_dist.source)")
            back = next(d for d in lib_dist.device_views(pr) if d["name"] == "mybox")
            same = all(lib_dist.dist(back).get(k) == lib_dist.dist(v) for k, v in dev.items() if k not in ("name", "evidence", "mib_text"))
            check(same, "the entry compiles back to the export's device, member for member",
                  [k for k, v in dev.items() if k not in ("name", "evidence", "mib_text") and lib_dist.dist(back).get(k) != lib_dist.dist(v)])
        cases = [
            ("a credential-named member (tester_report's rule)", lambda d: d["model"].setdefault("classes", []).append(
                {"class": 256, "password": "abc123x"}), None, "credential"),
            ("another unit's serial in the template (the applet's scan)", lambda d: d["model"].__setitem__(
                "mib_text", d["model"]["mib_text"] + "6 0x0101 ALCLF8E5D6C2\n"), None, "serial"),
            ("the loader refuses", lambda d: d["model"].__setitem__("policy", {"behaviours": ["LOADER_REFUSES"]}), None,
             "is not one of its words"),
            ("the line did not hold", lambda d: d["verdict"].__setitem__("o5", False), None, "O5"),
            ("no service delivered", lambda d: d["verdict"].__setitem__("services", []), None, "no service"),
            ("a name the library has", lambda d: None, "fgw6", "already"),
            ("an x_ name asked for", lambda d: None, "x_y", "never x_"),
            # THE LIMITS (W1419 S3 (e), W1410 H), each by name before anything runs (W1334 part R3b: until then a rows export
            # died in lift's generic "no place in the source", a slot beside a text in the library's source check, and a member
            # the intake does not read was dropped without a word)
            ("a model with MIB rows (a rows export: the library takes rows from a decode, never an export)",
             lambda d: d["model"].update(mib_rows_text="[]", rows_in_force=["model"]), None, "LIMIT: the export's model has MIB rows"),
            ("the PON slot beside the model's own text", lambda d: d["model"].__setitem__("pon_slot", 4), None,
             "LIMIT: the export carries pon_slot beside its own MIB text"),
            ("the IP hosts beside the model's own text", lambda d: d["model"].__setitem__("ip_hosts", 2), None,
             "LIMIT: the export carries ip_hosts beside its own MIB text"),
            ("a member no export holds (the applet's allow-list refuses it)", lambda d: d.__setitem__("leaves_note", "x"), None,
             "the module's own import refuses it: the export has a member"),
        ]
        for i, (what, mut, nm, want) in enumerate(cases):
            d = copy.deepcopy(good)
            d["device"]["name"] = "x_case%d" % i
            mut(d)
            (v, r), b, af = run(d, name=nm, tag="c%d" % i)
            check(v == "refused" and want in r and b == af, "refused, nothing written: " + what, "%s: %s" % (v, r))
        # the router advice as an export writes it — compiled, no text (W1334 part R3b: a real export of fgw6 was refused by the
        # library's checks, "router_advice[0]: … src are required"): an entry, each advice row's src naming the intake
        d = copy.deepcopy(good)
        d["device"]["name"] = "x_adv"
        for ra in d["device"].get("router_advice") or []:
            ra.pop("src", None)
        (v, r), b, af = run(d, tag="adv")
        e = json.load(open(os.path.join(pr, "devices.d", "adv.json"))) if v == "ok" else {}
        check(v == "ok" and bool(good["device"].get("router_advice")) and
              all("INTAKE" in (ra.get("src") or "") for ra in e.get("router_advice") or [None]),
              "an export's router advice without its texts becomes the entry's, its source the intake", r)
        # the module's REAL loader (this tree's MIPS omcid in the box, its library the unit's): the clean export installs
        if os.path.isfile(a.omcid):
            d = copy.deepcopy(good)
            d["device"]["name"] = "x_real"
            (v, r), b, af = run(d, tag="real", loader=a.omcid)
            check(v == "ok" and r[0].get("name") == "x_real" and r[0].get("code") == "installed",
                  "the clean export through the real loader (omcid --check-profile in the box): installed as x_real", r)
        else:
            check(False, "BROKEN PROBE: no %s for the real loader's case (make -C omci-utils-ng build/mips/omcid)" % a.omcid)
        d = copy.deepcopy(good)
        d["device"]["name"] = "x_rep"
        (v, r), b, af = run(d, replay_res={"not_worse": False, "why": "the internet service no longer reaches the router"},
                            tag="rep")
        check(v == "refused" and "worse" in r and b == af, "the replay worse than the unit's run: refused", r)
        (v, r), b, af = run(dict(d, device=dict(d["device"], name="x_rep2")), replay_res={"not_worse": True, "why": "SAME"},
                            tag="rep2")
        check(v == "ok" and os.path.exists(os.path.join(pr, "devices.d", "rep2.json")) and
              os.path.exists(os.path.join(pr, "models", "rep2.json")) and
              "not worse" in json.load(open(os.path.join(pr, "devices.d", "rep2.json")))["lines"][0]["src"],
              "the replay not worse: written, said in the line's source", r)
        # the replay step's own result read: a run that writes no profile_check.json is BROKEN PROBE, never a pass
        try:
            replay(os.path.join(work, "good.json"), "no_such_session_x", None, os.path.join(work, "rp"))
            what = "ran"
        except Broken as e:
            what = "broken: %s" % e
        except Refused as e:
            what = "refused: %s" % e
        check(what.startswith("refused") and "no session no_such_session_x" in what,
              "the replay of a session the corpus lacks: refused with corpus_identity's reason, never a pass", what)
    finally:
        shutil.rmtree(work, ignore_errors=True)
    print("profile_intake selftest: %d checks, %d failed" % (ok + bad, bad))
    return 1 if bad else 0


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("export", nargs="?")
    ap.add_argument("--report")
    ap.add_argument("--name")
    ap.add_argument("--out", default=PR)
    ap.add_argument("--omng", default=os.path.join(ONG, "build", "mips", "omng"))
    ap.add_argument("--omcid", default=os.path.join(ONG, "build", "mips", "omcid"))
    ap.add_argument("--trees")
    ap.add_argument("--operator")
    ap.add_argument("--country")
    ap.add_argument("--skip-replay", action="store_true")
    ap.add_argument("--selftest", action="store_true")
    try:
        a = ap.parse_args()
    except SystemExit as e:
        sys.exit(0 if e.code == 0 else 3)
    if not os.path.isfile(a.omng):
        print("BROKEN PROBE: no %s (make -C omci-utils-ng build/mips/omng)" % a.omng)
        sys.exit(2)
    if a.selftest:
        sys.exit(selftest(a))
    if not a.export or not a.report:
        print("usage: profile_intake.py EXPORT --report <tester_logs dir> [options] (see --help)")
        sys.exit(3)
    if not os.path.isdir(a.report):
        print("usage: --report %s is not a directory" % a.report)
        sys.exit(3)
    work = tempfile.mkdtemp(prefix="pf_intake_")
    try:
        plan, dev, written = intake(a, os.path.abspath(a.export), work)
    except Refused as e:
        print("REFUSED: %s" % e)
        sys.exit(1)
    except Broken as e:
        print("BROKEN PROBE: %s" % e)
        sys.exit(2)
    finally:
        shutil.rmtree(work, ignore_errors=True)
    print("written: %s" % ", ".join(os.path.relpath(p, TOP) for p in written))
    print("grade: provisional — works on 1 line (%s, %s); chosen only by its name, never automatically" % (
        dev["lines"][0]["operator"], dev["lines"][0]["country"]))
    print("the module's own import takes it: it installs as %s (%s)" % (plan.get("name"), plan.get("file")))
    print("promotion to model / maker (a reviewed commit) needs: a second independent line, or an OEM recording whose "
          "oem_answer_diff.py has 0 OPEN")
    sys.exit(0)


if __name__ == "__main__":
    main()
