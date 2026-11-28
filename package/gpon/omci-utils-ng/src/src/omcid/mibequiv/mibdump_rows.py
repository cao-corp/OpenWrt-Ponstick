#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
r"""mibdump_rows.py --dump <omcid_mibdump> [-v] | --selftest      (`make test-mibdump-rows` runs both)
— W1334 §5.8 part M2: THE MIB OF A MODEL WITH ROWS, as the daemon's start builds it (omcid_mibdump: the library load, the
configuration resolved, the running profile set, the template read, the loader), against what the ROWS SAY — derived here from
the synthetic library's SOURCE (src/presets/test/lib_rows: its model documents and its table document), the module's template
text and the rules of W1334 §5.3, never from the code under test (the C build: omcid_mibfile.c, omcid_persona.c) nor from the
compiler's output (lib_dist.py: only its compiled documents are installed, as on a unit).

HOW: one unit root per case — the synthetic library's compiled documents (src/presets/test/compiled: personas.json, oem_tables/,
mib_rows/ — every document the compiler installs, laid by profile_roundtrip.make_root, THE root of a unit) and its templates
(lib_rows/persona) under usr/share/omci-ng, the unit test's module templates (src/omcid/test/
fixtures/mibs) as etc/mibs, etc/config/gpon with the case's onu options — and one root naming no model (the module's MIB). THE
EXPECTED MIB of a case:
  the evidence classes in force   by name: every row; chosen by the identity: the model's rows (its provisional ones held);
                                  a custom profile's `-model.instances`: none (R6 (A); the r683 option persona_fact went
                                  with W1334 part O3)
  the mode                        no OLT is kept: the model's last mode (its own list or its table document's), none without
                                  one — synth_rows_nk's last mode is one its MIB is stated NOT KNOWN in (W1416): the rows that
                                  name no mode are its MIB there, a row of the other mode is not
  a class DECODED                 a row of it in force (any mode); not_created while the rows are WHOLE; not_decoded or
                                  held: never; any other: no class not_decoded and the rows WHOLE — every row in force and,
                                  rows beside the model's own MIB text (its `mib` states a `file`, W1431 §1.1-1.2), that text
                                  the shape: off its text a text states nothing of the instances
  a class IN ITS IDS ALONE        (W1334 part M9) a model stating values_not_decoded, a class not engine-owned one of whose
                                  rows leaves, at one of its ids (a parent row: any), an attribute its class tables upload — the
                                  table document's records of the class (option defined, number 1-16, not a table, not
                                  upload false; W1428 F1, part M21: where the document's lists are NOT whole, attrs_whole
                                  false, also omcid's own uploaded attributes a record does not list — not read, so the
                                  module's own stands and is uploaded), else the model's own class entry (W1334 part M11: the attributes it lists
                                  but not_uploaded, its defaults), else omcid's own layout (src/omcid/me_desc) — neither
                                  stated (values, that id's values_by_id), defaulted (a record's defaults) nor per unit, a
                                  cell coordinate (ident_cells) out: no model instance of it; THE MODULE GIVES IT
  the slot in force               (W1334 part M14) the owner's pon_slot, else the slot of the model's row in force of the UNI
                                  class the module runs (329 VEIP, 11 PPTP; its modes holding the mode) — its first id of port
                                  01: the module's instances below stand THERE (slot_in_force, moved: 11 / 83 / 264 / 329 and
                                  the vendor per-UNI classes 0x01PP -> 0xSSPP, the UNI's cardholder and circuit pack 0xXX01 ->
                                  0x01SS) — slot 1 too (W1334 part M25: the UNI stays, its pair 0xff01 -> 0x0101); none:
                                  where the template has them
  the template's instances        the module's MIB (the root naming no model, the model's UNI kind) but those of a decoded
                                  class that is not engine-owned (mib_rows.ENGINE_OWNED) — of a decoded class in its ids alone,
                                  those whose id a list row in force (in the mode) gives, WITH THE MODULE'S BYTES, the instance
                                  the module's own code makes at the build among them (a persona capability's, its class in
                                  the model's tables: capabilities(), read from the daemon's source)
  the model's instances           every id of a list row in force whose `modes` hold the mode, not engine-owned, not in its
                                  ids alone
  the companions (part M3a)       a `parent` row in force whose `modes` hold the mode, of a class neither engine-owned, in its
                                  ids alone nor made by the module's own code (mib_rows.MODULE_MADE), gives one instance beside EACH parent
                                  the MIB holds — the template's kept instances, the rows' own, the companions themselves — with
                                  the parent's id, unless that parent's except_ids names it (W1334 §5.3 THE MECHANISM `parent`)
  the upload                      a model instance is uploaded unless `not_uploaded` names it (true or its id) in the mode
                                  (`not_uploaded_in`, else every mode of the row) — and a companion only where a parent of its
                                  row at its id is SHOWN (W1433 §2, part M29: it takes its parent INSTANCE's hidden bit): a kept
                                  template instance is shown where the module's own dump (the root naming no model) holds it
                                  without the hidden bit (its `me` line's flags: a `?` line, a class init that hides it), a
                                  model instance or companion where it is expected uploaded; never the parent CLASS's upload
                                  property
  the bytes                       a model instance holds the row's values (values_by_id over values) at the offsets of THE
                                  LAYOUT THE DAEMON REGISTERS for its class in the mode — registered_layout(), the ONE
                                  reading (W1334 part M13, W1421 B1; the landings' gate reads it too): the entry in force of
                                  the model's own installed entries and, of every other class, its installed table document's
                                  (loader_entries, the loader's merge — W1334 part M11), its own attributes where it replaces
                                  omcid's class or omcid lacks the class, else omcid's own layout with the OEM's attributes it
                                  lacks appended (never the record's layout where the daemon keeps omcid's class); up to a
                                  table attribute
THE MANAGEMENT PORT (W1334 part M8): the cases marked `lct` run the daemon with its LCT port set (`-- -g 1`, the module's root
too): the module makes its own LCT ME 83 beside its UNI, an engine-owned class — so a row of 83 is never made, its ids are kept,
and the module's own 83 instance must be in the model's MIB byte for byte as in the module's dump.
PASS = per case: the dump builds (rc 0), names the model, its `me` set is exactly the expected one, every model instance is in
the upload or out of it as expected, its bytes as expected, every kept instance of a class in its ids alone the module's bytes; with `lct`, the module's dump holds an 83 and the model's dump holds
it with the module's bytes. THE CONTROL (W1334 §5.8 part M1c): the first case's root laid
WITHOUT the rows documents (make_root with lib_dist.DOC_DIRS cut to oem_tables/) must NOT name the model — the persona is lost
there, as it was on every root before make_root laid mib_rows/; a root that keeps it means the probe never read the rows.
--selftest (W1428 F1, part M21): the reading of a class in its ids alone, ids_alone(), on planted documents (no dump): a not-read
uploaded attribute a row cannot state puts the class to the module; the same list whole, a not-read table alone, a model without
values_not_decoded do not — and its mutant (the not-read rule out of a copy of this file) must move the first answer; the slot
in force at 1 and its two mutants; the companions' hidden bit (part M29) on planted parents — a hidden template instance, one of
two parent classes shown, a list row hidden by its row and the chain beside it, a row hiding its own — and its mutant (the
parent's bit not read).
Exit 0 PASS · 1 a check failed (printed) · 2 BROKEN PROBE (no tool, no compiled library, a dump that printed nothing, a case
whose expected model instances are none, a case whose model states classes in their ids alone of which the module's MIB keeps
none — it would measure nothing).
LIMITS: one mode (no kept OLT: the module's start); the instances the module's own code makes beside the template (the LCT ME, a
companion of MODULE_MADE) are compared through the module's dump, not derived; no request is sent (a Get of a row's kept id is
the unit test's, omcid_test_rows.c t_persona_inst_lct and, for a class in its ids alone, t_persona_inst_ids — so is the
owner's transform before the by-id test); a class's uploaded attributes are read from EVERY record of it (the compiler reads
the records the modes hold: equal on the synthetic library, whose classes have one record or the same attributes in each);
the bytes are read in the MIB the start built, after the class's init: an init writing its own bytes over a row's reads FAIL
here; a parent's hidden bit is read from the module's dump for the template's instances and from the rows for the model's — a
class init that hides a MODEL instance (the PPTP without a LAN, the IPv6 host below 0xA1) is not derived, so a companion beside
such a parent reads FAIL here (the unit test's, omcid_test_rows.c t_persona_inst_parent_hidden) (the gate tells the two apart by the image the init was handed); the synthetic library holds no class whose record's
layout differs from omcid's where the daemon keeps omcid's, so the record-for-omcid's error is caught by the gate on the
decodes, not here; a class with a release variant (`when`) in the mode is not laid out (no OLT-G row at a start); the companions an OLT's Create makes are the unit test's (omcid_test_rows.c t_persona_inst_parent): a
start makes only the build's.
"""
import argparse
import importlib.util
import json
import os
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
OMNG = os.path.abspath(os.path.join(HERE, "..", "..", ".."))
PRESETS = os.path.join(OMNG, "src", "presets")
SRC = os.path.join(PRESETS, "test", "lib_rows")
COMPILED = os.path.join(PRESETS, "test", "compiled")
FIXTURE_MIBS = os.path.join(OMNG, "src", "omcid", "test", "fixtures", "mibs")
ID = {"vendor_id": "SYNT", "equipment_id": "SYNTH-ROWS"}
# the cases: (name, onu options, the model, the evidence classes in force)
CASES = [("by_name", {"persona": "synth_rows"}, "synth_rows", {"model", "provisional"}),
         ("automatic", dict(ID), "synth_rows", {"model"}),
         ("aside", {"persona": "u_aside", "@profile": {"u_aside": ("profile", {"base": "synth_rows", "fact": ["-model.instances"]})}},
          "synth_rows", set()),
         ("cfg2", {"persona": "synth_rows_cfg2"}, "synth_rows_cfg2", {"model", "provisional"}),
         ("vnd", {"persona": "synth_vnd"}, "synth_vnd", {"model", "provisional"}),
         ("nk", {"persona": "synth_rows_nk"}, "synth_rows_nk", {"model", "provisional"}),
         # W1334 part M8: the management port set — synth_rows states 83 (#0x0101, the module's own id, and #0x0501); cfg2 states
         # no 83 and decodes every class: either way the module's own 83 stays, byte for byte
         ("by_name_lct", {"persona": "synth_rows"}, "synth_rows", {"model", "provisional"}, True),
         ("cfg2_lct", {"persona": "synth_rows_cfg2"}, "synth_rows_cfg2", {"model", "provisional"}, True),
         # W1334 part M11 (W1420 L2): a class the model ITSELF defines (65410: its own class entry, no table document, omcid lacks
         # it) — its list row's instances and its parent row's companion laid out by that entry
         ("hand", {"persona": "synth_hand"}, "synth_hand", {"model", "provisional"}),
         # W1334 part M14: synth_slot states its VEIP in slot 2 (329 #0x0201) and its circuit pack 0x0102 in its ids alone — by
         # name the module's UNI stands at slot 2 and its circuit pack 0x0101 at 0x0102, the row's id; the owner's slot 3 wins
         # over the row's; the owner's PPTP (the model states no row of 11) keeps the module's slot. (Chosen by the identity — its
         # provisional rows held, the module's slot — is the unit test's, omcid_test_rows.c t_persona_inst_slot: the identity's
         # own edits write the module's circuit pack and ONU-G, so its ids-alone bytes are not the identity-less module's here)
         ("slot_by_name", {"persona": "synth_slot"}, "synth_slot", {"model", "provisional"}),
         ("slot_owner", {"persona": "synth_slot", "pon_slot": "3"}, "synth_slot", {"model", "provisional"}),
         ("slot_pptp", {"persona": "synth_slot", "uni_type": "pptp"}, "synth_slot", {"model", "provisional"}),
         # W1334 part M25 (W1430 §3 (a)): synth_slot1 states its PPTP UNI in slot 1 (11 #0x0101) and its cardholder and circuit
         # pack 0x0101 in their ids alone — the slot is in force at 1 too: the module's pair stands at 0x0101 (from the template's
         # 0xff01) and is kept there with its bytes; the owner's slot 1 under the rows set aside moves the module's pair the same
         # way (the daemon's transform moves it for any slot in force) and every module instance is kept
         ("slot1_by_name", {"persona": "synth_slot1"}, "synth_slot1", {"model", "provisional"}),
         # W1431 §1.1-1.2 (part M27): synth_file_rows' rows stand BESIDE its MIB text (PPTP); the owner's VEIP port type makes the
         # module's template the shape, so its text states nothing of the instances: every class its rows do not state keeps
         # the module's template's instances, the rows' 264 its companions beside each VEIP
         ("beside_veip", {"persona": "synth_file_rows", "uni_type": "veip"}, "synth_file_rows", {"model", "provisional"}),
         # W1433 §2 (part M29): synth_rows under the owner's PPTP port type — its 65406 row's parents are 11, 329 and 84; the PPTP
         # template holds no 329 and a start no 84, and the dump's fake driver has no LAN, so its 11 #0x0101 is hidden by its
         # init (the module's dump's flags): the companion takes that bit — made, never uploaded
         ("pptp_hidden_parent", {"persona": "synth_rows", "uni_type": "pptp"}, "synth_rows", {"model", "provisional"}),
         ("slot1_owner_aside", {"persona": "u_s1", "pon_slot": "1",
                                "@profile": {"u_s1": ("profile", {"base": "synth_slot1", "fact": ["-model.instances"]})}},
          "synth_slot1", set())]
