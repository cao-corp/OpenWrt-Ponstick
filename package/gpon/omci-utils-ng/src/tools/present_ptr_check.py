#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
r"""present_ptr_check.py — W1440 stage S4b (port_scoping/a4_specs/W1440_presentation_design.md §2.2): THE BOUNDARY's two checks.

(A) THE POINTER TABLE against the class descriptor tables. omcid_present.c's table (the rows between `present-ptr-table-begin`
and `-end`) names every attribute whose value is the id of a T-CONT 262, a priority queue 277 or a traffic scheduler 278 — the
values the dispatcher converts between the OLT's ids and the engine's. Every CANDIDATE is a table row or a row of EXCLUDE below,
each with its reason; a candidate in neither, a table row no descriptor holds (or of another size, or aiming elsewhere than 262 /
277 / 278), and an EXCLUDE row that matches no candidate (stale) fail.
  CANDIDATES: every attribute of src/omcid/me_desc/omcid751_me.json (stock2's own tables) and omcid819_later.json (its appended
  attributes and its A4 layouts) whose format is PTR or whose name reads like a pointer (NAME_RE), and every attribute of the
  OEM class tables (src/presets/oem_tables/*.json: the library's decoded vendor tables — a vendor class that names a queue)
  whose name reads like one.
  EXCLUDE kinds: `target` (the value names an ME of another class: the reason names it) · `notptr` (a count, an option, an enum
  the name only resembles) · `store` (a class omcid keeps STORE-ONLY — its model row's fallback, no handler group: what the OLT
  wrote is read back, nothing runs it, so a shown id stays a shown id; checked: no `.class_id = N,` in any omcid_me_*.c).
(B) THE LINT (design S4b): outside omcid_present.c/.h nothing converts between shown and engine ids — no source under src/ but
those two (and src/omcid/test/) names an entry's `run_id` / `run_cls` or seal's OMCID_ME_F_PRESENT_INTERNAL, and the boundary's
functions are called only where CALLERS says (the dispatcher; the named joins).

usage: present_ptr_check.py [--root DIR] [--selftest]      (DIR = omci-utils-ng; default: this script's parent)
exit 0 clean · 1 a finding · 2 broken probe (the table, a descriptor file or the sources not read: a check that read nothing
must not pass) · 3 usage. Run by `make -C omci-utils-ng test-omcid`.

Limitations: the candidate set is lexical over names (NAME_RE) plus the PTR format — a pointer the descriptors neither type PTR
nor name like one is not seen (stock2's 277 attribute 6 "Related port" is in by name); the OEM tables carry no format, names
only. The lint is lexical (a conversion written with other names is not seen).
"""
import argparse
import glob
import json
import os
import re
import sys

NAME_RE = re.compile(r'ptr|pointer|point\b|pt_\d|pt$|related.?port|tcont|t-cont|queue.*(ptr|pt)|sched.*(ptr|pt)|^p_', re.I)
QOS = (262, 277, 278)

# ---- EXCLUDE: (class, attribute) -> (kind, reason) -------------------------------------------------------------------------
_T = 'target'
_N = 'notptr'
_S = 'store'
EXCLUDE = {}


def _ex(kind, reason, *keys):
    for k in keys:
        EXCLUDE[k] = (kind, reason)


_ex(_T, 'threshold data 1/2 id: names a threshold data ME 273 / 274', (24, 2), (51, 2), (52, 2), (89, 2), (267, 2), (276, 2),
    (296, 2), (312, 2), (321, 2), (322, 2), (341, 2), (343, 2))
_ex(_T, 'protection profile / working / protection pointer: a protection data ME 279 or an ANI-G', (5, 6), (279, 1), (279, 2))
_ex(_T, 'MAC bridge port: bridge id names a MAC bridge service profile 45', (47, 1))
_ex(_T, 'MAC bridge port TP pointer: a termination point (11, 266, 130, 134, 281, 329, …), never a QoS entity', (47, 4))
_ex(_T, 'a traffic descriptor 280 (inbound / outbound, the GEM CTP\'s, the rate limiter\'s)', (47, 11), (47, 12), (268, 5),
    (268, 9), (298, 3), (298, 4), (298, 5))
