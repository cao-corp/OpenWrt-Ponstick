#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""ident_cells.py — THE IDENTITY CELLS of the persona library's source (W1334 step 1; W1333 §4.1): every value of the stock
ONT's identity is stated ONCE, at the place the OLT reads it — a managed-entity COORDINATE — and in one of three states. PURE:
a table and two functions; lib_dist.py (the compiler), gen_labels.py (the label devices' writer) and test_library.py (the
checks) all read this one module.

A COORDINATE is CLASS.ATTRIBUTE for a class with one instance (256.1) and CLASS.INSTANCE.ATTRIBUTE otherwise (7.0.1). The
coordinates the library takes today (COORDS below; a coordinate outside it is refused — the cell loop in C, W1334 step 5 / 6,
opens the rest):
  256.1  ONU-G vendor id (4 bytes, text)          256.2  ONU-G version (14, text)        256.4  ONU-G traffic management option
  257.1  ONU2-G equipment id (20, text)           257.2  ONU2-G OMCC version             257.3  ONU2-G vendor product code
  7.I.1  software image I's version (14 bytes)    7.I.2 / 7.I.3 / 7.I.4  is committed / is active / is valid (0 | 1), I = 0 | 1
  7.I.5  software image I's product code (25)     7.I.6  software image I's image hash (16) — W1342 (W1334 step 2): G.988's two
         attributes omcid's ME 7 lacks, which a model's ME 7 presents (the class appended: a derived class)

A CELL is one object in ONE of three states (W1327 S4), plus the texts `src` / `note` (read by people):
  a VALUE     {"text": "ALCL"}   printable ASCII, no blank at either end, at most the attribute's width: presented padded to the
                                 width with the padding in force (the model's `ident_pad`, the owner's option over it)
              {"hex": "5631…"}   the attribute's exact bytes (7.I.1, 7.I.5, 7.I.6 only: a value that is not text, or whose
                                 padding is part of the evidence — a recording's)
              {"v": 160}         a number (257.2, 256.4, 257.3, the three flags)
  PER UNIT    {"per_unit": "what a unit holds, and where to read it"}      the OEM value differs per unit: nothing is presented
                                 from the model (the owner's own value, else the module's)
  NOT KNOWN   {"not_known": "what would settle it"}                        no evidence yet: nothing is presented from the model
  PER MODE (W1444 TM; 256.4 alone): `modes` {MODE: {"v": N}} beside the cell's state — what the OLT reads in that mode of the
                                 model (its modes: the table document's or its own); a mode it does not name reads as the cell
                                 (e.g. the Huawei firmwares force 256.4 to 0 under a third-party OLT, and leave it run-time under
                                 their own: {"not_known": …, "modes": {"third_party": {"v": 0}}}). The module RUNS its own option
                                 whatever is presented (OMCID-FIX(tm mode own))
  A VALUE held on INFERENCE says so (W1334 §5.1 C5, W1343 S5): `inferred` — plain words, what the value is inferred from and
  what would settle it (the owner will read them: no reference, the reference goes in `src`). Refused on a per-unit / not-known
  cell and when empty; compile_cells() keeps it: the cell carries it to the unit (W1334 §5.5)

WHAT THE CELLS COMPILE TO (compile_cells(): a MODEL's `cells` in library format 4 — the file the unit reads,
src/omcid/omcid_library.c cells_of — W1334 §5.5: the cells ARE the carrier, no member repeats one): every cell of the
section by its coordinate, in COORDS' order, its state and words as written (`inferred` included: the unit shows it) and its
`src`; `note` stays in the source. The C loader holds each as a struct omcid_cell (its exact bytes: a text NUL-padded to the
width). With all three flags of BOTH images values the images are an ME 7 PICTURE (omcid_me_swimage.c presents it); with
none, the module's identity rule gives the flags (image 0 committed + active + valid, image 1 valid — OMCID-FIX(identity
active image)) and a version is the text the option gpon.onu.omcid_version takes, presented with the padding in force (the
model's `ident_pad`, the owner's option over it). 7.I.5 / 7.I.6 ride on the image's version: its 7.I.1 must be a value.
REFUSED (Bad): a coordinate outside COORDS, a cell in no or in two states, a value of the wrong kind or width, flags stated for
one image only or for some of the three, a picture whose two versions are not both values.
THE CELLS' FIELDS OF A GENERATED LINE (W1334 §5.3; cell_field()): the library compiler writes a model's rows as template lines
(lib_dist.py); at every coordinate such a line holds the FILLER below, and in ONU-G's 4th field TM_RUN — a row states nothing
at a coordinate (mib_rows.py, beside this file, refuses it), so a cell has one carrier.

    ident_cells.py --selftest        the codec's known answers and refusals (rc 0 | 1)
