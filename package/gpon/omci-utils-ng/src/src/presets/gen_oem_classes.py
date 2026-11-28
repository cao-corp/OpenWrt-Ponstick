#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""gen_oem_classes.py — a stock ONT's MANAGED-ENTITY LAYOUTS from its OEM's own tables (W1297): every class the OEM's stack has,
each attribute it defines (wire size, OLT access, set-by-create, table), the attributes it lacks, its defaults, whether it is a
PM history class, and the variants its stack switches by the OLT's release — turned into persona data (library format 3
`classes` entries + `known_classes`). lib_dist.py calls expand() for a device that names `oem_tables`; nobody hand-writes a
layout the tables give (one way).

THE INPUT is OEM-NEUTRAL (format oem-tables-1, src/presets/oem_tables/<image>.json): {"tables": [{index, class, name, std,
created_by: onu | olt, actions (bit a-1 = OMCI action a), attrs: [{n, name, type, size, read, write, sbc, option, avc, omcc_mask?}], defaults:
{n: hex of the wire size}, on_when: [[atom…]…]}]} — written by a per-OEM front end that reads the image statically. Today one:
port_scoping/scripts/cig_mib_tables.py --oem-tables (CIG's libmib). Another OEM's tables feed this module once its front end
writes the same document; the document states its stack's option rule (`defined_options`), PM rule (per table `pm`) and, where its
front end decoded the upload, `upload` per attribute (W1303).

THE REFERENCE (W1334: the device's model document, models/ID.json): "tables": {"document": "<image>"} — lib_dist.py hands it
on as {"file": "<image>"}; THE DOCUMENT'S `modes` (W1303: the OEM
firmware's own OLT-to-table rule, written by its front end; W1344: each NAMED): [{"name", "when": {OLT atoms}, "std_types":
[…]}, …, {"name", "std_types": […]}]} — the table std types its stack answers, per OLT kept (the first `when` that holds, the
last mode unconditional; CIG: cig = an identified non-ALCL OLT -> 0, 1, 2, else alu 0, 1, 11 — W1299 F8). Two or more modes are
the device's `modes` in the library (compiled_modes; lib_dist.py writes them into the table's block); one is no choice of the
OLT's and is not written — and, beside the generated entries, a hand `classes` entry of such a class may
carry ONLY what the tables cannot: `sources` ([{n, source}]: the module counter a PM attribute counts — evidence from the OEM's
own code), `refuse`, `get_values` (with its `src`). Anything else for a generated class is refused: the tables are the layout.

