#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""omng_test.py — the multi-call binary's own test (TASKS #492): its SHAPE and its DISPATCH. Every tool's behaviour is its own
suite's business (they run through the same symlinks); this checks what only the multi-call layer can get wrong.

    omng_test.py --bin <build/mips> --readelf <cross readelf> --nm <cross nm> --applets '<a b c …>' --qemu <qemu-mips-static>

  shape     omng is a static ET_EXEC (tools/check_static.py rules); omng.full defines omng_<applet>_main (global, or local in
            the whole-program LTO link) for EXACTLY the listed applets; each <applet> in --bin is a symlink to omng
  dispatch  `omng` alone and an unknown name: rc 2 and a usage line listing exactly the applets, in order (W855; --help
            / -h / --list: rc 0 on stdout); omci_hook called by its
            name and as `omng omci_hook …` prints the same line and exits 0 (the applet sees its own name either way); a name
            that only CONTAINS an applet name (omci_hook_x) is unknown
rc 0 PASS · 1 a check failed · 2 BROKEN PROBE (a tool missing, nothing ran)."""
import argparse, os, re, shutil, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.realpath(__file__))
TOP = os.path.abspath(os.path.join(HERE, '..', '..', '..'))


def main():
    ap = argparse.ArgumentParser()
    for o in ('--bin', '--readelf', '--nm', '--applets', '--qemu'):
        ap.add_argument(o, required=True)
    a = ap.parse_args()
    apps = a.applets.split()
    omng = os.path.join(a.bin, 'omng')
    if not os.path.isfile(omng) or not os.path.isfile(omng + '.full') or not apps:
        print('omng_test: BROKEN PROBE: no %s(.full) or no applet list' % omng); return 2
    fails = []
    def check(ok, what):
        print('%s  %s' % ('ok  ' if ok else 'FAIL', what))
        if not ok: fails.append(what)
    r = subprocess.run([sys.executable, os.path.join(TOP, 'tools', 'check_static.py'), '--readelf', a.readelf, omng],
                       capture_output=True, text=True)
    check(r.returncode == 0, 'static shape: ' + r.stdout.strip())
    syms = subprocess.run([a.nm, omng + '.full'], capture_output=True, text=True).stdout
    # (W1441 part FL: the release link optimises omng as ONE unit, which makes every applet's main LOCAL — `t`; an LTO=0 build's
    #  are global — `T`. Either names the applet's entry point)
    mains = re.findall(r'\b[Tt] omng_(\w+)_main$', syms, re.M)
    check(sorted(mains) == sorted(apps), 'omng_<applet>_main for exactly the applets (%s)' % ' '.join(sorted(mains)))
    for x in apps:
        p = os.path.join(a.bin, x)
        check(os.path.islink(p) and os.readlink(p) == 'omng', '%s -> omng' % x)
    env = dict(os.environ, QEMU_CPU=os.environ.get('QEMU_CPU', '34Kf'))
    d = tempfile.mkdtemp(prefix='omng_test.')
    try:
        shutil.copy(omng, os.path.join(d, 'omng'))
        for n in ('omci_hook', 'omci_hook_x'):
            os.symlink('omng', os.path.join(d, n))
        run = lambda *argv: subprocess.run([a.qemu] + list(argv), capture_output=True, text=True, env=env, timeout=30)
        want_usage = 'applets: ' + ' '.join(apps)
        # W855: a usage error is rc 2 (it was 127), the unknown name named; --help / -h / --list = the list on stdout, rc 0
        for argv, what, named in (((os.path.join(d, 'omng'),), '`omng` alone', None),
                                  ((os.path.join(d, 'omci_hook_x'), 'a', '1', '2'), 'an unknown name', "'omci_hook_x'"),
                                  ((os.path.join(d, 'omng'), 'nope'), '`omng nope`', "'nope'")):
            r = run(*argv)
            check(r.returncode == 2 and want_usage in r.stderr and not r.stdout and (named is None or named in r.stderr),
                  '%s: rc 2 + the applet list (rc %d)' % (what, r.returncode))
        for h in ('--help', '-h', '--list'):
            r = run(os.path.join(d, 'omng'), h)
            check(r.returncode == 0 and want_usage in r.stdout and not r.stderr, '`omng %s`: rc 0 + the list on stdout (rc %d)' % (h, r.returncode))
        want = '[omcid-hook] cmd MIB_RESET class 2 instance 0\n'
        r1 = run(os.path.join(d, 'omci_hook'), 'MIB_RESET', '2', '0')
        r2 = run(os.path.join(d, 'omng'), 'omci_hook', 'MIB_RESET', '2', '0')
        check(r1.returncode == 0 and r1.stdout == want, 'omci_hook by its name (rc %d, %r)' % (r1.returncode, r1.stdout))
        check(r2.returncode == 0 and r2.stdout == want, '`omng omci_hook …` (rc %d, %r)' % (r2.returncode, r2.stdout))
    finally:
        shutil.rmtree(d, ignore_errors=True)
    print('omng_test: %s (%d failed)' % ('PASS' if not fails else 'FAIL', len(fails)))
    return 1 if fails else 0


if __name__ == '__main__':
    sys.exit(main())
