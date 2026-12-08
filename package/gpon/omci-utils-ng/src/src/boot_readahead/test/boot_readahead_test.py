#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""boot_readahead_test.py — the boot's read-ahead program (src/boot_readahead/boot_readahead.c) on temporary files.

usage: boot_readahead_test.py --prog PATH      (make test-boot_readahead: PATH = the host build, ASan/UBSan)
Each case runs the program and reads its exit code and its one summary line ("N files, B bytes, M missing, cpu C[ (not
pinned)]"): no list (rc 0, nothing read) · a list of files of several sizes (empty, one byte, several pages) with comments,
blank lines and a missing path (each file counted with its size, the missing one counted missing, rc 0) · a line longer than any
path (skipped, the next line still read) · a CPU this machine does not have (rc 0, "not pinned", everything still read) · an
allowed CPU (pinned) · usage errors (rc 2). Exit 0 all pass · 1 a case failed (each printed) · 2 the program could not be run.
"""
import argparse, os, re, subprocess, sys, tempfile

ap = argparse.ArgumentParser()
ap.add_argument('--prog', required=True)
a = ap.parse_args()
if not os.access(a.prog, os.X_OK):
    print('BROKEN PROBE: %s is not an executable' % a.prog)
    sys.exit(2)

fails = []


def run(*args):
    p = subprocess.run([a.prog] + list(args), capture_output=True, text=True, timeout=60)
    return p.returncode, p.stderr


def summary(err):
    m = re.search(r'boot_readahead: (\d+) files, (\d+) bytes, (\d+) missing, cpu (\d+)( \(not pinned\))?', err)
    return (int(m.group(1)), int(m.group(2)), int(m.group(3)), int(m.group(4)), bool(m.group(5))) if m else None


def check(name, ok, detail=''):
    print('%s %s%s' % ('PASS' if ok else 'FAIL', name, (': ' + detail) if detail and not ok else ''))
    if not ok:
        fails.append(name)


with tempfile.TemporaryDirectory() as d:
    sizes = {'empty': 0, 'one': 1, 'pages': 3 * 65536 + 17}
    for n, s in sizes.items():
        with open(os.path.join(d, n), 'wb') as f:
            f.write(os.urandom(s))
    files = [os.path.join(d, n) for n in sizes]
    total = sum(sizes.values())
    lst = os.path.join(d, 'list')
    with open(lst, 'w') as f:
        f.write('# a comment\n\n' + files[0] + '\n' + os.path.join(d, 'absent') + '\n' + '\n'.join(files[1:]) + '\n')

    rc, err = run(os.path.join(d, 'no_such_list'))
    check('missing list: rc 0, nothing read', rc == 0 and 'nothing read' in err and summary(err) is None, 'rc %d %r' % (rc, err))

    allowed = sorted(os.sched_getaffinity(0))
    rc, err = run('-c', str(allowed[0]), lst)
    s = summary(err)
    check('files read, missing path skipped, rc 0', rc == 0 and s is not None and s[:3] == (3, total, 1), 'rc %d %r' % (rc, err))
    check('an allowed CPU is pinned', s is not None and s[3] == allowed[0] and not s[4], repr(err))

    rc, err = run('-c', '1023', lst)
    s = summary(err)
    check('a CPU that does not exist is not fatal', rc == 0 and s is not None and s[:3] == (3, total, 1) and s[4],
          'rc %d %r' % (rc, err))

    rc, err = run('-c', '5000', lst)
    s = summary(err)
    check('a CPU beyond the set size is not fatal', rc == 0 and s is not None and s[:3] == (3, total, 1) and s[4],
          'rc %d %r' % (rc, err))

    long_list = os.path.join(d, 'long')
    with open(long_list, 'w') as f:
        f.write('/' + 'x' * 5000 + '\n' + files[2] + '\n')
    rc, err = run('-c', str(allowed[0]), long_list)
    s = summary(err)
    check('an over-long line is skipped, the next one read', rc == 0 and s is not None and s[:3] == (1, sizes['pages'], 1),
          'rc %d %r' % (rc, err))

    for args in ((), ('-c',), ('-c', 'x', lst), ('-c', '-1', lst), ('-z', lst), (lst, lst)):
        rc, err = run(*args)
        check('usage error %r: rc 2' % (args,), rc == 2 and 'usage' in err, 'rc %d %r' % (rc, err))

print('boot_readahead_test: %d failed' % len(fails))
sys.exit(1 if fails else 0)
