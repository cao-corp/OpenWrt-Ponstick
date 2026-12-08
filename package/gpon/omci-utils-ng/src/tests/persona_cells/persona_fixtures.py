#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""persona_fixtures.py — THE CHECK of the four FIXTURE DOCUMENTS of the identity contract (W1334 §5.6 THE STATUS DOCUMENTS rule 7):
persona.json in its ONE form, each a state of §5.6 — what the readers (the reboot path, the assistant, the agent, the host tools,
the report test, the pages) test against. SINCE PART O5a (4) THE FIXTURES ARE THE RENDERER'S OWN OUTPUT: omcid's unit test
t_persona_cells_fixtures (src/omcid/test/omcid_test_profile.c) renders the five cases over a library of SYNTHETIC models and fails
when a committed file is not its output byte for byte (OMCID_PERSONA_FIXTURES=write build/host/omcid_test re-makes them). No
value of a real line or unit.

    persona_fixtures.py check --cmp PROG --keys PROG [--selftest]
                                                         rc 0 / 1 a failure / 2 BROKEN PROBE (a program missing, a mutant
                                                         not caught)

PROG --cmp: build/host/persona_cmp (THE comparison, gpon_keys.h gk_compare, one row a line); --keys: build/host/keys_tsv (the
one printer of `config_onu keys`: the cell rows' ids, kinds, forms and stores, in the tables' order).
`check` — each document validated by THE validator (common/status_check.py validate_text) against the schema, every leaf
path of persona.json's schema carried by one of the four (another kind's member of a union list apart: rule 6), and what the
validator cannot see:
  · each document's cells[] are the tables' rows that ARE cells, in their order (`config_onu keys`' cell rows): every shape and
    policy row, and every attribute row with a coordinate (its `cell` column) — the rows omcid's renderer keeps (omcid_library.c,
    PROFILE_FIELDS[r].cell). An attribute row the tables print with no coordinate (`-`) is a value a page shows by its name and
    reads from omcid by a call (the IP host's MAC address: profile_fields.h profile_field_tabled) — never a cells[] row;
  · each row's `same` is what THE comparison answers for the row's own two values — computed by the program, never typed (a row's
    owner half against its model half, by the row's form) — but the MIB template's, whose value is its SOURCE (the coordinator's
    ruling, W1334 part O5a (3b): a text the owner names is never the base's, `auto.ini` names the base's own); the rows with
    `same` false ARE the owner's values that replace the model's — no list repeats them (§5.6 THE STATUS DOCUMENTS (8));
  · THE RULED FORM (W1418 B1, W1419 P1 / P3 / E1): a row holds no `class`, every half that holds a value (`model`, `owner` when
    there is one, `in_force`) holds its own — the row's PROFILE_FIELDS `report` (a policy row: diagnostic); no `overrides` member
    and no `facts[].held` (a held statement is `why` = provisional); the schema's persona.cells[] item and the picker's
    library.json `devices[].cells` item in that form, and neither deleted member in the schema;
  · WHOSE VALUE IS IN FORCE: the owner's where he states one (from its store) — but the MIB template's `auto.ini` (the base's own
    choice) and, under a MIB text he names himself, the port type and the VEIP layout: the text's (null, from unit; W1334 §5.6
    R4, part O4a); else, for an attribute or a policy row, the model half's value where its state is `value` (from its source),
    else the module's (from module, the value null: what the running module knows). A shape row the owner does not state is the
    shape step's (R4) and is not pinned here;
  · each document is within persona.json's bound (common/omng_status.h OMNG_PERSONA_DOC_MAX, a document at most the bound less
    one byte); the sizes are printed;
  · no value of a real line: no text of a GPON serial's form (4 capitals + 8 hex digits) and no 4-capital maker code but the
    synthetic ones and the module's own named in SYNTHETIC_CODES.