LCT = ["--", "-g", "1"]   # the daemon's option: the LCT port 1 (omcid_startup.c; the dump's fake port map maps LAN port 0)


class Broken(Exception):
    pass


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    m = importlib.util.module_from_spec(spec)
    sys.modules[name] = m
    spec.loader.exec_module(m)
    return m


def dump(tool, root, extra=()):
    r = subprocess.run([tool, "--root", root] + list(extra), capture_output=True, text=True, timeout=120)
    return r.returncode, r.stdout.splitlines(), r.stderr


def mes(lines):
    """{(class, instance): data bytes} of the dump's `me` lines"""
    out = {}
    for ln in lines:
        t = ln.split(" ")
        if t[0] == "me" and len(t) >= 4:
            out[(int(t[1]), int(t[2]))] = bytes.fromhex(t[4]) if len(t) > 4 else b""
    return out


HIDDEN = 0x100   # the `me` line's flags: OMCI_ME_F_NO_UPLOAD (omcid.h — a template's `?` line, a class init that hides it)


def hidden(lines):
    """{(class, instance)} of the dump's `me` lines whose flags carry the hidden bit (`me C I 0xFLAGS DATA`)"""
    out = set()
    for ln in lines:
        t = ln.split(" ")
        if t[0] == "me" and len(t) >= 4 and int(t[3], 16) & HIDDEN:
            out.add((int(t[1]), int(t[2])))
    return out


