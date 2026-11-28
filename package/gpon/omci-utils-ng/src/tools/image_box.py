# SPDX-License-Identifier: GPL-2.0-only
"""image_box.py — THE "image root in a user-namespace chroot under qemu" of the test tools (W919, TASKS #658 F-BOX), with a
teardown that cannot be skipped.

    from image_box import ImageBox, BoxBroken, precheck, start_ubusd
    with ImageBox(image_root, binds=("lib", "bin", "sbin", "usr")) as b:      # a private box root, the image's dirs bound ro
        b.write("etc/config/x", "…")                                         # files of the box (b.p(rel) = its host path)
        r = b.run("ubus call … ", timeout=60)                                # one shell command in the box -> CompletedProcess
        u = start_ubusd(b)                                                   # THE ubusd start: returns once it answers (W1286)
        d = b.spawn("/usr/bin/ucode /t/fake.uc")                             # a daemon, alive until b.stop(d) / the box closes
        b.wait_for("t/fake.ready", proc=d)                                   # a path in the box appearing (the daemon's sign)
    ImageBox(image_root, copy=True)        # the box root is a COPY of the image (a tool that rewrites /etc, /lib … in place)
    ImageBox(…, root=DIR)                  # an existing box root of the caller (kept: never removed by the box)
    ImageBox(…, proc=False)                # no /proc in the box (its programs take their no-/proc paths, as a bare chroot)
    ImageBox(…, dev_rbind=True)            # the host's whole /dev (a daemon opening what it likes: uhttpd, rpcd)
    ImageBox(…, extra_binds=[(HOST, GUEST)])   # a host file / dir bound read-only onto an existing box path
    ImageBox(…, bare=True)                 # a minimal tree without busybox: `chroot ROOT PROGRAM` directly, env = the caller's
    ImageBox(…, pidns=False)               # no PID namespace: the program keeps the started pid (a caller's SIGTERM reaches it
                                           # with its default action); teardown = PR_SET_PDEATHSIG on that process
    ImageBox(…, netns=True)                # its own network namespace (lo only); netdevs by name: pre="ip link add …" (host ip)
    ImageBox(…, time_offset=N)             # a time namespace: CLOCK_MONOTONIC / BOOTTIME (= /proc/uptime) minus N seconds
    ImageBox(…, qemu=PATH)                 # another qemu-mips-static bound in the host's place (W1248: a QEMU_STRACE run takes
                                           # port_scoping/scripts/qemu_strace_pin.sh's 8.2.2 — Arch's 11.1.2 crashes in its tracer)
    ImageBox(…, cores=True)                # a crashing guest writes its core (qemu_<prog>_<time>_<pid>.core in its cwd); by
                                           # default the box's core limit is 0 — no core file, the crash still in rc and stderr
    argv, env = b.host_cmd(["/usr/bin/x"]) # the host argv + environment, for an instrument that starts (and samples) the
                                           # process itself — pidns=False, preexec_fn=image_box.pdeathsig (guest_peak)
    run_root(case_root, ["/bin/prog", "arg"], kill_after=60)   # a test's own tree (no image dirs): bare, netns, no PID ns,
                                           # the host's /dev/null, under `timeout -s KILL` -> CompletedProcess (text, "replace")
    ImageBox(…, host_devs=("null", "zero", "urandom", ("console", "/dev/null")))   # host nodes bound onto the box's /dev
                                           # files (default: null alone; urandom is then a file of fixed bytes — deterministic —
                                           # unless fixed_urandom=False: no /dev/urandom at all, as a bare rootfs copy)
    python3 omci-utils-ng/tools/image_box.py --selftest

HOW: every command runs as `unshare -rmipf --kill-child sh -c <binfmt + mounts> exec chroot ROOT /bin/busybox env -i … /bin/sh
-c CMD` — a user + mount + SysV-IPC + PID namespace with its OWN binfmt_misc (Linux >= 6.7), whose MIPS entry is a static wrapper that sets
QEMU_CPU=34Kf itself and execs the host's qemu-mips-static (bound into the box at /.qemu/mips-binfmt-P): every MIPS exec in the
box runs on qemu's 34Kf, including a child started after clearenv() (uhttpd's CGI path — on the host's entry it starts on the
default 24Kf and dies of SIGILL on the -mdsp userland; luci_ucode_check.py found it, W533). The namespaces: the box's processes are a tree under its own pid 1; `--kill-child` kills that pid 1 when unshare
dies, and the kernel kills every process of a PID namespace when its pid 1 dies. unshare itself is started with
PR_SET_PDEATHSIG = SIGKILL, so the chain holds when THIS process dies by any signal, SIGKILL included (the #499 class: a tool
killed by a timeout or the bvj pool left ubusd / rpcd / logd / omcid running — 17 of 29 box tools had no teardown, W905 F-BOX).
On a normal exit, close() / the context manager / atexit stop every spawned daemon (SIGTERM to its group, 5 s, SIGKILL) and
remove the box root it made. The mounts: the image's dirs (`binds`) read-only, /dev/null onto the box's dev/null, a FRESH /proc
(the PID namespace's), the box's dev/urandom a regular file of fixed bytes (no device node can be made in a user namespace),
etc/passwd + etc/group for root (ubusd's ACL resolves the peer by name). Environment: env -i, PATH=/usr/sbin:/usr/bin:/sbin:/bin,
QEMU_CPU=34Kf, HOME=/ (+ the caller's env= additions). Core files: RLIMIT_CORE = 0 for the whole box unless cores=True (W1267:
qemu-user writes a crashing guest's core, ~8.6 MB for ucode, into the program's cwd — usually the box root — and on a host whose
core limit is unlimited (Arch) a caller's kept root= gathered one per crash: ~968 cores in the mib mutation run); qemu still prints
"uncaught target signal N" and the program's status is still the signal, so a crash stays visible.
BROKEN (BoxBroken): no qemu-mips binfmt handler on the host (its magic / mask are reused), no qemu-mips-static, no `gcc -static`
for the wrapper (built once into ~/.cache/image_box/), `unshare -rmpf` or the private binfmt_misc refused, no /bin/sh in the image.
LIMITATIONS: a root= of the caller's gains `.qemu/mips-binfmt-P` (an empty file: the mount point the host's qemu is bound
onto) and the host_devs files it lacked — a tool that snapshots its root skips `.qemu` (ue_sbx.py's tree()). A tool killed by
SIGKILL leaves no PROCESS, but it does leave the box ROOT it made (files under TMPDIR / work=: no
code runs after a SIGKILL); every other end removes it. PR_SET_PDEATHSIG fires when the THREAD that started the process exits — start a box's daemons from the thread that
owns the box (test_slots' workers do: one case, one thread). The PID namespace hides the host's processes: a check of `ps` in the
box sees only the box (what every caller wants). The box root must not live under a path the box replaces: /proc, /dev/null, the
bound image dirs (a tree under /tmp is fine — /tmp is NOT replaced; a sandbox that mounts a fresh /tmp around the TOOL, like
cli_convention's, hides a box root under /tmp from the box's own commands: give such tools a work dir outside /tmp).
"""
import atexit, ctypes, os, re, resource, shutil, signal, socket, struct, subprocess, sys, tempfile, threading, time