"""
import re
import sys

TEXT_OK = re.compile(r'^[\x21-\x7e]([\x20-\x7e]*[\x21-\x7e])?$')
# coordinate -> (kind, width in bytes or None, what it is)
COORDS = {
    '256.1': ('text', 4, 'ONU-G vendor id'),
    '256.2': ('text', 14, 'ONU-G version'),
    '256.4': ('num', None, 'ONU-G traffic management option'),
    '257.1': ('text', 20, 'ONU2-G equipment id'),
    '257.2': ('num', None, 'ONU2-G OMCC version'),
    '257.3': ('num', None, 'ONU2-G vendor product code'),
}
for _i in (0, 1):
    COORDS['7.%d.1' % _i] = ('bytes', 14, 'software image %d version' % _i)
    for _a, _w in ((2, 'is committed'), (3, 'is active'), (4, 'is valid')):
        COORDS['7.%d.%d' % (_i, _a)] = ('flag', None, 'software image %d %s' % (_i, _w))
    COORDS['7.%d.5' % _i] = ('bytes', 25, 'software image %d product code' % _i)
    COORDS['7.%d.6' % _i] = ('bytes', 16, 'software image %d image hash' % _i)
SW_CELLS = {5: 'product_code', 6: 'image_hash'}   # W1342: 7.I.5 / 7.I.6 -> the image's sw_images entry member
STATES = ('text', 'hex', 'v', 'per_unit', 'not_known')
TEXTS = ('src', 'note')
# the coordinates every MODEL document states, in one of the three states (W1327 S4: an absence is never ambiguous)
CORE = ('256.1', '256.2', '256.4', '257.1', '257.2', '7.0.1', '7.0.2', '7.0.3', '7.0.4', '7.1.1', '7.1.2', '7.1.3', '7.1.4')
LABEL = {'256.1': 'vendor_id', '257.1': 'equipment_id', '256.2': 'ont_version'}
NUM = {'257.2': ('omcc', 0, 255), '256.4': ('tm_option', 0, 2), '257.3': ('product_code', 0, 65535)}
FLAGS = ('committed', 'active', 'valid')
# THE MIB FILLER (W1334 §5.5): a MIB text repeats NO identity. The five identity fields of its `256 0` / `257 0` lines hold
# the filler — vendor id, version and equipment id NUL-filled (as a per-unit cell's field already was), OMCC version and vendor
# product code 0 — and the cell loop lays every cell in force over ME 256 / 257 / 7 of the MIB, whichever text built it
# (omcid_config.c ident_resolve, omcid_me_equip.c): a model's cell is the identity's one carrier. ONU-G's 4th field is NOT
# identity: the traffic management option the MODULE RUNS, latched by the ONU-G init (omcid_me_equip.c omcid_onu_g_init,
# OMCID-FIX(tm mode own)); cell 256.4 is what the OLT reads. Every text holds TM_RUN there (test_library.py refuses another)
FILLER = {'256.1': b'\0' * 4, '256.2': b'\0' * 14, '257.1': b'\0' * 20, '257.2': 0, '257.3': 0}
TM_RUN = 2
# the filler as the template loader's line spells it, by (class, field index): vendor id, version; equipment id, OMCC
# version, vendor product code
FILLER_TEXT = {('256', 2): '\\0' * 4, ('256', 3): '\\0' * 14, ('257', 2): '\\0' * 20, ('257', 3): '0x00', ('257', 4): '0x0000'}
_FIELD = re.compile(r'"[^"]*"|[^ \t]+')


def coord_of(cls, inst, attr):
    """the cell coordinate attribute ATTR of instance INST of class CLS is (COORDS' key), or None"""
    for k in ('%d.%d' % (cls, attr), '%d.%d.%d' % (cls, inst, attr)):
        if k in COORDS:
            return k
    return None


def cell_field(cls, inst, attr, size):
    """W1334 §5.3 THE CELLS' FIELDS — what a GENERATED line of the library compiler (lib_dist.py, a model's rows) holds at
    attribute ATTR of instance INST of class CLS, as `size` bytes: at a cell coordinate the FILLER (the identity's texts NUL,
    its numbers 0, a software image's attributes zero — the cell loop lays the cell in force over it), at ONU-G's 4th field
    TM_RUN (the option the module runs, never a decode's value); None elsewhere (the row's bytes)"""
    if (cls, attr) == (256, 4):
        return TM_RUN.to_bytes(size, 'big')
    c = coord_of(cls, inst, attr)
    if c is None:
        return None
    f = FILLER.get(c, 0)
    return f.ljust(size, b'\0')[:size] if isinstance(f, bytes) else f.to_bytes(size, 'big')


class Bad(Exception):
    pass


def state(cell):
    """value | per_unit | not_known — Bad on a cell in no or in several states"""
    if not isinstance(cell, dict):
        raise Bad('a cell is an object')
    extra = sorted(set(cell) - set(STATES) - set(TEXTS) - {'inferred', 'modes'})
    if extra:
        raise Bad('unknown member %s' % ', '.join(extra))
    got = [k for k in STATES if k in cell]
    if len(got) != 1:
        raise Bad('one state of %s (it has %s)' % (' | '.join(STATES), ', '.join(got) or 'none'))
    if 'inferred' in cell and (got[0] in ('per_unit', 'not_known') or not isinstance(cell['inferred'], str)
                               or not cell['inferred'].strip()):   # mutant:inferred_on_any_cell
        raise Bad('inferred says in words what a VALUE is inferred from (never on a per-unit / not-known cell, never empty)')
    if got[0] in ('per_unit', 'not_known'):
        if not isinstance(cell[got[0]], str) or not cell[got[0]].strip():
            raise Bad('%s says in words what a unit holds / what would settle it' % got[0])
        return got[0]
    return 'value'


def value(coord, cell):
    """the cell's value in its coordinate's kind — a text (text), 14 bytes (bytes), an int (num, flag) — or None when the cell
    is per unit / not known"""
    if coord not in COORDS:
        raise Bad('%s: not a coordinate the library takes (%s)' % (coord, ', '.join(sorted(COORDS))))
    kind, width, _ = COORDS[coord]
    try:
        st = state(cell)
    except Bad as e:
        raise Bad('%s: %s' % (coord, e))
    if isinstance(cell, dict) and 'modes' in cell:   # (W1444 TM: what the OLT reads per mode — 256.4 alone)
        pm = cell['modes']
        if coord != '256.4':
            raise Bad('%s: modes — a per-mode value is 256.4\'s alone (the traffic management option)' % coord)
        if not isinstance(pm, dict) or not pm or len(pm) > 8 or not all(
                isinstance(k, str) and isinstance(v, dict) and set(v) == {'v'} and isinstance(v['v'], int) and
                not isinstance(v['v'], bool) and NUM[coord][1] <= v['v'] <= NUM[coord][2] for k, v in pm.items()):
            raise Bad('%s: modes is {MODE: {"v": 0-2}} for 1-8 of the model\'s modes' % coord)
    if st != 'value':
        return None
    if kind in ('num', 'flag'):
        lo, hi = (0, 1) if kind == 'flag' else NUM[coord][1:]
        v = cell.get('v')
        if 'v' not in cell or isinstance(v, bool) or not isinstance(v, int) or not lo <= v <= hi:
            raise Bad('%s: a number %d-%d as {"v": N}' % (coord, lo, hi))
        return v
    if 'text' in cell:
        t = cell['text']
        if not isinstance(t, str) or not TEXT_OK.match(t) or len(t) > width:
            raise Bad('%s: a text of 1-%d printable ASCII characters, no blank at either end' % (coord, width))
        if kind == 'text':
            return t
        return t.encode('ascii').ljust(width, b'\0')
    if 'hex' in cell and kind == 'bytes':
        h = cell['hex']
        if not isinstance(h, str) or not re.fullmatch(r'(?:[0-9a-f]{2}){%d}' % width, h):
            raise Bad('%s: %d bytes as lower-case hex' % (coord, width))
        return bytes.fromhex(h)
    raise Bad('%s: its value is %s' % (coord, '{"text"} or {"hex"}' if kind == 'bytes' else '{"text"}'))


def compile_cells(identity, where='identity'):
    """the cells as a library model holds them (format 4's `cells`): {coordinate: cell} in COORDS' order — every cell
    stated, each as written but its `note`. Bad on a cell the format cannot carry (lower's rules: one state, the kind and
    width, the picture's flags for both images or neither, a picture's two versions values, a product code / hash riding on
    a version that is a value)"""
    if not isinstance(identity, dict):
        raise Bad('%s: an object of cells by coordinate' % where)
    val = {}
    for coord, cell in identity.items():
        if coord in TEXTS:
            continue
        try:
            val[coord] = value(coord, cell)
        except Bad as e:
            raise Bad('%s %s' % (where, e))
    ver = [val.get('7.%d.1' % i) for i in (0, 1)]
    fl = [[val.get('7.%d.%d' % (i, a)) for a in (2, 3, 4)] for i in (0, 1)]
    stated = [sum(f is not None for f in fl[i]) for i in (0, 1)]
    if any(n not in (0, 3) for n in stated) or stated[0] != stated[1]:
        raise Bad('%s: the software images\' flags (7.I.2-4) are values for BOTH images, all three each, or for neither '
                  '(an ME 7 picture is both instances)' % where)
    if stated[0] and (ver[0] is None or ver[1] is None):
        raise Bad('%s: the flags of both images are stated, so both versions (7.0.1, 7.1.1) must be values' % where)
    for i in (0, 1):
        # W1462 FV2 (the coordinator, 2026-12-07; W1462 SW item 2): a PRODUCT CODE also stands beside a version that is the
        # unit's own (per_unit) — the image in the other bank is the unit's, its product code the model's where the model's
        # builds all carry one (the G-010G-R: ES_PRO_CODE equal in every build, both banks of a real unit). An image HASH names
        # one image's bytes: it rides on a version that is a value, never on the unit's own
        own = 'per_unit' in (identity.get('7.%d.1' % i) or {})
        rides = sorted(SW_CELLS[a] for a in SW_CELLS if val.get('7.%d.%d' % (i, a)) is not None and not (a == 5 and own))
        if rides and ver[i] is None:
            raise Bad('%s: image %d\'s %s rides on its version\'s entry, and its version (7.%d.1) is not a value%s' % (
                where, i, ' / '.join(rides), i, '' if rides != ['product_code'] else ' nor the unit\'s own'))
    return {c: {k: v for k, v in identity[c].items() if k != 'note'} for c in COORDS if c in identity}


def picture(cells):
    """the cells are an ME 7 picture: every flag of both images a value"""
    return all(cells.get('7.%d.%d' % (i, a), {}).get('v') is not None for i in (0, 1) for a in (2, 3, 4))


def mib_identity(text):
    """what a MIB text's own `256 0 …` / `257 0 …` lines hold at the identity's coordinates — {'256.1': b'…', '256.2': …,
    '257.1': …, '257.2': N, '257.3': N} (the template loader's syntax: blank-separated fields, a quoted field may hold blanks,
    \\0 and \\xNN escapes) — and 'tm': the ONU-G line's 4th field. That field is NOT 256.4: it is the traffic management option
    the MODULE RUNS (its queues' mode — OMCID-FIX(tm mode own), W1164), latched by the ONU-G init; cell 256.4 is what the OLT
    reads. A text holds the FILLER at the coordinates (check_filler) and TM_RUN in 'tm' (test_library.py)"""
    def fields(line):
        out, i, n = [], 0, len(line)
        while i < n:
            if line[i] in ' \t':
                i += 1
                continue
            if line[i] == '"':
                j = line.index('"', i + 1)
                out.append(line[i + 1:j])
                i = j + 1
                continue
            j = i
            while j < n and line[j] not in ' \t':
                j += 1
            out.append(line[i:j])
            i = j

        return out

    def raw(f):
        b, i = bytearray(), 0
        while i < len(f):
            if f[i] == '\\' and f[i + 1:i + 2] == 'x':
                b.append(int(f[i + 2:i + 4], 16))
                i += 4
            elif f[i] == '\\' and f[i + 1:i + 2] == '0':
                b.append(0)
                i += 2
            else:
                b.append(ord(f[i]))
                i += 1
        return bytes(b)

    got = {}
    for line in text.splitlines():
        s = line.strip()
        if s.startswith('256 0 '):
            f = fields(s)
            got['256.1'], got['256.2'], got['tm'] = raw(f[2]), raw(f[3]), int(f[5], 0)
        elif s.startswith('257 0 '):
            f = fields(s)
            got['257.1'], got['257.2'], got['257.3'] = raw(f[2]), int(f[3], 0), int(f[4], 0)
    return got


def check_filler(text, where='identity'):
    """[problem] — every identity field of a MIB text's `256 0` / `257 0` lines that holds anything but the FILLER (the cells are
    the identity's one carrier: the cell loop lays them over the MIB, W1334 §5.5): the coordinate, what the text holds there,
    the filler it must hold. A text field is compared as the loader stores it — zero-filled to its width (a generated line
    writes `\\0` once)"""
    try:
        line = mib_identity(text)
    except (ValueError, IndexError) as e:
        return ['%s: the MIB text\'s 256 / 257 line does not parse (%s)' % (where, e)]
    bad = []
    for coord, want in sorted(FILLER.items()):
        got = line.get(coord)
        if isinstance(got, bytes):   # (the bytes the loader stores: the token zero-filled to the attribute's width, cut at it)
            got = got[:len(want)].ljust(len(want), b'\0')
        if coord in line and got != want:
            bad.append('%s: the MIB text holds %r at %s (%s) where a text holds the filler %r: the model\'s cell %s is the '
                       'one carrier' % (where, line[coord], coord, COORDS[coord][2], want, coord))
    return bad


def fill(text):
    """text with the FILLER in the five identity fields of its `256 0` / `257 0` lines — every other field, blank and line as it
    is (lib_dist.lift: an exported profile's own text, whatever identity it held, becomes a text of the library)"""
    out = []
    for line in text.split('\n'):
        s = line.lstrip()
        cls = s.split(' ', 1)[0] if s.startswith(('256 0 ', '257 0 ')) else None
        if cls:
            spans = [m.span() for m in _FIELD.finditer(line)]
            for k in sorted((k for c, k in FILLER_TEXT if c == cls), reverse=True):
                if k < len(spans):
                    x, y = spans[k]
                    line = line[:x] + FILLER_TEXT[(cls, k)] + line[y:]
        out.append(line)
    return '\n'.join(out)


def selftest():
    bad = 0

    def expect(name, fn, want):
        nonlocal bad
        try:
            got = fn()
        except Bad as e:
            got = 'Bad: %s' % e
        ok = got == want if not (isinstance(want, str) and want == 'Bad') else isinstance(got, str) and got.startswith('Bad')
        bad += not ok
        print('  %-6s %s%s' % ('PASS' if ok else 'FAIL', name, '' if ok else ': got %r' % (got,)))

    ident = {'256.1': {'text': 'ALCL', 'src': 'a'}, '257.1': {'per_unit': 'the unit\'s flash'}, '256.2': {'not_known': 'a label'},
             '257.2': {'v': 160}, '7.0.1': {'text': 'V1.0', 'src': 's0'}, '7.1.1': {'per_unit': 'the other bank'}}
    want = {k: v for k, v in ident.items()}
    expect('values, per unit and not known: every cell as written', lambda: compile_cells(ident), want)
    expect('a note stays in the source', lambda: compile_cells(dict(ident, **{'256.1': {'text': 'ALCL', 'note': 'n'}}))['256.1'],
           {'text': 'ALCL'})
    expect('the cells in the coordinates\' order', lambda: list(compile_cells(ident)),
           [c for c in COORDS if c in ident])
    pic = dict(ident)
    pic.update({'7.1.1': {'hex': '00' * 14}, '7.0.2': {'v': 1}, '7.0.3': {'v': 1}, '7.0.4': {'v': 1}, '7.1.2': {'v': 0},
                '7.1.3': {'v': 0}, '7.1.4': {'v': 1}})
    expect('a picture: both images with their flags', lambda: picture(compile_cells(pic)), True)
    expect('no picture without the flags', lambda: picture(compile_cells(ident)), False)
    expect('image 1\'s version alone', lambda: compile_cells(dict(ident, **{'7.0.1': {'not_known': 'x'}, '7.1.1': {'text': 'V2'}}))[
        '7.1.1'], {'text': 'V2'})
    expect('W1334 §5.1 C5: a value held on inference keeps its words (the unit shows them)',
           lambda: compile_cells(dict(ident, **{'256.1': {'text': 'ALCL', 'inferred': 'a label settles it'}}))['256.1'],
           {'text': 'ALCL', 'inferred': 'a label settles it'})
    expect('W1462 FV2: a product code stands beside a version that is the unit\'s own (image 1\'s per_unit)',
           lambda: compile_cells(dict(ident, **{'7.1.5': {'text': 'CXC 173'}}))['7.1.5'], {'text': 'CXC 173'})
    expect('W1342: a product code and an image hash ride on their image\'s version',
           lambda: sorted(compile_cells(dict(ident, **{'7.0.5': {'text': 'CXC 173'}, '7.0.6': {'hex': 'ab' * 16}}))),
           sorted(list(ident) + ['7.0.5', '7.0.6']))
    for name, mut in (
            ('a coordinate outside the table', {'9.9': {'v': 1}}),
            ('a cell in two states', {'256.1': {'text': 'ALCL', 'per_unit': 'x'}}),
            ('a cell in no state', {'256.1': {'src': 'x'}}),
            ('a text too wide', {'256.1': {'text': 'ALCLX'}}),
            ('a text ending in a blank', {'256.2': {'text': 'V1 '}}),
            ('a number as text', {'257.2': {'text': '160'}}),
            ('a number out of range', {'256.4': {'v': 3}}),
            ('a hex label value', {'257.1': {'hex': '00' * 20}}),
            ('hex of the wrong width', {'7.0.1': {'hex': '00' * 13}}),
            ('flags for one image only', {'7.0.2': {'v': 1}, '7.0.3': {'v': 1}, '7.0.4': {'v': 1}}),
            ('two of the three flags', dict(pic, **{'7.1.4': {'not_known': 'x'}})),
            ('a picture with one version unknown', dict(pic, **{'7.1.1': {'per_unit': 'x'}})),
            ('an empty not_known', {'256.2': {'not_known': ' '}}),
            ('a product code too wide', {'7.0.5': {'text': 'X' * 26}}),
            ('an image hash of the wrong width', {'7.0.6': {'hex': '00' * 15}}),
            ('a product code with no version to ride on', {'7.1.1': {'not_known': 'x'}, '7.1.5': {'text': 'CXC'}}),
            ('an image hash beside a version that is the unit\'s own', {'7.1.6': {'hex': 'ab' * 16}}),
            ('inferred on a per-unit cell', {'257.1': {'per_unit': 'the unit\'s flash', 'inferred': 'x'}}),
            ('inferred on a not-known cell', {'256.2': {'not_known': 'a label', 'inferred': 'x'}}),
            ('an empty inferred', {'256.1': {'text': 'ALCL', 'inferred': ' '}})):
        d = dict(ident)
        d.update(mut)
        expect('refused: ' + name, lambda d=d: compile_cells(d), 'Bad')
    # W1334 §5.5 THE MIB FILLER: a text holds the filler in its five identity fields, and fill() writes exactly that
    held = '256 0 ALCL 3FE49165BDAA\\0\\0 00000000 2 0 1 0 0\n257 0 G-010G-R\\0\\0\\0\\0\\0\\0\\0\\0\\0\\0\\0\\0 0xa0 0x0154 1 1\n'
    fl = fill(held)
    expect('fill(): the filler in the five fields, every other field kept', lambda: fl,
           '256 0 ' + '\\0' * 4 + ' ' + '\\0' * 14 + ' 00000000 2 0 1 0 0\n257 0 ' + '\\0' * 20 + ' 0x00 0x0000 1 1\n')
    expect('a text holding the filler', lambda: check_filler(fl), [])
    expect('a text holding the filler as one NUL a field (the loader zero-fills: a generated line)',
           lambda: check_filler('256 0 \\0 \\0 \\0 0x02\n257 0 \\0 0x00 0x0000\n'), [])
    expect('the text that held the identity: all five refused', lambda: len(check_filler(held)), 5)
    expect('the 4th field of ONU-G read apart (the option the module runs)', lambda: mib_identity(fl)['tm'], TM_RUN)
    expect('fill() keeps a line it does not own', lambda: fill('7 0 V1\\0 1 1 1\n'), '7 0 V1\\0 1 1 1\n')
    # W1334 §5.3 THE CELLS' FIELDS: a generated line's fields at the coordinates (lib_dist.py's rows compile)
    expect('a generated line: the vendor id field is the filler', lambda: cell_field(256, 0, 1, 4), b'\0' * 4)
    expect('a generated line: ONU-G\'s 4th field is the option the module runs', lambda: cell_field(256, 0, 4, 1),
           bytes([TM_RUN]))
    expect('a generated line: the OMCC version field is 0', lambda: cell_field(257, 0, 2, 1), b'\0')
    expect('a generated line: a software image\'s version field is zero', lambda: cell_field(7, 1, 1, 14), b'\0' * 14)
    expect('a generated line: an attribute at no coordinate is the row\'s', lambda: cell_field(256, 0, 5, 1), None)
    expect('a generated line: ME 7 instance 2 is no coordinate', lambda: cell_field(7, 2, 1, 14), None)
    for name, old, new in (('a vendor id', '256 0 ' + '\\0' * 4 + ' ', '256 0 ALCL '),
                           ('a version', '\\0' * 14 + ' 0000', 'V1' + '\\0' * 12 + ' 0000'),
                           ('an equipment id', '257 0 ' + '\\0' * 4, '257 0 GN\\0\\0'),
                           ('an OMCC version', ' 0x00 0x0000', ' 0xa0 0x0000'),
                           ('a product code', ' 0x00 0x0000', ' 0x00 0x0154'),
                           ('blanks for NULs', '256 0 ' + '\\0' * 4 + ' ', '256 0 "    " ')):
        mut = fl.replace(old, new, 1)
        expect('refused: %s in the text (%s)' % (name, 'planted' if mut != fl else 'NOT PLANTED'),
               lambda mut=mut: len(check_filler(mut)) == 1 and mut != fl, True)
    # the mutant (W1334 §5.1 C5): the guard taken out of a copy of this module — the per-unit cell carrying `inferred` must then
    # pass, so the refusal case above is what sees it
    src = open(__file__, encoding='utf-8').read()
    guard = "if 'inferred' in cell and (got[0] in " + "('per_unit', 'not_known') or not isinstance(cell['inferred'], str)"
    ns = {'__name__': 'ident_cells_mutant'}
    mut_ok = src.count(guard) == 1
    if mut_ok:
        exec(compile(src.replace(guard, "if 'inferred' in cell and (" + "not isinstance(cell['inferred'], str)"), 'mutant', 'exec'),
             ns)
        try:
            ns['compile_cells'](dict(ident, **{'257.1': {'per_unit': 'the unit\'s flash', 'inferred': 'x'}}))
        except ns['Bad']:
            mut_ok = False
    bad += not mut_ok
    print('  %-6s mutant \'inferred accepted on a per-unit cell\' seen by its refusal case' % ('PASS' if mut_ok else 'FAIL'))
    print('ident_cells selftest: %s' % ('PASSED' if not bad else 'FAILED (%d)' % bad))
    return 1 if bad else 0


if __name__ == '__main__':
    if sys.argv[1:] == ['--selftest']:
        sys.exit(selftest())
    print(__doc__.strip())
    sys.exit(0 if sys.argv[1:] in (['-h'], ['--help']) else 2)