def uploaded(lines):
    """{(class, instance)} of the dump's upload-next answers (baseline: class, instance, mask, values)"""
    out = set()
    for ln in lines:
        t = ln.split(" ")
        if t[0] == "upload" and len(t) == 3 and t[1] != "-1":
            b = bytes.fromhex(t[2])
            if len(b) >= 4:
                out.add((int.from_bytes(b[0:2], "big"), int.from_bytes(b[2:4], "big")))
    return out


def one(lines, kind):
    got = [ln[len(kind) + 1:] for ln in lines if ln.startswith(kind + " ")]
    return got[0] if len(got) == 1 else None


_OMCID, _CELLS = [], []


def omcid_uploaded(c):
    """omcid's own class c (src/omcid/me_desc, the daemon's generator inputs: its first layout, the later attributes appended):
    the attributes that are no table, 1-16 — empty when omcid does not model c"""
    if not _OMCID:
        md = os.path.join(OMNG, "src", "omcid", "me_desc")
        base = json.load(open(os.path.join(md, "omcid751_me.json"), encoding="utf-8"))["classes"]
        later = json.load(open(os.path.join(md, "omcid819_later.json"), encoding="utf-8")).get("append", {})
        _OMCID.append({int(k): {a["n"]: a["fmt"] for a in list(v["attrs"]) + list(later.get(k, []))} for k, v in base.items()})
    return {n for n, f in _OMCID[0].get(c, {}).items() if f != "TBL" and n <= 16}


_CAPS = []


def capabilities():
    """W1334 part M9: the instances THE MODULE'S OWN CODE makes at the build of a class it registers for the persona in force —
    {class: instance}, read from their ONE home, the daemon's source (never a list here): every `struct me_class` initialiser of
    src/omcid/*.c with `.persona_gated = true` (a PERSONA CAPABILITY, omcid.h W1303: registered, and its default instance made after
    the template, only while the persona states the class), its `.class_id` (a number or the file's own #define), and the instance
    omcid_mib.c mib_create_capabilities hands its one create. Raises when that home cannot be read (no create call of a literal
    instance, a class id that is not resolved): a reading that found nothing would answer as if no class were made"""
    if _CAPS:
        return _CAPS[0]
    import glob
    import re
    od = os.path.join(OMNG, "src", "omcid")
    mib = open(os.path.join(od, "omcid_mib.c"), encoding="utf-8").read()
    body = re.search(r"\nstatic void mib_create_capabilities\([^)]*\)\n\{(.*?)\n\}\n", mib, re.S)
    call = re.search(r"mib_me_create_ex\(\s*\w+\s*,\s*\w+\s*,\s*\w+\s*,\s*(\d+)\s*,", body.group(1)) if body else None
    if not call or "omcid_class_is_capability(" not in body.group(1):
        raise RuntimeError("mibdump_rows: omcid_mib.c mib_create_capabilities holds no create of a literal instance behind "
                           "omcid_class_is_capability — the module's own instances cannot be read")
    out = {}
    for f in sorted(glob.glob(os.path.join(od, "*.c"))):
        src = open(f, encoding="utf-8").read()
        for blk in re.finditer(r"static const struct me_class \w+ = \{(.*?)\n\};", src, re.S):
            if not re.search(r"\.persona_gated\s*=\s*true\b", blk.group(1)):
                continue
            cid = re.search(r"\.class_id\s*=\s*(\w+)", blk.group(1))
            v = cid.group(1) if cid else ""
            d = re.search(r"#define\s+%s\s+(\d+)u?\b" % re.escape(v), src) if v and not v.isdigit() else None
            if not (v.isdigit() or d):
                raise RuntimeError("mibdump_rows: %s: a persona capability whose class id %r is not read" % (
                    os.path.basename(f), v))
            out[int(v if v.isdigit() else d.group(1))] = int(call.group(1))
    _CAPS.append(out)
    return out