QEMU_CPU = "34Kf"
PATH = "/usr/sbin:/usr/bin:/sbin:/bin"
_LIVE = set()                 # every running Popen of every box (for atexit / a signal)
_ROOTS = set()                # box roots this process made (removed at exit unless kept)
_LOCK = threading.Lock()


class BoxBroken(Exception):
    """the box cannot be set up on this host: a BROKEN PROBE, never a verdict"""


def _pdeathsig():
    # runs in the child before exec: SIGKILL when the parent (thread) dies; then unshare's --kill-child takes the box down
    try:
        ctypes.CDLL("libc.so.6", use_errno=True).prctl(1, signal.SIGKILL, 0, 0, 0)    # PR_SET_PDEATHSIG = 1
    except Exception:
        pass


pdeathsig = _pdeathsig        # the preexec_fn of a box's host process an instrument starts itself (ImageBox.host_cmd)


WRAPPER_C = r"""
#include <stdlib.h>
#include <unistd.h>
#include <sys/auxv.h>
/* image_box's binfmt interpreter: every MIPS exec of the box runs on qemu's 34Kf (the userland is -mdsp; qemu's default 24Kf traps
   on it) unless its environment names another QEMU_CPU — a CGI child started after clearenv() included. The entry's O flag hands
   THIS process the program's fd (AT_EXECFD); qemu, exec'd normally, gets no AT_EXECFD and opens the program itself — so that fd
   is closed first, or the guest inherits it and every fd it opens is one higher than under the host's entry (W929: omcid's
   driver fds 5-8 instead of 4-7). */
/* The entry's P flag hands this process [wrapper, the program's path, its own argv[0], its arguments...]. qemu is told the
   layout through its own `-0 ARGV0` option, which every qemu-user has. The old wrapper set argv[0] to "…-binfmt-P" instead, a
   convention only Debian's patched qemu understands (upstream reads the P flag from AT_FLAGS, which an exec in between loses):
   on Arch every program then ran under the wrong argv[0] — busybox answered "applet not found" (2026-11-11). argv[0] of qemu
   itself must NOT end in -binfmt-P, or Debian's qemu would re-read the layout. */
int main(int argc, char **argv) {
    unsigned long xfd = getauxval(AT_EXECFD);
    char **q;
    int i, n = 0;
    if (xfd > 2)
        close((int)xfd);
    if (argc < 2)
        return 127;
    setenv("QEMU_CPU", "34Kf", 0);
    q = malloc(sizeof(char *) * (size_t)(argc + 4));
    if (!q)
        return 127;
    q[n++] = "qemu-mips-static";
    q[n++] = "-0";
    q[n++] = argc > 2 ? argv[2] : argv[1];   /* a program started with an empty argv: its path stands in */
    q[n++] = argv[1];
    for (i = 3; i < argc; i++)
        q[n++] = argv[i];
    q[n] = NULL;
    execv("/.qemu/mips-binfmt-P", q);        /* the host's qemu-mips-static, bound onto this path in the box */
    return 127;
}
"""
QEMU = "/usr/bin/qemu-mips-static"
# the host programs of the set-up by absolute path: a bare box's caller may hand over a PATH without /usr/sbin
_HP = os.environ.get("PATH", "") + ":/usr/sbin:/usr/bin:/sbin:/bin"
HOST = {n: shutil.which(n, path=_HP) or n for n in ("unshare", "mount", "chroot", "sh")}
TIMENS_PY = r"""
import os, sys
off = int(sys.argv[1]); uid, gid = os.getuid(), os.getgid()
os.unshare(os.CLONE_NEWUSER | os.CLONE_NEWNS)
open('/proc/self/setgroups', 'w').write('deny')
open('/proc/self/uid_map', 'w').write('0 %d 1' % uid)
open('/proc/self/gid_map', 'w').write('0 %d 1' % gid)
os.unshare(0x80)                                         # CLONE_NEWTIME: the children (after exec) live in it
open('/proc/self/timens_offsets', 'w').write('monotonic %d 0\nboottime %d 0\n' % (-off, -off))
os.execvp(sys.argv[2], sys.argv[2:])
"""
_REG = {}