_ex(_T, 'associated ME of a VLAN tagging / extended VLAN operation: a bridge port, mapper, UNI, IP host, IW TP — not QoS',
    (78, 5), (171, 7))
_ex(_T, '802.1p mapper: its TP and its eight interworking TP pointers (a GEM IW TP 266, …) — not QoS', (130, 1), (130, 2),
    (130, 3), (130, 4), (130, 5), (130, 6), (130, 7), (130, 8), (130, 9))
_ex(_T, 'GEM interworking TP / multicast GEM IW TP: its GEM port network CTP 268 — the CTP is not a bound class (design §2.4)',
    (266, 1), (281, 1))
_ex(_T, 'GEM IW TP / multicast GEM IW TP: service profile, interworking TP, GAL profile 272 — not QoS', (266, 3), (266, 4),
    (266, 7), (281, 3), (281, 4), (281, 7))
_ex(_T, 'IP / TCP-UDP / network address / large string family: 134, 136, 137, 148, 157 — not QoS', (136, 4), (137, 1),
    (137, 2), (138, 5), (143, 8), (250, 9), (250, 10), (329, 4), (335, 5), (335, 8), (340, 2), (318, 4), (318, 5))
_ex(_T, 'the voice family (VoIP, SIP, MGC, POTS, ISDN, TDM): its own MEs — not QoS', (13, 1), (44, 1), (44, 9), (53, 2),
    (58, 14), (80, 2), (139, 1), (139, 2), (139, 3), (142, 2), (142, 16), (146, 6), (146, 7), (146, 8), (150, 1), (150, 2),
    (150, 5), (150, 14), (150, 15), (153, 1), (153, 7), (153, 8), (153, 9), (153, 10), (155, 1), (155, 2), (155, 3),
    (155, 11), (282, 4), (282, 5), (807, 2), (808, 10))
_ex(_T, 'the 802.11 family: a PPTP 802.11 UNI / its antennas — not QoS', (94, 2), (95, 11), (95, 13))
_ex(_T, 'ONU-G non-OMCI management identifier — not QoS', (264, 4))
_ex(_T, 'MAC bridge port / rate limiter parent: a bridge 45 / a bridge port 47 — not QoS', (298, 1))
_ex(_T, 'Dot1ag: maintenance domain 299, a layer-2 entity, an MA 300 — not QoS', (300, 1), (302, 1), (302, 3))
_ex(_T, 'multicast subscriber / operations: a multicast operations profile 309 — not QoS', (310, 2), (529, 5))
_ex(_T, 'file transfer controller: its GEM IW TP 266 — not QoS', (318, 8))
_ex(_T, 'vendor classes naming an IP host, a TCP/UDP config, a PPTP, a string, a WAN or link ME — not QoS (by their names in '
    'the OEM tables)', (245, 1), (254, 7), (65284, 13), (65284, 15), (65285, 3), (65290, 3), (65291, 15), (65292, 1),
    (65293, 9), (65297, 1), (65298, 3), (65301, 3), (65305, 5), (65305, 6), (65306, 1), (65306, 2), (65314, 2), (65315, 4),
    (65321, 1), (65321, 2), (65326, 2), (65330, 2), (65330, 3), (65330, 5), (65330, 6), (65330, 8), (65377, 1),
    (65377, 2))
_ex(_N, 'a count, an option or an enum the name only resembles', (6, 11), (130, 10), (130, 13), (146, 3), (150, 12),
    (155, 7), (256, 5), (263, 2), (263, 4), (263, 5), (263, 16), (266, 2), (277, 1), (281, 2), (329, 5), (334, 17),
    (426, 17), (65534, 3))
_ex(_N, 'ONU-G traffic management option (an enum): under 1 (rate controlled) G.988 has 268 attribute 4 name a T-CONT — the '
    'engine reads that pointer as a queue whatever the option (omcid_api_gem.c), so the table converts it as one; recorded '
    'for S4c', (256, 4))
_ex(_S, 'ZTE\'s alternative upstream priority queue pointers: name 277 instances, but omcid keeps class 240 store-only (no '
    'handler group): read back as written (design risk 8: safe by construction; a handler for it joins the table)',
    (240, 1), (240, 2), (240, 3), (240, 4), (240, 5), (240, 6), (240, 7), (240, 8))
