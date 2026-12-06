#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""host_starve.py — was a timing row SLOW, or was it STARVED by the host? (W837, 2026-10-21). TEST ONLY.

    import sys, os; sys.path.insert(0, <omci-utils-ng>/tools); import host_starve as HS
    m = HS.Meter()
    m.add_proc("daemon", pid)                 # every thread of a process under test (qemu-user: one host thread per guest thread)
    m.add_thread("fake", agg="sum")           # a harness thread on the measured path (default: the calling thread)
    a = m.snap(); ...the timed window...; b = m.snap()
    w = m.waits(a, b)                         # {label: run-queue wait in the window, ms} — per label its MAX or SUM (below)
    v = HS.verdict(raw_ok, corrected_ok)      # "PASS" | "BROKEN" | "FAIL"
    m.start(); ...; m.stop(); m.wait_between(t0_ms, t1_ms, clock="mono")   # the same from a 20 ms background history

WHY. Timing rows (omci_ngd's drain latency under the guardian's 200 ms grace, FAST samples 1 s apart, the sfp_i2c DDM pass
count, the LuCI page's poll cadence) failed under host load ~20 — other agents building — and passed alone: the program under
test was not SLOW, it was not RUNNING. A wall-clock threshold cannot tell the two apart (METHOD 17: a probe that cannot tell
"no signal" from "not measuring" must report BROKEN PROBE). This module measures the one quantity that separates them: how long
the measured threads sat RUNNABLE on a run queue without a CPU — /proc/<pid>/task/<tid>/schedstat field 2 (run_delay, ns;
the kernel's sched_info, present whenever CONFIG_SCHED_INFO is, independent of kernel.sched_schedstats).

THE RULE (the callers apply it per sample, never to a run's average):
    raw within the bound                               -> PASS
    raw over the bound, (raw - run-queue wait) within  -> BROKEN PROBE (host starved: the numbers), exit RC_STARVED unless a
                                                          row FAILED
    (raw - run-queue wait) still over the bound        -> FAIL
A real defect is time the program spends RUNNING (a CPU-bound tick) or BLOCKED (a sleep, a blocking read, a lock): neither is
run-queue wait, so a defect stays over the bound after the subtraction and FAILS at any load. The bound is never widened.
CONSERVATIVE BY CONSTRUCTION: a label's threads are combined by MAX by default (two threads of one process waiting at the
same moment are one delay, and a helper thread's wait must not add to the worker's); agg="sum" only for threads that are
RUNNABLE ONLY WHILE SERVING the program under test (a fake device blocked in recv otherwise, the program blocked on its reply):
their every wait is on the path and in sequence, so the sum is the path's wait, not an over-count — the caller asserts that
when it chooses "sum". Labels on one causal chain (the daemon, its fakes) are summed by total();
wait_between() uses the history samples INSIDE [t0, t1] only (the outer ones would count wait from outside the window), so
it under-counts, and an under-count can only turn a BROKEN into a FAIL, never a FAIL into a PASS.

EXIT CONVENTION (shared by every row that uses this, read by tools/suite_stamp.py): RC_STARVED = 75 (sysexits EX_TEMPFAIL)
when the only non-passing rows were BROKEN (host starved); 1 when any row FAILED. Each starved row is also appended to
$SUITE_STARVED_LOG (one line "<row>\\t<numbers>") when set — suite_stamp sets it for a run.

LIMITS
  · Run-queue wait is the CFS/EEVDF run_delay of a RUNNABLE thread. Time a thread is not runnable for host reasons is NOT
    counted: a cgroup CPU-quota throttle (cpu.max; the throttled task is dequeued), a page fault served from swap, an I/O wait.
    Under those the rows still FAIL (the safe direction). DATA 2026-10-21: this host's agent scopes have cpu.max "max".
  · qemu-user maps each guest thread to one host thread; qemu's own helper threads (its RCU thread) are counted with the
    guest's — they sleep almost always, and the max-per-label rule keeps a helper's wait from adding to the guest's.
  · Only processes of this uid can be read (schedstat is world-readable on this kernel, the task list needs ptrace access
    to nothing). A process that exits between two snaps loses its threads from the delta (no wait counted: conservative).
  · run_delay is credited when a waiting thread next GETS a CPU (sched_info_arrive), so a thread starved RIGHT NOW reads no
    wait yet (W858: a qemu thread under SCHED_IDLE beside pinned spinners read 0 ms for 11 s, then 11.46 s at once). A caller
    that ends a wait on the corrected time must see in-progress starvation itself (W858's quit row: the thread in state 'R'
    with no CPU-time progress since its previous pass extends the wait).
  · Threads of one process can wait IN SEQUENCE (qemu's leader exits, then its RCU helper must run before wait4 returns):
    the per-label MAX under-counts that — measure the one thread on the path (add_tasks_fn) rather than the process.
  · The background history is sampled by a Python thread: when the HARNESS is starved its samples are late and sparse, so
    wait_between under-counts (conservative); its own lateness is reported as `meter_late_ms` for the numbers.
  · A TRACED program (suite_stamp runs every row under strace, seccomp-bpf: W912) stops in TASK_TRACED at each traced
    syscall until the tracer has handled it — not runnable, so none of that is ITS run-queue wait; on a loaded host it is
    the TRACER's (W1056, TASKS #677: live_sbx's FAST gaps of 1.5 s under 64 pinned hogs, only when traced). Every snap
    therefore also reads TracerPid (/proc/<pid>/task/<tid>/status) of each measured thread and counts every thread of each
    tracer under the label "tracer" (TRACER; max; one more label on the chain for total()). That OVER-counts where the
    tracer waited while serving ANOTHER tracee and ours ran free: it can turn a loaded traced run's FAIL into a BROKEN
    (not stamped, re-run), never into a PASS; untraced (TracerPid 0) nothing is added. Meter(tracers=False) turns it off.

    host_starve.py --selftest     known answers: a blocked thread waits 0 ns; a process pinned to one CPU beside three
                                  pinned spinners waits >= 100 ms of a 400 ms run; a traced child's tracer pinned beside three
                                  spinners is counted as "tracer" (>= 100 ms; where the host starved the CHILD, so the tracer
                                  had less to serve, that clause is BROKEN by its own numbers — tracer_clause; a BROKEN reading
                                  of it is measured again, STARVED_TRIES = 5 attempts in all, a FAIL never: retry_broken, BL4);
                                  the verdict table; retry_broken's rule; the conservative history. rc 0 · 1 a clause failed ·
                                  75 (RC_STARVED) the host starved a clause (every attempt) and none failed (the numbers
                                  printed, $SUITE_STARVED_LOG appended)
"""
import os, sys, threading, time

RC_STARVED = 75
TRACER = "tracer"           # W1056: the label of the measured threads' ptrace tracer (strace under suite_stamp)


class _Fds:
    """W1056: the per-thread /proc files a Meter reads, opened ONCE and re-read with pread (a seq_file regenerates at offset
    0). Under suite_stamp's strace every open() is a traced syscall — a ptrace stop the tracer must serve — while read/pread
    are not: a history that re-opened every file loaded the very tracer it measures (sbx_diff, 64 hogs + strace: 52 of 61
    rows cut by the timeout with the opening meter, 11 without one). A file whose task is gone (ESRCH) is closed; sweep()
    closes every file not read since the previous sweep (a task that left the listing). The thread LISTS (os.listdir of
    /proc/<pid>/task) are re-read at most every Meter.relist s."""

    def __init__(self):
        self.fds, self.used, self.lock = {}, set(), threading.Lock()

    def read(self, path):
        with self.lock:
            fd = self.fds.get(path)
            if fd is None:
                try:
                    fd = os.open(path, os.O_RDONLY | os.O_CLOEXEC)
                except OSError:
                    return None
                self.fds[path] = fd
            self.used.add(path)
            try:
                b = os.pread(fd, 8192, 0)
            except OSError:                              # the task is gone (ESRCH): closed, re-opened if listed again
                os.close(fd)
                del self.fds[path]
                return None
            return b.decode("latin1")                    # (a children file of a childless thread is legitimately empty)

    def sweep(self):
        with self.lock:
            for path in [x for x in self.fds if x not in self.used]:
                os.close(self.fds.pop(path))
            self.used = set()

    def close(self):
        with self.lock:
            for fd in self.fds.values():
                os.close(fd)
            self.fds, self.used = {}, set()


def _text(path, fds=None):
    if fds is not None:
        return fds.read(path)
    try:
        with open(path, encoding="latin1") as f:
            return f.read()
    except OSError:
        return None


def _read_ss(pid, tid, fds=None):
    t = _text("/proc/%d/task/%d/schedstat" % (pid, tid), fds)
    try:
        v = t.split()
        return int(v[0]), int(v[1])
    except (AttributeError, ValueError, IndexError):
        return None


def _tracer(pid, tid, fds=None):
    """the TracerPid of one thread (0 untraced / gone)"""
    for line in (_text("/proc/%d/task/%d/status" % (pid, tid), fds) or "").splitlines():
        if line.startswith("TracerPid:"):
            try:
                return int(line.split()[1])
            except (ValueError, IndexError):
                return 0
    return 0


def _exe(pid):
    try:
        return os.readlink("/proc/%d/exe" % pid)
    except OSError:
        return None


def _comm(pid, tid, fds=None):
    t = _text("/proc/%d/task/%d/comm" % (pid, tid), fds)
    return t.strip() if t is not None else None


def descendants(pid):
    """pid and every process below it (/proc/<pid>/task/*/children)"""
    out, todo = [], [int(pid)]
    while todo:
        p = todo.pop()
        if p in out:
            continue
        out.append(p)
        todo += _children(p)
    return out


def cmdline(pid):
    try:
        with open("/proc/%d/cmdline" % pid, "rb") as f:
            return f.read().replace(b"\0", b" ").decode("utf-8", "replace")
    except OSError:
        return ""


def _tids(pid):
    try:
        return [int(x) for x in os.listdir("/proc/%d/task" % pid)]
    except OSError:
        return []


def _children(pid, fds=None, tids=None):
    out = []
    for tid in (_tids(pid) if tids is None else tids):
        try:
            out += [int(x) for x in (_text("/proc/%d/task/%d/children" % (pid, tid), fds) or "").split()]
        except ValueError:
            pass
    return out


def mono_ms():
    return time.clock_gettime(time.CLOCK_MONOTONIC) * 1000.0


class Snap:
    __slots__ = ("wall", "mono", "v")

    def __init__(self, wall, mono, v):
        self.wall, self.mono, self.v = wall, mono, v


class Meter:
    def __init__(self, period=0.02, tracers=True, relist=0.5):
        self.tracers = tracers                                   # W1056: count the measured threads' tracer (TRACER)
        # W1056: a process's thread LIST (os.listdir: an open + getdents, both traced syscalls under strace) is re-read at most
        # every `relist` s; a thread born in between is counted from its first listing (an under-count: conservative)
        self.relist, self._tidc, self._tidl = relist, {}, threading.Lock()
        self.procs, self.threads, self.thread_fns = {}, {}, {}   # label -> [(pid, children)] / [(pid, tid)] / [fn -> [tid]]
        self.aggs, self.task_fns = {}, {}                        # label -> "max" (default) | "sum" / [fn -> [(pid, tid)]]
        self.period, self.hist, self.meter_late_ms = period, [], 0.0
        self._fds = _Fds()                                       # W1056: opened once, pread per snap (untraced)
        self._stop, self._th, self._lock = False, None, threading.Lock()

    def _agg(self, label, agg):
        if label == TRACER:
            raise ValueError("host_starve: label %s is the tracer's (W1056)" % label)
        if agg not in ("max", "sum") or self.aggs.get(label, agg) != agg:
            raise ValueError("host_starve: label %s: aggregation %s (already %s)" % (label, agg, self.aggs.get(label)))
        self.aggs[label] = agg

    def add_proc(self, label, pid, children=False, agg="max", comm=None):
        """every thread of pid (and of its descendants when children) — or, with comm, only the threads whose name
        (/proc/<pid>/task/<tid>/comm) is in comm: Chromium's renderer main thread is "CrRendererMain" in a child process"""
        self._agg(label, agg)
        self.procs.setdefault(label, []).append((int(pid), children, tuple(comm) if comm else None))
        return self

    def add_thread(self, label, tid=None, agg="max"):
        self._agg(label, agg)
        self.threads.setdefault(label, []).append((os.getpid(), threading.get_native_id() if tid is None else int(tid)))
        return self

    def add_tasks_fn(self, label, fn, agg="max"):
        """threads of ANY process found while the meter runs: fn() -> [(pid, tid)] (Chromium's renderers: their main thread
        is named after the program, so they are picked by their command line — luci_live_check.py's renderer_meter)"""
        self._agg(label, agg)
        self.task_fns.setdefault(label, []).append(fn)
        return self

    def add_threads_fn(self, label, fn, agg="max"):
        """threads of THIS process that appear while the meter runs (a fake device's per-connection server): fn() -> [tid]"""
        self._agg(label, agg)
        self.thread_fns.setdefault(label, []).append(fn)
        return self

    def _tids_of(self, pid):
        now = time.monotonic()
        with self._tidl:
            e = self._tidc.get(pid)
            if e and now - e[0] < self.relist:
                return list(e[1])
        tids = _tids(pid)
        with self._tidl:
            self._tidc[pid] = (now, tids)
            for k in [k for k, e in self._tidc.items() if now - e[0] > 60]:
                del self._tidc[k]
        return list(tids)

    def _gone(self, pid, tid):
        with self._tidl:
            e = self._tidc.get(pid)
            if e and tid in e[1]:
                self._tidc[pid] = (e[0], [x for x in e[1] if x != tid])

    def _ss(self, pid, tid):
        s = _read_ss(pid, tid, self._fds)
        if s is None:
            self._gone(pid, tid)                                 # not re-opened every snap until the next listing
        return s

    def snap(self):
        v = {}
        for label, ps in self.procs.items():
            for pid, ch, comm in ps:
                todo, seen = [pid], set()
                while todo:
                    p = todo.pop()
                    if p in seen:
                        continue
                    seen.add(p)
                    tids = self._tids_of(p)
                    for tid in tids:
                        if comm and _comm(p, tid, self._fds) not in comm:
                            continue
                        s = self._ss(p, tid)
                        if s:
                            v[(label, p, tid)] = s
                    if ch:
                        todo += _children(p, self._fds, tids)
        me = os.getpid()
        for label, ts in list(self.threads.items()) + [(lb, [(me, x) for fn in fns for x in fn() if x])
                                                        for lb, fns in self.thread_fns.items()] + \
                [(lb, [x for fn in fns for x in fn()]) for lb, fns in self.task_fns.items()]:
            for pid, tid in ts:
                s = _read_ss(pid, tid, self._fds)
                if s:
                    v[(label, pid, tid)] = s
        if self.tracers:
            # W1056: a traced thread waits in TASK_TRACED for its tracer — the tracer's run-queue wait is that thread's delay
            for tp in sorted({_tracer(p, t, self._fds) for (_lb, p, t) in list(v)} - {0}):
                for tid in self._tids_of(tp):
                    s = self._ss(tp, tid)
                    if s:
                        v[(TRACER, tp, tid)] = s
        self._fds.sweep()
        return Snap(time.time(), mono_ms(), v)

    @staticmethod
    def wait_ms(a, b, aggs=None):
        """{label: the run-queue wait between snaps a and b, ms} — per label the MAX over its threads, or their SUM where
        aggs[label] == "sum" (threads present in both snaps only)"""
        out = {}
        for k, (c1, w1) in b.v.items():
            if k in a.v:
                d = (w1 - a.v[k][1]) / 1e6
                out[k[0]] = out.get(k[0], 0.0) + d if (aggs or {}).get(k[0]) == "sum" else max(out.get(k[0], 0.0), d)
        return out

    def waits(self, a, b):
        return self.wait_ms(a, b, self.aggs)

    @staticmethod
    def cpu_ms(a, b):
        out = {}
        for k, (c1, w1) in b.v.items():
            if k in a.v:
                d = (c1 - a.v[k][0]) / 1e6
                out[k[0]] = max(out.get(k[0], 0.0), d)
        return out

    # ---- background history
    def _run(self):
        nxt = time.monotonic()
        while not self._stop:
            s = self.snap()
            with self._lock:
                self.hist.append(s)
            nxt += self.period
            now = time.monotonic()
            if now > nxt:
                self.meter_late_ms = max(self.meter_late_ms, (now - nxt) * 1000.0)
                nxt = now
            else:
                time.sleep(nxt - now)

    def start(self):
        self._stop = False
        self._th = threading.Thread(target=self._run, daemon=True)
        self._th.start()
        return self

    def stop(self):
        self._stop = True
        if self._th:
            self._th.join(2.0)
        if not (self._th and self._th.is_alive()):
            self._fds.close()

    def wait_between(self, t0, t1, clock="mono"):
        """{label: wait ms} between the first history snap at/after t0 and the last at/before t1 (INSIDE the window: an
        under-count, never an over-count); {} when fewer than two snaps fall inside"""
        with self._lock:
            h = list(self.hist)
        get = (lambda s: s.mono) if clock == "mono" else (lambda s: s.wall)
        inside = [s for s in h if t0 <= get(s) <= t1]
        if len(inside) < 2:
            return {}
        return self.waits(inside[0], inside[-1])

    def life(self, t0, t1, clock="mono", field="wait"):
        """{label: ms} between t0 and t1 for threads that COME AND GO inside the window (a run's process tree, started after
        t0 and gone before t1 — wait_between sees only threads present at both ends): per thread, its first and last history
        snaps INSIDE the window (an under-count, like wait_between), then per label its MAX or SUM. field "wait" = run-queue
        wait, "cpu" = CPU time (W1056: sfp_i2c's sbx_diff sides)"""
        with self._lock:
            h = list(self.hist)
        get = (lambda s: s.mono) if clock == "mono" else (lambda s: s.wall)
        first, last = {}, {}
        for snp in h:
            if t0 <= get(snp) <= t1:
                for k, val in snp.v.items():
                    first.setdefault(k, val)
                    last[k] = val
        i = 1 if field == "wait" else 0
        out = {}
        for k, val in last.items():
            d = (val[i] - first[k][i]) / 1e6
            out[k[0]] = out.get(k[0], 0.0) + d if self.aggs.get(k[0]) == "sum" else max(out.get(k[0], 0.0), d)
        return out


def total(waits, labels=None):
    """the chain's wait: the per-label maxima summed over the labels given (all when None)"""
    return sum(v for k, v in waits.items() if labels is None or k in labels)


def verdict(raw_ok, corrected_ok):
    return "PASS" if raw_ok else ("BROKEN" if corrected_ok else "FAIL")


def note_starved(row, text):
    p = os.environ.get("SUITE_STARVED_LOG")
    if p:
        try:
            with open(p, "a") as f:
                f.write("%s\t%s\n" % (row, text.replace("\n", " ")))
        except OSError:
            pass


def end_rc(n_fail, n_broken):
    return 1 if n_fail else (RC_STARVED if n_broken else 0)


# ------------------------------------------------------------------------------------------------ selftest
TRACER_MIN_MS = 100.0


STARVED_TRIES = 5     # BL4: a clause the host spoiled (BROKEN) is measured again, at most this many times in all


def retry_broken(measure, tries=STARVED_TRIES):
    """run measure() -> (text, verdict "PASS" | "BROKEN" | "FAIL") until its verdict is not BROKEN, at most `tries` times. A BROKEN
    reading is no measurement — the host held the CPU the clause needs (TASKS #834 BL4: with nothing of the gates running, 6 of 10
    selftests read the traced-child clause BROKEN on a host loaded ~13 by other sessions) — so it is taken AGAIN, each attempt a
    whole measurement of its own; a PASS or a FAIL is final at once (a FAIL is never retried, and no bound moves). -> (the last
    attempt's text, with "attempt k of n" when it took more than one, its verdict)"""
    n = max(1, tries)
    for k in range(1, n + 1):
        text, v = measure()
        if v != "BROKEN":
            break
    return (text + (" — attempt %d of %d (the earlier ones host-starved)" % (k, n) if k > 1 else "")), v


def tracer_clause(w):
    """the traced-child clause's verdict from the meter's own numbers (w = {label: wait ms} over the window): the tracer, pinned
    beside three spinners, waits >= TRACER_MIN_MS only while the CHILD keeps stopping at its syscalls — the child is the
    stimulus, and a child starved on ITS cpu by the host makes fewer stops, so the tracer is runnable (and waits) less. THE
    RULE's own form: raw = the tracer's wait >= the bound -> PASS; else (the tracer's wait + the child's own run-queue wait) >=
    the bound -> BROKEN (host starved: the stimulus did not run — r684, a selftest beside two long test runs read tracer 98 ms
    with the child waiting 87 ms); else FAIL. A meter that stopped counting the tracer FAILS whenever the child ran (its wait
    small), and under a starved child reads BROKEN, never PASS"""
    tr, kid = w.get(TRACER, 0.0), w.get("kid", 0.0)
    return verdict(tr >= TRACER_MIN_MS, tr + kid >= TRACER_MIN_MS)   # hs-mutant:tracer_corrected


def selftest():
    import subprocess
    checks = []
    # 1. a thread blocked on an Event is never runnable: its run-queue wait over 0.3 s is exactly 0
    ev = threading.Event()
    tid = []
    th = threading.Thread(target=lambda: (tid.append(threading.get_native_id()), ev.wait()), daemon=True)
    th.start()
    while not tid:
        time.sleep(0.001)
    time.sleep(0.05)
    m = Meter().add_thread("blocked", tid[0])
    a = m.snap()
    time.sleep(0.3)
    b = m.snap()
    ev.set()
    th.join()
    w = Meter.wait_ms(a, b)
    checks.append(("a blocked thread: wait 0 over 0.3 s (got %s)" % w, w.get("blocked") == 0.0))
    # 2. the positive control: a spinning child pinned to ONE cpu beside three pinned spinners must wait >= 100 ms of 0.4 s
    cpu = sorted(os.sched_getaffinity(0))[-1]
    spin = "import os,time; os.sched_setaffinity(0,{%d}); t=time.time()+%s\nwhile time.time()<t: pass"
    hogs = [subprocess.Popen([sys.executable, "-c", spin % (cpu, "3.0")]) for _ in range(3)]
    try:
        time.sleep(0.2)
        kid = subprocess.Popen([sys.executable, "-c", "import sys; sys.stdin.read(1); " + (spin % (cpu, "0.4")).replace("\n", "\n")],
                               stdin=subprocess.PIPE)
        m = Meter().add_proc("kid", kid.pid)
        time.sleep(0.1)                                   # the interpreter start-up is outside the window
        a = m.snap()
        kid.stdin.write(b"x")
        kid.stdin.flush()
        t0 = time.time()
        while kid.poll() is None and time.time() - t0 < 0.38:
            time.sleep(0.01)
        b = m.snap()
        kid.wait(10)
        w, c = Meter.wait_ms(a, b), Meter.cpu_ms(a, b)
        checks.append(("a starved child (4 spinners on cpu %d): wait >= 100 ms (wait %.0f ms, cpu %.0f ms)"
                       % (cpu, w.get("kid", 0), c.get("kid", 0)), w.get("kid", 0) >= 100.0))
    finally:
        for h in hogs:
            h.kill()
            h.wait()
    # 2b. W1056: a TRACED child stopped at its syscalls waits for its tracer — the tracer pinned beside three spinners, the child
    # on another CPU: the child's own wait stays small, the TRACER label's must be >= 100 ms of 0.4 s; tracers=False: no label.
    # It needs the child's CPU free for 0.4 s: a host-starved reading (BROKEN) is measured again (retry_broken, BL4); its verdict
    # maps to the report's True / False / "BROKEN" (until BL4 a FAIL went in as the string "FAIL", which report() counted as no
    # failure: a tracer meter that stopped counting passed this selftest)
    import shutil
    aff = sorted(os.sched_getaffinity(0))
    tcpu, kcpu = aff[-1], aff[-2] if len(aff) > 1 else aff[-1]

    def traced_child():
        hogs = [subprocess.Popen([sys.executable, "-c", spin % (tcpu, "4.0")]) for _ in range(3)]
        try:
            time.sleep(0.2)
            body = ("import os,sys,time; os.sched_setaffinity(0,{%d}); sys.stdin.read(1); t=time.time()+0.4\n"
                    "while time.time()<t: os.stat('/')" % kcpu)
            st = subprocess.Popen(["taskset", "-c", str(tcpu), "strace", "-f", "-qq", "-o", "/dev/null", "--seccomp-bpf",
                                   "-e", "trace=stat,newfstatat,statx", "--", sys.executable, "-c", body], stdin=subprocess.PIPE)
            kid = None
            t0 = time.time()
            while kid is None and time.time() - t0 < 5:
                # (strace forks short-lived probe children of its own at start-up — copies of strace, its argv included: the
                # kid is the traced process whose program is the interpreter)
                kid = next((p for p in descendants(st.pid) if p != st.pid and _tracer(p, p) == st.pid and
                            _exe(p) == os.path.realpath(sys.executable)), None)
                time.sleep(0.02)
            time.sleep(0.3)                              # the interpreter start-up is outside the window
            m, m0 = Meter().add_proc("kid", kid or 0), Meter(tracers=False).add_proc("kid", kid or 0)
            a, a0 = m.snap(), m0.snap()
            st.stdin.write(b"x")
            st.stdin.flush()
            t0 = time.time()
            while st.poll() is None and time.time() - t0 < 0.38:
                time.sleep(0.01)
            b, b0 = m.snap(), m0.snap()
            st.wait(20)
            w, w0 = Meter.wait_ms(a, b), Meter.wait_ms(a0, b0)
            v = tracer_clause(w) if kid is not None and TRACER not in w0 else "FAIL"
            return ("a traced child (its tracer beside 3 spinners on cpu %d, the child on cpu %d): tracer wait >= %d ms, "
                    "or with the child's own wait when the host starved the child (%s); tracers=False: no tracer label (%s)"
                    % (tcpu, kcpu, TRACER_MIN_MS, {k: round(x) for k, x in w.items()}, sorted(w0))), v
        finally:
            for h in hogs:
                h.kill()
                h.wait()
    if not shutil.which("strace"):
        checks.append(("a traced child: the tracer's wait is counted (strace not found: NOT MEASURED)", False))
    else:
        text, v = retry_broken(traced_child)
        checks.append((text, {"PASS": True, "FAIL": False}.get(v, v)))
    # 2d. BL4: retry_broken's rule on known readings (no host involved): BROKEN then PASS -> PASS in 2 attempts; a FAIL is final at
    # once (one attempt); BROKEN every time -> BROKEN after all the attempts
    calls = []

    def seq(vs):
        it = iter(vs)
        return lambda: (calls.append(1), ("x", next(it)))[1]
    got = []
    for vs, tries in ((["BROKEN", "PASS"], 5), (["FAIL", "PASS"], 5), (["BROKEN"] * 3, 3)):
        del calls[:]
        got.append((retry_broken(seq(vs), tries)[1], len(calls)))
    checks.append(("retry_broken: BROKEN, PASS -> PASS (2 attempts); FAIL -> FAIL (1, never retried); BROKEN x3 of 3 -> BROKEN (3) "
                   "(got %s)" % got, got == [("PASS", 2), ("FAIL", 1), ("BROKEN", 3)]))
    # 2c. the traced-child clause's own rule on known numbers (no host involved)
    tab = [({"kid": 13, TRACER: 151}, "PASS"), ({"kid": 87, TRACER: 98}, "BROKEN"), ({"kid": 10, TRACER: 0}, "FAIL"),
           ({"kid": 150}, "BROKEN"), ({"kid": 5, TRACER: 40}, "FAIL")]
    got = [tracer_clause(x) for x, _ in tab]
    checks.append(("tracer_clause: tracer 151 -> PASS; 98 + child 87 -> BROKEN; no tracer, child ran -> FAIL; no tracer, child "
                   "starved -> BROKEN; 40 + 5 -> FAIL (got %s)" % got, got == [v for _, v in tab]))
    # 3. the verdict table
    checks.append(("verdict: raw ok -> PASS; raw bad + corrected ok -> BROKEN; both bad -> FAIL",
                   (verdict(True, False), verdict(False, True), verdict(False, False)) == ("PASS", "BROKEN", "FAIL")))
    checks.append(("end_rc: a FAIL wins over BROKEN; BROKEN alone 75; nothing 0",
                   (end_rc(1, 3), end_rc(0, 2), end_rc(0, 0)) == (1, 75, 0)))
    # 4. the history is read INSIDE the window only (an under-count)
    m = Meter()
    m.hist = [Snap(0, t, {("d", 1, 1): (0, int(w * 1e6))}) for t, w in ((0, 0), (100, 50), (200, 150), (300, 400))]
    checks.append(("wait_between(50, 250) = 150 - 50 (inner snaps 100 and 200), not 400",
                   m.wait_between(50, 250) == {"d": 100.0}))
    checks.append(("wait_between with < 2 snaps inside = {} (no evidence, no forgiveness)", m.wait_between(110, 190) == {}))
    # 4b. W1056: life() — a thread that appears after the window's first snap and is gone before its last (a run's process tree)
    m = Meter()
    m.hist = [Snap(0, 0, {("d", 1, 1): (0, 0)}), Snap(0, 100, {("d", 1, 1): (0, 0), ("d", 2, 2): (5 * 10 ** 6, 10 * 10 ** 6)}),
              Snap(0, 200, {("d", 1, 1): (0, 0), ("d", 2, 2): (9 * 10 ** 6, 70 * 10 ** 6)}), Snap(0, 300, {("d", 1, 1): (0, 0)})]
    checks.append(("life(0, 300): the short-lived thread's 60 ms counted (wait_between: %s, life: %s, cpu %s)"
                   % (m.wait_between(0, 300), m.life(0, 300), m.life(0, 300, field="cpu")),
                   m.wait_between(0, 300) == {"d": 0.0} and m.life(0, 300) == {"d": 60.0} and m.life(0, 300, field="cpu") == {"d": 4.0}))
    # 5. max per label, sum over labels
    a = Snap(0, 0, {("d", 1, 1): (0, 0), ("d", 1, 2): (0, 0), ("f", 2, 3): (0, 0)})
    b = Snap(0, 0, {("d", 1, 1): (0, 30 * 10 ** 6), ("d", 1, 2): (0, 20 * 10 ** 6), ("f", 2, 3): (0, 5 * 10 ** 6)})
    w = Meter.wait_ms(a, b)
    checks.append(("two threads of one label: max (30), not sum (50); labels summed: 35", w == {"d": 30.0, "f": 5.0} and total(w) == 35.0))
    checks.append(("a \"sum\" label adds its threads (30 + 20)", Meter.wait_ms(a, b, {"d": "sum"})["d"] == 50.0))
    # 6. the comm filter: this process's threads by name (a named helper thread is found, the main thread is not)
    evn, got = threading.Event(), []
    th = threading.Thread(target=lambda: (got.append(threading.get_native_id()), evn.wait()), name="hs-probe", daemon=True)
    th.start()
    while not got:
        time.sleep(0.001)
    try:
        with open("/proc/self/task/%d/comm" % got[0], "w") as f:
            f.write("hs-probe")
    except OSError:
        pass
    keys = Meter().add_proc("p", os.getpid(), comm=("hs-probe",)).snap().v
    evn.set()
    th.join()
    checks.append(("add_proc(comm=...) keeps only the named thread (%s)" % sorted(k[2] for k in keys),
                   [k[2] for k in keys] == [got[0]]))
    m = Meter().add_proc("x", 1)
    try:
        m.add_thread("x", 1, agg="sum")
        checks.append(("one label, two aggregations -> refused", False))
    except ValueError:
        checks.append(("one label, two aggregations -> refused", True))
    checks.append(("the selftest's exit: PASS + BROKEN -> 75; FAIL + BROKEN -> 1; PASS alone -> 0",
                   [report([("x", True), ("y", "BROKEN")], quiet=True), report([("x", False), ("y", "BROKEN")], quiet=True),
                    report([("x", True)], quiet=True)] == [RC_STARVED, 1, 0]))
    return report(checks)


def report(checks, quiet=False):
    """the selftest's lines and exit: a clause is True = PASS, False = FAIL, or "BROKEN" (the host starved what it measures) —
    the tool's own exit convention: a FAIL wins, BROKEN alone is RC_STARVED with the numbers, never a FAIL"""
    nf = nb = 0
    for n, g in checks:
        if not quiet:
            print("  %s  %s" % ("BROKEN PROBE (host starved)" if g == "BROKEN" else "PASS" if g is True else "FAIL", n))
        nf += g is False
        nb += g == "BROKEN"
        if g == "BROKEN" and not quiet:
            note_starved("host_starve.selftest", n)
    rc = end_rc(nf, nb)
    if not quiet:
        print("host_starve: selftest %s (%d clauses)" % ("PASSED" if rc == 0 else "FAILED" if rc == 1 else
                                                        "BROKEN PROBE — the host starved %d clause(s), none failed" % nb,
                                                        len(checks)))
    return rc


if __name__ == "__main__":
    if sys.argv[1:] == ["--selftest"]:
        sys.exit(selftest())
    print(__doc__)
    sys.exit(2)