def _registration():
    """the private binfmt_misc entry (the host entry's magic / mask, OUR wrapper as the interpreter, flags POF)"""
    if "reg" in _REG:
        return _REG["reg"]
    import hashlib, re as _re
    try:
        host = open("/proc/sys/fs/binfmt_misc/qemu-mips").read()
    except OSError:
        raise BoxBroken("no qemu-mips binfmt handler on the host (Debian: qemu-user-static binfmt-support; Arch: qemu-user-static qemu-user-static-binfmt)")
    magic = _re.search(r"^magic ([0-9a-f]+)", host, _re.M).group(1)
    mask = _re.search(r"^mask ([0-9a-f]+)", host, _re.M).group(1)
    if not os.path.isfile(QEMU):
        raise BoxBroken("no %s on the host" % QEMU)
    cache = os.path.join(os.path.expanduser("~"), ".cache", "image_box")
    os.makedirs(cache, exist_ok=True)
    wrap = os.path.join(cache, "qwrap-" + hashlib.sha256(WRAPPER_C.encode()).hexdigest()[:16])
    if not os.access(wrap, os.X_OK):
        src = wrap + ".c"
        with open(src, "w") as f:
            f.write(WRAPPER_C)
        r = subprocess.run(["gcc", "-static", "-O2", "-o", wrap + ".tmp", src], capture_output=True, text=True)
        if r.returncode:
            raise BoxBroken("cannot build the static binfmt wrapper (gcc -static): " + r.stderr[-400:])
        os.replace(wrap + ".tmp", wrap)
    esc = lambda h: "".join("\\x" + h[i:i + 2] for i in range(0, len(h), 2))
    _REG["reg"] = ":imgbox_mips:M::%s:%s:%s:POF" % (esc(magic), esc(mask), wrap)
    return _REG["reg"]


def precheck():
    reg = _registration()
    if "ok" in _REG:
        return
    p = subprocess.run(["unshare", "-rmpf", "--kill-child", "sh", "-c",
                        'mount -t binfmt_misc none /proc/sys/fs/binfmt_misc && printf "%s" "$1" > /proc/sys/fs/binfmt_misc/register',
                        "sh", reg], capture_output=True, text=True)
    if p.returncode:
        raise BoxBroken("unshare -rmpf + a private binfmt_misc refused (Linux >= 6.7 needed): %s" % p.stderr.strip()[:200])
    _REG["ok"] = True


def _q(s):
    if isinstance(s, bytes):        # an argument of raw bytes (a test of a program's byte handling): surrogateescape'd here,
        s = os.fsdecode(s)          # restored byte for byte when subprocess encodes the argv (os.fsencode)
    return "'" + s.replace("'", "'\\''") + "'"


def _kill(p, grace=5):
    if p.poll() is not None:
        return
    for sig, wait in ((signal.SIGTERM, grace), (signal.SIGKILL, 5)):
        try:
            os.killpg(p.pid, sig)
        except ProcessLookupError:
            return
        try:
            p.wait(wait)
            return
        except subprocess.TimeoutExpired:
            continue


def _atexit():
    with _LOCK:
        live, roots = list(_LIVE), list(_ROOTS)
    for p in live:
        _kill(p, grace=2)
    for r in roots:
        shutil.rmtree(r, ignore_errors=True)


atexit.register(_atexit)