THE RULES (each DATA of CIG's MecMgr / libmib, W1296 §1, W1297 §1):
  the class set  (W1433 §1.1, part T38) the classes the stock ONT's DISPATCHER ROUTES — a request of any other class goes to its
                 not-supported rule. One row per class: its table, a class its daemon routes beside the table included (a row
                 whose `actions` and `attrs` are null: its front end did not read them; its class joins the set and, where the
                 module models it, its entry holds no attribute and no word — the module's own class stands); a class answers
                 iff one of its tables has a std type of the mode (CIG: MIB_GetTableIndexByClassId @0x16d20, called by the
                 receive path @0x4c8754: not found = "unknown me", result 4) -> known_classes = the classes of ANY mode. The
                 document states, always, `classes_whole` (absent or not a boolean: refused by name, as `attrs_whole` — a
                 forgotten member cannot be told from one not read): true = its front end read the dispatcher from its entry
                 to its not-supported rule and every class it routes is a row (the reading's addresses in its class_rule);
                 false = the rows are the table it read, the dispatcher's other routes not read — a class outside them is not
                 stated lacking. The compile is the same under either; a model whose own word reads the set (unknown_class 4 / 0,
                 create_unknown_class 4 / 0) over a document stating false is the input gate's refusal
                 (port_scoping/scripts/decode_compile_check.py)
  a variant      per MODE (W1344: the document's modes, each named — decided on the OLT the module KEPT) x per RELEASE (the
                 version ranges the tables' on_when cut — read on this session's OLT-G row): the FIRST table of the class, in
                 index order, of the mode's std types and on at the release (on_when), or none (a table with a list `std` is in
                 each of those modes); one entry per (mode, release) whose winner is not its mode's commonest, with `mode` and
                 `when` (olt_version / olt_version_at ONLY: a vendor atom is a mode's), then per mode its commonest with `mode`
                 alone where it is not the default, then the default last with neither — the commonest of every mode; a mode
                 with no table gives {"class", "known": false, "mode"} (the class is not the stack's there). A release variant
                 that depends on the row's vendor within a mode (between the mode's OLTs and the blank row of a MIB reset) is
                 refused: no class entry may name a vendor
  an attribute   (W1434 §1.1, part M31: A CLASS'S RECORD IS ITS LAYOUT; ITS SUPPORT IS A SECOND STATEMENT) the record states,
                 per attribute, its LAYOUT (its size; `sbc`: a Create's content carries it) and its SUPPORT (its option type
                 against the document's `defined_options` — CIG: 1 / 0x11, MecMgr's Get: valid = option 1 | 0x11, @0x4ce778 /
                 @0x4ce788; its upload skips option 0 / 0xff, @0x4d066c-0x4d0674; Nokia: 1, every attribute up to the record's
                 count). A defined one is listed. An INTEGER outside the defined ones is read: the stock ONT holds the
                 attribute and answers no Get or Set of it — where its `sbc` is true and the OLT creates the class it is listed
                 too, its size, access word and default as any listed one's, and named in the entry's `unsupported` [n…] (for
                 the OLT as absent — a Get answers the stack's undefined-attribute rule, a Set 9, never uploaded —, for the
                 module HELD: its storage, its default, its place in a Create's content — CIG's MecMgr lays a Create over
                 omci_GetOltAccAttrSet(idx, 4) @0x4ced54, the OLT access's set-by-create bit alone, never the option); any other
                 is not listed (the class lacks it, as before: nothing of the OLT's reaches it and no content carries it). An
                 option NOT READ (null) is no negative (W1410): a restatement names the attribute `not_read` (omcid's own
                 stands); a class of its own does not lay it out, reported (W1434 §1.2 leaves that class out whole — not built:
                 it refuses a model whose rows state the class; W1334_parts/M31.md M31.0 2). `upload` false -> `not_uploaded`
                 (never on an unsupported one: it is not uploaded at all)
  a PM class     the document's per-table `pm` (CIG's front end: Get current data among its actions and attribute 1 IntEndTime;
                 Nokia's: the parser's Get-current-data list)
  omcid's class  a class the module registers (load_model: W1334 part M4d — ONE view, read through lib_dist.omcid_model from
                 gen_model.py's two inputs, stock2's model with the later attributes appended — and every layout of a class it
                 registers in more than one, ME 336's OMCC 0xA4 / 0xB4 one its second): the OEM's entry RESTATES it (attrs =
                 the OEM's set, each the size omcid's class gives it and the OEM's ACCESS word — W1342, TASKS #782: what the
                 OLT is shown is the OEM's, read by omcid's one accessor; what the driver is handed stays omcid's), JUDGED
                 AGAINST EACH LAYOUT in order and NAMING the one it fits (W1334 part M4f, W1418 B4: `layout` n, absent = the
                 first; the loader lays the entry on it and the module registers it while the entry is in force, whatever
                 OMCC version an owner types; one that fits several restates the first, reported) — or, where it fits none (a
                 common attribute of another size in every layout), the OEM's class is another class and `replaces` omcid's
                 (only where the model GIVES the class's instances — a template device's every class, a row model's stated
                 classes: expand's `template`, W1334 §5.3, part M2; any other: left out, reported). An attribute omcid's class lacks is written with its own size and
                 access: the loader
                 appends it (a DERIVED class: omcid's class + the OEM's attributes, stored and presented, never driven) —
                 except one with no wire size read or a table attribute (no row store to append it to): left out, reported
  the access     a word per attribute from the OEM's read / write / set-by-create (W1342: R RW RWS RS W -; W1334 C2: WS, the
                 ZTE F6600P's ME 94 attribute 5 — exactly the combinations the decoded documents hold); any other combination
                 (S alone) has no word and is refused. Each property is true / false AS ITS FRONT END READ IT, or null = not
                 read (W1334 C3, W1410: an absence is never written as a negative). A null one of a RESTATED attribute takes
                 omcid's own property (its model's R / W / S), as a null size takes omcid's size; an attribute omcid's class
                 lacks with a null one is left out (no property of omcid's to take), and a class of its own with one is left
                 out whole — each reported
  the actions    the table's own word (bit a-1 = OMCI action a) on EVERY entry, a restatement's too (W1334 C2: which requests
                 the stock ONT's class takes — the policy slot absent_action answers 2 to a Create / Set it lacks). A table
                 ALWAYS states it (W1334 C4, W1416): an integer AS READ, or null = its front end did not read it — compiled
                 null, the class KEPT (a restatement and a class of its own alike: no word, never judged; never read as 0,
                 which would refuse every Create and Set). A table without the member, or with anything else, is refused
  the list       (W1334 part M15, W1416 ruling 5's one encoding) a table's `attrs` AS READ: a list — EMPTY = the class shows
                 the OLT no attribute —, or null = its front end did not read them; absent is refused. null restates nothing
                 of the attribute set: the module's own class stands (an entry without attrs, its table's `actions` word kept:
                 the loader takes that word on an attrs-less entry, a template device's too — part M16); a class the module lacks has no
                 layout to take — not compiled, said. An EMPTY list on a class THE MODULE KEEPS (mib_rows.keeps: engine-owned,
                 module-made, a handler group's) is refused by name: the module is provisioned through the class
  whole lists    (W1427 V1, part M20) "the class lacks attribute n" is a statement only a WHOLE list makes. The document states,
                 always, `attrs_whole` (absent or not a boolean: refused by name — a forgotten member cannot be told from one
                 not read): true = every list is the firmware's class record, an attribute it lacks is one the stock class
                 LACKS (a restatement leaves it out: the loader's `absent`); false = a list holds what the front end saw the
                 firmware act on (a handler walk), an attribute it lacks was NOT READ. Under false a RESTATEMENT states none of
                 omcid's attributes absent: it carries `not_read` [n…] — the attributes of the layout it fits that the table's
                 list does not name — and the loader leaves them out of `absent`: the module's own attribute stands, shown and
                 driven as under no model. A class of its own under false is laid out from what was read, as under true
                 (store-only: the module does not drive it) — said in the report
  a kept class   (W1334 part M15, W1422 P3) never given a layout by a model: no `replaces` (lib_dist.template_of leaves it out of
                 `template`), and where a model's rows state it and a mode's tables lack it, the known-false entry carries the
                 RESTATEMENT (restated: the module's sizes and access, the table's defaults at the module's widths — the loader
                 lays them on the module's class), never its record's own layout
  a PM class     of its own carries the loader's rule (omcid_library.c one_class): attribute 1 of 1 byte, attribute 2 of 2 bytes,
                 created by the OLT — another table is refused, naming the class
  the defaults   (W1334 §5.3 THE BINDING, part M4a) every entry's — a class of its own, a restatement, a MIB-alone record —
                 carries the document's default of each attribute it LISTS, a zero one included, each exactly the entry's size
                 (another width, a table attribute or no hex refuses the document: a broken document); a default at an
                 attribute the entry does not list is never compiled. Part M4c: a RESTATEMENT's default is compiled only where
                 the module's class (load_model) holds the attribute as the same kind and width in the layout the module
                 registers while the entry is in force — part M4f: the one it names (a common attribute's width is that
                 layout's by the restatement rule) — one at an attribute the OEM's class appends, one the module holds as a
                 table is never compiled, said in the report (the document is not refused); the
                 compiled entry states the all-zero ones as ONE attribute mask, `zero_defaults`, and `defaults` the rest. They
                 are the class's initial image: nothing here lays them
  the version    (W1334 part M28) a document whose attributes carry the record's OMCC mask (`omcc_mask`: a Lantiq daemon's class
                 records — that daemon answers an attribute whose mask excludes the bit of the version it runs as absent) states
                 what its ONT shows AT A VERSION: every attribute is evaluated at the version the model states its ONT presents
                 (its cell 257.2: lib_dist.stated_omcc) by the module's own mapping (src/config_onu/co_pure.c's OMCC table, read
                 by omcc_rows — never a copy), and one its mask excludes is not compiled: absent, as the stock ONT answers it (a
                 list that is not whole states it absent too, never not read), its default not compiled, the entry's
                 `omcc_src` naming each with its mask and the version. The mask itself is never compiled. A masked document
                 and no version, or a version the module does not present, is refused by name; one document compiles at one
                 version (lib_dist.table_versions_ok refuses its models at two). An owner who types another version on his
                 unit still gets the attribute set of the model's own version (NOT BUILT: no data asks for it)

    gen_oem_classes.py --device NAME [--report]       the device's generated classes (JSON) / what was decided (text: the
                                                      report, every empty attribute list, every known-false entry carrying
                                                      attributes — for the MIB alone, or a kept class's restatement)
    gen_oem_classes.py --selftest                     the region / variant / restatement rules on planted tables
rc 0 · 1 a device or table that does not expand · 2 usage / unreadable input

LIMITS. The MIB template is ONE mode's (the G-010G-R's: the ALU-mode upload; its model states the cig mode's MIB not known) —
on another maker's OLT the class set and the answers follow the mode the module re-registers into (W1344: the stand-in for the
unit's reboot, src/omcid/omcid_olt.h), the upload does not (the real unit uploads 199 commands in it, W1137). The blank
OLT-G row is checked at all zero and all spaces (the template lines and the init the shipped models have); another template's
bytes there are not. "omcid's class" = gen_model.py's inputs (src/omcid/me_desc: omcid751_me.json + omcid819_later.json, read by
lib_dist.omcid_model); a class a handler group registers that they lack is not known here — the LOADER (omcid_library.c, which compares with the registered class) refuses such an entry if it
conflicts, and make test-omcid-persona fails, never a silent replacement — except a persona capability (W1303: ME 441, omcid has
it only as a class a persona states): its OEM layout comes out as a class of its own and the loader takes it as the capability's
restatement when the layouts agree. An OLT atom is a vendor id (equal / not equal, one value; several makers across one class's
rules) and a version range on the version's bytes from olt_version_at (one offset per class's rules); anything else the front end
must not emit.
"""
import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))


ME_DATA_MAX = 400     # src/omcid/omcid.h OMCID_ME_DATA_MAX: the bytes of attributes one ME holds (the loader's bound)


class Bad(Exception):
    pass


def load_tables(name, pr=HERE):
    path = os.path.join(pr, "oem_tables", name + ".json")
    try:
        with open(path, encoding="utf-8") as f:
            d = json.load(f)
    except (OSError, ValueError) as e:
        raise Bad("oem_tables/%s.json: %s" % (name, e))
    if d.get("format") != "oem-tables-1" or not isinstance(d.get("tables"), list):
        raise Bad("oem_tables/%s.json: not an oem-tables-1 document" % name)
    if not isinstance(d.get("defined_options"), list) or not d["defined_options"]:
        raise Bad("oem_tables/%s.json: no defined_options (the option types its stack treats as a defined attribute)" % name)
    # W1427 V1 (part M20): whether its lists are WHOLE — stated always, a boolean (its front end's method: a class record true, a
    # handler walk false); absent is never read as either
    if not isinstance(d.get("attrs_whole"), bool):   # gen-mutant:whole_default_true
        raise Bad("oem_tables/%s.json: attrs_whole %s — the document states whether its attribute lists are whole: true (each "
                  "list is the firmware's class record) or false (what its front end saw the firmware act on)" % (
                      name, "absent" if "attrs_whole" not in d else "is %r, not true or false" % (d["attrs_whole"],)))
    # W1433 §1.3 (part T38): whether its rows are the stock ONT's WHOLE dispatch — stated always, a boolean (its front end's
    # reading: the dispatcher from its entry to its not-supported rule true, the class table alone false); absent is never read
    if not isinstance(d.get("classes_whole"), bool):   # gen-mutant:classes_whole_default
        raise Bad("oem_tables/%s.json: classes_whole %s — the document states whether its rows are the stock ONT's whole "
                  "dispatch: true (its front end read the dispatcher from its entry to its not-supported rule) or false (the "
                  "rows are the class table it read)" % (
                      name, "absent" if "classes_whole" not in d else "is %r, not true or false" % (d["classes_whole"],)))
    return d


def load_model():
    """THE MODULE'S CLASSES as every rule here reads them (W1334 part M4d: one view — stock2's model alone had been the
    restatement rules' while the defaults read the appended one, so ME 310 attribute 7, a table the module registers, was left
    out of every restatement): {class: [layout, …]}, layout {n: (size, table, (read, write, set-by-create))}, through the one
    reader lib_dist.omcid_model (gen_model.py's inputs: stock2's model with the later attributes appended; ME 336's OMCC 0xA4 /
    0xB4 layout a second one). entry() judges a restatement against EACH layout and names the one it fits (part M4f: `layout`,
    absent = the first — what the loader compares it with, omcid_library.c one_class, and what the module registers while the
    entry is in force, omcid_layout_now), its defaults on that layout (part M4c, ruling 1)"""
    import lib_dist   # (beside this file; it imports this module only inside its functions)
    mdl = lib_dist.omcid_model()   # gen-mutant:one_reader
    return {c: [{n: (s, f == "TBL", p) for n, (s, f, p) in lay.items()} for lay in lays] for c, lays in mdl.items()}


# ---------------------------------------------------------------- THE OMCC VERSION (W1334 part M28)
# A table document whose attributes carry the record's OMCC mask (`omcc_mask`: the Lantiq front end's, the class records of a
# Lantiq daemon) states what its ONT shows AT A VERSION: that daemon answers an attribute whose mask excludes the bit of the
# version it runs as absent. The model naming such a document states the version its ONT presents (its cell 257.2); every
# attribute is evaluated at it, by THE MODULE'S OWN MAPPING (one table, src/config_onu/co_pure.c's OMCC rows, read here — never
# a copy), and one its mask excludes is not compiled: absent from the entry, as the stock ONT answers it, the reason in the
# entry's `omcc_src`. The mask does not travel into the image. A masked document under a model that states no version is
# refused (the masks cannot be evaluated; nothing is guessed). NOT BUILT: an owner who types another version on his unit still
# gets the attribute set of the model's own version (the compiled entry holds one result)
OMCC_TABLE = os.path.join(HERE, "..", "config_onu", "co_pure.c")
_OMCC = {}


def omcc_rows():
    """{version: bit} — the module's OMCC table read from its one home (co_pure.c, the rows between `omcc-rows-begin` and
    `omcc-rows-end`: what omcid runs at each version it presents, omcid_omcc_version_set). Bad when it cannot be read whole"""
    if not _OMCC:
        import re
        try:
            with open(OMCC_TABLE, encoding="utf-8") as f:
                src = f.read()
        except OSError as e:
            raise Bad("the module's OMCC table (src/config_onu/co_pure.c): %s" % e)
        m = re.search(r"/\* omcc-rows-begin \*/(.*?)/\* omcc-rows-end \*/", src, re.S)
        row = r"\{\s*0x([0-9A-Fa-f]{2})u\s*,\s*0x([0-9A-Fa-f]{1,4})u\s*\}"
        rows = re.findall(row, m.group(1)) if m else []
        if not rows or re.sub(r"[\s,]", "", re.sub(row, "", m.group(1))):
            raise Bad("the module's OMCC table (src/config_onu/co_pure.c, between omcc-rows-begin and omcc-rows-end) is not "
                      "readable as rows { 0xVVu, 0xBBBu }")
        vs = [(int(v, 16), int(b, 16)) for v, b in rows]
        for i, (v, _) in enumerate(vs):
            _OMCC[v] = vs[i][1]   # gen-mutant:omcc_bit_row
    return _OMCC


def omcc_bit(v):
    """the attribute-mask bit the module runs at OMCC version v (omcc_rows); 0 = not a version it presents"""
    return omcc_rows().get(v, 0) if isinstance(v, int) and not isinstance(v, bool) else 0


def _omcc_mask(t, a):
    """attribute a's OMCC mask (`omcc_mask`: hex text as the Lantiq front end writes it, or a number) — Bad otherwise"""
    m = a["omcc_mask"]
    try:
        v = int(m, 16) if isinstance(m, str) else m
    except ValueError:
        v = None
    if not isinstance(v, int) or isinstance(v, bool) or not 0 < v <= 0xffff:
        raise Bad("class %d (%s) attribute %s: omcc_mask %r is no mask (hex text or a number 1-0xffff)" % (
            t["class"], t.get("name"), a.get("n"), m))
    return v


def masked(doc):
    """the document states attributes by OMCC version: one of its attributes carries `omcc_mask`"""
    return any("omcc_mask" in a for t in doc["tables"] for a in (t.get("attrs") or []))


def version_at(doc, name, omcc):
    """the version a document's masks are evaluated at, (version, bit) — None where the document carries no mask (the version
    decides nothing). omcc = the version the model states (its cell 257.2), None = it states none. Bad: a masked document and
    no version, or a version the module does not present"""
    if not masked(doc):
        return None
    if omcc is None:   # gen-mutant:omcc_refuse
        raise Bad("oem_tables/%s.json states its attributes by OMCC version (omcc_mask: what its ONT shows at a version), and the "
                  "model states no version its ONT presents (cell 257.2) — the masks cannot be evaluated: state the cell" % name)
    b = omcc_bit(omcc)
    if not b:
        raise Bad("oem_tables/%s.json states its attributes by OMCC version, and the model's cell 257.2 is %r — not a version the "
                  "module presents (128-134, 150, 160-164, 176-180): the masks cannot be evaluated at it" % (name, omcc))
    return (omcc, b)


def at_version(t, at):
    """(table t AS ITS ONT SHOWS IT at the version `at` = (version, bit) — its list without an attribute whose OMCC mask excludes
    the bit —, [(n, mask)] of those taken out); t itself and [] where at is None or the list was not read"""
    if at is None or not isinstance(t.get("attrs"), list):
        return t, []
    gone = [(a["n"], _omcc_mask(t, a)) for a in t["attrs"] if "omcc_mask" in a]
    gone = [(n, m) for n, m in gone if not m & at[1]]   # gen-mutant:omcc_mask_read
    if not gone:
        return t, []
    out = {n for n, _ in gone}
    return dict(t, attrs=[a for a in t["attrs"] if a["n"] not in out]), gone


# ---------------------------------------------------------------- THE MODE (the OLT kept) and THE RELEASE (this session's OLT-G)
# W1297 / W1299 F8, W1344 (W1334 step 4): ONE condition language, read at two places. A MODE's `when` (the document's `modes`:
# which table std types the stack answers; first that holds, the last unconditional) is decided on the OLT the module KEPT — its
# atoms: olt_identified (the OLT named a vendor id), olt_vendor / olt_vendor_not (4 characters), olt_version [min, max] (hex of
# the version's bytes from olt_version_at). A table's `on_when` is the OEM's release switch, read on this session's OLT-G ROW.
# The entries written name a MODE (`mode`) and, for a release variant inside a mode, a version range (`when`: olt_version /
# olt_version_at ONLY — what the stock ONT does per OLT maker is a mode, never a vendor atom of a class entry).
# The points evaluated: every vendor kind (not identified · each vendor an atom names · any other) x every version range the
# atoms cut. In a mode, the OLT-G row is the kept OLT's (the OLT that put the module in it: its Set stored the record) or blank
# (after a MIB reset, before the OLT's Set: a template's zero bytes or the init's spaces — BLANKS), so the release variants of a
# mode must not depend on the row's vendor among those: a class where they would is refused (the language cannot say it).
NONE, OTHER = None, "\x01other"
VERSION_BYTES = 14   # OLT-G attribute 3 (G.988 9.12.2): the version the atoms test bytes of
BLANKS = (b"\0" * VERSION_BYTES, b" " * VERSION_BYTES)


def _vb(h, n):
    return bytes.fromhex(h).ljust(n, b"\0")


def _at(atom):
    """the byte offset an olt_version atom tests at (W1303: Nokia's parser reads bytes 4-5 of the OLT version — 0x40d674-0x40d6d4;
    CIG's libmib the first bytes): `olt_version_at`, default 0"""
    return int(atom.get("olt_version_at", 0))


def _atom_ok(atom, vendor, version):
    """vendor: NONE (not identified), OTHER (identified, none of the named ones) or the 4 characters"""
    if "olt_identified" in atom and (vendor is not NONE) != atom["olt_identified"]:
        return False
    if "olt_vendor" in atom and vendor != atom["olt_vendor"]:
        return False
    if "olt_vendor_not" in atom and vendor == atom["olt_vendor_not"]:
        return False
    if "olt_version" in atom:
        lo, hi = atom["olt_version"]
        n, off = len(bytes.fromhex(lo)), _at(atom)
        if not (bytes.fromhex(lo) <= version[off:off + n] <= bytes.fromhex(hi)):
            return False
    return True


def holds(conj, vendor, version):
    return all(_atom_ok(a, vendor, version) for a in (conj if isinstance(conj, list) else [conj]))


def table_on(t, vendor, version):
    ow = t.get("on_when")
    return ow is None or any(holds(conj, vendor, version) for conj in ow)


def _atoms(tl, modes):
    """every atom of the class's tables' rules and of the device's modes (a mode's `when` is one conjunction: one atom may carry
    a vendor and a version test together)"""
    for t in tl:
        for conj in t.get("on_when") or []:
            for a in conj:
                yield a
    for m in modes:
        if m.get("when"):
            yield m["when"]


def points(tl, modes):
    """([(vendor kind, lo, hi)], n, off): every vendor kind (not identified · each vendor an atom names · any other) x every
    version range the atoms distinguish (n bytes at offset off; n 0 = no version atom: one range). W1303: several named vendors
    (Nokia's parser keeps a descriptor table per OLT maker: DSNW, CALX, TBIT, ALCL — W1303 §4b); one byte offset for every
    version test of one class's rules"""
    vendors, cuts, n, offs = set(), set(), 0, set()
    for a in _atoms(tl, modes):
        for k in ("olt_vendor", "olt_vendor_not"):
            if k in a:
                vendors.add(a[k])
        if "olt_version" in a:
            n = max(n, len(bytes.fromhex(a["olt_version"][0])))
            offs.add(_at(a))
    if len(offs) > 1:
        raise Bad("version tests at more than one byte offset in one class's rules (%s)" % sorted(offs))
    off = offs.pop() if offs else 0
    if off + n > VERSION_BYTES:
        raise Bad("a version test past the OLT version's %d bytes (offset %d, %d bytes)" % (VERSION_BYTES, off, n))
    for a in _atoms(tl, modes):
        if "olt_version" in a:
            lo, hi = (int.from_bytes(_vb(x, n), "big") for x in a["olt_version"])
            cuts.add(lo)
            cuts.add(hi + 1)
    top = 1 << (8 * n) if n else 1
    pts = sorted({0, top} | {c for c in cuts if 0 < c < top})
    return [(v, lo, hi - 1) for v in [NONE] + sorted(vendors) + [OTHER] for lo, hi in zip(pts, pts[1:])], n, off


def _ver(v, n, off, fill=b"\0"):
    """an OLT version whose tested bytes hold v (the rest `fill`)"""
    b = bytearray(fill * VERSION_BYTES)
    if n:
        b[off:off + n] = v.to_bytes(n, "big")
    return bytes(b)


def mode_at(modes, vendor, version):
    """the index of the mode an OLT identity (the KEPT record) gives: the first whose `when` holds, else the last"""
    for i, m in enumerate(modes):
        if "when" not in m or holds(m["when"], vendor, version):
            return i
    raise Bad("modes: no unconditional last mode")


def _stds(t):
    """a table's std types: one (CIG: each libmib table has its std type) or several (W1303: one Nokia descriptor record the
    parser's tables of several OLT makers point to)"""
    return set(t["std"]) if isinstance(t["std"], list) else {t["std"]}


def _winner(tl, mode, vendor, version):
    """the class's table in force: the first, in index order, of the mode's std types and on at the row's release"""
    std = set(mode["std_types"])
    return next((t for t in tl if _stds(t) & std and table_on(t, vendor, version)), None)


def variants(tl, modes):
    """[(table | None = the class is not the stack's there, mode name | None, version condition | None)] in evaluation order:
    per mode, the release variants that are not the mode's commonest table, then the mode's commonest when it is not the
    default; last the default (the commonest table of every mode) with neither; [] = the class is in no mode"""
    pts, n, off = points(tl, modes)
    ranges = sorted({(lo, hi) for _, lo, hi in pts})
    cell = {}

    def put(mi, r, w, why):
        if (mi, r) in cell and cell[(mi, r)] is not w:
            raise Bad("class %d: in mode %s the OLT-G row's %s gives another table than the mode's OLTs (a release variant "
                      "of a mode reads the version alone)" % (tl[0]["class"], modes[mi]["name"], why))
        cell[(mi, r)] = w

    for v, lo, hi in pts:
        if v is NONE:
            continue   # (not identified: the row is blank, below)
        mi = mode_at(modes, v, _ver(lo, n, off))
        w = _winner(tl, modes[mi], v, _ver(lo, n, off))
        if mode_at(modes, v, _ver(hi, n, off)) != mi or _winner(tl, modes[mi], v, _ver(hi, n, off)) is not w:
            raise Bad("class %d: a region's ends disagree (the rules cut inside it)" % tl[0]["class"])
        put(mi, (lo, hi), w, "maker")
    for mi in range(len(modes)):
        for blank in BLANKS:
            bv = int.from_bytes(blank[off:off + n], "big") if n else 0
            r = next(x for x in ranges if x[0] <= bv <= x[1])
            put(mi, r, _winner(tl, modes[mi], NONE, blank), "blank release")
    if all(w is None for w in cell.values()):
        return []

    def key(w):
        return None if w is None else w["index"]

    def commonest(ws):
        counts = {}
        for w in ws:
            counts[key(w)] = counts.get(key(w), 0) + 1
        k = max(counts, key=lambda k: (counts[k], k is not None, -(k or 0)))
        return next(w for w in ws if key(w) == k)

    dflt = commonest([cell[c] for c in sorted(cell, key=lambda c: (c[0], c[1]))])
    out = []
    for mi, m in enumerate(modes):
        mine = [(r, cell[(mi, r)]) for r in ranges if (mi, r) in cell]
        if all(w is dflt for _, w in mine):
            continue
        md = commonest([w for _, w in mine])
        cur = None
        for (lo, hi), w in mine:
            if w is md:
                cur = None
                continue
            if cur and cur[0] is w:
                cur[2] = hi   # (an adjacent range of the same table, or one only a gap no OLT of the mode reaches between)
                continue
            cur = [w, lo, hi]
            out.append((m["name"], cur))
        if md is not dflt:
            out.append((m["name"], [md, None, None]))
    res = []
    for name, (w, lo, hi) in out:
        c = None
        if lo is not None and n and not (lo == 0 and hi == (1 << (8 * n)) - 1):
            c = {"olt_version": ["%0*x" % (2 * n, lo), "%0*x" % (2 * n, hi)]}
            if off:
                c["olt_version_at"] = off
        res.append((w, name, c))
    return res + [(dflt, None, None)]


# ------------------------------------------------------------------------------------------------------------- one entry
ACCESS_WORDS = {(True, False, False): "R", (True, True, False): "RW", (True, True, True): "RWS", (True, False, True): "RS",
                (False, True, False): "W", (False, False, False): "-", (False, True, True): "WS"}


PROPS = ("read", "write", "sbc")


def _unread(a):
    """the properties of attribute a its front end did not read: null (W1334 C3, W1410 — true / false are what it read)"""
    return [k for k in PROPS if k in a and a[k] is None]   # gen-mutant:null_as_false


def _held(a, t, defined_opts):
    """W1334 part M31 (W1434 §1.4): attribute a of table t is HELD UNSUPPORTED — its option is an integer the document does not
    define (read, not null), a Create's content carries it (sbc true) and the OLT creates the class: the compile keeps it in the
    entry and names it `unsupported`. Any other attribute outside the defined options is left out (no content carries it)"""
    o = a.get("option")
    return isinstance(o, int) and not isinstance(o, bool) and o not in defined_opts and a.get("sbc") is True and \
        t.get("created_by") == "olt"


def _access(a):
    """the OLT access word of an attribute: its read / write / set-by-create (W1342: the loader's ACCESS list — R RW RWS RS W - WS);
    a combination with no word is refused, and so is a property not read (entry() settles a null one first)"""
    if _unread(a):
        raise Bad("attribute %s (%s): %s not read — no access word is made of what was not read" % (
            a.get("n"), a.get("name"), " / ".join(_unread(a))))
    k = (bool(a.get("read", True)), bool(a["write"]), bool(a["sbc"]))
    if k not in ACCESS_WORDS:
        raise Bad("attribute %s (%s): read %s / write %s / set-by-create %s — no access word for that combination" % (
            a.get("n"), a.get("name"), k[0], k[1], k[2]))
    return ACCESS_WORDS[k]


def entry(t, mode, when, model, template, rep, defined_opts, whole=True, at=None):
    """the classes entry of table t in mode `mode` (None: every mode) and release `when` (None: every release; None returned: left
    out — rep says why); defined_opts = the document's `defined_options`; model = the module's classes in load_model()'s form
    (a planted one in the selftest): the restatement rules read the class's first layout, its defaults every layout; whole = the
    document's `attrs_whole` (expand() passes it; a direct caller reading a class record — the selftest's planted tables, the
    Lantiq front end's own check — leaves it true); at = the version the document's OMCC masks are evaluated at (version_at;
    None: none evaluated — a document without masks, or a caller laying out a record as written)"""
    cls = t["class"]
    # W1334 part M15 (W1416 ruling 5's one encoding, for `attrs`): the table's attribute list AS READ — a list (an EMPTY one:
    # the class shows the OLT no attribute), or null: its front end did not read them. Absent: refused (a forgotten member
    # cannot be told from one not read). null restates nothing of the attribute set: omcid's own stands (an entry without
    # attrs); a class omcid lacks has no layout to take — left out, said. An EMPTY list on a class the module keeps is refused:
    # the module is provisioned through it, and a table showing the OLT none of its attributes loses every service there
    if "attrs" not in t:
        raise Bad("class %d (%s): no `attrs` member in its table (a list as read — empty: the class has none —, or null: not "
                  "read)" % (cls, t.get("name")))
    set_read = t["attrs"] is not None
    if not set_read:   # gen-mutant:attrs_null
        if not model.get(cls):
            rep.append("class %d (%s): not compiled: its attributes were not read (omcid does not model the class, so no "
                       "layout stands for it)" % (cls, t["name"]))
            return None
        rep.append("class %d (%s): its attributes were not read — the module's own attribute set stands" % (cls, t["name"]))
        t = dict(t, attrs=[], defaults={})
    elif not isinstance(t["attrs"], list):
        raise Bad("class %d (%s): `attrs` %r is no list (a list as read, or null: not read)" % (cls, t["name"], t["attrs"]))
    elif not t["attrs"] and _keeps(cls):   # gen-mutant:attrs_empty_kept
        raise Bad("class %d (%s): its table lists NO attribute, and the module keeps this class (its own code makes or drives "
                  "it: the line is provisioned through it) — under this table the OLT would be shown none of its attributes "
                  "and every service through it would be lost. Write the attributes the firmware's table holds, or null where "
                  "the front end did not read them" % (cls, t["name"]))
    # W1334 part M28: the list AS THE ONT SHOWS IT at the version its model presents — an attribute whose OMCC mask excludes the
    # version's bit is taken out (absent, as the stock ONT answers it); the record's own list stays `named` (a list that is not
    # whole names it: stated absent, never not_read)
    named = {a["n"] for a in t["attrs"]}
    t, gone = at_version(t, at)
    # W1334 part M31 (W1434 §1.1-1.4): A CLASS'S RECORD IS ITS LAYOUT; ITS SUPPORT IS A SECOND STATEMENT. An attribute whose option
    # is an INTEGER outside the defined ones is one the stock ONT's record HOLDS and answers no Get or Set of (its document's
    # defined_src): where a Create's content carries it (sbc true) in a class the OLT creates it stays in the entry — its size,
    # its access word, its default — named `unsupported`; any other is left out as before (nothing of the OLT's reaches it and
    # no content carries it). An option NOT READ (null) is no negative: a restatement names the attribute not_read (the module's
    # own stands); a class of its own does not lay it out (below)
    held = {a["n"] for a in t["attrs"] if _held(a, t, defined_opts)}   # gen-mutant:held_unsupported
    unread_opt = sorted(a["n"] for a in t["attrs"] if a["option"] is None and a["n"] <= 16)   # gen-mutant:option_null
    defined = [a for a in t["attrs"] if a["option"] in defined_opts or a["n"] in held]
    # W1435 §3.3 (part M32 (1)): the report names EVERY attribute left out for a support word outside the defined ones — a held
    # one is named below (`unsupported`); one no Create's content carries (not set by create, or a class the ONU makes) here
    gone_opt = [a for a in t["attrs"] if a["n"] <= 16 and a["n"] not in held and a["option"] is not None and
                a["option"] not in defined_opts]
    if gone_opt:   # gen-mutant:left_out_said
        rep.append("class %d (%s): attribute(s) %s left out — support word(s) %s outside the stack's defined options, and no "
                   "Create's content carries %s (%s): the stock ONT answers no Get or Set of %s" % (
                       cls, t["name"], [a["n"] for a in gone_opt], sorted({a["option"] for a in gone_opt}),
                       "it" if len(gone_opt) == 1 else "them",
                       "a class the ONU makes" if t.get("created_by") != "olt" else "not set by create",
                       "it" if len(gone_opt) == 1 else "them"))
    if gone:
        why = "attribute(s) %s absent at OMCC version %d (bit %#x): their OMCC masks %s exclude it — the stock ONT answers " \
              "them as absent" % (", ".join(str(n) for n, _ in gone), at[0], at[1], ", ".join("%#x" % m for _, m in gone))
        rep.append("class %d (%s): %s" % (cls, t["name"], why))
    if any(a["n"] > 16 for a in defined):
        # an attribute mask has 16 bits: past them no OMCI message reaches one (libmib's own internal tables carry more)
        rep.append("class %d (%s): attributes %s past 16 — no OMCI mask reaches them, left out" % (
            cls, t["name"], [a["n"] for a in defined if a["n"] > 16]))
        defined = [a for a in defined if a["n"] <= 16]
    if any(a["size"] is not None and a["size"] < 1 for a in defined):
        # W1303: Nokia's placeholder table attributes (65284 / 65294 `dummy`, size 0) give no row size: no layout carries them
        rep.append("class %d (%s): attribute(s) %s of size 0 (no row size) — left out" % (
            cls, t["name"], [a["n"] for a in defined if a["size"] is not None and a["size"] < 1]))
        defined = [a for a in defined if a["size"] is None or a["size"] >= 1]
    pm = bool(t.get("pm"))   # W1303: the front end's rule (CIG: Get current data + attribute 1 IntEndTime; Nokia: its parser's list)
    e = {"class": cls, "name": t["name"]}
    if mode:
        e["mode"] = mode
    if when:
        e["when"] = when
    # W1334 C2: the table's actions word, on every entry (a restatement's too, as the access words): which requests the stock
    # ONT's class takes (omcid_dispatch.c, the policy slot absent_action). W1334 C4 (W1416): ALWAYS stated — an integer as
    # read, or null = not read, compiled null (the loader: no word, never judged); the class is kept either way. Absent:
    # refused (a forgotten member cannot be told from one not read)
    if "actions" not in t:
        raise Bad("class %d (%s): no `actions` member in its table (an integer as read, or null: not read)" % (cls, t["name"]))
    w = t["actions"]
    if w is not None and (not isinstance(w, int) or isinstance(w, bool) or not 0 <= w < 1 << 31):
        raise Bad("class %d (%s): `actions` %r is no word (an integer 0-0x7fffffff as read, or null: not read)" % (
            cls, t["name"], w))
    e["actions"] = w   # gen-mutant:actions_null
    # (part M4d: the module's class — every layout it registers. Part M4f, W1418 B4: a restatement is judged against EACH, in
    # order, and the entry NAMES the one it fits — `layout` n, 1-based, written only past the first (absent = the first): the
    # loader lays the entry on that layout and the module registers it while the entry is in force (omcid_layout_now), whatever
    # OMCC version an owner types. One that fits none is another class: the entry's own rule below. The restatement rules and
    # the defaults read the layout it names)
    lays = model.get(cls) or []
    clashes = [_clash(defined, lay) for lay in lays]
    fits = [i for i, c in enumerate(clashes) if not c]   # gen-mutant:layout_fits
    fit = fits[0] if fits else None   # gen-mutant:layout_first_only
    mod = lays[fit] if fit is not None else (lays[0] if lays else None)
    # W1324: an attribute whose wire size the front end could not read (`size` null — MitraStar's mosapp answers it, its
    # libmos.so carries no size for it): a restatement takes omcid's size (the attribute SET is the OEM's, its size compared
    # nowhere: no evidence of another layout); a class of its own needs every size — left out (reported)
    unsized = [a["n"] for a in defined if a["size"] is None]
    if unsized and mod is None:
        rep.append("class %d (%s): no wire size read for attribute(s) %s — a class of its own needs every size: left out" % (
            cls, t["name"], unsized))
        return None
    if unsized:
        known = [n for n in unsized if n in mod]
        if known:
            rep.append("class %d (%s): no wire size read for attribute(s) %s — omcid's sizes" % (cls, t["name"], known))
        defined = [dict(a, size=mod[a["n"]][0]) if a["size"] is None and a["n"] in mod else a for a in defined]
    replaces = False
    if mod is not None:
        if fit is None:
            if len(lays) > 1:
                why = "it fits none of omcid's %d layouts — attributes of another size: %s" % (len(lays), "; ".join(
                    "layout %d %s" % (i + 1, c) for i, c in enumerate(clashes)))
            else:
                why = "attribute %s differ in size" % clashes[0]
            if not template:
                rep.append("class %d (%s): another class than omcid's (%s) — left out: only a model that gives the class's "
                           "instances replaces omcid's" % (cls, t["name"], why))
                return None
            replaces = True
            e["replaces"] = True
        else:
            if len(fits) > 1:
                rep.append("class %d (%s): fits omcid's layouts %s — restates the first of them" % (
                    cls, t["name"], [i + 1 for i in fits]))
            if fit:   # gen-mutant:layout_first_named
                e["layout"] = fit + 1   # gen-mutant:layout_unnamed
            # W1342 (W1333 R1): an attribute omcid's class lacks is APPENDED by the loader (a derived class), with its own size
            # and access — but one whose wire size was not read, or a table (no row store to append it to), cannot be
            # carried: left out, said
            nosize = [a["n"] for a in defined if a["n"] not in mod and a["size"] is None]
            tables = [a["n"] for a in defined if a["n"] not in mod and a["size"] is not None and a["type"] == "table"]
            if nosize:
                rep.append("class %d (%s): no wire size read for attribute(s) %s omcid's class lacks — left out (nothing "
                           "to append)" % (cls, t["name"], nosize))
            if tables:
                rep.append("class %d (%s): table attribute(s) %s omcid's class lacks — left out (no row store to append "
                           "them to)" % (cls, t["name"], tables))
            defined = [a for a in defined if a["n"] not in nosize and a["n"] not in tables]
            # W1334 C3 (W1410): a property the front end did not read (null) of an attribute omcid's class lacks: no property
            # of omcid's to take — left out, said, as an unsized one
            noprop = [a["n"] for a in defined if a["n"] not in mod and _unread(a)]
            if noprop:
                rep.append("class %d (%s): read / write / set-by-create not read for attribute(s) %s omcid's class lacks — "
                           "left out (no property of omcid's to take)" % (cls, t["name"], noprop))
            defined = [a for a in defined if a["n"] not in noprop]
    own = mod is None or replaces
    if own and any(a["size"] is None for a in defined):
        rep.append("class %d (%s): replaces omcid's class, but no wire size was read for attribute(s) %s — left out" % (
            cls, t["name"], [a["n"] for a in defined if a["size"] is None]))
        return None
    # W1334 C3 (W1410): read / write / set-by-create are each true / false as the front end READ them, or null — not read. A
    # class of its own needs every one (its layout and the OLT's view are the OEM's alone): left out; a restatement takes
    # omcid's own property for a null one, exactly as it takes omcid's size for a null size (the OEM's attribute set stands)
    unread = [a["n"] for a in defined if _unread(a)]
    if own and unread:
        rep.append("class %d (%s): %s — but read / write / set-by-create not read for attribute(s) %s: left out" % (
            cls, t["name"], "another class than omcid's" if replaces else "a class of its own", unread))
        return None
    # W1334 part M31, W1435 §4 (a): an attribute whose support word (option) was NOT READ, in a class of its own — it is not laid
    # out (as an attribute outside the defined options, the compile before the part), said, and the class stays. THE ONE CASE
    # REFUSED, by name (part M32 (1)): such an attribute SET BY CREATE in a class the OLT creates — the OLT's Create carries its
    # bytes, and a layout without it cannot lay that content (no committed document holds one)
    if own and t.get("created_by") == "olt":
        sbc_unread = [a["n"] for a in t["attrs"] if a["option"] is None and a.get("sbc") is True and a["n"] <= 16]
        if sbc_unread:   # gen-mutant:sbc_unread_refused
            one = len(sbc_unread) == 1
            raise Bad("class %d (%s): %s the OLT creates, and the support word (option) of attribute(s) %s, set by create, was "
                      "not read — its Create's content carries %s, so no layout without %s can lay it. Read the option (an "
                      "integer as the firmware's record holds it)" % (
                          cls, t["name"], "another class than omcid's" if replaces else "a class of its own", sbc_unread,
                          "it" if one else "them", "it" if one else "them"))
    if own and unread_opt:
        rep.append("class %d (%s): %s — the support word (option) of attribute(s) %s was not read: not laid out" % (
            cls, t["name"], "another class than omcid's" if replaces else "a class of its own", unread_opt))
    if unread:
        rep.append("class %d (%s): read / write / set-by-create not read for attribute(s) %s — omcid's" % (
            cls, t["name"], unread))
        defined = [dict(a, **{k: mod[a["n"]][2][PROPS.index(k)] for k in _unread(a)}) for a in defined]
    attrs = []
    for a in defined:
        x = {"n": a["n"], "name": a["name"], "size": a["size"]}
        # W1342 (TASKS #782): every attribute carries the OEM's OLT access — a class of its own lays itself out with it, a
        # restatement shows it to the OLT through omcid's one accessor (omcid's class keeps what it drives)
        x["access"] = _access(a)
        if a["type"] == "table":
            x["table"] = True
        attrs.append(x)
    # W1334 part M31: the attributes the record HOLDS unsupported, of those the entry lists (a filter above may have left one out)
    uns = [a["n"] for a in defined if a["n"] in held]
    if own and sum(a["size"] for a in defined) > ME_DATA_MAX:
        # W1303: omcid's ME holds OMCID_ME_DATA_MAX bytes of attributes (src/omcid/omcid.h); the loader refuses a larger layout
        rep.append("class %d (%s): %d bytes of attributes, omcid's ME holds %d — left out" % (
            cls, t["name"], sum(a["size"] for a in defined), ME_DATA_MAX))
        return None
    if not set_read:
        return e   # (no attrs: the module's attribute set, access and defaults stand — the loader's entry of a modelled class)
    e["attrs"] = attrs
    if uns:
        e["unsupported"] = uns   # gen-mutant:unsupported_named
        rep.append("class %d (%s): attribute(s) %s held unsupported (set by create, outside the stack's defined options) — a "
                   "Create's content carries them, no Get, Set or upload reaches them" % (cls, t["name"], uns))
    if gone:
        e["omcc_src"] = why   # (W1334 part M28: the reason beside the result — a text, never in the image)
    # W1427 V1 (part M20): under a document whose lists are NOT whole (a handler walk) the list says what was read, never what
    # the class lacks — a restatement carries `not_read`: the attributes of the layout it fits (mod) that the table's list does
    # not name (an attribute the list names under an option the stack does not define IS stated: absent as under a record, or
    # held unsupported — part M31 —; one whose option is null was not read). The
    # loader leaves them out of `absent`: the module's own attribute stands. A class of its own is laid out from what was read
    # W1334 part M31 (W1434 §1.2): an attribute of omcid's class whose support word (option) was not read is not_read too, under
    # either document (an absence is never written as a negative); one omcid's class lacks has nothing of omcid's to stand
    if not whole and own:
        rep.append("class %d (%s): a class of its own laid out from what its front end saw the firmware act on (the "
                   "document's lists are not whole) — stored, not driven by the module" % (cls, t["name"]))
    elif not own:
        nr = sorted({n for n in mod if n not in named and not whole} |   # (part M28: one its mask takes out was read — stated absent)
                    {n for n in unread_opt if n in mod})
        if [n for n in unread_opt if n not in mod]:
            rep.append("class %d (%s): the support word (option) of attribute(s) %s omcid's class lacks was not read — left "
                       "out" % (cls, t["name"], [n for n in unread_opt if n not in mod]))
        if nr:
            e["not_read"] = nr   # gen-mutant:not_read_as_absent
            rep.append("class %d (%s): attribute(s) %s not read (%s) — omcid's own stand, none stated absent" % (
                cls, t["name"], nr, "the document's lists are not whole" if not whole else "their support word"))
    # W1303: an attribute the class HAS that its stack leaves out of the MIB upload (the front end's `upload`: false — Nokia's
    # latch routines, W1303 §6); a table attribute is never uploaded by omcid anyway, so only a scalar is named
    nu = [a["n"] for a in defined if a.get("upload") is False and a["type"] != "table" and a["n"] not in held]
    if nu:
        e["not_uploaded"] = nu
    if own:
        if t["created_by"] == "olt":
            e["creatable"] = True
        if pm and any(a["type"] == "table" for a in defined):
            rep.append("class %d (%s): a PM class with a table attribute — kept as a stored class (the PM group carries no "
                       "table)" % (cls, t["name"]))
        elif pm:
            # W1334 part M15 (c): THE LOADER'S PM RULE (src/omcid/omcid_library.c one_class): the module's PM history class
            # counts attribute 1 (the interval end time, 1 byte) and 2 (the threshold data id, 2 bytes), and the OLT creates
            # it — a table that breaks it is refused here, never by the daemon's load of the whole library
            sz = {a["n"]: a["size"] for a in defined}
            if sz.get(1) != 1 or sz.get(2) != 2 or not e.get("creatable"):   # gen-mutant:pm_rule
                raise Bad("class %d (%s): a PM class needs attribute 1 of 1 byte (the interval end time), attribute 2 of 2 bytes "
                          "(the threshold data id) and to be created by the OLT — its table has %s and is %s. The module's "
                          "loader refuses such a class with every model of the library: correct the table (null where its "
                          "attributes were not read)" % (
                              cls, t["name"], ", ".join("attribute %d of %s byte(s)" % (n, sz[n]) for n in sorted(sz)[:3])
                              or "no attribute", "created by the OLT" if e.get("creatable") else "created by the ONU"))
            e["pm"] = True
    e.update(entry_defaults(t, defined, rep, None if own else mod))   # gen-mutant:layout_defaults_named
    return e


def _clash(defined, lay):
    """W1334 part M4f: the attributes of `defined` (the OEM's, as entry() reads them) that make it another class than the module's
    layout `lay` ({n: (size, table, props)}): a common attribute of another wire size — a table on either side and a size not
    read compare nothing"""
    return [a["n"] for a in defined if a["n"] in lay and not lay[a["n"]][1] and a["type"] != "table" and
            a["size"] is not None and lay[a["n"]][0] != a["size"]]


def _not_held(a, lay):
    """why the module's class cannot hold attribute a's default (a listed attribute of the entry) — None: it can (W1334 part M4c,
    RULING 1): the module's class has it, as the same kind (never a table where the OEM states a value) and the same width, in
    the layout it registers while the entry is in force — part M4f: the one the restatement NAMES (`lay`). The width needs no
    test of its own here: a restatement's common attribute IS of its layout's width (another size is a clash: entry() makes
    the entry another class, or names another layout)"""
    m = lay.get(a["n"])
    if m is None:   # gen-mutant:held_absent
        return "the module's class does not have (an attribute the OEM's class appends)"
    if m[1]:   # gen-mutant:held_table
        return "the module's class holds as a table"
    return None


def entry_defaults(t, listed, rep, module=None):
    """W1334 §5.3 THE BINDING, "THE CLASS'S INITIAL IMAGE" (part M4a): the defaults of the class entry laid out from table t —
    the document's default of EVERY attribute the entry LISTS (`listed`: its attrs, each at the entry's size), a class omcid
    models included (a restatement) and a zero one included: the image the entry's instances start from. A DEFAULT'S WIDTH IS
    ITS ENTRY'S: one of another number of bytes than the entry's attribute, one at a table attribute (a row store holds no single
    value) or one that is not hex refuses the document (Bad: a broken document). A default at an attribute the entry does not
    list (not defined under the document's options, past 16, of no size, left out) is not the class's image: never compiled, said
    in rep.
    RULING 1 (part M4c): WHAT THE MODULE'S CLASS CANNOT HOLD IS LEFT OUT AND REPORTED — `module` = the module's layout a
    RESTATEMENT is laid on ({n: (size, table, …)}: part M4f — the one the entry names, which the module registers while the entry
    is in force; None = a class of its own or one that replaces omcid's: its own layout governs):
    a default is compiled only where that layout holds the attribute, as the same kind and width; any other (an attribute the
    OEM's class appends; one the module holds as a table; another width) is never compiled, said in rep — the document is not
    refused (the OEM's table is what it is; the module's layout differs).
    RULING 2 (part M4c): ALL-ZERO DEFAULTS ARE ONE MASK — -> {"defaults": [{n, hex}] of the defaults with a non-zero byte,
    "zero_defaults": the attribute mask (OMCI numbering: attribute n = 0x8000 >> (n - 1)) of those whose bytes are all zero},
    each member only where it has one. The source document states every default explicitly (its evidence); this is the form
    lib_dist.py compiles for the unit, the loader expands the mask into the same image (omcid_library.c one_class)"""
    dl, zero, have, by = [], 0, t.get("defaults") or {}, {a["n"]: a for a in listed}
    for k in sorted(have, key=lambda k: int(k) if str(k).isdigit() else -1):
        h = have[k]
        a = by.get(int(k)) if str(k).isdigit() else None
        if a is None:
            rep.append("class %d (%s): a default at attribute %s, which the class entry does not list — not compiled" % (
                t["class"], t["name"], k))
            continue
        if a["type"] == "table":
            raise Bad("class %d (%s) attribute %s: a default at a table attribute (no single value to lay)" % (
                t["class"], t["name"], k))
        if not isinstance(h, str) or len(h) != 2 * a["size"] or any(c not in "0123456789abcdefABCDEF" for c in h):
            raise Bad("class %d (%s) attribute %s: default %r is not %d byte(s) of hex (the entry's size)" % (
                t["class"], t["name"], k, h, a["size"]))
        why = _not_held(a, module) if module is not None else None   # gen-mutant:def_held
        if why:
            rep.append("class %d (%s): a default at attribute %s, which %s — not compiled" % (t["class"], t["name"], k, why))
            continue
        if h.strip("0"):   # gen-mutant:def_zero
            dl.append({"n": a["n"], "hex": h})
        else:
            zero |= 0x8000 >> (a["n"] - 1)   # gen-mutant:def_zero_bit
    out = {}
    if dl:
        out["defaults"] = dl
    if zero:
        out["zero_defaults"] = zero
    return out


MODE_ATOMS = ("olt_identified", "olt_vendor", "olt_vendor_not", "olt_version", "olt_version_at")
NAME_CHARS = "abcdefghijklmnopqrstuvwxyz0123456789_"


def check_modes(modes, what, std=True, least=1):
    """W1344: a `modes` list — `least`-8 modes, each NAMED (a-z, 0-9, _; at most 16, distinct), every one but the last with a
    `when` of the mode atoms (MODE_ATOMS), the last unconditional; std = each states its `std_types` (a table document's: the
    OEM's OLT-to-table rule) — a model's or an engine's state the name and the condition alone. Bad otherwise"""
    keys = {"name", "when", "std_types", "src"} if std else {"name", "when", "src"}
    ok = isinstance(modes, list) and least <= len(modes) <= 8 and all(
        isinstance(m, dict) and not set(m) - keys and (not std or isinstance(m.get("std_types"), list)) and
        isinstance(m.get("name"), str) and 0 < len(m["name"]) <= 16 and all(c in NAME_CHARS for c in m["name"]) and
        ("when" not in m or (isinstance(m["when"], dict) and m["when"] and not set(m["when"]) - set(MODE_ATOMS)))
        for m in modes)
    if not ok or any("when" not in m for m in modes[:-1]) or "when" in modes[-1] or len({m["name"] for m in modes}) != len(modes):
        raise Bad("%s: modes [{\"name\", \"when\": {%s}%s}, ..., {\"name\"%s}] expected: %d-8 modes, each named (a-z, 0-9, _; at "
                  "most 16, distinct), the last unconditional" % (what, " / ".join(MODE_ATOMS), ", \"std_types\"" if std else "",
                                                                     ", \"std_types\"" if std else "", least))
    return modes


def modes_of(doc, name):
    """the document's `modes` — which table std types its stack answers for which OLT (the OEM firmware's own rule, written by
    its front end: CIG's CUSTOMER modes, Nokia's descriptor table per OLT maker / type), each NAMED (W1344: a class entry, a
    MIB text section and the status name it), first `when` that holds on the kept OLT, the last unconditional"""
    return check_modes(doc.get("modes"), "oem_tables/%s.json" % name)


def compiled_modes(name, pr=HERE):
    """W1344: the modes of table document `name` as the library holds them ([{name, when}]: a stack's or a device's `modes`); None
    = one mode (the OLT does not choose: nothing depends on it)"""
    modes = modes_of(load_tables(name, pr), name)
    if len(modes) < 2:
        return None
    return [{k: m[k] for k in ("name", "when") if k in m} for m in modes]


def record_layout(tl, defined_opts, whole=True, at=None):
    """W1334 §5.3 (part M2): THE LAYOUT OF A CLASS'S RECORD — its first table in index order, laid out as a class of its own
    (every attribute it defines, its own size and access; omcid's class not consulted): what a class a row states carries in a
    mode no table of which holds it (the class registered FOR THE MIB ALONE) — (part M4a) with that record's defaults, the
    image its instances start from, by entry_defaults' rule. -> {attrs, defaults / zero_defaults where it has them}. Bad where
    the record cannot be laid out"""
    rep = []
    e = entry(tl[0], None, None, {}, True, rep, defined_opts, whole, at)
    if e is None:
        raise Bad("class %d (%s): a row states it and its record cannot be laid out for the MIB alone — %s" % (
            tl[0]["class"], tl[0]["name"], "; ".join(rep) or "no attributes"))
    return {k: e[k] for k in ("attrs", "unsupported", "defaults", "zero_defaults") if k in e}


def _keeps(c):
    """the module keeps class c — THE ONE PREDICATE, mib_rows.keeps (W1334 part M15): engine-owned, module-made, a handler
    group's"""
    import mib_rows   # (this directory: the module's own, as lib_dist reads it)
    return mib_rows.keeps(c)


def restated(tl, model, defined_opts, rep, whole=True, at=None):
    """W1334 §5.3 (part M15, W1422 P3): what a known-false entry of a class THE MODULE KEEPS carries where a model's rows state
    the class — the RESTATEMENT of its first record (entry(), as in a mode whose table holds it: the OEM's attribute set and
    access words at the module's sizes, its defaults at the module's widths; never a layout of its own), so a row's instance in
    a mode whose tables lack the class starts from the table's defaults as in every other mode. A record that does not restate
    the module's class (another layout) carries nothing: the known-false entry stays bare, said. Under a document whose lists
    are not whole (W1427 V1, part M20) it carries its `not_read` too. -> {attrs, not_read, defaults / zero_defaults, layout where
    they are}"""
    r = entry(tl[0], None, None, model, False, rep, defined_opts, whole, at)
    if r is None:
        rep.append("class %d (%s): the module keeps it, and its record does not restate the module's class — the entry where no "
                   "table of a mode holds it carries no attribute" % (tl[0]["class"], tl[0]["name"]))
        return {}
    left = sorted(set(r) - {"class", "name", "actions", "attrs", "not_read", "unsupported", "defaults", "zero_defaults",
                            "layout"})
    if left:
        rep.append("class %d (%s): %s of its record not carried where no table of a mode holds it (the class is not the "
                   "stack's there)" % (tl[0]["class"], tl[0]["name"], ", ".join(left)))
    return {k: r[k] for k in ("attrs", "not_read", "unsupported", "defaults", "zero_defaults", "layout") if k in r}   # gen-mutant:restated_not_read


def expand(ref, pr=HERE, model=None, template=True, alone=frozenset(), omcc=None):
    """(known_classes, [classes entries], report lines) of a device's `oem_tables` reference {file}: the table document, its
    `modes` included (W1303: the OLT-to-table rule is the OEM's firmware's, never the device's). template: the classes whose
    instances the model GIVES (W1334 §5.3 "A ROW OF A CLASS OMCID HOLDS UNDER THE SAME NUMBER WITH ANOTHER LAYOUT", part M2) —
    True = every class (a model with a MIB text: a template device, as built), else a set of class ids (the classes a row model
    states; empty: none). The OEM's class of another layout than omcid's REPLACES omcid's (`replaces`) only for such a class.
    alone: the classes the model's ROWS give instances of — in each `known` false entry (a mode no table of which holds it) and,
    where no mode's table holds it at all, in one `known` false entry of every mode, each carries its record: as the class's
    own layout (record_layout) — the class registered there FOR THE MIB ALONE —, or, a class THE MODULE KEEPS (mib_rows.keeps,
    part M15), as the restatement of the module's class (restated: never a layout of its own). Any other `known` false entry
    stays bare (a text model's entries do not move). omcc: the OMCC version the model states its ONT presents (its cell 257.2;
    None: none) — the document's OMCC masks are evaluated at it (W1334 part M28, version_at: a masked document refuses None)"""
    if not isinstance(ref, dict) or set(ref) - {"file", "src"} or not isinstance(ref.get("file"), str):
        raise Bad("oem_tables: {\"file\": \"<image>\"} expected (the OLT-to-table modes are the table document's)")
    doc = load_tables(ref["file"], pr)
    model = load_model() if model is None else model   # (a planted one: the selftest)
    modes = modes_of(doc, ref["file"])
    by = {}
    for t in sorted(doc["tables"], key=lambda t: (t["index"], t["class"])):
        by.setdefault(t["class"], []).append(t)
    rep, out, known = [], [], []
    defined = set(doc["defined_options"])
    whole = doc["attrs_whole"]   # (W1427 V1, part M20: load_tables refuses a document that does not state it)
    at = version_at(doc, ref["file"], omcc)   # (W1334 part M28: its OMCC masks at the version the model states)
    for cls in sorted(by):
        vs = variants(by[cls], modes)
        if vs:
            known.append(cls)
        tpl = template is True or cls in template
        alone_c = cls in alone
        if not vs and alone_c:
            vs = [(None, None, None)]   # (a class a row states that no mode's table holds: the MIB alone in every mode)
        for t, mode, when in vs:
            if t is None:
                # the class is not the stack's in this mode / release (its mode has no table of it): an unknown class there
                e = {"class": cls, "known": False}
                if mode:
                    e["mode"] = mode
                if when:
                    e["when"] = when
                if alone_c and _keeps(cls):
                    e.update(restated(by[cls], model, defined, rep, whole, at))   # gen-mutant:alone_kept_restated
                elif alone_c:
                    e.update(record_layout(by[cls], defined, whole, at))
            else:
                e = entry(t, mode, when, model, tpl, rep, defined, whole, at)
            if e is not None:
                out.append(e)
    return known, out, rep


# ------------------------------------------------------------------------------------------------------------- selftest
def selftest():
    bad = 0

    def tb(i, cls, sizes, on_when=None, std=11, by="olt", opt=17):
        t = {"index": i, "class": cls, "name": "T%x" % i, "std": std, "created_by": by, "actions": 0,
             "attrs": [{"n": k + 1, "name": "a%d" % (k + 1), "type": "u8", "size": s, "read": True, "write": False,
                        "sbc": False, "option": opt, "avc": False} for k, s in enumerate(sizes)]}
        if on_when is not None:
            t["on_when"] = on_when
        return t

    def expect(why, got, want):
        nonlocal bad
        ok = got == want
        bad += not ok
        print("  %-4s %s%s" % ("PASS" if ok else "FAIL", why, "" if ok else ": got %r want %r" % (got, want)))

    CIG_OPTS = {1, 0x11}
    # W1344: CIG's two modes (MecMgr's customer: cig on an identified non-ALCL OLT, alu otherwise), each named
    CIG = [{"name": "cig", "when": {"olt_identified": True, "olt_vendor_not": "ALCL"}, "std_types": [0, 1, 2]},
           {"name": "alu", "std_types": [0, 1, 11]}]
    v0406 = [[{"olt_vendor": "ALCL", "olt_version": ["0406", "0406"]}]]
    not0406 = [[{"olt_vendor_not": "ALCL"}], [{"olt_vendor": "ALCL", "olt_version": ["0000", "0405"]}],
               [{"olt_vendor": "ALCL", "olt_version": ["0407", "ffff"]}]]
    a, b = tb(0x6d, 9, [4]), tb(0x6e, 9, [5])
    a["on_when"], b["on_when"] = v0406, not0406
    v = variants([a, b], CIG)
    expect("two complementary tables: the 0406 one in mode alu at that release (a version range, no vendor), the other the "
           "alu mode's; no table in mode cig: the default",
           [(t and t["index"], m, w) for t, m, w in v],
           [(0x6d, "alu", {"olt_version": ["0406", "0406"]}), (0x6e, "alu", None), (None, None, None)])
    c = tb(0x83, 8, [1], [[{"olt_vendor_not": "ALCL"}], [{"olt_vendor": "ALCL", "olt_version": ["0000", "0407"]}],
                          [{"olt_vendor": "ALCL", "olt_version": ["0480", "04ff"]}],
                          [{"olt_vendor": "ALCL", "olt_version": ["0500", "ffff"]}]])
    d = tb(0xa2, 8, [2], [[{"olt_vendor_not": "ALCL"}], [{"olt_vendor": "ALCL", "olt_version": ["0408", "047f"]}]],
           by="onu")
    v = variants([c, d], CIG)
    expect("65308's rule: the EFM table on ALCL 4.8-4.127 (mode alu, that release), the HPNA one elsewhere in it",
           [(t and t["index"], m, w) for t, m, w in v],
           [(0xa2, "alu", {"olt_version": ["0408", "047f"]}), (0x83, "alu", None), (None, None, None)])
    try:
        variants([a, b], [{"name": "one", "std_types": [0, 1, 11]}])
        got = "expanded"
    except Bad:
        got = "refused"
    expect("one mode for every OLT while the release rule names the maker (ALCL 04 06 vs any other at 04 06): refused — a "
           "class entry never names a vendor", got, "refused")
    e = tb(0x90, 65300, [1])
    expect("an ALU-only class: the stack's but in mode cig (no table of it there)",
           [(t and t["index"], m, w) for t, m, w in variants([e], CIG)], [(None, "cig", None), (0x90, None, None)])
    e = tb(0x20, 350, [1], std=2)
    expect("a std-2-only class: the stack's in mode cig alone",
           [(t and t["index"], m, w) for t, m, w in variants([e], CIG)], [(None, "alu", None), (0x20, None, None)])
    expect("a std-13 table: the stack's in no mode", variants([tb(0x21, 81, [1], std=13)], CIG), [])
    for bad_modes, why in (([{"std_types": [0]}], "a mode without a name"),
                           ([{"name": "a", "when": {"olt_vendor": "ALCL"}, "std_types": [0]}, {"name": "a", "std_types": [0]}],
                            "two modes of one name"),
                           ([{"name": "a", "std_types": [0]}, {"name": "b", "std_types": [0]}], "an unconditional mode first"),
                           ([{"name": "a", "when": {"olt_mode": 1}, "std_types": [0]}, {"name": "b", "std_types": [0]}],
                            "an atom that is not the language's")):
        try:
            modes_of({"modes": bad_modes}, "planted")
            got = "taken"
        except Bad:
            got = "refused"
        expect("modes: %s is refused" % why, got, "refused")
    # (load_model's form: per class its layouts, each {n: (size, table, omcid's read / write / set-by-create)})
    model = {256: [{1: (4, False, (True, True, True)), 2: (14, False, (True, False, False)), 13: (2, False, (True, True, False))}],
             250: [{1: (30, False, (True, True, True))}]}
    rep = []
    e = entry(tb(1, 256, [4, 14, 1]), None, None, model, True, rep, CIG_OPTS)
    # W1342 (W1333 R1): what omcid's class lacks is written for the loader to APPEND (a derived class) — its own size and access
    expect("a restatement keeps the sizes and writes what omcid lacks for the loader to append (no 'not carried' line)",
           ([(x["n"], x["size"]) for x in e["attrs"]], any("not carried" in r for r in rep)), ([(1, 4), (2, 14), (3, 1)], False))
    # W1342 (TASKS #782): every attribute carries the OEM's access word, a restatement's too — exactly the six combinations
    ta = tb(1, 256, [4, 14])
    ta["attrs"][0].update(write=True, sbc=True)
    ta["attrs"][1].update(read=False, write=True)
    expect("a restatement carries each attribute's access word (RWS, W)", [x.get("access") for x in entry(
        ta, None, None, model, False, [], CIG_OPTS)["attrs"]], ["RWS", "W"])
    ta = tb(2, 65001, [1, 1])
    ta["attrs"][1].update(read=False)
    expect("a class of its own: no OLT access at all is '-'", [x["access"] for x in entry(ta, None, None, model, True, [],
                                                                                          CIG_OPTS)["attrs"]], ["R", "-"])
    ta = tb(3, 65002, [1])
    ta["attrs"][0].update(read=False, sbc=True)
    try:
        entry(ta, None, None, model, True, [], CIG_OPTS)
        got = "expanded"
    except Bad:
        got = "refused"
    expect("a combination with no access word (set by create, not readable): refused", got, "refused")
    # W1334 C2 (W1408): write-only + set by create is WS — written at the Create and by a Set, never read (the F6600P's ME 94.5)
    ta = tb(3, 65002, [1, 1])
    ta["attrs"][1].update(read=False, write=True, sbc=True)
    expect("write + set by create, not read: WS", [x["access"] for x in entry(ta, None, None, model, True, [], CIG_OPTS)["attrs"]],
           ["R", "WS"])
    # W1334 C2: every entry carries its table's actions word — a class of its own and a restatement alike. W1334 C4 (W1416):
    # null = not read is compiled null on both, the class KEPT; an absent member and a value that is no word are refused.
    # THE SAME CASES under two mutants of this module (null compiled as 0; null dropped from the entry) must fail
    def action_cases(ent):
        def one(t, own):
            try:
                e = ent(t, None, None, model, own, [], CIG_OPTS)
            except Exception as x:   # (the mutant's own Bad class is another class)
                if type(x).__name__ != "Bad":
                    raise
                return "refused"
            return "left out" if e is None else ("actions" in e, e.get("actions"))
        out = []
        ta, tr = tb(5, 65003, [1]), tb(6, 256, [4, 14])
        ta["actions"], tr["actions"] = 0x1a8, 0x180
        out.append(("the table's actions word on every entry: a class of its own and a restatement",
                    [one(ta, True), one(tr, False)], [(True, 0x1a8), (True, 0x180)]))
        ta["actions"], tr["actions"] = 0, 0
        out.append(("a word of 0 (a class that takes no action) is a word: compiled 0", [one(ta, True), one(tr, False)],
                    [(True, 0), (True, 0)]))
        ta["actions"], tr["actions"] = None, None
        out.append(("C4: a word not read (null) is compiled null on a class of its own and on a restatement — the class "
                    "KEPT, never 0", [one(ta, True), one(tr, False)], [(True, None), (True, None)]))
        for v, why in ((True, "true"), ("392", "a string"), (-1, "a negative"), (1 << 31, "past 31 bits"), (3.0, "a float")):
            ta["actions"] = v
            out.append(("an actions value that is no word (%s): refused" % why, one(ta, True), "refused"))
        del ta["actions"], tr["actions"]
        out.append(("C4: a table WITHOUT the member: refused, a class of its own and a restatement alike (absent is never "
                    "'not read')", [one(ta, True), one(tr, False)], ["refused", "refused"]))
        return out

    for why, got, want in action_cases(entry):
        expect(why, got, want)
    asrc = open(os.path.abspath(__file__), encoding="utf-8").read()
    aneedle = 'e["actions"] = w   # gen-mutant:' + "actions_null"   # (split: found once)
    if asrc.count(aneedle) != 1:
        expect("the actions mutants' needle is in this file once", asrc.count(aneedle), 1)
    else:
        for mname, repl in (("null compiled as 0", 'e["actions"] = 0 if w is None else w'),
                            ("null dropped from the entry", 'e.update({} if w is None else {"actions": w})')):
            ns = {"__name__": "gen_oem_classes_mutant", "__file__": os.path.abspath(__file__)}
            exec(compile(asrc.replace(aneedle, repl), "gen_oem_classes_mutant", "exec"), ns)
            caught = [why for why, got, want in action_cases(ns["entry"]) if got != want]
            expect("mutant '%s' fails the actions cases (%d of them)" % (mname, len(caught)), bool(caught), True)
    tt = tb(4, 256, [4, 14, 2])
    tt["attrs"][2]["type"] = "table"
    rep4 = []
    expect("a TABLE attribute omcid's class lacks is left out (no row store to append it to), and said",
           ([x["n"] for x in entry(tt, None, None, model, False, rep4, CIG_OPTS)["attrs"]], any("table attribute" in r for r in rep4)),
           ([1, 2], True))
    # W1334 §5.3 THE BINDING, part M4a: the defaults reach the entry for EVERY class — a restatement, a zero one — each exactly
    # the entry's size; one at an attribute the entry does not list never. Part M4c: RULING 1 — a restatement's default the
    # module's registered class cannot hold (an attribute the OEM's class appends; one it holds as a table) is left out and said,
    # the document NOT refused — judged on the layout the restatement names (part M4f); RULING 2 — the all-zero ones are one mask
    # (zero_defaults, OMCI numbering).
    # THE SAME CASES under copies of this module, each rule undone (below), must fail
    def def_cases(ent):
        def run(t, tpl=True, mdl=None):
            r = []
            try:
                e = ent(t, None, None, model if mdl is None else mdl, tpl, r, CIG_OPTS)
            except Exception as x:   # (a mutant's own Bad class is another class)
                if type(x).__name__ != "Bad":
                    raise
                return "refused", r
            return (None if e is None else {k: e[k] for k in ("defaults", "zero_defaults") if k in e}), r
        out = []
        t = tb(1, 256, [4, 14, 1])
        t["defaults"] = {"1": "53434f4d", "2": "00" * 14, "3": "00"}
        (g1, r1), (g2, _) = run(t), run(t, tpl=False)
        out.append(("M4a/M4c: a restatement carries its defaults at omcid's attributes — 1 explicit, the zero 2 in the mask "
                    "(0x4000) — for a template device and another alike", [g1, g2],
                    [{"defaults": [{"n": 1, "hex": "53434f4d"}], "zero_defaults": 0x4000}] * 2))
        out.append(("M4c ruling 1: the zero default at attribute 3, which omcid's class does not have (the OEM's class appends "
                    "it), is left out and said", sum("attribute 3, which the module's class does not have" in x and
                                                     "not compiled" in x for x in r1), 1))
        t2 = tb(2, 65000, [4, 1, 2])
        t2["defaults"] = {"1": "00000001", "2": "00", "3": "0000"}
        out.append(("M4c ruling 2: a class of its own keeps its defaults — the non-zero one as hex, the two zero ones as ONE "
                    "mask (attributes 2, 3: 0x6000)", run(t2, tpl=False)[0],
                    {"defaults": [{"n": 1, "hex": "00000001"}], "zero_defaults": 0x6000}))
        t3 = tb(3, 65001, [1, 2])
        t3["defaults"] = {"1": "00", "2": "0000"}
        out.append(("M4c ruling 2: only zero defaults — the mask alone, no `defaults` member", run(t3)[0],
                    {"zero_defaults": 0xc000}))
        # RULING 1 on planted module classes (load_model's form: layouts of size, table, read / write / set-by-create)
        mdl = dict(model)
        mdl[158] = [{1: (1, False, (True, False, False)), 2: (25, False, (False, True, False)), 3: (1, True, (True, False, False))}]
        t4 = tb(4, 158, [1, 25, 32])
        t4["attrs"][2]["type"] = "string"
        t4["defaults"] = {"1": "02", "3": "00" * 32}
        g4, r4 = run(t4, mdl=mdl)
        out.append(("M4c ruling 1: a STRING default where the module's class holds a TABLE (the CIG's 158.3): left out and said; "
                    "the restatement's other default compiled", (g4, sum("attribute 3, which the module's class holds as a "
                                                                         "table" in x for x in r4)),
                    ({"defaults": [{"n": 1, "hex": "02"}]}, 1)))
        t4["defaults"] = {"3": "00"}
        out.append(("M4c: a default that is not ITS OWN entry's size (1 byte at the OEM's 32) stays a refusal — a broken "
                    "document, whatever the module holds", run(t4, mdl=mdl)[0], "refused"))
        mdl[264] = [{1: (2, False, (True, True, False)), 2: (1, False, (True, True, False)), 3: (1, False, (True, False, False)),
                     4: (2, False, (True, True, False))}]
        t5 = tb(5, 264, [2, 1, 1, 2, 2])
        t5["defaults"] = {"4": "0001", "5": "0000"}
        g5, r5 = run(t5, mdl=mdl)
        out.append(("M4c ruling 1: a default at an attribute the OEM's restatement APPENDS (the Sercomm's 264.5): left out and "
                    "said", (g5, sum("attribute 5, which the module's class does not have" in x for x in r5)),
                    ({"defaults": [{"n": 4, "hex": "0001"}]}, 1)))
        t6 = tb(6, 336, [1, 1, 4, 1, 2])
        t6["defaults"] = {"1": "01", "3": "000000ff", "5": "0002"}
        two = [{1: (1, False), 2: (1, False), 3: (2, False)}, {1: (1, False), 2: (1, False), 3: (4, False), 4: (1, False)}]
        mdl[336] = [{n: (s, tb_, (True, False, False)) for n, (s, tb_) in lay.items()} for lay in two]
        g6, r6 = run(t6, mdl=mdl)
        out.append(("M4c ruling 1, part M4f: a restatement's defaults are judged on the layout it NAMES (planted two layouts; "
                    "the OEM's 3 of 4 bytes fits the second only): 3 compiled at its 4 bytes — the first layout's 2 bytes not "
                    "consulted —, 5 (an attribute the restatement appends to the second) left out and said",
                    (g6, sum("attribute 5, which the module's class does not have" in x for x in r6)),
                    ({"defaults": [{"n": 1, "hex": "01"}, {"n": 3, "hex": "000000ff"}]}, 1)))
        t7 = tb(7, 65002, [1, 32])
        t7["attrs"][1]["type"] = "string"
        t7["defaults"] = {"2": "00" * 31 + "20"}
        out.append(("M4c: a class of its own (no module class of that number) is governed by its own layout — its string "
                    "default compiled", run(t7, mdl=mdl)[0], {"defaults": [{"n": 2, "hex": "00" * 31 + "20"}]}))
        rep7 = []
        t = tb(3, 65001, [1, 2, 1])
        t["attrs"][1]["option"] = 255
        t["defaults"] = {"1": "07", "2": "0102", "3": "00", "17": "01"}
        t["attrs"].append({"n": 17, "name": "a17", "type": "u8", "size": 1, "read": True, "write": False, "sbc": False,
                           "option": 17, "avc": False})
        g, rep7 = run(t)
        out.append(("M4a: a default at an attribute the entry does not list (not defined: option 255; past 16) is never "
                    "compiled, and said", (g, sum("does not list" in r for r in rep7)),
                    ({"defaults": [{"n": 1, "hex": "07"}], "zero_defaults": 0x2000}, 2)))
        t = tb(4, 65002, [1, 8, 2])
        t["attrs"][1]["type"] = "table"
        t["defaults"] = {"3": "0a0b"}
        out.append(("M4a: a default AFTER a table attribute is the class's (laid by attribute, not by line position)", run(t)[0],
                    {"defaults": [{"n": 3, "hex": "0a0b"}]}))
        for d, why in (({"1": "0102"}, "a default of 2 bytes at an attribute of 1"),
                       ({"2": "0000000000000000"}, "a default at a table attribute"),
                       ({"1": "zz"}, "a default that is not hex"),
                       ({"3": "01"}, "a default narrower than its attribute (1 byte at 2)")):
            t = tb(5, 65003, [1, 8, 2])
            t["attrs"][1]["type"] = "table"
            t["defaults"] = d
            out.append(("M4a: %s refuses the document (a default's width is its entry's)" % why, run(t)[0], "refused"))
        # M1a's two cases on real decodes: a default whose width is not the module's — AOCK67's 256.13, libmib's option 255 (an
        # attribute the class does not present: never compiled, above) — and an attribute whose size the front end did not
        # read, where the restatement takes omcid's: the entry's size is then omcid's and a default of another width refuses
        t = tb(6, 256, [4, None])
        t["defaults"] = {"2": "00"}
        got = run(t)[0]
        t["defaults"] = {"2": "00" * 13 + "01"}
        out.append(("M4a: an unsized attribute of a restatement takes omcid's size, and its default must be of that width (1 "
                    "byte at omcid's 14: refused; 14: compiled)", (got, run(t)[0]),
                    ("refused", {"defaults": [{"n": 2, "hex": "00" * 13 + "01"}]})))
        return out

    for why, got, want in def_cases(entry):
        expect(why, got, want)

    # PART M4d — ONE VIEW of the module's class (load_model, through lib_dist.omcid_model: gen_model.py's two inputs). A case on
    # the REAL module's classes for every attribute where stock2's model alone and the registered class differ (the four
    # appended, ME 336's second layout) — and THE OLD READER BACK (stock2's model alone, one layout) must fail every one
    def reader_cases(lm, ent):
        real = lm()

        def got(t, tpl=False):
            r = []
            try:
                return ent(t, None, None, real, tpl, r, CIG_OPTS), r
            except Exception as x:   # (a mutant's own Bad class is another class)
                if type(x).__name__ != "Bad":
                    raise
                return "refused", r
        out = [("M4d: the module's class holds the appended attributes as gen_model.py's inputs give them (268.10 1 byte RWS; "
                "310.7 a table of 22-byte rows, RW; 341.7 4 bytes R; 347.15 2 bytes RW) and ME 336 two layouts (attribute 7: "
                "2 / 4 bytes)",
                ([real.get(c, [{}])[0].get(n) for c, n in ((268, 10), (310, 7), (341, 7), (347, 15))],
                 [lay.get(7, (None,))[0] for lay in real.get(336, [])]),
                ([(1, False, (True, True, True)), (22, True, (True, True, False)), (4, False, (True, False, False)),
                  (2, False, (True, True, False))], [2, 4]))]
        t = tb(1, 310, [1, 2, 2, 4, 1, 20, 22])
        for a in t["attrs"][5:]:
            a.update(type="table", write=True)
        e, r = got(t)
        out.append(("M4d 310.7: a restatement listing the allowed preview groups table keeps it (a table the module registers: "
                    "the loader presents it), nothing of class 310 left out",
                    (e != "refused" and e and [(x["n"], x.get("table", False), x["access"]) for x in e["attrs"]][5:],
                     any("class 310" in x for x in r)), ([(6, True, "RW"), (7, True, "RW")], False)))
        e, r = got(tb(2, 268, [2, 2, 1, 2, 2, 1, 2, 1, 2, None]))
        out.append(("M4d 268.10: an unsized encryption key ring takes the module's size (1 byte), never left out",
                    e != "refused" and e and [(x["n"], x["size"]) for x in e["attrs"]][9:], [(10, 1)]))
        t = tb(3, 341, [1, 2, 4, 4, 8, 8, 4])
        t["attrs"][6]["read"] = None
        e, r = got(t)
        out.append(("M4d 341.7: a read property not read takes the module's (R), never left out",
                    e != "refused" and e and [(x["n"], x["access"]) for x in e["attrs"]][6:], [(7, "R")]))
        t = tb(4, 347, [1, 6, 25, 16, 16, 16, 16, 16, 24, 16, 16, 25, 17, 26, 4])
        for i in (8, 9, 10, 13):
            t["attrs"][i]["type"] = "table"
        e, r = got(t, tpl=True)
        out.append(("M4d 347.15: 4 bytes where the module holds 2 is another class under that number (it replaces the module's "
                    "on a template device), never a 4-byte attribute appended to it (the loader refuses that)",
                    e != "refused" and e and e.get("replaces"), True))
        t = tb(5, 336, [1, 1, 2, 2, 4, 4, 4, 2, 8, 1, 1, 4])
        t["defaults"] = {"1": "04", "7": "00000001"}
        e, r = got(t)
        out.append(("M4d, part M4f 336: G.988's later form (12 attributes, 34 bytes) restates the module's SECOND layout — "
                    "`layout` 2, no replaces — and its 4-byte default at attribute 7 is compiled (the layout it names holds 4)",
                    e != "refused" and e and ("replaces" in e, e.get("layout"), e.get("defaults")),
                    (False, 2, [{"n": 1, "hex": "04"}, {"n": 7, "hex": "00000001"}])))
        return out

    rc_cases = reader_cases(load_model, entry)
    for why, got_, want in rc_cases:
        expect(why, got_, want)
    rsrc = open(os.path.abspath(__file__), encoding="utf-8").read()
    rneedle = "mdl = lib_dist.omcid_model()   # gen-mutant:" + "one_reader"   # (split: found once)
    if rsrc.count(rneedle) != 1:
        expect("the one reader's mutant: its needle is in this file once", rsrc.count(rneedle), 1)
    else:
        old_reader = ('mdl = {int(k): [{a["n"]: (a["size"], a["fmt"], tuple(a["prop"][i] == "RWS"[i] for i in range(3))) '
                      'for a in v["attrs"]}] for k, v in json.load(open(os.path.join(HERE, "..", "omcid", "me_desc", '
                      '"omcid751_me.json"), encoding="utf-8"))["classes"].items()}')
        ns = {"__name__": "gen_oem_classes_mutant", "__file__": os.path.abspath(__file__)}
        exec(compile(rsrc.replace(rneedle, old_reader), "gen_oem_classes_mutant", "exec"), ns)
        caught = [why for why, got_, want in reader_cases(ns["load_model"], ns["entry"]) if got_ != want]
        expect("mutant 'the old reader back' (stock2's model alone, one layout) fails every M4d case (%d of %d)" % (
            len(caught), len(rc_cases)), len(caught), len(rc_cases))
    dsrc = open(os.path.abspath(__file__), encoding="utf-8").read()
    for mname, needle, repl in (
            ("the module's class not consulted", "why = _not_held(a, module) if module is not None else None   # gen-mutant:"
             "def_held", "why = None"),
            ("an attribute the module lacks taken", "    if m is None:   # gen-mutant:" + "held_absent",
             "    if m is None:\n        return None\n    if False:"),
            ("a table of the module's taken", "    if m[1]:   # gen-mutant:" + "held_table", "    if False:"),
            ("a zero default kept as hex", "        if h.strip(\"0\"):   # gen-mutant:" + "def_zero", "        if True:"),
            ("the mask's bit one attribute off", "zero |= 0x8000 >> (a[\"n\"] - 1)   # gen-mutant:" + "def_zero_bit",
             "zero |= 0x8000 >> a[\"n\"]")):
        if dsrc.count(needle) != 1:
            expect("the defaults mutant '%s': its needle is in this file once" % mname, dsrc.count(needle), 1)
            continue
        ns = {"__name__": "gen_oem_classes_mutant", "__file__": os.path.abspath(__file__)}
        exec(compile(dsrc.replace(needle, repl), "gen_oem_classes_mutant", "exec"), ns)
        caught = [why for why, got, want in def_cases(ns["entry"]) if got != want]
        expect("mutant '%s' fails the defaults cases (%d of them)" % (mname, len(caught)), bool(caught), True)

    # PART M4f (W1418 B4) — A RESTATEMENT NAMES ITS LAYOUT: judged against EACH layout the module registers of the class (the REAL
    # module's ME 336: the first, 8 attributes / 24 bytes; its OMCC 0xA4 / 0xB4 one, 12 / 34), the entry names the one it fits
    # (`layout`, absent = the first); one that fits none follows the entry's own rule — and THE SAME CASES under a copy of this
    # module with each rule undone must fail (every case its mutant)
    def layout_cases(ent):
        real = load_model()

        def got(sizes, tpl=False, defaults=None):
            t = tb(9, 336, sizes)
            if defaults:
                t["defaults"] = defaults
            r = []
            try:
                e = ent(t, None, None, real, tpl, r, CIG_OPTS)
            except Exception as x:   # (a mutant's own Bad class is another class)
                if type(x).__name__ != "Bad":
                    raise
                return "refused", r
            if e is None:
                return None, r
            return (e.get("layout"), e.get("replaces", False), [a["size"] for a in e["attrs"]],
                    {k: e[k] for k in ("defaults", "zero_defaults") if k in e}), r
        out = []
        for name, sizes in (("the Iskratel / Skyworth / TP-Link / Zyxel form, 8 attributes", [1, 1, 2, 2, 4, 4, 2, 8]),
                            ("the ZTE form, 7 attributes", [1, 1, 2, 2, 4, 4, 2])):
            out.append(("M4f, a FIRST-layout form (%s): restated on the first — no `layout` member, no replaces, its sizes" % name,
                        got(sizes)[0], (None, False, sizes, {})))
        l2 = [1, 1, 2, 2, 4, 4, 4, 2, 8, 1, 1, 4]
        out.append(("M4f, a SECOND-layout form (G.988's later one, the Huawei V500R020 / PTIN form: 12 attributes, 34 bytes): "
                    "`layout` 2, no replaces; its defaults judged on that layout (7: 4 bytes, 10: an attribute only the second "
                    "has) compiled", got(l2, defaults={"7": "00000001", "10": "01"})[0],
                    (2, False, l2, {"defaults": [{"n": 7, "hex": "00000001"}, {"n": 10, "hex": "01"}]})))
        out.append(("M4f, a second-layout form that defines 9 of its attributes (the FGW6's): `layout` 2", got(l2[:9])[0],
                    (2, False, l2[:9], {})))
        neither = [1, 1, 2, 2, 4, 4, 2, 2]
        (g_t, _), (g_r, r_r) = got(neither, tpl=True), got(neither)
        out.append(("M4f, a form that fits NEITHER (7 of 2 bytes as the first's, 8 of 2 bytes as the second's): its own rule — "
                    "`replaces` where the model gives the class's instances, no `layout`; else left out and said, naming each "
                    "layout's clash", (g_t, g_r, sum("fits none of omcid's 2 layouts" in x and "layout 1 [8]" in x and
                                                    "layout 2 [7]" in x for x in r_r)),
                    ((None, True, neither, {}), None, 1)))
        g_b, r_b = got([1, 1, 2, 2, 4, 4])
        out.append(("M4f, a form that fits BOTH (attributes 1-6, of one size in either): the first, said",
                    (g_b, sum("fits omcid's layouts [1, 2]" in x for x in r_b)), ((None, False, [1, 1, 2, 2, 4, 4], {}), 1)))
        return out

    lc_cases = layout_cases(entry)
    for why, got_, want in lc_cases:
        expect(why, got_, want)
    lsrc = open(os.path.abspath(__file__), encoding="utf-8").read()
    for mname, needle, repl in (
            ("judged on the first layout alone (the start's rule)", "fit = fits[0] if fits else None   # gen-mutant:" +
             "layout_first_only", "fit = 0 if clashes and not clashes[0] else None"),
            ("the second layout named by no member", 'e["layout"] = fit + 1   # gen-mutant:' + "layout_unnamed", "pass"),
            ("the first layout named too (absent is the first)", "if fit:   # gen-mutant:" + "layout_first_named", "if True:"),
            ("the last layout always fits (the one OMCC 0xA4 registers)", "fits = [i for i, c in enumerate(clashes) if not c]"
             "   # gen-mutant:" + "layout_fits", "fits = [i for i, c in enumerate(clashes) if not c or i == len(clashes) - 1]"),
            ("the defaults judged on the first layout", "e.update(entry_defaults(t, defined, rep, None if own else mod))   "
             "# gen-mutant:" + "layout_defaults_named", "e.update(entry_defaults(t, defined, rep, None if own else lays[0]))")):
        if lsrc.count(needle) != 1:
            expect("the layout mutant '%s': its needle is in this file once" % mname, lsrc.count(needle), 1)
            continue
        ns = {"__name__": "gen_oem_classes_mutant", "__file__": os.path.abspath(__file__)}
        exec(compile(lsrc.replace(needle, repl), "gen_oem_classes_mutant", "exec"), ns)
        caught = [why for why, got_, want in layout_cases(ns["entry"]) if got_ != want]
        expect("mutant '%s' fails the layout cases (%d of them)" % (mname, len(caught)), bool(caught), True)
    rep2 = []
    t = tb(1, 256, [4, 14, 1])
    t["attrs"][2]["option"] = 255
    e = entry(t, None, None, model, True, rep2, CIG_OPTS)
    expect("an option-255 attribute is not defined: no clash, not listed", ([x["n"] for x in e["attrs"]], "replaces" in e),
           ([1, 2], False))
    e = entry(tb(2, 250, [16, 2]), None, None, model, True, [], CIG_OPTS)
    expect("another class under omcid's number: replaces it (template)", (e.get("replaces"), e.get("creatable")), (True, True))
    expect("…and is left out outside a template device", entry(tb(2, 250, [16, 2]), None, None, model, False, [], CIG_OPTS), None)
    t = tb(3, 9000, [1, 2, 4])
    t["pm"] = True
    expect("a table the front end marks pm is a PM class", entry(t, None, None, model, True, [], CIG_OPTS).get("pm"), True)
    del t["pm"]
    expect("…and one it does not mark is not (the rule is the front end's)", "pm" in entry(t, None, None, model, True, [], CIG_OPTS),
           False)
    t = tb(4, 9001, [1, 2], opt=1)
    expect("the document's defined_options decide: option 1 under [1]", len(entry(t, None, None, model, True, [], {1})["attrs"]), 2)
    expect("…and not under CIG's [1, 0x11] with option 0x20", len(entry(tb(5, 9002, [1], opt=0x20), None, None, model, True, [],
                                                                       CIG_OPTS)["attrs"]), 0)
    t = tb(6, 9003, [1, 1, 2])
    t["attrs"][0]["upload"] = False
    t["attrs"][2]["upload"] = True
    expect("an attribute the front end says is not uploaded -> not_uploaded", entry(t, None, None, model, True, [], CIG_OPTS).get(
        "not_uploaded"), [1])
    # W1303: several named OLT vendors (Nokia: a descriptor table per maker) and a version test at a byte offset (Nokia: bytes 4-5)
    # — W1344: each a mode of its own, decided on the OLT kept
    nok = [{"name": "dasan", "when": {"olt_vendor": "DSNW"}, "std_types": [4]},
           {"name": "calix", "when": {"olt_vendor": "CALX"}, "std_types": [2]},
           {"name": "nokia_type2", "when": {"olt_vendor": "ALCL", "olt_version": ["0002", "0002"], "olt_version_at": 4},
            "std_types": [2]},
           {"name": "nokia_type1", "when": {"olt_vendor": "ALCL", "olt_version": ["0001", "0001"], "olt_version_at": 4},
            "std_types": [1]},
           {"name": "other", "std_types": [0]}]
    t012 = tb(1, 441, [1], std=[0, 1, 2])
    expect("a record every table but the DSNW one points to: absent in mode dasan alone",
           [(t and t["index"], m, w) for t, m, w in variants([t012], nok)], [(None, "dasan", None), (1, None, None)])
    x2 = tb(7, 456, [1], std=2)
    expect("a class of the type-2 / CALX table alone: present in modes calix and nokia_type2 (bytes 4-5 of the kept version)",
           [(t and t["std"], m, w) for t, m, w in variants([x2], nok)],
           [(2, "calix", None), (2, "nokia_type2", None), (None, None, None)])
    for e in [c for c in expand({"file": "nokia_3TN00816JJLJ25"})[1] if "when" in c][:1]:
        expect("the G-010G-D's entries name modes, never a release (its tables have no on_when)", e, None)
    # W1324: a size the front end could not read (null) — a restatement takes omcid's, a class of its own is left out
    rep3 = []
    e = entry(tb(10, 256, [4, None, 1]), None, None, model, False, rep3, CIG_OPTS)
    expect("an unsized attribute of a restatement takes omcid's size (W1342: attribute 3, which omcid lacks, written to be "
           "appended)", [(x["n"], x["size"]) for x in e["attrs"]], [(1, 4), (2, 14), (3, 1)])
    expect("…and says so", any("no wire size read" in r for r in rep3), True)
    expect("an unsized attribute of a class of its own: left out", entry(tb(11, 9004, [1, None]), None, None, model, True, [],
                                                                         CIG_OPTS), None)
    rep5 = []
    expect("an unsized attribute omcid's class lacks: left out (nothing to append), no size invented, and said",
           ([x["n"] for x in entry(tb(12, 256, [4, 14, None]), None, None, model, False, rep5, CIG_OPTS)["attrs"]],
            any("nothing to append" in r for r in rep5)), ([1, 2], True))

    # W1334 C3 (W1410): a property the front end did not read (null) — a restatement takes omcid's, a class of its own is left
    # out, an attribute omcid's class lacks is left out; a false one stays false. THE SAME CASES under a copy of this module in
    # which a null reads as false (the rule before C3) must fail
    def null_cases(ent):
        out = []
        t = tb(13, 256, [4, 14, 1])                  # omcid's 256: 1 RWS, 2 R; attribute 3 omcid's class lacks
        t["attrs"][0].update(write=True, sbc=None)
        t["attrs"][1]["sbc"] = None
        r = []
        e = ent(t, None, None, model, False, r, CIG_OPTS)
        out.append(("a null set-by-create of a restatement takes omcid's (1: S, 2: none); what was read stays the OEM's",
                    e and [x["access"] for x in e["attrs"]], ["RWS", "R", "R"]))
        out.append(("…and says so", any("not read for attribute(s) [1, 2] — omcid's" in x for x in r), True))
        t = tb(14, 256, [4, 14])
        t["attrs"][0]["write"] = True                # set-by-create false AS READ where omcid's class has S
        e = ent(t, None, None, model, False, [], CIG_OPTS)
        out.append(("a false set-by-create stays false (omcid's S is taken for a null one only)",
                    e and [x["access"] for x in e["attrs"]], ["RW", "R"]))
        t = tb(15, 256, [4, 14])
        t["attrs"][0].update(read=None, write=None)
        e = ent(t, None, None, model, False, [], CIG_OPTS)
        out.append(("a null read and write of a restatement: omcid's (R, W)", e and [x["access"] for x in e["attrs"]], ["RW", "R"]))
        t = tb(16, 9005, [1, 2])
        t["attrs"][1]["sbc"] = None
        r = []
        out.append(("a class of its own with a null set-by-create: left out, and said",
                    (ent(t, None, None, model, True, r, CIG_OPTS), any("a class of its own" in x and "left out" in x for x in r)),
                    (None, True)))
        t = tb(17, 250, [16, 2])                     # another class under omcid's number (it replaces omcid's: a template)
        t["attrs"][0]["read"] = None
        out.append(("…and a class that replaces omcid's: left out", ent(t, None, None, model, True, [], CIG_OPTS), None))
        t = tb(18, 256, [4, 14, 1])
        t["attrs"][2]["sbc"] = None
        r = []
        e = ent(t, None, None, model, False, r, CIG_OPTS)
        out.append(("a null property of an attribute omcid's class lacks: that one left out (nothing to take), the rest kept, "
                    "and said", (e and [x["n"] for x in e["attrs"]], any("no property of omcid's to take" in x for x in r)),
                    ([1, 2], True)))
        return out

    for why, got, want in null_cases(entry):
        expect(why, got, want)
    t = tb(19, 9006, [1])
    t["attrs"][0]["sbc"] = None
    try:
        _access(t["attrs"][0])
        got = "a word"
    except Bad:
        got = "refused"
    expect("no access word is made of a property that was not read", got, "refused")
    src = open(os.path.abspath(__file__), encoding="utf-8").read()
    needle = "return [k for k in PROPS if k in a and a[k] is None]   # gen-mutant:" + "null_as_false"   # (split: found once)
    if src.count(needle) != 1:
        expect("the mutant's needle is in this file once", src.count(needle), 1)
    else:
        ns = {"__name__": "gen_oem_classes_mutant", "__file__": os.path.abspath(__file__)}
        exec(compile(src.replace(needle, "return []"), "gen_oem_classes_mutant", "exec"), ns)

        def mut_entry(*args):
            try:
                return ns["entry"](*args)
            except ns["Bad"]:
                return "refused"
        caught = [why for why, got, want in null_cases(mut_entry) if got != want]
        expect("mutant 'a property not read is read as false' fails the null cases (%d of them)" % len(caught), bool(caught), True)
    try:
        points([tb(9, 9, [1], on_when=[[{"olt_vendor": "ALCL", "olt_version": ["01", "01"]}],
                                        [{"olt_vendor": "ALCL", "olt_version": ["02", "02"], "olt_version_at": 4}]])], [])
        got = "expanded"
    except Bad:
        got = "refused"
    expect("version tests at two offsets in one class's rules: refused", got, "refused")
    # W1334 §5.3, part M2: `template` = the classes the model GIVES — True (a text: every class, as built) or a row model's set
    import tempfile
    with tempfile.TemporaryDirectory() as td:
        os.makedirs(os.path.join(td, "oem_tables"))
        t250 = tb(1, 250, [16, 2], std=0)
        t251 = tb(2, 251, [16, 2], std=0)
        t300 = tb(3, 65300, [1, 2], std=11)
        t301 = tb(4, 65301, [2], std=13)
        t301["defaults"] = {"1": "0000"}
        doc = {"format": "oem-tables-1", "attrs_whole": True, "classes_whole": True, "defined_options": [17], "modes": CIG,
               "tables": [t250, t251, t300, t301]}
        with open(os.path.join(td, "oem_tables", "planted.json"), "w") as f:
            json.dump(doc, f)
        mdl = {250: [{1: (30, False)}], 251: [{1: (30, False)}]}
        _, ents, rep6 = expand({"file": "planted"}, td, mdl, template={250, 65300, 65301}, alone={250, 65300, 65301})
        by = {}
        for x in ents:
            by.setdefault(x["class"], []).append(x)
        expect("a stated class of another layout replaces omcid's; one the model does not state is left out, and said",
               ([x.get("replaces") for x in by[250]], 251 in by, any("class 251" in r for r in rep6)), ([True], False, True))
        expect("a stated class no table of mode cig holds: its known-false entry there carries its record's layout",
               [(x.get("known"), x.get("mode"), [a["n"] for a in x.get("attrs", [])]) for x in by[65300]],
               [(False, "cig", [1, 2]), (None, None, [1, 2])])
        expect("a stated class no mode's table holds: one known-false entry of every mode, with its layout (not a known class) "
               "and (M4a) its record's defaults, a zero one (M4c: in the mask)",
               ([(x.get("known"), "mode" in x, [(a["n"], a["size"]) for a in x["attrs"]], x.get("defaults"), x.get("zero_defaults"))
                 for x in by[65301]],), ([(False, False, [(1, 2)], None, 0x8000)],))
        _, ents, _ = expand({"file": "planted"}, td, mdl, template=True)
        expect("a text model (template True, its rows none): every clash replaces, every known-false entry bare, a class in no "
               "mode absent",
               (sorted(x["class"] for x in ents if x.get("replaces")), [x for x in ents if x.get("known") is False and "attrs" in x],
                any(x["class"] == 65301 for x in ents)), ([250, 251], [], False))
        _, ents, _ = expand({"file": "planted"}, td, mdl, template=set())
        expect("a model stating no class (template empty): no replaces, no layout on a known-false entry",
               ([x for x in ents if x.get("replaces")], [x for x in ents if "attrs" in x and x.get("known") is False]), ([], []))
        _, ents, _ = expand({"file": "planted"}, td, mdl, template={65300, 65301}, alone={65300})
        expect("a class the model gives but no row of it (not_created): no layout for the MIB alone (no instance to store)",
               ([x.get("mode") for x in ents if x["class"] == 65300 and "attrs" in x and x.get("known") is False],
                any(x["class"] == 65301 for x in ents)), (["cig"], False))
    for why, got_, want in m15_cases(tb, CIG, entry, expand, Bad, load_model()):
        expect(why, got_, want)
    # ... and each M15 rule taken out of a copy of this module: some case fails
    msrc = open(os.path.abspath(__file__), encoding="utf-8").read()
    for mname, needle, repl in (
            ("an empty list on a kept class taken", "    elif not t[\"attrs\"] and _keeps(cls):   # gen-mutant:" + "attrs_empty_kept",
             "    elif False:"),
            ("null read as a list", "    if not set_read:   # gen-mutant:" + "attrs_null", "    if False:"),
            ("the PM rule taken out", "            if sz.get(1) != 1 or sz.get(2) != 2 or not e.get(\"creatable\"):   # gen-mutant:"
             "pm_rule", "            if False:"),
            ("a kept class's known-false carrier its record's own layout",
             "                    e.update(restated(by[cls], model, defined, rep, whole, at))   # gen-mutant:" + "alone_kept_restated",
             "                    e.update(record_layout(by[cls], defined, whole, at))")):
        if msrc.count(needle) != 1:
            expect("M15 mutant '%s': its needle is in this file once" % mname, msrc.count(needle), 1)
            continue
        ns = {"__name__": "gen_oem_classes_mutant", "__file__": os.path.abspath(__file__)}
        exec(compile(msrc.replace(needle, repl), "gen_oem_classes_mutant", "exec"), ns)
        caught = [why for why, got_, want in m15_cases(tb, CIG, ns["entry"], ns["expand"], ns["Bad"], ns["load_model"]())
                  if got_ != want]
        expect("M15 mutant '%s' fails a case" % mname, bool(caught), True)
    # W1427 V1 (part M20): WHOLE LISTS — the member stated always, and under false no attribute of a restatement stated absent
    for why, got_, want in whole_cases(tb, CIG, load_tables, entry, expand, Bad, load_model()):
        expect(why, got_, want)
    # ... and each rule undone in a copy of this module: some case fails
    wsrc = open(os.path.abspath(__file__), encoding="utf-8").read()
    for mname, needle, repl in (
            ("an absent attrs_whole read as true", "    if not isinstance(d.get(\"attrs_whole\"), bool):   # gen-mutant:" +
             "whole_default_true", "    d.setdefault(\"attrs_whole\", True)\n    if not isinstance(d[\"attrs_whole\"], bool):"),
            ("an absent classes_whole read as false (part T38)", "    if not isinstance(d.get(\"classes_whole\"), bool):   "
             "# gen-mutant:" + "classes_whole_default",
             "    d.setdefault(\"classes_whole\", False)\n    if not isinstance(d[\"classes_whole\"], bool):"),
            ("a not-read attribute stated absent (the rule before the part)", "            e[\"not_read\"] = nr   # gen-mutant:" +
             "not_read_as_absent", "            pass"),
            ("a kept class's known-false restatement without its not_read",
             "    return {k: r[k] for k in (\"attrs\", \"not_read\", \"unsupported\", \"defaults\", \"zero_defaults\", "
             "\"layout\") if k in r}   # gen-mutant:" + "restated_not_read",
             "    return {k: r[k] for k in (\"attrs\", \"unsupported\", \"defaults\", \"zero_defaults\", \"layout\") if k in r}")):
        if wsrc.count(needle) != 1:
            expect("M20 mutant '%s': its needle is in this file once" % mname, wsrc.count(needle), 1)
            continue
        ns = {"__name__": "gen_oem_classes_mutant", "__file__": os.path.abspath(__file__)}
        exec(compile(wsrc.replace(needle, repl), "gen_oem_classes_mutant", "exec"), ns)
        caught = [why for why, got_, want in whole_cases(tb, CIG, ns["load_tables"], ns["entry"], ns["expand"], ns["Bad"],
                                                          ns["load_model"]()) if got_ != want]
        expect("M20 mutant '%s' fails a case (%d of them)" % (mname, len(caught)), bool(caught), True)
    # W1334 part M28: AN ATTRIBUTE A TABLE DOCUMENT MASKS OUT AT ITS ONT'S VERSION IS ABSENT — planted tables, the module's OMCC
    # table (co_pure.c) and its classes; and each rule undone in a copy of this module: some case fails
    for why, got_, want in omcc_cases(tb, entry, expand, omcc_bit, Bad, load_model()):
        expect(why, got_, want)
    osrc = open(os.path.abspath(__file__), encoding="utf-8").read()
    for mname, needle, repl in (
            ("the mask not read", "    gone = [(n, m) for n, m in gone if not m & at[1]]   # gen-mutant:" + "omcc_mask_read",
             "    gone = []"),
            ("the bit mapping off by one (each version given the next row's bit)",
             "            _OMCC[v] = vs[i][1]   # gen-mutant:" + "omcc_bit_row", "            _OMCC[v] = vs[(i + 1) % len(vs)][1]"),
            ("the refusal off (a masked document and no version compiles every attribute)",
             "    if omcc is None:   # gen-mutant:" + "omcc_refuse", "    if omcc is None:\n        return None\n    if False:")):
        if osrc.count(needle) != 1:
            expect("M28 mutant '%s': its needle is in this file once" % mname, osrc.count(needle), 1)
            continue
        ns = {"__name__": "gen_oem_classes_mutant", "__file__": os.path.abspath(__file__)}
        exec(compile(osrc.replace(needle, repl), "gen_oem_classes_mutant", "exec"), ns)
        caught = [why for why, got_, want in omcc_cases(tb, ns["entry"], ns["expand"], ns["omcc_bit"], ns["Bad"],
                                                         ns["load_model"]()) if got_ != want]
        expect("M28 mutant '%s' fails a case (%d of them)" % (mname, len(caught)), bool(caught), True)
    # W1334 part M31 (W1434 §1): A CLASS'S RECORD IS ITS LAYOUT; ITS SUPPORT IS A SECOND STATEMENT — planted tables and the REAL
    # module's classes; and each rule undone in a copy of this module: some case fails
    for why, got_, want in held_cases(tb, entry, Bad, load_model()):
        expect(why, got_, want)
    hsrc = open(os.path.abspath(__file__), encoding="utf-8").read()
    for mname, needle, repl in (
            ("an attribute outside the defined options never held (the compile before the part)",
             "    held = {a[\"n\"] for a in t[\"attrs\"] if _held(a, t, defined_opts)}   # gen-mutant:" + "held_unsupported",
             "    held = set()"),
            ("held, never named", "        e[\"unsupported\"] = uns   # gen-mutant:" + "unsupported_named", "        pass"),
            ("held in a class the ONU creates (no Create carries it there)", "        t.get(\"created_by\") == \"olt\"",
             "        True"),
            ("an option not read read as one outside the defined options",
             "    unread_opt = sorted(a[\"n\"] for a in t[\"attrs\"] if a[\"option\"] is None and a[\"n\"] <= 16)   "
             "# gen-mutant:" + "option_null", "    unread_opt = []"),
            # W1435 §3.3, §4 (a) (part M32 (1)): the report line for an attribute left out for its support word; the refusal of
            # a set-by-create attribute whose option was not read in a class of its own the OLT creates
            ("an attribute left out for its support word not named", "    if gone_opt:   # gen-mutant:" + "left_out_said",
             "    if False:"),
            ("a set-by-create attribute not read laid out without it", "        if sbc_unread:   # gen-mutant:" +
             "sbc_unread_refused", "        if False:")):
        if hsrc.count(needle) != 1:
            expect("M31 mutant '%s': its needle is in this file once" % mname, hsrc.count(needle), 1)
            continue
        ns = {"__name__": "gen_oem_classes_mutant", "__file__": os.path.abspath(__file__)}
        exec(compile(hsrc.replace(needle, repl), "gen_oem_classes_mutant", "exec"), ns)
        caught = [why for why, got_, want in held_cases(tb, ns["entry"], ns["Bad"], ns["load_model"]()) if got_ != want]
        expect("M31 mutant '%s' fails a case (%d of them)" % (mname, len(caught)), bool(caught), True)
    print("gen_oem_classes selftest: %s" % ("FAIL" if bad else "OK"))
    return 1 if bad else 0


def held_cases(tb, entry_, bad_, model):
    """W1334 part M31 (W1434 §1.1-1.4) on planted tables and the REAL module's classes, through the functions given (this
    module's, or a mutant's): 280 restated (every attribute set by create, one under an option outside the defined ones) — held:
    listed with its size, access word and default, named `unsupported`; the same in a class the ONU creates, and set by create
    false: left out (as before); its option NOT READ (null): left out of the list, named not_read (a true document); its
    `upload` false: never in not_uploaded; a class of its own the OLT creates: held the same; a class of its own with an option
    not read: that attribute not laid out, said — REFUSED where it is set by create in a class the OLT creates (W1435 §4 (a),
    part M32 (1)); every attribute left out for a support word outside the defined ones named in the report (W1435 §3.3).
    -> [(why, got, want)]"""
    out = []
    opts = {17}

    def run(fn):
        try:
            return fn()
        except bad_ as e:
            return "refused: " + str(e)

    def t280(opt3=0, sbc=True, by="olt", upload=None):
        t = tb(1, 280, [4, 4, 4, 4, 1, 1, 1, 1], std=0, by=by)
        for a in t["attrs"]:
            a["sbc"], a["write"] = True, True
        t["attrs"][2]["option"], t["attrs"][2]["sbc"] = opt3, sbc
        if upload is not None:
            t["attrs"][2]["upload"] = upload
        t["defaults"] = {"3": "00000005", "1": "00000000"}
        return t
    rep = []
    got = run(lambda: entry_(t280(), None, None, model, False, rep, opts, True))
    out.append(("a restatement of 280, attribute 3 under option 0 set by create: listed RWS with its default, named unsupported",
                isinstance(got, dict) and ([a["n"] for a in got["attrs"]], got.get("unsupported"),
                                           [a["access"] for a in got["attrs"] if a["n"] == 3],
                                           [d for d in got.get("defaults", []) if d["n"] == 3]),
                ([1, 2, 3, 4, 5, 6, 7, 8], [3], ["RWS"], [{"n": 3, "hex": "00000005"}])))
    out.append(("…and the report says so, per class", any("class 280" in r and "held unsupported" in r for r in rep), True))
    got = run(lambda: entry_(t280(by="onu"), None, None, model, False, [], opts, True))
    out.append(("the same in a class the ONU creates: left out (no Create carries it), no unsupported",
                isinstance(got, dict) and ([a["n"] for a in got["attrs"]], "unsupported" in got),
                ([1, 2, 4, 5, 6, 7, 8], False)))
    got = run(lambda: entry_(t280(sbc=False), None, None, model, False, [], opts, True))
    out.append(("an attribute outside the defined options NOT set by create: left out, as before",
                isinstance(got, dict) and ([a["n"] for a in got["attrs"]], "unsupported" in got),
                ([1, 2, 4, 5, 6, 7, 8], False)))
    got = run(lambda: entry_(t280(opt3=None), None, None, model, False, [], opts, True))
    out.append(("its option NOT READ (null): not listed, not held, named not_read (under a whole document too)",
                isinstance(got, dict) and ([a["n"] for a in got["attrs"]], "unsupported" in got, got.get("not_read")),
                ([1, 2, 4, 5, 6, 7, 8], False, [3])))
    got = run(lambda: entry_(t280(upload=False), None, None, model, False, [], opts, True))
    out.append(("held with `upload` false: never in not_uploaded (an unsupported one is not uploaded at all)",
                isinstance(got, dict) and (got.get("unsupported"), "not_uploaded" in got), ([3], False)))
    own = tb(1, 65000, [1, 2, 2], std=0)
    for a in own["attrs"]:
        a["sbc"], a["write"] = True, True
    own["attrs"][1]["option"] = 255
    got = run(lambda: entry_(own, None, None, model, True, [], opts, True))
    out.append(("a class of its own the OLT creates, attribute 2 under option 255 set by create: held — listed, unsupported",
                isinstance(got, dict) and ([a["n"] for a in got["attrs"]], got.get("unsupported"), got.get("creatable")),
                ([1, 2, 3], [2], True)))
    own["attrs"][1]["option"] = None
    got = run(lambda: entry_(own, None, None, model, True, [], opts, True))
    out.append(("W1435 §4 (a): a class of its own the OLT creates with a set-by-create attribute whose option was NOT READ: "
                "refused, naming the class and the attribute",
                isinstance(got, str) and got.startswith("refused: class 65000") and "attribute(s) [2]" in got, True))
    own["attrs"][1]["sbc"] = False
    rep = []
    got = run(lambda: entry_(own, None, None, model, True, rep, opts, True))
    out.append(("a class of its own with an option NOT READ, not set by create: that attribute not laid out, said",
                (isinstance(got, dict) and [a["n"] for a in got["attrs"]],
                 any("class 65000" in r and "support word" in r and "not laid out" in r for r in rep)), ([1, 3], True)))
    own["attrs"][1]["sbc"] = True
    got = run(lambda: entry_(dict(own, created_by="onu"), None, None, model, True, [], opts, True))
    out.append(("…the same set by create in a class the ONU makes (no Create carries it): not laid out, the class kept",
                isinstance(got, dict) and [a["n"] for a in got["attrs"]], [1, 3]))
    # W1435 §3.3 (part M32 (1)): every attribute left out for a support word outside the defined ones is named in the report
    rep = []
    got = run(lambda: entry_(t280(sbc=False), None, None, model, False, rep, opts, True))
    out.append(("an attribute outside the defined options not set by create (a restatement): left out, and the report names it",
                (isinstance(got, dict) and 3 not in [a["n"] for a in got["attrs"]],
                 any("class 280" in r and "attribute(s) [3] left out" in r and "not set by create" in r for r in rep)),
                (True, True)))
    own["attrs"][1]["option"] = 255
    rep = []
    got = run(lambda: entry_(dict(own, created_by="onu"), None, None, model, True, rep, opts, True))
    out.append(("…and in a class of its own the ONU makes (option 255 set by create, never held): left out, named",
                (isinstance(got, dict) and [a["n"] for a in got["attrs"]],
                 any("class 65000" in r and "attribute(s) [2] left out" in r and "the ONU makes" in r for r in rep)),
                ([1, 3], True)))
    rep = []
    got = run(lambda: entry_(t280(), None, None, model, False, rep, opts, True))
    out.append(("…a held one is not named left out (it is named unsupported)",
                any("class 280" in r and "left out" in r and "support word" in r for r in rep), False))
    return out


def omcc_cases(tb, entry_, expand_, bit_, bad_, model):
    """W1334 part M28 on planted tables and the REAL module's classes and OMCC table, through the functions given (this module's,
    or a mutant's): the bits the module runs (co_pure.c: 160 -> 0x080, 162 -> 0x200, 128 -> 0x040, 163 -> 0x200, 135 none); an
    ONU-G record whose 10-12 carry 0x300 and 13 0x200 at version 160: 10-13 not in the entry, its omcc_src naming each with its
    mask and the version, their defaults not compiled; at 162: 10-12 in it, 13 too; under a list that is not whole the masked-out
    attributes stated absent (never not_read); a class of its own laid out without its masked-out attribute; through expand():
    a masked document and no version refused by name (the document, cell 257.2), a version the module does not present refused,
    a document without masks expanded without one, and the version's entry what entry() gives. -> [(why, got, want)]"""
    import tempfile
    out = []

    def run(fn):
        try:
            return fn()
        except bad_ as e:
            return "refused: " + str(e)
        except (TypeError, KeyError) as e:
            return "crashed: %s" % e
    out.append(("the module's OMCC table (co_pure.c): 160 0x080, 162 0x200, 163 0x200, 128 0x040, 130 0x004, 150 0x040, 176 0x080; "
                "135 / 200 / 0 none", [bit_(v) for v in (160, 162, 163, 128, 130, 150, 176, 135, 200, 0)],
                [0x80, 0x200, 0x200, 0x40, 0x4, 0x40, 0x80, 0, 0, 0]))
    opts = {17}

    def onug(masks, extra=None):
        t = tb(1, 256, [4, 14, 8, 1, 1, 1, 1, 1, 1, 24, 12, 1, 2], std=0)
        for a in t["attrs"]:
            a["omcc_mask"] = masks.get(a["n"], "0x3ff")
        t["defaults"] = {"12": "00", "13": "0003", "6": "00"}
        if extra:
            extra(t)
        return t
    m0 = {10: "0x300", 11: "0x300", 12: "0x300", 13: "0x200"}
    rep = []
    got = run(lambda: entry_(onug(m0), None, None, model, False, rep, opts, True, (160, 0x80)))
    out.append(("ONU-G at version 160 (bit 0x080), 10-12 masked 0x300, 13 0x200: listed 1-9, none of 10-13",
                isinstance(got, dict) and [a["n"] for a in got["attrs"]], list(range(1, 10))))
    out.append(("…its omcc_src names the attributes, their masks and the version; their defaults not compiled (6's is)",
                isinstance(got, dict) and ("attribute(s) 10, 11, 12, 13 absent at OMCC version 160 (bit 0x80)" in got.get(
                    "omcc_src", "") and "0x300, 0x300, 0x300, 0x200" in got.get("omcc_src", ""), got.get("defaults"),
                    got.get("zero_defaults")), (True, None, 0x8000 >> 5)))
    out.append(("…and the report says so, per class", any("class 256" in r and "absent at OMCC version 160" in r for r in rep),
                True))
    got = run(lambda: entry_(onug(m0), None, None, model, False, [], opts, True, (162, 0x200)))
    out.append(("ONU-G at version 162 (bit 0x200): every attribute listed, no omcc_src, 12's and 13's defaults compiled",
                isinstance(got, dict) and ([a["n"] for a in got["attrs"]], "omcc_src" in got, got.get("defaults")),
                (list(range(1, 14)), False, [{"n": 13, "hex": "0003"}])))
    got = run(lambda: entry_(onug(m0), None, None, model, False, [], opts, True, None))
    out.append(("no version evaluated (a caller laying out the record as written): every attribute listed",
                isinstance(got, dict) and len(got["attrs"]), 13))
    t9 = (lambda t: t.__setitem__("attrs", [a for a in t["attrs"] if a["n"] != 9]))
    got = run(lambda: entry_(onug(m0, t9), None, None, model, False, [], opts, False, (160, 0x80)))
    out.append(("a list NOT whole at 160: 10-13 stated absent (not in not_read), 9 not read",
                isinstance(got, dict) and ([a["n"] for a in got["attrs"]], got.get("not_read")), (list(range(1, 9)), [9])))
    own = tb(2, 65000, [1, 2, 4], std=0)
    own["attrs"][1]["omcc_mask"] = "0x300"
    got = run(lambda: entry_(own, None, None, model, True, [], opts, True, (160, 0x80)))
    out.append(("a class of its own (65000), attribute 2 masked out at 160: laid out from 1 and 3",
                isinstance(got, dict) and [(a["n"], a["size"]) for a in got["attrs"]], [(1, 1), (3, 4)]))
    bad_mask = onug({**m0, 4: "three"})
    got = run(lambda: entry_(bad_mask, None, None, model, False, [], opts, True, (160, 0x80)))
    out.append(("an omcc_mask that is no mask: refused, naming the attribute",
                isinstance(got, str) and got.startswith("refused") and "attribute 4" in got and "omcc_mask" in got, True))
    with tempfile.TemporaryDirectory() as td:
        os.makedirs(os.path.join(td, "oem_tables"))
        for name, t in (("masked", onug(m0)), ("plain", tb(1, 65000, [1, 2], std=0))):
            with open(os.path.join(td, "oem_tables", name + ".json"), "w", encoding="utf-8") as f:
                json.dump({"format": "oem-tables-1", "attrs_whole": True, "classes_whole": True, "defined_options": [17],
                           "modes": [{"name": "standard", "std_types": [0]}], "tables": [t]}, f)
        got = run(lambda: expand_({"file": "masked"}, td, model, template=set()))
        out.append(("expand: a masked document and NO version — refused by name (the document, cell 257.2)",
                    isinstance(got, str) and got.startswith("refused") and "oem_tables/masked.json" in got and "257.2" in got and
                    "no version" in got, True))
        got = run(lambda: expand_({"file": "masked"}, td, model, template=set(), omcc=135))
        out.append(("expand: version 135 (not one the module presents) — refused, naming it",
                    isinstance(got, str) and got.startswith("refused") and "is 135" in got, True))
        got = run(lambda: expand_({"file": "masked"}, td, model, template=set(), omcc=160))
        out.append(("expand at 160: the ONU-G entry lists 1-9 (what entry() gives at the version)",
                    not isinstance(got, str) and [[a["n"] for a in e["attrs"]] for e in got[1] if e["class"] == 256],
                    [list(range(1, 10))]))
        got = run(lambda: expand_({"file": "plain"}, td, model, template=True))
        out.append(("expand: a document with no mask and no version — expanded (the version decides nothing)",
                    not isinstance(got, str) and [e["class"] for e in got[1]], [65000]))
    return out


ABSENT = object()   # (a planted document's member taken out: whole_cases)


def whole_cases(tb, modes, load_tables_, entry_, expand_, bad_, model):
    """W1427 V1, part M20 on planted tables and the REAL module's classes, through the functions given (this module's, or a
    mutant's): the document's `attrs_whole` stated always (absent, null, a string: refused by name), and its `classes_whole`
    (part T38: the same refusals, false and true read); under false a restatement
    carries `not_read` = the layout's attributes its list does not name (171 listing 1, 3-5, 7, 8 — the household walk's list:
    not_read [2, 6]), never one the list names under an undefined option, never an appended one, none under true; a class of its
    own laid out from what was read and said; a list not read (null) unchanged; through expand() a kept class's known-false
    restatement carries it too, a true document nowhere. -> [(why, got, want)]"""
    import tempfile
    out = []

    def run(fn):
        try:
            return fn()
        except bad_ as e:
            return "refused: " + str(e)

    opts = {17}
    with tempfile.TemporaryDirectory() as td:
        os.makedirs(os.path.join(td, "oem_tables"))

        def doc_at(name, extra):
            d = {"format": "oem-tables-1", "defined_options": [17], "modes": modes, "tables": [tb(1, 65000, [1], std=0)],
                 "classes_whole": True}
            d.update(extra)
            for k in [k for k, v in extra.items() if v is ABSENT]:
                del d[k]
            with open(os.path.join(td, "oem_tables", name + ".json"), "w", encoding="utf-8") as f:
                json.dump(d, f)
        for name, extra, what in (("absent", {}, "absent"), ("null", {"attrs_whole": None}, "None"),
                                  ("word", {"attrs_whole": "false"}, "'false'")):
            doc_at(name, extra)
            got = run(lambda: load_tables_(name, td))
            out.append(("the member %s: refused by name" % what, isinstance(got, str) and got.startswith("refused") and
                        "attrs_whole" in got and what in got, True))
        doc_at("yes", {"attrs_whole": False})
        got = run(lambda: load_tables_("yes", td))
        out.append(("the member false: read", isinstance(got, dict) and got.get("attrs_whole"), False))
        # W1433 §1.3 (part T38): `classes_whole` the same — absent, null, a string refused by name; false and true read
        for name, extra, what in (("c_absent", {"classes_whole": ABSENT}, "absent"), ("c_null", {"classes_whole": None}, "None"),
                                  ("c_word", {"classes_whole": "true"}, "'true'")):
            doc_at(name, dict(extra, attrs_whole=True))
            got = run(lambda: load_tables_(name, td))
            out.append(("classes_whole %s: refused by name" % what, isinstance(got, str) and got.startswith("refused") and
                        "classes_whole" in got and what in got, True))
        for v in (False, True):
            doc_at("c_%s" % v, {"attrs_whole": True, "classes_whole": v})
            got = run(lambda: load_tables_("c_%s" % v, td))
            out.append(("classes_whole %s: read" % v, isinstance(got, dict) and got.get("classes_whole"), v))

    def t171(opt2=17):
        t = tb(1, 171, [1, 2, 2, 1, 2, 24], std=0)
        for a, n in zip(t["attrs"], (1, 3, 4, 5, 7, 8)):
            a["n"] = n
        if opt2 != 17:
            t["attrs"].insert(1, {"n": 2, "name": "a2", "type": "u16", "size": 2, "read": True, "write": False, "sbc": False,
                                  "option": opt2, "avc": False})
        return t
    rep = []
    got = run(lambda: entry_(t171(), None, None, model, False, rep, opts, False))
    out.append(("false: the restatement of 171 listing 1, 3-5, 7, 8 lists them and carries not_read [2, 6] (no absent member)",
                isinstance(got, dict) and ([a["n"] for a in got["attrs"]], got.get("not_read"), "absent" in got),
                ([1, 3, 4, 5, 7, 8], [2, 6], False)))
    out.append(("…and the report says so, per class", any("class 171" in r and "[2, 6] not read" in r for r in rep), True))
    got = run(lambda: entry_(t171(), None, None, model, False, [], opts, True))
    out.append(("true: the same list carries no not_read (the record's 2 and 6 are absent: the loader's rule)",
                isinstance(got, dict) and "not_read" in got, False))
    got = run(lambda: entry_(t171(opt2=255), None, None, model, False, [], opts, False))
    out.append(("false: an attribute the list names under an undefined option is stated (absent), not not_read",
                isinstance(got, dict) and (got.get("not_read"), [a["n"] for a in got["attrs"]]), ([6], [1, 3, 4, 5, 7, 8])))
    t = tb(1, 256, [4, 14, 8, 1, 1, 1, 1, 1, 2], std=0)
    t["attrs"][8]["n"] = 14
    got = run(lambda: entry_(t, None, None, model, False, [], opts, False))
    out.append(("false: an attribute omcid's class lacks (256.14) is appended as read, and not_read is omcid's 9-13",
                isinstance(got, dict) and ([a["n"] for a in got["attrs"]][-1], got.get("not_read")), (14, [9, 10, 11, 12, 13])))
    rep = []
    got = run(lambda: entry_(tb(1, 65000, [1, 2], std=0), None, None, model, True, rep, opts, False))
    out.append(("false: a class of its own is laid out from what was read (no not_read), said",
                (isinstance(got, dict) and ([a["n"] for a in got["attrs"]], "not_read" in got),
                 any("class 65000" in r and "not whole" in r for r in rep)), (([1, 2], False), True)))
    t = tb(1, 268, [2], std=0)
    t["attrs"] = None
    got = run(lambda: entry_(t, None, None, model, False, [], opts, False))
    out.append(("false: a list not read (null) — an entry without attrs and without not_read, as under true",
                isinstance(got, dict) and ("attrs" in got, "not_read" in got), (False, False)))
    with tempfile.TemporaryDirectory() as td:
        os.makedirs(os.path.join(td, "oem_tables"))
        t1 = tb(2, 65528, [4, 2, 2], std=11)   # (the module keeps 65528; omcid's class has 1-6)
        for whole in (False, True):
            with open(os.path.join(td, "oem_tables", "w.json"), "w", encoding="utf-8") as f:
                json.dump({"format": "oem-tables-1", "attrs_whole": whole, "classes_whole": True, "defined_options": [17],
                           "modes": modes, "tables": [t171(), t1]}, f)
            got = run(lambda: expand_({"file": "w"}, td, model, template=set(), alone={65528}))
            if isinstance(got, str):
                out.append(("expand of a planted document, attrs_whole %s" % whole, got, "expanded"))
                continue
            nr = [(x["class"], x.get("known"), x.get("mode"), x.get("not_read")) for x in got[1] if x["class"] in (171, 65528)]
            out.append(("expand, attrs_whole %s: 171's entry, and 65528's (known in mode alu alone, the rows state it: its "
                        "known-false restatement in mode cig) — %s" % (whole, "none with not_read" if whole else
                                                                      "each with its not_read"), nr,
                        [(171, None, None, None if whole else [2, 6]), (65528, False, "cig", None if whole else [4, 5, 6]),
                         (65528, None, None, None if whole else [4, 5, 6])]))
    return out


def m15_cases(tb, modes, entry_, expand_, bad_, model):
    """W1334 part M15 on planted tables, through the entry() / expand() given (this module's, or a mutant's): (b) the attribute
    list as read — absent refused, null on the module's class an entry without attrs (its own stands), null on a class it lacks
    left out and said, empty on a kept class refused by name, empty on another class a class with none; (c) the loader's PM rule;
    (a) the known-false entry of a KEPT class the rows state carries the restatement (65528: the module's sizes, the table's
    defaults; a property not read takes the module's), a class it does not keep its record's own layout, a kept class of another
    layout no `replaces` and a bare known-false entry. -> [(why, got, want)]"""
    import tempfile
    out = []

    def run(fn):
        try:
            return fn()
        except bad_ as e:
            return "refused: " + str(e)
        except (TypeError, KeyError) as e:
            return "crashed: %s" % e
    opts = {17}
    t = tb(1, 262, [2, 1, 1], std=0)
    t.pop("attrs")
    got = run(lambda: entry_(t, None, None, model, False, [], opts))
    out.append(("(b) a table without `attrs`: refused", isinstance(got, str) and got.startswith("refused") and "attrs" in got,
                True))
    t = tb(1, 262, [], std=0)
    got = run(lambda: entry_(t, None, None, model, False, [], opts))
    out.append(("(b) an EMPTY list on a class the module keeps (262): refused, naming the class and the cause",
                isinstance(got, str) and got.startswith("refused") and "class 262" in got and "module keeps" in got, True))
    t = tb(1, 65000, [], std=0)
    got = run(lambda: entry_(t, None, None, model, True, [], opts))
    out.append(("(b) an empty list on a class it does not keep (65000): a class with none",
                isinstance(got, dict) and got.get("attrs"), []))
    t, rep = tb(1, 268, [2], std=0), []
    t["attrs"] = None
    got = run(lambda: entry_(t, None, None, model, False, rep, opts))
    out.append(("(b) null on the module's class (268): an entry without attrs (its own set stands), said",
                (isinstance(got, dict) and "attrs" not in got and "defaults" not in got,
                 any("were not read" in r for r in rep)), (True, True)))
    t, rep = tb(1, 65000, [2], std=0), []
    t["attrs"] = None
    got = run(lambda: entry_(t, None, None, model, True, rep, opts))
    out.append(("(b) null on a class omcid lacks (65000): not compiled, said", (got, any("not compiled: its attributes were not "
                                                                                      "read" in r for r in rep)), (None, True)))
    t = tb(1, 65000, [1, 2, 4], std=0)
    t["pm"] = True
    got = run(lambda: entry_(t, None, None, model, True, [], opts))
    out.append(("(c) an own PM class with 1 + 2 bytes at attributes 1, 2, OLT-created: pm", isinstance(got, dict) and
                (got.get("pm"), got.get("creatable")), (True, True)))
    for name, sizes, by in (("attribute 1 of 4 bytes", [4, 2], "olt"), ("no attribute", [], "olt"),
                            ("created by the ONU", [1, 2], "onu")):
        t = tb(1, 65000, sizes, std=0, by=by)
        t["pm"] = True
        got = run(lambda: entry_(t, None, None, model, True, [], opts))
        out.append(("(c) an own PM class, %s: refused (the loader's PM rule)" % name,
                    isinstance(got, str) and got.startswith("refused") and "PM class" in got, True))
    with tempfile.TemporaryDirectory() as td:
        os.makedirs(os.path.join(td, "oem_tables"))
        t1 = tb(1, 65528, [4, 2, 2], std=11)
        t1["attrs"][1]["read"] = None   # (not read: the restatement takes the module's R; a layout of its own cannot)
        t1["defaults"] = {"2": "0001", "3": "0001"}
        t2 = tb(2, 65300, [1, 2], std=11)
        t3 = tb(3, 65530, [4, 4], std=11)   # (another layout than the module's 65530)
        doc = {"format": "oem-tables-1", "attrs_whole": True, "classes_whole": True, "defined_options": [17], "modes": modes,
               "tables": [t1, t2, t3]}
        with open(os.path.join(td, "oem_tables", "planted.json"), "w", encoding="utf-8") as f:
            json.dump(doc, f)
        rep = []
        got = run(lambda: expand_({"file": "planted"}, td, model, template={65300}, alone={65528, 65300, 65530}))
        if isinstance(got, str):
            out.append(("(a) the planted kept classes expand", got, "expanded"))
            return out
        _, ents, rep = got
        k = [(x.get("known"), x.get("mode"), [(a["n"], a["size"], a["access"]) for a in x.get("attrs", [])], x.get("defaults"),
              "replaces" in x) for x in ents if x["class"] == 65528]
        out.append(("(a) a KEPT class a row states (65528), known in mode alu alone: its known-false entry (cig) the "
                    "restatement — the module's sizes, the module's R where not read, the table's defaults — and no replaces",
                    k, [(False, "cig", [(1, 4, "R"), (2, 2, "R"), (3, 2, "R")], [{"n": 2, "hex": "0001"}, {"n": 3, "hex": "0001"}],
                         False),
                        (None, None, [(1, 4, "R"), (2, 2, "R"), (3, 2, "R")], [{"n": 2, "hex": "0001"}, {"n": 3, "hex": "0001"}],
                         False)]))
        k = [(x.get("known"), [(a["n"], a["size"]) for a in x.get("attrs", [])]) for x in ents if x["class"] == 65300]
        out.append(("(a) a class it does not keep (65300): its known-false entry its record's own layout", k,
                    [(False, [(1, 1), (2, 2)]), (None, [(1, 1), (2, 2)])]))
        k = [(x.get("known"), "attrs" in x, "replaces" in x) for x in ents if x["class"] == 65530]
        out.append(("(a) a kept class of another layout (65530): no replaces, its known-false entry bare, said",
                    (k, any("65530" in r and "does not restate" in r for r in rep)), ([(False, False, False)], True)))
    return out


def main(argv):
    if argv[1:2] == ["--selftest"]:
        return selftest()
    if len(argv) not in (3, 4) or argv[1] != "--device" or (len(argv) == 4 and argv[3] != "--report"):
        print(__doc__.split("\n\n")[3] if len(__doc__.split("\n\n")) > 3 else "usage", file=sys.stderr)
        return 2
    try:
        # W1334: a device names its OEM model document (models/ID.json); the model names its table document and MIB text
        dev = json.load(open(os.path.join(HERE, "devices.d", argv[2] + ".json"), encoding="utf-8"))
        mod = json.load(open(os.path.join(HERE, "models", "%s.json" % dev.get("model")), encoding="utf-8"))
        ref = {"file": mod["tables"]["document"]} if "tables" in mod else None
        import lib_dist   # (the classes the model gives: its text's every class, its rows' — lib_dist.template_of)
        tpl, alone = lib_dist.template_of(mod, HERE)
        known, cl, rep = expand(ref, template=tpl, alone=alone, omcc=lib_dist.stated_omcc(mod))
    except (OSError, ValueError) as e:
        print("gen_oem_classes: %s" % e, file=sys.stderr)
        return 2
    except Bad as e:
        print("gen_oem_classes: %s" % e, file=sys.stderr)
        return 1
    if len(argv) == 4:
        mdl = load_model()
        print("%s: %d classes in its mode, %d entries (%d variants), %d PM classes, %d restating omcid's, %d replacing" % (
            argv[2], len(known), len(cl), sum(1 for e in cl if "when" in e or "mode" in e), sum(1 for e in cl if e.get("pm")),
            sum(1 for e in cl if not e.get("replaces") and e["class"] in mdl),
            sum(1 for e in cl if e.get("replaces"))))
        if ref:   # (W1427 V1, part M20: what an attribute a list lacks means under this document)
            print("  attribute lists: %s" % ("whole — an attribute a list lacks is one the stock class lacks" if
                                             load_tables(ref["file"])["attrs_whole"] else
                                             "NOT whole — an attribute a list lacks was not read; %d restated entr%s carry "
                                             "not_read" % (sum(1 for e in cl if "not_read" in e),
                                                           "y" if sum(1 for e in cl if "not_read" in e) == 1 else "ies")))
        for r in rep:
            print("  " + r)
        # W1334 part M15 (b): every EMPTY attribute list of the table document, and every known-false entry carrying attributes —
        # for the MIB alone (a layout of its own), or a kept class's restatement
        doc = load_tables(ref["file"]) if ref else {"tables": []}
        for t in sorted(doc["tables"], key=lambda t: (t["class"], t["index"])):
            if t.get("attrs") == []:
                print("  empty attribute list: class %d (%s), table %s%s" % (t["class"], t["name"], t["index"],
                                                                           " — the module keeps it" if _keeps(t["class"]) else ""))
        for e in cl:
            if e.get("known") is False and "attrs" in e:
                print("  %s: class %d%s, attributes %s" % (
                    "restated where its tables lack it (the module keeps it)" if _keeps(e["class"]) else "for the MIB alone",
                    e["class"], " mode %s" % e["mode"] if "mode" in e else "", [a["n"] for a in e["attrs"]]))
        return 0
    json.dump({"known_classes": known, "classes": cl}, sys.stdout, indent=1)
    print()
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
