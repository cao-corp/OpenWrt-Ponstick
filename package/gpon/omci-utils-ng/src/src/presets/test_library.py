#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""test_library.py — the checks of the persona library's DATA (W1189 §4 D; TASKS #486 P6; W1334: the source of W1333 §4): the
source compiled as lib_dist.py compiles it (format 4 — each device read as its entry and its model together, lib_dist.views —, provenance included) AND the source documents themselves (models/,
devices.d/, engines.json, labels.json — published, so scanned too).

    test_library.py [--gpon-config FILE]     rc 0 all pass · 1 a failure · 2 BROKEN PROBE (a mutant passed, an input missing)

1. LABEL DEVICES (labels.json, gen_labels.py's), as compiled: only the members a label device has (name, label, evidence,
   family, cells, operators, uni_type, src, note); evidence provisional; no match list (only the owner's
   pick chooses one); a src; no equipment id only with a note saying why. Every device's label is unique in the whole library (the picker must tell them
   apart) and is 1-80 bytes (the loader's bound). UNVERIFIED (#595 W770): a source starting "UNVERIFIED" is said in the label
   too, and only then.
2. WIDTHS AND GRAMMAR of every device's label cells (format 4's `cells`, W1334 §5.5), as the unit takes them (config_onu /
   LuCI's validators, tools/gpon.js vIdent + vSafe): 256.1 vendor id 4 bytes, 257.1 equipment id <= 20 (ONU2-G), 256.2 ONT
   version <= 14 (ONU-G); a software image's version (7.I.1) without the picture's flags is text of <= 14 bytes and only the
   characters vSafe allows; printable ASCII, no blank at either end, no quote or backslash; every cell one of ident_cells'
   states. The vendor id (256.1): a LABEL device holds it as a text (it is made from it); a model device holds it in ANY state
   of the cell contract — a value, per unit or not known (W1334 §5.8 part M13, W1421 C3 (a): ident_cells, the one checker,
   judges the state; per unit or not known, the owner's own value is presented, else the module's). 257.2 an OMCC version omcid knows (any other is reported to the OLT as 0x82); uni_type pptp | veip; operators 1-16 names of <= 40 bytes. lines: operator <= 40,
   country two capital letters, olt_vendor 4 bytes, image, src. router_advice: a kind of W1189 §1.2's CLOSED list with that
   kind's own keys only, required a boolean, evidence a grade, lines a count. A device whose dying_gasp is false names its
   evidence (dying_gasp_src: W1092's rule — checked HERE, where the provenance lives; the unit's file carries none, so the
   loader cannot, W1189 §1.2). A `model` device states evidence_from (W1208: 1-2 distinct of firmware, recording), and any
   device that states it names its source (evidence_from_src).
3. ⛔ NO PERSONAL VALUE: every string of the merged library (keys included) is scanned for a GPON serial (4 letters + 8 hex
   digits, as one word), 16 or more hex digits in a row, a MAC with separators and a 12-hex-digit word; a key named like serial /
   password / mac / oui / loid / key is refused — a MEMBER's name: the name of a decode's configuration INPUT (a key directly
   under a model's `mib.configuration`, W1421 C3 (c)) is not judged by it, and every string of the input, its name included,
   still goes through the value scans above. A byte field (a cell's `hex` value: a version, a product code, an image hash;
   a row's attribute bytes, W1334 §5.3 3b) is decoded and its text scanned instead — so a unit's MAC or serial held as raw
   bytes in a row value is NOT seen here (the decode's front end withholds those: a per-unit value is `per_unit` words). TWO narrow exemptions: an ONT version that is a Nokia part number (3FE + 5 digits + 4 letters A-F), and an OEM
   table's sha256 (W1299: the content hash of a public table document, oem_tables.sha256).
4. NAME STABILITY: gen_labels.name_of() over labels.json's own devices gives their names (a rule change that would move a name
   fails here, without the sources); every name a-z0-9_ <= 24, the vendor's code first.
5. QUIRKS (quirks.json, the KPI of W1189 §5 T2): every quirk word the library uses is a row, every row's `added_for` entry uses
   its word; the count of words per entry is printed.
6. (FD14, #526 W681) the image's DEFAULT gpon config (--gpon-config) sets no LOID and no logical / LOID password.
7. THE SOURCE (W1334; W1327 S5): every VALUE cell of a model document names its source (its own `src`, else the identity
   section's), so do its service point, its MIB text and its table document; rule 3 runs over every source document too (a
   per-unit / not-known cell's words never reach the compiled library).
8. MUTANTS: each rule above must refuse a copy with one planted violation — a check that cannot fail is BROKEN PROBE.
9. (W1440 S1, ONE PRESENTATION) AN AUTOMATIC DEVICE HOLDS NO PROVISIONAL STATEMENT: a device the identity applies (evidence model
   | maker, a match list) whose model document states anything of evidence provisional is refused — since S1 such a statement
   is in force for nobody (omcid_profile.c layers_set: only a by-name-only device consents; the owner's +model.KIND applies one),
   so it is dead weight. AUTO_PROVISIONAL_DEBT is the register of today's exceptions, each with its count of provisional
   statements and its reason: a device off it, a count that moved, or a row that no longer applies (not automatic, nothing
   provisional) is a FAIL — the register is changed by hand, in the commit that changes the device.
The re-derivation from the sources is gen_labels.py --check; the joins (names, families, templates, one entry per box) and the
format-2 view are lib_dist.py's (--selftest); that the loader takes the result is make test-omcid-persona's.
"""
import argparse
import copy
import json
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import gen_labels  # noqa: E402
import ident_cells  # noqa: E402
import lib_dist  # noqa: E402

# the OMCC versions omcid knows (src/omcid omcid_omcc_known: 0x80-0x86, 0x96, 0xA0-0xA4, 0xB0-0xB4); any other is reported
# to the OLT as 0x82 (stock2's default arm), so an entry carrying one would not send what it names
OMCC_KNOWN = set(range(0x80, 0x87)) | {0x96} | set(range(0xA0, 0xA5)) | set(range(0xB0, 0xB5))
LABEL_KEYS = {'name', 'label', 'evidence', 'family', 'cells', 'cells_src', 'operators', 'uni_type', 'src', 'note'}
# the label cells (format 4's `cells`, W1334 §5.5) by coordinate: their option, their width in bytes
WIDTH = {'256.1': ('vendor_id', 4, 4), '257.1': ('equipment_id', 1, 20), '256.2': ('ont_version', 1, 14)}
SAFE = re.compile(r'^[A-Za-z0-9._@:+=%,/^-]*$')          # tools/gpon.js SAFE (vSafe: the omcid_version field)
MODEL_NOTE = re.compile(r'equipment id', re.I)
# W1189 §1.2: router_advice kinds — the CLOSED list, each with its own keys
ADVICE = {'wan_vlan': {'vid', 'tagged'}, 'wan_proto': {'proto'}, 'dhcp_vendor_class': {'text'}, 'dhcp_client_id': {'form'},
          'wan_mac_gateway': set(), 'igmp_version': {'v'}, 'mtu': {'bytes'}}
ADVICE_COMMON = {'kind', 'required', 'evidence', 'lines'}
GRADES = ('model', 'maker', 'provisional')
EVIDENCE_FROM = ('firmware', 'recording')                # src/omcid/omcid_library.c EVFROM_WORDS (W1208)
LINE_KEYS = {'operator', 'country', 'olt_vendor', 'image'}
# rule 9's debt register (W1440 S1): automatic devices whose model still states provisional statements — {device: (count, why)}
AUTO_PROVISIONAL_DEBT = {}   # (W1443 PF: zte_f601's row left — its entry states provisional_in_force)

SERIAL = re.compile(r'(?<![A-Za-z0-9])[A-Za-z]{4}[0-9A-Fa-f]{8}(?![A-Za-z0-9])')
HEX16 = re.compile(r'[0-9A-Fa-f]{16,}')
MAC_SEP = re.compile(r'(?<![0-9A-Fa-f])[0-9A-Fa-f]{2}([:-])[0-9A-Fa-f]{2}(\1[0-9A-Fa-f]{2}){4}(?![0-9A-Fa-f])')
HEX12 = re.compile(r'(?<![0-9A-Za-z])[0-9A-Fa-f]{12}(?![0-9A-Za-z])')
NOKIA_PART = re.compile(r'^3FE[0-9]{5}[A-F]{4}$')
BAD_KEY = re.compile(r'serial|passw|pwd|mac|oui|loid|key|secret|token', re.I)
# a decode's configuration INPUT's name (rule 3): a name, not a member — BAD_KEY does not judge it; its strings are scanned
CONFIG_INPUT = '.mib.configuration.<key>'
# a cell's {"hex"}: $.identity.7.0.1.hex, $.cells.7.0.5.hex (W1342: ME 7's product code / hash); a row's attribute bytes (W1334
# §5.3 3b): $.mib.classes[N].values.A, $.mib.classes[N].values_by_id.I.A; an upload plan's record bytes (W1440 parts S2, HV):
# $.mib.upload[P].records[N].upload_values.A, $.mib.upload[P].records[N].raw.bytes
BYTE_FIELD = re.compile(r'\.hex$|\.values\.\d+$|\.values_by_id\.\d+\.\d+$|\.upload_values\.\d+$|\.raw\.bytes$')


def strings(x, path='$'):
    """every (path, string) in x, dict keys included"""
    if isinstance(x, str):
        yield path, x
    elif isinstance(x, dict):
        for k, v in x.items():
            yield path + '.<key>', k
            yield from strings(v, '%s.%s' % (path, k))
    elif isinstance(x, list):
        for i, v in enumerate(x):
            yield from strings(v, '%s[%d]' % (path, i))


def personal(doc):
    """the personal-value findings: [(rule, path, value)]"""
    out = []
    for p, s in strings(doc):
        if '._rows_doc.' in p:
            continue   # (W1334 §5.3 3b: a model's compiled rows — the source's rows, each scanned there as a byte field)
        if p.endswith('.<key>') and BAD_KEY.search(s) and not p.endswith(CONFIG_INPUT):
            out.append(('key-name', p, s))
            continue
        if BYTE_FIELD.search(p) and re.fullmatch(r'(?:[0-9A-Fa-f]{2})*', s):
            s = bytes.fromhex(s).decode('latin-1')                     # a byte field: its text is what could leak
            p = p + '<bytes>'
        if SERIAL.search(s):
            out.append(('gpon-serial', p, s))
        if MAC_SEP.search(s):
            out.append(('mac', p, s))
        if p.endswith('<bytes>'):
            continue
        if HEX16.search(s) and not re.search(r"\.(oem_tables|_oem_block)(\[\d+\])?\.sha256$", p):   # W1299: a public table document's content hash
            out.append(('hex-16', p, s))
        for m in HEX12.finditer(s):
            if p.endswith('.256.2.text') and NOKIA_PART.match(s):
                continue
            out.append(('hex-12 (a MAC without separators)', p, m.group(0)))
    return out


def ident_ok(v):
    """vIdent's grammar for a label value (no escapes at all: a library value is plain text)"""
    if not all(0x20 <= ord(c) < 0x7f for c in v):
        return 'not printable ASCII'
    if v != v.strip():
        return 'a blank at an end'
    if "'" in v or '\\' in v or '"' in v:
        return 'a quote or backslash'
    return None


def text_ok(v, most):
    return isinstance(v, str) and v.strip() and len(v.encode('utf-8')) <= most


def device_problems(e, w, label_device):
    bad = []
    cells = e.get('cells')
    # (W1421 C3 (a): a label device is made from its vendor id as a text; a model device holds it in any state of the contract)
    if not isinstance(cells, dict) or (not (cells.get('256.1') or {}).get('text') if label_device else '256.1' not in cells):
        bad.append('%s: cells with the vendor id (256.1) missing' % w)
        cells = cells if isinstance(cells, dict) else {}
    for c, cell in sorted(cells.items()):
        try:
            ident_cells.value(c, {k: x for k, x in cell.items() if k != 'evidence'} if isinstance(cell, dict) else cell)
        except ident_cells.Bad as ex:
            bad.append('%s: cells: %s' % (w, ex))
    for c, (k, lo, hi) in WIDTH.items():
        if 'text' not in (cells.get(c) or {}):
            continue
        v = cells[c]['text']
        if not isinstance(v, str):
            bad.append('%s: %s is not text' % (w, k))
            continue
        n = len(v.encode('utf-8'))
        if not lo <= n <= hi:
            bad.append('%s: %s "%s" is %d bytes (the OMCI field takes %d-%d)' % (w, k, v, n, lo, hi))
        why = ident_ok(v)
        if why:
            bad.append('%s: %s "%s": %s' % (w, k, v, why))
    # the software images (7.I.1): without the picture's flags a version is one the owner could have typed (the option
    # gpon.onu.omcid_version's grammar); with them an ME 7 picture's bytes, whatever they are
    for i in (0, 1):
        cell = cells.get('7.%d.1' % i) or {}
        if ident_cells.picture(cells) or not ('text' in cell or 'hex' in cell):
            continue
        try:
            v = (cell['text'] if 'text' in cell else bytes.fromhex(cell['hex']).rstrip(b'\0 ').decode('ascii'))
        except (ValueError, TypeError):
            bad.append('%s: cell 7.%d.1 has no picture\'s flags and its version is not text' % (w, i))
            continue
        why = ident_ok(v)
        if not v or why or not SAFE.match(v):
            bad.append('%s: cell 7.%d.1 version "%s" %s' % (w, i, v, why or 'has a character the software-version field '
                                                           'refuses (or is empty)'))
    om = (cells.get('257.2') or {}).get('v')
    if om is not None and type(om) is int and om not in OMCC_KNOWN:
        bad.append('%s: omcc %d is not a version omcid knows (it would tell the OLT 0x82)' % (w, om))
    if 'uni_type' in e and e['uni_type'] not in ('pptp', 'veip'):
        bad.append('%s: uni_type must be pptp or veip' % w)
    if 'operators' in e and (not isinstance(e['operators'], list) or not 1 <= len(e['operators']) <= 16
                             or not all(text_ok(x, 40) for x in e['operators'])):
        bad.append('%s: operators must be 1-16 names of at most 40 bytes' % w)
    for i, ln in enumerate(e.get('lines') or []):
        lw = '%s: lines[%d]' % (w, i)
        if not isinstance(ln, dict):
            bad.append('%s: not an object' % lw)
            continue
        for k in sorted(set(ln) - LINE_KEYS):
            if not lib_dist.is_text(k):
                bad.append('%s: key %s is not a line field' % (lw, k))
        if 'operator' in ln and not text_ok(ln['operator'], 40):
            bad.append('%s: operator must be text of at most 40 bytes' % lw)
        if 'country' in ln and not (isinstance(ln['country'], str) and re.fullmatch(r'[A-Z]{2}', ln['country'])):
            bad.append('%s: country must be two capital letters' % lw)
        if not (isinstance(ln.get('olt_vendor'), str) and len(ln['olt_vendor']) == 4):
            bad.append('%s: olt_vendor must be 4 characters' % lw)
        if not text_ok(ln.get('image'), 16) or not ln.get('src'):
            bad.append('%s: an image and a src are required (each line is cited)' % lw)
    if 'lines' in e and (not isinstance(e['lines'], list) or len(e['lines']) > 16):
        bad.append('%s: lines must be a list of at most 16' % w)
    for i, ra in enumerate(e.get('router_advice') or []):
        rw = '%s: router_advice[%d]' % (w, i)
        if not isinstance(ra, dict) or ra.get('kind') not in ADVICE:
            bad.append('%s: kind %r is not one of %s' % (rw, (ra or {}).get('kind'), sorted(ADVICE)))
            continue
        extra = {k for k in ra if not lib_dist.is_text(k)} - ADVICE_COMMON - ADVICE[ra['kind']]
        if extra:
            bad.append('%s: %s carries %s (closed list: its own keys only)' % (rw, ra['kind'], sorted(extra)))
        if ADVICE[ra['kind']] - set(ra):
            bad.append('%s: %s needs %s' % (rw, ra['kind'], sorted(ADVICE[ra['kind']] - set(ra))))
        if type(ra.get('required')) is not bool or ra.get('evidence') not in GRADES or type(ra.get('lines')) is not int \
                or not ra.get('src'):
            bad.append('%s: required (a boolean), evidence (%s), lines (a count) and src are required' % (rw, '|'.join(GRADES)))
    if 'router_advice' in e and len(e['router_advice']) > 8:
        bad.append('%s: at most 8 router_advice rows' % w)
    if e.get('dying_gasp') is False and not e.get('dying_gasp_src'):
        bad.append('%s: dying_gasp false needs its evidence (dying_gasp_src, W1092)' % w)
    # W1208: what the evidence was confirmed from — every `model` device says it (the page's "Confirmed from its firmware" /
    # "from a recording" badge reads it), with its source; any device that states it, in the loader's words
    ef = e.get('evidence_from')
    if ef is None and e.get('evidence') == 'model':
        bad.append('%s: a model device states evidence_from (firmware and / or recording, W1208)' % w)
    if ef is not None and (not isinstance(ef, list) or not ef or len(set(ef)) != len(ef)
                           or any(x not in EVIDENCE_FROM for x in ef)):
        bad.append('%s: evidence_from is a list of 1-2 distinct words of %s' % (w, '|'.join(EVIDENCE_FROM)))
    if ef is not None and not e.get('evidence_from_src'):
        bad.append('%s: evidence_from needs its source (evidence_from_src)' % w)
    if label_device:
        for k in sorted(set(e) - LABEL_KEYS):
            bad.append('%s: key "%s" is not a label device field' % (w, k))
        if e.get('evidence') != 'provisional':
            bad.append('%s: a label device is provisional' % w)
        if not isinstance(e.get('src'), str) or not e['src'].strip():
            bad.append('%s: src missing' % w)
        if 'text' not in (cells.get('257.1') or {}) and not MODEL_NOTE.search(e.get('note') or ''):
            bad.append('%s: no equipment_id and no note says why (the equipment id)' % w)
        lab, src = e.get('label'), e.get('src')
        if isinstance(lab, str) and isinstance(src, str) and (src.startswith('UNVERIFIED') != ('UNVERIFIED' in lab)):
            bad.append('%s: an UNVERIFIED source must be said in the label (the text the picker shows), and only then' % w)
    return bad


def name_problems(labels):
    bad = []
    try:
        want = gen_labels.name_of([gen_labels.view(d) for d in labels])
    except (ValueError, KeyError, TypeError, AttributeError) as e:   # (AttributeError: a label with no vendor id text)
        return ['names: the naming rule fails on the committed file: %s' % e]
    for d, n in zip(labels, want):
        if d.get('name') != n:
            bad.append('name %s: the naming rule gives %s (a rule change would move it)' % (d.get('name'), n))
        nm = d.get('name') or ''
        if not re.fullmatch(r'[a-z0-9_]{1,24}', nm) or not nm.startswith((gen_labels.view(d)['vendor_id'] or '?').lower() + '_'):
            bad.append('name %r: a-z0-9_, at most 24, its vendor code first' % nm)
    return bad


def quirk_problems(doc, quirks):
    """[text], {entry: [words]} — quirks.json against the words the library uses"""
    bad, used = [], {}
    # (W1334 §5.5: the words are the BEHAVIOURS of a device's or a family's policy — the slots are the typed policy's)
    for kind, label in (('devices', 'device'), ('families', 'family')):
        for e in doc[kind]:
            q = e.get('policy')
            pol = q.get('v') if isinstance(q, dict) and 'v' in q else q
            for w in (pol or {}).get('behaviours') or []:
                used.setdefault(w, set()).add('%s %s' % (label, e['name']))
    rows = quirks.get('quirks') if isinstance(quirks, dict) else None
    if not isinstance(rows, list) or not rows:
        return ['quirks.json: expected {"quirks": [{word, site, added_for, task_src}…]}'], {}
    per = {}
    seen = set()
    for r in rows:
        w = r.get('word')
        if not all(r.get(k) for k in ('word', 'site', 'added_for', 'task_src')):
            bad.append('quirks.json row %r: word, site, added_for and task_src are required' % w)
            continue
        if w in seen:
            bad.append('quirks.json: %s listed twice' % w)
        seen.add(w)
        if r['added_for'] not in used.get(w, set()):
            bad.append('quirks.json: %s was added for %s, which does not use it' % (w, r['added_for']))
        per.setdefault(r['added_for'], []).append(w)
    for w in sorted(set(used) - seen):
        bad.append('quirks.json: the library uses %s (%s) and no row names it' % (w, ', '.join(sorted(used[w]))))
    return bad, per


def persona_text(name):
    """a model's MIB text (src/presets/persona/<name>)"""
    return open(os.path.join(HERE, 'persona', name), encoding='utf-8').read()


def compiled_rows(mid, m, pr=HERE):
    """a row model's compiled document (lib_dist.rows_compile: its generated texts and instances)"""
    return lib_dist.rows_compile(mid, m, lib_dist._model_modes(mid, m, pr), pr)


def source_problems(src, text_of=persona_text, rows_of=compiled_rows):
    """[text] — rule 7 over the source (lib_dist.source()'s parts): every value a model states names its source, and no source
    document holds a personal value; and a model's MIB text — its own, and every text its rows compile to (rows_of(mid, model):
    W1334 §5.3 3b) — holds ident_cells.TM_RUN in ONU-G's 4th field (the traffic management option the MODULE runs, never a
    decode's value: §5.3 "THE CELLS' FIELDS") and the FILLER in its identity fields (ident_cells.check_filler); text_of(file)
    reads a text"""
    devs, models, labels, engines = src
    bad = []
    for mid, m in sorted(models.items()):
        mib = m.get('mib') or {}
        texts = []
        if 'file' in mib:
            try:
                texts.append((mib['file'], text_of(mib['file'])))
            except OSError as e:
                bad.append('model %s: its MIB text %s is unreadable (%s)' % (mid, mib['file'], e))
        if lib_dist.has_rows(mib):
            try:
                texts += [('its %s rows\' text' % ev, t) for ev, t in sorted(rows_of(mid, m)['texts'].items())]
            except lib_dist.Refused as e:
                bad.append('model %s: its rows do not compile: %s' % (mid, e))
        for name, text in texts:
            if 'file' in mib and name == mib['file'] or '256 0 ' in text:
                try:
                    tm = ident_cells.mib_identity(text).get('tm')
                except (ValueError, IndexError) as e:
                    tm = 'unreadable (%s)' % e
                if tm != ident_cells.TM_RUN:
                    bad.append('model %s: %s holds %s in ONU-G\'s 4th field — a text holds the option the module runs, %d (the '
                               'model\'s cell 256.4 is what the OLT reads)' % (mid, name, tm, ident_cells.TM_RUN))
            if name != mib.get('file'):
                bad += ident_cells.check_filler(text, 'model %s: %s' % (mid, name))
        ident = m.get('identity') or {}
        for c, cell in sorted(ident.items()):
            if lib_dist.is_text(c):
                continue
            try:
                if ident_cells.state(cell) == 'value' and not (cell.get('src') or ident.get('src')):
                    bad.append('model %s: cell %s is a value with no source (its src, or the identity section\'s)' % (mid, c))
            except ident_cells.Bad as e:
                bad.append('model %s: cell %s: %s' % (mid, c, e))
        for k in ('service_point', 'mib', 'tables'):
            if k in m and not ('not_known' in m[k] or m[k].get('src')):
                bad.append('model %s: %s names no source (src)' % (mid, k))
        try:                       # W1334 §5.3 THE SHAPE (W1416): the words alone or the one shape, lib_dist's one rule
            lib_dist.mib_form('model %s' % mid, m)
        except lib_dist.Refused as e:
            bad.append(str(e))
    for what, docs in (('model', models.items()), ('device', [(d.get('name'), d) for d in devs]),
                       ('engine', [(e.get('name'), e) for e in engines]), ('label device', [(d.get('name'), d) for d in labels])):
        for name, d in docs:
            for rule, p, v in personal(d):
                if p.endswith('.256.2.text') and NOKIA_PART.match(v):
                    continue                    # (the compiled view's exemption: a Nokia part number as an ONT version)
                bad.append('PERSONAL VALUE (%s) in the source, %s %s at %s: %r' % (rule, what, name, p, v))
    return bad


def provisional_statements(x, path='$'):
    """the paths of every member `evidence` whose value is provisional, in a model document (rule 9)"""
    if isinstance(x, dict):
        for k, v in x.items():
            if k == 'evidence' and v == 'provisional':
                yield path + '.evidence'
            yield from provisional_statements(v, '%s.%s' % (path, k))
    elif isinstance(x, list):
        for i, v in enumerate(x):
            yield from provisional_statements(v, '%s[%d]' % (path, i))


def automatic_problems(src, debt=None):
    """[text] — rule 9 over the source: an automatic device's model states no provisional statement, but for the register's rows
    (each its count); a register row that no longer applies is stale"""
    debt = AUTO_PROVISIONAL_DEBT if debt is None else debt
    devs, models = src[0], src[1]
    bad, seen = [], set()
    for d in devs:
        name = d.get('name')
        auto = lib_dist.provisional_held(d)   # (W1443 PF: automatic, and no provisional_in_force)
        n = len(list(provisional_statements(models.get(d.get('model')) or {})))
        if auto and n:
            seen.add(name)
            if name not in debt:
                bad.append('device %s is automatic and its model states %d provisional statement(s) — held for everyone since '
                           'one presentation (W1440 S1): dead weight; confirm them, take them out, grade the device by name '
                           'only, or the owner states provisional_in_force (rule 9)' % (name, n))
            elif debt[name][0] != n:
                bad.append('device %s: its model states %d provisional statement(s), the register says %d — update '
                           'AUTO_PROVISIONAL_DEBT with the change (rule 9)' % (name, n, debt[name][0]))
    for name in sorted(set(debt) - seen):
        bad.append('AUTO_PROVISIONAL_DEBT row %s is stale: the device is not automatic or states nothing provisional any more — '
                   'remove the row (rule 9)' % name)
    return bad


def problems(doc, labels, quirks):
    bad = []
    seen = {}
    ln = {d['name'] for d in labels}
    for i, e in enumerate(doc['devices']):
        w = 'device %s' % e.get('name')
        bad += device_problems(e, w, e.get('name') in ln)
        lab = e.get('label')
        if not text_ok(lab, 80):
            bad.append('%s: label must be text of 1-80 bytes (the loader\'s bound)' % w)
        if lab in seen:
            bad.append('%s: label also used by device %s' % (w, seen[lab]))
        seen[lab] = e.get('name')
    for rule, p, s in personal(doc):
        bad.append('PERSONAL VALUE (%s) at %s: %r' % (rule, p, s))
    bad += name_problems(labels)
    bad += quirk_problems(doc, quirks)[0]
    return bad


def compiled_labels(doc, labels):
    """the label devices as the data mutants take them: from the COMPILED document (their cells, format 4)"""
    names = {x['name'] for x in labels}
    return [x for x in doc['devices'] if x['name'] in names]


def view_branch_mutant():
    """W1334 §5.1 C6: gen_labels with view()'s compiled-form branch (`cells`) deleted (a planted copy of its source) -> the
    module, or None when the branch is not found (a stale mutant)"""
    import types
    src = open(os.path.join(HERE, 'gen_labels.py'), encoding='utf-8').read()
    a = src.find("    if 'cells' in x:\n")
    b = src.find("    return {'vendor_id': x['vendor_id']", a)
    if a < 0 or b < 0:
        return None
    mod = types.ModuleType('gen_labels_no_cells')
    mod.__file__ = os.path.join(HERE, 'gen_labels.py')
    exec(compile(src[:a] + src[b:], mod.__file__, 'exec'), mod.__dict__)
    return mod


def mutants(doc, labels, quirks):
    """(name, document, labels, quirks) — each must be refused"""
    def m(fn, target='doc'):
        d, lb, q = copy.deepcopy(doc), None, copy.deepcopy(quirks)
        lb = compiled_labels(d, labels)
        # `dev`: a device with router advice AND a line (the line mutants plant in its lines[0]; a device with advice and no line
        # — the firmware-only TM entries, W1226 — would leave them nothing to break)
        fn({'doc': d, 'labels': lb, 'quirks': q, 'l0': lb[0],
            'dev': next(x for x in d['devices'] if x.get('router_advice') and x.get('lines'))})
        return d, lb, q
    def lv(x, coord, text=None):
        """plant a text into the first label device's cell `coord` (None: take the cell out)"""
        if text is None:
            x['l0']['cells'].pop(coord, None)
        else:
            x['l0']['cells'][coord] = {'text': text}
    return [
        ('serial in a label', m(lambda x: x['l0'].__setitem__('label', 'box HWTC1234ABCD'))),
        ('an equipment id missing with no note why (W681)', m(lambda x: (lv(x, '257.1'), x['l0'].pop('note', None)))),
        ('serial as a source word', m(lambda x: x['l0'].__setitem__('src', 'Docs/x.md ZTEGC0000001'))),
        ('serial with lower-case hex', m(lambda x: lv(x, '257.1', 'ALCLfbe950f3'))),
        ('16 hex digits (hex serial / key)', m(lambda x: x['l0'].__setitem__('note', '485754430000ABCD'))),
        ('32 hex digits in a family text (AES key)', m(lambda x: x['doc']['families'][0].__setitem__(
            'src', x['doc']['families'][0].get('src', '') + ' 00112233445566778899aabbccddeeff'))),
        ('MAC with colons', m(lambda x: x['l0'].__setitem__('note', 'e8:68:19:00:00:01'))),
        ('MAC with dashes', m(lambda x: x['l0'].__setitem__('src', 'x E8-68-19-00-00-01'))),
        ('MAC without separators in an ONT version', m(lambda x: lv(x, '256.2', 'a825eb123456'))),
        ('MAC without separators in a label', m(lambda x: x['l0'].__setitem__('label', 'x 3FE49090DBAA'))),
        ('a serial planted in an ME 7 version\'s bytes', m(lambda x: next(d for d in x['doc']['devices'] if '7.0.1' in d.get(
            'cells', {}))['cells'].__setitem__('7.0.1', {'hex': b'HWTC1234ABCD\0\0'.hex()}))),
        ('a MAC planted in a router-advice row', m(lambda x: x['dev']['router_advice'][0].__setitem__('src', 'mac e8:68:19:00:00:01'))),
        ('a "serial" key', m(lambda x: x['l0'].__setitem__('serial', 'x'))),
        ('a "mac" key in a router-advice row', m(lambda x: x['dev']['router_advice'][0].__setitem__('mac', 'x'))),
        ('a router-advice kind outside the closed list', m(lambda x: x['dev']['router_advice'][0].__setitem__('kind', 'ppp_user'))),
        ('a line without its src', m(lambda x: x['dev']['lines'][0].pop('src'))),
        ('dying_gasp false without its evidence (W1092)', m(lambda x: next(
            d for d in x['doc']['devices'] if d.get('dying_gasp') is False).pop('dying_gasp_src'))),
        ('a model device without evidence_from (W1208)', m(lambda x: next(
            d for d in x['doc']['devices'] if d.get('evidence') == 'model').pop('evidence_from'))),
        ('evidence_from naming a word the loader does not take (W1208)', m(lambda x: next(
            d for d in x['doc']['devices'] if d.get('evidence_from')).__setitem__('evidence_from', ['vendor']))),
        ('evidence_from without its source (W1208)', m(lambda x: next(
            d for d in x['doc']['devices'] if d.get('evidence_from')).pop('evidence_from_src'))),
        ('a line with a 3-letter country', m(lambda x: x['dev']['lines'][0].__setitem__('country', 'PRT'))),
        ('ont_version of 15 bytes', m(lambda x: lv(x, '256.2', 'WKE2.094.325A01'))),
        ('equipment id of 21 bytes', m(lambda x: lv(x, '257.1', 'M' * 21))),
        ('vendor_id of 3 bytes', m(lambda x: lv(x, '256.1', 'HWT'))),
        ('a label device without its vendor id (256.1)', m(lambda x: lv(x, '256.1'))),
        ('a label device whose vendor id is per unit (a label is made from the text)', m(
            lambda x: x['l0']['cells'].__setitem__('256.1', {'per_unit': 'the unit\'s own'}))),
        ('a model device without its vendor id (256.1) in any state', m(lambda x: next(
            d for d in x['doc']['devices'] if d.get('evidence') == 'model')['cells'].pop('256.1'))),
        ('a quote in the equipment id', m(lambda x: lv(x, '257.1', "HG8'245"))),
        ('a space in a software version', m(lambda x: lv(x, '7.0.1', 'V5 R019'))),
        ('a retired identity member beside the cells (label_values)', m(lambda x: x['l0'].__setitem__(
            'label_values', {'sw_version': 'V5R019'}))),
        ('a version without flags that is not text', m(lambda x: x['l0']['cells'].__setitem__('7.0.1', {'hex': 'ff' * 14}))),
        ('omcc as text', m(lambda x: x['l0']['cells'].__setitem__('257.2', {'text': '160'}))),
        ('omcc out of range', m(lambda x: x['l0']['cells'].__setitem__('257.2', {'v': 300}))),
        ('omcc not a version omcid knows', m(lambda x: x['l0']['cells'].__setitem__('257.2', {'v': 165}))),
        ('unknown uni_type', m(lambda x: x['l0'].__setitem__('uni_type', 'hgu'))),
        ('a duplicate label', m(lambda x: x['labels'][1].__setitem__('label', x['l0']['label']))),
        ('a label of 81 bytes', m(lambda x: x['l0'].__setitem__('label', 'L' * 81))),
        ('a label device with no src', m(lambda x: x['l0'].pop('src'))),
        ('a label device with a match list', m(lambda x: x['l0'].__setitem__('match', [{'vendor_id': 'HWTC',
                                                                                         'equipment_id_prefix': 'X'}]))),
        ('a label device graded model', m(lambda x: x['l0'].__setitem__('evidence', 'model'))),
        ('empty operators', m(lambda x: x['l0'].__setitem__('operators', []))),
        ('an UNVERIFIED source, the label silent (W770)', m(lambda x: x['l0'].__setitem__('src', 'UNVERIFIED (a brief): x'))),
        ('a label saying UNVERIFIED, the source not (W770)', m(lambda x: x['l0'].__setitem__('label',
                                                                                               x['l0']['label'] + ' — UNVERIFIED'))),
        ('a name the naming rule would move', m(lambda x: x['l0'].__setitem__('name', x['l0']['name'] + '_x'))),
        ('a quirk the library uses with no quirks.json row', m(lambda x: x['quirks']['quirks'].pop(0))),
        ('a quirks.json row for an entry that does not use it', m(lambda x: x['quirks']['quirks'][0].__setitem__(
            'added_for', 'device ' + x['l0']['name']))),
    ]


def source_mutants(src):
    """(name, source) — each must be refused by source_problems"""
    def m(fn):
        devs, models, labels, engines = copy.deepcopy(src)
        mid = next(k for k, v in sorted(models.items()) if 'file' in (v.get('mib') or {}))
        fn({'m': models[mid], 'models': models, 'devs': devs, 'engines': engines, 'labels': labels})
        return devs, models, labels, engines

    def unsourced(x):
        x['m']['identity'].pop('src', None)
        c = next(k for k, v in sorted(x['m']['identity'].items()) if isinstance(v, dict) and ('text' in v or 'v' in v))
        x['m']['identity'][c].pop('src', None)
    return [
        ('a value cell with no source', m(unsourced)),
        ('a service point with no source', m(lambda x: x['m']['service_point'].pop('src', None))),
        ('a MIB text with no source', m(lambda x: x['m']['mib'].pop('src', None))),
        ('a serial in a per-unit cell\'s words', m(lambda x: x['m']['identity'].__setitem__(
            '7.1.1', {'per_unit': 'one unit held HWTC1234ABCD'}))),
        ('a MAC in a not-known cell\'s words', m(lambda x: x['m']['identity'].__setitem__(
            '7.1.1', {'not_known': 'ask the unit e8:68:19:00:00:01'}))),
        ('a serial in a device entry\'s text', m(lambda x: x['devs'][0].__setitem__('src', 'report of ZTEGC0000001'))),
        ('a key-like member in an engine', m(lambda x: x['engines'][0].__setitem__('serial', 'x'))),
        # W1334 §5.3: every model states its instance set — the words alone, or the one shape (W1416)
        ('a model with no mib', m(lambda x: x['m'].pop('mib'))),
        ('a model with both mib forms', m(lambda x: x['m']['mib'].__setitem__('not_decoded', 'and also not decoded'))),
        # W1334 §5.3: a text holds the option the module RUNS in ONU-G's 4th field (a decode's 01 would re-arm the queues)
        ('a MIB text holding another TM option than the module runs', m(lambda x: None),
         lambda f: re.sub(r'(?m)^(256 0 (?:\S+ ){3})%d ' % ident_cells.TM_RUN, r'\g<1>1 ', persona_text(f))),
    ]


def automatic_mutants(src):
    """(name, source, register) — each must be refused by automatic_problems (rule 9): planted on the shipped source's automatic
    devices that hold their provisional statements (lib_dist.provisional_held); a register row the shipped one lacks is
    planted with the source (W1443 PF: the shipped register is empty)"""
    devs0 = src[0]
    autos0 = {d['name']: d['model'] for d in devs0 if lib_dist.provisional_held(d)}
    reg = dict(AUTO_PROVISIONAL_DEBT)
    if not reg:   # (a synthetic row: the first held automatic device, one provisional statement planted with it)
        n0 = sorted(autos0)[0]
        reg = {n0: (1, 'planted by test_library.py')}

    def m(fn):
        devs, models, labels, engines = copy.deepcopy(src)
        autos = {d['name']: d['model'] for d in devs if lib_dist.provisional_held(d)}
        for n in reg:
            if n not in AUTO_PROVISIONAL_DEBT and not list(provisional_statements(models[autos[n]])):
                models[autos[n]].setdefault('mib', {})['evidence'] = 'provisional'
        fn(models, autos)
        return devs, models, labels, engines

    def plant_clean(models, autos):   # an automatic model the register does not name: a provisional statement planted
        mid = next(autos[n] for n in sorted(autos) if n not in reg)
        models[mid].setdefault('mib', {})['evidence'] = 'provisional'

    def plant_more(models, autos):    # a registered one: one statement more than its row says
        n = next(n for n in sorted(autos) if n in reg)
        models[autos[n]]['policy_src_evidence_mutant'] = {'evidence': 'provisional'}

    def clear(models, autos):         # a registered one with nothing provisional left: its row stale
        for n in sorted(autos):
            if n in reg:
                models[autos[n]] = json.loads(json.dumps(models[autos[n]]).replace('"evidence": "provisional"',
                                                                                   '"evidence": "model"'))
    return [('an automatic model off the register stating a provisional statement', m(plant_clean), reg),
            ('a registered automatic model stating one provisional statement more', m(plant_more), reg),
            ('a register row whose model states nothing provisional (stale)', m(clear), reg)]


def config_input_cases(src):
    """(name, source, must_refuse) — rule 3 at a decode's configuration INPUT (W1421 C3 (c)), on a source whose model with rows
    states one (the synthetic library: no shipped model need hold one): the input's NAME is not judged by the key clause (the
    control: an input named like a MAC, its value plain), a member's name still is, and the input's value is still scanned"""
    def m(fn):
        devs, models, labels, engines = copy.deepcopy(src)
        mid = next(k for k, v in sorted(models.items()) if (v.get('mib') or {}).get('configuration'))
        fn(models[mid])
        return devs, models, labels, engines

    def inp(v):
        return {'v': v, 'kind': 'product', 'src': 'planted by test_library.py'}
    return [
        ('control: an input named mac_x, its value plain', m(lambda x: x['mib']['configuration'].__setitem__(
            'mac_x', inp('board 2'))), False),
        ('a member named serial beside mib', m(lambda x: x.__setitem__('serial', 'x')), True),
        ('a MAC as the value of an input named mac_x', m(lambda x: x['mib']['configuration'].__setitem__(
            'mac_x', inp('e8:68:19:00:00:01'))), True),
    ]


def fd14(path):
    """[found] — the default gpon config's credential options with a value"""
    cred = re.compile(r"^\s*option\s+(\S*(loid|lpwd|logical|passw)\S*)\s+'([^']*)'", re.I)
    sec, found = None, []
    for line in open(path, encoding='utf-8'):
        m = re.match(r"\s*config\s+\S+\s+'?([^'\s]+)", line)
        if m:
            sec = m.group(1)
            continue
        m = cred.match(line)
        if m and sec == 'onu' and m.group(3) != '':
            found.append(m.group(1))
    return found


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('--gpon-config', default=None, help="the image's default /etc/config/gpon (gpon-stack-config)")
    a = ap.parse_args()
    try:
        merged = lib_dist.merge()
        # (library format 4: the checks read each device whole — its entry and its model together, lib_dist.views)
        doc = {'devices': lib_dist.views(merged), 'families': merged['families']}
        src = lib_dist.source()
    except lib_dist.Refused as e:
        print('FAIL the source does not compile: %s' % e)
        return 1
    labels = json.load(open(os.path.join(HERE, 'labels.json'), encoding='utf-8'))['devices']
    quirks = json.load(open(os.path.join(HERE, 'quirks.json'), encoding='utf-8'))
    rc, broken = 0, 0
    bad = problems(doc, labels, quirks) + source_problems(src) + automatic_problems(src)
    for b in bad:
        print('FAIL', b)
    print('library: %d devices (%d label devices), %d families; %d problem(s)' % (len(doc['devices']), len(labels),
                                                                                len(doc['families']), len(bad)))
    rc |= 1 if bad else 0
    # W1334 §5.1 C6: the CLEAN CONTROL on the mutants' own path — the unmutated document's label devices taken as mutants()
    # takes them (from the compiled document) must give no finding: a finding the mutation did not cause (name_problems turns
    # a KeyError into one) would read every data mutant "refused". Its own mutant: view() without its cells branch
    # must end here, at BROKEN PROBE
    ctl = problems(doc, compiled_labels(doc, labels), quirks)
    if ctl:
        print('BROKEN PROBE: the unmutated document fails on the mutants\' path (%s) — every mutant would read refused' % ctl[0])
        return 2
    gl, vm = globals()['gen_labels'], view_branch_mutant()
    if vm is None:
        print('BROKEN PROBE: the control\'s mutant finds no cells branch in gen_labels.view')
        return 2
    globals()['gen_labels'] = vm
    try:
        vm_hit = problems(doc, compiled_labels(doc, labels), quirks)
    finally:
        globals()['gen_labels'] = gl
    if not vm_hit:
        print('BROKEN PROBE: view() without its cells branch passes the clean control')
        return 2
    print('control: the unmutated document passes the mutants\' path; view() without its cells branch ends there (%s)'
          % vm_hit[0][:90])
    ms = mutants(doc, labels, quirks)
    for name, (d, lb, q) in ms:
        if not problems(d, lb, q):
            print('BROKEN PROBE: mutant "%s" was NOT refused' % name)
            broken += 1
    sm = source_mutants(src)
    for name, mut, *rd in sm:
        if not source_problems(mut, *rd):
            print('BROKEN PROBE: source mutant "%s" was NOT refused' % name)
            broken += 1
    am = automatic_mutants(src)   # (rule 9, W1440 S1)
    for name, mut, reg in am:
        if not automatic_problems(mut, reg):
            print('BROKEN PROBE: rule-9 mutant "%s" was NOT refused' % name)
            broken += 1
    sm = sm + [(n, x) for n, x, _r in am]
    print('mutants: %d/%d refused (%d of them on the source)' % (len(ms) + len(sm) - broken, len(ms) + len(sm), len(sm)))
    # W1334 §5.3 3b: the texts a model's ROWS compile to hold the cells' fields as every text does — no shipped model has rows
    # yet, so rule 7's text clause is run on the SYNTHETIC library (test/lib_rows) too, with its own mutant
    syn = lib_dist.source(lib_dist.SYNTH)
    syn_text = lambda f: open(os.path.join(lib_dist.SYNTH, 'persona', f), encoding='utf-8').read()   # noqa: E731
    syn_rows = lambda mid, m: compiled_rows(mid, m, lib_dist.SYNTH)   # noqa: E731
    sb = source_problems(syn, syn_text, syn_rows)
    n_gen = sum(len(syn_rows(k, v)['texts']) for k, v in syn[1].items() if lib_dist.has_rows(v['mib']))
    for b in sb:
        print('FAIL (synthetic library)', b)
    rc |= 1 if sb else 0

    def tm_moved(mid, m):
        d = syn_rows(mid, m)
        return dict(d, texts={k: v.replace('256 0 \\0 \\0 \\0 0x%02x ' % ident_cells.TM_RUN, '256 0 \\0 \\0 \\0 0x01 ')
                              for k, v in d['texts'].items()})
    tm_hit = source_problems(syn, syn_text, tm_moved)
    if not tm_hit or not n_gen:
        print('BROKEN PROBE: the generated texts\' TM clause %s' % ('saw no text' if not n_gen else 'passed a text holding 1'))
        broken += 1
    print('the synthetic library\'s generated texts: %d, %d problem(s); mutant \'a generated ONU-G line holding 1\' refused (%s)'
          % (n_gen, len(sb), (tm_hit or ['-'])[0][:80]))
    cis = config_input_cases(syn)
    for name, mut, must in cis:
        got = source_problems(mut, syn_text, syn_rows)
        if bool(got) != must:
            print('BROKEN PROBE: configuration input case "%s" %s' % (name, 'was NOT refused' if must else 'was refused: %s'
                                                                       % got[0][:90]))
            broken += 1
    print('configuration inputs (synthetic library): %d case(s) — an input\'s name is not judged, a member\'s is, its value '
          'scanned' % len(cis))
    st = {'value': 0, 'per_unit': 0, 'not_known': 0}
    for m in src[1].values():
        for c, cell in m['identity'].items():
            if not lib_dist.is_text(c):
                st[ident_cells.state(cell)] += 1
    print('identity cells of the %d model documents: %d values, %d per unit, %d not known' % (
        len(src[1]), st['value'], st['per_unit'], st['not_known']))
    nokia = [e['cells']['256.2']['text'] for e in doc['devices']
             if NOKIA_PART.match(((e.get('cells') or {}).get('256.2') or {}).get('text', ''))]
    print('exemption (Nokia part number as ONT version) used by: %s' % (', '.join(nokia) or 'nothing'))
    unv = [e['name'] for e in labels if str(e.get('src', '')).startswith('UNVERIFIED')]
    print('UNVERIFIED label devices (W770): %d' % len(unv))
    per = quirk_problems(doc, quirks)[1]
    print('quirk words per entry (W1189 §5 T2, the KPI): %s' % '; '.join('%s %d (%s)' % (k, len(v), ', '.join(v))
                                                                          for k, v in sorted(per.items())))
    if a.gpon_config:
        if os.path.isfile(a.gpon_config):
            if fd14_selfcheck():
                found = fd14(a.gpon_config)
                print('%s fd14: the default gpon config sets no LOID / password%s' % (
                    'FAIL' if found else 'ok  ', (': ' + ', '.join(found)) if found else ''))
                rc |= 1 if found else 0
            else:
                print('BROKEN PROBE: the fd14 pattern does not match a LOID option line')
                broken += 1
        else:
            print('fd14: %s absent — the default-config clause did NOT run (not a pass of that clause)' % a.gpon_config)
    if broken:
        return 2
    return rc


def fd14_selfcheck():
    import tempfile
    with tempfile.NamedTemporaryFile('w', suffix='.gpon', delete=False) as f:
        f.write("config gpon 'onu'\n\toption omci_loid 'x'\n")
    try:
        return fd14(f.name) == ['omci_loid']
    finally:
        os.unlink(f.name)


if __name__ == '__main__':
    sys.exit(main())
