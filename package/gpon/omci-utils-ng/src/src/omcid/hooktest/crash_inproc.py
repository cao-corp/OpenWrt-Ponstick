#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""crash_inproc.py — W756's crash fail-fast IN-PROCESS in OUR omcid (TASKS #608, OMIO-FAILFAST). TEST ONLY.

    crash_inproc.py --work <abs dir> --fake <omcid_crash_fake> --omcid <build/mips/omcid> --readelf <cross readelf>
                    [--only segv,fpe,abrt,respawn,restart,gasp,omcid_kill,omcid_respawn,omcid_clean]

OUR omcid is a musl program (dynamic since 2026-10-14: its loader + libraries put in each chroot by tools/omcid_runtime.py)
that carries the crash code (src/omcid/omcid_sys_crash.c; lib_hook's omio_crash.c until TASKS #632 step 3), installed by
omio_init() at the top of main. (crash.py, the test of lib_hook.so inside a uClibc program, went with its library; its line
grammar and evidence helpers are this file's since W906.) Here, a chroot per scenario (<work>/<scenario>/root: /var/run/omci-ng, /dev/onu0 a regular file, the host's
/proc bound in so that qemu's /proc/self/maps has paths), run as `unshare -r -n -m` + chroot through binfmt qemu (QEMU_CPU,
default 34Kf). Every assertion named; rc 0 all pass, 1 a failure, 2 broken probe. The crash code's lines start `omcid: `
(`lib_hook: ` until W906): the handler's `omcid: fatal signal …` and the respawn's `omcid: the previous omcid died by a fatal
signal; …` — "no crash line" below means neither.
  THE FAKE (omcid_crash_fake: the daemon's own hook objects, omio_init() first in main, --wrap=ioctl = the driver: its CLI,
  and since TASKS #688 the typed requests of the leave, logged "CLI ioctl <name>"; O5 while /fake_o5 exists, ONU-ID 0x2a):
  segv     a store to 0x14 in fault_here: dies BY SIGSEGV within BOUND_S; ONE `omcid: fatal signal 11 (SIGSEGV) code 1 addr
           0x00000014` line, pc inside fault_here and ra inside crash_caller (name + file offset through /proc/self/maps,
           checked against the binary's symbol table), sp, tid = pid, and nothing between the pid and "; dying by the signal";
           the marker holds `mono_s=` + the same line, mono_s = CLOCK_MONOTONIC seconds now
  fpe      an overflowing `add`: dies by SIGFPE, code 2 (FPE_INTOVF), the pc inside overflow_here
  abrt     musl's abort(): dies by SIGABRT, the line names the sender (si_code <= 0: "from pid")
  respawn  after a crash the next start cycles the PON line (onuleg; the leave: ploam_state_get, line_enable_set 0 and its
           read-back; onules 1, onuleg) BEFORE main's first line and
           keeps the marker as .last, the line off for >= 200 ms (config_onu's gap); the next start does nothing (no status
           document: the boot's first omcid); config_onu's restart marker is no exception in-process (TASKS #620: config_onu
           restarts no omcid); a disabled line is left alone
  restart  (TASKS #620, R6) a start with omcid's status document present and no crash marker cycles the line the same way,
           with NO crash line (the plain restart's line is omcid's own syslog line) and start = CYCLED; a disabled line is
           left alone (NOT_ENABLED); without the document nothing is done (FIRST)
  gasp     (TASKS #688, W1107) the cycle is a re-registration and NEVER sends a Dying_Gasp, in O5 with an ONU-ID, whatever
           the previous omcid's document says (persona.json's row dying_gasp on — the FGW6, no persona —, off — ma5671a_own
           —, or a document that is not omcid's): no PLOAM request at all, the line off and read back, dg 0 ("off")
  THE REAL DAEMON (build/mips/omcid, unmodified):
  omcid_kill     `omcid -l <fifo>` blocks in its log open (after the options); SIGSEGV sent to it: it dies BY SIGSEGV with ONE
                 line naming the sender ("from pid <this runner>"), and the marker holds it with mono_s = now — the handler
                 is installed
  omcid_respawn  with a crash marker present, `omcid -h` (which returns right after the options): NO crash line and the
                 marker left in place — the start cycle runs AFTER the options (TASKS #620); then `omcid -l /nodir/log`
                 (past the options and the status document, it exits at the log open): the respawn ran (one crash line;
                 /dev/onu0 is a regular file, so "the PON line's state cannot be read: left alone"), the marker is consumed
                 (.last) and omcid.json says start kind "respawn"; the same again: no crash line (consumed once), and the
                 document says "restart" (it existed: not the boot's first omcid), line_cycled false
  omcid_clean    no marker: `omcid -h` prints its usage, rc 0, no crash line, nothing written under /var/run/omci-ng
LIMITS: qemu-user is not the kernel: the signal frame, si_code and /proc/self/maps are qemu's emulation of the MIPS o32 ABI
(matching the uapi layout W756 §3 measured); qemu 8.2 turns GCC's divide-by-zero traps (`teq`, `break 7`) into SIGTRAP where
Linux sends SIGFPE, so SIGFPE comes from an overflowing `add`; the real daemon's driver CLI is not exercised (no device in the
chroot): the fake's respawn is the line-cycle proof; procd's respawn and a core dump are not exercised.
"""
import argparse, os, re, shutil, signal, stat, subprocess, sys, time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "..", "tools"))
import omcid_runtime  # noqa: E402  (tools/omcid_runtime.py: a dynamic program's loader + libraries into a chroot)

CHROOT = shutil.which("chroot") or shutil.which("chroot", path="/usr/sbin:/sbin")
QCPU = os.environ.get("QEMU_CPU", "34Kf")
BOUND_S = 10.0          # a fatal signal ends the process in milliseconds; qemu's start-up is the rest
HARD_S = 25.0           # past this the run is killed
FAILS, PASSES = [], []
# the crash code's two line kinds (omcid_sys_crash.c): the handler's, and the respawn's (say())
FATAL = "omcid: fatal signal "
RESPAWN = "omcid: the previous omcid died by a fatal signal"
LINE_RE = re.compile(r"^omcid: fatal signal (\d+) \((\w+)\) code (-?\d+) (?:addr (0x[0-9a-f]{8})|from pid (\d+)) "
                     r"pc (0x[0-9a-f]{8}) \(([^)]*)\) ra (0x[0-9a-f]{8}) \(([^)]*)\) sp (0x[0-9a-f]{8}) tid (\d+) pid (\d+)"
                     r"; dying by the signal$")


def check(name, cond, detail=""):
    (PASSES if cond else FAILS).append(name)
    print("%s %s%s" % ("ok  " if cond else "FAIL", name, (" -- " + str(detail)) if (detail and not cond) else ""))
    return cond


def broken(msg):
    print("crash_inproc: BROKEN PROBE: " + msg)
    sys.exit(2)


def symbols(a, path):
    """{name: (file offset, size)} of the FUNC symbols, through the LOAD headers"""
    loads = []
    for l in subprocess.run([a.readelf, "-lW", path], capture_output=True, text=True, check=True).stdout.splitlines():
        f = l.split()
        if f and f[0] == "LOAD":
            loads.append((int(f[2], 16), int(f[1], 16), int(f[4], 16)))       # vaddr, offset, filesz
    out = {}
    for l in subprocess.run([a.readelf, "-sW", path], capture_output=True, text=True, check=True).stdout.splitlines():
        f = l.split()
        if len(f) >= 8 and f[3] == "FUNC" and f[6] != "UND":
            v = int(f[1], 16) & ~1
            for va, off, sz in loads:
                if va <= v < va + sz:
                    out[f[7]] = (v - va + off, int(f[2]))
    if "fault_here" not in out or "crash_caller" not in out or "overflow_here" not in out:
        broken("crash_fake has no fault_here / crash_caller / overflow_here symbol")
    return out


def where(s):
    m = re.match(r"^(.+)\+0x([0-9a-f]+)$", s)
    return (m.group(1), int(m.group(2), 16)) if m else (s, None)


def crash_lines(err):
    """every line of the crash code on stderr: the handler's and the respawn's"""
    return [l for l in err.splitlines() if l.startswith(FATAL) or l.startswith(RESPAWN)]


def dies_by(scen, rc, secs, sig, err, out):
    check(scen + ".died_by_the_signal", rc == -sig, "rc %s after %.1f s (stdout %r, stderr %r)" % (rc, secs, out[-300:], err[-300:]))
    check(scen + ".within_bound", rc is not None and secs < BOUND_S, "%.1f s" % secs)
    check(scen + ".program_handler_not_run", "fake: PARKED" not in out)


def one_line(scen, err, sig, name):
    ls = [l for l in err.splitlines() if l.startswith(FATAL)]
    if not check(scen + ".one_line", len(ls) == 1, "%d lines: %r" % (len(ls), err[-500:])):
        return None
    m = LINE_RE.match(ls[0])
    if not check(scen + ".line_shape", m is not None, ls[0]):
        return None
    check(scen + ".names_the_signal", m.group(1) == str(sig) and m.group(2) == name, ls[0])
    return m


def cli_lines(out):
    return [l[4:] for l in out.splitlines() if l.startswith("CLI ")]


# TASKS #688 (W1092): the start cycle's off half is omng_line_leave (src/common/omng_line.h) — typed requests on the same handle,
# which the fake logs as "CLI ioctl …". A re-registration sends no Dying_Gasp (W1107): no PLOAM request, the line off at once.
OFF = "ioctl line_enable_set 0"
LEAVE = [OFF, "ioctl line_enable_get"]
CYCLE = ["onuleg "] + LEAVE + ["onules 1", "onuleg "]
GASP = "ioctl gtc_ploam_send 2a030000000000000000000003"   # {ONU-ID 0x2a, 3 Dying_Gasp, ten 0 bytes, repeat 3}


class Tree:
    def __init__(self, a, name, binary, dst):
        w = os.path.realpath(a.work)
        if not w.startswith("/") or w.count("/") < 3 or ".." in a.work:
            broken("--work must be an absolute path with >= 3 components")
        self.W = os.path.join(w, name)
        self.R = os.path.join(self.W, "root")
        if os.path.lexists(self.W):
            if os.path.islink(self.W) or not os.path.realpath(self.W).startswith(w + "/") or \
                    os.path.ismount(os.path.join(self.R, "proc")):
                broken("refusing to remove %s" % self.W)
            shutil.rmtree(self.W)
        for d in ("var/run/omci-ng", "tmp", "dev", "usr/sbin"):
            os.makedirs(os.path.join(self.R, d))
        if not os.path.isfile(binary):
            broken("missing %s" % binary)
        shutil.copyfile(binary, self.p(dst))
        os.chmod(self.p(dst), 0o755)
        # the REAL daemon is a DYNAMIC musl program since the libuci / libubus step (2026-10-14): musl's loader and the
        # libraries it NEEDs, from the toolchain the cross readelf lives in and its sibling target staging dir (the fake stays
        # static: nothing to install for it)
        tc = os.path.dirname(os.path.dirname(os.path.abspath(a.readelf)))
        st = os.environ.get("TARGET_STAGING") or os.path.join(os.path.dirname(tc), "target-mips_24kc_musl")
        try:
            omcid_runtime.install(self.R, binary, tc, st)
        except (OSError, omcid_runtime.NotElf) as e:
            broken("the runtime libraries of %s: %s" % (binary, e))
        open(self.p("dev/onu0"), "w").close()
        os.makedirs(self.p("proc"))
        r = subprocess.run(["mount", "--rbind", "/proc", self.p("proc")], capture_output=True, text=True)
        if r.returncode:
            broken("cannot bind /proc into the chroot: %s" % r.stderr.strip())

    def close(self):
        subprocess.run(["umount", "-l", self.p("proc")], capture_output=True)
        if os.path.ismount(self.p("proc")):
            broken("/proc is still mounted in %s" % self.R)

    def p(self, rel):
        return os.path.join(self.R, rel.lstrip("/"))

    def run(self, *argv):
        t0 = time.time()
        pr = subprocess.Popen([CHROOT, self.R] + list(argv), env={"PATH": "/usr/bin:/bin", "QEMU_CPU": QCPU},
                              stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        try:
            out, err = pr.communicate(timeout=HARD_S)
            rc = pr.returncode
        except subprocess.TimeoutExpired:
            pr.kill()
            out, err = pr.communicate()
            rc = None
        return rc, time.time() - t0, out.decode(errors="replace"), err.decode(errors="replace")


def mono_ok(scen, mk):
    """the marker's mono_s is CLOCK_MONOTONIC seconds now (qemu-user reads the host's clock): a struct mismatch on the raw
    syscall reads the nanoseconds instead (TASKS #608)"""
    m = re.match(r"^mono_s=(\d+)\n", mk)
    now = time.clock_gettime(time.CLOCK_MONOTONIC)
    return check(scen + ".marker_mono_s_is_now", m is not None and abs(int(m.group(1)) - now) <= 60,
                 "mono_s %s, CLOCK_MONOTONIC %.0f" % (m and m.group(1), now))


def cli_times(out):
    """[(command, ms)] from the fake driver's CLI / CLIT lines"""
    res, last = [], None
    for l in out.splitlines():
        if l.startswith("CLI "):
            last = l[4:]
        elif l.startswith("CLIT ") and last is not None:
            res.append((last, int(l[5:])))
            last = None
    return res


def marker(t):
    try:
        return open(t.p("/var/run/omci-ng/omcid_crash")).read()
    except OSError as e:
        return "<none: %s>" % e


def in_fn(scen, m_where, syms, fn):
    n, off = where(m_where)
    fo, fs = syms[fn]
    return check("%s.pc_in_%s" % (scen, fn) if fn != "crash_caller" else scen + ".ra_in_crash_caller",
                 n == "crash" and off is not None and fo <= off < fo + fs,
                 "%s (%s at file offset 0x%x, %d bytes)" % (m_where, fn, fo, fs))


# ------------------------------------------------------------------------------------------------ the fake
def scen_segv(a, syms):
    t = Tree(a, "segv", a.fake, "crash")
    try:
        rc, secs, out, err = t.run("/crash", "segv")
        dies_by("segv", rc, secs, 11, err, out)
        check("segv.no_survival", "fake: survived" not in out and "end of main" not in out)
        m = one_line("segv", err, 11, "SIGSEGV")
        if not m:
            return
        check("segv.code_segv_maperr", m.group(3) == "1", m.group(0))
        check("segv.fault_address", m.group(4) == "0x00000014", m.group(0))
        in_fn("segv", m.group(7), syms, "fault_here")
        pc = int(m.group(6), 16)
        n, off = where(m.group(7))
        check("segv.pc_offset_consistent", off is not None and (pc & 0xfff) == (off & 0xfff), m.group(0))
        in_fn("segv", m.group(9), syms, "crash_caller")
        check("segv.sp_nonzero", int(m.group(10), 16) != 0, m.group(0))
        check("segv.tid_is_pid", m.group(11) == m.group(12), m.group(0))
        mk = marker(t)
        check("segv.marker", re.match(r"^mono_s=\d+\n", mk) is not None and mk.split("\n", 1)[1].rstrip("\n") == m.group(0),
              mk[:300])
        mono_ok("segv", mk)
    finally:
        t.close()


def scen_fpe(a, syms):
    t = Tree(a, "fpe", a.fake, "crash")
    try:
        rc, secs, out, err = t.run("/crash", "fpe")
        dies_by("fpe", rc, secs, 8, err, out)
        m = one_line("fpe", err, 8, "SIGFPE")
        if m:
            check("fpe.code_fpe_intovf", m.group(3) == "2", m.group(0))
            in_fn("fpe", m.group(7), syms, "overflow_here")
    finally:
        t.close()


def scen_abrt(a, syms):
    t = Tree(a, "abrt", a.fake, "crash")
    try:
        rc, secs, out, err = t.run("/crash", "abrt")
        dies_by("abrt", rc, secs, 6, err, out)
        m = one_line("abrt", err, 6, "SIGABRT")
        if m:
            check("abrt.sent_by_the_process", m.group(5) is not None and int(m.group(3)) <= 0, m.group(0))
    finally:
        t.close()


def scen_respawn(a, syms):
    t = Tree(a, "respawn", a.fake, "crash")
    try:
        rc, secs, out, err = t.run("/crash", "segv")                  # a real crash writes the marker
        if not os.path.isfile(t.p("/var/run/omci-ng/omcid_crash")):
            check("respawn.marker_written", False, err[-300:])
            return
        rc, secs, out, err = t.run("/crash", "idle")
        check("respawn.started", rc == 0 and "fake: idle start 1 crashed 1" in out, "rc %s %r" % (rc, (out + err)[-300:]))
        check("respawn.line_cycled", cli_lines(out) == CYCLE, cli_lines(out))
        check("respawn.cycle_before_main", out.find("CLI onules 1") < out.find("fake: idle") if "CLI onules 1" in out else False,
              out[-300:])
        check("respawn.logged", "the PON line was switched off and on before this omcid starts" in err, err[-300:])
        ct = dict(cli_times(out))
        check("respawn.line_off_200ms", OFF in ct and "onules 1" in ct and ct["onules 1"] - ct[OFF] >= 190,
              "config_onu's gap between the line off and onules 1 (OMIO_REREG_GAP_MS): %s" % cli_times(out))
        check("respawn.marker_kept_as_last", not os.path.exists(t.p("/var/run/omci-ng/omcid_crash")) and
              os.path.isfile(t.p("/var/run/omci-ng/omcid_crash.last")))
        rc, secs, out, err = t.run("/crash", "idle")
        check("respawn.consumed_once", rc == 0 and cli_lines(out) == [] and not crash_lines(err) and
              "fake: idle start 0 crashed 0" in out, (cli_lines(out), out[-100:], err[-200:]))
        # TASKS #620: config_onu restarts no omcid any more, so its restart marker is no exception in-process (the .so keeps it)
        with open(t.p("/var/run/omci-ng/omcid_restart"), "w") as f:
            f.write("mono_s=1000\n")
        with open(t.p("/var/run/omci-ng/omcid_crash"), "w") as f:
            f.write("mono_s=1005\nomcid: fatal signal 11 (SIGSEGV) …\n")
        rc, secs, out, err = t.run("/crash", "idle")
        check("respawn.config_onu_restart_marker_no_exception", rc == 0 and
              cli_lines(out) == CYCLE and "during a config_onu restart" not in err,
              (cli_lines(out), err[-300:]))
        with open(t.p("/var/run/omci-ng/omcid_crash"), "w") as f:
            f.write("mono_s=4000\nomcid: fatal signal 11 (SIGSEGV) …\n")
        rc, secs, out, err = t.run("/crash", "idle")
        check("respawn.old_restart_marker_ignored", cli_lines(out) == CYCLE,
              cli_lines(out))
        open(t.p("/fake_line_off"), "w").close()
        with open(t.p("/var/run/omci-ng/omcid_crash"), "w") as f:
            f.write("mono_s=9000\nomcid: fatal signal 11 (SIGSEGV) …\n")
        rc, secs, out, err = t.run("/crash", "idle")
        check("respawn.disabled_line_left_alone", cli_lines(out) == ["onuleg "] and "not enabled: left alone" in err,
              (cli_lines(out), err[-300:]))
    finally:
        t.close()


def scen_restart(a, syms):
    """TASKS #620 (R6): a start after an exit (no crash) cycles the line when omcid's status document exists"""
    t = Tree(a, "restart", a.fake, "crash")
    try:
        rc, secs, out, err = t.run("/crash", "idle")
        check("restart.first_start_left_alone", rc == 0 and cli_lines(out) == [] and "fake: idle start 0 crashed 0" in out
              and not crash_lines(err), (cli_lines(out), out[-100:], err[-200:]))
        with open(t.p("/var/run/omci-ng/omcid.json"), "w") as f:
            f.write("{}\n")
        rc, secs, out, err = t.run("/crash", "idle")
        check("restart.line_cycled", rc == 0 and cli_lines(out) == CYCLE and
              "fake: idle start 1 crashed 0" in out, (cli_lines(out), out[-200:]))
        check("restart.cycle_before_main", "CLI onules 1" in out and out.find("CLI onules 1") < out.find("fake: idle"), out[-300:])
        check("restart.no_crash_line", not crash_lines(err), err[-300:])
        ct = dict(cli_times(out))
        check("restart.line_off_200ms", OFF in ct and "onules 1" in ct and ct["onules 1"] - ct[OFF] >= 190,
              cli_times(out))
        check("restart.nothing_written", sorted(os.listdir(t.p("/var/run/omci-ng"))) == ["omcid.json"],
              os.listdir(t.p("/var/run/omci-ng")))
        open(t.p("/fake_line_off"), "w").close()
        rc, secs, out, err = t.run("/crash", "idle")
        check("restart.disabled_line_left_alone", rc == 0 and cli_lines(out) == ["onuleg "] and
              "fake: idle start 2 crashed 0" in out, (cli_lines(out), out[-200:]))
    finally:
        t.close()



def scen_gasp(a, syms):
    """TASKS #688 (W1107): the start cycle is a re-registration (the line back within a second) and never announces itself —
    in O5 with an ONU-ID, whatever the previous omcid's status document says (the row dying_gasp on / off / no document of
    omcid's — W1334 part R1: the row of persona.cells[] is the decision's one carrier): no
    PLOAM request, the line off and read back, dg 0 ("off"). The fake answers every PLOAM request, so a cycle that sent one
    shows it"""
    t = Tree(a, "gasp", a.fake, "crash")
    doc = t.p("/var/run/omci-ng/persona.json")       # W1408: the decision's document (persona.json); omcid.json present =
    try:                                             # this start is not the boot's first (the cycle runs)
        open(t.p("/fake_o5"), "w").close()

        def start(text):
            with open(t.p("/var/run/omci-ng/omcid.json"), "w") as f:
                f.write('{"schema":"omci-ng/1","tool":"omcid","version":"x","pid":7,"omcid":{}}\n')
            with open(doc, "w") as f:
                f.write(text)
            return t.run("/crash", "idle")
        quiet = ["onuleg ", OFF, "ioctl line_enable_get", "onules 1", "onuleg "]
        def pdoc(name, dg):
            return ('{"schema":"omci-ng/1","tool":"omcid","version":"x","pid":7,"persona":{"name":"%s","cells":['
                    '{"id":"unsupported","in_force":{"class":"diagnostic","value":"success","hex":null,"from":"model"}},'
                    '{"id":"dying_gasp","in_force":{"class":"diagnostic","value":"%s","hex":null,"from":"model"}}]}}\n'
                    % (name, dg))
        rc, secs, out, err = start(pdoc("fgw6", "on"))
        check("gasp.restart_never_announces", rc == 0 and cli_lines(out) == quiet and "fake: idle start 1 crashed 0 dg 0" in out
              and GASP not in cli_lines(out), (cli_lines(out), out[-120:]))
        check("gasp.logged_by_omcid_not_here", not crash_lines(err), err[-200:])
        rc, secs, out, err = start(pdoc("ma5671a_own", "off"))
        check("gasp.off_persona_sends_none", rc == 0 and cli_lines(out) == quiet and
              "fake: idle start 1 crashed 0 dg 0" in out, (cli_lines(out), out[-120:]))
        rc, secs, out, err = start("{}\n")                  # not omcid's document: no decision (a reboot's would be on)
        check("gasp.no_decision_never_announces", rc == 0 and cli_lines(out) == quiet and "dg 0" in out,
              (cli_lines(out), out[-120:]))
    finally:
        t.close()


# ------------------------------------------------------------------------------------------------ the real daemon
OMCID = "/usr/sbin/omcid"


def scen_omcid_kill(a, syms):
    """the real daemon blocks in its log file's open() (a FIFO with no reader), after its options: SIGSEGV from outside"""
    t = Tree(a, "omcid_kill", a.omcid, OMCID)
    try:
        os.mkfifo(t.p("tmp/logfifo"))
        t0 = time.time()
        pr = subprocess.Popen([CHROOT, t.R, OMCID, "-l", "/tmp/logfifo"], env={"PATH": "/usr/bin:/bin", "QEMU_CPU": QCPU},
                              stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        # blocked = the process sleeps in open() (state S) for a while; qemu starts in well under a second here
        time.sleep(3.0)
        alive = pr.poll() is None
        check("omcid_kill.blocked_in_the_log_open", alive, "exited early rc %s" % pr.returncode)
        if not alive:
            out, err = pr.communicate()
            print(err.decode(errors="replace")[-400:])
            return
        os.kill(pr.pid, signal.SIGSEGV)
        try:
            out, err = pr.communicate(timeout=HARD_S)
            rc = pr.returncode
        except subprocess.TimeoutExpired:
            pr.kill()
            out, err = pr.communicate()
            rc = None
        out, err = out.decode(errors="replace"), err.decode(errors="replace")
        check("omcid_kill.died_by_the_signal", rc == -11, "rc %s (stderr %r)" % (rc, err[-300:]))
        check("omcid_kill.within_bound", rc is not None and time.time() - t0 < 3.0 + BOUND_S)
        m = one_line("omcid_kill", err, 11, "SIGSEGV")
        if m:
            check("omcid_kill.sent_by_this_runner", m.group(5) == str(os.getpid()) and int(m.group(3)) <= 0, m.group(0))
            # blocked in open(): the pc is in the syscall wrapper — omcid's own text while it was static, musl's libc.so (= its
            # loader, mapped as ld-musl-mips-sf.so.1) since it is dynamic (2026-10-14)
            check("omcid_kill.pc_in_omcid", where(m.group(7))[0] in ("omcid", "?", "ld-musl-mips-sf.so.1", "libc.so"),
                  m.group(7))
            mk = marker(t)
            check("omcid_kill.marker", re.match(r"^mono_s=\d+\n", mk) is not None and
                  mk.split("\n", 1)[1].rstrip("\n") == m.group(0), mk[:300])
            mono_ok("omcid_kill", mk)
    finally:
        t.close()


def scen_omcid_respawn(a, syms):
    t = Tree(a, "omcid_respawn", a.omcid, OMCID)
    try:
        with open(t.p("/var/run/omci-ng/omcid_crash"), "w") as f:
            f.write("mono_s=7000\nomcid: fatal signal 11 (SIGSEGV) …\n")
        rc, secs, out, err = t.run(OMCID, "-h")
        check("omcid_respawn.help_printed_rc0", rc == 0 and out.strip() != "", "rc %s %r" % (rc, out[-200:]))
        # TASKS #620: the start cycle runs AFTER the options — `omcid -h` touches neither the line nor the marker
        check("omcid_respawn.help_leaves_the_marker", not crash_lines(err) and
              os.path.isfile(t.p("/var/run/omci-ng/omcid_crash")), err[-200:])
        rc, secs, out, err = t.run(OMCID, "-l", "/nodir/log")      # past the options and the document; exits at the log open
        hl = crash_lines(err)
        check("omcid_respawn.respawn_ran_after_the_options", hl == [RESPAWN + "; "
                                                                    "the PON line's state cannot be read: left alone"], hl)
        check("omcid_respawn.marker_consumed", not os.path.exists(t.p("/var/run/omci-ng/omcid_crash")) and
              os.path.isfile(t.p("/var/run/omci-ng/omcid_crash.last")))
        doc = _doc(t)
        # (mono_ms: its start, stored once — TASKS #702 item 7)
        check("omcid_respawn.doc_start_respawn", re.search(r'"start":\{"kind":"respawn","line_cycled":false,"dying_gasp_result":null,'
                                                          r'"mono_ms":[1-9]\d*\}', doc) is not None, doc[-300:])
        rc, secs, out, err = t.run(OMCID, "-l", "/nodir/log")
        check("omcid_respawn.consumed_once", not crash_lines(err), err[-200:])
        doc = _doc(t)
        check("omcid_respawn.doc_start_restart", re.search(r'"start":\{"kind":"restart","line_cycled":false,"dying_gasp_result":null,'
                                                          r'"mono_ms":[1-9]\d*\}', doc) is not None, doc[-300:])
    finally:
        t.close()


def _doc(t):
    try:
        return open(t.p("/var/run/omci-ng/omcid.json")).read()
    except OSError as e:
        return "<none: %s>" % e


def scen_omcid_clean(a, syms):
    t = Tree(a, "omcid_clean", a.omcid, OMCID)
    try:
        rc, secs, out, err = t.run(OMCID, "-h")
        check("omcid_clean.help_rc0", rc == 0 and out.strip() != "", "rc %s %r" % (rc, (out + err)[-200:]))
        check("omcid_clean.no_crash_line", not crash_lines(err), err[-200:])
        check("omcid_clean.nothing_written", os.listdir(t.p("/var/run/omci-ng")) == [], os.listdir(t.p("/var/run/omci-ng")))
    finally:
        t.close()


SCEN = {"segv": scen_segv, "fpe": scen_fpe, "abrt": scen_abrt, "respawn": scen_respawn, "restart": scen_restart, "gasp": scen_gasp,
        "omcid_kill": scen_omcid_kill,
        "omcid_respawn": scen_omcid_respawn, "omcid_clean": scen_omcid_clean}


def main():
    ap = argparse.ArgumentParser()
    for k in ("work", "fake", "omcid", "readelf"):
        ap.add_argument("--" + k, required=True)
    ap.add_argument("--only", default="")
    a = ap.parse_args()
    if os.environ.get("CRASH_INNER") != "1":
        env = dict(os.environ, CRASH_INNER="1")
        r = subprocess.run(["unshare", "-r", "-n", "-m", sys.executable, os.path.abspath(__file__)] + sys.argv[1:], env=env)
        return r.returncode
    if not CHROOT:
        broken("no chroot binary")
    syms = symbols(a, a.fake)
    for n in (a.only.split(",") if a.only else list(SCEN)):
        print("== " + n)
        SCEN[n](a, syms)
    print("crash_inproc: %d passed, %d failed%s" % (len(PASSES), len(FAILS), (": " + ", ".join(FAILS)) if FAILS else ""))
    if not PASSES:
        print("crash_inproc: BROKEN PROBE: nothing asserted")
        return 2
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