--selftest: each clause must bite — a `same` flipped, an in_force not the owner's, a port type in force from the owner under his
own MIB text, the rows out of the tables' order, a cell row missing, a row the tables print by name only (no coordinate) put in
cells[], a half with a value and no `class`, a half's `class` not its row's report, a
row-level class back, an `overrides` member, a `facts[].held` member, a schema member left out of a fixture, a schema leaf no
fixture carries, a picker cell with a fourth member in the schema, a deleted member back in the schema, the schema's cells item
with a row-level class, a document over the bound, a serial planted, a real maker code.
LIMITATIONS: a fixture's values are the renderer's for the synthetic models of its library (omcid_test_profile.c FIXLIB); whether
they are right for a real model is the renderer's own unit tests'. The picker's document (library.json) has no fixture here: the
renderer's own output is validated by test-status-json (the shipped library and the synthetic one at the loader's caps)."""
import json
import os
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.path.normpath(os.path.join(HERE, "..", ".."))
STATUS_H = os.path.join(TOP, "src", "common", "omng_status.h")
sys.path.insert(0, os.path.join(TOP, "tools"))
import profile_fields_src  # noqa: E402  (THE host reader of profile_fields.h)
sys.path.insert(0, os.path.join(TOP, "src", "common"))
import status_check  # noqa: E402  (THE validator)

SYNTHETIC_CODES = ("SYNA", "SYNB", "SYNU", "SYNO",   # the synthetic maker codes: the model's vendor ID, the serial's, an
                                                     # owner's vendor ID, the kept OLT's
                   "SPGA")                           # the module's own vendor ID, in PROFILE_FIELDS' `module` words
SERIAL_FORM = re.compile(r"[A-Z]{4}[0-9A-Fa-f]{8}")
CODE_FORM = re.compile(r"(?<![A-Za-z0-9])[A-Z]{4}(?![A-Za-z0-9])")
# the four documents, each named whole (dead_check F reads a name, not a name built from a case)
FILES = ("persona.no_model.json", "persona.model.json", "persona.custom.json", "persona.fullest.json",
         "persona.builds.json")   # (W1462 FV2: a device with builds, persona.base.build in force; the other four carry it null)
CASES = tuple(f[len("persona."):-len(".json")] for f in FILES)


class Broken(Exception):
    pass


# ---- the tables, through the programs ---------------------------------------------------------------------------------------
def keys_rows(keys):
    """([(id, kind, cell, form, common, store)], [(id, the id of the cell row printed before it | None)]) — the `cell` rows
    of `config_onu keys` (the host build) that are persona.json cells, in the tables' order; and the attribute rows it prints
    with no coordinate (a value a page shows by its name, never a cells[] row: the module docstring)"""
    try:
        out = subprocess.run([keys], capture_output=True, text=True, check=True).stdout
    except (OSError, subprocess.CalledProcessError) as e:
        raise Broken("%s: %s" % (keys, e))
    rows, named = [], []
    for line in out.splitlines():
        f = line.split("\t")
        if f[0] != "cell":
            continue
        if f[2] == "attribute" and f[3] == "-":
            named.append((f[1], rows[-1][0] if rows else None))
        else:
            rows.append((f[1], f[2], f[3], f[6], f[7] == "1", f[8]))
    if len(rows) < 30 or not any(r[1] == "policy" for r in rows) or not any(r[1] == "shape" for r in rows) \
            or not any(r[1] == "attribute" for r in rows):
        raise Broken("%s: %d cell rows read (want 30 or more, the attribute, shape and policy rows among them)"
                     % (keys, len(rows)))
    return rows, named


def compare(cmp, triples):
    """[(form, owner {value, hex}|None, model {value, hex})] -> [none|same|differs] — THE comparison, one call for all rows"""
    def fld(v):
        return "-" if v is None else v.encode("utf-8").hex() or "-"
    lines = []
    for form, o, m in triples:
        o = o or {}
        lines.append("\t".join((fld(form), fld(o.get("value")), fld(o.get("hex")), fld(m.get("value")), fld(m.get("hex")))))
    try:
        r = subprocess.run([cmp], input="\n".join(lines) + "\n", capture_output=True, text=True)
    except OSError as e:
        raise Broken("%s: %s" % (cmp, e))
    got = r.stdout.split()
    if r.returncode or len(got) != len(triples):
        raise Broken("%s: rc %d, %d answers for %d rows (%s)" % (cmp, r.returncode, len(got), len(triples), r.stderr.strip()))
    return got


def report_of():
    """{PROFILE_FIELDS id: its report class}, from the source table"""
    return {r["id"]: r["report"] for r in profile_fields_src.fields()}


def bound():
    m = re.search(r"#define\s+OMNG_PERSONA_DOC_MAX\s+(\d+)u?", open(STATUS_H, encoding="utf-8").read())
    if not m:
        raise Broken("%s: no OMNG_PERSONA_DOC_MAX" % STATUS_H)
    return int(m.group(1)) - 1


TEXT_READS_NOT = ("shape.uni_type", "shape.veip_layout")
AUTO_TEMPLATE = "auto.ini"   # (gpon.onu.mib_file: the automatic choice — the base's own source)


def in_force_of(c, kind, own_text, read_layout=True):
    """a cells[] row's in_force as the contract rules it (the module docstring); None = not pinned here (a shape row the owner does
    not state: the shape step's)"""
    cls = c["model"]["class"]
    if own_text and c["id"] in TEXT_READS_NOT:
        return {"class": cls, "value": None, "hex": None, "from": "unit"}
    o, m = c["owner"], c["model"]
    if o and c["id"] == "shape.veip_layout" and not read_layout:
        return None   # (R4: the VEIP layout shapes the module's automatic VEIP template alone — unread otherwise)
    if o and not (c["id"] == "shape.template" and o["value"] == AUTO_TEMPLATE):
        return {"class": cls, "value": o["value"], "hex": o["hex"], "from": o["store"]}
    if kind == "shape":
        return None
    if m["state"] == "value":
        return {"class": cls, "value": m["value"], "hex": m["hex"], "from": m["source"]}
    return {"class": cls, "value": None, "hex": None, "from": "module"}


