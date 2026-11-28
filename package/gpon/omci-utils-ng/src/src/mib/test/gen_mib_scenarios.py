#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""gen_mib_scenarios.py — the MIBs the MIB viewer's tests and page renders run on (TASKS #520): src/mib/test/scenarios/*.json.

    gen_mib_scenarios.py [--check]      (--check: rc 1 when a committed scenario differs from what this file generates)

A scenario is what omcid would hold: the MIB (fake_mib.py's format: [[class, inst, {attr: "hex" | [rows]}], …]), the MIB
TEMPLATE omcid loaded (a real vendor file, by name), the OMCI recording as `omci_trace` prints it, the files our tools leave
(ngd.json), and `hidden` (instances whose meg says "Upload = no": a template line starting with "?").

WHERE EACH COMES FROM (DATA unless marked):
  real_stock2       the CAPTURED stock2 MIB (src/mib/test/fixtures/real_stock2, served verbatim by fake_mib --replay), stock2's
                    own default template data_1g_8q_us1280_ds512.ini, an empty recording (a fibre-less bench never sees an OLT)
  r599_daniil_veip  the second tester's r599 VEIP run (port_scoping/tester_logs/2026-10-01_r599_tester2_veip/: the recording's
                    lines VERBATIM — with his consent they carry attribute values — and the model.json of tick 240 in
                    src/assist/test/fixtures/r599_daniil_veip.json): the VEIP template data_1v_8q.ini as the base, every create
                    the recording shows, the values the model decoded (GEM 540 / alloc-ID 308, VLAN 2007 on mapper 1, broadcast
                    4094, multicast 4095, the UNI-side ME 171 rows), the refused ME 84 0x0101. SYNTHESIZED (INFERENCE): the
                    recording's MIB reset and upload records before #241 (his logger kept the last 256 records only), the
                    attribute values the recording and the model do not show (port numbers, GAL payload size), and the
                    companions omcid creates (46 with a 45; 48/49/50/79 with a 47 — DATA of #487's captures, fake_omcid.py AUTO)
  r599_daniil_pptp  the same line in PPTP mode (tester_logs/2026-10-01_r599_tester2_pptp): the PPTP template, the UNI-side port
                    on PPTP 0x0101, no refused filter
  r599_wacke_veip   Wacke Cao's r599 VEIP run on a ZTE OLT (tester_logs/2026-10-01_r599_wacke_veip/: the recording's header lines
                    VERBATIM — no consent, so no values — and run-syslog's vlan_injector lines): the creates and the refusals
                    (PPTP 0x0001-0x0004 Set/Get -> 5, vendor ME 247 -> 5), the injector's bridge port 65534 on VEIP 0x0101
                    (vlan_injector's port, no record of it since TASKS #672) and its ME 171 0x0101 (the recording's "[not sent: …]" answers).
                    SYNTHESIZED (INFERENCE): every attribute VALUE (GEM port ids = the CTP ids, alloc-ID 1025, the filter VLAN)
  dangling          a PPTP line whose pointers name MEs that do not exist (a bridge port -> GEM IW TP 0x0099, a GEM CTP ->
                    T-CONT 0x8009, a ME 171 -> bridge port 0x7777, a ME 84 without its bridge port) — synthetic
  stored            (W1101) the dangling line plus omcid's record of what its default policy STORED (persona.json
                    persona.accepted[], omci_stats.json mib.last_reset_s): two of those targets stored (not dangling: `exists`
                    2, mib.stored), one only probed and one stored before the newest MIB reset (still dangling) — synthetic
  tables            IPTV: ME 309 with three dynamic ACL rows, ME 310, ME 171 with five rules, ME 49 with a MAC filter row,
                    an AVC and a refused Create (instance exists) in the recording, a LOCAL ME 171 0xF010 (hidden) and the
                    Service Map whose overlay names it (`service_map`: omcid's service_map.json, W986) — synthetic
  secrets           canary credentials in every class the credential rule names (ONU-G serial, the circuit pack's serial
                    (ME 6 attribute 3, W813), 65530 LOID and password, 148) and PERSONAL canaries (157, 134 — D38/W815: no
                    longer credentials — and OLT-G): the sharing mask and the list mode must not let one through
"""
import json, os, re, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.path.abspath(os.path.join(HERE, '..', '..', '..', '..'))


def _big(top):
    """the checkout holding openwrt-build/ and unpacked/ (both untracked): this one, or — in a git worktree, which has none —
    the main checkout (git's common dir's parent), as the Makefile's BIG"""
    if os.path.isdir(os.path.join(top, 'openwrt-build', 'openwrt')):
        return top
    try:
        cd = subprocess.run(['git', '-C', top, 'rev-parse', '--path-format=absolute', '--git-common-dir'],
                            capture_output=True, text=True, timeout=10).stdout.strip()
    except (OSError, subprocess.SubprocessError):
        return top
    return os.path.dirname(cd) if cd else top


BIG = _big(TOP)
OUT = os.path.join(HERE, 'scenarios')
MODEL_T = os.path.join(TOP, 'omci-utils-ng/src/mib/test')   # fake_mib.py, the real_stock2 captures
DESC_T = os.path.join(TOP, 'omci-utils-ng/src/omcid/me_desc')   # omcid's descriptor tables (omcid751_me.json)
FIX = os.path.join(MODEL_T, 'fixtures', 'real_stock2')
LOGS = os.path.join(TOP, 'port_scoping/tester_logs')
ASSIST_FX = os.path.join(TOP, 'omci-utils-ng/src/assist/test/fixtures')
MIBS = os.path.join(BIG, 'openwrt-build/openwrt/package/gpon/gpon-stack-config/files/etc/mibs')
STOCK2_MIBS = os.path.join(BIG, 'unpacked/stock2/rootfs/etc/mibs')
sys.path.insert(0, MODEL_T)
DESC = json.load(open(os.path.join(DESC_T, 'omcid751_me.json')))['classes']


def u(v, w):
    return ' '.join('%02x' % ((v >> (8 * (w - 1 - k))) & 0xff) for k in range(w))


def s(txt, w, pad=0):
    b = txt.encode()
    assert len(b) <= w
    return ' '.join('%02x' % x for x in b + bytes([pad]) * (w - len(b)))


def tcis(*t):
    return ' '.join(u(x, 2) for x in list(t) + [0] * (12 - len(t)))


# ---------------------------------------------------------------------------------------------------- the template base
def tpl_tokens(line):
    out, cur, q, have = [], '', None, False
    for c in line:
        if q:
            if c == q: q = None
            else: cur += c
            continue
        if c in '"\'':
            q, have = c, True; continue
        if c == '#': break
        if c in ' \t\r':
            if have: out.append(cur)
            cur, have = '', False; continue
        cur += c; have = True
    if have: out.append(cur)
    return out


def tpl_value(t, size, fmt):
    """a template token as fake_mib's "hex" (Python twin of mib.uc tpl_bytes_conv; mib_test.py checks the ucode one on REAL data)"""
    m = re.match(r'^(-?)(0[xX][0-9a-fA-F]+|0[0-7]*|[1-9][0-9]*)$', t)
    if m and fmt != 'STR':
        d = m.group(2)
        if d[:2].lower() == '0x' and len(d) - 2 > 2 * size:
            return ' '.join(d[2 + k:4 + k] for k in range(0, len(d) - 2, 2))
        v = int(d, 16) if d[:2].lower() == '0x' else (int(d, 8) if len(d) > 1 and d[0] == '0' else int(d))
        if m.group(1): v = -v
        return u(v % (1 << (8 * size)), size)
    b, i = [], 0
    while i < len(t) and len(b) < size:
        c = t[i]
        if c == '\\' and i + 1 < len(t):
            e = t[i + 1]
            if e == 's': b.append(0x20); i += 2; continue
            if e == '0': b.append(0); i += 2; continue
            if e == 'x' and i + 3 < len(t) + 1:
                try: b.append(int(t[i + 2:i + 4], 16)); i += 4; continue
                except ValueError: pass
        b.append(ord(c)); i += 1
    return ' '.join('%02x' % x for x in b + [0] * (size - len(b)))


def template_mib(path):
    """[[c, i, attrs]], [[c, i] hidden] from a vendor MIB template"""
    mib, hidden = [], []
    for line in open(path, encoding='latin1'):
        w = tpl_tokens(line)
        if not w: continue
        hid = w[0] == '?'
        if hid: w = w[1:]
        if len(w) < 2: continue
        c, i = int(w[0], 0), int(w[1], 0)
        d = DESC.get(str(c))
        attrs = {}
        if d:
            for k, t in enumerate(w[2:]):
                if k >= len(d['attrs']): break
                a = d['attrs'][k]
                if 'T' in a['prop']: continue
                attrs[str(a['n'])] = tpl_value(t, a['size'], a['fmt'])
        mib.append([c, i, attrs])
        if hid: hidden.append([c, i])
    return mib, hidden


class MIB:
    """a MIB under construction: the template, then what omcid fills in at runtime, then the provider's creates"""
    def __init__(self, tpl):
        self.me, hidden = {}, []
        mib, hidden = template_mib(tpl)
        for c, i, a in mib: self.me[(c, i)] = dict(a)
        self.hidden = hidden
        # what stock2's omcid shows at runtime that the template does not say (DATA: the real_stock2 capture vs its template —
        # mib_test.py's template check lists exactly these): ONU-G vendor/version from the UCI identity, the GPON serial, the
        # circuit packs' serial/vendor, ONU2-G equipment id, the queue sizes omcid derives from the drop thresholds
        self.set(256, 0, {'1': s('SPGA', 4), '2': s('CC4.A', 14), '3': '48 57 54 43 00 00 00 00'})
        self.set(257, 0, {'1': s('SPGMAC', 20)})
        for (c, i), a in list(self.me.items()):
            if c == 6: a.update({'3': '48 57 54 43 00 00 00 00', '5': s('SPGA', 4)})
            if c == 277: a.update({'2': '15 55' if not i & 0x8000 else '35 55', '3': '15 55' if not i & 0x8000 else '35 55'})

    def set(self, c, i, attrs):
        self.me.setdefault((c, i), {}).update(attrs)

    def create(self, c, i, attrs=None):
        self.me[(c, i)] = dict(attrs or {})
        for a in {45: (46,), 47: (48, 49, 50, 79)}.get(c, ()):      # omcid's companions (fake_omcid.py AUTO, #487 DATA)
            self.me.setdefault((a, i), {})

    def spec(self):
        return [[c, i, self.me[(c, i)]] for c, i in sorted(self.me)]


# -------------------------------------------------------------------------------------------------------- recordings
HDR = ('# omci_trace: %d record(s) shown, %d written since the ring was created (it holds the last 1023), 0 skipped '
       '(being written or overwritten); recording ON')


def tester_lines(d):
    """every record line (and its attribute lines) of a tester's run-omci_trace, each record once, in seq order"""
    recs, cur = {}, None
    for l in open(os.path.join(LOGS, d, 'run-omci_trace.scrubbed.txt'), encoding='utf-8'):
        l = l.rstrip('\n')
        m = re.match(r'^#(\d+) ', l)
        if m:
            n = int(m.group(1))
            cur = None if n in recs else n
            if cur is not None: recs[n] = [l]
            continue
        if l.startswith('      attr ') and cur is not None:
            recs[cur].append(l)
        elif not l.startswith('      '):
            cur = None
    return [x for n in sorted(recs) for x in recs[n]]


def reset_prefix(t=30):
    """SYNTHESIZED: the MIB reset + an upload the testers' first tick did not keep (their logger read the last 256 records)"""
    return ['#1 t=%ds down OLT>ONU tci=0x0001 MIB reset request class 2 (ONU data) inst 0x0000' % t,
            '#2 t=%ds up ONU>OLT tci=0x0001 MIB reset response class 2 (ONU data) inst 0x0000 result 0 (success)' % t,
            '#3 t=%ds down OLT>ONU tci=0x0002 MIB upload request class 2 (ONU data) inst 0x0000' % (t + 1),
            '#4 t=%ds up ONU>OLT tci=0x0002 MIB upload response class 2 (ONU data) inst 0x0000 upload commands 226' % (t + 1)]


def trace_text(lines):
    n = sum(1 for l in lines if l.startswith('#'))
    last = max([int(re.match(r'#(\d+)', l).group(1)) for l in lines if l.startswith('#')] or [0])
    return '\n'.join([HDR % (n, last)] + lines) + '\n'


# --------------------------------------------------------------------------------------------------------- scenarios
ROW_UNTAG_DEF = 'f8 00 00 00 f8 00 00 00 00 0f 00 00 00 0f 00 00'
ROW_SINGLE_DEF = 'f8 00 00 00 e8 00 00 00 00 0f 00 00 00 0f 00 00'
ROW_DOUBLE_DEF = 'e8 00 00 00 e8 00 00 00 00 0f 00 00 00 0f 00 00'


def p47(bridge, num, tt, tp):
    return {'1': u(bridge, 2), '2': u(num, 1), '3': u(tt, 1), '4': u(tp, 2), '8': '01'}


def x171(assoc, ptr, rows):
    return {'1': u(assoc, 1), '2': '00 10', '3': '81 00', '4': '81 00', '5': '00', '6': rows, '7': u(ptr, 2)}


def creates_of(lines):
    """[(class, inst)] the recording's Create requests whose response says success (DATA: the tester's lines)"""
    req, out = {}, []
    for l in lines:
        m = re.match(r'^#\d+ t=\d+s (up|down) \S+ tci=0x([0-9a-f]{4}) Create (request|response) class (\d+)(?: \([^)]*\))? inst 0x([0-9a-f]{4})'
                     r'(?: result (\d+))?', l)
        if not m: continue
        d, tci, kind, c, i, res = m.groups()
        if kind == 'request': req[tci] = (int(c), int(i, 16))
        elif tci in req and res == '0' and '[not sent' not in l: out.append(req.pop(tci))
    return out


def daniil(mode):
    veip = mode == 'veip'
    M = MIB(os.path.join(MIBS, 'data_1v_8q.ini' if veip else 'data_1g_8q_us1280_ds512.ini'))
    d = '2026-10-01_r599_tester2_' + mode
    lines = tester_lines(d)
    for c, i in creates_of(lines): M.create(c, i, {})
    model = json.load(open(os.path.join(ASSIST_FX, 'r599_daniil_%s.json' % mode)))['model']
    svc = {x['id']: x for x in model['services']}
    v = svc['gem-540']['vlan']
    ext = v['ext_vlan'][0]
    uni = (329 if veip else 11, ext['assoc_ptr'])
    uport = svc['gem-540']['ports']['uni']
    # the values of the model of tick 240 (DATA) and the recording's Sets (DATA); port numbers and the GAL size SYNTHESIZED
    M.set(45, 1, {'2': '01', '3': '00', '8': '00', '10': u(300, 4)})
    M.set(47, uport, p47(1, 1, 11 if veip else 1, uni[1]))
    M.set(171, ext['me'], x171(ext['assoc_type'], ext['assoc_ptr'], [r['raw'] for r in v['rules']]))
    b = svc['gem-4094']
    M.set(268, b['iw']['ctp'], {'1': u(4094, 2), '2': '00 00', '3': '02', '4': '00 00', '7': '00 00'})
    M.set(266, b['iw']['inst'], {'1': u(b['iw']['ctp'], 2), '2': u(b['iw']['option'], 1), '3': '00 01', '7': '00 01'})
    M.set(47, b['ports']['ani'], p47(1, 2, 5, b['iw']['inst']))
    f = [x for x in b['vlan']['filters'] if x['me'] == b['ports']['ani']][0]
    M.set(84, f['me'], {'1': f['raw']['list'], '2': f['raw']['fwd_op'], '3': f['raw']['entries']})
    mc = svc['mc-4095']
    M.set(268, mc['iw']['ctp'], {'1': u(4095, 2), '2': '00 00', '3': '02', '4': '00 00', '7': '00 00'})
    M.set(281, mc['iw']['inst'], {'1': u(mc['iw']['ctp'], 2), '2': '00'})
    M.set(47, mc['ports']['ani'], p47(1, 3, 6, mc['iw']['inst']))
    M.set(84, mc['ports']['ani'], {'1': tcis(), '2': '00', '3': '00'})
    M.set(262, svc['gem-540']['tcont'], {'1': u(svc['gem-540']['tcont_alloc'], 2)})
    M.set(272, 1, {'1': u(4000, 2)})
    mp = svc['gem-540']['mapper_info']
    M.set(130, mp['me'], {'1': 'ff ff', **{str(k + 2): u(g, 2) for k, g in enumerate(mp['pbit_gem'])}, '10': u(mp['unmarked'], 1),
                          '12': u(mp['default_pbit'], 1), '13': u(mp['tp_type'], 1)})
    ani = svc['gem-540']['ports']['ani']
    M.set(47, ani, p47(1, 4, 3, mp['me']))
    f = [x for x in v['filters'] if x['me'] == ani][0]
    M.set(84, ani, {'1': f['raw']['list'], '2': f['raw']['fwd_op'], '3': f['raw']['entries']})
    g = svc['gem-540']
    M.set(268, g['iw']['ctp'], {'1': u(540, 2), '2': u(g['tcont'], 2), '3': '03', '4': u(g['us_queue']['inst'], 2), '7': '00 00'})
    M.set(266, g['iw']['inst'], {'1': u(g['iw']['ctp'], 2), '2': u(g['iw']['option'], 1), '3': u(mp['me'], 2), '7': '00 01'})
    M.set(2, 0, {'1': u(model['mib_sync'], 1)})
    if veip: M.set(329, 0x0101, {'1': '00'})
    return {'about': 'r599, the second tester (Daniil), %s mode: the recording verbatim (tester_logs/%s) and every create it shows, '
                     'the values of the model of tick 240; the reset/upload records, port numbers and companions synthesized'
                     % (mode.upper(), d),
            'template': 'data_1v_8q.ini' if veip else 'data_1g_8q_us1280_ds512.ini',
            'mib': M.spec(), 'hidden': M.hidden, 'trace': trace_text(reset_prefix() + lines), 'ngd': {'resets': 1},
            'model_me_count': model['me_count']}


def wacke():
    M = MIB(os.path.join(MIBS, 'data_1v_8q.ini'))
    M.create(272, 0x0fff, {'1': u(2048, 2)})
    M.set(133, 0, {})
    M.set(262, 0x8000, {'1': u(1025, 2)})
    M.create(268, 0x0105, {'1': u(0x0105, 2), '2': u(0x8000, 2), '3': '03', '4': u(0x8000, 2), '7': '00 00'})
    M.create(268, 0x0fff, {'1': u(4095, 2), '2': '00 00', '3': '02', '4': '00 00', '7': '00 00'})
    M.create(45, 1, {'2': '01'})
    M.create(266, 0x0105, {'1': u(0x0105, 2), '2': '01', '3': '00 01', '7': u(0x0fff, 2)})
    M.create(281, 0x0fff, {'1': u(0x0fff, 2), '2': '00'})
    M.create(47, 0x0101, p47(1, 1, 1, 0x0101))          # the ZTE's UNI-side port: on PPTP 0x0101 (hidden in VEIP mode), not the VEIP
    M.create(47, 0x01ff, p47(1, 2, 5, 0x0105))
    M.create(84, 0x0101, {'1': tcis(41), '2': '10', '3': '01'})
    # OURS (run-syslog: "bridge port: created 65534 on bridge 1 (port number 32) for the target TP"; "ME171 created via internal
    # template! Real ID=257, Mode=VEIP"; "ME171 (Inst 257) hijacked to Type 0x0A, Ptr 257")
    M.create(47, 65534, p47(1, 32, 11, 0x0101))
    M.create(171, 0x0101, x171(10, 0x0101, [ROW_UNTAG_DEF, ROW_SINGLE_DEF, ROW_DOUBLE_DEF,
                                            'f8 00 00 00 f8 00 00 00 00 0f 80 00 00 00 01 48']))   # untagged -> VLAN 41
    M.set(2, 0, {'1': u(14, 1)})
    lines = reset_prefix(40) + tester_lines('2026-10-01_r599_wacke_veip')
    return {'about': 'r599, Wacke Cao, VEIP mode on a ZTE OLT: the recording\'s headers verbatim (tester_logs/2026-10-01_r599_wacke_veip, '
                     'no consent: no values); vlan_injector\'s port 65534 and ME 171 from run-syslog (its record of the port is '
                     'gone with it, TASKS #672: the port reads `onu`); every attribute value synthesized',
            'template': 'data_1v_8q.ini', 'mib': M.spec(), 'hidden': M.hidden, 'trace': trace_text(lines),
            'ngd': {'resets': 1}}


def dangling():
    M = MIB(os.path.join(MIBS, 'data_1g_8q_us1280_ds512.ini'))
    M.create(45, 1, {'2': '01'})
    M.create(47, 0x0101, p47(1, 1, 1, 0x0101))
    M.create(47, 0x1102, p47(1, 2, 5, 0x0099))               # -> GEM IW TP 0x0099: none
    M.create(268, 0x0003, {'1': u(1103, 2), '2': u(0x8009, 2), '3': '03', '4': u(0x8009, 2), '7': '00 00'})   # -> T-CONT 0x8009: none
    M.create(266, 0x0003, {'1': u(3, 2), '2': '01', '3': '00 01'})
    M.create(47, 0x1103, p47(1, 3, 5, 0x0003))
    M.create(171, 0x0001, x171(0, 0x7777, [ROW_UNTAG_DEF]))   # -> bridge port 0x7777: none
    M.create(84, 0x4444, {'1': tcis(100), '2': '10', '3': '01'})   # no bridge port 0x4444
    tr = reset_prefix(20) + [
        '#5 t=22s down OLT>ONU tci=0x0010 Create request class 45 (MAC bridge service profile) inst 0x0001',
        '#6 t=22s up ONU>OLT tci=0x0010 Create response class 45 (MAC bridge service profile) inst 0x0001 result 0 (success)',
        '#7 t=22s down OLT>ONU tci=0x0011 Create request class 47 (MAC bridge port configuration data) inst 0x1102',
        '#8 t=22s up ONU>OLT tci=0x0011 Create response class 47 (MAC bridge port configuration data) inst 0x1102 result 0 (success)',
        '#9 t=23s down OLT>ONU tci=0x0012 Create request class 268 (GEM port network CTP) inst 0x0003',
        '#10 t=23s up ONU>OLT tci=0x0012 Create response class 268 (GEM port network CTP) inst 0x0003 result 0 (success)']
    return {'about': 'synthetic: pointers that name MEs which do not exist (and a filter without its bridge port)',
            'template': 'data_1g_8q_us1280_ds512.ini', 'mib': M.spec(), 'hidden': M.hidden, 'trace': trace_text(tr),
            'ngd': {'resets': 1}}


def tables():
    M = MIB(os.path.join(MIBS, 'data_1g_8q_us1280_ds512.ini'))
    M.create(45, 1, {'2': '01'})
    M.create(47, 0x0101, p47(1, 1, 1, 0x0101))
    M.create(171, 0x0101, x171(2, 0x0101, [ROW_UNTAG_DEF, ROW_SINGLE_DEF, ROW_DOUBLE_DEF,
        'f8 00 00 00 f8 00 00 00 00 0f 80 00 00 00 03 20',         # untagged -> add VLAN 100 prio 0 (vid 100 << 3 = 0x320)
        'f8 00 00 00 80 14 00 00 40 0f 80 00 00 00 05 78']))       # single VLAN 40 (prio 8: 0x8 << 28 | 40 << 15) -> VLAN 175
    M.set(262, 0x8001, {'1': u(1024, 2)})
    M.create(268, 0x0fff, {'1': u(4095, 2), '2': '00 00', '3': '02', '4': '00 00', '7': '00 00'})
    M.create(281, 0x0fff, {'1': u(0x0fff, 2), '2': '00'})
    M.create(47, 0x0fff, p47(1, 2, 6, 0x0fff))
    M.create(309, 1, {'1': '02', '2': '00', '3': '01', '4': u(0x00c8, 2), '5': '01',
                      '7': ['00 00 0f ff 00 c8 00 00 00 00 e0 00 00 01 ef ff ff ff 00 00 00 00 00 00',
                            '08 01 0f ff 00 c8 00 00 00 00 e8 00 00 01 e8 ff ff ff 00 00 00 00 00 00',
                            '10 02 0f ff 00 c9 0a 00 00 01 ef 01 01 01 ef 01 01 0a 00 00 03 e8 00 00']})
    M.create(310, 0x0101, {'1': '00', '2': '00 01'})
    M.set(49, 0x0101, {'1': ['00 01 00 11 22 33 44 55']})
    # W986: a LOCAL instance of omcid's overlay — an ME 171 the placement compile made, in the hidden 0xF000-0xF0FF range, never
    # uploaded (omcid_overlay.h) — and the Service Map naming it (service_map.json overlay[] op "local"; its row entry on the OLT's
    # ME 171 0x0101 is not a LOCAL one: that ME stays the OLT's)
    M.create(171, 0xF010, x171(0, 0x0101, [ROW_UNTAG_DEF]))
    M.hidden.append([171, 0xF010])
    smap = {'tool': 'service_map', 'v': 1, 'overlay': [
        {'op': 'local', 'class': 171, 'inst': 0xF010, 'attr': None, 'rule': 'R6', 'note': 'synthetic: a LOCAL ME 171 on bridge port 0x0101'},
        {'op': 'row', 'class': 171, 'inst': 0xF010, 'attr': 6, 'rule': 'R6', 'note': 'synthetic: its untagged default'},
        {'op': 'row', 'class': 171, 'inst': 0x0101, 'attr': 6, 'rule': 'R6', 'note': 'synthetic: a row kept at the router point'}]}
    tr = reset_prefix(10) + [
        '#5 t=12s down OLT>ONU tci=0x0020 Create request class 309 (Multicast operations profile) inst 0x0001',
        '#6 t=12s up ONU>OLT tci=0x0020 Create response class 309 (Multicast operations profile) inst 0x0001 result 0 (success)',
        '#7 t=13s down OLT>ONU tci=0x0021 Create request class 47 (MAC bridge port configuration data) inst 0x0101',
        '#8 t=13s up ONU>OLT tci=0x0021 Create response class 47 (MAC bridge port configuration data) inst 0x0101 result 0 (success)',
        '#9 t=14s down OLT>ONU tci=0x0022 Create request class 47 (MAC bridge port configuration data) inst 0x0101',
        '#10 t=14s up ONU>OLT tci=0x0022 Create response class 47 (MAC bridge port configuration data) inst 0x0101 result 7 (instance exists)',
        '#11 t=15s down OLT>ONU tci=0x0023 Set request class 171 (Extended VLAN tagging operation configuration data) inst 0x0101 mask 0x0400',
        '      attr 6 Received frame VLAN tagging operation table = f8000000f8000000000f800000000320 = filter outer prio 15 vid 4096 tpid/dei 0, inner prio 15 vid 4096 tpid/dei 0, ethertype 0; treatment remove 0, outer prio 15 vid 4096 tpid/dei 0, inner prio 0 vid 100 tpid/dei 0 (default rule for untagged frames)',
        '#12 t=15s up ONU>OLT tci=0x0023 Set response class 171 (Extended VLAN tagging operation configuration data) inst 0x0101 result 0 (success)',
        '#13 t=16s up ONU>OLT tci=0x0024 Attribute value change class 11 (Physical path termination point Ethernet UNI) inst 0x0101 mask 0x0400',
        '      attr 6 Operational state = 0',
        '#14 t=17s down OLT>ONU tci=0x0025 Create request class 268 (GEM port network CTP) inst 0x0fff',
        '#15 t=17s up ONU>OLT tci=0x0025 Create response class 268 (GEM port network CTP) inst 0x0fff result 0 (success)']
    return {'about': 'synthetic IPTV line: table attributes (ME 309 ACL rows, ME 171 rules, ME 49 MAC filter), an AVC, a refused '
                     'Create (instance exists) on a bridge port that exists, and a LOCAL ME 171 of the overlay (W986)',
            'template': 'data_1g_8q_us1280_ds512.ini', 'mib': M.spec(), 'hidden': M.hidden, 'trace': trace_text(tr),
            'ngd': {'resets': 1}, 'service_map': smap}


CANARY = {'serial': 'CANARYSN', 'loid': 'CANARYLOID0123456789', 'lpwd': 'CANARYLPWD12', 'user': 'CANARYUSER', 'pass': 'CANARYPASS',
          'olt': 'CANARYOLTEQUIP', 'lstr': 'CANARYLARGESTRING', 'host': 'CANARYHOST', 'cpsn': 'CANARYCP'}


def secrets():
    M = MIB(os.path.join(MIBS, 'data_1g_8q_us1280_ds512.ini'))
    M.set(256, 0, {'3': s(CANARY['serial'], 8)})
    # W813: the circuit pack's serial number (ME 6 attribute 3): omcid answers it with the GTC serial, both instances
    M.set(6, 0x0180, {'3': s(CANARY['cpsn'], 8)})
    M.set(6, 0xff01, {'3': s(CANARY['cpsn'], 8)})
    M.set(65530, 0, {'1': s('CTC', 4), '2': s(CANARY['loid'], 24), '3': s(CANARY['lpwd'], 12)})
    M.create(148, 1, {'1': '01', '2': s(CANARY['user'], 25), '3': s(CANARY['pass'], 25), '4': s('realm', 25)})
    M.create(157, 1, {'1': '01', '2': s(CANARY['lstr'], 25)})
    M.set(134, 0, {'2': '02 11 22 33 44 55', '4': '0a 01 02 03', '15': s(CANARY['host'], 25)})
    M.set(131, 0, {'1': s('HWTC', 4, 0x20), '2': s(CANARY['olt'], 20, 0x20), '3': s('V1R2C3', 14, 0x20)})
    tr = reset_prefix(5) + [
        '#5 t=6s down OLT>ONU tci=0x0030 Set request class 131 (OLT-G) inst 0x0000 mask 0xc000',
        '      attr 1 OLT vendor id = "HWTC"',
        '      attr 2 Equipment id = "%s"' % CANARY['olt'],
        '#6 t=6s up ONU>OLT tci=0x0030 Set response class 131 (OLT-G) inst 0x0000 result 0 (success)',
        '#7 t=7s down OLT>ONU tci=0x0031 Get request class 256 (ONU-G) inst 0x0000 mask 0x2000',
        '#8 t=7s up ONU>OLT tci=0x0031 Get response class 256 (ONU-G) inst 0x0000 result 0 (success) mask 0x2000 [secret]',
        '      attr 3 Serial number = %s [secret]' % CANARY['serial'].encode().hex(),
        '#9 t=8s down OLT>ONU tci=0x0032 Set request class 148 (Authentication security method) inst 0x0001 mask 0x6000 [secret]',
        '      attr 2 Username 1 = "%s" [secret]' % CANARY['user'],
        '      attr 3 Password = "%s" [secret]' % CANARY['pass'],
        '#10 t=8s up ONU>OLT tci=0x0032 Set response class 148 (Authentication security method) inst 0x0001 result 0 (success)']
    return {'about': 'synthetic: canary credentials and identity values in every class the recorder\'s rule names, and in OLT-G',
            'template': 'data_1g_8q_us1280_ds512.ini', 'mib': M.spec(), 'hidden': M.hidden, 'trace': trace_text(tr),
            'canaries': CANARY, 'ngd': {'resets': 1}}


def real_stock2():
    return {'about': 'the CAPTURED stock2 MIB (bench spare, fibre-less, 2026-09-28), its own default template, an empty recording',
            'replay': 'real_stock2', 'template': 'stock2:data_1g_8q_us1280_ds512.ini',
            'trace': HDR % (0, 0) + '\n', 'ngd': {'resets': 0}}


OMCID_PID = 4242      # mib_test.py's omcid (its /proc/<pid>/cmdline): the document is read only for the running omcid's pid


def stored():
    d = dangling()
    d['about'] = ('synthetic (W1101, TASKS #699): the dangling line with omcid\'s record of what its default policy STORED '
                  '(persona.json persona.accepted[]): GEM IW TP 0x0099 created, bridge port 0x4444 set — pointers to them are not '
                  'dangling; T-CONT 0x8009 only probed and bridge port 0x7777 stored before the newest MIB reset stay dangling')
    d['persona_doc'] = {'schema': 'omci-ng/1', 'tool': 'omcid', 'version': 't', 'pid': OMCID_PID, 'uptime_s': 0, 'updated_s': 0,
                        'persona': {'accepted_unapplied': 6, 'accepted': [
                          {'class': 266, 'instance': 0x0099, 'action': 'create', 'result': 3, 'count': 1, 'last_s': 100},
                          {'class': 47, 'instance': 0x4444, 'action': 'set', 'result': 5, 'count': 2, 'last_s': 100},
                          {'class': 47, 'instance': 0x4444, 'action': 'set_table', 'result': 5, 'count': 1, 'last_s': 101},
                          {'class': 262, 'instance': 0x8009, 'action': 'get', 'result': 5, 'count': 1, 'last_s': 100},
                          {'class': 47, 'instance': 0x7777, 'action': 'create', 'result': 3, 'count': 1, 'last_s': 10}]}}
    d['omci_stats'] = {'schema': 'omci-ng/1', 'tool': 'omci_stats', 'version': 't', 'pid': OMCID_PID, 'uptime_s': 0,
                       'updated_s': 0, 'omci_stats': {'mib': {'resets': 2, 'last_reset_s': 50}}}
    return d


SCENARIOS = {'real_stock2': real_stock2, 'r599_daniil_veip': lambda: daniil('veip'), 'r599_daniil_pptp': lambda: daniil('pptp'),
             'r599_wacke_veip': wacke, 'dangling': dangling, 'tables': tables, 'secrets': secrets, 'stored': stored}


def main():
    check = '--check' in sys.argv[1:]
    os.makedirs(OUT, exist_ok=True)
    bad = 0
    for name, fn in SCENARIOS.items():
        txt = json.dumps(fn(), indent=1, sort_keys=True) + '\n'
        p = os.path.join(OUT, name + '.json')
        if check:
            if not os.path.exists(p) or open(p).read() != txt:
                print('gen_mib_scenarios: %s differs from what this generator writes' % p); bad += 1
        else:
            open(p, 'w').write(txt)
    if check and not bad:
        print('gen_mib_scenarios: %d scenarios match' % len(SCENARIOS))
    if check and bad:
        # the page's fixture documents are made FROM the scenarios: regenerating the scenarios alone leaves them stale (r683)
        print('gen_mib_scenarios: fix: make -C omci-utils-ng test-mib-update (the scenarios AND the page fixture documents made from them)')
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
