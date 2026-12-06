#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""mod_crash.py — THE SUPERVISOR in a box (TASKS #657 C6, W933): the SHIPPED omci_ngd (the omng applet since TASKS #663, W938: the
real device and path code, the EEPROM monitor and ocal's server as its modules — src/omci_ngd/ngd_mod.h) run chrooted under
qemu-user, killed mid-run and started again as procd would, then stopped.

WHY: each module's own sandbox runs it on the module host alone (sfp_i2c.sbx -a against stock2's daemon, ocal_test against the
vendor ocal); this is the one place the COMBINED process runs: the three loops in one process, the modules' threads named and
logging under their own tags, a crash taking all three down and a respawn restoring each — the case W933 §0.1 weighs.

THE BOX (a fresh directory run by tools/image_box.py: bare — no busybox, the program exec'd directly —, its own network namespace,
no PID namespace (the pid the test kills is the program's), no /proc; nothing of the host reachable but the box): /usr/sbin/omng
(--bin, default build/mips/omng: static, nothing else needed) and /usr/sbin/omci_ngd -> omng as the image installs it (so the
stall guardian omci_ngd spawns, `/usr/sbin/omng ngd_guard`, is the real one too), /dev/optic0 and /dev/onu0 as
FIFOs (open O_RDWR works, every ioctl fails ENOTTY, poll() stays quiet — a regular file would poll readable forever), no
/dev/sfp_eeprom* (the monitor then polls no EEPROM), no ubusd (omci_ngd retries), no /proc, /dev/log a datagram socket this script
reads (the syslog lines, tag and pid included), the gpon-stack-config defaults of /etc/config/gpon and sfp_eeprom.

CLAUSES (each printed ok / FAIL):
  S0 shape     (TASKS #663) the program is static (no PT_INTERP: no loader, no libubus / libubox to find) and omci_ngd is the omng
               applet: the box's /usr/sbin/omci_ngd is the symlink to omng it starts
  S1 start     within 20 s: "sfp_i2c[<pid>]: Start status monitoring for I2C …" (the monitor's console line as its log line —
               slog_thread), an "sfp_i2c[<pid>]:" line at err level (its stderr path), "omci_ngd[<pid>]: ready …", the threads
               named sfp_i2c and ocal in /proc/<pid>/task, /var/run/omci-ng/sfp_i2c.json naming <pid>, ngd.json, and ocal's FIFOs
  S2 ocal      `help` written to /tmp/pipe/ocal_0_cmd is answered on ocal_0_ack; `ocaltg` over each of ocal_0/1/2 is answered and
               its console error is ONE `ocal[<pid>]:` log line per pipe (W1038: pipes 1-2 logged to C stdio before)
  S3 crash     SIGKILL: the process is gone (every module with it)
  S4 respawn   started again (procd's respawn): the monitor says "restarted: BOSA TX left as it is" (its once-per-boot marker
               survived), sfp_i2c.json names the NEW pid, ocal answers again, omci_ngd is ready again
  S4q quit     (W1436) `quit` on ocal_1 ends ocal alone, as it ended the vendor's ocal process: its reply ends (EOF), no ocal
               thread is left, no cmd FIFO has a reader, omci_ngd logs "ocal ended (code 0)" and runs on (until then the
               command _exit()ed the whole omci_ngd); S5 then stops it in order, the monitor first
  S5 stop      SIGTERM: exit code 0 within 6 s; the monitor's "monitoring stopped" comes BEFORE omci_ngd's "exiting" (the
               supervisor stops it first: its pending env saves)
USAGE  mod_crash.py --work DIR [--bin ELF] [--sysroot DIR] [--expect-fail]
       --bin: the program installed as /usr/sbin/omng (default build/mips/omng); /usr/sbin/omci_ngd links to it
       --sysroot: only for a DYNAMIC --bin (a control from before TASKS #663): its loader + libraries, copied to the box's /lib
       --expect-fail: the positive control — run against an omci_ngd WITHOUT the modules (one from before C6), every S1 module
       clause must FAIL (rc 0 when they do)
EXIT   0 pass · 1 a clause failed · 2 BROKEN (image_box refused: no qemu-mips binfmt / qemu / unshare; the box could not be built) · 3 usage
LIMITATIONS: no driver behind the devices (every ioctl fails: the DDM passes fail, as on a unit whose optic driver answers
nothing); no ubusd (the sfp_* methods are init_test.sh's and events_sbx.py's); the respawn is immediate (procd waits 5 s).
"""
import argparse, errno, os, shutil, signal, socket, subprocess, sys, threading, time

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.path.abspath(os.path.join(HERE, "../../.."))           # omci-utils-ng
sys.path.insert(0, os.path.join(TOP, "tools"))
import image_box                                                  # noqa: E402

def _big(outer):
    """the checkout that HOLDS the gitignored openwrt-build/: the outer repo itself, or — run from a git worktree of it
    (.claude/worktrees/…, agents) — the main checkout, through git's common dir (the Makefile's BIG rule). W1182: this read
    the worktree's own path, which has no openwrt-build/, and every agent's run of the row died on a FileNotFoundError."""
    if os.path.isdir(os.path.join(outer, "openwrt-build", "openwrt")):
        return outer
    p = subprocess.run(["git", "-C", outer, "rev-parse", "--path-format=absolute", "--git-common-dir"],
                       capture_output=True, text=True)
    return os.path.dirname(p.stdout.strip()) if p.returncode == 0 and p.stdout.strip() else outer


BIG = _big(os.path.dirname(TOP))
CFG = os.path.join(BIG, "openwrt-build/openwrt/package/gpon/gpon-stack-config/files/etc/config")


class Log:
    def __init__(self, path):
        self.lines, self.lock = [], threading.Lock()
        self.s = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)
        here = os.getcwd()                      # bound by a RELATIVE name: a box path can pass AF_UNIX's 108-byte limit
        os.chdir(os.path.dirname(path))
        try:
            self.s.bind(os.path.basename(path))
        finally:
            os.chdir(here)
        self.s.settimeout(0.2)
        self.run = True
        self.t = threading.Thread(target=self.loop, daemon=True)
        self.t.start()

    def loop(self):
        while self.run:
            try:
                b = self.s.recv(2048)
            except socket.timeout:
                continue
            except OSError:
                return
            line = b.decode("latin1")
            if line.startswith("<"):
                pri = int(line[1:line.index(">")])
                line = line[line.index(">") + 1:]
                if len(line) > 16 and line[15] == " ":
                    line = line[16:]
                with self.lock:
                    self.lines.append((pri & 7, line))

    def find(self, pred):
        with self.lock:
            return [l for l in self.lines if pred(l)]

    def close(self):
        self.run = False
        self.t.join()
        self.s.close()


def build_box(root, binary, sysroot):
    if os.path.lexists(root):
        shutil.rmtree(root)
    for d in ("dev", "lib", "usr/sbin", "etc/config", "var/run", "var/lock", "tmp", "proc"):
        os.makedirs(os.path.join(root, d))
    if sysroot:
        for n in os.listdir(os.path.join(sysroot, "lib")):
            shutil.copy2(os.path.join(sysroot, "lib", n), os.path.join(root, "lib", n))
    shutil.copy2(binary, os.path.join(root, "usr/sbin/omng"))        # copy2 follows a symlink: the program's bytes
    os.chmod(os.path.join(root, "usr/sbin/omng"), 0o755)
    os.symlink("omng", os.path.join(root, "usr/sbin/omci_ngd"))       # the package's relative applet link
    for n in ("optic0", "onu0"):
        os.mkfifo(os.path.join(root, "dev", n))
    open(os.path.join(root, "dev/null"), "w").close()
    for n in ("gpon", "sfp_eeprom"):
        shutil.copy2(os.path.join(CFG, n), os.path.join(root, "etc/config", n))


def has_interp(path):
    """True when the ELF (32-bit, either byte order) has a PT_INTERP program header — a dynamic program"""
    import struct
    with open(path, "rb") as f:
        h = f.read(52)
        if h[:4] != b"\x7fELF" or h[4] != 1:
            return True                                            # not an ELF32 we know: never call it static
        e = ">" if h[5] == 2 else "<"
        phoff, = struct.unpack(e + "I", h[28:32])
        phentsize, phnum = struct.unpack(e + "HH", h[42:46])
        for i in range(phnum):
            f.seek(phoff + i * phentsize)
            if struct.unpack(e + "I", f.read(4))[0] == 3:            # PT_INTERP
                return True
    return False


def start(box):
    """omci_ngd in the box (image_box: THE box of the test tools, its teardown included); the pid is the program's"""
    return box.popen(["/usr/sbin/omci_ngd"], env={"PATH": "/usr/sbin:/usr/bin:/sbin:/bin"}, stdin=subprocess.DEVNULL,
                     stdout=subprocess.PIPE, stderr=subprocess.STDOUT)


def threads(pid):
    names = []
    try:
        for t in os.listdir("/proc/%d/task" % pid):
            try:
                names.append(open("/proc/%d/task/%s/comm" % (pid, t)).read().strip())
            except OSError:
                pass
    except OSError:
        pass
    return names


def ocal_help(root, timeout=10.0, text="help", pipe=0):
    """`help` (or `text`) over ocal_<pipe>: the reply bytes, or None"""
    cmd, ack = os.path.join(root, "tmp/pipe/ocal_%d_cmd" % pipe), os.path.join(root, "tmp/pipe/ocal_%d_ack" % pipe)
    out = []

    def go():
        try:
            with open(cmd, "w") as f:
                f.write(text + "\n")
            with open(ack, "rb") as f:
                out.append(f.read())
        except OSError as e:
            out.append(None)
    t = threading.Thread(target=go, daemon=True)
    t.start()
    t.join(timeout)
    return out[0] if out else None


def wait(pred, secs):
    end = time.time() + secs
    while time.time() < end:
        v = pred()
        if v:
            return v
        time.sleep(0.1)
    return pred()


def main():
    ap = argparse.ArgumentParser(add_help=True)
    ap.add_argument("--work", required=True)
    ap.add_argument("--bin", default=os.path.join(TOP, "build/mips/omng"))
    ap.add_argument("--sysroot", default=None)
    ap.add_argument("--expect-fail", action="store_true")
    a = ap.parse_args()
    if not os.path.isfile(a.bin) or (a.sysroot and not os.path.isdir(os.path.join(a.sysroot, "lib"))):
        print("mod_crash: BROKEN: no program (%s) or no --sysroot lib/ (%s)" % (a.bin, a.sysroot)); return 2
    interp = has_interp(a.bin)
    root = os.path.join(os.path.abspath(a.work), "root")
    os.makedirs(a.work, exist_ok=True)
    build_box(root, a.bin, a.sysroot)
    try:
        box = image_box.ImageBox(root, root=root, bare=True, binds=(), pidns=False, proc=False, netns=True, passwd=False)
    except image_box.BoxBroken as e:
        print("mod_crash: BROKEN: %s" % e); return 2
    log = Log(os.path.join(root, "dev/log"))
    res = {}
    procs = []

    def clause(name, ok, detail=""):
        res[name] = bool(ok)
        print("%s %s%s" % ("ok  " if ok else "FAIL", name, (" -- " + detail) if detail and not ok else ""))

    def tagged(tag, pid, text=None, err=None):
        return lambda l: l[1].startswith("%s[%d]: " % (tag, pid)) and (text is None or text in l[1]) and \
            (err is None or (l[0] <= 3) == err)

    def status_pid(n):
        try:
            import json
            return json.load(open(os.path.join(root, "var/run/omci-ng", n))).get("pid")
        except (OSError, ValueError):
            return None

    try:
        # ---- S0 shape (TASKS #663): the shipped program is static, omci_ngd its applet
        if not a.expect_fail:
            clause("S0.static", not interp and not a.sysroot, "the program has a PT_INTERP / needs a sysroot (a dynamic build)")
            ln = os.path.join(root, "usr/sbin/omci_ngd")
            clause("S0.applet_link", os.path.islink(ln) and os.readlink(ln) == "omng", "usr/sbin/omci_ngd is not -> omng")
        # ---- S1 start
        p = start(box)
        procs.append(p)
        pid = p.pid
        wait(lambda: log.find(tagged("omci_ngd", pid, "ready")), 20)
        start_line = wait(lambda: log.find(tagged("sfp_i2c", pid, "Start status monitoring for I2C")), 20)
        clause("S1.monitor_console_line", start_line, "no 'sfp_i2c[%d]: Start status monitoring' line" % pid)
        clause("S1.monitor_err_line", wait(lambda: log.find(tagged("sfp_i2c", pid, err=True)), 5),
               "no err-level sfp_i2c[%d] line (its stderr path)" % pid)
        clause("S1.ngd_ready", log.find(tagged("omci_ngd", pid, "ready")), "no omci_ngd ready line")
        tn = wait(lambda: (lambda n: n if "sfp_i2c" in n and "ocal" in n else None)(threads(pid)), 10) or threads(pid)
        clause("S1.threads", "sfp_i2c" in tn and "ocal" in tn, "threads %s" % tn)
        clause("S1.sfp_status", wait(lambda: status_pid("sfp_i2c.json") == pid, 10), "sfp_i2c.json pid %s" % status_pid("sfp_i2c.json"))
        clause("S1.ngd_status", wait(lambda: status_pid("ngd.json") == pid, 10), "ngd.json pid %s" % status_pid("ngd.json"))
        fifos = [os.path.join(root, "tmp/pipe/ocal_%d_%s" % (i, k)) for i in range(3) for k in ("cmd", "ack")]
        clause("S1.ocal_fifos", wait(lambda: all(os.path.exists(f) for f in fifos), 10), "missing ocal FIFOs")
        # ---- S2 ocal answers
        r = ocal_help(root) if all(os.path.exists(f) for f in fifos) else None
        clause("S2.ocal_answers", r and len(r) > 20, "reply %r" % (r[:60] if r else r))
        # W1038 (R4 #8): every pipe logs like pipe 0 — `ocaltg` fails its ioctl in the box (ENOTTY) and the engine prints its
        # error on the console: one `ocal[<pid>]: … MM_LASER_TEMPERATURE_GET execution FAILED` log line per pipe (pipes 1-2's went
        # to C stdio until W1038)
        acks = [ocal_help(root, text="ocaltg", pipe=i) for i in range(3)] if all(os.path.exists(f) for f in fifos) else []
        want = "MM_LASER_TEMPERATURE_GET execution FAILED"
        got = wait(lambda: (lambda n: n if len(n) >= 3 else None)(log.find(tagged("ocal", pid, want))), 5) or \
            log.find(tagged("ocal", pid, want))
        clause("S2.ocal_every_pipe_logs", len(acks) == 3 and all(acks) and len(got) == 3,
               "acks %s, %d `ocal[%d]: … %s` line(s) (want 3, one per pipe)" % ([bool(a) for a in acks], len(got), pid, want))
        # ---- S3 crash
        os.kill(pid, signal.SIGKILL)
        try:
            p.wait(10)
        except subprocess.TimeoutExpired:
            pass
        clause("S3.crash_gone", p.returncode is not None and not os.path.exists("/proc/%d" % pid), "still running")
        # ---- S4 respawn
        p2 = start(box)
        procs.append(p2)
        pid2 = p2.pid
        clause("S4.monitor_restarted", wait(lambda: log.find(tagged("sfp_i2c", pid2, "restarted: BOSA TX left as it is")), 20),
               "no 'restarted' line from sfp_i2c[%d]" % pid2)
        clause("S4.sfp_status_new_pid", wait(lambda: status_pid("sfp_i2c.json") == pid2, 10),
               "sfp_i2c.json pid %s" % status_pid("sfp_i2c.json"))
        clause("S4.ngd_ready", wait(lambda: log.find(tagged("omci_ngd", pid2, "ready")), 10), "no ready line")
        r = ocal_help(root)
        clause("S4.ocal_answers", r and len(r) > 20, "reply %r" % (r[:60] if r else r))
        # ---- S4q quit (W1436): ocal ends, omci_ngd (the monitor, its pending saves) does not
        r = ocal_help(root, text="quit", pipe=1)
        clause("S4q.quit_reply_ends", r is not None, "no end of reply on ocal_1_ack")
        clause("S4q.ocal_thread_gone", wait(lambda: (lambda n: n and "ocal" not in n)(threads(pid2)), 10),
               "threads %s" % threads(pid2))

        def no_reader(i):
            try:
                fd = os.open(os.path.join(root, "tmp/pipe/ocal_%d_cmd" % i), os.O_WRONLY | os.O_NONBLOCK)
            except OSError as e:
                return e.errno == errno.ENXIO
            os.close(fd)
            return False
        clause("S4q.no_server", wait(lambda: all(no_reader(i) for i in range(3)), 5), "a cmd FIFO still has a reader")
        clause("S4q.logged", wait(lambda: log.find(tagged("omci_ngd", pid2, "ocal ended (code 0)")), 10),
               "no 'omci_ngd[%d]: ocal ended (code 0)' line" % pid2)
        clause("S4q.ngd_runs_on", p2.poll() is None and not log.find(tagged("omci_ngd", pid2, "exiting")),
               "omci_ngd ended (rc %s)" % p2.returncode)
        # ---- S5 stop
        t0 = time.time()
        os.kill(pid2, signal.SIGTERM)
        try:
            rc = p2.wait(6)
        except subprocess.TimeoutExpired:
            rc = None
        dt = time.time() - t0
        clause("S5.stop_rc0", rc == 0, "rc %s after %.1f s" % (rc, dt))
        time.sleep(0.3)
        with log.lock:
            ls = [l[1] for l in log.lines]
        i_sfp = next((i for i, l in enumerate(ls) if l.startswith("sfp_i2c[%d]: monitoring stopped" % pid2)), None)
        i_ngd = next((i for i, l in enumerate(ls) if l.startswith("omci_ngd[%d]: exiting" % pid2)), None)
        clause("S5.monitor_stopped_first", i_sfp is not None and i_ngd is not None and i_sfp < i_ngd,
               "monitor stopped at %s, omci_ngd exiting at %s" % (i_sfp, i_ngd))
    finally:
        for q in procs:
            if q.poll() is None:
                try:
                    os.killpg(q.pid, signal.SIGKILL)
                except OSError:
                    pass
                q.wait()
        box.close()
        log.close()
        with open(os.path.join(a.work, "syslog.txt"), "w") as f:
            f.write("".join("%d %s\n" % l for l in log.lines))
    fails = sorted(k for k, v in res.items() if not v)
    if a.expect_fail:
        mod = [k for k in res if k in ("S1.monitor_console_line", "S1.threads", "S1.sfp_status", "S1.ocal_fifos")]
        bit = all(not res[k] for k in mod) and mod
        print("mod_crash: control (an omci_ngd without the modules): %s" % ("every module clause FAILED — the test bites"
                                                                            if bit else "a module clause PASSED: BROKEN PROBE"))
        return 0 if bit else 2
    print("mod_crash: %d clauses, %d failed%s" % (len(res), len(fails), (": " + ", ".join(fails)) if fails else ""))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