def class_of(rid, kind, report):
    """the D12 class of a row's values: its PROFILE_FIELDS `report`; a policy row's diagnostic"""
    return report.get(rid, "diagnostic") if kind != "policy" else "diagnostic"


def own_text_of(cells):
    """the owner names a MIB text himself (not the automatic choice)"""
    return any(c["id"] == "shape.template" and c["owner"] and c["owner"]["value"] != AUTO_TEMPLATE for c in cells)


def text_of(doc):
    return json.dumps(doc, separators=(",", ":"), ensure_ascii=False) + "\n"


def path_of(case):
    return os.path.join(HERE, FILES[CASES.index(case)])


# ---- check ------------------------------------------------------------------------------------------------------------------
DELETED = ("overrides", "facts[].held")   # W1419 P1, P3 (b): persona members never in the schema
PICKER_CELL = ("id", "value", "state")    # W1419 E1: the picker's cell


SCHEMA = os.path.join(TOP, "src", "common", "status_schema_v1.json")


def schema_of():
    try:
        return json.load(open(SCHEMA, encoding="utf-8"))
    except (OSError, ValueError) as e:
        raise Broken("%s: %s" % (SCHEMA, e))


def list_item(spec):
    """a list spec's item (["list", item, n…]); None for anything else"""
    return spec[1] if isinstance(spec, list) and len(spec) > 1 else None


def check_schema(schema):
    """the schema in the ruled form -> [error]: neither deleted member; persona.cells[]'s item holds no `class` and each of its
    halves one; library.json's devices[].cells item exactly {id, value, state}"""
    errs = []
    try:
        persona, lib = schema["tools"]["persona"], schema["tools"]["library"]
    except (KeyError, TypeError):
        return ["status_schema_v1.json: no persona or library section"]
    leaves = set(status_check._leaf_paths(persona, "", schema.get("defs", {})))
    for path in DELETED:
        if path in persona or any(p == path or p.startswith(path + ".") for p in leaves):
            errs.append("status_schema_v1.json: persona.%s, a member W1419 deleted" % path)
    item = list_item(persona.get("cells"))
    if not isinstance(item, dict):
        errs.append("status_schema_v1.json: no persona.cells in the schema's list form")
    else:
        if "class" in item:
            errs.append("status_schema_v1.json: persona.cells[] holds a row-level class (each half holds its own)")
        for half in ("model", "owner", "in_force"):
            if not isinstance(item.get(half), dict) or item[half].get("class") != "str|diagnostic":
                errs.append("status_schema_v1.json: persona.cells[].%s holds no class of its own" % half)
    dev = list_item(lib.get("devices"))
    pitem = list_item(dev.get("cells")) if isinstance(dev, dict) else None
    if not isinstance(pitem, dict) or sorted(k for k in pitem if not k.startswith("__")) != sorted(PICKER_CELL):
        errs.append("status_schema_v1.json: the picker's devices[].cells item is not {%s}: %s" % (
            ", ".join(PICKER_CELL), ", ".join(sorted(pitem)) if isinstance(pitem, dict) else pitem))
    return errs


