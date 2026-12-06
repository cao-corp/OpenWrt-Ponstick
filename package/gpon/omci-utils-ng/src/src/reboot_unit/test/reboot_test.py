#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""reboot_test.py — the ONE reboot mechanism of omci-utils-ng (src/common/omng_reboot.{h,c}, TASKS #543 W637), with every
reset primitive stubbed. Run by `make test-reboot` (--no-mutants: the cases and the static gate) and `make test-reboot-mutants`
(the same, then every --mutant).

THE SEQUENCE (build/mips/reboot_unit_test = the applet + omng_reboot.c compiled with -DOMNG_REBOOT_TEST_HOOKS, under qemu):
`ubus` and `reboot` are host shell stubs in <case>/bin that append "<time> <argv>" to <case>/events, the sysrq trigger is
the regular file <case>/sysrq, the kernel log the regular file <case>/kmsg (TASKS #661), syslog goes to a datagram socket
this script listens on, one "second" is --tick-ms 50 ms.
Cases (each asserts the stub calls IN ORDER, what reached the trigger and when, and the log):
  normal       detached (the command returns before the delay is over, stdout closed), then: the reason logged, ONE
               kernel-log line "omci-ng: reboot requested by <who>: <why>" (priority 5) written BEFORE procd's
               watchdog feeding is stopped FIRST among the programs, ONE clean `reboot` (no -f), sysrq-b >= 20 "seconds" after it
  ubus_fail    ubus exits 4: logged, `reboot` and sysrq-b all the same
  ubus_offline procd answers status "offline" (no watchdog open): logged, the rest the same
  reboot_fail  `reboot` exits 1: logged, sysrq-b all the same
  halt         the `reboot` stub kills its parent, as procd's halt stage does: NO sysrq-b
  delay        --delay 10: nothing before 10 "seconds"
  usage        no --why / a bad --delay: rc 2, nothing run
  kmsg_odd     no kernel log (the file absent): logged, the reboot all the same; a reason with a newline is ONE record
  no_hooks     the test build without OMNG_REBOOT_BIN / OMNG_REBOOT_SYSRQ / OMNG_REBOOT_KMSG / OMNG_REBOOT_PERSONA_DOC never runs
               a program, writes a trigger or the kernel log, or leaves the line
  leave_on     TASKS #688 (step 2c): omcid's document's row dying_gasp says on (W1334 part R1: the row of persona.cells[],
               its in_force.value) — and leave_nodoc / leave_norow / leave_bad: no document, a document without the row, a
               cut document = on, the reason ONE syslog line
               -> the leave is attempted (here /dev/onu0 cannot be opened, as on the host: said so) and its outcome is a
               SECOND kernel-log line after the requester's; every other case's document says false (ma5671a_own,
               7.5.1: nothing done, nothing said). The leave's own decision table is make test-line's.