_ex(_S, 'the vendor class 242\'s pointer to the vendor class 243 (the Technicolor / ZTE queue map): store-only in omcid',
    (242, 2))

# ---- THE LINT: who may call the boundary ------------------------------------------------------------------------------------
CALLERS = {
    'omcid_present_in_id': {'omcid_dispatch.c'},
    'omcid_present_in_content': {'omcid_dispatch.c'},
    'omcid_present_out': {'omcid_dispatch.c'},
    'omcid_present_bound_of': {'omcid_dispatch.c'},
    'omcid_present_set_taken': {'omcid_dispatch.c'},
    'omcid_present_rsp_out': {'omcid_alarm.c', 'omcid_me_equip.c'},   # the joins (notify_emit; the test result, W1440 HV), named in omcid_present.h
    'omcid_present_bind': {'omcid_mib.c', 'omcid_persona.c'},         # bind on first use (the part after); S4c binds inside
    'omcid_present_rebind': {'omcid_mib.c', 'omcid_persona.c', 'omcid_dispatch.c'},
    'omcid_present_seal': {'omcid_mib.c', 'omcid_persona.c', 'omcid_dispatch.c'},
    # W1440 S4c: THE UPLOAD (the snapshot in the OLT's space, a presented class's walk, a plan record's instance)
    'omcid_present_snap': {'omcid_mib.c'},
    'omcid_present_class_on': {'omcid_mib.c'},
    'omcid_present_shown_id': {'omcid_mib.c'},
    'omcid_present_internal': {'omcid_mib.c', 'omcid_alarm.c'},      # (an internal instance: its getter only; no Get all alarms)
    # W1440 S4c: BOTH IDS and THE RECORD where a human reads them (the Service Map, persona.json)
    'omcid_present_olt_id': {'omcid_place.c'},
    'omcid_present_bound_at': {'mibdump.c'},                          # the binding as built: the dump's `bind` lines
    'omcid_present_not_run_render': {'omcid_svc.c', 'omcid_profile.c'},
}
OWN = {'omcid_present.c', 'omcid_present.h'}
FORBIDDEN = re.compile(r'\brun_id\b|\brun_cls\b|\bOMCID_ME_F_PRESENT_INTERNAL\b')
ROW_RE = re.compile(r'\{\s*(\d+)\s*,\s*(\d+)\s*,\s*(\d+)\s*,\s*(\d+)\s*,\s*(PA_\w+)\s*\}')


def strip_c(text):
    """comments and strings out (positions of lines kept)"""
    out, i, n = [], 0, len(text)
    while i < n:
        c = text[i]
        if text.startswith('/*', i):
            j = text.find('*/', i + 2)
            j = n if j < 0 else j + 2
            out.append(re.sub(r'[^\n]', ' ', text[i:j]))
            i = j
        elif text.startswith('//', i):
            j = text.find('\n', i)
            j = n if j < 0 else j
            out.append(' ' * (j - i))
            i = j
        elif c in '"\'':
            j = i + 1
            while j < n and text[j] != c:
                j += 2 if text[j] == '\\' else 1
            out.append(c + ' ' * max(0, min(j, n) - i - 1) + (c if j < n else ''))
            i = j + 1
        else:
            out.append(c)
            i += 1
    return ''.join(out)


def read_table(text):
    a = text.find('present-ptr-table-begin')
    b = text.find('present-ptr-table-end')
    if a < 0 or b < a:
        return None
    rows = {}
    for m in ROW_RE.finditer(strip_c(text[a:b].split('\n', 1)[1] if '\n' in text[a:b] else '')):
        rows[(int(m.group(1)), int(m.group(2)))] = (int(m.group(3)), int(m.group(4)), m.group(5))
    return rows