class ImageBox:
    def __init__(self, image, root=None, binds=("lib", "bin", "sbin", "usr"), copy=False, work=None, keep=False,
                 passwd=True, proc=True, host_devs=("null",), dev_rbind=False, time_offset=None, fixed_urandom=True,
                 extra_binds=(), bare=False, pidns=True, netns=False, prefix="image_box.", qemu=None, cores=False):
        self.image = os.path.abspath(image)
        self.cores = cores          # False: RLIMIT_CORE 0 in the box (no guest core files); True: the host's limit stands
        self.qemu = os.path.abspath(qemu) if qemu else QEMU     # the qemu-mips-static bound onto /.qemu/mips-binfmt-P
        if qemu and not os.access(self.qemu, os.X_OK):
            raise BoxBroken("no executable qemu at %s" % self.qemu)
        if not bare and not os.path.exists(os.path.join(self.image, "bin/busybox")):
            raise BoxBroken("no image root at %s (no bin/busybox)" % self.image)
        precheck()
        self.made = None
        if root is None:
            self.made = tempfile.mkdtemp(prefix=prefix, dir=work)
            root = os.path.join(self.made, "root")
            with _LOCK:
                if not keep:
                    _ROOTS.add(self.made)
        self.root, self.keep = os.path.abspath(root), keep
        self.binds = () if copy else tuple(binds)
        self.extra = tuple((os.path.abspath(h), "/" + g.lstrip("/")) for h, g in extra_binds)   # (host, guest) read-only
        # bare: a root with no busybox (a minimal tree of one program + its libraries): `chroot ROOT PROGRAM ARGS` directly, the
        # environment being exactly the env= the caller hands over (as `chroot` passes its own) — commands must be lists
        self.bare = bare
        # pidns=False: no PID namespace — the command keeps the pid of the process started (a signal the caller sends reaches
        # the PROGRAM, with its default action: in a PID namespace the program would be pid 1, and pid 1 ignores a signal it
        # has no handler for). The teardown is then PR_SET_PDEATHSIG on that one process (its own children are the caller's)
        self.pidns = pidns
        # netns: a network namespace of the box's own (only `lo`, down): a program that must not reach the host's network, or
        # that opens netdevs by name — create them in `pre` with the HOST's ip (`ip link add exc type dummy`), the namespace
        # being owned by the box's user namespace
        self.netns = netns
        if not pidns and proc is True:
            raise BoxBroken("a fresh /proc needs the box's own PID namespace (pidns=False: proc=False or 'host')")
        # proc: True = a fresh /proc (the box's PID namespace) · False = none (a program takes its no-/proc paths) · "host" = the
        # host's /proc bound (a box that must SEE host processes: luci_replay's stand-in daemons)
        self.proc = proc
        # host nodes bound onto the box's /dev/<name> files: "name" = the host's /dev/name, ("name", HOSTPATH) = that path
        self.host_devs = () if dev_rbind else tuple(d if isinstance(d, tuple) else (d, "/dev/" + d) for d in host_devs)
        self.dev_rbind = dev_rbind  # the host's whole /dev bound (a daemon that opens what it likes there: uhttpd, rpcd)
        self.time_offset = time_offset   # seconds subtracted from CLOCK_MONOTONIC / CLOCK_BOOTTIME (a time namespace):
                                         # /proc/uptime in the box reads host_uptime - time_offset
        self.procs = []
        if copy and not os.path.exists(os.path.join(self.root, "bin")):
            shutil.copytree(self.image, self.root, symlinks=True)
        # only what the mounts need (a caller's own root — a rootfs copy whose /etc, /tmp the tool compares — gets nothing
        # else); a root this box made also gets /tmp, /etc and /var/run
        for d in tuple(self.binds) + ("dev", ".qemu") + (("proc",) if proc else ()) + \
                (("tmp", "etc", "var/run") if self.made else ()):
            os.makedirs(self.p(d), exist_ok=True)
        if not os.path.lexists(self.p(".qemu/mips-binfmt-P")):
            open(self.p(".qemu/mips-binfmt-P"), "w").close()       # the mount point the host's qemu is bound onto
        for d, _ in self.host_devs:
            if not os.path.lexists(self.p("dev/" + d)):
                open(self.p("dev/" + d), "w").close()
        if fixed_urandom and not dev_rbind and "urandom" not in dict(self.host_devs) and \
                not os.path.lexists(self.p("dev/urandom")):
            x, buf = 0x2545F491, bytearray()
            for _ in range(1 << 14):
                x = (x * 1103515245 + 12345) & 0xffffffff
                buf += struct.pack(">I", x)
            with open(self.p("dev/urandom"), "wb") as f:
                f.write(bytes(buf))
        if passwd:
            os.makedirs(self.p("etc"), exist_ok=True)
            for n, t in (("passwd", "root:x:0:0:root:/root:/bin/ash\n"), ("group", "root:x:0:\n")):
                if not os.path.lexists(self.p("etc/" + n)):
                    with open(self.p("etc/" + n), "w") as f:
                        f.write(t)

    # ------------------------------------------------------------------------------------------------- files
    def p(self, rel):
        return os.path.join(self.root, rel.lstrip("/"))

    def write(self, rel, text, mode=None):
        q = self.p(rel)
        os.makedirs(os.path.dirname(q), exist_ok=True)
        with open(q, "wb" if isinstance(text, bytes) else "w") as f:
            f.write(text)
        if mode is not None:
            os.chmod(q, mode)
        return q

    # ------------------------------------------------------------------------------------------------- commands
    def argv(self, cmd, env=None, env_exact=False, pre=None):
        """the host argv that runs `cmd` in the box: a str is a /bin/sh command line; a list/tuple is a program + its arguments
        exec'd directly (no shell in between: a measurement that must count only the program). env_exact: the program's
        environment is exactly `env`, in its order (no PATH / QEMU_CPU / HOME defaults) — e.g. a tool that passes the host's
        environment through, as a bare chroot did. pre: a HOST shell snippet run inside the box's namespaces after the
        mounts and before the chroot ("$r" = the box root) — e.g. a host process the box must see in its /proc"""
        binds = " ".join('%s --rbind -o ro,nosuid,nodev %s "$r/%s" || exit 97;' % (HOST["mount"], _q(os.path.join(self.image, d)), d)
                         for d in self.binds)
        binds += "".join(' %s --bind -o ro,nosuid,nodev %s "$r%s" || exit 97;' % (HOST["mount"], _q(h), g) for h, g in self.extra)
        if self.bare and not isinstance(cmd, (list, tuple)):
            raise BoxBroken("a bare box runs a program + arguments (a list), not a shell line: %r" % cmd[:80])
        items = list((env or {}).items()) if env_exact else sorted((env or {}).items())
        e = " ".join("%s=%s" % (k, _q(v)) for k, v in items)
        base = "" if env_exact else "PATH=%s QEMU_CPU=%s HOME=/ " % (PATH, QEMU_CPU)
        tail = " ".join(_q(x) for x in cmd) if isinstance(cmd, (list, tuple)) else "/bin/sh -c " + _q(cmd)
        M, C = HOST["mount"], HOST["chroot"]
        devs = ('%s --rbind /dev "$r/dev" || exit 97;' % M if self.dev_rbind else
                " ".join('%s --bind %s "$r/dev/%s" || exit 97;' % (M, _q(h), d) for d, h in self.host_devs))
        procm = {True: '%s -t proc proc "$r/proc" || exit 97; ' % M,
                 "host": '%s --rbind /proc "$r/proc" || exit 97; ' % M}.get(self.proc, '')
        run = ('exec %s "$r" %s' % (C, tail)) if self.bare else ('exec %s "$r" /bin/busybox env -i %s%s %s' % (C, base, e, tail))
        # W1267: no guest core files unless the box asks for them (soft and hard: a guest cannot raise it back)
        nocore = "" if self.cores else "ulimit -c 0 || exit 97; "
        script = ('r=$1; %s%s -t binfmt_misc none /proc/sys/fs/binfmt_misc && printf "%%s" "$2" > /proc/sys/fs/binfmt_misc/register'
                  ' || exit 97; %s %s %s --bind %s "$r/.qemu/mips-binfmt-P" || exit 97; %s%s%s'
                  % (nocore, M, binds, devs, M, _q(self.qemu), procm, (pre.rstrip().rstrip(";") + "; ") if pre else "", run))
        # "i": the box's own SysV IPC namespace (W1137, 2026-11-06: without it a guest's msgget / semget / shmget reached the
        # HOST's objects — a third-party daemon left its queue and semaphores there and could list the host's segments)
        flags = "mi" + ("n" if self.netns else "") + ("pf" if self.pidns else "")
        ns = ["-r" + flags] + (["--kill-child"] if self.pidns else [])
        if self.time_offset is None:
            return [HOST["unshare"]] + ns + [HOST["sh"], "-c", script, "sh", self.root, _registration()]
        # a time namespace with a NEGATIVE offset (util-linux's --monotonic refuses one): the user namespace and the offsets
        # by hand, then unshare for the mount + PID namespaces (luci_replay.py's TIMENS helper until W919)
        return [sys.executable, "-c", TIMENS_PY, str(int(self.time_offset)),
                HOST["unshare"]] + ["-" + flags] + ns[1:] + [HOST["sh"], "-c", script, "sh", self.root,
                                                                           _registration()]

    def host_cmd(self, cmd, env=None, env_exact=False, pre=None):
        """(argv, environment) of the HOST process that runs `cmd` in the box — for an instrument that must start that process
        itself (guest_peak.run_peak samples the pid it started: give such a box pidns=False, so that pid is the program's).
        Start it with preexec_fn=pdeathsig, or it loses the box's teardown (W929)"""
        penv = dict(env if env is not None else os.environ) if self.bare else dict(os.environ, QEMU_CPU=QEMU_CPU)
        return self.argv(cmd, None if self.bare else env, env_exact, pre), penv

    def _popen(self, cmd, env, wrap=(), env_exact=False, pre=None, **kw):
        argv, penv = self.host_cmd(cmd, env, env_exact, pre)
        kw.setdefault("start_new_session", True)
        p = subprocess.Popen(list(wrap) + argv, env=penv, preexec_fn=_pdeathsig, **kw)
        with _LOCK:
            _LIVE.add(p)
        return p

    def run(self, cmd, timeout=600, input=None, env=None, text=True, wrap=(), env_exact=False, pre=None, errors=None):
        """one command to its end -> CompletedProcess(returncode, stdout, stderr); a timeout kills the whole box tree and
        returns returncode None (a caller's BROKEN PROBE, never a verdict). wrap: a host program the box runs under (e.g.
        strace -f … — its count includes this box's own set-up: calibrate with a `true` run). errors: the text decoding's
        (e.g. "replace": a program printing binary)"""
        p = self._popen(cmd, env, stdin=subprocess.PIPE if input is not None else subprocess.DEVNULL,
                        stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=text, wrap=wrap, env_exact=env_exact, pre=pre,
                        errors=errors if text else None)
        try:
            so, se = p.communicate(input, timeout=timeout)
            rc = p.returncode
        except subprocess.TimeoutExpired:
            _kill(p, grace=1)
            so, se = p.communicate()
            rc = None
        finally:
            with _LOCK:
                _LIVE.discard(p)
        return subprocess.CompletedProcess(self.argv(cmd, env, env_exact, pre), rc, so, se)

    def spawn(self, cmd, env=None, log=None):
        """a long-running command (a daemon and what it needs, in ONE shell): alive until stop() / close() / this process
        ends. log: a host path for its stdout + stderr (default: discarded)"""
        out = open(log, "ab") if log else subprocess.DEVNULL
        try:
            p = self._popen(cmd, env, stdin=subprocess.DEVNULL, stdout=out, stderr=subprocess.STDOUT)
        finally:
            if log:
                out.close()
        self.procs.append(p)
        return p

    def popen(self, cmd, env=None, env_exact=False, pre=None, **kw):
        """a guarded subprocess.Popen of `cmd` in the box (any stdin / stdout / stderr / pass_fds the caller wants): the caller
        talks to it; stop() / close() / this process's end take its whole tree down"""
        p = self._popen(cmd, env, env_exact=env_exact, pre=pre, **kw)
        self.procs.append(p)
        return p

    def wait_for(self, rel, proc=None, timeout=60):
        """True once box path `rel` exists; False when `proc` ends first or the time runs out"""
        t0 = time.time()
        while not os.path.exists(self.p(rel)):
            if (proc is not None and proc.poll() is not None) or time.time() - t0 > timeout:
                return False
            time.sleep(0.05)
        return True

    def stop(self, p):
        _kill(p)
        with _LOCK:
            _LIVE.discard(p)
        if p in self.procs:
            self.procs.remove(p)

    def close(self):
        for p in list(self.procs):
            self.stop(p)
        if self.made and not self.keep:
            shutil.rmtree(self.made, ignore_errors=True)
            with _LOCK:
                _ROOTS.discard(self.made)

    def __enter__(self):
        return self

    def __exit__(self, *a):
        self.close()


