#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""qos_prov_test.py — which provider limit programmed which shaper / meter (src/qos_prov, TASKS #531, W764) on the TARGET's ucode.

    qos_prov_test.py --root <OpenWrt root-lantiq> --scratch DIR [--update | --update-rec REPORT ...] [--mutants | --mutants-only]
                     [--status-json DIR] [-v]

RUNS the image's own /usr/bin/ucode under qemu-mips (binfmt, QEMU_CPU=34Kf) in a chroot box built from --root (unshare -rm, as
model_test.py does): qos_prov.uc at /usr/share/omci-ng/assist/, the CLI at /usr/bin/omci_qos_prov, the library driver
test/qp_drive.uc (every library scenario in ONE ucode process). With OMNG_UCODE_BYTECODE=1 the box's programs run as bytecode.

CHECKS
  rates        the meter / shaper rate conversions == an INDEPENDENT Python model of the oracle's formulas (W710 §3/§5;
               W119 / W124), on boundary rates + 400 pseudo-random ones; and the two values the oracle / the live unit pin as
               DATA: meter(8,000,000) = 7,998,943 (W710 §7), meter(125,000,000) = 124,969,482 (the live unit's meter 68)
  readback     omcid's acceptance check (order pbs, cbs, pir, cir; x125 under IOP 0x10 in u32) and both full readbacks ==
               the Python model, over defaults, every meter type / colour mode, rejects and the u32 wrap
  recordings   every tester recording with a MIB dump (port_scoping/tester_logs/*/run-mib.scrubbed.txt — the retired text dump
               or, since TASKS #632 (a), the logger's mib.json line — + its run-omci_trace.scrubbed.txt): the join ==
               golden/<dir>.json; on the TEXT recordings the facts W764 §4 states (r605: TD 1 ->
               GEM 391's upstream meter, created by record #1599 before the GEM port #1601; every other one: no TD);
               the recordings WITHOUT a MIB dump (a run that ended before the MIB settled): the parser's ME 280 count == the
               count read from the text (r599's: 0; positive control: r605's has 2) — their limits are counted, never joined;
               every recording's trace is READ (events > 0) unless it is one of three kinds, each recognised from its own
               text: an OLT that provisioned nothing (NO_PROVISIONING, each with its reason), a ring that overwrote the
               provisioning (trace_overwritten), or NO SESSION — the ring whole and recording, and no OLT message in it
               (trace_no_session: a unit that never reached O5, e.g. no light at the module)
  live         the live unit's MIB + hardware (fixtures/live_2026-10-09, read 2026-10-09 with ./stick-ro): meter 68 exact,
               0 of 67 shapers and 1 of 35 meters from an OLT limit; == golden/live_2026-10-09.json
  scenarios    synthetic variants of the live fixture for every branch of the rule: IOP x125, refused TD, TD created after
               the GEM port (and a later Set re-applying it), downstream meter, direction, bridge-port meters by value (one,
               two = ambiguous, a GEM row's meter never a candidate), a hardware value that differs, a missing row,
               traffic management option 1 (shaper, the oracle's CBS default) / 0 / unknown, a dangling pointer, a meter
               type the driver refuses, no hardware, a malformed hardware document, no MIB, two dumps in one text
  schema       every section above, wrapped by document(), conforms to status_schema_v1.json (tool qos_prov)
  cli          usage (rc 3), no MIB (rc 2 + a valid document), --json == the library's join, the IOP mask from omcid's
               /proc/<pid>/cmdline, the default hardware walk through a fake `omng qos_hw` (its exact arguments), its
               failure, the text output
  mutants      (--mutants) each mutant of qos_prov.uc / omci_qos_prov.uc must make a named check FAIL
  status-json  (--status-json DIR) the live document -> DIR/qos_prov/qos_prov.json (for `make test-status-json` / strip tests)
--update rewrites EVERY golden; --update-rec REPORT (repeatable; a port_scoping/tester_logs directory name) rewrites only that
recording's golden/rec_<REPORT>.json and compares every other golden as usual — what filing ONE new report needs (TASKS #715,
tester_report.py --file): a report that is not a recording with a MIB dump is refused (rc 2), so a pin is never silently skipped.
rc 0 PASS · 1 a check failed (or a mutant survived) · 2 BROKEN PROBE (no ucode / qemu / unshare / fixtures; an --update-rec that names
no recording with a MIB dump).
"""
import argparse, copy, glob, json, os, random, re, shutil, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.dirname(HERE)
TOP = os.path.abspath(os.path.join(SRC, '..', '..', '..'))
LOGS = os.path.join(TOP, 'port_scoping', 'tester_logs')
FIX = os.path.join(HERE, 'fixtures', 'live_2026-10-09')
GOLD = os.path.join(HERE, 'golden')
sys.path.insert(0, os.path.join(SRC, '..', '..', 'tools'))
sys.path.insert(0, os.path.join(SRC, '..', 'common'))
import status_check  # noqa: E402
import test_slots  # noqa: E402
import ucode_bc  # noqa: E402

MAX = 312500000
CANARIES = ['QPCANVEND', 'QPCANARYVERSION7', 'QPCANSERIAL01', 'QPCANARYLOID0042']


# ------------------------------------------------------------------------------------- the independent model (Python)
def meter_rate_rb(rate):                    # W710 §3 (tbm_meter_cfg_set) + §5 (tbm_meter_cfg_get)
    d = 19531250
    n = (rate << 26) // d
    k = 0
    while (n >> k) >= 4096:
        k += 1
    mrm, mre = n >> k, 22 - k
    return (mrm * d) // (1 << (mre + 4))


def meter_mod(mt, cm):                      # find_meter_mode @0x61aac (W764 §2.7)
    if cm not in (0, 1):
        return -1
    if mt == 1:
        return cm
    if mt in (0, 2):
        return 2 + cm
    return -1


def meter_readback(e):
    cir = max(e['cir'], 3)
    pir = MAX if e['pir'] == 0 else max(e['pir'], 3)
    cbs = 0xFFFFF if e['cbs'] == 0 else e['cbs']
    pbs = 0xFFFFF if e['pbs'] == 0 else e['pbs']
    mod = meter_mod(e['meter_type'], e['color_mode'])
    if mod < 0 or cir > MAX or pir > MAX or cbs >= 1 << 20 or pbs >= 1 << 20:
        return None
    return {'cir': meter_rate_rb(cir), 'pir': meter_rate_rb(pir), 'cbs': cbs, 'pbs': pbs, 'mode': 1 if mod < 2 else 2,
            'color_aware': 1 if mod in (1, 3) else 0}


def shaper_rate_rb(rate):                   # W119 (tmu_token_bucket_shaper_cfg_set / _get)
    kbps = ((rate * 8) & 0xFFFFFFFF) // 1000
    if kbps == 0:
        return None
    t = [1, 16, 256, 1024][0 if kbps < 501 else 1 if kbps < 8001 else 2 if kbps < 128001 else 3]
    f = (t * 625000) // (2 * kbps) & 0x3FFF
    return (((t * 625000) // (2 * f)) * 125) & 0x1FFFFFFF if f else None


def shaper_readback(e):                     # the oracle's defaults (W124: cbs/pbs 0 -> 16,000,000; ours too, 999zzzzzzzzz881)
    cir = max(e['cir'], 2500)
    pir = MAX if e['pir'] == 0 else max(e['pir'], 2500)
    cbs = 16000000 if e['cbs'] == 0 else e['cbs']
    pbs = 16000000 if e['pbs'] == 0 else e['pbs']
    if cir > MAX or pir > MAX or cbs >= 1 << 24 or pbs >= 1 << 24:
        return None
    return {'cir': shaper_rate_rb(cir), 'pir': shaper_rate_rb(pir), 'cbs': cbs & 0xFFFFFF, 'pbs': pbs & 0xFFFFFF,
            'mode': e['meter_type'] & 3, 'color_aware': None}


def td_effective(t, iop):                   # ME 280 me_update @0x424254 + the check @0x44211a (W764 §2.1/§2.2)
    sc = 125 if iop is not None and iop & 0x10 else 1
    e = dict(t, cir=(t['cir'] * sc) & 0xFFFFFFFF, pir=(t['pir'] * sc) & 0xFFFFFFFF, scale=sc)
    for k, lim in (('pbs', 0xFFFFF), ('cbs', 0xFFFFF), ('pir', MAX), ('cir', MAX)):
        if e[k] > lim:
            e['reject'] = k
            break
    return e


# --------------------------------------------------------------------------------------------------------- the box
class Box:
    def __init__(self, a, name, prov_src=None, cli_src=None):
        self.a = a
        self.root = os.path.join(a.scratch, 'box_' + name)
        if os.path.isdir(self.root):
            subprocess.run(['chmod', '-R', 'u+w', self.root])
            shutil.rmtree(self.root)
        for d in ('lib', 'bin', 'sbin', 'usr/lib', 'usr/bin', 'usr/sbin', 'usr/share/omci-ng/assist', 'proc', 'dev', 'tmp',
                  'data'):
            os.makedirs(self.p(d), exist_ok=True)
        open(self.p('dev/null'), 'w').close()
        shutil.copy(os.path.join(a.root, 'usr/bin/ucode'), self.p('usr/bin/ucode'))
        os.symlink('../../bin/busybox', self.p('usr/bin/timeout'))
        open(self.p('usr/share/omci-ng/assist/qos_prov.uc'), 'w').write(
            prov_src if prov_src is not None else open(os.path.join(SRC, 'qos_prov.uc')).read())
        open(self.p('usr/bin/omci_qos_prov'), 'w').write(
            cli_src if cli_src is not None else open(os.path.join(SRC, 'omci_qos_prov.uc')).read())
        os.chmod(self.p('usr/bin/omci_qos_prov'), 0o755)
        shutil.copy(os.path.join(HERE, 'qp_drive.uc'), self.p('tmp/qp_drive.uc'))
        for f in ('mib.json', 'qos_hw.json'):
            shutil.copy(os.path.join(FIX, f), self.p('data/live_' + f))
        for d in sorted(glob.glob(os.path.join(LOGS, '*'))):
            for f in ('run-mib.scrubbed.txt', 'run-omci_trace.scrubbed.txt'):
                if os.path.isfile(os.path.join(d, f)):
                    os.makedirs(self.p('data/rec/' + os.path.basename(d)), exist_ok=True)
                    shutil.copy(os.path.join(d, f), self.p('data/rec/%s/%s' % (os.path.basename(d), f)))
        self.bc = False

    def p(self, rel):
        return os.path.join(self.root, rel)

    def run(self, argv, timeout=300):
        if ucode_bc.enabled() and not self.bc:       # W657: as the image ships them
            ucode_bc.compile_root(self.root, self.a.root, 'qos_prov_test box')
            self.bc = True
        binds = ' '.join('mount --rbind -o ro,nosuid,nodev "%s/%s" "$r/%s" || exit 97;' % (self.a.root, d, d)
                         for d in ('lib', 'bin', 'sbin', 'usr/lib'))
        script = ('r=$1; shift; %s mount --bind /dev/null "$r/dev/null" || exit 97; mount --rbind /proc "$r/proc" || exit 97; '
                  'exec chroot "$r" /bin/busybox env -i PATH=/usr/sbin:/usr/bin:/sbin:/bin QEMU_CPU=34Kf "$@"' % binds)
        env = dict(os.environ, QEMU_CPU='34Kf')
        p = subprocess.run(['unshare', '-rm', 'sh', '-c', script, 'sh', self.root] + argv, capture_output=True, text=True,
                           timeout=timeout, env=env)
        return p.returncode, p.stdout, p.stderr

    def drive(self, jobs):
        json.dump(jobs, open(self.p('data/jobs.json'), 'w'))
        rc, out, err = self.run(['/usr/bin/ucode', '/tmp/qp_drive.uc', '/usr/share/omci-ng/assist/qos_prov.uc',
                                 '/data/jobs.json'])
        if rc != 0:
            raise RuntimeError('qp_drive rc %d: %s' % (rc, (err or out)[-600:]))
        return json.loads(out)


class R:
    def __init__(self, verbose=False, quiet=False):
        self.fails, self.n, self.v, self.q, self.failed = 0, 0, verbose, quiet, []

    def ok(self, cond, what, detail=''):
        self.n += 1
        if not cond:
            self.fails += 1
            self.failed.append(what)
            if not self.q:
                print('  FAIL %s %s' % (what, detail))
        elif self.v and not self.q:
            print('  ok   %s' % what)
        return cond


# ----------------------------------------------------------------------------------------------------- the inputs
def live():
    return json.load(open(os.path.join(FIX, 'mib.json'))), json.load(open(os.path.join(FIX, 'qos_hw.json')))


def me(doc, c, i):
    for m in doc['mib']['mes']:
        if m['class'] == c and m['inst'] == i:
            return m
    m = {'class': c, 'inst': i, 'origin': 'olt', 'attrs': {}, 'history': [], 'history_total': 0}
    doc['mib']['mes'].append(m)
    return m


def setv(doc, c, i, n, v):
    me(doc, c, i)['attrs'][str(n)] = {'v': v, 'class': 'diagnostic'}


def hist(doc, c, i, events):
    me(doc, c, i)['history'] = [{'seq': s, 't': s, 'type': t, 'from': 'olt', 'result': 0} for s, t in
                                sorted(events, key=lambda x: -x[0])]


def td_set(doc, i, cir, pir, cbs, pbs, cm=0, mt=0):
    for n, v in ((1, cir), (2, pir), (3, cbs), (4, pbs), (5, cm), (6, 0), (7, 0), (8, mt)):
        setv(doc, 280, i, n, v)


def gem(hw, port):
    for g in hw['qos_hw']['gem_ports']:
        if g['id'] == port:
            return g


def meter_put(hw, idx, vals):
    ms = hw['qos_hw']['meters']
    ms[:] = [m for m in ms if m['idx'] != idx] + [dict(vals, idx=idx)]
    ms.sort(key=lambda m: m['idx'])


def shaper_put(hw, idx, vals):
    for s in hw['qos_hw']['shapers']:
        if s['idx'] == idx:
            s.update({k: vals[k] for k in ('cir', 'pir', 'cbs', 'pbs', 'mode')})


def use_of(S, c, i, attr):
    for d in S['descriptors']:
        for u in d['uses']:
            if u['class'] == c and u['inst'] == i and u['attr'] == attr:
                return u


def obj(S, kind, idx):
    for o in S['objects']:
        if o['kind'] == kind and o['idx'] == idx:
            return o


def tdv(cir, pir, cbs, pbs, cm=0, mt=0):
    return {'cir': cir, 'pir': pir, 'cbs': cbs, 'pbs': pbs, 'color_mode': cm, 'meter_type': mt}


def scenarios():
    """[(name, job, check(S) -> [(what, cond, detail)])] — every branch of W764 §2.8"""
    out = []

    def add(name, mib, hw, iop, checks):
        out.append((name, {'op': 'join', 'mib': mib, 'qos_hw': hw, 'iop': iop}, checks))

    # IOP 0x10: CIR / PIR x125 before anything
    m, h = live()
    td_set(m, 1, 800000, 800000, 0, 0)
    exp = meter_readback(td_effective(tdv(800000, 800000, 0, 0), 16))
    meter_put(h, 68, exp)
    add('iop125', m, h, 16, lambda S: [('iop125.exact', use_of(S, 268, 2, 5)['match'] == 'exact', use_of(S, 268, 2, 5)),
                                       ('iop125.scale', S['descriptors'][0]['rate_scale'] == 125, '')])
    add('iop0_differs', copy.deepcopy(m), copy.deepcopy(h), 0,
        lambda S: [('iop0.differs', use_of(S, 268, 2, 5)['match'] == 'differs', use_of(S, 268, 2, 5)),
                   ('iop0.topology', obj(S, 'meter', 68)['confidence'] == 'topology', obj(S, 'meter', 68))])
    # a TD omcid refuses
    m, h = live()
    td_set(m, 1, 125000000, 125000000, 0x100000, 0)
    add('reject_cbs', m, h, 0, lambda S: [
        ('reject.flag', S['descriptors'][0]['accepted'] is False and S['descriptors'][0]['reject'] == 'cbs', S['descriptors'][0]),
        ('reject.use', use_of(S, 268, 2, 5)['why_not'] == 'td_rejected', use_of(S, 268, 2, 5)),
        ('reject.object', obj(S, 'meter', 68)['source'] == 'none', obj(S, 'meter', 68))])
    m, h = live()
    td_set(m, 1, 40000000, 40000000, 0, 0)          # x125 wraps u32 to 705,032,704 > the limit: refused for pir first
    add('reject_wrap', m, h, 16, lambda S: [('reject.wrap', S['descriptors'][0]['reject'] == 'pir', S['descriptors'][0])])
    # order: the TD after the GEM port; a later Set of the GEM port re-applies it
    m, h = live()
    hist(m, 280, 1, [(200, 'Create')])
    hist(m, 268, 2, [(100, 'Create')])
    add('td_after_gem', m, h, 0, lambda S: [
        ('order.after', use_of(S, 268, 2, 5)['why_not'] == 'td_after_user', use_of(S, 268, 2, 5)),
        ('order.known', use_of(S, 268, 2, 5)['order_known'] is True, ''),
        ('order.object', obj(S, 'meter', 68)['source'] == 'none', obj(S, 'meter', 68))])
    m2 = copy.deepcopy(m)
    hist(m2, 268, 2, [(100, 'Create'), (300, 'Set')])
    add('gem_set_later', m2, copy.deepcopy(h), 0, lambda S: [
        ('order.set_later', use_of(S, 268, 2, 5)['applied'] == 'yes' and use_of(S, 268, 2, 5)['match'] == 'exact',
         use_of(S, 268, 2, 5))])
    m3 = copy.deepcopy(m)
    hist(m3, 280, 1, [(100, 'Create'), (400, 'Create')])     # deleted and created again after the GEM port: not attached
    hist(m3, 268, 2, [(200, 'Create')])
    add('td_recreated', m3, copy.deepcopy(h), 0, lambda S: [
        ('order.recreated', use_of(S, 268, 2, 5)['why_not'] == 'td_after_user', use_of(S, 268, 2, 5))])
    # downstream TD -> the DS row's meter; a DS TD on an upstream-only GEM port is not applied
    m, h = live()
    td_set(m, 2, 50000000, 60000000, 20000, 30000, 1, 1)
    setv(m, 268, 2, 9, 2)
    gem(h, 391)['ds']['meter'] = 70
    meter_put(h, 70, meter_readback(td_effective(tdv(50000000, 60000000, 20000, 30000, 1, 1), 0)))
    add('ds_meter', m, h, 0, lambda S: [('ds.exact', use_of(S, 268, 2, 9)['match'] == 'exact', use_of(S, 268, 2, 9)),
                                        ('ds.object', obj(S, 'meter', 70)['td'] == 2 and obj(S, 'meter', 70)['via']['dir'] == 'ds',
                                         obj(S, 'meter', 70)),
                                        ('us.still', use_of(S, 268, 2, 5)['match'] == 'exact', '')])
    m2 = copy.deepcopy(m)
    setv(m2, 268, 2, 3, 1)
    add('direction', m2, copy.deepcopy(h), 0, lambda S: [
        ('dir.ds', use_of(S, 268, 2, 9)['why_not'] == 'direction', use_of(S, 268, 2, 9)),
        ('dir.us', use_of(S, 268, 2, 5)['applied'] == 'yes', use_of(S, 268, 2, 5))])
    # bridge-port meters: by value among the meters no GEM row names
    m, h = live()
    td_set(m, 2, 50000000, 60000000, 20000, 30000, 0, 2)
    setv(m, 47, 2, 12, 2)
    bv = meter_readback(td_effective(tdv(50000000, 60000000, 20000, 30000, 0, 2), 0))
    meter_put(h, 72, bv)
    add('bridge_rate', m, h, 0, lambda S: [
        ('bridge.rate', use_of(S, 47, 2, 12)['match'] == 'rate_only' and use_of(S, 47, 2, 12)['candidates'] == [72],
         use_of(S, 47, 2, 12)),
        ('bridge.object', obj(S, 'meter', 72)['confidence'] == 'rate' and obj(S, 'meter', 72)['td'] == 2, obj(S, 'meter', 72))])
    h2 = copy.deepcopy(h)
    meter_put(h2, 74, bv)
    add('bridge_ambiguous', copy.deepcopy(m), h2, 0, lambda S: [
        ('bridge.ambiguous', use_of(S, 47, 2, 12)['match'] == 'ambiguous' and use_of(S, 47, 2, 12)['candidates'] == [72, 74],
         use_of(S, 47, 2, 12)),
        ('bridge.amb_objects', obj(S, 'meter', 72)['confidence'] == 'ambiguous' and obj(S, 'meter', 74)['confidence'] == 'ambiguous',
         '')])
    h3 = copy.deepcopy(h2)
    gem(h3, 4095)['ds']['meter'] = 72                          # a GEM row names 72: never a bridge-port candidate
    add('bridge_claimed', copy.deepcopy(m), h3, 0, lambda S: [
        ('bridge.claimed', use_of(S, 47, 2, 12)['candidates'] == [74] and use_of(S, 47, 2, 12)['match'] == 'rate_only',
         use_of(S, 47, 2, 12))])
    # a hardware value that differs; a GEM row with no meter
    m, h = live()
    for x in h['qos_hw']['meters']:
        if x['idx'] == 68:
            x['cir'] += 1
    add('differs', m, h, 0, lambda S: [('differs.match', use_of(S, 268, 2, 5)['match'] == 'differs', use_of(S, 268, 2, 5)),
                                      ('differs.object', obj(S, 'meter', 68)['confidence'] == 'topology', '')])
    m, h = live()
    gem(h, 391)['us']['meter'] = None
    add('missing', m, h, 0, lambda S: [('missing.match', use_of(S, 268, 2, 5)['match'] == 'missing', use_of(S, 268, 2, 5)),
                                      ('missing.objects', S['counts']['from_omci'] == 0, S['counts'])])
    # traffic management option 1: the queue's SHAPER, with the oracle's CBS default
    for nm, cbs in (('tmo1_shaper', 50000), ('tmo1_cbs0', 0)):
        m, h = live()
        setv(m, 256, 0, 4, 1)
        m['mib']['tm_option'] = 1
        td_set(m, 1, 20000000, 30000000, cbs, 60000, 0, 1)
        sv = shaper_readback(td_effective(tdv(20000000, 30000000, cbs, 60000, 0, 1), 0))
        shaper_put(h, 1, sv)
        add(nm, m, h, 0, (lambda cbs_: lambda S: [
            ('tmo1.target', S['td_target'] == 'shaper' and use_of(S, 268, 2, 5)['target'] == 'shaper', use_of(S, 268, 2, 5)),
            ('tmo1.exact', use_of(S, 268, 2, 5)['match'] == 'exact' and use_of(S, 268, 2, 5)['hw'] == {'kind': 'shaper', 'idx': 1,
                                                                                                         'queue': 0},
             use_of(S, 268, 2, 5)),
            ('tmo1.cbs', use_of(S, 268, 2, 5)['expect']['cbs'] == (16000000 if cbs_ == 0 else cbs_), use_of(S, 268, 2, 5)),
            ('tmo1.object', obj(S, 'shaper', 1)['source'] == 'omci' and obj(S, 'shaper', 1)['where']['queue'] == 0, obj(S, 'shaper', 1)),
            ('tmo1.no_meter', obj(S, 'meter', 68)['source'] == 'none', '')])(cbs))
    m, h = live()
    setv(m, 256, 0, 4, 1)
    m['mib']['tm_option'] = 1
    setv(m, 268, 2, 4, 0)
    add('tmo1_no_queue', m, h, 0, lambda S: [('tmo1.no_queue', use_of(S, 268, 2, 5)['why_not'] == 'no_queue', use_of(S, 268, 2, 5))])
    m, h = live()
    setv(m, 256, 0, 4, 0)
    m['mib']['tm_option'] = 0
    add('tmo0', m, h, 0, lambda S: [('tmo0.none', S['td_target'] == 'none' and use_of(S, 268, 2, 5)['why_not'] == 'tm_option',
                                     use_of(S, 268, 2, 5))])
    m, h = live()
    del me(m, 256, 0)['attrs']['4']
    m['mib']['tm_option'] = None
    add('tmo_unknown', m, h, 0, lambda S: [('tmo.unknown', use_of(S, 268, 2, 5)['why_not'] == 'tm_option_unknown',
                                            use_of(S, 268, 2, 5))])
    # a dangling pointer; a meter type the driver refuses
    m, h = live()
    setv(m, 268, 2, 5, 9)
    add('dangling', m, h, 0, lambda S: [('dangling', use_of(S, 268, 2, 5)['why_not'] == 'td_missing', use_of(S, 268, 2, 5)),
                                        ('dangling.stub', [d['inst'] for d in S['descriptors'] if not d['exists']] == [9],
                                         S['descriptors'])])
    m, h = live()
    td_set(m, 1, 125000000, 125000000, 0, 0, 0, 3)
    add('meter_type3', m, h, 0, lambda S: [('mt3', use_of(S, 268, 2, 5)['why_not'] == 'driver_rejects'
                                            and use_of(S, 268, 2, 5)['expect'] is None, use_of(S, 268, 2, 5))])
    # no hardware / a malformed one / no MIB / IOP unknown
    m, _ = live()
    add('no_hw', m, None, None, lambda S: [
        ('nohw.predict', S['source']['hardware'] is False and S['objects'] == [] and use_of(S, 268, 2, 5)['expect'] is not None
         and use_of(S, 268, 2, 5)['hw'] is None, use_of(S, 268, 2, 5)),
        ('nohw.iop', 'iop:unknown' in S['errors'] and S['iop_known'] is False, S['errors'])])
    m, _ = live()
    add('bad_hw', m, {'qos_hw': {}}, 0, lambda S: [('badhw', 'qos_hw:shape' in S['errors'] and not S['source']['hardware'],
                                                     S['errors'])])
    add('no_mib', None, None, 0, lambda S: [('nomib', S['complete'] is False and S['errors'][0] == 'mib:shape', S['errors'])])
    return out


# ------------------------------------------------------------------------------------------------------- the checks
def rate_set():
    rs = [1, 2, 3, 4, 124, 125, 126, 2499, 2500, 2501, 62499, 62500, 62625, 62626, 1000000, 1000125, 1000126, 16000000,
          16000125, 16000126, 19531250, 19531251, 8000000, 125000000, 125000001, 156250000, 250000000, 312499999, 312500000,
          15562500, 300000000]                      # 15,562,500: kbps 124,500, where T 256 and T 1024 read back apart
    rnd = random.Random(531)
    rs += [rnd.randint(3, MAX) for _ in range(400)]
    return rs


def readback_set():
    tds = []
    for cm in (0, 1, 2):
        for mt in (0, 1, 2, 3):
            tds.append(tdv(125000000, 125000000, 0, 0, cm, mt))
    tds += [tdv(0, 0, 0, 0), tdv(2, 0, 1, 1), tdv(2499, 2501, 1000, 0xFFFFF), tdv(MAX, MAX, 0xFFFFF, 0xFFFFF),
            tdv(MAX + 1, 1, 1, 1), tdv(1, MAX + 1, 1, 1), tdv(1, 1, 0x100000, 1), tdv(1, 1, 1, 0x100000),
            tdv(800000, 800000, 0, 0), tdv(2500000, 2500000, 0, 0), tdv(40000000, 40000000, 0, 0), tdv(34500000, 34500000, 0, 0)]
    return tds


# tester recordings whose OLT never provisioned the stick (each with its reason): their trace has no event to read
NO_PROVISIONING = {
    '2026-10-17_anime4000_oltstick': 'an OLT-in-SFP that only ever read ONU-G and deactivated the ONU every ~3 s (TASKS #626)',
    '2026-10-27_r660_anime4000_oltstick': 'the same OLT-in-SFP on r660: Gets only, a Deactivate_ONU-ID ~3 s after each ranging, no MIB reset '
                                          '(TASKS #626)',
    '2026-10-24_daniil_friend_cn': 'a CTC OLT that read the LOID, wrote its verdict (ME 65530 attribute 4) and deactivated the ONU '
                                   'every ~10 s with no MIB reset — the unit had no LOID set (TASKS #656)',
    '2026-11-08_r679_anime4000_oltstick': 'the same OLT-in-SFP on r679: 120 Get ONU-G (each answered) and 2 ANI-G alarms, 11 O5 '
                                          'entries / 10 losses in 6 min, no MIB reset (TASKS #626)',
}


def trace_overwritten(d):
    """True when the logger's trace ring overwrote the start of the run (its header: more records written than it holds) and
    what it kept carries no MIB reset and no Create — counted from the text, not by the parser under test: a long run whose
    provisioning fell out of the ring (2026-11-07_r677_micallan: the last 1984 of 20826, 40 h after the OLT provisioned)"""
    try:
        txt = open(os.path.join(LOGS, d, 'run-omci_trace.scrubbed.txt'), errors='replace').read()
    except OSError:
        return False
    m = re.search(r'(\d+) written since the ring was created \(it holds the last (\d+)\)', txt)
    return bool(m) and int(m.group(1)) > int(m.group(2)) and ' MIB reset request ' not in txt and ' Create request ' not in txt


TRACE_HDR = re.compile(r'# omci_trace: \d+ record\(s\) shown, (\d+) written since the ring was created \(it holds the last (\d+)\)'
                       r', \d+ skipped [^;\n]*; recording (ON|OFF)')
TRACE_DOWN = re.compile(r'^#(\d+) t=\d+s down ', re.M)
TRACE_TD = re.compile(r'^#(\d+) t=\d+s down [A-Z]+>[A-Z]+ tci=0x[0-9a-f]+ (?:Create|Set|Delete) request class 280 ', re.M)


def trace_text(d):
    try:
        return open(os.path.join(LOGS, d, 'run-omci_trace.scrubbed.txt'), errors='replace').read()
    except OSError:
        return ''


def trace_no_session(d):
    """True when the recording holds NO OMCI session — counted from the text, not by the parser under test: every dump's header
    says the ring was whole (no more records written than it holds) and recording, and not one record is an OLT message
    (2026-12-06_r696_sa_huawei_a: O1 for the whole run, no light at the module; its ring holds one ONU alarm)"""
    txt = trace_text(d)
    hdrs = TRACE_HDR.findall(txt)
    return (bool(hdrs) and all(int(w) <= int(h) and on == 'ON' for w, h, on in hdrs)
            and TRACE_DOWN.search(txt) is None)


def trace_td_count(d):
    """the OLT's ME 280 requests (Create / Set / Delete) in the text, each record once (the logger's overlapping sections repeat
    records) — the count the parser's c280 must equal"""
    return len({m.group(1) for m in TRACE_TD.finditer(trace_text(d))})


def recordings():
    """[(dir, has_mib)] over port_scoping/tester_logs. has_mib: run-mib.scrubbed.txt holds a MIB dump QP.mib_from_text reads —
    the RETIRED TEXT dump (`me <class> ...`) or, since TASKS #632 (a) (W806), the mib.json line the logger writes since #523
    (`omng mib --json` through the stripper: diagnostic values only — every value qos_prov reads is one)"""
    out = []
    for d in sorted(glob.glob(os.path.join(LOGS, '*'))):
        if os.path.isfile(os.path.join(d, 'run-omci_trace.scrubbed.txt')):
            mp = os.path.join(d, 'run-mib.scrubbed.txt')
            out.append((os.path.basename(d), os.path.isfile(mp) and mib_kind(mp) is not None))
    return out


def mib_kind(path):
    """'text' for the retired `me <class> 0x<inst> ...` dump, 'json' for the logger's mib.json line, None for neither"""
    with open(path, errors='replace') as f:
        for line in f:
            if line.startswith('me '):
                return 'text'
            if line.startswith('{"schema":"omci-') and '"tool":"mib"' in line:
                return 'json'
    return None


def gold_cmp(r, a, name, S):
    p = os.path.join(GOLD, name + '.json')
    if a.update or name in {'rec_' + d for d in (a.update_rec or [])}:
        os.makedirs(GOLD, exist_ok=True)
        json.dump(S, open(p, 'w'), indent=1, sort_keys=True)
        open(p, 'a').write('\n')
        return
    if not r.ok(os.path.isfile(p), 'golden.%s.present' % name, p):
        return
    r.ok(json.load(open(p)) == S, 'golden.%s' % name, '(run with --update and READ THE DIFF)')


def schema_ok(r, name, S):
    doc = {'schema': 'omci-ng/1', 'tool': 'qos_prov', 'version': 'omci-utils-ng qos_prov 1', 'pid': 1, 'qos_prov': S,
           'uptime_s': 1, 'updated_s': 1}
    errs = status_check.validate_doc(doc, 'qos_prov')
    r.ok(not errs, 'schema.' + name, errs[:3])


def check_library(r, a, box):
    rs, tds, recs, scn = rate_set(), readback_set(), recordings(), scenarios()
    jobs = [{'op': 'rates', 'rates': rs}, {'op': 'readback', 'tds': tds, 'iop': 0}, {'op': 'readback', 'tds': tds, 'iop': 16}]
    for d, has_mib in recs:
        if has_mib:
            jobs.append({'op': 'join', 'mib_text': '/data/rec/%s/run-mib.scrubbed.txt' % d,
                         'trace_text': '/data/rec/%s/run-omci_trace.scrubbed.txt' % d, 'iop': None})
        jobs.append({'op': 'trace', 'path': '/data/rec/%s/run-omci_trace.scrubbed.txt' % d})
    lm, lh = live()
    jobs.append({'op': 'join', 'mib': lm, 'qos_hw': lh, 'iop': 0})
    two = open(os.path.join(LOGS, '2026-10-03_r605_pedro-live', 'run-mib.scrubbed.txt')).read()
    # the second dump: no ME 280 any more, GEM port 391 renumbered 392 — the first dump must leave nothing behind
    lines, keep, skip = [], [], False
    for l in two.split('\n'):
        if l.startswith('me '):
            skip = l.startswith('me 280 ')
        if not skip:
            keep.append(l)
    second = '\n'.join(keep).replace('= 0x0187 (391)', '= 0x0188 (392)')
    open(box.p('data/two_dumps.txt'), 'w').write(two + '\n' + second)
    jobs.append({'op': 'join', 'mib_text': '/data/two_dumps.txt', 'iop': 0})
    jobs += [j for _, j, _ in scn]
    # TASKS #636 (W824): mib_from_doc_text == mib_from_doc on the producer's text of every MIB here, and on text it was not
    # written as: pretty-printed (no split), an ME list whose boundary string sits inside a value (the whole way)
    def producer_shape(doc):
        """the document as mib.uc writes it: its `links` list right after `mes` (the fixtures are reduced: no links)"""
        d = json.loads(json.dumps(doc))
        m = d['mib'] if isinstance(d.get('mib'), dict) else d
        if 'mes' in m and 'links' not in m:
            items = list(m.items())
            m.clear()
            for key, val in items:
                m[key] = val
                if key == 'mes':
                    m['links'] = []
        return d
    eq = [producer_shape(lm)] + [producer_shape(j['mib']) for _, j, _ in scn if isinstance(j.get('mib'), dict)]
    tricky = producer_shape(lm)
    # (a string cannot hold the boundary — JSON escapes its quotes —, a NESTED object whose first key is "class" can)
    tricky['mib']['mes'][0].setdefault('attrs', {})['99'] = {'v': 1, 'refs': [{'a': 1}, {'class': 268, 'inst': 1}]}
    eqjobs = [{'op': 'mib_text_eq', 'mib': d} for d in eq] + [{'op': 'mib_text_eq', 'raw': json.dumps(lm, indent=1)},
                                                              {'op': 'mib_text_eq', 'mib': lm}, {'op': 'mib_text_eq', 'mib': tricky}]
    jobs += eqjobs
    res = box.drive(jobs)
    k = 0
    # rates
    got = res[k]; k += 1
    bad = [(x, got['meter'][i], meter_rate_rb(x)) for i, x in enumerate(rs) if got['meter'][i] != meter_rate_rb(x)]
    r.ok(not bad, 'rates.meter', bad[:4])
    bad = [(x, got['shaper'][i], shaper_rate_rb(x)) for i, x in enumerate(rs) if got['shaper'][i] != shaper_rate_rb(x)]
    r.ok(not bad, 'rates.shaper', bad[:4])
    i8, i125 = rs.index(8000000), rs.index(125000000)
    r.ok(got['meter'][i8] == 7998943, 'rates.meter_W710', got['meter'][i8])
    r.ok(got['meter'][i125] == 124969482, 'rates.meter_live68', got['meter'][i125])
    r.ok(got['shaper'][i125] == 125000000, 'rates.shaper_1G', got['shaper'][i125])
    # readback, both IOP settings
    for iop in (0, 16):
        got = res[k]; k += 1
        for i, t in enumerate(tds):
            e = td_effective(t, iop)
            ge = got['eff'][i]
            r.ok(ge.get('reject') == e.get('reject') and ge['cir'] == e['cir'] and ge['pir'] == e['pir'] and ge['scale'] == e['scale'],
                 'readback.accept[%d,iop%d]' % (i, iop), (t, ge, e))
            if e.get('reject'):
                continue
            r.ok(got['meter'][i] == meter_readback(e), 'readback.meter[%d,iop%d]' % (i, iop), (t, got['meter'][i], meter_readback(e)))
            r.ok(got['shaper'][i] == shaper_readback(e), 'readback.shaper[%d,iop%d]' % (i, iop),
                 (t, got['shaper'][i], shaper_readback(e)))
    # the recordings
    c280 = {}
    for d, has_mib in recs:
        if has_mib:
            S = res[k]; k += 1
            schema_ok(r, 'rec.' + d, S)
            gold_cmp(r, a, 'rec_' + d, S)
            if mib_kind(os.path.join(LOGS, d, 'run-mib.scrubbed.txt')) == 'json':
                # TASKS #632 (a): a recording the logger wrote as mib.json (since #523) — read, complete, its own golden; W764 §4's
                # facts below are the text recordings' (each provider's TDs are what its golden pins)
                r.ok(S['complete'] and S['source']['mib'] == 'log' and S['tm_option'] is not None, 'rec.%s.json_read' % d,
                     (S['complete'], S['source'], S['tm_option']))
            else:
                r.ok(S['complete'] and S['tm_option'] == 2 and S['td_target'] == 'meter', 'rec.%s.tmo2' % d,
                     (S['complete'], S['tm_option']))
            if mib_kind(os.path.join(LOGS, d, 'run-mib.scrubbed.txt')) == 'json':
                pass
            elif d == '2026-10-03_r605_pedro-live':
                dd = S['descriptors']
                u = dd[0]['uses'][0] if len(dd) == 1 and len(dd[0]['uses']) == 1 else None
                r.ok(u is not None and u['gem_port'] == 391 and u['dir'] == 'us' and u['applied'] == 'yes' and u['order_known']
                     and u['expect'] == {'cir': 124969482, 'pir': 124969482, 'cbs': 1048575, 'pbs': 1048575, 'mode': 2,
                                         'color_aware': 0}, 'rec.r605.td1', dd)
                r.ok(len(dd) == 1 and dd[0]['created'] == {'seq': 1599, 't': 2182}, 'rec.r605.created', dd[0]['created'] if dd else None)
            else:
                r.ok(S['descriptors'] == [] and S['counts']['uses'] == 0, 'rec.%s.no_td' % d, S['descriptors'])
        t = res[k]; k += 1
        c280[d] = t['c280']
        if d in NO_PROVISIONING:
            # a recording in which the OLT provisioned NOTHING (no MIB reset, no create/set): 0 events is its truth; the
            # parser's health is the r605 positive control below and every other recording's trace_read
            r.ok(t['events'] == 0 and t['reset_seq'] is None, 'rec.%s.trace_unprovisioned' % d, t)
        elif t['events'] == 0 and trace_overwritten(d):
            # the ring overwrote the provisioning (trace_overwritten: from the text, not the parser); the parser's health is the
            # r605 positive control below and every other recording's trace_read
            r.ok(t['reset_seq'] is None and t['c280'] == 0, 'rec.%s.trace_overwritten' % d, t)
        elif t['events'] == 0 and trace_no_session(d):
            # NO SESSION (trace_no_session: from the text): the OLT sent the unit nothing the ring holds — a report filed as one
            # with no session; the parser's health is the r605 positive control below and every other recording's trace_read
            r.ok(t['reset_seq'] is None and t['c280'] == 0 and t['c268'] == 0, 'rec.%s.trace_no_session' % d, t)
        else:
            r.ok(t['events'] > 0, 'rec.%s.trace_read' % d, t)
        if not has_mib:
            # a recording without a MIB dump (a run that ended before the MIB settled) may hold the OLT's limits: counted, never
            # joined (no MIB to join them to) — the parser's count == the text's (r599's four: 0, W764 §4)
            n = trace_td_count(d)
            r.ok(t['c280'] == n, 'rec.%s.trace_td_count' % d, (t, n))
    r.ok(c280.get('2026-10-03_r605_pedro-live') == 2, 'rec.trace_positive_control', c280.get('2026-10-03_r605_pedro-live'))
    # the live unit
    S = res[k]; k += 1
    schema_ok(r, 'live', S)
    gold_cmp(r, a, 'live_2026-10-09', S)
    u = use_of(S, 268, 2, 5)
    r.ok(u is not None and u['hw'] == {'kind': 'meter', 'idx': 68, 'queue': None} and u['match'] == 'exact', 'live.meter68', u)
    sh = [o for o in S['objects'] if o['kind'] == 'shaper']
    me_ = [o for o in S['objects'] if o['kind'] == 'meter']
    r.ok(len(sh) == 67 and all(o['source'] == 'none' for o in sh), 'live.shapers_none', len(sh))
    r.ok(len(me_) == 35 and [o['idx'] for o in me_ if o['source'] == 'omci'] == [68], 'live.meters_one', len(me_))
    o68 = obj(S, 'meter', 68)
    r.ok(o68 and o68['td'] == 1 and o68['via'] == {'class': 268, 'inst': 2, 'attr': 5, 'dir': 'us', 'gem_port': 391}
         and o68['confidence'] == 'exact' and o68['where'] == {'queue': None, 'tcont': None, 'scheduler': None, 'input': None,
                                                              'gem_port': 391, 'dir': 'us'}, 'live.object68', o68)
    o1 = obj(S, 'shaper', 1)
    r.ok(o1 and o1['where']['queue'] == 0 and o1['where']['tcont'] == 0 and o1['at_max'], 'live.shaper1_where', o1)
    # two dumps in one text: the LAST wins
    S = res[k]; k += 1
    r.ok([d for d in S['descriptors'] if d['exists']] == [] and [d['inst'] for d in S['descriptors']] == [1]
         and S['descriptors'][0]['uses'][0]['gem_port'] == 392, 'text.last_dump', S['descriptors'][:1])
    # the scenarios
    for name, _, checks in scn:
        S = res[k]; k += 1
        schema_ok(r, 'scn.' + name, S)
        try:
            got = checks(S)
        except (TypeError, KeyError, IndexError) as e:     # a field the check needs is absent: that check FAILS (named)
            r.ok(False, 'scn.%s.shape' % name, repr(e))
            continue
        for what, cond, detail in got:
            r.ok(cond, what, detail)
    # the text path (TASKS #636, W824)
    for i, j in enumerate(eqjobs):
        g = res[k]; k += 1
        kind = ('pretty' if 'raw' in j else 'boundary_in_a_value' if j.get('mib') is tricky else 'no_links' if j.get('mib') is lm
                else 'doc%d' % i)
        split = kind.startswith('doc') or kind == 'boundary_in_a_value'
        r.ok(g.get('same') is True and g.get('split') is split,
             'mib_text.%s: mib_from_doc_text == mib_from_doc%s' % (kind, ' (the one-ME-at-a-time path)' if split else ' (read whole)'), g)
    r.ok(k == len(res), 'driver.all_jobs', (k, len(res)))


def check_cli(r, a, box):
    rc, out, err = box.run(['/usr/bin/ucode', '/usr/bin/omci_qos_prov', '--bogus'])
    r.ok(rc == 3 and 'usage' in err, 'cli.usage_unknown', (rc, err[:120]))
    rc, out, err = box.run(['/usr/bin/ucode', '/usr/bin/omci_qos_prov', '--mib', '/x', '--mib-text', '/y'])
    r.ok(rc == 3, 'cli.usage_exclusive', rc)
    rc, out, err = box.run(['/usr/bin/ucode', '/usr/bin/omci_qos_prov', '--iop-mask', 'x1'])
    r.ok(rc == 3, 'cli.usage_iop', rc)
    rc, out, err = box.run(['/usr/bin/ucode', '/usr/bin/omci_qos_prov', '--json', '--mib', '/data/none.json', '--no-hw',
                            '--iop-mask', '0'])
    doc = json.loads(out) if out.strip().startswith('{') else None
    r.ok(rc == 2 and doc and doc['qos_prov']['complete'] is False and doc['qos_prov']['errors'][0] == 'mib:absent',
         'cli.no_mib', (rc, out[:200]))
    if doc:
        e = status_check.validate_doc(doc, 'qos_prov')
        r.ok(not e, 'cli.no_mib_schema', e[:3])
    rc, out, err = box.run(['/usr/bin/ucode', '/usr/bin/omci_qos_prov', '--json', '--mib', '/data/live_mib.json', '--qos-hw',
                            '/data/live_qos_hw.json', '--iop-mask', '0x0'])
    doc = json.loads(out) if rc == 0 else None
    r.ok(doc is not None, 'cli.json_rc', (rc, err[-200:]))
    if doc:
        e = status_check.validate_doc(doc, 'qos_prov')
        r.ok(not e, 'cli.json_schema', e[:3])
        o = [x for x in doc['qos_prov']['objects'] if x['source'] == 'omci']
        r.ok(len(o) == 1 and o[0]['idx'] == 68 and o[0]['confidence'] == 'exact', 'cli.json_meter68', o)
    # a fake root: mib.json at its default path, omcid's -i in /proc, a fake `omng qos_hw` that records its arguments
    fr = box.p('data/fakeroot')
    os.makedirs(os.path.join(fr, 'var/run/omci-ng'), exist_ok=True)
    os.makedirs(os.path.join(fr, 'proc/4242'), exist_ok=True)
    os.makedirs(os.path.join(fr, 'proc/77'), exist_ok=True)
    shutil.copy(os.path.join(FIX, 'mib.json'), os.path.join(fr, 'var/run/omci-ng/mib.json'))
    open(os.path.join(fr, 'proc/uptime'), 'w').write('123.45 67.00\n')
    open(os.path.join(fr, 'proc/77/cmdline'), 'w').write('/sbin/procd\0')
    open(os.path.join(fr, 'proc/4242/cmdline'), 'w').write('/usr/sbin/omcid\0-d\0003\0-p\0/etc/mibs/x.ini\0-i\0' + '16\0-l\0/tmp/l\0')
    fake = box.p('data/fake_omng')
    open(fake, 'w').write('#!/bin/sh\necho "$*" > /tmp/omng_args\ncat /data/live_qos_hw.json\n')
    os.chmod(fake, 0o755)
    rc, out, err = box.run(['/usr/bin/ucode', '/usr/bin/omci_qos_prov', '--json', '--root', '/data/fakeroot', '--omng',
                            '/data/fake_omng'])
    doc = json.loads(out) if rc == 0 else None
    args = open(box.p('tmp/omng_args')).read().strip() if os.path.exists(box.p('tmp/omng_args')) else None
    r.ok(doc is not None and doc['qos_prov']['iop_mask'] == 16 and doc['qos_prov']['iop_known'], 'cli.iop_from_proc',
         doc['qos_prov']['iop_mask'] if doc else (rc, err[-200:]))
    r.ok(args == 'qos_hw --gem-ids 391,4095', 'cli.omng_args', args)
    r.ok(doc is not None and doc['qos_prov']['source']['hardware'] and doc['uptime_s'] == 123, 'cli.default_hw',
         doc['qos_prov']['source'] if doc else None)
    if doc:      # IOP 0x10 scales TD 1 to 15.6 Gbit/s: refused, so nothing comes from it
        r.ok(doc['qos_prov']['descriptors'][0]['reject'] == 'pir', 'cli.iop_applied', doc['qos_prov']['descriptors'][0])
    # TASKS #619: our omcid has no -i — its omcid.json (the document of ITS pid) carries the mask; another pid's is not its
    open(os.path.join(fr, 'proc/4242/cmdline'), 'w').write('/usr/sbin/omcid\0')
    for pid, want, label in ((4242, 16, 'cli.iop_from_doc'), (4243, 0, 'cli.iop_doc_other_pid')):
        open(os.path.join(fr, 'var/run/omci-ng/omcid.json'), 'w').write(json.dumps(
            {'schema': 'omci-ng/1', 'tool': 'omcid', 'version': 't', 'pid': pid,
             'omcid': {'version': 1, 'config': 'uci', 'iop_mask': {'value': 16, 'source': 'uci', 'env': None, 'uci': '16'}},
             'uptime_s': 1, 'updated_s': 2}) + '\n')
        rc, out, err = box.run(['/usr/bin/ucode', '/usr/bin/omci_qos_prov', '--json', '--root', '/data/fakeroot', '--omng',
                                '/data/fake_omng'])
        doc = json.loads(out) if rc == 0 else None
        r.ok(doc is not None and doc['qos_prov']['iop_mask'] == want and doc['qos_prov']['iop_known'], label,
             doc['qos_prov']['iop_mask'] if doc else (rc, err[-200:]))
    os.unlink(os.path.join(fr, 'var/run/omci-ng/omcid.json'))
    os.unlink(os.path.join(fr, 'proc/4242/cmdline'))
    open(fake, 'w').write('#!/bin/sh\nexit 1\n')
    rc, out, err = box.run(['/usr/bin/ucode', '/usr/bin/omci_qos_prov', '--json', '--root', '/data/fakeroot', '--omng',
                            '/data/fake_omng'])
    doc = json.loads(out) if rc == 0 else None
    r.ok(doc is not None and 'qos_hw:failed' in doc['qos_prov']['errors'] and not doc['qos_prov']['source']['hardware']
         and doc['qos_prov']['iop_mask'] is None and 'iop:unknown' in doc['qos_prov']['errors'], 'cli.hw_failed_no_omcid',
         doc['qos_prov']['errors'] if doc else (rc, err[-200:]))
    # canaries: identity values planted in the MIB the CLI reads (ONU-G serial / vendor id / version, a LOID) never reach the
    # document — it copies numbers of ME 256 attr 4 / 268 / 280 / 47 only (D12); the planted file holds them (positive control)
    m, _ = live()
    for n, txt in ((1, CANARIES[0]), (2, CANARIES[1]), (3, CANARIES[2])):
        me(m, 256, 0)['attrs'][str(n)] = {'raw': txt.encode().hex(), 'v': txt, 'class': 'personal'}
    me(m, 65530, 0)['attrs']['1'] = {'raw': CANARIES[3].encode().hex(), 'v': CANARIES[3], 'class': 'personal', 'secret': True}
    json.dump(m, open(box.p('data/planted_mib.json'), 'w'))
    planted = open(box.p('data/planted_mib.json')).read()
    r.ok(all(c in planted for c in CANARIES), 'cli.canaries_planted', '')
    rc, out, err = box.run(['/usr/bin/ucode', '/usr/bin/omci_qos_prov', '--json', '--mib', '/data/planted_mib.json', '--qos-hw',
                            '/data/live_qos_hw.json', '--iop-mask', '0'])
    doc = json.loads(out) if rc == 0 else None
    e = status_check.validate_doc(doc, 'qos_prov', CANARIES) if doc else ['rc %d' % rc]
    r.ok(not e and not any(c in out or c.encode().hex() in out for c in CANARIES), 'cli.canaries_absent', e[:3])
    if a.status_json and doc and not e:
        os.makedirs(os.path.join(a.status_json, 'qos_prov'), exist_ok=True)
        open(os.path.join(a.status_json, 'qos_prov', 'qos_prov.json'), 'w').write(out)
        open(os.path.join(a.status_json, 'qos_prov', 'qos_prov.canaries'), 'w').write('\n'.join(CANARIES) + '\n')
    rc, out, err = box.run(['/usr/bin/ucode', '/usr/bin/omci_qos_prov', '--mib', '/data/live_mib.json', '--qos-hw',
                            '/data/live_qos_hw.json', '--iop-mask', '0'])
    r.ok(rc == 0 and 'meter 68 <- traffic descriptor 1 via ME 268 0x0002 attr 5 (exact)' in out
         and '0 from an OLT limit' in out, 'cli.text', out[-400:])


def run_all(a, prov_src=None, cli_src=None, name='main', quiet=False):
    r = R(a.verbose, quiet)
    box = Box(a, name, prov_src, cli_src)
    try:
        check_library(r, a, box)
    except Exception as e:       # a mutant that breaks the program fails the run (a named check)
        # the exception's KIND and its END: a timeout or an exit status stands after the command line, which alone fills 300
        # characters (the r703 bless: the row failed once under load and its log could not say how)
        s = str(e)
        r.ok(False, 'library.runs', '%s: %s ... %s' % (type(e).__name__, s[:60], s[-200:]))
    check_cli(r, a, box)
    if name != 'main':
        shutil.rmtree(box.root, ignore_errors=True)
    return r


MUTANTS = [
    # TASKS #632 (a): the logger's mib.json line not read (the JSON recordings lose their MIB)
    ('log_json_ignored', 'qos_prov.uc', "\tif (last_doc > last_txt) {", "\tif (false) {"),
    # TASKS #619: omcid.json counts only for the running omcid's pid
    ('iop_doc_any_pid', 'omci_qos_prov.uc', "d.tool == 'omcid' && d.pid == pid &&", "d.tool == 'omcid' &&"),
    ('iop_bit', 'qos_prov.uc', "(iop & 0x10)) ? 125 : 1", "(iop & 0x20)) ? 125 : 1"),
    ('accept_cbs', 'qos_prov.uc', "\telse if (a.cbs > TD_BURST_MAX) e.reject = 'cbs';\n", ""),
    ('accept_order', 'qos_prov.uc', "\telse if (pir > MAX_RATE) e.reject = 'pir';\n\telse if (cir > MAX_RATE) e.reject = 'cir';",
     "\telse if (cir > MAX_RATE) e.reject = 'cir';\n\telse if (pir > MAX_RATE) e.reject = 'pir';"),
    ('meter_norm', 'qos_prov.uc', "while ((n >> k) >= 4096) k++;", "while ((n >> k) >= 4095) k++;"),
    ('meter_rb_shift', 'qos_prov.uc', "idiv(mrm * D, 1 << (mre + 4))", "idiv(mrm * D, 1 << (mre + 3))"),
    ('meter_mode', 'qos_prov.uc', "mode: mod < 2 ? 1 : 2", "mode: mod < 1 ? 1 : 2"),
    ('meter_cbs_default', 'qos_prov.uc', "td.cbs == 0 ? 0xFFFFF : td.cbs", "td.cbs == 0 ? 0xFFFFE : td.cbs"),
    ('shaper_band', 'qos_prov.uc', "kbps < 128001 ? 2", "kbps < 120001 ? 2"),
    ('shaper_cbs_default', 'qos_prov.uc', "td.cbs == 0 ? 16000000 : td.cbs", "td.cbs == 0 ? 0 : td.cbs"),
    ('tmo_route', 'qos_prov.uc', "expect_for(u, d, tmo == 1 ? 'shaper' : (tmo == 2 ? 'meter' : 'none'));",
     "expect_for(u, d, tmo == 2 ? 'shaper' : (tmo == 1 ? 'meter' : 'none'));"),
    ('order_cmp', 'qos_prov.uc', "if (tdc.seq > uc.seq)", "if (tdc.seq < uc.seq)"),
    ('order_newest_create', 'qos_prov.uc', "let e = last_ev(v, c, i, { Create: true });",
     "let e = null; for (let h in v.me['' + c]?.['' + i]?.hist ?? []) if (h.type == 'Create') e = { seq: h.seq, t: h.t };"),
    ('ds_row', 'qos_prov.uc', "else u.hw = { kind: 'meter', idx: g.ds.meter, queue: null };",
     "else u.hw = { kind: 'meter', idx: g.us.meter, queue: null };"),
    ('us_direction', 'qos_prov.uc', "if (!(dirn & 1)) { u.applied = 'no'; u.why_not = 'direction'; }",
     "if (!(dirn & 2)) { u.applied = 'no'; u.why_not = 'direction'; }"),
    ('gem_claims', 'qos_prov.uc', "\t\t\tif (g.ds?.meter != null) claimed['meter:' + g.ds.meter] = true;\n", ""),
    ('ambiguous', 'qos_prov.uc', "u.match = length(c) == 1 ? 'rate_only' : 'ambiguous';", "u.match = 'rate_only';"),
    ('shaper_queue', 'qos_prov.uc', "let q = queue_at['' + g.us.queue];", "let q = queue_at['' + (g.us.queue + 1)];"),
    ('text_last_dump', 'qos_prov.uc', "{ v = view_new('text'); seen = true; cur = null; continue; }",
     "{ seen = true; cur = null; continue; }"),
    ('text_width', 'qos_prov.uc', "if (a && length(a[2]) <= 8)", "if (a && length(a[2]) <= 7)"),
    ('trace_dir', 'qos_prov.uc', "(down|up) [A-Z]+>[A-Z]+", "(down|up) [A-Z]+<[A-Z]+"),
    ('trace_reset', 'qos_prov.uc', "if (tr.reset_seq != null && ev.seq < tr.reset_seq) continue;",
     "if (tr.reset_seq != null && ev.seq > tr.reset_seq) continue;"),
    ('cli_iop_flag', 'omci_qos_prov.uc', "if (v[k] == '-i') {", "if (v[k] == '-I') {"),
    ('cli_gem_ids', 'omci_qos_prov.uc', "ids = sort(ids, (x, y) => x - y);", "ids = sort(ids, (x, y) => y - x);"),
    # TASKS #636 (W824): the text path (mib_from_doc_text) — the mib_text checks
    ('text_class_filter', 'qos_prov.uc', "if (c && !WANT[c[1]]) continue;", "if (c && WANT[c[1]]) continue;"),
    ('text_no_fallback', 'qos_prov.uc', "\t} catch (e) { v = null; }\n\treturn v ?? whole();",
     "\t} catch (e) { v = view_new('mib.json'); }\n\treturn v ?? whole();"),
    ('text_last_me_lost', 'qos_prov.uc', "for (let k = 0; k < length(p.items); k++) {", "for (let k = 0; k < length(p.items) - 1; k++) {"),
]


def check_mutants(a):
    base = {f: open(os.path.join(SRC, f)).read() for f in ('qos_prov.uc', 'omci_qos_prov.uc')}

    def judge(m):
        name, f, old, new = m
        if base[f].count(old) != 1:
            return name, None, 'anchor not found exactly once'
        src = dict(base)
        src[f] = base[f].replace(old, new)
        r = run_all(a, src['qos_prov.uc'], src['omci_qos_prov.uc'], 'mut_' + name, quiet=True)
        return name, r.fails > 0, r.failed[:4]

    res = test_slots.pmap(judge, MUTANTS, jobs=a.jobs, rss_mb=120, label='qos_prov mutants')
    survived = 0
    for name, caught, detail in res:
        if caught is None:
            survived += 1
            print('  MUTANT %-20s BROKEN: %s' % (name, detail))
        elif not caught:
            survived += 1
            print('  MUTANT %-20s SURVIVED' % name)
        else:
            print('  mutant %-20s caught by %s' % (name, ', '.join(detail)))
    print('qos_prov_test: mutants %d/%d caught' % (len(MUTANTS) - survived, len(MUTANTS)))
    return survived


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--root', required=True)
    ap.add_argument('--scratch', required=True)
    ap.add_argument('--update', action='store_true')
    ap.add_argument('--update-rec', action='append', default=[], metavar='REPORT',
                    help='rewrite only golden/rec_REPORT.json (a tester_logs directory; repeatable)')
    ap.add_argument('--mutants', action='store_true')
    ap.add_argument('--mutants-only', action='store_true')
    ap.add_argument('--status-json')
    ap.add_argument('--jobs', type=int, default=None)
    ap.add_argument('-v', '--verbose', action='store_true')
    a = ap.parse_args()
    a.scratch = os.path.abspath(a.scratch)
    if not shutil.which('unshare') or not os.path.exists('/proc/sys/fs/binfmt_misc/qemu-mips'):
        print('qos_prov_test: BROKEN PROBE: needs unshare and a qemu-mips binfmt handler')
        return 2
    if not os.path.isfile(os.path.join(a.root, 'usr/bin/ucode')):
        print('qos_prov_test: BROKEN PROBE: no %s/usr/bin/ucode' % a.root)
        return 2
    if not os.path.isfile(os.path.join(FIX, 'mib.json')) or not os.path.isdir(LOGS) or not recordings():
        print('qos_prov_test: BROKEN PROBE: fixtures or port_scoping/tester_logs missing')
        return 2
    with_mib = {d for d, has_mib in recordings() if has_mib}
    bad = [d for d in a.update_rec if d not in with_mib]
    if bad:
        print('qos_prov_test: BROKEN PROBE: --update-rec %s: not a recording with a MIB dump under port_scoping/tester_logs '
              '(a run-omci_trace.scrubbed.txt + a run-mib.scrubbed.txt holding a MIB)' % ', '.join(bad))
        return 2
    os.makedirs(a.scratch, exist_ok=True)
    rc = 0
    if not a.mutants_only:
        r = run_all(a)
        print('qos_prov_test: %d checks, %d failed%s' % (r.n, r.fails, ' (golden files rewritten)' if a.update else
                                                         ' (golden rewritten: %s)' % ', '.join('rec_' + d for d in a.update_rec)
                                                         if a.update_rec else ''))
        if r.fails:
            rc = 1
    if a.mutants or a.mutants_only:
        if check_mutants(a):
            rc = 1
    print('qos_prov_test: %s' % ('PASS' if rc == 0 else 'FAIL'))
    return rc


if __name__ == '__main__':
    sys.exit(main())
