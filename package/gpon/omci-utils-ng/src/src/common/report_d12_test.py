#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""report_d12_test.py — a NO-CONSENT logger report built from the producers' fixtures carries omcid's Service Map whole (TASKS
#672: every field diagnostic) and mib.json's STRUCTURE with no identity value (TASKS #523, W746, 2026-10-09) — and config_onu's
cred_change.json whole (TASKS #572, W747). End to end: the REAL logger (pon_watch.c, built for this host
by port_scoping/scripts/pw_hostbuild.py — THE host build, W911: the C stripper linked in as the library, the fake libubus),
the REAL schema (status_schema_v1.json), on the REAL documents the producers' tests write (tests/fixtures/service_map/*.json —
omcid's Service Map; src/mib/test/fixtures/*.json — mib.json, envelope order restored), in both consent modes. (model.json,
TASKS #523's other half, went with the service model: TASKS #672.)

    report_d12_test.py --pon-watch <pon_watch.c> --work DIR [--cc gcc] [--mutants]

For each case: an omci-ng directory holding service_map.json + mib.json, `pon_watch --once` with --omci-ng-dir on it, --schema the
real schema (the stripper is built in since W911), no build (--omci-mib ''), no trace / dmesg / logread / proc (the MIB key is
omcid.json's own: the fixture's omcid.json has none — "no MIB key"); the snapshot is read back and its
`===== omci-ng service_map.json` and `===== omci-ng mib.json` sections parsed.
CHECKS (both modes):
  services the Service Map section is there; its services, router point and conflicts equal the fixture's
  olt_req  (W1451 AL) omcid's olt_requests.json after a pushed firmware is collected; sw_download's diagnostic members (format,
           first bytes, how the version was found, kept_as, the stream's and the sink's state) are kept; its version, release
           and sink target only with consent
