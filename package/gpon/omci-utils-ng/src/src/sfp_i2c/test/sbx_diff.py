#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""sbx_diff.py — the drop-in differential: stock2's sfp_i2c ELF and ours (build/mips/sfp_i2c.sbx) run through the SAME
scenarios in W472's sandbox (port_scoping/omci_utils/sandbox_w472: stock2 rootfs copy under qemu, FILE-backed synthetic
env at /dev/mtd1, W472's fakedev.c device model — the stock ELF reaches it through a DT_NEEDED shim, ours through
sfp_io_fake.c, which links the same fakedev.c). Per scenario it compares, stock vs ours:
  rc · stdout · stderr · the fake-device ioctl log (fd numbers and select lines normalised; for -a the per-second
  DDM calls are dropped) · both EEPROM instance states afterwards · the env (key -> value) set afterwards · the env
  data bytes · the number of env WRITES (flag-counter delta of the file-backed redundant env).
Every difference must be one the scenario declares (a SPEC §7 fix or D6/D7/D8, or G550 — the GPIO banks at dynamic bases,
TASKS #550: ours puts SoC pin 2 on its gpiolib number — each with a property check that the fix does what it claims); anything else is UNEXPECTED (exit 1). ONE difference is declared for EVERY daemon scenario (TASKS #546,
W652): ours drains the read-presence bitmap (rd_get, 0xc2845307) on both minors once per DDM pass and stock never issues it —
norm_ioctl drops those lines from the comparison, and rd_drain_check (run on every daemon row) requires stock to have none
and ours to have exactly one per minor per DDM pass (= per PLOAM-state read), each count 256 / start 0 / rc 0. A SECOND one
(TASKS #624, SFP-WP): ours' daemon reads both minors' write-protect array back (wp_mask_get, 0xc284530a — no stock userland
issues it) at start and on SIGHUP, to publish `write_protect` — dropped the same way, and wp_read_check requires stock to have
none and ours an even number >= 2 of one shape (count 256, start 0, rc 0); a write-protect WRITE (nr 4/5/9) is never dropped.
A THIRD one, on any row (W862): when the envs after the run differ ONLY in sfp_a2_info's run-time bytes (DDM words, flags, the
daemon-start bytes: VOLATILE) and ours holds there what the stored image held before the run, the difference is "W862" — stock
stores the live bytes at every save, ours keeps the stored ones (w862_only; any other env difference stays UNEXPECTED).
A FOURTH, on every `-g` row (W922, TASKS #657 D2 step 2; DEVIATIONS §G "one store per identity value"): ours' -g PRINTS and
writes NOTHING — the four env anchors (nSerial, nPassword, omci_loid, omci_lpwd) are config_onu's (anchors_persist); stock's -g
mirrors the stored image into them. Declared "W922" on env/envbytes with chk_w922: ours' anchors exactly as the row's start left
them, stock SEEN mirroring, and (on a -g-only row) every other key as stock's.
A FIFTH (W922 step 3): when a host write changed an A2 identity field and ours' D7 save stored it, ours hands the fields to
config_onu (sio_handover; the sandbox build appends them to /var/run/omci-ng/sfp_i2c.handover, captured as `handover`): stock has
no such step. Not a compared axis — the rows that write identity bytes check it (chk_handover); every other daemon row must
leave it empty (rows without a check: verified in the classification below).
A scenario that produced no output is a BROKEN PROBE (exit 2), never a pass.
HOST-STARVED (W1056, TASKS #677; tools/host_starve.py): a daemon row's events are keyed to the daemon's own selects, but each
side runs under run_sfp.sh's WALL-CLOCK `timeout -s KILL`. On a loaded (and traced) host a side could reach the timeout before
its last event (r674: dm_unloaded_200, "ours A0 8 A2 8 per 9 DDM passes" — the run killed mid-pass, the SIGTERM never sent).
Each side's sfp_i2c process and its tracer are metered from the moment the process appears (run-queue wait + CPU time); a
side CUT by the timeout before its last event (or killed by it mid-exit) is "STARVED" (BROKEN PROBE, host starved: the
numbers; exit 75 unless a row is UNEXPECTED or BROKEN) when the time it had neither waiting for a CPU nor running — timeout -
wait - cpu — is less than the select-paced time the events need (the last event's select count x the daemons' 1 s idle
timeout); otherwise its verdict stands (a daemon that SLEEPS or HANGS past its events is a defect at any load). The timeout
itself is never widened.

  sbx_diff.py --ours build/mips/sfp_i2c.sbx --work build/scratch/sfp_i2c_sandbox --sandbox <sandbox_w472> [--only RE]
              [--keep]   (reuse an existing sandbox instead of rebuilding it)
  sbx_diff.py --selftest  (W837: dg_thread_canonical's known answers — stock's start-up A2[231] write, idle and loaded orders;
                          W1056: starved()'s known answers + 3 mutants of the detector)

PARALLEL (#512, 2026-10-01): every scenario runs in its own PAIR of sandboxes — stock's side in one, ours in the other, AT
THE SAME TIME (same machine load, which the perf_* rows' pass-count comparison assumes) — and up to N scenarios at once,
N = the machine-wide pool of tools/test_slots.py ($OMNG_TEST_SLOTS; 1 inside another driver's case), longest first. The
comparisons, property checks (chk_status's --keep-status copy included) and every print happen afterwards, in the
scenarios' own order, so the output is the serial run's. Measured: ~25 min serial -> ~2 min with 6 slots. The two sides
of a scenario share nothing: each side's first step resets the env, the device state, the configs and the status files
(Sbx.run + run_sfp.sh); what no reset removes (the env lock file, ours' /var/run/omci-ng) every sandbox is WARMED with.
Layout: <work>/diff/<i>/build/scratch/sfp_i2c_sandbox, one W472 setup.sh run each (~0.35 s; its scripts have their own
workdir baked in); proc_enable_test.py uses <work>/pe/..., thr_restore_test.py <work>/tr/... .

SAFETY: the workdir must be <...>/build/scratch/sfp_i2c_sandbox (checked before anything is deleted), and so must every
worker sandbox under it (Sbx, holdlock.py); every path is built from it; a run deletes only its own <work>/<ns>; signals
go only to PIDs whose /proc/PID/root is that worker's sandbox root (never a pattern kill).
ONE RUN PER WORKDIR AND TOOL: flock on <workdir>.<ns>.lock (a sibling: .diff / .pe / .tr) before the sandboxes are built
or used; a concurrent run of the same tool waits for it (max 60 min), then runs on its own terms (it rebuilds its
sandboxes unless --keep). The three tools hold different locks and directories, so make -j runs them side by side.
"""
import argparse, os, re, shutil, signal, struct, subprocess, sys, threading, time, zlib

STOCK = "/home/pedro/_code/vibecoding/OpenWRT_MA5671A/unpacked/stock2/rootfs/opt/lantiq/bin/sfp_i2c"
STOCK2_SFP_EEPROM = os.path.join(STOCK.rsplit("/opt/lantiq/bin/", 1)[0], "etc/config/sfp_eeprom")
IMG = ('envset sfp_a2_info "$(img a2 sn=FAKE00000001 mode=2 pw=pw34567890)"; '
       'envset sfp_a0_low_128 "$(img a0 vsn=FAKESN0001)"')
LOADED = [("prep", ["-d", "yes"], IMG)]
CANNED = ". $W/canned_daemon.sh"
DDM_CMDS = ("4002cb03", "4004cb0a", "4018cf0d", "400ccd05", "4020cf0c", "400c0604")


# ------------------------------------------------------------------------------------------ env file
def parse_env(path):
    d = open(path, "rb").read()
    best = None
    for base in (0, 0x40000):
        crc = struct.unpack(">I", d[base:base + 4])[0]
        body = d[base + 5:base + 0x10000]
        if zlib.crc32(body) & 0xffffffff != crc:
            continue
        flag = d[base + 4]
        if best is None or ((flag - best[0]) & 0xff) < 0x80 and flag != best[0]:
            best = (flag, body)
    if best is None:
        return None, None, None
    flag, body = best
    data = body.split(b"\0\0")[0]
    kv = {}
    for e in data.split(b"\0"):
        k, _, v = e.decode("latin1").partition("=")
        kv[k] = v
    return kv, data, flag


# ------------------------------------------------------------------------------------------ sandbox
class _Daemon:
    """W1056: the threads [(pid, tid)] of a side's sfp_i2c process — found below run_sfp.sh (at most twice a second until it
    appears: the walk's /proc opens are traced syscalls), then its thread list re-read every 2 s"""

    def __init__(self, root):
        self.root, self.pid, self.next, self.tids, self.listed = root, None, 0.0, [], 0.0
        self.found_ms = None                               # when it was found (HS.mono_ms): the metered window starts there

    def __call__(self):
        now = time.monotonic()
        if self.pid is None:
            if now < self.next:
                return []
            self.next = now + 0.5
            # the DEEPEST process naming it: timeout, unshare (it forks) and chroot / env name it as an argument too — the
            # last two exec it in place, the first two wait
            hit = [q for q in HS.descendants(self.root)
                   if any(c.endswith("/opt/lantiq/bin/sfp_i2c") for c in HS.cmdline(q).split(" "))]
            leaf = [q for q in hit if not set(HS.descendants(q)[1:]) & set(hit)
                    and os.path.basename(HS.cmdline(q).split(" ")[0]) not in ("timeout", "unshare")]
            if len(leaf) != 1:
                return []
            self.pid, self.found_ms = leaf[0], HS.mono_ms()
        if now - self.listed >= 2.0:
            self.tids, self.listed = HS._tids(self.pid), now
        return [(self.pid, t) for t in self.tids]


class Sbx:
    def __init__(self, work, sandbox, ours, keep):
        work = os.path.realpath(work)
        if not work.endswith("/build/scratch/sfp_i2c_sandbox"):
            sys.exit("sbx_diff: refusing workdir %r (must end in /build/scratch/sfp_i2c_sandbox)" % work)
        self.W, self.R = work, os.path.join(work, "sbx", "root")
        if not (keep and os.path.isdir(os.path.join(self.R, "cfg", "w472"))):
            if os.path.isdir(work):
                for dp, dn, fn in os.walk(work):
                    for x in dn:
                        p = os.path.join(dp, x)
                        if not os.path.islink(p):
                            os.chmod(p, 0o755)
                shutil.rmtree(work)
            os.makedirs(os.path.dirname(work), exist_ok=True)
            r = subprocess.run(["bash", os.path.join(sandbox, "setup.sh"), work], stdout=subprocess.PIPE,
                               stderr=subprocess.STDOUT)
            if r.returncode or not os.path.isdir(os.path.join(self.R, "cfg", "w472")):
                sys.exit("sbx_diff: BROKEN SANDBOX (setup.sh rc %d)\n%s" % (r.returncode, r.stdout.decode()[-2000:]))
        self.bin = os.path.join(self.R, "cfg", "w477")
        os.makedirs(self.bin, exist_ok=True)
        dst = os.path.join(self.R, "opt/lantiq/bin/sfp_i2c")
        if not os.path.exists(os.path.join(self.bin, "stock")):
            shutil.copy2(dst, os.path.join(self.bin, "stock"))          # the W472-patched stock ELF (NEEDED shim)
        shutil.copy2(ours, os.path.join(self.bin, "ours"))
        self.dst = dst
        self.log = os.path.join(self.R, "cfg/w472/ioctl.log")
        self.fwcfg = os.path.join(self.W, "fw_env.config.pristine")     # a scenario may rewrite /etc/fw_env.config
        if not os.path.exists(self.fwcfg):
            shutil.copy2(os.path.join(self.R, "etc/fw_env.config"), self.fwcfg)
        # WARM (#512): the two things a scenario's reset does not remove, and which the first runs leave behind — the env
        # tools' lock file /var/lock/fw_printenv.lock (fw_*/sfp_i2c, O_CREAT) and ours' /var/run/omci-ng (its status
        # files ARE reset per scenario, the directory is not). In the one shared sandbox every scenario but the first
        # ran with both present; a worker sandbox starts with them, so every scenario sees what that one sandbox showed.
        tmp = os.path.join(self.R, "tmp")
        if not os.path.islink(tmp) and not os.path.islink(os.path.join(tmp, "lock")) and \
                not os.path.islink(os.path.join(tmp, "run")):
            os.makedirs(os.path.join(tmp, "lock"), exist_ok=True)
            os.makedirs(os.path.join(tmp, "run"), mode=0o755, exist_ok=True)               # the modes ours creates
            os.makedirs(os.path.join(tmp, "run", "omci-ng"), mode=0o755, exist_ok=True)
            lf = os.path.join(tmp, "lock", "fw_printenv.lock")
            if not os.path.lexists(lf):
                open(lf, "a").close()
                os.chmod(lf, 0o664)

    def install(self, who):
        shutil.copy2(os.path.join(self.bin, who), self.dst)

    def pids(self):
        out = []
        for p in os.listdir("/proc"):
            if not p.isdigit() or int(p) == os.getpid():
                continue
            try:
                if os.readlink("/proc/%s/root" % p) != self.R:
                    continue
                cmd = open("/proc/%s/cmdline" % p, "rb").read().split(b"\0")
            except OSError:
                continue
            if any(c.endswith(b"/opt/lantiq/bin/sfp_i2c") for c in cmd):
                out.append(int(p))
        return out

    def selects(self):
        try:
            return sum(1 for l in open(self.log, errors="replace") if " select " in l)
        except OSError:
            return 0

    def run(self, name, args, setup, chained, timeout, events=(), live=False, qstrace=False):
        """events: list of (n_selects, action) with action = ("tool", [eeprom_tool args]) | ("sig", signo) |
        ("file", relpath, bytes) | ("hold", seconds): the sandbox's env lock held that long from now (holdlock.py, in the
        background; the next event waits until it is taken) | ("cli", [sfp_i2c args]): the side's own sfp_i2c run to its end as
        ANOTHER process beside the daemon (TASKS #681: a write that raises no driver event; its output is not kept) |
        ("snap", k): k more DDM passes after the previous event, then the status document is copied into res["snaps"].
        res["term_end_s"]: seconds from the last SIGTERM event to the run's end (W1038)"""
        env = dict(os.environ, OUTLINES="100000", LOGLINES="100000", LOGW="100000")
        if qstrace:
            env["QSTRACE"] = "1"
            env["QSTRACE_QEMU"] = qstrace_qemu()
        if chained:
            env["NOSTATE_RESET"] = "1"
        if os.path.exists(self.log):
            os.unlink(self.log)
        if not chained:                                  # scenario-local device nodes (regular files) back to default
            for dname in ("sfp_eeprom0", "sfp_eeprom1", "optic0", "onu0"):
                open(os.path.join(self.R, "dev", dname), "ab").close()
            # run_sfp.sh restores only gpon/network: restore the config a D6 opt-in scenario changes, too
            shutil.copyfile(STOCK2_SFP_EEPROM,
                            os.path.join(self.R, "etc/config/sfp_eeprom"))
            shutil.copyfile(self.fwcfg, os.path.join(self.R, "etc/fw_env.config"))
            for extra in ("dev/i2c-0", "cfg/w472/canned/i2c.rc"):
                if os.path.lexists(os.path.join(self.R, extra)):
                    os.unlink(os.path.join(self.R, extra))
            # TASKS #550: a scenario's /sys/class/gpio (the dynamic-base layout of dm_230_*_dyn) never reaches the next one
            shutil.rmtree(os.path.join(self.R, "sys", "class", "gpio"), ignore_errors=True)
        stat_dir = os.path.join(self.R, "tmp", "run", "omci-ng")      # /var/run/omci-ng inside (var -> /tmp)
        # sfp_i2c.txpulse: the daemon's once-per-boot BOSA TX pulse marker (W545 F2), sfp_i2c.thr_restored: D31's once-per-boot
        # factory-threshold attempt, sfp_i2c.br: TASKS #623's per-boot record, sfp_i2c.hw_eeprom: the EEPROM-check record
        # (SFP-A0-CHIP, W847) — a non-chained scenario is a fresh boot
        for f in ("sfp_i2c.json", "sfp_i2c.env", "sfp_i2c.loaded", "sfp_i2c.txpulse", "sfp_i2c.thr_restored", "sfp_i2c.br",
                  "sfp_i2c.hw_eeprom", "sfp_i2c.handover"):
            if not chained and os.path.lexists(os.path.join(stat_dir, f)):
                os.unlink(os.path.join(stat_dir, f))
        t_start = HS.mono_ms()
        p = subprocess.Popen([os.path.join(self.W, "run_sfp.sh"), name, str(timeout), setup, "--"] + args,
                             stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=env)
        # W1056: the side's sfp_i2c process (its threads) + its tracer, 4 snaps a second. Only the daemon: every /proc open is
        # a traced syscall under suite_stamp's strace, and metering the whole tree (the setup's hundreds of short-lived
        # processes) loaded the tracer it measures — 64 hogs + strace: 53 of 61 dm rows cut by the timeout, 1 without a meter
        dmn = _Daemon(p.pid)
        meter = HS.Meter(period=0.25, relist=2.0).add_tasks_fn("side", dmn).start()
        done = []
        term_at = []
        snaps = []
        stop_live = []
        if live:                                     # live DDM: the laser temperature word moves every 0.3 s
            def changer():
                f = os.path.join(self.R, "cfg/w472/canned/4002cb03.bin")
                k = 0
                while p.poll() is None and not stop_live:
                    if os.path.exists(f):
                        with open(f + ".t", "wb") as h:
                            h.write(bytes([1, 0x30 + k % 32]))
                        os.replace(f + ".t", f)
                        k += 1
                    time.sleep(0.3)
            lt = threading.Thread(target=changer)
            lt.start()
        if events:
            def watcher():
                base_t = time.time()
                for n, act in events:
                    while time.time() - base_t < timeout - 0.5 and self.selects() < n and p.poll() is None:
                        time.sleep(0.05)
                    if act[0] == "tool":
                        subprocess.run(["python3", os.path.join(self.W, "eeprom_tool.py")] + act[1])
                    elif act[0] == "file":
                        with open(os.path.join(self.R, act[1]), "wb") as f:
                            f.write(act[2])
                    elif act[0] == "sig":
                        for pid in self.pids():
                            try:
                                os.kill(pid, act[1])
                            except ProcessLookupError:      # W1056: gone since pids() listed it (a loaded host)
                                pass
                        if act[1] == signal.SIGTERM:
                            term_at.append(time.time())
                    elif act[0] == "cli":                    # the one box path (image_box.run_root: qemu 34Kf, the
                        import image_box                     # sandbox's own /dev files, a teardown on any exit)
                        image_box.run_root(self.R, ["/opt/lantiq/bin/sfp_i2c"] + act[1], kill_after=max(5, timeout - 5),
                                           env={"PATH": "/usr/sbin:/usr/bin:/sbin:/bin", "HOME": "/root"}, host_devs=())
                    elif act[0] == "snap":
                        base_n = self.selects()
                        while time.time() - base_t < timeout - 0.5 and self.selects() < base_n + act[1] and p.poll() is None:
                            time.sleep(0.05)
                        try:
                            snaps.append(open(os.path.join(stat_dir, "sfp_i2c.json")).read())
                        except OSError:
                            snaps.append(None)
                    elif act[0] == "hold":                  # returns once the lock IS held (holdlock's marker), <= 5 s
                        mk = os.path.join(self.R, "tmp", "lock", "fw_printenv.lock.held")
                        if os.path.lexists(mk):
                            os.unlink(mk)                  # (a killed holder's)
                        subprocess.Popen(["python3", os.path.join(HERE, "holdlock.py"), self.R, str(act[1])])
                        for _ in range(100):
                            if os.path.exists(mk):
                                break
                            time.sleep(0.05)
                    done.append(act)
            t = threading.Thread(target=watcher)
            t.start()
        out, _ = p.communicate()
        t_end = time.time()
        t_stop = HS.mono_ms()
        meter.stop()
        if events:
            t.join()
        if live:
            stop_live.append(1)
            lt.join()
        o = os.path.join(self.W, "out", name)
        res = {"report": out.decode("latin1")}
        m = re.search(r"-> rc=(\d+)", res["report"])
        res["rc"] = int(m.group(1)) if m else None
        for k, suf in (("stdout", ".stdout"), ("stderr", ".stderr"), ("ioctl", ".ioctl.log"), ("stub", ".stub")):
            try:
                res[k] = open(o + suf, "rb").read().decode("latin1")
            except OSError:
                res[k] = ""
        res["inst0"] = open(o + ".inst0.bin", "rb").read()
        res["inst1"] = open(o + ".inst1.bin", "rb").read()
        res["env_before"] = parse_env(o + ".env_before.bin")
        res["env_after"] = parse_env(os.path.join(self.R, "dev/mtd1"))
        res["envraw_before"] = open(o + ".env_before.bin", "rb").read()
        res["envraw_after"] = open(os.path.join(self.R, "dev/mtd1"), "rb").read()
        try:
            res["syslog"] = open(os.path.join(self.R, "cfg/syslog.log"), errors="replace").read()
        except OSError:
            res["syslog"] = ""
        res["events_done"] = len(done)
        res["events_n"] = len(events)
        # W1056: the timeout, and how much of the sfp_i2c process's life it (+ its tracer) waited for a CPU / ran on one
        t0_ = dmn.found_ms if dmn.found_ms is not None else t_stop
        res["timeout_s"] = float(timeout)
        res["wait_s"] = HS.total(meter.life(t0_, t_stop)) / 1000.0
        res["cpu_s"] = HS.total(meter.life(t0_, t_stop, field="cpu"), ["side"]) / 1000.0
        res["late_ms"] = meter.meter_late_ms
        res["snaps"] = snaps
        res["term_end_s"] = t_end - term_at[-1] if term_at else None
        # TASKS #550: what reached /sys/class/gpio (export's last write, every gpioN/direction) — a file-backed sandbox
        g = os.path.join(self.R, "sys", "class", "gpio")
        res["gpio"] = {}
        if os.path.isdir(g):
            for n in sorted(os.listdir(g)):
                f = os.path.join(g, n, "direction") if n.startswith("gpio") and not n.startswith("gpiochip") else \
                    os.path.join(g, n) if n == "export" else None
                if f and os.path.isfile(f):
                    res["gpio"][n] = open(f, errors="replace").read()
        try:
            res["status"] = open(os.path.join(stat_dir, "sfp_i2c.json")).read()
            res["status_mode"] = os.stat(os.path.join(stat_dir, "sfp_i2c.json")).st_mode & 0o777
        except OSError:
            res["status"] = res["status_mode"] = None
        try:                                             # W922: ours' handover requests (sfp_io_fake.c sio_handover)
            res["handover"] = open(os.path.join(stat_dir, "sfp_i2c.handover")).read()
        except OSError:
            res["handover"] = ""
        return res


DG_THREAD_WRITE = re.compile(r"^pid=\d+ tid=(\d+) SFP1 cmd=82845300 \S+ ctrl\.len=\d+ count=1 start=231 ")
MAIN_229 = re.compile(r"^pid=\d+ tid=(\d+) SFP1 cmd=82845300 \S+ ctrl\.len=\d+ count=1 start=229 data=\[00\] ")


def dg_thread_canonical(lines):
    """#512 (2026-10-01): stock's daemon writes its start-up A2[231] from a THREAD ("dyinggaspOnInitializing", fn_4025c8,
    SPEC_SFP_I2C §4.1 step 5), started before the main thread's A2 writes (step 7); where that one line lands among the
    main thread's start-up writes is the scheduler's choice. Idle it lands right after A2[229] (the main thread's last
    step-7 write) — the place ours writes it inline; under load it landed before A2[126] (DATA: dm_status_loid, a
    parallel `make -k` sweep, 2026-10-01). The thread's line (tid != the main thread's) is moved to that canonical place;
    the main thread's lines, a host-commanded A2[231] (cmd_231 runs in the main loop) and every line of a single-threaded
    log (ours) keep their order. A thread write that never came stays missing (run_scenario re-runs that pair).
    W837 (2026-10-21): WHICH line is the start-up thread's is decided by the THREAD, not by counting A2[231] writes. Until W837 the
    rule was "exactly one non-main A2[231] write in the log": dm_231_05's host write of an invalid value makes stock restore A2[231]
    from ANOTHER thread (DATA, stock's ioctl log: tid 4 writes the start-up ff, tid 45 does `ONU cmd=40140308` then writes ff
    again), so that row had two, was never canonicalised, and went UNEXPECTED whenever load moved the start-up write (the
    2026-10-20 behaviour run: stock's tid-4 line before A2[126]). The start-up thread is the FIRST non-main tid in the log
    (it is started before the main thread's A2 writes; a host command's thread is created seconds later), and it logs exactly
    one line, its A2[231] write. Anything else (that thread logged more, or its first line is not that write: it never ran
    and a later thread came first) is left as it is — UNEXPECTED, as before."""
    if not lines:
        return lines
    m0 = re.match(r"^pid=\d+ tid=(\d+) ", lines[0])
    if not m0:
        return lines
    main = m0.group(1)
    tids = [(i, m.group(1)) for i, l in enumerate(lines) for m in [re.match(r"^pid=\d+ tid=(\d+) ", l)] if m and m.group(1) != main]
    if not tids:
        return lines
    i0, t0 = tids[0]
    if not DG_THREAD_WRITE.match(lines[i0]) or sum(1 for _, t in tids if t == t0) != 1:
        return lines
    th = [i0]
    moved = lines[th[0]]
    rest = lines[:th[0]] + lines[th[0] + 1:]
    at = [i for i, l in enumerate(rest) if MAIN_229.match(l) and MAIN_229.match(l).group(1) == main]
    if not at:
        return lines
    return rest[:at[0] + 1] + [moved] + rest[at[0] + 1:]


# TASKS #546 PHASE 2 (W652): ours' once-per-DDM-pass drain of the read-presence bitmap (both minors). Stock never issues
# rd_get (SPEC_SFP_I2C §2.2: its only caller is mode 1 of fn_404910, which the daemon never passes), so the lines are dropped
# from the comparison and rd_drain_check holds them to their exact shape and cadence instead.
RD_DRAIN = re.compile(r"^SFP[01] cmd=c2845307 nr=7\(rd_get\) ctrl\.len=644 count=256 start=0 -> rc=0 out=\[")
RD_LINE = re.compile(r"SFP([01]) cmd=c2845307 nr=7\(rd_get\) ctrl\.len=(\d+) count=(\d+) start=(\d+) -> rc=(-?\d+)")


def rd_drains(res):
    """ours' rd_get lines: [(minor, [0/1 x 256])] in log order; None if a c2845307 line has another shape"""
    out = []
    for l in res["ioctl"].splitlines():
        if "cmd=c2845307" not in l:
            continue
        m = RD_LINE.search(l)
        if not m or m.group(2, 3, 4, 5) != ("644", "256", "0", "0"):
            return None
        o = re.search(r"out=\[([0-9a-f ]*)\]", l)
        bits = [int(x, 16) for x in o.group(1).split()] if o else []
        if len(bits) != 256:
            return None
        out.append((int(m.group(1)), bits))
    return out


def rd_drain_check(st, ou):
    """W652, every daemon row: stock issued no rd_get; ours exactly one per minor per DDM pass (the PLOAM-state read starts
    each pass), all of the declared shape"""
    s_n = st["ioctl"].count("cmd=c2845307")
    d = rd_drains(ou)
    passes = ou["ioctl"].count("ONU cmd=400c0604")
    if d is None:
        return False, "W652: an ours rd_get line of another shape (want count 256, start 0, rc 0, 256 reply bytes)"
    n0, n1 = sum(1 for m, _ in d if m == 0), sum(1 for m, _ in d if m == 1)
    ok = s_n == 0 and passes >= 1 and n0 == n1 == passes
    return ok, "W652 drains: stock %d (want 0), ours A0 %d A2 %d per %d DDM passes" % (s_n, n0, n1, passes)


# TASKS #624 (SFP-WP): ours' daemon's write-protect read-back (both minors, at start and on SIGHUP) — declared like W652's drain
WP_READ = re.compile(r"^SFP[01] cmd=c284530a nr=10\(wp_mask_get\) ctrl\.len=644 count=256 start=0 -> rc=0$")


def wp_read_check(st, ou):
    """#624, every daemon row: stock issued no wp_mask_get; ours an even number >= 2 (both minors, at start and per SIGHUP),
    every one of WP_READ's shape"""
    s_n = st["ioctl"].count("cmd=c284530a")
    lines = [re.sub(r"^pid=\d+ tid=\d+ ", "", l) for l in ou["ioctl"].splitlines() if "cmd=c284530a" in l]
    shaped = all(WP_READ.match(l) for l in lines)
    ok = s_n == 0 and len(lines) >= 2 and len(lines) % 2 == 0 and shaped
    return ok, "#624 wp read-backs: stock %d (want 0), ours %d (want even >= 2), shape %s" % (s_n, len(lines), shaped)


# W1244 (SFP-A0-SRC): ours' daemon reads the A0h address once per SIGHUP (sfp_i2c.c sfp_a0_source_live: sfp_eeprom.default.a0_source
# applied at once) — the SFP0 addr_get AFTER the start-up one; declared like the two above, a0src_read_check pins it to the SIGHUPs
A0_ADDR_GET = re.compile(r"^SFP0 cmd=40015303 nr=3\(addr_get\) ")


def a0src_later_reads(text):
    """the SFP0 addr_get lines after the first (the daemon's start-up read), pid/tid prefix dropped"""
    lines = [l for l in (re.sub(r"^pid=\d+ tid=\d+ ", "", x) for x in text.splitlines()) if A0_ADDR_GET.match(l)]
    return lines[1:]


def a0src_read_check(st, ou):
    """W1244, every daemon row: stock reads the A0h address at start only; ours once more per SIGHUP it logged ("SIGHUP: host
    boot-env writes", one line per SIGHUP) — and no more"""
    s_n, o_n = len(a0src_later_reads(st["ioctl"])), len(a0src_later_reads(ou["ioctl"]))
    hups = ou.get("syslog", "").count("SIGHUP: host boot-env writes")
    return s_n == 0 and o_n == hups, "W1244 A0h source reads: stock %d (want 0), ours %d per %d SIGHUP" % (s_n, o_n, hups)


# W1455 part EE2 (DEVIATIONS §B B70): ours' EEPROM monitor stores what the module serves as env sfp_snapshot (sfp_i2c.c
# sfp_snapshot_sync: the A0h 256-byte and A2h 128-byte reads from 0 below, one env write when the value changes, a NOTICE line per
# write) — the one write every daemon row of ours may add; declared like the three above: norm_ioctl drops the reads, the env, its
# bytes and the write count are compared without the variable, and snap_check holds ours to the format and stock to none of it
SNAP_READ = re.compile(r"^SFP0 cmd=c2845301 .*count=256 start=0 |^SFP1 cmd=c2845301 .*count=128 start=0 ")
SNAP_VAR = "sfp_snapshot"


def snap_writes(res):
    """ours' snapshot writes in the run's last step: 1 when the variable moved between its env before and after (the monitor
    stores it once per start in these rows), else 0 — the step's own measure, where the syslog spans every step of a row"""
    b, a = res.get("env_before", (None,))[0], res.get("env_after", (None,))[0]
    if b is None or a is None:
        return 0
    return 1 if b.get(SNAP_VAR) != a.get(SNAP_VAR) else 0


def snap_env(env):
    """(the env dict, its data bytes) without sfp_snapshot"""
    kv, data = env[0], env[1]
    kv = None if kv is None else {k: v for k, v in kv.items() if k != SNAP_VAR}
    data = None if data is None else b"\0".join(e for e in data.split(b"\0") if not e.startswith(SNAP_VAR.encode() + b"="))
    return kv, data


def snap_check(st, ou):
    """W1455 EE2, every daemon row: stock never has the variable; ours' (when present) is 528 characters of base64 of the 396-byte
    format with a right CRC, and every declared read has its shape"""
    import base64
    s_kv = st["env_after"][0] or {}
    o_kv = ou["env_after"][0] or {}
    ok, why = SNAP_VAR not in s_kv, []
    v = o_kv.get(SNAP_VAR)
    if v is not None:
        try:
            b = base64.b64decode(v, validate=True)
            good = len(v) == 528 and len(b) == 396 and b[:5] == b"SFPS\x01" and \
                zlib.crc32(b[:392]) & 0xffffffff == int.from_bytes(b[392:], "big")
        except Exception:
            good = False
        ok = ok and good
        why.append("ours %s" % ("well formed" if good else "MALFORMED"))
    n = sum(1 for l in ou["ioctl"].splitlines() if SNAP_READ.match(re.sub(r"^pid=\d+ tid=\d+ ", "", l)))
    s_n = sum(1 for l in st["ioctl"].splitlines() if SNAP_READ.match(re.sub(r"^pid=\d+ tid=\d+ ", "", l)))
    ok = ok and s_n == 0
    lines = (ou.get("syslog", "") or "").count("EEPROM: snapshot stored") + (ou.get("syslog", "") or "").count("EEPROM: snapshot deleted")
    ok = ok and lines >= snap_writes(ou)                  # every write of this step said (the syslog spans the row's steps)
    return ok, "W1455 EE2 snapshot: stock %s, ours %s, %d write(s) in the step, %d said in the row, reads stock %d ours %d" % (
        "none" if SNAP_VAR not in s_kv else "PRESENT", "present" if v is not None else "none", snap_writes(ou), lines, s_n, n)


def wp_of(res, minor):
    """the driver's wp[] (struct sfp_i2c_instance +0x281, 256 B) of minor 0/1 after the run"""
    return res["inst%d" % minor][0x281:0x381]


def sdk_wp(minor):
    w = bytearray([0xFF] * 128 + [0] * 128)
    if minor == 1:
        w[110] = 0x87
    return bytes(w)


def norm_ioctl(text, daemon):
    out = []
    probes = 0
    lines = text.splitlines()
    if daemon:
        lines = dg_thread_canonical(lines)
    a0_reads = 0                                           # W1244: the SFP0 addr_gets seen so far (the first is the start-up's)
    raw = [re.sub(r"^pid=\d+ tid=\d+ ", "", l) for l in lines]
    for i, l in enumerate(raw):
        # ours: D8's A0-header probe (sfp_region_loaded, W488 F3) — the read, and when it OPENED /dev/sfp_eeprom0 for
        # it, that open and one matching close (dropped from the end below); nothing else is filtered by this rule
        if re.search(r"SFP0 cmd=c2845301 .*count=20 start=0 ", l):
            continue
        if l.startswith("open /dev/sfp_eeprom0 ") and i + 1 < len(raw) and \
                re.search(r"SFP0 cmd=c2845301 .*count=20 start=0 ", raw[i + 1]):
            probes += 1
            continue
        if " select " in l or l.startswith("select "):
            continue
        if l.startswith("SLEEP ms="):
            continue                                       # W1244: ours' gap after a failed EEPROM-check try (sfp_io.h
                                                           # sio_sleep_ms; stock never waits) — proc_enable_test's gap_* rows
        if daemon and RD_DRAIN.match(l):
            continue                                       # W652: ours' read-presence drain — declared, rd_drain_check
        if daemon and WP_READ.match(l):
            continue                                       # #624: ours' write-protect read-back — declared, wp_read_check
        if daemon and SNAP_READ.match(l):
            continue                                       # W1455 EE2: ours' snapshot reads — declared, snap_check
        if daemon and A0_ADDR_GET.match(l):
            a0_reads += 1
            if a0_reads > 1:
                continue                                   # W1244: ours' per-SIGHUP A0h address read — declared, a0src_read_check
        l = re.sub(r"-> (\d+)$", lambda m: "-> FD" if int(m.group(1)) >= 0 else m.group(0), l)
        l = re.sub(r"close fd=\d+", "close fd=FD", l)
        l = re.sub(r"(I2C cmd=00000720 arg=)[0-9a-f]{8}", r"\1STACKPTR", l)   # a stack address, differs per binary
        if daemon:
            if any(c in l for c in DDM_CMDS):
                continue
            if re.search(r"count=10 start=96 data|addr=110 val=00 mask=01|count=2 start=11[26] data", l):
                continue
            if re.search(r"SFP0 cmd=c2845301 .*count=128 start=0 |SFP1 cmd=c2845301 .*count=256 start=0 ", l):
                continue                                   # ours: the §9 status identity read
            if re.search(r"SFP1 cmd=c2845301 .*count=1 start=127 ", l):
                continue                                   # page read (stock re-reads it per wake-up)
            if re.search(r"SFP[01] cmd=c2845301 .*count=640 start=0 ", l):
                continue                                   # the SAVE's image read: stock one per host-write pass, ours
                                                           # one per D7 flush (writes and env are compared separately)
        out.append(l)
    for _ in range(probes):
        for j in range(len(out) - 1, -1, -1):
            if out[j] == "close fd=FD":
                del out[j]
                break
    return out


def idle_rate(res):
    """per DDM pass, from the QEMU_STRACE lines of the daemon (PID 1 in its namespace): all syscalls, and status-file
    renames. Passes are counted by the fakedev idle sleep (one nanosleep per select/poll wait); the first third is
    start-up and is skipped."""
    lines = [l for l in res["stderr"].splitlines() if re.match(r"^1 [a-z_0-9]+\(", l)]
    idx = [i for i, l in enumerate(lines) if l.startswith("1 nanosleep(")]
    if len(idx) < 8:
        return None
    a, b = idx[len(idx) // 3], idx[-2]
    n = len(idx[len(idx) // 3:-2])
    # W1455 EE2b: the monitor's stop stores a snapshot still waiting to settle (one env write, sfp_daemon.c) — the stop is not idle
    # cost: the window ends at the last pass before the first env lock taken after the start-up third (an idle row takes none)
    lk = next((i for i in range(a, b) if lines[i].startswith('1 open("/var/lock/fw_printenv.lock"')), None)
    if lk is not None:
        before = [i for i in idx if a <= i < lk]
        if len(before) < 6:
            return None
        b, n = before[-1], len(before) - 1
    win = lines[a:b]
    # isaves: fakedev's write-back of an instance file, ONE per fake SFP ioctl (fakedev.c sfp_ioctl -> isave) — W652's
    # chk_idle uses it to price ours' rd_get drains at the model's cost
    isaves = sum(l.startswith('1 open("/cfg/w472/state/inst') and "O_WRONLY" in l for l in win)
    # W1291 / W1298 §9: the driver's stats view (ours reads it once per status document: the engine's state, the banks, `loaded`)
    # — the syscalls spent on it (its open, reads and close; in the model also fakedev's loaded.bin), taken out by chk_idle as a
    # declared read: one per status document (<= 0.25 per idle pass), taken out whole like the declared ioctls — stock has no view
    view = 0
    vfd = set()
    for l in win:
        m = re.match(r'^1 open(?:at)?\((?:AT_FDCWD,)?"/cfg/w472/state/(?:vpe1_stats|loaded\.bin)",[^)]*\) = (-?\d+)', l)
        if m:
            view += 1
            if int(m.group(1)) >= 0:
                vfd.add(m.group(1))
            continue
        m = re.match(r"^1 (read|close)\((\d+)[,)]", l)
        if m and m.group(2) in vfd:
            view += 1
            if m.group(1) == "close":
                vfd.discard(m.group(2))
    nview = sum(1 for l in win if re.match(r'^1 open(?:at)?\((?:AT_FDCWD,)?"/cfg/w472/state/vpe1_stats"', l))
    return {"passes": n, "syscalls": len(win) / n, "renames": sum(l.startswith("1 rename(") for l in win) / n,
            "isaves": isaves / n, "view": view / n, "nview": nview / n}


def writes_raw(res):
    """every env write of one step (the flag's steps)"""
    b, a = res["env_before"][2], res["env_after"][2]
    if b is None or a is None:
        return None
    return (a - b) & 0xff


def writes(res):
    """the env writes of a run but ours' declared snapshot writes (W1455 EE2, snap_check): stock never makes one. A scenario's
    result carries run_side's sum over its tested steps (each step's writes() already); a step's own result is counted here"""
    if "writes" in res:
        return res["writes"]
    w = writes_raw(res)
    return None if w is None else w - snap_writes(res)


def decode_img(v):
    """stock's lenient decoder, enough for the property checks (exact version: sfp_img.c)"""
    import base64
    if v is None or "@" not in v:
        return None
    s = v[v.index("@"):].replace("@====@", "").replace("@", "")
    try:
        return base64.b64decode(s)[:640]
    except Exception:
        return None


# ------------------------------------------------------------------------------------------ W494 fixtures + probes
HERE = os.path.dirname(os.path.abspath(__file__))
HOLD = "python3 %s/holdlock.py $R %%d & sleep 0.5; " % HERE     # hold the sandbox's env lock (path-guarded)
VOLATILE = set(range(96, 106)) | {110, 111, 112, 113, 116, 117, 126, 127}   # the bytes the unit rewrites (F4)


def w862_only(st, ou):
    """W862 (r659 nosy F14): the two envs after the run differ ONLY in sfp_a2_info's run-time bytes (VOLATILE), and ours holds
    there exactly what the stored image held BEFORE the run — stock2 stores the live bytes at every save, ours keeps the stored
    ones (sfp_img_keep_stored_volatile), so the env changes only in bytes someone owns. Anything else stays UNEXPECTED."""
    ks, ko, kb = snap_env(st["env_after"])[0], snap_env(ou["env_after"])[0], ou["env_before"][0] or {}   # W1455 EE2
    if not ks or not ko or set(ks) != set(ko) or any(ks[k] != ko[k] for k in ks if k != "sfp_a2_info"):
        return False
    a, b, before = decode_img(ks.get("sfp_a2_info")), decode_img(ko.get("sfp_a2_info")), decode_img(kb.get("sfp_a2_info"))
    if not a or not b or not before or min(len(a), len(b), len(before)) < 640 or a == b:
        return False
    return all(a[i] == b[i] for i in range(640) if i not in VOLATILE) and all(b[i] == before[i] for i in VOLATILE)


BADCRC = ("python3 -c 'import sys\nf=open(sys.argv[1],\"r+b\")\nfor o in (0, 0x40000):\n f.seek(o); b=f.read(1); "
          "f.seek(o); f.write(bytes([b[0]^0xff]))' $R/dev/mtd1")          # both env copies' CRC wrong


def a2_default():
    d = open(STOCK, "rb").read()
    img = bytearray(640)
    img[0:384] = d[0x6a3c:0x6a3c + 384]                       # stock's built-in A2 (mkimg.py uses the same bytes)
    return img


def img_d(a2extra="", a0extra=""):
    """F10: a daemon fixture CONSISTENT with the live region the daemon makes of it — stored A2[95] = the CC_DMI
    `-d yes` computes (mkimg.py makes every sum right since W1238), A2[373] = 1 (the sandbox env has asc0=1) — so a flush
    compares what the host changed, not the fixture's own drift (W488: with the old fixture every first flush wrote, whatever
    the host did)."""
    return ('envset sfp_a2_info "$(img a2 sn=FAKE00000001 mode=2 pw=pw34567890 %s raw=373:01)"; '
            'envset sfp_a0_low_128 "$(img a0 vsn=FAKESN0001 %s)"' % (a2extra, a0extra))


# W1238 (SFP-CC, DEVIATIONS §G "the EEPROM serves correct checksums"): stock2 loads an image as it is — its built-in default A0
# carries CC_BASE / CC_EXT 00 / 00 and its default A2 CC_DMI ff, a stored image its own bytes — ours serves the same image with
# its checksums right. The declared difference: the EEPROM instances and the loads' data bytes differ ONLY at the checksum
# bytes (A0 63 / 95, A2 95), and ours holds there the sums of its own bytes (summed here).
CC_POS = {0: (63, 95), 1: (95,)}


def cc_right(d, minor):
    return d[95] == sum(d[64 if minor == 0 else 0:95]) & 0xff and (minor == 1 or d[63] == sum(d[0:63]) & 0xff)


def _cc(st, ou):
    bad = []
    for minor in (0, 1):
        k = "inst%d" % minor
        a, b = st[k][1:641], ou[k][1:641]
        diff = [i for i in range(min(len(a), len(b))) if a[i] != b[i]]
        if diff and (not set(diff) <= set(CC_POS[minor]) or not cc_right(b, minor)):
            bad.append("%s differs at %s, ours' sums right %s" % (k, diff[:8], cc_right(b, minor)))
    ls, lo = tcs_strip(norm_ioctl(st["ioctl"], False), True), tcs_strip(norm_ioctl(ou["ioctl"], False), False)   # W1291
    if len(ls) != len(lo):
        bad.append("ioctl: %d lines stock, %d ours" % (len(ls), len(lo)))
    else:
        rx = re.compile(r"^(SFP([01]) cmd=82845300 nr=0\(set\) ctrl\.len=\d+ count=(\d+) start=(\d+) data=\[)([0-9a-f ]*)(\].*)$")
        for x, y in zip(ls, lo):
            if x == y:
                continue
            mx, my = rx.match(x), rx.match(y)
            if not mx or not my or mx.group(1) != my.group(1) or mx.group(6) != my.group(6) or int(mx.group(4)):
                bad.append("ioctl line not a load differing in its data: %r" % y[:120])
                continue
            minor = int(mx.group(2))
            dx, dy = bytes.fromhex(mx.group(5)), bytes.fromhex(my.group(5))
            diff = [i for i in range(min(len(dx), len(dy))) if dx[i] != dy[i]]
            if len(dx) != len(dy) or not set(diff) <= set(CC_POS[minor]) or len(dy) < 96 or not cc_right(dy, minor):
                bad.append("SFP%d load data differs at %s" % (minor, diff[:8]))
    return not bad, "; ".join(bad) or "SFP-CC: only the checksum bytes differ, ours' are the sums of its bytes"


def _cc_stored_bad(st, ou):
    """a stored A0 whose CC_EXT is wrong (0xe0 over bytes that do not sum to it): stock serves 0xe0, ours the sum; neither writes
    the env; ours says it once in syslog"""
    ok, why = _cc(st, ou)
    s0, o0 = st["inst0"][1:641], ou["inst0"][1:641]
    line = ou.get("syslog", "").count("EEPROM A0h: the stored sfp_a0_low_128 has a wrong checksum (extended 0xe0 -> ")
    ok = ok and s0[95] == 0xe0 and not cc_right(s0, 0) and cc_right(o0, 0) and writes(ou) == 0 and line == 1
    return ok, why + "; stock serves CC_EXT 0x%02x, ours 0x%02x, ours' line x%d, ours' writes %s" % (s0[95], o0[95], line, writes(ou))


def status_of(res):
    import json
    try:
        return (json.loads(res["status"]) or {}).get("sfp_i2c") or {}
    except (TypeError, ValueError):
        return None


_QPIN = []


def qstrace_qemu():
    """the PINNED qemu-mips-static of the traced rows (port_scoping/scripts/qemu_strace_pin.sh --path): Arch's qemu 11.1.2 crashes in
    its own tracer on our daemon (2026-11-12). Missing or unverified = a BROKEN PROBE, never the host's qemu in its place."""
    if not _QPIN:
        top = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", ".."))
        r = subprocess.run([os.path.join(top, "port_scoping", "scripts", "qemu_strace_pin.sh"), "--path"], capture_output=True, text=True)
        if r.returncode != 0 or not os.access(r.stdout.strip(), os.X_OK):
            raise SystemExit("sbx_diff: BROKEN PROBE: the traced rows need the pinned qemu — run port_scoping/scripts/qemu_strace_pin.sh (%s)"
                             % r.stderr.strip()[:200])
        _QPIN.append(r.stdout.strip())
    return _QPIN[0]


def strace_opens(res, path):
    return sum(1 for l in res["stderr"].splitlines() if l.startswith('1 open("%s"' % path))


def ours_waited(ou):
    # omng_env.c lock_take's notice (TASKS #732: after 1000 ms of a real wait, naming the holder)
    return re.search(r"U-Boot environment lock \S+ held by .+ for \d+ ms already: waiting up to \d+ ms more", ou["syslog"]) is not None


# W1291 SFP-TC-SHARE (DEVIATIONS §G): ours' `-d yes` sets each bank from mod_sfp_i2c's census of the ROUTER's bus and never opens
# /dev/i2c-0 (the module's own GPIO 37/38 bus: the W684 / W842 / W1169 check, gone with W1291). In this sandbox no census is
# planted, so both banks LISTEN (0xd0 / 0xd1). Declared for every row whose TEST step runs `-d yes`: stock's i2c-0 check (its
# open, its I2C ioctls and close, its `[check_hw_eeprom:…]` stderr lines) is taken out of stock's side, every addr_set out of
# both (held to their own property: ours sets exactly SFP0 0xd0 then SFP1 0xd1, before any load), and the address byte of
# each instance (0x3C2) is compared apart. Everything else stays compared.
TCS_ADDR = re.compile(r"^SFP([01]) cmd=80015302 nr=2\(addr_set\) ctrl\.len=\d+ val=([0-9a-f]{2}) ")


def _dyes(step):
    return step[0] == "test" and "-d" in step[1] and step[1][step[1].index("-d") + 1:step[1].index("-d") + 2] == ["yes"]


def dyes_test(sc):
    """a TEST step of this row runs ours' `-d yes` (its banks then follow the census for the rest of the row)"""
    return any(_dyes(st) for st in sc["steps"] if st[1])


def dyes_last(sc):
    """the compared run (the last step) IS that `-d yes`: its addr_sets are in the compared stream"""
    return bool(sc["steps"]) and bool(sc["steps"][-1][1]) and _dyes(sc["steps"][-1])


def tcs_strip(lines, stock):
    """the declared class: addr_sets out of both sides, stock's i2c-0 check out of stock's, and the device opens / closes out of
    both (ours opens /dev/sfp_eeprom1 earlier, for its addr_set: where a descriptor is opened is not the behaviour compared)"""
    return [l for l in lines if not (TCS_ADDR.match(l) or l.startswith("open /dev/sfp_eeprom") or l == "close fd=FD"
                                     or (stock and (l.startswith("open /dev/i2c-0 ") or l.startswith("I2C cmd="))))]


def tcs_check(ou):
    """ours' addr_sets in a `-d yes` row: SFP0 0xd0 then SFP1 0xd1 (no census: LISTEN), before any load; no /dev/i2c-0"""
    raw = [re.sub(r"^pid=\d+ tid=\d+ ", "", l) for l in ou["ioctl"].splitlines()]
    sets = [(i, m.group(1), m.group(2)) for i, m in ((i, TCS_ADDR.match(l)) for i, l in enumerate(raw)) if m]
    first_load = next((i for i, l in enumerate(raw) if re.search(r"SFP[01] cmd=82845300 .*count=640 start=0 ", l)), len(raw))
    if any("/dev/i2c-0" in l or l.startswith("I2C cmd=") for l in raw):
        return False, "SFP-TC-SHARE: ours touched /dev/i2c-0"
    if [(m, v) for _, m, v in sets[:2]] != [("0", "d0"), ("1", "d1")] or sets[1][0] > first_load:
        return False, "SFP-TC-SHARE: ours' addr_sets %r (want SFP0 d0, SFP1 d1 before the first load)" % [(m, v) for _, m, v in sets]
    if ou["inst0"][0x3C2] != 0xD0 or ou["inst1"][0x3C2] != 0xD1:
        return False, "SFP-TC-SHARE: ours' banks %#x / %#x (want 0xd0 / 0xd1)" % (ou["inst0"][0x3C2], ou["inst1"][0x3C2])
    return True, "SFP-TC-SHARE: both banks LISTEN (no census), no i2c-0"


def masked(b):
    return b[:0x3C2] + b[0x3C3:] if len(b) > 0x3C2 else b


def img_br(lane=None, opt=None):
    """TASKS #623 (SFP-BR-LANE): a stored A0 like both MA5671A units' (DATA, their mtd1 dumps: byte 12 = 12, CC_BASE valid
    over it: mkimg.py makes every sum right — the sandbox's other fixtures keep the built-in default's 25, which this rule
    leaves alone), + env sgmii_mode and sfp_eeprom.default.a0_br_nominal when given (stock2's config: section `default` is
    the file's last)"""
    s = ('envset sfp_a2_info "$(img a2 sn=FAKE00000001 mode=2 pw=pw34567890)"; '
         'envset sfp_a0_low_128 "$(img a0 vsn=FAKESN0001 raw=12:0c)"')
    if lane is not None:
        s += "; envset sgmii_mode '%s'" % lane
    if opt is not None:
        s += "; printf \"\\toption a0_br_nominal '%s'\\n\" >> $R/etc/config/sfp_eeprom" % opt
    return s


def br_a0(res):
    """data[0..95] of the A0 instance (the fake device's state file: data[] at +1)"""
    return res["inst0"][1:97]


def chk_br(want):
    """TASKS #623: ours' EEPROM A0[12] = want, stock's = the stored 12, every other A0 byte equal, and ours' CC_BASE = stock's
    + (want - 12) — valid (= sum(A0[0..62]), computed here) wherever stock's is; a host write that left it wrong stays exactly
    as wrong — and the STORED image (the env) is the same for both: sbx_diff's `env` key, which no #623 row declares"""
    def f(st, ou):
        o, s = br_a0(ou), br_a0(st)
        valid = o[63] == sum(o[0:63]) & 0xff
        cc = o[63] == (s[63] + want - 12) & 0xff and (s[63] != sum(s[0:63]) & 0xff or valid)
        ok = o[12] == want and cc and s[12] == 12 and all(o[i] == s[i] for i in range(96) if i not in (12, 63))
        a0s = decode_img(envv(ou, "sfp_a0_low_128")) or b""
        ok = ok and len(a0s) > 63 and a0s[12] == 12
        return ok, "#623: EEPROM byte 12 ours %d (want %d) stock %d, ours CC_BASE ok %s (valid %s), stored byte 12 %r" % (
            o[12], want, s[12], cc, valid, a0s[12] if len(a0s) > 12 else None)
    return f


def chk_all(*fs):
    def f(st, ou):
        oks, notes = zip(*(g(st, ou) for g in fs))
        return all(oks), "; ".join(notes)
    return f


def chk_prop(fn, what):
    def f(st, ou):
        try:
            ok, note = fn(st, ou)
        except Exception as e:                                  # a probe that crashed measured nothing
            return False, "BROKEN PROBE %s: %r" % (what, e)
        return bool(ok), "%s: %s" % (what, note)
    return f


def _start_line(st_want, ou_want):
    """TASKS #617: the daemon's start line reads `st_want` (stock, uClibc "%f") and `ou_want` (ours, musl "%f") after "Start
    status monitoring for I2C: ", and the stdouts differ in nothing else (every other line identical, in order)"""
    pre = "Start status monitoring for I2C: "

    def f(st, ou):
        a, b = st["stdout"].split("\n"), ou["stdout"].split("\n")
        if len(a) != len(b):
            return False, "line counts %d/%d" % (len(a), len(b))
        d = [(x, y) for x, y in zip(a, b) if x != y]
        ok = pre + st_want in a and pre + ou_want in b and len(d) == (st_want != ou_want)
        return ok, "start lines %r / %r, differing lines %d" % ([x for x in a if x.startswith(pre)][:1],
                                                                [y for y in b if y.startswith(pre)][:1], len(d))
    return f


def _cold_word(raw):
    """SFP-SIGNED-TEMP (W1439 part SM): the daemon's DDM temperature of driver word `raw` under the default slope / offset
    (0.9211f / 2.1916f, sfp_daemon.c) is below 0 C: stock's A2[96..97] read 0x0000, ours the floor of the temperature x 256 as
    two's complement (the same double chain, sfp_flt.h sfp_ddm_temp); A2[112..113] / [116..117] differ in the temperature
    bits (0xC000) alone, each side's equal to SFF-8472's signed compare of its own word with the A2[0..7] limits both hold
    (judged only when one of them is not zero, sfp_img.c judged_mask); every other byte of instance 1 identical"""
    import math
    f32 = lambda b: struct.unpack(">f", struct.pack(">I", b))[0]
    d = ((raw - struct.unpack(">d", struct.pack(">Q", 0x4071126666666666))[0]) * f32(0x3f6bcd36) + f32(0x400c432d)) * 256.0
    want = 0x8000 if d <= -32768.0 else math.floor(d) & 0xffff

    def s16(x):
        return x - 0x10000 if x & 0x8000 else x

    def tflags(a2, w, warn):
        hi, lo = (a2[4] << 8 | a2[5], a2[6] << 8 | a2[7]) if warn else (a2[0] << 8 | a2[1], a2[2] << 8 | a2[3])
        if not any(a2[0:8]):
            return 0
        return (0x8000 if s16(hi) < s16(w) else 0) | (0x4000 if s16(w) < s16(lo) else 0)

    def f(st, ou):
        sa, oa = st["inst1"][1:257], ou["inst1"][1:257]
        sw, ow = sa[96] << 8 | sa[97], oa[96] << 8 | oa[97]
        off = [i for i in range(len(st["inst1"])) if st["inst1"][i] != ou["inst1"][i]]
        flags_ok = all(((sa[o] << 8 | sa[o + 1]) ^ (oa[o] << 8 | oa[o + 1])) & ~0xC000 == 0 and
                       (oa[o] << 8 | oa[o + 1]) & 0xC000 == tflags(oa, ow, o == 116) and
                       (sa[o] << 8 | sa[o + 1]) & 0xC000 == tflags(sa, sw, o == 116) for o in (112, 116))
        ok = d < 0 and sw == 0 and ow == want and sa[0:8] == oa[0:8] and flags_ok and \
            all(1 + 96 <= i <= 1 + 97 or i in (1 + 112, 1 + 113, 1 + 116, 1 + 117) for i in off)
        return ok, "temperature %.3f C: stock %04x, ours %04x (want %04x); flags stock %02x%02x/%02x%02x ours %02x%02x/%02x%02x; " \
            "differing instance-1 bytes %s" % (d / 256.0, sw, ow, want, sa[112], sa[113], sa[116], sa[117], oa[112], oa[113],
                                               oa[116], oa[117], [i - 1 for i in off][:8])
    return f


# F1 (W488): the env LOCK is held by another process — ours must wait like stock, not read "absent"
chk_lock_d = chk_prop(lambda st, ou: (bytes(ou["inst1"][1 + 233:1 + 241]) == b"FAKE\0\0\0\1" and ours_waited(ou),
                                      "ours A2 SN %r (want the env's FAKE..01, not the default ff..), waited=%s" % (
                                          bytes(ou["inst1"][1 + 233:1 + 241]), ours_waited(ou))), "F1 lock -d")
chk_lock_d_noewait = chk_prop(lambda st, ou: (bytes(ou["inst1"][1 + 233:1 + 241]) == b"FAKE\0\0\0\1" and ou["rc"] == 0,
                                             "ours A2 SN %r loaded from the env, rc %s" % (
                                                 bytes(ou["inst1"][1 + 233:1 + 241]), ou["rc"])), "overlapping copies: read")
chk_lock_g = chk_prop(lambda st, ou: (ou["stdout"] == "nSerial=FAKE00000001\n" and ours_waited(ou),
                                      "ours stdout %r waited=%s" % (ou["stdout"], ours_waited(ou))), "F1 lock -g")


def _lock_s(st, ou):
    a = a2_of(ou)
    ok = a is not None and a[233:241] == b"FAKE\0\0\0\1" and any(a[0:40]) and a[191:198] == b"newloid" and ours_waited(ou)
    return ok, "ours stored SN %r thresholds %s LOID %r waited=%s" % (
        None if a is None else bytes(a[233:241]), None if a is None else ("kept" if any(a[0:40]) else "ZERO"),
        None if a is None else bytes(a[191:198]), ours_waited(ou))


chk_lock_s = chk_prop(_lock_s, "F1 lock -s before load")


# F1: an env that cannot be read (both CRCs bad) — nothing loaded/printed/stored, rc 1, one stderr line
def _badcrc(kind):
    def f(st, ou):
        sets = "cmd=82845300" in ou["ioctl"]
        untouched = ou["envraw_after"] == ou["envraw_before"]
        said = "U-Boot environment unreadable" in ou["stderr"]
        ok = ou["rc"] == 1 and untouched and said
        if kind == "d":
            ok = ok and not sets and "cmd=82845300" in st["ioctl"]      # stock DID load (the path was reached)
        elif kind == "g":
            ok = ok and ou["stdout"] == ""
        return ok, "ours rc %s, driver set by ours %s (stock %s), env file untouched %s, stderr says so %s, stdout %r" % (
            ou["rc"], sets, "cmd=82845300" in st["ioctl"], untouched, said, ou["stdout"][:40])
    return f


# F3: a LOADED unit whose stored thresholds are zero saves normally (and D8 still refuses a truly unloaded one)
def _zero_thr(st, ou):
    s_ = status_of(ou) or {}
    a = a2_of(ou)
    live = bytes(ou["inst1"][1 + 128:1 + 256])
    ok = (a is not None and bytes(a[128:256]) == live and s_.get("thresholds_zero") is True and
          (s_.get("env") or {}).get("refused") == 0 and "was never loaded" not in ou["syslog"] and (writes(ou) or 0) >= 1)
    return ok, "ours writes %s, stored A2[128..255] == live %s, thresholds_zero %r, refused %r, D8 lines %d" % (
        writes(ou), a is not None and bytes(a[128:256]) == live, s_.get("thresholds_zero"),
        (s_.get("env") or {}).get("refused"), ou["syslog"].count("was never loaded"))


def _zero_thr_page(st, ou):
    s_ = status_of(ou) or {}
    ok = writes(ou) == 0 and "was never loaded" not in ou["syslog"] and (s_.get("env") or {}).get("refused") == 0 and (writes(st) or 0) >= 6
    return ok, "ours writes %s (stock %s), D8 lines %d, refused %r" % (writes(ou), writes(st), ou["syslog"].count("was never loaded"),
                                                                       (s_.get("env") or {}).get("refused"))


def _b2_setup(st, ou):
    """W1298 §8 B2: the monitor set the never-loaded EEPROM up (its line, A2h loaded whole) and refused nothing afterwards"""
    s_ = status_of(ou) or {}
    loads = [l for l in ou["ioctl"].splitlines() if re.search(r"SFP1 cmd=82845300 .*count=(\d+) start=0 ", l)
             and int(re.search(r"count=(\d+)", l).group(1)) >= 256]
    n8 = sum(1 for l in ou["syslog"].splitlines() if "was never loaded" in l)
    ok = "setting it up now" in ou["syslog"] and bool(loads) and n8 == 0 and not (s_.get("env") or {}).get("refused")
    return ok, "ours: the set-up line %s, A2h loads %d, D8 lines %d, refused %r" % (
        "setting it up now" in ou["syslog"], len(loads), n8, (s_.get("env") or {}).get("refused"))


def _s_zero_thr(st, ou):
    a = a2_of(ou)
    ok = "not loaded yet" not in ou["syslog"] and a is not None and a[191:198] == b"newloid" and writes(ou) == 1
    return ok, "ours patch-path line %s, stored LOID %r, writes %s" % ("not loaded yet" in ou["syslog"],
                                                                       None if a is None else bytes(a[191:198]), writes(ou))


# F2: the status A2[110] is the driver's A2[110]
def _a2_110(want_bits):
    def f(st, ou):
        s_ = status_of(ou)
        b = (s_ or {}).get("a2_110") or {}
        drv = ou["inst1"][1 + 110]
        ok = b.get("raw") == drv and b.get("data_not_ready") is False and all(b.get(k) is v for k, v in want_bits.items())
        return ok, "status a2_110 %r, driver A2[110] 0x%02x" % (b, drv)
    return f


# F5: a '"' in the GPON SN keeps the document valid JSON
def _sn_quote(st, ou):
    s_ = status_of(ou)
    sn = ((s_ or {}).get("identity") or {}).get("gpon_sn")
    return s_ is not None and sn == '"ABC00000001', "status parses %s, gpon_sn %r" % (s_ is not None, sn)


# F4 + F10: stored vs live differ only in the bytes the unit rewrites, and host-only bytes are persisted
def _fixture_consistent(st, ou):
    a = a2_of(ou)
    live = ou["inst1"][1:641]
    d = [i for i in range(640) if a is not None and a[i] != live[i] and i not in VOLATILE]
    return a is not None and not d, "ours stored-vs-live differences outside the unit-rewritten bytes: %s" % d[:12]


def _hostbytes(st, ou):
    a = a2_of(ou)
    ok = a is not None and a[118] == 0x08 and a[107] == 0x5a and writes(ou) == 1
    return ok, "ours writes %s, stored A2[118]=%s A2[107]=%s" % (writes(ou), None if a is None else hex(a[118]),
                                                                 None if a is None else hex(a[107]))


# TASKS #545 (W646): a host write into the threshold table (A2[0] = 0x60: temperature high alarm 0x5500 -> 0x6000) reaches the
# status `thresholds` at once (identity re-read after the write), and flag_table_current turns false — the daemon's flags keep
# comparing against the table it read at start (stock's cadence: A2[112..117] are the differential's business, not this check)
def _thr_hostwrite(st, ou):
    s_ = status_of(ou) or {}
    t = s_.get("thresholds") or {}
    ha = (t.get("temperature") or {}).get("high_alarm") or {}
    drv = ou["inst1"][1:41]
    rest_ok, rest_why = thr_matches(dict(t, flag_table_current=True), drv)   # every other level still = the driver's
    ok = (drv[0] == 0x60 and ha.get("raw") == 0x6000 and ha.get("value") == 96.0 and t.get("flag_table_current") is False
          and rest_ok)
    return ok, "driver A2[0]=0x%02x, temperature.high_alarm %r, flag_table_current %r, rest %s" % (
        drv[0], ha, t.get("flag_table_current"), rest_why)


# TASKS #681 (W1047 F1): the status `identity.auth_mode` follows the EEPROM's A2[232] when ANOTHER process — the sfp_i2c CLI
# (config_onu's credential set / clear) — writes it, which raises no driver event: the document one publish after the CLI (a
# publish is due within 5 DDM passes; the snap waits 6) and the stop's document carry the CLI's byte, and the document before
# the CLI carried the start value (the input moved). The driver must hold the CLI's byte (sfp_pw_write_mode's rule), else the
# row says so instead of judging the publisher.
def _auth_follow(start, want):
    def f(st, ou):
        docs = [status_of({"status": x}) if x else None for x in ou.get("snaps") or []]
        modes = [((d or {}).get("identity") or {}).get("auth_mode") if d is not None else "no document" for d in docs]
        fin = ((status_of(ou) or {}).get("identity") or {}).get("auth_mode")
        drv = ou["inst1"][1 + 232]
        ok = len(modes) == 2 and modes[0] == start and drv == want and modes[1] == want and fin == want
        return ok, ("auth_mode before the CLI %r (want %d), one publish after it %r (want %d), at the stop %r; the driver's "
                    "A2[232] %d (want %d: else the CLI's write did not land)") % (
                        modes[0] if modes else None, start, modes[1] if len(modes) > 1 else None, want, fin, drv, want)
    return f


# TASKS #546 PHASE 2 (W652): host READS (rd_flags bits, as the EEPROM engine sets them) reach the
# status buckets. The model below is computed from ours' OWN rd_get replies in the ioctl log (independent of sfp_rd.c): per
# bucket, the drains that saw a bit and the bits of the last drain; the union of the drained offsets must be exactly what was
# injected; ours' rd_flags end clear (drained), stock's keep every injected bit (stock never drains: the declared inst diff)
RD_INJ = {0: set(range(0, 96)), 1: set(range(0, 40)) | set(range(96, 106)) | {128, 200}}
I_RD = 0x3A1


def status_doc(ou):
    import json
    sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "common"))
    import status_check
    try:
        j = json.loads(ou["status"])
    except (TypeError, ValueError) as e:
        return None, ["status JSON invalid: %s" % e]
    return j, status_check.validate_text(ou["status"], "sfp_i2c")


def bits_of(flags32):
    return {i for i in range(256) if flags32[i >> 3] >> (i & 7) & 1}


def _rd_map(st, ou):
    j, errs = status_doc(ou)
    if j is None or errs:
        return False, "status %s" % errs[:2]
    hr = j["sfp_i2c"].get("host_reads") or {}
    d = rd_drains(ou) or []
    why = []
    for mi, key in ((0, "a0"), (1, "a2")):
        dm = [b for x, b in d if x == mi]
        union = {i for b in dm for i in range(256) if b[i]}
        if union != RD_INJ[mi]:
            why.append("%s drained %d offsets, injected %d" % (key, len(union), len(RD_INJ[mi])))
        m = hr.get(key) or {}
        if m.get("drains") != len(dm):
            why.append("%s.drains %r, log %d" % (key, m.get("drains"), len(dm)))
        for name, lo, hi in RD_BUCKETS[key]:
            seen = sum(1 for b in dm if any(b[lo:hi]))
            last = sum(dm[-1][lo:hi]) if dm else None
            got = m.get(name) or {}
            ls = got.get("last_seen_s")
            if got.get("drains_seen") != seen or got.get("present") != last or \
                    (seen and not (isinstance(ls, int) and 0 < ls <= j["updated_s"])) or (not seen and ls is not None):
                why.append("%s.%s %r, model seen %d last %r" % (key, name, got, seen, last))
        so, oo = bits_of(st["inst%d" % mi][I_RD:I_RD + 32]), bits_of(ou["inst%d" % mi][I_RD:I_RD + 32])
        if so != RD_INJ[mi] or oo:
            why.append("rd_flags %s: stock %d bits (want the %d injected), ours %d (want 0)" % (key, len(so), len(RD_INJ[mi]),
                                                                                                len(oo)))

        def mask(b):
            return b[:I_RD] + b[I_RD + 32:]
        if mask(st["inst%d" % mi]) != mask(ou["inst%d" % mi]):
            why.append("inst%d differs OUTSIDE rd_flags" % mi)
    ddm = ((hr.get("a2") or {}).get("ddm_status") or {}).get("drains_seen")
    if ddm != 2:
        why.append("a2.ddm_status.drains_seen %r (two separate injections: want 2)" % ddm)
    return not why, "; ".join(why) or "host_reads == the drain model, rd_flags drained (ours) / kept (stock), ddm seen twice"


# W652: /proc/driver/sfp_i2c/stats in the device model (/cfg/w472/state/vpe1_stats): the counter words become `vpe1`
VPE1_FMT = ("load_addr: 0x83f00000\nhook: 0x041101c5\nmagic: 0x53465043\nstate: present\nbusy_ticks: %d\ntxn: %d\nseq: %d\n"
            "consistent: yes\ncount_hz: 200000000\nloaded: 1 1\n")
# #535: the not-present case is our TC engine's view (its `engine:` line first) — the location still parses into `engine`
VPE1_NOT = ("engine: tc (TC2 on VPE1, shared with Linux CPU)\nload_addr: 0x83f00000\nsda_irq: 10\nsda_irqs: 0\n"
            "sda_rearms: 0\nstate: not present\nloaded: 1 1\n")


def _vpe1_present(st, ou):
    j, errs = status_doc(ou)
    if j is None or errs:
        return False, "status %s" % errs[:2]
    v = j["sfp_i2c"].get("vpe1")
    if not isinstance(v, dict):
        return False, "vpe1 %r" % (v,)
    dl = v.get("delta") or {}
    ms = dl.get("ms")
    ok = (v.get("present") is True and v.get("busy_ticks") == 50001000 and v.get("txn") == 25 and v.get("consistent") is True
          and v.get("count_hz") == 200000000 and dl.get("busy_ticks") == 50000000 and dl.get("txn") == 20 and
          isinstance(ms, int) and 2000 <= ms <= 9000 and dl.get("busy_permille") == 50000000 * 1000000 // (200000000 * ms))
    eng = j["sfp_i2c"].get("engine", "absent")
    ok = ok and eng is None                                   # #535: the vendor view has no `engine:` line -> null
    return ok, "vpe1 %r · engine %r" % (v, eng)


def _vpe1_not(st, ou):
    j, errs = status_doc(ou)
    if j is None or errs:
        return False, "status %s" % errs[:2]
    v = j["sfp_i2c"].get("vpe1")
    want = {"present": False, "busy_ticks": None, "txn": None, "consistent": None, "count_hz": None, "aways": None,
            "away_peak": None, "margin_min": None, "delta": None}
    eng = j["sfp_i2c"].get("engine", "absent")
    want_eng = {"kind": "tc", "tc": 2, "vpe": 1, "shared": True}
    return v == want and eng == want_eng, "vpe1 %r · engine %r" % (v, eng)


# F7: volatile-only host traffic costs no env load (strace: opens of /etc/fw_env.config) and no write
def _vol_burst(st, ou):
    loads = strace_opens(ou, "/etc/fw_env.config") - snap_writes(ou)     # W1455 EE2: a snapshot write's own load
    hw = sum(1 for l in ou["ioctl"].splitlines() if "nr=6(wr_get)" in l)
    ok = writes(ou) == 0 and 1 <= loads <= 2 and hw >= 15
    return ok, "ours env writes %s, env loads %d (start-up only: <= 2), host-write passes %d" % (writes(ou), loads, hw)


# F8: dying-gasp toggles are coalesced, the final value is stock's
def _dg_toggle(st, ou):
    fs, fo = envv(st, "nDyingGaspEnable"), envv(ou, "nDyingGaspEnable")
    cs = sum(1 for l in st["ioctl"].splitlines() if "cmd=80140307" in l)
    co = sum(1 for l in ou["ioctl"].splitlines() if "cmd=80140307" in l)
    ok = writes(ou) is not None and writes(ou) <= 2 and (writes(st) or 0) >= 5 and fs == fo and cs == co == 6
    return ok, "env writes stock %s ours %s (<= 2), final %r/%r, cfg_set %d/%d" % (writes(st), writes(ou), fs, fo, cs, co)


# F9: the stop flush costs ONE env load (plus the start-up one)
def _stop_flush(st, ou):
    loads = strace_opens(ou, "/etc/fw_env.config") - snap_writes(ou)     # W1455 EE2: a snapshot write's own load
    ok = loads == 2 and writes(ou) == 1
    return ok, "ours env loads %d (start 1 + stop flush 1), writes %s" % (loads, writes(ou))


# W1038: a save pending at SIGTERM under a held env lock — ours ends within SFP_STOP_LOCK_MS (+ the stop's own work), not
# the loop's 10-s wait, writes nothing and says the save was not stored
def _stop_locked(st, ou):
    t = ou.get("term_end_s")
    said = "stopping with an EEPROM save not stored" in ou["stderr"] + ou["stdout"] + ou.get("syslog", "")
    ok = t is not None and 2.5 <= t < 8.0 and said and writes(ou) == 0 and snap_env(ou["env_after"])[0] == snap_env(ou["env_before"])[0]
    return ok, "ours ended %s s after TERM (3-s lock wait), said %s, writes %s" % (
        "%.1f" % t if t is not None else "?", said, writes(ou))


# F11: the SIGUSR2 verbose dump covers 10 host-write passes, like stock
def _verbose(st, ou):
    a, b = st["stdout"].count("Check WR EEPROM"), ou["stdout"].count("Check WR EEPROM")
    return a == b == 10, "dumps stock %d ours %d" % (a, b)


# ------------------------------------------------------------------------------------------ scenarios
def S(name, steps, expect=None, check=None, daemon=False, timeout=25, events=(), **kw):
    d = dict(name=name, steps=steps, expect=expect or {}, check=check, daemon=daemon, timeout=timeout,
             events=events)
    d.update(kw)
    return d


def T(args, setup=""):
    return [("test", args, setup)]


def envv(res, k):
    kv = res["env_after"][0] or {}
    return kv.get(k)


def a2_of(res):
    return decode_img(envv(res, "sfp_a2_info"))


def chk_s2(st, ou):
    a2s, a2o = a2_of(st), a2_of(ou)
    ok = a2o is not None and any(a2o[0:40]) and (a2s is None or not any(a2s[0:40]))
    return ok, "stock stored thresholds %s, ours %s" % (
        "ZERO" if a2s is not None and not any(a2s[0:40]) else "kept", "kept" if a2o and any(a2o[0:40]) else "ZERO")


def chk_s2_a0(st, ou):
    s, o = decode_img(envv(st, "sfp_a0_low_128")), decode_img(envv(ou, "sfp_a0_low_128"))
    ok = o is not None and any(o[0:20]) and o[20:26] == b"Vendor" and s is not None and not any(s[0:20])
    return ok, "stored A0 header: stock %s, ours %s (+ field)" % ("ZERO" if s and not any(s[0:20]) else "kept",
                                                              "kept" if o and any(o[0:20]) else "ZERO")


def chk_boot(st, ou):
    ok1, n1 = chk_s2(st, ou)
    d = ou["inst1"][1:641]
    ok = ok1 and any(d[0:40]) and d[233:237] == b"HWTC" and d[232] == 2 and d[191:200] == b"ploampw12"
    return ok, n1 + "; ours after S62: thresholds %s, SN %r, mode %d" % ("kept" if any(d[0:40]) else "ZERO",
                                                                         d[233:237], d[232])


def chk_status(secrets):
    """§9 + #452: the omci-ng/1 envelope and v1 schema (src/common/status_check.py), the identity the host sees, the A2[0..39]
    threshold table the host reads (TASKS #545, W646: thr_matches against the driver's bytes), and none of the planted secrets. The document is kept in <work>/status/ for the three-producer check (test-status-json)."""
    def f(st, ou):
        import json
        sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "common"))
        import status_check
        if ou["status"] is None:
            return False, "no status file"
        try:
            j = json.loads(ou["status"])
        except ValueError as e:
            return False, "status JSON invalid: %s" % e
        errs = status_check.validate_text(ou["status"], "sfp_i2c", secrets)
        s = j.get("sfp_i2c") or {}
        ident = s.get("identity") or {}
        b110 = s.get("a2_110") or {}
        thr_ok, thr_why = thr_matches(s.get("thresholds"), ou["inst1"][1:41])
        rd_ok, rd_why = host_reads_idle(s, ou)
        ok = not errs and isinstance(s.get("ddm"), dict) and s.get("thresholds_zero") is False and \
            ident.get("gpon_sn") == "FAKE00000001" and st["status"] is None and \
            b110.get("raw") == ou["inst1"][1 + 110] and b110.get("data_not_ready") is False and thr_ok and rd_ok and \
            s.get("write_protect") == WP_OFF_STATUS and ou.get("status_mode") == 0o600  # F2, W646, W652, #624; W1038: gpon_sn secret
        if ok and STATUS_KEEP:
            os.makedirs(STATUS_KEEP, exist_ok=True)
            with open(os.path.join(STATUS_KEEP, "sfp_i2c.json"), "w") as h:
                h.write(ou["status"])
            with open(os.path.join(STATUS_KEEP, "sfp_i2c.canaries"), "w") as h:
                h.write("\n".join(secrets) + "\n")
        return ok, "status (mode %s): ddm=%s temp_c=%s gpon_sn=%s auth=%s a2_110=%s (driver %d) thresholds %s; %s; schema errors=%s" % (
            oct(ou["status_mode"]) if ou.get("status_mode") is not None else None,
            (s.get("ddm") or {}).get("raw"), (s.get("ddm") or {}).get("temp_c"), ident.get("gpon_sn"),
            ident.get("auth_mode"), b110.get("raw"), ou["inst1"][1 + 110], thr_why, rd_why, errs[:3])
    return f


# #624: what `write_protect` reads with the option absent on a fresh boot (no engine stats file in the sandbox: refusals null)
WP_OFF_STATUS = {"enabled": False, "sdk_set": False, "ranges": {"a0": [], "a2": []}, "more": False, "host_writes_refused": None}


def wp_status(res):
    return (status_of(res) or {}).get("write_protect")


def chk_help_text(st, ou):
    """W855: every option's row carries its own text — -r reads, -p and -X are listed, -1 is not shifted, no "(null)", no -0
    (W1352) — on stdout, rc 0"""
    o = ou["stdout"]
    ok = ou["rc"] == 0 and "(null)" not in o and "\n -r, --read-location\n\t\tprint the EEPROM" in o and "\n -p\n" in o and \
        "\n -X\n" in o and "\n -1, --byte-access (default)\n\t\t-r reads bytes" in o and "\n -0" not in o and not ou["stderr"]
    return ok, "ours rc %s, rows -r/-p/-X right and no (null): %s" % (ou["rc"], ok)


def chk_usage_error(word):
    """W855: a usage error — the bad argument named on stderr, the usage there too, nothing on stdout, exit 2"""
    def f(st, ou):
        ok = ou["rc"] == 2 and word in ou["stderr"] and "usage: sfp_i2c" in ou["stderr"] and not ou["stdout"]
        return ok, "ours rc %s (want 2), %r named on stderr %s, stdout empty %s" % (ou["rc"], word, word in ou["stderr"],
                                                                                  not ou["stdout"])
    return f


def chk_wp_cli(want0, want1, rc=0, stderr_has=None):
    """#624: ours' -p acted — the driver's wp[] of both minors as wanted (bytes), stock's untouched (all zero), ours' rc"""
    def f(st, ou):
        ok = wp_of(ou, 0) == want0 and wp_of(ou, 1) == want1 and not any(wp_of(st, 0)) and not any(wp_of(st, 1)) and \
            ou["rc"] == rc and (stderr_has is None or stderr_has in ou["stderr"])
        return ok, "ours wp A0 %s A2 %s (want %s/%s), stock all zero %s, rc %s (want %s)" % (
            wp_runs(wp_of(ou, 0)), wp_runs(wp_of(ou, 1)), wp_runs(want0), wp_runs(want1),
            not any(wp_of(st, 0)) and not any(wp_of(st, 1)), ou["rc"], rc)
    return f


def wp_runs(w):
    out, i = [], 0
    while i < 256:
        if not w[i]:
            i += 1
            continue
        j = i
        while j + 1 < 256 and w[j + 1] == w[i]:
            j += 1
        out.append("%d-%d:%02x" % (i, j, w[i]))
        i = j + 1
    return ",".join(out) or "-"


RD_BUCKETS = {"a0": (("identity", 0, 128), ("vendor", 128, 256)),
              "a2": (("thresholds", 0, 96), ("ddm_status", 96, 128), ("upper", 128, 256))}


def host_reads_idle(s, ou):
    """W652 with the STOCK firmware model (nothing sets rd_flags): both minors drained, every bucket 0, never seen; the drain
    count is the number of ours' drains in the ioctl log at the time of the last status write (<= the log's count); `vpe1` is
    null (the sandbox has no /proc/driver/sfp_i2c/stats)"""
    hr = s.get("host_reads")
    d = rd_drains(ou) or []
    if not isinstance(hr, dict):
        return False, "host_reads %r" % (hr,)
    for mi, key in ((0, "a0"), (1, "a2")):
        m = hr.get(key)
        n = sum(1 for x, _ in d if x == mi)
        if not isinstance(m, dict) or not (1 <= m.get("drains", 0) <= n):
            return False, "host_reads.%s %r (ours drained %d times)" % (key, m, n)
        for name, _, _ in RD_BUCKETS[key]:
            b = m.get(name) or {}
            if b != {"present": 0, "drains_seen": 0, "last_seen_s": None}:
                return False, "host_reads.%s.%s %r" % (key, name, b)
    if s.get("vpe1", "ABSENT") is not None:
        return False, "vpe1 %r (no stats file in the sandbox: want null)" % (s.get("vpe1", "ABSENT"),)
    return True, "host_reads idle (a0 %d / a2 %d drains), vpe1 null" % (hr["a0"]["drains"], hr["a2"]["drains"])


THR_Q = ("temperature", "vcc", "tx_bias", "tx_power", "rx_power")
THR_L = ("high_alarm", "low_alarm", "high_warning", "low_warning")


def thr_matches(t, a2_0_39):
    """TASKS #545 (W646): the status `thresholds` against the DRIVER's A2[0..39] (the bytes the host reads): every raw word,
    the decoded value (temperature signed / 256 to 2 decimals, Vcc / 10000, bias x 0.002, power / 10), dBm within 0.005 of
    the exact 10*log10 (null at 0), and flag_table_current (the daemon read the same table at start)"""
    import math
    if not isinstance(t, dict):
        return False, "absent/null"
    if t.get("flag_table_current") is not True:
        return False, "flag_table_current %r" % t.get("flag_table_current")
    for q, qn in enumerate(THR_Q):
        for k, ln in enumerate(THR_L):
            w = a2_0_39[q * 8 + k * 2] << 8 | a2_0_39[q * 8 + k * 2 + 1]
            e = ((t.get(qn) or {}).get(ln)) or {}
            want = (round(((w - 65536) if w >= 32768 else w) / 256, 2), w / 10000, w * 0.002, w / 10, w / 10)[q]
            if e.get("raw") != w or not isinstance(e.get("value"), (int, float)) or abs(e["value"] - want) > 0.0051:
                return False, "%s.%s %r, driver word %d" % (qn, ln, e, w)
            if q >= 3:
                d = e.get("dbm", "ABSENT")
                if (w == 0) != (d is None) or (w and abs(d - 10 * math.log10(w / 10000)) > 0.0051):
                    return False, "%s.%s dbm %r, driver word %d" % (qn, ln, d, w)
    return True, "== driver A2[0..39]"


STATUS_KEEP = None       # set by --keep-status: where chk_status copies a passing document (test-status-json)


def chk_writes(ws_want, wo_want):
    def f(st, ou):
        ws, wo = writes(st), writes(ou)
        return (ws == ws_want and wo == wo_want), "env writes stock %s (want %d) ours %s (want %d)" % (ws, ws_want, wo, wo_want)
    return f


# W652: what ONE fake SFP ioctl costs in the sandbox (fakedev.c sfp_ioctl: lhdr getpid+gettid, iload open/read/close, isave
# open/write/close, lflush open/write/close = 11 syscalls; + W1161's flock LOCK_EX / LOCK_UN around iload..isave, which keeps a
# host write eeprom_tool.py injects from being overwritten by the ioctl's stale copy = 13) against the ONE ioctl(2) it stands for
# on the unit
FAKE_SFP_IOCTL_SYSCALLS = 13


ID_READ = re.compile(r"SFP0 cmd=c2845301 .*count=128 start=0 |SFP1 cmd=c2845301 .*count=256 start=0 ")


def chk_idle(st, ou):
    """ours' syscalls per pass, WITHOUT its declared extra ioctls, <= stock's + 2.0 (one poll() fakedev cannot intercept +
    <= 0.2 status writes x 4). The declared ioctls: W652's rd_get drains (2 per pass) and TASKS #681's identity re-read (2 per
    status document, <= 0.4 per idle pass; the start-up pair is not counted) — 1 ioctl(2) each on the unit, while the model
    spends 11 syscalls on each, so they are taken out whole and reported. Only those are taken out: the extra fake SFP ioctls
    per pass (isave count, ours - stock) must equal ours' rd_get + identity-read lines per pass, else the check fails (a new
    ioctl, or the pricing broke)"""
    rs, ro = idle_rate(st), idle_rate(ou)
    if rs is None or ro is None:
        return False, "BROKEN PROBE: too few passes (stock %r ours %r)" % (rs, ro)
    d = rd_drains(ou) or []
    passes_log = ou["ioctl"].count("ONU cmd=400c0604")
    rd_pp = len(d) / passes_log if passes_log else 0.0
    n_id = lambda r: sum(1 for l in r["ioctl"].splitlines() if ID_READ.search(l))
    id_pp = max(0, n_id(ou) - n_id(st) - 2) / passes_log if passes_log else 0.0
    # W1455 EE2b: the snapshot's two reads per status document while a new value waits to settle (30 s after a change; the
    # whole run here: no stored snapshot, and the run is shorter than the settle time) — declared like the identity re-reads
    sn_pp = sum(1 for l in ou["ioctl"].splitlines() if SNAP_READ.match(re.sub(r"^pid=\d+ tid=\d+ ", "", l))) / passes_log \
        if passes_log else 0.0
    extra = ro["isaves"] - rs["isaves"]
    if abs(extra - rd_pp - id_pp - sn_pp) > 0.15:
        return False, ("W652/#681/EE2b pricing: ours makes %.2f more fake SFP ioctls per pass than stock, its rd_get lines are %.2f, "
                       "its identity re-reads %.2f and its snapshot reads %.2f per pass") % (extra, rd_pp, id_pp, sn_pp)
    adj = ro["syscalls"] - extra * FAKE_SFP_IOCTL_SYSCALLS - ro["view"]      # the stats view: a declared read (see idle_rate)
    ok = adj <= rs["syscalls"] + 2.0 and ro["renames"] <= 0.25 and abs(ro["passes"] - rs["passes"]) <= 3 and ro["nview"] <= 0.25
    return ok, ("per pass: syscalls stock %.1f ours %.1f (%.1f without its %.2f declared ioctls: %.2f rd_get drains + %.2f "
                "identity re-reads + %.2f snapshot reads, 1 syscall each on the unit; the stats view %.2f reads per pass (<= 0.25, one /proc read each "
                "on the unit, %.2f syscalls in the model) taken out too; bound +2.0), "
                "status writes ours %.2f (<= 0.25), passes %d/%d") % (rs["syscalls"], ro["syscalls"], adj, extra, rd_pp, id_pp, sn_pp,
                                                                      ro["nview"], ro["view"], ro["renames"], rs["passes"],
                                                                      ro["passes"])


def chk_s7(n):
    def f(st, ou):
        s = st["inst1"][1 + 233:1 + 241]
        o = ou["inst1"][1 + 233:1 + 241]
        ok = s[:n] == o[:n] and o[n:4] == b"\0" * (4 - n) and s[n:4] != o[n:4]
        return ok, "SN bytes stock %s (read past the %d-char string) ours %s" % (s.hex(), n, o.hex())
    return f


def chk_s18(st, ou):
    return ("nSerial" in (st["env_before"][0] or {}) and envv(st, "nSerial") is None and
            envv(ou, "nSerial") is not None), "nSerial stock %r ours %r" % (envv(st, "nSerial"), envv(ou, "nSerial"))


# S19 (W523): -g never deletes nPassword. Stock deleted it whenever the stored A2's auth mode (A2[232]) is not 2 (the PLOAM
# password field); ours keeps it byte-identical there (since W922 ours' -g writes no env at all: chk_w922). So the row keeps
# measuring the hazard it exists for, stock must be SEEN deleting nPassword.
def chk_s19(st, ou):
    a2 = a2_of(ou)
    mode = a2[232] if a2 is not None and len(a2) > 232 else None
    ob, oa = ou["env_start"][0] or {}, ou["env_after"][0] or {}
    sb, sa = st["env_start"][0] or {}, st["env_after"][0] or {}
    kept = ob.get("nPassword") is not None and oa.get("nPassword") == ob.get("nPassword")
    stock_deleted = sb.get("nPassword") is not None and sa.get("nPassword") is None
    ok = mode != 2 and kept and stock_deleted
    return ok, "mode %s: ours kept nPassword %s; stock deleted it %s" % (mode, kept, stock_deleted)


# W922 (TASKS #657 D2 step 2; the docstring): ours' -g writes no env — the four anchors are config_onu's. Ours' anchors stay as the
# row's start left them, stock is SEEN mirroring at least one (else the row no longer measures the difference), and with
# others=True (a -g-only row) every other key is stock's.
MIRROR = ("nSerial", "nPassword", "omci_loid", "omci_lpwd")


def chk_w922(others=True):
    def f(st, ou):
        ob, oa = ou["env_start"][0] or {}, ou["env_after"][0] or {}
        sb, sa = st["env_start"][0] or {}, st["env_after"][0] or {}
        moved = [k for k in MIRROR if oa.get(k) != ob.get(k)]
        stock = [k for k in MIRROR if sa.get(k) != sb.get(k)]
        diff = sorted(k for k in set(sa) | set(oa) if k not in MIRROR and k != SNAP_VAR and sa.get(k) != oa.get(k)) \
            if others else []
        return not moved and bool(stock) and not diff, ("W922: ours' anchors moved %s (want none); stock mirrored %s; other keys "
                                                       "differing from stock %s" % (moved, stock, diff))
    return f


# TASKS #586 (W751): the auth mode A2[232] an EMPTY LOID / LOID password write leaves (sfp_img.h sfp_loid_write_mode). Stock sets 1
# for any value; ours ends in the mode the remaining credentials name. Checked in BOTH places ours holds it — the device (inst1)
# and the stored image (env sfp_a2_info) — plus A2[191..200] when the row names the password bytes; stock must be SEEN ending in
# mode 1 (else the row no longer measures the difference it declares).
def chk_586(want, pw=None, stock=1, device=True):
    """device=False: the EEPROM was not loaded (S2/D8) — the stored image is the one that counts, the driver region is unloaded"""
    def f(st, ou):
        a2, dev = a2_of(ou), ou["inst1"][1:]
        sa2 = a2_of(st)
        smode = sa2[232] if sa2 is not None and len(sa2) > 232 else None
        got = (a2[232] if a2 is not None and len(a2) > 232 else None, dev[232] if len(dev) > 232 else None)
        ok = (got == (want, want) if device else got[0] == want) and smode == stock
        if pw is not None:
            ok = ok and a2 is not None and a2[191:201] == pw and (dev[191:201] == pw or not device)
        return ok, "ours mode stored/device %s (want %d)%s; stock %s (want %s)" % (
            got, want, "" if pw is None else ", A2[191..200] %s" % ("as wanted" if ok else "WRONG"), smode, stock)
    return f


# W523: the four variables no path may delete (omng_envguard.h) survive the whole scenario in OURS
PROTECTED = ("nPassword", "nSerial", "goi_config", "ethaddr")


def chk_protected(also=(), stock_loses=()):
    def f(st, ou):
        ob, oa = ou["env_start"][0] or {}, ou["env_after"][0] or {}
        sb, sa = st["env_start"][0] or {}, st["env_after"][0] or {}
        lost = [k for k in PROTECTED if ob.get(k) != oa.get(k)]
        want = [(k, v, oa.get(k)) for k, v in also if oa.get(k) != v]
        miss = [k for k in stock_loses if not (sb.get(k) and sa.get(k) is None)]
        ok = not lost and not want and not miss
        return ok, "ours changed %s (want none); ours wrong %s; stock kept %s (want deleted: %s)" % (
            lost, want, miss, list(stock_loses))
    return f


# the setup snippet runs in run_sfp.sh on the HOST side: every path is under the sandbox root "${R:?}" (never a bare /sys)
GPIO_DYN_SH = ('G="${R:?}/sys/class/gpio"; for s in 0:512:15 1:552:14 2:527:25 3:566:26 4:592:25; do '
               'b=${s%%:*}; r=${s#*:}; base=${r%%:*}; n=${r#*:}; mkdir -p "$G/gpiochip$base"; '
               'echo "gpio$b" > "$G/gpiochip$base/label"; echo "$base" > "$G/gpiochip$base/base"; '
               'echo "$n" > "$G/gpiochip$base/ngpio"; done; mkdir -p "$G/gpio514"; : > "$G/gpio514/direction"; : > "$G/export"')


def chk_gpio_dyn(st, ou):
    """#550: ours put SoC pin 2 on gpiolib line 514 (export + direction in); stock's "2" reached no line"""
    g = ou.get("gpio", {})
    ok = g.get("export") == "514\n" and g.get("gpio514") == "in\n" and "gpio2" not in g
    return ok, "ours /sys/class/gpio %s; stock %s" % (g, st.get("gpio", {}))


IDENT_NAMES = ("nSerial", "ploam_password", "omci_loid", "omci_lpwd", "equipment_id", "vendor_id")


def ident_changed(a, b):
    """W922: the identity fields of the stored A2 image `a` that `b` changes (sfp_img.h sfp_ident_changed, modelled here)"""
    m = set()
    if a[233:241] != b[233:241]:
        m.add("nSerial")
    mode = a[232] != b[232]
    if b[232] == 2 and (mode or a[191:201] != b[191:201]):
        m.add("ploam_password")
    if b[232] == 1 and (mode or a[191:215] != b[191:215]):
        m.add("omci_loid")
    if b[232] == 1 and (mode or a[215:227] != b[215:227]):
        m.add("omci_lpwd")
    if a[512:532] != b[512:532]:
        m.add("equipment_id")
    if a[532:536] != b[532:536]:
        m.add("vendor_id")
    return m


def host_touched(sc):
    """the identity fields the row's host writes could change (A2 page 0 offsets; a page select reaches 512..535)"""
    m = set()
    for _, ev in sc.get("events", []):
        if ev[0] != "tool" or ev[1][0] != "hostwrite" or ev[1][1] != "%A2%":
            continue
        o, n = int(ev[1][2]), len(ev[1][3]) // 2
        r = set(range(o, o + n))
        if r & set(range(191, 227)) or 232 in r:
            m |= {"ploam_password", "omci_loid", "omci_lpwd"}
        if r & set(range(233, 241)):
            m.add("nSerial")
        if 127 in r or r & set(range(128, 256)) - set(range(191, 241)):
            m |= {"equipment_id", "vendor_id"}
    return m


def handover_check(sc, st, ou):
    """every daemon row: the fields ours handed over == the identity fields its run changed in the stored A2 image; stock none.
    A row whose daemon stored the image MORE than once is seen only at its ends (an intermediate save's change may be undone by
    a later one): there the handover must name every field that changed end to end, and nothing the row's host writes could
    not have changed (host_touched) — such a row pins its exact handover with chk_handover. A row with a "cli" event (#681): the
    CLI stored its own change, so the daemon has nothing to hand over (want none)."""
    a = decode_img((ou["env_before"][0] or {}).get("sfp_a2_info"))
    b = decode_img((ou["env_after"][0] or {}).get("sfp_a2_info"))
    want = ident_changed(a, b) if a is not None and b is not None and len(a) >= 640 and len(b) >= 640 else set()
    if any(ev[0] == "cli" for _, ev in sc.get("events", [])):
        want = set()
    got = set(x for l in ou.get("handover", "").split() for x in l.split(",") if x)
    w = writes(ou)
    if w is not None and w > 1:
        ok = want <= got <= want | host_touched(sc)
    else:
        ok = got == want
    return ok and not st.get("handover"), "W922 handover ours %s (the stored identity changed %s, %s save(s))" % (
        sorted(got), sorted(want), w)


def chk_handover(want):
    """W922 step 3: ours handed exactly these fields to config_onu (one request line per D7 save), stock none"""
    def f(st, ou):
        got = ou.get("handover", "")
        return got == want and not st.get("handover"), "handover ours %r (want %r) stock %r" % (got, want, st.get("handover"))
    return f


def chk_fewer(st, ou):
    ws, wo = writes(st), writes(ou)
    return (wo is not None and ws is not None and wo < ws), "env writes stock %s ours %s" % (ws, wo)


def chk_d6(st, ou):
    keys = ("preboot", "asc0", "tx_fault_pin", "isTod_init", "is1PPS_mode")
    ob, oa = ou["env_before"][0], ou["env_after"][0]
    same = all(ob.get(k) == oa.get(k) for k in keys)
    stock_changed = any(st["env_before"][0].get(k) != st["env_after"][0].get(k) for k in keys)
    refused = "would have been written" in ou["syslog"]                         # the D6 refusal line (W814: no "(D6)" tag)
    return same and refused and stock_changed, "ours env untouched=%s refused-logged=%s stock changed=%s" % (
        same, refused, stock_changed)


def chk_wp_daemon(on, hup=False):
    """#624: the daemon's write protection. on: ours' wp[] = the SDK set on both minors, the host's A2[16] refused (the driver
    byte and the stored image keep the old value), A2[200] (user EEPROM) written and stored (D7, one save), stock stored both;
    status write_protect = enabled / sdk_set / the A2h runs. off after a SIGHUP: wp[] all zero, both writes stored as stock's.
    The SIGHUP line on syslog (hup)."""
    def f(st, ou):
        a2s, a2o = a2_of(st), a2_of(ou)
        d = ou["inst1"][1:641]
        ws = wp_status(ou) or {}
        if on:
            ok = (wp_of(ou, 0) == sdk_wp(0) and wp_of(ou, 1) == sdk_wp(1) and a2o is not None and a2s is not None and
                  d[16] != 0x5a and a2o[16] == d[16] and d[200] == 0x41 and a2o[200] == 0x41 and a2s[16] == 0x5a and
                  a2s[200] == 0x41 and ws.get("enabled") is True and ws.get("sdk_set") is True and
                  ws.get("ranges", {}).get("a2") == [{"from": 0, "to": 109, "mask": 255}, {"from": 110, "to": 110, "mask": 135},
                                                     {"from": 111, "to": 127, "mask": 255}] and
                  ws.get("ranges", {}).get("a0") == [{"from": 0, "to": 127, "mask": 255}])
        else:
            ok = (not any(wp_of(ou, 0)) and not any(wp_of(ou, 1)) and a2o is not None and a2o[16] == 0x5a and a2o[200] == 0x41
                  and ws.get("enabled") is False and ws.get("sdk_set") is False and ws.get("ranges") == {"a0": [], "a2": []})
        line = ("SIGHUP: write protection %s" % ("ON" if on else "off")) in ou["syslog"]
        if hup:
            ok = ok and line
        return ok, "ours wp A0 %s A2 %s; driver A2[16]=%02x A2[200]=%02x; stored ours A2[16]=%s A2[200]=%s, stock %s/%s; status %r; " \
            "HUP line %s" % (wp_runs(wp_of(ou, 0)), wp_runs(wp_of(ou, 1)), d[16], d[200], a2o and "%02x" % a2o[16],
                             a2o and "%02x" % a2o[200], a2s and "%02x" % a2s[16], a2s and "%02x" % a2s[200], ws, line)
    return f


def chk_hup(allowed):
    """TASKS #465: SIGHUP re-reads allow_host_boot_env; the A2[230] write that follows is applied (allowed: the env ends
    as stock's) or refused (D6: ours untouched, stock changed); one log line names the new state"""
    keys = ("preboot", "asc0", "tx_fault_pin", "isTod_init", "is1PPS_mode")

    def f(st, ou):
        line = "SIGHUP: host boot-env writes %s" % ("ALLOWED" if allowed else "refused")
        logged = line in ou["syslog"]
        if allowed:
            same = all(st["env_after"][0].get(k) == ou["env_after"][0].get(k) for k in keys)
            changed = any(ou["env_before"][0].get(k) != ou["env_after"][0].get(k) for k in keys)
            return same and changed and logged, "ours env as stock's=%s changed=%s logged=%s" % (same, changed, logged)
        ok, note = chk_d6(st, ou)
        return ok and logged, note + " logged=%s" % logged
    return f


def scenarios():
    L = []
    # ---- parsing, usage, version, parse-only options, exit codes
    # W855: -h's text is ours (one row per option, each its own text: stock's shifted every line from -0 on, printed
    # "(null)" three times and omitted -e/-p/-X) and a usage error (an unknown / malformed option, a stray word) is the usage
    # on STDERR with exit 2 (stock: stdout, exit 0) — each row checks the property, not only that it differs
    for n, a in [("help", ["-h"]), ("noargs", [])]:
        L.append(S("opt_" + n, T(a), expect={"stdout": "W855 help text"}, check=chk_help_text))
    # W1352: stock's parse-only -0 / -w / -c (they did nothing; nothing passes them) are usage errors in ours
    for n, a, word in [("c", ["-c"], "-- c"), ("zero", ["-0"], "-- 0"), ("w", ["-w", "5"], "-- w"), ("badopt", ["-x"], "-- x"), ("missarg", ["-s"], "requires an argument"), ("unklong", ["--foo"], "--foo"),
                       ("ambig", ["--d"], "--d"), ("noarglong", ["--help=x"], "--help"), ("reqlong", ["--set-string"], "--set-string"),
                       ("nonopt", ["foo"], "'foo'"), ("combo", ["-vx"], "-- x")]:
        L.append(S("opt_" + n, T(a), expect={"rc": "W855 usage error", "stdout": "W855 usage error", "stderr": "W855 usage error"},
                   check=chk_usage_error(word)))
    for n, a in [("version", ["-v"]), ("nonopt_v", ["foo", "-v"]), ("dashdash", ["--", "-v"]), ("abbrev", ["--ver"]),
                 ("P_bad", ["-P", "bad"]), ("p_num", ["-p", "1"]),
                 ("p_mask", ["-p", "mask"]), ("p_foo", ["-p", "foo"]),
                 ("mm", ["-m", "1", "-m", "2"]), ("l", ["-l", "5"]), ("w1", ["-1"]),
                 ("b", ["-b", "1"]), ("B", ["-B", "1"]), ("e1", ["-e", "1"]), ("e5", ["-e", "5"]),
                 ("ii", ["-i", "1", "-i", "2"]), ("ss", ["-s", "a", "-s", "b"]), ("ll", ["-l", "1", "-l", "2"]),
                 ("tbad", ["-t", "9", "-t", "x"]), ("dno", ["-d", "no"]), ("s_noi", ["-s", "x"])]:
        L.append(S("opt_" + n, T(a)))
    # D22 (TASKS #470): `-P enable` acts (stock's -P only parses). On this fresh device nothing is loaded, so ours refuses
    # (stderr, rc 1) after reading both instances, and makes no processing_enable ioctl: test/proc_enable_test.py alone_empty
    L.append(S("opt_P_en", T(["-P", "enable"]), expect={"rc": "D22", "stdout": "D22 (the line saying it)", "stderr": "D22",
                                                     "ioctl": "D22"}))
    # ---- TASKS #624 (SFP-WP): ours' -p acts (stock2's only parses, SPEC §1.2): the SDK script's three lines, a release, the
    # driver's 256 bound (-3), mode 2 without -m, an index past A2h. Stock's wp[] stays zero in every row (checked).
    Z = bytes(256)
    WPX = {"ioctl": "#624 -p acts", "inst0": "#624 wp[]", "inst1": "#624 wp[]"}
    SDK3 = T(["-i", "0", "-l", "128", "-p", "1"]) + T(["-i", "256", "-l", "128", "-p", "1"]) + T(["-i", "366", "-p", "2", "-m", "0x87"])
    L.append(S("p_sdk", LOADED + SDK3, expect=WPX, check=chk_wp_cli(sdk_wp(0), sdk_wp(1))))
    L.append(S("p_sdk_words", LOADED + T(["-i", "0", "-l", "128", "-p", "en"]) + T(["-i", "256", "-l", "128", "-p", "en"]) +
               T(["-i", "366", "-p", "mask", "-m", "135"]), expect=WPX, check=chk_wp_cli(sdk_wp(0), sdk_wp(1))))
    L.append(S("p_release", LOADED + SDK3 + T(["-i", "0", "-l", "128", "-p", "0"]) + T(["-i", "256", "-l", "128", "-p", "dis"]),
               expect=dict(WPX, inst0="-"), check=chk_wp_cli(Z, Z)))
    L.append(S("p_one", LOADED + T(["-i", "300", "-p", "1"]), expect=dict(WPX, inst0="-"),
               check=chk_wp_cli(Z, bytes([0] * 44 + [0xFF] + [0] * 211))))
    L.append(S("p_over", LOADED + T(["-i", "200", "-l", "128", "-p", "1"]), expect={"ioctl": "#624 -p acts", "rc": "#624",
                                                                                    "stderr": "#624"},
               check=chk_wp_cli(Z, Z, rc=1, stderr_has="ret=-3")))
    L.append(S("p_mask_nom", LOADED + T(["-i", "366", "-p", "2"]), expect={"rc": "#624", "stderr": "#624"},
               check=chk_wp_cli(Z, Z, rc=1, stderr_has="needs -m")))
    L.append(S("p_past_a2", LOADED + T(["-i", "512", "-p", "1"]), expect={"rc": "#624", "stderr": "#624"},
               check=chk_wp_cli(Z, Z, rc=1, stderr_has="past A2h")))
    # `-d yes` with sfp_eeprom.default.write_protect: '1' -> the SDK set before anything else; '0' and absent -> nothing (IDENTICAL)
    L.append(S("d_wp_on", T(["-d", "yes"], IMG + "; uciset sfp_eeprom.default.write_protect=1"), expect=WPX,
               check=chk_wp_cli(sdk_wp(0), sdk_wp(1))))
    # a hand-made protection above the set (A2h 200-203, `-p` before the load) survives the SDK set going in
    L.append(S("d_wp_keeps_hand_set", LOADED + T(["-i", "456", "-l", "4", "-p", "1"]) +
               T(["-d", "yes"], "uciset sfp_eeprom.default.write_protect=1"), expect=WPX,
               check=chk_wp_cli(sdk_wp(0), sdk_wp(1)[:200] + b"\xff" * 4 + bytes(52))))
    L.append(S("d_wp_off", T(["-d", "yes"], IMG + "; uciset sfp_eeprom.default.write_protect=0")))
    L.append(S("d_wp_bad", T(["-d", "yes"], IMG + "; uciset sfp_eeprom.default.write_protect=yes"), expect={"stderr": "#624"},
               check=chk_wp_cli(Z, Z, stderr_has="neither '1' nor '0'")))
    # ---- -d yes
    CCX = {"ioctl": "SFP-CC", "inst0": "SFP-CC"}       # W1238: the built-in default A0's sums (stock: 00 / 00)
    L.append(S("d_noenv", T(["-d", "yes"]), expect=CCX, check=_cc))
    L.append(S("d_env", T(["-d", "yes"], IMG)))
    L.append(S("d_short", T(["-d", "yes"], 'envset sfp_a2_info "begin-base64 644 sfp_a2_info @QUJD"'), expect=CCX, check=_cc))
    L.append(S("d_garbage", T(["-d", "yes"], 'envset sfp_a2_info "@@@@"; envset sfp_a0_low_128 "nope"'), expect=CCX, check=_cc))
    L.append(S("d_cc_stored_bad", T(["-d", "yes"], IMG.replace('vsn=FAKESN0001)', 'vsn=FAKESN0001 post=95:e0)')), expect=CCX,
               check=_cc_stored_bad))
    # W1291: a module with its own chip on i2c-0 (GPIO 37/38): stock reads it; ours never opens /dev/i2c-0 (its census is of the
    # ROUTER's bus, in mod_sfp_i2c): the declared SFP-TC-SHARE class and its check say the rest
    L.append(S("d_i2c_chip", T(["-d", "yes"], IMG + "; : > $R/dev/i2c-0; echo 3 > $R/cfg/w472/canned/i2c.rc"),
               expect={k: "SFP-TC-SHARE (stock: its chip on i2c-0, A0h not loaded; ours: no census here, A0h LISTENs, loaded)"
                       for k in ("stdout", "ioctl", "inst0")}))
    # ---- TASKS #623 (SFP-BR-LANE): ours puts A0h byte 12 = the host lane's rate into the EEPROM (stock never writes it: its
    # bitrate_config is commented out, and its -w is parse-only) — the EEPROM ONLY: the stored image must stay stock's (`env`
    # is never declared here). A 1G lane (sgmii_mode 1/3/4) and `factory` are IDENTICAL to stock; a derived byte is one
    # 64-byte EEPROM write (ioctl) and A0[12]/A0[63] (inst0); an invalid option adds one stderr line.
    BR = {"inst0": "#623 A0h byte 12", "ioctl": "#623 A0h byte 12"}
    for lane, want in ((None, 25), ("0", 25), ("1", None), ("2", 25), ("3", None), ("4", None), ("5", 25), ("sgmii_fast", 25),
                       ("serdes", None), ("garbage", 25)):
        L.append(S("br_d_lane_%s" % (lane or "unset"), T(["-d", "yes"], img_br(lane)), expect=BR if want else None,
                   check=chk_br(want or 12)))
    L.append(S("br_d_factory", T(["-d", "yes"], img_br(None, "factory")), check=chk_br(12)))
    L.append(S("br_d_factory_lane5", T(["-d", "yes"], img_br("5", "factory")), check=chk_br(12)))
    L.append(S("br_d_override_13", T(["-d", "yes"], img_br("3", "13")), expect=BR, check=chk_br(13)))
    L.append(S("br_d_override_12", T(["-d", "yes"], img_br(None, "12")), check=chk_br(12)))
    for bad in ("0", "300", "junk"):
        L.append(S("br_d_invalid_%s" % bad, T(["-d", "yes"], img_br(None, bad)), expect=dict(BR, stderr="#623 invalid option"),
                   check=chk_br(25)))
    # a vendor-field -s (A0 index 0) on the derived EEPROM: stock and ours store the SAME image (the stored byte 12, a CC_BASE
    # valid over the stored bytes); only the EEPROM's byte 12 / CC_BASE differ
    L.append(S("br_s0", [("test", ["-d", "yes"], img_br())] + T(["-i0", "-s", "Vendor"]),
               expect={"inst0": "#623 A0h byte 12", "ioctl": "#623 A0h byte 12 (-s's checksum write carries the live byte)"},
               check=chk_all(chk_br(25), chk_prop(lambda st, ou: (
                   (decode_img(envv(ou, "sfp_a0_low_128")) or b"")[20:26] == b"Vendor" and writes(ou) == 1,
                   "stored vendor field written, writes %s" % writes(ou)), "#623 -s stored"))))
    # ---- -s on a LOADED EEPROM (the correctly ordered boot)
    for i, v in [(0, "Vendor"), (1, "PartNo"), (2, "REVISIONX"), (3, "SN12345"), (4, "250925"), (5, "vdata"),
                 (6, "EQUIPID"), (7, "ZTEG"), (8, "HWTC12345678"), (9, "loid1"), (10, "lpw"), (11, "ploampw12"),
                 (12, "x")]:
        L.append(S("s%d" % i, LOADED + T(["-i%d" % i, "-s", v])))
    L.append(S("s8_short", LOADED + T(["-i8", "-s", "AB"]),
               expect={"ioctl": "S7", "inst1": "S7", "env": "S7", "envbytes": "S7"}, check=chk_s7(2)))
    L.append(S("s8_empty", LOADED + T(["-i8", "-s", ""]),
               expect={"ioctl": "S7", "inst1": "S7", "env": "S7", "envbytes": "S7"}, check=chk_s7(0)))
    L.append(S("s6_same", LOADED + [("prep", ["-i6", "-s", "EQUIPID"], "")] + T(["-i6", "-s", "EQUIPID"]),
               expect={"writes": "S1"}, check=chk_fewer))
    # S1 with LIVE data (bench 2026-09-25: DDM bytes move between two identical calls on a running unit; fakedev's DDM
    # is static unless poked, which is why s6_same alone could not see a whole-image compare)
    ddm = "python3 $W/eeprom_tool.py poke $R/cfg/w472/state/inst1.bin 96 %s; " \
          "python3 $W/eeprom_tool.py poke $R/cfg/w472/state/inst1.bin 126 %s"
    L.append(S("s9_same_liveddm", LOADED + [("test", ["-i9", "-s", "BENCHTESTLOID"], ddm % ("2b8080e8138800960b40", "0070")),
                                            ("test", ["-i9", "-s", "BENCHTESTLOID"], ddm % ("2c1080e7138900970b41", "0000"))],
               expect={"writes": "S1", "env": "S1 (live bytes not re-stored)", "envbytes": "S1"}, check=chk_writes(2, 1)))
    # ---- -s BEFORE -d yes: stock2's S60 config_onu init -> S62 sfp_eeprom.sh (S2/D8)
    for i, v in [(8, "HWTC12345678"), (11, "ploampw12"), (6, "EQUIPID"), (0, "Vendor")]:
        exp = {"env": "S2/D8", "envbytes": "S2/D8"}
        L.append(S("s%d_unloaded" % i, T(["-i%d" % i, "-s", v], IMG), expect=exp,
                   check=chk_s2 if i != 0 else chk_s2_a0))
    L.append(S("s8_unloaded_noenv", T(["-i8", "-s", "HWTC12345678"]),
               expect={"env": "S2/D8", "envbytes": "S2/D8"}, check=chk_s2))
    L.append(S("boot_s60_s62", [("test", ["-i8", "-s", "HWTC12345678"], IMG), ("test", ["-i11", "-s", "ploampw12"], ""),
                                ("test", ["-d", "yes"], "")],
               expect={"env": "S2/D8", "envbytes": "S2/D8", "inst1": "S2/D8", "ioctl": "S2/D8"}, check=chk_boot))
    # ---- -r
    for n, a in [("r_small", ["-r", "-i", "0", "-l", "32"]), ("r_w2", ["-r", "-i", "630", "-l", "20", "-2"]),
                 ("r_w4", ["-r", "-i", "1270", "-l", "20", "-4"]), ("r_all", ["-r"]),
                 ("r_odd", ["-r", "-i", "5", "-l", "3", "-2"]), ("r_neg", ["-r", "-i", "-5", "-l", "4"])]:
        L.append(S(n, LOADED + T(a)))
    L.append(S("r_nodev", T(["-r", "-l", "8"], "rm -f $R/dev/sfp_eeprom0")))
    # ---- -t (thresholds display, incl. random threshold blocks through the float path)
    L.append(S("t_all", LOADED + T(["-t", "0", "-t", "1", "-t", "2", "-t", "3"])))
    L.append(S("t_raw", LOADED + T(["-t", "0", "-t", "4", "-t", "3"])))
    import random
    r = random.Random(477)
    blocks = ["00" * 40, "ff" * 40, "8000" * 20, "7fff" * 20, "0001" * 20]
    blocks += ["".join("%02x" % r.randrange(256) for _ in range(40)) for _ in range(12)]
    for k, h in enumerate(blocks):
        L.append(S("t_rand%d" % k, LOADED + [("test", ["-t", "0", "-t", "1", "-t", "2", "-t", "3"],
                                               "python3 $W/eeprom_tool.py poke $R/cfg/w472/state/inst1.bin 0 " + h)]))
    # ---- -g (the env mirror onu.sh depends on)
    g = lambda s: 'envset sfp_a2_info "$(img a2 %s)"' % s
    L.append(S("g_none", T(["-g"])))
    L.append(S("g_a0only", T(["-g"], 'envset sfp_a0_low_128 "$(img a0 vsn=FAKESN0001)"'),
               expect={"env": "W922", "envbytes": "W922"}, check=chk_w922()))
    S19 = {"writes": "S4", "env": "S19,W922", "envbytes": "S19,W922"}
    W922 = {"writes": "S4", "env": "W922", "envbytes": "W922"}
    L.append(S("g_mode2", T(["-g"], g("sn=FAKE00000001 mode=2 pw=pw34567890")), expect=W922, check=chk_w922()))
    L.append(S("g_mode1", T(["-g"], g("sn=FAKE00000001 mode=1 loid=myloid lpwd=mypw")), expect=S19,
               check=chk_all(chk_s19, chk_w922())))
    L.append(S("g_mode0", T(["-g"], g("sn=FAKE00000001 mode=0")), expect=S19, check=chk_all(chk_s19, chk_w922())))
    L.append(S("g_mode2_again", [("prep", ["-g"], g("sn=FAKE00000001 mode=2 pw=pw34567890"))] + T(["-g"]),
               expect={"writes": "S4"}, check=chk_fewer))
    L.append(S("g_mode0_again", [("prep", ["-g"], g("sn=FAKE00000001 mode=0"))] + T(["-g"]),
               expect={"writes": "S4"}, check=chk_fewer))
    L.append(S("g_nul", T(["-g"], g("mode=2 pw=pw34567890 raw=233:00534848") + '; envset sfp_a0_low_128 "$(img a0 vsn=FAKESN0001)"'),
               expect={"stdout": "S18", "env": "S18", "envbytes": "S18", "writes": "S4"}, check=chk_s18))
    L.append(S("g_nonascii", T(["-g"], g("mode=2 pw=pw34567890 raw=233:80414243")), expect=W922, check=chk_w922()))
    L.append(S("g_loid_bad", T(["-g"], g("sn=FAKE00000001 mode=1 raw=191:41804343")), expect=S19,
               check=chk_all(chk_s19, chk_w922())))
    L.append(S("g_default_sn", T(["-g"], g("mode=2 pw=pw34567890") + '; envset sfp_a0_low_128 "$(img a0 vsn=FAKESN0001)"'),
               expect=W922, check=chk_w922()))
    # ---- W523: the bench sequence (r569, 2026-09-26) at the sfp_i2c level — what config_onu's Save & Apply spawns for a
    #      LuCI LOID change (`Setting LOID: …` -> -i9 -s V, then -g; `Clearing LOID.` -> -i9 -s "", then -g; ident_test
    #      pins those spawns) on a LOADED unit whose stored A2 is in PLOAM-password mode and whose env holds nPassword
    #      (the synthetic env's 0x41..0x4a = "ABCDEFGHIJ", the same bytes as the stored A2[191..200]). Stock deletes
    #      nPassword at the first -g; ours keeps it (and nSerial / goi_config / ethaddr) and mirrors the LOID.
    W523 = [("prep", ["-d", "yes"], g("sn=HWTC12345678 mode=2 pw=ABCDEFGHIJ") + '; envset sfp_a0_low_128 "$(img a0 vsn=FAKESN0001)"')]
    W523X = {"writes": "S4", "env": "S19,W922", "envbytes": "S19,W922"}
    L.append(S("w523_loid_set", W523 + T(["-i9", "-s", "BENCHLOID01"]) + T(["-g"]), expect=W523X,
               check=chk_all(chk_s19, chk_w922(others=False), chk_protected(stock_loses=["nPassword"]),
                             chk_prop(lambda st, ou: (envv(st, "omci_loid") == "BENCHLOID01",
                                                      "stock mirrored the LOID %r" % envv(st, "omci_loid")), "stock"))))
    # the clear: stock's -i9 "" leaves A2 in LOID mode with an empty LOID field, so its -g deletes omci_loid (the clearing path's
    # purpose) and nPassword with it (S19), and reads the 0xff filler at A2[215] as a LOID password (stderr). Ours (#586, W751)
    # ends in PLOAM-password mode again with A2[191..200] = env nPassword's bytes — the A2 as before the set — so -g deletes
    # omci_loid by mode 2's rule and leaves nPassword as it is
    W586X = dict(W523X, inst1="586", stderr="586 (stock's mode-1 -g reads the 0xff filler at A2[215])")
    L.append(S("w523_loid_set_clear", W523 + T(["-i9", "-s", "BENCHLOID01"]) + T(["-g"]) + T(["-i9", "-s", ""]) + T(["-g"]),
               expect=W586X,
               check=chk_all(chk_protected(stock_loses=["nPassword"]), chk_w922(others=False),
                             chk_586(2, b"ABCDEFGHIJ"))))
    # #586 (W751): every row of sfp_loid_write_mode on the device path (LOADED), the last step the clear itself (its ioctls compared)
    X586 = {"ioctl": "586", "inst1": "586", "env": "586", "envbytes": "586"}
    L.append(S("s586_clear_on_pw", W523 + T(["-i9", "-s", ""]), expect=X586, check=chk_586(2, b"ABCDEFGHIJ")))
    L.append(S("s586_lpwd_clear_on_pw", W523 + T(["-i10", "-s", ""]), expect=X586, check=chk_586(2, b"ABCDEFGHIJ")))
    L.append(S("s586_set_clear_both", W523 + T(["-i9", "-s", "BENCHLOID01"]) + T(["-i10", "-s", "SYNTPW"]) + T(["-i9", "-s", ""])
               + T(["-i10", "-s", ""]), expect=X586, check=chk_586(2, b"ABCDEFGHIJ")))
    L.append(S("s586_lpwd_remains", W523 + T(["-i9", "-s", "BENCHLOID01"]) + T(["-i10", "-s", "SYNTPW"]) + T(["-i9", "-s", ""]),
               expect={"ioctl": "586"}, check=chk_586(1)))
    # W1036 (W1044 O1): the auth-mode byte follows the PLOAM password field (sfp_img.h sfp_pw_write_mode). A clear (-s "", LOADED
    # or before -d yes; -X is ours only: cred_test's w1036 rows) leaves the factory mode 0 where stock2 leaves 2 ("password set" over no password); a clear in
    # LOID mode writes nothing (stock2: mode 2 and the LOID's first ten bytes zeroed)
    X1036 = {"ioctl": "W1036", "inst1": "W1036", "env": "W1036", "envbytes": "W1036"}
    L.append(S("s1036_pw_clear", LOADED + T(["-i11", "-s", ""]), expect=X1036, check=chk_586(0, bytes(10), stock=2)))
    L.append(S("s1036_pw_clear_unloaded", T(["-i11", "-s", ""], IMG), expect=X1036,
               check=chk_586(0, bytes(10), stock=2, device=False)))
    L.append(S("s1036_pw_clear_loid_mode",
               [("prep", ["-d", "yes"], 'envset sfp_a2_info "$(img a2 sn=FAKE00000001 mode=1 pw=BENCHLOID1)"; '
                 'envset sfp_a0_low_128 "$(img a0 vsn=FAKESN0001)"')] + T(["-i11", "-s", ""]),
               expect=X1036, check=chk_586(1, b"BENCHLOID1", stock=2)))
    NONPW = [("prep", ["-d", "yes"], g("sn=HWTC12345678 mode=2 pw=ABCDEFGHIJ") + '; envset sfp_a0_low_128 "$(img a0 vsn=FAKESN0001)"'
              + '; envset nPassword ""')]
    L.append(S("s586_no_npassword", NONPW + T(["-i9", "-s", "BENCHLOID01"]) + T(["-i9", "-s", ""]), expect=X586, check=chk_586(0)))
    # env nPassword in another form than -g's (upper-case hex, one digit position each): no PLOAM password is invented -> 0
    for nm, last in (("lo", "0x4A"), ("hi", "0xC9")):
        UPPW = [("prep", ["-d", "yes"], g("sn=HWTC12345678 mode=2 pw=ABCDEFGHIJ") + '; envset sfp_a0_low_128 "$(img a0 vsn=FAKESN0001)"'
                 + '; envset nPassword "0x41 0x42 0x43 0x44 0x45 0x46 0x47 0x48 0x49 %s"' % last)]
        L.append(S("s586_npassword_upper_" + nm, UPPW + T(["-i9", "-s", "BENCHLOID01"]) + T(["-i9", "-s", ""]), expect=X586,
                   check=chk_586(0)))
    L.append(S("s586_mode0_stays", [("prep", ["-d", "yes"], g("sn=HWTC12345678 mode=0") + '; envset sfp_a0_low_128 "$(img a0 vsn=FAKESN0001)"')]
               + T(["-i10", "-s", ""]), expect=X586, check=chk_586(0)))
    # the stored-image path (S2/D8: the EEPROM not loaded yet): a LOID unit's two clears patch the STORED A2 into mode 2 from
    # env nPassword
    L.append(S("s586_unloaded_clear", T(["-i9", "-s", ""], g("sn=HWTC12345678 mode=1 loid=myloid lpwd=mypw")
                                         + '; envset sfp_a0_low_128 "$(img a0 vsn=FAKESN0001)"') + T(["-i10", "-s", ""]),
               expect={"ioctl": "586", "env": "S2/D8,586", "envbytes": "S2/D8,586", "inst1": "586"},
               check=chk_586(2, b"ABCDEFGHIJ", device=False)))
    # the same LOID reaching the EEPROM at the NEXT BOOT instead: S60 `config_onu init` runs -i9 before S62 loads the
    # EEPROM (unloaded region, S2/D8), then S61 onu.sh runs -g. Stock (DATA, W523 scratch run of stock2's own config_onu
    # init + sfp_i2c -g) loses nPassword AND nSerial there (the zero image + S18); ours keeps both.
    L.append(S("w523_boot_after_loid", T(["-i9", "-s", "BENCHLOID01"], g("sn=HWTC12345678 mode=2 pw=ABCDEFGHIJ")
                                             + '; envset sfp_a0_low_128 "$(img a0 vsn=FAKESN0001)"') + T(["-g"]),
               expect={"writes": "S4", "env": "S2/D8,S18,S19,W922", "envbytes": "S2/D8,S18,S19,W922", "stdout": "S18",
                       "stderr": "S2/D8 (the patched env image's A2[215] reaches -g's ASCII check)"},
               check=chk_all(chk_protected(stock_loses=["nPassword", "nSerial"]), chk_w922(others=False))))
    # ---- W804 (D37): the r657 chain's PLOAM-password-as-LOID defect, at the sfp_i2c level. r657's config_onu reload rewrote a
    #      changed LOID PASSWORD alone (`-i10 -s V`, then -g) on a unit whose stored A2 is in PLOAM-password mode: the PLOAM
    #      password shares A2[191..200] with the LOID field, -i10 sets the auth mode to 1, and -g mirrors the LOID field into
    #      omci_loid WHEN it reads as ASCII up to its first 0x00 (ascii_run) — on stock2's binary and ours alike (the defect is
    #      the chain's, not sfp_i2c's: W798's reload ends at init's image, mode 2, and our omcid reads a configured LOID from
    #      UCI — omcid_config.h, D37). (a) a unit whose LOID field once held a LOID (sfp_i2c pads it with 0x00): the PLOAM
    #      password + the old LOID's tail become omci_loid; (b) stock's default filler (0xff after the password): -g leaves
    #      omci_loid as it was. The identity matrix's CRED MODEL (ident_matrix.py) models both; its lpwd_only_pw reload row is (a)
    W804 = [("prep", ["-d", "yes"], g("sn=HWTC12345678 mode=2 loid=OLDLOID12345 pw=ABCDEFGHIJ")
             + '; envset sfp_a0_low_128 "$(img a0 vsn=FAKESN0001)"')]
    L.append(S("w804_lpwd_on_pw_mirrors_pw", W804 + T(["-i10", "-s", "SYNTPW"]) + T(["-g"]), expect=W523X,
               check=chk_all(chk_s19, chk_w922(others=False), chk_prop(lambda st, ou: (
                   envv(st, "omci_loid") == "ABCDEFGHIJ45",
                   "omci_loid stock %r (want the PLOAM password + the old LOID's tail: the defect, seen on stock; ours "
                   "mirrors nothing since W922)" % envv(st, "omci_loid")), "w804"))))
    L.append(S("w804_lpwd_on_pw_filler", W523 + T(["-i10", "-s", "SYNTPW"]) + T(["-g"]), expect=W523X,
               check=chk_all(chk_s19, chk_w922(others=False), chk_prop(lambda st, ou: (
                   envv(st, "omci_loid") == st["env_start"][0].get("omci_loid") and envv(st, "omci_lpwd") == "SYNTPW",
                   "stock: omci_loid %r (want its previous value: the 0xff filler fails ascii_run), omci_lpwd %r" % (
                       envv(st, "omci_loid"), envv(st, "omci_lpwd"))), "w804"))))
    L.append(S("g_bad_a2", T(["-g"], 'envset sfp_a2_info "garbage"')))
    # ---- W488 F1: an env READ failure is never "absent". (a) the lock is held by another process for 12-25 s: ours
    #      waits (bound ENV_LOCK_WAIT_CLI_MS = 60 s) and does what stock does once the lock is free (R9, R9g, R9b);
    #      (b) both CRCs bad: stock reads the default env (= absent) and loads/stores the built-in defaults; ours loads,
    #      prints and stores nothing, says so on stderr + syslog, rc 1
    L.append(S("lock_d", T(["-d", "yes"], IMG + "; " + HOLD % 15), timeout=45, check=chk_lock_d))
    L.append(S("lock_g", T(["-g"], IMG + "; " + HOLD % 25), timeout=60, expect=W922, check=chk_all(chk_lock_g, chk_w922())))
    L.append(S("lock_s_unloaded", T(["-i9", "-s", "newloid"], IMG + "; " + HOLD % 12), timeout=45,
               expect={"env": "S2/D8", "envbytes": "S2/D8"}, check=chk_lock_s))
    F1 = {k: "F1" for k in ("rc", "stdout", "stderr", "ioctl", "inst0", "inst1", "env", "envbytes", "writes")}
    L.append(S("badcrc_d", T(["-d", "yes"], IMG + "; " + BADCRC), expect=F1, check=chk_prop(_badcrc("d"), "F1 bad CRC"),
               badenv=True))
    L.append(S("badcrc_g", T(["-g"], IMG + "; " + BADCRC), expect=F1, check=chk_prop(_badcrc("g"), "F1 bad CRC"),
               badenv=True))
    L.append(S("badcrc_s_unloaded", T(["-i9", "-s", "newloid"], IMG + "; " + BADCRC), expect=F1,
               check=chk_prop(_badcrc("s"), "F1 bad CRC"), badenv=True))
    # (c) a config whose two copies overlap (W487 F6; rt 899d5b1): READ like fw_printenv reads it (`-d yes` identical to
    #     stock), never WRITTEN (a REFUSAL before any I/O since W1368: ours logs "not written (...): it cannot be written",
    #     never "write failed", env file untouched, rc 0)
    OVL = "; sed -i 's|^/dev/mtd1 0x40000 |/dev/mtd1 0x0 |' $R/etc/fw_env.config"

    def _ovl_refused(st, ou):
        untouched = ou["envraw_after"] == ou["envraw_before"]
        refused = re.search(r"U-Boot environment not written \([^)]*\): it cannot be written \(error -?\d+\)",
                            ou["syslog"]) is not None
        failed = "U-Boot environment write failed" in ou["syslog"]
        return (untouched and ou["rc"] == 0 and refused and not failed,
                "ours env file untouched %s, rc %s, refusal logged %s, write failure logged %s" % (
                    untouched, ou["rc"], refused, failed))
    L.append(S("ovlcfg_d", T(["-d", "yes"], IMG + OVL), check=chk_lock_d_noewait))
    L.append(S("ovlcfg_s", [("prep", ["-d", "yes"], IMG + OVL)] + T(["-i9", "-s", "newloid"]),
               expect={"env": "rt diff. 7", "envbytes": "rt diff. 7", "writes": "rt diff. 7"},
               check=chk_prop(_ovl_refused, "overlapping copies: never written")))
    # ---- W488 F3 (R4s): `-s` on a LOADED unit whose stored thresholds are zero saves normally (no patch path)
    L.append(S("s9_zero_thr", [("prep", ["-d", "yes"], img_d("raw=0:" + "00" * 40))] + T(["-i9", "-s", "newloid"]),
               check=chk_prop(_s_zero_thr, "F3 -s")))
    # ---- -a, the daemon (canned optic/onu replies; host writes injected while it sleeps in select; SIGTERM)
    TERM = (10, ("sig", signal.SIGTERM))

    LOADED_D = [("prep", ["-d", "yes"], img_d())]       # F10: stored image consistent with the live region

    def D(name, setup_extra="", events=(), expect=None, check=None, prep=None, term=TERM, timeout=30, **kw):
        ev = list(events) + [term]
        L.append(S(name, (prep or LOADED_D) + T(["-a"], CANNED + setup_extra), expect=expect, check=check, daemon=True,
                   timeout=timeout, events=ev, **kw))
    # IDLE COST regression (bench 2026-09-25: ours used ~6x stock's idle CPU): both binaries idle with a LIVE DDM word;
    # per DDM pass, ours may issue at most stock's syscalls + 2.0 (one poll() fakedev cannot intercept — stock's select
    # is intercepted — plus <= 0.2 status writes x 4 syscalls), and write the status file <= 0.25 times per pass
    L.append(S("perf_idle", LOADED + T(["-a"], CANNED), daemon=True, timeout=40,
               events=[(24, ("sig", signal.SIGTERM))], expect={"stdout": "strace", "stderr": "strace", "ioctl": "live DDM",
                                                               "inst1": "live DDM", "writes": "-"}, check=chk_idle))
    L[-1]["perf"] = True
    D("dm_start", check=chk_status(["pw34567890", "7077333435"]))
    L[-1]["expect"] = {"status": "§9"}
    D("dm_status_loid", setup_extra='; envset sfp_a2_info "$(img a2 sn=FAKE00000001 mode=1 loid=secretloid lpwd=secretpw)"',
      check=chk_status(["secretloid", "secretpw"]))
    L[-1]["steps"] = [("prep", ["-d", "yes"], 'envset sfp_a2_info "$(img a2 sn=FAKE00000001 mode=1 loid=secretloid lpwd=secretpw)"')] + \
        T(["-a"], CANNED)
    D("dm_coalesce", events=[(3, ("tool", ["hostwrite", "%A2%", "200", "41"])), (4, ("tool", ["hostwrite", "%A2%", "201", "42"])),
                             (5, ("tool", ["hostwrite", "%A2%", "202", "43"])), (6, ("tool", ["hostwrite", "%A0%", "96", "44"]))],
      expect={"writes": "D7", "ioctl": "D7"}, check=chk_all(chk_fewer, chk_handover("ploam_password\n")))
    # W922 step 3: the host writes a GPON serial (A2[233..240], FAKE00000001 -> HOST0BADCAFE): D7 stores it as stock does, and ours
    # hands `nSerial` to config_onu once (the four writes inside one save)
    D("dm_ident_serial", events=[(3, ("tool", ["hostwrite", "%A2%", "233", "484f5354"])),
                                 (4, ("tool", ["hostwrite", "%A2%", "237", "0badcafe"]))],
      expect={"writes": "D7", "ioctl": "D7"}, check=chk_handover("nSerial\n"))
    D("dm_usr", events=[(2, ("sig", signal.SIGUSR2)), (4, ("sig", signal.SIGUSR1)), (6, ("sig", signal.SIGUSR1))])
    # TASKS #623: a host write into A0 on a derived EEPROM (byte 12 = 25 live, 12 stored): D7's save stores what stock stores —
    # the host's byte, the STORED byte 12 and the CC_BASE the host left (shifted back by the byte-12 difference) — so `env` is
    # not declared; the EEPROM's byte 12 / CC_BASE differ (inst0) and D7's save timing differs as in every D7 row
    D("dm_br_hostwrite", events=[(3, ("tool", ["hostwrite", "%A0%", "20", "58"]))],
      prep=[("test", ["-d", "yes"], img_br())], expect={"writes": "D7", "ioctl": "D7", "inst0": "#623 A0h byte 12"},
      check=chk_all(chk_br(25), chk_prop(lambda st, ou: (
          (decode_img(envv(ou, "sfp_a0_low_128")) or b"\0" * 21)[20] == 0x58 and writes(ou) == 1,
          "ours stored A0[20] = 0x%02x, writes %s" % ((decode_img(envv(ou, "sfp_a0_low_128")) or b"\0" * 21)[20],
                                                     writes(ou))), "#623 host write stored")))
    # the A2 write is to A2[110] only (a byte the unit rewrites): F7 saves only the A0 image; stock saves both
    D("dm_h110", events=[(3, ("tool", ["hostwrite", "%A2%", "110", "02"])), (3, ("tool", ["hostwrite", "%A0%", "20", "58"]))],
      expect={"writes": "D7", "ioctl": "D7", "env": "D7/F7", "envbytes": "D7/F7"},
      check=chk_all(chk_fewer, chk_prop(lambda st, ou: (
          (decode_img(envv(ou, "sfp_a0_low_128")) or b"\0" * 21)[20] == 0x58 and writes(ou) == 1,
          "ours stored A0[20] = 0x%02x, writes %s" % ((decode_img(envv(ou, "sfp_a0_low_128")) or b"\0" * 21)[20],
                                                     writes(ou))), "F7 A0 saved, A2 volatile-only not")))
    # F10: with the consistent fixture a page-select write is really "unchanged": stock 1 write, ours 0 (the skip
    # branch), and the stored image differs from the live one only in the bytes the unit rewrites
    D("dm_page", events=[(3, ("tool", ["hostwrite", "%A2%", "127", "70"]))], expect={"writes": "D7", "env": "D7",
                                                                                     "envbytes": "D7"},
      check=chk_all(chk_writes(1, 0), chk_prop(_fixture_consistent, "F10 fixture")))
    D("dm_227_1", events=[(3, ("tool", ["hostwrite", "%A2%", "227", "01"]))], expect={"writes": "D7"})
    D("dm_227_2", events=[(3, ("tool", ["hostwrite", "%A2%", "227", "02"]))])
    D("dm_229", events=[(3, ("tool", ["hostwrite", "%A2%", "229", "01"]))])
    for v in ("01", "03", "00", "02"):
        D("dm_230_" + v, events=[(3, ("tool", ["hostwrite", "%A2%", "230", v]))],
          expect={"env": "D6", "envbytes": "D6", "writes": "D6", "stderr": "D6"}, check=chk_d6)
    for v in ("03", "00"):                              # D6 opt-in: with the UCI option set, stock's env result
        D("dm_230_%s_allowed" % v, setup_extra="; uciset sfp_eeprom.default.allow_host_boot_env=1",
          events=[(3, ("tool", ["hostwrite", "%A2%", "230", v]))], expect={"writes": "S17 batch", "stderr": "system()",
                                                                             "envbytes": "batch order"}, check=chk_fewer)
    # TASKS #550 (G550): the falcon banks at the DYNAMIC bases kernel patch 916 gives them — pin 2 is gpiolib 514 (bank 0 at
    # 512). Ours exports 514 and sets gpio514/direction; stock2's writes "2" and its `echo in > …/gpio2/direction` fails
    # (the sandbox's sysfs is files: gpio514/ is made by the setup, as the kernel's export would)
    D("dm_230_03_allowed_dyn", setup_extra="; uciset sfp_eeprom.default.allow_host_boot_env=1; " + GPIO_DYN_SH,
      events=[(3, ("tool", ["hostwrite", "%A2%", "230", "03"]))],
      expect={"writes": "S17 batch", "stderr": "G550", "envbytes": "batch order"}, check=chk_gpio_dyn)
    # TASKS #465 (W518): the switch applies on SIGHUP (stock ignores HUP: its env result is the same either way)
    sfpe = open(STOCK2_SFP_EEPROM, "rb").read()
    sfpe_on = sfpe.rstrip(b"\n") + b"\n\toption 'allow_host_boot_env' '1'\n"
    D("dm_hup_allow", events=[(3, ("file", "etc/config/sfp_eeprom", sfpe_on)), (4, ("sig", signal.SIGHUP)),
                              (6, ("tool", ["hostwrite", "%A2%", "230", "03"]))],
      expect={"writes": "S17 batch", "stderr": "system()", "envbytes": "batch order"}, check=chk_hup(True),
      term=(12, ("sig", signal.SIGTERM)))
    D("dm_hup_refuse", setup_extra="; uciset sfp_eeprom.default.allow_host_boot_env=1",
      events=[(3, ("file", "etc/config/sfp_eeprom", sfpe)), (4, ("sig", signal.SIGHUP)),
              (6, ("tool", ["hostwrite", "%A2%", "230", "03"]))],
      expect={"env": "D6", "envbytes": "D6", "writes": "D6", "stderr": "D6"}, check=chk_hup(False),
      term=(12, ("sig", signal.SIGTERM)))
    # TASKS #624 (SFP-WP): the daemon applies / lifts the SDK set (start, SIGHUP); our engine refuses the host's protected
    # bits — the sandbox's hostwrite honours wp[] as the engine does (eeprom_tool.py; the engine itself: gate 2jn's sim_test).
    # The D7 save must carry the open write (A2[200], user EEPROM) and never the refused one (A2[16]): stock stores both
    sfpe_wp_on = sfpe.rstrip(b"\n") + b"\n\toption 'write_protect' '1'\n"
    sfpe_wp_off = sfpe.rstrip(b"\n") + b"\n\toption 'write_protect' '0'\n"
    HW2 = [(3, ("tool", ["hostwrite", "%A2%", "16", "5a"])), (3, ("tool", ["hostwrite", "%A2%", "200", "41"]))]
    WPD = {"ioctl": "#624 SDK set applied", "inst0": "#624 wp[]", "inst1": "#624 wp[] / refused byte", "env": "#624 refused byte",
           "envbytes": "#624 refused byte", "writes": "D7"}
    D("dm_wp_on", setup_extra="; uciset sfp_eeprom.default.write_protect=1", events=HW2, expect=WPD, check=chk_wp_daemon(True))
    D("dm_wp_hup_on", events=[(3, ("file", "etc/config/sfp_eeprom", sfpe_wp_on)), (4, ("sig", signal.SIGHUP))] +
      [(6, a) for _, a in HW2], expect=WPD, check=chk_wp_daemon(True, hup=True), term=(12, ("sig", signal.SIGTERM)))
    D("dm_wp_hup_off", setup_extra="; uciset sfp_eeprom.default.write_protect=1",
      events=[(3, ("file", "etc/config/sfp_eeprom", sfpe_wp_off)), (4, ("sig", signal.SIGHUP))] + [(6, a) for _, a in HW2],
      expect={"ioctl": "#624 SDK set applied then lifted", "writes": "D7"}, check=chk_wp_daemon(False, hup=True),
      term=(12, ("sig", signal.SIGTERM)))
    D("dm_245_01_allowed", setup_extra="; uciset sfp_eeprom.default.allow_host_boot_env=1",
      events=[(3, ("tool", ["ops", "%A2%", "poke 373 01", "poke 127 70", "flag 245"]))],
      expect={"writes": "S17 batch", "envbytes": "batch order"}, check=chk_fewer)
    for v, pg in (("01", "70"), ("00", "70")):
        D("dm_245_" + v, events=[(3, ("tool", ["ops", "%A2%", "poke 373 " + v, "poke 127 " + pg, "flag 245"]))],
          expect={"env": "D6", "envbytes": "D6", "writes": "D6"}, check=chk_d6)
    for v in ("01", "00", "05"):
        D("dm_231_" + v, events=[(3, ("tool", ["hostwrite", "%A2%", "231", v]))])
    D("dm_231_env", setup_extra="; envset nDyingGaspEnable 7", events=[(3, ("tool", ["hostwrite", "%A2%", "231", "01"]))])
    # F2: the status a2_110 follows the driver's A2[110] (the three optic events set bits 7 / 2 / 1)
    for n, ev, bits in (("dm_ev7", b"\0\0\0\x07\0\0\0\0\0\0\0\x01\0\0\0\0", {"tx_disable_state": True}),
                        ("dm_ev8", b"\0\0\0\x08\0\0\0\0\0\0\0\x01\0\0\0\0", {"tx_fault": True}),
                        ("dm_ev4", b"\0\0\0\x04\0\0\0\0\0\0\0\x0c\0\0\0\x01", {"rx_los": True})):
        D(n, events=[(2, ("file", "cfg/w472/canned/4010dc00.bin", ev)), (2, ("file", "cfg/w472/canned/optic_ready", b"1"))],
          check=chk_prop(_a2_110(bits), "F2 a2_110"))
    # DDM formula variants (the float path end to end: A2[96..117] after the run)
    C = "$R/cfg/w472/canned"
    # (TASKS #617 found this row VACUOUS: stock2's fw_setenv takes "-3.5" for an option, so temp_offset was never set and both
    # sides ran the built-in 0.9211 / 2.1916 — the daemon reads the pair or neither. A leading space is no option and both
    # strtods skip it; the check proves the pair reached both daemons.)
    D("dm_slope", setup_extra="; envset temp_slope 1.05; envset temp_offset ' -3.5'",
      check=chk_prop(_start_line("slope 1.050000, offset -3.500000", "slope 1.050000, offset -3.500000"), "env slope/offset used"))
    # TASKS #617 (sfp_flt.h, DEVIATIONS §G "sfp_i2c display rounding = musl"): the start line prints temp_slope / temp_offset with
    # musl's "%f" — an exact tie at 6 decimals and a negative NaN print differently from stock's uClibc (declared, each line
    # checked) — while the DDM words (inst1) stay stock's: a NaN slope with a NaN offset of either sign (libgcc returns the FIRST
    # NaN of an add; musl's strtod drops "-nan"'s sign, sfp_strtod restores it)
    for n, sl, of, st_l, ou_l in (
            ("dm_slope_tie", "240.195310", "' -131.72657'", "slope 240.195313, offset -131.726563",
             "slope 240.195312, offset -131.726562"),
            ("dm_slope_nan", "' -nan'", "nan", "slope nan, offset nan", "slope -nan, offset nan"),
            ("dm_slope_nan2", "nan", "' -nan'", "slope nan, offset nan", "slope nan, offset -nan")):
        D(n, setup_extra="; envset temp_slope %s; envset temp_offset %s" % (sl, of), expect={"stdout": "SFP-MUSL-FLOAT"},
          check=chk_prop(_start_line(st_l, ou_l), "SFP-MUSL-FLOAT start line"))
    # 200 K: -65.19 C. SFP-SIGNED-TEMP (W1439 part SM, DEVIATIONS §G, sfp_flt.h sfp_temp_word): stock writes 0x0000, ours SFF-8472's
    # signed word, and the temperature flags follow it against the thresholds both images hold
    D("dm_cold", setup_extra="; printf '\\x00\\xc8' > %s/4002cb03.bin" % C, expect={"inst1": "SFP-SIGNED-TEMP"},
      check=chk_prop(_cold_word(200), "SFP-SIGNED-TEMP"))
    D("dm_txoff", setup_extra="; printf '\\x00\\x00\\x00\\x00\\x0a\\x00\\x14\\x00\\x00\\x00\\x00\\x00\\x05\\x00\\x00\\x40"
                              "\\x00\\x00\\x00\\x00\\x00\\x00\\x00\\x00' > %s/4018cf0d.bin" % C)
    D("dm_bert", setup_extra="; printf '\\x00\\x00\\x00\\x01\\x00\\x00\\x00\\x00\\x00\\x00\\x00\\x00' > %s/400ccd05.bin; "
                             "printf '\\x00\\x00\\x00\\x02\\x00\\x00\\x00\\x01\\x00\\x00\\x03\\xe8' > %s/400c0604.bin" % (C, C))
    D("dm_o2", setup_extra="; printf '\\x00\\x00\\x00\\x02\\x00\\x00\\x00\\x01\\x00\\x00\\x03\\xe8' > %s/400c0604.bin" % C)
    D("dm_vccerr", setup_extra="; echo -4802 > %s/4004cb0a.err" % C)
    D("dm_temperr", setup_extra="; echo -1 > %s/4002cb03.err" % C)
    D("dm_hot", setup_extra="; printf '\\xff\\xff' > %s/4002cb03.bin; printf '\\xff\\xff\\xff\\xff' > %s/4004cb0a.bin" % (C, C))
    # W1298 §8 B2: no -d yes — the driver says A2h was never loaded, so OUR monitor sets the EEPROM up at its start (its addr_sets,
    # its loads, the stored images served) and then saves host writes; stock serves the unloaded region and stores it
    B2 = {k: "W1298 B2 (the monitor sets the unloaded EEPROM up)"
          for k in ("stdout", "ioctl", "inst0", "inst1", "env", "envbytes", "writes")}
    D("dm_unloaded_hw", events=[(3, ("tool", ["hostwrite", "%A2%", "110", "02"]))], check=chk_prop(_b2_setup, "W1298 B2"))
    L[-1]["steps"] = T(["-a"], CANNED)
    L[-1]["expect"] = B2
    # ---- W488 regression scenarios (R1..R9b of REVIEW_SFP_I2C.md)
    # F3 (D8 kept): a truly unloaded region + two non-volatile host writes 30 s apart is refused twice, logged ONCE
    D("dm_unloaded_200", events=[(3, ("tool", ["hostwrite", "%A2%", "200", "41"])),
                                 (6, ("tool", ["hostwrite", "%A2%", "201", "42"]))],
      prep=[], expect=B2, check=chk_prop(_b2_setup, "W1298 B2"), term=(12, ("sig", signal.SIGTERM)))
    L[-1]["steps"] = T(["-a"], CANNED)
    # F3 (R4): loaded, stored thresholds zero: host writes + the A2[227]=1 reset are saved (stock: 2 writes)
    # TASKS #515: the writes were 2 s apart, and ours' 1-s save-settle raced the fake device's 1-s select sleep — the verdict
    # flipped between no difference and a writes difference (writes 2/2 vs 2/1; 1 of 4 runs equal, measured 2026-10-01). 5 s
    # apart, each write has its own save on both sides, so the scenario has ONE verdict, pinned: no declared difference but
    # the W652 rd_get every daemon row carries (DOCUMENTED diff=rd_get only; D7's coalescing is exercised by dm_page and its
    # siblings, where it is the point).
    D("dm_zero_thr", events=[(3, ("tool", ["hostwrite", "%A2%", "200", "41"])), (8, ("tool", ["hostwrite", "%A2%", "227", "01"]))],
      prep=[("prep", ["-d", "yes"], img_d("raw=0:" + "00" * 40))],
      expect={"inst1": "SFP-THR-ZERO (an all-zero threshold table raises no flag; stock: every high alarm / warning)"},
      check=chk_all(chk_prop(_zero_thr, "F3 zero thresholds"),
                    chk_handover("ploam_password\n")),       # W922: the A2[200] save; the A2[227] reset's names none
      term=(15, ("sig", signal.SIGTERM)))
    # F3 + F7 (R4c): same unit, 12 page-select writes: no save, no D8 line (the old binary: 12 warnings, refused=12)
    D("dm_zero_thr_page", events=[(3 + 2 * k, ("tool", ["hostwrite", "%A2%", "127", "70" if k % 2 else "00"])) for k in range(12)],
      prep=[("prep", ["-d", "yes"], img_d("raw=0:" + "00" * 40))], expect={"writes": "D7", "env": "D7", "envbytes": "D7",
                                                                            "inst1": "SFP-THR-ZERO"},
      check=chk_prop(_zero_thr_page, "F3/F7 page select"), term=(30, ("sig", signal.SIGTERM)), timeout=60)
    # F5 (R2): a '"' in the (host-writable) GPON SN
    D("dm_sn_quote", prep=[("prep", ["-d", "yes"], img_d("raw=233:22414243"))], check=chk_prop(_sn_quote, "F5 JSON"),
      term=(6, ("sig", signal.SIGTERM)))
    # F4 (R7): host-only bytes inside 96..127 are persisted like stock
    D("dm_hostbytes", events=[(3, ("tool", ["hostwrite", "%A2%", "118", "08"])), (3, ("tool", ["hostwrite", "%A2%", "107", "5a"]))],
      check=chk_prop(_hostbytes, "F4 host bytes"))
    # TASKS #545 (W646): a host write into A2[0..39] is published in `thresholds` (flag_table_current false)
    D("dm_thr_hostwrite", events=[(3, ("tool", ["hostwrite", "%A2%", "0", "60"]))],
      check=chk_prop(_thr_hostwrite, "W646 host-written threshold"))
    # TASKS #681 (W1047 F1): a CLI clear / set of the PLOAM password (field 11) beside the running daemon is published within
    # one publish. Stock's clear leaves mode 2 (W1036: its CLI's ioctls, the driver byte and the stored image differ)
    AUTH_CLI = lambda args: [(3, ("snap", 0)), (0, ("cli", ["-i11", "-s"] + args)), (0, ("snap", 6))]
    D("dm_auth_cli_clear", events=AUTH_CLI([""]), term=(0, ("sig", signal.SIGTERM)), timeout=45,
      expect={"ioctl": "W1036", "inst1": "W1036", "env": "W1036", "envbytes": "W1036"},
      check=chk_prop(_auth_follow(2, 0), "#681 auth_mode after a CLI clear"))
    D("dm_auth_cli_set", events=AUTH_CLI(["SYNTPW1234"]), term=(0, ("sig", signal.SIGTERM)), timeout=45,
      prep=[("prep", ["-d", "yes"], img_d("raw=232:00 raw=191:" + "00" * 10))],
      check=chk_prop(_auth_follow(0, 2), "#681 auth_mode after a CLI set"))
    # TASKS #546 PHASE 2 (W652): host reads (rd_flags, as the EEPROM engine sets them) -> host_reads; the driver's
    # /proc/driver/sfp_i2c/stats -> vpe1 (present, with a delta between two samples 5 passes apart; not present)
    D("dm_rd_map", events=[(3, ("tool", ["ops", "%A0%", "read 0-95"])),
                           (3, ("tool", ["ops", "%A2%", "read 0-39", "read 96-105", "read 128", "read 200"])),
                           (6, ("tool", ["ops", "%A2%", "read 96-105"]))],
      expect={"inst0": "W652 (rd_flags drained)", "inst1": "W652 (rd_flags drained)"}, check=chk_prop(_rd_map, "W652 host reads"))
    D("dm_vpe1_present", setup_extra="; printf '%%s' '%s' > $R/cfg/w472/state/vpe1_stats" % (VPE1_FMT % (1000, 5, 5)),
      events=[(7, ("file", "cfg/w472/state/vpe1_stats", (VPE1_FMT % (50001000, 25, 25)).encode()))],
      check=chk_prop(_vpe1_present, "W652 vpe1 present"), term=(13, ("sig", signal.SIGTERM)))
    D("dm_vpe1_notpresent", setup_extra="; printf '%%s' '%s' > $R/cfg/w472/state/vpe1_stats" % VPE1_NOT,
      check=chk_prop(_vpe1_not, "W652 vpe1 not present"), term=(6, ("sig", signal.SIGTERM)))
    # F7 (R6b): 20 volatile-only host writes: 0 writes, no env load beyond start-up
    D("dm_vol_burst", events=[(3 + 2 * k, ("tool", ["hostwrite", "%A2%", "127", "70" if k % 2 else "00"])) for k in range(20)],
      expect={"writes": "D7", "env": "D7", "envbytes": "D7", "stdout": "strace", "stderr": "strace"},
      check=chk_prop(_vol_burst, "F7 volatile burst"), term=(46, ("sig", signal.SIGTERM)), timeout=90, qstrace=True)
    # F8 (R3): 6 dying-gasp toggles ~3 s apart
    D("dm_231_toggle", setup_extra="; envset nDyingGaspEnable 0",
      events=[(3 + 3 * k, ("tool", ["hostwrite", "%A2%", "231", "01" if k % 2 == 0 else "00"])) for k in range(6)],
      expect={"writes": "F8", "env": "F8", "envbytes": "F8"}, check=chk_prop(_dg_toggle, "F8 dying gasp"),
      term=(24, ("sig", signal.SIGTERM)), timeout=60)
    # F9: a save pending at SIGTERM is flushed with ONE env load (the old code: one per image + one for the write)
    D("dm_stop_flush", events=[(3, ("tool", ["hostwrite", "%A2%", "200", "41"]))],
      expect={"stdout": "strace", "stderr": "strace"}, check=chk_prop(_stop_flush, "F9 stop flush"),
      term=(4, ("sig", signal.SIGTERM)), qstrace=True)
    # W1038 (R4 #1): the stop's flush is bounded for the shutdown (omci_ngd.init's synchronous K05 stop): a save pending at
    # SIGTERM while another writer holds the env lock for 12 s — ours waits SFP_STOP_LOCK_MS (3 s), not the loop's 10 s, says
    # the save was not stored and exits. Stock wrote at once (no D7) and its fw_setenv met the held lock as it happened to:
    # every compared axis may differ, the property is ours alone
    D("dm_stop_locked", events=[(3, ("hold", 12)), (3, ("tool", ["hostwrite", "%A2%", "200", "41"]))],
      expect={k: "W1038 stop bound" for k in ("rc", "stdout", "stderr", "ioctl", "inst0", "inst1", "env", "envbytes", "writes")},
      check=chk_prop(_stop_locked, "W1038 stop bound"), term=(4, ("sig", signal.SIGTERM)), timeout=40)
    # F11 (R5): SIGUSR2 then 10 host writes: 10 verbose dumps, like stock
    D("dm_verbose", events=[(2, ("sig", signal.SIGUSR2))] +
      [(4 + 2 * k, ("tool", ["hostwrite", "%A2%", "200", "%02x" % (0x41 + k)])) for k in range(10)],
      expect={"writes": "D7", "env": "D7", "envbytes": "D7"}, check=chk_prop(_verbose, "F11 verbose"),
      term=(28, ("sig", signal.SIGTERM)), timeout=60)
    # F6 (R8): RX power alternating across the low-warning threshold every pass: the idle bound still holds
    rx = lambda v: b"\0\0\0\x01" + v.to_bytes(4, "big") + b"\0" * 24
    L.append(S("perf_flap", LOADED + T(["-a"], CANNED), daemon=True, timeout=60,
               events=[(3 + k, ("file", "cfg/w472/canned/4020cf0c.bin", rx(262 if k % 2 else 264))) for k in range(30)] +
               [(34, ("sig", signal.SIGTERM))],
               expect={"stdout": "strace", "stderr": "strace", "ioctl": "live DDM", "inst1": "live DDM", "writes": "-"},
               check=chk_idle, perf=True))
    return L


# ------------------------------------------------------------------------------------------ main
LOCK_WAIT_S = 3600      # a full serial run took ~25 min; a second one waits for it instead of rebuilding the sandbox under it
WORK_SUFFIX = "/build/scratch/sfp_i2c_sandbox"
sys.path.insert(0, os.path.join(HERE, "..", "..", "..", "tools"))
import test_slots                                           # noqa: E402  (the machine-wide case pool, #512)
import host_starve as HS                                    # noqa: E402  (W1056: a side the host starved)
RSS_MB = 200            # one case = two qemu-user sfp_i2c processes + their run_sfp.sh/syslogd helpers (INFERENCE, generous)


def guard_work(work):
    work = os.path.realpath(work)
    if not work.endswith(WORK_SUFFIX):
        sys.exit("sbx_diff: refusing workdir %r (must end in %s)" % (work, WORK_SUFFIX))
    return work


def lock_workdir(work, ns="diff"):
    """ONE run per (sandbox workdir, tool) (2026-09-25: two concurrent `make test` runs shared the default workdir; the
    second rebuilt the sandbox under the first, whose rows then crashed or compared another run's env). flock on the
    SIBLING <work>.<ns>.lock (outside the tree any run deletes); a second run of the same tool waits, then proceeds on its
    own terms. Each tool (ns: diff = sbx_diff, pe = proc_enable_test, tr = thr_restore_test) owns <work>/<ns>/ only, so
    the three tools of `make test-sfp_i2c` may run at once (make -j) without touching each other's sandboxes."""
    work = guard_work(work)
    if not re.match(r"^[a-z]+$", ns):
        sys.exit("sbx_diff: bad namespace %r" % ns)
    import fcntl
    os.makedirs(os.path.dirname(work), exist_ok=True)
    lpath = "%s.%s.lock" % (work, ns)
    lk = open(lpath, "w")
    try:
        fcntl.flock(lk, fcntl.LOCK_EX | fcntl.LOCK_NB)
    except BlockingIOError:
        print("sbx_diff: another run holds %s; waiting (max %d min)" % (lpath, LOCK_WAIT_S // 60), flush=True)
        t0 = time.time()
        while True:
            try:
                fcntl.flock(lk, fcntl.LOCK_EX | fcntl.LOCK_NB)
                break
            except BlockingIOError:
                if time.time() - t0 > LOCK_WAIT_S:
                    sys.exit("sbx_diff: BROKEN — %s still held after %d min" % (lpath, LOCK_WAIT_S // 60))
                time.sleep(2)
        print("sbx_diff: lock acquired after %.0f s" % (time.time() - t0), flush=True)
    return lk


def sandboxes(work, ns, sandbox, binary, keep, n):
    """n independent W472 sandboxes for one tool run (#512): <work>/<ns>/<i>/build/scratch/sfp_i2c_sandbox — every one
    passes the same workdir guard (Sbx, holdlock.py) and gets its own setup.sh run (its scripts have their workdir baked
    in). Without keep the tool's whole <work>/<ns> is deleted first (guarded: a real directory inside the guarded work).
    Call it with lock_workdir(work, ns) held."""
    work = guard_work(work)
    base = os.path.join(work, ns)
    if not keep and os.path.lexists(base):
        if os.path.islink(base) or not os.path.realpath(base).startswith(work + "/"):
            sys.exit("sbx_diff: refusing to delete %r" % base)
        for dp, dn, fn in os.walk(base):
            for x in dn:
                q = os.path.join(dp, x)
                if not os.path.islink(q):
                    os.chmod(q, 0o755)
        shutil.rmtree(base)
    dirs = [os.path.join(base, "%d" % i, "build", "scratch", "sfp_i2c_sandbox") for i in range(max(1, n))]
    import concurrent.futures
    with concurrent.futures.ThreadPoolExecutor(max_workers=min(8, len(dirs))) as ex:     # setup.sh: ~0.35 s each
        futs = [ex.submit(Sbx, d, sandbox, binary, keep) for d in dirs]
    return [f.result() for f in futs]                     # re-raises a BROKEN SANDBOX (SystemExit) here


def est_seconds(sc):
    """a rough duration, only to start the long scenarios first (the fakedev select sleeps <= 1 s per DDM pass, so a
    daemon's last event index ~ seconds; a HOLD snippet holds the env lock its number of seconds)"""
    s = 1.5 * len(sc["steps"])
    if sc["events"]:
        s += max(n for n, _ in sc["events"])
    for _, _, setup in sc["steps"]:
        m = re.search(r"holdlock\.py \$R (\d+)", setup)
        if m:
            s += int(m.group(1))
    return s


def run_side(sb, sc, who):
    """one binary through one scenario's steps in ONE sandbox (each side starts from a reset env: its first step is not
    chained). Returns the last step's result with the tested steps' env writes and starting env."""
    chained = False
    last, tw, start = None, 0, None
    for i, (kind, args, setup) in enumerate(sc["steps"]):
        sb.install("stock" if kind == "prep" else who)
        setup = setup.replace("%R%", sb.R)
        ev = [(n, ("tool", [x.replace("%A2%", sb.R + "/cfg/w472/state/inst1.bin").replace(
            "%A0%", sb.R + "/cfg/w472/state/inst0.bin") for x in act[1]]) if act[0] == "tool" else act)
              for n, act in sc["events"]] if i == len(sc["steps"]) - 1 else ()
        last_step = i == len(sc["steps"]) - 1
        r = sb.run("%s_%s_%d" % (sc["name"], who, i), args, setup, chained, sc["timeout"], ev,
                   live=sc.get("perf", False) and last_step,
                   qstrace=(sc.get("perf", False) or sc.get("qstrace", False)) and last_step)
        chained = True
        if kind == "test":
            w = writes(r)
            tw = None if w is None or tw is None else tw + w
            if start is None:
                start = r["env_before"]
        last = r
    last["writes"] = tw                              # env writes made by the TESTED binary's steps
    last["env_start"] = start                        # the env before the first TESTED step (W523)
    return last


def starved(sc, r):
    """W1056: the side was CUT by the wall-clock timeout before its last select-keyed event, and the time it had neither
    waiting for a CPU nor running is less than the time those events need -> the numbers (a str); else None"""
    ev = [n for n, act in sc.get("events") or () if isinstance(n, int)]
    cut = r.get("events_done", 0) < r.get("events_n", 0) or r.get("rc") == 137    # 137: run_sfp.sh's timeout -s KILL
    if not sc["daemon"] or not ev or not cut:
        return None
    need = max(ev) * 1.0                                # the daemons' idle cadence: one select per 1 s timeout
    free = r["timeout_s"] - r["wait_s"] - r["cpu_s"]
    if free >= need:
        return None
    return ("%d of %d events, rc %s, timeout %.0f s; run-queue wait %.1f s, CPU %.1f s: %.1f s left for %.0f s of selects"
            % (r["events_done"], r["events_n"], r.get("rc"), r["timeout_s"], r["wait_s"], r["cpu_s"], free, need))


def run_scenario(sc, pairs):
    """stock and ours AT THE SAME TIME, each in its own sandbox of one pair: the two sides share nothing (each resets
    its env, device state, configs and status files at its first step), and running them together keeps them under the
    same machine load — what the perf_* rows' pass-count comparison (within 3) assumes."""
    pair = pairs.get()
    try:
        for attempt in range(1 + STOCK_START_RERUNS):
            out = {}

            def side(who, sb):
                out[who] = run_side(sb, sc, who)
            th = threading.Thread(target=side, args=("stock", pair[0]))
            th.start()
            try:
                side("ours", pair[1])
            finally:
                th.join()
            if "stock" not in out:
                raise RuntimeError("sbx_diff: the stock side of %s raised (see the traceback above)" % sc["name"])
            if not (sc["daemon"] and stock_start_hung(out["stock"])):
                break
        out["stock"]["start_reruns"] = attempt
        return out["stock"], out["ours"]
    finally:
        pairs.put(pair)


# #512 (2026-10-01): the REFERENCE side's own start-up race. stock's daemon starts a thread, "dyinggaspOnInitializing"
# (fn_4025c8, SPEC_SFP_I2C §4.1 step 5), that popen()s `fw_printenv nDyingGaspEnable` and then writes A2[231] on EVERY
# path (0xff absent / 1 / 0: both arms of 0x4025d8 call fn_403668(1, 231, v)). Under CPU load (16 burners + the pool) that
# thread, now and then, never ran its fw_printenv at all (DATA: 2 of ~520 stock daemon runs over 11 full runs; dm_usr: the stub log holds
# the main thread's temp_slope/asc0/isTod_init/is1PPS_mode calls and no nDyingGaspEnable; no A2[231] write in 10
# selects), so stock lacked a write ours makes inline and the row went UNEXPECTED (dm_227_2, dm_usr). INFERENCE: a hung
# popen child of a multi-threaded uClibc program under qemu-user. Such a run is not a valid reference: the PAIR (both
# sides, same load) is run again, at most STOCK_START_RERUNS times; a stock side that never completes is compared as it
# is (UNEXPECTED, as before). Never triggered idle (every stock daemon run writes A2[231] before its first select), and
# nothing about OUR side decides a re-run.
STOCK_START_RERUNS = 2


def stock_start_hung(st):
    log = st.get("ioctl", "")
    return " select " in log and not re.search(r"SFP1 cmd=82845300 \S+ ctrl\.len=\d+ count=1 start=231 ", log)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--ours", required=True)
    ap.add_argument("--work", required=True)
    ap.add_argument("--sandbox", required=True)
    ap.add_argument("--only")
    ap.add_argument("--keep", action="store_true")
    ap.add_argument("--show", help="print the full reports of this scenario")
    ap.add_argument("--keep-status", help="copy the checked status document here (test-status-json)")
    a = ap.parse_args()
    global STATUS_KEEP
    STATUS_KEEP = a.keep_status
    lk = lock_workdir(a.work, "diff")                       # noqa: F841 (held until this process exits)
    sel = [sc for sc in scenarios() if not (a.only and not re.search(a.only, sc["name"]))]
    # #512: the scenarios run in parallel (the shared machine-wide pool bounds how many at once), longest first; every
    # comparison, property check (chk_status's --keep-status copy included) and print happens HERE, afterwards, in the
    # scenarios' own order — the output is the serial run's
    npairs = max(1, min(test_slots.width(RSS_MB), len(sel)))
    sbs = sandboxes(a.work, "diff", a.sandbox, a.ours, a.keep, 2 * npairs)
    import queue
    pairs = queue.Queue()
    for k in range(npairs):
        pairs.put((sbs[2 * k], sbs[2 * k + 1]))
    order = sorted(range(len(sel)), key=lambda k: -est_seconds(sel[k]))
    got = test_slots.pmap(lambda k: run_scenario(sel[k], pairs), order, jobs=npairs, rss_mb=RSS_MB, label="sbx_diff")
    results = [None] * len(sel)
    for k, r in zip(order, got):
        results[k] = r
    rows, bad, broken, nstarved = [], 0, 0, 0
    for sc, (st, ou) in zip(sel, results):
        bad_env = sc.get("badenv", False)       # F1 scenarios: the env has no valid copy on purpose (raw bytes compared)
        if st["rc"] is None or ou["rc"] is None or (not bad_env and (st["env_after"][0] is None or ou["env_after"][0] is None)) \
                or (bad_env and ou["env_before"][0] is not None):
            broken += 1
            rows.append((sc["name"], "BROKEN PROBE", "", ""))
            continue
        tcs = dyes_test(sc)                     # W1291 SFP-TC-SHARE (see tcs_strip)
        hup = sc["daemon"] and not tcs and any(e[1] == ("sig", signal.SIGHUP) for e in sc["events"])
        st_err = "".join(l for l in st["stderr"].splitlines(True) if not (tcs and l.startswith("[check_hw_eeprom:")))
        st_io, ou_io = norm_ioctl(st["ioctl"], sc["daemon"]), norm_ioctl(ou["ioctl"], sc["daemon"])
        st_out, ou_out = st["stdout"], ou["stdout"]
        if tcs:
            st_io, ou_io = tcs_strip(st_io, True), tcs_strip(ou_io, False)
            st_out, ou_out = (re.sub(r"EEPROM\[(\d)\]@0x[0-9A-F]{2}", r"EEPROM[\1]@0xNN", x) for x in (st_out, ou_out))
        if hup:
            # W1291 SFP-TC-SHARE: the reload (SIGHUP) applies the census to the A0h request; the prep was STOCK's `-d yes`
            # (0x50) and no census is planted, so ours sets 0xd0 (LISTEN) — on the unit the boot's own `-d yes` set it already
            ou_io = [l for l in ou_io if not re.match(r"^SFP0 cmd=80015302 nr=2\(addr_set\) ctrl\.len=\d+ val=d0 ", l)]
        cmp = {
            "rc": st["rc"] == ou["rc"],
            "stdout": st_out == ou_out,
            "stderr": st_err == ou["stderr"],
            "ioctl": st_io == ou_io,
            "inst0": (masked(st["inst0"]) == masked(ou["inst0"])) if tcs or (hup and ou["inst0"][0x3C2] == 0xD0)
            else st["inst0"] == ou["inst0"],
            "inst1": (masked(st["inst1"]) == masked(ou["inst1"])) if tcs else st["inst1"] == ou["inst1"],
            # W1455 EE2: sfp_snapshot (ours' daemon only) is compared by snap_check, the rest of the env without it
            "env": snap_env(st["env_after"])[0] == snap_env(ou["env_after"])[0] if not bad_env
            else st["envraw_after"] == ou["envraw_after"],
            "envbytes": snap_env(st["env_after"])[1] == snap_env(ou["env_after"])[1] if not bad_env
            else st["envraw_after"] == ou["envraw_after"],
            "writes": writes(st) == writes(ou),
        }
        expect = sc["expect"]
        if sc["daemon"]:
            # DDM bytes and flags are compared through inst1; the D7 flush and our status reads change nothing else.
            # W652: the rd_get drain is the one difference every daemon row declares (norm_ioctl drops its lines; rd_drain_check
            # below holds them to their shape and cadence) — its own key, so a real ioctl difference is never hidden behind it
            cmp["rd_get"] = st["ioctl"].count("cmd=c2845307") == ou["ioctl"].count("cmd=c2845307")
            cmp["wp_get"] = st["ioctl"].count("cmd=c284530a") == ou["ioctl"].count("cmd=c284530a")
            expect = dict(expect, rd_get="W652", wp_get="#624")
        if not cmp["env"] and "env" not in expect and not bad_env and w862_only(st, ou):
            expect = dict(expect, env="W862", envbytes="W862")     # only the stored run-time bytes differ (the docstring)
        diffs = [k for k, v in cmp.items() if not v]
        unexpected = [k for k in diffs if k not in expect and not (k == "writes" and writes(ou) is not None
                                                                          and writes(st) is not None and writes(ou) < writes(st))
                      and not (k == "envbytes" and cmp["env"])]
        note = ""
        if sc["check"]:
            ok, note = sc["check"](st, ou)
            if not ok:
                unexpected.append("check")
        if tcs and dyes_last(sc):
            ok_t, note_t = tcs_check(ou)
            note = (note + "; " if note else "") + note_t
            if not ok_t:
                unexpected.append("SFP-TC-SHARE")
        if sc["daemon"] and not bad_env:
            ok_h, note_h = handover_check(sc, st, ou)
            if not ok_h:
                unexpected.append("W922 handover")
                note = (note + "; " if note else "") + note_h
        if sc["daemon"]:                        # W652: the one difference every daemon row declares (see the docstring)
            ok_rd, note_rd = rd_drain_check(st, ou)
            note = (note + "; " if note else "") + note_rd
            if not ok_rd:
                unexpected.append("W652")
            ok_wp, note_wp = wp_read_check(st, ou)
            note = note + "; " + note_wp
            if not ok_wp:
                unexpected.append("#624")
            ok_a0, note_a0 = a0src_read_check(st, ou)
            note = note + "; " + note_a0
            if not ok_a0:
                unexpected.append("W1244")
            ok_sn, note_sn = snap_check(st, ou)
            note = note + "; " + note_sn
            if not ok_sn:
                unexpected.append("W1455 EE2")
        # a failed property check is UNEXPECTED even when nothing differs: the declared fix must be SEEN to happen
        verdict = "UNEXPECTED" if unexpected else ("IDENTICAL" if not diffs else "DOCUMENTED")
        why = [w for w in (starved(sc, st), starved(sc, ou)) if w]       # W1056: a side the host starved measured nothing
        if why:
            sides = [x for x, w in (("stock", starved(sc, st)), ("ours", starved(sc, ou))) if w]
            note = "host starved (%s): %s; %s" % ("+".join(sides), " / ".join(why), note)
            HS.note_starved("sbx_diff:" + sc["name"], note[:900])
            verdict, unexpected = "STARVED", []
            nstarved += 1
        if verdict == "UNEXPECTED":
            bad += 1
        reasons = ",".join(sorted(set(expect[k] for k in diffs if k in expect)))
        rows.append((sc["name"], verdict, "diff=" + ",".join(diffs) + (" [" + reasons + "]" if reasons else "")
                     + (" !" + ",".join(unexpected) if unexpected else ""),
                     "writes %s/%s %s" % (writes(st), writes(ou), note)
                     + (" [stock start-up hung, pair re-run %d]" % st["start_reruns"] if st.get("start_reruns") else "")))
        if verdict == "UNEXPECTED" or (a.show and re.search(a.show, sc["name"])):
            print("=" * 100)
            print("### %s: %s" % (sc["name"], unexpected))
            for k in unexpected:
                if k == "rc":
                    print("--- rc stock %r ours %r" % (st["rc"], ou["rc"]))
                elif k in ("stdout", "stderr"):
                    print("--- %s stock:\n%r\n--- %s ours:\n%r" % (k, st[k][:3000], k, ou[k][:3000]))
                elif k == "ioctl":
                    import difflib
                    for l in list(difflib.unified_diff(norm_ioctl(st["ioctl"], sc["daemon"]),
                                                       norm_ioctl(ou["ioctl"], sc["daemon"]), "stock", "ours", lineterm=""))[:60]:
                        print(l[:300])
                elif k in ("inst0", "inst1"):
                    d = [i - 1 for i in range(len(st[k])) if st[k][i] != ou[k][i]]
                    print("--- %s differs at data[] %s" % (k, d[:40]))
                    print("    stock %s\n    ours  %s" % (" ".join("%02x" % st[k][i + 1] for i in d[:24]),
                                                         " ".join("%02x" % ou[k][i + 1] for i in d[:24])))
                elif k in ("env", "envbytes") and not bad_env:
                    ks, ko = st["env_after"][0], ou["env_after"][0]
                    for key in sorted(set(ks) | set(ko)):
                        if ks.get(key) != ko.get(key):
                            print("--- env %s: stock %r / ours %r" % (key, (ks.get(key) or "")[:80], (ko.get(key) or "")[:80]))
            if a.show:
                print(st["report"][-4000:]); print(ou["report"][-4000:])
    w = max(len(r[0]) for r in rows) if rows else 10
    print("%-*s  %-11s  %s" % (w, "scenario", "verdict", "details (writes stock/ours)"))
    for r in rows:
        print("%-*s  %-11s  %s  %s" % (w, r[0], r[1], r[2], r[3]))
    n = len(rows)
    print("sbx_diff: %d scenarios: %d identical, %d documented, %d UNEXPECTED, %d BROKEN%s" % (
        n, sum(r[1] == "IDENTICAL" for r in rows), sum(r[1] == "DOCUMENTED" for r in rows), bad, broken,
        (", %d BROKEN PROBE (host starved, rc %d unless a row failed)" % (nstarved, HS.RC_STARVED)) if nstarved else ""))
    return 2 if broken or not n else (1 if bad else (HS.RC_STARVED if nstarved else 0))


def selftest():
    """W837: dg_thread_canonical on stock's real dm_231_05 log shape (2026-10-21): the start-up write moved, nothing else"""
    P = "pid=1 tid=%d SFP1 cmd=82845300 nr=0(set) ctrl.len=644 count=%d start=%d data=[%s] -> rc=0"
    head = ["pid=1 tid=1 open /dev/sfp_eeprom1 flags=0002 -> 7", P % (1, 2, 110, "01 00")]
    w126, w227, w229 = P % (1, 2, 126, "00 00"), P % (1, 1, 227, "00"), P % (1, 1, 229, "00")
    dg4, tail = P % (4, 1, 231, "ff"), [P % (1, 1, 373, "01"), P % (1, 1, 230, "00"), "pid=1 tid=1 select nfds=8 rd=000000b8 to=1.0 -> 0"]
    host45 = ["pid=1 tid=45 ONU cmd=40140308 dir=2 size=20 fio{error=0,length=20} zero out=[00] -> error=0", P % (45, 1, 231, "ff")]
    idle = head + [w126, w227, w229, dg4] + tail + host45 + ["pid=1 tid=1 select nfds=8 rd=000000b8 to=1.0 -> 0"]
    load = head + [dg4, w126, w227, w229] + tail + host45 + ["pid=1 tid=1 select nfds=8 rd=000000b8 to=1.0 -> 0"]
    ours = [l.replace("tid=4 ", "tid=1 ").replace("tid=45 ", "tid=1 ") for l in idle]
    hung = head + [w126, w227, w229] + tail + host45
    twice = head + [dg4, w126, w227, w229, P % (4, 1, 231, "01")] + tail
    checks = [
        ("idle order (start-up write after A2[229]) stays as it is", dg_thread_canonical(idle) == idle),
        ("load order (start-up write before A2[126]) + a second thread's A2[231] write -> the idle order (was: left as is, UNEXPECTED)",
         load != idle and dg_thread_canonical(load) == idle),
        ("ours (one thread) unchanged", dg_thread_canonical(ours) == ours),
        ("no start-up write (the first other thread is a host command's) -> unchanged", dg_thread_canonical(hung) == hung),
        ("the first other thread logged two lines -> unchanged", dg_thread_canonical(twice) == twice),
        ("a log without tid prefixes -> unchanged", dg_thread_canonical(["open x", "y"]) == ["open x", "y"]),
    ]
    # W1056 (TASKS #677): starved() — a daemon row with events to select 12 under a 30 s timeout
    sc = {"daemon": True, "events": [(3, ("tool", [])), (12, ("sig", 15))]}
    R = lambda **k: dict({"events_done": 1, "events_n": 2, "rc": 137, "timeout_s": 30.0, "wait_s": 0.0, "cpu_s": 2.0}, **k)
    cases = [("cut before its TERM, 22 s of run-queue wait -> starved", R(wait_s=22.0), True),
             ("cut before its TERM, no wait (a daemon that sleeps or hangs) -> its verdict stands", R(), False),
             ("cut after every event (killed mid-exit), 22 s of wait -> starved", R(events_done=2, wait_s=22.0), True),
             ("every event, a clean exit, 22 s of wait -> its verdict stands", R(events_done=2, rc=0, wait_s=22.0), False),
             ("cut, 15 s of wait + 6 s of CPU leave 9 s for 12 s of selects -> starved", R(wait_s=15.0, cpu_s=6.0), True)]
    for n_, r, want in cases:
        checks.append((n_, bool(starved(sc, r)) == want))
    checks.append(("a row without the daemon -> never starved", starved(dict(sc, daemon=False), R(wait_s=22.0)) is None))
    # the detector's mutants: each must change its case's answer
    for n_, mut, k in (("the run-queue wait not taken off", lambda r: dict(r, wait_s=0.0), 0),
                       ("the CPU time not counted", lambda r: dict(r, cpu_s=0.0), 4),
                       ("a cut after every event not seen", lambda r: dict(r, rc=0), 2)):
        checks.append(("mutant %r caught by: %s" % (n_, cases[k][0]), bool(starved(sc, mut(cases[k][1]))) != cases[k][2]))
    ok = all(g for _, g in checks)
    for n_, g in checks:
        print("  %s  %s" % ("PASS" if g else "FAIL", n_))
    print("sbx_diff: selftest %s (%d clauses)" % ("PASSED" if ok else "FAILED", len(checks)))
    return 0 if ok else 1


if __name__ == "__main__":
    if sys.argv[1:] == ["--selftest"]:
        sys.exit(selftest())
    sys.exit(main())