def run_root(root, argv, kill_after=60, env=None, netns=True, host_devs=("null",), input=None, text=True, errors="replace",
             raise_timeout=False):
    """THE short form for a CASE root (a test's own tree: its static or own-libc MIPS programs and files, no image dirs bound):
    argv exec'd directly in a box on `root` itself — bare (env = exactly `env`, default this process's), no PID namespace, no
    /proc mount, its own network namespace (netns=False: the host's), host_devs bound (default the host's /dev/null; () = the
    root's own /dev files) — under `timeout -s KILL kill_after` (a program still running is killed with timeout's whole process
    group, timeout itself included: rc -9, as the
    `timeout -s KILL N unshare … chroot ROOT PROG` each test spawned until W929). raise_timeout: kill_after firing raises
    subprocess.TimeoutExpired instead (as the tests' `subprocess.run(…, timeout=N)` did). -> CompletedProcess"""
    b = ImageBox(root, root=root, binds=(), bare=True, pidns=False, proc=False, netns=netns, host_devs=host_devs, passwd=False,
                 fixed_urandom=False)
    t0 = time.monotonic()
    p = b.run(list(argv), env=env, input=input, text=text, errors=errors, timeout=kill_after + 60,
              wrap=("timeout", "-s", "KILL", str(kill_after)))
    if raise_timeout and (p.returncode is None or (p.returncode == -9 and time.monotonic() - t0 >= kill_after)):
        raise subprocess.TimeoutExpired(list(argv), kill_after, p.stdout, p.stderr)
    return p


