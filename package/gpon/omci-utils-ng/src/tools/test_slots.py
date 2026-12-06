#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""test_slots.py — run a test driver's independent cases in parallel, bounded by ONE machine-wide pool (#512, 2026-10-01).

    import sys, os; sys.path.insert(0, os.path.join(<omci-utils-ng>, "tools")); import test_slots
    results = test_slots.pmap(fn, items, label="sbx_diff")      # results in ITEM order, whatever order they finish in

Why a pool and not a per-driver -j: `make -j test` runs several drivers at once and each driver fans out its own cases, so
per-driver worker counts MULTIPLY. Every worker here first takes a SLOT — an flock on one of N files in a shared directory —
so the number of cases running at once over ALL drivers, all `make` jobs and all concurrent `make test` runs in this tree
(several agents do that) is at most N. A slot is released when its case ends or its process dies (flock), so a killed run
leaks nothing. Waiters queue on a TURNSTILE lock (one more file in the slot dir) and only its holder scans the slots, so a
worker that just released a slot cannot take it straight back ahead of waiters already queued (#524: without it one driver kept
its slots until it ran out of cases and the others starved).

N = $OMNG_TEST_SLOTS, else min(cores - 2, available RAM / rss_mb) — the caller passes rss_mb, its per-case peak (DATA from
port_scoping/scripts/suite_profile.py). Slot dir = $OMNG_TEST_SLOTDIR, else ONE directory for the whole machine (/tmp/omng_test_slots-<uid>, a fixed path so every shell and agent names the same one):
every git worktree's runs share the same N slots (2026-10-21; a per-tree pool multiplied by the number of agent worktrees).
NESTING: a pmap inside a case that already holds a slot (a mutant run that runs a whole driver) would wait for slots its
siblings hold — a deadlock once every slot is taken. The rule: a case's descendants run INSIDE its slot (the slot is LENT, never
a second one taken) — a nested pmap runs its items one by one, without slots. A pmap knows it is nested by any of three marks:
  1. this THREAD holds a slot (an in-process pmap called from a case's fn);
  2. OMNG_TEST_NESTED=1 in its environment (pmap exports it to every program a case starts);
  3. a strict ANCESTOR process holds an flock on a slot file of this pool's dir (/proc/locks, the ppid chain walked to init).
Mark 3 is the one that cannot be lost: the marker of mark 2 lives in os.environ only while pmap runs, so a driver that built its
child environment BEFORE (envguard_mutate.py's `ENV = dict(os.environ, …)` at import time — TASKS #680, 2026-11-02: six sbx_diff.py
children futex-waited 1 h 52 min for slots their parent held, OMNG_TEST_SLOTS=6) or passes a clean env= lost it, and its children
queued on the pool they were inside of. A holder that is NOT an ancestor (another driver, another `make test`) still makes us
wait: the bound stays machine-wide. Counting nested acquisitions instead was rejected — a child would then need a slot of its own,
which either oversubscribes the pool (counted beside its parent) or waits for one (the deadlock).
OMNG_TEST_SLOTS=1 (or jobs=1) = the old serial behaviour, items in order, for an equivalence reference.
ONE POOL ON PURPOSE (measured 2026-10-01): a second, larger pool for cases that mostly SLEEP (qemu sandboxes sitting out daemon
windows at 1-3 % CPU) cut the full `make test` from 591 s to 482 s — and failed two targets that passed in every one-pool run:
the monitor sandbox ran its timeline at 100 ms per monitor second (a virtual clock since W817) and config_onu's
factoryreset scenario is timing-bound, and with 14 CPU-bound mutant workers PLUS the sleepers the machine sat at ~10 cores busy and they missed their windows. A sleeping
case holding a CPU slot is the price of never oversubscribing the cores that the time-scaled sandboxes need.
Limits: a slot bounds CASES, not processes — a case that itself starts several programs counts once; the order cases
FINISH in is not deterministic, so a driver must not print from inside fn if its output order matters (return the text and
print it from the results). The pool bounds CPU, not DIRECTORIES: a case's work dir must be its own, and a recipe's fixed
build/scratch dir shared by two concurrent `make test` runs is tools/scratch_lock.py's job (#514). Mark 3 sees only what this
process's /proc sees: a child in its own PID namespace (its own /proc) or one re-parented to init (a double fork) loses the
ancestor walk and keeps only mark 2 — such a child that a slot holder WAITS for, with a scrubbed environment, can still deadlock.
"""
import concurrent.futures, fcntl, os, sys, threading, time

HERE = os.path.dirname(os.path.abspath(__file__))
# ONE pool for the MACHINE, not per tree (2026-10-21): with one git worktree per agent, a per-tree slot dir gave every tree its own
# cores-2 slots — six agents ran 6 x 14 cases at once and the laptop sat at load 109 on 16 cores (suites 5-7x slower, timing rows
# failing and re-run). Shared by every tree of this user; the flock semantics are unchanged.
DEFAULT_DIR = "/tmp/omng_test_slots-%d" % os.getuid()   # a FIXED path: every shell, agent and sandbox must name the same one
_env_lock = threading.Lock()
_held = threading.local()              # mark 1: .slot is set while this thread's case runs inside a slot


def mem_available_mb():
    try:
        for line in open("/proc/meminfo"):
            if line.startswith("MemAvailable:"):
                return int(line.split()[1]) // 1024
    except OSError:
        pass
    return 4096


def cgroup_headroom_mb():
    """(MB, where) — the least memory any cgroup above this process may still take: memory.max - (anon + shmem + kernel) of its
    subtree (page cache is reclaimable inside a cgroup as on the host), the minimum over every level with a limit; None when no
    level has one or cgroup v2 cannot be read (TASKS #834 part BL3b: a pool sized from the HOST's MemAvailable inside a 6-GiB scope
    starts more browsers than the scope holds — the bless's suites run uncapped, a capped run must not be killed for it)"""
    try:
        rel = next(l.split(":", 2)[2].strip() for l in open("/proc/self/cgroup") if l.startswith("0::"))
    except (OSError, StopIteration):
        return None
    best = None
    d = os.path.join("/sys/fs/cgroup", rel.lstrip("/"))
    while len(d) > len("/sys/fs/cgroup"):
        try:
            mx = open(os.path.join(d, "memory.max")).read().strip()
            if mx != "max":
                st = dict(l.split() for l in open(os.path.join(d, "memory.stat")))
                used = sum(int(st.get(k, 0)) for k in ("anon", "shmem", "kernel"))
                room = (int(mx) - used) // (1 << 20)
                if best is None or room < best[0]:
                    best = (room, os.path.basename(d), "/" + os.path.relpath(d, "/sys/fs/cgroup"))
        except (OSError, ValueError):
            pass
        d = os.path.dirname(d)
    return best


def machine_slots():
    """-> (slots, why): the ONE pool's size — the CPUs this process may run on minus two (a bless pinned with taskset gets 9 of 16:
    os.cpu_count() would size it for all 16, W1168). Every pmap of a machine scans these slot files, whatever cap it has."""
    try:
        ncpu = len(os.sched_getaffinity(0))
    except (AttributeError, OSError):
        ncpu = os.cpu_count() or 2
    return max(1, ncpu - 2), "CPUs: %d usable - 2" % ncpu


def cpu_slots():
    """-> (cases, why): how many cases THIS caller may run at once — OMNG_TEST_SLOTS=N (a CAP on its own cases, TASKS #834 part
    BL3c; 1 = the serial reference, no slot taken), else the machine's pool (machine_slots)"""
    v = os.environ.get("OMNG_TEST_SLOTS")
    if v:
        return max(1, int(v)), "OMNG_TEST_SLOTS=%s" % v
    return machine_slots()


HOST_RESERVE_MB = 2048      # of the host's MemAvailable, kept for everything else
CG_RESERVE_MB = 512         # of a limited cgroup's room, kept for the job's own small processes (its drivers, the harness)


def free_mb():
    """-> (MB, words, scope): the memory a new case may take NOW — MemAvailable - 2 GiB (scope None: the host's, every case on it
    counts), or a limited cgroup's room - 512 MB when that is lower (scope = that cgroup's path: only cases inside it count)"""
    avail = mem_available_mb()
    free, words, scope = avail - HOST_RESERVE_MB, "MemAvailable %d MB - %d MB" % (avail, HOST_RESERVE_MB), None
    cg = cgroup_headroom_mb()
    if cg is not None and cg[0] - CG_RESERVE_MB < free:
        free, words = cg[0] - CG_RESERVE_MB, "the cgroup %s's room %d MB - %d MB" % (cg[1], cg[0], CG_RESERVE_MB)
        scope = cg[2] if len(cg) > 2 else None
    return free, words, scope


def _my_cgroup():
    try:
        return next(l.split(":", 2)[2].strip() for l in open("/proc/self/cgroup") if l.startswith("0::"))
    except (OSError, StopIteration):
        return "/"


def pool_info(rss_mb=300):
    """-> (slots, why): how many cases of rss_mb a caller could start NOW, and the bound that sets it — the CPUs, or the memory
    (free_mb() // rss_mb) — in words a suite log can show. For the callers that size lanes of their own (`test_slots.py` prints
    pool_size(), width() splits jobs); pmap itself uses cpu_slots() and admits each case by the live memory gate (Slot)."""
    cpu, why = cpu_slots()
    if why.startswith("OMNG_TEST_SLOTS"):
        return cpu, why
    free, words = free_mb()[:2]
    ram = max(1, free // max(rss_mb, 1))
    if ram < cpu:
        return ram, "RAM: %s, %d MB per case (the CPUs would allow %d)" % (words, rss_mb, cpu)
    return cpu, "%s (the RAM would allow %d: %s, %d MB per case)" % (why, ram, words, rss_mb)


def pool_size(rss_mb=300):
    return pool_info(rss_mb)[0]


_said, _said_lock = set(), threading.Lock()
LONG_WAIT_S = 10.0          # a pmap whose cases waited this long for slots in all says so when it ends


def _account(label, slot_wait, mem_wait, cases):
    """$SUITE_SLOT_WAITS (set per suite line by port_scoping/scripts/suite_profile.py): one line per parallel pmap — its cases'
    total wait for a slot, the part of it with a slot free and the memory not, the cases, the label — so a PASSING run's record
    says what its rows waited for (TASKS #834 part BL3c). Appended; a write that fails is skipped (bookkeeping never fails a case)."""
    p = os.environ.get("SUITE_SLOT_WAITS")
    if not p:
        return
    try:
        with open(p, "a") as f:
            f.write("%.1f %.1f %d %s\n" % (slot_wait, mem_wait, cases, (label or "pmap").replace(" ", "_")))
    except OSError:
        pass


def _say(label, text, key=None):
    """one stderr line per process and key (a driver calling the same pmap a hundred times says its pool once)"""
    with _said_lock:
        if key is not None and key in _said:
            return
        if key is not None:
            _said.add(key)
    sys.stderr.write("test_slots: %s: %s\n" % (label or "pmap", text))
    sys.stderr.flush()


def _mount_dev(path):
    """the device /proc/locks names for files under path: the superblock's (major:minor of the mount holding path in
    /proc/self/mountinfo). On btrfs stat()'s st_dev is the SUBVOLUME's anonymous device and differs from it (2026-11-28: /home is
    btrfs here — a pool dir under it, as the selftest's TemporaryDirectory with TMPDIR on /home, never matched mark 3: 00:37 from
    stat, 00:1e in /proc/locks), so both are matched. None when mountinfo cannot be read."""
    try:
        rp = os.path.realpath(path)
        best, dev = -1, None
        for line in open("/proc/self/mountinfo"):
            f = line.split()
            mp = f[4].replace("\\040", " ")
            if (rp == mp or rp.startswith(mp.rstrip("/") + "/")) and len(mp) > best:
                best, dev = len(mp), f[2]
        if dev is None:
            return None
        ma, mi = dev.split(":")
        return "%02x:%02x" % (int(ma), int(mi))
    except (OSError, ValueError, IndexError):
        return None


def _slot_files(d):
    """{(dev, ino)} of the pool's slot files in d (every numeric name: another process may have sized the pool larger), under
    both device numbers a file can show (_mount_dev)"""
    out = set()
    try:
        names = os.listdir(d)
    except OSError:
        return out
    mdev = _mount_dev(d)
    for n in names:
        if n.isdigit():
            try:
                st = os.stat(os.path.join(d, n))
            except OSError:
                continue
            out.add(("%02x:%02x" % (os.major(st.st_dev), os.minor(st.st_dev)), st.st_ino))
            if mdev:
                out.add((mdev, st.st_ino))
    return out


def _ancestors(pid=None):
    """the strict ancestors of pid (default: this process), parent first, up to (excluding) 0"""
    out, p = [], os.getppid() if pid is None else pid
    seen = set()
    while p > 1 and p not in seen:
        seen.add(p)
        out.append(p)
        try:
            with open("/proc/%d/stat" % p) as f:
                st = f.read()
            p = int(st[st.rindex(")") + 2:].split()[1])     # comm may hold spaces and ')': the fields after the LAST ')'
        except (OSError, ValueError, IndexError):
            break
    return out


def ancestor_holds_slot(d):
    """mark 3: does a strict ancestor process hold an flock on one of d's slot files? (granted locks only, never a waiter)"""
    files = _slot_files(d)
    if not files:
        return False
    anc = set(_ancestors())
    if not anc:
        return False
    try:
        lines = open("/proc/locks").read().splitlines()
    except OSError:
        return False
    for line in lines:
        f = line.split()
        if len(f) < 6 or f[1] == "->" or f[1] != "FLOCK":   # "N: -> FLOCK …" is a BLOCKED waiter, not a holder
            continue
        try:
            pid = int(f[4])
            mm, ino = f[5].rsplit(":", 1)
            ino = int(ino)
        except ValueError:
            continue
        if pid in anc and (mm, ino) in files:
            return True
    return False


def nested(d=None):
    """is this caller inside a slot already (any of the three marks of NESTING above)?"""
    if getattr(_held, "slot", False) or os.environ.get("OMNG_TEST_NESTED") == "1":
        return True
    return ancestor_holds_slot(d or os.environ.get("OMNG_TEST_SLOTDIR", DEFAULT_DIR))


STEP_ASIDE_S = 30.0         # a case the memory holds back lets the queue pass it this long, then keeps its turn
GRANT_S = 15.0              # a case's memory counts as "granted, not yet visible" this long after its start (its start-up allocation)


class Slot:
    """one held slot (context manager). need_mb > 0: THE MEMORY GATE (TASKS #834 part BL3b) — a free slot is taken only while the
    memory free NOW (free_mb()) minus what the cases admitted in the last GRANT_S seconds have not yet allocated holds need_mb; or
    when no other slot of the directory is held (a case alone always runs: progress). The grants are a small ledger in the slot
    dir (time, MB, slot), read and written only by the turnstile's holder; a grant ends with its case (its slot free) or after
    GRANT_S, when its memory is in MemAvailable's figure. Before, each pmap sized a pool once from MemAvailable at its start: the
    luci suite's render rows got a few slots from a stale, over-counted figure (1,767 s) and, counted honestly, rows starting
    together over-ran the memory (OOM-killed twice in a 6-GiB scope). MemAvailable, read live, already holds every running case."""

    def __init__(self, n, d, need_mb=0):
        self.n, self.d, self.need, self.f, self.i, self.waited, self.mem_waited = n, d, need_mb, None, None, 0.0, 0.0

    def __enter__(self):
        t0 = time.time()
        try:
            return self._take()
        finally:
            self.waited = time.time() - t0

    def _held_by_someone(self, i):
        f = open(os.path.join(self.d, "%d" % i), "a")
        try:
            fcntl.flock(f, fcntl.LOCK_EX | fcntl.LOCK_NB)
            fcntl.flock(f, fcntl.LOCK_UN)
            return False
        except BlockingIOError:
            return True
        finally:
            f.close()

    def _grants(self, now, got):
        """the ledger's live entries [(t, mb, slot, cgroup)] (the turnstile holder only): the newest per slot file, younger than
        GRANT_S, whose slot is still held — a case that ended (its slot free, or the slot we just took) has freed what it took"""
        newest = {}
        try:
            for line in open(os.path.join(self.d, "grants")):
                t, mb, i, cg = (line.split() + ["/"])[:4]
                t, mb, i = float(t), int(mb), int(i)
                if now - t < GRANT_S and i != got and (i not in newest or newest[i][0] < t):
                    newest[i] = (t, mb, i, cg)
        except (OSError, ValueError):
            pass
        return [g for g in newest.values() if self._held_by_someone(g[2])]

    def _record(self, grants):
        """write the ledger; a write that fails (a full /tmp, its user quota — 2026-11-29: EDQUOT failed two whole rows) admits the
        case unrecorded and says so once: the bookkeeping never fails a case"""
        tmp = os.path.join(self.d, "grants.tmp.%d" % os.getpid())
        try:
            with open(tmp, "w") as w:
                w.write("".join("%.3f %d %d %s\n" % x for x in grants))
            os.replace(tmp, os.path.join(self.d, "grants"))
        except OSError as e:
            try:
                os.unlink(tmp)
            except OSError:
                pass
            _say("test_slots", "the memory ledger %s could not be written (%s): cases are admitted without it" % (
                os.path.join(self.d, "grants"), e.strerror or e), ("ledger", self.d))

    def _alone(self, got):
        """no slot file of the directory but `got` is held by anyone"""
        for n in os.listdir(self.d):
            if n.isdigit() and int(n) != got:
                f = open(os.path.join(self.d, n), "a")
                try:
                    fcntl.flock(f, fcntl.LOCK_EX | fcntl.LOCK_NB)
                    fcntl.flock(f, fcntl.LOCK_UN)
                except BlockingIOError:
                    return False
                finally:
                    f.close()
        return True

    def _take(self):
        os.makedirs(self.d, exist_ok=True)
        # THE TURNSTILE (#524, W745, 2026-10-09): a waiter first queues on one more lock file (blocking flock), and only the
        # turnstile's holder scans the slots. Before it every waiter scanned on its own, and a worker that had just ended a case
        # re-took the slot it had just released at once (its first scan precedes any sleep), while the other waiters slept up to
        # 0.5 s between scans — so a pool's slots stayed with whichever driver held them first until it ran out of cases (DATA:
        # the LuCI suite's luci_live_check / render_use / uboot_check sat at ~20 % CPU for 450-577 s behind the render gate's
        # 800 renders). Now a worker wanting its next slot queues behind the waiters already blocked; the holder polls every
        # 20 ms (it is the only one polling). Deadlock-free: a slot holder never waits for the turnstile (a nested pmap takes no slot);
        # the memory gate admits a case that would run alone.
        mem_t0 = None
        while True:
            t = open(os.path.join(self.d, "turnstile.%d" % self.n), "a")
            try:
                fcntl.flock(t, fcntl.LOCK_EX)
                while True:
                    short = False
                    # from the TOP down (part BL3c): an old copy (worktrees cut before BL3c) still scans files 0 .. N-1 of its
                    # own small pool; taking the high files first leaves it its low ones until the machine is full
                    for i in reversed(range(self.n)):
                        f = open(os.path.join(self.d, "%d" % i), "a")
                        try:
                            fcntl.flock(f, fcntl.LOCK_EX | fcntl.LOCK_NB)
                        except BlockingIOError:
                            f.close()
                            continue
                        if self.need > 0:
                            now = time.time()
                            g = self._grants(now, i)
                            fm = free_mb()
                            scope = fm[2] if len(fm) > 2 else None     # a cgroup's room: only the grants inside it
                            mine = [x for x in g if scope is None or x[3] == scope or x[3].startswith(scope.rstrip("/") + "/")]
                            if fm[0] - sum(x[1] for x in mine) < self.need and not self._alone(i):
                                fcntl.flock(f, fcntl.LOCK_UN)
                                f.close()
                                mem_t0 = mem_t0 or now
                                short = True
                                break              # a slot is free, the memory is not
                            self._record(g + [(now, self.need, i, _my_cgroup())])
                        if mem_t0 is not None:
                            self.mem_waited = time.time() - mem_t0
                        self.f, self.i = f, i
                        return self
                    # STEP ASIDE (part BL3b): a case the memory holds back gives the turnstile to the waiters behind it (a small
                    # case that fits takes the free slot) and queues again — until it has waited STEP_ASIDE_S, then it keeps the
                    # turnstile until it fits (no starvation). DATA, before it: the head of the queue, a 3-render case waiting
                    # for 1,680 MB, held every other row behind it — one slot of ten held for 1,937 of 2,637 s.
                    if short and time.time() - mem_t0 < STEP_ASIDE_S:
                        break
                    time.sleep(0.02)
            finally:
                t.close()              # closing the description releases the turnstile
            time.sleep(0.05)

    def __exit__(self, *exc):
        fcntl.flock(self.f, fcntl.LOCK_UN)
        self.f.close()


def width(rss_mb=300):
    """how many ways a driver should SPLIT one big job (chunks of one long process): the pool size, or 1 inside a case
    that already holds a slot (nested(): the marks of NESTING) — there the split would only add process start-ups"""
    return 1 if nested() else pool_size(rss_mb)


def chunks(items, n):
    """items split into at most n contiguous runs of near-equal length, order kept (concatenating them gives items)"""
    items = list(items)
    n = max(1, min(n, len(items)))
    q, r = divmod(len(items), n)
    out, i = [], 0
    for k in range(n):
        j = i + q + (1 if k < r else 0)
        out.append(items[i:j])
        i = j
    return [c for c in out if c]


def pmap(fn, items, jobs=None, rss_mb=300, label="", per_slot=1):
    """fn(item) for every item, at most min(jobs, pool) at once machine-wide; returns the results in item order.
    An exception in fn is re-raised (after every started case has ended) for the first failing item.
    per_slot=K (SHARED SLOTS, TASKS #834 part BL3): for cases that mostly WAIT, each slot runs K consecutive items at once (the
    slot is one case of K items, taken for them together and released when the last ends). The driver passes the K it MEASURED:
    K such items at once use at most the one core a slot stands for. rss_mb stays per ITEM (the RAM bound counts K x rss_mb per
    slot); jobs caps ITEMS at once (jobs=1: serial); a pool of 1 stays serial (OMNG_TEST_SLOTS=1, the reference); every thread
    that runs an item carries mark 1 of NESTING (a pmap inside fn runs in the slot)."""
    items = list(items)
    k = max(1, int(per_slot))
    if jobs is not None:
        k = min(k, max(1, jobs))
    cap, why = cpu_slots()
    # THE ONE POOL (TASKS #834 part BL3c): every pmap scans the same slot files — the machine's size, or more when a cap above it
    # was asked — and OMNG_TEST_SLOTS=N caps only how many cases THIS caller runs at once. Until BL3c an explicit N was the
    # pool itself (files 0 .. N-1): a waiter of such a pool, its files taken by others, held the turnstile while the larger pools'
    # waiters behind it stood with slots free (DATA, BL3c: three pools of 4 beside a pool of 10 doubled its time, 4.5 slots free)
    pool_n = max(machine_slots()[0], cap)
    need = rss_mb * k
    n = cap
    if jobs is not None:
        n = min(n, max(1, jobs // k))
    if cap <= 1:                       # a cap of 1 = the serial reference, whatever the driver measured
        k, n = 1, 1
    if len(items) <= 1:
        return [fn(x) for x in items]
    d = os.environ.get("OMNG_TEST_SLOTDIR", DEFAULT_DIR)
    reference = os.environ.get("OMNG_TEST_SLOTS") == "1" or jobs == 1
    if n <= 1 and k == 1:
        if not reference and not nested(d):   # a bound, not the reference, made it serial: a row's log must be able to say so
            _say(label, "pool of 1 slot, so its %d items run ONE BY ONE — set by %s" % (len(items), why), ("serial", label, why))
        return [fn(x) for x in items]
    if nested(d):                      # inside a slot already: run in it, one by one (NESTING above)
        return [fn(x) for x in items]
    _say(label, "pool of %d slot(s)%s, %d item(s) per slot — set by %s; each case admitted while %d MB is free (now: %s)" % (
        pool_n, "" if n == pool_n else " (this pmap runs at most %d at once: %s)" % (n, why if why.startswith("OMNG") else "jobs=%s" % jobs),
        k, machine_slots()[1], need, free_mb()[1]), ("pool", label, pool_n, n, k))
    waits, mwaits, wl = [], [], threading.Lock()
    t_start = time.time()

    def held(x):
        _held.slot = True
        try:
            return fn(x)
        finally:
            _held.slot = False

    def one(g):
        sl = Slot(pool_n, d, need)
        with sl:
            with wl:
                waits.append(sl.waited)
                mwaits.append(sl.mem_waited)
            if len(g) == 1:
                return [held(g[0])]
            with concurrent.futures.ThreadPoolExecutor(max_workers=len(g), thread_name_prefix=(label or "slot") + "_k") as ex:
                fs = [ex.submit(held, x) for x in g]
                concurrent.futures.wait(fs)
            return [f.result() for f in fs]

    groups = [items[i:i + k] for i in range(0, len(items), k)]
    with _env_lock:                    # every program a case starts inherits it (see NESTING above); restored afterwards,
        old = os.environ.get("OMNG_TEST_NESTED")        # so a driver's NEXT pmap (a second phase) is parallel again
        os.environ["OMNG_TEST_NESTED"] = "1"
    try:
        with concurrent.futures.ThreadPoolExecutor(max_workers=min(n, len(groups)), thread_name_prefix=label or "slot") as ex:
            futs = [ex.submit(one, g) for g in groups]
            concurrent.futures.wait(futs)
    finally:
        with _env_lock:
            if old is None:
                os.environ.pop("OMNG_TEST_NESTED", None)
            else:
                os.environ["OMNG_TEST_NESTED"] = old
    tot = sum(waits)
    _account(label, tot, sum(mwaits), len(waits))
    if tot >= LONG_WAIT_S:             # what a row was waiting for: the pool (one line; the slots themselves are machine-wide)
        _say(label, "its %d case(s) waited %.0f s in all for a slot (longest %.1f s, mean %.1f s; %.0f s of it with a slot free and "
             "the memory not: %d MB per case) over %.0f s; pool of %d slot(s) — %s" % (len(waits), tot, max(waits), tot / len(waits),
             sum(mwaits), need, time.time() - t_start, pool_n, why))
    return [r for f in futs for r in f.result()]


def nested_check(slots, mod_dir=HERE, timeout=20.0, slotdir=None):
    """TASKS #680's nested user, the shape that hung: an outer pmap whose cases each start a child with an environment built
    BEFORE the pmap (no OMNG_TEST_NESTED, as envguard_mutate.py's ENV), the child running a pmap of its own. Runs the test_slots
    found in mod_dir with OMNG_TEST_SLOTS=slots in its own process group; killed after timeout (a deadlock reads as a failure,
    never a hang). Returns (finished, detail)."""
    import signal, subprocess, sys, tempfile
    child = ("import sys,time\nsys.path.insert(0,%r)\nimport test_slots\n"
             "print(test_slots.pmap(lambda x: (time.sleep(0.05), x * x)[1], range(4)))" % mod_dir)
    outer = ("import os,subprocess,sys\nsys.path.insert(0,%r)\nimport test_slots\nENV = dict(os.environ)\n"
             "r = test_slots.pmap(lambda i: subprocess.run([sys.executable, '-c', %r], env=ENV, capture_output=True,"
             " text=True).stdout.strip(), range(%d))\nprint(repr(r))" % (mod_dir, child, max(2, slots)))
    with tempfile.TemporaryDirectory(prefix="slots_nest.") as td:
        env = dict(os.environ, OMNG_TEST_SLOTS=str(slots), OMNG_TEST_SLOTDIR=slotdir or td)
        env.pop("OMNG_TEST_NESTED", None)
        pr = subprocess.Popen([sys.executable, "-c", outer], env=env, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL,
                              text=True, start_new_session=True)      # stderr: the pools' own lines (pmap says its pool there)
        try:
            out, _ = pr.communicate(timeout=timeout)
        except subprocess.TimeoutExpired:
            os.killpg(pr.pid, signal.SIGKILL)          # the whole tree: blocked grandchildren must not outlive the check
            pr.communicate()
            return False, "deadlocked: no answer in %.0f s" % timeout
    want = repr(["[0, 1, 4, 9]"] * max(2, slots))
    return out.strip() == want, "rc %d output %r" % (pr.returncode, out.strip()[-120:])


def selftest():
    import subprocess, sys, tempfile
    global free_mb
    ok = True
    real_free = free_mb
    # the pool's clauses run with the memory gate wide open (the selftest's cases take no memory; it may run in a small cgroup);
    # the gate's own clauses below patch the figures it reads
    free_mb = lambda: (10 ** 6, "the selftest's open gate")
    try:
        return _selftest(subprocess, sys, tempfile, real_free)
    finally:
        free_mb = real_free


def _selftest(subprocess, sys, tempfile, real_free):
    global free_mb
    ok = True
    with tempfile.TemporaryDirectory() as d:
        os.environ["OMNG_TEST_SLOTDIR"] = d
        os.environ.pop("OMNG_TEST_NESTED", None)
        os.environ["OMNG_TEST_SLOTS"] = "3"
        live, peak, lk = [0], [0], threading.Lock()

        def work(x):
            with lk:
                live[0] += 1
                peak[0] = max(peak[0], live[0])
            time.sleep(0.15)
            with lk:
                live[0] -= 1
            return x * x

        t0 = time.time()
        r = pmap(work, range(9))
        dt = time.time() - t0
        checks = [("results in item order", r == [x * x for x in range(9)]),
                  ("never more than 3 at once", peak[0] <= 3),
                  ("actually parallel (3 at once seen)", peak[0] == 3),
                  ("9 x 0.15 s in ~3 rounds (< 0.9 s)", dt < 0.9)]
        checks.append(("OMNG_TEST_NESTED restored after pmap", "OMNG_TEST_NESTED" not in os.environ))
        # nested: a pmap inside a case (in-process, or a child that inherits OMNG_TEST_NESTED=1) runs serially, no slots
        inner_peak = []

        def outer(x):
            peak[0] = 0
            r_ = pmap(work, range(3))
            inner_peak.append(peak[0])
            return r_

        os.environ["OMNG_TEST_SLOTS"] = "1"       # one outer case at a time, so the inner peak is the inner pmap's own
        pmap(outer, range(1))
        os.environ["OMNG_TEST_SLOTS"] = "3"
        r2 = pmap(outer, range(2))
        checks.append(("nested pmap runs one at a time (no deadlock with all slots held)",
                       r2 == [[0, 1, 4]] * 2 and inner_peak and max(inner_peak) <= 2))
        seen = pmap(lambda x: subprocess.run([sys.executable, "-c", "import os; print(os.environ.get('OMNG_TEST_NESTED'))"],
                                             capture_output=True, text=True).stdout.strip(), range(2))
        checks.append(("a child of a case inherits OMNG_TEST_NESTED=1", seen == ["1", "1"]))
        # the slots are machine-wide: a second process holding every slot of the pool blocks this one (since BL3c the pool is the
        # machine's size — OMNG_TEST_SLOTS only caps a caller's own cases)
        os.environ.pop("OMNG_TEST_NESTED", None)
        MS = max(machine_slots()[0], 3)
        holder = subprocess.Popen([sys.executable, "-c",
                                   "import fcntl,sys,time\nfs=[open('%%s/%%d'%%(%r,i),'a') for i in range(%d)]\n"
                                   "[fcntl.flock(f,fcntl.LOCK_EX) for f in fs]\nprint('held',flush=True)\ntime.sleep(0.6)" % (d, MS)],
                                  stdout=subprocess.PIPE, text=True)
        holder.stdout.readline()
        t0 = time.time()
        pmap(lambda x: x, range(2))
        checks.append(("waits for slots another process holds (>= 0.4 s)", time.time() - t0 >= 0.4))
        holder.wait()
        # fairness (#524): another process keeps both slots busy with a long list of short cases; a pmap started after it
        # must get a slot within a few cases, not after the whole list (before the turnstile: after it, ~3 s here)
        # (BL3c: the hog fills the WHOLE pool — its cap is the machine's — with 30 rounds of cases, and asks 1 MB a case so the
        # memory gate never holds it back: since BL3b a hog in a small cgroup was gated by memory and let the parent in whatever
        # the turnstile did — the clause no longer caught a pool without one. The clause itself is unchanged)
        os.environ.pop("OMNG_TEST_NESTED", None)
        os.environ["OMNG_TEST_SLOTS"] = "2"
        hog = subprocess.Popen([sys.executable, "-c",
                                "import sys,time\nsys.path.insert(0,%r)\nimport test_slots\nprint('go',flush=True)\n"
                                "test_slots.pmap(lambda x: time.sleep(0.1), range(%d), rss_mb=1)\nprint('done',flush=True)" % (HERE, 30 * MS)],
                               stdout=subprocess.PIPE, text=True, env={k_: v_ for k_, v_ in os.environ.items() if k_ != "OMNG_TEST_SLOTS"})
        hog.stdout.readline()
        time.sleep(0.3)
        t0 = time.time()
        pmap(lambda x: x, range(2))
        waited = time.time() - t0
        hog_done = hog.stdout.readline().strip() == "done"
        hog.wait()
        checks.append(("a pool another process keeps busy hands over a slot within a few cases (%.2f s < 1 s)" % waited,
                       waited < 1.0 and hog_done))
        os.environ["OMNG_TEST_SLOTS"] = "1"
        os.environ.pop("OMNG_TEST_NESTED", None)
        peak[0] = 0
        pmap(work, range(3))
        checks.append(("OMNG_TEST_SLOTS=1 is serial", peak[0] == 1))
        err = None
        os.environ["OMNG_TEST_SLOTS"] = "3"
        os.environ.pop("OMNG_TEST_NESTED", None)
        try:
            pmap(lambda x: 1 // (x - 2), range(4))
        except ZeroDivisionError as e:
            err = e
        checks.append(("an exception in a case is re-raised", err is not None))
        checks.append(("chunks keep order and cover everything",
                       sum(chunks(range(10), 3), []) == list(range(10)) and [len(c) for c in chunks(range(10), 3)] == [4, 3, 3]
                       and chunks(range(2), 5) == [[0], [1]] and chunks([], 3) == []))
        # TASKS #680: a nested user whose children lost OMNG_TEST_NESTED (an env built before pmap) must finish at any pool
        # size — it deadlocked on the pre-#680 pool at 2 slots and above (the parent's cases held every slot)
        for k in (1, 2):
            done, detail = nested_check(k)
            checks.append(("a nested user with a pre-built child env finishes at OMNG_TEST_SLOTS=%d (%s)" % (k, detail), done))
        # mark 3 alone: a child of a slot holder with a SCRUBBED environment is nested; one of a non-holder is not
        os.environ["OMNG_TEST_SLOTS"] = "2"
        probe = "import sys\nsys.path.insert(0,%r)\nimport test_slots\nprint(test_slots.nested(%r))" % (HERE, d)
        scrub = {k: v for k, v in os.environ.items() if k != "OMNG_TEST_NESTED"}
        seen = pmap(lambda x: subprocess.run([sys.executable, "-c", probe], env=scrub, capture_output=True,
                                             text=True).stdout.strip(), range(2))
        alone = subprocess.run([sys.executable, "-c", probe], env=scrub, capture_output=True, text=True).stdout.strip()
        checks.append(("a slot holder's child is nested with no env marker (%s), a non-holder's child is not (%s)" % (seen, alone),
                       seen == ["True", "True"] and alone == "False"))
        # the default size (no OMNG_TEST_SLOTS): as many cases at once as the pool has slots — the nesting test cost no parallelism
        os.environ.pop("OMNG_TEST_SLOTS", None)
        os.environ.pop("OMNG_TEST_NESTED", None)
        dn = pool_size()
        live[0] = peak[0] = 0

        def slow(x):
            with lk:
                live[0] += 1
                peak[0] = max(peak[0], live[0])
            time.sleep(0.3)
            with lk:
                live[0] -= 1
        pmap(slow, range(dn))
        checks.append(("the default-size pool (%d slots) runs %d at once (seen %d)" % (dn, dn, peak[0]), peak[0] == dn))
        os.environ["OMNG_TEST_SLOTS"] = "3"
        os.environ["OMNG_TEST_NESTED"] = "1"
        checks.append(("width() is 1 when nested", width() == 1))
        os.environ.pop("OMNG_TEST_NESTED", None)
        checks.append(("width() is the pool size otherwise", width() == 3))
        # SHARED SLOTS (per_slot, TASKS #834 part BL3): 2 slots x 3 items each = 6 at once, in item order, every item's thread
        # marked as inside a slot, and still only 2 slots taken (seen from inside: slot files 0 and 1 locked, 2 and 3 free)
        os.environ["OMNG_TEST_SLOTS"] = "2"
        os.environ.pop("OMNG_TEST_NESTED", None)
        marks, locked = [], []
        MS0 = machine_slots()[0]

        def shared(x):
            with lk:
                live[0] += 1
                peak[0] = max(peak[0], live[0])
                marks.append(getattr(_held, "slot", False))
            if x == 0:
                time.sleep(0.05)
                for i in range(max(MS0, 4)):
                    f = open(os.path.join(d, "%d" % i), "a")
                    try:
                        fcntl.flock(f, fcntl.LOCK_EX | fcntl.LOCK_NB)
                        fcntl.flock(f, fcntl.LOCK_UN)
                    except BlockingIOError:
                        locked.append(i)
                    f.close()
            time.sleep(0.15)
            with lk:
                live[0] -= 1
            return x * x
        live[0] = peak[0] = 0
        r = pmap(shared, range(12), per_slot=3)
        checks.append(("per_slot=3 on 2 slots: results in item order", r == [x * x for x in range(12)]))
        checks.append(("per_slot=3 on 2 slots: 6 items at once (seen %d)" % peak[0], peak[0] == 6))
        checks.append(("per_slot=3 on 2 slots: exactly 2 slots taken, the pool's two highest (%s)" % locked, locked == [MS0 - 2, MS0 - 1]))
        checks.append(("per_slot: every item's thread carries the slot mark", len(marks) == 12 and all(marks)))
        live[0] = peak[0] = 0
        pmap(shared, range(1, 7), per_slot=3, jobs=1)
        checks.append(("per_slot with jobs=1 is serial (seen %d)" % peak[0], peak[0] == 1))
        live[0] = peak[0] = 0
        pmap(shared, range(1, 9), per_slot=3, jobs=4)
        checks.append(("per_slot=3 with jobs=4: at most 4 items at once (seen %d)" % peak[0], 1 < peak[0] <= 4))
        os.environ["OMNG_TEST_SLOTS"] = "1"
        live[0] = peak[0] = 0
        pmap(shared, range(1, 7), per_slot=3)
        checks.append(("per_slot on a pool of 1 is serial, the reference (seen %d)" % peak[0], peak[0] == 1))
        # THE MEMORY GATE (part BL3b): 3000 MB free admits ONE case of 2 x 1000 MB at a time (the second waits for the first to end;
        # a case alone always runs), 5000 MB two at once; the static figure for lane-sizing callers (pool_info) counts the same
        os.environ["OMNG_TEST_SLOTS"] = "4"
        global mem_available_mb, cgroup_headroom_mb
        real_mem, real_cg = mem_available_mb, cgroup_headroom_mb
        open_gate, free_mb = free_mb, real_free
        mem_available_mb, cgroup_headroom_mb = (lambda: 2048 + 3000), (lambda: None)
        try:
            live[0] = peak[0] = 0
            pmap(shared, range(1, 9), rss_mb=1000, per_slot=2)
            peak_small = peak[0]
            mem_available_mb = lambda: 2048 + 5000
            live[0] = peak[0] = 0
            pmap(shared, range(1, 9), rss_mb=1000, per_slot=2)
            peak_big = peak[0]
            mem_available_mb = lambda: 2048 + 900
            live[0] = peak[0] = 0
            pmap(shared, range(1, 5), rss_mb=1000)
            peak_short = peak[0]
            os.environ.pop("OMNG_TEST_SLOTS", None)
            mem_available_mb = lambda: 2048 + 3000
            ram1, ram2 = pool_size(1000), pool_size(2000)
            # the tightest cgroup's room, when below the host's MemAvailable, is the free memory and is named
            mem_available_mb, cgroup_headroom_mb = (lambda: 2048 + 100000), (lambda: (2048 + 2000, "x.scope"))
            cg_n, cg_why = pool_info(1000)
        finally:
            mem_available_mb, cgroup_headroom_mb, free_mb = real_mem, real_cg, open_gate
        # STEP ASIDE: a case the memory holds back (2000 MB wanted, 1000 free, another process holding a slot) must not hold a
        # small case behind it — the small one gets its slot while the big one still waits
        os.environ["OMNG_TEST_SLOTS"] = "3"
        free_mb = lambda: (1000, "1000 MB (the selftest)")
        hold = subprocess.Popen([sys.executable, "-c", "import fcntl,time\nf=open('%s/2','a')\nfcntl.flock(f,fcntl.LOCK_EX)\n"
                                 "print('held',flush=True)\ntime.sleep(1.5)" % d], stdout=subprocess.PIPE, text=True)
        hold.stdout.readline()
        got = {}

        def take(name, need, delay):
            time.sleep(delay)
            t0_ = time.time()
            with Slot(3, d, need):
                got[name] = time.time() - t0_
                time.sleep(0.05)
        ths = [threading.Thread(target=take, args=("big", 2000, 0.0)), threading.Thread(target=take, args=("small", 100, 0.15))]
        [t_.start() for t_ in ths]
        [t_.join(10) for t_ in ths]
        hold.wait()
        free_mb = open_gate
        checks.append(("a case the memory holds back steps aside: a small case behind it waited %.2f s (< 0.8 s), the big one "
                       "%.2f s (it runs once alone)" % (got.get("small", 99), got.get("big", 99)),
                       got.get("small", 99) < 0.8 and got.get("big", 0) >= 1.0))
        # THE ONE POOL (part BL3c): OMNG_TEST_SLOTS=2 caps this caller's cases, it is not a pool of files 0-1 — with 0 and 1 held by
        # another process its cases take other slots at once (until BL3c they waited for 0 and 1, holding the turnstile); and a
        # waiter of an OLD copy (which queues on the file `turnstile`) blocks no new pmap
        os.environ["OMNG_TEST_SLOTS"] = "2"
        hold4 = subprocess.Popen([sys.executable, "-c", "import fcntl,time\nfs=[open('%s/%%d'%%i,'a') for i in range(2)]\n"
                                  "[fcntl.flock(f,fcntl.LOCK_EX) for f in fs]\nprint('held',flush=True)\ntime.sleep(1.2)" % d],
                                 stdout=subprocess.PIPE, text=True)
        hold4.stdout.readline()
        live[0] = peak[0] = 0
        t0 = time.time()
        pmap(shared, range(1, 5))
        capped = time.time() - t0
        hold4.wait()
        checks.append(("OMNG_TEST_SLOTS=2 is a cap, not a pool: slots 0-1 held elsewhere, its 4 cases ran %d at once in %.2f s (< 0.9 s)"
                       % (peak[0], capped), capped < 0.9 and peak[0] == 2))
        old_ts = subprocess.Popen([sys.executable, "-c", "import fcntl,time\nt=open('%s/turnstile','a')\nfcntl.flock(t,fcntl.LOCK_EX)\n"
                                   "print('held',flush=True)\ntime.sleep(1.2)" % d], stdout=subprocess.PIPE, text=True)
        old_ts.stdout.readline()
        t0 = time.time()
        pmap(lambda x: x, range(4))
        past_old = time.time() - t0
        old_ts.wait()
        checks.append(("an old copy's turnstile holder blocks no new pmap (%.2f s < 0.9 s)" % past_old, past_old < 0.9))
        # A PASSING RUN SAYS WHAT ITS ROWS WAITED FOR: $SUITE_SLOT_WAITS gets one line per parallel pmap (slot wait, memory wait,
        # cases, label) — here cases that waited for a pool another process holds
        acct = os.path.join(d, "waits.txt")
        hold5 = subprocess.Popen([sys.executable, "-c", "import fcntl,time\nfs=[open('%%s/%%d'%%(%r,i),'a') for i in range(%d)]\n"
                                  "[fcntl.flock(f,fcntl.LOCK_EX) for f in fs]\nprint('held',flush=True)\ntime.sleep(0.6)" % (d, MS)],
                                 stdout=subprocess.PIPE, text=True)
        hold5.stdout.readline()
        os.environ["SUITE_SLOT_WAITS"] = acct
        try:
            pmap(lambda x: x, range(2), label="acct row")
        finally:
            os.environ.pop("SUITE_SLOT_WAITS", None)
        hold5.wait()
        line = open(acct).read().split() if os.path.exists(acct) else []
        checks.append(("$SUITE_SLOT_WAITS gets the pmap's waits (%s)" % line, len(line) == 4 and float(line[0]) >= 0.8
                       and line[2] == "2" and line[3] == "acct_row"))
        # A CGROUP'S ROOM counts only the grants made inside it: another process's 900-MB grant (cgroup /other, its slot held) does
        # not hold a 500-MB case back when 1000 MB of /a/b's room is free; counted against the host's memory it does
        def scoped(scope):
            hold2 = subprocess.Popen([sys.executable, "-c", "import fcntl,time\nf=open('%s/1','a')\nfcntl.flock(f,fcntl.LOCK_EX)\n"
                                      "print('held',flush=True)\ntime.sleep(1.0)" % d], stdout=subprocess.PIPE, text=True)
            hold2.stdout.readline()
            with open(os.path.join(d, "grants"), "w") as w:
                w.write("%.3f 900 1 /other\n" % time.time())
            global free_mb
            free_mb = lambda: (1000, "1000 MB (the selftest)", scope)
            t0_ = time.time()
            with Slot(3, d, 500):
                waited_ = time.time() - t0_
            hold2.wait()
            free_mb = open_gate
            return waited_
        w_cg, w_host = scoped("/a/b"), scoped(None)
        checks.append(("a cgroup's room counts only its own grants (waited %.2f s), the host's every grant (waited %.2f s)" % (w_cg, w_host),
                       w_cg < 0.3 and w_host >= 0.6))
        checks.append(("the memory gate: 3000 MB free admits one 2 x 1000-MB case at a time (seen %d items), 5000 MB two (seen %d), "
                       "900 MB still one alone (seen %d)" % (peak_small, peak_big, peak_short), peak_small == 2 and peak_big == 4 and peak_short == 1))
        checks.append(("pool_info counts the same memory: %d case(s) of 1000 MB, %d of 2000" % (ram1, ram2), ram1 == 3 and ram2 == 1))
        checks.append(("a cgroup limit below MemAvailable is the free memory (%d: %s)" % (cg_n, cg_why),
                       cg_n == 3 and "the cgroup x.scope's room 4048 MB - 512 MB" in cg_why))
        room = cgroup_headroom_mb()
        checks.append(("this process's own cgroup room is read (%s)" % (room,), os.path.isdir("/sys/fs/cgroup") is False or room is None
                       or room[0] > 0))
        os.environ["OMNG_TEST_SLOTS"] = "2"
        err = None
        try:
            pmap(lambda x: 1 // (x - 4), range(6), per_slot=3)
        except ZeroDivisionError as e:
            err = e
        checks.append(("per_slot: an exception in an item is re-raised", err is not None))
        # VISIBLE (TASKS #834 part BL3b): a pmap says on stderr, once, the pool it got and the bound that set it; one the RAM made
        # serial says so; one whose cases waited long for slots says how long — each in a child process, its stderr read
        def child(body, env):
            e = {k_: v_ for k_, v_ in os.environ.items() if k_ not in ("OMNG_TEST_SLOTS", "OMNG_TEST_NESTED")}
            e.update(env, OMNG_TEST_SLOTDIR=d)
            src = "import sys,time\nsys.path.insert(0,%r)\nimport test_slots as T\n" % HERE + body
            return subprocess.run([sys.executable, "-c", src], env=e, capture_output=True, text=True, timeout=60).stderr
        e1 = child("T.cgroup_headroom_mb = lambda: None\nT.mem_available_mb = lambda: 2048 + 900\nT.LONG_WAIT_S = 0.2\n"
                   "T.pmap(lambda x: time.sleep(0.3), range(3), rss_mb=1000, label='ramrow')\n", {"OMNG_TEST_SLOTS": "3"})
        checks.append(("a pmap the memory held back says so, with the figures (%r)" % e1.strip()[-200:],
                       "(this pmap runs at most 3 at once: OMNG_TEST_SLOTS=3), 1 item(s) per slot — set by CPUs:" in e1 and
                       "each case admitted while 1000 MB is free (now: MemAvailable 2948 MB - 2048 MB)" in e1
                       and "with a slot free and the memory not: 1000 MB per case" in e1))
        e2 = child("T.cgroup_headroom_mb = lambda: None\nT.mem_available_mb = lambda: 2048 + 100000\nT.pmap(lambda x: x, range(4), rss_mb=10, label='cpurow', per_slot=2)\n", {})
        checks.append(("a pool the CPUs set says so (%r)" % e2.strip()[:160], "cpurow: pool of " in e2 and "2 item(s) per slot — set by CPUs: " in e2))
        e3 = child("T.LONG_WAIT_S = 0.3\nT.pmap(lambda x: time.sleep(0.05), range(4), label='waitrow')\n", {"OMNG_TEST_SLOTS": "2"})
        holder = subprocess.Popen([sys.executable, "-c", "import fcntl,time\nfs=[open('%%s/%%d'%%(%r,i),'a') for i in range(%d)]\n"
                                   "[fcntl.flock(f,fcntl.LOCK_EX) for f in fs]\nprint('held',flush=True)\ntime.sleep(0.6)" % (d, MS)],
                                  stdout=subprocess.PIPE, text=True)
        holder.stdout.readline()
        e4 = child("T.LONG_WAIT_S = 0.3\nT.pmap(lambda x: time.sleep(0.05), range(4), label='waitrow')\n", {"OMNG_TEST_SLOTS": "2"})
        holder.wait()
        checks.append(("no wait line when the slots were free (%r), one when another process held them (%r)" % (e3.strip()[-90:], e4.strip()[-120:]),
                       "waited" not in e3 and "waitrow: its 4 case(s) waited" in e4 and "for a slot" in e4))
        # a ledger that cannot be written (here: a directory where the file goes) admits the cases unrecorded, says so once, and
        # fails nothing (2026-11-29: a full /tmp quota failed two whole luci rows through it)
        bad = os.path.join(d, "badledger")
        os.makedirs(os.path.join(bad, "grants"))
        e6 = subprocess.run([sys.executable, "-c", "import sys\nsys.path.insert(0,%r)\nimport test_slots as T\n"
                             "print(T.pmap(lambda x: x * 2, range(4)))" % HERE], capture_output=True, text=True, timeout=60,
                            env=dict({k_: v_ for k_, v_ in os.environ.items() if k_ != "OMNG_TEST_NESTED"},
                                     OMNG_TEST_SLOTS="2", OMNG_TEST_SLOTDIR=bad))
        checks.append(("an unwritable memory ledger fails no case and says so once (rc %d, %r, %d line(s))" % (
                       e6.returncode, e6.stdout.strip(), e6.stderr.count("memory ledger")),
                       e6.returncode == 0 and e6.stdout.strip() == "[0, 2, 4, 6]" and e6.stderr.count("memory ledger") == 1))
        e5 = child("T.pmap(lambda x: x, range(3))\n", {"OMNG_TEST_SLOTS": "1"})
        checks.append(("the serial reference (OMNG_TEST_SLOTS=1) prints nothing (%r)" % e5[:80], e5 == ""))
    for name, good in checks:
        print("  %s  %s" % ("PASS" if good else "FAIL", name))
        ok &= good
    print("test_slots: selftest %s (%d clauses)" % ("PASSED" if ok else "FAILED", len(checks)))
    return 0 if ok else 1


if __name__ == "__main__":
    import sys
    if sys.argv[1:2] == ["--nested-check"]:     # --nested-check SLOTS [MODULE_DIR]: TASKS #680's user on any copy of this file
        ok_, why = nested_check(int(sys.argv[2]), *(sys.argv[3:4] or [HERE]))
        print("nested-check slots=%s: %s (%s)" % (sys.argv[2], "FINISHED" if ok_ else "FAILED", why))
        sys.exit(0 if ok_ else 1)
    sys.exit(selftest() if sys.argv[1:] == ["--selftest"] else (print(pool_size()) or 0))
