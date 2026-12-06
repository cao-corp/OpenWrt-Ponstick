#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""candidate_profile.py — W1441 part TX: a CANDIDATE model, installable BY NAME beside the shipped entries (the installed-model
path: `omng profile import`, /etc/omci-ng/models/x_<name>.json), for a model a line already runs. A shipped model that a line runs
is never changed in place (W1440 §6 rule 4): its better version is a candidate its tester installs by name first, and the shipped
entry flips in the release after.

    candidate_profile.py --list [--tree T]
    candidate_profile.py stamp NAME [--tree T]          (run it with python3 -I: it reads the parent's OEM reference)
    candidate_profile.py build NAME [--out FILE] [--tree T] [--jobs N]
    candidate_profile.py build --all --out-dir DIR [--tree T] [--jobs N]
    candidate_profile.py shown DEVICE [--upload-only CLASS.ATTR …]   (python3 -I: the SHIPPED text model's UNI row and upload-only
                                                                       values from its OEM reference — W1441 part UT, see shown())

THE SOURCE: src/presets/candidates/NAME.json — {"format": "oem-candidate-1", "name": NAME (the file's; the installed profile is
x_NAME: a-z 0-9 _, at most 38), "parent": a device of src/presets/devices.d, "label" (<= 80: what the owner's list shows),
"src", "mib": {the members ADDED to the parent model's `mib`: "classes" [ROW…] (appended to its rows), "upload" [PLAN…] (its
upload plan; the parent states none), and — where the parent states none — "configuration", "builds", "evidence"
(mib_rows.py: required beside rows)]}. Nothing else is a member; the shapes are mib_rows.py's and lib_dist.py's, checked by the
compile. lib_dist.py never reads candidates/: the shipped library is the same with or without them.
STAMP: the parent's OEM reference (oem_upload_refs.json: a vendor tool's trace or a recording — its FIRST complete upload, read by
oem_upload_diff.trace_upload; a capture through pcap2rec.py into a mode-700 scratch directory, removed; an OEM ONT's own omcid
log session through oem_upload_diff.bcmlog_upload — an attribute the log could not show is not stated, and an instance whose
records the log lost takes the row's common values alone) -> the candidate's rows of
the T-CONT 262, priority queue 277 and traffic scheduler 278 (every id the OEM uploads, every attribute its records carry, split
along omcid's layout of the class — lib_dist.omcid_layouts —, 262's attribute 1, the Alloc-ID, never) and its upload plan (the
OEM's records in its order: class, id, mask; no byte of any other class is taken), in the reference's modes. Every other member
of the candidate stays as written. Refused: a reference of another kind, a record whose instance neither the parent's MIB text,
its rows, the stamped rows nor an engine-owned class gives, an OLT-created class in the upload (the reference is not the upload
after a MIB reset).
BUILD: the parent model with the candidate's `mib` merged in its place, in a scratch copy of src/presets, compiled
(decode_compile_check._write_lib: lib_dist's own compile) -> a unit root by name of the parent (profile_roundtrip.make_root) ->
omcid's own export of the profile in force (omcid_mibdump --export: what `ubus call omcid profile_export` answers; the parent's
match list dropped in the scratch copy, so its provisional rows are in force by name — as the installed profile's are, never
automatic — and rows_in_force names every evidence class of its rows, checked) -> an EXPORT
DOCUMENT (format 4, kind export: what `omng profile export` writes and `omng profile import` takes) whose device and model are
named x_NAME, labelled with the candidate's label, its evidence provisional, based_on the parent, through the applet's own
allow-list (allowed_keys: what `omng profile export` writes; the parent's oem text is not exported). Default --out:
omci-utils-ng/build/candidates/x_NAME.ontprofile.json.
installed(EXPORT) (importable): the local profile file the import installs from it (src/profile/pf_doc.c pf_import_read: the name
forced, the evidence provisional, the model's id the name, provenance texts dropped) — oem_upload_diff.py --candidate plants it.
HOW A TESTER INSTALLS ONE: the file onto the module (scp to /tmp), then `omng profile import /tmp/x_NAME.ontprofile.json`
(installs it and tries it as the model: the trial reverts by itself, and removes the file, unless the line then holds) — or
`--install-only` and the model chosen by name (gpon.onu.persona x_NAME, the GPON › Identity page); `omng profile remove x_NAME`
takes it away.
Exit 0 done · 1 refused (the candidate, the compile, the reference: said) · 2 BROKEN PROBE (a tool, the harness, a reference
absent) · 3 usage.
LIMITS: the export is the HOST build's (the harness's fake device: no unit value is in it); the import's own checks (the applet's
allow-list, its credential scan) run on the unit or in corpus_identity.py profile, not here; a candidate is measured by
oem_upload_diff.py --candidate and replayed by corpus_identity.py profile — this tool proves only that it compiles and exports."""
import argparse
import copy
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
TREE = os.path.abspath(os.path.join(HERE, "..", "..", ".."))
FORMAT = "oem-candidate-1"
MEMBERS = ("format", "name", "parent", "label", "about", "src", "mib")
MIB_MEMBERS = ("classes", "upload", "configuration", "builds", "evidence", "src")
NAME_RE = re.compile(r"^[a-z0-9][a-z0-9_]{0,37}$")
QOS = (262, 277, 278)
OLT_MADE = (45, 47, 84, 130, 171, 266, 268, 280, 281, 298, 299, 309, 310)   # classes only an OLT's Create makes (G.988)
TEXT_KEY = re.compile(r"^(about|note|src|.+_src)$")
# src/profile/pf_doc.c STRUCT_KEYS: the members every entry carries besides the exported fields (pf_device_key_ok)
STRUCT_KEYS = ("name", "label", "evidence", "mib_text", "mib_rows_text", "rows_in_force", "model", "id")


class Refused(Exception):
    pass


class Broken(Exception):
    pass


def _mod(name, path):
    import importlib.util
    if name in sys.modules:
        return sys.modules[name]
    spec = importlib.util.spec_from_file_location(name, path)
    m = importlib.util.module_from_spec(spec)
    sys.modules[name] = m
    spec.loader.exec_module(m)
    return m


def presets(tree):
    return os.path.join(tree, "omci-utils-ng", "src", "presets")


CAND_REL = "omci-utils-ng/src/presets/candidates"   # (the candidates' directory, read whole: names())


def cand_dir(tree):
    return os.path.join(tree, CAND_REL)


def names(tree):
    d = cand_dir(tree)
    return sorted(f[:-5] for f in os.listdir(d) if f.endswith(".json")) if os.path.isdir(d) else []


def load(tree, name):
    """the candidate document NAME, its members checked -> (doc, the parent's device entry, the parent's model document)"""
    p = os.path.join(cand_dir(tree), name + ".json")
    try:
        doc = json.load(open(p, encoding="utf-8"))
    except (OSError, ValueError) as e:
        raise Refused("candidate %s: %s" % (name, e))
    bad = sorted(set(doc) - set(MEMBERS))
    if bad or doc.get("format") != FORMAT or doc.get("name") != name or not NAME_RE.match(name or ""):
        raise Refused("candidate %s: format %s, its name the file's (a-z 0-9 _, at most 38), members among %s%s" % (
            name, FORMAT, ", ".join(MEMBERS), " — not %s" % ", ".join(bad) if bad else ""))
    if not (isinstance(doc.get("label"), str) and 0 < len(doc["label"]) <= 80) or not doc.get("src"):
        raise Refused("candidate %s: a label (1-80 characters) and its src" % name)
    mib = doc.get("mib")
    if not isinstance(mib, dict) or not mib or set(mib) - set(MIB_MEMBERS):
        raise Refused("candidate %s: mib holds what it adds to the parent's: %s" % (name, ", ".join(MIB_MEMBERS)))
    dp = os.path.join(presets(tree), "devices.d", str(doc.get("parent")) + ".json")
    if not os.path.isfile(dp):
        raise Refused("candidate %s: its parent %s is no device of devices.d" % (name, doc.get("parent")))
    dev = json.load(open(dp, encoding="utf-8"))
    model = json.load(open(os.path.join(presets(tree), "models", dev["model"] + ".json"), encoding="utf-8"))
    return doc, dev, model


def merged(model, doc):
    """the parent's model document with the candidate's mib merged in -> a new document (Refused where both state a member)"""
    m = copy.deepcopy(model)
    mib = m.setdefault("mib", {})
    add = doc["mib"]
    if add.get("classes"):
        mib["classes"] = list(mib.get("classes") or []) + copy.deepcopy(add["classes"])
    for k in ("upload", "configuration", "builds", "evidence"):
        if k in add:
            if k in mib:
                raise Refused("candidate %s: its parent's model already states mib.%s" % (doc["name"], k))
            mib[k] = copy.deepcopy(add[k])
    return m


# ------------------------------------------------------------------------------------------------------------ stamp
def _oud():
    return _mod("cp_oud", os.path.join(HERE, "oem_upload_diff.py"))


def reference_records(tree, device):
    """the parent's OEM upload records [(class, inst, mask, values)] and the reference's modes (None = every mode)"""
    oud = _oud()
    refs = oud.load_refs(tree)
    r = refs.get(device)
    if not r:
        raise Broken("%s: oem_upload_refs.json has no entry for it" % device)
    if r["kind"] not in ("vendor_tool", "recording"):
        raise Refused("%s: its reference is a %s — a candidate is stamped from a vendor tool's trace or a recording" % (
            device, r["kind"]))
    cr = _mod("cp_corpus_run", os.path.join(HERE, "corpus_run.py"))
    path, _private = oud.resolve(type("C", (), {"tree": tree, "cr": cr})(), r["path"])
    if not os.path.isfile(path):
        raise Broken("%s: its reference %s is not on this machine" % (device, r["path"]))
    if path.endswith(".json"):   # (an OEM ONT's own omcid log session — W1443 part GD: its ids from the entry's ids document)
        ids_path, _p = oud.resolve(type("C", (), {"tree": tree, "cr": cr})(), r["ids"])
        try:
            _cnt, recs, _gaps = oud.bcmlog_upload(path, ids_path)
        except oud.Broken as e:
            raise Broken("%s: %s" % (device, e))
        return recs, r.get("modes")
    tmp = None
    try:
        if path.endswith((".pcap", ".pcapng")):
            tmp = tempfile.mkdtemp(prefix="cand_ref.", dir=os.environ.get("TMPDIR"))
            os.chmod(tmp, 0o700)
            rec = os.path.join(tmp, "ref.rec")
            rr = subprocess.run([sys.executable, "-I", os.path.join(HERE, "pcap2rec.py"), path, rec, "--clock", "zero"],
                                capture_output=True, text=True)
            if rr.returncode not in (0, 1) or not os.path.isfile(rec):
                raise Broken("%s: pcap2rec could not read its capture (rc %d)" % (device, rr.returncode))
            path = rec
        try:
            _cnt, recs = oud.trace_upload(path)
        except oud.Broken as e:
            raise Broken("%s: %s" % (device, e))
    finally:
        if tmp:
            shutil.rmtree(tmp, ignore_errors=True)
    return recs, r.get("modes")


def qos_rows(tree, recs, modes, device):
    """the OEM's T-CONTs, queues and schedulers as rows (the one form: values common to every id, values_by_id the rest)"""
    sys.path.insert(0, presets(tree))
    lib_dist = _mod("lib_dist", os.path.join(presets(tree), "lib_dist.py"))
    out = []
    for c in QOS:
        lay = lib_dist.omcid_layouts(c)
        if len(lay) != 1:
            raise Broken("class %d: omcid holds %d layouts of it — one is needed to split its records" % (c, len(lay)))
        size = {n: s for n, (s, _f) in lay[0].items()}
        per = {}
        for cc, i, mask, vals in recs:
            if cc != c:
                continue
            at, v = 0, per.setdefault(i, {})
            unk = getattr(vals, "unknown", frozenset())   # (a recording's attribute it could not show: oem_upload_diff.RefVal)
            for n in range(1, 17):
                if mask & (0x8000 >> (n - 1)):
                    if n not in size:
                        raise Refused("%s: a record of %d #0x%04x names attribute %d, which omcid's class lacks" % (device, c, i, n))
                    if vals is not None and n not in unk and not (c == 262 and n == 1):   # (the Alloc-ID: never a candidate's)
                        v[str(n)] = vals[at:at + size[n]].hex()
                    at += size[n]
        if not per:
            continue
        ids = sorted(per)
        # (common: what every id whose values the reference holds agrees on — an id it holds no byte of, a record the log lost,
        #  takes the common values and states nothing of its own)
        held = [i for i in ids if per[i]]
        keys = sorted({k for v in per.values() for k in v}, key=int)
        common = {k: per[held[0]][k] for k in keys if all(per[i].get(k) == per[held[0]].get(k) for i in held)} if held else {}
        byid = {str(i): {k: v for k, v in sorted(per[i].items(), key=lambda kv: int(kv[0])) if k not in common} for i in ids}
        row = {"class": c, "ids": ids}
        if modes:
            row["modes"] = list(modes)
        if common:
            row["values"] = common
        if any(byid.values()):
            row["values_by_id"] = {k: v for k, v in byid.items() if v}
        row.update({"evidence": "provisional", "routine": "the OEM's MIB upload: its records of the class",
                    "address": "oem_upload_refs.json %s (its first complete upload)" % device,
                    "rule": "every id the OEM uploads, every attribute its records carry, split along omcid's layout of the "
                            "class%s" % (" (attribute 1, the Alloc-ID, not taken)" if c == 262 else ""),
                    "src": "candidate_profile.py stamp: the OEM's upload of the parent's reference — what the OLT reads of "
                           "the T-CONTs, queues and schedulers; the module runs its own MIB text's (omcid_present.c THE "
                           "BINDING RULE)"})
        out.append(row)
    return out


def stamp(tree, name):
    doc, dev, model = load(tree, name)
    device = doc["parent"]
    recs, modes = reference_records(tree, device)
    made = sorted({c for c, _i, _m, _v in recs if c in OLT_MADE})
    if made:
        raise Refused("%s: its reference's upload holds OLT-created class(es) %s — not the upload after a MIB reset" % (
            device, ", ".join(map(str, made))))
    sys.path.insert(0, presets(tree))
    lib_dist = _mod("lib_dist", os.path.join(presets(tree), "lib_dist.py"))
    mr = lib_dist.mib_rows()
    pm = model.get("mib") or {}
    if any(r["class"] in QOS for r in pm.get("classes") or []):
        raise Refused("%s: its model states rows of 262 / 277 / 278 already — a candidate does not restate them" % device)
    text = set()
    if pm.get("file"):
        text = lib_dist._text_insts(open(os.path.join(presets(tree), "persona", pm["file"]), encoding="utf-8").read())
    rows = qos_rows(tree, recs, modes, device)
    stated = set(text) | {(r["class"], i) for r in rows for i in r["ids"]}
    stated |= {(r["class"], i) for r in pm.get("classes") or [] if isinstance(r.get("ids"), list) for i in r["ids"]}
    parents = {r["class"] for r in pm.get("classes") or [] if r.get("ids") == "parent"}
    lost = sorted({(c, i) for c, i, _m, _v in recs if (c, i) not in stated and c not in parents and c not in mr.ENGINE_OWNED})
    if lost:
        raise Refused("%s: the OEM uploads instance(s) neither the parent's MIB text nor its rows give: %s — a plan record names "
                      "only an instance the model holds" % (device, ", ".join("%d #0x%04x" % x for x in lost)))
    # a record the module cannot lay out in every layout its class may take (lib_dist.upload_layouts: the compile's own test —
    # a release-bound entry of the class's table) is left out: its instance is uploaded in the plan's tail, by the module's split
    ctx = lib_dist._rows_ctx(model, presets(tree))
    beh = set((model.get("policy") or {}).get("behaviours") or [])
    stated_lay = {c for b, c in lib_dist.LAYOUT_BEHAVIOURS.items() if b in beh}
    keep, out_ = [], []
    for c, i, m, _v in recs:
        try:
            lib_dist.upload_layouts(c, m, ctx, stated_lay, "%d #0x%04x" % (c, i))
            keep.append({"class": c, "id": i, "mask": "%04x" % m})
        except lib_dist.Refused as e:
            out_.append("%d #0x%04x mask %04x (%s)" % (c, i, m, str(e).split(": ", 1)[-1].split(" — ")[0]))
    plan = {"records": keep,
            "src": "candidate_profile.py stamp: the OEM's records in its order, its first complete upload (oem_upload_refs.json "
                   "%s): class, id and mask, no byte%s" % (device, "; left out, the module cannot lay it out in every layout "
                                                          "its class may take: " + "; ".join(out_) if out_ else ""),
            "evidence": "provisional"}
    if modes:
        plan["modes"] = list(modes)
    doc["mib"]["classes"] = [r for r in doc["mib"].get("classes") or [] if r["class"] not in QOS] + rows
    doc["mib"]["upload"] = [plan]
    p = os.path.join(cand_dir(tree), name + ".json")
    with open(p + ".tmp", "w", encoding="utf-8") as f:
        f.write(mr.dumps(doc))   # (the row documents' own writer: one row a line, one plan record a line)
    os.replace(p + ".tmp", p)
    print("candidate %s: stamped from %s's reference — %s; upload plan of %d records%s%s" % (
        name, device, ", ".join("%d: %d ids" % (r["class"], len(r["ids"])) for r in rows), len(plan["records"]),
        " (modes %s)" % ", ".join(modes) if modes else "", "; left out: " + "; ".join(out_) if out_ else ""))
    return 0


# ------------------------------------------------------------------------------------------------------------ shown
UNI_LIVE = (2, 6, 7)   # PPTP 11: sensed type, operational state, configuration indication — live readings, never stated (W1443 SV §6;
                       # W1444 T4: the Broadcom stack's stl_pptpEthernetUniObject writes 11.2 / 11.7 at every read, GD §1.2)
UNI_GET_OWN = ()       # (none left: every attribute a Get reads live is not stated at all)


def shown(tree, device, upload_only=()):
    """W1441 part UT (W1443 SV / ND3: beside a MIB text, a UNI row states SHOWN values over the text's own instance): the SHIPPED
    model of `device` takes, from its OEM reference's first complete upload, (1) a row of the PPTP UNI 11 at the text's own UNI id —
    every attribute the OEM's records carry but the live ones (UNI_LIVE), zeros included (an unstated attribute of an instance the
    module holds goes out as the module's own), the configuration indication answered from the module's live read on a Get
    (get_own) — replacing the model's 11 row; (2) for each CLASS.ATTR of upload_only, the OEM's uploaded bytes as an upload-only
    value on the model's upload plan records of that class (its Get stays the module's own). Writes the model document (its own
    formatting, indent 1)"""
    dp = os.path.join(presets(tree), "devices.d", device + ".json")
    dev = json.load(open(dp, encoding="utf-8"))
    mp = os.path.join(presets(tree), "models", dev["model"] + ".json")
    text_ = open(mp, encoding="utf-8").read()
    model = json.loads(text_)
    if json.dumps(model, indent=1, ensure_ascii=False) + "\n" != text_:
        raise Refused("%s: the model document is not in the indent-1 form this tool writes" % mp)
    sys.path.insert(0, presets(tree))
    lib_dist = _mod("lib_dist", os.path.join(presets(tree), "lib_dist.py"))
    mib = model["mib"]
    if not mib.get("file"):
        raise Refused("%s: the model states no MIB text (a UNI row beside a text is this command's case)" % device)
    uni = sorted(i for c, i in lib_dist._text_insts(open(os.path.join(presets(tree), "persona", mib["file"]),
                                                          encoding="utf-8").read()) if c == 11)
    if len(uni) != 1:
        raise Refused("%s: its text holds %d PPTP UNI lines — one is this command's case" % (device, len(uni)))
    recs, modes = reference_records(tree, device)

    def split(c, mask, vals):
        lay = lib_dist.omcid_layouts(c)
        if len(lay) != 1:
            raise Broken("class %d: omcid holds %d layouts of it" % (c, len(lay)))
        size, out, at = {n: s for n, (s, _f) in lay[0].items()}, {}, 0
        for n in range(1, 17):
            if mask & (0x8000 >> (n - 1)):
                out[n] = vals[at:at + size[n]]
                at += size[n]
        return out
    vals = {}
    for c, i, m, v in recs:
        if c == 11 and i == uni[0]:
            vals.update(split(11, m, v))
    if not vals:
        raise Refused("%s: the reference uploads no 11 #0x%04x" % (device, uni[0]))
    row = {"class": 11, "ids": [uni[0]]}
    if modes:
        row["modes"] = list(modes)
    row["values"] = {str(n): b.hex() for n, b in sorted(vals.items()) if n not in UNI_LIVE}
    own = [n for n in UNI_GET_OWN if str(n) in row["values"]]
    if own:
        row["get_own"] = own
    row.update({"evidence": "model", "routine": "the OEM's MIB upload: its record(s) of the PPTP UNI",
                "address": "oem_upload_refs.json %s (its first complete upload)" % device,
                "rule": "the UNI's SHOWN values beside the text (W1443 ND3: the row is what the OLT is shown, the text's 11 line what "
                        "the module runs and programs the LAN port with): every attribute its record carries but %s (live), zeros "
                        "stated; %s uploaded as recorded, a Get answering the module's live read (get_own)" % (
                            " / ".join(map(str, UNI_LIVE)), " / ".join(map(str, own)) or "-"),
                "src": "W1441 part UT: `python3 -I omci-utils-ng/tools/corpus/candidate_profile.py shown %s%s`" % (
                    device, "".join(" --upload-only " + x for x in upload_only))})
    mib["classes"] = [r for r in mib.get("classes") or [] if r.get("class") != 11] + [row]
    for spec in upload_only:
        c, a = (int(x) for x in spec.split("."))
        ov = None
        for cc, i, m, v in recs:
            if cc == c and m & (0x8000 >> (a - 1)):
                ov = split(c, m, v)[a]
                break
        if ov is None:
            raise Refused("%s: the reference uploads no %d.%d" % (device, c, a))
        hit = 0
        for plan in mib.get("upload") or []:
            for r in plan["records"]:
                if r["class"] == c and int(r["mask"], 16) & (0x8000 >> (a - 1)):
                    r.setdefault("upload_values", {})[str(a)] = ov.hex()
                    hit += 1
        if not hit:
            raise Refused("%s: no upload plan record of class %d carries attribute %d" % (device, c, a))
    with open(mp + ".tmp", "w", encoding="utf-8") as f:
        f.write(json.dumps(model, indent=1, ensure_ascii=False) + "\n")
    os.replace(mp + ".tmp", mp)
    print("%s: 11 #0x%04x row (%s%s)%s" % (device, uni[0], ", ".join("%s=%s" % kv for kv in row["values"].items()),
                                         "; get_own %s" % own if own else "", "; upload-only %s" % ", ".join(upload_only)
                                         if upload_only else ""))
    return 0


# ------------------------------------------------------------------------------------------------------------ build
def export(tree, name, out, jobs, scratch):
    doc, dev, model = load(tree, name)
    dcc = _mod("cp_dcc", os.path.join(tree, "port_scoping", "scripts", "decode_compile_check.py"))
    prt = dcc._mod("dcc_prt", os.path.join(tree, dcc.PROFILE_RT))
    sys.path.insert(0, presets(tree))
    lib_dist = _mod("lib_dist", os.path.join(presets(tree), "lib_dist.py"))
    pr = os.path.join(scratch, "presets")
    shutil.copytree(presets(tree), pr, ignore=shutil.ignore_patterns("candidates", "test", "__pycache__"))
    mp = os.path.join(pr, "models", dev["model"] + ".json")
    with open(mp, "w", encoding="utf-8") as f:
        json.dump(merged(model, doc), f, indent=1, ensure_ascii=False)
    # (the parent BY NAME ALONE in the scratch library — its match list dropped: an installed profile is never automatic, so
    # its provisional statements are in force — omcid_profile.c, the consent rule —, and the export says so in rows_in_force)
    dp = os.path.join(pr, "devices.d", doc["parent"] + ".json")
    pd = json.load(open(dp, encoding="utf-8"))
    pd.pop("match", None)
    with open(dp, "w", encoding="utf-8") as f:
        json.dump(pd, f, indent=1, ensure_ascii=False)
    try:
        lib = dcc._write_lib(lib_dist, pr, os.path.join(scratch, "lib"))
    except lib_dist.Refused as e:
        raise Refused("candidate %s does not compile: %s" % (name, e))
    try:
        binary = dcc.harness(tree, jobs)
        _cr, s2 = prt.stock2_dir()
    except (dcc.Broken, prt.Broken) as e:
        raise Broken(str(e))
    uni = "veip" if (model.get("service_point") or {}).get("class") == 329 else "pptp"
    root = os.path.join(scratch, "root")
    prt.make_root(root, lib, {"persona": doc["parent"], "uni_type": uni}, {}, s2,
                  tables=os.path.join(scratch, "lib", "oem_tables"))
    ans_p = os.path.join(scratch, "answer.json")
    r = subprocess.run([binary, "--root", root, "--persona", os.path.join(root, "persona.json"), "--export", ans_p],
                       capture_output=True, text=True, timeout=180)
    if r.returncode != 0 or not os.path.isfile(ans_p):
        raise Broken("the harness's export of %s (rc %d): %s" % (doc["parent"], r.returncode, r.stderr.strip()[-400:]))
    ans = json.load(open(ans_p, encoding="utf-8"))
    bo = ans.get("based_on") or {}
    m = ans.get("model") or {}
    if bo.get("name") != doc["parent"] or "mib_rows_text" not in m or "rows_in_force" not in m:
        raise Broken("the export is not the candidate in the parent's place (based_on %s, rows %s)" % (
            bo.get("name"), "mib_rows_text" in m))
    rows_doc = json.loads(m["mib_rows_text"])
    if doc["mib"].get("upload") and not rows_doc.get("upload"):
        raise Broken("the export's rows document carries no upload plan")
    want = sorted({r["evidence"] for r in rows_doc["instances"]["rows"]})
    if sorted(m["rows_in_force"]) != want:
        raise Broken("the export holds rows of %s and says %s in force — the candidate's rows would be held" % (
            want, m["rows_in_force"]))
    x = "x_" + name
    ok = allowed_keys(tree)   # (the applet's export writer writes only these: pf_doc.c write_device)
    d = {"name": x, "label": doc["label"]}
    d.update({k: _strip_texts(v) for k, v in (ans.get("device") or {}).items()
              if k not in ("name", "label", "model", "evidence") and k in ok and not TEXT_KEY.match(k)})
    d.update({"model": x, "evidence": "provisional"})
    mod = {"id": x}
    mod.update({k: _strip_texts(v) for k, v in m.items() if k != "id" and k in ok and not TEXT_KEY.match(k)})
    exp = {"format": 4, "kind": "export", "made_with": "candidate_profile.py", "device": d, "model": mod,
           "based_on": {"name": bo.get("name"), "key": bo.get("key"), "label": bo.get("label")}, "changes": []}
    os.makedirs(os.path.dirname(os.path.abspath(out)), exist_ok=True)
    with open(out + ".tmp", "w", encoding="utf-8") as f:
        json.dump(exp, f, ensure_ascii=False, separators=(",", ":"))
        f.write("\n")
    os.replace(out + ".tmp", out)
    print("candidate %s: %s (%d bytes) — based on %s; rows document %d bytes, %d upload plan(s)" % (
        name, out, os.path.getsize(out), doc["parent"], len(m["mib_rows_text"]), len(rows_doc.get("upload") or [])))
    return exp


def allowed_keys(tree):
    """THE EXPORT'S ALLOW-LIST (src/profile/pf_doc.c pf_device_key_ok: STRUCT_KEYS, else the first component of each path of an
    EXPORTED row's lib_device in src/common/profile_fields.h PROFILE_FIELDS — read by omci-utils-ng/tools/profile_fields_src.py,
    its one reader; never `mib`)"""
    pfs = _mod("cp_profile_fields_src", os.path.join(tree, "omci-utils-ng", "tools", "profile_fields_src.py"))
    out = set(STRUCT_KEYS)
    for f in pfs.fields(open(os.path.join(tree, "omci-utils-ng", "src", "common", "profile_fields.h"), encoding="utf-8").read()):
        if f["exported"] and f["lib_device"]:
            out |= {re.split(r"[.\[]", p, maxsplit=1)[0] for p in f["lib_device"].split()}
    out.discard("mib")
    return out


def _strip_texts(v):
    if isinstance(v, dict):
        return {k: _strip_texts(x) for k, x in v.items() if not TEXT_KEY.match(k)}
    if isinstance(v, list):
        return [_strip_texts(x) for x in v]
    return v


def installed(exp):
    """the export document -> the local profile file `omng profile import` installs from it (pf_doc.c pf_import_read)"""
    if exp.get("format") != 4 or exp.get("kind") != "export":
        raise Refused("not a profile export (format 4, kind export)")
    dv, md = exp["device"], exp["model"]
    name = dv["name"] if dv["name"].startswith("x_") else "x_" + dv["name"]
    d = {"name": name}
    d.update({k: _strip_texts(v) for k, v in dv.items() if not TEXT_KEY.match(k) and k not in ("name", "evidence", "model")})
    d.update({"model": name, "evidence": "provisional"})
    m = {"id": name}
    m.update({k: _strip_texts(v) for k, v in md.items() if not TEXT_KEY.match(k) and k != "id"})
    return {"format": 4, "device": d, "model": m}


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0], formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cmd", nargs="?", choices=("stamp", "build", "shown"))
    ap.add_argument("--upload-only", action="append", default=[])
    ap.add_argument("name", nargs="?")
    ap.add_argument("--list", action="store_true")
    ap.add_argument("--all", action="store_true")
    ap.add_argument("--out")
    ap.add_argument("--out-dir")
    ap.add_argument("--tree", default=TREE)
    ap.add_argument("--jobs", type=int, default=4)
    try:
        a = ap.parse_args(argv)
    except SystemExit as e:
        return 3 if e.code else 0
    tree = os.path.abspath(a.tree)
    if a.cmd == "shown":
        if not a.name or a.all or a.out or a.out_dir:
            print("candidate_profile: shown DEVICE [--upload-only CLASS.ATTR …]", file=sys.stderr)
            return 3
        try:
            return shown(tree, a.name, a.upload_only)
        except Refused as e:
            print("candidate_profile: REFUSED — %s" % e)
            return 1
        except Broken as e:
            print("candidate_profile: BROKEN PROBE — %s" % e)
            return 2
    if a.list:
        if a.cmd or a.name:
            print("candidate_profile: --list alone", file=sys.stderr)
            return 3
        for n in names(tree):
            try:
                doc, _d, _m = load(tree, n)
                print("%s  parent %s  x_%s  %s" % (n, doc["parent"], n, doc["label"]))
            except Refused as e:
                print("%s  REFUSED: %s" % (n, e))
        return 0
    if not a.cmd or bool(a.name) == bool(a.all) or (a.all and (a.cmd != "build" or not a.out_dir or a.out)) or \
            (a.cmd == "stamp" and (a.out or a.out_dir)):
        print("candidate_profile: stamp NAME | build NAME [--out FILE] | build --all --out-dir DIR | --list", file=sys.stderr)
        return 3
    todo = names(tree) if a.all else [a.name]
    if a.name and a.name not in names(tree):
        print("candidate_profile: no candidate %s (%s)" % (a.name, ", ".join(names(tree)) or "none"), file=sys.stderr)
        return 3
    try:
        for n in todo:
            if a.cmd == "stamp":
                stamp(tree, n)
                continue
            out = a.out or os.path.join(a.out_dir or os.path.join(tree, "omci-utils-ng", "build", "candidates"),
                                        "x_%s.ontprofile.json" % n)
            scratch = tempfile.mkdtemp(prefix="cand.", dir=os.environ.get("TMPDIR"))
            try:
                export(tree, n, out, a.jobs, scratch)
            finally:
                shutil.rmtree(scratch, ignore_errors=True)
    except Refused as e:
        print("candidate_profile: REFUSED — %s" % e)
        return 1
    except Broken as e:
        print("candidate_profile: BROKEN PROBE — %s" % e)
        return 2
    return 0


if __name__ == "__main__":
    sys.exit(main())