def check_coverage(texts, schema):
    """every leaf path of persona.json's schema carried by one fixture (a union list's other kinds apart: rule 6) -> [error]"""
    spec, defs = schema["tools"]["persona"], schema.get("defs", {})
    opt = set(status_check._leaf_paths(spec, "", defs, opt_only=True))
    secs = [json.loads(t).get("persona") for _, t in texts]
    miss = [p for p in status_check._leaf_paths(spec, "", defs)
            if p not in opt and not any(status_check._get(s, p) for s in secs)]
    return ["fixtures: %d member(s) of persona.json no fixture carries (every state of the contract is in one of them): %s"
            % (len(miss), ", ".join(miss[:8]) + (" …" if len(miss) > 8 else ""))] if miss else []


def check_doc(name, text, rows, cmp, cap, report):
    """THE validator's verdict on the document, then the clauses `check` adds to it -> [error]"""
    errs = ["%s: %s" % (name, e) for e in status_check.validate_text(text, "persona")]
    doc = json.loads(text)
    p = doc["persona"]
    cells = p["cells"]
    if [c["id"] for c in cells] != [r[0] for r in rows]:
        errs.append("%s: cells[] are not the tables' rows in their order (config_onu keys)" % name)
        return errs
    kinds = {r[0]: r[1] for r in rows}
    for c in cells:
        if "class" in c:
            errs.append("%s: cells[%s] holds a row-level class (each half holds its own)" % (name, c["id"]))
        want_cls = class_of(c["id"], kinds[c["id"]], report)
        for half in ("model", "owner", "in_force"):
            h = c.get(half)
            if h is None and half == "owner":
                continue
            if not isinstance(h, dict) or "class" not in h:
                errs.append("%s: cells[%s].%s holds a value and no class" % (name, c["id"], half))
            elif h["class"] != want_cls:
                errs.append("%s: cells[%s].%s.class is %r, the row's report %r" % (name, c["id"], half, h["class"], want_cls))
    for k in ("overrides",):
        if k in p:
            errs.append("%s: persona.%s — a member W1419 deleted (the rows with same false are those values)" % (name, k))
    for f in p.get("facts") or []:
        if isinstance(f, dict) and "held" in f:
            errs.append("%s: facts[].held — a member W1419 deleted (a held statement is why = provisional)" % name)
            break
    forms = {r[0]: r[3] for r in rows}
    got = compare(cmp, [(forms[c["id"]], c["owner"], c["model"]) for c in cells])
    own_text = own_text_of(cells)
    by = {c["id"]: c for c in cells}
    read_layout = by["shape.template"]["in_force"]["from"] == "module" and by["shape.uni_type"]["in_force"]["value"] == "veip"
    for c, verdict in zip(cells, got):
        want = None if verdict == "none" else verdict == "same"
        if c["id"] == "shape.template" and c["owner"]:   # (its value is its SOURCE: a named text is never the base's)
            want = c["owner"]["value"] == AUTO_TEMPLATE
        if c["same"] is not want:
            errs.append("%s: cells[%s].same is %r, the comparison answers %s" % (name, c["id"], c["same"], verdict))
        rule = in_force_of(c, kinds[c["id"]], own_text, read_layout)
        if rule is not None and c["in_force"] != rule:
            errs.append("%s: cells[%s].in_force is not the %s" % (name, c["id"], "owner's own MIB text's" if own_text and c["id"]
                                                                  in TEXT_READS_NOT else "owner half's" if c["owner"] else
                                                                  "model half's" if c["model"]["state"] == "value" else
                                                                  "module's"))
    n = len(text.encode("utf-8"))
    if n > cap:
        errs.append("%s: %d bytes, over persona.json's bound (%d)" % (name, n, cap))
    serials = SERIAL_FORM.findall(text)
    if serials:
        errs.append("%s: %d text(s) of a GPON serial's form" % (name, len(serials)))
    codes = sorted(set(CODE_FORM.findall(text)) - set(SYNTHETIC_CODES))
    if codes:
        errs.append("%s: maker-code-shaped text(s) not among the synthetic ones: %s" % (name, ", ".join(codes)))
    return errs


