#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""mib_test.py — the MIB viewer's producer (src/mib/mib.uc + omci_mib.uc, TASKS #520) on the TARGET's ucode.

    mib_test.py --root <OpenWrt root-lantiq> --omng-bin <build/mips/omng> --scratch DIR
                [--mutants | --mutants-only] [--icount] [--only A,B] [-v]

RUNS the image's own /usr/bin/ucode (qemu-mips on 34Kf) in THE image box (tools/image_box.py, W929): mib.uc + me751.json
at /usr/share/omci-ng/assist/, omci_mib at /usr/bin/omci_mib; omcid's
ubus API (mib.state + mib.dump, the producer's ONE source since #658 W910) played on the image's ubusd by tools/fake_omcid_ubus.uc
(tools/ubus_box.py) with fake_mib.py's dump of the scenario; THE ORACLE (W910): the REAL static omci_pipe talking to a host-side
scripted omcid (fake_mib.py beside this file: the real 7.5.1 TEXT format, proven byte for byte on the stock2 captures by
the deleted model_test.py) read by the text parser the model had until W910 (pipe_oracle.uc beside this file, not installed); a scripted omci_trace that prints the scenario's recording TEXT (the format the
real CLI prints — the r599 testers' lines are used verbatim), and a sandbox root (--root /sbx: /proc/<pid>/cmdline of an omcid
and its omcid.json naming the scenario's template, /var/run/omci-ng/ngd.json, the cache and the lock).

CHECKS
  sources     me751.json == gen_me_table.py's output; scenarios/*.json == gen_mib_scenarios.py's output; (W860)
              gen_me_table.py --selftest: a name at omcid's 25-character width that attr_names.json does not account for is
              refused, and so is each other bad row (every refusal on its own mutant)
  secret set  (W813; D38, W815) THE per-attribute CREDENTIAL rule — the tier stripped from the logger's export even with
              consent — is omio.h omio_secret_attr (omci_trace --mask applies it); mib.uc SECRET_ALL / SECRET_ATTRS and
              pon_watch.c cred_attr (cut from its source and COMPILED) must mark exactly its set over every class 0-65535 x
              attribute 1-16 (the logger's extended form too; mib.uc may omit the attributes past a walked class's known ones);
              tester_report.py cred_attr (the repo's own scrub before a commit, D12) at LEAST its set. D38's own properties:
              the GPON serial (256/3, 6/3), the LOID pair (256/10-11, 65530/2-3) in it; the IP host MEs (134, 347) and the large
              string (157) — personal — not. omci_cred.h compiled through src/mib/test/secret_set.c with the host cc (none:
              BROKEN). Its own mutants (SECRET_SET_MUTANTS: one hole per copy, omio.h's included) run with every plain run
  template    on the CAPTURED stock2 MIB with stock2's own template: the attributes whose template value differs from omcid's
              live value are EXACTLY the runtime ones (DATA, listed in TEMPLATE_RUNTIME: identity omcid.sh writes, serials,
              the ANI-G live levels, the queue sizes omcid derives, ONU2-G uptime) — the template reader converts every other
              value of 111 MEs to the very bytes omcid holds
  recording   the recorder's own golden text (src/trace/test/golden/trace3.txt, every marker it prints): the reset, the
              refusals, the [secret] lines, the changed answer
  scenarios   per scenario: complete, every ME present, omcid asked mib.state + ONE mib.dump and its pipe nothing, origins, links (dangling
              ones), refusals, hidden, data classes, secrets, history — the expectations below (EXPECT); (W860) every
              attribute omcid cut at its 25-character name field carries its full name `g988` (me751.json g988_attrs), no
              other one does
  stored      (W1101, TASKS #699) scenario `stored`: a pointer (and a same-id owner) naming an instance the running omcid STORED
              (persona.json persona.accepted[]: a create / set of this set-up) reads `exists` 2 and mib.stored lists it; a probed
              one, one stored before the newest MIB reset, another omcid's persona.json, the two documents of an omcid that is
              not running and no document stay dangling (0)
  share/list  the secrets scenario's canaries (text and hex) are in the full document (nothing blanked) and in NEITHER the
              sharing copy nor the list; every personal / secret attribute of the sharing copy is masked
  cache       a second run reuses mib.json (cached, ONE mib.state); a moved MIB state rebuilds
              (a recipe run moves the state itself: its creates); --force rebuilds; --key rc 0 / 1; mib.json.key written
  lock        a live build's lock -> rc 4 and nothing written; a stale lock (its pid gone) is taken over
  coverage    the recording without the MIB reset, its ring wrapped -> the MEs it cannot place are `unknown`, not `onu`
  gate        RETIRED (TASKS #632 step 3, W830): omci_pipe's W760 MIB-quiet gate is gone, so the pipe path never settles; the
              settling omci_mib keeps is the API's (mib.state quiet_ms: `api cache`)
  broken      no ubusd -> rc 2, complete=false, api.state; an unknown argument -> rc 3
  stream      (TASKS #636, W822) the producer's TEXT path (produce(); share / text / list of a text, one ME at a time) ==
              the OBJECT path on two scenarios; a non-document is refused (null)
  mem rule    (TASKS #636, W822) omci_mib / omci_assist run the ONE mem_admit.uc (#658 W910: no copy of their
              own); run: the heavy lock is waited for, a low MemAvailable is waited for (then the build runs anyway;
              a background run — OMNG_MEM_BACKGROUND=1, the logger's — does not: exit 6)
  api twin    (#658 W910: the ORACLE ROUTE) every scenario ALSO as omcid's TEXT through the real omci_pipe, read by
              pipe_oracle.uc into a dump, served on the same ubusd: mib.json equal to the scenario run's (fake_mib.py's own dump)
              but the clocks (API_DECLARED)
  api cache   the API key: a hit = ONE mib.state; a moved seq / gen rebuilds; quiet_ms < 15 s =
              exit 5 + the previous document, no dump; busy asked again; a paging the MIB moves under restarted (== the one-page
              document), one that never settles = api.changed
  api absent  an omcid without mib.state, no object omcid, a mib.state that times out -> rc 2, an error, omcid's pipe never
              asked (D1, W910: no pipe fallback)
  layout stated (r684 part MB2) mib.uc judges a print by the layout omcid's dump STATES (class `layout` / `added`), never by
              ONU2-G attribute 2: ME 336 in its 12-attribute layout (me751.json "a4") stated at 0xA0, a class of the identity's
              own and ME 7's appended attributes are no error; a real mismatch on omcid's own row is still layout.table; the
              control: the same prints with nothing stated raise every one
  shown props (W1342, TASKS #782) omcid prints readable / writable / set by create / not supported (R W S N) as THE accessor
              (omcid_attr_shown) shows them to the OLT under the identity in force: mib.uc SHOWN_PROPS == the letters
              omcid_cli.c attr_info takes from it (read from its mask; the probe proven on a copy with one bit fewer); a print
              whose R / W / S / N differ from omcid's table (ONU-G 4 and traffic scheduler 3 writable — an r684 report's —, the
              circuit pack's S and W, a GEM port network CTP's N) raises no layout.table, carries no `hdr`, and its class row
              shows the printed letters; the control: each other letter (A O U P E Y) toggled still raises layout.table on
              exactly its attribute
  d12 table   (TASKS #523) mib.uc DIAG + its secret rule == pon_watch.c ME_STRUCT + cred_attr == tester_report.py's copy, per
              (class, attribute 1-16) over every class any of them lists: ONE no-consent table for the MIB, the logger's OMCI
              recording and the report scrubber (the one documented exception: pon_watch's ONU-G 14+ credential rule)
  schema      (TASKS #523) every scenario's document, its sharing copy and its list conform to status_schema_v1.json (tool mib;
              status_check.validate_doc): a key the schema does not know fails here, because every stripper DROPS it
  status-json (--status-json DIR, TASKS #523) the secrets scenario's document -> DIR/mib/mib.json + mib.canaries (its canaries
              that sit in SECRET values only) for `make test-status-json` and the strip tests
  mutants     (--mutants) every mutant of MUTANTS must make a named check fail
  fixtures    (--fixtures) writes test/fixtures/<scenario>.json, each scenario's real document, for the page's checks/renders
  peak        (--peak, TASKS #636) the producer's peak memory on the biggest tester MIB (225 MEs + its recording), every mode,
              through the API: guest anonymous memory under qemu (tools/guest_peak.py) <= PEAK_MAX_KB (4.5 MiB)
  icount      (--icount) the producer's own CPU cost per scenario (qemu instruction count: build() on
              omcid's API model in the same process, minus a baseline that loads the module)
rc 0 PASS · 1 a check failed (with --mutants: a mutant survived) · 2 BROKEN PROBE (no ucode / qemu / omci_pipe, or the image
box cannot be set up: image_box.precheck).
"""
import argparse, glob, hashlib, json, os, re, shutil, signal, subprocess, sys, tempfile, time

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.dirname(HERE)
NG = os.path.abspath(os.path.join(SRC, '..', '..'))
# TASKS #672 (W974): the service model (src/model/model.uc) is deleted; the test assets this file shared with it (fake_mib.py,
# fifo_pipe.sh, pipe_oracle.uc, the real_stock2 captures) moved here, beside it — MODEL_T keeps its name for them. omcid's own
# descriptor tables (omcid751_me.json, omcid819_later.json: omcid's generators read them too) stay in src/model/test (DESC_T)
MODEL_T = HERE
DESC_T = os.path.join(NG, 'src', 'omcid', 'me_desc')
SCN = os.path.join(HERE, 'scenarios')
FIXOUT = os.path.join(HERE, 'fixtures')
FIX = os.path.join(MODEL_T, 'fixtures', 'real_stock2')
TOP = os.path.abspath(os.path.join(NG, '..'))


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
# the logger's source: the make variable PON_WATCH_C when given (src/mib/tool.mk passes it: a worktree's inner tree), else BIG's
PON_WATCH_C = os.environ.get('PON_WATCH_C') or os.path.join(BIG, 'openwrt-build/openwrt/package/gpon/gpon-pon-watch/src/pon_watch.c')
TESTER_REPORT = os.path.join(TOP, 'port_scoping/scripts/tester_report.py')
MIBS = os.path.join(BIG, 'openwrt-build/openwrt/package/gpon/gpon-stack-config/files/etc/mibs')
STOCK2_MIBS = os.path.join(BIG, 'unpacked/stock2/rootfs/etc/mibs')
sys.path.insert(0, MODEL_T)
sys.path.insert(0, os.path.join(NG, 'tools'))
import fake_mib  # noqa: E402
import test_slots  # noqa: E402
import ucode_bc  # noqa: E402  (W657: OMNG_UCODE_BYTECODE=1 runs the box's programs as bytecode)
import image_box  # noqa: E402  (W929: THE image box)
from image_box import ImageBox, pdeathsig  # noqa: E402
# the box's environment, exactly and in this order (busybox env -i)
BOX_ENV = {'PATH': '/usr/sbin:/usr/bin:/sbin:/bin', 'QEMU_CPU': '34Kf'}

OMCID_PID = 4242

# DATA: the attributes of the captured stock2 MIB whose live value differs from stock2's own template
# (data_1g_8q_us1280_ds512.ini) — each a value omcid or omcid.sh sets at runtime, not a template-reader error:
#   6.3/6.5 circuit pack serial / vendor id (from the unit), 11.2/.6/.7 PPTP sensed type / oper state / config ind (the link),
#   158.2 remote debug reply (omcid clears it), 256.1/.3 ONU-G vendor id (omcid.sh's UCI identity) / serial, 257.1 / .10
#   equipment id / SysUpTime, 263.10/.13/.14 ANI-G optical levels and response time, 277.2/.3 queue sizes (omcid derives them
#   from the drop thresholds — the template's own comment says so)
TEMPLATE_RUNTIME = {'6': ['3', '5'], '11': ['2', '6', '7'], '158': ['2'], '256': ['1', '3'], '257': ['1', '10'],
                    '263': ['10', '13', '14'], '277': ['2', '3']}

# per scenario: origins of named MEs, links ("c/i:attr>c/i": exists), refusals, hidden, attribute classes, history
EXPECT = {
    # 83 0x0101 (PPTP LCT UNI) is omcid's own: no template line names it (omcid creates it for `-l`, omcid.sh's $lct)
    # (the capture's md lists 65530/0 but its meg is not captured: one dump cannot hold an ME it cannot read — 111 MEs)
    'real_stock2': {'me_count': 111, 'errors': [], 'counts': {'template': 110, 'onu': 1},
                    'origin': {'11/257': 'template', '83/257': 'onu'},
                    'links': {'277/32768:6>262/32768': True, '277/128:6>11/257': True, '278/65281:1>262/32769': True,
                              '264/257:0>11/257': True},
                    'upload': {'11/257': True},
                    # (the dump's alarm bitmaps reach the document: a circuit pack's, all clear — #658 W910, was the twin's)
                    'alarms': {'6/384': '00' * 28, '5/384': '00' * 28}},
    'r599_daniil_veip': {'me_count': 150, 'origin': {'47/22785': 'olt', '171/22785': 'olt', '268/1': 'olt', '84/6145': 'olt',
                         '11/257': 'template', '329/257': 'template', '48/22785': 'onu', '46/1': 'onu', '262/32769': 'template'},
                         'links': {'47/22785:4>329/257': True, '171/22785:7>329/257': True, '84/6145:0>47/6145': True,
                                   '268/1:2>262/32769': True, '268/1:4>277/32782': True, '266/1:3>130/1': True, '130/1:2>266/1': True,
                                   '47/6145:4>130/1': True, '47/10272:4>266/32': True, '47/12319:4>281/31': True},
                         'refused': [('Create', 84, 0x0101, 3, False), ('Set', 256, 0, 9, True)],
                         'upload': {'11/257': False, '329/257': True},
                         'history': {'171/22785': ['Set', 'Set', 'Create']}},
    'r599_daniil_pptp': {'me_count': 154, 'origin': {'47/2305': 'olt', '171/2305': 'olt', '11/257': 'template', '24/257': 'olt'},
                         'links': {'47/2305:4>11/257': True, '171/2305:7>11/257': True},
                         'refused': [('Set', 256, 0, 9, True)], 'upload': {'11/257': True}},
    'r599_wacke_veip': {'me_count': 136, 'origin': {'47/65534': 'onu', '171/257': 'ours', '47/257': 'olt', '47/511': 'olt',
                        '84/257': 'olt', '268/261': 'olt', '329/257': 'template', '48/65534': 'onu'},
                        'links': {'47/65534:4>329/257': True, '47/257:4>11/257': True, '171/257:7>329/257': True,
                                  '47/511:4>266/261': True, '84/257:0>47/257': True},
                        'refused': [('Set', 11, 1, 5, False), ('Set', 11, 4, 5, False), ('Get', 11, 2, 5, False),
                                    ('Test', 247, 1, 5, False), ('Get', 247, 0, 5, False)],
                        'upload': {'11/257': False}},
    'dangling': {'origin': {'47/4354': 'olt', '268/3': 'olt'},
                 'links': {'47/4354:4>266/153': False, '268/3:2>262/32777': False, '171/1:7>47/30583': False,
                           '84/17476:0>47/17476': False, '47/4355:4>266/3': True}},
    # W1101: the same line, two of those targets stored by omcid (exists 2: not dangling; check_stored holds the values)
    'stored': {'origin': {'47/4354': 'olt', '268/3': 'olt'},
               'links': {'47/4354:4>266/153': True, '268/3:2>262/32777': False, '171/1:7>47/30583': False,
                         '84/17476:0>47/17476': True, '47/4355:4>266/3': True}},
    # W986: ME 171 0xF010 is the Service Map's LOCAL instance (the module's: ours, hidden); ME 171 0x0101, which the map's overlay
    # also names (a row entry, not a LOCAL one), stays as the recording and the template say
    'tables': {'origin': {'309/1': 'olt', '47/257': 'olt', '171/61456': 'ours'}, 'upload': {'171/61456': False},
               'origin_why': {'171/61456': 'made by the module, never sent to the OLT (R6)'},
               'not_origin': {'171/257': 'ours'},
               'rows': {'309/1:7': 3, '171/257:6': 5, '49/257:1': 1},
               'refused': [('Create', 47, 0x0101, 7, True)], 'history': {'11/257': ['Attribute value change']},
               'links': {'310/257:0>47/257': True, '310/257:2>309/1': True}},
    'secrets': {'secret': ['256/0:3', '6/384:3', '6/65281:3', '65530/0:2', '65530/0:3', '148/1:2', '148/1:3'],
                'not_secret': ['256/0:1', '256/0:4', '131/0:2', '6/384:4', '6/384:5', '6/65281:9', '157/1:2', '134/0:4',
                               '134/0:15'],   # D38 (W815): the IP host and the large string are personal, not credentials
                # D40 (user 2026-11-17): the maker codes ONU-G 256/1, circuit pack 6/5, OLT-G 131/1 diagnostic
                'classes': {'256/0:1': 'diagnostic', '131/0:1': 'diagnostic', '6/384:5': 'diagnostic', '6/384:4': 'personal',
                            '256/0:2': 'personal', '256/0:4': 'diagnostic', '131/0:2': 'personal', '262/32768:1': 'diagnostic',
                            '7/0:1': 'personal', '7/0:2': 'diagnostic', '134/0:2': 'personal', '134/0:4': 'personal',
                            '157/1:2': 'personal', '263/32769:3': 'diagnostic'}},
}


# ---------------------------------------------------------------------------------------------------------- the box
class MibFake(fake_mib.Mib):
    """fake_mib's MIB + per-INSTANCE "Upload = no" (a template line starting with "?": INFERENCE — stock2's omcid prints the
    flag per instance in this header line; the capture has only class-level hidden MEs)"""
    def __init__(self, spec, desc):
        super().__init__(spec, desc)
        self.hidden = {(c, i) for c, i in spec.get('hidden', [])}

    def meg(self, c, i):
        out = super().meg(c, i)
        if (c, i) in self.hidden:
            out = out.replace('\nUpload      = yes\n', '\nUpload      = no\n', 1)
        return out


SERVE_PY = r"""
import json, sys
sys.path.insert(0, %r); sys.path.insert(0, %r)
import fake_mib, mib_test
a = fake_mib.argparse.Namespace(dir=sys.argv[1], log=sys.argv[2])
spec = json.load(open(sys.argv[3]))
desc = json.load(open(%r))
mib = fake_mib.Replay(spec['replay_dir']) if spec.get('replay_dir') else mib_test.MibFake(spec, desc)
fake_mib.serve(a, mib, spec.get('hang_after'), None, spec.get('mib_reset_after'))
"""


def template_path(sc):
    t = sc['template']
    return os.path.join(STOCK2_MIBS, t[7:]) if t.startswith('stock2:') else os.path.join(MIBS, t)


class Box:
    def __init__(self, a, name, mib_src=None):
        self.a = a
        if mib_src is None: mib_src = getattr(a, 'mutant_src', None)      # a mutant run (MA) rides its source along
        if getattr(a, 'tag', None) and not name.endswith(a.tag): name += '_' + a.tag
        self.root = os.path.join(a.scratch, 'box_' + name)
        if os.path.isdir(self.root):
            subprocess.run(['chmod', '-R', 'u+w', self.root]); shutil.rmtree(self.root)
        for d in ('lib', 'bin', 'sbin', 'usr/lib', 'usr/bin', 'usr/share/omci-ng/assist', 'usr/sbin', 'usr/libexec/omci-ng', 'tmp/pipe', 'dev', 'proc',
                  'etc', 'sbx/proc/%d' % OMCID_PID, 'sbx/var/run/omci-ng', 'sbx/etc/mibs'):
            os.makedirs(os.path.join(self.root, d), exist_ok=True)
        open(self.p('dev/null'), 'w').close()
        shutil.copy(os.path.join(a.root, 'usr/bin/ucode'), self.p('usr/bin/ucode'))
        for x in ('timeout', 'readlink'):                       # busybox applets the image keeps in /usr/bin
            os.symlink('../../bin/busybox', self.p('usr/bin/' + x))
        lib = 'usr/share/omci-ng/assist/'
        for f in ('kb.uc', 'kb.json'):                 # E4 (W676): the knowledge base, as the image installs it
            shutil.copy(os.path.join(NG, 'src', 'kb', f), self.p(lib + f))
        open(self.p(lib + 'mib.uc'), 'w').write(mib_src if mib_src is not None else open(os.path.join(SRC, 'mib.uc')).read())
        shutil.copy(os.path.join(SRC, 'me751.json'), self.p(lib + 'me751.json'))
        shutil.copy(MEM_ADMIT, self.p(lib + 'mem_admit.uc'))          # #658 W910: the tools' one memory rule
        shutil.copy(os.path.join(SRC, 'omci_mib.uc'), self.p('usr/bin/omci_mib')); os.chmod(self.p('usr/bin/omci_mib'), 0o755)
        # W914: the oracle's text source on fake_mib.py's FIFOs (fifo_pipe.sh beside this file; the shipped omci_pipe calls omcid's
        # ubus `cli`), at the name a program asking omcid's text would run — such a request lands in fake_mib.py's log
        shutil.copy(os.path.join(MODEL_T, 'fifo_pipe.sh'), self.p('usr/sbin/omci_pipe'))
        os.chmod(self.p('usr/sbin/omci_pipe'), 0o755)
        # the recording: the scenario's omci_trace TEXT; no file = rc 2 (the real CLI's "no ring")
        open(self.p('usr/sbin/omci_trace'), 'w').write('#!/bin/sh\n[ -f /tmp/trace.txt ] || exit 2\ncat /tmp/trace.txt\n')
        os.chmod(self.p('usr/sbin/omci_trace'), 0o755)
        self.srv = None
        self.ub = None
        self.bc = False
        self.ib = None                  # the image box (box(), made at the first command)

    def p(self, rel): return os.path.join(self.root, rel)

    def scenario(self, sc):
        """lay a scenario's files out: template + omcid's cmdline, the recording, ngd.json"""
        tp = template_path(sc)
        shutil.copy(tp, self.p('sbx/etc/mibs/' + os.path.basename(tp)))
        # TASKS #619: our omcid configures itself — no argv at all — and publishes omcid.json, whose mib.path names the template
        # (the default here; a scenario's own `omcid_doc` gets the same mib member when it has none — omcid always writes one;
        # omcid_doc None = no document)
        open(self.p('sbx/proc/%d/cmdline' % OMCID_PID), 'w').write('/usr/sbin/omcid\0')
        dp = self.p('sbx/var/run/omci-ng/omcid.json')
        od = sc.get('omcid_doc', {'schema': 'omci-ng/1', 'tool': 'omcid', 'version': 't', 'pid': OMCID_PID, 'uptime_s': 0,
                                  'updated_s': 0, 'omcid': {'version': 1, 'config': 'uci'}})
        if od is not None:
            od = json.loads(json.dumps(od))
            od['omcid'].setdefault('mib', {'template': os.path.basename(tp), 'path': '/etc/mibs/' + os.path.basename(tp),
                                           'edits': None})
            json.dump(od, open(dp, 'w'))
        elif os.path.exists(dp): os.unlink(dp)
        # W1408: omcid's identity document persona.json (a scenario's `persona_doc`; none = no file)
        pp = self.p('sbx/var/run/omci-ng/persona.json')
        if sc.get('persona_doc') is not None: json.dump(sc['persona_doc'], open(pp, 'w'))
        elif os.path.exists(pp): os.unlink(pp)
        # W1101: omcid's counters (only mib.last_reset_s is read: the current set-up's stored instances)
        op = self.p('sbx/var/run/omci-ng/omci_stats.json')
        if sc.get('omci_stats') is not None: json.dump(sc['omci_stats'], open(op, 'w'))
        elif os.path.exists(op): os.unlink(op)
        if sc.get('trace') is not None: open(self.p('tmp/trace.txt'), 'w').write(sc['trace'])
        elif os.path.exists(self.p('tmp/trace.txt')): os.unlink(self.p('tmp/trace.txt'))
        n = sc.get('ngd') or {}
        json.dump({'schema': 'omci-ng/1', 'tool': 'omci_ngd', 'omci_ngd': {'state': {'resets': n.get('resets', 0)}}},
                  open(self.p('sbx/var/run/omci-ng/ngd.json'), 'w'))
        # W986: omcid's Service Map (its overlay's LOCAL instances are the module's own MEs: origin `ours`)
        sp = self.p('sbx/var/run/omci-ng/service_map.json')
        if sc.get('service_map') is not None: json.dump(sc['service_map'], open(sp, 'w'))
        elif os.path.exists(sp): os.unlink(sp)

    def serve(self, sc, state=None, methods=None, obj='omcid', api=True):
        """omcid for the scenario: its API on the box's ubusd (fake_mib.py's dump of the MIB; state: extra fake state —
        faults, a moved seq; methods / obj: an omcid without the API, or none) and its TEXT pipe (the oracle's)"""
        if api:
            from ubus_box import UbusBox
            st = {'dump': api_dump_for(sc)}
            st.update(state or {})
            self.ub = UbusBox(self.root, self.a.root)
            self.ub.start(methods or API_METHODS, st, obj=obj)
        for f in ('tmp/pipe/omci_0_cmd', 'tmp/pipe/omci_0_ack'):
            if os.path.exists(self.p(f)): os.unlink(self.p(f))
        self.log = self.p('tmp/requests.jsonl')
        spec = dict(sc)
        if sc.get('replay'): spec['replay_dir'] = FIX
        sp = self.p('tmp/spec.json'); json.dump(spec, open(sp, 'w'))
        py = self.p('tmp/serve.py'); open(py, 'w').write(SERVE_PY % (MODEL_T, HERE, os.path.join(DESC_T, 'omcid751_me.json')))
        self.srv = subprocess.Popen([sys.executable, py, self.p('tmp/pipe'), self.log, sp])
        t0 = time.time()
        while not os.path.exists(self.p('tmp/pipe/omci_0_ack')):
            if time.time() - t0 > 10 or self.srv.poll() is not None: raise RuntimeError('fake omcid did not start')
            time.sleep(0.02)

    def calls(self):
        return self.ub.calls() if self.ub else []

    def stop(self):
        if self.ub:
            self.ub.stop()
            self.ub = None
        if self.srv:
            self.srv.send_signal(signal.SIGTERM)
            try: self.srv.wait(5)
            except subprocess.TimeoutExpired: self.srv.kill()
            self.srv = None

    def box(self):
        """THE image box (tools/image_box.py, W929) on this root: the image's lib / bin / sbin / usr/lib read-only, the host's
        /proc and /dev/null, no PID namespace (every exec keeps the PID: guest_peak samples the started one)"""
        if ucode_bc.enabled() and not self.bc:      # W657: as the image ships them (compiled once, at the first run)
            ucode_bc.compile_root(self.root, self.a.root, 'mib_test box'); self.bc = True
        if self.ib is None:
            self.ib = ImageBox(self.a.root, root=self.root, binds=('lib', 'bin', 'sbin', 'usr/lib'), proc='host', pidns=False,
                               passwd=False, fixed_urandom=False)
        return self.ib

    def cmd(self, argv):
        """(host argv, environment) running argv in the box, for guest_peak (start it with preexec_fn=image_box.pdeathsig)"""
        return self.box().host_cmd(list(argv), env=BOX_ENV, env_exact=True)

    def run(self, argv, timeout=300):
        t0 = time.time()
        p = self.box().run(list(argv), env=BOX_ENV, env_exact=True, timeout=timeout)
        if p.returncode is None:
            raise subprocess.TimeoutExpired(argv, timeout, p.stdout, p.stderr)
        return p.returncode, p.stdout, p.stderr, time.time() - t0

    def mib(self, *extra, fmt='--json'):
        return self.run(['/usr/bin/omci_mib', fmt, '--root', '/sbx'] + list(extra))

    def requests(self):
        return [json.loads(l)['req'] for l in open(self.log)] if os.path.exists(self.log) else []


class R:
    def __init__(self, verbose, quiet=False):
        self.fails, self.n, self.v, self.q = [], 0, verbose, quiet

    def ok(self, cond, what, detail=''):
        self.n += 1
        if not cond:
            self.fails.append(what + (': ' + str(detail) if detail else ''))
            if not self.q: print('FAIL ' + what + ('\n  ' + str(detail)[:1500] if detail else ''))
        elif self.v:
            print('ok   ' + what)
        return cond


_ME751 = []


def me751():
    if not _ME751: _ME751.append(json.load(open(os.path.join(SRC, 'me751.json'))))
    return _ME751[0]


def scen(name):
    return json.load(open(os.path.join(SCN, name + '.json')))


def jl(out):
    try: return json.loads(out)
    except ValueError: return None


def me_of(doc, key):
    c, i = key.split('/')
    for m in doc['mib']['mes']:
        if m['class'] == int(c) and m['inst'] == int(i): return m
    return None


# ---------------------------------------------------------------------------------------------------- source checks
def check_sources(r):
    p = subprocess.run([sys.executable, os.path.join(SRC, 'gen_me_table.py'), '--check'], capture_output=True, text=True)
    r.ok(p.returncode == 0, 'sources: me751.json == gen_me_table.py (omcid751_me.json + trace_dec.c + attr_names.json)', p.stdout + p.stderr)
    # W860: every name at omcid's 25-character width is accounted for in attr_names.json, each refusal fires on its mutant
    p = subprocess.run([sys.executable, os.path.join(SRC, 'gen_me_table.py'), '--selftest'], capture_output=True, text=True)
    r.ok(p.returncode == 0 and ', 0 survived' in p.stdout, 'sources: gen_me_table.py --selftest (cut names: every refusal bites)',
         p.stdout + p.stderr)
    p = subprocess.run([sys.executable, os.path.join(HERE, 'gen_mib_scenarios.py'), '--check'], capture_output=True, text=True)
    r.ok(p.returncode == 0, 'sources: scenarios/*.json == gen_mib_scenarios.py', p.stdout + p.stderr)


# ---------------------------------------------------------------------------- THE secret set (W813, 2026-10-18; D38, W815)
# ONE per-attribute CREDENTIAL rule: omio.h omio_secret_attr (omci_trace --mask applies it — the logger's export; nothing on the
# unit masks with it since D38). Every copy that cannot call it — mib.uc SECRET_ALL / SECRET_ATTRS, pon_watch.c cred_attr
# (another tree, C) — is compared with it, COMPILED, over every class 0-65535 x attribute 1-16; tester_report.py cred_attr (the
# repo's scrub before a commit, independent on purpose: D12's repo rule is unchanged by D38) must cover at least the same set.
# Until W813 this check read omio.h with three regexes: a class added to the walk was invisible to it and to every copy. Until
# W815 the tests' fake_mib.api_secret was a copy too (the API's "secret" marks — gone with D38).
OMIO_DIR = os.path.join(NG, 'src', 'common')   # the rule's header (src/omci_io/omio.h until TASKS #632 step 3)
_SET_CACHE = {}


def _cc():
    return os.environ.get('HOSTCC') or shutil.which('gcc') or shutil.which('cc')


def _run_c(key, files, main_c, extra_inc=()):
    """compile {name: text} + main_c in a temp dir (first on the include path), run it: its stdout lines; None = BROKEN"""
    if key in _SET_CACHE:
        return _SET_CACHE[key]
    cc = _cc()
    if not cc:
        return None
    with tempfile.TemporaryDirectory(prefix='mib_secret_set.') as d:
        for n, t in files.items():
            open(os.path.join(d, n), 'w').write(t)
        open(os.path.join(d, 'main.c'), 'w').write(main_c)
        exe = os.path.join(d, 'a.out')
        inc = ['-I' + d] + ['-I' + x for x in extra_inc]
        p = subprocess.run([cc, '-std=gnu11', '-O1', '-w', '-DHOST_TEST'] + inc + ['-o', exe, os.path.join(d, 'main.c')],
                           capture_output=True, text=True)
        if p.returncode != 0:
            _SET_CACHE[key] = None
            return None
        q = subprocess.run([exe], capture_output=True, text=True, timeout=120)
        out = q.stdout.split('\n') if q.returncode == 0 else None
    _SET_CACHE[key] = out
    return out


def omio_secret_set(omio_src=None):
    """{'s': {(c, a)}, 'whole': {c}, 'walked': {c: known_mask}} from omio.h (or a mutated text of it), compiled; None = BROKEN"""
    files = {'omci_cred.h': omio_src} if omio_src is not None else {}
    main = open(os.path.join(HERE, 'secret_set.c')).read()
    lines = _run_c(('omio', omio_src), files, main, (OMIO_DIR, os.path.join(NG, 'lib')))
    if lines is None:
        return None
    out = {'s': set(), 'whole': set(), 'walked': {}}
    for ln in lines:
        w = ln.split()
        if not w:
            continue
        if w[0] == 's':
            out['s'].add((int(w[1]), int(w[2])))
        elif w[0] == 'whole':
            out['whole'].add(int(w[1]))
        elif w[0] == 'walked':
            out['walked'][int(w[1])] = int(w[2], 16)
    return out if out['s'] else None


PW_CRED_RE = re.compile(r'static const unsigned CRED_WHOLE\[\] = .*?\nstatic int cred_attr\(unsigned cls, unsigned num, int ext\)\n\{.*?\n\}\n',
                        re.S)


def pon_watch_secret_set(pw_src):
    """pon_watch.c's own cred_whole + cred_attr, cut from its source and compiled: ({(c, a)} ext 0, {(c, a)} ext 1); None = BROKEN"""
    m = PW_CRED_RE.search(pw_src)
    if not m:
        return None
    main = ('#include <stdio.h>\n#include <stddef.h>\n#define NELEM(a) (sizeof(a) / sizeof((a)[0]))\n' + m.group(0) +
            'int main(void) { for (unsigned e = 0; e < 2; e++) for (unsigned c = 0; c < 65536; c++) for (unsigned a = 1; a <= 16; a++)'
            ' if (cred_attr(c, a, (int)e)) printf("%u %u %u\\n", e, c, a); return 0; }\n')
    lines = _run_c(('pw', m.group(0)), {}, main)
    if lines is None:
        return None
    sets = (set(), set())
    for ln in lines:
        w = ln.split()
        if len(w) == 3:
            sets[int(w[0])].add((int(w[1]), int(w[2])))
    return sets


def _py_module(src, path):
    """a module from source text (the file's own code, or a mutant of it), not registered in sys.modules"""
    import types
    mod = types.ModuleType('w813_copy')
    mod.__dict__['__file__'] = path
    exec(compile(src, path, 'exec'), mod.__dict__)
    return mod


_PY_SETS = {}


def _py_sets(src, path, fn):
    """{(c, a)} for ext False and True (fn(c, a[, ext])) over every class x attribute 1-16, cached by the source text"""
    k = (path, src)
    if k not in _PY_SETS:
        f = getattr(_py_module(src, path), fn)
        if fn == 'cred_attr':
            _PY_SETS[k] = tuple({(c, a) for c in range(65536) for a in range(1, 17) if f(c, a, e)} for e in (False, True))
        else:
            _PY_SETS[k] = ({(c, a) for c in range(65536) for a in range(1, 17) if f(c, a)}, None)
    return _PY_SETS[k]


def check_secret_set(r, mib_src, pw_src=None, tr_src=None, omio_src=None):
    """mib.uc's and pon_watch.c's credential rule == omio.h omio_secret_attr, tester_report.py's a superset, per (class 0-65535,
    attribute 1-16); the extended-message form (ext 1) of the loggers == (tester_report: >=) every attribute of a whole or walked
    class (the rule does not walk an extended layout). The one exemption: mib.uc need not list the attributes PAST a walked
    class's known ones (ONU-G 14-16, the circuit pack's 15-16) — omcid's MIB cannot hold them; the rule marks them to fail
    closed. D38's own properties on THE rule: the GPON serial, the LOID pair and its password in; the personal IP host / large
    string MEs out."""
    try:
        ref = omio_secret_set(omio_src)
        pw_src = pw_src if pw_src is not None else open(PON_WATCH_C).read()
        tr_src = tr_src if tr_src is not None else open(TESTER_REPORT).read()
        pw = pon_watch_secret_set(pw_src)
        trs, trx = _py_sets(tr_src, TESTER_REPORT, 'cred_attr')
        diag, sall, sattr = _diag_table(mib_src)
    except (OSError, ValueError, AttributeError, SyntaxError, KeyError, NameError, TypeError) as e:
        return r.ok(False, 'secret set: every copy could be read', e)
    if ref is None or pw is None:
        return r.ok(False, "secret set BROKEN PROBE: omio.h's rule or pon_watch.c's cred_attr could not be compiled (%s)" % _cc(),
                    'omio %s, pon_watch %s' % (ref is not None, pw is not None))
    S, walked = ref['s'], ref['walked']
    past = {(c, a) for c, k in walked.items() for a in range(1, 17) if not (k >> (16 - a)) & 1}
    ext_ref = {(c, a) for c in ref['whole'] | set(walked) for a in range(1, 17)}
    mib = {(int(c), a) for c in sall for a in range(1, 17)} | {(int(c), int(a)) for c, d in sattr.items() for a in d}

    def show(x):
        return ' '.join('%d/%d' % p for p in sorted(x)[:12]) or '-'
    probs = []
    for name, got, want in (('mib.uc SECRET_ALL / SECRET_ATTRS', mib, S - past), ('pon_watch.c cred_attr', pw[0], S),
                            ('pon_watch.c cred_attr (extended)', pw[1], ext_ref)):
        if got != want:
            probs.append('%s: missing %s; extra %s' % (name, show(want - got), show(got - want)))
    for name, got, want in (('tester_report.py cred_attr', trs, S), ('tester_report.py cred_attr (extended)', trx, ext_ref)):
        if not want <= got:
            probs.append('%s (must be a superset): missing %s' % (name, show(want - got)))
    d38_in = {(256, 3), (6, 3), (256, 10), (256, 11), (65530, 2), (65530, 3)}
    d38_out = {(c, a) for c in (134, 347, 157) for a in range(1, 17)}
    if not d38_in <= S or S & d38_out:
        probs.append('D38: the rule must hold the serial / LOID pair (missing %s) and not the personal IP host / large string '
                     '(holds %s)' % (show(d38_in - S), show(S & d38_out)))
    r.ok(len(S) > 60 and (6, 3) in S and (256, 3) in S and not probs,
         'secret set: mib.uc and pon_watch.c mark exactly what omio.h omio_secret_attr marks, tester_report.py at least that (%d (class, '
         'attribute) pairs; whole %s; walked %s)' % (len(S), sorted(ref['whole']),
                                                     ' '.join('%d:%04x' % kv for kv in sorted(walked.items()))),
         '; '.join(probs))
    return ref


# (name, copy, find, replace): one hole per copy of the rule, and in THE rule itself — each must make `secret set` fail. They run
# with every plain run (static, ~1 s each), so a check that stopped seeing a copy fails here and not months later.
SECRET_SET_MUTANTS = [
    ("omio.h: the circuit pack's serial not secret", 'omio', 'const u32 secret6 = (1u << (16 - 3));', 'const u32 secret6 = 0;'),
    ('omio.h: a whole class dropped', 'omio', "cls == 65530u || cls == 148u ||", "cls == 148u ||"),
    ("omio.h: past ONU-G's known attributes not failed closed", 'omio',
     'return (((sec | ~known) & 0xffffu) >> (16u - a)) & 1u;', 'return ((sec & 0xffffu) >> (16u - a)) & 1u;'),
    ("pon_watch.c: the circuit pack's serial kept", 'pw', '\tif (cls == 6) return ext || num == 3 || num > 14;', ''),
    ("pon_watch.c: an extended circuit pack message walked", 'pw', '\tif (cls == 6) return ext || num == 3 || num > 14;',
     '\tif (cls == 6) return num == 3 || num > 14;'),
    ("tester_report.py: the circuit pack's serial kept", 'tr', '        or (cls == 6 and (ext or num == 3 or num > 14))', '        or False'),
    ('tester_report.py: ZTE 247 attribute 10 kept', 'tr', ' or (cls == 247 and (ext or num == 10))', ''),
    # D38 (W815): the IP host config data (134) back in the credential tier — the export would strip a personal ME with consent
    ('omio.h: the IP host (personal) made a credential again', 'omio', 'return cls == 65530u || cls == 148u ||',
     'return cls == 134u || cls == 65530u || cls == 148u ||'),
    ("pon_watch.c: the IP host (personal) blanked with consent again", 'pw', 'static const unsigned CRED_WHOLE[] = { 65530, 148, ',
     'static const unsigned CRED_WHOLE[] = { 134, 65530, 148, '),
]


def check_secret_set_mutants(r):
    srcs = {'omio': open(os.path.join(OMIO_DIR, 'omci_cred.h')).read(), 'pw': open(PON_WATCH_C).read(), 'tr': open(TESTER_REPORT).read()}
    mib_src = open(os.path.join(SRC, 'mib.uc')).read()
    for name, which, find, repl in SECRET_SET_MUTANTS:
        if srcs[which].count(find) != 1:
            r.ok(False, 'secret set mutant: %s' % name, 'STALE: its anchor is not in the source exactly once (re-aim it)')
            continue
        kw = {{'omio': 'omio_src', 'pw': 'pw_src', 'tr': 'tr_src'}[which]: srcs[which].replace(find, repl)}
        rr = R(False, quiet=True)
        check_secret_set(rr, mib_src, **kw)
        r.ok(bool(rr.fails), 'secret set mutant caught: %s' % name, 'SURVIVED: the check does not see this copy')


# ------------------------------------------------------------------------------------- the one no-consent table (#523)
def _diag_table(mib_src):
    """mib.uc's DIAG / SECRET_ALL / SECRET_ATTRS as python dicts (the source's own object literals)"""
    def lit(name):
        i = mib_src.index('const %s = {' % name) + len('const %s = ' % name)
        dep = 0
        for j in range(i, len(mib_src)):
            dep += {'{': 1, '}': -1}.get(mib_src[j], 0)
            if dep == 0: break
        t = re.sub(r"'", '"', mib_src[i:j + 1])
        t = re.sub(r",\s*\}", "}", re.sub(r"//[^\n]*", "", t))
        return json.loads(t)
    return lit('DIAG'), lit('SECRET_ALL'), lit('SECRET_ATTRS')


def _struct_table(src, py):
    """(ME_STRUCT {class: mask}, CRED_WHOLE set) from pon_watch.c (py=False) or tester_report.py (py=True)"""
    if py:
        m = re.search(r'^ME_STRUCT = (\{.*?\})\n', src, re.S | re.M)
        st = {int(k): v for k, v in eval(m.group(1), {}).items()}                       # a literal of ints and strings
        cw = set(eval(re.search(r'^CRED_WHOLE = (\{[^}]*\})', src, re.M).group(1), {}))
    else:
        blk = src[src.index('ME_STRUCT[] = {'):]
        blk = blk[:blk.index('};')]
        st = {int(c): v for c, v in re.findall(r'\{\s*(\d+),\s*"([^"]*)"\s*\}', blk)}
        cw = {int(x) for x in re.search(r'CRED_WHOLE\[\] = \{([^}]*)\}', src).group(1).split(',')}
    return st, cw


def _struct_masked(st, cls, n):
    m = st.get(cls)
    if m is None or m == '*': return True
    for part in filter(None, m.split(',')):
        if part.endswith('-') and n >= int(part[:-1]): return True
        if part.isdigit() and n == int(part): return True
    return False


def check_d12_table(r, mib_src, pw_src=None, tr_src=None):
    """per (class, attribute 1-16): mib.uc's data class == pon_watch's no-consent mask == tester_report's (secret = personal);
    the attributes past a walked class's known ones excepted (`secret set`)"""
    try:
        pw_src = pw_src if pw_src is not None else open(PON_WATCH_C).read()
        tr_src = tr_src if tr_src is not None else open(TESTER_REPORT).read()
        diag, sall, sattr = _diag_table(mib_src)
        pw, pwc = _struct_table(pw_src, False)
        tr, trc = _struct_table(tr_src, True)
        # W813: each logger's OWN credential rule (pon_watch.c cred_attr compiled, tester_report.py's called), not a model of it
        pw_cred = pon_watch_secret_set(pw_src)
        tr_cred = _py_sets(tr_src, TESTER_REPORT, 'cred_attr')[0]
        ref = omio_secret_set()
    except (OSError, ValueError, AttributeError, SyntaxError, KeyError, NameError, TypeError) as e:
        return r.ok(False, 'd12 table: the three tables could be read', e)
    if pw_cred is None or ref is None:
        return r.ok(False, "d12 table BROKEN PROBE: pon_watch.c's cred_attr or omio.h's rule could not be compiled (%s)" % _cc())
    # the attributes past a walked class's known ones (ONU-G 14-16, the circuit pack's 15-16): the loggers' credential rule
    # masks them (fail closed), omcid's MIB cannot hold them — mib.uc does not class them (`secret set`'s one exemption)
    past = {(c, a) for c, k in ref['walked'].items() for a in range(1, 17) if not (k >> (16 - a)) & 1}
    def mib_personal(c, n):
        cs, ns = str(c), str(n)
        if sall.get(cs) or (sattr.get(cs) or {}).get(ns): return True
        d = diag.get(cs)
        return not (d is True or (isinstance(d, dict) and not d.get(ns)))
    classes = sorted(set(int(c) for c in diag) | set(pw) | set(tr) | set(int(c) for c in sall) | pwc | trc |
                     {c for c, _ in pw_cred[0] | tr_cred})
    diff = []
    for c in classes:
        for n in range(1, 17):
            a, b, t = mib_personal(c, n), (c, n) in pw_cred[0] or _struct_masked(pw, c, n), (c, n) in tr_cred or _struct_masked(tr, c, n)
            if (c, n) in past: continue
            if not (a == b == t): diff.append('%d/%d mib.uc %s, pon_watch %s, tester_report %s' % (
                c, n, 'personal' if a else 'diagnostic', 'masked' if b else 'kept', 'masked' if t else 'kept'))
    r.ok(len(classes) > 40 and not diff, 'd12 table: mib.uc DIAG == pon_watch ME_STRUCT == tester_report ME_STRUCT (%d classes x 16 '
         'attributes; %d differences)' % (len(classes), len(diff)), '; '.join(diff[:12]))


def _envelope_order(d):
    """the producer's key order (a fixture file is written sorted): envelope keys, the section, then the two times"""
    return {k: d[k] for k in ('schema', 'tool', 'version', 'pid', 'mib', 'uptime_s', 'updated_s') if k in d}


def schema_errors(doc):
    """status_check.validate_doc(doc, 'mib') — the stripper's view of the document (every unknown key would be dropped)"""
    return sc_mod().validate_doc(_envelope_order(doc), 'mib', [])


_SC = None
def sc_mod():
    global _SC
    if _SC is None:
        sys.path.insert(0, os.path.join(NG, 'src', 'common'))
        import status_check
        _SC = status_check
    return _SC


# ------------------------------------------------------------------------------------------------- scenario checks
def run_scenario(a, name, mib_src=None, tag=None, extra=(), keep=False, sc=None):
    sc = sc if sc is not None else scen(name)
    b = Box(a, tag or name, mib_src)
    try:
        b.scenario(sc)
        b.serve(sc)
        rc, out, err, dt = b.mib('--no-cache', *extra)
        res = {'rc': rc, 'doc': jl(out), 'out': out, 'err': err, 'dt': dt, 'reqs': b.requests(), 'calls': b.calls(), 'sc': sc}
        if keep: res['box'] = b
        return res
    finally:
        b.stop()


def scenario_problems(name, res):
    """-> [problem] for one scenario's document against EXPECT"""
    bad = []
    d, sc, e = res['doc'], res['sc'], EXPECT.get(name, {})
    if res['rc'] != 0 or not d:
        return ['rc %s, no document: %s' % (res['rc'], res['err'][-600:])]
    s = d['mib']
    if not s.get('complete'): bad.append('complete=false: %s' % s.get('errors'))
    exp_n = e.get('me_count', len(sc.get('mib', [])) if not sc.get('replay') else None)
    if exp_n is not None and (s.get('me_count') != exp_n or len(s['mes']) != exp_n):
        bad.append('me_count %s / %d MEs, want %d' % (s.get('me_count'), len(s['mes']), exp_n))
    calls = [c['m'] for c in res.get('calls', [])]
    if calls != ['mib.state', 'mib.dump']: bad.append('omcid asked %s, want mib.state + ONE mib.dump' % calls)
    if res['reqs']: bad.append('omcid\'s pipe was asked: %s' % res['reqs'][:5])
    if s.get('source') != 'ubus' or s.get('api_calls') != 2 or s.get('api_pages') != 1:
        bad.append('source %s api_calls %s api_pages %s' % (s.get('source'), s.get('api_calls'), s.get('api_pages')))
    errs = [(x['code'], x['class'], x['inst']) for x in s.get('errors', [])]
    if errs != e.get('errors', []): bad.append('errors %s, want %s' % (errs, e.get('errors', [])))
    if e.get('counts'):
        got = {k: v for k, v in s['counts'].items() if v}
        if got != e['counts']: bad.append('origin counts %s, want %s' % (got, e['counts']))
    for k, want in e.get('origin', {}).items():
        m = me_of(d, k)
        if not m or m['origin'] != want: bad.append('origin %s = %s, want %s' % (k, m and m['origin'], want))
    for k, want in e.get('origin_why', {}).items():
        m = me_of(d, k)
        if not m or m.get('origin_why') != want: bad.append('origin_why %s = %r, want %r' % (k, m and m.get('origin_why'), want))
    for k, never in e.get('not_origin', {}).items():
        m = me_of(d, k)
        if not m or m['origin'] == never: bad.append('origin %s = %s, must not be %s' % (k, m and m['origin'], never))
    if e.get('origin_why') and s.get('key', {}).get('ours') == hashlib.md5(b'|').hexdigest():
        bad.append('the key\'s ours part is md5("|") although the Service Map names LOCAL MEs (a change of them would not rebuild)')
    links = {'%d/%d:%d>%d/%d' % tuple(l[:5]): bool(l[5]) for l in s['links']}
    for k, want in e.get('links', {}).items():
        if links.get(k) != want: bad.append('link %s = %s, want %s' % (k, links.get(k), want))
    refused = {(x['type'], x['class'], x['inst'], x['result']): x['exists'] for x in s['refused']}
    for t, c, i, res_, ex in e.get('refused', []):
        if refused.get((t, c, i, res_)) != ex: bad.append('refused %s %d 0x%04x -> %d exists=%s, got %s' % (t, c, i, res_, ex, refused.get((t, c, i, res_))))
    for k, want in e.get('alarms', {}).items():
        m = me_of(d, k)
        if not m or m.get('alarms') != want: bad.append('alarms %s = %s, want %s' % (k, m and m.get('alarms'), want))
    for k, want in e.get('upload', {}).items():
        m = me_of(d, k)
        if not m or m['upload'] != want: bad.append('upload %s = %s, want %s' % (k, m and m['upload'], want))
    for k, want in e.get('rows', {}).items():
        mk, n = k.split(':')
        m = me_of(d, mk)
        rows = (m or {}).get('attrs', {}).get(n, {}).get('rows')
        if rows is None or len(rows) != want: bad.append('rows %s = %s, want %d' % (k, rows and len(rows), want))
    for k, want in e.get('history', {}).items():
        m = me_of(d, k)
        got = [h['type'] for h in (m or {}).get('history', [])][:len(want)]
        if got != want: bad.append('history %s = %s, want %s' % (k, got, want))
    for k in e.get('secret', []):
        mk, n = k.split(':'); a = (me_of(d, mk) or {}).get('attrs', {}).get(n, {})
        if a.get('secret') is not True or a.get('class') != 'personal': bad.append('%s not marked secret + personal: %s' % (k, a))
    for k in e.get('not_secret', []):
        mk, n = k.split(':'); a = (me_of(d, mk) or {}).get('attrs', {}).get(n, {})
        if 'secret' in a: bad.append('%s marked secret' % k)
    for k, want in e.get('classes', {}).items():
        mk, n = k.split(':'); a = (me_of(d, mk) or {}).get('attrs', {}).get(n, {})
        if a.get('class') != want: bad.append('class of %s = %s, want %s' % (k, a.get('class'), want))
    # every value object carries a data class (D12 second amended note: a stripper needs no table of its own)
    nocls = ['%d/%d:%s' % (m['class'], m['inst'], n) for m in s['mes'] for n, a in m['attrs'].items() if a.get('class') not in ('diagnostic', 'personal')]
    if nocls: bad.append('values without a data class: %s' % nocls[:5])
    hl = [(m['class'], m['inst']) for m in s['mes'] for h in m['history'] for x in h['attrs'] + h.get('reply', []) if x.get('class') not in ('diagnostic', 'personal')]
    if hl: bad.append('history lines without a data class: %s' % hl[:5])
    if s['counts'] and sum(s['counts'].values()) != len(s['mes']): bad.append('counts %s do not add up to %d' % (s['counts'], len(s['mes'])))
    # W860: an attribute omcid cut at its 25-character name field carries its full name (`g988`) for every reader, and no
    # other attribute carries one — me751.json g988_attrs (src/mib/attr_names.json) is the only source
    ga = {k: v.get('g988_attrs', {}) for k, v in me751()['classes'].items()}
    for c, cl in s.get('classes', {}).items():
        for x in cl.get('attrs', []):
            want = ga.get(c, {}).get(str(x['n']))
            if x.get('g988') != want: bad.append('attribute %s/%d "%s": g988 %r, want %r' % (c, x['n'], x['name'], x.get('g988'), want))
    se = schema_errors(d)                    # TASKS #523: the strippers keep only what the schema classes
    if se: bad.append('not the status schema\'s shape (tool mib): %s' % se[:4])
    return bad


def check_scenarios(r, a, only):
    names = [n for n in sorted(os.path.basename(f)[:-5] for f in glob.glob(os.path.join(SCN, '*.json'))) if not only or n in only]
    results = test_slots.pmap(lambda n: (n, run_scenario(a, n)), names, rss_mb=250, label='mib_test')
    rows = {}
    for n, res in results:
        bad = scenario_problems(n, res)
        r.ok(not bad, 'scenario %s: %d MEs, origins %s, %d links (%d dangling), %d refusals' % (
            n, len(res['doc']['mib']['mes']) if res['doc'] else 0, res['doc']['mib']['counts'] if res['doc'] else '-',
            len(res['doc']['mib']['links']) if res['doc'] else 0,
            sum(1 for l in res['doc']['mib']['links'] if not l[5]) if res['doc'] else 0,
            len(res['doc']['mib']['refused']) if res['doc'] else 0), '; '.join(bad))
        rows[n] = res
    return rows


def pinned(d):
    d = json.loads(json.dumps(d))
    d['pid'] = 1234; d['uptime_s'] = d['updated_s'] = 600
    d['mib']['built_s'] = 590; d['mib']['build_ms'] = 0
    if 'phase_ms' in d['mib']: d['mib']['phase_ms'] = {k: 0 for k in d['mib']['phase_ms']}
    return d


def check_fixtures(r, rows):
    """the page's fixture documents (test/fixtures, --fixtures) are what the producer writes NOW: no stale fixture renders"""
    for n, res in sorted(rows.items()):
        f = os.path.join(FIXOUT, n + '.json')
        ok = res['doc'] is not None and os.path.exists(f) and json.load(open(f)) == pinned(res['doc'])
        r.ok(ok, 'fixture %s: test/fixtures/%s.json == the producer\'s document now (else: mib_test.py --fixtures)' % (n, n))


def check_template(r, rows):
    res = rows.get('real_stock2')
    if not res or not res['doc']:
        return r.ok(False, 'template: no real_stock2 document')
    diff = {}
    for m in res['doc']['mib']['mes']:
        t = m.get('template') or {}
        for n, x in (t.get('diff') or {}).items():
            diff.setdefault(str(m['class']), set()).add(n)
    got = {c: sorted(v, key=int) for c, v in diff.items()}
    r.ok(got == TEMPLATE_RUNTIME, 'template: on the CAPTURED stock2 MIB only the runtime attributes differ from stock2\'s template '
         '(%d classes)' % len(got), 'got %s' % got)
    unconv = [(m['class'], m['inst'], n) for m in res['doc']['mib']['mes'] for n, x in ((m.get('template') or {}).get('diff') or {}).items() if x.get('unconverted')]
    r.ok(not unconv, 'template: every template value of the stock2 template converts', unconv[:5])
    tpl = res['doc']['mib']['template']
    r.ok(tpl['readable'] and tpl['path'] == '/etc/mibs/data_1g_8q_us1280_ds512.ini' and tpl['entries'] == 111,
         'template: read from omcid.json\'s mib.path (%s, %s entries)' % (tpl['path'], tpl['entries']))


def check_stored(r, a, msrc=None, tag=None):
    """W1101 (TASKS #699, W1100 W8): a pointer to an instance omcid STORED (its default policy answered the OLT's Create / Set done
    and kept it — persona.json persona.accepted[], never in the MIB) is not dangling: `exists` 2, and mib.stored lists it. On the
    dangling scenario: GEM IW TP 0x0099 (266/153, the bridge port 0x1102's pointer) created and stored; bridge port 0x4444 (47/17476,
    the same-id owner of filter 84/0x4444) set and stored; T-CONT 0x8009 only PROBED (a Get answered as present: nothing stored);
    bridge port 0x7777 created and stored BEFORE omcid's newest MIB reset (the store was cleared since) — scenario `stored`
    (gen_mib_scenarios.py). Controls: the same record in another omcid's persona.json (another pid: the running omcid's
    omcid.json beside it), in the two documents of an omcid that is not running (both name one pid no process has, the running
    omcid's /proc entry beside them: W1408 split the documents, and the record is the running omcid's only when BOTH halves hold
    — omcid_running takes omcid.json's pid only for a running omcid, stored_mes takes persona.json only for that pid; part T18:
    after the split the `another pid` control moved persona.json alone and the first half's mutant survived), and no document"""
    base = scen('stored')
    other = json.loads(json.dumps(base['persona_doc']))
    other['pid'] = OMCID_PID + 1
    dead_od = {'schema': 'omci-ng/1', 'tool': 'omcid', 'version': 't', 'pid': OMCID_PID + 1, 'uptime_s': 0, 'updated_s': 0,
               'omcid': {'version': 1, 'config': 'uci'}}
    want_links = {'47/4354:4>266/153': 2, '84/17476:0>47/17476': 2, '268/3:2>262/32777': 0, '171/1:7>47/30583': 0,
                  '47/4355:4>266/3': 1}
    want_stored = [{'class': 47, 'inst': 0x4444, 'actions': ['set', 'set_table'], 'count': 3},
                   {'class': 266, 'inst': 0x0099, 'actions': ['create'], 'count': 1}]
    none = dict(want_links, **{'47/4354:4>266/153': 0, '84/17476:0>47/17476': 0})
    for label, sc, wl, ws in (('stored', base, want_links, want_stored),
                              ('another pid', dict(base, persona_doc=other), none, []),
                              ('an omcid not running', dict(base, persona_doc=other, omcid_doc=dead_od), None, []),
                              ('no document', dict(base, persona_doc=None), none, [])):
        res = run_scenario(a, 'stored', msrc, tag=(tag or 'stored') + '_' + label.replace(' ', '_'), sc=sc)
        d = res['doc']
        if not d:
            r.ok(False, 'stored: %s: no document (%s)' % (label, res['err'][-300:]))
            continue
        links = {'%d/%d:%d>%d/%d' % tuple(l[:5]): l[5] for l in d['mib']['links']}
        # (wl None: no template is read for an omcid not running — the links are not this check's; none may read `exists` 2)
        bad = (['link %s = %s, want %s' % (k, links.get(k), v) for k, v in wl.items() if links.get(k) != v] if wl is not None
               else ['link %s = 2 (a stored instance of an omcid not running)' % k for k, v in links.items() if v == 2])
        if d['mib'].get('stored') != ws: bad.append('stored %r, want %r' % (d['mib'].get('stored'), ws))
        se = schema_errors(d)
        if se: bad.append('not the status schema\'s shape: %s' % se[:3])
        r.ok(not bad, 'stored: %s: pointers to stored instances %s' % (label, 'are not dangling' if ws else 'stay dangling'),
             '; '.join(bad))


def check_template_doc(r, a, msrc=None, tag=None):
    """TASKS #619: our omcid's template is omcid.json's mib.path with mib.edits applied (the transform stage's record), when the
    document is the running omcid's; else none (W1353: the command line's -p of an omcid before #619 is no source)"""
    base = run_scenario(a, 'real_stock2', msrc, tag=(tag or 'tdoc') + '_base')
    if not base['doc']:
        return r.ok(False, 'template doc: no real_stock2 document')
    onug = me_of(base['doc'], '256/0')
    vend = ((onug or {}).get('attrs', {}).get('1') or {}).get('raw')
    tp = '/etc/mibs/data_1g_8q_us1280_ds512.ini'
    def doc(pid, edits):
        return {'schema': 'omci-ng/1', 'tool': 'omcid', 'version': 't', 'pid': pid,
                'omcid': {'version': 1, 'config': 'uci', 'mib': {'template': os.path.basename(tp), 'path': tp, 'edits': edits}},
                'uptime_s': 0, 'updated_s': 0}
    edits = {'moved': [{'class': 11, 'from': 257, 'to': 3841}], 'values': [],
             'identity': [{'class': 256, 'instance': 0, 'attr': 1, 'hex': vend}], 'truncated': False}
    def diff_of(d, key):
        m = me_of(d, key) or {}
        return set(((m.get('template') or {}).get('diff') or {}).keys())
    def origin(d, key):
        return (me_of(d, key) or {}).get('origin')
    for label, sc_extra, want_edits in (('the document', {'omcid_doc': doc(OMCID_PID, edits)}, True),
                                        ('a stale document (another pid)', {'omcid_doc': doc(OMCID_PID + 1, edits)}, False)):
        sc = dict(scen('real_stock2'), **sc_extra)
        res = run_scenario(a, 'real_stock2', msrc, tag=(tag or 'tdoc') + '_' + str(len(label)), sc=sc)
        d = res['doc']
        if not d:
            r.ok(False, 'template doc: %s: no document (%s)' % (label, res['err'][-300:]))
            continue
        t = d['mib']['template']
        if not want_edits:
            r.ok(not t['readable'] and t['path'] == '' and t['entries'] == 0,
                 'template doc: %s: not this omcid\'s, so no template is read (%s)' % (label, t))
            continue
        r.ok(t['readable'] and t['path'] == tp and t['entries'] == 111, 'template doc: %s: the template file read (%s)' % (label, t))
        if want_edits:
            r.ok(vend is not None and '1' not in diff_of(d, '256/0') and '1' in diff_of(base['doc'], '256/0'),
                 'template doc: %s: an identity edit makes the template value the live one (ONU-G vendor id)' % label)
            r.ok(origin(d, '11/257') != 'template' and origin(base['doc'], '11/257') == 'template',
                 'template doc: %s: a moved id leaves its old instance (11/257 not the template\'s)' % label,
                 'origin %s' % origin(d, '11/257'))
        else:
            r.ok(diff_of(d, '256/0') == diff_of(base['doc'], '256/0') and origin(d, '11/257') == 'template',
                 'template doc: %s: as without a document' % label)
    # W866 (TASKS #633 MT1): an instance the stage ADDED (mib.edits.added — gpon.onu.ip_hosts' ME 134 1 .. N-1) is the template's:
    # the document names an ME of the live MIB the file lacks (one the origin column calls the ONU's own), and it becomes 'template'
    own = [m for m in base['doc']['mib']['mes'] if m.get('origin') == 'onu']
    if not own:
        r.ok(False, 'template doc: added: the real_stock2 MIB has no ME of origin onu to name (the check would measure nothing)')
    else:
        key = '%d/%d' % (own[0]['class'], own[0]['inst'])
        ed = dict(edits, added=[{'class': own[0]['class'], 'instance': own[0]['inst']}])
        sc = dict(scen('real_stock2'), omcid_doc=doc(OMCID_PID, ed))
        res = run_scenario(a, 'real_stock2', msrc, tag=(tag or 'tdoc') + '_added', sc=sc)
        r.ok(bool(res['doc']) and origin(res['doc'], key) == 'template' and res['doc']['mib']['template']['entries'] == 111,
             'template doc: an added instance (mib.edits.added, W866) is the template\'s (%s)' % key,
             'origin %s' % (origin(res['doc'], key) if res['doc'] else None))


def check_recording_golden(r, a):
    """the recorder's own golden text (every marker it prints) through the parser: reset, refusals, secret lines, changed"""
    sc = scen('tables')
    sc['trace'] = open(os.path.join(NG, 'src/trace/test/golden/trace3.txt')).read()
    b = Box(a, 'rec_golden')
    try:
        b.scenario(sc); b.serve(sc)
        rc, out, err, _ = b.mib('--no-cache')
    finally:
        b.stop()
    d = jl(out)
    if not r.ok(rc == 0 and d, 'recording: the recorder\'s golden text parses', err[-500:]):
        return
    rec = d['mib']['recording']
    ref = {(x['type'], x['class'], x['inst'], x['result']) for x in d['mib']['refused']}
    r.ok(rec['available'] and rec['reset_seq'] == 1 and rec['complete'] and rec['shown'] == 29 and rec['written'] == 29 and rec['held'] == 29,
         'recording: header (29 shown / 29 written / holds 29) and the MIB reset (#1)', rec)
    r.ok(('Create', 268, 0x044d, 7) in ref and ('Get', 999, 1, 4) in ref, 'recording: the refusals (Create 268 0x044d -> 7, Get 999 -> 4)', ref)
    g = me_of(d, '256/0') or {}
    sec = [x for h in g.get('history', []) for x in h['attrs'] + h.get('reply', []) if x.get('secret')]
    r.ok(sec and all(x['class'] == 'personal' for x in sec) and all('[secret]' not in x['text'] for x in sec),
         'recording: a [secret] attribute line is kept, marked secret + personal, the marker cut', sec)
    t = me_of(d, '262/32769') or {}
    h = [x for x in t.get('history', []) if x['type'] == 'Set']
    r.ok(h and h[0]['result'] == 0 and h[0]['attrs'] and h[0]['attrs'][0]['text'] == 'Alloc-ID = 1024',
         'recording: a Set paired with its response (T-CONT 0x8001 Alloc-ID = 1024 -> 0)', h)


STREAM_UC = r"""
'use strict';
const MIB = loadfile('/usr/share/omci-ng/assist/mib.uc')();
let p = MIB.produce({ root: '/sbx', cache: null });
let t = p.text, d = json(t);
print(sprintf('%J\n', {
	complete: p.status.complete,
	doc: t == sprintf('%J', d),
	share: MIB.share(t) == sprintf('%J', MIB.share(json(t))),
	text: MIB.text(t) == MIB.text(json(t)),
	share_text: MIB.text(MIB.share(t)) == MIB.text(MIB.share(json(t))),
	list: sprintf('%J', MIB.list(t)) == sprintf('%J', MIB.list(json(t))),
	cached_head: (MIB.cached({ root: '/sbx', cache: null }) == null),
	not_a_doc: MIB.share('{ "x": 1 }') == null && MIB.text('nonsense') == null && MIB.list('[ ]') == null,
	mes: length(d.mib.mes),
}));
"""


def check_stream(r, a):
    """TASKS #636 (W822): the producer builds the document as TEXT one ME at a time and share() / text() / list() read a text one
    ME at a time — each must equal the OBJECT path (the pre-W822 semantics, still the API for an object): the whole document
    (%J of the parsed text), the sharing copy, the English text of both, the list. On the tables and r599_daniil_veip
    scenarios (table rows, history, refusals) through omcid's API."""
    for n in ('tables', 'r599_daniil_veip'):
        sc = scen(n)
        b = Box(a, 'stream_' + n)
        try:
            b.scenario(sc); b.serve(sc)
            open(b.p('tmp/stream.uc'), 'w').write(STREAM_UC)
            rc, out, err, _ = b.run(['/usr/bin/ucode', '-L', '/usr/lib/ucode', '/tmp/stream.uc'])
        finally:
            b.stop()
        d = jl(out) or {}
        r.ok(rc == 0 and d.get('complete') and d.get('mes', 0) > 50 and all(d.get(k) for k in
             ('doc', 'share', 'text', 'share_text', 'list', 'cached_head', 'not_a_doc')),
             'stream %s: the text path == the object path (document, share, text, list; a non-document refused)' % n,
             'rc %s %s %s' % (rc, out[-400:], err[-400:]))


MEM_ADMIT = os.path.join(NG, 'src/assist/mem_admit.uc')
MEM_TOOLS = ('src/mib/omci_mib.uc', 'src/assist/omci_assist.uc')   # (omci_model: deleted by TASKS #672)


def check_mem_rule(r, a):
    """TASKS #636 (W822): the on-demand tools' memory rule — ONE mem_admit.uc that the tools (omci_mib, omci_assist) load first, none with a copy of its own (#658 W910); and, run: a tool waits for the heavy lock another holds,
    waits for memory when MemAvailable is low and then runs anyway"""
    import threading
    bad = []
    for p in MEM_TOOLS:
        t = open(os.path.join(NG, p)).read()
        if 'function mem_admit' in t or "/mem_admit.uc')()('" not in t:
            bad.append(p)
    r.ok(not bad and os.path.isfile(MEM_ADMIT), 'mem rule: the tools load mem_admit.uc and carry no copy of it', ', '.join(bad))
    sc = scen('dangling')
    b = Box(a, 'memrule')
    try:
        b.scenario(sc); b.serve(sc)
        open(b.p('tmp/low_meminfo'), 'w').write('MemTotal:  58464 kB\nMemAvailable:   9000 kB\n')
        lk = ['OMNG_HEAVY_LOCK=/tmp/heavy.lock']
        base = ['/usr/bin/omci_mib', '--json', '--no-cache', '--root', '/sbx']
        hold = threading.Thread(target=lambda: b.run(['/bin/busybox', 'flock', '-x', '/tmp/heavy.lock', '/bin/busybox', 'sleep', '6']))
        hold.start()
        time.sleep(2.5)                                   # the holder has the lock (qemu start-up included)
        rc1, o1, e1, dt1 = b.run(lk + base)
        hold.join()
        rc3, o3, e3, dt3 = b.run(lk + ['OMNG_MEMINFO=/tmp/low_meminfo', 'OMNG_MEM_WAIT_S=2'] + base)
        # W1436 part MEM: a BACKGROUND run (the logger's: OMNG_MEM_BACKGROUND=1) still short after the wait does not run (exit 6);
        # with enough memory it runs as any other
        open(b.p('tmp/ok_meminfo'), 'w').write('MemTotal:  58464 kB\nMemAvailable:  20000 kB\n')
        bg = ['OMNG_MEM_BACKGROUND=1', 'OMNG_MEM_WAIT_S=1']
        rc4, o4, e4, dt4 = b.run(lk + bg + ['OMNG_MEMINFO=/tmp/low_meminfo'] + base)
        rc5, o5, e5, dt5 = b.run(lk + bg + ['OMNG_MEMINFO=/tmp/ok_meminfo'] + base)
    finally:
        b.stop()
    r.ok(rc1 == 0 and 'waiting for another omci tool to finish' in e1 and dt1 >= 2.5 and (jl(o1) or {}).get('mib', {}).get('complete'),
         'mem rule: a tool waits for the heavy lock another process holds, then builds', 'rc %s %.1f s %s' % (rc1, dt1, e1[-300:]))
    r.ok(rc3 == 0 and 'waiting for memory (MemAvailable 9000 kB' in e3 and 'running anyway' in e3 and dt3 >= 2 and
         (jl(o3) or {}).get('mib', {}).get('complete'),
         'mem rule: MemAvailable below 14 MiB -> waits OMNG_MEM_WAIT_S, then runs anyway', 'rc %s %.1f s %s' % (rc3, dt3, e3[-300:]))
    r.ok(rc4 == 6 and not o4.strip() and 'not run: the unit is short of memory (MemAvailable 9000 kB after 1 s' in e4
         and 'running anyway' not in e4,
         'mem rule: a background run (OMNG_MEM_BACKGROUND=1) still below 14 MiB after the wait does not run: exit 6, nothing printed',
         'rc %s %.1f s out %r err %s' % (rc4, dt4, o4[:200], e4[-300:]))
    r.ok(rc5 == 0 and 'waiting for memory' not in e5 and (jl(o5) or {}).get('mib', {}).get('complete'),
         'mem rule: a background run with enough memory runs as any other', 'rc %s %.1f s %s' % (rc5, dt5, e5[-300:]))


# TASKS #636 (W822): the producer's PEAK on the biggest tester MIB — anime4000's multi-VLAN VEIP MIB (225 MEs, a 290 KB document)
# with its own OMCI recording (the ring's last 1023 records) — every output mode, through the pipe and through the API. The
# producer held the whole MIB as ucode objects until W822: 5.4-8.3 MB anon here (6.1 MB measured by the spare's OOM killer on
# 2026-10-18); one ME at a time it is 2.6-3.2 MB. PEAK_MAX_KB is the regression bound (guest anonymous memory under qemu, 4 KiB
# pages: the unit's 16 KiB pages add ~10-15 %).
PEAK_DOC = os.path.join(TOP, 'port_scoping/tester_logs/2026-10-13_anime4000_veip_multivlan/run-mib.scrubbed.txt')
PEAK_TRACE = os.path.join(TOP, 'port_scoping/tester_logs/2026-10-13_anime4000_veip_multivlan/run-omci_trace.scrubbed.txt')
PEAK_MAX_KB = 4608
PEAK_MODES = [('--build',), ('--json',), ('--text',), ('--list',), ('--share', '--json'), ('--share', '--text')]


def scenario_from_tester(docpath, tracepath, template='data_1v_8q.ini'):
    """a scenario from a tester's logger report: the MIB of its LAST (largest) mib.json collection (a value the logger blanked
    -> zeros of the attribute's width) and the recording's last 1023 records, as the omci_trace CLI prints them"""
    t = open(docpath).read()
    d = json.loads(max((l for l in t.splitlines() if l.startswith('{"schema"')), key=len))
    desc = json.load(open(os.path.join(DESC_T, 'omcid751_me.json')))['classes']
    hexsp = lambda r: ' '.join(r[k:k + 2] for k in range(0, len(r), 2))
    mib = []
    for me in d['mib']['mes']:
        attrs = {}
        for n, v in me['attrs'].items():
            if v.get('rows') is not None:
                attrs[n] = [hexsp(x) for x in v['rows']]
            elif v.get('raw') and all(c in '0123456789abcdef' for c in v['raw']):
                attrs[n] = hexsp(v['raw'])
            else:
                sz = next((x['size'] for x in (desc.get(str(me['class'])) or {}).get('attrs', []) if str(x['n']) == n), 1)
                attrs[n] = ' '.join(['00'] * sz)
        mib.append([me['class'], me['inst'], attrs])
    recs, cur = {}, None
    for l in open(tracepath).read().splitlines():
        if l.startswith('#') and len(l) > 1 and l[1].isdigit():
            cur = recs.setdefault(int(l[1:l.index(' ')]), [])
            cur.clear()
            cur.append(l)
        elif l.startswith('      ') and cur is not None:
            cur.append(l)
        else:
            cur = None
    seqs = sorted(recs)[-1023:]
    trace = ('# omci_trace: %d record(s) shown, %d written since the ring was created (it holds the last 1023), 0 skipped (being '
             'written or overwritten); recording ON\n' % (len(seqs), seqs[-1] if seqs else 0)) + \
        ''.join('\n'.join(recs[q]) + '\n' for q in seqs)
    return {'about': 'the biggest tester MIB (W822 peak)', 'hidden': [], 'mib': mib, 'ngd': {'resets': 1},
            'template': template, 'trace': trace}


def check_peak(r, a):
    from ubus_box import UbusBox
    from guest_peak import run_peak, selftest
    # W910: the instrument first — a sample is two smaps reads with the same layout (one read can count a moved block twice)
    r.ok(selftest() == 0, 'guest_peak selftest: a torn smaps read is never a sample', 'see the FAIL lines above')
    sc = scenario_from_tester(PEAK_DOC, PEAK_TRACE)
    print('producer peak on the biggest tester MIB (%d MEs, %d recording lines): guest anon / RSS kB under qemu, bound %d kB' % (
        len(sc['mib']), sc['trace'].count('\n'), PEAK_MAX_KB))
    for src in ('ubus',):
        b = Box(a, 'peak_' + src)
        ub = None
        try:
            b.scenario(sc); b.serve(sc)
            if src == 'ubus':
                ub = UbusBox(b.root, a.root)
                ub.start(API_METHODS, {'dump': api_dump_for(sc)})
            for m in PEAK_MODES:
                c, env = b.cmd(['/usr/bin/omci_mib'] + list(m) + ['--root', '/sbx', '--no-cache'])
                res = run_peak(c, env=env, preexec_fn=pdeathsig)
                print('  %-5s %-16s anon %5d  rss %5d  (%d samples, %d torn, %.1f s, rc %s)' % (src, ' '.join(m),
                      res['peak_anon_kb'], res['peak_rss_kb'], res['samples'], res['torn'], res['secs'], res['rc']))
                r.ok(res['rc'] == 0 and res['samples'] > 0 and 0 < res['peak_anon_kb'] <= PEAK_MAX_KB,
                     'peak %s %s: anon %d kB <= %d kB' % (src, ' '.join(m), res['peak_anon_kb'], PEAK_MAX_KB),
                     'rc %s samples %d %s' % (res['rc'], res['samples'], res['err'][-300:]))
        finally:
            if ub: ub.stop()
            b.stop()


def check_share_list(r, a):
    sc = scen('secrets')
    can = list(sc['canaries'].values())
    pats = can + [c.encode().hex() for c in can]
    b = Box(a, 'share')
    try:
        b.scenario(sc); b.serve(sc)
        rc1, full, e1, _ = b.mib('--no-cache')
        rc2, shared, e2, _ = b.mib('--no-cache', '--share')
        rc3, lst, e3, _ = b.mib('--no-cache', fmt='--list')
        rc4, stxt, e4, _ = b.mib('--no-cache', '--share', fmt='--text')
    finally:
        b.stop()
    r.ok(rc1 == 0 and all(p in full for p in sc['canaries'].values()), 'share: the full document keeps every value (nothing blanked)',
         [p for p in sc['canaries'].values() if p not in full])
    leak = [p for p in pats if p in shared or p in stxt]
    r.ok(rc2 == 0 and rc4 == 0 and not leak, 'share: no canary (text or hex) in the sharing copy (JSON and text)', leak)
    d = jl(shared) or {}
    unm = ['%d/%d:%s' % (m['class'], m['inst'], n) for m in d.get('mib', {}).get('mes', []) for n, x in m['attrs'].items()
           if (x.get('class') != 'diagnostic' or x.get('secret')) and (x.get('raw') is not None or x.get('v') is not None or x.get('rows'))]
    r.ok(d.get('mib', {}).get('shared') is True and not unm, 'share: every personal / secret value of the sharing copy is masked', unm[:6])
    kept = sum(1 for m in d.get('mib', {}).get('mes', []) for x in m['attrs'].values() if x.get('class') == 'diagnostic' and x.get('raw') is not None)
    r.ok(kept > 500, 'share: the diagnostic values stay (%d)' % kept)
    hist = [x['text'] for m in d.get('mib', {}).get('mes', []) for h in m['history'] for x in h['attrs'] + h.get('reply', [])
            if x.get('class') != 'diagnostic' and not x['text'].endswith('= [masked]')]
    r.ok(not hist, 'share: the recording\'s personal / secret lines are masked', hist[:4])
    l = jl(lst) or {}
    r.ok(rc3 == 0 and not [p for p in pats if p in lst] and l.get('mib', {}).get('list_only') is True and
         all(set(m) == {'class', 'inst', 'origin', 'upload', 'error'} for m in l['mib']['mes']),
         'list: class / inst / origin / upload / error per ME, no value, no canary')
    se = schema_errors(d) + schema_errors(l)
    r.ok(d and l and not se, 'share/list: both conform to the status schema (tool mib)', se[:4])
    # TASKS #523: the no-consent strip of the FULL document (the logger's path) keeps the structure and drops every canary;
    # with consent it keeps the personal values and still drops every secret one
    full_d = jl(full) or {}
    nc = json.dumps(sc_mod().strip_personal(_envelope_order(full_d), 'mib'))
    ck = json.dumps(sc_mod().strip_personal(_envelope_order(full_d), 'mib', True))
    sec_can = [sc['canaries'][k] for k in SECRET_CANARIES]
    r.ok(full_d and not [p for p in pats if p in nc] and nc.count('"raw"') > 500,
         'strip (no consent): no canary, the diagnostic values kept (%d raw)' % nc.count('"raw"'), [p for p in pats if p in nc])
    per_can = [sc['canaries'][k] for k in PERSONAL_CANARIES]
    r.ok(full_d and not [p for p in sec_can + [c.encode().hex() for c in sec_can] if p in ck] and
         all(c in ck or c.encode().hex() in ck for c in per_can),
         'strip (consent, D38): every personal canary kept (OLT-G identity, IP host name, large string), no credential canary',
         ([p for p in sec_can if p in ck], [p for p in per_can if p not in ck and p.encode().hex() not in ck]))


# the secrets scenario's canaries that sit in CREDENTIAL values (ME 148/65530, ONU-G 3/11, W813 the circuit pack's 3): the
# status-json document's canaries. PERSONAL ones — `olt` the OLT-G equipment id, and (D38, W815) `host` the IP host's host
# name (134/15) and `lstr` the large string (157/2) — are not secret, which the validator rightly reports anywhere
SECRET_CANARIES = ('cpsn', 'loid', 'lpwd', 'pass', 'serial', 'user')
PERSONAL_CANARIES = ('olt', 'host', 'lstr')


def status_json(a, out_dir):
    """TASKS #523: the secrets scenario's REAL document (omci_mib --json, the producer's bytes) for test-status-json"""
    res = run_scenario(a, 'secrets', tag='status_json')
    if res['rc'] != 0 or not res['doc']:
        print('mib_test: BROKEN PROBE: the secrets scenario produced no document (rc %s) %s' % (res['rc'], res['err'][-300:]))
        return 2
    d = os.path.join(out_dir, 'mib')
    os.makedirs(d, exist_ok=True)
    open(os.path.join(d, 'mib.json'), 'w').write(res['out'])
    open(os.path.join(d, 'mib.canaries'), 'w').write(''.join(res['sc']['canaries'][k] + '\n' for k in SECRET_CANARIES))
    print('mib_test: wrote %s/mib.json (%d bytes, %d MEs) + mib.canaries (%d)' % (d, len(res['out']), len(res['doc']['mib']['mes']),
                                                                              len(SECRET_CANARIES)))
    return 0


def dead_pid():
    for p in range(4194000, 4000, -1):
        if not os.path.exists('/proc/%d' % p): return p


def check_cache(r, a):
    name = 'r599_daniil_veip'
    sc = scen(name)
    b = Box(a, 'cache')
    cache = b.p('sbx/var/run/omci-ng/mib.json')
    dump = api_dump_for(sc)
    try:
        b.scenario(sc); b.serve(sc)
        os.makedirs(os.path.dirname(cache), exist_ok=True)       # W1038: an older writer's 0644 temp (O_TRUNC would keep its mode)
        with open(cache + '.tmp', 'w') as f:
            f.write('stale\n')
        os.chmod(cache + '.tmp', 0o644)
        rc1, o1, e1, _ = b.mib()
        b.ub.clear_calls()
        rc2, o2, e2, _ = b.mib()
        n2 = [c['m'] for c in b.calls()]
        d1, d2 = jl(o1) or {}, jl(o2) or {}
        r.ok(rc1 == 0 and d1.get('mib', {}).get('cached') is False and os.path.exists(cache) and
             open(cache + '.key').read().strip() == d1['mib']['cache_key'], 'cache: the first run builds mib.json and mib.json.key')
        # W1038: mib.json holds class-secret values — root-only, 0600 (STATUS_SCHEMA §1 "Modes")
        md = os.stat(cache).st_mode & 0o777 if os.path.exists(cache) else None
        r.ok(md == 0o600, 'cache: mib.json is root-only (0600), over an older 0644 temp', 'mode %s' % (oct(md) if md is not None else None))
        r.ok(rc2 == 0 and d2.get('mib', {}).get('cached') is True and n2 == ['mib.state'],
             'cache: a second run reuses it with ONE mib.state', 'cached %s, calls %s' % (d2.get('mib', {}).get('cached'), n2))
        rk, ok_, _, _ = b.run(['/usr/bin/omci_mib', '--key', '--root', '/sbx'])
        r.ok(rk == 0 and ok_.strip().endswith(' cached'), 'cache: --key rc 0 "cached"', ok_)
        # what moves the key, one at a time
        def rebuilt(what):
            rc, o, e, _ = b.mib()
            d = jl(o) or {}
            return rc == 0 and d.get('mib', {}).get('cached') is False
        b.ub.state({'dump': dict(dump, seq=1)})
        rk, ok_, _, _ = b.run(['/usr/bin/omci_mib', '--key', '--root', '/sbx'])
        r.ok(rk == 1 and ok_.strip().endswith(' stale'), 'cache: --key rc 1 "stale" after the MIB moved (seq)', ok_)
        r.ok(rebuilt('seq'), 'cache: a moved MIB state rebuilds')
        rc, o, e, _ = b.mib('--force')
        r.ok(rc == 0 and (jl(o) or {}).get('mib', {}).get('cached') is False, 'cache: --force rebuilds')
        # the lock
        ld = b.p('sbx/var/run/omci-ng/mib.lock')
        os.makedirs(ld, exist_ok=True); open(ld + '/pid', 'w').write('%d\n' % os.getpid())     # a live process: this test
        st = os.stat(cache).st_mtime_ns
        rc, o, e, _ = b.mib('--force')
        r.ok(rc == 4 and os.stat(cache).st_mtime_ns == st and os.path.isdir(ld), 'lock: a live build\'s lock -> rc 4, nothing written',
             'rc %s' % rc)
        os.makedirs(ld, exist_ok=True)
        open(ld + '/pid', 'w').write('%d\n' % dead_pid())   # a pid no process has: a crashed build
        os.utime(ld, (time.time() - 60, time.time() - 60))
        rc, o, e, _ = b.mib('--force')
        r.ok(rc == 0 and os.stat(cache).st_mtime_ns != st and not os.path.exists(ld), 'lock: a stale lock is taken over and released')
    finally:
        b.stop()


# TASKS #632 step 3 (W830, 2026-10-20): RETIRED — check_gate (W760: omci_pipe's MIB-quiet gate refusing a read: exit 5, the
# previous document, omcid not asked, a reset DURING a dump stopping it) and two of its mutants ('gate refusal read as no MIB',
# 'gate: dump goes on after a reset'): their subject left mib.uc with the gate (omci_pipe never exits 75: OUR omcid serves its
# pipe and its OMCI in one thread — api_xdiff's A3 race). 'previous document not served' guards settling_doc(), which the API
# path keeps: re-aimed to api_cache. PROCESS 13: kept here, never silently dropped.
RETIRED_MUTANTS = ('gate refusal read as no MIB', 'gate: dump goes on after a reset')


def check_coverage(r, a):
    sc = scen('r599_daniil_veip')
    lines = [l for l in sc['trace'].split('\n') if l and not re.match(r'#[1-4] ', l)]
    lines[0] = re.sub(r'shown, \d+ written', 'shown, 5000 written', lines[0])        # the ring wrapped: 5000 written, 1023 held
    sc['trace'] = '\n'.join(lines) + '\n'
    b = Box(a, 'coverage')
    try:
        b.scenario(sc); b.serve(sc)
        rc, o, e, _ = b.mib('--no-cache')
    finally:
        b.stop()
    d = jl(o) or {}
    s = d.get('mib', {})
    m48, m47 = me_of(d, '48/22785') if d else None, me_of(d, '47/22785') if d else None
    r.ok(rc == 0 and s.get('recording', {}).get('complete') is False and m48 and m48['origin'] == 'unknown' and m47 and m47['origin'] == 'olt',
         'coverage: a wrapped recording without the MIB reset -> omcid\'s own MEs are "unknown", the OLT\'s creates still "olt"',
         '%s %s %s' % (s.get('recording'), m48 and m48['origin'], m47 and m47['origin']))


def check_omng(r, a):
    """`omng mib …` is omci_mib: the applet execs /usr/bin/omci_mib with the same arguments"""
    if not a.omng_bin or not os.path.exists(a.omng_bin):
        return r.ok(False, 'omng: no omng binary (--omng-bin)', a.omng_bin)
    sc = scen('dangling')
    b = Box(a, 'omng')
    os.makedirs(b.p('usr/sbin'), exist_ok=True)
    shutil.copy(a.omng_bin, b.p('usr/sbin/omng'))
    try:
        b.scenario(sc); b.serve(sc)
        rc1, o1, e1, _ = b.run(['/usr/sbin/omng', 'mib', '--json', '--no-cache', '--root', '/sbx'])
        rc2, o2, e2, _ = b.run(['/usr/bin/omci_mib', '--json', '--no-cache', '--root', '/sbx'])
        rc3, o3, e3, _ = b.run(['/usr/sbin/omng', 'mib', '--bogus'])
        os.unlink(b.p('usr/bin/omci_mib'))
        rc4, o4, e4, _ = b.run(['/usr/sbin/omng', 'mib', '--json'])
    finally:
        b.stop()
    strip = lambda d: (d or {}).get('mib', {}).get('mes')
    r.ok(rc1 == 0 and strip(jl(o1)) is not None and strip(jl(o1)) == strip(jl(o2)), '`omng mib --json` == `omci_mib --json`', e1[-300:])
    r.ok(rc3 == 3 and 'usage: omci_mib' in e3, '`omng mib --bogus` -> omci_mib\'s usage, rc 3', 'rc %s %s' % (rc3, e3[-200:]))
    r.ok(rc4 == 2 and 'not installed' in e4, '`omng mib` without omci_mib -> rc 2 (BROKEN PROBE)', 'rc %s %s' % (rc4, e4[-200:]))


def check_broken(r, a):
    b = Box(a, 'broken')
    rc, out, err, _ = b.mib('--no-cache')
    d = jl(out) or {}
    r.ok(rc == 2 and d.get('mib', {}).get('complete') is False and d['mib']['errors'][0]['code'] == 'api.state',
         'broken: no ubusd -> rc 2, complete=false, errors[0].code api.state', 'rc %d %s %s' % (rc, out[:200], err[-300:]))
    rc, out, err, _ = b.run(['/usr/bin/omci_mib', '--bogus'])
    r.ok(rc == 3 and 'unknown argument --bogus' in err, 'usage: an unknown argument -> rc 3, named', 'rc %d %s' % (rc, err[-200:]))
    for h in ('--help', '-h'):    # W855: the help on stdout, rc 0 (it was a usage error, rc 3)
        rc, out, err, _ = b.run(['/usr/bin/omci_mib', h])
        r.ok(rc == 0 and out.startswith('usage: omci_mib') and not err.strip(), 'usage: %s -> rc 0, the usage on stdout' % h,
             'rc %d %s %s' % (rc, out[:100], err[-200:]))
    rc, out, err, _ = b.run(['/usr/bin/omci_mib', '--key', '--force'])
    r.ok(rc == 3, 'usage: --key with --force -> rc 3', 'rc %d' % rc)


# ------------------------------------------------------------------- TASKS #632 N1.2: the API path (OUR omcid's ubus API)
# The same scenarios through the image's ubusd and a scripted `omcid` object (omci-utils-ng tools/fake_omcid_ubus.uc, started
# by tools/ubus_box.py in the box) serving the SAME ME data as mib.dump (fake_mib.api_dump: the structured renderer of what the
# text fake prints; the stock2 capture through fake_mib's reference text parser). DESIGN_N1 §4 N1.2 (i): mib.json byte-equal
# with the pipe's except the fields N1.2 declares.
API_METHODS = ['status', 'mib.state', 'mib.dump', 'me.get', 'reload', 'reregister']
# the fields N1.2 declares changed (STATUS_SCHEMA §17): the key (the generation pair instead of the md hash), what the reading
# cost (api_calls / api_pages beside pipe_calls / pipe_rounds = 0), the source; and the clocks every run moves
API_DECLARED = ('built_s', 'build_ms', 'phase_ms')     # (#658 W910: both routes read the API — only the clocks move)


def api_dump_for(sc):
    if sc.get('replay'):
        return fake_mib.Replay(FIX).api()
    desc = json.load(open(os.path.join(DESC_T, 'omcid751_me.json')))
    m = MibFake(sc, desc)
    return m.api(m.hidden)


def run_api(a, name, sc=None, extra=(), state=None, methods=None, mib_src=None, tag=None, obj='omcid'):
    """omci_mib --json with the fake omcid object up AND the text fake on the pipe (so a pipe request shows in `reqs`):
    {rc, doc, calls, reqs, ...}"""
    sc = sc if sc is not None else scen(name)
    if mib_src is None:
        mib_src = getattr(a, 'mutant_src', None)
    b = Box(a, (tag or name) + '_api', mib_src)
    try:
        b.scenario(sc)
        b.serve(sc, state=state, methods=methods, obj=obj)
        rc, out, err, dt = b.mib('--no-cache', *extra)
        return {'rc': rc, 'doc': jl(out), 'out': out, 'err': err, 'dt': dt, 'calls': b.calls(), 'reqs': b.requests(), 'sc': sc}
    finally:
        b.stop()


ORACLE_UC = r"""'use strict';
// THE ORACLE (#658 W910): omcid's TEXT through fifo_pipe.sh (beside this file) -> the parser the model had until W910 -> a mib.dump
const O = loadfile('/tmp/pipe_oracle.uc')();
const d = O.dump({ pipe: '/usr/sbin/omci_pipe' });
delete d.pipe_calls;
print(sprintf('%J\n', d));
"""


def run_oracle(a, name, sc=None, mib_src=None, tag=None):
    """THE ORACLE ROUTE: the scenario's TEXT (fake_mib.py) read through fifo_pipe.sh by pipe_oracle.uc into a dump, served
    on the box's ubusd, omci_mib --json on it: {rc, doc, calls, reqs, ...}"""
    sc = sc if sc is not None else scen(name)
    b = Box(a, (tag or name) + '_oracle', mib_src)
    try:
        b.scenario(sc)
        b.serve(sc)
        shutil.copy(os.path.join(MODEL_T, 'pipe_oracle.uc'), b.p('tmp/pipe_oracle.uc'))
        open(b.p('tmp/oracle.uc'), 'w').write(ORACLE_UC)
        rc0, o0, e0, _ = b.run(['/usr/bin/ucode', '/tmp/oracle.uc'])
        dump = jl(o0)
        if not isinstance(dump, dict) or dump.get('error'):
            return {'rc': rc0 or 2, 'doc': None, 'out': o0, 'err': e0 + str(dump), 'calls': [], 'reqs': b.requests(), 'sc': sc}
        reqs = b.requests()
        b.ub.state({'dump': dump})
        b.ub.clear_calls()
        rc, out, err, dt = b.mib('--no-cache')
        return {'rc': rc, 'doc': jl(out), 'out': out, 'err': err, 'dt': dt, 'calls': b.calls(), 'reqs': reqs, 'sc': sc}
    finally:
        b.stop()


def norm_doc(d, gone=False):
    """a document without the clocks (API_DECLARED); gone: a `me.gone` ME taken out (no route produces one since W910)"""
    d = json.loads(json.dumps(d))
    for k in ('pid', 'uptime_s', 'updated_s'):
        d.pop(k, None)
    s = d.get('mib') or {}
    for k in API_DECLARED:
        s.pop(k, None)
    if gone:
        bad = [m for m in s.get('mes', []) if (m.get('error') or '').startswith('listed by md but meg says')]
        s['mes'] = [m for m in s.get('mes', []) if m not in bad]
        s['errors'] = [e for e in s.get('errors', []) if e.get('code') != 'me.gone']
        if s.get('me_count') is not None:
            s['me_count'] -= len(bad)
        for m in bad:
            s['counts'][m['origin']] -= 1
    return d


def first_diff(x, y, path=''):
    if type(x) != type(y):
        return '%s: %r != %r' % (path, x, y)
    if isinstance(x, dict):
        for k in sorted(set(x) | set(y)):
            if k not in x or k not in y:
                return '%s.%s: only in %s' % (path, k, 'pipe' if k in x else 'api')
            d = first_diff(x[k], y[k], path + '.' + str(k))
            if d:
                return d
        return None
    if isinstance(x, list):
        if len(x) != len(y):
            return '%s: %d items != %d' % (path, len(x), len(y))
        for i, (p, q) in enumerate(zip(x, y)):
            d = first_diff(p, q, '%s[%d]' % (path, i))
            if d:
                return d
        return None
    return None if x == y else '%s: %r != %r' % (path, x, y)


def api_twin_problems(oracle, api):
    """the oracle route's document against the scenario run's (fake_mib.py's own dump), both read by omci_mib on the API"""
    bad = []
    if oracle['rc'] != 0 or not oracle['doc']:
        return ['the oracle route failed: rc %s %s' % (oracle['rc'], oracle['err'][-400:])]
    if api['rc'] != 0 or not api['doc']:
        return ['the API build failed: rc %s %s' % (api['rc'], api['err'][-400:])]
    if not oracle['reqs'] or [q for q in oracle['reqs'] if not re.fullmatch(r'md|meg \d+ \d+', q)]:
        bad.append('the oracle sent %s (want md / meg only)' % oracle['reqs'][:3])
    d = first_diff(norm_doc(oracle['doc']), norm_doc(api['doc']))
    if d:
        bad.append('mib.json: the oracle route differs from fake_mib.py\'s dump: %s' % d[:600])
    se = schema_errors(api['doc'])
    if se:
        bad.append('not the status schema\'s shape (tool mib): %s' % se[:4])
    return bad


def check_api_twin(r, a, rows):
    names = sorted(rows)
    res = test_slots.pmap(lambda n: (n, run_oracle(a, n)), names, rss_mb=300, label='mib_test oracle')
    for n, oracle in res:
        bad = api_twin_problems(oracle, rows[n])
        r.ok(not bad, 'api twin %s: omcid\'s TEXT through the oracle -> the same mib.json as fake_mib.py\'s dump (but the clocks)' % n,
             '; '.join(bad))


def check_api_cache(r, a):
    """the API path's key: a cache hit is ONE mib.state; a moved seq / gen rebuilds; quiet_ms < 15 s =
    settling (exit 5, the previous document, no dump); `busy` asked again; a paging the MIB moves under restarted, one that never
    settles = api.changed"""
    from ubus_box import UbusBox
    name = 'r599_daniil_veip'
    sc = scen(name)
    b = Box(a, 'api_cache', getattr(a, 'mutant_src', None))
    ub = UbusBox(b.root, a.root)
    cache = b.p('sbx/var/run/omci-ng/mib.json')
    dump = api_dump_for(sc)
    try:
        b.scenario(sc)
        ub.start(API_METHODS, {'dump': dump})
        rc1, o1, e1, _ = b.mib()
        d1 = (jl(o1) or {}).get('mib', {})
        ub.clear_calls()
        rc2, o2, e2, _ = b.mib()
        d2 = (jl(o2) or {}).get('mib', {})
        r.ok(rc1 == 0 and d1.get('cached') is False and os.path.exists(cache) and open(cache + '.key').read().strip() == d1.get('cache_key'),
             'api cache: the first run builds mib.json and its key', e1[-300:])
        r.ok(rc2 == 0 and d2.get('cached') is True and [c['m'] for c in ub.calls()] == ['mib.state'],
             'api cache: a second run is ONE mib.state (no dump, no process)', [c['m'] for c in ub.calls()])

        def rebuilt(state):
            ub.state(state)
            rc, o, e, _ = b.mib()
            return rc == 0 and (jl(o) or {}).get('mib', {}).get('cached') is False
        d_seq = dict(dump, seq=1)
        r.ok(rebuilt({'dump': d_seq}), 'api cache: a moved seq rebuilds (a Set of ours or the OLT\'s, MIB data sync or not)')
        r.ok(not rebuilt({'dump': d_seq}), 'api cache: the same (gen, seq) is a hit')
        r.ok(rebuilt({'dump': dict(dump, gen=2)}), 'api cache: a new gen rebuilds (a MIB build)')
        rk, ok_, _, _ = b.run(['/usr/bin/omci_mib', '--key', '--root', '/sbx'])
        r.ok(rk == 0 and ok_.strip().startswith('g2.0:') and ok_.strip().endswith(' cached'), 'api cache: --key rc 0 "g2.0:… cached"', ok_)
        before = open(cache, 'rb').read()
        ub.state({'dump': dict(dump, gen=3), 'mib_state': {'quiet_ms': 3000}})
        ub.clear_calls()
        rc5, o5, e5, _ = b.mib()
        s5 = (jl(o5) or {}).get('mib', {})
        r.ok(rc5 == 5 and s5.get('settling') is True and s5.get('cached') is True and s5.get('stale') is True and
             s5.get('settle_ms') == 12000 and [c['m'] for c in ub.calls()] == ['mib.state'] and open(cache, 'rb').read() == before,
             'api cache: quiet_ms 3000 -> exit 5, the previous document (settling, settle_ms 12000), no dump, nothing written',
             'rc %s %s calls %s' % (rc5, {k: s5.get(k) for k in ('settling', 'cached', 'settle_ms')}, ub.calls()))
        # the MIB moves between the key's mib.state and the dump: the document names the DUMP's state (its key / seq), so the
        # next look finds it current
        ub.state({'dump': dict(dump, gen=3), 'seq_bump_after_state': True})
        ub.clear_calls()
        rc9, o9, e9, _ = b.mib('--force')
        s9 = (jl(o9) or {}).get('mib', {})
        rk9, ok9, _, _ = b.run(['/usr/bin/omci_mib', '--key', '--root', '/sbx'])
        r.ok(rc9 == 0 and (s9.get('key') or {}).get('seq') == 1 and (s9.get('cache_key') or '').startswith('g3.1:') and
             rk9 == 0 and ok9.strip().endswith(' cached'),
             'api cache: the MIB moved between mib.state and mib.dump -> the document is keyed by the dump (g3.1), --key: cached',
             (rc9, s9.get('cache_key'), rk9, ok9))
        ub.state({'dump': dict(dump, gen=4), 'busy': {'mib.dump': 2}})
        ub.clear_calls()
        rc6, o6, e6, _ = b.mib('--force')
        r.ok(rc6 == 0 and (jl(o6) or {}).get('mib', {}).get('complete') is True and
             [c['m'] for c in ub.calls()].count('mib.dump') == 3, 'api cache: mib.dump busy twice -> asked again, built',
             [c['m'] for c in ub.calls()])
        one = norm_doc(jl(o6) or {})
        ub.stop()
        ub.start(API_METHODS, {'dump': dict(dump, gen=4), 'page_max': 16384, 'seq_bump_after_pages': 1})
        rc7, o7, e7, _ = b.mib('--force')
        s7 = (jl(o7) or {}).get('mib', {})
        n_pages = [c['m'] for c in ub.calls()].count('mib.dump')
        paged = lambda d: {**d, 'mib': {k: v for k, v in d.get('mib', {}).items() if k not in ('api_calls', 'api_pages', 'cache_key', 'key')}}
        d7 = first_diff(paged(one), paged(norm_doc(jl(o7) or {})))
        r.ok(rc7 == 0 and s7.get('complete') is True and s7.get('api_pages', 0) > 2 and n_pages > s7.get('api_pages', 0) and not d7,
             'api cache: 16 KiB pages, the MIB moved after page 1 -> the paging restarted, the document == the one-page one',
             'rc %s pages %s calls %s %s' % (rc7, s7.get('api_pages'), n_pages, d7))
        ub.stop()
        ub.start(API_METHODS, {'dump': dict(dump, gen=4), 'page_max': 16384, 'seq_bump_every_page': True})
        rc8, o8, e8, _ = b.mib('--force', '--no-cache')
        s8 = (jl(o8) or {}).get('mib', {})
        r.ok(rc8 == 2 and s8.get('complete') is False and (s8.get('errors') or [{}])[0].get('code') == 'api.changed',
             'api cache: a MIB that moves under every page -> incomplete, error api.changed (4 tries)', 'rc %s %s' % (rc8, s8.get('errors')))
    finally:
        ub.stop()
        b.stop()


def check_api_fallback(r, a, rows):
    """#658 W910 (D1): an omcid WITHOUT the API (no method mib.state), none (no object omcid) and a mib.state that times out are each
    an error — rc 2, api.state, omcid's pipe never asked (the box serves it: a request would show)"""
    for label, kw in (('an omcid without mib.state', {'methods': ['reload', 'reregister']}),
                      ('no object omcid (not running)', {'methods': ['mib.state', 'mib.dump'], 'obj': 'not_omcid'}),
                      ('mib.state times out (ubus 7)', {'state': {'fail': {'mib.state': 7}}})):
        x = run_api(a, 'dangling', tag='fb%d' % len(label), **kw)
        s = (x['doc'] or {}).get('mib', {})
        r.ok(x['rc'] == 2 and s.get('complete') is False and (s.get('errors') or [{}])[0].get('code') == 'api.state' and not x['reqs'],
             'api absent: %s -> rc 2, error api.state, the pipe not asked' % label, (x['rc'], s.get('errors'), x['reqs'][:2]))


# (name, find, replace, check) — every mutant must make the named check fail
# the file every MUTANTS needle is in (check_mutants mutates mib.uc alone): mutant_needles.py judges them there, never in the tree
NEEDLES_IN = {'MUTANTS': 'src/mib/mib.uc'}
MUTANTS = [
    ('a secret class dropped', "'65530': true, '148': true, '250': true", "'65530': true, '250': true", 'secret_set'),
    # D38 (W815): the IP host (personal) made a credential again in the producer's copy alone
    ('a personal class made secret', "'65530': true, '148': true, '250': true", "'65530': true, '134': true, '148': true, '250': true", 'secret_set'),
    # W813: the circuit pack's serial (ME 6 attribute 3 = the GTC serial) — dropped from the producer's copy alone
    ("the circuit pack's serial not secret", ", '6': { '3': true } };", " };", 'secret_set'),
    # TASKS #523: the no-consent table is ONE table — a class made diagnostic here alone (the bridge's designated root, a MAC)
    ('d12 table drifts from the logger', "'46': { '1': true, '3': true }", "'46': { '1': true }", 'd12_table'),
    ('secret attrs not marked', "if (memo.secret) o.secret = true;", "if (false) o.secret = true;", 'secrets'),
    ('a cut attribute name without its full one (W860)', "if (ga[j + 1] != null) o.g988 = ga[j + 1];", "", 'scenario:real_stock2'),
    ('share keeps the raw bytes', "if (exists(a, 'raw')) a.raw = null;", "if (false) a.raw = null;", 'share'),
    ('share keeps history lines', "(a.secret || a['class'] != 'diagnostic') ?", "(false) ?", 'share'),
    ('list carries attributes', "push(out, { class: me.class, inst: me.inst, origin: me.origin, upload: me.upload, error: me.error != null }))",
     "push(out, { class: me.class, inst: me.inst, origin: me.origin, upload: me.upload, error: me.error != null, attrs: me.attrs }))", 'share'),
    ('unknown class read as diagnostic', "return (d === true || (d && !d[n])) ? 'diagnostic' : 'personal';", "return (d === true || !d || !d[n]) ? 'diagnostic' : 'personal';", 'share'),
    # (W1354 re-aimed: D40 made ONU-G 256/1, the maker code, diagnostic — its version 256/2 is the identity string it stays)
    ('identity string read as diagnostic', "'256': { '2': true, '3': true, '10': true, '11': true }", "'256': { '3': true, '10': true, '11': true }", 'secrets'),
    # #658 W910 (D1): no API answer is never read as a key (the old pipe fallback's place)
    ('an unanswered mib.state read as a key', "if (s.reply && s.reply.ok === true) return key_api(opts, ctx, s.reply);",
     "if (true) return key_api(opts, ctx, s.reply ?? {});", 'api_fallback'),
    ('no lock', "if (opts.lock !== false && !lock_take(opts)) {", "if (false) {", 'cache'),
    # W1038: the document's mode (the open's perm alone keeps a stale temp's mode — the chmod is the one that holds)
    ('mib.json world-readable', "\tif (!fs.chmod(tmp, 0600)) { f.close(); fs.unlink(tmp); return false; }\n", "", 'cache'),
    ('stale lock never taken', "if (lock_pid(opts)) return false;", "return false;", 'cache'),
    # W986: the Service Map's LOCAL instances are the module's MEs (origin ours) and part of the key
    ('the overlay\'s LOCAL MEs not ours', "if (local[kk] != null) { o = 'ours';", "if (false) { o = 'ours';", 'scenario:tables'),
    ('LOCAL entries read from every overlay op', "o.op == 'local' && type(o['class']) == 'int'", "type(o['class']) == 'int'", 'scenario:tables'),
    ('the key ignores the LOCAL MEs', "let ours = join(',', sort(keys(local))) + '|';", "let ours = '|';", 'scenario:tables'),
    ('injected creates read as the OLT\'s', "r.injected = index(l, '[not sent: the answer') > 0;", "r.injected = false;", 'scenario:r599_wacke_veip'),
    ('OLT creates ignored', "if (after(e) && e.action == 4 && e.from == 'olt'", "if (false && e.action == 4 && e.from == 'olt'", 'scenario:r599_daniil_veip'),
    ('same-id link of ME 84 dropped', "const SAME_ID = { '84': [ 47 ], ", "const SAME_ID = { ", 'scenario:dangling'),
    ('TP type 11 not resolved', "const TP47 = { '1': 11, '3': 130, '4': 134, '5': 266, '6': 281, '11': 329 };", "const TP47 = { '1': 11, '3': 130, '4': 134, '5': 266, '6': 281 };", 'scenario:r599_daniil_veip'),
    ('dangling pointer kept as existing', "push(L, [ me.class, me.inst, n, to, ti, ex ]);", "push(L, [ me.class, me.inst, n, to, ti, 1 ]);", 'scenario:dangling'),
    # W1101 (TASKS #699): a pointer to an instance omcid stored is not dangling — only this omcid's, this set-up's, its writes
    ('a stored instance read as dangling', "ex = mes[tk] ? 1 : stored[tk] ? 2 : 0;", "ex = mes[tk] ? 1 : 0;", 'stored'),
    ('a stored same-id owner read as dangling', "if (hit == null) for (let s in same) if (stored[s + '/' + i])",
     "if (false) for (let s in same) if (stored[s + '/' + i])", 'stored'),
    # (W1354 re-aimed: since W1353 omcid_running() takes the document only when its pid is a running omcid)
    ('stored read from any omcid document', "if (ok && d.pid > 0 && is_omcid(d.pid)) return { pid: d.pid, doc: d.omcid };",
     "if (ok && d.pid > 0) return { pid: d.pid, doc: d.omcid };", 'stored'),
    # (part T18) the second half since W1408: persona.json is read only when its envelope pid is the running omcid's
    ('stored read from another omcid\'s persona.json', "pd.tool == 'omcid' && pd.pid == om.pid && type(pd.persona) == 'object'",
     "pd.tool == 'omcid' && type(pd.persona) == 'object'", 'stored'),
    ('stored entries of an earlier set-up kept', "\t\tif (lr != null && type(a.last_s) == 'int' && a.last_s < lr) continue;\n\t\tlet k = a['class']",
     "\t\tlet k = a['class']", 'stored'),
    ('a probe read as stored', "type(a.instance) != 'int' || !STORE_ACTS[a.action]) continue;", "type(a.instance) != 'int') continue;", 'stored'),
    ('stored instances not listed', "\t\tif (!mes[k]) push(sec.stored, stored[k]);", "\t\t;", 'stored'),
    ('downstream queue port read as T-CONT', "if (i & 0x8000) link(me, n, 262, id);", "link(me, n, 262, id);", 'scenario:real_stock2'),
    ('refusal of a missing ME read as existing', "for (let x in sec.refused) x.exists = !!mes[x.class + '/' + x.inst];", "for (let x in sec.refused) x.exists = true;", 'scenario:r599_wacke_veip'),
    ('requests and responses not paired', "if (e && !r.injected && e.class == r.cls && e.inst == r.inst) {", "if (false) {", 'scenario:r599_daniil_veip'),
    ('coverage always complete', "out.complete = out.reset_seq != null ||", "out.complete = true ||", 'coverage'),
    ('template value conversion: strings not NUL-padded', "while (n < size) { h += '00'; n++; }", "while (n < size) { h += '20'; n++; }", 'template'),
    ('omcid.json edits not applied (TASKS #619)', "\t\tmes = apply_edits(mes, tm.edits);", "\t\tmes = mes;", 'template_doc'),
    ('omcid.json added instances not applied (W866)', "\tif (type(ed.added) == 'array')\n\t\tfor (let v in ed.added) {",
     "\tif (false)\n\t\tfor (let v in ed.added) {", 'template_doc'),
    # r684 part MB2 (re-aimed from TASKS #629's ONU2-G read): the layout omcid's dump states not taken -> ME 336's 12
    # attributes judged against its first layout
    ('stated layout ignored', "else if (v.layout == 2 && t && t.a4)", "else if (false)", 'layout_stated'),
    # W1342 (TASKS #782): R / W / S / N are what the identity shows the OLT — never a layout error; the class row shows them
    ('layout check compares the whole property word', "td[3] == a.type &&\n\t\t\t\t    layout_props(td[2]) == layout_props(a.props)) {",
     "td[3] == a.type &&\n\t\t\t\t    td[2] == a.props) {", 'shown_props'),
    ('class row keeps the table\'s letters', "\t\t\tif (mm && mm.props != null) ca.props = mm.props;\n", "", 'shown_props'),
    ('not supported left out of the shown letters', "const SHOWN_PROPS = 'RWSN';", "const SHOWN_PROPS = 'RWS';", 'shown_props'),
    ('an invariant letter taken as shown', "const SHOWN_PROPS = 'RWSN';", "const SHOWN_PROPS = 'RWSNE';", 'shown_props'),
    # (W1354 re-aimed: since W1353 the /proc walk's omcid takes no document — one of another pid is not its)
    ('omcid.json read for any pid (TASKS #619)', "\t\treturn { pid, doc: null };", "\t\treturn { pid, doc: ok ? d.omcid : null };", 'template_doc'),
    ('template line hidden marker', "if (w[0] == '?') { hidden = true; w = slice(w, 1); }", "if (false) { hidden = true; w = slice(w, 1); }", 'scenario:r599_daniil_veip'),
    ('the reset not found', "{ out.reset_seq = r.seq; out.reset_t = r.t; }", "{ }", 'recording'),
    ('a [secret] line keeps its marker', "if (sec) s = substr(s, 0, length(s) - 9);", "", 'recording'),
    # W760's settling serves the previous document (since TASKS #632 step 3 only through the API's quiet_ms — re-aimed from the
    # retired gate check onto check_api_cache, whose quiet_ms 3000 case wants the previous document back)
    ('settling: previous document not served', "\tif (oh && oh.mib.version == VERSION && oh.mib.complete) {\n\t\toh.mib.cached = true;\n\t\toh.mib.stale = true;",
     "\tif (false) {\n\t\toh.mib.cached = true;\n\t\toh.mib.stale = true;", 'api_cache'),
    # TASKS #636 (W822): the document as text, one ME at a time
    ('text path: ME items joined without the separator', "function arr_text(items) { return length(items) ? '[ ' + join(', ', items) + ' ]' : '[ ]'; }",
     "function arr_text(items) { return length(items) ? '[ ' + join(',', items) + ' ]' : '[ ]'; }", 'stream'),
    ('text path: a shared ME not masked', "\t\t\tlet me = json(items[k]);\n\t\t\tshare_me(me);", "\t\t\tlet me = json(items[k]);", 'stream'),
    ('text path: the history spliced away', "if (me.history === HIST_MARK) t = splice(t, 'history', HIST_MARK, arr_text(hx.t));",
     "if (me.history === HIST_MARK) t = splice(t, 'history', HIST_MARK, '[ ]');", 'scenario:r599_daniil_veip'),
    ('recording: a record never paired at the next record line',
     "\t\t\tif (last) { pair(st, last); last = null; }\n\t\t\tif (index(l, ' uploads ME ') > 0) return;",
     "\t\t\tif (index(l, ' uploads ME ') > 0) return;", 'scenario:r599_daniil_veip'),
    # TASKS #632 N1.2: the API path (mib.uc) and its client + adapter (model.uc's until TASKS #672 moved them into mib.uc)
    # (W1224 put the literal 'x' in place of recipe.json's mtime, W1353 removed it: the needle follows the current format)
    ('api key ignores seq', "return sprintf('g%d.%d:%s', parts.gen, parts.seq,", "return sprintf('g%d.%d:%s', parts.gen, 0,", 'api_cache'),
    ('api settling ignored', "if (type(st.quiet_ms) == 'int' && st.quiet_ms < model().API_QUIET_MS) {",
     "if (false && st.quiet_ms < model().API_QUIET_MS) {", 'api_cache'),
    ('api upload ignored', "\t\tme.upload = rep.upload;", "\t\tme.upload = true;", 'scenario:r599_daniil_veip'),
    ('api alarms dropped', "if (rep.alarms != null && length(rep.alarms)) me.alarms = rep.alarms;", "", 'scenario:real_stock2'),
    ('api key from mib.state, not the dump', "\tk.key = key_api_text(k.parts);\n", "", 'api_cache'),
    ('adapter: table rows read as one value', "\t\telse if (v.rows != null) a.rows = map(v.rows, (x) => hexdec(x));\n", "", 'scenario:tables'),
    ('adapter: values not taken', "\t\telse if (v.raw != null) a.data = hexdec(v.raw);", "\t\telse if (false) a.data = hexdec(v.raw);",
     'scenario:dangling'),
    ('client: busy not asked again', "r.ok === false && r.error == 'busy' && k < API_BUSY_RETRIES", "r.ok === false && r.error == 'busy' && k < 0",
     'api_cache'),
    ('client: a moved paging not restarted', "if (p.error == 'changed') { restart = true; break; }", "if (p.error == 'changed') { break; }",
     'api_cache'),
    ('client: only the first page', "\t\t\tif (!cur) return out;", "\t\t\treturn out;", 'api_cache'),
]


def judge_mutant(a, i, name, find, repl, check, src):
    if src.count(find) != 1:
        return 'stale'
    return judge_src(a, 'mut%02d' % i, check, src.replace(find, repl))


def judge_src(a, tag, check, msrc):
    """True when `check` fails on the source msrc (a mutant: caught; the unmutated source: the check is broken)"""
    rr = R(False, quiet=True)
    if check.startswith('api'):
        ma = MA(a, msrc, tag)
        try:
            if check.startswith('api_twin:'):
                n = check[9:]
                oracle = run_oracle(ma, n, mib_src=msrc, tag=tag + 'o')
                rr.ok(not api_twin_problems(oracle, run_scenario(a, n, msrc, tag=tag)), n)
            elif check == 'api_cache':
                check_api_cache(rr, ma)
            elif check == 'api_fallback':
                check_api_fallback(rr, ma, {'dangling': run_scenario(a, 'dangling', msrc, tag=tag + 'p')})
        except Exception as e:
            rr.ok(False, 'exception %s' % e)
        return bool(rr.fails)
    if check == 'secret_set':
        check_secret_set(rr, msrc)
    elif check == 'd12_table':
        check_d12_table(rr, msrc)
    elif check.startswith('scenario:'):
        n = check[9:]
        ma = MA(a, msrc, tag)
        res = run_scenario(ma, n, msrc, tag=tag)
        rr.ok(not scenario_problems(n, res), n)
    else:
        sub = {'secrets': lambda: rr.ok(not scenario_problems('secrets', run_scenario(a, 'secrets', msrc, tag=tag)), 'secrets'),
               'share': lambda: check_share_list(rr, MA(a, msrc, tag)), 'cache': lambda: check_cache(rr, MA(a, msrc, tag)),
               'coverage': lambda: check_coverage(rr, MA(a, msrc, tag)), 'recording': lambda: check_recording_golden(rr, MA(a, msrc, tag)),
               'template': lambda: check_template(rr, {'real_stock2': run_scenario(a, 'real_stock2', msrc, tag=tag)}),
               'template_doc': lambda: check_template_doc(rr, a, msrc, tag),
               'stored': lambda: check_stored(rr, a, msrc, tag),
               'layout_stated': lambda: check_layout_stated(rr, MA(a, msrc, tag)), 'shown_props': lambda: check_shown_props(rr, MA(a, msrc, tag)),
               'stream': lambda: check_stream(rr, MA(a, msrc, tag))}
        try:
            sub[check]()
        except Exception as e:                      # the check could not even finish: the mutant broke it
            rr.ok(False, 'exception %s' % e)
    return bool(rr.fails)


class MA:
    """the args object with the mutant's mib.uc source riding along (Box picks it up)"""
    def __init__(self, a, src, tag):
        self.__dict__.update(a.__dict__)
        self.mutant_src, self.tag = src, tag


def check_mutants(r, a):
    src = open(os.path.join(SRC, 'mib.uc')).read()
    # the control first: every check a mutant names must PASS on the unmutated source, else every mutant is "caught" by a
    # source that is broken on its own (2026-10-01: a dangling export made all 29 mutants "caught")
    checks = sorted(set(m[3] for m in MUTANTS))
    ctl = test_slots.pmap(lambda c: judge_src(a, 'ctl%02d' % checks.index(c), c, src), checks, rss_mb=250, label='mib_test controls')
    for c, v in zip(checks, ctl):
        r.ok(v is False, 'control: the check %s passes on the unmutated mib.uc' % c, 'FAILS: every mutant judged by it is meaningless')
    if any(v is not False for v in ctl):
        return
    res = test_slots.pmap(lambda it: judge_mutant(a, it[0], *it[1][:4], src),
                          list(enumerate(MUTANTS)), rss_mb=250, label='mib_test mutants')
    for m, v in zip(MUTANTS, res):
        r.ok(v is True, 'mutant caught: %s (by %s)' % (m[0], m[3]),
             'STALE (the find text is not in mib.uc)' if v == 'stale' else 'SURVIVED')


# ------------------------------------------------------------------------------------------------------- icount
# the guest instruction count of one ucode run in the image box (model_test.py's method, moved here with TASKS #672)
RX_INS = re.compile(r'^0x([0-9a-f]+):\s')
RX_EX = re.compile(r'^Trace \d+: 0x[0-9a-f]+ \[[0-9a-f]+/([0-9a-f]+)/')


def icount_run(b, mode):
    import collections, select, threading
    fifo = b.p('tmp/.icount.fifo')
    if os.path.exists(fifo): os.unlink(fifo)
    os.mkfifo(fifo)
    fd = os.open(fifo, os.O_RDWR)               # our own writer end: EOF never arrives between two qemu processes
    tb, cnt, state, done = {}, collections.Counter(), {'cur': None, 'n': 0, 'buf': b''}, threading.Event()

    def line(l):
        if l.startswith('Trace'):
            m = RX_EX.match(l)
            if m: cnt[int(m.group(1), 16)] += 1
            return
        m = RX_INS.match(l)
        if m:
            if state['cur'] is None: state['cur'], state['n'] = int(m.group(1), 16), 0
            state['n'] += 1
        elif state['cur'] is not None and (not l.strip() or l.startswith('IN:') or l.startswith('----')):
            tb[state['cur']], state['cur'] = state['n'], None

    def reader():
        while True:
            r, _, _ = select.select([fd], [], [], 0.2)
            if not r:
                if done.is_set(): break
                continue
            chunk = os.read(fd, 1 << 20)
            data = state['buf'] + chunk
            lines = data.split(b'\n')
            state['buf'] = lines.pop()
            for l in lines: line(l.decode('latin1'))
    th = threading.Thread(target=reader); th.start()
    # the image box, bare: ucode exec'd directly with this process's environment + qemu's log settings (no /proc, no PID ns)
    env = dict(os.environ, QEMU_CPU='34Kf', QEMU_LOG='in_asm,exec,nochain', QEMU_LOG_FILENAME='/tmp/.icount.fifo')
    p = ImageBox(b.a.root, root=b.root, binds=('lib', 'bin', 'sbin', 'usr/lib'), bare=True, pidns=False, proc=False, passwd=False,
                 fixed_urandom=False).run(['/usr/bin/ucode', '/tmp/icount.uc', mode], env=env, timeout=1800)
    if p.returncode is None:
        raise subprocess.TimeoutExpired('ucode /tmp/icount.uc', 1800, p.stdout, p.stderr)
    done.set(); th.join(); os.close(fd)
    if state['cur'] is not None: tb[state['cur']] = state['n']
    return p.stdout.strip(), sum(tb.get(pc, 0) * c for pc, c in cnt.items())


ICOUNT_UC = r"""'use strict';
const fs = require('fs');
const MIB = loadfile('/usr/share/omci-ng/assist/mib.uc')();
const A = loadfile('/tmp/fake_omcid_api.uc')()('/tmp/omcid');
let tr = fs.readfile('/tmp/trace.txt');
let o = { ubus: A.conn(), lock: false, root: '/sbx', trace_text: tr };
if (ARGV[0] == 'build') { o.cache = null; let d = MIB.build(o); print(sprintf('%J\n', { complete: d.mib.complete, n: length(d.mib.mes) })); }
else if (ARGV[0] == 'cache1' || ARGV[0] == 'cache2') {
	o.cache = '/tmp/icount_mib.json'; o.force = true; let d = MIB.build(o);
	if (ARGV[0] == 'cache2') { o.force = false; d = MIB.build(o); }
	print(sprintf('%J\n', { complete: d.mib.complete, cached: d.mib.cached }));
}
else if (ARGV[0] == 'key') { let k = MIB.key(o); print(sprintf('%J\n', { key: k.key != null })); }
else print('{"baseline": true}\n');
"""
EMPTY_UC = "'use strict';\nprint('{}\\n');\n"


def check_layout_stated(r, a):
    """r684 part MB2: mib.uc judges a print by WHOSE layout omcid's dump states it is (mib.dump class `layout` / `added`, omcid_cli.c
    omcid_mer_collect), never by ONU2-G attribute 2. Under an identity, three prints are the identity's and no error: (1) ME 336
    in its 12-attribute layout (8.19.3's, me751.json "a4") where omcid states layout 2 — here at ONU2-G attribute 2 = 0xa0, where
    the version alone would have said the first; (2) a class of the identity's own (layout 0, a synthetic class 350 the table
    lacks): no table.class, its attributes carry meg's header; (3) ME 7 attributes 5 / 6 the identity appended (`added`): no
    layout.table, `hdr`. A real difference on a row that IS omcid's — ME 7 attribute 1 printed under another name — is still
    layout.table in the same document. The control: the same prints with nothing stated (omcid's first layout, nothing
    appended) at ONU2-G 0xa4 raise every one of them — the version is not read"""
    later = json.load(open(os.path.join(DESC_T, 'omcid819_later.json')))
    rows336 = [dict(x) for x in later['a4']['336']['attrs']]
    rows7 = [dict(x) for x in json.load(open(os.path.join(DESC_T, 'omcid751_me.json')))['classes']['7']['attrs']]
    rows7[0]['name'] = 'Version label'                        # the planted real mismatch on omcid's own row
    rows7 += [{'n': 5, 'name': 'Product code', 'size': 25, 'fmt': 'STR', 'prop': 'R----------', 'omcc_mask': 1023},
              {'n': 6, 'name': 'Image hash', 'size': 16, 'fmt': 'STR', 'prop': 'R----------', 'omcc_mask': 1023}]
    rows350 = [{'n': 1, 'name': 'Own attribute', 'size': 2, 'fmt': 'UINT', 'prop': 'RW---------', 'omcc_mask': 1023}]
    res = {}
    for tag, ov, stated in (('stated', 'a0', {'336': {'layout': 2}, '350': {'layout': 0}, '7': {'added': [5, 6]}}),
                            ('unstated', 'a4', {})):
        sc = json.loads(json.dumps(scen('secrets')))
        for m in sc['mib']:
            if m[0] == 257 and m[1] == 0:
                m[2]['2'] = ov
            if m[0] == 336 and m[1] == 0:
                m[2] = {str(x['n']): ' '.join(['00'] * x['size']) for x in rows336}
                m[2]['1'] = '03'
                m[2]['6'] = '00 00 01 2c'
        sc['mib'].append([350, 0, {'1': '00 01'}])
        sc['desc_attrs'] = {'336': rows336, '7': rows7, '350': rows350}
        sc['stated'] = stated
        res[tag] = run_scenario(a, 'layout_' + tag, sc=sc)

    def errs(d):
        return sorted((x.get('code'), x.get('class'), (x.get('text') or '').split(':')[0])
                      for x in (d or {}).get('mib', {}).get('errors', []) if x.get('class') in (7, 336, 350))
    ds, du = res['stated']['doc'], res['unstated']['doc']
    c336 = ((ds or {}).get('mib', {}).get('classes', {}).get('336') or {}).get('attrs', [])
    m336, m350, m7 = (me_of(ds, k) if ds else None for k in ('336/0', '350/0', '7/0'))
    hdr = lambda m, n: ((m or {}).get('attrs', {}).get(n) or {}).get('hdr')
    r.ok(ds is not None and errs(ds) == [('layout.table', 7, 'attribute 1')] and len(c336) == 12 and
         c336[5].get('name') == 'Max recv off interval' and all(x.get('printed') for x in c336) and
         ((m336 or {}).get('attrs', {}).get('6') or {}).get('v') == 300 and hdr(m350, '1') and hdr(m7, '5') and hdr(m7, '6')
         and not hdr(m7, '2'),
         "layout stated: the identity's layouts (336 in its second at ONU2-G 0xA0, a class of its own, ME 7 5 / 6 appended) are no "
         "error and carry meg's header; the real mismatch on omcid's own row (7 attribute 1) is still layout.table",
         '%s / %s' % (errs(ds), [x.get('name') for x in c336]))
    want = sorted([('layout.table', 7, 'attribute 1'), ('layout.table', 7, 'attribute 5'), ('layout.table', 7, 'attribute 6'),
                   ('table.class', 350, "class 350 is not in omcid's table (me751.json)")])
    eu = errs(du)
    r.ok(du is not None and all(x in eu for x in want) and any(x[1] == 336 and x[0] == 'layout.table' for x in eu),
         'layout stated control: nothing stated (ONU2-G 0xA4) -> 336 layout.table, 350 table.class, 7 attributes 5 / 6 '
         'layout.table', str(eu))


def shown_letters_c(cli_c, omcid_h):
    """the property letters omcid_cli.c attr_info takes from THE accessor (omcid_attr_shown) instead of omcid's model: the bits
    its model branch CLEARS from the model's word (`ma->prop & ~(…)`), named through omcid.h's OMCID_AP_* and prop_string's
    letters. None = the probe could not read them (BROKEN PROBE)"""
    m = re.search(r'static bool attr_info\(.*?\n\}\n', cli_c, re.S)
    lt = re.search(r'letters\[\] = "([A-Z]{11})"', cli_c)
    if not m or not lt:
        return None
    k = re.search(r'ma->prop & ~\(([^)]*)\)', m.group(0))
    if not k:
        return None
    bits = dict((n, int(v, 16)) for n, v in re.findall(r'#define (OMCID_AP_\w+)\s+(0x[0-9a-fA-F]+)u', omcid_h))
    out = ''
    for name in [x.strip() for x in k.group(1).split('|')]:
        b = bits.get(name)
        if not b or b & (b - 1):
            return None
        out += lt.group(1)[b.bit_length() - 1]
    return ''.join(sorted(out, key=lt.group(1).index))


# the control's toggles: a letter omcid's model gives, each on an attribute of the secrets scenario meg prints as an integer
# (T, table, is left out: it decides the value's FORM — rows or bytes —, so toggling it changes more than the header)
SHOWN_CTL = {'A': ('6', 6), 'O': ('256', 5), 'U': ('257', 2), 'P': ('263', 3), 'E': ('256', 4), 'Y': ('278', 4)}
PROP_LETTERS = 'RWSAOUTPNEY'


def check_shown_props(r, a):
    """W1342 (TASKS #782): omcid prints R W S N as THE accessor shows them to the OLT under the identity in force; the other
    letters, name, size and format are omcid's class's own. (1) mib.uc's SHOWN_PROPS == the letters omcid_cli.c attr_info takes
    from the accessor (and the probe reads the mask: a copy without NOT_SUPP reads one letter fewer); (2) a print whose R / W /
    S / N differ from omcid's table — the r684 report's ONU-G 4 and traffic scheduler 3 made writable, the circuit pack's S and W
    moved, a GEM port network CTP's N cleared — is no layout.table error, carries no `hdr`, and its class row shows the printed
    letters; (3) the control: each other letter toggled (SHOWN_CTL) still raises layout.table, on exactly that attribute"""
    msrc = getattr(a, 'mutant_src', None) or open(os.path.join(SRC, 'mib.uc')).read()
    cli_c = open(os.path.join(NG, 'src', 'omcid', 'omcid_cli.c')).read()
    omcid_h = open(os.path.join(NG, 'src', 'omcid', 'omcid.h')).read()
    want = shown_letters_c(cli_c, omcid_h)
    probe = shown_letters_c(cli_c.replace(' | OMCID_AP_NOT_SUPP)) |', ')) |', 1), omcid_h)
    mu = re.search(r"^const SHOWN_PROPS = '([A-Z]*)';", msrc, re.M)
    r.ok(want is not None and probe is not None and len(probe) == len(want) - 1,
         'shown props: the probe reads attr_info\'s mask (else BROKEN PROBE)', '%r / %r' % (want, probe))
    r.ok(mu is not None and want is not None and set(mu.group(1)) == set(want),
         'shown props: mib.uc SHOWN_PROPS == the letters omcid_cli.c attr_info takes from omcid_attr_shown (%s)' % want,
         'mib.uc %r' % (mu.group(1) if mu else None))
    desc = json.load(open(os.path.join(DESC_T, 'omcid751_me.json')))['classes']
    word = lambda c, n: [y for y in desc[c]['attrs'] if y['n'] == n][0]['prop']

    def put(ch, on):
        return lambda p: ''.join((ch if on else '-') if PROP_LETTERS[i] == ch else p[i] for i in range(11))

    def variant(edits, add268):
        sc = json.loads(json.dumps(scen('secrets')))
        if add268:
            sc['mib'].append([268, 1, {}])
        over = {}
        for (c, n), fn in edits.items():
            rows = over.setdefault(c, [dict(x) for x in desc[c]['attrs']])
            x = [y for y in rows if y['n'] == n][0]
            x['prop'] = fn(x['prop'])
        sc['desc_attrs'] = over
        return sc
    shown = {('256', 4): put('W', True), ('278', 3): put('W', True), ('6', 1): put('S', False), ('6', 10): put('W', False),
             ('268', 6): put('N', False)}
    ctl = {(c, n): put(ch, word(c, n)[PROP_LETTERS.index(ch)] == '-') for ch, (c, n) in SHOWN_CTL.items()}
    d1 = run_scenario(a, 'shown', sc=variant(shown, True))['doc']
    d2 = run_scenario(a, 'shown_ctl', sc=variant(ctl, False))['doc']
    s1 = (d1 or {}).get('mib', {})
    e1 = [x for x in s1.get('errors', []) if x.get('code') == 'layout.table']
    bad = []
    for (c, n), fn in shown.items():
        row = ((s1.get('classes', {}).get(c) or {}).get('attrs') or [None] * 16)[n - 1] or {}
        if row.get('props') != fn(word(c, n)) or not row.get('printed'):
            bad.append('class %s attribute %d row %s, meg printed %s' % (c, n, row.get('props'), fn(word(c, n))))
        hd = [(m['class'], m['inst']) for m in s1.get('mes', []) if m['class'] == int(c) and (m['attrs'].get(str(n)) or {}).get('hdr')]
        if hd:
            bad.append('class %s attribute %d carries hdr on %s' % (c, n, hd[:3]))
    r.ok(d1 is not None and s1.get('complete') and not e1 and not bad and me_of(d1, '268/1') is not None,
         'shown props: R / W / S / N printed as the identity shows them (256/4, 278/3 writable; 6/1 S, 6/10 W off; 268/6 N off) '
         'raise no layout.table, carry no hdr, and the class rows show them', '%s %s' % ([x.get('text') for x in e1][:4], bad[:4]))
    got = sorted({(str(x['class']), int(x['text'].split(':')[0].split()[1])) for x in (d2 or {}).get('mib', {}).get('errors', [])
                  if x.get('code') == 'layout.table'})
    r.ok(d2 is not None and got == sorted(ctl), 'shown props control: each other letter toggled (%s) raises layout.table on '
         'exactly its attribute' % ' '.join(sorted(SHOWN_CTL)), 'got %s, want %s' % (got, sorted(ctl)))


def check_icount(r, a):
    print('producer CPU cost (guest instructions, the image\'s ucode under qemu; omcid\'s API model in process; x 12-34 ns = the unit, an estimate):')
    print('  %-18s %12s %12s %12s %12s  %s' % ('scenario', 'cold build', 'cache hit', 'key check', 'compile', 'unit (cold / hit / key)'))
    for name in ('real_stock2', 'r599_daniil_veip', 'r599_wacke_veip', 'r599_daniil_pptp'):
        sc = scen(name)
        b = Box(a, 'icount_' + name)
        b.scenario(sc)
        shutil.copy(os.path.join(NG, 'tools', 'fake_omcid_api.uc'), b.p('tmp/fake_omcid_api.uc'))
        os.makedirs(b.p('tmp/omcid'), exist_ok=True)
        json.dump({'dump': api_dump_for(sc)}, open(b.p('tmp/omcid/state.json'), 'w'))
        open(b.p('tmp/icount.uc'), 'w').write(ICOUNT_UC)
        out, total = icount_run(b, 'build')
        _, base = icount_run(b, 'base')
        _, c1 = icount_run(b, 'cache1')
        o2, c2 = icount_run(b, 'cache2')
        _, kk = icount_run(b, 'key')
        open(b.p('tmp/icount.uc'), 'w').write(EMPTY_UC)
        _, empty = icount_run(b, 'x')
        ok = r.ok('"complete": true' in out and total > base > empty > 0, 'icount %s: the build ran and was counted' % name, out)
        ok &= r.ok('"cached": true' in o2 and c2 > c1, 'icount %s: the second build was a cache hit' % name, o2)
        if ok:
            cold, hit, key, comp = total - base, c2 - c1, kk - base, base - empty
            print('  %-18s %12d %12d %12d %12d  %.1f-%.1f s / %.2f-%.2f s / %.2f-%.2f s' % (name, cold, hit, key, comp, cold * 12e-9,
                  cold * 34e-9, hit * 12e-9, hit * 34e-9, key * 12e-9, key * 34e-9))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--root', required=True); ap.add_argument('--scratch', required=True)
    ap.add_argument('--mutants', action='store_true'); ap.add_argument('--icount', action='store_true')
    ap.add_argument('--peak', action='store_true')
    ap.add_argument('--mutants-only', action='store_true'); ap.add_argument('--omng-bin', default='')
    ap.add_argument('--fixtures', action='store_true')
    ap.add_argument('--status-json', default='', help='write the secrets scenario document + canaries to DIR/mib and exit')
    ap.add_argument('--only', default=''); ap.add_argument('-v', action='store_true')
    a = ap.parse_args()
    if not os.access(os.path.join(a.root, 'usr/bin/ucode'), os.X_OK):
        print('mib_test: BROKEN PROBE: no target ucode under %s' % a.root); return 2
    try:
        image_box.precheck()
    except image_box.BoxBroken as e:
        print('mib_test: BROKEN PROBE: the image box: %s' % e); return 2
    os.makedirs(a.scratch, exist_ok=True)
    r = R(a.v)
    if a.status_json:
        return status_json(a, a.status_json)
    if a.peak:
        check_peak(r, a)
        print('RESULT %d checks, %d failed' % (r.n, len(r.fails)))
        return 1 if r.fails else 0
    if a.icount:
        check_icount(r, a)
        print('RESULT %d checks, %d failed' % (r.n, len(r.fails)))
        return 1 if r.fails else 0
    if a.fixtures:
        # the page's fixtures (luci_mib_check.py J, luci_local_render.py --page mib): each scenario's REAL producer output, the
        # volatile envelope fields pinned so a regeneration diffs only on content
        os.makedirs(FIXOUT, exist_ok=True)
        names = sorted(os.path.basename(f)[:-5] for f in glob.glob(os.path.join(SCN, '*.json')))
        for n, res in test_slots.pmap(lambda n: (n, run_scenario(a, n)), names, rss_mb=250, label='mib_test fixtures'):
            d = res['doc']
            if res['rc'] != 0 or not d:
                print('mib_test: %s: no document (rc %s) %s' % (n, res['rc'], res['err'][-300:])); return 1
            d = pinned(d)
            open(os.path.join(FIXOUT, n + '.json'), 'w').write(json.dumps(d, indent=None, sort_keys=True, separators=(',', ':')) + '\n')
            print('mib_test: wrote fixtures/%s.json (%d MEs)' % (n, len(d['mib']['mes'])))
        return 0
    if a.mutants_only:
        check_mutants(r, a)
        print('RESULT %d checks, %d failed' % (r.n, len(r.fails)))
        return 1 if r.fails else 0
    only = [x for x in a.only.split(',') if x]
    check_sources(r)
    check_secret_set(r, open(os.path.join(SRC, 'mib.uc')).read())
    check_secret_set_mutants(r)
    check_d12_table(r, open(os.path.join(SRC, 'mib.uc')).read())
    rows = check_scenarios(r, a, only)
    if not only or 'real_stock2' in only:
        check_template(r, rows)
        check_template_doc(r, a)
    if not only or 'stored' in only:
        check_stored(r, a)                      # W1101: a pointer to an instance omcid stored is not dangling
    check_fixtures(r, rows)
    if not only:
        check_recording_golden(r, a)
        check_share_list(r, a)
        check_cache(r, a)
        check_coverage(r, a)
        check_broken(r, a)
        check_layout_stated(r, a)               # r684 part MB2: the identity's layouts are judged by the dump's statement
        check_shown_props(r, a)                 # W1342: the letters the identity decides are no layout error
        check_omng(r, a)
        check_stream(r, a)                      # TASKS #636 (W822): the text path == the object path
        check_mem_rule(r, a)                    # TASKS #636 (W822): the on-demand tools' memory rule
        check_api_twin(r, a, rows)              # TASKS #632 N1.2: the API path
        check_api_cache(r, a)
        check_api_fallback(r, a, rows)
        if r.n < 20:
            print('mib_test: BROKEN PROBE: only %d checks ran' % r.n); return 2
    if a.mutants:
        check_mutants(r, a)
    for n, res in sorted(rows.items()):
        d = res['doc']
        if d:
            print('  %-18s %3d MEs  %6.1f KB  %5.2f s (qemu, wall)  build_ms %s' % (n, len(d['mib']['mes']), len(json.dumps(d)) / 1024.0,
                                                                              res['dt'], d['mib'].get('build_ms')))
    print('RESULT %d checks, %d failed' % (r.n, len(r.fails)))
    return 1 if r.fails else 0


if __name__ == '__main__':
    sys.exit(main())
