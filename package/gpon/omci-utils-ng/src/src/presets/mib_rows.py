#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""mib_rows.py — the ONE row shape of a firmware decode's instance set (W1334 §5.3 3b, ruled by W1383): the first check of
lib_dist.py (which imports it plainly, from this directory) and the shape every decode front end writes (the eight under
port_scoping/scripts/ import it from here: nokia_, mos_, zte_, broadcom_, realtek_, econet_, huawei_oem_tables.py and
cig_ontmib.py), and the hand-written row documents (W1364). W1384. ITS HOME is omci-utils-ng/src/presets/ (W1334 §5.8 part T4,
W1408 ruling 4): beside ident_cells.py, whose coordinates it reads, and lib_dist.py, whose first check it is — the package's
build copies omci-utils-ng alone, so a model with rows compiles there too. A library with ONE command line, its own selftest:

    mib_rows.py --selftest     the shape's own clauses (a good document holds; each old-shape token and each broken rule is
                               refused); rc 0 all hold · 1 a clause fails · 2 usage. Run by `make test-library`.

A decode writes TWO documents, never one mixing both:
  the ROW document  (format mib-rows-1)      {"format", "model", "oem", "image", "binary", "sha256"[, "image_sha256"], "mib": MIB}
                    MIB is exactly what a model's `mib` member holds under the ruling — a landing pastes it. It is THE shape of
                    every model's `mib` but `{"not_decoded": WORDS}` alone (lib_dist.mib_form: a model that knows nothing), a
                    TEXT alone included (W1334 §5.3 THE SHAPE, W1416: one shape, on a text as on rows):
                      file          a text of persona/ (its lines), and / or
                      classes       [ROW…]; a class stated in both is refused (the landing checks `file`, this library cannot)
                      not_created   [{class, when, address}]   decoded: the stock ONT makes none under this configuration, or never
                      not_decoded   [class…]
                      values_not_decoded  WORDS: the decode did not read the objects whole (what it read; what settles the
                                    rest) — then a row states exactly what its decode READ, a zero included, and an attribute
                                    nothing states is NOT DECODED, never zero (W1334 §5.3 3b, W1389). Only beside `classes`
                      configuration {INPUT: {"v" | "not_known", "kind", "src"}}   every input the decode names; kind ∈ KINDS
                                    (EVIDENCE: nothing on the unit reads it, no row holds a condition on an input). EXACTLY ONE of
                                    `v` (the value read) and `not_known` (WORDS, not empty: what the decode knows of an input it
                                    BOUNDS without reading it, and what settles it — the G-010G-R's EepHwFunctionMajor, known only
                                    as "not 0xa9"): the cells' own state, never words inside `v` (W1334 §5.3 THE SHAPE, W1407)
                      builds        [build…]  every build whose decode gives this very document
                      evidence      model | provisional        (a row's default)
                      modes         {MODE: {"not_known": WORDS[, "src"]}}   a mode of the model's own list whose MIB the decode
                                    did NOT read (W1344's member, a member of every form since W1416): what the model states
                                    naming no mode loads in it as it is, and the owner is told — compiled to `mib_not_known`
                      src           where the document comes from
                    THE MODEL HAS ROWS (has_rows) iff it states `classes`, `not_created` or `not_decoded` — exactly the members
                    the compiled rows document carries; an empty one is refused (it states nothing). WITH rows: `configuration`,
                    `builds` and `evidence` are required. WITHOUT (a text alone): `configuration` and `builds` TOGETHER or not at
                    all — they say what the MODEL is (one build under one named configuration), not what its rows are —; and
                    `evidence` / `values_not_decoded`, which speak of rows, are refused (a text is graded by its entry). NO
                    STATEMENT NAMES A MODE STATED NOT KNOWN: a row's `modes` / `not_uploaded_in` naming a key of `mib.modes` is
                    refused (the text's `[mode …]` headers are lib_dist.py's: this library cannot read the text).
                    ROW = {"class", "ids": [n…] | "parent", "parents": [{"class"[, "except_ids"]}…], "modes", "values" {ATTR: hex},
                           "values_by_id" {ID: {ATTR: hex}}, "per_unit" {ATTR: WORDS}, "not_uploaded": true | [id…],
                           "not_uploaded_in", "evidence", "routine", "address", "rule", "src"}
                    Nothing else is a member. ATTR and ID are decimal strings; a value is lowercase hex of whole bytes.
                    A ROW NAMES NO CELL COORDINATE (W1334 §5.3 3b, W1389 finding 12): `values`, `values_by_id` and `per_unit`
                    hold no attribute at a coordinate of ident_cells.COORDS (256.1 / .2 / .4, 257.1 / .2 / .3, 7.I.1-6 — read
                    from that module, never a list of this one's): the cell is the one carrier. split_cells() moves such
                    members out of a row (move_cells() out of a decode's rows) as cells in ident_cells' form, for the
                    decode's EVIDENCE document (`cells`).
  the EVIDENCE document (format mib-evidence-1)  {"format", "model", …}: everything the decode carries beside the members
                    (objects, record counts, masks, the uploaded ids, call sites, the configuration's sources in full, the upload
                    walk, the pointer check, the engine-owned classes' OEM values, the words of a not-decoded class, the
                    `cells` {COORD: CELL} the decode hands in beside its rows). Free form.

The private spellings of the first form (mib-classes-1) are REFUSED by check() — each by name, so an old document fails loudly:
`"ids": "uni"` (→ "parent" of 11 / 329), `per_id` (→ values_by_id), `runtime` / `run_time` (→ per_unit), `uploaded` (→ its
complement `not_uploaded`), `requests_unknown` (not written: the class tables state it, per mode), and the evidence keys
`object`, `records`, `masks`, `sites`, `calls`, `count`, `grade`, `handler`, `call`, `words`, `not_decoded_why`.

ENGINE_OWNED (the ruling's table: T-CONT 262, priority queue 277, traffic scheduler 278, PPTP Ethernet UNI 11, VEIP 329, the
PPTP LCT UNI 83 — the module's management port, made by the module's own code beside its UNI (W1420) —, the self-description
287 / 288 / 289): a row of one of these keeps the stock ONT's ids (and what it withholds of them) and carries no
`values` / `values_by_id` here — the decodes put the OEM's values of those classes in the evidence document (the loader never
makes such a row; a value in it would read as one to apply). THE ONE TABLE of them is the daemon's (W1334 §5.3, part M2:
src/omcid/omcid_persona.c ENGINE_OWNED, beside the closure); this tuple is checked equal to it (lib_dist.py --selftest).
MODULE_MADE (W1334 §5.3 THE BINDING, part M2): the classes the module's own code makes beside a parent — ME 46 beside 45
(omcid_me_bridge.c), 79 / 48 / 49 / 50 beside 47 and 303 / 304 beside 302 (omcid_me_misc.c) — src/omcid/omcid_persona.c
MODULE_MADE, checked equal the same way. Neither is ever the model's own class (no `replaces`, no class for the MIB alone): a row
of one keeps the module's class and its layout (lib_dist.template_of), and a `parent` row of a MODULE_MADE class states a value
only at an attribute the OLT cannot write (lib_dist.olt_writes, part M6 (i): the class tables' fact, beyond this document).
HANDLED (W1334 §5.3 "A CLASS THE MODULE'S OWN CODE MAKES OR DRIVES IS NEVER GIVEN A LAYOUT BY A MODEL", W1422 P3; part M15): every
class a handler group of the daemon registers (src/omcid/omcid_me_*.c, OMCID_GROUP: omcid_groups.c omci_me_class_find) — read
from the daemon's source by lib_dist.handled_from_code and checked equal to this tuple (lib_dist.py --selftest). keeps(c) is THE
ONE PREDICATE "the module keeps the class" — engine-owned, module-made or a handler group's —, the compiler's reading of the
daemon's omcid_module_keeps (omcid_persona.c: keeps_driven, the build's validator omcid_library_check_tables and the loader's
known-false entry read it): such a class is never the model's own (no `replaces`, no layout for the MIB alone, no model entry
with `attrs`); its table entry is the restatement in every mode, a row's value there is laid on the module's layout.
THE INSTANCES THE MODULE'S OWN CODE NEEDS (W1334 §5.3 THE MECHANISM, W1416 ruling 4; §5.8 parts M2, M1c (2), M6 (ii)): a model
WITH ROWS gives — in every mode of its list — each instance the module's own code addresses by a constant: BY A LINE OF ITS TEXT
where it has one (the text's alone: rows can be set aside or held, a text cannot — a row giving one beside a text is refused),
else by list rows naming the id or by leaving the class to the module (the module's template); lib_dist.mandatory_missing
refuses the model by name otherwise. DERIVED FROM THE MODULE'S CODE, never G.988's list of mandatory entities (a model states
what the STOCK ONT holds:
a row set without the addressee of the MIB upload is a decode that did not read it). TWO SOURCES, ONE HOME — mandatory(), the one
function the compiler reads:
  MANDATORY        THE ENGINE'S — (class, instance, name), each with the site that dereferences it (also its comment below):
                   ONU data 2 #0 — the MIB upload, upload-next, MIB reset and get-all-alarms are addressed to it (the dispatcher's
                   instance lookup: without it every one is answered 5 and the upload's count is garbage, W1334 part M2's first
                   build of synth_rows_cfg2), and its attribute 1 is the data sync counter (omcid_mib.c mib_data_sync_set, the
                   build's read of the template's "2 0" line); ONU-G 256 #0 — every GEM port network CTP's Create and Set is
                   answered a processing error without it, so the line gets no service (omcid_me_datapath.c
                   omcid_gemctp_validate: its traffic management option), and the module's own traffic management option reads
                   0 (omcid_api_qos.c omcid_traffic_management_opt). A lookup with a fallback is no member (ONU2-G 257 #0 in
                   omcid_api_qos.c omci_api_priority_scale_get: the GEM block length without it).
  cell_instances() THE CELLS' — the instance of every coordinate of ident_cells.CORE (CLASS.ATTRIBUTE: the class's one instance,
                   0; CLASS.INSTANCE.ATTRIBUTE: that instance), COMPUTED from that tuple and listed nowhere else: every model
                   states those cells (lib_dist._model_ok) and the cell loop presents them on that instance, so a MIB without it
                   is a model stating a cell it never presents.
The 3-tuple shape of MANDATORY is read as it is by port_scoping/scripts/decode_compile_check.py (line T's: its per-row compile keeps
the rows of MANDATORY's classes beside a row compiled alone).

MODES (W1385, an addition): check(doc, modes=[NAME…]) — the model's own mode list (its table document's `modes`) — also checks
every row's `modes` and `not_uploaded_in` and `mib.modes`' names against it (a non-empty list of its names; `not_uploaded_in`
within the row's own modes) and that, in each mode, an id is given by ONE row of the class across rows of DIFFERENT mode lists
(a class whose rows hold in several modes: W1334 §5.3 "an id given by one row only"); modes=[] = the model HAS no modes: a row
or `mib.modes` naming one is refused. Without `modes` (None) none of the names is checked (the front ends' own call).

LIMITS: check() reads the document alone — it cannot see a `file` text's classes (so "a class in both" is the landing's check), a
table document's attribute sizes (a value's width is not checked against the class) or whether a decode's `per_unit` words are
right. It checks the shape, never the facts. The two checks that need a table document — a `model` row's uploaded attributes
under `values_not_decoded`, a row's class having a layout — are lib_dist.py's. The cell coordinates are those of the
ident_cells.py beside this file: a tree whose COORDS lacks one does not refuse it.
"""
import importlib.util
import json
import os
import re

FORMAT = 'mib-rows-1'
EVIDENCE_FORMAT = 'mib-evidence-1'
HEAD = ('format', 'model', 'oem', 'image', 'binary', 'sha256', 'image_sha256', 'mib')
MIB_MEMBERS = ('file', 'classes', 'not_created', 'not_decoded', 'values_not_decoded', 'configuration', 'builds', 'evidence',
               'modes', 'src')
ROWS = ('classes', 'not_created', 'not_decoded')   # what the compiled rows document carries: has_rows()
ROW_MEMBERS = ('class', 'ids', 'parents', 'modes', 'values', 'values_by_id', 'per_unit', 'not_uploaded', 'not_uploaded_in',
               'evidence', 'routine', 'address', 'rule', 'src')
NOT_CREATED_MEMBERS = ('class', 'when', 'address')
KINDS = ('product', 'operator', 'unit', 'assumed', 'module')
EVIDENCE = ('model', 'provisional')
ENGINE_OWNED = (11, 83, 262, 277, 278, 287, 288, 289, 329)
MODULE_MADE = (46, 48, 49, 50, 79, 303, 304)
HANDLED = (2, 5, 6, 7, 11, 24, 45, 46, 47, 48, 49, 50, 51, 52, 53, 78, 79, 83, 84, 89, 130, 131, 133, 134, 135, 136, 137, 157,
           158, 171, 256, 257, 262, 263, 264, 266, 267, 268, 272, 273, 274, 276, 277, 278, 280, 281, 287, 288, 289, 290, 296, 298,
           301, 302, 303, 304, 305, 309, 310, 311, 312, 321, 322, 329, 334, 336, 341, 343, 347, 349, 425, 441, 65282, 65528,
           65530, 65531)


def keeps(c):
    """the module keeps class c (the docstring's HANDLED): engine-owned, module-made, or a handler group's"""
    return c in ENGINE_OWNED or c in MODULE_MADE or c in HANDLED


# W1334 part M12 (W1420 ruling L1c): THE MODULE'S PLUG-IN UNIT TYPES — the ONE list of the types the module's classes take:
# a circuit pack's type (6.1) and a cardholder's actual / expected type (5.1, 5.2), which also takes 0 (an empty slot). Checked
# equal to the daemon's (src/omcid/omcid_me_equip.c cp_cp_type, and cp_plugin = 0 + it) by lib_dist.py --selftest. A row's value
# or a class default stating another type compiles only under the model's policy word cp_type_any (lib_dist.plugin_type_ok)
PLUGIN_TYPES = (22, 23, 24, 47, 48, 243, 244, 245, 246, 247, 248, 249, 32, 35, 37)
PLUGIN_ATTRS = {(5, 1): True, (5, 2): True, (6, 1): False}   # (class, attribute): 0 taken too (an empty slot)
# THE ENGINE'S, each with its site (the docstring's paragraph): ONU data — omcid_mib.c, the upload / upload-next / MIB reset /
# get-all-alarms' addressee and mib_data_sync_set; ONU-G — omcid_me_datapath.c omcid_gemctp_validate (a GEM port CTP refused
# without it), omcid_api_qos.c omcid_traffic_management_opt
MANDATORY = ((2, 0, "ONU data"), (256, 0, "ONU-G"))
OLD_TOKENS = {
    'per_id': 'values_by_id', 'runtime': 'per_unit', 'run_time': 'per_unit', 'uploaded': 'not_uploaded (its complement)',
    'object': 'the evidence document', 'records': 'the evidence document', 'masks': 'the evidence document',
    'sites': 'the evidence document', 'calls': 'the evidence document', 'count': 'the evidence document',
    'grade': 'the evidence document', 'handler': 'the evidence document', 'call': 'the evidence document',
    'words': 'the evidence document', 'not_decoded_why': 'the evidence document', 'uni_ids_under_the_model': 'ids',
    'requests_unknown': 'not written — the class tables state it',
}
_HEX = re.compile(r'^(?:[0-9a-f]{2})+$')
_IC = []


def ident_cells():
    """the ident_cells module beside this file (omci-utils-ng/src/presets/ident_cells.py), loaded once by its path"""
    if not _IC:
        p = os.path.join(os.path.dirname(os.path.realpath(__file__)), 'ident_cells.py')
        if not os.path.isfile(p):
            raise ImportError('mib_rows: no %s — the cell coordinates are read from the ident_cells.py beside this file' % p)
        spec = importlib.util.spec_from_file_location('ident_cells', p)
        m = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(m)
        _IC.append(m)
    return _IC[0]


def cell_instances():
    """THE CELLS' instances (W1334 §5.3 THE MECHANISM (b)): {(class, instance): [coordinate…]} of ident_cells.CORE, in CORE's
    order — CLASS.ATTRIBUTE names the class's one instance (0), CLASS.INSTANCE.ATTRIBUTE that instance"""
    out = {}
    for k in ident_cells().CORE:
        p = [int(x) for x in k.split('.')]
        out.setdefault((p[0], p[1] if len(p) == 3 else 0), []).append(k)
    return out


def mandatory():
    """THE INSTANCES THE MODULE'S OWN CODE NEEDS — the one list lib_dist.mandatory_missing reads: [(class, instance, what, why)],
    MANDATORY's (the engine's) in its order, then each instance of cell_instances() MANDATORY does not hold (the cells')"""
    out = [(c, i, '%s instance %d (ME %d)' % (n, i, c), 'the module\'s own code addresses it by a constant (mib_rows.MANDATORY)')
           for c, i, n in MANDATORY]
    for (c, i), ks in cell_instances().items():
        if not any((c, i) == (x[0], x[1]) for x in out):
            out.append((c, i, 'instance %d of ME %d' % (i, c), 'every model states the cell%s %s there (ident_cells.CORE) and the '
                        'cell loop presents %s on that instance' % ('s' if len(ks) > 1 else '', ', '.join(ks),
                                                                    'them' if len(ks) > 1 else 'it')))
    return out


def cell_coords(c, ids, attr):
    """the cell coordinates (ident_cells.COORDS) attribute ATTR of class C names on ids IDS ([id…], or 'parent' = any id)"""
    out = []
    for k in ident_cells().COORDS:
        p = k.split('.')
        if not (isinstance(c, int) and int(p[0]) == c and p[-1] == str(attr)):
            continue
        if len(p) == 2 or ids == 'parent' or (isinstance(ids, list) and int(p[1]) in ids):
            out.append(k)
    return sorted(out)


def split_cells(r, src):
    """(a copy of row R without its members at a cell coordinate, {COORD: CELL}) — each moved attribute as a cell in
    ident_cells' form ({"text"} / {"hex"} / {"v"} from a value, {"per_unit"} from a per_unit) with `src`; ValueError when a
    value is not one ident_cells.value() takes (a STOP: never stored in another form)"""
    ic = ident_cells()
    r = json.loads(json.dumps(r))
    cells = {}

    def put(coord, cell):
        cell = dict(cell, src=src)
        try:
            ic.value(coord, cell)
        except ic.Bad as e:
            raise ValueError('class %s: %s' % (r.get('class'), e))
        if coord in cells and cells[coord] != cell:
            raise ValueError('%s: two different cells' % coord)
        cells[coord] = cell

    def of_hex(coord, h):
        kind = ic.COORDS[coord][0]
        b = bytes.fromhex(h)
        if kind in ('num', 'flag'):
            return {'v': int.from_bytes(b, 'big')}
        if kind == 'bytes':
            return {'hex': h}
        t = b.rstrip(b'\0')
        if not all(0x20 <= x <= 0x7e for x in t):
            raise ValueError('%s: %s is not text' % (coord, h))
        return {'text': t.decode('ascii')}

    ids = r.get('ids')
    for m in ('values', 'per_unit'):
        d = r.get(m)
        for a in list(d or {}):
            cs = cell_coords(r.get('class'), ids, a)
            for coord in cs:
                put(coord, {'per_unit': d[a]} if m == 'per_unit' else of_hex(coord, d[a]))
            if cs:
                del d[a]
        if m in r and not r[m]:
            del r[m]
    vb = r.get('values_by_id')
    for i in list(vb or {}):
        for a in list(vb[i]):
            cs = cell_coords(r.get('class'), [int(i)], a)
            for coord in cs:
                put(coord, of_hex(coord, vb[i][a]))
            if cs:
                del vb[i][a]
        if not vb[i]:
            del vb[i]
    if 'values_by_id' in r and not r['values_by_id']:
        del r['values_by_id']
    return r, cells


def move_cells(rows):
    """(the rows without their members at a cell coordinate, {COORD: CELL} in coordinate order) — split_cells over a decode's
    rows, each cell's `src` the row's own words (routine, address, src or rule); ValueError on a value ident_cells does not take
    or on two rows giving one coordinate two cells"""
    out, cells = [], {}
    for r in rows:
        src = '%s %s — %s' % (r.get('routine'), r.get('address'), r.get('src') or r.get('rule'))
        r2, c2 = split_cells(r, src)
        for k, v in c2.items():
            if k in cells and {a: b for a, b in cells[k].items() if a != 'src'} != {a: b for a, b in v.items() if a != 'src'}:
                raise ValueError('%s: two rows give two cells' % k)
            cells.setdefault(k, v)
        out.append(r2)
    return out, {k: cells[k] for k in sorted(cells, key=lambda k: [int(x) for x in k.split('.')])}


def _attr_map(where, m, words=False):
    out = []
    if not isinstance(m, dict) or not m:
        return ['%s: a non-empty object {ATTR: %s}' % (where, 'WORDS' if words else 'hex')]
    for k, v in m.items():
        if not (isinstance(k, str) and k.isdigit() and 1 <= int(k) <= 16 and str(int(k)) == k):
            out.append('%s: attribute %r is not a decimal 1..16' % (where, k))
        if words:
            if not (isinstance(v, str) and v.strip()):
                out.append('%s attribute %s: words, not empty' % (where, k))
        elif not (isinstance(v, str) and _HEX.match(v)):
            out.append('%s attribute %s: %r is not lowercase hex of whole bytes' % (where, k, v))
    return out


def has_rows(mib):
    """W1416 (W1334 §5.3 THE SHAPE): the model HAS ROWS — its `mib` states `classes`, `not_created` or `not_decoded` as a class
    list (the members the compiled rows document carries; `{"not_decoded": WORDS}` is a model that knows nothing). The ONE test
    of what lib_dist.py compiles as a rows document — never a member of the decode's shape beside them"""
    return isinstance(mib, dict) and (any(k in mib for k in ROWS[:2]) or isinstance(mib.get('not_decoded'), list))


def check(doc, modes=None):
    """the ruled shape of a row document -> [problem…] (empty = it holds). Never raises on a bad document. modes: the model's
    own mode list ([] = it has none) — then the rows' and mib.modes' mode names and each mode's ids are checked too
    (check_modes)"""
    bad = [] if modes is None else check_modes(doc, modes)
    if not isinstance(doc, dict):
        return ['the document is not an object']
    for k in doc:
        if k not in HEAD:
            bad.append('top-level %r is not a member of a row document (%s)' % (k, ', '.join(HEAD)))
    if doc.get('format') != FORMAT:
        bad.append('format is %r, not %s' % (doc.get('format'), FORMAT))
    for k in ('model', 'oem', 'image'):
        if not (isinstance(doc.get(k), str) and doc[k]):
            bad.append('%s: missing' % k)
    mib = doc.get('mib')
    if not isinstance(mib, dict):
        return bad + ['mib: missing']
    for k in mib:
        if k not in MIB_MEMBERS:
            bad.append('mib.%s is not a member%s' % (k, ' (old shape: belongs in %s)' % OLD_TOKENS[k] if k in OLD_TOKENS else ''))
    if 'file' not in mib and 'classes' not in mib:
        bad.append('mib states neither file nor classes')
    if 'file' in mib and not (isinstance(mib['file'], str) and mib['file'].endswith('.ini')):
        bad.append('mib.file: a text of persona/ (NAME.ini)')
    rows = has_rows(mib)
    for k in ROWS:
        if k in mib and mib[k] == []:
            bad.append('mib.%s is empty — it states nothing: leave it out' % k)
    # W1416: what the MODEL is (configuration + builds: together, required with rows) and what speaks of ROWS (evidence,
    # values_not_decoded: only where there are rows / rows of classes)
    if rows and mib.get('evidence') not in EVIDENCE:
        bad.append('mib.evidence: one of %s' % ', '.join(EVIDENCE))
    if not rows and 'evidence' in mib:
        bad.append('mib.evidence beside no rows — it is the rows\' default word; a text is graded by its device entry')
    if not (isinstance(mib.get('src'), str) and mib['src'].strip()):
        bad.append('mib.src: missing')
    if rows or 'configuration' in mib or 'builds' in mib:
        if 'configuration' not in mib or 'builds' not in mib:
            said = [k for k in ('configuration', 'builds') if k in mib]
            bad.append('%s — the two say together what the model is (one build under one named configuration)%s' % (
                'mib.%s without mib.%s' % (said[0], 'builds' if said == ['configuration'] else 'configuration') if said else
                'mib.configuration and mib.builds missing', ', required with rows' if rows else ''))
        b = mib.get('builds')
        if 'builds' in mib and not (isinstance(b, list) and b and all(isinstance(x, str) and x for x in b)
                                    and len(set(b)) == len(b)):
            bad.append('mib.builds: a non-empty list of distinct build names')
        if 'configuration' in mib and not (isinstance(mib['configuration'], dict) and mib['configuration']):
            bad.append('mib.configuration: {INPUT: {v, kind, src}}, not empty')
    if 'values_not_decoded' in mib and not (isinstance(mib['values_not_decoded'], str) and mib['values_not_decoded'].strip()):
        bad.append('mib.values_not_decoded: words (what the decode read; what settles the rest), not empty')
    if 'values_not_decoded' in mib and not mib.get('classes'):
        bad.append('mib.values_not_decoded beside no classes — it says what the rows\' values leave unread')
    cfg = mib.get('configuration') if isinstance(mib.get('configuration'), dict) else {}
    mm = mib.get('modes') if 'modes' in mib else {}
    if 'modes' in mib and not (isinstance(mm, dict) and mm and all(isinstance(k, str) and k for k in mm)):
        bad.append('mib.modes: {MODE: {"not_known": WORDS[, "src"]}} naming at least one mode')
        mm = {}
    for name, v in mm.items():
        if not (isinstance(v, dict) and set(v) - {'src'} == {'not_known'} and isinstance(v['not_known'], str)
                and v['not_known'].strip() and isinstance(v.get('src', ''), str)):
            bad.append('mib.modes.%s: exactly {"not_known": words (what would settle it)[, "src"]}' % name)
    for name, inp in cfg.items():
        if not isinstance(inp, dict) or set(inp) not in ({'v', 'kind', 'src'}, {'not_known', 'kind', 'src'}):
            bad.append('mib.configuration.%s: exactly {v | not_known, kind, src} — one of v (the value read) and not_known '
                       '(words: what is known of it, what settles it)' % name)
            continue
        if 'not_known' in inp and not (isinstance(inp['not_known'], str) and inp['not_known'].strip()):
            bad.append('mib.configuration.%s: not_known is words (what is known of the input; what settles it), not empty' % name)
        if inp['kind'] not in KINDS:
            bad.append('mib.configuration.%s: kind %r is not one of %s' % (name, inp['kind'], ', '.join(KINDS)))
        if not (isinstance(inp['src'], str) and inp['src'].strip()):
            bad.append('mib.configuration.%s: src missing' % name)
    states = {}

    def state(c, s):
        if c in states and states[c] != s:
            bad.append('class %s is in two states (%s, %s)' % (c, states[c], s))
        states.setdefault(c, s)

    for e in mib.get('not_created', []):
        if not isinstance(e, dict) or set(e) - set(NOT_CREATED_MEMBERS) or not isinstance(e.get('class'), int) or \
                not (isinstance(e.get('when'), str) and e['when'].strip()):
            bad.append('not_created entry %r: exactly {class, when[, address]}' % (e if not isinstance(e, dict) else e.get('class'),))
            continue
        state(e['class'], 'not_created')
    nd = mib.get('not_decoded', [])
    if not (isinstance(nd, list) and all(isinstance(c, int) for c in nd)):
        bad.append('mib.not_decoded: [class…]')
        nd = []
    for c in nd:
        state(c, 'not_decoded')
    ev_of, ids_of = {}, {}
    for n, r in enumerate(mib.get('classes', [])):
        if not isinstance(r, dict):
            bad.append('row %d is not an object' % n)
            continue
        c = r.get('class')
        where = 'row %d (class %s)' % (n, c)
        for k in r:
            if k not in ROW_MEMBERS:
                bad.append('%s: %r is not a member%s' % (where, k, ' (old shape: %s)' % OLD_TOKENS[k] if k in OLD_TOKENS else ''))
        if not (isinstance(c, int) and 0 <= c <= 65535):
            bad.append('%s: class is not 0..65535' % where)
            continue
        state(c, 'rows')
        ids = r.get('ids')
        if ids == 'uni':
            bad.append('%s: "ids": "uni" is gone — "parent" with parents [{"class": 11}] / [{"class": 329}]' % where)
        elif ids == 'parent':
            ps = r.get('parents')
            if not (isinstance(ps, list) and ps):
                bad.append('%s: "parent" needs parents [{class[, except_ids]}…]' % where)
            else:
                for p in ps:
                    if not isinstance(p, dict) or set(p) - {'class', 'except_ids'} or not isinstance(p.get('class'), int):
                        bad.append('%s: a parent is exactly {class[, except_ids]}' % where)
                    elif 'except_ids' in p and not (isinstance(p['except_ids'], list) and
                                                    all(isinstance(i, int) for i in p['except_ids'])):
                        bad.append('%s: except_ids is [id…]' % where)
            for k in ('values_by_id',):
                if k in r:
                    bad.append('%s: %s on a "parent" row (no id is known before the parent)' % (where, k))
            if isinstance(r.get('not_uploaded'), list):
                bad.append('%s: not_uploaded on a "parent" row is true, never a list' % where)
        elif isinstance(ids, list) and ids and all(isinstance(i, int) and 0 <= i <= 65535 for i in ids):
            if len(set(ids)) != len(ids):
                bad.append('%s: ids repeat an id (a set: one object per id)' % where)
            if 'parents' in r:
                bad.append('%s: parents on a row with listed ids' % where)
            seen = ids_of.setdefault((c, tuple(r.get('modes') or ())), set())
            if seen & set(ids):
                bad.append('%s: id(s) %s given by two rows of the class' % (where, sorted(seen & set(ids))))
            seen |= set(ids)
        else:
            bad.append('%s: ids is [id…] (0..65535, not empty) or "parent"' % where)
        if 'modes' in r and not (isinstance(r['modes'], list) and r['modes'] and all(isinstance(m, str) for m in r['modes'])):
            bad.append('%s: modes is [NAME…]' % where)
        for k in ('modes', 'not_uploaded_in'):   # W1416: a statement cannot hold in a mode the model does not know
            nk = sorted(set(m for m in r.get(k) or [] if isinstance(m, str)) & set(mm)) if isinstance(r.get(k), list) else []
            if nk:
                bad.append('%s: %s names %s, stated not known (mib.modes) — no statement names a mode the model does not '
                           'know: one that names no mode loads there' % (where, k, ', '.join(nk)))
        if 'values' in r:
            bad += _attr_map(where + ' values', r['values'])
        if 'values_by_id' in r:
            v = r['values_by_id']
            if not (isinstance(v, dict) and v):
                bad.append('%s: values_by_id is {ID: {ATTR: hex}}' % where)
            else:
                for i, m in v.items():
                    if not (isinstance(i, str) and i.isdigit() and str(int(i)) == i):
                        bad.append('%s: values_by_id id %r is not decimal' % (where, i))
                    elif isinstance(ids, list) and int(i) not in ids:
                        bad.append('%s: values_by_id names id %s, not one of the row\'s' % (where, i))
                    bad += _attr_map('%s values_by_id %s' % (where, i), m)
        if 'per_unit' in r:
            bad += _attr_map(where + ' per_unit', r['per_unit'], words=True)
            stated = set((r.get('values') or {})) | set(a for m in (r.get('values_by_id') or {}).values() for a in m)
            if isinstance(r['per_unit'], dict) and stated & set(r['per_unit']):
                bad.append('%s: attribute(s) %s both per unit and stated' % (where, sorted(stated & set(r['per_unit']))))
        at = []
        for m in ('values', 'per_unit'):
            if isinstance(r.get(m), dict):
                at += [x for a in r[m] for x in cell_coords(c, ids, a)]
        if isinstance(r.get('values_by_id'), dict):
            at += [x for i, m in r['values_by_id'].items() if isinstance(i, str) and i.isdigit() and isinstance(m, dict)
                   for a in m for x in cell_coords(c, [int(i)], a)]
        if at:
            bad.append('%s: attribute(s) at the cell coordinate(s) %s — a row names no cell (the cell is the one carrier: the '
                       'evidence document\'s cells)' % (where, ', '.join(sorted(set(at)))))
        if c in ENGINE_OWNED and ('values' in r or 'values_by_id' in r):
            bad.append('%s: an engine-owned class carries no values (its OEM values go to the evidence document)' % where)
        if 'not_uploaded' in r:
            nu = r['not_uploaded']
            if nu is True:
                pass
            elif isinstance(nu, list) and nu and isinstance(ids, list) and all(isinstance(i, int) and i in ids for i in nu):
                if len(nu) == len(ids):
                    bad.append('%s: not_uploaded lists every id — write true' % where)
            else:
                bad.append('%s: not_uploaded is true or [id…] of the row\'s ids' % where)
        if 'not_uploaded_in' in r and 'not_uploaded' not in r:
            bad.append('%s: not_uploaded_in without not_uploaded' % where)
        ev = r.get('evidence', mib.get('evidence'))
        if ev not in EVIDENCE:
            bad.append('%s: evidence %r' % (where, ev))
        if c in ev_of and ev_of[c] != ev:
            bad.append('class %s: its rows carry two evidence words (%s, %s) — every row of one class the same' % (c, ev_of[c], ev))
        ev_of.setdefault(c, ev)
        for k in ('routine', 'address', 'rule'):
            if not (isinstance(r.get(k), str) and r[k].strip()):
                bad.append('%s: %s missing' % (where, k))
    return bad


def check_modes(doc, modes):
    """[problem…] of the mode-conditioned rows of a row document against the model's mode list (W1385): `modes` and
    `not_uploaded_in` name only those modes (not_uploaded_in within the row's own), and in each mode an id of a class is given
    by one row only, whatever the rows' mode lists; `mib.modes` names only those modes. modes=[]: the model has none — a row's
    `modes` / `not_uploaded_in` and `mib.modes` are refused"""
    bad = []
    names = list(modes)
    if not (all(isinstance(m, str) and m for m in names) and len(set(names)) == len(names)):
        return ['the model\'s mode list is not [NAME…] of distinct names']
    mib = doc.get('mib') if isinstance(doc, dict) else None
    rows = mib.get('classes', []) if isinstance(mib, dict) else []
    mm = mib.get('modes') if isinstance(mib, dict) else None
    if isinstance(mm, dict) and set(mm) - set(names):
        bad.append('mib.modes names %s, not one of the model\'s modes (%s)' % (', '.join(sorted(set(mm) - set(names))),
                                                                                ', '.join(names) or 'none'))
    if not names:
        for n, r in enumerate(rows if isinstance(rows, list) else []):
            if isinstance(r, dict) and ('modes' in r or 'not_uploaded_in' in r):
                bad.append('row %d (class %s): names modes and the model has none (no mode list of its own or of its table '
                           'document)' % (n, r.get('class')))
        return bad
    given = {}
    for n, r in enumerate(rows if isinstance(rows, list) else []):
        if not isinstance(r, dict):
            continue
        where = 'row %d (class %s)' % (n, r.get('class'))
        ms = r.get('modes', names)
        if not (isinstance(ms, list) and ms and set(ms) <= set(names) and len(set(ms)) == len(ms)):
            bad.append('%s: modes %r are not names of the model\'s modes %s' % (where, ms, names))
            continue
        if 'not_uploaded_in' in r:
            nu = r['not_uploaded_in']
            if not (isinstance(nu, list) and nu and set(nu) <= set(ms) and len(set(nu)) == len(nu)):
                bad.append('%s: not_uploaded_in %r is not a list of the row\'s own modes %s' % (where, nu, ms))
        if isinstance(r.get('ids'), list):
            for m in ms:
                for i in r['ids']:
                    k = (r.get('class'), m, i)
                    if k in given and given[k] != n:
                        bad.append('%s: id %s given by two rows of the class in mode %s' % (where, i, m))
                    given.setdefault(k, n)
    return bad


def row(c, ids, routine, address, rule, src=None, **kw):
    """a row with its members in the ruled order (kw: parents, modes, values, values_by_id, per_unit, not_uploaded,
    not_uploaded_in, evidence) — an unknown keyword is refused"""
    bad = set(kw) - set(ROW_MEMBERS)
    if bad:
        raise ValueError('not a row member: %s' % ', '.join(sorted(bad)))
    r = {'class': c, 'ids': ids}
    for k in ROW_MEMBERS[2:]:
        v = {'routine': routine, 'address': address, 'rule': rule, 'src': src}.get(k, kw.get(k))
        if v is not None and v != {} and v != []:
            r[k] = v
    return r


def not_uploaded_of(ids, uploaded):
    """the complement of an `uploaded` list: None (all uploaded), True (none) or the ids withheld"""
    nu = [i for i in ids if i not in set(uploaded)]
    if not nu:
        return None
    return True if len(nu) == len(ids) else nu


def dumps(doc):
    """one key per line at the top and in mib, one row / entry / input / cell per line — stable, diffable"""
    def j(v):
        return json.dumps(v, ensure_ascii=False, separators=(', ', ': '))

    def block(d, ind):
        lines, keys = [], list(d)
        for k in keys:
            v, comma = d[k], (',' if k != keys[-1] else '')
            if k == 'mib' and isinstance(v, dict):
                lines.append('%s%s: {' % (ind, j(k)))
                lines += block(v, ind + '  ')
                lines.append('%s}%s' % (ind, comma))
            elif isinstance(v, list) and v and isinstance(v[0], dict) or k in ('configuration', 'cells') and isinstance(v, dict) and v:
                items = list(v.items()) if isinstance(v, dict) else v
                op, cl = ('{', '}') if isinstance(v, dict) else ('[', ']')
                lines.append('%s%s: %s' % (ind, j(k), op))
                body = ['%s  %s: %s' % (ind, j(a), j(b)) for a, b in items] if isinstance(v, dict) else \
                       ['%s  %s' % (ind, j(x)) for x in items]
                lines.append(',\n'.join(body))
                lines.append('%s%s%s' % (ind, cl, comma))
            else:
                lines.append('%s%s: %s%s' % (ind, j(k), j(v), comma))
        return lines
    return '\n'.join(['{'] + block(doc, '  ') + ['}']) + '\n'


def selftest():
    """the shape's own clauses: a good document holds; each old-shape token and each broken rule is refused -> [(why, ok)]"""
    good = {'format': FORMAT, 'model': 'm', 'oem': 'o', 'image': 'b', 'mib': {
        'configuration': {'card_list': {'v': [[24, 1, 1]], 'kind': 'product', 'src': 's'}},
        'builds': ['b'], 'evidence': 'provisional', 'src': 's', 'values_not_decoded': 'the decode read only the ids',
        'classes': [row(256, [0], 'r', '0x1', 'one', values={'5': '00'}, per_unit={'3': 'the unit\'s serial'}),
                    row(262, [0x8000, 0x8001], 'r', '0x2', 'k', not_uploaded=[0x8000]),
                    row(46, 'parent', 'r', '0x3', 'beside 45', parents=[{'class': 45}]),
                    row(264, 'parent', 'r', '0x4', 'beside the UNI', parents=[{'class': 11}, {'class': 329}]),
                    row(160, [0], 'r', '0x5', 'one'),
                    row(5, [257, 270], 'r', '0x6', 'slot', values_by_id={'257': {'1': '18'}})],
        'not_created': [{'class': 53, 'when': 'w', 'address': '0x7'}], 'not_decoded': [48]}}
    out = [('a good row document holds', check(good) == [])]
    import copy as _c
    gk = _c.deepcopy(good)
    gk['mib']['configuration']['major'] = {'not_known': 'not 0xa9; the board\'s record settles it', 'kind': 'product', 'src': 's'}
    out.append(('an input stated not_known (words, no v) holds', check(gk) == []))

    def mut(why, f, needle):
        import copy
        d = copy.deepcopy(good)
        f(d)
        got = check(d)
        out.append(('refused: ' + why, any(needle in g for g in got)))

    rows = lambda d: d['mib']['classes']
    mut('"ids": "uni"', lambda d: rows(d)[3].update(ids='uni'), '"uni" is gone')
    mut('per_id', lambda d: rows(d)[5].update(per_id={'0x0101': {'1': '18'}}), "'per_id' is not a member (old shape: values_by_id")
    mut('runtime', lambda d: rows(d)[0].update(runtime={'1': 'w'}), "'runtime' is not a member (old shape: per_unit")
    mut('run_time', lambda d: rows(d)[0].update(run_time={'1': 'w'}), "'run_time' is not a member")
    mut('uploaded', lambda d: rows(d)[1].update(uploaded=[0x8001]), "'uploaded' is not a member (old shape: not_uploaded")
    for k in ('object', 'records', 'masks', 'sites', 'calls', 'count', 'grade'):
        mut(k, lambda d, k=k: rows(d)[0].update({k: 1}), "%r is not a member (old shape: the evidence document" % k)
    mut('a parent with handler / call', lambda d: rows(d)[2]['parents'][0].update(handler='h'), 'a parent is exactly')
    mut('words at mib level', lambda d: d['mib'].update(words='w'), 'mib.words is not a member')
    mut('a configuration as a word', lambda d: d['mib'].update(configuration='mosuserconfig_BR'), 'mib.configuration')
    mut('an input without its kind', lambda d: d['mib']['configuration']['card_list'].pop('kind'), 'exactly {v | not_known')
    # W1407 (T1): an input the decode bounds without reading it states not_known WORDS in place of v — exactly one of the two
    nk = {'not_known': 'not 0xa9 (read off one stored count); the board\'s record decoded settles it', 'kind': 'product',
          'src': 's'}
    mut('an input with v AND not_known', lambda d: d['mib']['configuration'].update(major=dict(nk, v=0xa9)),
        'mib.configuration.major: exactly {v | not_known')
    mut('an input with neither v nor not_known', lambda d: d['mib']['configuration'].update(
        major={'kind': 'product', 'src': 's'}), 'mib.configuration.major: exactly {v | not_known')
    mut('an empty not_known', lambda d: d['mib']['configuration'].update(major=dict(nk, not_known=' ')),
        'mib.configuration.major: not_known is words')
    mut('a not_known that is not words', lambda d: d['mib']['configuration'].update(major=dict(nk, not_known=0)),
        'mib.configuration.major: not_known is words')
    mut('a not_known input of an unknown kind', lambda d: d['mib']['configuration'].update(major=dict(nk, kind='eeprom')),
        "kind 'eeprom'")
    mut('an unknown kind', lambda d: d['mib']['configuration']['card_list'].update(kind='firmware'), "kind 'firmware'")
    mut('an id given twice', lambda d: rows(d)[1].update(ids=[0x8000, 0x8000]), 'repeat an id')
    mut('hex ids', lambda d: rows(d)[1].update(ids=['0x8000']), 'ids is [id…]')
    mut('hex id key in values_by_id', lambda d: rows(d)[5].update(values_by_id={'0x0101': {'1': '18'}}), 'is not decimal')
    mut('a class in two states', lambda d: d['mib']['not_decoded'].append(256), 'two states')
    mut('two evidence words in one class', lambda d: rows(d).append(row(262, [0x8002], 'r', 'a', 'k', evidence='model')),
        'two evidence words')
    mut('not_uploaded_in alone', lambda d: rows(d)[0].update(not_uploaded_in=['x']), 'not_uploaded_in without')
    mut('an engine-owned row with values', lambda d: rows(d)[1].update(values={'1': '00ff'}), 'engine-owned')
    mut('an LCT UNI row (83) with a value', lambda d: rows(d).append(row(83, [0x0501], 'r', '0xa', 'slot 5', values={'1': '00'})),
        'engine-owned')
    mut('an LCT UNI row (83) with values_by_id',
        lambda d: rows(d).append(row(83, [0x0501], 'r', '0xa', 'slot 5', values_by_id={'1281': {'1': '00'}})), 'engine-owned')
    mut('per unit and stated', lambda d: rows(d)[0]['per_unit'].update({'5': 'w'}), 'both per unit and stated')
    mut('the old format', lambda d: d.update(format='mib-classes-1'), 'format is')
    # W1394 (W1334 §5.3 3b as restated by W1389): values_not_decoded is words; requests_unknown refused by name; no cell
    mut('values_not_decoded empty', lambda d: d['mib'].update(values_not_decoded=' '), 'mib.values_not_decoded: words')
    mut('values_not_decoded not words', lambda d: d['mib'].update(values_not_decoded=True), 'mib.values_not_decoded: words')
    mut('requests_unknown', lambda d: rows(d)[4].update(requests_unknown=True),
        "'requests_unknown' is not a member (old shape: not written — the class tables state it")
    mut('a value at a cell coordinate (256.4)', lambda d: rows(d)[0]['values'].update({'4': '02'}),
        'at the cell coordinate(s) 256.4')
    mut('per_unit at cell coordinates (7.I.1)', lambda d: rows(d).append(row(7, [0, 1], 'r', '0x9', 'two', per_unit={'1': 'w'})),
        'at the cell coordinate(s) 7.0.1, 7.1.1')
    mut('values_by_id at a cell coordinate (7.1.2)',
        lambda d: rows(d).append(row(7, [0, 1], 'r', '0x9', 'two', values_by_id={'1': {'2': '01'}})),
        'at the cell coordinate(s) 7.1.2')
    import copy
    sc = copy.deepcopy(good)
    rows(sc)[0]['values'].update({'4': '02', '2': '56312e300000'})
    rows(sc).append(row(7, [0, 1], 'r', '0x9', 'two', per_unit={'1': 'the version', '8': 'w'}))
    rows(sc)[:], cells = move_cells(rows(sc))
    out.append(('move_cells moves every cell attribute into ident_cells\' form, in coordinate order, and the rows then hold',
                check(sc) == [] and [(k, {a: b for a, b in v.items() if a != 'src'}) for k, v in cells.items()] ==
                [('7.0.1', {'per_unit': 'the version'}), ('7.1.1', {'per_unit': 'the version'}), ('256.2', {'text': 'V1.0'}),
                 ('256.4', {'v': 2})] and cells['256.4']['src'] == 'r 0x1 — one'
                and rows(sc)[0]['values'] == {'5': '00'} and rows(sc)[-1]['per_unit'] == {'8': 'w'}))
    try:
        split_cells(row(256, [0], 'r', '0x1', 'one', values={'1': '0001ff41'}), 'src')
        out.append(('split_cells refuses a value ident_cells does not take', False))
    except ValueError:
        out.append(('split_cells refuses a value ident_cells does not take', True))
    # the mode-conditioned rows (W1385): checked only against the model's mode list
    md = copy.deepcopy(good)
    rows(md).append(row(2, [0], 'r', '0x8', 'one', modes=['huawei'], not_uploaded=True, not_uploaded_in=['huawei']))
    out.append(('a mode-conditioned row holds against the model\'s modes', check(md, ['third_party', 'huawei']) == []))
    out.append(('without a mode list nothing of the modes is checked', check(md) == []))
    for why, f, needle in (
            ('a mode the model lacks', lambda d: rows(d)[-1].update(modes=['dasan']), 'are not names of the model'),
            ('not_uploaded_in outside the row\'s modes', lambda d: rows(d)[-1].update(not_uploaded_in=['third_party']),
             'not_uploaded_in'),
            ('an id given by two rows in one mode', lambda d: rows(d).append(row(2, [0], 'r', '0x9', 'one')),
             'given by two rows of the class in mode huawei')):
        d = copy.deepcopy(md)
        f(d)
        out.append(('refused with the modes: ' + why, any(needle in g for g in check(d, ['third_party', 'huawei']))))
    out += selftest_shape(good)
    out += selftest_mandatory()
    return out


# W1334 §5.8 part M1c (2): THE INSTANCES THE MODULE'S OWN CODE NEEDS, the known answer by hand — the engine's 2 #0 and 256 #0, then
# the cells' 257 #0, 7 #0, 7 #1 (256 #0 is both: listed once, the engine's); the refusals by name are lib_dist.py's selftest
MANDATORY_KNOWN = [(2, 0), (256, 0), (257, 0), (7, 0), (7, 1)]


def selftest_mandatory():
    """mandatory()'s known answer, the cells' instances it computes from ident_cells.CORE, and its two MUTANTS (the engine's table
    not asked; the cells' instances not asked) — each moves the known answer -> [(why, ok)]"""
    out = []
    got = mandatory()
    ci = cell_instances()
    out.append(('mandatory: the engine\'s 2 #0 and 256 #0, then the cells\' 257 #0, 7 #0, 7 #1 (256 #0 once)',
                [(c, i) for c, i, _, _ in got] == MANDATORY_KNOWN))
    out.append(('cell_instances: CLASS.ATTRIBUTE -> instance 0, CLASS.INSTANCE.ATTRIBUTE -> that instance, every CORE coordinate',
                ci.get((257, 0)) == ['257.1', '257.2'] and ci.get((7, 1)) == ['7.1.1', '7.1.2', '7.1.3', '7.1.4'] and
                sorted(k for ks in ci.values() for k in ks) == sorted(ident_cells().CORE)))
    out.append(('mandatory: each instance says why (the engine\'s site table; the cells it presents)',
                'mib_rows.MANDATORY' in got[1][3] and '257.1, 257.2' in got[2][3]))
    src = open(os.path.realpath(__file__), encoding='utf-8').read()
    for why, needle, repl in (
            ('the engine\'s table not asked', '           for c, i, n in MANDATORY]\n', '           for c, i, n in ()]\n'),
            ('the cells\' instances not asked', '    for (c, i), ks in cell_instances().items():\n',
             '    for (c, i), ks in {}.items():\n')):
        ok = src.count(needle) == 1
        if ok:
            ns = {'__name__': 'mib_rows_mutant', '__file__': os.path.realpath(__file__)}
            exec(compile(src.replace(needle, repl), 'mib_rows_mutant', 'exec'), ns)
            ok = [(c, i) for c, i, _, _ in ns['mandatory']()] != MANDATORY_KNOWN
        out.append(('mutant \'%s\' moves mandatory()\'s known answer' % why, ok))
    return out


def selftest_shape(good):
    """W1416 (W1334 §5.3 THE SHAPE): ONE shape on a text as on rows — each rule a right form that holds, a wrong one refused by
    its words, and a MUTANT of this module (the rule taken out of a copy: its wrong form then holds, or its right form is
    refused) -> [(why, ok)]"""
    import copy
    out = []
    text = {'format': FORMAT, 'model': 'm', 'oem': 'o', 'image': 'b', 'mib': {'file': 'm.ini', 'src': 's'}}
    cfg = {'board': {'v': 'b1', 'kind': 'product', 'src': 's'}}
    nk = {'b': {'not_known': 'the mode b upload, not read', 'src': 's'}}

    def doc(base, **mib):
        d = copy.deepcopy(base)
        for k, v in mib.items():
            if v is None:
                d['mib'].pop(k, None)
            else:
                d['mib'][k] = v
        return d
    nkrows = doc(good, modes=nk)
    nkrows['mib']['classes'].append(row(65400, [1], 'r', '0xa', 'mode a', modes=['a']))
    nu = copy.deepcopy(nkrows)
    nu['mib']['classes'][0].update(not_uploaded=True, not_uploaded_in=['b'])
    cases = [   # (why, the document, the model's modes or None, the refusal's words — None: it holds)
        ('a text alone', text, None, None),
        ('a text with configuration and builds', doc(text, configuration=cfg, builds=['b']), None, None),
        ('a text with configuration, builds and a mode not known', doc(text, configuration=cfg, builds=['b'], modes=nk),
         ['a', 'b'], None),
        ('rows with a mode not known (a row of the mode known)', nkrows, ['a', 'b'], None),
        ('a text with configuration alone', doc(text, configuration=cfg), None, 'mib.configuration without mib.builds'),
        ('a text with builds alone', doc(text, builds=['b']), None, 'mib.builds without mib.configuration'),
        ('rows without configuration and builds', doc(good, configuration=None, builds=None), None,
         'mib.configuration and mib.builds missing'),
        ('rows without builds', doc(good, builds=None), None, 'mib.configuration without mib.builds'),
        ('evidence on a text', doc(text, evidence='model'), None, 'mib.evidence beside no rows'),
        ('rows without evidence', doc(good, evidence=None), None, 'mib.evidence: one of'),
        ('values_not_decoded on a text', doc(text, values_not_decoded='w'), None, 'values_not_decoded beside no classes'),
        ('values_not_decoded beside not_created alone', doc(text, not_created=[{'class': 53, 'when': 'w'}],
                                                             configuration=cfg, builds=['b'], evidence='model',
                                                             values_not_decoded='w'), None,
         'values_not_decoded beside no classes'),
        ('an empty classes list', doc(text, classes=[], configuration=cfg, builds=['b'], evidence='model'), None,
         'mib.classes is empty'),
        ('an empty not_created list', doc(good, not_created=[]), None, 'mib.not_created is empty'),
        ('an empty not_decoded list', doc(good, not_decoded=[]), None, 'mib.not_decoded is empty'),
        ('a row naming a mode stated not known', doc(nkrows, modes={'a': nk['b']}), ['a', 'b'],
         'modes names a, stated not known'),
        ('a row\'s not_uploaded_in naming a mode stated not known', nu, None, 'not_uploaded_in names b, stated not known'),
        ('mib.modes naming a mode the model lacks', doc(text, modes={'c': nk['b']}), ['a', 'b'],
         'mib.modes names c, not one of the model\'s modes'),
        ('mib.modes on a model with no modes', doc(text, modes=nk), [], 'mib.modes names b, not one of'),
        ('a row naming modes on a model with none', nkrows, [], 'names modes and the model has none'),
        ('a mode stated not known without words', doc(text, modes={'b': {'not_known': ' '}}), None,
         'mib.modes.b: exactly {"not_known"'),
        ('a mode stated not known with another member', doc(text, modes={'b': dict(nk['b'], v=1)}), None,
         'mib.modes.b: exactly {"not_known"'),
    ]
    for why, d, ms, needle in cases:
        got = check(d, ms)
        ok = got == [] if needle is None else any(needle in g for g in got)
        out.append(('%s: %s' % ('holds' if needle is None else 'refused', why), ok))
    out.append(('has_rows: rows, not_created, a not_decoded list — never configuration, builds or a mode not known',
                [has_rows(x) for x in ({'file': 'f', 'configuration': cfg, 'builds': ['b'], 'modes': nk}, {'not_decoded': 'w'},
                                       {'not_decoded': [48]}, {'not_created': [{'class': 53, 'when': 'w'}]},
                                       {'classes': [{}]})] == [False, False, True, True, True]))
    # the mutants: each rule taken out of a copy of this module — its case's verdict moves
    src = open(os.path.realpath(__file__), encoding='utf-8').read()
    by = {c[0]: c for c in cases}
    for why, needle, repl, case in (
            ('the pair stated one without the other', "        if 'configuration' not in mib or 'builds' not in mib:\n",
             '        if False:\n', 'a text with configuration alone'),
            ('rows not required to state the pair', "    if rows or 'configuration' in mib or 'builds' in mib:\n",
             "    if 'configuration' in mib or 'builds' in mib:\n", 'rows without configuration and builds'),
            ('evidence taken on a text', "    if not rows and 'evidence' in mib:\n", '    if False:\n', 'evidence on a text'),
            ('evidence not required with rows', "    if rows and mib.get('evidence') not in EVIDENCE:\n", '    if False:\n',
             'rows without evidence'),
            ('values_not_decoded taken beside no classes', "    if 'values_not_decoded' in mib and not mib.get('classes'):\n",
             '    if False:\n', 'values_not_decoded on a text'),
            ('an empty list taken', "        if k in mib and mib[k] == []:\n", '        if False:\n', 'an empty not_created list'),
            ('a row naming a mode stated not known taken', '            if nk:\n', '            if False:\n',
             'a row naming a mode stated not known'),
            ('mib.modes taken over any mode', "    if isinstance(mm, dict) and set(mm) - set(names):\n", '    if False:\n',
             'mib.modes naming a mode the model lacks'),
            ('a row naming modes taken where the model has none',
             "            if isinstance(r, dict) and ('modes' in r or 'not_uploaded_in' in r):\n", '            if False:\n',
             'a row naming modes on a model with none'),
            ('a mode stated not known taken without words',
             "        if not (isinstance(v, dict) and set(v) - {'src'} == {'not_known'} and isinstance(v['not_known'], str)\n",
             '        if False and not (isinstance(v, dict)\n', 'a mode stated not known without words'),
            ('has_rows counting configuration (a text given rows)',
             "    return isinstance(mib, dict) and (any(k in mib for k in ROWS[:2]) or isinstance(mib.get('not_decoded'), list))\n",
             "    return isinstance(mib, dict) and (any(k in mib for k in ROWS[:2] + ('configuration',)) or "
             "isinstance(mib.get('not_decoded'), list))\n", 'a text with configuration and builds')):
        ok = src.count(needle) == 1
        if ok:
            ns = {'__name__': 'mib_rows_mutant', '__file__': os.path.realpath(__file__)}
            exec(compile(src.replace(needle, repl), 'mib_rows_mutant', 'exec'), ns)
            _, d, ms, want = by[case]
            got = ns['check'](d, ms)
            ok = got != [] if want is None else not any(want in g for g in got)   # (the right form refused / the wrong held)
        out.append(('mutant \'%s\' moves its case (%s)' % (why, case), ok))
    return out


if __name__ == '__main__':
    import sys
    if sys.argv[1:] == ['--selftest']:
        res = selftest()
        for why, ok in res:
            print('  %-4s %s' % ('PASS' if ok else 'FAIL', why))
        nbad = sum(1 for _, ok in res if not ok)
        print('mib_rows selftest: %s (%d cases, %d fail)' % ('PASSED' if not nbad else 'FAILED', len(res), nbad))
        sys.exit(1 if nbad else 0)
    if sys.argv[1:] in (['-h'], ['--help']):
        print(__doc__.strip())
        sys.exit(0)
    print('mib_rows: unknown arguments %s — the one command line is --selftest' % ' '.join(sys.argv[1:]), file=sys.stderr)
    sys.exit(2)