def run_check(texts, rows, cmp, cap, report, schema):
    errs = check_schema(schema)
    for name, text in texts:
        errs += check_doc(name, text, rows, cmp, cap, report)
    return errs + check_coverage(texts, schema)


def selftest(texts, rows, named, cmp, cap, report, schema):
    import copy
    def mut(name, fn, raw=False):
        out = []
        for n, t in texts:
            if n == name and raw:
                t = fn(t)
            elif n == name:
                d = json.loads(t)
                fn(d)
                t = text_of(d)
            out.append((n, t))
        return out
    def m_same(d):
        c = next(c for c in d["persona"]["cells"] if c["same"] is not None)
        c["same"] = not c["same"]
    def m_inforce(d):
        c = next(c for c in d["persona"]["cells"] if c["owner"] and c["same"] is False)
        c["in_force"] = dict(c["in_force"], value=c["model"]["value"], hex=c["model"]["hex"])
    def m_textreads(d):     # the owner's port type in force under his own MIB text (W1334 §5.6 R4)
        c = next(c for c in d["persona"]["cells"] if c["id"] == "shape.uni_type")
        c["in_force"] = {"class": c["owner"]["class"], "value": c["owner"]["value"], "hex": c["owner"]["hex"],
                         "from": c["owner"]["store"]}
    def m_order(d):
        cs = d["persona"]["cells"]
        cs[0], cs[1] = cs[1], cs[0]
    def m_missing(d):       # a cell row left out: the last attribute row with a coordinate
        cs = d["persona"]["cells"]
        cut = max(i for i, c in enumerate(cs) if c["id"] in coord)
        del cs[cut]
    def m_named(d):         # a row the tables print by name only, put in cells[] where the tables print it
        cs = d["persona"]["cells"]
        nid, prev = named[0] if named else ("hardware.not_a_cell", next(c["id"] for c in cs if c["id"] in coord))
        at = next(i for i, c in enumerate(cs) if c["id"] == prev) + 1 if prev else 0
        cs.insert(at, dict(copy.deepcopy(cs[at - 1 if at else 0]), id=nid))
    def m_noclass(d):       # a half that holds a value, its class left out
        c = next(c for c in d["persona"]["cells"] if c["owner"])
        c["owner"].pop("class")
    def m_wrongclass(d):    # a half classed otherwise than its row's report
        c = next(c for c in d["persona"]["cells"] if c["model"]["class"] == "diagnostic")
        c["in_force"]["class"] = "personal"
    def m_rowclass(d):      # the row-level class back
        c = d["persona"]["cells"][0]
        c["class"] = c["model"]["class"]
    def m_overrides(d):
        d["persona"]["overrides"] = []
    def m_held(d):
        d["persona"]["facts"][0]["held"] = True
    def s_with(fn):
        s = copy.deepcopy(schema)
        fn(s["tools"])
        return s
    def m_lack(d):          # a schema member left out of a fixture (THE validator: every member is always written)
        d["persona"]["base"].pop("profile")
    def m_uncarried(tx):    # a leaf no fixture carries: base.profile null in every fixture
        out = []
        for n, t in tx:
            d = json.loads(t)
            d["persona"]["base"]["profile"] = None
            out.append((n, text_of(d)))
        return out
    names = [n for n, _ in texts]
    coord = {r[0] for r in rows if r[1] == "attribute"}
    custom = next(n for n in names if "custom" in n)
    fullest = next(n for n in names if "fullest" in n)
    cases = [("a `same` flipped", mut(custom, m_same)),
             ("an in_force that is not the owner's", mut(custom, m_inforce)),
             ("a port type in force from the owner under his own text", mut(fullest, m_textreads)),
             ("the rows out of the tables' order", mut(names[0], m_order)),
             ("a cell row missing", mut(names[0], m_missing)),
             ("a row printed by name only put in cells[]", mut(names[0], m_named)),
             ("a document over the bound", mut(names[0], lambda t: t[:-2] + "," + '"zz":"' + "x" * (cap + 1) + '"}\n', True)),
             ("a serial's form planted", mut(names[0], lambda d: d["persona"]["base"].__setitem__("key", "SYNA0123ABCD"))),
             ("a real maker code planted", mut(names[0], lambda d: d["persona"].__setitem__("serial_maker_code", "QQZZ"))),
             ("a half with a value and no class", mut(custom, m_noclass)),
             ("a half's class not its row's report", mut(custom, m_wrongclass)),
             ("a row-level class back", mut(names[0], m_rowclass)),
             ("an overrides member", mut(custom, m_overrides)),
             ("a facts[].held member", mut(fullest, m_held))]
    cases = [(w, tx, schema) for w, tx in cases] + [
        ("a schema member left out of a fixture", mut(names[0], m_lack), schema),
        ("a schema leaf no fixture carries", m_uncarried(texts), schema),
        ("a picker cell with a fourth member", texts,
         s_with(lambda ts: ts["library"]["devices"][1]["cells"][1].__setitem__("hex", "str?|diagnostic"))),
        ("overrides back in the schema", texts,
         s_with(lambda ts: ts["persona"].__setitem__("overrides", ["list", "str|diagnostic", None]))),
        ("the schema's cells item with a row-level class", texts,
         s_with(lambda ts: ts["persona"]["cells"][1].__setitem__("class", "str|diagnostic")))]
    missed = 0
    for what, tx, sc in cases:
        caught = bool(run_check(tx, rows, cmp, cap, report, sc))
        print("persona_fixtures: selftest %-50s %s" % (what, "caught" if caught else "MISSED"))
        missed += not caught
    print("persona_fixtures: selftest %d of %d caught" % (len(cases) - missed, len(cases)))
    return missed