def candidates(desc751, desc819, oem_tables):
    """(class, attr) -> {'size': bytes or None, 'src': [...]}"""
    cand = {}

    def add(c, n, size, src):
        e = cand.setdefault((int(c), int(n)), {'size': None, 'src': []})
        if size is not None and e['size'] is None:
            e['size'] = int(size)
        e['src'].append(src)

    for c, e in desc751.get('classes', {}).items():
        for a in e.get('attrs', []):
            if a.get('fmt') == 'PTR' or NAME_RE.search(a.get('name', '')):
                add(c, a['n'], a.get('size'), '751:' + a.get('name', ''))
    for c, l in desc819.get('append', {}).items():
        for a in l:
            if a.get('fmt') == 'PTR' or NAME_RE.search(a.get('name', '')):
                add(c, a['n'], a.get('size'), '819:' + a.get('name', ''))
    for c, e in desc819.get('a4', {}).items():
        for a in e.get('attrs', []):
            if a.get('fmt') == 'PTR' or NAME_RE.search(a.get('name', '')):
                add(c, a['n'], a.get('size'), '819a4:' + a.get('name', ''))
    for name, t in oem_tables:
        for tb in t.get('tables', []):
            for a in (tb.get('attrs') or []):
                if NAME_RE.search(a.get('name') or ''):
                    add(tb['class'], a['n'], None, name + ':' + (a.get('name') or ''))
    return cand


def sizes751(desc751):
    return {(int(c), a['n']): a.get('size') for c, e in desc751.get('classes', {}).items() for a in e.get('attrs', [])}


def check_table(table, cand, sz, handler_classes):
    bad = []
    for k, (size, target, how) in sorted(table.items()):
        if k not in sz:
            bad.append('table row %s: no such attribute in stock2\'s descriptor tables' % (k,))
        elif sz[k] != size:
            bad.append('table row %s: size %d, the descriptor says %s' % (k, size, sz[k]))
        if target not in QOS:
            bad.append('table row %s: aims at class %d — the boundary converts ids of 262 / 277 / 278 only' % (k, target))
        if how == 'PA_HIGH_US' and size != 4:
            bad.append('table row %s: a high-16-bit row of a %d-byte attribute' % (k, size))
    for k in sorted(cand):
        if k in table:
            if k in EXCLUDE:
                bad.append('%s is a table row AND excluded (%s)' % (k, EXCLUDE[k][1]))
            continue
        if k not in EXCLUDE:
            bad.append('candidate %s (%s) is neither a table row nor a reasoned exclusion' %
                       (k, ', '.join(sorted(set(cand[k]['src']))[:3])))
        elif EXCLUDE[k][0] == _S and k[0] in handler_classes:
            bad.append('%s is excluded as store-only, but class %d has a handler group now: it joins the table or gets '
                       'another reason' % (k, k[0]))
    for k in sorted(EXCLUDE):
        if k not in cand:
            bad.append('EXCLUDE row %s matches no candidate (stale: %s)' % (k, EXCLUDE[k][1]))
    return bad


def check_lint(sources):
    """sources: {relative path: text} of src/**/*.c|h — the lint's findings"""
    bad = []
    names = re.compile(r'\b(' + '|'.join(sorted(CALLERS)) + r')\s*\(')
    for path, text in sorted(sources.items()):
        base = os.path.basename(path)
        if base in OWN or '/test/' in '/' + path:
            continue
        code = strip_c(text)
        for no, line in enumerate(code.split('\n'), 1):
            if FORBIDDEN.search(line):
                bad.append('%s:%d: names a BOUND entry\'s engine id or seal\'s mark outside omcid_present.c' % (path, no))
            for m in names.finditer(line):
                if base not in CALLERS[m.group(1)]:
                    bad.append('%s:%d: calls %s — the boundary\'s converters are the dispatcher\'s (and the named joins\')' %
                               (path, no, m.group(1)))
    return bad


def handler_classes_of(sources):
    out = set()
    for path, text in sources.items():
        if os.path.basename(path).startswith('omcid_me_') and path.endswith('.c'):
            out.update(int(x) for x in re.findall(r'\.class_id\s*=\s*(\d+)\s*,', strip_c(text)))
    return out


