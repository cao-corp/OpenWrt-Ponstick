#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""syscall_lint.py — the two classic mistakes of calling the C library's system calls directly (TASKS #608 (2), W833: the ~60
rt_* wrappers that returned -errno and opened O_CLOEXEC went; every caller calls musl and reads errno itself).

USAGE   tools/syscall_lint.py [--root DIR] [-v] [PATH...]   (default PATH: src lib tests tools, minus build/)
        tools/syscall_lint.py --selftest                      each detector on injected mistakes, and on their correct forms
        tools/syscall_lint.py --list-ledger                   every accepted finding with its reason
EXIT    0 nothing new · 1 a finding not in the LEDGER (printed) · 2 BROKEN PROBE (no C file / no call seen / a stale ledger row)

DETECTORS (each a property of the source text, per function body; comments and string literals are blanked first)
  E1 errno-after-call   an `errno` READ whose nearest COMPLETED call before it is not a call that sets errno (the system
                        calls, a few libc functions, our errno-setting composites): something ran between the failing call
                        and the read and may have changed errno (`if (write(..) < 0) { close(fd); return -errno; }`).
                        A call inside whose argument list errno is read does not count (it runs after its arguments).
  E2 raw-result-as-errno a variable assigned straight from an errno-setting call (`fd = open(..)`) that is later compared
                        with a NEGATIVE errno constant (`fd == -ENOENT`) or negated (`-fd`) with no `v = -errno` / `v = ..
                        ? -errno :` capture between: under the old wrappers it held -errno, under musl it holds -1.
  E3 raw-result-printed the same variable handed to a %d of a print / log call (dprintf, snprintf, sb_printf, slog,
                        LOG-style macros) with no capture between — it prints -1 where the wrappers printed -errno.
  C1 cloexec            a descriptor made without close-on-exec: open/openat without O_CLOEXEC, socket without SOCK_CLOEXEC,
                        pipe(), pipe2 without O_CLOEXEC, accept(), accept4 without SOCK_CLOEXEC, dup(), fcntl F_DUPFD,
                        timerfd_create without TFD_CLOEXEC, eventfd without EFD_CLOEXEC — the descriptor leaks into every
                        program a later posix_spawn / fork+exec starts. (dup2 is not flagged: its target is a chosen fd.)
                        Only product code is checked (src/ and lib/, test / sandbox / sim directories excepted).

LEDGER  a finding that is RIGHT stays visible here with its reason: (detector, file, needle) — the needle is a substring of the
        offending line, so a line that moves keeps its row and a changed line fails until it is re-judged. A row that matches
        nothing is STALE: rc 2 (the ledger must not outlive the code).
LIMITS  Textual, per function: it does not follow control flow, so E1 judges by text order (a read on one branch after a call
        on another is judged by the nearer one) and E2/E3 by every later use of the name (a capture on one branch counts for
        all). Calls through function pointers and macros that expand to calls are invisible; an ALL-CAPS name is taken for a
        macro, not a call. It finds what a reviewer misses by tiredness, not every possible bug.