def ubusd_answers(path, timeout=1.0):
    """True if the ubusd listening at host path `path` ANSWERS: a connect succeeds and its HELLO (the first message ubusd sends
    every client it accepted, ubusmsg.h type 0) arrives within `timeout`. The socket FILE is not the signal: it exists from
    ubusd's bind(), and a connect between bind() and listen() is refused (sbx_ubus's FakeOmcid met it under load, 2026-10-22); a
    client ubusd's ACL refuses (no passwd entry for its uid) is closed without a HELLO, so it reads False here too. Connects
    through an O_PATH descriptor of the socket's directory: no 108-byte sun_path limit, no process-wide chdir (thread-safe)"""
    try:
        dfd = os.open(os.path.dirname(path) or ".", os.O_PATH)
    except OSError:
        return False
    s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    try:
        s.settimeout(timeout)
        s.connect("/proc/self/fd/%d/%s" % (dfd, os.path.basename(path)))
        hdr = b""
        while len(hdr) < 8:
            b = s.recv(8 - len(hdr))
            if not b:
                return False
            hdr += b
        return hdr[1] == 0                                      # struct ubus_msghdr {version, type, seq, peer}: UBUS_MSG_HELLO
    except OSError:
        return False
    finally:
        s.close()
        os.close(dfd)


def wait_ubusd(path, proc=None, timeout=60):
    """True once the ubusd at host path `path` answers (ubusd_answers); False when `proc` (its process) ends first or the time
    runs out. For a harness that starts ubusd its own way (not in an ImageBox: sbx_ubus.Ubusd, assist_test's bus); a box's ubusd
    is start_ubusd's"""
    t0 = time.monotonic()
    while not ubusd_answers(path):
        if (proc is not None and proc.poll() is not None) or time.monotonic() - t0 > timeout:
            return False
        time.sleep(0.02)
    return True


def start_ubusd(box, sock="var/run/ubus/ubus.sock", timeout=60, log=None, env=None, wrap=()):
    """THE way a test starts ubusd in an ImageBox (TASKS #777 R7, W1286): the box's /sbin/ubusd on box path `sock` (default: the
    image's compiled-in socket, so a client in the box reaches it unconfigured) -> its Popen, once it ANSWERS (wait_ubusd: a
    connect + its HELLO, never the socket file and never a sleep). The program is exec'd directly (no shell); a bare box
    gives it exactly `env`; wrap: a host program it runs under (nice). Stop it with box.stop(d) or let the box's close() take it. BoxBroken if it never
    answers (its log's tail in the message when log= is given)"""
    os.makedirs(box.p(os.path.dirname(sock)), exist_ok=True)
    if os.path.lexists(box.p(sock)):
        os.unlink(box.p(sock))
    argv = ["/sbin/ubusd", "-s", "/" + sock]
    out = open(log, "ab") if log else subprocess.DEVNULL
    try:
        d = box.popen(argv, env=env, wrap=wrap, stdin=subprocess.DEVNULL, stdout=out, stderr=subprocess.STDOUT)
    finally:
        if log:
            out.close()
    if not wait_ubusd(box.p(sock), proc=d, timeout=timeout):
        rc = d.poll()
        box.stop(d)
        tail = open(log, errors="replace").read()[-600:] if log and os.path.exists(log) else ""
        raise BoxBroken("the image's ubusd did not answer on /%s within %d s (exit %s)%s" % (sock, timeout, rc,
                                                                                         (": " + tail) if tail else ""))
    return d