MUTANTS (built by tool.mk from omng_reboot.c minus ONE line): m1 = the watchdog stop removed, m2 = sysrq-b removed, m3 = the
kernel-log line removed, m4 = step 2c (the line leave, TASKS #688) removed — each must FAIL the `normal` case (m4: the
`leave` case) (a test that cannot fail is not a test).
REASONS (static, TASKS #661): each caller's plain reason text, and the line's format, are in the program that calls the helper
(omng: monitor ×5, config_onu, unit_env, the EEPROM monitor inside the omci_ngd applet; omcid: its `omng reboot_unit` argv).
CALL SITES (static, the shipped program unstripped — omng.full; omci_ngd is one of its applets since TASKS #663 —,
llvm-objdump-18): omng_reboot_start is defined ONCE and called from config_onu's cmd_reboot_delay, the monitor's reboot_now, the
applet's main and unit_env's do_reset; the monitor's reboot_now also reaches omng_reboot_run (its in-process fallback). The EEPROM
monitor's sio_reboot (defined ONCE: the sfp_i2c verbs and the monitor in omci_ngd share it) calls NEITHER: it runs inside
omci_ngd, a threaded daemon that never forks (TASKS #673), so it spawns `omng reboot_unit --who sfp_i2c`, as omcid does.
W1441 part FL: the release omng is linked as ONE optimisation unit, which inlines sio_reboot (one caller) — so the property is
held over the whole program too: the functions calling omng_reboot_start / omng_reboot_run are EXACTLY the four callers above,
none else (the EEPROM monitor's spawn included, wherever its body lies); where sio_reboot is a symbol (an LTO=0 build) it calls
neither and is defined once, where it is not its spawn's own text is in the program.
sfp_i2c's old sio_kill (kill(1, SIGTERM)) is gone from both.
⚠ LIMITATIONS: procd, the watchdog driver and the kernel's sysrq are not exercised (no unit); the qemu run measures the
ORDER and the timing of OUR calls. The call-site gate names static functions: GCC inlining one moves the call into its caller
(the gate then names the function it found instead — update it from that message).
⛔ Refuses to run as root (BROKEN PROBE): the test build would still never reach the host's reboot, but nothing here needs it.

usage: reboot_test.py --bin <reboot_unit_test> [--mutant NAME=PATH ...] --omng <omng> --omcid <omcid>
                      --applet <build/mips/reboot_unit> --nm <cross nm> --top <omci-utils-ng> --qemu <qemu-mips-static> --work <dir>
rc 0 PASS · 1 a case failed · 2 BROKEN PROBE
"""
import argparse, os, shutil, socket, subprocess, sys, tempfile, threading, time

TICK = 50                      # ms per "second"
GRACE = 20                     # OMNG_REBOOT_SYSRQ_AFTER_S
UBUS_STOP = 'ubus -t 5 call system watchdog {"stop":true}'
STOPPED = '{\n\t"status": "stopped",\n\t"timeout": 30,\n\t"frequency": 5,\n\t"magicclose": false\n}\n'


SOCKDIR = None


class Case:
    def __init__(self, work, name):
        self.d = os.path.join(work, name)
        os.makedirs(os.path.join(self.d, "bin"))
        self.ev = os.path.join(self.d, "events")
        self.sysrq = os.path.join(self.d, "sysrq")
        self.kmsg = os.path.join(self.d, "kmsg")
        self.doc = os.path.join(self.d, "persona.json")   # TASKS #688: omcid's published Dying_Gasp decision (step 2c; W1408:
                                                          # the identity document, persona.json)
        open(self.ev, "w").close()
        open(self.sysrq, "w").close()
        open(self.kmsg, "w").close()
        with open(self.doc, "w") as f:
            f.write(persona_doc("off"))
        for n in ("ubus", "reboot"):
            p = os.path.join(self.d, "bin", n)
            with open(p, "w") as f:
                f.write('#!/bin/sh\nD=%s\nprintf "%%s %%s\\n" "$(date +%%s.%%N)" "%s $*" >> "$D/events"\n' % (self.d, n))
                f.write('[ -f "$D/%s.out" ] && cat "$D/%s.out"\n' % (n, n))
                if n == "reboot":
                    f.write('[ -f "$D/reboot.kill" ] && kill -9 $PPID\n')
                f.write('rc=0; [ -f "$D/%s.rc" ] && rc=$(cat "$D/%s.rc")\nexit $rc\n' % (n, n))
            os.chmod(p, 0o755)
        self.put("ubus.out", STOPPED)
        self.sock = os.path.join(SOCKDIR, name + ".sock")   # a short path: sun_path holds 108 bytes
        self.logs = []
        self.s = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)
        self.s.bind(self.sock)
        self.s.settimeout(0.1)
        self.stop = False
        self.th = threading.Thread(target=self._rx, daemon=True)
        self.th.start()

    def put(self, n, v):
        with open(os.path.join(self.d, n), "w") as f:
            f.write(v)

    def _rx(self):
        while not self.stop:
            try:
                b = self.s.recv(2048)
            except socket.timeout:
                continue
            except OSError:
                return
            self.logs.append((time.time(), b.decode("latin1")))

    def close(self):
        self.stop = True
        self.th.join()
        self.s.close()

    def events(self):
        out = []
        for l in open(self.ev).read().splitlines():
            t, _, rest = l.partition(" ")
            out.append((float(t), rest))
        return out

    def msgs(self):
        return [m.split(": ", 1)[1] if ": " in m else m for _, m in self.logs]


def run(a, binary, c, args, env_extra=None, hooks=True):
    env = {"PATH": "/usr/bin:/bin", "QEMU_CPU": os.environ.get("QEMU_CPU", "34Kf"), "OMNG_REBOOT_LOG": c.sock}
    if hooks:
        env.update({"OMNG_REBOOT_BIN": os.path.join(c.d, "bin"), "OMNG_REBOOT_SYSRQ": c.sysrq, "OMNG_REBOOT_KMSG": c.kmsg,
                    "OMNG_REBOOT_PERSONA_DOC": c.doc})
    env.update(env_extra or {})
    t0 = time.time()
    p = subprocess.run([a.qemu, binary] + args, capture_output=True, text=True, env=env, timeout=30)
    return p, t0, time.time() - t0


def settle(c, until, timeout=60.0):
    """wait for a STATE (returns as soon as it holds). W817: the detached process needs ~25 ticks + its qemu stubs; at
    12 real s a loaded host (the whole suite + the monitor mutants in parallel) failed `ubus_fail: sysrq-b all the same`
    once — the wait ran out, the sequence had not. A positive wait costs nothing when it holds, so its bound is generous;
    a timeout is named (SETTLE TIMEOUT) instead of surfacing as a missing sysrq-b."""
    end = time.time() + timeout
    while time.time() < end:
        if until(c):
            return True
        time.sleep(0.05)
    FAILS.append("%s: SETTLE TIMEOUT — the state was not reached in %.0f real s (a stuck sequence, or a host too slow)"
                 % (os.path.basename(c.d), timeout))
    return False


def done(c):
    return any("still up after sysrq-b" in m for m in c.msgs())


FAILS = []


def expect(case, cond, what):
    if not cond:
        FAILS.append("%s: %s" % (case, what))
    return cond


def seq(c):
    return [e for _, e in c.events()]


def persona_doc(value, row=True):
    """omcid's identity document in its renderer's form (W1334 part R1: the decision is the row dying_gasp of persona.cells[],
    its in_force.value; the row before it is another cell's)"""
    cells = '{"id":"vendor_id","model":{"class":"diagnostic","value":"HWTC"},"owner":null,"in_force":{"class":"diagnostic",' \
            '"value":"HWTC","hex":"48575443","from":"model"},"same":null,"runs":null}'
    if row:
        cells += ',{"id":"dying_gasp","model":{"class":"diagnostic","value":"on","hex":null,"state":"value","source":"module",' \
                 '"words":"Announce it","inferred":null},"owner":null,"in_force":{"class":"diagnostic","value":"%s","hex":null,' \
                 '"from":"model"},"same":null,"runs":null}' % value
    return ('{"schema":"omci-ng/1","tool":"omcid","version":"t","pid":3,"persona":{"name":"x","cells":[%s],"facts":[]},'
            '"uptime_s":1,"updated_s":2}\n' % cells)


def case_leave(a, binary, prefix="", record=True):
    """TASKS #688: step 2c follows the decision omcid published (the row dying_gasp, W1334 part R1); none published = on, its
    reason ONE syslog line. Returns this case's failures (mutant m4, step 2c removed, is judged on it)"""
    before = len(FAILS)
    full = persona_doc("on")
    for name, doc, why in ((prefix + "leave_on", full, None), (prefix + "leave_nodoc", None, "there is no identity document"),
                           (prefix + "leave_norow", persona_doc("on", row=False), "holds no Dying Gasp setting"),
                           (prefix + "leave_bad", full[:len(full) // 2], "not a whole JSON text")):
        c = Case(a.work, name)
        if doc is None:
            os.unlink(c.doc)
        else:
            c.put("persona.json", doc)
        p, _, _ = run(a, binary, c, ["--why", "x", "--who", "t", "--tick-ms", str(TICK)])
        settle(c, done)
        c.close()
        km = open(c.kmsg).read()
        expect(name, km == "<5>omci-ng: reboot requested by t: x\n<5>omci-ng: before the reboot: no Dying_Gasp (the PON "
               "state could not be read), the PON line left on\n", "the leave tried, its outcome in the kernel log (%r)" % km)
        expect(name, any(m.startswith("t: line leave (reboot): /dev/onu0 cannot be opened") for m in c.msgs()) and
               len(seq(c)) == 2 and open(c.sysrq).read() == "b", "said so in syslog, the reboot all the same (%s)" % c.msgs())
        said = [m for m in c.msgs() if "Dying Gasp is announced" in m]
        expect(name, (len(said) == 1 and why in said[0]) if why else not said,
               "no decision: its reason in ONE syslog line; a decision: none (%s)" % said)
    c = Case(a.work, prefix + "leave_off")
    p, _, _ = run(a, binary, c, ["--why", "x", "--who", "t", "--tick-ms", str(TICK)])
    settle(c, done)
    c.close()
    expect(prefix + "leave_off", open(c.kmsg).read() == "<5>omci-ng: reboot requested by t: x\n" and
           not any("line leave" in m or "Dying Gasp" in m for m in c.msgs()),
           "the row dying_gasp off: nothing done, nothing said (%s)" % c.msgs())
    got = FAILS[before:]
    if not record:
        del FAILS[before:]
    return got


def case_normal(a, binary, name="normal", record=True):
    """returns the list of failures of this case (used by the mutants too)"""
    before = len(FAILS)
    c = Case(a.work, name)
    p, t0, el = run(a, binary, c, ["--why", "test reason", "--who", "t", "--tick-ms", str(TICK), "--delay", "20"])
    expect(name, p.returncode == 0 and p.stdout == "", "rc 0, nothing printed (rc %d, %r)" % (p.returncode, p.stdout))
    expect(name, el < 20 * TICK / 1000.0 and not seq(c), "detached: returned in %.2f s, before the 20-s delay, nothing run yet "
           "(events %s)" % (el, seq(c)))
    settle(c, done)
    c.close()
    ev = c.events()
    expect(name, [e for _, e in ev] == [UBUS_STOP, "reboot "] or [e for _, e in ev] == [UBUS_STOP, "reboot"],
           "watchdog stop FIRST, then ONE clean reboot (%s)" % [e for _, e in ev])
    sq = open(c.sysrq).read()
    expect(name, sq == "b", "sysrq-b written (%r)" % sq)
    km = open(c.kmsg).read()
    expect(name, km == "<5>omci-ng: reboot requested by t: test reason\n", "TASKS #661: ONE kernel-log line naming the requester "
           "(%r)" % km)
    if km and ev:
        expect(name, os.stat(c.kmsg).st_mtime <= ev[0][0] + 0.01, "the kernel-log line comes before the watchdog stop")
    if len(ev) == 2 and sq == "b":
        ts = os.stat(c.sysrq).st_mtime
        expect(name, ts - ev[1][0] >= GRACE * TICK / 1000.0 * 0.9, "sysrq-b %.2f s after reboot (>= %d ticks)" % (ts - ev[1][0], GRACE))
        expect(name, ev[0][0] - t0 >= 20 * TICK / 1000.0 * 0.9, "the delay: watchdog stop %.2f s after the start" % (ev[0][0] - t0))
    m = c.msgs()
    want = ["t: rebooting (test reason)", "t: reboot: watchdog feeding stopped",
            "t: reboot: the clean reboot did not complete within 20 s: sysrq-b", "t: reboot: the unit is still up after sysrq-b"]
    idx = [next((i for i, x in enumerate(m) if x.startswith(w)), None) for w in want]
    expect(name, None not in idx and idx == sorted(idx), "log lines in order %s (got %s)" % (idx, m))
    return FAILS[before:] if not record else None


def case_simple(a, name, setup, check, args=None):
    c = Case(a.work, name)
    setup(c)
    p, _, _ = run(a, a.bin, c, args or ["--why", "x", "--who", "t", "--tick-ms", str(TICK)])
    expect(name, p.returncode == 0, "rc 0 (rc %d, %s)" % (p.returncode, p.stderr.strip()))
    settle(c, done)
    c.close()
    check(name, c)


def main():
    ap = argparse.ArgumentParser()
    for o in ("--bin", "--omng", "--omcid", "--applet", "--nm", "--top", "--qemu", "--work"):
        ap.add_argument(o, required=True)
    ap.add_argument("--mutant", action="append", default=[])
    ap.add_argument("--no-mutants", action="store_true", help="the cases only: no --mutant is asked for (the behaviour row)")
    a = ap.parse_args()
    if os.geteuid() == 0:
        print("reboot_test: BROKEN PROBE: refusing to run as root"); return 2
    for f in (a.bin, a.omng, a.omng + ".full", a.omcid):
        if not os.path.isfile(f):
            print("reboot_test: BROKEN PROBE: %s missing" % f); return 2
    if not shutil.which(a.qemu):
        print("reboot_test: BROKEN PROBE: no %s" % a.qemu); return 2
    if os.path.exists(a.work):
        shutil.rmtree(a.work)
    os.makedirs(a.work)
    a.work = os.path.realpath(a.work)
    global SOCKDIR
    SOCKDIR = tempfile.mkdtemp(prefix="omng_rbt.")
    try:
        return body(a)
    finally:
        shutil.rmtree(SOCKDIR, ignore_errors=True)


def body(a):

    case_normal(a, a.bin)

    case_simple(a, "ubus_fail", lambda c: (c.put("ubus.rc", "4"), c.put("ubus.out", "")), lambda n, c: (
        expect(n, seq(c) == [UBUS_STOP, "reboot "] or seq(c) == [UBUS_STOP, "reboot"], "stop tried, then reboot (%s)" % seq(c)),
        expect(n, open(c.sysrq).read() == "b", "sysrq-b all the same"),
        expect(n, any("could not stop procd's watchdog feeding (ubus exit 4)" in m for m in c.msgs()), "logged (%s)" % c.msgs())))
    case_simple(a, "ubus_offline", lambda c: c.put("ubus.out", '{\n\t"status": "offline",\n\t"timeout": 30\n}\n'), lambda n, c: (
        expect(n, len(seq(c)) == 2 and open(c.sysrq).read() == "b", "reboot + sysrq-b (%s)" % seq(c)),
        expect(n, any("procd's watchdog is not running (offline)" in m for m in c.msgs()), "logged (%s)" % c.msgs())))
    case_simple(a, "reboot_fail", lambda c: c.put("reboot.rc", "1"), lambda n, c: (
        expect(n, len(seq(c)) == 2 and open(c.sysrq).read() == "b", "sysrq-b after a failed reboot (%s)" % seq(c)),
        expect(n, any("`reboot` failed (1)" in m for m in c.msgs()), "logged (%s)" % c.msgs())))

    # halt: the `reboot` stub kills its parent (the reset process), as procd's halt stage would — no sysrq-b may follow
    c = Case(a.work, "halt")
    c.put("reboot.kill", "")
    p, _, _ = run(a, a.bin, c, ["--why", "x", "--who", "t", "--tick-ms", str(TICK)])
    settle(c, lambda cc: len(seq(cc)) >= 2)
    time.sleep((GRACE + 10) * TICK / 1000.0)
    c.close()
    expect("halt", p.returncode == 0 and len(seq(c)) == 2, "stop + reboot (%s)" % seq(c))
    expect("halt", open(c.sysrq).read() == "" and not any("sysrq" in m for m in c.msgs()), "NO sysrq-b once killed (%r)" %
           open(c.sysrq).read())

    # delay is case_normal's --delay 20; usage
    for name, args in (("usage_nowhy", ["--who", "t"]), ("usage_delay", ["--why", "x", "--delay", "x"]),
                       ("usage_empty", []), ("usage_unknown", ["--why", "x", "-f"])):
        c = Case(a.work, name)
        p, _, _ = run(a, a.bin, c, args)
        time.sleep(0.3)
        c.close()
        expect(name, p.returncode == 2 and "usage: omng reboot_unit" in p.stderr and not seq(c) and open(c.sysrq).read() == "",
               "rc 2 + usage, nothing run (rc %d)" % p.returncode)

    # TASKS #661: no kernel log -> logged, the reboot all the same; a newline in the reason stays inside ONE record
    c = Case(a.work, "kmsg_odd")
    os.unlink(c.kmsg)
    p, _, _ = run(a, a.bin, c, ["--why", "x", "--who", "t", "--tick-ms", str(TICK)])
    settle(c, done)
    c.close()
    expect("kmsg_odd", len(seq(c)) == 2 and open(c.sysrq).read() == "b" and not os.path.exists(c.kmsg),
           "no kernel log: reboot + sysrq-b all the same, nothing created (%s)" % seq(c))
    expect("kmsg_odd", any("the requester could not be written to the kernel log" in m for m in c.msgs()), "logged (%s)" % c.msgs())
    c = Case(a.work, "kmsg_nl")
    p, _, _ = run(a, a.bin, c, ["--why", "two\nlines", "--who", "t", "--tick-ms", str(TICK)])
    settle(c, done)
    c.close()
    expect("kmsg_nl", open(c.kmsg).read() == "<5>omci-ng: reboot requested by t: two lines\n", "one record (%r)" % open(c.kmsg).read())

    # the test build without its hook variables never runs a program nor writes a trigger
    c = Case(a.work, "no_hooks")
    p, _, _ = run(a, a.bin, c, ["--why", "x", "--who", "t", "--tick-ms", str(TICK)], hooks=False)
    settle(c, done)
    c.close()
    expect("no_hooks", p.returncode == 0 and not seq(c) and open(c.sysrq).read() == "" and open(c.kmsg).read() == "",
           "nothing run (%s)" % seq(c))
    expect("no_hooks", sum("test build without OMNG_REBOOT_" in m for m in c.msgs()) == 5, "5 refusals logged (%s)" % c.msgs())

    case_leave(a, a.bin)

    # the applet in THE program: usage without --why (never run it with one: the shipped build has no hooks)
    r = subprocess.run([a.qemu, a.applet], capture_output=True, text=True, timeout=30,
                       env={"QEMU_CPU": os.environ.get("QEMU_CPU", "34Kf")})
    expect("applet", r.returncode == 2 and "usage: omng reboot_unit" in r.stderr, "the shipped applet: rc 2 + usage without "
           "--why (rc %d)" % r.returncode)

    # call sites in the shipped program: omng.full (the EEPROM monitor's home, the omci_ngd applet, since TASKS #663)
    def scan(elf):
        dis = subprocess.run(["llvm-objdump-18", "-d", elf], capture_output=True, text=True)
        if "Disassembly of section" not in dis.stdout:
            return None, None
        calls, fn = {}, None
        for l in dis.stdout.splitlines():
            if l.endswith(">:") and " <" in l:
                fn = l.split(" <", 1)[1][:-2]
            elif fn and ("<omng_reboot_start>" in l or "<omng_reboot_run>" in l) and ("\tjal\t" in l or "\tj\t" in l):
                calls.setdefault(fn, set()).add("start" if "<omng_reboot_start>" in l else "run")
        return calls, subprocess.run([a.nm, elf], capture_output=True, text=True).stdout.split()
    progs = {"omng": scan(a.omng + ".full")}
    for name, (calls, syms) in progs.items():
        if calls is None:
            print("reboot_test: BROKEN PROBE: no disassembly of %s's .full" % name); return 2
    # each caller in its program, and the function GCC may inline it into (a one-caller static): when the caller is no symbol of
    # the program, the call must sit in that parent (2026-10-25 r662: cmd_reboot_delay was inlined into omng_config_onu_main)
    want = {("omng", "cmd_reboot_delay"): ({"start"}, "omng_config_onu_main"), ("omng", "reboot_now"): ({"start", "run"}, None),
            ("omng", "omng_reboot_unit_main"): ({"start"}, None),
            ("omng", "do_reset"): ({"start", "run"}, "omng_unit_env_main")}
    callers = set()
    for (prog, f), (w, parent) in want.items():
        calls, syms = progs[prog]
        at = f if (f in syms or parent is None) else parent
        callers.add(at)
        expect("call_sites", w <= calls.get(at, set()), "%s: %s%s calls %s (callers found: %s)"
               % (prog, f, "" if at == f else " (inlined into %s)" % at, sorted(w), calls))
    # TASKS #673: the EEPROM monitor (a thread of omci_ngd) never runs the sequence in its own process — no fork of the daemon.
    # W1441 part FL: held over the whole program (no caller but the four), so it holds wherever the link put sio_reboot's body
    calls, syms = progs["omng"]
    # (the helper's own two functions excepted: omng_reboot_start reaches omng_reboot_run itself)
    found = set(calls) - {"omng_reboot_start", "omng_reboot_run"}
    expect("call_sites", found == callers, "omng: omng_reboot_start / omng_reboot_run are called from exactly %s "
           "(found %s)" % (sorted(callers), sorted(found)))
    if "sio_reboot" in syms:
        expect("call_sites", not calls.get("sio_reboot"), "omng: sio_reboot calls neither omng_reboot_start nor "
               "omng_reboot_run (it spawns `omng reboot_unit`; found %s)" % sorted(calls.get("sio_reboot", set())))
    else:
        expect("call_sites", b"the reboot command (omng reboot_unit)\0" in open(a.omng + ".full", "rb").read(),
               "omng: sio_reboot inlined (the whole-program link) and its spawn of `omng reboot_unit` in the program")
    for name, (calls, syms) in progs.items():
        expect("call_sites", syms.count("omng_reboot_start") == 1, "%s: omng_reboot_start defined once (%d)"
               % (name, syms.count("omng_reboot_start")))
        expect("call_sites", "sio_kill" not in syms, "%s: sfp_i2c's kill(1, SIGTERM) seam (sio_kill) is gone" % name)
    # TASKS #661: every caller hands the helper a PLAIN reason (the kernel-log line "reboot requested by <who>: <why>" is built
    # from it): each reason text is in its program, and omcid's `omng reboot_unit` argv names omcid and its reason
    reasons = {
        a.omng + ".full": [b"the PON link did not reach operation (O5) within the reboot wait (gpon.onu.tryreboot)",
                           b"the OMCI message queue from the driver overflowed (gpon.onu.fifo_overflow_action=reboot)",
                           b"the packet engine reported error %d (gpon.onu.cop_reboot)",
                           b"default settings restored after repeated losses of the fibre signal (gpon.onu.los_restore)",
                           b"omcid stopped handling the OLT's OMCI messages (gpon.onu.fifo_overflow_action=reboot)",
                           b"Reboot Once (gpon.onu.rebootdirect)", b"to apply the reset to defaults (unit_env reset --reboot)",
                           b"the host wrote the reboot command to the EEPROM (A2h byte 229)",
                           b"omci-ng: reboot requested by %s: %s"],
        a.omcid: [b"reboot_unit\0", b"the OLT sent an OMCI reboot command\0"],
    }
    for elf, want_s in reasons.items():
        blob = open(elf, "rb").read()
        miss = [w.decode() for w in want_s if w not in blob]
        expect("reasons", not miss, "%s: the reboot reasons in the program (missing: %s)" % (os.path.basename(elf), miss))

    # one way (TASKS #663): ONE program — the EEPROM monitor's reboot seam is defined once in omng (the sfp_i2c verbs and the
    # monitor in the omci_ngd applet share it), and no omci_ngd ELF of its own is beside omng
    # (W1441 part FL: 0 = inlined by the whole-program link, the clause above then holds it; never two)
    expect("call_sites", progs["omng"][1].count("sio_reboot") <= 1, "omng defines sio_reboot at most once (%d)" % progs["omng"][1].count("sio_reboot"))
    ngd = os.path.join(os.path.dirname(a.omng), "omci_ngd")
    expect("call_sites", os.path.islink(ngd) and os.readlink(ngd) == "omng", "%s is the omng applet symlink" % ngd)

    print("reboot_test: %d case failure(s)" % len(FAILS))
    for f in FAILS:
        print("  FAIL " + f)
    ok = not FAILS

    # mutants: each must FAIL the normal case (m4, step 2c removed: the leave case)
    if a.no_mutants and a.mutant:
        print("reboot_test: BROKEN PROBE: --no-mutants with --mutant"); return 2
    if a.no_mutants:
        print("reboot_test: %s (no mutants asked)" % ("PASS" if ok else "FAIL"))
        return 0 if ok else 1
    if not a.mutant:
        print("reboot_test: BROKEN PROBE: no mutant given"); return 2
    for m in a.mutant:
        name, _, path = m.partition("=")
        if not os.path.isfile(path):
            print("reboot_test: BROKEN PROBE: mutant %s missing" % path); return 2
        got = (case_leave(a, path, "mutant_" + name + "_", record=False) if name == "m4" else
               case_normal(a, path, "mutant_" + name, record=False))
        if got:
            print("reboot_test: mutant %s caught (%s)" % (name, got[0]))
        else:
            print("reboot_test: BROKEN PROBE: mutant %s NOT caught — the normal case cannot see it" % name); return 2
    print("reboot_test: %s" % ("PASS" if ok else "FAIL"))
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
