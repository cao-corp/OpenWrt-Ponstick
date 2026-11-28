#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""report_ident_test.py — a household-shaped logger REPORT carries the three 4-letter maker codes in clear and no other identity
value, and no other module's ONU-ID or serial, in any member (TASKS #786 / #791, W1335, DECISIONS D40).

    report_ident_test.py --pon-watch <pon_watch.c> --drops <drops.json> --work DIR [--mutants] [-v]

THE REPORT: the REAL logger (pon_watch.c built for the host with its test seam by port_scoping/scripts/pw_hostbuild.py, through
pon_watch_cred_e2e.py's own fake root: fw_printenv / uci / logd fakes) runs as a DAEMON with 1-s ticks and packs its report;
every file of its run directory and every member of the pack is read. Its inputs have the household's shapes, with synthetic
values: the owner's identity set in UCI (gpon.onu.vendor_id / equipment_id / ont_version / omcid_version / omcid_version2: a
4-letter vendor code and model / version strings, the shape of a cloned OEM ONT), the OLT's identity in omcid.json's `olt`
(a Huawei-like vendor code, equipment id and version), syslog lines that print them (an earlier firmware's omcid `Patching MIB
identity: vendor=… hw_ver=… equip=…` — r682's reports hold it —, the circuit-pack sync line, an OLT vendor id in hex and as
`NAME: value`), and the drop record
the REAL omci_ngd model wrote for the household's 2026-11-03 drop (ngd_drop_test's replay, --drops: our Assign_ONU-ID and a
neighbour's back to back). The real status schema (status_schema_v1.json) is the stripper's.
CHECKS
  no consent  no personal identity value (the owner's equipment id / versions, the OLT's equipment id / version) in any member —
              in clear (case-insensitive) or as the hex of its bytes; their placeholders (<equipment_id>, <olt.version> …) are
              there; and the THREE MAKER CODES (D40: diagnostic) ARE there in clear — the serial's first four (INDEX.txt's
              serial_vendor= line), the vendor id the module sends (the UCI dump, omcid's line), the OLT's (omcid.json, its lines)
              — and in the OMCI trace section (a fake omci_trace prints the OLT's OLT-G Set and the module's ONU-G / circuit
              pack answers): ONU-G 256/1, circuit pack 6/5 and OLT-G 131/1 in clear, their equipment ids / version masked
  consent     every identity value IS in the report (the probe sees them: a run that lost them is BROKEN, never a pass)
  both        no neighbour ONU-ID or serial byte in any member; `neighbour=A` and the neighbour's maker code are there (the
              drop record went in whole)
--mutants, both ways: (1) a logger whose identity mask is off and (2) one that does not learn the owner's personal values put
an equipment id in clear; (4) one that learns the owner's values by the EXPORT's rule (pclass label: the vendor id too) and (5)
one that learns every OLT member whatever the schema says mask a maker code, and (6) one whose trace table masks OLT-G whole
again hides the OLT's maker code in the trace; (3) the drop record as an image before r684 wrote it (`assign=14 target=other`)
leaks a neighbour's ONU-ID — each must fail a named check (the test can fail).
rc 0 PASS · 1 a check failed / a mutant survived · 2 BROKEN PROBE (no compiler, an input missing, a run saw nothing) · 3 usage.
LIMITS: a host build (gcc, glibc), not the MIPS binary; one logger run per mode (the slow tick collects the documents every
tick here). A value printed as a bare word of a sentence ("the OLT is ZQOL") is outside the logger's rule by design (pon_watch.c
D12 LIMITS): no line of the fixture does that, and a daemon that starts printing one is what this test cannot see.
"""
import glob, os, re, shutil, signal, subprocess, sys, tarfile, time

HERE = os.path.dirname(os.path.abspath(__file__))
SCRIPTS = os.path.abspath(os.path.join(HERE, '..', '..', '..', 'port_scoping', 'scripts'))
sys.path.insert(0, SCRIPTS)
import pw_hostbuild           # noqa: E402  (THE host build of the logger, W911)
import pon_watch_cred_e2e as E2E   # noqa: E402  (its fake root and collector: one copy)

SCHEMA = os.path.join(HERE, 'status_schema_v1.json')
# the household shapes, synthetic values (ZQ… never occurs in a real report)
OWNER = {'vendor_id': 'ZQHH', 'equipment_id': 'ZQHG8245Q', 'ont_version': 'ZQHG8245QV3', 'omcid_version': 'ZQV5R020C10S115',
         'omcid_version2': 'ZQV5R020C10S116'}
OLT = {'vendor_id': 'ZQOL', 'equipment_id': 'ZQMA5800X7', 'version': 'ZQV100R021C10'}
SERIAL = E2E.A['serial']        # the unit's serial (env nSerial): its first four are a maker code, the rest a credential
MAKERS = (SERIAL[:4], OWNER['vendor_id'], OLT['vendor_id'])    # D40: diagnostic — in every report, in clear
PERSONAL = [v for k, v in OWNER.items() if k != 'vendor_id'] + [v for k, v in OLT.items() if k != 'vendor_id'] + [SERIAL[4:]]
PLACEHOLDERS = ('<equipment_id>', '<ont_version>', '<sw_version_0>', '<sw_version_1>', '<olt.equipment_id>', '<olt.version>')
NB_FORBIDDEN = ('assign=14', 'c4512a77', 'C4512A77')     # ngd_drop_test's neighbour: its ONU-ID, its serial digits
NB_KEPT = ('neighbour=A', '"maker":"ZTEG"')              # its pseudonym and its maker code (D40)
# the OMCI trace the fake omci_trace prints (both modes; the logger's table masks it without consent): the three maker-code
# attributes and, beside them, personal ones (equipment ids, the version)
TRACE_MAKER_LINES = ('attr 1 OLT vendor id = "%s"' % OLT['vendor_id'], 'attr 1 Vendor id = "%s"' % OWNER['vendor_id'],
                     'attr 5 Vendor id = "%s"' % OWNER['vendor_id'])


def fake_trace():
    o, v = OLT, OWNER
    lines = ["# omci_trace: 3 record(s) shown, 3 written since the ring was created (it holds the last 1023), 0 skipped (being "
             "written or overwritten); recording ON",
             "#1 t=5s down OLT>ONU tci=0x8001 Set request class 131 (OLT-G) inst 0x0000 mask 0xe000",
             '      attr 1 OLT vendor id = "%s"' % o['vendor_id'], '      attr 2 Equipment id = "%s"' % o['equipment_id'],
             '      attr 3 OLT version = "%s"' % o['version'],
             "#2 t=6s up ONU>OLT tci=0x8002 Get response class 256 (ONU-G) inst 0x0000 result 0 (success) mask 0xc000",
             '      attr 1 Vendor id = "%s"' % v['vendor_id'], '      attr 2 Version = "%s"' % v['ont_version'],
             "#3 t=7s up ONU>OLT tci=0x8003 Get response class 6 (Circuit pack) inst 0x0101 result 0 (success) mask 0x0880",
             '      attr 5 Vendor id = "%s"' % v['vendor_id'], '      attr 9 Equipment id = "%s"' % v['equipment_id']]
    return "#!/bin/sh\ncat <<'EOT'\n" + "\n".join(lines) + "\nEOT\n"
CONTROL = 'CONTROL-KEEP ident-e2e'


def hexs(t):
    return ''.join('%02x' % ord(c) for c in t)


def uci_text():
    return ('gpon.onu=onu\n' + ''.join("gpon.onu.%s='%s'\n" % kv for kv in OWNER.items()) +
            "gpon.onu.ploam_password='ZQPWDID91'\n")


def omcid_doc():
    import json
    return json.dumps({'schema': 'omci-ng/1', 'tool': 'omcid', 'version': 'omci-utils-ng omcid 1', 'pid': 934,
                       'omcid': {'version': 1, 'config': 'uci',
                                 'olt': dict(known=True, set_mono_ms=26000, **OLT)}, 'uptime_s': 30, 'updated_s': 30},
                      separators=(',', ':')) + '\n'


def syslog_lines():
    t = 'Mon Nov 16 20:18:3%d 2026 daemon.info omcid[934]: [omcid] '
    return [t % 7 + 'Patching MIB identity: vendor=%s hw_ver=%s equip=%s' % (OWNER['vendor_id'], OWNER['ont_version'],
                                                                              OWNER['equipment_id']),
            t % 7 + 'Patching MIB: syncing Circuit Pack version to ont_version=%s' % OWNER['ont_version'],
            t % 8 + "the OLT's vendor id %s is remembered" % hexs(OLT['vendor_id']),
            t % 8 + 'the OLT last seen: %s (equipment %s, version %s)' % (OLT['vendor_id'], OLT['equipment_id'], OLT['version']),
            t % 9 + "software versions: image 0 '%s', image 1 '%s'" % (OWNER['omcid_version'], OWNER['omcid_version2']),
            'Mon Nov 16 20:18:40 2026 user.notice syslog: ' + CONTROL]


def needles():
    return [(v, False) for v in PERSONAL] + [(hexs(v), False) for v in PERSONAL[:-1]]


def run_report(exe, work, tag, consent, drops_text):
    r = E2E.mkroot(work, tag, E2E.env_text(E2E.A, None), uci_text())
    open(os.path.join(r, 'dev/onu0'), 'w').close()
    ng = os.path.join(r, 'omci-ng')
    os.makedirs(ng)
    open(os.path.join(ng, 'omcid.json'), 'w').write(omcid_doc())
    open(os.path.join(ng, 'drops.json'), 'w').write(drops_text)
    E2E.append_syslog(r, syslog_lines())
    ot = os.path.join(r, 'bin', 'omci_trace_fake')
    open(ot, 'w').write(fake_trace())
    os.chmod(ot, 0o755)
    pack = os.path.join(r, 'report.tgz')
    args = [exe, '--daemon', '--interval', '1', '--slow-every', '1', '--defer-start', '0', '--pack', pack, '--pack-every', '1',
            '--cap-kb', '0', '--status', os.path.join(r, 'status.json'), '--no-dmesg', '--onu-dev', os.path.join(r, 'dev/onu0'),
            '--optic-dev', os.path.join(r, 'dev/onu0'), '--dir', os.path.join(r, 'out'), '--omci-ng-dir', ng, '--schema', SCHEMA,
            '--omci-trace', ot, '--omci-mib', '', '--guide', os.path.join(r, 'nonexistent_guide.md'),
            '--lock', os.path.join(r, 'pw.lock')] + (['--collect-personal'] if consent else [])
    proc = subprocess.Popen(args, env=E2E.run_env(r), stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                            start_new_session=True)
    live = os.path.join(r, 'report_live.tgz')       # a TIMED pack: the one that carries drops.json (a stop's pack does not)

    def has_drops():
        try:
            with tarfile.open(pack, 'r:gz') as t:
                return any(m.name.endswith('drops.json') for m in t.getmembers())
        except (OSError, tarfile.TarError, EOFError):
            return False
    t0 = time.time()
    while time.time() - t0 < 90 and proc.poll() is None and not (
            len(glob.glob(os.path.join(r, 'out', '*-*', '[0-9][0-9][0-9][0-9].txt'))) >= 3 and os.path.exists(live)):
        if not os.path.exists(live) and has_drops():
            shutil.copyfile(pack, live)
        time.sleep(0.2)
    try:
        os.killpg(proc.pid, signal.SIGTERM)
    except ProcessLookupError:
        pass
    try:
        out, _ = proc.communicate(timeout=60)
    except subprocess.TimeoutExpired:
        os.killpg(proc.pid, signal.SIGKILL)
        out, _ = proc.communicate()
    texts = E2E.collect(r, pack)
    if os.path.exists(live):
        texts += [('live' + n, t) for n, t in E2E.collect(r, live) if n.startswith('pack:')]
    return texts, out


def verdict(texts, consent):
    """{check: [hits]} and whether the probe saw the run (the control line, the drop record, a pack member)"""
    allt = '\n'.join(t for _, t in texts)
    seen = CONTROL in allt and 'neighbour=A' in allt and any(n.startswith('pack:') for n, _ in texts)
    res = {'identity': [], 'neighbour': [], 'placeholders': [], 'kept': [], 'makers': [], 'neighbour_kept': [], 'trace_makers': []}
    res['trace_makers'] = [l for l in TRACE_MAKER_LINES if l not in allt]
    res['neighbour_kept'] = [k for k in NB_KEPT if k not in allt]
    index = '\n'.join(t for n, t in texts if n.endswith('INDEX.txt'))
    res['makers'] = (['%s (not in clear in any member)' % m for m in MAKERS if not re.search(r'(?<![A-Za-z0-9])%s(?![A-Za-z0-9])' % m, allt)] +
                     ([] if re.search(r'(?m)^serial_vendor=%s$' % SERIAL[:4], index) else ['INDEX.txt has no serial_vendor=%s line' % SERIAL[:4]]))
    for name, t in texts:
        low = t.lower()
        for nd in NB_FORBIDDEN:
            if nd in t:
                res['neighbour'].append('%s <- %s' % (name, nd))
        if not consent:
            for v, _ in needles():
                if v.lower() in low:
                    line = next((l for l in t.splitlines() if v.lower() in l.lower()), '')
                    res['identity'].append('%s: %s <- %s' % (name, line.strip()[:140], v))
    if not consent:
        res['placeholders'] = [p for p in PLACEHOLDERS if p not in allt]
    else:
        res['kept'] = [v for v in list(OWNER.values()) + list(OLT.values()) if v not in allt]
    return res, seen


def mutant_src(src, work, name, old, new):
    s = open(src).read()
    if s.count(old) != 1:
        raise RuntimeError('mutant %s: its needle is not in %s exactly once' % (name, src))
    p = os.path.join(work, name + '.c')
    open(p, 'w').write(s.replace(old, new))
    return p


# the file every MUTANTS needle is in (the --pon-watch source mutant_src copies): mutant_needles.py judges them there alone
NEEDLES_IN = {'MUTANTS': 'pon_watch.c'}
MUTANTS = [
    # (W1334 part G1b: re-aimed past the spelled / names passes that now follow the identity values' loop)
    ('m1_identity_mask_off', '\t\tpass_learned(&o, b->s, &cred_val[i]);\n\t\tpass_take(b, &o);\n\t}\n\t{   /* W1334 part G1b: the identity',
     '\t\tpass_end(&o, b->s, b->s);\n\t\tpass_take(b, &o);\n\t}\n\t{   /* W1334 part G1b: the identity', 'identity'),
    # (W1334 G1: re-aimed — cred_learn_kv reads in two passes, the credentials first, then a custom profile's values)
    ('m2_personal_not_learned', 'else if (personal_home(line, strlen(line), ph, sizeof ph))',
     'else if (0 && personal_home(line, strlen(line), ph, sizeof ph))', 'identity'),
    ('m4_learns_by_the_export_rule', 'PROFILE_FIELDS[i].report && !strcmp(PROFILE_FIELDS[i].report, "personal")',
     '!strcmp(PROFILE_FIELDS[i].pclass, "label")', 'makers'),
    ('m5_olt_learned_whatever_the_schema', 'if ((nolt_pers != -2 && !jx_is(t.s, &m[k], olt_pers[j])) ||',
     'if ((0 && !jx_is(t.s, &m[k], olt_pers[j])) ||', 'makers'),
    ('m6_trace_masks_olt_g_whole', '\t{ 131, "2-" },', '\t{ 131, "*" },', 'trace_makers'),
]


def main(argv):
    a = dict(pw=None, drops=None, work=None, mutants=False, v=False)
    args = argv[1:]
    while args:
        x = args.pop(0)
        if x == '--pon-watch' and args: a['pw'] = args.pop(0)
        elif x == '--drops' and args: a['drops'] = args.pop(0)
        elif x == '--work' and args: a['work'] = args.pop(0)
        elif x == '--mutants': a['mutants'] = True
        elif x == '-v': a['v'] = True
        else:
            print(__doc__.split('\n\n')[1], file=sys.stderr)
            return 3
    if not (a['pw'] and a['drops'] and a['work']):
        print(__doc__.split('\n\n')[1], file=sys.stderr)
        return 3
    cc = shutil.which('gcc') or shutil.which('cc')
    if not cc or not os.path.isfile(a['pw']) or not os.path.isfile(a['drops']) or not os.path.isfile(SCHEMA):
        print('report_ident_test: BROKEN PROBE: %s' % ('no host compiler' if not cc else 'an input is missing'))
        return 2
    drops = open(a['drops']).read()
    if 'target=other neighbour=A' not in drops or '"maker":"HWTC"' not in drops:
        print('report_ident_test: BROKEN PROBE: --drops is not the replayed drop record (no neighbour=A / own maker in it)')
        return 2
    work = a['work']
    os.makedirs(work, exist_ok=True)

    def build(src, out):
        rc, err = pw_hostbuild.build(src, out, extra=['-DPW_TEST_SEAM'], selftest=False, cc=cc, opt='-O1')
        if rc:
            raise RuntimeError('build failed (%s): %s' % (src, (err or '')[-400:]))

    def one(exe, tag, drops_text, verbose):
        """{mode: (res, seen)} for both modes"""
        out = {}
        for consent in (False, True):
            texts, log = run_report(exe, work, '%s_%d' % (tag, consent), consent, drops_text)
            out[consent] = verdict(texts, consent)
            if verbose and not out[consent][1]:
                print('   (%s consent=%d) logger said: %s' % (tag, consent, (log or '')[-400:]))
        return out

    try:
        exe = os.path.join(work, 'pw_seam')
        build(a['pw'], exe)
    except (RuntimeError, pw_hostbuild.Broken) as e:
        print('report_ident_test: BROKEN PROBE: %s' % e)
        return 2
    print('report_ident_test: %s' % a['pw'])
    res = one(exe, 'real', drops, True)
    bad = broken = 0
    for consent in (False, True):
        r, seen = res[consent]
        mode = 'consent' if consent else 'no consent'
        if not seen:
            print('  BROKEN %s: the run saw nothing (no control line, no drop record or no pack member)' % mode)
            broken += 1
            continue
        for k, what in (('neighbour', 'no other module\'s ONU-ID or serial byte in any member (TASKS #786)'),
                        ('neighbour_kept', 'the neighbour\'s pseudonym and maker code are there (D40)'),
                        ('makers', 'the three maker codes are there in clear: the serial\'s first four (INDEX.txt serial_vendor=), the '
                                   'vendor id sent, the OLT\'s (D40)'),
                        ('trace_makers', 'the OMCI trace shows the three maker-code attributes in clear: ONU-G 256/1, circuit pack '
                                         '6/5, OLT-G 131/1 (D40)'),
                        ('identity', 'no personal identity value (owner\'s or OLT\'s), and not the serial\'s rest, in any member, in clear '
                                     'or hex (TASKS #791)'),
                        ('placeholders', 'the personal identity values show as their placeholders'),
                        ('kept', 'the identity values are kept (the owner consented)')):
            if consent and k in ('identity', 'placeholders', 'makers') or not consent and k == 'kept':
                continue
            ok = not r[k]
            if k == 'kept' and r[k]:
                print('  BROKEN %s: the identity values are not in the report: the probe cannot see them %s' % (mode, r[k]))
                broken += 1
                continue
            print('  %-4s %s: %s' % ('ok' if ok else 'FAIL', mode, what))
            for h in r[k][: (20 if a['v'] else 4)]:
                print('         ' + str(h))
            bad += not ok
    if a['mutants'] and not broken:
        for name, old, new, want in MUTANTS:
            try:
                mexe = os.path.join(work, name)
                build(mutant_src(a['pw'], work, name, old, new), mexe)
            except (RuntimeError, pw_hostbuild.Broken) as e:
                print('report_ident_test: BROKEN PROBE: %s' % e)
                return 2
            mr = one(mexe, name, drops, False)[False]
            killed = mr[1] and bool(mr[0][want])
            print('  %-4s mutant %s: %s' % ('ok' if killed else 'FAIL', name, 'killed by the %s check' % want if killed else 'SURVIVED'))
            bad += not killed
        old_drops = drops.replace('"info":"target=other neighbour=A","maker":"ZTEG"', '"info":"assign=14 target=other","maker":"ZTEG"')
        if old_drops == drops:
            print('report_ident_test: BROKEN PROBE: the pre-r684 drop record could not be made from --drops')
            return 2
        mr = one(exe, 'm3_pre_r684_drops', old_drops, False)
        killed = all(bool(mr[c][0]['neighbour']) for c in (False, True))
        print('  %-4s mutant m3_pre_r684_drops: %s' % ('ok' if killed else 'FAIL', 'killed by the neighbour check (both modes)'
                                                       if killed else 'SURVIVED'))
        bad += not killed
    if broken:
        print('report_ident_test: BROKEN PROBE (%d run(s) saw nothing)' % broken)
        return 2
    print('report_ident_test: %s' % ('PASS' if not bad else 'FAIL (%d)' % bad))
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
