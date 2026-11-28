#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""events_sbx.py — omci_ngd's driver-event subscription (task #452 step 2d, W486) against a FAKE DRIVER, under qemu.

    events_sbx.py --root <empty sandbox dir> --bin <omci_ngd.sbx> [--scen all|a,b] [--keep-status <dir>]

The NGD_SANDBOX build opens "./dev/onu0" and "./dev/optic0" as SOCK_SEQPACKET sockets (ngd_drv.c documents the
protocol); this script serves them like the drivers: ENAB / MASK / PSTA / READ answered as the ioctls are, SUSP (the
guardian's mask 0) without a reply, and a MODEL of the kernel's per-handle FIFO (capacity from the size ladder, the
overflow flag, one "FIFO[device] overflow" LINE per lost clone as the 7.5.1 driver prints it, mask 0 = FIFO deleted, the
mask gate) fed with elements built exactly as the drivers build them (big-endian {u32 id, u32 len} + payload, the
payload sizes of every oracle event_add site). The stall scenarios SIGSTOP the daemon and count those lines. Each scenario gets a FRESH tree <root>/<name>/ and its own daemon (cwd and $OMCI_NGD_ROOT = the tree).
Every assertion is named "events.*"; test/mutate.py keys on them. rc 0 all pass · 1 a failure · 2 broken probe.
--keep-status: ev_basic's events.json + its canaries go to <dir>/ngd_events/ (make test-status-json validates them).

LIMITS: qemu-user runs the MIPS code on the host kernel: this proves the daemon's logic, framing and bounds, not the
real ioctls (the bench procedure in IMPL_STATUS_HUB.md §9.8 is that part). The memory scan reads the qemu process's
whole address space; qemu hands the guest's recv buffer to the host kernel directly, so a hit means the DAEMON kept
the bytes. ⛔ Every delete is a regular file resolved under the scenario tree.
"""
import argparse, json, os, re, signal, socket, stat, struct, subprocess, sys, threading, time

HERE = os.path.dirname(os.path.abspath(__file__))
for _d in (os.path.join(HERE, "..", "..", "common"), os.path.join(os.getcwd(), "src", "common")):
    if os.path.isfile(os.path.join(_d, "status_check.py")):
        sys.path.insert(0, _d)
        break
import status_check  # noqa: E402
import sbx_reap  # noqa: E402  (TASKS #528)
sys.path.insert(0, HERE)
import sbx_ubus as U  # noqa: E402  (TASKS #632 N2.7: what omcid tells the daemon — its ubus object and events)

EVENTS, NGDJ = "var/run/omci-ng/events.json", "var/run/omci-ng/ngd.json"
ONU_MASK = 0x0037E1EE
PW = b"PWCANARY42"                           # a planted PLOAM password (10 bytes)
KEY = (b"KEYCNRY1", b"\xde\xad\xbe\xef\x13\x57\x9b\xdf")   # two Encryption_Key fragments
SN = b"HWTC" + bytes([0x6F, 0x97, 0x62, 0x9B])
NEIGHBOUR = b"NBRX" + bytes([0x11, 0x22, 0x33, 0x44])     # another ONU on the same PON (a broadcast message names it)
NEIGHBOUR2 = b"QYVW" + bytes([0x55, 0x66, 0x77, 0x88])    # a second one (TASKS #786: named B after NEIGHBOUR's A)
GPON = "config gpon 'onu'\n\toption iopmask '0'\n"
STUB = "#!/bin/sh\nexit 0\n"
FAILS, PASSES = [], []
BROKEN = []                                   # W837: rows the HOST starved (tools/host_starve.py): not passed, not failed


def _host_starve():
    """tools/host_starve.py, found next to this tree or under the cwd (test/mutate.py runs a copy of src/omci_ngd)"""
    for d in (os.path.join(HERE, "..", "..", "..", "tools"), os.path.join(os.getcwd(), "tools")):
        if os.path.isfile(os.path.join(d, "host_starve.py")):
            sys.path.insert(0, os.path.realpath(d))
            import host_starve
            return host_starve
    raise SystemExit("BROKEN PROBE: tools/host_starve.py not found")


HS = _host_starve()


def check(name, cond, detail=""):
    (PASSES if cond else FAILS).append(name)
    print("%s %s%s" % ("ok  " if cond else "FAIL", name, (" -- " + str(detail)[:600]) if (detail and not cond) else ""))
    return cond


def check_timed(name, raw_ok, corrected_ok, detail="", starve=""):
    """W837: a TIMING row. raw_ok = the bound held on the wall clock; corrected_ok = it held once each sample's run-queue wait
    (the host's starvation, host_starve.py) is subtracted. PASS / BROKEN PROBE (host starved) / FAIL — the bound itself is
    never widened, and a defect (time the daemon RUNS or is BLOCKED) is not run-queue wait, so it FAILS at any load."""
    v = HS.verdict(raw_ok, corrected_ok)
    if v == "BROKEN":
        BROKEN.append(name)
        txt = "host starved: %s; raw: %s" % (starve, detail)
        print("BRKN %s -- BROKEN PROBE (%s)" % (name, txt[:900]))
        HS.note_starved(name, txt[:900])
        return None
    return check(name, v == "PASS", "%s; %s" % (detail, starve) if starve else detail)


def wait_for(fn, timeout=6.0, step=0.05):
    end = time.time() + timeout
    while time.time() < end:
        v = fn()
        if v:
            return v
        time.sleep(step)
    return fn()


# ------------------------------------------------------------------------------------------------ elements
def el(eid, payload=b"", hdr_len=None):
    return struct.pack(">II", eid, len(payload) if hdr_len is None else hdr_len) + payload


def w(*vals):
    return b"".join(struct.pack(">I", v) for v in vals)


def ploam(direction, onu, mid, content=b""):
    c = (content + bytes(10))[:10]
    return el(1 if direction == "ds" else 2, bytes([onu, mid]) + c)


def driver_mono(driver_ms, read_ms):
    """TASKS #538 c, independently of ngd_ev_driver_mono(): the driver's PLOAM-state clock is jiffies x (1000/HZ) mod 2^32 and
    Linux starts jiffies at -300 s, so the stamp is read_ms minus its 32-bit distance back; None when that is not plausible"""
    back = (read_ms - (driver_ms + 300000)) % (1 << 32)
    if back > (1 << 32) - 1 - 1000:
        return read_ms
    if back > read_ms or back >= 1 << 31:
        return None
    return read_ms - back


def leak_forms(b):
    return [b, b.hex().encode(), b.hex().upper().encode(), " ".join("%02x" % x for x in b).encode(),
            ",".join(str(x) for x in b).encode()]


# ------------------------------------------------------------------------------------------------ the fake driver
def ladder(mask):
    """onu_event_enable_set's FIFO size for a mask (oracle @0x210e4-0x21114)"""
    if not mask:
        return 0
    if mask & 0x1000:
        return 0x4000
    if mask & 0x10:
        return 0x2000
    if mask & 0x8000:
        return 0x1000
    return 0x80 if mask & (1 << 19) else 0x200


def cost(element):
    """bytes one element takes in an IFX var FIFO: a header and a trailer word + the element rounded up to words"""
    return 8 + (len(element) + 3) // 4 * 4


class FakeDev(threading.Thread):
    """one device node: a listening SOCK_SEQPACKET socket at <tree>/dev/<name>, serving one handle at a time, with the
    kernel's per-handle FIFO modelled: capacity from the size ladder (ONU) or 512 B (optic); a clone that does not fit
    is lost, sets the overflow flag and — ONU only — counts one LINE (the 7.5.1 driver prints "FIFO[device] overflow"
    per lost clone, oracle @0x1fb74-0x1fbc8); a clone that fits clears the flag; mask 0 (ENAB 0 / SUSP) deletes the
    FIFO and stops the clones; elements the mask does not select are not cloned (counted in `masked`)"""

    def __init__(self, tree, name, enable_rc=0, mask_reply=None, pstate=(1, 0, 5), capacity=None):
        super().__init__(daemon=True)
        self.name, self.enable_rc, self.mask_reply, self.pstate = name, enable_rc, mask_reply, pstate
        self.optic, self.cap_override, self.read_rc = name.startswith("optic"), capacity, 0
        self.path = "dev/" + name                         # relative: AF_UNIX paths are <= 107 bytes
        os.chdir(tree)
        self.srv = socket.socket(socket.AF_UNIX, socket.SOCK_SEQPACKET)
        self.srv.bind(self.path)
        self.srv.listen(4)
        self.conn, self.lock = None, threading.RLock()
        self.enabled, self.connects, self.closed_by_daemon, self.stop_flag = [], 0, 0, False
        self.mask, self.queue, self.used, self.flag, self.wake_pending = 0, [], 0, False, False
        self.lines = self.lost = self.masked = self.delivered = self.susp = 0
        self.read_times = []
        self.tid, self.hook = None, None            # W837: the serving thread's native id; hook(kind) at READ / SUSP / ENAB
        self.cli_reply, self.cli_log = b"errorcode=0", []      # the live sampler's `cli` source (TASKS #498, live_sbx.py)
        # W629: typed getters on the EVENT handle (omci_ngd's optic seed): req -> (error, reply bytes); a req not in the
        # table answers rc -25 (ENOTTY), like an ioctl the driver does not know
        self.typed, self.typed_log = {}, []
        self.start()

    def capacity(self):
        if self.cap_override is not None:
            return self.cap_override if self.mask else 0
        return (512 if self.mask == 1 else 0) if self.optic else ladder(self.mask)

    def _reset_fifo(self, mask):
        self.mask, self.queue, self.used, self.flag, self.wake_pending = mask, [], 0, False, False

    def _tx(self, c, data):
        try:
            c.send(data)
        except OSError:
            pass

    def run(self):
        self.tid = threading.get_native_id()
        while not self.stop_flag:
            try:
                c, _ = self.srv.accept()
            except OSError:
                return
            with self.lock:
                self.conn = c
                self.connects += 1
                self._reset_fifo(0)
            while True:
                try:
                    req = c.recv(512)
                except OSError:
                    break
                if not req:
                    self.closed_by_daemon += 1
                    break
                tag, arg = req[:4], struct.unpack(">I", req[4:8])[0] if len(req) >= 8 else 0
                with self.lock:
                    if tag == b"ENAB":                    # the driver re-creates the FIFO on every enable
                        self.enabled.append(arg)
                        if self.hook:
                            self.hook("ENAB")
                        self._reset_fifo(arg if self.enable_rc == 0 else 0)
                        self._tx(c, struct.pack(">4si", b"RPLY", self.enable_rc))
                    elif tag == b"SUSP":                  # the guardian: mask 0, no reply
                        self.susp += 1
                        if self.hook:
                            self.hook("SUSP")
                        self._reset_fifo(0)
                    elif tag == b"MASK":
                        self._tx(c, struct.pack(">4siI", b"RPLY", 0, self.mask_reply if self.mask_reply is not None
                                                else self.mask))
                    elif tag == b"CLIQ":                  # a CLI command (u32 dev + text): the canned reply
                        self.cli_log.append(req[8:].split(b"\0")[0].decode("latin1"))
                        self._tx(c, struct.pack(">4si", b"RPLY", 0) + self.cli_reply)
                    elif tag == b"IOCT":                  # "IOCT" u32 req u32 len -> "RPLY" s32 rc s32 error <len bytes>
                        rq, ln = struct.unpack(">II", req[4:12])
                        self.typed_log.append(rq)
                        if rq in self.typed:
                            er, data = self.typed[rq]
                            self._tx(c, struct.pack(">4sii", b"RPLY", 0, er) + data[:ln].ljust(ln, b"\0"))
                        else:
                            self._tx(c, struct.pack(">4sii", b"RPLY", -25, -1))
                    elif tag == b"PSTA":
                        self._tx(c, struct.pack(">4si3I", b"RPLY", 0, *self.pstate))
                    elif tag == b"READ":
                        self.read_times.append(time.time())
                        if self.hook:
                            self.hook("READ")
                        self.wake_pending = False
                        if self.read_rc:
                            self._tx(c, struct.pack(">4sii", b"RPLY", self.read_rc, -1))
                        elif not self.queue:
                            self._tx(c, struct.pack(">4sii", b"RPLY", 0, -1))
                        else:
                            e, forced = self.queue.pop(0)
                            self.used -= cost(e)
                            flag = forced if forced is not None else int(self.flag)
                            self._tx(c, struct.pack(">4sii", b"RPLY", 0, flag) + e)
                            if self.queue:
                                self._tx(c, b"WAKE\0\0\0\0")
                                self.wake_pending = True
            with self.lock:
                if self.conn is c:
                    self.conn = None
            c.close()

    def send(self, element, err=None, raw=False):
        """the driver's worker cloning one element into this handle. err forces the flag the READ reports for it;
        raw bypasses the mask (an id the real mask would not select)"""
        with self.lock:
            c = self.conn
            if c is None:
                return False
            eid = struct.unpack(">I", element[:4])[0] if len(element) >= 4 else 0
            wanted = self.mask == 1 if self.optic else (eid < 32 and self.mask & (1 << eid))
            if not raw and not wanted:
                self.masked += 1
                return False
            if not self.mask:
                self.masked += 1
                return False
            if self.used + cost(element) > self.capacity():
                self.lost += 1
                self.flag = True
                if not self.optic:
                    self.lines += 1
                return False
            self.queue.append((element, err))
            self.used += cost(element)
            self.flag = False
            self.delivered += 1
            if not self.wake_pending:
                self._tx(c, b"WAKE\0\0\0\0")
                self.wake_pending = True
            return True

    def drops(self, since=0.0):
        """drains: READ requests of one drain are back-to-back round trips (< 10 ms apart, measured under qemu), two
        drains are at least one servo tick apart (25 ms in ev_throttle): a gap > 10 ms starts a new drain"""
        with self.lock:
            ts = [x for x in self.read_times if x >= since]
        n, last = 0, None
        for x in ts:
            if last is None or x - last > 0.010:
                n += 1
            last = x
        return n

    def read_gaps(self, since=0.0):
        with self.lock:
            ts = [x for x in self.read_times if x >= since]
        return [b - a for a, b in zip(ts, ts[1:])]

    def drop(self):
        """the device goes away (the daemon's next request sees EOF)"""
        with self.lock:
            c, self.conn = self.conn, None
        if c:
            try:                                 # the serving thread may have closed it meanwhile (the daemon's EOF): r626
                c.shutdown(socket.SHUT_RDWR)     # saw "Bad file descriptor" here end a whole live_sbx run
                c.close()
            except OSError:
                pass

    def close(self):
        self.stop_flag = True
        self.drop()
        self.srv.close()


# ------------------------------------------------------------------------------------------------ the sandbox tree
def guard_bin(binary):
    """W892 (TASKS #657 C4): the stall guardian the sandbox daemon execs at <tree>/usr/sbin/omng — the static sandbox build of
    ngd_guard.c (build/mips/ngd_guard.sbx, or test/mutate.py's per-mutant copy), beside the daemon binary; $NGD_GUARD overrides"""
    g = os.environ.get("NGD_GUARD") or os.path.join(os.path.dirname(os.path.abspath(binary)), "ngd_guard.sbx")
    if not os.access(g, os.X_OK):
        print("BROKEN PROBE: no guardian program %s (make build/mips/ngd_guard.sbx)" % g)
        sys.exit(2)
    return g


class Tree:
    def __init__(self, top, name, binary):
        self.d = os.path.join(top, name)
        assert self.d.startswith(top + "/") and ".." not in name
        for sub in ("etc/config", "tmp", "usr/sbin", "usr/libexec/omci-ng", "dev", "bin", "var/run/ubus"):
            os.makedirs(os.path.join(self.d, sub))
        os.symlink(guard_bin(binary), os.path.join(self.d, "usr/sbin/omng"))   # W892: the guardian (omng ngd_guard)
        open(os.path.join(self.d, "etc/config/gpon"), "w").write(GPON)
        self.ub = U.Ubusd(self.d, os.path.join(top, name + ".ubusd.log"))   # TASKS #632 N2.7: started by omcid() only
        self.om = None
        stub = os.path.join(self.d, "bin/ubus")   # TASKS #632 N2.2: a recipe run is `ubus call omcid recipe.run`
        open(stub, "w").write(STUB)
        os.chmod(stub, 0o755)
        self.bin, self.proc, self.devs = binary, None, {}
        self.log = os.path.join(top, name + ".daemon.log")

    def p(self, rel):
        return os.path.join(self.d, rel)

    def dev(self, name, **kw):
        self.devs[name] = FakeDev(self.d, name, **kw)
        return self.devs[name]

    def start(self):
        env = {"OMCI_NGD_ROOT": self.d, "PATH": os.environ.get("PATH", "/usr/bin:/bin"),
               "QEMU_CPU": os.environ.get("QEMU_CPU", "34Kf")}       # -mdsp code: qemu needs a 34K model
        self.logf = open(self.log, "ab")
        # TASKS #528: the daemon dies with this harness, however it ends (sbx_reap.py)
        self.proc = sbx_reap.popen([self.bin], env=env, cwd=self.d, stdin=subprocess.DEVNULL, stdout=self.logf,
                                     stderr=self.logf)
        if not wait_for(lambda: os.path.exists(self.p(EVENTS)), 10):
            print("BROKEN PROBE: the daemon wrote no events.json; log:\n" + self.logtext()[-2000:])
            sys.exit(2)

    def stop_daemon(self):
        """the daemon stops; the fake devices stay listening for the next daemon's handles (a restart). Returns once every
        device's serving thread has read the daemon's EOF (bounded: 5 s): a device closed while its thread was still inside
        recv() saw the close as an error and never counted the EOF — r682 bless v7, on a loaded host (TASKS #777 R7)"""
        if self.proc:
            sbx_reap.stop(self.proc)                          # TASKS #528: reap the daemon AND its children (process group)
        wait_for(lambda: all(dv.conn is None for dv in self.devs.values()), 5.0)
        if self.om:
            self.om.close()
            self.om = None
        self.ub.stop()
        return self.proc.returncode

    def stop(self):
        """the sandbox ends: the daemon stops (stop_daemon: every device's EOF read first), then the fake devices close"""
        rc = self.stop_daemon()
        for dv in self.devs.values():
            dv.close()
        return rc

    def omcid(self, pid):
        """TASKS #632 N2.7: a new omcid (its omcid.json and its ubus object, on a ubusd started here the first time); returns once
        the daemon follows it (ngd.json ubus.subscribed)"""
        if self.ub.proc is None:
            self.ub.start()
        if self.om:
            self.om.close()
        self.om = U.FakeOmcid(self.d, pid)
        end = time.time() + 12                    # (no signal: SIGUSR1 / SIGUSR2 would also write events.json — ev_lazy measures that)
        while time.time() < end:
            time.sleep(0.3)
            try:
                if json.loads(open(self.p(NGDJ)).read()).get("omci_ngd", {}).get("ubus", {}).get("subscribed") is True:
                    return self.om
            except (OSError, ValueError):
                pass
        print("BROKEN PROBE: the daemon did not subscribe to omcid in 12 s; log:\n" + self.logtext()[-1500:])
        sys.exit(2)

    def ev(self, pair):
        self.om.ev(*pair)

    def logtext(self):
        try:
            return open(self.log, errors="replace").read()
        except FileNotFoundError:
            return ""

    def raw(self, rel=EVENTS):
        try:
            return open(self.p(rel), "rb").read()
        except FileNotFoundError:
            return None

    def doc(self):
        b = self.raw()
        try:
            return json.loads(b) if b else None
        except ValueError:
            return {"_invalid": b[:200]}

    def sec(self):
        return (self.doc() or {}).get("ngd_events", {})

    def key(self):
        try:
            s = os.stat(self.p(EVENTS))
            return (s.st_ino, s.st_mtime_ns)
        except FileNotFoundError:
            return None

    def dump(self, cond=None, timeout=6.0):
        """SIGUSR1 (write now) until the document satisfies cond, or timeout"""
        end = time.time() + timeout
        while True:
            k = self.key()
            self.proc.send_signal(signal.SIGUSR1)
            wait_for(lambda: self.key() != k, 2.0, 0.02)
            s = self.sec()
            try:
                ok = cond is None or cond(s)
            except (KeyError, IndexError, TypeError):
                ok = False
            if ok or time.time() > end:
                return s
            time.sleep(0.3)

    def ctxt(self):
        for line in open("/proc/%d/status" % self.proc.pid):
            if line.startswith("voluntary_ctxt_switches:"):
                return int(line.split()[1])
        return -1

    def memory_has(self, needles, pid=None):
        """search a process's whole readable memory (the daemon is our child, the guardian its child: both readable)"""
        hits = set()
        pid = pid or self.proc.pid
        try:
            maps = open("/proc/%d/maps" % pid).read().splitlines()
            mem = open("/proc/%d/mem" % pid, "rb", 0)
        except OSError as e:
            return None, str(e)
        scanned = 0
        for line in maps:
            f = line.split()
            if "r" not in f[1] or (len(f) > 5 and f[5] in ("[vvar]", "[vsyscall]")):
                continue
            a, b = (int(x, 16) for x in f[0].split("-"))
            try:
                mem.seek(a)
                chunk = mem.read(b - a)
            except (OSError, ValueError, OverflowError):
                continue
            scanned += len(chunk)
            for n in needles:
                if n in chunk:
                    hits.add(n)
        mem.close()
        return hits, scanned

    def files_with(self, needles):
        hits = []
        for dp, dn, fn in os.walk(self.d):
            for f in fn:
                path = os.path.join(dp, f)
                st = os.lstat(path)
                if not stat.S_ISREG(st.st_mode):
                    continue
                b = open(path, "rb").read()
                hits += ["%s:%r" % (os.path.relpath(path, self.d), n) for n in needles if n in b]
        lb = self.logtext().encode(errors="replace")
        hits += ["daemon log:%r" % n for n in needles if n in lb]
        return hits


# ------------------------------------------------------------------------------------------------ scenarios
DS_IDS = list(range(1, 0x18))
US_IDS = list(range(1, 10))


def scen_basic(top, binary, keep):
    t = Tree(top, "ev_basic", binary)
    onu, opt = t.dev("onu0", pstate=(1, 0, 5)), t.dev("optic0")
    t.start()
    s = t.dump(lambda s: s.get("onu", {}).get("subscribed") and s.get("optic", {}).get("subscribed"))
    check("events.subscribed_both", s.get("onu", {}).get("subscribed") is True and s.get("optic", {}).get("subscribed") is True,
          json.dumps(s)[:300])
    check("events.enable_mask", onu.enabled == [ONU_MASK] and opt.enabled == [1], (onu.enabled, opt.enabled))
    errs = status_check.validate_text(t.raw().decode("latin1"), "ngd_events", ["NOCANARYYET"])
    check("events.json_at_start", not errs and s["onu"]["mask"] == ONU_MASK and s["onu"]["fifo_bytes"] == 4096 and
          s["optic"]["fifo_bytes"] == 512 and s["onu"]["error"] is None, "; ".join(errs[:3]) or json.dumps(s["onu"]))
    # W1038 (R4 #4): events.json (the PLOAM ring's `credential`: PLOAM password, Encryption_Key — class secret) and live_inv.json
    # (`cmdline_credentials`) are root-only; ngd.json and live_now.json carry no secret field and stay 0644
    def mode(rel):
        try:
            return os.stat(t.p(rel)).st_mode & 0o777
        except OSError:
            return None
    end = time.time() + 10
    while mode("var/run/omci-ng/live_inv.json") is None and time.time() < end:
        time.sleep(0.1)
    md = {r: mode("var/run/omci-ng/" + r) for r in ("events.json", "live_inv.json", "ngd.json", "live_now.json")}
    check("events.secret_docs_root_only", md == {"events.json": 0o600, "live_inv.json": 0o600, "ngd.json": 0o644,
                                                 "live_now.json": 0o644}, {k: oct(v) if v is not None else None for k, v in md.items()})
    tl0 = (s.get("timeline") or [{}])[0]
    check("events.timeline_initial", s.get("timeline") == [{"mono_ms": tl0.get("mono_ms"), "state": 1, "previous": 0,
                                                          "elapsed_ms": 5, "source": "initial", "driver_ms": 5,
                                                          "driver_mono_ms": driver_mono(5, tl0.get("mono_ms", 0))}],
          s.get("timeline"))
    # every event type the daemon subscribes to, as the drivers write them; our own Serial_Number_ONU first (the
    # reference for the downstream serials), then a Disable_Serial_Number for a NEIGHBOUR's serial
    onu.send(ploam("us", 0xFF, 1, SN + b"\x12\x34"))
    for mid in DS_IDS:
        content = {0x03: bytes([3]) + SN, 0x06: bytes([0xFF]) + NEIGHBOUR, 0x0A: b"\x04\x01\x01",
                   0x15: b"\x21PONID\x01\x00\x01\x2c"}.get(mid, b"")
        onu.send(ploam("ds", 0xFF if mid in (1, 2, 3, 6, 21) else 3, mid, content))
        onu.send(ploam("us", 3, 9, bytes([mid]) + bytes(9)))            # an Acknowledge between: no coalescing
    onu.send(ploam("us", 0xFF, 1, SN + b"\x12\x34"))
    for _ in range(3):
        onu.send(ploam("us", 3, 2, PW))
    onu.send(ploam("us", 3, 5, b"\x01\x00" + KEY[0]))
    onu.send(ploam("us", 3, 5, b"\x01\x01" + KEY[1]))
    for mid in (3, 4, 6, 7, 8, 9):
        onu.send(ploam("us", 3, mid, bytes([mid]) * 10))
    for st in (2, 3, 4, 5):
        onu.send(el(3, w(st, st - 1, 100 * st)))
    onu.send(el(18, w(1, 1)))
    onu.send(el(18, w(1, 0)))
    onu.send(el(5))
    onu.send(el(6, b"\x00\x07"))
    onu.send(el(7, b"\x01"))
    onu.send(el(8, w(1, 0, 2, 0, 3, 1, 1, 3, 17, 35000, 1)))
    onu.send(el(13, w(0, 0, 1, 4, 2)))
    onu.send(el(14))
    onu.send(el(15))
    onu.send(el(16, b"\x00\x03"))
    onu.send(el(17, b"\x00\x09"))
    onu.send(el(20, w(2, 1)))
    onu.send(el(21, b"\x03"))
    opt.send(el(1, w(9)))
    opt.send(el(4, w(12, 1)))
    opt.send(el(4, w(5, 1)))
    opt.send(el(5, w(12345)))
    opt.send(el(8, w(1)))
    opt.send(el(7, w(0)))
    for _ in range(10):
        opt.send(el(3))
    s = t.dump(lambda s: s.get("optic", {}).get("servo_ticks") == 10 and len(s.get("alarms", [])) >= 6 and
               s.get("onu", {}).get("by_id", [0] * 22)[21] == 1, 8.0)
    check("events.sigusr1_immediate", s.get("onu", {}).get("by_id", [0] * 22)[21] == 1, json.dumps(s.get("onu"))[:300])
    pl = s.get("ploam", [])
    names = {(e["dir"], e["name"]) for e in pl}
    want_ds = {("ds", n) for n in ("Upstream_Overhead", "Serial_Number_Mask", "Assign_ONU-ID", "Ranging_Time",
                                   "Deactivate_ONU-ID", "Disable_Serial_Number", "Configure_VP/VC", "Encrypted_Port-ID",
                                   "Request_Password", "Assign_Alloc-ID", "No_Message", "POPUP", "Request_Key",
                                   "Configure_Port-ID", "Physical_Equipment_Error", "Change_Power_Level", "PST",
                                   "BER_Interval", "Key_Switching_Time", "Extended_Burst_Length", "PON-ID", "Swift_POPUP",
                                   "Ranging_Adjustment")}
    want_us = {("us", n) for n in ("Serial_Number_ONU", "Password", "Dying_Gasp", "Encryption_Key",
                                   "Physical_Equipment_Error", "PST", "REI", "Acknowledge")}
    # the ring holds the newest 48 of 60 entries: the first DS types fell off; check the ones still inside
    kept_ds = {("ds", e["name"]) for e in pl if e["dir"] == "ds"}
    check("events.ploam_logged", want_us <= names and kept_ds <= want_ds and len(kept_ds) >= 10 and len(pl) == 48 and
          s["lost"]["ploam"] > 0, sorted(names))
    # TASKS #521: the credentials are KEPT, marked secret, in the credential object only (class secret)
    red = [e for e in pl if e["name"] in ("Password", "Encryption_Key") and e["dir"] == "us"]
    cr = {e["name"]: e.get("credential") or {} for e in red}
    check("events.credentials_kept_marked", len(red) == 2 and all(e["secret"] and "redacted" not in e and
                                                                 e["onu_id"] is not None and e["ident"] is None and
                                                                 (e.get("credential") or {}).get("secret") is True for e in red) and
          cr.get("Password", {}).get("hex") == PW.hex() and cr.get("Password", {}).get("kind") == "password" and
          cr.get("Encryption_Key", {}).get("hex") == KEY[1].hex() and cr.get("Encryption_Key", {}).get("kind") == "key" and
          [e["count"] for e in red] == [2, 3] and all(not e["secret"] and e.get("credential") is None for e in pl if e not in red),
          red)
    snu = [e for e in pl if e["name"] == "Serial_Number_ONU"]
    check("events.serial_personal", snu and snu[0]["ident"] == "<UNIT-GPON-SERIAL>", snu)
    dsn = [e for e in pl if e["name"] == "Disable_Serial_Number"]
    txt = t.raw().decode("latin1")
    check("events.neighbour_serial_not_kept", dsn and dsn[0]["ident"] is None and
          re.search(r"target=other neighbour=[A-Z]+$", dsn[0]["info"]) and "NBRX" not in txt and "11223344" not in txt,
          (dsn, "NBRX" in txt))
    needles = [f for b in (PW, KEY[0], KEY[1]) for f in leak_forms(b)] + [PW[:6]]
    hits = [h for h in t.files_with(needles) if not h.startswith(EVENTS + ":")]
    clean = json.dumps(status_check.remove_secrets(json.loads(t.raw()), "ngd_events")).encode()
    inside = [n for n in needles if n in clean]
    check("events.no_credential_outside_the_credential_objects", not hits and not inside and
          any(n in t.raw() for n in needles), (hits, inside))
    # positive control: the tree path ($OMCI_NGD_ROOT, in the daemon's environment block) must be found, or the
    # scan is not reading the guest's memory and its "no hit" means nothing
    ctl = ("OMCI_NGD_ROOT=" + t.d).encode()
    mh, scanned = t.memory_has([PW, KEY[0], KEY[1], ctl])
    gpids = children(t.proc.pid)
    gh, gscanned = t.memory_has([PW, KEY[0], KEY[1], ctl], gpids[0]) if gpids else (None, 0)
    # the daemon KEEPS the password (its ring entry: TASKS #521) — which also proves the scan reads its memory; the
    # guardian (since W892 an exec'd program: none of the daemon's memory; its environment block is the control) holds none
    check("events.credential_in_daemon_memory_only", mh is not None and {ctl, PW} <= mh and scanned > 1 << 20 and
          gh == {ctl} and gscanned > 1 << 20, "daemon hits %r scanned %r; guardian %r hits %r scanned %r" %
          (mh, scanned, gpids, gh, gscanned))
    check("events.timeline", [(e["state"], e["previous"], e["elapsed_ms"], e["source"]) for e in s["timeline"]] ==
          [(5, 4, 500, "event"), (4, 3, 400, "event"), (3, 2, 300, "event"), (2, 1, 200, "event"), (1, 0, 5, "initial")] and
          s["ploam_state"]["current"] == 5 and s["ploam_state"]["previous"] == 4, s["timeline"])
    # the two devices are drained independently: compare each device's own order (newest first)
    al = [(e["source"], e["kind"], e["code"], e["name"], e["set"]) for e in s["alarms"]]
    check("events.alarms", [a for a in al if a[0] == "optic"] ==
          [("optic", "tx_disable_pin", 7, "tx_disable_pin", False), ("optic", "tx_fault", 8, "tx_fault", True),
           ("optic", "alarm", 5, "temperature_yellow", True), ("optic", "alarm", 12, "loss_of_signal", True)] and
          [a for a in al if a[0] == "onu"] == [("onu", "alarm", 1, "signal_fail", False), ("onu", "alarm", 1, "signal_fail", True)], al)
    lk = [(e["kind"], e["port"], e["index"], e["old"], e["new"], e["speed"], e["duplex"]) for e in s["link"]]
    check("events.link", lk == [("loop_detect", 3, None, None, None, None, None), ("lan_port_init", 2, None, None, 1, None, None),
                                ("bridge_port_tca", None, 9, None, None, None, None), ("bridge_tca", None, 3, None, None, None, None),
                                ("interval_end", None, None, None, None, None, None), ("link", 0, None, 0, 1, 4, 2),
                                ("gtc_status", None, None, None, 1, None, None), ("lan_tca", 1, None, None, None, None, None),
                                ("gpe_tca", None, 7, None, None, None, None), ("gtc_tca", None, None, None, None, None, None)], lk)
    g = s.get("gtc") or {}
    check("events.gtc", g.get("pee") is True and g.get("onu_id") == 3 and g.get("response_time") == 35000 and
          g.get("ds_fec") is True and g.get("us_fec") is False, g)
    o = s["optic"]
    check("events.optic", o["state"] == 9 and o["state_name"] == "run" and o["laser_age_s"] == 12345 and
          o["tx_fault"] is True and o["tx_disable_pin"] == 0 and o["servo_active"] is True and
          s["optic_states"][0]["name"] == "run" and o["by_id"][3] == 10, o)
    canaries = [PW.decode(), KEY[0].decode()]
    errs = status_check.validate_text(t.raw().decode("latin1"), "ngd_events", canaries)
    check("events.schema_valid", not errs, "; ".join(errs[:4]))
    stripped = status_check.strip_personal(json.loads(t.raw()), "ngd_events")
    txt = json.dumps(stripped)
    check("events.strip_personal", "<UNIT-GPON-SERIAL>" not in txt and "PONID" not in txt and "Serial_Number_ONU" in txt and
          "ident" not in txt and not any(n.decode("latin1") in txt for n in needles) and '"secret": true' in txt, txt[:300])
    kept = json.dumps(status_check.strip_personal(json.loads(t.raw()), "ngd_events", keep_personal=True))
    check("events.strip_keep_personal", "<UNIT-GPON-SERIAL>" in kept and not any(n.decode("latin1") in kept for n in needles),
          kept[:300])
    nd = json.loads(t.raw(NGDJ) or b"{}")
    check("events.ngd_json_unaffected", not status_check.validate_doc(nd, "omci_ngd", [PW.decode()]),
          status_check.validate_doc(nd, "omci_ngd", [PW.decode()])[:3])
    if keep:
        os.makedirs(keep, exist_ok=True)
        open(os.path.join(keep, "ngd_events.json"), "wb").write(t.raw())
        open(os.path.join(keep, "ngd_events.canaries"), "w").write("\n".join(canaries) + "\n")
    rc = t.stop()                                   # (returns once each fake device has read the daemon's EOF)
    check("events.sigterm_rc0", rc == 0, rc)
    check("events.devices_closed_at_exit", onu.closed_by_daemon == 1 and opt.closed_by_daemon == 1,
          (onu.closed_by_daemon, opt.closed_by_daemon))


def children(pid):
    out = []
    for d in os.listdir("/proc"):
        if d.isdigit():
            try:
                s = open("/proc/%s/stat" % d).read()
                if int(s[s.rindex(")") + 2:].split()[1]) == pid:
                    out.append(int(d))
            except (OSError, ValueError):
                pass
    return out


def rei(i):
    return ploam("us", 3, 8, struct.pack(">IB", i, i & 15))


def feed(onu, n, rate=30):
    for i in range(n):
        onu.send(rei(i))
        time.sleep(1.0 / rate)


def scen_slow_wake(top, binary, keep):
    """r626 (W713 F6/P6a): every part of every wake-up takes 150 ms (./wake.delay, NGD_SANDBOX only) — a wake-up of ~1.7 s
    while the ONU driver posts 30 elements a second. The parts end in a yield (heartbeat + the pending ONU element): no
    suspension, nothing lost; the slow wake-ups are counted and attributed"""
    t = Tree(top, "ev_slow_wake", binary)
    onu, _ = t.dev("onu0"), t.dev("optic0")
    t.start()
    t.dump(lambda s: s["onu"]["subscribed"] and s["guard"]["running"])
    open(t.p("wake.delay"), "w").write("150\n")
    feed(onu, 120)
    os.unlink(t.p("wake.delay"))
    time.sleep(2.5)                             # a wake-up that began before the unlink ends
    s = t.dump(lambda s: s["onu"]["by_id"][2] >= 120, 8)
    d = s["daemon"]
    check("events.slow_wake_no_suspension", s["guard"]["suspends"] == 0 and onu.susp == 0 and onu.lost == 0 and
          s["onu"]["by_id"][2] == 120, "susp %d lost %d by_id %s guard %s" % (onu.susp, onu.lost, s["onu"]["by_id"][2], s["guard"]))
    check("events.slow_wake_counted", d["wake_slow"] >= 1 and d["wake_max_ms"] >= 1000 and d["wake_max_phase"] is not None and
          d["wake_max_phase_ms"] >= 140 and d["wake_last_ms"] < 1000 and d["wake_max_at_ms"] > 0, d)
    t.stop()


def scen_guard_race(top, binary, keep):
    """W1144 (TASKS #724): a daemon that reads every ONU element inside the grace is never suspended. The race: the guardian
    sees element A pending, the daemon drains A before the guardian takes its baseline of the daemon's progress, and element
    B lands just before the guardian's check -> "data pending, no progress since the baseline" although B waited a few ms (the
    suspension deletes B with the FIFO). The test-only ./guard.delay (the guardian 80 ms late after it saw data) and
    ./react.delay (the daemon reading each element 50 ms after it arrives, well inside the 200 ms grace) hold that window open:
    B is sent 255 ms after A, before the guardian's check (~281 ms) and the daemon's read of it (~306 ms). The guardian takes
    the daemon's drain count BEFORE its poll, so A's drain is progress; test/mutate.py guard_baseline_after_poll is the old
    order"""
    t = Tree(top, "ev_guard_race", binary)
    onu, _ = t.dev("onu0"), t.dev("optic0")
    open(t.p("react.delay"), "w").write("50\n")  # both read once, as the daemon and its guardian start
    open(t.p("guard.delay"), "w").write("80\n")
    t.start()
    t.dump(lambda s: s["onu"]["subscribed"] and s["guard"]["running"])
    time.sleep(1.0)
    n = 0
    for _ in range(6):
        onu.send(rei(n))
        time.sleep(0.255)
        onu.send(rei(n + 1))
        n += 2
        time.sleep(0.9)                         # the guardian back in its poll before the next A
    s = t.dump(lambda s: s["onu"]["by_id"][2] >= n, 8)
    check("events.guard_race_no_suspension", s["guard"]["suspends"] == 0 and onu.susp == 0 and onu.lost == 0 and
          s["onu"]["by_id"][2] == n, "susp %d lost %d by_id %s of %d guard %s" % (onu.susp, onu.lost, s["onu"]["by_id"][2], n,
                                                                              s["guard"]))
    t.stop()


def scen_lazy(top, binary, keep):
    """r626 (W713 F2/P3): a MATERIAL change (a new PLOAM entry) is in the file within NGD_PUB_MIN_MS as before; a COUNTERS-only
    change (a REI repeat: its run's count) waits NGD_EV_LAZY_MS (12 s in NGD_SANDBOX) after the last rendering, even once the
    5-s gap is over — and SIGUSR2 asks for the documents now (the engine tick that also read a flushed one is deleted, TASKS #672)"""
    t = Tree(top, "ev_lazy", binary)
    onu, _ = t.dev("onu0"), t.dev("optic0")
    t.start()
    t.dump(lambda s: s["onu"]["subscribed"] and s["guard"]["running"])

    def n_rei(s):
        return (s or {}).get("onu", {}).get("by_id", [0] * 3)[2]

    onu.send(rei(0))                            # a new PLOAM entry: material
    t0 = time.time()
    ok = wait_for(lambda: n_rei(t.sec()) == 1, 6.5, 0.02)
    check("events.material_within_gap", ok and time.time() - t0 <= 5.8, "%.1f s" % (time.time() - t0))
    tw = time.time()
    time.sleep(5.5)                             # the 5-s gap is over: a material change would be written at once now
    for i in range(1, 4):                       # the same message again: counters only
        onu.send(rei(i))
    time.sleep(2.5)
    check("events.counters_lazy", n_rei(t.sec()) == 1, n_rei(t.sec()))
    ok = wait_for(lambda: n_rei(t.sec()) == 4, 8.0, 0.02)
    check("events.counters_within_lazy", ok and time.time() - tw <= 12 + 1.5, "%.1f s" % (time.time() - tw))
    for i in range(4, 8):                       # counters only again
        onu.send(rei(i))
    time.sleep(0.3)
    live0 = os.stat(t.p("var/run/omci-ng/live_now.json")).st_mtime_ns if os.path.exists(t.p("var/run/omci-ng/live_now.json")) else None
    t.proc.send_signal(signal.SIGUSR2)
    ok = wait_for(lambda: n_rei(t.sec()) == 8, 1.5, 0.02)
    live1 = os.stat(t.p("var/run/omci-ng/live_now.json")).st_mtime_ns if live0 is not None else None
    check("events.sigusr2_flush", ok and t.proc.poll() is None, n_rei(t.sec()))
    check("events.sigusr2_no_live_dump", live0 is not None and live1 == live0, (live0, live1))
    t.stop()


def scen_bad(top, binary, keep):
    """malformed elements (and ids the real mask would not select), the rate limit"""
    t = Tree(top, "ev_bad", binary)
    onu, opt = t.dev("onu0"), t.dev("optic0")
    t.start()
    t.dump(lambda s: s["onu"]["subscribed"] and s["optic"]["subscribed"])
    onu.send(b"\x00\x00\x00\x0e")                          # shorter than a header
    onu.send(el(3, w(1, 2, 3), hdr_len=13))                    # header length disagrees
    onu.send(el(1, bytes(11)))                                 # an 11-byte PLOAM
    onu.send(el(13, w(0, 0, 1)))                               # a 3-word link
    onu.send(el(30), raw=True)                                 # no such id
    onu.send(el(4, bytes(8)), raw=True)                        # not subscribed (OMCI)
    check("events.mask_gates_clones", not onu.send(el(4, bytes(8))) and onu.masked == 1, onu.masked)
    opt.send(el(4, w(12)))                                     # a 4-byte optic alarm
    opt.send(el(6, w(0)))                                      # no such optic id
    s = t.dump(lambda s: s["onu"]["unknown"] == 2 and s["optic"]["unknown"] == 1)
    o = s.get("onu", {})
    check("events.malformed_counted", o.get("malformed") == 4 and o.get("unknown") == 2 and o.get("events") == 6 and
          s["optic"]["malformed"] == 1 and s["optic"]["unknown"] == 1 and not s["timeline"][1:] and not s["ploam"] and
          not s["link"], json.dumps(s)[:500])
    # rate limit: two changes 1 s apart -> the second write >= ~4 s after the first
    time.sleep(5.5)
    k0 = t.key()
    onu.send(el(5))
    wait_for(lambda: t.key() != k0, 6.0, 0.02)
    k1, t1 = t.key(), time.time()
    time.sleep(1.0)
    onu.send(el(5))
    wait_for(lambda: t.key() != k1, 9.0, 0.02)
    gap = time.time() - t1
    check("events.rate_limited", t.key() != k1 and gap >= 3.5 and len(t.sec().get("link", [])) == 2, "gap %.2f" % gap)
    t.stop()


def scen_ovf_cap(top, binary, keep):
    """the daemon's own trip: an overflow episode it sees -> mask 0 at once; re-enabled after the cooldown; after 2
    episodes in a boot the ONU handle is given up, and a daemon restart keeps it given up"""
    t = Tree(top, "ev_ovf_cap", binary)
    onu, _ = t.dev("onu0"), t.dev("optic0")
    t.start()
    t.dump(lambda s: s["onu"]["subscribed"] and s["guard"]["running"])
    onu.send(el(14), err=0)
    onu.send(el(14), err=1)                                    # the driver's flag on this read: an overflow episode
    ok = wait_for(lambda: onu.susp >= 1, 3.0)
    s = t.dump(lambda s: s["guard"]["overflow_trips"] == 1)
    check("events.ovf_trip_suspends", ok and onu.mask == 0 and s["guard"]["overflow_trips"] == 1 and
          s["onu"]["overflows"] == 1 and s["onu"]["overflow_reads"] == 1 and not s["guard"]["blocked"],
          (onu.susp, onu.mask, s.get("guard"), s["onu"]))
    # W1288 (TASKS #702 a): the overflow is a WINDOW the ONU was not read — from the previous drain (the first element's read)
    # through the pause, open while it lasts (the driver's flag counts no element; no ring's lost{} has it)
    g = [x for x in s.get("gaps", []) if x["device"] == "onu"]
    check("events.ovf_gap_open", len(g) == 1 and g[0]["cause"] == "overflow" and g[0]["to_ms"] is None and
          g[0]["from_ms"] >= s["onu"]["since_ms"], (g, s["onu"].get("since_ms")))
    check("events.ovf_paused_no_clone", not onu.send(el(14)), onu.mask)
    ok = wait_for(lambda: len(onu.enabled) >= 2 and onu.mask == ONU_MASK, 6.0)
    check("events.ovf_resumed_after_cooldown", ok, onu.enabled)
    s = t.dump(lambda s: s["gaps"] and s["gaps"][0]["to_ms"] is not None)
    g = [x for x in s.get("gaps", []) if x["device"] == "onu"]
    check("events.ovf_gap_closed_at_resume", len(g) == 1 and g[0]["to_ms"] is not None and
          g[0]["to_ms"] - g[0]["from_ms"] >= 1000 and s["lost"]["gaps"] == 0, g)
    onu.send(el(14), err=1)                                    # episode 2: the cap
    s = t.dump(lambda s: s["guard"]["blocked"] and not s["onu"]["subscribed"])
    g = [x for x in s.get("gaps", []) if x["device"] == "onu"]
    check("events.ovf_cap_gap_stays_open", len(g) == 2 and g[0]["cause"] == "overflow" and g[0]["to_ms"] is None, g)
    check("events.ovf_cap_blocks", s["guard"]["blocked"] is True and s["onu"]["subscribed"] is False and
          s["onu"]["error"] == -79 and s["guard"]["overflow_trips"] == 2 and
          (t.raw("var/run/omci-ng/ev_overflow") or b"").strip() == b"2", (s["guard"], s["onu"]))
    check("events.ovf_cap_handle_released", wait_for(lambda: onu.closed_by_daemon >= 1, 3.0), onu.closed_by_daemon)
    t.stop_daemon()
    # a restarted daemon (same boot: the count is in /var/run) does not subscribe the ONU again; the optic one is
    # subscribed as usual
    c0 = onu.connects
    t.start()
    time.sleep(4.0)                                             # > one retry period
    s = t.dump()
    check("events.ovf_cap_survives_restart", onu.connects == c0 and s["guard"]["blocked"] is True and
          s["onu"]["subscribed"] is False and s["onu"]["error"] == -79 and s["optic"]["subscribed"] is True,
          (onu.connects, c0, s["guard"], s["onu"]))
    g = s.get("gaps", [])
    check("events.ovf_cap_gap_after_restart", len(g) == 1 and g[0]["device"] == "onu" and g[0]["cause"] == "overflow" and
          g[0]["to_ms"] is None, g)
    t.stop()


def scen_stall(top, binary, keep):
    """the daemon stops reading (SIGSTOP) while events keep coming: the guardian must stop the clones before the FIFO
    fills, so the driver prints no "FIFO[device] overflow" line at all"""
    t = Tree(top, "ev_stall", binary)
    onu, opt = t.dev("onu0"), t.dev("optic0")
    t.start()
    t.dump(lambda s: s["onu"]["subscribed"] and s["optic"]["subscribed"] and s["guard"]["running"])
    g = children(t.proc.pid)
    check("events.guardian_process", len(g) == 1, g)
    # W892: the guardian is the exec'd static program (`omng ngd_guard`, here <tree>/usr/sbin/omng), not a fork of the daemon
    try:
        gargv = open("/proc/%d/cmdline" % g[0], "rb").read().split(b"\0") if g else []
    except OSError:
        gargv = []
    check("events.guardian_is_exec", b"ngd_guard" in gargv and b"--parent" in gargv and
          str(t.proc.pid).encode() in gargv and not any(x.endswith(b"omci_ngd.sbx") for x in gargv), gargv)
    os.kill(t.proc.pid, signal.SIGSTOP)
    for i in range(240):                                        # 30 PLOAM elements/s for 8 s: 240 > the 146 that fit
        onu.send(rei(i))
        time.sleep(1 / 30)
    check("events.stall_no_overflow_lines", onu.lines == 0 and onu.susp == 1 and onu.masked > 0 and opt.susp == 1,
          "lines %d, susp %d, masked %d, delivered %d, optic susp %d" % (onu.lines, onu.susp, onu.masked, onu.delivered,
                                                                        opt.susp))
    os.kill(t.proc.pid, signal.SIGCONT)
    ok = wait_for(lambda: onu.mask == ONU_MASK and opt.mask == 1, 4.0)
    s = t.dump(lambda s: s["guard"]["suspends"] == 1)
    check("events.stall_resumed", ok and s["guard"]["suspends"] == 1 and s["guard"]["suspended_ms"] > 3000 and
          s["onu"]["subscribed"] and "event handles were suspended" in t.logtext(), s.get("guard"))
    # W1288 (TASKS #702): the suspension is a closed window of BOTH handles, as long as the guardian counted it
    g = {x["device"]: x for x in s.get("gaps", []) if x["cause"] == "stall"}
    check("events.stall_gap_both_devices", set(g) == {"onu", "optic"} and
          all(x["to_ms"] is not None and abs((x["to_ms"] - x["from_ms"]) - s["guard"]["suspended_ms"]) <= 2 for x in g.values()),
          (s.get("gaps"), s["guard"]["suspended_ms"]))
    onu.send(el(14))
    s = t.dump(lambda s: s["onu"]["by_id"][14] == 1)
    check("events.stall_delivers_after", s["onu"]["by_id"][14] == 1, s["onu"]["by_id"])
    t.stop()


def pstate(pid):
    """the process state letter (/proc/<pid>/stat): S sleeping, T stopped, R running, …"""
    try:
        st = open("/proc/%d/stat" % pid).read()
        return st[st.rindex(")") + 2]
    except (OSError, ValueError, IndexError):
        return "?"


def scen_blocked(top, binary, keep):
    """W892: the daemon ALIVE but not reading — its main thread blocked in one system call (./block.delay, NGD_SANDBOX only: a
    6-s nanosleep at the start of a wake-up, before the drains) while events keep coming; the process is never stopped (state S,
    not T) and its other threads run. The guardian is a separate process: it must suspend as for SIGSTOP — no overflow line"""
    t = Tree(top, "ev_blocked", binary)
    onu, opt = t.dev("onu0"), t.dev("optic0")
    t.start()
    t.dump(lambda s: s["onu"]["subscribed"] and s["optic"]["subscribed"] and s["guard"]["running"])
    open(t.p("block.delay"), "w").write("6000\n")
    ok = wait_for(lambda: not os.path.exists(t.p("block.delay")), 4.0, 0.02)   # the daemon took it: blocked from now
    states = set()
    for i in range(150):                                        # 30 PLOAM elements/s for 5 s: 150 > the 146 that fit
        onu.send(rei(i))
        if i % 15 == 0:
            states.add(pstate(t.proc.pid))
        time.sleep(1 / 30)
    check("events.blocked_not_stopped", ok and "T" not in states and states & {"S", "R"}, (ok, states))
    check("events.blocked_no_overflow_lines", onu.lines == 0 and onu.susp == 1 and onu.masked > 0 and opt.susp == 1,
          "lines %d, susp %d, masked %d, delivered %d, optic susp %d" % (onu.lines, onu.susp, onu.masked, onu.delivered,
                                                                        opt.susp))
    ok = wait_for(lambda: onu.mask == ONU_MASK and opt.mask == 1, 6.0)
    s = t.dump(lambda s: s["guard"]["suspends"] == 1)
    check("events.blocked_resumed", ok and s["guard"]["suspends"] == 1 and s["onu"]["subscribed"] and
          "event handles were suspended" in t.logtext(), s.get("guard"))
    t.stop()


def scen_guard_fail(top, binary, keep):
    """W892: the guardian cannot start — (a) its program is missing (posix_spawn reports the exec failure): the handles are given
    up, "no guardian = no subscription", one ERR line per attempt; (b) a program that EXITS before it set up (here a script that
    exits 2, as an omng from another build or a usage error would): a failed start too — given up and retried with the
    subscription (3 s in the sandbox), never restarted at every wake-up; (c) the right program back: subscribed and guarded"""
    t = Tree(top, "ev_guard_fail", binary)
    omng = t.p("usr/sbin/omng")
    real = os.readlink(omng)
    os.unlink(omng)
    onu, opt = t.dev("onu0"), t.dev("optic0")
    t.start()
    s = t.dump(lambda s: s["onu"].get("has_error") or s["onu"]["error"] is not None, 6.0)
    lg = t.logtext()
    check("events.guard_missing_gives_up", not s["onu"]["subscribed"] and not s["optic"]["subscribed"] and
          not s["guard"]["running"] and s["guard"]["starts"] == 0 and "cannot start the event guardian (-2)" in lg and
          onu.closed_by_daemon >= 1, (s["onu"], s["guard"], lg[-500:]))
    open(omng, "w").write("#!/bin/sh\nexit 2\n")
    os.chmod(omng, 0o755)
    time.sleep(7.5)                                           # > 2 retry periods (3 s in the sandbox build)
    s = t.dump()
    lg = t.logtext()
    n = lg.count("cannot start the event guardian (it exited with code 2)")
    check("events.guard_exit_before_ready_gives_up", not s["onu"]["subscribed"] and 1 <= n <= 4 and
          s["guard"]["starts"] == n and "restarting it" not in lg, (n, s["guard"], s["onu"], lg[-600:]))
    os.unlink(omng)
    os.symlink(real, omng)
    s = t.dump(lambda s: s["onu"]["subscribed"] and s["optic"]["subscribed"] and s["guard"]["running"], 8.0)
    check("events.guard_back_subscribed", s["onu"]["subscribed"] and s["optic"]["subscribed"] and s["guard"]["running"] and
          len(children(t.proc.pid)) == 1, (s["onu"], s["guard"]))
    t.stop()


def scen_burst(top, binary, keep):
    """stalled daemon + a burst: 140 elements at once (they fit), then 200 more a second later. The guardian sees data
    pending with no heartbeat and suspends after 0.2 s: the 200 are not cloned, no line"""
    t = Tree(top, "ev_burst", binary)
    onu, _ = t.dev("onu0"), t.dev("optic0")
    t.start()
    t.dump(lambda s: s["onu"]["subscribed"] and s["guard"]["running"])
    time.sleep(0.5)
    os.kill(t.proc.pid, signal.SIGSTOP)
    for i in range(140):
        onu.send(rei(i))
    time.sleep(1.0)
    for i in range(200):
        onu.send(rei(i))
    check("events.burst_no_overflow_lines", onu.lines == 0 and onu.susp == 1 and onu.masked >= 200,
          "lines %d susp %d masked %d delivered %d" % (onu.lines, onu.susp, onu.masked, onu.delivered))
    os.kill(t.proc.pid, signal.SIGCONT)
    t.dump(lambda s: s["guard"]["suspends"] == 1)
    t.stop()


def scen_guard_life(top, binary, keep):
    """the guardian is restarted if it dies; it dies with the daemon; a device given up releases the handle"""
    t = Tree(top, "ev_guard_life", binary)
    onu, opt = t.dev("onu0"), t.dev("optic0")
    t.start()
    t.dump(lambda s: s["onu"]["subscribed"] and s["optic"]["subscribed"] and s["guard"]["running"])
    g = children(t.proc.pid)
    if g:
        os.kill(g[0], signal.SIGKILL)
    s = t.dump(lambda s: s["guard"]["starts"] == 2 and s["guard"]["running"])
    g2 = children(t.proc.pid)
    check("events.guardian_restarted", s["guard"]["starts"] == 2 and len(g2) == 1 and g2 != g, (g, g2, s["guard"]))
    # still protecting
    os.kill(t.proc.pid, signal.SIGSTOP)
    for i in range(160):
        onu.send(rei(i))
        time.sleep(1 / 40)
    check("events.restarted_guardian_protects", onu.lines == 0 and onu.susp >= 1, (onu.lines, onu.susp))
    os.kill(t.proc.pid, signal.SIGCONT)
    t.dump(lambda s: s["guard"]["suspends"] >= 1)
    # a read error: the daemon gives the ONU handle up, and the guardian must not keep it open
    onu.read_rc = -5
    onu.send(el(14))
    ok = wait_for(lambda: onu.closed_by_daemon >= 1, 3.0)
    s = t.dump(lambda s: not s["onu"]["subscribed"])
    check("events.down_releases_handle", ok and s["onu"]["error"] == -5 and s["guard"]["running"], (onu.closed_by_daemon, s["onu"]))
    onu.read_rc = 0
    s = t.dump(lambda s: s["onu"]["subscribed"], 8.0)
    # the daemon killed: the guardian goes with it, nothing holds a handle
    c_onu, c_opt = onu.closed_by_daemon, opt.closed_by_daemon
    os.kill(t.proc.pid, signal.SIGKILL)
    t.proc.wait()
    ok = wait_for(lambda: onu.closed_by_daemon > c_onu and opt.closed_by_daemon > c_opt, 1.0, 0.02)
    check("events.no_handle_left", ok, (onu.closed_by_daemon, c_onu, opt.closed_by_daemon, c_opt))
    t.stop()


def scen_rings(top, binary, keep):
    t = Tree(top, "ev_rings", binary)
    onu, _ = t.dev("onu0"), t.dev("optic0")
    t.start()
    t.dump(lambda s: s.get("onu", {}).get("subscribed"))
    for i in range(100):
        onu.send(el(3, w(i % 8, (i + 7) % 8, i)))
    for i in range(10):
        onu.send(rei(i))
    s = t.dump(lambda s: s.get("onu", {}).get("events") == 110, 8.0)
    tl = s.get("timeline", [])
    ms = [e["mono_ms"] for e in tl]
    check("events.timeline_bounded", len(tl) == 32 and s["lost"]["timeline"] == 69 and tl[0]["elapsed_ms"] == 99 and
          tl[-1]["elapsed_ms"] == 68 and ms == sorted(ms, reverse=True), (len(tl), s.get("lost")))
    rl = s.get("ploam", [])
    check("events.rei_coalesced", len(rl) == 1 and rl[0]["count"] == 10 and rl[0]["info"] == "errors=9 seq=9", rl)
    check("events.no_overflow_in_normal_use", onu.lines == 0 and onu.lost == 0, (onu.lines, onu.lost))
    t.stop()


def scen_kept(top, binary, keep):
    """TASKS #538 b (r605's drop): the OLT's Deactivate_ONU-ID between O6 and O2 survives a re-activation burst that pushes it
    out of the 48-entry ring — in ploam_kept, in the published file, schema-valid, stripped like ploam"""
    t = Tree(top, "ev_kept", binary)
    onu, _ = t.dev("onu0", pstate=(5, 4, 1)), t.dev("optic0")
    t.start()
    t.dump(lambda s: s.get("onu", {}).get("subscribed"))
    alt = lambda i: ploam("us" if i & 1 else "ds", 7, 9 if i & 1 else 10, bytes([0, i & 0xff, 1]))
    for i in range(30):
        onu.send(alt(i))
    onu.send(el(3, w(6, 5, 1875000)))
    onu.send(ploam("ds", 7, 0x05))                         # Deactivate_ONU-ID
    onu.send(el(3, w(2, 6, 1875015)))
    for i in range(30, 100):
        onu.send(alt(i))
    s = t.dump(lambda s: s.get("onu", {}).get("events") == 103, 8.0)
    pl, pk = s.get("ploam") or [], s.get("ploam_kept") or []
    names = [e.get("name") for e in pk if isinstance(e, dict)]
    errs = status_check.validate_text(t.raw().decode("latin1"), "ngd_events", ["NOCANARYYET"])
    check("events.kept_survives_burst", not errs and "Deactivate_ONU-ID" in names and
          not any(isinstance(e, dict) and e.get("name") == "Deactivate_ONU-ID" for e in pl) and len(names) == 17 and
          (s.get("lost") or {}).get("ploam") == 53 and (s.get("lost") or {}).get("ploam_kept") == 0,
          "; ".join(errs[:3]) or (len(pk), names[:4], s.get("lost")))
    st = (status_check.strip_personal(json.loads(t.raw()), "ngd_events").get("ngd_events") or {}).get("ploam_kept") or []
    check("events.kept_stripped_like_ploam", len(st) == 17 and all(isinstance(e, dict) and "ident" not in e and
          "hex" not in (e.get("credential") or {}) for e in st), st[:2])
    t.stop()


def scen_missing(top, binary, keep):
    """no device at start: not subscribed, one log line each, the daemon still works, a late device is picked up"""
    t = Tree(top, "ev_missing", binary)
    t.start()
    time.sleep(7.5)                                           # > 2 retry periods (3 s in the sandbox build)
    s = t.dump()
    check("events.missing_not_subscribed", s["onu"]["subscribed"] is False and s["onu"]["error"] == -2 and
          s["optic"]["subscribed"] is False and s["optic"]["error"] == -2 and s["onu"]["mask"] is None and
          not s["guard"]["running"] and not children(t.proc.pid), (s["onu"], s["guard"]))
    lg = t.logtext()
    check("events.missing_one_log_line", lg.count("onu events not subscribed") == 1 and
          lg.count("optic events not subscribed") == 1, lg[-800:])
    t.omcid(33)                                               # TASKS #632 N2.7: omcid's object (a new instance)
    check("events.daemon_still_works", wait_for(lambda: "omcid instance 1 (pid 33)" in t.logtext(), 5.0), t.logtext()[-400:])
    onu, opt = t.dev("onu0"), t.dev("optic0")
    ok = wait_for(lambda: onu.enabled and opt.enabled, 6.0)
    s = t.dump(lambda s: s["onu"]["subscribed"] and s["optic"]["subscribed"])
    check("events.late_device_subscribed", ok and s["onu"]["subscribed"] and s["optic"]["subscribed"] and
          s["onu"]["error"] is None and s["guard"]["running"], (s["onu"], s["guard"]))
    t.stop()


def scen_enable_fail(top, binary, keep):
    t = Tree(top, "ev_enable_fail", binary)
    onu, opt = t.dev("onu0", enable_rc=-1), t.dev("optic0")
    t.start()
    time.sleep(7.5)
    s = t.dump()
    check("events.enable_fail_not_subscribed", s["onu"]["subscribed"] is False and s["onu"]["error"] == -1 and
          s["optic"]["subscribed"] is True, s["onu"])
    check("events.enable_fail_closed", len(onu.enabled) >= 2 and onu.closed_by_daemon >= 2, (onu.enabled, onu.closed_by_daemon))
    check("events.enable_fail_one_log_line", t.logtext().count("onu events not subscribed") == 1, t.logtext()[-600:])
    t.stop()
    # a driver that reports a different mask than the one set is not trusted either
    t2 = Tree(top, "ev_mask_mismatch", binary)
    t2.dev("onu0", mask_reply=0x2), t2.dev("optic0")
    t2.start()
    s = t2.dump()
    check("events.mask_mismatch_not_subscribed", s["onu"]["subscribed"] is False and s["onu"]["error"] == -71, s["onu"])
    t2.stop()


def scen_gone(top, binary, keep):
    t = Tree(top, "ev_gone", binary)
    onu, _ = t.dev("onu0"), t.dev("optic0")
    t.start()
    t.dump(lambda s: s["onu"]["subscribed"])
    onu.drop()
    s = t.dump(lambda s: not s["onu"]["subscribed"])
    check("events.device_gone", s["onu"]["subscribed"] is False and s["onu"]["error"] == -32, s["onu"])
    # W1288 (TASKS #702 b): the handle down is an open window of the ONU — closed at the next subscription (its since_ms)
    g = s.get("gaps", [])
    check("events.gone_gap_open", len(g) == 1 and g[0]["device"] == "onu" and g[0]["cause"] == "unsubscribed" and
          g[0]["to_ms"] is None, g)
    ok = wait_for(lambda: onu.connects >= 2 and len(onu.enabled) >= 2, 6.0)
    s = t.dump(lambda s: s["onu"]["subscribed"])
    check("events.resubscribed", ok and s["onu"]["subscribed"] and s["onu"]["error"] is None and
          t.logtext().count("onu events not subscribed") == 1, (onu.connects, s["onu"]))
    g = s.get("gaps", [])
    check("events.gone_gap_closed_at_resubscribe", len(g) == 1 and g[0]["to_ms"] == s["onu"]["since_ms"] and
          g[0]["to_ms"] > g[0]["from_ms"], (g, s["onu"].get("since_ms")))
    onu.send(el(14))
    s = t.dump(lambda s: s["onu"]["by_id"][14] == 1)
    check("events.after_resubscribe_delivers", s["onu"]["by_id"][14] == 1, s["onu"]["by_id"])
    t.stop()


def scen_throttle(top, binary, keep):
    """the optic servo tick (~18/s on a unit) must neither make the daemon drain the optic handle each time nor
    rewrite events.json; its 512-byte FIFO must not overflow"""
    t = Tree(top, "ev_throttle", binary)
    _, opt = t.dev("onu0"), t.dev("optic0")
    t.start()
    t.dump(lambda s: s["optic"]["subscribed"])
    opt.send(el(3))
    t.dump(lambda s: s["optic"]["servo_active"])
    time.sleep(0.6)
    k0, t0 = t.key(), time.time()
    for _ in range(160):                                      # 40 per second for 4 s (the unit: ~18 per second)
        opt.send(el(3))
        time.sleep(0.025)
    time.sleep(1.2)
    k1, nd = t.key(), opt.drops(t0)
    gaps = sorted(opt.read_gaps(t0))
    print("info events: the daemon drained the optic handle %d times during 160 servo ticks (4 s); %d READs, "
          "longest in-drain gap %.1f ms" % (nd, len(gaps) + 1, 1000 * max([g for g in gaps if g <= 0.010] or [0])))
    check("events.optic_drains_bounded", 0 < nd <= 13, "%d drains" % nd)
    check("events.servo_no_rewrite", k1 == k0, (k0, k1))
    s = t.dump(lambda s: s["optic"]["servo_ticks"] == 161)
    check("events.servo_all_counted", s["optic"]["servo_ticks"] == 161 and s["optic"]["events"] == 161 and opt.lost == 0,
          (s["optic"], opt.lost))
    time.sleep(7.5)                                           # > 5 s without a tick, then a 2 s check
    s = t.dump()
    check("events.servo_inactive", s["optic"]["servo_active"] is False, s["optic"])
    t.stop()


SEED_REQS = [0x405CC90F, 0x4004D005, 0x4004CF0B, 0x4008DC04]   # goi_ext_status, cal_laser_age, bosa_loopmode, pin_cfg


def seed_table(state, mode, age, loop, pins):
    ext = bytearray(92)
    ext[3], ext[4], ext[0x1A] = state, 8, mode                  # history[0] = the current state, [1] the one before
    return {0x405CC90F: (0, bytes(ext)), 0x4004D005: (0, w(age)), 0x4004CF0B: (0, w(loop)), 0x4008DC04: (0, w(*pins))}


def scen_seed(top, binary, keep):
    """W629: the optic getters seed the optics fields ONCE per subscription (a healthy laser posts no event after
    start-up); events override them; a re-subscription seeds again; a getter that fails leaves its field null"""
    t = Tree(top, "ev_seed", binary)
    _, opt = t.dev("onu0"), t.dev("optic0")
    opt.typed = seed_table(9, 2, 4242, 2, (0xFF, 7))
    t.start()
    s = t.dump(lambda s: s["optic"]["subscribed"] and s["optic"]["seed_ms"] is not None)
    o = s["optic"]
    check("events.seed_values", o["state"] == 9 and o["state_name"] == "run" and o["state_source"] == "getter" and
          o["laser_age_s"] == 4242 and o["mode"] == 2 and o["loop_mode"] == 2 and o["seed_error"] is None and
          o["state_ms"] == o["seed_ms"], o)
    check("events.seed_servo_derived", o["servo_active"] is True and o["servo_ticks"] == 0, o)
    check("events.seed_pins", o["tx_disable_wired"] is False and o["tx_fault_wired"] is True and
          o["tx_fault"] is None and o["tx_disable_pin"] is None, o)
    check("events.seed_once", opt.typed_log == SEED_REQS and s["optic_states"] == [], (opt.typed_log, s["optic_states"]))
    errs = status_check.validate_text(t.raw().decode("latin1"), "ngd_events", ["NOCANARYYET"])
    check("events.seed_schema_valid", not errs, "; ".join(errs[:4]))
    time.sleep(1.5)
    check("events.seed_not_repeated", opt.typed_log == SEED_REQS, opt.typed_log)
    opt.send(el(1, w(8)))                                        # an event wins over the seed: CALIBRATE, servo off
    s = t.dump(lambda s: s["optic"]["state"] == 8)
    o = s["optic"]
    check("events.seed_event_overrides", o["state_source"] == "event" and o["state_name"] == "calibrate" and
          o["servo_active"] is False, o)
    opt.send(el(1, w(9)))
    s = t.dump(lambda s: s["optic"]["state"] == 9)
    check("events.seed_event_run_servo", s["optic"]["servo_active"] is True and s["optic"]["state_source"] == "event", s["optic"])
    opt.typed = seed_table(9, 2, 5000, 0, (3, 7))               # re-subscribe: seeded again (loop 0 = no servo)
    opt.drop()
    t.dump(lambda s: not s["optic"]["subscribed"])
    ok = wait_for(lambda: opt.connects >= 2 and len(opt.typed_log) >= 8, 8.0)
    s = t.dump(lambda s: s["optic"]["subscribed"] and s["optic"]["laser_age_s"] == 5000)
    o = s["optic"]
    check("events.seed_again_after_resubscribe", ok and opt.typed_log == SEED_REQS * 2 and o["laser_age_s"] == 5000 and
          o["state_source"] == "getter" and o["loop_mode"] == 0 and o["servo_active"] is False and
          o["tx_disable_wired"] is True, (opt.typed_log, o))
    t.stop()
    # a driver without the getters (or failing them): every seeded field stays null, one log line, events still work
    t2 = Tree(top, "ev_seed_fail", binary)
    _, opt2 = t2.dev("onu0"), t2.dev("optic0")
    opt2.typed = {0x4004D005: (0, w(77))}
    t2.start()
    s = t2.dump(lambda s: s["optic"]["subscribed"] and s["optic"]["seed_ms"] is not None)
    o = s["optic"]
    check("events.seed_partial", o["laser_age_s"] == 77 and o["state"] is None and o["state_source"] is None and
          o["mode"] is None and o["loop_mode"] is None and o["tx_fault_wired"] is None and o["seed_error"] == -25 and
          o["servo_active"] is False and o["subscribed"] is True, o)
    check("events.seed_fail_logged", t2.logtext().count("seeding getter failed") == 1, t2.logtext()[-400:])
    opt2.send(el(1, w(9)))
    s = t2.dump(lambda s: s["optic"]["state"] == 9)
    check("events.seed_fail_events_work", s["optic"]["state_source"] == "event", s["optic"])
    t2.stop()


# ------------------------------------------------------------------------------------------------ W895: the object omci_ngd
def fnv53(b):
    """the documents' version, independently of ngd_api_seq(): FNV-1a 64 of the text, folded to 53 bits, never 0"""
    h = 0xcbf29ce484222325
    for x in b:
        h = ((h ^ x) * 0x100000001b3) & 0xffffffffffffffff
    h = (h ^ (h >> 53)) & ((1 << 53) - 1)
    return h or 1


def api_client(t, timeout=12.0):
    """a client of the sandbox's ubusd, once the object omci_ngd is there (None: it never came)"""
    c = U.uw.Client(t.p(U.SOCK), timeout=20)
    end = time.time() + timeout
    while time.time() < end:
        try:
            c.lookup("omci_ngd")
            return c
        except Exception:
            time.sleep(0.2)
    return None


def api_identity(t, c, method, rel, args=None, tries=25):
    """call `method` until its doc equals the file it mirrors READ RIGHT AFTER the call (the loop may rewrite the file a moment
    later: a mismatch is retried, never accepted): (reply, file bytes, mismatches) — reply None when no pair ever matched"""
    miss = []
    for _ in range(tries):
        st, r = c.call("omci_ngd", method, dict(args or {}))
        f = t.raw(rel)
        if st == 0 and r and r.get("doc") is not None and f is not None and r["doc"].encode("latin1") == f:
            return r, f, miss
        miss.append((st, (r or {}).get("seq"), len((r or {}).get("doc") or ""), len(f or b"")))
        time.sleep(0.15)
    return None, None, miss


def scen_api(top, binary, keep):
    """W895 (TASKS #657 C1 + C3): `ubus call omci_ngd status|events|publish` — the document's text byte for byte as its file
    holds it, R1's version (seq = FNV-1a/53 of those bytes, computed here independently), `unchanged` for the current one only,
    a new version after a change, publish = the documents now; the events — every new entry of events.json's rings once, in
    time order, `ev` gap-free — against the rings themselves; bad argument shapes; the object back after ubusd restarts"""
    t = Tree(top, "ev_api", binary)
    onu, opt = t.dev("onu0"), t.dev("optic0")
    t.start()
    t.omcid(4242)
    t.dump(lambda s: s["onu"]["subscribed"] and s["optic"]["subscribed"] and s["guard"]["running"])
    c = api_client(t)
    if not check("events.api_object_published", c is not None, t.logtext()[-800:]):
        t.stop()
        return
    # status = ngd.json
    r, f, miss = api_identity(t, c, "status", NGDJ)
    check("events.api_status_identity", r is not None and r.get("ok") is True, miss[:5])
    s0 = (r or {}).get("seq")
    check("events.api_status_seq_is_the_text", r is not None and s0 == fnv53(f), (s0, f and fnv53(f)))
    st, u = c.call("omci_ngd", "status", {"seq": s0})
    check("events.api_status_unchanged", st == 0 and u == {"ok": True, "seq": s0, "unchanged": True}, (st, u))
    # a change ngd.json shows: the OLT names itself (olt section); the old version gets the new text
    t.ev(U.ev_olt(vendor=b"ALCL"))
    new, end = None, time.time() + 9
    while time.time() < end:
        st, n = c.call("omci_ngd", "status", {"seq": s0})
        if st == 0 and n.get("doc") is not None and n.get("seq") != s0:
            new = n
            break
        time.sleep(0.3)
    check("events.api_stale_seq_gets_doc", new is not None and "414c434c" in new["doc"].lower(), new and new["doc"][:200])
    r2, f2, miss = api_identity(t, c, "status", NGDJ)
    check("events.api_status_identity_after_change", r2 is not None and r2["seq"] == fnv53(f2) and r2["seq"] != s0, miss[:5])
    # events = events.json
    r, f, miss = api_identity(t, c, "events", EVENTS)
    check("events.api_events_identity", r is not None and r.get("seq") == fnv53(f), miss[:5])
    e0 = (r or {}).get("seq")
    st, u = c.call("omci_ngd", "events", {"seq": e0})
    check("events.api_events_unchanged", st == 0 and u.get("unchanged") is True and "doc" not in u, (st, u))
    onu.send(el(18, w(7, 1)))                    # a material change: an alarm
    got, end = None, time.time() + 9
    while time.time() < end:
        st, n = c.call("omci_ngd", "events", {"seq": e0})
        if st == 0 and n.get("doc") is not None:
            got = json.loads(n["doc"])
            break
        time.sleep(0.3)
    check("events.api_events_new_version", got is not None and any(a["code"] == 7 and a["set"] for a in
                                                                   got["ngd_events"]["alarms"]), got and got["ngd_events"]["alarms"])
    # publish = SIGUSR2: a counters-only change (a REI repeat) is in events.json at once, not after NGD_EV_LAZY_MS
    onu.send(rei(0))
    E_ok = wait_for(lambda: ((t.sec() or {}).get("onu") or {}).get("by_id", [0] * 3)[2] == 1, 8.0)
    onu.send(rei(1))
    time.sleep(0.6)                              # drained, the file not rewritten (counters only, the 12-s rule)
    before = ((t.sec() or {}).get("onu") or {}).get("by_id", [0] * 3)[2]
    st, p = c.call("omci_ngd", "publish", {})
    after = ((t.sec() or {}).get("onu") or {}).get("by_id", [0] * 3)[2]
    check("events.api_publish_writes_now", E_ok and before == 1 and after == 2 and st == 0 and p.get("ok") is True and
          p.get("events_seq") == fnv53(t.raw(EVENTS)) and p.get("status_seq") == fnv53(t.raw(NGDJ)), (before, after, st, p))
    # bad argument shapes: UBUS_STATUS_INVALID_ARGUMENT (2); a negative since is 0 (pp_live's -1), not an error
    bad = [c.call("omci_ngd", m, a)[0] for m, a in (("status", {"seq": "x"}), ("events", {"seq": -1}),
                                                     ("inventory", {"inv_seq": "1"}), ("live", {"since": "a"}),
                                                     ("live", {"slow": "yes"}))]
    okn = c.call("omci_ngd", "live", {"since": -1})[0]
    check("events.api_bad_args", bad == [2, 2, 2, 2, 2] and okn == 0, (bad, okn))
    # W933 (TASKS #657 C6): the EEPROM monitor's old signals as methods — this sandbox build hosts no module, so each answers
    # {ok: false, error: <not running>} (status 0: an answer, not a failure); the module's side is mod_crash.py / sbx_diff.py's
    sfp = [c.call("omci_ngd", m, {}) for m in ("sfp_reload", "sfp_debug", "sfp_peek")]
    check("events.api_sfp_methods", all(st == 0 and p.get("ok") is False and "not running" in str(p.get("error"))
                                        for st, p in sfp), sfp)
    # the events: a subscriber, then every evented kind and two that are not (lan_port_init, interval_end)
    sub = U.uw.Client(t.p(U.SOCK), timeout=20)
    sub.subscribe("omci_ngd")
    time.sleep(1.0)                              # ubusd tells the object it has a subscriber
    s_before = t.dump()
    n_tl, n_al, n_lk, n_os = (len(s_before.get(k) or []) for k in ("timeline", "alarms", "link", "optic_states"))
    for st_ in (2, 3, 4, 5):
        onu.send(el(3, w(st_, st_ - 1, 100 * st_)))
        time.sleep(0.05)
    onu.send(el(18, w(1, 1)))
    onu.send(el(13, w(0, 0, 1, 4, 2)))
    onu.send(el(20, w(2, 1)))
    onu.send(el(14))
    opt.send(el(1, w(5)))
    time.sleep(0.6)                              # (the optic FIFO is read at most every 500 ms)
    opt.send(el(4, w(12, 1)))
    opt.send(el(8, w(1)))
    time.sleep(0.6)
    opt.send(el(1, w(9)))
    onu.send(el(18, w(1, 0)))
    s = t.dump(lambda s: len(s.get("optic_states") or []) >= n_os + 2 and len(s.get("alarms") or []) >= n_al + 4, 8.0)
    evs = []
    end = time.time() + 6
    while time.time() < end and len(evs) < 13:
        evs += sub.events(0.5)
    evs = [(typ, d) for typ, d, *_ in evs]
    seq = [d.get("ev") for _, d in evs]
    check("events.api_ev_gap_free", len(seq) >= 2 and seq == list(range(seq[0], seq[0] + len(seq))), seq)
    mono = [d.get("mono_ms") for typ, d in evs if typ != "inventory"]
    check("events.api_events_time_order", mono == sorted(mono), mono)
    tl = [(e["state"], e["previous"], e["mono_ms"]) for e in reversed(s["timeline"][:4])]
    check("events.api_events_vs_timeline", [(d["state"], d["prev"], d["mono_ms"]) for typ, d in evs if typ == "ploam.state"] == tl and
          all(d["source"] == "event" for typ, d in evs if typ == "ploam.state"), (evs, tl))
    na = len(s["alarms"]) - n_al
    al = [(e["source"], e["kind"], e["code"], e["name"], e["set"], e["mono_ms"]) for e in reversed(s["alarms"][:na])]
    check("events.api_events_vs_alarms", na == 4 and [(d["source"], d["kind"], d["id"], d["name"], d["on"], d["mono_ms"])
                                                      for typ, d in evs if typ == "alarm"] == al, (na, al, evs))
    lk = [(e["port"], e["old"], e["new"], e["speed"], e["duplex"], e["mono_ms"]) for e in reversed(s["link"][:len(s["link"]) - n_lk])
          if e["kind"] == "link"]
    kinds = [e["kind"] for e in s["link"][:len(s["link"]) - n_lk]]
    check("events.api_events_vs_link", lk and [(d["port"], d["old"], d["new"], d["speed"], d["duplex"], d["mono_ms"])
                                               for typ, d in evs if typ == "link"] == lk and
          "lan_port_init" in kinds and "interval_end" in kinds, (kinds, lk, evs))
    osx = [(e["state"], e["name"], e["mono_ms"]) for e in reversed(s["optic_states"][:len(s["optic_states"]) - n_os])]
    check("events.api_events_vs_optic_states", len(osx) == 2 and [(d["state"], d["name"], d["mono_ms"]) for typ, d in evs
                                                                  if typ == "optic.state"] == osx, (osx, evs))
    check("events.api_each_change_once", len(evs) == 4 + 4 + 1 + 2 and
          {typ for typ, _ in evs} == {"ploam.state", "alarm", "link", "optic.state"}, [typ for typ, _ in evs])
    st, p = c.call("omci_ngd", "publish", {})
    check("events.api_publish_counts", st == 0 and p.get("ev") == seq[-1] and p.get("ev_sent") == len(evs) and
          p.get("ev_undelivered") == 0 and p.get("ev_lost") == 0, p)
    sub.close()
    # ubusd restarts: the object comes back on the new connection (its type id is not the old ubusd's)
    c.close()
    t.ub.kill()
    if t.om:
        try:
            t.om.close()
        except OSError:
            pass
        t.om = None
    t.ub.start()
    c2 = api_client(t, 15.0)
    st, r = (c2.call("omci_ngd", "status", {}) if c2 else (None, None))
    check("events.api_object_after_ubusd_restart", c2 is not None and st == 0 and r.get("ok") is True and
          r.get("doc", "").encode("latin1")[:40] == t.raw(NGDJ)[:40], (st, r and r.get("seq"), t.logtext()[-600:]))
    if c2:
        c2.close()
    rc = t.stop()
    check("events.api_sigterm_rc0", rc == 0, rc)


# ------------------------------------------------------------------------------------------------ TASKS #701: the drop recorder
DROPS = "var/run/omci-ng/drops.json"


def olog_write(path, msgs):
    """omcid's format-3 log (src/common/omci_log.h) written whole, big-endian (what the MIPS daemon reads natively), replaced by
    rename like omcid makes it: msgs = [(dir, mono_s_float, origin, message bytes)], seq 1..n"""
    size = 131072
    D = size - 64
    data = bytearray()
    for i, (d, t, origin, m) in enumerate(msgs):
        need = (20 + len(m) + 3) // 4 * 4
        data += struct.pack(">IIHHHHBBBB", i + 1, int(t), int(t * 1000) % 1000, need, len(m), 0, d, 0, origin, 0)
        data += m + bytes(need - 20 - len(m))
    hdr = struct.pack(">12I", 0x4F4D4C47, 3, size, 64, D, len(msgs), len(data), 0, 1, 0, 1, 1) + bytes(16)
    open(path + ".tmp", "wb").write(hdr + bytes(data) + bytes(D - len(data)))
    os.rename(path + ".tmp", path)


def omci_msg(tid, mt, cls, inst, content=b""):
    return struct.pack(">HBBHH", tid, mt, 0x0a, cls, inst) + (content + bytes(36))[:36] + bytes(4)


def paced(dev, elements, timeout=60.0):
    """send every element without ever overflowing the handle's FIFO (an overflow would trip the daemon's pause): each waits for
    room. Returns how many were delivered."""
    end, n = time.time() + timeout, 0
    for e in elements:
        while time.time() < end:
            with dev.lock:
                room = dev.conn is not None and dev.mask and dev.used + cost(e) <= dev.capacity()
            if room:
                break
            time.sleep(0.005)
        n += bool(dev.send(e))
    return n


def frozen(rec):
    """a drop record minus what ngd_drop renders from the clocks at each write (ngd_drop.h: wall times = mono + the offset NOW,
    clock_moved_ms = that offset minus the record's own): the part a closed record must never change"""
    if isinstance(rec, dict):
        return {k: frozen(v) for k, v in rec.items() if not (k.startswith("wall") and k != "wall_off_ms") and k != "clock_moved_ms"}
    if isinstance(rec, list):
        return [frozen(v) for v in rec]
    return rec


def scen_drops(top, binary, keep):
    """TASKS #701 (W1097): a replayed drop through the FAKE driver — the OLT's Deactivate_ONU-ID x3 and O5 -> O2, the host link
    down, the re-ranging of this ONU and of a neighbour, the OLT's MIB resets in omcid's log — leaves ONE frozen record in
    drops.json (schema-valid, no serial or credential byte in it); a burst of ring traffic many times every ring's size does not
    move it; a daemon restart keeps it; under the memory floor the document waits and comes once memory is back. (The sandbox
    build runs the windows on a short scale: ngd_drop.h NGD_SANDBOX.)"""
    t = Tree(top, "ev_drops", binary)
    onu, _ = t.dev("onu0", pstate=(5, 4, 1)), t.dev("optic0")
    os.makedirs(t.p("proc"))
    open(t.p("etc/drops_s5.test"), "w").write("1\n")           # the sandbox build's 5-s read runs only with it (ngd_live_sys.c)
    meminfo = lambda kb: open(t.p("proc/meminfo"), "w").write("MemTotal: 58464 kB\nMemFree: 9000 kB\nMemAvailable: %d kB\n" % kb)
    meminfo(30000)
    t.start()
    t.dump(lambda s: s.get("onu", {}).get("subscribed"))
    doc = lambda: (lambda b: json.loads(b) if b else None)(t.raw(DROPS))
    d0 = wait_for(doc, 6)
    check("drops.document_at_start", bool(d0) and (d0.get("drops") or {}).get("records") == [] and
          not status_check.validate_text(t.raw(DROPS).decode("latin1"), "drops", ["NOCANARYYET"]), d0)
    onu.send(ploam("us", 7, 0x01, SN + b"\x00\x05"))            # our Serial_Number_ONU: the reference for target=self
    onu.send(ploam("us", 7, 0x02, PW))                          # the Password (a credential): never in a record
    time.sleep(2.0)                                             # 5-s samples (0.5 s here) before the drop
    log, t0 = t.p("var/run/omci-ng/omci.log"), time.monotonic()
    msgs = [(0, t0 - 0.5, 3, omci_msg(0x2000, 0x49, 256, 0, b"\xff\xf0")), (1, t0 - 0.5, 1, omci_msg(0x2000, 0x29, 256, 0, b"\x00\xff\xf0"))]
    olog_write(log, msgs)
    for _ in range(3):
        onu.send(ploam("ds", 7, 0x05))                          # THE CAUSE: Deactivate_ONU-ID x3 to ONU-ID 7
    onu.send(el(3, w(2, 5, 1000)))                              # O5 -> O2
    onu.send(el(13, w(0, 1, 0, 5, 1)))                          # the host link follows (up -> down)
    time.sleep(0.4)
    for k in range(3):
        onu.send(ploam("ds", 255, 0x03, bytes([7]) + SN))       # Assign_ONU-ID: ours
    for k in range(5):
        onu.send(ploam("ds", 255, 0x03, bytes([14]) + NEIGHBOUR))   # and a neighbour's
    onu.send(el(3, w(3, 2, 1100)))
    onu.send(el(3, w(4, 3, 1200)))
    onu.send(el(3, w(5, 4, 1300)))
    onu.send(el(13, w(0, 0, 1, 5, 1)))
    t1 = time.monotonic()
    msgs += [(0, t1, 3, omci_msg(0x3000 + r, 0x4f, 2, 0)) for r in range(2)] + [(1, t1, 1, omci_msg(0x3000 + r, 0x2f, 2, 0)) for r in range(2)]
    msgs += [(k & 1, t1 + 0.01 * k, 3 if not k & 1 else 1, omci_msg(0x3100 + k // 2, 0x4e if not k & 1 else 0x2e, 2, 0)) for k in range(40)]
    olog_write(log, msgs)
    closed = lambda d: d and (d.get("drops") or {}).get("records") and d["drops"]["records"][0].get("state") == "closed"
    end = time.time() + 20
    while time.time() < end and not closed(doc()):
        t.proc.send_signal(signal.SIGUSR1)
        time.sleep(0.5)
    d = doc() or {}
    raw = t.raw(DROPS) or b""
    recs = (d.get("drops") or {}).get("records") or [{}]
    r = recs[0]
    pl = r.get("ploam") or []
    names = [e.get("name") for e in pl]
    check("drops.one_record_closed", closed(d) and len(recs) == 1 and r.get("trigger") == "o5_exit" and r.get("from") == 5 and
          r.get("to") == 2 and r.get("exits") == 1 and r.get("link_drops") == 1, {k: r.get(k) for k in ("state", "trigger", "exits", "link_drops")})
    errs = status_check.validate_text(raw.decode("latin1"), "drops", [PW.decode()])
    check("drops.schema_valid_no_password", not errs, "; ".join(errs[:3]))
    check("drops.cause_and_both_ways", any(e.get("name") == "Deactivate_ONU-ID" and e.get("count") == 3 and e.get("onu_id") == 7
                                          for e in pl) and any(e.get("dir") == "us" for e in pl), names)
    check("drops.self_and_neighbour_maker_only",
          any(e.get("info") == "assign=7 target=self" and e.get("maker") == "HWTC" for e in pl) and
          any(e.get("info") == "target=other neighbour=A" and e.get("maker") == "NBRX" for e in pl) and
          b"assign=14" not in raw and
          not any(f in raw for f in leak_forms(SN[4:]) + leak_forms(NEIGHBOUR[4:]) + leak_forms(PW)), names)
    om = r.get("omci") or []
    check("drops.omci_window", any(e.get("action_name") == "Get" and e.get("cls") == 256 for e in om) and
          sum(e.get("action_name") == "MIB reset" for e in om) == 4 and
          any(e.get("action_name") == "MIB upload next" and e.get("count") == 20 for e in om), om[:3])
    s5 = (r.get("samples_5s") or {}).get("mono_ms") or []
    check("drops.samples_and_wall", len(s5) >= 6 and r.get("wall") and
          any(e.get("state") == 2 and e.get("previous") == 5 and e.get("wall") for e in r.get("timeline") or []),
          (len(s5), r.get("wall")))
    before = json.dumps(frozen(r), sort_keys=True)
    # a burst of ring traffic many times every ring's size, no trigger (link coming UP only; alarms set / cleared)
    burst = []
    for i in range(1500):
        burst.append(ploam("ds", 7, 0x0a, bytes([i >> 4 & 0xff, (i & 15) << 4, 1])))   # Assign_Alloc-ID / Encrypted_Port-ID
        burst.append(ploam("ds", 7, 0x08, bytes([1, i >> 4 & 0xff, (i & 15) << 4])))   # alternating: no run merges them
        if i % 10 == 0:
            burst += [el(13, w(1, 0, 1, 5, 1)), el(18, w(0, 1)), el(18, w(0, 0)), el(6, b"\x00\x01")]
    sent = paced(onu, burst)
    s = t.dump(lambda s: (s.get("lost") or {}).get("ploam", 0) > 1000, 30)
    d = doc() or {}
    recs = (d.get("drops") or {}).get("records") or [{}]
    check("drops.burst_went_through_the_rings", sent == len(burst) and (s.get("lost") or {}).get("ploam", 0) > 1000 and
          (s.get("lost") or {}).get("link", 0) > 100, (sent, len(burst), s.get("lost")))
    b0, r1 = json.loads(before), frozen(recs[0])
    changed = sorted(k for k in set(b0) | set(r1) if b0.get(k) != r1.get(k))
    check("drops.record_unchanged_by_the_burst", len(recs) == 1 and json.dumps(r1, sort_keys=True) == before,
          (len(recs), (d.get("drops") or {}).get("recorded"),
           {k: (str(b0.get(k))[:160], str(r1.get(k))[:160]) for k in changed}))
    # a restart: the store is kept (drops.bin), the record with it
    t.stop_daemon()
    t.start()
    d = wait_for(lambda: (lambda x: x if x and (x.get("drops") or {}).get("restarts") == 1 else None)(doc()), 8) or {}
    recs = (d.get("drops") or {}).get("records") or [{}]
    check("drops.restart_keeps_the_record", len(recs) == 1 and json.dumps(frozen(recs[0]), sort_keys=True) == before,
          ((d.get("drops") or {}).get("restarts"), len(recs)))
    # TASKS #786: the neighbours' pseudonyms outlive the restart (NGD_NB_PATH, 0600): after it a NEW module seen FIRST is B and
    # the module seen before is still A (a table restarted empty would name them A, B in this order) — and the table holds no
    # serial byte (only keyed digests)
    onu.send(ploam("ds", 255, 0x03, bytes([16]) + NEIGHBOUR2))
    onu.send(ploam("ds", 255, 0x03, bytes([15]) + NEIGHBOUR))
    nb_infos = lambda x: [e.get("info") for e in (x or {}).get("ploam") or [] if "neighbour=" in (e.get("info") or "")]
    ev = wait_for(lambda: (lambda x: x if len(nb_infos(x)) >= 2 else None)(t.sec()), 8) or {}
    infos = nb_infos(ev)                                        # newest first: NEIGHBOUR's, then NEIGHBOUR2's
    nbp = t.p("var/run/omci-ng/.neighbours")
    nbraw = open(nbp, "rb").read() if os.path.isfile(nbp) else b""
    check("drops.neighbour_names_outlive_a_restart",
          len(infos) >= 2 and infos[0].endswith(" neighbour=A") and infos[1].endswith(" neighbour=B") and
          not any("assign=15" in i or "assign=16" in i for i in infos) and len(nbraw) > 0 and
          (os.stat(nbp).st_mode & 0o777) == 0o600 and
          not any(f in nbraw for f in leak_forms(NEIGHBOUR[4:]) + leak_forms(NEIGHBOUR2[4:]) + [b"NBRX", b"QYVW"]),
          (infos, len(nbraw)))
    # the floor: under it a new record is not published (it waits in the store), above it it is
    meminfo(5000)
    time.sleep(1.5)
    onu.send(el(13, w(0, 3, 0, 5, 1)))                          # the host link goes down: a second record
    s = wait_for(lambda: (lambda x: x if any(e.get("kind") == "link" and e.get("old") == 3 for e in (x.get("link") or [])) else None)(t.sec()), 8)
    time.sleep(1.0)
    d = doc() or {}
    held = len((d.get("drops") or {}).get("records") or []) == 1
    meminfo(30000)
    d2 = wait_for(lambda: (lambda x: x if len((x.get("drops") or {}).get("records") or []) == 2 else None)(doc() or {}), 10) or {}
    r2 = ((d2.get("drops") or {}).get("records") or [{}, {}])[-1]
    check("drops.floor_holds_the_document_then_publishes", bool(s) and held and r2.get("trigger") == "host_link_down" and
          r2.get("from") == 3 and (d2.get("drops") or {}).get("memory_low") is False, (bool(s), held, r2.get("trigger")))
    t.stop()


SCEN = {"ev_basic": scen_basic, "ev_seed": scen_seed, "ev_bad": scen_bad, "ev_ovf_cap": scen_ovf_cap, "ev_rings": scen_rings,
        "ev_missing": scen_missing, "ev_enable_fail": scen_enable_fail, "ev_gone": scen_gone, "ev_throttle": scen_throttle,
        "ev_stall": scen_stall, "ev_blocked": scen_blocked, "ev_guard_fail": scen_guard_fail, "ev_burst": scen_burst, "ev_guard_life": scen_guard_life, "ev_kept": scen_kept,
        "ev_slow_wake": scen_slow_wake, "ev_guard_race": scen_guard_race, "ev_lazy": scen_lazy, "ev_api": scen_api,
        "ev_drops": scen_drops}
# seconds per scenario, measured one per process 2026-10-01 (sbx_par.py starts the long ones first; order only)
EST = {"ev_throttle": 14, "ev_lazy": 24, "ev_slow_wake": 12, "ev_seed": 8, "ev_bad": 11, "ev_missing": 9, "ev_stall": 8, "ev_blocked": 12, "ev_guard_fail": 16, "ev_enable_fail": 8, "ev_guard_life": 8,
       "ev_ovf_cap": 7, "ev_gone": 3, "ev_burst": 2, "ev_guard_race": 12, "ev_api": 25, "ev_drops": 40}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--root", required=True)
    ap.add_argument("--bin", required=True)
    ap.add_argument("--scen", default="all")
    ap.add_argument("--keep-status")
    ap.add_argument("--worker", action="store_true", help=argparse.SUPPRESS)   # sbx_par.py: one scenario, its result line
    a = ap.parse_args()
    top = os.path.realpath(a.root)
    binary = os.path.realpath(a.bin)                  # before any scenario chdir()s into its tree
    keep = os.path.realpath(a.keep_status) if a.keep_status else None
    if not os.path.isdir(top) or (os.listdir(top) and not a.worker) or top.count("/") < 3:
        print("events_sbx: BROKEN PROBE: --root must be an existing EMPTY absolute dir: %s" % top); return 2
    names = list(SCEN) if a.scen == "all" else a.scen.split(",")
    for n in names:
        if n not in SCEN:
            print("events_sbx: unknown scenario %s" % n); return 2
    U.ensure_userns(top)                          # TASKS #632 N2.7: ubusd, the daemon and this harness as one uid 0 (W1144: top a tmpfs)
    # TASKS #512: every scenario in its own process (sbx_par.py), output replayed in scenario order
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    import sbx_par
    par = None if a.worker else sbx_par.run(__file__, sbx_par.units(names, {}), lambda n, k: ["--root", top, "--bin", binary,
                                            "--scen", n] + (["--keep-status", keep] if keep else []), est=EST, label="events_sbx")
    if par is not None:
        rc = sbx_par.replay(par, PASSES, FAILS)
        if rc is not None:
            return rc
    for n in ([] if par is not None else names):
        print("== %s" % n)
        SCEN[n](top, binary, keep if n == "ev_basic" else None)
    if a.worker:
        sbx_par.worker_result(PASSES, FAILS)
        return 0
    print("events_sbx: %d passed, %d failed%s" % (len(PASSES), len(FAILS), (": " + ", ".join(FAILS)) if FAILS else ""))
    if not PASSES and not FAILS:
        print("events_sbx: BROKEN PROBE: nothing asserted"); return 2
    return 1 if FAILS else 0


if __name__ == "__main__":        # live_sbx.py (TASKS #498) imports the fake driver and the tree from here
    sys.exit(main())