def hand_entries(model, c):
    """W1334 part M11 (W1420 L2): the model's OWN class entries of class c that lay it out (its source document's `classes`,
    each with `attrs`) — [] for none"""
    return [e for e in model.get("classes") or [] if isinstance(e, dict) and e.get("class") == c and
            isinstance(e.get("attrs"), list)]


def loader_entries(own, table_entries):
    """THE CLASS ENTRIES THE LOADER HOLDS for a model (omcid_library.c oem_merge), in its order: the model's own INSTALLED
    entries (its index entry's `classes`: the hand entries the compile kept, W1334 part M11) and, of every class those do not
    state, its table document's (oem_tables/<sha256>.json `classes`); in class order, one class's entries one after the other.
    What registered_layout() reads"""
    mine = {e.get("class") for e in own}
    return sorted(list(own) + [e for e in table_entries if e.get("class") not in mine], key=lambda e: e["class"])


def ids_alone(model, table, eo):
    """W1334 part M9 (§5.3 THE SHAPE `values`): the classes of the model DECODED IN THEIR IDS ALONE, derived here from the SOURCE
    by the rule the module states (this file's docstring) — never from the compiler. expected() reads it itself, so every caller
    of the one reading (this probe, port_scoping/scripts/decode_compile_check.py) takes it. A not-read attribute (a document
    whose lists are not whole) is read on omcid's own class (its first layout, the later attributes appended) — the compiler
    reads the layout the entry fits, and a class the document makes a class of its own has no not-read attribute there: equal
    on every decode the gate holds (W1428 §0 8), a disagreement the gate would show"""
    if not _CELLS:
        _CELLS.append(load("ident_cells_mibdump_rows", os.path.join(PRESETS, "ident_cells.py")))
    cells = _CELLS[0]
    mib = model["mib"]
    if "values_not_decoded" not in mib:
        return set()
    defined = set((table or {}).get("defined_options", []))
    out = set()
    for r in mib.get("classes", []):
        c = r["class"]
        if c in eo:
            continue
        # (W1334 part M15 (b): a record whose attributes were NOT READ — `attrs` null — states none: as lib_dist._class_info)
        recs = [t for t in (table or {}).get("tables", []) if t["class"] == c and t["attrs"] is not None]
        if recs:
            up = {a["n"] for t in recs for a in t["attrs"] if a["option"] in defined and a["n"] <= 16 and a["type"] != "table"
                  and a.get("upload") is not False}
            dflt = {int(k) for t in recs for k in (t.get("defaults") or {})}
            # (W1428 F1, part M21: what the class IN FORCE uploads — under a document whose lists are not whole an attribute of
            # omcid's class a record does not list was NOT READ: omcid's own stands and its class uploads it by its own rule;
            # the compiler's `not_read`, derived here from the source, record by record)
            if (table or {}).get("attrs_whole") is False:
                for t in recs:
                    up |= omcid_uploaded(c) - {a["n"] for a in t["attrs"]}   # (mibdump_rows-mutant: not_read)
        elif hand_entries(model, c):
            # (W1334 part M11: no record of the class in the table document — the model's own class entry is its layout: the
            # attributes it lists, no table, 1-16, but not_uploaded; its defaults and zero defaults)
            up, dflt = set(), set()
            for e in hand_entries(model, c):
                nu = set(e.get("not_uploaded") or [])
                up |= {a["n"] for a in e["attrs"] if not a.get("table") and a["n"] <= 16 and a["n"] not in nu}
                dflt |= {x["n"] for x in e.get("defaults") or []}
                dflt |= {n for n in range(1, 17) if (e.get("zero_defaults") or 0) & (0x8000 >> (n - 1))}
        else:
            up, dflt = omcid_uploaded(c), set()
        for i in (r["ids"] if isinstance(r["ids"], list) else [-1]):
            said = ({int(a) for a in r.get("values") or {}} | {int(a) for a in ((r.get("values_by_id") or {}).get(str(i)) or {})} |
                    {int(a) for a in r.get("per_unit") or {}} | dflt)
            if any(not cells.coord_of(c, i, n) for n in up - said):
                out.add(c)
    return out


_LIB = []


def registered_layout(entries, c, mode):
    """THE LAYOUT THE DAEMON REGISTERS for class c in mode (W1334 part M13, W1421 B1: the ONE reading — this probe's expected()
    and the landings' gate, port_scoping/scripts/decode_compile_check.py, read it here) -> [(attribute, size | None)] in the order
    an instance's data holds them; None = not known. entries: THE CLASS ENTRIES THE LOADER HOLDS for the model —
    loader_entries(): its own installed entries (W1334 part M11: a class the model itself defines) and its INSTALLED table
    document's (oem_tables/<sha256>.json `classes`, gen_oem_classes' output) of every other class; [] for neither. The entry
    in force: the first of class c in the document's order whose `mode` is absent or names the mode, and that states no `when` —
    a release variant is chosen by the session's OLT-G row, which a build at start does not hold, so a class with one in the mode
    reads None. Its layout: the entry's own attributes, each at its size, where it `replaces` omcid's class or omcid does not model
    the class (a class of its own: the module registers the record's layout); else omcid's own — the layout the entry names
    (`layout`, counted from 1; none named: the first), read by lib_dist.omcid_layouts (src/omcid/me_desc, the daemon's
    generator inputs), in attribute order, a table attribute's size None (the offsets past it are not known) — with the OEM's
    attributes omcid lacks appended in the entry's order (a derived class, as lib_dist._entry_layouts lays it). No entry:
    omcid's own first layout; None when omcid does not model the class"""
    if not _LIB:
        _LIB.append(load("lib_dist_mibdump_rows", os.path.join(PRESETS, "lib_dist.py")))
    own = _LIB[0].omcid_layouts(c)
    ent = None
    for e in entries:
        if e.get("class") != c or (e.get("mode") is not None and e["mode"] != mode):
            continue
        if e.get("when"):
            return None
        ent = e
        break
    attrs = (ent or {}).get("attrs") or []
    if ent is not None and (ent.get("replaces") or not own):
        return [(a["n"], a.get("size")) for a in attrs]
    k = (ent or {}).get("layout", 1)
    if not 1 <= k <= len(own):
        return None
    lay = own[k - 1]
    return [(n, None if lay[n][1] in ("TBL", "tbl") else lay[n][0]) for n in sorted(lay)] + \
        [(a["n"], a.get("size")) for a in attrs if a["n"] not in lay]


