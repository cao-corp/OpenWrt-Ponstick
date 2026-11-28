#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""iphost_follow_xdiff.py - the IP host's MAC filter follows the host netdev's MAC on the REAL (instrumented) daemon
(OMCID-FIX(host mac follows the netdev), N5).

    iphost_follow_xdiff.py --ours build/mips/omcid_xdiff [--stock2 ROOT] [--cc CROSS_GCC] [--work DIR] [--keep] [-v]
    iphost_follow_xdiff.py --selftest          the step checks on planted driver records (no daemon)

WHY: the unit test (omcid_test_iphost.c t_iphost_follow) calls the follow and the event entry itself; this runs OUR omcid in
cli_xdiff's chroot (its own network namespace with a dummy netdev `host`, the image's ubusd, the fake driver of
tools/omcid_exec_diff) and drives what a unit does: the OLT's ME 45 + ME 47 TP type 4 creates (rmr frames), `ip link set host
address` (what netifd does to the netdev on a Save & Apply of network.host_dev.macaddr) and netifd's ubus event
network.interface {ifup, host} - the daemon's own listener (omcid_sys_ubus.c on_event -> omcid_ifevent_follow) runs the follow.
Script: src/omcid/test/fixtures/cli/script_iphost_follow.txt. The fake driver answers the MAC filter requests from per-index
fixtures (FIXTURES below, 7.5.1's reply shapes: an ADD keeps a list that exists, @0x33c84-0x33ca4; a DELETE of the list's head
answers the next row's index, @0x3ae38-0x3ae50).

CHECKS (per labelled step: the driver calls the step and its unlabelled followers made, and the syslog lines they added):
  create            the port's create adds the netdev's MAC (the dummy's) to a new list, then broadcast
  follow            host's ifup after `ip link set host address`: ADD {list, new} then DELETE {list, old}, then the bridge-port
                    rows re-written (the delete moved the list: re-pointed) - and ONE syslog line "now admits"
  same              host's ifup with the MAC unchanged: no MAC filter call, no line
  refused           `ip link set host address 01:00:5e:...` is refused by the kernel (a multicast address), host's ifup: no
                    MAC filter call - the filter never moves to a MAC the netdev does not carry
  other ifup        another interface's ifup after a new MAC: no MAC filter call; host's ifup then follows on the moved list
  unread            the host netdev deleted (SIOCGIFHWADDR fails), host's ifup: no MAC filter call - never a change to the zeroed
                    MAC the failed read leaves - and ONE syslog line "keeps its MAC address"; the netdev back with the MAC the
                    list holds, host's ifup: no change
  reset             a MIB reset (every ME's shutdown, a re-registration's teardown) deletes the MAC the list HOLDS
  again             the OLT's port again: it joins with the held (= the netdev's) MAC
EXIT: 0 every check passed · 1 a check failed · 2 BROKEN PROBE (no daemon loop, no driver record of the create, a step that
never ran) · 3 usage.
LIMITATIONS: the driver is the harness's model (fixtures, not 7.5.1's tables): the list ids are the fixtures'; whether the GPE
then admits the frames is not this tool's axis. netifd itself does not run: the ifup event is published as netifd's own
`ubus send` would; that netifd sends it AFTER putting a changed MAC on the netdev is read from its source (omcid_cli.h).
"""
import argparse, os, re, shutil, struct, sys, tempfile, types

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import cli_xdiff as cx  # noqa: E402
ox = cx.ox

SCRIPT = os.path.join(HERE, 'fixtures', 'cli', 'script_iphost_follow.txt')
ADD, DEL, TSET = 0xc00a0540, 0xc00a0541, 0x80540500
OLD = 'ac9a96000200'                   # the harness's dummy `host` (omcid_exec_diff.session's links)
NEW1, NEW2, BC = '02aabbccdd0b', '02aabbccdd0c', 'ffffffffffff'


def w2(a, b):
    return struct.pack('>II', a & 0xffffffff, b & 0xffffffff) + b'\0\0'


# per (request, list in): the reply (word 0 = the list, word 1 = the row)
FIXTURES = {(ADD, 0xffffffff): w2(5, 5),    # a new list: 5 (the host MAC at row 5)
            (ADD, 5): w2(5, 7), (ADD, 7): w2(7, 9),
            (DEL, 5): w2(7, 5),             # the head (row 5, the first host MAC) deleted: row 7 heads the list
            (DEL, 7): w2(7, 9)}             # a row that did not head it: the list stays 7

LINE_OK = re.compile(r"\[omcid\] The IP host's MAC filter now admits the host interface's new MAC address\.")
LINE_BAD = re.compile(r"\[omcid\] The IP host's MAC filter did not follow")
LINE_KEEP = re.compile(r"\[omcid\] The IP host's MAC filter keeps its MAC address: the host interface's MAC address could not "
                       r"be read\.")
REC = re.compile(r'\breq=0x([0-9a-f]+) size=\d+ len=\d+(?: in=([0-9a-f]*))?')


def calls(io):
    """the driver records -> [(req, list, mac hex)] for the MAC filter requests, ('set',) for a table write"""
    out = []
    for l in io:
        m = REC.search(l)
        if not m:
            continue
        req = int(m.group(1), 16)
        b = m.group(2) or ''
        if req in (ADD, DEL) and len(b) >= 20:
            out.append(('add' if req == ADD else 'del', int(b[:8], 16), b[8:20]))
        elif req == TSET:
            out.append(('set',))
    return out


def groups(steps):
    """the labelled groups: label -> {'io': [...], 'replies': [...]} (a label's step + its unlabelled followers)"""
    g, cur = {}, None
    for s in steps:
        if s.get('kind') == 'startup':
            continue
        if s.get('label'):
            cur = s['label']
            g[cur] = {'io': [], 'replies': []}
        if cur is None:
            continue
        g[cur]['io'] += s.get('io') or []
        g[cur]['replies'].append(s.get('reply') or b'')
    return g


def check(g, syslog_by_label):
    """[(ok, name)] over the groups"""
    r = []
    mf = lambda k: [c for c in calls(g[k]['io']) if c[0] in ('add', 'del')]
    c = mf('create the IP-host port (ME 47 0x0201, TP type 4)')
    r.append((c[:2] == [('add', 0xffffffff, OLD), ('add', 5, BC)],
              'create: ADD {-1, the netdev\'s MAC}, ADD {5, broadcast} (got %s)' % c))
    rep = g['netifd puts a new MAC on host']['replies']
    r.append((rep[:1] == [b'(rc 0)'], 'netns: `ip link set host address` ran in the daemon\'s namespace (got %r)' % rep[:1]))
    k = 'host up after the new MAC'
    c = calls(g[k]['io'])
    r.append((c[:2] == [('add', 5, NEW1), ('del', 5, OLD)] and ('set',) in c[2:],
              'follow: ADD {5, new} then DELETE {5, old}, then the moved list (7) re-pointed on the port (got %s)' % c))
    r.append((syslog_by_label.get(k, 0) == 1, 'follow: one "now admits" line (got %d)' % syslog_by_label.get(k, 0)))
    k = 'host up again, the same MAC'
    r.append((mf(k) == [] and syslog_by_label.get(k, 0) == 0, 'same: no MAC filter call, no line (got %s)' % mf(k)))
    rep = g['a multicast MAC refused by the kernel']['replies']
    r.append((bool(rep) and re.match(rb'\(rc [1-9][0-9]*\)$', rep[0]) is not None,
              'refused: the kernel refuses the multicast MAC (got %r)' % rep[:1]))
    k = 'host up after the refused MAC'
    r.append((mf(k) == [] and syslog_by_label.get(k, 0) == 0, 'refused: no MAC filter call, no line (got %s)' % mf(k)))
    k = 'another interface up after a new MAC'
    r.append((mf(k) == [], 'other ifup: no MAC filter call (got %s)' % mf(k)))
    k = 'host up after the second new MAC'
    r.append((mf(k) == [('add', 7, NEW2), ('del', 7, NEW1)] and syslog_by_label.get(k, 0) == 1,
              'follow 2: ADD {7, new}, DELETE {7, old} on the list the first delete moved, one line (got %s)' % mf(k)))
    rep = g['the host netdev gone (its MAC cannot be read)']['replies']
    r.append((rep[:1] == [b'(rc 0)'], 'unread: `ip link del host` ran in the daemon\'s namespace (got %r)' % rep[:1]))
    k = 'host up with no host netdev'
    r.append((mf(k) == [] and syslog_by_label.get(k, 0) == 0 and syslog_by_label.get('keep:' + k, 0) == 1,
              'unread: no MAC filter call (never a change to 00:00:00:00:00:00), one "keeps its MAC" line (got %s, %d line)'
              % (mf(k), syslog_by_label.get('keep:' + k, 0))))
    rep = g['the host netdev back with the MAC the list holds']['replies']
    r.append((rep[:2] == [b'(rc 0)', b'(rc 0)'], 'unread: the netdev made again in the daemon\'s namespace (got %r)' % rep[:2]))
    k = 'host up with the netdev back'
    r.append((mf(k) == [] and syslog_by_label.get(k, 0) == 0,
              'unread: the list still holds the netdev\'s MAC -> no MAC filter call, no line (got %s)' % mf(k)))
    nkeep = sum(1 for l in syslog_by_label.get('_all', []) if LINE_KEEP.search(l))
    r.append((nkeep == syslog_by_label.get('keep:host up with no host netdev', 0),
              'no "keeps its MAC" line at any other step (got %d in all)' % nkeep))
    k = 'MIB reset (every ME\'s shutdown, as a re-registration\'s teardown)'
    r.append((mf(k)[:2] == [('del', 7, NEW2), ('del', 7, BC)],
              'reset: DELETE {7, the MAC the list holds}, DELETE {7, broadcast} (got %s)' % mf(k)))
    k = 'the IP-host port again'
    r.append((mf(k)[:1] == [('add', 7, NEW2)] and not [x for x in mf(k) if x[0] == 'del'],
              'again: the port joins with the held (= the netdev\'s) MAC, nothing deleted (got %s)' % mf(k)))
    bad = any(LINE_BAD.search(l) for l in syslog_by_label.get('_all', []))
    r.append((not bad, 'no "did not follow" line'))
    return r


def syslog_lines(path):
    try:
        return open(path, 'rb').read().decode('latin-1').splitlines()
    except OSError:
        return []


def selftest():
    """the checks on planted records: the right stream passes, each broken one fails its check"""
    def rec(req, lst, mac):
        return '1 onu req=0x%x size=10 len=10 in=%08x%s0000' % (req, lst & 0xffffffff, mac)
    good = {
        'create the IP-host port (ME 47 0x0201, TP type 4)': [rec(ADD, 0xffffffff, OLD), rec(ADD, 5, BC)],
        'host up after the new MAC': [rec(ADD, 5, NEW1), rec(DEL, 5, OLD), '2 onu req=0x80540500 size=84 len=84 in=00'],
        'host up again, the same MAC': [],
        'a multicast MAC refused by the kernel': [],
        'host up after the refused MAC': [],
        'another interface up after a new MAC': [],
        'host up after the second new MAC': [rec(ADD, 7, NEW2), rec(DEL, 7, NEW1)],
        'the host netdev gone (its MAC cannot be read)': [],
        'host up with no host netdev': [],
        'the host netdev back with the MAC the list holds': [],
        'host up with the netdev back': [],
        'MIB reset (every ME\'s shutdown, as a re-registration\'s teardown)': [rec(DEL, 7, NEW2), rec(DEL, 7, BC)],
        'the IP-host port again': [rec(ADD, 7, NEW2), rec(ADD, 7, BC)],
    }
    lines = {'host up after the new MAC': 1, 'host up after the second new MAC': 1, 'keep:host up with no host netdev': 1,
             '_all': ["omcid: [omcid] The IP host's MAC filter keeps its MAC address: the host interface's MAC address could not "
                      "be read. It is read again when the host interface next comes up."]}

    good['netifd puts a new MAC on host'] = []
    reps = {'a multicast MAC refused by the kernel': b'(rc 2)', 'netifd puts a new MAC on host': b'(rc 0)',
            'the host netdev gone (its MAC cannot be read)': b'(rc 0)',
            'the host netdev back with the MAC the list holds': [b'(rc 0)', b'(rc 0)']}

    def mk(io, rp=None):
        rp = rp or reps
        return {k: {'io': v, 'replies': (lambda x: x if isinstance(x, list) else [x])(rp.get(k, b''))}
                for k, v in io.items()}
    fails = [n for ok, n in check(mk(good), lines) if not ok]
    if fails:
        print('selftest: the right stream fails: %s' % fails)
        return 1
    for k in reps:      # a @netns step that never ran in the daemon's namespace (cli_xdiff's "(no daemon pid)", N5)
        if all(ok for ok, _ in check(mk(good, dict(reps, **{k: b'(no daemon pid)'})), lines)):
            print('selftest: "%s" answered "(no daemon pid)" passes every check' % k)
            return 1
    mutants = [('follow never', 'host up after the new MAC', []),
               ('old MAC kept', 'host up after the new MAC', [rec(ADD, 5, NEW1)]),
               ('moved list not re-pointed', 'host up after the new MAC', [rec(ADD, 5, NEW1), rec(DEL, 5, OLD)]),
               ('follow on the refused MAC', 'host up after the refused MAC', [rec(ADD, 7, '01005e000001')]),
               ('the unread MAC taken as zero', 'host up with no host netdev', [rec(ADD, 7, '000000000000'), rec(DEL, 7, NEW2)]),
               ('remove of the configuration\'s MAC', 'MIB reset (every ME\'s shutdown, as a re-registration\'s teardown)',
                [rec(DEL, 7, OLD), rec(DEL, 7, BC)])]
    for name, k, io in mutants:
        bad = dict(good)
        bad[k] = io
        if all(ok for ok, _ in check(mk(bad), lines)):
            print('selftest: mutant "%s" passes every check' % name)
            return 1
    if all(ok for ok, _ in check(mk(good), {})):
        print('selftest: no syslog line passes every check')
        return 1
    if all(ok for ok, _ in check(mk(good), {k: v for k, v in lines.items() if not k.startswith('keep:')})):
        print('selftest: no "keeps its MAC" line passes every check')
        return 1
    print('selftest: the right stream passes; %d mutants and each missing line fail' % len(mutants))
    return 0


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    ap.add_argument('--ours', default='')
    ap.add_argument('--stock2', default=os.path.join(cx.ROOT_REPO, 'unpacked/stock2/rootfs'),
                    help='stock2 rootfs (the chroot\'s base)')
    ap.add_argument('--cc', default=os.path.join(cx.ROOT_REPO, 'openwrt-build/openwrt/staging_dir/'
                                                 'toolchain-mips_24kc_gcc-15.3.0_musl/bin/mips-openwrt-linux-gcc'))
    ap.add_argument('--work', default='')
    ap.add_argument('--keep', action='store_true')
    ap.add_argument('--selftest', action='store_true')
    ap.add_argument('-v', action='store_true')
    x = ap.parse_args()
    if x.selftest:
        return selftest()
    if not x.ours:
        ap.error('--ours is required')
    ox.check_ours_elf(x.ours)
    a = types.SimpleNamespace(stock2=x.stock2, debug_level=3, mib=ox.DEFAULT_MIB,
                              lct=True, ours_argv='stock2', strace=False, start_timeout=120.0, frame_timeout=20.0,
                              noreply_wait=3.0, max_silent=3, settle=cx.SENT, quiet=4.0, omcc=160, ext_vlan_state=False)
    work = os.path.realpath(x.work) if x.work else tempfile.mkdtemp(prefix='iphf.', dir=os.environ.get('TMPDIR', '/tmp'))
    os.makedirs(work, exist_ok=True)
    ox.IOR_FIXTURES = {**ox.IOR_FIXTURES, **FIXTURES}
    build = ox.Build(x.cc, os.path.join(work, 'build'))
    steps = cx.parse_script(SCRIPT)
    # the syslog lines each step added: the sink file read before and after every step (run_side's own loop records io)
    slog = os.path.join(work, 'ours.syslog')
    marks = []
    real_ts = cx.ubus_send_event

    def tagged(sock, ev, data):
        marks.append(len(syslog_lines(slog)))
        return real_ts(sock, ev, data)
    cx.ubus_send_event = tagged
    try:
        res = cx.run_side(a, build, work, steps, x.ours)
    finally:
        cx.ubus_send_event = real_ts
    g = groups(res['steps'])
    if 'create the IP-host port (ME 47 0x0201, TP type 4)' not in g or not calls(g['create the IP-host port (ME 47 0x0201, '
                                                                                 'TP type 4)']['io']):
        cx.broken('no driver record of the IP-host port\'s create (did the daemon take the rmr frames?)')
    # syslog per group: the lines added between one ubus publish and the next (each group publishes at most one host ifup)
    all_lines = syslog_lines(slog)
    ends = marks[1:] + [len(all_lines)]
    by = {'_all': all_lines}
    ub = [s for s in res['steps'] if s.get('kind') == 'ubus']
    lab = None
    labels_of_ubus = []
    for s in res['steps']:
        if s.get('kind') == 'startup':
            continue
        if s.get('label'):
            lab = s['label']
        if s.get('kind') == 'ubus':
            labels_of_ubus.append(lab)
    if len(labels_of_ubus) != len(marks) or len(ub) != len(marks):
        cx.broken('%d ubus steps, %d publishes recorded' % (len(ub), len(marks)))
    for lb, s0, s1 in zip(labels_of_ubus, marks, ends):
        by[lb] = by.get(lb, 0) + sum(1 for l in all_lines[s0:s1] if LINE_OK.search(l))
        by['keep:' + lb] = by.get('keep:' + lb, 0) + sum(1 for l in all_lines[s0:s1] if LINE_KEEP.search(l))
    res_checks = check(g, by)
    for ok, name in res_checks:
        print('%s %s' % ('ok  ' if ok else 'FAIL', name))
    if x.v:
        for k, v in g.items():
            print('  [%s] %s' % (k, calls(v['io'])))
    nf = sum(1 for ok, _ in res_checks if not ok)
    print('iphost_follow_xdiff: %d checks, %d failed' % (len(res_checks), nf))
    if not x.keep and not x.work:
        shutil.rmtree(work, ignore_errors=True)
    return 1 if nf else 0


if __name__ == '__main__':
    sys.exit(main())