# ------------------------------------------------------------------------------------------------------------- selftest
def _selftest(image):
    fails = []
    ok = lambda c, what: None if c else fails.append(what)
    with ImageBox(image) as b:
        r = b.run("echo hi; uname -m; ls /lib/ld-musl-mips-sf.so.1 >/dev/null && echo musl; exit 3")
        ok(r.returncode == 3 and r.stdout.split() == ["hi", "mips", "musl"], "a MIPS command runs, its rc and stdout come back "
                                                                              "(%r rc %r)" % (r.stdout, r.returncode))
        r = b.run("cat", input="from stdin\n")
        ok(r.stdout == "from stdin\n", "stdin reaches the command")
        # W1267: a crashing guest leaves no core file (the crash still shows in its status); cores=True keeps it where the
        # host's own limit allows one
        crash = "mkdir -p /tmp/crash && cd /tmp/crash && sh -c 'kill -SEGV $$'; echo rc=$?"
        r = b.run(crash)
        left = os.listdir(b.p("tmp/crash")) if os.path.isdir(b.p("tmp/crash")) else None
        ok("rc=139" in r.stdout and left == [], "a crashing guest: status 139, no core file by default (%r, left %r)"
           % (r.stdout.strip(), left))
    if resource.getrlimit(resource.RLIMIT_CORE)[0] != 0:
        with ImageBox(image, cores=True) as b:
            r = b.run(crash)
            left = os.listdir(b.p("tmp/crash")) if os.path.isdir(b.p("tmp/crash")) else []
            ok("rc=139" in r.stdout and any(f.endswith(".core") for f in left),
               "cores=True: the crashing guest's core is written (%r, %r)" % (r.stdout.strip(), left))
    else:
        print("image_box selftest: the host's core limit is 0 — cores=True not exercised (nothing it could keep)")
    with ImageBox(image) as b:
        r = b.run("echo $QEMU_CPU $HOME $X", env={"X": "it's"})
        ok(r.stdout.split() == ["34Kf", "/", "it's"], "the environment is env -i + QEMU_CPU/HOME/PATH + env= (%r)" % r.stdout)
        # W1137: the box has its own SysV IPC namespace — a message queue the HOST holds is not visible in it (the queue is made
        # and removed under one try, so a failure in between cannot leave it on the host)
        qid = None
        try:
            mk = subprocess.run(["ipcmk", "-Q"], capture_output=True, text=True) if shutil.which("ipcmk") else None
            m = re.search(r"(\d+)\s*$", mk.stdout.strip()) if mk and mk.returncode == 0 else None
            qid = m.group(1) if m else None
            if qid is None:
                ok(False, "BROKEN PROBE: could not make a host message queue (ipcmk -Q) to test the IPC namespace")
            else:
                r = b.run("cat /proc/sysvipc/msg")
                seen = [l.split()[1] for l in r.stdout.splitlines()[1:] if len(l.split()) > 1]
                ok(r.returncode == 0 and qid not in seen, "the box has its own SysV IPC namespace (host queue %s not visible: %r)"
                   % (qid, seen[:5]))
        finally:
            if qid is not None:
                subprocess.run(["ipcrm", "-q", qid], capture_output=True)
        r = b.run("env -i /bin/busybox sh -c 'echo cleared-env ok'")
        ok(r.stdout.strip() == "cleared-env ok", "a MIPS exec with a CLEARED environment runs (the private binfmt pins 34Kf: "
                                                 "%r rc %r)" % (r.stdout, r.returncode))
        r = b.run(["/bin/busybox", "env"], env={"A": "1", "Q": "x y"}, env_exact=True)
        ok(r.stdout.split("\n")[:2] == ["A=1", "Q=x y"] and "PATH=" not in r.stdout,
           "a list runs the program directly, env_exact gives it exactly env= in order (%r)" % r.stdout[:80])
        with ImageBox(image, proc="host") as hb:
            r = hb.run("test -d /proc/%d && echo sees-host" % os.getpid())
            ok(r.stdout.strip() == "sees-host", "proc='host': the host's processes are visible (%r)" % r.stdout)
        with ImageBox(image, bare=True, pidns=False, proc=False) as bb:
            r = bb.run(["/bin/busybox", "echo", "bare"], env={"PATH": "/usr/bin:/bin", "QEMU_CPU": "34Kf", "Z": "1"})
            ok(r.stdout.strip() == "bare", "bare: the program runs with no shell in the box (%r)" % r.stdout)
            q = bb.popen(["/bin/busybox", "sleep", "30"], env={"PATH": "/usr/bin:/bin", "QEMU_CPU": "34Kf"})
            time.sleep(1.5)
            q.send_signal(signal.SIGTERM)
            try:
                rc = q.wait(10)
            except subprocess.TimeoutExpired:
                rc = "still running"
            ok(rc == -signal.SIGTERM, "pidns=False: a SIGTERM to the started pid ends the program by its default action (%r)" % rc)
        r = b.run("touch /usr/x 2>/dev/null && echo WROTE || echo ro")
        ok(r.stdout.strip() == "ro", "the image's bound dirs are read-only")
        r = b.run("ps | grep -c '[s]leep 77'; echo $$")
        ok(r.stdout.split()[-1] == "1", "the box shell is pid 1 of its own PID namespace (%r)" % r.stdout)
        r = b.run("sleep 30", timeout=1)
        ok(r.returncode is None, "a timeout returns rc None")
        d = b.spawn("sleep 300 & echo $! > /tmp/child; wait")
        ok(b.wait_for("tmp/child", proc=d, timeout=30), "a spawned command runs")
        b.stop(d)
        ok(d.poll() is not None, "stop() ends a spawned command")
        with ImageBox(image, time_offset=int(float(open("/proc/uptime").read().split()[0])) - 1000, proc=True) as tb:
            r = tb.run("cut -d. -f1 /proc/uptime")
            ok(r.stdout.strip().isdigit() and 995 <= int(r.stdout.strip()) <= 1100,
               "time_offset: /proc/uptime in the box continues from the offset (%r)" % r.stdout)
        with ImageBox(image, netns=True) as nb:
            r = nb.run("cat /proc/net/dev", pre="ip link add exc type dummy && ip link set exc up")
            names = sorted(l.split(":")[0].strip() for l in r.stdout.splitlines() if ":" in l)
            ok(names == ["exc", "lo"], "netns: the box sees only lo + the dummy its pre made (%r rc %r %s)" % (names, r.returncode,
                                                                                                       r.stderr[-200:]))
        with ImageBox(image, dev_rbind=True) as db:
            r = db.run("head -c 4 /dev/zero | wc -c")
            ok(r.stdout.strip() == "4", "dev_rbind: the host's /dev is the box's (%r)" % r.stdout)
        # run_root: a CASE root of the caller's (busybox alone, no image dirs): rc / stdout / binary output decoded with
        # "replace", the host's /dev/null written, and `timeout -s KILL` ending a program that runs on
        cr = tempfile.mkdtemp(prefix="image_box.case.")
        try:
            os.makedirs(os.path.join(cr, "bin"))
            shutil.copy2(os.path.join(image, "bin/busybox"), os.path.join(cr, "bin/busybox"))
            r = run_root(cr, ["/bin/busybox", "sh", "-c", "printf 'x\\377y'; echo z > /dev/null; exit 5"], env={"PATH": "/bin"})
            ok(r.returncode == 5 and r.stdout.startswith("x\ufffdy"), "run_root: rc and a binary stdout decoded with "
                                                                     "'replace' (%r rc %r %s)" % (r.stdout, r.returncode,
                                                                                                  r.stderr[-200:]))
            r = run_root(cr, ["/bin/busybox", "sleep", "30"], kill_after=1, env={"PATH": "/bin"})
            ok(r.returncode == -9, "run_root: kill_after ends a running program — rc -9: timeout SIGKILLs its process "
                                   "group, itself included (%r)" % r.returncode)
            try:
                run_root(cr, ["/bin/busybox", "sleep", "30"], kill_after=1, env={"PATH": "/bin"}, raise_timeout=True)
                ok(False, "run_root: raise_timeout raises TimeoutExpired when kill_after fires")
            except subprocess.TimeoutExpired:
                pass
        finally:
            shutil.rmtree(cr, ignore_errors=True)
        # W1286: readiness is an ANSWER — a socket bound but not listening (ubusd between bind() and listen()), one that
        # accepts and never says HELLO, and no socket at all read "not ready"; the image's ubusd reads ready
        os.makedirs(b.p("tmp/rd"), exist_ok=True)
        bound, silent = socket.socket(socket.AF_UNIX), socket.socket(socket.AF_UNIX)
        rdfd = os.open(b.p("tmp/rd"), os.O_PATH)                      # (sun_path is 108 bytes: bind through the directory's fd)
        try:
            bound.bind("/proc/self/fd/%d/bound.sock" % rdfd)
            silent.bind("/proc/self/fd/%d/silent.sock" % rdfd)
            silent.listen(1)
            ok(not ubusd_answers(b.p("tmp/rd/bound.sock")) and not ubusd_answers(b.p("tmp/rd/silent.sock"), timeout=0.3) and
               not ubusd_answers(b.p("tmp/rd/none.sock")), "ubusd_answers: a bound / silent / missing socket is not ready")
            t0 = time.monotonic()
            ok(not wait_ubusd(b.p("tmp/rd/silent.sock"), timeout=1) and time.monotonic() - t0 < 5,
               "wait_ubusd: a silent socket times out (False), bounded")
        finally:
            bound.close()
            silent.close()
            os.close(rdfd)
        u = start_ubusd(b)
        ok(ubusd_answers(b.p("var/run/ubus/ubus.sock")), "start_ubusd returned with ubusd answering (its HELLO read)")
        r = b.run("ubus list >/dev/null 2>&1; echo rc=$?")
        ok(r.stdout.strip() == "rc=0", "the image's ubusd answers a client in another command of the same box (%r)" % r.stdout)
        b.stop(u)
        root = b.made
    ok(not os.path.exists(root), "close() removed the box root it made")
    # the guarantee: a tool killed by SIGKILL leaves no box process behind
    mark = "sleep %d" % (600 + os.getpid() % 3000)          # a unique command line to find the box's process by
    code = ("import sys, time; sys.path.insert(0, %r); import image_box as ib; b = ib.ImageBox(%r); "
            "b.spawn(%r); print(b.root, flush=True); time.sleep(600)" % (os.path.dirname(os.path.abspath(__file__)), image, mark))
    t = subprocess.Popen([sys.executable, "-c", code], stdout=subprocess.PIPE, text=True)
    broot = t.stdout.readline().strip()
    pg = lambda: subprocess.run(["pgrep", "-f", mark], capture_output=True, text=True).stdout.split()
    before = []
    for _ in range(100):
        before = pg()
        if before:
            break
        time.sleep(0.1)
    t.kill()
    t.wait()
    gone = False
    for _ in range(50):
        if not pg():
            gone = True
            break
        time.sleep(0.1)
    ok(before and gone, "a tool killed by SIGKILL leaves no box process (before: %d, after: %s)" % (len(before), "none" if gone
                                                                                                    else "STILL RUNNING"))
    shutil.rmtree(os.path.dirname(broot), ignore_errors=True)
    # W1248: qemu= binds THAT qemu — a copy of the host's (its own inode) runs the box's MIPS programs, the default box does not
    qd = tempfile.mkdtemp(prefix="image_box_qemu.")
    try:
        qc = os.path.join(qd, "qemu-mips-static")
        shutil.copy2(QEMU, qc)
        qst = os.stat(qc)

        def runs_on_copy(box):
            d = box.spawn("exec sleep 30")
            seen = False
            for _ in range(50):
                for pid in filter(str.isdigit, os.listdir("/proc")):
                    try:
                        st = os.stat("/proc/%s/exe" % pid)
                    except OSError:
                        continue
                    if (st.st_dev, st.st_ino) == (qst.st_dev, qst.st_ino):
                        seen = True
                if seen:
                    break
                time.sleep(0.1)
            box.stop(d)
            return seen
        with ImageBox(image, qemu=qc) as b:
            ok(runs_on_copy(b), "qemu=PATH: the box's MIPS program runs on that qemu (no process of the copy %s seen)" % qc)
        with ImageBox(image) as b:
            ok(not runs_on_copy(b), "the default box runs a MIPS program on the copy given to ANOTHER box (the probe sees a "
                                    "process it should not)")
        try:
            ImageBox(image, qemu=os.path.join(qd, "absent"))
            ok(False, "qemu= naming no executable is not refused")
        except BoxBroken:
            pass
    finally:
        shutil.rmtree(qd, ignore_errors=True)
    for f in fails:
        print("image_box selftest FAIL: " + f)
    if not fails:
        print("image_box selftest OK (a MIPS command, rc/stdout/stdin/env, a cleared environment still on 34Kf, a list run "
              "directly with an exact environment, read-only image binds, its own PID namespace, the host's /proc, a time "
              "namespace, a network namespace with a dummy link, the host's /dev, a bare tree, a SIGTERM without a PID namespace, a timeout, spawn/stop, run_root on a case root, the image's "
              "ubusd reachable from a second command, the root removed, NO box process left when the tool is SIGKILLed, and "
              "qemu= running the box on the qemu it names)")
    return 1 if fails else 0


if __name__ == "__main__":
    a = sys.argv[1:]
    if a[:1] in (["-h"], ["--help"]):
        print(__doc__); sys.exit(0)
    if a[:1] != ["--selftest"] or len(a) > 2:
        print("usage: image_box.py --selftest [IMAGE_ROOT]", file=sys.stderr); sys.exit(3)
    img = a[1] if len(a) == 2 else os.path.join(os.path.dirname(os.path.abspath(__file__)), "../../openwrt-build/openwrt/"
                                                  "build_dir/target-mips_24kc_musl/root-lantiq")
    try:
        sys.exit(_selftest(img))
    except BoxBroken as e:
        print("image_box: BROKEN PROBE: %s" % e); sys.exit(2)