# W1334 §5.8 part M14 (v) — THE SLOT IN FORCE (§5.3 THE ENGINE-OWNED CLASSES "THE UNI'S ID IS THE SHAPE'S"): the module's own
# instances stand where the shape's slot puts them. The rule, written here from G.988 and the plan (never read from the transform's
# code): the classes whose id is SLOT then PORT — the PPTP Ethernet UNI 11, the UNI-G 264, the VEIP 329 and the vendor per-UNI
# classes the module's templates hold (65297, 65301, 65305, 65306) — 0x01PP -> 0xSSPP; the UNI's cardholder and circuit pack
# (5, 6: their id is 0x01 then the slot, §9.1.5 / §9.1.6) 0xXX01 -> 0x01SS; the LCT UNI 83, which the module's own code makes at
# its PPTP's id (the management port beside the UNI), follows its PPTP
SLOT_PORT = (11, 83, 264, 329, 65297, 65301, 65305, 65306)


def slot_in_force(model, mode, on, uni, owner=None):
    """the slot the module's own instances stand at: the owner's pon_slot (owner: a number) wins; else the slot of the model's
    ROW IN FORCE (its evidence in `on`, its `modes` holding mode) of the UNI class the module runs (329 under the VEIP port type,
    11 under the PPTP) — the slot of its first id whose port is 01, WHATEVER ITS NUMBER (W1334 part M25, W1430 §3 (a): at slot 1
    the UNI stays where it is and its cardholder and circuit pack go from the template's 0xff01 to 0x0101; the owner's 1 the
    same, as the daemon's transform moves them for any slot in force). None = nothing moves (no such row, no such id)"""
    if owner is not None:
        return owner   # (mibdump_rows-mutant: owner slot 1)
    mib = model["mib"]
    cls = 329 if uni == "veip" else 11
    for r in mib.get("classes", []):
        if (r["class"] != cls or not isinstance(r.get("ids"), list) or r.get("evidence", mib.get("evidence", "model")) not in on
                or (r.get("modes") and mode not in r["modes"])):
            continue
        for i in r["ids"]:
            if i & 0xff == 0x01:
                return i >> 8   # (mibdump_rows-mutant: row slot 1)
    return None


def moved(k, slot):
    """the module's instance k = (class, id) at the slot (None: where the template has it)"""
    c, i = k
    if slot is None:
        return k
    if c in (5, 6) and i & 0xff == 0x01:
        return (c, 0x0100 | slot)
    if c in SLOT_PORT and i >> 8 == 0x01:
        return (c, slot << 8 | (i & 0xff))
    return k


def expected(model, table, mode, on, eo, mm, module, entries, uni=None, owner_slot=None, shape_whole=False, hid=None):
    """(the expected `me` set, {model instance: hidden}, {model instance: (layout, values)}) of a model in force — its classes in
    their ids alone read here (ids_alone), each instance's bytes at the layout the daemon registers (registered_layout over
    entries: the model's installed table document's class entries, [] without one). module = the module's MIB at its own slot
    (the root naming no model): its instances stand at THE SLOT IN FORCE (slot_in_force: uni = the port type the module runs,
    else read from that MIB — a VEIP there, the VEIP's; owner_slot = the owner's pon_slot) before anything is kept of them.
    shape_whole (W1334 part T23 (1c), M11.6 (6) — the caller's argument: this probe never passes it; the landings' gate,
    port_scoping/scripts/decode_compile_check.py, does): module is THE MODEL'S OWN TEXT, built without its rows — a text the
    daemon loads WHOLE, so every instance of it is kept, and the companions' fixpoint below reads it (a companion of a text
    line, of any class, is expected). hid = the instances of module hidden there (hidden() of its dump: W1433 §2, part M29 — a
    companion takes its parent instance's hidden bit); None = none hidden"""
    if uni is None:
        uni = "veip" if any(c == 329 for c, _ in module) else "pptp"
    sl = slot_in_force(model, mode, on, uni, owner_slot)
    module = {moved(k, sl) for k in module}
    hid = {moved(k, sl) for k in (hid or ())}
    alone = ids_alone(model, table, eo)
    mib = model["mib"]
    rows = mib.get("classes", [])
    ev_of = {r["class"]: r.get("evidence", mib.get("evidence", "model")) for r in rows}
    # (W1431 §1.2: rows BESIDE the model's own MIB text are not its whole statement — that text states the rest where it is the
    # shape, here the module's template where it is not)
    beside = "file" in mib
    whole = all(ev_of[r["class"]] in on for r in rows) and (not beside or shape_whole)   # (mibdump_rows-mutant: beside whole)
    nc = {x["class"] for x in mib.get("not_created", [])}
    nd = set(mib.get("not_decoded", []))

    def decoded(c):
        if c in ev_of:
            return ev_of[c] in on
        if c in nc:
            return whole
        if c in nd:
            return False
        return not nd and whole
    # (W1334 part M9) a decoded class in its ids alone: the module's instances whose id a list row in force gives in the mode —
    # the template's, and those THE MODULE'S OWN CODE makes (capabilities(): a persona capability's instance, made while the
    # persona states the class — a table of the model's document holds it)
    given = {(r["class"], i) for r in rows if r["class"] in alone and isinstance(r.get("ids"), list) and ev_of[r["class"]] in on
             and (not r.get("modes") or mode in r["modes"]) for i in r["ids"]}
    states = {t["class"] for t in (table or {}).get("tables", [])}
    made = {(c, i) for c, i in capabilities().items() if c in alone and c in states and decoded(c)}
    keep = {k for k in module | made if (shape_whole and k in module) or k[0] in eo or not decoded(k[0]) or k in given}
    inst, vals = {}, {}
    for r in rows:
        if r["class"] in eo or r["class"] in alone or not isinstance(r.get("ids"), list) or ev_of[r["class"]] not in on:
            continue
        if r.get("modes") and mode not in r["modes"]:
            continue
        nu = r.get("not_uploaded")
        for i in r["ids"]:
            hide = (nu is True or (isinstance(nu, list) and i in nu)) and mode in (r.get("not_uploaded_in") or
                                                                               r.get("modes") or [mode])
            inst[(r["class"], i)] = hide
            v = {int(a): bytes.fromhex(h) for a, h in (r.get("values") or {}).items()}
            v.update({int(a): bytes.fromhex(h) for a, h in ((r.get("values_by_id") or {}).get(str(i)) or {}).items()})
            lay = registered_layout(entries, r["class"], mode)
            if lay is not None:
                vals[(r["class"], i)] = (lay, v)
    # THE COMPANIONS (part M3a): beside every parent the MIB holds, to a fixpoint (a companion is a parent too); hidden where its
    # row says so in the mode OR where no parent of its row at that id is shown (W1433 §2, part M29: the parent INSTANCE's bit)

    def shown(k):
        return not inst[k] if k in inst else k not in hid   # (mibdump_rows-mutant: parent bit)
    grew = True
    while grew:
        grew = False
        have = keep | set(inst)
        for r in rows:
            if (r.get("ids") != "parent" or r["class"] in eo or r["class"] in mm or r["class"] in alone or
                    ev_of[r["class"]] not in on):
                continue
            if r.get("modes") and mode not in r["modes"]:
                continue
            for p in r["parents"]:
                ex = set(p.get("except_ids") or [])
                for (c, i) in sorted(have):
                    if c != p["class"] or i in ex or (r["class"], i) in have or (r["class"], i) in inst:
                        continue
                    inst[(r["class"], i)] = (r.get("not_uploaded") is True and mode in (r.get("not_uploaded_in") or
                                                                                     r.get("modes") or [mode])) or not any(
                        (q["class"], i) in have and i not in set(q.get("except_ids") or []) and shown((q["class"], i))
                        for q in r["parents"])
                    lay = registered_layout(entries, r["class"], mode)
                    if lay is not None:
                        vals[(r["class"], i)] = (lay, {int(a): bytes.fromhex(h) for a, h in (r.get("values") or {}).items()})
                    grew = True
    return keep | set(inst), inst, vals