CHECKS (no consent):
  mib      the section is there; every ME of the fixture, by class + instance; every value classed diagnostic keeps raw / v /
           rows as the fixture has them — an ME 171 rule's 32 hex digits included (pon_watch's hex rule exempts them, hexok);
           every value classed personal or marked secret keeps NO bytes (raw, v, rows, error, a history line's text); the
           secrets scenario's canaries (LOID, passwords, serial, OLT-G equipment id, user, host) nowhere in the snapshot, in
           text or as hex
CHECKS (consent): the PERSONAL canaries (the OLT-G equipment id; D38, W815: the IP host's host name and the large string,
           no longer credentials) ARE kept; every CREDENTIAL canary is still absent; the ONU identity kept;
           every value classed PERSONAL (not secret) keeps raw / v / rows as the fixture has them — the 20-byte equipment ids
           (40 hex digits) included: pon_watch's hex exemption follows the stripper's verdict, diagnostic + personal with
           consent (W753; until then it was diagnostic-only and blanked 9-13 consented values per MIB).
D38 (W815), both modes: omcid.json's LOID pair (identity.presented.logical, class secret: the unit shows it in clear) is in
           NO report; a document the schema does not know, collected raw with consent, keeps a MAC and loses a serial's 8
           hex digits (vendor code kept) and a `loid` value — pon_watch's own credential net, never consent-gated.
W1334 part G1 (§5.6, §5.4.1's D12 table), both modes: persona.json in its ruled form — the four fixture documents of
           tests/persona_cells (the renderer's own output: cells[], base.profile, facts[].switch), through the real logger with
           the schema — every cells[] row is in the report with its `id`, each half that holds a value (`model`, `owner`,
           `in_force`) with its own `class` (= the row's PROFILE_FIELDS `report` where it has one: W1418 B1, W1419 — the row
           holds none), and each of its members is kept exactly where the schema's class keeps it in that mode (diagnostic
           always, personal with consent only; an `own` value by its half's class). It also PRINTS, as data, which identity
           values of report class diagnostic a no-consent report carries through cells[] (part O9 / O9c: presented[], shape,
           accept and dying_gasp are rendered no more). THE PADDING (part O9c): persona.base.ident_pad, a model member of class
           diagnostic, is kept in both modes with its value — on the four fixtures (nul) and on a copy planted `space`.
W1334 part G1b, both modes: OMCID'S OWN persona.json and owner.json for a custom profile (every non-common cell, policy items, a
           label, the identity options) on the first shipped model of a family with a maker code — tools/corpus/profile_rt.c
           `resolve` over a unit root of the built library (`make library`) and stock2's templates (profile_roundtrip.make_root)
           — through the logger built with its test seam (a fake `uci` / `fw_printenv` print the root's configuration, as the
           unit's would): every cells[] value and every owner.json changes[] value
           kept exactly where its class keeps it (counts as DATA), every value of W1334_parts/G1.md G1.4's table in force and kept
           (+ part O9c: persona.base.ident_pad),
           no personal value, label or custom profile name without consent (the name reads <profile.name>), the serial's digits in
           no report.
--mutants: (part G1b) owner.json without its tool, the identity's hex exemption off and the custom profile's name never
learned, each against the rendered case (built with the seam); the same checks against a pon_watch whose stripper call loses its class rule (it runs `--keep-personal` without
consent), one whose hex exemption is off, and one whose exemption is diagnostic-only again (W753) — each must fail a named check
(the test can fail); and the cells check against persona.json documents whose halves' class is IGNORED as the logger reads it —
a personal row's halves classed diagnostic (a personal value then kept without consent) and every half's class left out (every
diagnostic value then dropped), the check's expectation staying the fixture's: each must fail the cells check; and (part O9c)
the padding check against a schema whose persona.base.ident_pad is classed personal: it must fail.
rc 0 PASS · 1 a check failed · 2 BROKEN PROBE (no compiler, a fixture missing, pon_watch wrote no snapshot, no built library or
stock2 templates for the rendered case, profile_rt refused).
LIMITS: one snapshot (--once) — the daemon's mib.log path (a collection per CHANGE of mib.json) is pon_watch's own --selftest's;
the canaries are the secrets scenario's and the identity strings the fixtures' own: a personal value of a shape no fixture
carries is covered by the per-value class rule (checked here), not by a value search.
"""
import argparse, glob, json, os, re, shutil, subprocess, sys, tarfile
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', '..', 'port_scoping', 'scripts'))
import pw_hostbuild  # noqa: E402  (THE host build of the logger, W911)
import status_check  # noqa: E402  (beside this file: THE host reader of omcid's identity and owner's documents — W1408, W1419 P1)

HERE = os.path.dirname(os.path.abspath(__file__))
NG = os.path.abspath(os.path.join(HERE, '..', '..'))
PCELLS = os.path.join(NG, 'tests/persona_cells')          # W1334 G1: persona.json's four fixtures (the renderer's own output)
PCELL_FX = ('no_model', 'model', 'custom', 'fullest')
SCHEMA = os.path.join(HERE, 'status_schema_v1.json')
SVCMAP_FX = os.path.join(NG, 'tests/fixtures/service_map')
MIB_FX = os.path.join(NG, 'src/mib/test/fixtures')
MIB_SCN = os.path.join(NG, 'src/mib/test/scenarios')
SECRET_KEYS = ('cpsn', 'loid', 'lpwd', 'pass', 'serial', 'user')   # the secrets scenario's CREDENTIAL values (mib_test.py;
#                                                                 cpsn: the circuit pack's serial, ME 6 attribute 3, W813)
PERSONAL_KEYS = ('olt', 'host', 'lstr')     # its PERSONAL values: kept with consent (D38, W815: 134/15 and 157/2 are not credentials)
# D38 (W815): synthetic credentials — the LOID pair omcid presents (omcid.json identity.presented.logical, hex) and a
# serial / LOID / MAC in a document the schema does not know (collected raw, with consent only)
D38_LOID, D38_LPWD = 'ZQ815LOIDCANARY', 'ZQ815LPWD'
D38_DOC = {"note": "serial ZQTC5A6B7C8D, mac 02:1a:2b:3c:4d:99", "loid_value": "ZQ815RAWLOID"}
CASES = [('meo', 'secrets'), ('meo', 'r599_daniil_veip'), ('meo', 'r599_wacke_veip')]
# TASKS #572 (W747): config_onu's cred_change.json — booleans about the credentials, every field diagnostic, so BOTH modes keep
# the whole section; a document as co_cred.c renders it (one credential of each transition)
CRED_CHANGE = {"schema": "omci-ng/1", "tool": "cred_change", "version": "omci-utils-ng config_onu cred_change 1", "pid": 1234,
               "cred_change": {"state": "compared", "saved": True,
                               "serial": {"set": True, "was_set": True, "changed": False},
                               "ploam": {"set": True, "was_set": True, "changed": True, "source": "env", "vendor_default": False},
                               "logical_id": {"set": False, "was_set": True, "changed": True},
                               "logical_id_auth": {"set": True, "was_set": False, "changed": True}},
               "uptime_s": 0, "updated_s": 42}
# W1451 AL: omcid's olt_requests.json after a pushed firmware (W1451 FWB / FWC: the members a report must carry). Its version,
# the HWNP release string, the image hash, the uImage name and the sink's target are PERSONAL (the schema's class: they name the
# operator's firmware and the owner's host); the format, first bytes, how the version was found, where the copy went, the
# stream's and the sink's state are DIAGNOSTIC — kept in both modes. Synthetic values (ZQ…, 192.0.2.x)
OLTREQ_SW = {"mode": "pretend", "started": True, "state": "stored", "instance": 1, "window": 31, "extended": False,
             "source": "driver", "declared_size": 45987528, "received": 45987528, "windows": 1437, "bad_windows": 0,
             "outcome": "stored", "crc_olt": "1a2b3c4d", "crc_ours": "1a2b3c4d", "crc_ok": True, "kept": False,
             "not_kept": "memory_admission", "path": None, "capture": "not_kept", "capture_reason": "memory_admission",
             "capture_mem_kb": 24128, "sha256": None, "uimage": None, "image_format": "hwnp", "version_source": "hwnp_derived",
             "version_why": None, "cramfs": None, "version": "ZQ1451VERSN", "tail24": None, "version_derived": True,
             "release": "ZQ1451RELEASE7", "first_bytes": "48574e50", "kept_as": "ram_and_stream",
             "stream": {"readers": 1, "state": "complete", "bytes": 45987528, "truncated_why": None, "truncated_at": None},
             "sink": {"target": "tcp://192.0.2.77:9147", "state": "done", "bytes": 45987528, "error": None},
             "start_up_s": 100, "end_up_s": 260, "start_wall_s": None, "end_wall_s": None}
OLTREQ_DOC = {"schema": "omci-ng/1", "tool": "olt_requests", "version": "omci-utils-ng omcid 1", "pid": 1712,
              "olt_requests": {"counts": {"requests": 3, "remote_debug_sets": 0, "remote_debug_commands": 0,
                                          "sw_download_starts": 1, "sw_download_ends": 1, "sw_activates": 0, "sw_commits": 0,
                                          "sw_kept": 0, "sw_failed": 0},
                               "remote_debug": {"executed": False, "last": None}, "recent": [],
                               "sw_download": OLTREQ_SW,
                               "pretend": {"active": False, "running": None, "committed": None, "images": [], "since_wall_s": None},
                               "remote_control": {"watching": False, "dropped": 0, "items": []},
                               "logical_id_check": {"status": None, "meaning": None, "n": 0, "first_s": None, "last_s": None}},
              "uptime_s": 300, "updated_s": 260}
OLTREQ_PERSONAL = ('version', 'release', 'sink.target')
OLTREQ_DIAG = ('outcome', 'image_format', 'first_bytes', 'version_source', 'version_why', 'version_derived', 'kept_as',
               'capture_reason', 'stream.state', 'stream.bytes', 'sink.state', 'sink.bytes', 'sink.error')
# TASKS #619: omcid's omcid.json (STATUS_SCHEMA §24) — the MIB's structure diagnostic (kept in both modes), the identity texts and
# bytes personal (only with consent); a document as omcid_cfg_render renders it (the test-omcid-json fixture's shape, shortened)
OMCID_DOC = {"schema": "omci-ng/1", "tool": "omcid", "version": "omci-utils-ng omcid 1", "pid": 1712,
             "omcid": {"version": 1, "config": "uci",
                       "mib": {"template": "data_1v_8q.ini", "path": "/etc/mibs/data_1v_8q.ini", "source": "auto",
                               "transforms": ["identity", "veip_prx126", "pon_slot"],
                               "loaded": True, "mes": 112, "error": None, "builds": 1,
                               "edits": {"moved": [{"class": 11, "from": 257, "to": 3585}],
                                         "values": [{"class": 329, "instance": 3585, "attr": 4, "hex": "ffff"}],
                                         "identity": [{"class": 256, "instance": 0, "attr": 1, "hex": "51575859"}],
                                         "truncated": False}},
                       "omcc_version": {"value": 160, "source": "default"},
                       "iop_mask": {"value": 32, "source": "uci"},     # W1334 O3: its `uci` text retired with the option
                       "lct": {"port": 1, "device": "lct0", "source": "uci"},
                       "log": {"level": 3, "level_source": "default", "target": "/tmp/log/omcid_debug", "target_source": "default"},
                       "identity": {"vendor_id": "QWXY", "ont_version": "ZQ619VERSION", "equipment_id": "ZQ619EQUIPMENT",
                                    "presented": {"logical": [D38_LOID.encode().hex() + "00" * (24 - len(D38_LOID)),
                                                              D38_LPWD.encode().hex() + "00" * (12 - len(D38_LPWD))]}},
                       # W1189 (the profile in force, version 2): each half of a cells[] row carries its class itself (`own`:
                       # the row's REPORT class — personal only with consent; the vendor id, a maker code, diagnostic: D40),
                       # so the vendor id the owner set and a model row are kept in both modes (W1418 B1: the identity as
                       # persona.json carries it, cells[])
                       "persona": {"v": 2, "model_key": "00112233445566ff",
                                   "cells": [{"id": "vendor_id",
                                              "model": {"class": "diagnostic", "value": "SPGA", "hex": "53504741", "state": "value",
                                                        "source": "module", "words": None, "inferred": None},
                                              "owner": {"class": "diagnostic", "value": "QWXY", "hex": "51575859", "store": "unit"},
                                              "in_force": {"class": "diagnostic", "value": "QWXY", "hex": "51575859", "from": "unit"},
                                              "same": False, "runs": None},
                                             {"id": "omcc",
                                              "model": {"class": "diagnostic", "value": "160", "hex": "a0", "state": "value",
                                                        "source": "module", "words": None, "inferred": None},
                                              "owner": None,
                                              "in_force": {"class": "diagnostic", "value": "160", "hex": "a0", "from": "module"},
                                              "same": None, "runs": None}]}},
             "uptime_s": 3, "updated_s": 42}


# W1408 (STATUS_SCHEMA §24.1): the member `persona` is omcid's second document, persona.json — the same envelope, its own section
PERSONA_DOC = {"schema": "omci-ng/1", "tool": "omcid", "version": "omci-utils-ng omcid 1", "pid": 1712,
               "persona": OMCID_DOC["omcid"].pop("persona"), "uptime_s": 3, "updated_s": 42}
# W1419 P1 (STATUS_SCHEMA §24.3): the owner's settings as read are omcid's third document, owner.json — a change carries its
# value's class itself (`own`: a personal row's value only with consent). The logger collects it by name since part G1b: without
# consent its row is kept and its personal value goes
OWNER_DOC = {"schema": "omci-ng/1", "tool": "omcid", "version": "omci-utils-ng omcid 1", "pid": 1712,
             "owner": {"changes": [{"uci": "gpon.onu.equipment_id", "n": None, "class": "personal", "value": "ZQ619EQUIPMENT",
                                    "field": "equipment_id", "state": "applied", "why": None}],
                       "changes_n": 1},
             "uptime_s": 3, "updated_s": 42}


class R:
    def __init__(self, quiet=False):
        self.fails, self.n, self.q = [], 0, quiet

    def ok(self, cond, what, detail=''):
        self.n += 1
        if not cond:
            self.fails.append(what)
            if not self.q: print('FAIL ' + what + ('\n  ' + str(detail)[:1200] if detail else ''))
        elif not self.q:
            print('ok   ' + what)
        return cond


def env_order(d):
    return {k: d[k] for k in ('schema', 'tool', 'version', 'pid', 'mib', 'uptime_s', 'updated_s') if k in d}


IP4 = re.compile(r'^(\d{1,3}\.){3}\d{1,3}$|^<ip-\d+>$')


def nonull(v):
    """v without null members (a stripper drops a null LIST) and with every IPv4 value read as `<ip>`: without consent the
    logger's pd_mask() replaces every dotted quad by `<ip-N>` — the multicast group ranges of an IGMP ACL included (W746 §6)"""
    if isinstance(v, dict): return {k: nonull(x) for k, x in v.items() if x is not None}
    if isinstance(v, list): return [nonull(x) for x in v]
    if isinstance(v, str) and IP4.match(v): return '<ip>'
    return v


def section(text, name):
    """the JSON line after `===== omci-ng <name> (` or None"""
    lines = text.split('\n')
    for i, l in enumerate(lines):
        if l.startswith('===== omci-ng %s (' % name) and i + 1 < len(lines):
            try:
                return json.loads(lines[i + 1])
            except ValueError:
                return None
    return None


def run_case(a, exe, map_name, mib_name, consent, tag):
    d = os.path.join(a.work, tag)
    shutil.rmtree(d, ignore_errors=True)
    ng = os.path.join(d, 'omci-ng')
    os.makedirs(ng)
    svcmap = json.load(open(os.path.join(SVCMAP_FX, map_name + '.json')))
    mib = env_order(json.load(open(os.path.join(MIB_FX, mib_name + '.json'))))
    open(os.path.join(ng, 'service_map.json'), 'w').write(json.dumps(svcmap, separators=(',', ':')) + '\n')
    open(os.path.join(ng, 'mib.json'), 'w').write(json.dumps(mib, separators=(',', ':')) + '\n')
    open(os.path.join(ng, 'cred_change.json'), 'w').write(json.dumps(CRED_CHANGE, separators=(',', ':')) + '\n')
    open(os.path.join(ng, 'omcid.json'), 'w').write(json.dumps(OMCID_DOC, separators=(',', ':')) + '\n')
    open(os.path.join(ng, 'persona.json'), 'w').write(json.dumps(PERSONA_DOC, separators=(',', ':')) + '\n')
    open(os.path.join(ng, 'owner.json'), 'w').write(json.dumps(OWNER_DOC, separators=(',', ':')) + '\n')
    open(os.path.join(ng, 'olt_requests.json'), 'w').write(json.dumps(OLTREQ_DOC, separators=(',', ':')) + '\n')
    open(os.path.join(ng, 'zz_d38.json'), 'w').write(json.dumps(D38_DOC, separators=(',', ':')) + '\n')
    out = os.path.join(d, 'once.out')
    argv = [exe, '--once', out, '--dir', os.path.join(d, 'pw'), '--omci-ng-dir', ng, '--omci-trace', '',
            '--omci-mib', '', '--schema', SCHEMA, '--no-dmesg', '--no-logread', '--no-proc',
            '--status', '', '--pack', '', '--onu-dev', '/dev/null', '--optic-dev', '/dev/null'] + (['--collect-personal'] if consent else [])
    p = subprocess.run(argv, capture_output=True, text=True, timeout=300)
    txt = open(out, encoding='utf-8', errors='replace').read() if os.path.exists(out) else None
    if txt is not None:            # the work directory's own path (a repo named after the stick) is no value of the unit
        for w in sorted({a.work, os.path.realpath(a.work)}, key=len, reverse=True):
            txt = txt.replace(w, '<work>')
    return svcmap, mib, txt, p


def personal_bytes(mib_doc):
    """[(me, n, field)] of every personal / secret value object that still carries bytes"""
    bad = []
    for me in (mib_doc.get('mib') or {}).get('mes', []):
        for n, v in (me.get('attrs') or {}).items():
            if (v.get('class') != 'diagnostic' or v.get('secret')) and any(k in v for k in ('raw', 'v', 'rows', 'error')):
                bad.append(('%s/%s' % (me['class'], me['inst']), n, sorted(k for k in v if k in ('raw', 'v', 'rows', 'error'))))
        for x in ((me.get('template') or {}).get('diff') or {}).values():
            if (x.get('class') != 'diagnostic' or x.get('secret')) and 'raw' in x:
                bad.append(('%s/%s' % (me['class'], me['inst']), 'template', ['raw']))
        for h in me.get('history', []):
            for l in h.get('attrs', []) + h.get('reply', []):
                if (l.get('class') != 'diagnostic' or l.get('secret')) and 'text' in l:
                    bad.append(('%s/%s' % (me['class'], me['inst']), 'history', ['text']))
    return bad


def check(r, a, exe, label=''):
    scn = json.load(open(os.path.join(MIB_SCN, 'secrets.json')))
    can = scn['canaries']
    for map_name, mib_name in CASES:
        for consent in (False, True):
            tag = '%s%s_%s' % (label, mib_name, 'consent' if consent else 'noconsent')
            svcmap, mib, txt, p = run_case(a, exe, map_name, mib_name, consent, tag)
            if not r.ok(txt is not None and '# pon_watch snapshot' in txt, '%s: pon_watch wrote a snapshot' % tag, p.stderr[-600:]):
                continue
            m = section(txt, 'service_map.json')
            b = section(txt, 'mib.json')
            mode = 'consent' if consent else 'no consent'
            cc = section(txt, 'cred_change.json')
            r.ok(cc is not None and cc.get('cred_change') == CRED_CHANGE['cred_change'],
                 '%s: cred_change.json (%s) keeps every boolean (TASKS #572)' % (tag, mode), txt[txt.find('cred_change'):][:300])
            od = section(txt, 'omcid.json')
            om = (od or {}).get('omcid') or {}
            ids = ('ZQ619VERSION', 'ZQ619EQUIPMENT')     # the personal identity texts
            makers = ('QWXY', '51575859')                # D40: the vendor id sent (a maker code), text and hex — every report
            r.ok(om.get('mib', {}).get('template') == 'data_1v_8q.ini' and om.get('mib', {}).get('edits', {}).get('moved') ==
                 OMCID_DOC['omcid']['mib']['edits']['moved'] and om.get('iop_mask') == OMCID_DOC['omcid']['iop_mask'],
                 '%s: omcid.json (%s) keeps the template, the moved ids and the IOP mask (TASKS #619)' % (tag, mode),
                 txt[txt.find('omcid.json'):][:300])
            pe = status_check.persona_of_doc(section(txt, 'persona.json')) or {}   # W1408: the identity's own document
            pp = {c.get('id'): c for c in pe.get('cells') or [] if isinstance(c, dict)}
            pc = (status_check.owner_of_doc(section(txt, 'owner.json')) or {}).get('changes') or []
            r.ok(sorted(pp) == ['omcc', 'vendor_id'] and get(pp['omcc'], ('in_force', 'value')) == '160' and
                 get(pp['omcc'], ('model', 'hex')) == 'a0' and get(pp['vendor_id'], ('owner', 'value')) == 'QWXY' and
                 get(pp['vendor_id'], ('in_force', 'hex')) == '51575859' and get(pp['vendor_id'], ('model', 'value')) == 'SPGA' and
                 'changes' not in pe and pe.get('model_key') == '00112233445566ff',
                 '%s: persona.json (%s): the profile keeps a model row and the vendor id row whole (D40), and holds no owner\'s '
                 'change (W1189, W1419 P1)' % (tag, mode), str(pe)[:400])
            r.ok(len(pc) == 1 and pc[0].get('state') == 'applied' and pc[0].get('uci') == 'gpon.onu.equipment_id' and
                 (pc[0].get('value') == 'ZQ619EQUIPMENT') == consent,
                 '%s: owner.json (%s): collected (W1334 part G1b), its row kept %s' % (
                     tag, mode, 'with its personal value' if consent else 'without its personal value'),
                 str(pc)[:300])
            r.ok((consent and all(v in txt for v in ids)) or (not consent and not [v for v in ids if v in txt]),
                 '%s: omcid.json identity texts / bytes %s (TASKS #619)' % (tag, 'kept' if consent else 'dropped'),
                 [v for v in ids if (v in txt) != consent])
            r.ok(all(v in txt for v in makers), '%s: omcid.json\'s vendor id (a maker code) kept, text and hex, %s (D40)' % (tag, mode),
                 [v for v in makers if v not in txt])
            sw = ((section(txt, 'olt_requests.json') or {}).get('olt_requests') or {}).get('sw_download')
            def swget(d, path):
                for k in path.split('.'):
                    if not isinstance(d, dict) or k not in d:
                        return '<absent>'
                    d = d[k]
                return d
            if r.ok(isinstance(sw, dict), '%s: olt_requests.json (%s) is collected with its sw_download (W1451 AL)' % (tag, mode),
                    txt[txt.find('olt_requests'):][:300]):
                dlost = [k for k in OLTREQ_DIAG if swget(sw, k) != swget(OLTREQ_SW, k)]
                r.ok(not dlost, '%s: sw_download (%s) keeps the pushed firmware\'s diagnostic members: format, first bytes, how the '
                     'version was found, where the copy went, the stream\'s and the sink\'s state (W1451 AL)' % (tag, mode), dlost)
                pv = [k for k in OLTREQ_PERSONAL if (swget(sw, k) == swget(OLTREQ_SW, k)) != consent]
                leak = [v for v in ('ZQ1451VERSN', 'ZQ1451RELEASE7', '192.0.2.77') if (v in txt) != consent]
                r.ok(not pv and not leak, '%s: sw_download\'s version, release and sink target %s (W1451 AL)' % (
                    tag, 'kept with consent' if consent else 'in no report without consent'), (pv, leak))
            d38f = [f for c in (D38_LOID, D38_LPWD) for f in (c, c.encode().hex(), c.encode().hex().upper()) if f in txt]
            r.ok(od is not None and not d38f, '%s: omcid.json\'s LOID pair (secret) in no report, %s (D38)' % (tag, mode), d38f)
            raw = txt[txt.find('omci-ng zz_d38.json'):][:600]
            if consent:
                r.ok('ZQTC********' in raw and '5A6B7C8D' not in txt and 'ZQ815RAWLOID' not in txt and '02:1a:2b:3c:4d:99' in raw,
                     '%s: a raw document with consent: the serial keeps only its vendor code, the loid value gone, the MAC kept '
                     '(D38: credentials never included)' % tag, raw)
            else:
                r.ok('5A6B7C8D' not in txt and 'ZQ815RAWLOID' not in txt and '02:1a:2b:3c:4d:99' not in txt,
                     '%s: a document the schema does not know is left out without consent' % tag, raw)
            r.ok(m is not None and nonull(m.get('services')) == nonull(svcmap['services']) and
                 m.get('router_point') == svcmap.get('router_point') and nonull(m.get('conflicts')) == nonull(svcmap.get('conflicts'))
                 and len(svcmap['services']) > 0,
                 '%s: service_map.json (%s) keeps the services, the router point and the conflicts (%d services)' %
                 (tag, mode, len(svcmap['services'])), txt[txt.find('omci-ng service_map.json'):][:400])
            if not r.ok(b is not None and b.get('tool') == 'mib', '%s: the mib.json section is there (tool mib)' % tag,
                        txt[txt.find('mib.json'):][:300]):
                continue
            want = {(me['class'], me['inst']) for me in mib['mib']['mes']}
            got = {(me['class'], me['inst']) for me in b['mib'].get('mes', [])}
            r.ok(want == got, '%s: every ME (%d) by class + instance' % (tag, len(want)), sorted(want ^ got)[:6])
            fx = {(me['class'], me['inst']): me for me in mib['mib']['mes']}
            lost, kept171 = [], 0
            for me in b['mib'].get('mes', []):
                for n, v in fx[(me['class'], me['inst'])]['attrs'].items():
                    if v.get('class') == 'diagnostic' and not v.get('secret'):
                        g = (me.get('attrs') or {}).get(n, {})
                        for k in ('raw', 'v', 'rows'):
                            if k in v and g.get(k) != v[k]:
                                lost.append('%d/%d:%s.%s' % (me['class'], me['inst'], n, k))
                        if me['class'] == 171 and v.get('rows') and g.get('rows') == v['rows']:
                            kept171 += len(v['rows'])
            r.ok(not lost, '%s: every DIAGNOSTIC value keeps its bytes (raw / v / rows)' % tag, lost[:8])
            if consent:                                 # W753: with consent the user shares personal values whole (D12)
                plost, pn = [], 0
                for me in b['mib'].get('mes', []):
                    for n, v in fx[(me['class'], me['inst'])]['attrs'].items():
                        if v.get('class') == 'personal' and not v.get('secret'):
                            g = (me.get('attrs') or {}).get(n, {})
                            for k in ('raw', 'v', 'rows'):
                                if k in v:
                                    pn += 1
                                    if g.get(k) != v[k]:
                                        plost.append('%d/%d:%s.%s=%r' % (me['class'], me['inst'], n, k, g.get(k)))
                r.ok(pn > 0 and not plost, '%s: with consent every PERSONAL value keeps its bytes (raw / v / rows; %d checked)'
                     % (tag, pn), plost[:8])
            if any(me['class'] == 171 and me['attrs'].get('6', {}).get('rows') for me in mib['mib']['mes']):
                r.ok(kept171 > 0, '%s: the ME 171 rules (32 hex digits each) are kept (%d rows)' % (tag, kept171))
            if not consent:
                pb = personal_bytes(b)
                r.ok(not pb, '%s: no personal / secret value keeps a byte' % tag, pb[:6])
            sec = [can[k] for k in SECRET_KEYS]
            forms = lambda c: (c, c.encode().hex(), c.encode().hex().upper())
            if mib_name == 'secrets':
                if not consent:
                    leak = [c for c in can.values() for f in forms(c) if f in txt]
                    r.ok(not leak, '%s: no canary of the secrets scenario (all %d), text or hex' % (tag, len(can)), leak)
                else:
                    leak = [c for c in sec for f in forms(c) if f in txt]
                    gone = [can[k] for k in PERSONAL_KEYS if not any(f in txt for f in forms(can[k]))]
                    r.ok(not leak and not gone, '%s: every PERSONAL canary kept (OLT-G identity, IP host name, large string), no '
                         'CREDENTIAL canary (%d) (D38)' % (tag, len(sec)), (leak, gone))


def schema_read():
    """the schema the logger strips with (W1334 §5.6 rule 7: every contracted member is the schema's since part O6a) -> its path
    and its object; None and why when it does not read"""
    try:
        return SCHEMA, json.load(open(SCHEMA))
    except (OSError, ValueError) as e:
        return None, str(e)


def leaf_classes(spec, path=()):
    """{(member, …): class} of every leaf of an object spec (the schema's own form: "type|class", objects, a list's item)"""
    out = {}
    if isinstance(spec, str):
        out[path] = spec.split('|')[1]
    elif isinstance(spec, list) and spec and spec[0] == 'list':
        out.update(leaf_classes(spec[1], path))
    elif isinstance(spec, dict):
        for k, v in spec.items():
            if not k.startswith('__'):
                out.update(leaf_classes(v, path + (k,)))
    return out


def get(o, path):
    for k in path:
        if not isinstance(o, dict) or k not in o:
            return KeyError
        o = o[k]
    return o


def halves(w):
    """W1418 B1 / W1419: the halves of a cells[] row that hold a value (owner only when there is one) -> [(name, half)]"""
    return [(h, w[h]) for h in ('model', 'owner', 'in_force') if isinstance(w.get(h), dict)]


def run_persona(a, exe, schema, doc, consent, tag):
    d = os.path.join(a.work, tag)
    shutil.rmtree(d, ignore_errors=True)
    ng = os.path.join(d, 'omci-ng')
    os.makedirs(ng)
    open(os.path.join(ng, 'persona.json'), 'w').write(json.dumps(doc, separators=(',', ':')) + '\n')
    out = os.path.join(d, 'once.out')
    argv = [exe, '--once', out, '--dir', os.path.join(d, 'pw'), '--omci-ng-dir', ng, '--omci-trace', '',
            '--omci-mib', '', '--schema', schema, '--no-dmesg', '--no-logread', '--no-proc',
            '--status', '', '--pack', '', '--onu-dev', '/dev/null', '--optic-dev', '/dev/null'] + (['--collect-personal'] if consent else [])
    p = subprocess.run(argv, capture_output=True, text=True, timeout=300)
    txt = open(out, encoding='utf-8', errors='replace').read() if os.path.exists(out) else ''
    return status_check.persona_of_doc(section(txt, 'persona.json')), p


# W1334 part G1b (W1432 §8): an INSTALLED model's free text is its file's author's — the schema's class `authored`: kept as
# diagnostic, personal where the document says its model is installed (persona.json `base.local`, a library entry's `installed`),
# the family's / module's words (`source`) apart. Proof: every authored member of persona.json (the fullest fixture) and of a
# library.json gets a synthetic contact-like text; through the real logger with the schema, as an installed model and as a
# shipped one, both modes
def plant_authored(spec, v, rows, path=(), src=None):
    """v with a distinct synthetic contact-like text in every `authored` leaf the document has (a null one too); rows gets
    (path, text, the leaf's object's source)"""
    if isinstance(spec, str):
        if spec.split('|')[1] == 'authored' and (v is None or isinstance(v, str)):
            s = 'ZQ Contact%02d zq.person%02d@example.invalid +00 5550%03d' % (len(rows), len(rows), len(rows))
            rows.append((path, s, src))
            return s
        return v
    if isinstance(spec, list) and spec and spec[0] == 'list':
        if isinstance(v, list):
            return [plant_authored(spec[1], x, rows, path + (i,), src) for i, x in enumerate(v)]
        return v
    if isinstance(spec, dict) and isinstance(v, dict):
        s = v.get('source') if isinstance(v.get('source'), str) else None
        return {k: (plant_authored(spec[k], x, rows, path + (k,), s) if k in spec and not k.startswith('__') else x)
                for k, x in v.items()}
    return v


def check_installed(r, a, exe):
    schema, merged = schema_read()
    if not r.ok(schema is not None, 'installed model: the schema reads', merged):
        return
    pspec, lspec = merged['tools']['persona'], merged['tools']['library']
    base = json.load(open(os.path.join(PCELLS, 'persona.fullest.json')))
    lib = {"v": 1, "devices": [                         # (a BARE document, as omcid writes it: omcid_main.c lib_doc_write)
        {"name": "zq_inst", "label": "ZQ Inst", "oem": None, "operators": ["x"], "installed": True},
        {"name": "zq_ship", "label": "ZQ Ship", "oem": None, "operators": ["y"], "installed": False}]}
    for local in (True, False):
        prows, lrows = [], []
        doc = json.loads(json.dumps(base))
        doc['persona'] = plant_authored(pspec, doc['persona'], prows)
        doc['persona']['base']['local'] = local
        ldoc = json.loads(json.dumps(lib))
        ldoc = plant_authored(lspec, ldoc, lrows)
        kept_src = [x for x in prows if x[2] in ('family', 'module')]
        if not r.ok(len(prows) >= 8 and kept_src and len(lrows) == 4,
                    'installed model: the documents carry authored members to plant (%d in persona.json, %d of them the '
                    'family\'s / module\'s; %d in library.json)' % (len(prows), len(kept_src), len(lrows))):
            continue
        for consent in (False, True):
            tag = 'installed_%s_%s' % ('local' if local else 'shipped', 'consent' if consent else 'noconsent')
            d = os.path.join(a.work, tag)
            shutil.rmtree(d, ignore_errors=True)
            ng = os.path.join(d, 'omci-ng')
            os.makedirs(ng)
            open(os.path.join(ng, 'persona.json'), 'w').write(json.dumps(doc, separators=(',', ':')) + '\n')
            open(os.path.join(ng, 'library.json'), 'w').write(json.dumps(ldoc, separators=(',', ':')) + '\n')
            out = os.path.join(d, 'once.out')
            argv = [exe, '--once', out, '--dir', os.path.join(d, 'pw'), '--omci-ng-dir', ng, '--omci-trace', '',
                    '--omci-mib', '', '--schema', schema, '--no-dmesg', '--no-logread', '--no-proc',
                    '--status', '', '--pack', '', '--onu-dev', '/dev/null', '--optic-dev', '/dev/null'] + \
                (['--collect-personal'] if consent else [])
            p = subprocess.run(argv, capture_output=True, text=True, timeout=300)
            txt = open(out, encoding='utf-8', errors='replace').read() if os.path.exists(out) else ''
            # library.json goes to the archive's root at pack time (library_doc): the same root packed
            tgz = os.path.join(d, 'r.tgz')
            pk = subprocess.run([exe, '--pack-only', '--dir', os.path.join(d, 'pw'), '--pack', tgz, '--omci-ng-dir', ng,
                                 '--omci-trace', '', '--omci-mib', '', '--schema', schema] + (['--collect-personal'] if consent else []),
                                capture_output=True, text=True, timeout=300)
            ltxt = ''
            if os.path.exists(tgz):
                with tarfile.open(tgz) as tf:
                    for m in tf.getmembers():
                        if os.path.basename(m.name) == 'library.json' and m.isfile():
                            ltxt = tf.extractfile(m).read().decode('utf-8', 'replace')
            if not r.ok(section(txt, 'persona.json') and '"devices"' in ltxt,
                        '%s: the report carries persona.json and library.json' % tag, (p.stderr[-300:], pk.stderr[-300:])):
                continue
            bad = []
            for path, s, src in prows:
                keep = consent or not local or src in ('family', 'module')
                if (s in txt) != keep:
                    bad.append('persona %s (source %s): %s' % ('.'.join(map(str, path)), src, 'gone' if keep else 'LEFT'))
            for path, s, src in lrows:
                keep = consent or not path[1] == 0            # devices[0] is the installed entry
                if (s in ltxt) != keep:
                    bad.append('library %s: %s' % ('.'.join(map(str, path)), 'gone' if keep else 'LEFT'))
            r.ok(not bad, '%s: a synthetic contact-like text in every authored member — %s' % (tag, (
                'kept everywhere (consent)' if consent else
                'kept everywhere (a shipped model; the installed library entry\'s texts go)' if not local else
                'none leaves but the family\'s / module\'s words; the installed library entry\'s go, the shipped one\'s stay')), bad[:8])


def check_cells(r, a, exe, label='', table=None, doc_mut=None):
    """W1334 G1: the four persona.json fixtures through the logger with the schema, both modes (above). doc_mut: a function
    changing the document the LOGGER reads (a copy), the expectation staying the fixture's — the document mutants"""
    schema, merged = schema_read()
    if not r.ok(schema is not None, '%spersona cells: the schema reads' % label, merged):
        return
    cells_spec = merged['tools']['persona']['cells'][1]
    leaves = leaf_classes(cells_spec)
    sys.path.insert(0, os.path.join(NG, 'tools'))
    import profile_fields_src
    report = {f['id']: f['report'] for f in profile_fields_src.fields()}
    for fx in PCELL_FX:
        doc = json.load(open(os.path.join(PCELLS, 'persona.%s.json' % fx)))
        want = doc['persona']['cells']
        for consent in (False, True):
            tag = '%spcells_%s_%s' % (label, fx, 'consent' if consent else 'noconsent')
            mode = 'consent' if consent else 'no consent'
            sent = doc
            if doc_mut:
                sent = json.loads(json.dumps(doc))
                doc_mut(sent)
            pe, p = run_persona(a, exe, schema, sent, consent, tag)
            got = (pe or {}).get('cells')
            if not r.ok(isinstance(got, list) and [c.get('id') for c in got] == [c['id'] for c in want],
                        '%s: persona.json (%s) carries every cells[] row (%d), in order' % (tag, mode, len(want)),
                        (p.stderr[-300:], str(pe)[:300])):
                continue
            bad = []
            for w, g in zip(want, got):
                if 'class' in w or 'class' in g:
                    bad.append('%s: a row-level class (the ruled form: each half holds its own)' % w['id'])
                for h, wh in halves(w):
                    if get(g, (h, 'class')) != wh.get('class') or (w['id'] in report and wh.get('class') != report[w['id']]):
                        bad.append('%s.%s: class %r (fixture %r, PROFILE_FIELDS report %r)' % (
                            w['id'], h, get(g, (h, 'class')), wh.get('class'), report.get(w['id'])))
                for path, cls in sorted(leaves.items()):
                    wv = get(w, path)
                    if wv is KeyError:
                        continue                        # the parent is null in this row (owner: null)
                    own = get(w, path[:-1] + ('class',))     # an `own` leaf: its OBJECT's class member (the schema's rule)
                    src = get(w, path[:-1] + ('source',))    # (W1334 part G1b: an `authored` leaf — the document's own text)
                    local = (doc['persona'].get('base') or {}).get('local') is True
                    keep = cls == 'diagnostic' or (cls == 'personal' and consent) or \
                        (cls == 'own' and (own == 'diagnostic' or consent)) or \
                        (cls == 'authored' and (consent or not local or src in ('family', 'module')))
                    gv = get(g, path)
                    if not keep:
                        if gv is not KeyError and gv is not None:
                            bad.append('%s.%s: kept (%r) — its class %s, %s' % (w['id'], '.'.join(path), gv, cls, mode))
                    elif wv is not None and gv != wv:              # (part G1b: a kept 32-hex value keeps its digits)
                        bad.append('%s.%s: %r, the fixture %r — its class %s keeps it (%s)' % (w['id'], '.'.join(path), gv, wv, cls, mode))
                if table is not None and not consent and w['in_force']['class'] == 'diagnostic':
                    fv = get(w, ('in_force', 'value'))
                    table[(w['id'], fx)] = {
                        'cells': None if fv in (KeyError, None) else get(g, ('in_force', 'value')) not in (KeyError, None)}
            r.ok(not bad, '%s: every cells[] row keeps its id and each half its class (its report), each member exactly '
                 'where the schema\'s class keeps it (%s)' % (tag, mode), bad[:8])


# ---- W1334 part O9c: THE PADDING the label texts are laid with — persona.base.ident_pad, a model member of class diagnostic: the
# four fixtures (nul) and a copy of the model fixture planted `space` (synthetic: its label cells' blank-laid bytes beside it are
# the renderer's own form, O9b) through the real logger with the schema, both modes: the member kept with its value
def check_padding(r, a, exe, schema=None, label=''):
    schema = schema or SCHEMA
    docs = []
    for fx in PCELL_FX:
        docs.append((fx, json.load(open(os.path.join(PCELLS, 'persona.%s.json' % fx)))))
    sp = json.loads(json.dumps(docs[[f for f, _ in docs].index('model')][1]))
    sp['persona']['base']['ident_pad'] = 'space'
    docs.append(('model_space', sp))
    for fx, doc in docs:
        for consent in (False, True):
            tag = '%spad_%s_%s' % (label, fx, 'consent' if consent else 'noconsent')
            pe, p = run_persona(a, exe, schema, doc, consent, tag)
            want = doc['persona']['base']['ident_pad']
            r.ok(want in ('nul', 'space') and get(pe or {}, ('base', 'ident_pad')) == want,
                 '%s: persona.base.ident_pad (%s) kept by the report (%s)' % (tag, want, 'consent' if consent else 'no consent'),
                 (get(pe or {}, ('base', 'ident_pad')), p.stderr[-200:]))


def schema_pad_personal(a):
    """a schema mutant (part O9c): persona.base.ident_pad classed personal — a no-consent report then drops the padding"""
    sc = json.load(open(SCHEMA))
    b = sc['tools']['persona']['base']
    b['ident_pad'] = b['ident_pad'].replace('|diagnostic', '|personal')
    path = os.path.join(a.work, 'schema_pad_personal.json')
    json.dump(sc, open(path, 'w'))
    return path


# ---- W1334 part G1b: THE DAEMON'S OWN DOCUMENTS — persona.json and owner.json as omcid's renderer writes them for a custom
# profile on a shipped model (tools/corpus/profile_rt.c `resolve`: omcid's resolver and its three renderers over a unit root, the
# round trip's harness), collected by the real logger built with its test seam (a fake `uci` / `fw_printenv` print the root's
# configuration, as the unit's would), both consent modes
G1B_ID = {"vendor_id": "ZQXB", "equipment_id": "ZQG1BEQUIP01", "ont_version": "ZQG1BHWVER1", "omcid_version": "ZQG1BSWVER0",
          "omcid_version2": "ZQG1BSWVER1", "omcc_version": "160", "uni_type": "veip", "veip_layout": "prx126", "ip_hosts": "3",
          "pon_slot": "5"}
G1B_LABEL = "ZQ G1b label"
G1B_CELLS = ["256.4=2", "257.3=4660", "7.0.2=1", "7.0.3=1", "7.0.4=1", "7.0.5=ZQPRODA", "7.0.6=00112233445566778899aabbccddeeff",
             "7.1.2=1", "7.1.3=0", "7.1.4=1", "7.1.5=ZQPRODB", "7.1.6=ffeeddccbbaa99887766554433221100"]
G1B_POLICY = ["unsupported=success", "dying_gasp=off", "iop_mask=16", "card_identity=all"]
G1B_PERSONAL = [G1B_ID[k] for k in ("equipment_id", "ont_version", "omcid_version", "omcid_version2")] + [G1B_LABEL]
# G1.4's table: the identity values of report class diagnostic a remote diagnosis reads (W1334_parts/G1.md G1.4)
G14_IDS = ("vendor_id", "omcc", "tm_option", "product_code", "sw_committed_0", "sw_active_0", "sw_valid_0", "sw_product_0",
           "sw_hash_0", "sw_committed_1", "sw_active_1", "sw_valid_1", "sw_product_1", "sw_hash_1", "card_identity", "iop_mask",
           "shape.template", "shape.uni_type", "shape.veip_layout", "shape.pon_slot", "shape.ip_hosts", "unsupported", "dying_gasp")


def uci_show(conf):
    """`uci show gpon` of a UCI file (config / option / list lines, single-quoted values as uci_text writes them)"""
    out, sec, lists = [], None, {}
    for line in conf.splitlines() + ["config end 'end'"]:
        m = re.match(r"config (\w+) '([^']*)'", line)
        if m:
            for k, items in lists.items():
                out.append("gpon.%s.%s=%s" % (sec, k, " ".join("'%s'" % i for i in items)))
            lists, sec = {}, m.group(2)
            if sec != "end":
                out.append("gpon.%s=%s" % (sec, m.group(1)))
            continue
        m = re.match(r"\t(option|list) (\w+) '([^']*)'", line)
        if m and m.group(1) == "option":
            out.append("gpon.%s.%s='%s'" % (sec, m.group(2), m.group(3)))
        elif m:
            lists.setdefault(m.group(2), []).append(m.group(3))
    return "\n".join(out) + "\n"


def rendered_docs(a):
    """-> (persona.json, owner.json, the root's `uci show gpon`, its env, the model's name) from omcid's own renderer; Broken"""
    sys.path.insert(0, os.path.join(NG, 'tools', 'corpus'))
    import profile_roundtrip as rt
    lp = os.path.join(NG, 'build', 'personas.json')
    if not os.path.isfile(lp):
        raise rt.Broken("%s missing (make library)" % lp)
    lib = json.load(open(lp))
    sys.path.insert(0, os.path.join(NG, 'src', 'presets'))
    import lib_dist
    fam = {f["name"]: f for f in lib.get("families") or []}
    dev = next((d for d in lib_dist.views(lib) if d.get("evidence") == "model" and
                (fam.get(d.get("family") or "") or {}).get("maker_codes")), None)
    if dev is None:
        raise rt.Broken("no shipped model of a family with a maker code in the library")
    _cr, s2 = rt.stock2_dir()
    binary = rt.build(os.path.join(a.work, 'profile_rt'))
    onu = dict(G1B_ID, **{rt.PROFILE_KEY: {"base": dev["name"], "label": G1B_LABEL, "cell": G1B_CELLS, "policy": G1B_POLICY,
                                          "fact": ["-model.fixed_answers"]}})
    env = {"nSerial": fam[dev["family"]]["maker_codes"][0] + rt.SN}
    root = rt.make_root(os.path.join(a.work, 'g1b_root'), lib, onu, env, s2)
    line = rt.resolve(binary, root)
    conf = open(os.path.join(root, 'etc/config/gpon')).read()
    env_txt = "".join("%s=%s\n" % kv for kv in sorted(env.items()))
    envl = {"schema": "omci-ng/1", "tool": "omcid", "version": "omci-utils-ng omcid 1", "pid": 1712}
    pdoc = dict(envl, persona=line["persona"], uptime_s=3, updated_s=42)
    odoc = dict(envl, owner=line["owner"], uptime_s=3, updated_s=42)
    return pdoc, odoc, uci_show(conf), env_txt, dev["name"], rt.PROFILE


def run_rendered(a, exe, pdoc, odoc, show, env_txt, consent, tag):
    d = os.path.join(a.work, tag)
    shutil.rmtree(d, ignore_errors=True)
    ng, fb, root = os.path.join(d, 'omci-ng'), os.path.join(d, 'bin'), os.path.join(d, 'root')
    for x in (ng, fb, os.path.join(root, 'etc/config')):
        os.makedirs(x)
    open(os.path.join(ng, 'persona.json'), 'w').write(json.dumps(pdoc, separators=(',', ':')) + '\n')
    open(os.path.join(ng, 'owner.json'), 'w').write(json.dumps(odoc, separators=(',', ':')) + '\n')
    open(os.path.join(d, 'show.txt'), 'w').write(show)
    open(os.path.join(d, 'env.txt'), 'w').write(env_txt)
    for name, body in (('uci', '#!/bin/sh\n[ "$1" = -q ] && shift\n[ "$1 $2" = "show gpon" ] && exec cat \'%s\'\nexit 1\n' %
                        os.path.join(d, 'show.txt')),
                       ('fw_printenv', '#!/bin/sh\nexec cat \'%s\'\n' % os.path.join(d, 'env.txt'))):
        p = os.path.join(fb, name)
        open(p, 'w').write(body)
        os.chmod(p, 0o755)
    e = dict(os.environ, PW_TEST_PATH="PATH=" + fb + ":/usr/bin:/bin", PW_TEST_ROOT=root)
    out = os.path.join(d, 'once.out')
    argv = [exe, '--once', out, '--dir', os.path.join(d, 'pw'), '--omci-ng-dir', ng, '--omci-trace', '',
            '--omci-mib', '', '--schema', SCHEMA, '--no-dmesg', '--no-logread', '--no-proc',
            '--status', '', '--pack', '', '--onu-dev', '/dev/null', '--optic-dev', '/dev/null'] + (['--collect-personal'] if consent else [])
    p = subprocess.run(argv, capture_output=True, text=True, timeout=300, env=e)
    txt = open(out, encoding='utf-8', errors='replace').read() if os.path.exists(out) else ''
    return txt, p


def check_rendered(r, a, exe, docs, label='', counts=None):
    """W1334 part G1b: the renderer's persona.json / owner.json through the logger — each value by the class beside it"""
    pdoc0, odoc0, show, env_txt, model, pname = docs
    schema = json.load(open(SCHEMA))
    cells_leaves = leaf_classes(schema['tools']['persona']['cells'][1])
    serial_digits = env_txt.strip().split('=', 1)[1][4:]
    for variant in ('rendered',):
        pdoc = json.loads(json.dumps(pdoc0))
        for consent in (False, True):
            tag = '%sg1b_%s_%s' % (label, variant, 'consent' if consent else 'noconsent')
            mode = 'consent' if consent else 'no consent'
            txt, p = run_rendered(a, exe, pdoc, odoc0, show, env_txt, consent, tag)
            pe = status_check.persona_of_doc(section(txt, 'persona.json'))
            ow = status_check.owner_of_doc(section(txt, 'owner.json'))
            if not r.ok(isinstance(pe, dict) and isinstance(ow, dict),
                        '%s: the renderer\'s persona.json and owner.json are both in the report (%s)' % (tag, mode),
                        (p.stderr[-400:], txt[txt.find('omci-ng persona'):][:300])):
                continue
            want, got = pdoc['persona']['cells'], pe.get('cells') or []
            bad, n = [], {'diagnostic': 0, 'personal': 0, 'rows': len(want)}
            if [c['id'] for c in got] != [c['id'] for c in want]:
                bad.append('the cells[] rows: %s' % [c.get('id') for c in got][:6])
            for w, g in zip(want, got):
                for h, wh in halves(w):
                    for m in ('value', 'hex'):
                        wv, gv = wh.get(m), get(g, (h, m))
                        if wv is None:
                            continue
                        keep = wh['class'] == 'diagnostic' or consent
                        n[wh['class']] = n.get(wh['class'], 0) + 1
                        if keep and gv != wv:
                            bad.append('%s.%s.%s: %r, the document %r (class %s, kept in this mode)' % (w['id'], h, m, gv, wv, wh['class']))
                        elif not keep and gv not in (KeyError, None):
                            bad.append('%s.%s.%s: kept (%r) — class %s' % (w['id'], h, m, gv, wh['class']))
            r.ok(not bad and n['personal'] > 0 and n['diagnostic'] > 0,
                 '%s: every cells[] value of the renderer\'s document (%d rows) kept exactly where its half\'s class keeps it — %d '
                 'diagnostic, %d personal values (%s)' % (tag, n['rows'], n['diagnostic'], n['personal'], mode), bad[:8])
            g14 = {c['id']: c for c in got}
            lost = [i for i in G14_IDS if get(next((w for w in want if w['id'] == i), {}), ('in_force', 'value')) not in (KeyError, None)
                    and get(g14.get(i, {}), ('in_force', 'value')) in (KeyError, None)]
            have = [i for i in G14_IDS if get(next((w for w in want if w['id'] == i), {}), ('in_force', 'value')) not in (KeyError, None)]
            r.ok(not lost and len(have) == len(G14_IDS),
                 '%s: every identity value of G1.4\'s table (%d) is in force in the document and kept by the report (%s)' % (
                     tag, len(G14_IDS), mode), (lost, sorted(set(G14_IDS) - set(have))))
            # (part O9c: the padding the label texts are laid with — a model member, diagnostic: kept in both modes)
            r.ok(get(pe, ('base', 'ident_pad')) == pdoc['persona']['base']['ident_pad'] in ('nul', 'space'),
                 '%s: persona.base.ident_pad (%s) kept by the report (%s)' % (tag, pdoc['persona']['base']['ident_pad'], mode),
                 get(pe, ('base', 'ident_pad')))
            # owner.json: every row kept, its value by the row's class
            wrows, grows = odoc0['owner']['changes'], ow.get('changes') or []
            ob, on = [], {'diagnostic': 0, 'personal': 0}
            if len(wrows) != len(grows) or ow.get('changes_n') != odoc0['owner']['changes_n']:
                ob.append('%d rows of %d, changes_n %r' % (len(grows), len(wrows), ow.get('changes_n')))
            for w, g in zip(wrows, grows):
                if (g.get('state'), g.get('field'), g.get('n'), g.get('class')) != (w['state'], w['field'], w['n'], w['class']):
                    ob.append('a row moved: %r against %r' % (g, w))
                if w.get('value') is None:
                    continue
                on[w['class']] = on.get(w['class'], 0) + 1
                keep = w['class'] == 'diagnostic' or consent
                if keep and g.get('value') != w['value']:
                    ob.append('%s[%r]: value %r, the document %r' % (w['uci'], w['n'], g.get('value'), w['value']))
                elif not keep and g.get('value') is not None:
                    ob.append('%s[%r]: value kept (class personal)' % (w['uci'], w['n']))
            r.ok(not ob and on['personal'] > 0 and on['diagnostic'] > 0,
                 '%s: owner.json keeps every changes[] row (%d) and its value exactly where the row\'s class keeps it — %d '
                 'diagnostic, %d personal values (%s)' % (tag, len(wrows), on['diagnostic'], on['personal'], mode), ob[:6])
            ident = section(txt, 'persona.json'), section(txt, 'owner.json')
            itxt = json.dumps(ident)
            leak = [v for v in G1B_PERSONAL + [pname] if v in itxt]
            if consent:
                r.ok(not [v for v in G1B_PERSONAL[:4] if v not in itxt] and pname in itxt,
                     '%s: with consent the personal values and the custom profile\'s name are in the identity documents' % tag,
                     [v for v in G1B_PERSONAL[:4] + [pname] if v not in itxt])
            else:
                r.ok(not leak and '<profile.name>' in itxt,
                     '%s: no personal value, label or custom profile name (%s) in the identity documents; the name reads '
                     '<profile.name>' % (tag, pname), leak)
            r.ok(serial_digits not in txt and serial_digits.lower() not in txt,
                 '%s: the serial\'s digits in no report (a credential, D38: %s)' % (tag, mode))
            r.ok(model in itxt, '%s: the model\'s name (%s, a library model: diagnostic) is kept' % (tag, model))
            if counts is not None and not consent:
                counts[variant] = (n, on)


def _personal_as_diagnostic(doc):
    """a document mutant: every half of a PERSONAL row classed diagnostic — the halves' class ignored, a personal value kept"""
    for c in doc['persona']['cells']:
        for _, hv in halves(c):
            if hv.get('class') == 'personal':
                hv['class'] = 'diagnostic'


def _half_class_dropped(doc):
    """a document mutant: every half's class left out — the stripper then keeps no `own` value, a diagnostic one dropped"""
    for c in doc['persona']['cells']:
        for _, hv in halves(c):
            hv.pop('class', None)


# W1334 G1 / W1419: the cells check against documents whose halves' class the LOGGER reads otherwise; the clause they must fail
DOC_MUTANTS = [('cells_personal_as_diagnostic', _personal_as_diagnostic, 'each member exactly where'),
               ('cells_half_class_dropped', _half_class_dropped, 'each member exactly where')]


MUTANTS = [
    # W1334 G1: persona.json without its tool: left out without consent (its cells[] rows with it)
    ('persona_no_tool', '{ "persona.json", "persona" },', '{ "persona.json.x", "persona" },',
     'carries every cells[] row'),
    # the stripper always runs with --keep-personal (a consent flag that ignores the user): personal values reach the report
    ('stripper_ignores_consent', 'int rc, keep = O.personal ? 1 : 0;', 'int rc, keep = 1;',
     'no personal / secret value keeps a byte'),
    # the hex exemption off: the ME 171 rules (32 hex digits) are blanked again
    ('hexok_off', 'if (!rc && json_blank_x(out.s, out.n, &j, blanked, hexmode))', 'if (!rc && json_blank_x(out.s, out.n, &j, blanked, 0))',
     'the ME 171 rules'),
    # W753: the exemption diagnostic-only again: a consented personal value >= 16 bytes (an equipment id) is blanked
    ('hexok_diag_only', 'int hexmode = HEXOK_DIAG | (O.personal ? HEXOK_PERSONAL : 0);', 'int hexmode = HEXOK_DIAG;',
     'with consent every PERSONAL value keeps its bytes'),
    # TASKS #672: service_map.json without its tool: left out without consent
    ('service_map_no_tool', '{ "service_map.json", "service_map" },', '{ "service_map.json.x", "service_map" },',
     'service_map.json (no consent) keeps the services'),
    # TASKS #572: cred_change.json without its tool: left out without consent (the booleans never reach a masked report)
    ('cred_change_no_tool', '{ "cred_change.json", "cred_change" }', '{ "cred_change.json.x", "cred_change" }',
     'cred_change.json (no consent) keeps every boolean'),
    # TASKS #619: omcid.json without its tool: left out without consent
    ('omcid_no_tool', '{ "omcid.json", "omcid" }', '{ "omcid.json.x", "omcid" }',
     'omcid.json (no consent) keeps the template'),
    # D38 (W815): pon_watch's credential passes gated on consent again (the pre-W815 pd_mask): a raw document with consent
    # keeps the serial's digits and the loid value
    # (W819: re-aimed past the cred_refresh() call that now precedes cred_mask; W857: past the memory look mem_service(0) that
    # now sits between the mask and the consent check — as pon_watch_mutate.py's d38_cred_mask_consent_gated)
    ('cred_mask_consent_gated', '\tcred_mask(b);\n\tmem_service(0);',
     '\tif (O.personal) return;\n\tcred_mask(b);\n\tmem_service(0);', 'credentials never included'),
]


# W1334 part G1b: logger mutants the rendered documents' case must catch (built with the test seam, as that case runs the logger)
RENDERED_MUTANTS = [
    # owner.json without its tool: without consent left out whole, its diagnostic rows with it
    ('owner_no_tool', '{ "owner.json", "owner" },', '{ "owner.json.x", "owner" },', 'owner.json keeps every changes[] row'),
    # the hex exemption of the identity's values off: an image hash (a diagnostic value of G1.4's table) blanked
    ('identity_hex_value_blanked', 'return HEXOK_VALUE | HEXOK_DIAG | (O.personal ? HEXOK_PERSONAL : 0);',
     'return HEXOK_DIAG | (O.personal ? HEXOK_PERSONAL : 0);', 'every cells[] value of the renderer'),
    # the custom profile's name never learned (its section's line, gpon.onu.persona): kept in base.option.value and owner.json's uci
    ('profile_name_kept', '\tmemcpy(pname[npname++], n, l + 1);', '\t(void)0;', 'no personal value, label or custom profile name'),
]


def build(a, src, exe, seam=False):
    """the logger for this host through THE host build (pw_hostbuild.build, W911): omci-utils-ng's libraries it links (the stripper + lib/proc's proc_spawn, W1021) compiled once"""
    try:
        if build.objs is None:
            os.makedirs(os.path.join(a.work, 'pwlib'), exist_ok=True)
            build.objs = pw_hostbuild.omng_libs(os.path.join(a.work, 'pwlib'), a.cc)
        rc, err = pw_hostbuild.build(src, exe, objs=build.objs, selftest=False, cc=a.cc, extra=['-DPW_TEST_SEAM'] if seam else [])
    except pw_hostbuild.Broken as e:
        return False, str(e)
    return rc == 0, (err or '')[-500:]


build.objs = None


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--pon-watch', required=True)
    ap.add_argument('--work', required=True)
    ap.add_argument('--cc', default='gcc')
    ap.add_argument('--mutants', action='store_true')
    a = ap.parse_args()
    a.work = os.path.abspath(a.work)
    os.makedirs(a.work, exist_ok=True)
    for f, what in ((a.pon_watch, 'pon_watch.c'), (SCHEMA, 'the schema')):
        if not os.path.exists(f):
            print('report_d12_test: BROKEN PROBE: %s missing (%s)' % (what, f)); return 2
    for mn, bn in CASES:
        for f in (os.path.join(SVCMAP_FX, mn + '.json'), os.path.join(MIB_FX, bn + '.json')):
            if not os.path.exists(f):
                print('report_d12_test: BROKEN PROBE: fixture %s missing' % f); return 2
    exe = os.path.join(a.work, 'pon_watch')
    ok, err = build(a, a.pon_watch, exe)
    if not ok:
        print('report_d12_test: BROKEN PROBE: pon_watch does not build on this host: ' + err); return 2
    r = R()
    check(r, a, exe)
    table = {}
    check_cells(r, a, exe, table=table)
    check_padding(r, a, exe)
    check_installed(r, a, exe)
    # W1334 part G1b: the renderer's persona.json and owner.json for a custom profile on a shipped model (profile_rt)
    sexe = os.path.join(a.work, 'pon_watch_seam')
    ok, err = build(a, a.pon_watch, sexe, seam=True)
    if not ok:
        print('report_d12_test: BROKEN PROBE: pon_watch (test seam) does not build on this host: ' + err); return 2
    try:
        docs = rendered_docs(a)
    except Exception as e:                  # profile_roundtrip.Broken (no library, no stock2 templates, profile_rt refused)
        print('report_d12_test: BROKEN PROBE: the renderer\'s documents: %s' % e); return 2
    counts = {}
    check_rendered(r, a, sexe, docs, counts=counts)
    for v, (n, on) in sorted(counts.items()):
        print('DATA rendered (%s, model %s), no consent: persona.json cells[] %d rows, %d diagnostic values kept, %d personal dropped; '
              'owner.json %d diagnostic values kept, %d personal dropped' % (v, docs[4], n['rows'], n['diagnostic'], n['personal'],
                                                                           on['diagnostic'], on['personal']))
    # W1334 G1: DATA — the cells[] rows of class diagnostic, per fixture: does a no-consent report carry the value (its in_force
    # value)? "-" = no value there to carry
    print('DATA no-consent report, diagnostic cells[] rows: id / fixture -> cells[] in_force.value kept')
    for (rid, fx), v in sorted(table.items(), key=lambda kv: (PCELL_FX.index(kv[0][1]), kv[0][0])):
        print('DATA   %-22s %-9s cells %s' % (rid, fx, '-' if v['cells'] is None else v['cells']))
    lost = [k for k, v in table.items() if v['cells'] is False]
    print('DATA no consent: %d diagnostic cells[] rows with a value, %d not kept %s' % (
        len([v for v in table.values() if v['cells'] is not None]), len(lost), sorted(lost)[:6]))
    if r.n < 20:
        print('report_d12_test: BROKEN PROBE: only %d checks ran' % r.n); return 2
    if a.mutants and not r.fails:
        src = open(a.pon_watch).read()
        for name, old, new, clause in MUTANTS:
            if src.count(old) != 1:
                r.ok(False, 'mutant %s: STALE (anchor found %d times)' % (name, src.count(old))); continue
            ms = os.path.join(a.work, 'mut_%s.c' % name)
            open(ms, 'w').write(src.replace(old, new))
            me = os.path.join(a.work, 'mut_%s' % name)
            ok, err = build(a, ms, me)
            if not r.ok(ok, 'mutant %s builds' % name, err):
                continue
            rr = R(quiet=True)
            check(rr, a, me, label='mut_%s_' % name)
            check_cells(rr, a, me, label='mut_%s_' % name)
            r.ok(any(clause in f for f in rr.fails), 'mutant caught: %s (by "%s")' % (name, clause), rr.fails[:3] or 'SURVIVED')
        for name, old, new, clause in RENDERED_MUTANTS:
            if src.count(old) != 1:
                r.ok(False, 'mutant %s: STALE (anchor found %d times)' % (name, src.count(old))); continue
            ms = os.path.join(a.work, 'rmut_%s.c' % name)
            open(ms, 'w').write(src.replace(old, new))
            me = os.path.join(a.work, 'rmut_%s' % name)
            ok, err = build(a, ms, me, seam=True)
            if not r.ok(ok, 'mutant %s builds (test seam)' % name, err):
                continue
            rr = R(quiet=True)
            check_rendered(rr, a, me, docs, label='rmut_%s_' % name)
            r.ok(any(clause in f for f in rr.fails), 'mutant caught: %s (by "%s")' % (name, clause), rr.fails[:3] or 'SURVIVED')
        rr = R(quiet=True)
        check_padding(rr, a, exe, schema=schema_pad_personal(a), label='mut_schema_pad_personal_')
        r.ok(any('persona.base.ident_pad' in f for f in rr.fails), 'mutant caught: schema_pad_personal (by "persona.base.ident_pad")',
             rr.fails[:3] or 'SURVIVED')
        for name, fn, clause in DOC_MUTANTS:
            rr = R(quiet=True)
            check_cells(rr, a, exe, label='mut_%s_' % name, doc_mut=fn)
            r.ok(any(clause in f for f in rr.fails), 'mutant caught: %s (by "%s")' % (name, clause), rr.fails[:3] or 'SURVIVED')
    print('RESULT %d checks, %d failed' % (r.n, len(r.fails)))
    return 1 if r.fails else 0


if __name__ == '__main__':
    sys.exit(main())