def load(root):
    src = os.path.join(root, 'src')
    with open(os.path.join(src, 'omcid', 'omcid_present.c')) as f:
        ptext = f.read()
    with open(os.path.join(src, 'omcid', 'me_desc', 'omcid751_me.json')) as f:
        d751 = json.load(f)
    with open(os.path.join(src, 'omcid', 'me_desc', 'omcid819_later.json')) as f:
        d819 = json.load(f)
    oem = []
    for p in sorted(glob.glob(os.path.join(src, 'presets', 'oem_tables', '*.json'))):
        with open(p) as f:
            t = json.load(f)
        oem.append((t.get('oem', os.path.basename(p)), t))
    sources = {}
    for p in glob.glob(os.path.join(src, '**', '*.[ch]'), recursive=True):
        with open(p, errors='replace') as f:
            sources[os.path.relpath(p, root)] = f.read()
    return ptext, d751, d819, oem, sources


def run(ptext, d751, d819, oem, sources):
    table = read_table(ptext)
    if not table or not d751.get('classes') or not oem or len(sources) < 50:
        return None, ['broken probe: table %s, stock2 classes %d, OEM tables %d, sources %d' %
                      (len(table or {}), len(d751.get('classes', {})), len(oem), len(sources))]
    cand = candidates(d751, d819, oem)
    bad = check_table(table, cand, sizes751(d751), handler_classes_of(sources)) + check_lint(sources)
    return (table, cand), bad


def selftest(root):
    ptext, d751, d819, oem, sources = load(root)
    fails = []
    ok, bad = run(ptext, d751, d819, oem, sources)
    if ok is None or bad:
        fails.append('the tree itself does not pass: %s' % (bad[:3],))
    planted = [
        ('a table row removed (268 attribute 2)', ptext.replace('{ 268, 2, 2, 262, PA_WHOLE },', ''), sources, '(268, 2)'),
        ('a table row of the wrong size', ptext.replace('{ 277, 7, 2, 278, PA_WHOLE }', '{ 277, 7, 4, 278, PA_WHOLE }'),
         sources, '(277, 7): size'),
        ('a row aiming elsewhere', ptext.replace('{ 278, 2, 2, 278, PA_WHOLE }', '{ 278, 2, 2, 280, PA_WHOLE }'), sources,
         'aims at class 280'),
        ('run_id read outside the table', ptext, dict(sources, **{'src/omcid/omcid_place.c': 'int f(void){return e->run_id;}'}),
         'omcid_place.c:1'),
        ('a converter called from a reader', ptext,
         dict(sources, **{'src/omcid/omcid_api_qos.c': 'void g(void){ omcid_present_in_id(0, 277, 1, 0); }'}),
         'omcid_api_qos.c:1: calls omcid_present_in_id'),
        ('a comment naming run_id is no finding', ptext,
         dict(sources, **{'src/omcid/omcid_svc.c': '/* run_id */ int h;'}), None),
    ]
    for what, pt, srcs, want in planted:
        _, b = run(pt, d751, d819, oem, srcs)
        hit = any(want in x for x in b) if want else not b
        if not hit:
            fails.append('planted "%s" not %s (findings: %s)' % (what, 'caught' if want else 'clean', b[:2]))
    _, b = run('', d751, d819, oem, sources)
    if not any('broken probe' in x for x in b):
        fails.append('an unread table is not a broken probe')
    for f in fails:
        print('SELFTEST FAIL: ' + f)
    print('present_ptr_check selftest: %d planted cases, %d failure(s)' % (len(planted) + 1, len(fails)))
    return 1 if fails else 0


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('--root', default=os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    ap.add_argument('--selftest', action='store_true')
    try:
        a = ap.parse_args()
    except SystemExit:
        return 3
    if a.selftest:
        return selftest(a.root)
    try:
        res, bad = run(*load(a.root))
    except (OSError, ValueError) as e:
        print('present_ptr_check: broken probe: %s' % e)
        return 2
    if res is None:
        print('present_ptr_check: ' + bad[0])
        return 2
    for b in bad:
        print('present_ptr_check: ' + b)
    table, cand = res
    print('present_ptr_check: %d table rows, %d candidates (%d excluded: %d target, %d not a pointer, %d store-only), '
          '%d finding(s)' % (len(table), len(cand), len(EXCLUDE), sum(1 for v in EXCLUDE.values() if v[0] == _T),
                             sum(1 for v in EXCLUDE.values() if v[0] == _N), sum(1 for v in EXCLUDE.values() if v[0] == _S),
                             len(bad)))
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