def run(tool, work, verbose):
    prt = load("prt_mibdump_rows", os.path.join(OMNG, "tools", "corpus", "profile_roundtrip.py"))
    mr = load("mib_rows_mibdump_rows", os.path.join(PRESETS, "mib_rows.py"))
    eo, mm = set(mr.ENGINE_OWNED), set(mr.MODULE_MADE)
    lib = json.load(open(os.path.join(COMPILED, "personas.json"), encoding="utf-8"))
    s2 = os.path.join(work, "s2")
    os.makedirs(os.path.join(s2, "etc"))
    os.symlink(FIXTURE_MIBS, os.path.join(s2, "etc", "mibs"))

    def root_of(name, onu):
        root = os.path.join(work, "r_" + name)
        extra = onu.get("@profile")   # (a custom profile section: profile_roundtrip.make_root's extra_sections)
        prt.make_root(root, lib, {k: v for k, v in onu.items() if k != "@profile"}, {}, s2,
                      tables=os.path.join(COMPILED, "oem_tables"), extra_sections=extra)
        share = os.path.join(root, "usr", "share", "omci-ng")
        for f in os.listdir(os.path.join(SRC, "persona")):
            shutil.copyfile(os.path.join(SRC, "persona", f), os.path.join(share, "persona", f))
        return root
    modules, hids = {}, {}

    def module_of(uni, lct=False):
        """the module's MIB on the template of the model's UNI kind (the root naming no model: gpon.onu.uni_type) —
        {(class, instance): bytes}; lct: with the management port set. hids[(uni, lct)]: its instances hidden there"""
        if (uni, lct) not in modules:
            rc, lines, err = dump(tool, root_of("module_%s%s" % (uni, "_lct" if lct else ""), {"uni_type": uni}),
                                  LCT if lct else ())
            if rc or not lines or one(lines, "persona") != "-":
                raise Broken("the module's MIB (%s) did not dump (rc %d): %s" % (uni, rc, (err or "")[-300:]))
            modules[(uni, lct)] = mes(lines)
            hids[(uni, lct)] = hidden(lines)
        return modules[(uni, lct)]
    index = {m["id"]: m for m in lib["models"]}
    fails = []
    for name, onu, mid, on, *opt in CASES:
        lct = bool(opt and opt[0])
        uni = onu.get("uni_type") or index[mid].get("uni_type", "pptp")   # (the owner's port type, else the model's)
        owner = int(onu["pon_slot"]) if "pon_slot" in onu else None
        mod = module_of(uni, lct)
        module = set(mod)
        lct_mod = {k: v for k, v in mod.items() if k[0] == 83}
        if lct and not lct_mod:
            raise Broken("%s: the module's MIB with the management port set holds no LCT ME 83 — the case would measure "
                         "nothing" % name)
        model = json.load(open(os.path.join(SRC, "models", mid + ".json"), encoding="utf-8"))
        tname = (model.get("tables") or {}).get("document")
        table = json.load(open(os.path.join(SRC, "oem_tables", tname + ".json"), encoding="utf-8")) if tname else None
        ml = model.get("modes") or (table or {}).get("modes") or []   # (one carrier: the model's own or its table document's)
        mode = ml[-1]["name"] if len(ml) > 1 else None
        rc, lines, err = dump(tool, root_of(name, onu), LCT if lct else ())
        if not lines:
            raise Broken("%s: the dump printed nothing (rc %d): %s" % (name, rc, (err or "")[-300:]))
        alone = ids_alone(model, table, eo)
        blk = index[mid].get("oem_tables")   # (the model's installed table document, and its own entries: what the loader reads)
        entries = loader_entries(index[mid].get("classes") or [], json.load(open(os.path.join(
            COMPILED, "oem_tables", blk["sha256"] + ".json"), encoding="utf-8"))["classes"] if blk else [])
        want, inst, vals = expected(model, table, mode, on, eo, mm, module, entries, uni, owner, hid=hids[(uni, lct)])
        # (part M14 (v): the module's instances at the slot in force — the bytes compared below are the module's own, moved)
        sl = slot_in_force(model, mode, on, uni, owner)
        mod = {moved(k, sl): v for k, v in mod.items()}
        lct_mod = {k: v for k, v in mod.items() if k[0] == 83}
        if on and not inst:
            raise Broken("%s: no model instance is expected — the case would measure nothing" % name)
        mine = sorted(k for k in want if k[0] in alone)
        if alone and on and not mine:
            raise Broken("%s: the model states classes in their ids alone (%s) and the module's MIB keeps none of them — the case "
                         "would measure nothing" % (name, sorted(alone)))
        got, up = mes(lines), uploaded(lines)
        f = []
        if rc != 0 or one(lines, "persona") != mid:
            f.append("rc %d, persona %s (want %s): %s" % (rc, one(lines, "persona"), mid, (err or "")[-200:]))
        else:
            if set(got) != want:
                f.append("the MIB: %d instance(s) more than the rows say %s, %d fewer %s" % (
                    len(set(got) - want), sorted(set(got) - want)[:8], len(want - set(got)), sorted(want - set(got))[:8]))
            for k, hide in sorted(inst.items()):
                if k in got and (k in up) == hide:
                    f.append("%s %d #%d %s the upload" % ("in" if hide else "out of", k[0], k[1], "is in" if hide else "is out of"))
            for k in mine:   # (W1334 part M9: the module gives the bytes)
                if k in got and got[k] != mod.get(k):
                    f.append("%d #%d (ids alone): %s, the module's %s" % (k[0], k[1], got[k].hex(), (mod.get(k) or b"").hex()))
            for k, b in sorted(lct_mod.items()):
                if got.get(k) != b:
                    f.append("the module's own 83 #%d: %s, the module's dump %s" % (k[1], "absent" if k not in got else
                                                                                   got[k].hex(), b.hex()))
            for k, (lay, v) in sorted(vals.items()):
                off, d = 0, got.get(k, b"")
                for n, size in lay:
                    if size is None:
                        break   # (a table attribute: the offsets past it are not known)
                    if n in v and d[off:off + size] != v[n]:
                        f.append("%d #%d attribute %d: %s, the row says %s" % (k[0], k[1], n, d[off:off + size].hex(), v[n].hex()))
                    off += size
            # (W1334 part M11: a model instance whose row states bytes and for which no registered layout is read would pass
            # unseen — the model's own class entries, unread, left a class it defines exactly so)
            stated = {r["class"] for r in model["mib"].get("classes", []) if r.get("values") or r.get("values_by_id")}
            for k in sorted(k for k in inst if k not in vals and k[0] in stated):
                f.append("%d #%d: no registered layout read — the row's bytes are not compared" % k)
        print("  %-6s %s (%s, mode %s, in force %s%s): %d instance(s), %d of the model's%s%s" % (
            "PASS" if not f else "FAIL", name, mid, mode, sorted(on) or "none", ", the slot %d" % sl if sl is not None else "",
            len(got), len(inst),
            "; in their ids alone %s, the module's %s" % (sorted(alone), ", ".join("%d #0x%04x" % k for k in mine)) if alone else "",
            "; the module's own 83: %s" % ", ".join("#0x%04x" % k[1] for k in sorted(lct_mod)) if lct else ""))
        for x in f:
            print("         " + x)
        fails += f
    # THE CONTROL: the first case's root without the rows documents — the model must not be in force there
    name, onu, mid, _on = CASES[0][:4]
    keep = prt.lib_dist.DOC_DIRS
    prt.lib_dist.DOC_DIRS = tuple(x for x in keep if x != prt.lib_dist.ROWS_DIR)
    try:
        rc, lines, err = dump(tool, root_of(name + "_no_rows", onu))
    finally:
        prt.lib_dist.DOC_DIRS = keep
    if not lines:
        raise Broken("the control: the dump printed nothing (rc %d): %s" % (rc, (err or "")[-300:]))
    lost = one(lines, "persona") != mid
    print("  %-6s the control: %s's root without mib_rows/ — persona %s (the model %s)" % (
        "PASS" if lost else "FAIL", mid, one(lines, "persona"), "lost, as it must be" if lost else "STILL IN FORCE"))
    if not lost:
        fails.append("the control: a root without the rows documents still names %s — the cases did not read the rows" % mid)
    return fails


