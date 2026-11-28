#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""mutate.py — proves the W495 regression tests of config_onu can FAIL (W489 F-01/F-03/F-04, W487 F2/F3).

Each mutant re-introduces ONE fixed defect in a COPY of src/config_onu, builds what its guarding test runs (the drop-in,
the .sbx build and/or the host unit test) into the scratch dir, and runs only that test: it must FAIL ("caught").

    make -C omci-utils-ng test-config_onu-mutate        (not part of `make test`: ~1 min)

The Makefile passes compilers and flags through the environment (CC, STRIP, STATICFL, LDSTATIC, HOSTCC, HOST_TEST_FL,
PURE_SRC, QEMU, SPARE_ENV, LIVE_ENV, VEC). The differential and the guard test are always run from the REAL
src/config_onu (their scripts live there); only the binary under test comes from the mutant copy.
SAFETY: everything lives under <omci-utils-ng>/build/scratch/config_onu_mut; the path is checked before any delete.
rc 0 = all caught; 1 = a mutant survived; 2 = broken probe (anchor not found / build failed / control failed).
"""
import os, re, shlex, shutil, subprocess, sys

TOP = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..', '..'))
SRC = os.path.join(TOP, 'src', 'config_onu')
SCR = os.path.join(TOP, 'build', 'scratch', 'config_onu_mut')
sys.path.insert(0, os.path.join(TOP, 'tools'))
import mkvars  # noqa: E402  (config_onu's program as make expands it, and the copy layout — 2026-10-25)
# config_onu's standalone program as make lists it (CO_PROG): the files under src/config_onu/ come from the mutant's copy, the
# rest from the real tree — except src/common/, which each mutant copies (a mutant may target 'common/omng_env.h': r626 D4,
# the env module + THE MTD guard). Read from make, never typed here (a hand copy missed co_stall*.c, #583; a regex missed
# $(CO_BOOT), 2026-10-25)
IN_CO, OTHERS = mkvars.co_program(TOP)
PURE, PURE_OTHERS = mkvars.co_pure(TOP)
INC = mkvars.omng_inc(TOP)
# the stored-EEPROM decoder the host unit test links (D17)
IMG = [os.path.join(TOP, 'src', 'sfp_i2c', 'sfp_img.c')]

# id, file, old, new, test kind, what must FAIL (guard-test case names / diffrun scenario names / host "unit")
MUT = [
    ('F-01 no spawn gate', 'co_sys.c', '\tif (child_env_guard(what)) {', '\tif (0 && child_env_guard(what)) {', 'guard',
     ['copy_tmp', 'copy_pkgtree', 'not_ubootenv', 'sbx_realpath']),
    # r626 D4: the exact-path rule lives in omng_env.h's omng_exe_is (shared with sfp_i2c); the mutant makes it a suffix match
    ('W487-F2 suffix match', 'common/omng_env.h', '\twhile (want[i] && exe[i] == want[i]) i++;',
     '\t{ size_t n_ = strlen(exe), pl_ = strlen(want); if (n_ >= pl_ && !memcmp(exe + n_ - pl_, want, pl_)) return true; }\n'
     '\twhile (want[i] && exe[i] == want[i]) i++;', 'guard+unit', ['copy_pkgtree', 'unit']),
    ('W487-F3 16 KiB backup', 'config_onu.c', '\tsize_t n = strlen(cur);\n\tint r = io_replace_file(GOI_BACKUP_PREV',
     '\tsize_t n = MIN(strlen(cur), (size_t)16383);\n\tint r = io_replace_file(GOI_BACKUP_PREV', 'sandbox',
     ['update_bigcur']),
    ('F-03 prefix POSIX-only', 'co_goi.c', '\t\tu32 plen = (u32)strnlen((const char *)h + 345, 155);',
     '\t\tu32 plen = posix ? (u32)strnlen((const char *)h + 345, 155) : 0;', 'unit', ['unit']),
    ('F-04 stamp before write', 'config_onu.c', '\t\tconst char *n[1] = { "goi_config" }, *v[1] = { g_goival };',
     '\t\tunlink(GOI_STAMP);\n\t\tconst char *n[1] = { "goi_config" }, *v[1] = { g_goival };', 'sandbox',
     ['update_overflow']),
    # TASKS #418: the LCT address in the env's form (apply_lct_net)
    # W1178: the board fact's per-board pins and console value (src/common/omng_board.h) — the sandbox's A / MA5671A scenarios
    ('W1178 LOS skipped on the A again', 'co_knobs.c', '\tconst char *pin = P->los;',
     '\tif (P->board->asc0_pin_mode) return;\n\tconst char *pin = P->los;', 'sandbox', ['disable_nokia']),
    ('W1178 no ASC0 pad state', 'co_knobs.c', '\tif (!P->board->asc0_pin_mode) return;', '\treturn;', 'sandbox',
     ['pins_g010sa_off', 'pins_g010sa_console']),
    ('W1178 board restriction not held', 'co_knobs.c',
     '\tif (bm && restricted(list, bm->restriction ? bm->restriction : "")) P->moddef_found = false;', '', 'sandbox',
     ['pins_g010sa_console']),
    ('W1178 TX_FAULT 255 on every board', 'co_knobs.c',
     '\tconst char *fault = P->fault_found && co_digits(P->fault) && strlen(P->fault) <= 9 ? P->fault : "255";',
     '\tconst char *fault = "255";', 'sandbox', ['pins_g010sa_off', 'pins_g010sa_console']),
    ('W1178 console-off value 1 everywhere', 'config_onu.c', '\t\tset_env1("asc0", co_board()->asc0_off);',
     '\t\tset_env1("asc0", "1");', 'sandbox', ['switchasc_off_g010sa']),
    ('W1178 board pins on every board', 'co_knobs.c', '\t\tread_pins(&P, co_board());',
     '\t\tread_pins(&P, omng_board_by_id("cig"));', 'sandbox', ['pins_ma5671a']),
    ('L418 CIDR prefix ignored', 'co_pure.c', '\tif (ml && ml <= 2 && m[0]', '\tif (0 && ml && ml <= 2 && m[0]', 'sandbox+unit',
     ['reload_ip_cidr', 'unit']),
    ('L418 netmask change ignored', 'config_onu.c', '\t\t\tif (mask[0] && !str_eq(mask, old)) {',
     '\t\t\tif (0 && mask[0] && !str_eq(mask, old)) {', 'sandbox', ['reload_netmask']),
    ('L418 removed gateway kept', 'config_onu.c', '\t\t\tif (old[0]) {\n\t\t\t\tco_log("Removing',
     '\t\t\tif (0 && old[0]) {\n\t\t\t\tco_log("Removing', 'sandbox', ['reload_gw_removed']),
    ('L418 raw address written', 'config_onu.c', '\t\t} else if (ip[0])\n\t\t\tco_log("IP Address not written',
     '\t\t} else if (ip[0] && !co_env_set((const char *const[]){ "ipaddr" }, (const char *const[]){ ip }, 1))\n\t\t\tco_log("IP Address not written',
     'sandbox', ['reload_ip_bad']),
    # W861 (DEVIATIONS §G "LCT gateway"): THE LCT GATEWAY RULE (co_lct_gw) and its two env writers
    ('L861 network address usable', 'co_pure.c', '\t\t\t\tif (pfx >= 31 || (host && host != ~net)) ok = 1;',
     '\t\t\t\tif (pfx >= 31 || host != ~net) ok = 1;', 'sandbox+unit', ['reload_gw_network', 'unit']),
    ('L861 subnet ignored', 'co_pure.c', '\t\t\telse if (!((gv ^ av) & net)) {', '\t\t\telse if (1) {', 'unit',
     ['unit']),
    ('L861 first entry only', 'co_pure.c', '\t\twhile (*p && *p != \' \' && *p != \'\\t\') p++;                   /* the next entry */',
     '\t\tp += strlen(p);', 'unit', ['unit']),
    ('L861 own address usable', 'co_pure.c', '\t\t\tif (gv == av) self = 1;', '\t\t\tif (0) self = 1;', 'sandbox+unit',
     ['reload_gw_self', 'unit']),
    ('L861 unusable gateway written', 'config_onu.c', '\t\tif (!gw[0] || (why != CO_GW_OK && why != CO_GW_NOT_IPV4)) {',
     '\t\tif (!gw[0]) {', 'sandbox', ['reload_gw_outside']),
    # (L861's "moved address keeps the gateway" branch went with W1036: the gateway is judged against network.lct at every apply,
    #  so a moved address's unusable env gateway goes by the general rule — reload_addr_gw_outside, guarded by L861 unusable)
    # W1036 (R2 #3): the LCT device as netifd uses it — its answer first, then its rule (device, else ifname)
    ('W1036 netifd not asked', 'co_knobs.c', '\tif (co_run_capture(st, out, sizeof out, 10000) == 0) {',
     '\tif (0 && co_run_capture(st, out, sizeof out, 10000) == 0) {', 'sandbox', ['lct_mac_netifd']),
    # (W1051) W1035 moved the rule into gpon_keys.c gk_lct_device (omcid's -g shares it; N3: its body is omng_mac_home.h
    # omng_netdev_rule, the MAC rule's netdev reader too): the rule's ifname fallback, and config_onu's read of the ifname
    # spelling that feeds it — each alone loses an ifname-only LCT
    ('W1036 one spelling (device only)', 'common/omng_mac_home.h',
     '\tconst char *src = netifd_dev && netifd_dev[0] ? netifd_dev : device ? device : ifname ? ifname : "";',
     '\tconst char *src = netifd_dev && netifd_dev[0] ? netifd_dev : device ? device : "";', 'sandbox', ['reload_lct_ifname']),
    ('W1036 one spelling read (device only)', 'co_knobs.c',
     'has_i = co_uci_get("network.lct.ifname", ci, sizeof ci) == 0;',
     'has_i = 0 && co_uci_get("network.lct.ifname", ci, sizeof ci) == 0;', 'sandbox', ['reload_lct_ifname']),
    # W1036 (R5 #1): the env's LCT address follows network.lct at every apply, never only on a change
    ('W1036 the env follows only a change', 'config_onu.c', '\tapply_lct_net();\n\tif (user_changed(INTENT_HOST_MAC))',
     '\tif (0) apply_lct_net();\n\tif (user_changed(INTENT_HOST_MAC))', 'sandbox', ['reload_lct_sync']),
    ('W1036 a gateway judged without an address', 'config_onu.c', '\tif (addr_ok) {                                  /* the gateway',
     '\tif (ip[0]) {                                  /* the gateway', 'sandbox', ['reload_ip_bad']),
    # W1036 (R2 #4 / #5): factoryreset resets the canonical stores and deletes nPassword
    ('W1036 factoryreset leaves /etc/config/gpon', 'config_onu.c',
     '\tfor (u32 i = 0; i < ARRAY_LEN(FR_GPON); i++) co_uci_delete(FR_GPON[i]);\n', '', 'sandbox', ['factoryreset']),
    ('W1036 factoryreset leaves network.lct', 'config_onu.c', '\t\tco_uci_set("network.lct.ipaddr", OMNG_LCT_DEFAULT_ADDR);\n', '',
     'sandbox', ['factoryreset', 'factoryreset_noeth', 'factoryreset_badeth']),
    ('W1036 factoryreset: the zero password again', 'config_onu.c', '\tnn[k] = "nPassword", vv[k++] = "";\n',
     '\tnn[k] = "nPassword", vv[k++] = "0x00 0x00 0x00 0x00 0x00 0x00 0x00 0x00 0x00 0x00";\n', 'sandbox', ['factoryreset']),
    ('W1036 factoryreset keeps the version anchors', 'config_onu.c', '\tnn[k] = ANCHOR_ONT_ENV, vv[k++] = "";\n', '', 'sandbox',
     ['factoryreset']),
    ('L861 stock reset values', 'config_onu.c', '{ OMNG_LCT_DEFAULT_ADDR, OMNG_LCT_DEFAULT_MASK, "", "ac:9a:96:00:00:00" }',
     '{ "192.168.1.10", "255.255.255.0", "192.168.2.0", "ac:9a:96:00:00:00" }', 'sandbox', ['factoryreset']),
    # W812 (DEVIATIONS §G "LOS pin state from sysfs"): the LOS line's state from sysfs, on the TRANSLATED number; a failed
    # disable keeps the key
    ('W812 untranslated number', 'co_knobs.c', '\tbool low = gpio_driven_low(gnum, dir,', '\tbool low = gpio_driven_low(pin, dir,',
     'sandbox', ['disable_lo_dyn']),
    ('W812 key deleted on failure', 'co_knobs.c', '\t\tif (!gpio_driven_low(gnum, dir, sizeof dir, val, sizeof val)) {\n',
     '\t\tif (!gpio_driven_low(gnum, dir, sizeof dir, val, sizeof val)) {\n'
     '\t\t\tco_uci_delete("gpon.onu.disable_rx_los_status");\n\t\t\tco_uci_commit("gpon.onu");\n', 'sandbox', ['disable_on']),
    # the r645-r658 reader: a debugfs line "gpio-<number> " holding "lo" counts as the line driven low
    ('W812 debugfs count', 'co_knobs.c', '\tdir[0] = val[0] = 0;\n\tif (!gnum[0]) return false;\n',
     '\tdir[0] = val[0] = 0;\n\tif (!gnum[0]) return false;\n'
     '\t{ static char b_[4096]; char nd_[32]; long n_ = io_read_file("/sys/kernel/debug/gpio", b_, sizeof b_ - 1);\n'
     '\t  if (n_ > 0) { b_[n_] = 0; snprintf(nd_, sizeof nd_, "gpio-%s ", gnum); return strstr(b_, nd_) && strstr(b_, "lo"); } }\n',
     'sandbox', ['follow_los_label', 'disable_dyn_bank1']),
    ('W812 an input counts as driven', 'co_pure.c', '\tif (!attr_is(direction, "out")) return false;',
     '\tif (!attr_is(direction, "out") && !attr_is(direction, "in")) return false;', 'unit', ['unit']),
    # W1036 (R2 #1): `config_onu key_check` checks a batch whole or refuses it (test/keycheck_test.py) — the r671 caps back:
    # the 65th line on stopped silently, the input cut at 32 KiB silently
    ('W1036 key_check stops at line 64', 'config_onu.c', '\t\t\tif (g_kcn == KC_MAX) {\n',
     '\t\t\tif (g_kcn == 64) break;\n\t\t\tif (g_kcn == KC_MAX) {\n', 'keycheck', ['tail65']),
    ('W1036 key_check cuts the input silently', 'config_onu.c', '\tif ((u32)n == KC_IN_MAX) {\n',
     '\tif (0 && (u32)n == KC_IN_MAX) {\n', 'keycheck', ['toolong']),
    # W1189 (§1.3): a row list as one line per item — its items counted over its lines, a refused row reported once
    ('W1189 key_check counts no list over its lines', 'config_onu.c', '\t\tif (!first || bad || items <= max)\n\t\t\tcontinue;\n',
     '\t\tcontinue;\n', 'keycheck', ['rows33', 'rows_joined']),
    ('W1189 key_check counts a list with a refused row', 'config_onu.c', '\t\t\t\tbad = bad || refused[j];\n', '',
     'keycheck', ['rows_bad33']),
    # W863 (TASKS #642 (3)): Nokia's short "0x" SLID (ploam_vectors.json "short 0x: …")
    ('W863 short 0x odd digit low nibble', 'co_pure.c', '\t\t\t\t\tout[i / 2] |= (u8)(hex_digit(a[2 + i]) << ((i % 2) ? 0 : 4));',
     '\t\t\t\t\tout[i / 2] = (u8)(out[i / 2] * 16 + hex_digit(a[2 + i]));', 'unit', ['unit']),
    ('W863 short 0x across an inner separator', 'co_pure.c', '\t\t\tif (g >= 1 && g < 2 * CO_PLOAM_LEN && !*e) {',
     '\t\t\tif (g >= 1 && g < 2 * CO_PLOAM_LEN) {', 'unit', ['unit']),
    # N3 (the r682 tester note and its second reader: the MACs' one home, co_pure.h co_mac_home_plan, src/common/omng_mac_home.h):
    # the interface's copy taken as the value in force over the device section's (G3, the tester's shape: the running MACs would
    # change); the FIRST section naming the port taken where netifd keeps the last (G9); the sections netifd ignores kept (G9);
    # the home left unnamed (G1); the resolver reading the copy beside a device section (G13)
    ('N3 the interface copy wins', 'co_pure.c', '\t\tif (!home_ok && copy_ok) {', '\t\tif (copy_ok) {', 'unit', ['unit']),
    ('N3 the first device section', 'common/omng_mac_home.h', '\t\t\tlast = (int)i;\n', '\t\t\tif (last < 0) last = (int)i;\n',
     'unit', ['unit']),
    ('N3 the ignored sections kept', 'co_pure.c', '\t\tif (s != p->sec && str_eq(s->type, "device")',
     '\t\tif (0 && s != p->sec && str_eq(s->type, "device")', 'unit', ['unit']),
    ('N3 the home not named', 'co_pure.c', '\tp->rename = w->anonymous || !str_eq(w->name, p->home);', '\tp->rename = false;',
     'unit', ['unit']),
    ('N3 the copy read beside a device section', 'common/omng_mac_home.h', '\t} else if (get) {\n\t\tsnprintf(dk, sizeof dk, "network.%s.macaddr", iface);',
     '\t}\n\tif (get) {\n\t\tsnprintf(dk, sizeof dk, "network.%s.macaddr", iface);', 'unit', ['unit']),
    # N4 (N3's second reader): a section already called <netdev>_dev that netifd ignores refused the plan (G14: the home's key on
    # the ignored section); the copy of another address said as one that was "not in force" (G3); the reset sentence said
    # whatever the boot loader's ethaddr holds (G3: ethaddr holds another address)
    ('N4 the named ignored section refuses the plan', 'co_pure.c',
     '\tif (named && named != w && !(str_eq(named->type, "device") && str_eq(mh_str(named, "name"), netdev))) {',
     '\tif (named && named != w) {', 'unit', ['unit']),
    ('N4 the other address not said', 'co_pure.c',
     '\tconst bool differs = p->iface_mac == CO_MH_IF_DROPPED && p->dropped == CO_MH_DROP_DIFFERS;',
     '\tconst bool differs = false;', 'unit', ['unit']),
    ('N4 the reset sentence whatever ethaddr holds', 'co_pure.c',
     '\t\tif (omng_mac_check(ethaddr, e) == OMNG_MAC_OK && !memcmp(e, p->dropped_mac, 6))',
     '\t\tif (1)', 'unit', ['unit']),
]


def sh(cmd, **k):
    return subprocess.run(cmd, cwd=TOP, **k)


def main():
    e = os.environ
    need = ('CC', 'STRIP', 'STATICFL', 'LDSTATIC', 'HOSTCC', 'HOST_TEST_FL', 'PURE_SRC', 'QEMU', 'VEC')
    if any(not e.get(k) for k in need):
        print('mutate.py: BROKEN PROBE: build variables missing from the environment (run via make)'); return 2
    cc, strip, fl, ld = e['CC'], e['STRIP'], shlex.split(e['STATICFL']), shlex.split(e['LDSTATIC'])
    if not SCR.endswith('/omci-utils-ng/build/scratch/config_onu_mut'):
        print('mutate.py: refusing scratch', SCR); return 2
    if os.path.lexists(SCR): shutil.rmtree(SCR)
    argrec = os.path.join(TOP, 'build/mips/co_argrec')
    bad = 0
    # each mutant's scratch dir is its index + id (the first word alone collided once two mutants shared it: #418's four)
    for i, (mid, f, old, new, kind, must) in enumerate(MUT):
        tag = '%02d_%s' % (i, ''.join(c if c.isalnum() else '_' for c in mid))
        d = os.path.join(SCR, tag)
        src = mkvars.co_tree(TOP, d, copy=('common',))
        p = os.path.join(d, 'src', f) if f.startswith('common/') else os.path.join(src, f); s = open(p).read()
        if s.count(old) != 1:
            print(f'MUTANT {mid}: BROKEN PROBE (anchor found {s.count(old)}x in {f})'); return 2
        open(p, 'w').write(s.replace(old, new))
        bins = {}
        for flav, defs in (('dropin', ['-DCONFIG_ONU_MTD_WRITE=1']), ('sbx', ['-DCONFIG_ONU_MTD_WRITE=0', '-DCONFIG_ONU_SANDBOX'])):
            out = os.path.join(d, 'config_onu' if flav == 'dropin' else 'config_onu.sbx')
            r = sh([cc] + fl + ['-Wno-error', '-Ilib', '-I' + src] + INC + defs + ld + ['-o', out + '.full']
                   + [os.path.join(src, x) for x in IN_CO]
                   + [os.path.join(d, x) if x.startswith('src/common/') else os.path.join(TOP, x) for x in OTHERS]
                   + ['build/mips/libng.a', '-lm'])
            if r.returncode or sh([strip, '-o', out, out + '.full']).returncode:
                print(f'MUTANT {mid}: BROKEN PROBE (build {flav})'); return 2
            bins[flav] = out
        got = {}
        if 'unit' in kind:
            t = os.path.join(d, 'co_test')
            r = sh([e['HOSTCC']] + shlex.split(e['HOST_TEST_FL']) + ['-I' + src, '-o', t, os.path.join(src, 'test', 'co_test.c')]
                   + [os.path.join(src, x) for x in PURE]
                   + [os.path.join(d, x) if x.startswith('src/common/') else os.path.join(TOP, x) for x in PURE_OTHERS]
                   + IMG + shlex.split(e['PURE_SRC']))
            if r.returncode:
                print(f'MUTANT {mid}: BROKEN PROBE (build co_test)'); return 2
            r = sh([t, e['VEC']], capture_output=True, text=True)
            got['unit'] = 'FAIL' if r.returncode else 'PASS'
        if 'guard' in kind:
            r = sh(['bash', os.path.join(SRC, 'test', 'guard_test.sh'), bins['dropin'], bins['sbx'], argrec,
                    os.path.join(d, 'config_onu_guard'), SRC], capture_output=True, text=True)
            if r.returncode == 2:
                print(f'MUTANT {mid}: BROKEN PROBE (guard_test rc 2)\n{r.stdout[-1500:]}'); return 2
            for l in r.stdout.splitlines():
                w = l.split()
                if len(w) > 1 and w[1] in ('PASS', 'FAIL'): got[w[0]] = w[1]
            if got.get('installed') != 'PASS':
                print(f'MUTANT {mid}: BROKEN PROBE (guard_test control installed {got.get("installed")})'); return 2
        if 'sandbox' in kind:
            env = dict(e, CO_SBX_ONLY=' '.join(must), CO_SBX_LANES='1')
            r = sh(['bash', os.path.join(SRC, 'sandbox', 'diffrun.sh'), bins['sbx'], os.path.join(d, 'config_onu_sandbox'),
                    SRC, e['VEC']], capture_output=True, text=True, env=env)
            for l in r.stdout.splitlines():
                w = l.split()
                if len(w) > 1 and w[1] in ('PASS', 'FAIL'): got[w[0]] = w[1]
        if 'keycheck' in kind:
            r = sh(['python3', os.path.join(SRC, 'test', 'keycheck_test.py'), '--bin', bins['sbx'], '--qemu', e['QEMU'],
                    '--only', ','.join(must)], capture_output=True, text=True)
            if r.returncode == 2:
                print(f'MUTANT {mid}: BROKEN PROBE (keycheck_test rc 2)\n{r.stdout[-800:]}'); return 2
            for l in r.stdout.splitlines():
                w = l.split()
                if len(w) > 1 and w[1] in ('PASS', 'FAIL'): got[w[0]] = w[1]
        caught = all(got.get(x) == 'FAIL' for x in must)
        print(f"MUTANT {mid:24s} guarded by {kind:10s} {','.join(must)}: "
              f"{'caught' if caught else 'NOT CAUGHT ' + str({x: got.get(x) for x in must})}")
        bad += not caught
    if not bad: shutil.rmtree(SCR)
    print('mutate.py:', 'all mutants caught' if not bad else f'{bad} mutant(s) survived (kept {SCR})')
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
