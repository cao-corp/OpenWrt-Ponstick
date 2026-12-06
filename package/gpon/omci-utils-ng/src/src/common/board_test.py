#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""board_test.py — the board fact (src/common/omng_board.h, W1178): board_test.c on the host, then its MUTANTS. TEST ONLY.

    board_test.py --build 'CMD {out} {omng_board} {gd_core}' --defaults GOI_DEFAULTS [--ma MTD0] [--cig MTD0] --work DIR
                  [--sys build/mips/board_sys_test --sys-build 'CMD {out} {omng_board_sys}' --qemu Q] [--no-mutants]

The build command compiles board_test.c with the two named sources (so a mutant replaces one of them). --ma / --cig: real
U-Boot partitions (git-ignored dumps; absent = SKIP lines, never a pass). Each mutant is one textual change of omng_board.c
or gd_core.c and must make the NAMED check of board_test FAIL (a mutant whose named check still passes: BROKEN — the check
does not see the rule it pins).
--sys (W1183): the SYSTEM reader as the bring-up runs it (omng_board_get: the "uboot" row of /proc/mtd, that /dev/mtdN read
whole) — the MIPS build under qemu in a bwrap sandbox whose /proc and /dev hold a fake unit's /proc/mtd and /dev/mtdN, in the
layout our kernel makes of U-Boot's mtdparts= (+ mtdsplit's rootfs / rootfs_data after "linux"): sys.g010sa_converted* — a
G-010S-A after g010sa.sh's conversion, our image on image1 or image0 (256k uboot, 512k uboot_env, 7424k, 8192k) — read the cig
row (its asc0_off 3, its two pins); sys.g010sa_stock on Nokia's map too; sys.ma5671a_converted_map — the MA5671A's U-Boot on the
same map — the sps row (its sha256 with the real dump, its banner without); sys.no_uboot_row — a map without "uboot" — the default row. The cig
U-Boot is --cig's real bytes (basis uboot_sha256) or synthetic bytes with its banner (basis uboot_release); SKIP lines when
qemu or bwrap is absent (never a pass). SYS_MUTANTS: each a textual change of omng_board_sys.c, rebuilt with --sys-build, must
fail its named sys case.
rc 0 all checks pass and every mutant is caught · 1 a check failed or a mutant survived · 2 BROKEN PROBE (a build failed, a
mutant's needle is not in the source).
"""
import argparse, os, shutil, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
BOARD = os.path.join(HERE, 'omng_board.c')
GD = os.path.join(HERE, '..', 'goi_decode', 'gd_core.c')

# (name, file, needle, replacement, the check that must fail)
MUTANTS = [
    ('sha_ignored', 'board', 'if (sha) {', 'if (0) {', 'real.ma5671a_sha'),
    ('env_bare_2015', 'board', 'if (banner_in(ver, strlen(ver), BOARDS[i].release[j])) {',
     'if (strstr(ver, "2015.04") && strstr(BOARDS[i].release[j], "2015.04")) {', 'match.env_bare_2015_none'),
    ('env_over_bytes', 'board', '\t\treturn NULL;                                  /* the partition was read',
     '\t\t;                                  /* the partition was read', 'match.bytes_beat_env'),
    ('banner_no_paren', 'board', '"U-Boot %s ("', '"%s"', 'match.release_prefix_none'),
    ('board_before_file', 'board', 'sb_putn(&sb, def, len);\n\tif (len && def[len - 1] != \'\\n\') sb_putc(&sb, \'\\n\');',
     'if (0) sb_putc(&sb, \'\\n\');', 'goi.text_keeps_file'),
    ('one_section_only', 'board', 'if (!first) continue;', 'if (!first || i) continue;', 'goi.board_values_read'),
    ('legacy_on_everywhere', 'gd', 'if (!c->in->no_legacy_tref && !gd_find(t, "measurement.V0K_Tref")) {',
     'if (!gd_find(t, "measurement.V0K_Tref")) {', 'apply.cig_v0k_1200'),
    ('legacy_off_everywhere', 'gd', 'if (!c->in->no_legacy_tref && !gd_find(t, "measurement.V0K_Tref")) {',
     'if (0 && !gd_find(t, "measurement.V0K_Tref")) {', 'apply.default_tscal_rewritten'),
]


# W1183: mutants of the SYSTEM reader (omng_board_sys.c), each rebuilt for MIPS by --sys-build and run through the sys clause
SYS_MUTANTS = [
    ('uboot_row_by_other_name', 'mtd_row_find(r, k, "uboot")', 'mtd_row_find(r, k, "linux")', 'sys.g010sa_converted'),
    ('partial_read_accepted', 'io_pread_full(fd, m, r[i].size, 0) == (long)r[i].size', 'io_pread_full(fd, m, 4096, 0) > 0',
     'sys.g010sa_converted'),
]
SYS_SRC = os.path.join(HERE, 'omng_board_sys.c')


def build(cmd, out, board, gd):
    c = cmd.replace('{out}', out).replace('{omng_board}', board).replace('{gd_core}', gd)
    r = subprocess.run(c, shell=True, capture_output=True, text=True)
    if r.returncode:
        print(r.stdout + r.stderr)
    return r.returncode == 0


def run(binp, a):
    args = [binp, a.defaults, a.ma or '-', a.cig or '-']
    r = subprocess.run(args, capture_output=True, text=True)
    return r.returncode, r.stdout


# W1183: the maps as our kernel lists them in /proc/mtd (U-Boot's mtdparts=, mtdsplit's two after "linux")
CONV1 = [("uboot", 0x40000), ("uboot_env", 0x80000), ("image0", 0x740000), ("linux", 0x800000), ("rootfs", 0x300000),
         ("rootfs_data", 0x3C0000)]
CONV0 = [("uboot", 0x40000), ("uboot_env", 0x80000), ("linux", 0x740000), ("rootfs", 0x300000), ("rootfs_data", 0x300000),
         ("image1", 0x800000)]
NOKIA = [("uboot", 0x40000), ("uboot_env", 0x80000), ("linux", 0x600000), ("rootfs", 0x300000), ("rootfs_data", 0x200000),
         ("image1", 0x600000), ("configfs", 0x100000), ("logfs", 0x210000), ("ri", 0x10000), ("sfp", 0x10000),
         ("ribackup", 0x10000)]
NOUBOOT = [("boot", 0x40000), ("env", 0x80000), ("linux", 0x740000)]


def sys_run(a, work, name, parts, uboot, binp):
    """one fake unit: -> the reader's line, or None (with the reason printed)"""
    d = os.path.join(work, 'sys_' + name)
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(os.path.join(d, 'dev'))
    lines = ['dev:    size   erasesize  name']
    binds = []
    for i, (n, size) in enumerate(parts):
        lines.append('mtd%d: %08x 00010000 "%s"' % (i, size, n))
        f = os.path.join(d, 'dev', 'mtd%d' % i)
        with open(f, 'wb') as fh:          # the U-Boot row holds the given bytes, the others are erased flash (sparse)
            if i == 0 and uboot is not None:
                fh.write(uboot[:size].ljust(size, b'\xff'))
            else:
                fh.truncate(size)
        binds += ['--ro-bind', f, '/dev/mtd%d' % i]
    open(os.path.join(d, 'mtd'), 'w').write('\n'.join(lines) + '\n')
    cmd = [shutil.which('bwrap'), '--dev-bind', '/', '/', '--tmpfs', '/proc', '--ro-bind', os.path.join(d, 'mtd'), '/proc/mtd',
           '--tmpfs', '/dev', '--dev-bind', '/dev/null', '/dev/null'] + binds + [shutil.which(a.qemu), '-cpu', '34Kf', binp]
    r = subprocess.run(cmd, capture_output=True, text=True, timeout=120, env=dict(os.environ, QEMU_CPU='34Kf'))
    if r.returncode:
        print('sys %s: rc %d %s' % (name, r.returncode, (r.stdout + r.stderr).strip()[-300:]))
        return None
    return r.stdout.strip()


def sys_clause(a, binp=None, quiet=False):
    """W1183: -> the failed case names (empty = every case passed), or None when it could not run (SKIP)"""
    binp = binp or a.sys
    if not a.sys:
        return None
    if not os.path.isfile(binp) or not shutil.which(a.qemu or '') or not shutil.which('bwrap'):
        print('board_test: SKIP sys (the MIPS reader %s, %s or bwrap absent) — not a pass' % (a.sys, a.qemu))
        return None
    work = os.path.join(a.work, 'sys')
    os.makedirs(work, exist_ok=True)
    if a.cig:
        cig, cig_basis = open(a.cig, 'rb').read(), 'uboot_sha256'
    else:
        cig = bytes((i * 151 + 7) & 0xff for i in range(0x1000)) + b'U-Boot 2015.04-lantiq-gpon-1.3.6.1 (Feb 07 2018 - 17:12:06)\0'
        cig_basis = 'uboot_release'
    ma = open(a.ma, 'rb').read() if a.ma else bytes((i * 37 + 1) & 0xff for i in range(0x1000)) + \
        b'U-Boot 2011.12-lantiq-gpon-1.2.24 (Nov 03 2014 - 22:46:28)\0'
    cases = [('sys.g010sa_converted', CONV1, cig, 'cig %s 3 2' % cig_basis),
             ('sys.g010sa_converted_image0', CONV0, cig, 'cig %s 3 2' % cig_basis),
             ('sys.g010sa_stock', NOKIA, cig, 'cig %s 3 2' % cig_basis),
             ('sys.ma5671a_converted_map', CONV1, ma, 'sps %s 1 0' % ('uboot_sha256' if a.ma else 'uboot_release')),
             ('sys.no_uboot_row', NOUBOOT, cig, 'default none 1 0')]
    bad = []
    for name, parts, ub, want in cases:
        got = sys_run(a, work, name.split('.', 1)[1], parts, ub, binp)
        ok = got == want
        if not ok:
            bad.append(name)
        if not quiet:
            print('%s %s%s' % ('ok  ' if ok else 'FAIL', name, '' if ok else ' (got %r, want %r)' % (got, want)))
    return bad


def sys_mutants(a):
    """-> survivors, or None when the sys clause cannot run / no --sys-build"""
    if not a.sys or not a.sys_build or sys_clause(a, quiet=True) is None:
        return None
    text = open(SYS_SRC).read()
    bad = 0
    for name, needle, repl, check in SYS_MUTANTS:
        if text.count(needle) != 1:
            print('board_test: BROKEN PROBE: sys mutant %s: needle found %d times' % (name, text.count(needle)))
            return -1
        d = os.path.join(a.work, 'sysmut_' + name)
        os.makedirs(d, exist_ok=True)
        m = os.path.join(d, 'omng_board_sys.c')
        open(m, 'w').write(text.replace(needle, repl))
        exe = os.path.join(d, 'board_sys_test')
        if not build(a.sys_build.replace('{omng_board_sys}', m), exe, '', ''):
            print('board_test: BROKEN PROBE: sys mutant %s did not build' % name)
            return -1
        failed = sys_clause(a, exe, quiet=True) or []
        caught = check in failed
        print('mutant %-22s %s (%s)' % (name, 'caught' if caught else 'SURVIVED', check))
        bad += not caught
    return bad


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--build', required=True)
    ap.add_argument('--defaults', required=True)
    ap.add_argument('--ma')
    ap.add_argument('--cig')
    ap.add_argument('--work', required=True)
    ap.add_argument('--no-mutants', action='store_true')
    ap.add_argument('--sys')
    ap.add_argument('--sys-build')
    ap.add_argument('--qemu', default='qemu-mips-static')
    a = ap.parse_args()
    for k in ('ma', 'cig'):
        p = getattr(a, k)
        if p and not os.path.exists(p):
            print('board_test: SKIP %s dump %s (absent)' % (k, p))
            setattr(a, k, None)
    os.makedirs(a.work, exist_ok=True)
    ref = os.path.join(a.work, 'board_test')
    if not build(a.build, ref, BOARD, GD):
        print('board_test: BROKEN PROBE: the control did not build')
        return 2
    rc, out = run(ref, a)
    sys.stdout.write(out)
    if rc:
        print('board_test: FAIL (the control)')
        return 1
    sb = sys_clause(a)
    if sb:
        print('board_test: FAIL (%d sys case(s))' % len(sb))
        return 1
    if a.no_mutants:
        return 0
    bad = 0
    for name, which, needle, repl, check in MUTANTS:
        src = BOARD if which == 'board' else GD
        text = open(src).read()
        if text.count(needle) != 1:
            print('board_test: BROKEN PROBE: mutant %s: needle found %d times in %s' % (name, text.count(needle), src))
            return 2
        d = os.path.join(a.work, 'mut_' + name)
        os.makedirs(d, exist_ok=True)
        m = os.path.join(d, os.path.basename(src))
        open(m, 'w').write(text.replace(needle, repl))
        for h in ('omng_board.h', 'omng_board_gen.h') if which == 'board' else ('gd.h',):   # the copy's local includes
            shutil.copy(os.path.join(os.path.dirname(src), h), d)
        exe = os.path.join(d, 'board_test')
        if not build(a.build, exe, m if which == 'board' else BOARD, m if which == 'gd' else GD):
            print('board_test: BROKEN PROBE: mutant %s did not build' % name)
            return 2
        mrc, mout = run(exe, a)
        caught = ('FAIL %s\n' % check) in mout
        if check.startswith('real.') and not a.ma:
            print('mutant %-22s SKIP (needs the MA5671A dump for %s)' % (name, check))
            continue
        print('mutant %-22s %s (%s)' % (name, 'caught' if caught else 'SURVIVED', check))
        bad += not caught
    sm = sys_mutants(a)
    if sm is not None and sm < 0:
        return 2
    bad += sm or 0
    print('board_test: %d mutant(s) survived' % bad)
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