def selftest():
    """W1428 F1 (part M21): ids_alone() on planted documents — no dump, no build (the module docstring's --selftest) -> the
    failures. The known answers are written from the rule, never from a run"""
    mr = load("mib_rows_mibdump_rows_st", os.path.join(PRESETS, "mib_rows.py"))
    eo = set(mr.ENGINE_OWNED)

    def table(whole, recs):
        return {"attrs_whole": whole, "defined_options": [1], "tables": recs}

    def rec(c, ns, tables=(), defaults=None):
        return {"class": c, "attrs": [{"n": n, "type": "table" if n in tables else "u8", "option": 1} for n in ns],
                "defaults": defaults or {}}

    def model(rows, vnd=True):
        mib = {"classes": rows}
        if vnd:
            mib["values_not_decoded"] = "planted: the decode read what each row states"
        return {"mib": mib}
    olt_g = {"class": 131, "ids": [0], "values": {"1": "00", "2": "00"}, "per_unit": {"3": "the OLT writes it"}}
    cfm = {"class": 305, "ids": "parent", "parents": [{"class": 45}]}
    cases = [
        ("not whole: 131's record lists 1-3, its row states 1, 2 and 3 per unit — 4, not read, is uploaded by the module's "
         "class and no row states it: in its ids alone", model([olt_g]), table(False, [rec(131, [1, 2, 3])]), {131}),
        ("the same list WHOLE (4 absent): given by its row", model([olt_g]), table(True, [rec(131, [1, 2, 3])]), set()),
        ("not whole: 305's record lists 1 (a default), its parent row — the not-read 2 and 3 are tables, uploaded by no class: "
         "given", model([cfm]), table(False, [rec(305, [1], defaults={"1": "00"})]), set()),
        ("not whole, no values_not_decoded: no class in its ids alone (the compiler refuses that model by name)",
         model([olt_g], vnd=False), table(False, [rec(131, [1, 2, 3])]), set())]
    bad = 0
    for why, m, t, want in cases:
        got = ids_alone(m, t, eo)
        print("  %-6s selftest: %s" % ("PASS" if got == want else "FAIL", why) + ("" if got == want else ": %s" % sorted(got)))
        bad += got != want
    src = open(os.path.abspath(__file__), encoding="utf-8").read()
    needle = "                    up |= omcid_uploaded(c) - {a[\"n\"] for a in t[\"attrs\"]}   # (mibdump_rows-mutant" + ": not_read)\n"
    ok = src.count(needle) == 1
    if ok:
        ns = {"__name__": "mibdump_rows_mutant", "__file__": os.path.abspath(__file__)}
        exec(compile(src.replace(needle, "                    pass\n"), "mibdump_rows_mutant", "exec"), ns)
        ok = ns["ids_alone"](cases[0][1], cases[0][2], eo) != cases[0][3]
    print("  %-6s selftest: mutant 'the not-read rule out' moves the first answer" % ("PASS" if ok else "FAIL"))
    bad += not ok
    # W1334 part M25: THE SLOT IN FORCE AT 1 — a row of the PPTP UNI at 0x0101 gives slot 1 and moves the UNI's cardholder and
    # circuit pack 0xff01 -> 0x0101 (the UNI stays); the owner's slot 1 the same; each early out put back fails its answer
    m1 = {"mib": {"classes": [{"class": 11, "ids": [258, 257], "evidence": "provisional"}]}}
    on = {"model", "provisional"}
    slot_cases = [("a row of 11 at #0x0101 (its id of port 01, not its first) under the PPTP: slot 1", (m1, None, on, "pptp"), 1),
                  ("the same row held: no slot", (m1, None, {"model"}, "pptp"), None),
                  ("the owner's slot 1: slot 1", (m1, None, set(), "pptp", 1), 1)]
    for why, args, want in slot_cases:
        got = slot_in_force(*args)
        print("  %-6s selftest: %s" % ("PASS" if got == want else "FAIL", why) + ("" if got == want else ": %r" % got))
        bad += got != want
    ok = moved((5, 0xff01), 1) == (5, 0x0101) and moved((6, 0xff01), 1) == (6, 0x0101) and moved((11, 0x0101), 1) == (11, 0x0101) \
        and moved((6, 0x0180), 1) == (6, 0x0180)
    print("  %-6s selftest: at slot 1 the UNI's pair 0xff01 -> 0x0101, the UNI and the ANI's pair stay" % ("PASS" if ok else "FAIL"))
    bad += not ok
    for tag, needle, back, case in (
            ("row slot 1", "                return i >> 8   # (mibdump_rows-mutant" + ": row slot 1)\n",
             "                return None if i >> 8 == 0x01 else i >> 8\n", 0),
            ("owner slot 1", "        return owner   # (mibdump_rows-mutant" + ": owner slot 1)\n",
             "        return None if owner == 1 else owner\n", 2)):
        ok = src.count(needle) == 1
        if ok:
            ns = {"__name__": "mibdump_rows_mutant", "__file__": os.path.abspath(__file__)}
            exec(compile(src.replace(needle, back), "mibdump_rows_mutant", "exec"), ns)
            ok = ns["slot_in_force"](*slot_cases[case][1]) != slot_cases[case][2]
        print("  %-6s selftest: mutant 'the early out for the %s' moves its answer" % ("PASS" if ok else "FAIL", tag))
        bad += not ok
    # W1433 §2 (part M29): A COMPANION TAKES ITS PARENT INSTANCE'S HIDDEN BIT — planted parent rows beside the module's 11 #0x0101
    # (hidden there: hid) and 329 #0x0101 (shown), beside a list row's 65405 #1 (its not_uploaded, or not) and beside a companion
    # (the chain) -> {model instance: hidden}; the parent-bit reading put back must move an answer
    mm = set(mr.MODULE_MADE)

    def pr(c, *ps, **kw):
        return dict({"class": c, "ids": "parent", "parents": [{"class": p} for p in ps]}, **kw)

    def lr(c, i, **kw):
        return dict({"class": c, "ids": [i]}, **kw)
    mod, hid = {(11, 0x0101), (329, 0x0101)}, {(11, 0x0101)}
    comp_cases = [
        ("beside the module's hidden 11 alone (a template's hidden line): hidden", [pr(65406, 11)], {(65406, 0x0101): True}),
        ("beside 11 and the shown 329 (two parent classes, one shown): shown", [pr(65406, 11, 329)], {(65406, 0x0101): False}),
        ("beside a list row's instance its row hides: hidden; a companion beside that companion (the chain): hidden",
         [lr(65405, 1, not_uploaded=True), pr(65406, 65405), pr(65407, 65406)],
         {(65405, 1): True, (65406, 1): True, (65407, 1): True}),
        ("the same list row shown: both companions shown", [lr(65405, 1), pr(65406, 65405), pr(65407, 65406)],
         {(65405, 1): False, (65406, 1): False, (65407, 1): False}),
        ("a row hiding its own companion beside a shown parent: hidden (its not_uploaded, as built)",
         [pr(65406, 329, not_uploaded=True)], {(65406, 0x0101): True})]
    for why, rows, want in comp_cases:
        got = expected({"mib": {"classes": rows}}, None, None, {"model"}, eo, mm, mod, [], "veip", hid=hid)[1]
        print("  %-6s selftest: companions: %s" % ("PASS" if got == want else "FAIL", why) + ("" if got == want else ": %r" % got))
        bad += got != want
    needle = "        return not inst[k] if k in inst else k not in hid   # (mibdump_rows-mutant" + ": parent bit)\n"
    ok = src.count(needle) == 1
    if ok:
        ns = {"__name__": "mibdump_rows_mutant", "__file__": os.path.abspath(__file__)}
        exec(compile(src.replace(needle, "        return True\n"), "mibdump_rows_mutant", "exec"), ns)
        ok = ns["expected"]({"mib": {"classes": comp_cases[0][1]}}, None, None, {"model"}, eo, mm, mod, [], "veip",
                            hid=hid)[1] != comp_cases[0][2]
    print("  %-6s selftest: mutant 'the parent's hidden bit not read' moves the first companion's answer" % (
        "PASS" if ok else "FAIL"))
    bad += not ok
    return bad


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0], formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--dump", help="the omcid_mibdump binary")
    ap.add_argument("--selftest", action="store_true", help="the reading's own cases on planted documents, and its mutant")
    ap.add_argument("-v", action="store_true", help="say more")
    a = ap.parse_args(argv)
    if a.selftest:
        bad = selftest()
        print("mibdump_rows selftest: %s" % ("PASS" if not bad else "FAIL (%d)" % bad))
        return 1 if bad else 0
    if not a.dump:
        ap.error("--dump is required (or --selftest)")
    if not (os.access(a.dump, os.X_OK) and os.path.isfile(os.path.join(COMPILED, "personas.json"))):
        print("mibdump_rows: BROKEN PROBE — no tool (%s) or no compiled synthetic library" % a.dump)
        return 2
    with tempfile.TemporaryDirectory(prefix="mibdump_rows.") as work:
        try:
            fails = run(a.dump, work, a.v)
        except Broken as e:
            print("mibdump_rows: BROKEN PROBE — %s" % e)
            return 2
    print("mibdump_rows: %s" % ("PASS" if not fails else "FAIL (%d)" % len(fails)))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