"""
import argparse, os, re, sys

# calls that set errno on failure (musl's system-call functions and the libc functions of this tree that do)
SETTERS = set('''open openat read write close ioctl fcntl flock fsync fdatasync ftruncate truncate pread pwrite readv writev lseek
fchmod chmod fchown rename renameat unlink unlinkat mkdir mkdirat mkfifo rmdir access faccessat chdir fchdir readlink posix_getdents
getdents dup dup2 dup3 pipe pipe2 kill tgkill prctl setsid fork vfork waitpid wait wait4 execve execv execvp setsockopt
getsockopt recvmsg sendmsg recv recvfrom send sendto socket socketpair connect bind listen accept accept4 shutdown
clock_gettime clock_nanosleep nanosleep sigtimedwait sigwaitinfo timerfd_create timerfd_settime timerfd_gettime poll ppoll select pselect mmap munmap
mprotect msync madvise sigaction sigprocmask signal raise getrandom fstat stat lstat fstatat statfs fstatvfs syscall strtol
strtoul strtoll strtoull strtod fopen fdopen fclose opendir readdir closedir realpath getcwd mount umount sync_file_range
eventfd inotify_init1 epoll_create1 epoll_ctl epoll_wait sched_setaffinity sched_getaffinity setpriority getpriority nice
setrlimit getrlimit sysinfo uname gethostname utimensat futimens symlink link sendfile splice tee mknod umask umount2 mkstemp
mkostemp mkdtemp'''.split())
# calls that never change errno: skipped when looking for the call an errno read reports
NEUTRAL = set('getpid getppid gettid strlen strnlen strcmp strncmp memcpy memmove memset memcmp memchr strchr strrchr strstr '
              'strlcpy strlcat explicit_bzero str_eq str_startswith'.split())
CLEANUP = set('close unlink munmap rmdir flock kill fsync'.split())
KEYWORDS = set('if while for switch return sizeof __attribute__ defined _Static_assert __builtin_expect alignof _Alignof '
               'typeof __typeof__ do else case'.split())
PRINTERS = set('dprintf printf fprintf snprintf vsnprintf sb_printf slog slog_logger say logf_ LOG ngd_log co_log '
               'syslog pc_say ERR WRN expect CHECK T_PRINT'.split())

LEDGER = [
    # (detector, file, needle, reason)
    ('E1', 'src/onu_cli/onu_cli.c', 'dprintf(2, "onu: cannot open /dev/onu0: %s (is the GPON driver loaded?)\\n", strerror(errno));',
     'onu_open() is `return open(..)`: the errno read is open\'s'),
    ('E1', 'src/optic/optic_cli.c', 'dprintf(2, "optic: cannot open /dev/optic0: %s (is the GPON driver loaded?)\\n", strerror(errno));',
     'optic_open() is `return open(..)`: the errno read is open\'s'),
    ('E3', 'tests/proc_host_test.c', 'snprintf(fdarg, sizeof fdarg, "%d", kfd);', 'the descriptor NUMBER is the test\'s subject (the child is told which one to check); open() was checked >= 0'),
    ('E3', 'tests/proc_host_test.c', 'snprintf(want, sizeof want, "fd%d:open\\n", kfd);', 'the descriptor number the child reports back; checked >= 0'),
    ('E3', 'tests/proc_host_test.c', 'snprintf(fdarg, sizeof fdarg, "%d", other);', 'the descriptor NUMBER is the test\'s subject; open() was checked >= 0'),
    ('E3', 'tests/proc_host_test.c', 'snprintf(want, sizeof want, "fd%d:closed\\n", other);', 'the descriptor number the child reports back; checked >= 0'),
    ('C1', 'src/common/omng_reboot.c', 'int n = open("/dev/null", O_RDWR, 0);', 'the detached child\'s stdin, dup2\'d to 1 and 2: inherited on purpose'),
    ('C1', 'src/pipes/pipe_client.c', 'open("/dev/null", O_RDWR);   /* lowest free = fd', 'fills a closed fd 0-2: inherited on purpose'),
    ('C1', 'src/pipes/pipe_client.c', 'int nul = open("/dev/null", O_RDWR, 0);', 'dup2\'d onto 0, 1 and 2 of the forked drainer: inherited on purpose'),
    ('C1', 'src/mgmt_probe/mgmt_probe.c', 'fd = socket(AF_INET, SOCK_DGRAM, 0);', 'mgmt_probe starts no child (and closes it at once)'),
    ('C1', 'src/onu_cli/onu_cli.c', 'return open(GPON_ONU_DEV, O_RDWR, 0644);', 'the onu CLI starts no child; the vendor\'s flags'),
    ('C1', 'src/optic/optic_cli.c', 'return open(GPON_OPTIC_DEV, O_RDWR, 0644);', 'the optic CLI starts no child; the vendor\'s flags'),
    ('C1', 'src/optic/optic_cli.c', 'out = open(g_logfile, O_WRONLY | O_CREAT | O_TRUNC, 0644);', 'the optic CLI starts no child; the vendor\'s flags'),
    ('C1', 'src/top/top_core.c', 'c->fd = open(c->dev, O_RDWR, 0644);', 'otop / gtop start no child; the vendor\'s flags'),
    ('C1', 'src/top/top_core.c', 'open("/tmp/gtop.txt", O_WRONLY | O_CREAT | O_TRUNC, 0644)', 'otop / gtop start no child; the vendor\'s flags'),
    ('C1', 'src/top/top_core.c', 'open(sb_str(&sb), O_WRONLY | O_CREAT | O_TRUNC, 0644)', 'otop / gtop start no child; the vendor\'s flags'),
    ('E3', 'src/gtop/gtop_fmt.c', '"ERROR: ioctl.err = %i, ex.error = %i\\n", r, x.error', 'the vendor gtop\'s line (onu_iocmd '
     '@0x40450c prints ioctl()\'s return, -1 in both libcs, and the driver\'s error): kept byte for byte (W917)'),
]


def blank(s):
    s = re.sub(r'/\*.*?\*/', lambda m: re.sub(r'[^\n]', ' ', m.group(0)), s, flags=re.S)
    s = re.sub(r'//[^\n]*', lambda m: ' ' * len(m.group(0)), s)
    s = re.sub(r'"(?:[^"\\\n]|\\.)*"', lambda m: '"' + ' ' * (len(m.group(0)) - 2) + '"', s)
    s = re.sub(r"'(?:[^'\\\n]|\\.)+'", lambda m: "'" + ' ' * (len(m.group(0)) - 2) + "'", s)
    # preprocessor lines (a #define's body is not code of this function)
    s = re.sub(r'^[ \t]*#[^\n]*(?:\\\n[^\n]*)*', lambda m: re.sub(r'[^\n]', ' ', m.group(0)), s, flags=re.M)
    return s


def match_paren(s, i):
    d = 0
    for j in range(i, len(s)):
        c = s[j]
        if c == '(':
            d += 1
        elif c == ')':
            d -= 1
            if d == 0:
                return j
    return len(s)


def functions(s):
    """(start, end) of every top-level brace block that follows a `)` — a function body"""
    out, i, n = [], 0, len(s)
    depth = 0
    while i < n:
        c = s[i]
        if c == '{':
            if depth == 0 and re.search(r'\)\s*(?:__attribute__\s*\(\(.*?\)\)\s*)?$', s[max(0, i - 200):i]):
                start = i
                d = 0
                for j in range(i, n):
                    if s[j] == '{':
                        d += 1
                    elif s[j] == '}':
                        d -= 1
                        if d == 0:
                            out.append((start, j))
                            i = j
                            break
                else:
                    break
            else:
                depth += 1
        elif c == '}':
            depth = max(0, depth - 1)
        i += 1
    return out


CALL = re.compile(r'(?<![\w.>])([A-Za-z_]\w*)\s*\(')


def calls_in(s, a, b):
    """[(name, open_paren, close_paren)] of the calls in s[a:b]"""
    out = []
    for m in CALL.finditer(s, a, b):
        name = m.group(1)
        if name in KEYWORDS or (name.isupper() and name not in PRINTERS) or re.fullmatch(r'[A-Z_0-9]+', name) and name not in PRINTERS:
            continue
        op = m.end() - 1
        out.append((name, op, match_paren(s, op)))
    return out


def base(name):
    return re.sub(r'^__(real|wrap)_', '', name)


def line_of(s, i):
    return s.count('\n', 0, i) + 1


def lint_text(path, raw, product):
    s = blank(raw)
    lines = raw.split('\n')
    found = []
    ncalls = 0
    for fa, fb in functions(s):
        calls = calls_in(s, fa, fb)
        ncalls += len(calls)
        # ---- E1
        for m in re.finditer(r'(?<![\w.>])errno\b', s[fa:fb]):
            at = fa + m.start()
            after = s[at + 5:at + 12]
            if re.match(r'\s*=[^=]', after):
                continue                                   # a write (errno = e)
            done = [c for c in calls if c[2] < at and not (c[1] < at < c[2]) and base(c[0]) not in NEUTRAL]
            if not done:
                continue
            last = max(done, key=lambda c: c[2])
            if base(last[0]) not in SETTERS:
                found.append(('E1', path, line_of(s, at), 'errno read after %s()' % last[0]))
            elif last[0] in CLEANUP and re.search(r'(^|[;{}]|\)|else)\s*(\(void\)\s*)?$', s[fa:last[1] - len(last[0])]) \
                    and re.match(r'\s*;', s[last[2] + 1:last[2] + 4]):
                # a clean-up whose own result is dropped, between the failing call and the read
                found.append(('E1', path, line_of(s, at), 'errno read after a discarded %s()' % last[0]))
        # ---- E2: a setter's result compared with a negative errno constant in place (`waitpid(..) == -EINTR`)
        for name, op, cp in calls:
            if name in SETTERS and re.match(r'\s*[!=]=\s*-\s*E[A-Z0-9]+', s[cp + 1:cp + 24]):
                found.append(('E2', path, line_of(s, op), '%s() compared with -E… (it returns -1)' % name))
        # ---- E2 / E3: variables assigned straight from a setter
        for name, op, cp in calls:
            if name not in SETTERS or name in ('signal', 'umask', 'strtol', 'strtoul', 'strtoll', 'strtoull', 'strtod',
                                               'fopen', 'fdopen', 'opendir', 'readdir', 'realpath', 'getcwd', 'mmap'):
                continue
            pre = s[max(fa, op - 120):op - len(name)]
            m = re.search(r'([A-Za-z_][\w.\[\]>-]*)\s*=\s*(?:\(\w+\)\s*)?$', pre)
            if not m or re.search(r'[!<>=]=\s*$', pre):
                # (W836) the call as an ARM of a conditional assigned to v — `r = q ? -EAGAIN : send(..)` /
                # `r = ok ? send(..) : -EAGAIN`: v holds the call's raw -1 on that arm (tools/api_proto/p3_jsock.c's event
                # fan-out kept rt's -errno test after W833 and dropped every subscriber whose socket filled)
                m = re.search(r'(?<![=!<>\w.\]>-])([A-Za-z_][\w.\[\]>-]*)\s*=(?!=)[^;{}]*\?(?:[^;{}:]*:)?\s*(?:\(\w+\)\s*)?$',
                              pre)
                if not m:
                    continue
            v = m.group(1).replace('->', '.').strip()
            vre = re.escape(m.group(1).strip())
            tail_end = fb
            # the uses after the statement
            k = s.find(';', cp)
            if k < 0 or re.search(r'\?\s*-\s*(?:\(\w+\)\s*)?errno\b', s[cp:k]):
                continue                                    # no statement end, or `v = call(..) ? -errno : ..` itself
            body = s[k + 1:tail_end]
            cap = re.search(vre + r'\s*=\s*-\s*(?:\(\w+\)\s*)?errno\b|' + vre + r'\s*=[^;]*\?\s*-\s*(?:\(\w+\)\s*)?errno\b', body)
            capped_at = cap.start() if cap else len(body)
            for u in re.finditer(r'(?<![\w.>])' + vre + r'(?![\w])', body[:capped_at]):
                ua = u.start()
                post = body[u.end():u.end() + 20]
                prev = body[max(0, ua - 3):ua]
                if re.match(r'\s*=[^=]', post):
                    break                                       # re-assigned: a new value from here on
                if re.match(r'\s*[!=]=\s*-\s*E[A-Z0-9]+', post) or re.search(r'(?<![\w)\]])-\s*$', prev):
                    found.append(('E2', path, line_of(s, k + 1 + ua), '%s (from %s()) used as -errno' % (v, name)))
                    break
                # E3: an argument of a print call
                for pn, pop, pcp in calls:
                    if pn in PRINTERS and pop < k + 1 + ua < pcp:
                        fmt = raw[pop:pcp]
                        if '%d' in fmt or '%i' in fmt or '%ld' in fmt:
                            found.append(('E3', path, line_of(s, k + 1 + ua), '%s (from %s()) printed raw' % (v, name)))
                        break
        # ---- C1
        if product:
            for name, op, cp in calls:
                args = s[op + 1:cp]
                flag = None
                if name in ('open', 'openat') and 'O_CLOEXEC' not in args:
                    flag = 'no O_CLOEXEC'
                elif name == 'socket' and 'SOCK_CLOEXEC' not in args:
                    flag = 'no SOCK_CLOEXEC'
                elif name == 'socketpair' and 'SOCK_CLOEXEC' not in args:
                    flag = 'no SOCK_CLOEXEC'
                elif name == 'pipe':
                    flag = 'pipe() (pipe2 with O_CLOEXEC)'
                elif name == 'pipe2' and 'O_CLOEXEC' not in args:
                    flag = 'no O_CLOEXEC'
                elif name == 'accept':
                    flag = 'accept() (accept4 with SOCK_CLOEXEC)'
                elif name == 'accept4' and 'SOCK_CLOEXEC' not in args:
                    flag = 'no SOCK_CLOEXEC'
                elif name == 'dup':
                    flag = 'dup() (fcntl F_DUPFD_CLOEXEC)'
                elif name == 'fcntl' and re.search(r'\bF_DUPFD\b', args):
                    flag = 'F_DUPFD (F_DUPFD_CLOEXEC)'
                elif name == 'timerfd_create' and 'TFD_CLOEXEC' not in args:
                    flag = 'no TFD_CLOEXEC'
                elif name == 'eventfd' and 'EFD_CLOEXEC' not in args:
                    flag = 'no EFD_CLOEXEC'
                if flag:
                    found.append(('C1', path, line_of(s, op), '%s: %s' % (name, flag)))
    return found, ncalls


def is_product(rel):
    parts = rel.split('/')
    if parts[0] not in ('src', 'lib'):
        return False
    return not any(p in ('test', 'tests', 'sandbox', 'sbx', 'hooktest', 'identequiv', 'mibequiv') for p in parts[1:-1]) and \
        not re.search(r'(_sim|_test|_fake|_shim|_inject|stub)\.c$', parts[-1])


def run(root, paths, verbose):
    files = []
    for p in paths:
        full = os.path.join(root, p)
        if os.path.isfile(full):
            files.append(p)
            continue
        for dp, dn, fn in os.walk(full):
            dn[:] = [d for d in dn if d not in ('build', '__pycache__')]
            for f in fn:
                if f.endswith(('.c', '.h')):
                    files.append(os.path.relpath(os.path.join(dp, f), root))
    if not files:
        print('syscall_lint: BROKEN PROBE: no C file under %s' % ' '.join(paths))
        return 2
    allf, total = [], 0
    for rel in sorted(files):
        raw = open(os.path.join(root, rel), errors='replace').read()
        f, n = lint_text(rel, raw, is_product(rel))
        total += n
        lines = raw.split('\n')
        for d, p, ln, msg in f:
            allf.append((d, p, ln, msg, lines[ln - 1] if ln <= len(lines) else ''))
    if total == 0:
        print('syscall_lint: BROKEN PROBE: no call seen in %d files' % len(files))
        return 2
    used = set()
    new = []
    for d, p, ln, msg, text in allf:
        hit = [i for i, (ld, lp, ln_, _) in enumerate(LEDGER) if ld == d and lp == p and ln_ in text]
        if hit:
            used.update(hit)
            if verbose:
                print('  ok %s %s:%d %s — %s' % (d, p, ln, msg, LEDGER[hit[0]][3]))
        else:
            new.append((d, p, ln, msg, text))
    scope = set(files)
    stale = [r for i, r in enumerate(LEDGER) if i not in used and r[1] in scope]
    for d, p, ln, msg, text in new:
        print('%s %s:%d %s\n    %s' % (d, p, ln, msg, text.strip()))
    for r in stale:
        print('STALE ledger row: %s %s %r (%s)' % r)
    print('syscall_lint: %d files, %d calls; %d findings, %d accepted by the ledger, %d new, %d stale ledger rows' %
          (len(files), total, len(allf), len(allf) - len(new), len(new), len(stale)))
    if stale:
        return 2
    return 1 if new else 0


SELFTEST = [
    # (name, product?, code, expected detectors)
    ('errno after close', True, '''int f(int fd) {
	if (write(fd, "x", 1) < 0) { close(fd); return -errno; }
	return 0; }''', {'E1'}),
    ('errno right after the call', True, '''int f(int fd) {
	if (write(fd, "x", 1) < 0) return -errno;
	return 0; }''', set()),
    ('errno in the argument of a later call', True, '''void f(int fd) {
	long n = read(fd, b, 1);
	if (n < 0) say("%d", errno); }''', set()),
    ('errno after a logger', True, '''int f(void) {
	int fd = open("x", O_RDONLY | O_CLOEXEC);
	if (fd < 0) { say("cannot open"); return -errno; }
	return fd; }''', {'E1'}),
    ('raw -1 compared with -ENOENT', True, '''int f(void) {
	int fd = open("x", O_RDONLY | O_CLOEXEC);
	if (fd == -ENOENT) return 0;
	return fd; }''', {'E2'}),
    ('captured before the compare', True, '''int f(void) {
	int fd = open("x", O_RDONLY | O_CLOEXEC);
	if (fd < 0) fd = -errno;
	if (fd == -ENOENT) return 0;
	return fd; }''', set()),
    ('the arm of a conditional compared with -EAGAIN (W836: p3_jsock.c)', True, '''void f(int fd, int q) {
	long r = q ? -EAGAIN : send(fd, "x", 1, MSG_DONTWAIT);
	if (r != -EAGAIN && r < 0) drop(fd); }''', {'E2'}),
    ('the then-arm of a conditional compared with -EAGAIN', True, '''void f(int fd, int q) {
	long r = q ? send(fd, "x", 1, MSG_DONTWAIT) : -EAGAIN;
	if (r == -EAGAIN) drop(fd); }''', {'E2'}),
    ('the arm of a conditional captured before the compare', True, '''void f(int fd, int q) {
	long r = -EAGAIN;
	if (!q) { r = send(fd, "x", 1, MSG_DONTWAIT); if (r < 0) r = -errno; }
	if (r != -EAGAIN && r < 0) drop(fd); }''', set()),
    ('a conditional on the call compared with an errno', True, '''int f(int fd) {
	int r = write(fd, "x", 1) < 0 ? -errno : 0;
	if (r == -EINTR) return 1;
	return r; }''', set()),
    ('call compared with -EINTR', True, '''void f(int p) {
	while (waitpid(p, 0, 0) == -EINTR) {}
	}''', {'E2'}),
    ('raw -1 printed', True, '''int f(void) {
	int r = ioctl(3, 1, 0);
	if (r < 0) dprintf(2, "ioctl %d\\n", r);
	return r; }''', {'E3'}),
    ('open without O_CLOEXEC', True, '''int f(void) { return open("x", O_RDONLY); }''', {'C1'}),
    ('pipe2 without O_CLOEXEC', True, '''int f(int p[2]) { return pipe2(p, O_NONBLOCK); }''', {'C1'}),
    ('socket without SOCK_CLOEXEC', True, '''int f(void) { return socket(AF_UNIX, SOCK_DGRAM, 0); }''', {'C1'}),
    ('accept', True, '''int f(int s) { return accept(s, 0, 0); }''', {'C1'}),
    ('all CLOEXEC', True, '''int f(int p[2], int s) { return open("x", O_RDONLY | O_CLOEXEC) + pipe2(p, O_CLOEXEC) +
	socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0) + accept4(s, 0, 0, SOCK_CLOEXEC); }''', set()),
    ('a test file is not a product', False, '''int f(void) { return open("x", O_RDONLY); }''', set()),
]


def selftest():
    bad = 0
    for name, product, code, want in SELFTEST:
        f, n = lint_text('selftest.c', code, product)
        got = {d for d, _, _, _ in f}
        ok = got == want and n > 0
        bad += not ok
        print('  %-4s %-40s want %-12s got %s' % ('ok' if ok else 'FAIL', name, sorted(want) or '-', sorted(got) or '-'))
    print('syscall_lint selftest: %d of %d cases %s' % (len(SELFTEST) - bad, len(SELFTEST), 'OK' if not bad else 'FAILED'))
    return 0 if not bad else 2


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--root', default=os.path.abspath(os.path.join(os.path.dirname(__file__), '..')))
    ap.add_argument('-v', action='store_true')
    ap.add_argument('--selftest', action='store_true')
    ap.add_argument('--list-ledger', action='store_true')
    ap.add_argument('paths', nargs='*')
    a = ap.parse_args()
    if a.selftest:
        return selftest()
    if a.list_ledger:
        for r in LEDGER:
            print('%s %s %r — %s' % r)
        return 0
    paths = a.paths or [p for p in ('src', 'lib', 'tests', 'tools') if os.path.isdir(os.path.join(a.root, p))]
    return run(a.root, paths, a.v)


sys.exit(main())