def main(argv):
    import argparse
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("what", choices=("check",))
    ap.add_argument("--cmp", required=True)
    ap.add_argument("--keys", required=True)
    ap.add_argument("--selftest", action="store_true")
    a = ap.parse_args(argv)
    try:
        (rows, named), cap = keys_rows(a.keys), bound()
        report = report_of()
        texts = []
        for case in CASES:
            if not os.path.isfile(path_of(case)):
                raise Broken("%s missing" % path_of(case))
            texts.append((os.path.basename(path_of(case)), open(path_of(case), encoding="utf-8").read()))
        schema = schema_of()
        errs = run_check(texts, rows, a.cmp, cap, report, schema)
    except Broken as e:
        print("persona_fixtures: BROKEN PROBE: %s" % e)
        return 2
    for name, t in texts:
        p = json.loads(t)["persona"]
        print("persona_fixtures: %-26s %6d bytes of %d (%4.1f %%) · %d cells, %d owned, %d same, %d replace the model's"
              % (name, len(t.encode()), cap, 100.0 * len(t.encode()) / cap, len(p["cells"]),
                 sum(1 for c in p["cells"] if c["owner"]), sum(1 for c in p["cells"] if c["same"]),
                 sum(1 for c in p["cells"] if c["same"] is False)))
    for e in errs:
        print("persona_fixtures: FAIL %s" % e)
    if errs:
        return 1
    if a.selftest and selftest(texts, rows, named, a.cmp, cap, report, schema):
        print("persona_fixtures: BROKEN PROBE: a planted defect was not caught")
        return 2
    print("persona_fixtures: %d documents OK (THE validator, every member carried, THE comparison, the tables' rows, the ruled "
          "form, the bound, synthetic values)"
          % len(texts))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
