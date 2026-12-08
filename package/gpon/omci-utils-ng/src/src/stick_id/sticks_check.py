#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""sticks_check.py — the gate of `omng stick_id`'s reference table, src/stick_id/sticks.json (TASKS #640, W847). TEST ONLY.

    sticks_check.py [--real DIR] [--selftest]

CLAUSES (each prints one line; rc 1 if any fails):
  shape     sticks == 1; every board: a unique id, a name, 1..4 models each {name, eeprom chip|emulated|unknown}, 0..4 lowercase
            64-hex sha256, 0..2 release strings, 0..3 flash maps of 1..16 positive KiB sizes, and at least one sha256 or
            one map (a row nothing can match is dead); every mark: a unique id, a kind key_vendor (key) | key_prefix_version
            (key, marker) | any_key (1..4 keys), a text; preboot ids unique; every OUI "XX:XX:XX" upper-case with a vendor or a
            name; every `src` text (rows and the *_src notes) starts with DATA or INFERENCE; W1178: a board's `bringup`
            (src/common/omng_board.h) holds only known keys, pins named tx_fault / mod_def with a 1..3-digit SoC pin and an
            ASC_RX / ASC_TX / no restriction, asc0_off "1".."3", booleans as booleans, goi_defaults rows [section, key, value]
            (W1435 Z45: no_pads 1..8 distinct 1..3-digit SoC pads, none a board pin's)
            (a goi_defaults section, no quote, no key twice), and each fact its own DATA/INFERENCE *_src; W1183: a board's
            `converted` layout {mtdparts_k: one map of 1..16 sizes, not one of the row's own maps; env: 1..4 [key, value]
            pairs, no key twice, no USER-class key (committed_image / imageN_is_valid change with every flash); text; a
            DATA/INFERENCE src} only on a row with a sha256 (the conversion is read only when S1 names the row)
  vendors   every vendor a mark or an OUI names is a key of src/kb/kb.json `vendors` (the names come from there — never a
            second maker table)
  user      no mark keys on a USER-class env key (nSerial, ethaddr, image_name, imageN_version, preboot, the EEPROM images, our
            stack's own keys…): a user value must never decide a maker (STICK_IDENTIFICATION.md §5 rule 4); a mark on the LOID keys
            (which `sfp_i2c -g` writes for a user's LOID) must carry a `without` key
  maps      no two boards share a flash map or a sha256 (a match must name one row)
  real      (--real DIR = the git-ignored device_backup/, read in place): the sha256 of DIR/mtd0_uboot.bin and every
            DIR/spare/spare_mtd0*.bin is the `sps` row's; the G-010S-P dump's mtd0 (external_repos/*_alcatel_lucent-lantiq_falcon,
            next to DIR) too; fw_zyxel.bin's first 384 KiB (next to DIR) is the `tw` row's. A file that is absent is SKIPPED
            (printed), never a pass: with none present the clause prints SKIPPED
  --selftest each clause on planted bad tables (a mark on nSerial, a vendor not in the KB, a row with no sha and no map, a src
            without a tag, two rows with one map) must fail (BROKEN PROBE if one passes)
rc 0 every clause passes · 1 a clause failed · 2 BROKEN PROBE (a file unreadable, a selftest case passed)
"""
import argparse, copy, glob, hashlib, json, os, re, sys

HERE = os.path.dirname(os.path.abspath(__file__))
STICKS = os.path.join(HERE, 'sticks.json')
KB = os.path.join(HERE, '..', 'kb', 'kb.json')
# USER-class env keys (STICK_IDENTIFICATION.md §1.5 / §5 rule 4) + what our own stack writes into the env
USER_KEYS = {'nSerial', 'ethaddr', 'image_name', 'image0_version', 'image1_version', 'preboot', 'sfp_a0_low_128', 'sfp_a2_info',
             'nPassword', 'ipaddr', 'gatewayip', 'netmask', 'serverip', 'olt_type', 'bootdelay', 'asc', 'asc0', 'baudrate',
             'reboottry', 'rebootcause', 'committed_image', 'image0_is_valid', 'image1_is_valid', 'sgmii_mode',
             'nDyingGaspEnable', 'goi_config', 'goi_calibrated', 'bertEnable', 'tx_fault_pin', 'max_kernel_size',
             'sfp_snapshot'}
# env keys OUR stack (or stock's) writes on a user's action, so a mark on them needs a `without` key whose presence proves the
# user path cannot be the source: omci_loid / omci_lpwd — `sfp_i2c -g` writes them on any unit whose user set a LOID
GUARDED_KEYS = {'omci_loid', 'omci_lpwd'}
# W1169: env keys whose VALUE a user or a cloning guide sets (the cloned ONT's software version: Laz's unit carries a Huawei ONT's
# V5R022..., jpatriarca's a PTIN ONT's 3GN8...): a mark may key on one only as key_value_prefix (a value nobody clones onto a
# stick: the stick's OWN firmware's version) AND with a `without` guard
VALUE_KEYS = {'omci_version'}
EEPROM = ('chip', 'emulated', 'unknown')
KINDS = ('key_vendor', 'key_prefix_version', 'any_key', 'key_value_prefix')
HEX64 = re.compile(r'^[0-9a-f]{64}$')
OUI = re.compile(r'^[0-9A-F]{2}:[0-9A-F]{2}:[0-9A-F]{2}$')


def tagged(s):
    return isinstance(s, str) and (s.startswith('DATA') or s.startswith('INFERENCE'))


def check_shape(d):
    bad = []
    if d.get('sticks') != 1:
        bad.append('sticks is not 1')
    for k in [k for k in d if k.endswith('_src')]:
        if not tagged(d[k]):
            bad.append('%s: not DATA/INFERENCE' % k)
    ids = set()
    for b in d.get('boards', []):
        i = b.get('id')
        if not isinstance(i, str) or not i or i in ids:
            bad.append('board id %r empty or repeated' % i)
        ids.add(i)
        if not isinstance(b.get('name'), str) or not b['name']:
            bad.append('%s: no name' % i)
        ms = b.get('models', [])
        if not 1 <= len(ms) <= 4 or any(not isinstance(m, dict) or not m.get('name') or m.get('eeprom') not in EEPROM for m in ms):
            bad.append('%s: models must be 1..4 {name, eeprom chip|emulated|unknown}' % i)
        if any(isinstance(m, dict) and m.get('vendor') is not None and not isinstance(m['vendor'], str) for m in ms):
            bad.append('%s: a model vendor must be a vendor id or null' % i)
        sh = b.get('uboot_sha256', [])
        if len(sh) > 4 or any(not isinstance(h, str) or not HEX64.match(h) for h in sh):
            bad.append('%s: uboot_sha256 must be 0..4 lowercase 64-hex' % i)
        rel = b.get('uboot_releases', [])
        if not isinstance(rel, list) or len(rel) > 2 or any(not isinstance(r, str) or not r for r in rel) or len(set(rel)) != len(rel):
            bad.append('%s: uboot_releases must be 0..2 distinct non-empty strings' % i)
        maps = b.get('mtdparts_k', [])
        if len(maps) > 3 or any(not isinstance(m, list) or not 1 <= len(m) <= 16 or
                                any(not isinstance(k, int) or isinstance(k, bool) or not 0 < k < 65536 for k in m)
                                for m in maps):
            bad.append('%s: mtdparts_k must be 0..3 maps of 1..16 sizes 1..65535 KiB' % i)
        if not sh and not maps:
            bad.append('%s: neither a sha256 nor a flash map: nothing can match it' % i)
        if not tagged(b.get('src')):
            bad.append('%s: src not DATA/INFERENCE' % i)
        bad += check_bringup(i, b.get('bringup'))
        bad += check_converted(i, b)
    mids = set()
    for m in d.get('marks', []):
        i = m.get('id')
        if not i or i in mids:
            bad.append('mark id %r empty or repeated' % i)
        mids.add(i)
        k = m.get('kind')
        if k not in KINDS:
            bad.append('%s: kind %r' % (i, k))
        if k in ('key_vendor', 'key_prefix_version', 'key_value_prefix') and not m.get('key'):
            bad.append('%s: no key' % i)
        if k in ('key_prefix_version', 'key_value_prefix') and not m.get('marker'):
            bad.append('%s: no marker' % i)
        if k == 'any_key' and not 1 <= len(m.get('keys', [])) <= 4:
            bad.append('%s: any_key needs 1..4 keys' % i)
        if not m.get('text') or not tagged(m.get('src')):
            bad.append('%s: text missing or src not DATA/INFERENCE' % i)
    if len(d.get('marks', [])) > 8:
        bad.append('more than 8 marks (sid_out.mark_hit)')
    pids = [p.get('id') for p in d.get('preboot', [])]
    if len(set(pids)) != len(pids) or any(not p.get('value') or not tagged(p.get('src')) for p in d.get('preboot', [])):
        bad.append('preboot ids repeated, a value empty or a src untagged')
    for o in d.get('ouis', []):
        if not OUI.match(o.get('oui', '')) or not (o.get('vendor') or o.get('name')) or not tagged(o.get('src')):
            bad.append('oui %r: XX:XX:XX upper case, a vendor or a name, a tagged src' % o.get('oui'))
    return bad


# W1178: a board's bring-up row (src/common/omng_board.h; compiled into src/common/omng_board_gen.h). The pin NAMES are the
# ones config_onu's read_pins takes from a board row (co_knobs.c) — tx_disable / los stay the shipped sfp_pins' on every board;
# the goi_defaults rows are section.key of /etc/config/goi_defaults; every fact carries its own tagged *_src
BRINGUP_KEYS = {'pins', 'pins_src', 'asc0_pin_mode', 'asc0_off', 'asc0_bit0', 'asc0_src', 'goi_defaults', 'goi_defaults_src', 'goi_legacy_tref',
                'goi_legacy_tref_src', 'env_next_active', 'env_next_active_src', 'calibration', 'calibration_src',
                'no_pads', 'no_pads_src', 'goi_dcdc_old_place', 'goi_dcdc_old_place_src'}
# W1434 ZA: a board whose calibration is a record block (omng_board.h cal_*, config_onu boot step R, src/config_onu/co_goirec.h):
# the partition's NAME, its size, the file store's and the file's offsets inside it, the archive's top directory
CAL_KEYS = {'partition': str, 'size': int, 'store': int, 'file': int, 'dir': str}
BRINGUP_PINS = ('tx_fault', 'mod_def')
GOI_SECTIONS = ('global', 'ranges', 'temperature_tables', 'dcdc_apd', 'transmitter', 'transmit_power', 'monitor', 'measurement',
                'omu', 'bosa', 'fcsi')
IDENT = re.compile(r'^[A-Za-z0-9_]{1,63}$')
VALUE = re.compile(r"^[^'\n]{1,63}$")


def check_bringup(i, bu):
    if bu is None:
        return []
    bad = []
    if not isinstance(bu, dict):
        return ['%s: bringup is not an object' % i]
    for k in bu:
        if k not in BRINGUP_KEYS:
            bad.append('%s: bringup key %r unknown (omng_board.h has no field for it)' % (i, k))
    for p in bu.get('pins', []):
        if not isinstance(p, dict) or p.get('name') not in BRINGUP_PINS or not re.match(r'^[0-9]{1,3}$', str(p.get('pin', ''))) \
                or p.get('restriction') not in (None, 'ASC_RX', 'ASC_TX'):
            bad.append('%s: bringup pin %r: name tx_fault|mod_def, a 1..3-digit SoC pin, restriction ASC_RX|ASC_TX|none' % (i, p))
    names = [p.get('name') for p in bu.get('pins', []) if isinstance(p, dict)]
    if len(set(names)) != len(names):
        bad.append('%s: bringup pin named twice' % i)
    if 'asc0_off' in bu and bu['asc0_off'] not in ('1', '2', '3'):
        bad.append('%s: asc0_off must be "1".."3" (0 is the console ON)' % i)
    nop = bu.get('no_pads', [])
    if not isinstance(nop, list) or len(nop) > 8 or len(set(map(str, nop))) != len(nop) or \
            any(not re.match(r'^[0-9]{1,3}$', str(p)) or not isinstance(p, str) for p in nop):
        bad.append('%s: bringup no_pads must be 0..8 distinct 1..3-digit SoC pads (strings)' % i)
    elif any(isinstance(p, dict) and str(p.get('pin')) in nop for p in bu.get('pins', [])):
        bad.append('%s: bringup names a pin on a pad its no_pads says the board lacks' % i)
    for k in ('asc0_pin_mode', 'asc0_bit0', 'goi_legacy_tref', 'env_next_active', 'goi_dcdc_old_place'):
        if k in bu and not isinstance(bu[k], bool):
            bad.append('%s: %s must be true/false' % (i, k))
    seen = set()
    for g in bu.get('goi_defaults', []):
        if not (isinstance(g, list) and len(g) == 3 and g[0] in GOI_SECTIONS and IDENT.match(str(g[1])) and VALUE.match(str(g[2]))):
            bad.append('%s: goi_defaults row %r: [section, key, value] (a goi_defaults section, no quote in the value)' % (i, g))
        elif (g[0], g[1]) in seen:
            bad.append('%s: goi_defaults %s.%s twice' % (i, g[0], g[1]))
        else:
            seen.add((g[0], g[1]))
    cal = bu.get('calibration')
    if cal is not None:
        if not isinstance(cal, dict) or set(cal) != set(CAL_KEYS) or any(not isinstance(cal[k], t) or isinstance(cal[k], bool)
                                                                         for k, t in CAL_KEYS.items()):
            bad.append('%s: bringup calibration %r: exactly %s' % (i, cal, ', '.join(sorted(CAL_KEYS))))
        elif not (IDENT.match(cal['partition']) and IDENT.match(cal['dir']) and 4096 <= cal['size'] <= 1 << 20
                  and 4 <= cal['store'] and cal['store'] + 8 <= cal['file'] < cal['size']):
            bad.append('%s: bringup calibration %r: a partition and directory name, 4 KiB..1 MiB, 4 <= store, store + 8 <= file < size'
                       % (i, cal))
    for fact, src in (('no_pads', 'no_pads_src'), ('goi_dcdc_old_place', 'goi_dcdc_old_place_src'),
                      ('calibration', 'calibration_src'), ('pins', 'pins_src'), ('asc0_pin_mode', 'asc0_src'), ('asc0_off', 'asc0_src'), ('asc0_bit0', 'asc0_src'), ('goi_defaults', 'goi_defaults_src'),
                      ('goi_legacy_tref', 'goi_legacy_tref_src'), ('env_next_active', 'env_next_active_src')):
        if fact in bu and not tagged(bu.get(src)):
            bad.append('%s: bringup %s without a DATA/INFERENCE %s' % (i, fact, src))
    return bad


# W1183: a board's converted layout (sid.h conv_*; read by sid_core.c eval_board only when S1 names the row)
def check_converted(i, b):
    cv = b.get('converted')
    if cv is None:
        return []
    if not isinstance(cv, dict):
        return ['%s: converted is not an object' % i]
    bad = []
    for k in cv:
        if k not in ('mtdparts_k', 'env', 'text', 'src'):
            bad.append('%s: converted key %r unknown (sid.h has no field for it)' % (i, k))
    m = cv.get('mtdparts_k')
    if not isinstance(m, list) or not 1 <= len(m) <= 16 or any(not isinstance(k, int) or isinstance(k, bool) or not 0 < k < 65536
                                                               for k in m):
        bad.append('%s: converted.mtdparts_k must be one map of 1..16 sizes 1..65535 KiB' % i)
    elif m in b.get('mtdparts_k', []):
        bad.append('%s: converted.mtdparts_k is one of the row\'s own maps (nothing to convert)' % i)
    env = cv.get('env')
    if not isinstance(env, list) or not 1 <= len(env) <= 4 or any(
            not isinstance(e, list) or len(e) != 2 or not all(isinstance(x, str) and x for x in e) for e in env):
        bad.append('%s: converted.env must be 1..4 [key, value] pairs of non-empty strings' % i)
    else:
        keys = [e[0] for e in env]
        if len(set(keys)) != len(keys):
            bad.append('%s: converted.env names a key twice' % i)
        for k in keys:
            if k in USER_KEYS:
                bad.append('%s: converted.env keys on %r, a USER-class value (it changes on its own)' % (i, k))
    if not cv.get('text') or not tagged(cv.get('src')):
        bad.append('%s: converted.text missing or converted.src not DATA/INFERENCE' % i)
    if not b.get('uboot_sha256'):
        bad.append('%s: converted on a row with no sha256 (S1 must name the row)' % i)
    return bad


def check_vendors(d, kb):
    bad = []
    for m in d.get('marks', []):
        if m.get('vendor') not in kb:
            bad.append('mark %s names vendor %r, not a kb.json vendor' % (m.get('id'), m.get('vendor')))
    for o in d.get('ouis', []):
        if o.get('vendor') is not None and o['vendor'] not in kb:
            bad.append('oui %s names vendor %r, not a kb.json vendor' % (o.get('oui'), o['vendor']))
    for b in d.get('boards', []):                     # W1169: a model's maker
        for m in b.get('models', []):
            if isinstance(m, dict) and m.get('vendor') is not None and m['vendor'] not in kb:
                bad.append('model %s names vendor %r, not a kb.json vendor' % (m.get('name'), m['vendor']))
    return bad


def check_user(d):
    bad = []
    for m in d.get('marks', []):
        keys = [m.get('key')] + list(m.get('keys', []))
        for k in keys:
            if not k:
                continue
            if k in USER_KEYS or (m.get('kind') == 'key_prefix_version' and any(u.startswith(k) for u in USER_KEYS)):
                bad.append('mark %s keys on %r, a USER-class value (it must never decide a maker)' % (m.get('id'), k))
            if k in GUARDED_KEYS and not m.get('without'):
                bad.append('mark %s keys on %r, which `sfp_i2c -g` writes for a user\'s LOID, without a `without` guard' %
                           (m.get('id'), k))
            if k in VALUE_KEYS and (m.get('kind') != 'key_value_prefix' or not m.get('without') or not m.get('marker')):
                bad.append('mark %s keys on %r, a value users set, other than as key_value_prefix with a `without` guard' %
                           (m.get('id'), k))
    return bad


def check_maps(d):
    bad, seen_m, seen_h = [], {}, {}
    for b in d.get('boards', []):
        for m in b.get('mtdparts_k', []):
            t = tuple(m)
            if t in seen_m:
                bad.append('boards %s and %s share the flash map %s' % (seen_m[t], b.get('id'), list(t)))
            seen_m[t] = b.get('id')
        for h in b.get('uboot_sha256', []):
            if h in seen_h:
                bad.append('boards %s and %s share a U-Boot sha256' % (seen_h[h], b.get('id')))
            seen_h[h] = b.get('id')
    return bad


def check_real(d, real):
    rows = {b['id']: set(b.get('uboot_sha256', [])) for b in d.get('boards', [])}
    top = os.path.dirname(os.path.abspath(real)) if real else None
    want = []
    if real:
        want += [('sps', p, None) for p in [os.path.join(real, 'mtd0_uboot.bin')] + sorted(glob.glob(os.path.join(real, 'spare', 'spare_mtd0*.bin')))]
        want += [('sps', p, None) for p in sorted(glob.glob(os.path.join(top, 'external_repos', '*_alcatel_lucent-lantiq_falcon', 'mtd', 'mtd0')))]
        want += [('tw', os.path.join(top, 'fw_zyxel.bin'), 384 * 1024)]
    # W1175: the G-010S-A's U-Boot comes from a tester's private flash dump, never kept in the repository or device_backup —
    # name its mtd0 (the 256 KiB U-Boot partition, extracted outside the tree) in SID_CIG_UBOOT to measure the `cig` row
    if os.environ.get('SID_CIG_UBOOT'):
        want += [('cig', os.environ['SID_CIG_UBOOT'], None)]
    # W1305: the T&W (Zyxel PMG3000-D20B) boot loaders as real modules carry them come from private dumps too (the tracked
    # fw_zyxel.bin is scrubbed, boot loader text included) — name them in SID_TW_UBOOT, ':'-separated: a 384 KiB Boot
    # partition, or a whole 8 MiB flash dump (its first 384 KiB are taken)
    for p in filter(None, os.environ.get('SID_TW_UBOOT', '').split(':')):
        want += [('tw', p, 384 * 1024)]
    bad, done, skipped = [], 0, []
    for row, p, n in want:
        if not os.path.isfile(p):
            skipped.append(p)
            continue
        b = open(p, 'rb').read()
        if n:
            b = b[:n]
        h = hashlib.sha256(b).hexdigest()
        done += 1
        if h not in rows.get(row, ()):
            bad.append('%s: sha256 %s… is not row %s\'s' % (p, h[:12], row))
    return bad, done, skipped


def run(d, kb, real, verbose=True):
    res = {}
    res['shape'] = check_shape(d)
    res['vendors'] = check_vendors(d, kb)
    res['user'] = check_user(d)
    res['maps'] = check_maps(d)
    if real is not None:
        b, done, skipped = check_real(d, real)
        res['real'] = b
        if verbose:
            for s in skipped:
                print('     real: SKIPPED (absent) %s' % s)
            if not done:
                print('SKIP real: no dump present (nothing measured)')
                res.pop('real')
            else:
                print('     real: %d file(s) hashed' % done)
    if verbose:
        for k, v in res.items():
            print('%s %s%s' % ('ok  ' if not v else 'FAIL', k, '' if not v else ': ' + '; '.join(v[:6])))
    return res


def selftest(d, kb):
    cases = []
    x = copy.deepcopy(d); x['marks'].append({'id': 'bad', 'vendor': 'HWTC', 'kind': 'key_vendor', 'key': 'nSerial', 'text': 't',
                                            'src': 'DATA: t'}); cases.append(('user', x))
    x = copy.deepcopy(d); x['marks'][0]['vendor'] = 'ZZZZ'; cases.append(('vendors', x))
    x = copy.deepcopy(d); [m.pop('without', None) for m in x['marks']]; cases.append(('user', x))
    x = copy.deepcopy(d); x['boards'][0]['uboot_sha256'] = []; x['boards'][0]['mtdparts_k'] = []; cases.append(('shape', x))
    x = copy.deepcopy(d); x['boards'][0]['src'] = 'measured once'; cases.append(('shape', x))
    x = copy.deepcopy(d); x['boards'][1]['mtdparts_k'] = copy.deepcopy(x['boards'][0]['mtdparts_k']); cases.append(('maps', x))
    x = copy.deepcopy(d); x['ouis'][0]['oui'] = 'e8:68:19'; cases.append(('shape', x))
    # W1178: the bring-up rows (each planted on the cig row)
    cig = [k for k, b in enumerate(d['boards']) if (b.get('bringup') or {}).get('pins')]
    if cig:
        c = cig[0]
        x = copy.deepcopy(d); x['boards'][c]['bringup']['pins'].append({'name': 'tx_disable', 'pin': '33'}); cases.append(('shape', x))
        x = copy.deepcopy(d); x['boards'][c]['bringup']['asc0_off'] = '0'; cases.append(('shape', x))
        x = copy.deepcopy(d); x['boards'][c]['bringup']['goi_defaults'].append(['bosa', 'LoopMode', "2'"]); cases.append(('shape', x))
        x = copy.deepcopy(d); x['boards'][c]['bringup']['goi_defaults_src'] = 'from a forum'; cases.append(('shape', x))
        x = copy.deepcopy(d); x['boards'][c]['bringup']['lan_led'] = 1; cases.append(('shape', x))
    # W1435 Z45: the absent pads (planted on the row that has them)
    npr = [k for k, b in enumerate(d['boards']) if (b.get('bringup') or {}).get('no_pads')]
    if npr:
        c = npr[0]
        x = copy.deepcopy(d); x['boards'][c]['bringup']['no_pads'].append('5x'); cases.append(('shape', x))
        x = copy.deepcopy(d); x['boards'][c]['bringup']['no_pads'].append(x['boards'][c]['bringup']['pins'][0]['pin'])
        cases.append(('shape', x))
        x = copy.deepcopy(d); x['boards'][c]['bringup']['no_pads_src'] = 'from a log'; cases.append(('shape', x))
    # W1434 ZA: the calibration record (planted on the row that has one)
    cr = [k for k, b in enumerate(d['boards']) if (b.get('bringup') or {}).get('calibration')]
    if cr:
        c = cr[0]
        x = copy.deepcopy(d); x['boards'][c]['bringup']['calibration']['file'] = 4; cases.append(('shape', x))
        x = copy.deepcopy(d); x['boards'][c]['bringup']['calibration']['partition'] = '../mtd7'; cases.append(('shape', x))
        x = copy.deepcopy(d); x['boards'][c]['bringup']['calibration'].pop('dir'); cases.append(('shape', x))
        x = copy.deepcopy(d); x['boards'][c]['bringup']['calibration_src'] = 'the record'; cases.append(('shape', x))
    # W1183: the converted layout (planted on the row that has one)
    cv = [k for k, b in enumerate(d['boards']) if b.get('converted')]
    if cv:
        c = cv[0]
        x = copy.deepcopy(d); x['boards'][c]['converted']['env'].append(['committed_image', '1']); cases.append(('shape', x))
        x = copy.deepcopy(d); x['boards'][c]['converted']['mtdparts_k'] = copy.deepcopy(x['boards'][c]['mtdparts_k'][0])
        cases.append(('shape', x))
        x = copy.deepcopy(d); x['boards'][c]['converted']['src'] = 'from the tool'; cases.append(('shape', x))
        x = copy.deepcopy(d); x['boards'][c]['uboot_sha256'] = []; cases.append(('shape', x))
    bad = 0
    for clause, x in cases:
        r = run(x, kb, None, verbose=False)
        if not r.get(clause):
            print('BROKEN PROBE: selftest — a planted bad table passed clause %s' % clause)
            bad += 1
    if run(d, kb, None, verbose=False) != {'shape': [], 'vendors': [], 'user': [], 'maps': []}:
        print('BROKEN PROBE: selftest — the shipped table fails')
        bad += 1
    print('selftest: %d planted cases, %d wrong' % (len(cases), bad))
    return bad == 0


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--real')
    ap.add_argument('--selftest', action='store_true')
    a = ap.parse_args()
    try:
        d = json.load(open(STICKS, encoding='utf-8'))
        kb = json.load(open(KB, encoding='utf-8'))['vendors']
    except (OSError, ValueError, KeyError) as e:
        print('sticks_check: BROKEN PROBE: %s' % e)
        return 2
    if not selftest(d, kb):
        return 2
    if a.selftest:
        return 0
    res = run(d, kb, a.real)
    return 1 if any(res.values()) else 0


if __name__ == '__main__':
    sys.exit(main())
