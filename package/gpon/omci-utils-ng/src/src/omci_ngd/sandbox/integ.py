#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""integ.py — omci_ngd (NGD_SANDBOX build) under qemu-mips-static, subscribed to a played omcid on the IMAGE's ubusd.

    integ.py --root <sandbox dir> --bin <omci_ngd.sbx> --scen all|name[,name...] [--keep-status <dir>]
    (env NGD_IMAGE_ROOT overrides the image rootfs whose ubusd runs; the daemon is static since TASKS #663: no loader)

Each scenario gets a FRESH tree <root>/<scenario>/ (etc/config/gpon, tmp/, bin/ubus = a stub that records any call — none is
expected) and its own daemon (cwd and $OMCI_NGD_ROOT = that tree; every path the daemon uses is relative to it) and its own ubusd
(<tree>/var/run/ubus/ubus.sock). TASKS #632 N2.7 (W828): what omcid tells the daemon is played by sbx_ubus.py — the object
`omcid` (a new object = a new omcid: its pid from omcid.json, read once) and its events (mib.reset, olt.identity; TASKS #672:
omci.provisioned / omci.refused / omci.stall / recipe.run / policy.loaded fed the deleted engine and are not subscribed). N2.3-N2.6 played omcid.json / recipe.json / rules.json and
the stats page (sbx_omcid.py, gone); before N2.3 lib_hook's datagrams. The detections themselves (the refusal signatures, the
silences, the set-up's quiet) are omcid's since N2.7: src/omcid/pol/test/pol_det_test.c. The refusal tally (#592, scenario `tally`
until N2.7) is omcid's omci_stats.json: ngd_test t_tally + api_xdiff.py `counters`.
The whole run is ONE user namespace (sbx_ubus.ensure_userns: ubusd lets uid 0 publish and subscribe), with --root a tmpfs
inside it (W1144: the unit's /var/run is one).
Every assertion is named; the mutation runner (test/mutate.py) keys on these names. rc 0 all pass, 1 a failure,
2 broken probe (the daemon never came up, a tool missing).

LIMITS: qemu-user translates the o32 syscalls to the HOST kernel — this proves code and ABI conventions, not that a
syscall exists on Linux 6.18 (check_syscalls.py is that gate; the bench is the final word). The events are written by this
harness in the shape omcid sends them (sbx_ubus.py); that omcid sends that shape is api_xdiff.py's `events` check, not this
file's.
"""
import argparse, json, os, re, signal, stat, struct, subprocess, sys, time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import sbx_ubus as U  # noqa: E402

STATE = "var/run/omci-ng/state"
# (TASKS #632 W832) the path and magic of lib_hook's stats page, gone from the image: scen_page lays an older image's page out
# to show the daemon neither reads nor touches it
STATS, JSONF = "var/run/omci-ng/stats", "var/run/omci-ng/ngd.json"
MAGIC_STATS = 0x4F4D4953
# src/common/status_check.py (the envelope + no-secrets validator): next to this tree, or — when test/mutate.py runs a
# copy of src/omci_ngd alone — under the omci-utils-ng directory it runs from (its cwd)
for _d in (os.path.join(HERE, "..", "..", "common"), os.path.join(os.getcwd(), "src", "common")):
    if os.path.isfile(os.path.join(_d, "status_check.py")):
        sys.path.insert(0, _d)
        break
import status_check  # noqa: E402
import sbx_reap  # noqa: E402  (TASKS #528)
# any call of `ubus` (none is expected since N2.3: the recipe runs are omcid's own)
STUB = "#!/bin/sh\nprintf '%s\\n' \"$*\" >> ./ubus.log\n"
# W1023: the one option this daemon reads is gpon.onu.omci_record (ngd.json trace.enabled with no log yet) — the config-reload
# checks below watch it; iopmask / mock_mibs (retired, TASKS #672 Part 2) are planted to show they are not read
GPON = ("config gpon 'onu'\n\toption omci_record '1'\n\toption iopmask '1'\n\toption mib_customized '1'\n\toption vendor_id 'HWTC'\n"
        "\toption ont_version 'CC4.A\\0\\0'\n\toption equipment_id 'MA5671A'\n\toption mock_mibs '292 334'\n")
# W1224: the members ngd.json wrote as constants (removed): none may come back, at any level of the section
GONE = ("cfg", "fired", "spawns", "spawn_fail", "fallback", "fallback_needs", "last_seq", "write_fail", "omci", "olt_remote",
        "engine", "override_hex", "override_ignored")


def gone_keys(sec):
    """the GONE members found in ngd.json's section (its state and olt objects included)"""
    sec = sec or {}
    return sorted(k for o in (sec, sec.get("state") or {}, sec.get("olt") or {}) for k in o if k in GONE)


def rec_on(s):
    """gpon.onu.omci_record as the daemon last read it (no omcid log in these scenarios: trace.enabled is the option)"""
    return (s.ndoc().get("trace") or {}).get("enabled")

FAILS, PASSES = [], []
KEEP = None                                          # --keep-status: ngd.json + canaries for test-status-json


def check(name, cond, detail=""):
    (PASSES if cond else FAILS).append(name)
    print("%s %s%s" % ("ok  " if cond else "FAIL", name, (" -- " + detail) if (detail and not cond) else ""))
    return cond


def mono():
    return int(time.clock_gettime(time.CLOCK_MONOTONIC))


def wait_for(fn, timeout=5.0, step=0.05):
    end = time.time() + timeout
    while time.time() < end:
        v = fn()
        if v:
            return v
        time.sleep(step)
    return fn()


class Sbx:
    def __init__(self, top, name, binary, gpon=GPON):
        self.top = top
        self.d = os.path.join(top, name)
        assert self.d.startswith(top + "/") and ".." not in name
        os.makedirs(self.d)
        for sub in ("etc/config", "tmp", "usr/sbin", "usr/libexec/omci-ng", "bin", "var/run/ubus"):
            os.makedirs(os.path.join(self.d, sub))
        stub = os.path.join(self.d, "bin/ubus")
        open(stub, "w").write(STUB)
        os.chmod(stub, 0o755)
        if gpon is not None:
            self.write_gpon(gpon)
        self.bin = binary
        self.proc = None
        self.log = os.path.join(top, name + ".daemon.log")
        self.ub = U.Ubusd(self.d, os.path.join(top, name + ".ubusd.log"))
        self.om = None
        self.pid = 1000                                 # omcid's pid as its document says it

    def p(self, rel):
        return os.path.join(self.d, rel)

    def rm(self, rel):
        path = self.p(rel)
        real = os.path.realpath(path)
        st = os.lstat(path)
        if not real.startswith(self.d + "/") or stat.S_ISLNK(st.st_mode) or stat.S_ISDIR(st.st_mode):
            raise SystemExit("integ: refusing to delete %s" % path)
        os.unlink(path)

    def write_gpon(self, text, atomic=True):
        path = self.p("etc/config/gpon")
        if atomic:                                   # uci commit: write a new file and rename (NEW inode)
            tmp = path + ".uci-tmp"
            open(tmp, "w").write(text)
            os.rename(tmp, path)
        else:
            with open(path, "r+" if os.path.exists(path) else "w") as f:
                f.seek(0)
                f.write(text)
                f.truncate()

    def env(self, **extra):
        e = {"OMCI_NGD_ROOT": self.d, "PATH": os.environ.get("PATH", "/usr/bin:/bin"),
             "QEMU_CPU": os.environ.get("QEMU_CPU", "34Kf")}       # -mdsp code: qemu needs a 34K model
        e.update(extra)
        return e

    def run_once(self, *args):
        return subprocess.run([self.bin] + list(args), env=self.env(), cwd=self.d, capture_output=True, timeout=20)

    def start(self, ubus=True):
        if ubus and self.ub.proc is None:
            self.ub.start()
        self.logf = open(self.log, "ab")
        n0 = self.readies()
        # TASKS #528: the daemon dies with this harness, however it ends (sbx_reap.py)
        self.proc = sbx_reap.popen([self.bin], env=self.env(NGD_TEST_ENV="kept"), cwd=self.d, stdin=subprocess.DEVNULL,
                                   stdout=self.logf, stderr=self.logf)
        # up = THIS process logged its "ready:" line (the state file and ngd.json of an earlier run may exist already)
        ok = wait_for(lambda: self.readies() > n0 and os.path.exists(self.p(STATE)) and os.path.exists(self.p(JSONF)), 15)
        if not ok:
            print("BROKEN PROBE: daemon did not come up; log:\n" + open(self.log, errors="replace").read()[-2000:])
            sys.exit(2)
        return self.proc

    def readies(self):
        try:
            return open(self.log, errors="replace").read().count("omci_ngd: ready: ")
        except FileNotFoundError:
            return 0

    def subscribed(self, timeout=10.0):
        """the daemon follows the current omcid object (ngd.json ubus.subscribed + the object count moved)"""
        return wait_for(lambda: (self.ndoc().get("ubus") or {}).get("subscribed") is True, timeout, 0.2)

    def stop(self, sig=signal.SIGTERM):
        rc = None
        if self.proc:
            sbx_reap.stop(self.proc)                          # TASKS #528: reap the daemon AND its children (process group)
            rc = self.proc.returncode
        if self.om:
            self.om.close()
            self.om = None
        self.ub.stop()
        return rc

    def read(self, rel):
        try:
            return open(self.p(rel), "rb").read()
        except FileNotFoundError:
            return None

    def looks(self):
        """the daemon's 2-s looks so far (./looks: the sandbox build's marker, TASKS #632 W832 — the stats page's clock word,
        which each look rewrote until then); 0 before the first"""
        b = self.read("looks")
        try:
            return int(b.split()[0]) if b else 0
        except (ValueError, IndexError):
            return 0

    def omcid(self, pid=None, down_seen=False, doc_tool="omcid"):
        """a NEW omcid: its omcid.json (pid, detect.down_seen) and its ubus object (the previous one goes)"""
        if pid is not None:
            self.pid = pid
        if self.om:
            self.om.close()
            self.om = None
        if doc_tool != "omcid" or self.pid == 0:
            U.omcid_doc(self.d, self.pid, down_seen, tool=doc_tool)
            self.om = U.FakeOmcid(self.d, self.pid, write_doc=False)
        else:
            self.om = U.FakeOmcid(self.d, self.pid, down_seen)
        return self.om

    def ev(self, pair):
        """one of omcid's events (sbx_ubus.ev_*)"""
        self.om.ev(*pair)

    def doc(self):
        b = self.read(JSONF)
        if b is None:
            return None
        try:
            return json.loads(b)
        except ValueError:
            return {"_invalid": b[:200]}

    def json_ino_mtime(self):
        try:
            s = os.stat(self.p(JSONF))
            return (s.st_ino, s.st_mtime_ns)
        except FileNotFoundError:
            return None

    def ndoc(self):
        """ngd.json's omci_ngd section as of a write made AFTER this call (SIGUSR1: written at once, a new inode)"""
        k0 = self.json_ino_mtime()
        if self.proc and self.proc.poll() is None:
            self.proc.send_signal(signal.SIGUSR1)
            wait_for(lambda: self.json_ino_mtime() != k0, 10)
        return (self.doc() or {}).get("omci_ngd") or {}

    def state(self):
        b = self.read(STATE) or b""
        return dict(l.split("=", 1) for l in b.decode().splitlines() if "=" in l)

    def daemon_log(self):
        return open(self.log, errors="replace").read()

    def zombies(self):
        pid, z = self.proc.pid, []
        for d in os.listdir("/proc"):
            if not d.isdigit():
                continue
            try:
                s = open("/proc/%s/stat" % d).read()
            except OSError:
                continue
            rest = s[s.rindex(")") + 2:].split()
            if rest[0] == "Z" and int(rest[1]) == pid:
                z.append(int(d))
        return z


def looks_after(s, n=2, timeout=15.0):
    """W808: wait until the daemon's 2-s look has run n times AFTER this call — each look rewrites ./looks (the sandbox build's
    count; the stats page's clock_s until TASKS #632 W832), so n=2 means one whole look began and ended after the call. False on
    a timeout."""
    start = s.looks()
    end = time.time() + timeout
    while s.looks() < start + n and time.time() < end:
        time.sleep(0.05)
    return s.looks() >= start + n


# ------------------------------------------------------------------------------------------------ scenarios
def scen_main(top, binary):
    s = Sbx(top, "main", binary)
    r = s.run_once("--prepare")
    check("prepare.rc0", r.returncode == 0, r.stderr.decode(errors="replace"))
    # TASKS #632 N2.3: no cfg page and no socket; N2.6: no recording ring either (the recording is omcid's own log); W832: no
    # stats page and no prepare.lock (its creation's lock) — the directory alone
    check("prepare.no_cfg_page", sorted(os.listdir(s.p("var/run/omci-ng"))) == [], str(os.listdir(s.p("var/run/omci-ng"))))
    s.start()
    check("dir.mode_0755", stat.S_IMODE(os.stat(s.p("var/run/omci-ng")).st_mode) == 0o755)
    check("start.no_socket", not os.path.exists(s.p("var/run/omci-ng/evt.sock")))
    # omcid starts: its object appears, its document names its pid — one instance, logged
    s.omcid(1234)
    wait_for(lambda: s.state().get("instances") == "1", 6)
    st = s.state()
    check("omcid.instance", st.get("instances") == "1" and st.get("last_pid") == "1234", str(st))
    check("omcid.instance_logged", wait_for(lambda: "omcid instance 1 (pid 1234)" in s.daemon_log(), 3), s.daemon_log()[-400:])
    check("omcid.subscribed", bool(s.subscribed()), json.dumps(s.ndoc().get("ubus")))
    # the OLT names itself (olt.identity from the OLT): the state counts it, ngd.json shows it — and NOTHING is started or
    # written in /tmp
    s.ev(U.ev_olt(b"HWTC"))
    wait_for(lambda: s.state().get("olts") == "1", 6)
    d = s.ndoc()
    check("olt.counted", s.state().get("olts") == "1" and s.state().get("olt") == "48575443", str(s.state()))
    check("olt.json", d.get("olt", {}).get("hex") == "48575443" and d["olt"].get("vendor_id") == "HWTC", json.dumps(d.get("olt")))
    time.sleep(2.5)
    check("olt.no_recipe_call", not os.path.exists(s.p("ubus.log")) and not os.path.exists(s.p("tmp/hook_olt_type")),
          repr(s.read("ubus.log")))
    # a Set from an rmr / simulate replay (origin cli) is not the provider's: not counted; a Set before the vendor is known
    # stores the attribute it names only
    s.ev(U.ev_olt(b"ZTEG", origin="cli"))
    s.ev(U.ev_olt(b"HWTC", mask=0x4000, known=False, equip=b"MA5800-X7" + bytes(11)))
    looks_after(s, 2)
    check("olt.replay_not_counted", s.state().get("olts") == "1" and s.state().get("olt") == "48575443", str(s.state()))
    check("olt.equip_stored", s.ndoc().get("olt", {}).get("equipment_id") == "MA5800-X7", json.dumps(s.ndoc().get("olt")))
    # every OLT-G Set of the OLT once it named itself is counted (until N2.7: a new Set time in omcid.json)
    s.ev(U.ev_olt(b"ALCL"))
    wait_for(lambda: s.state().get("olts") == "2", 6)
    check("olt.new_set_counted", s.state().get("olts") == "2" and s.state().get("olt") == "414c434c", str(s.state()))
    # the OLT's MIB reset (mib.reset by olt): counted with its time; another's (a re-registration's rebuild) is not; no /tmp file
    s.ev(U.ev_mib_reset("olt", mono_ms=777000))
    wait_for(lambda: s.state().get("resets") == "1", 6)
    st = s.state()
    check("reset.counted", st.get("resets") == "1" and st.get("last_reset_s") == "777", str(st))
    s.ev(U.ev_mib_reset("reregister", mono_ms=778000))
    looks_after(s, 2)
    check("reset.not_olt_not_counted", s.state().get("resets") == "1", str(s.state()))
    check("reset.no_tmp_file", not os.path.exists(s.p("tmp/last_mib_reset")))
    # W1224: the recipe cycle's mirror and the moved `omci` section (omcid's omci_stats.json) are gone, not written neutral
    check("cycle.gone", not gone_keys(s.ndoc()), json.dumps(gone_keys(s.ndoc())))
    # an object whose document is not omcid's (or names no pid): no instance counted, the daemon keeps running
    st0 = s.state()
    s.omcid(4321, doc_tool="monitor")
    looks_after(s, 2)
    s.omcid(0)
    looks_after(s, 2)
    check("omcid.foreign_ignored", s.state().get("instances") == st0.get("instances") and s.proc.poll() is None,
          "%s -> %s" % (st0, s.state()))
    # config change (uci-style rename): the option the daemon reads follows within a look
    s.write_gpon(GPON.replace("omci_record '1'", "omci_record '0'").replace("iopmask '1'", "iopmask '0'"))
    ok = wait_for(lambda: rec_on(s) is False, 8, 0.5)
    check("cfg.reload", bool(ok) and "cfg" not in s.ndoc(), json.dumps(s.ndoc().get("trace")))
    # in-place edit + SIGHUP: read at once (no 2 s wait)
    s.write_gpon(GPON, atomic=False)
    s.proc.send_signal(signal.SIGHUP)
    t0 = time.time()
    ok = wait_for(lambda: rec_on(s) is True, 1.5, 0.05)
    check("cfg.sighup_immediate", bool(ok), "after %.2f s" % (time.time() - t0))
    check("reap.no_zombies", s.zombies() == [], str(s.zombies()))
    rc = s.stop()
    check("sigterm.rc0", rc == 0, str(rc))
    check("sigterm.state_kept", s.state().get("instances") == "1", str(s.state()))


def scen_restart(top, binary):
    s = Sbx(top, "restart", binary)
    s.start()
    s.omcid(77)
    s.subscribed()
    s.ev(U.ev_olt(b"HWTC"))
    wait_for(lambda: s.state().get("olts") == "1", 6)
    s.ev(U.ev_mib_reset())
    wait_for(lambda: s.state().get("resets") == "1", 6)
    sbx_reap.stop(s.proc)                            # procd respawn of the daemon alone: the same omcid, the same ubusd
    s.start()
    s.subscribed()
    looks_after(s, 2)
    st = s.state()
    check("restart.state_kept", st.get("instances") == "1" and st.get("olts") == "1" and st.get("resets") == "1" and
          st.get("last_pid") == "77", str(st))
    check("restart.first_look_no_news", not re.search(r"omcid instance \d+ \(pid", s.daemon_log().split("ready:")[-1]),
          s.daemon_log()[-400:])
    s.ev(U.ev_mib_reset())
    wait_for(lambda: s.state().get("resets") == "2", 6)
    check("restart.reset_still_counted", s.state().get("resets") == "2", str(s.state()))
    s.omcid(78)
    wait_for(lambda: s.state().get("instances") == "2", 6)
    check("restart.new_instance", s.state().get("instances") == "2" and s.state().get("last_pid") == "78", str(s.state()))
    s.stop()


def scen_second(top, binary):
    s = Sbx(top, "second", binary)
    s.start()
    r = s.run_once()
    check("second.refused_rc1", r.returncode == 1 and b"another omci_ngd" in r.stderr, r.stderr.decode(errors="replace"))
    s.omcid(5)
    s.subscribed()
    s.ev(U.ev_olt(b"HWTC"))
    check("second.first_still_serves", bool(wait_for(lambda: s.state().get("olts") == "1", 6)), str(s.state()))
    s.stop()


def scen_missing(top, binary):
    s = Sbx(top, "missing", binary, gpon=None)
    r = s.run_once("--prepare")
    check("missing.prepare_makes_the_directory", r.returncode == 0 and os.path.isdir(s.p("var/run/omci-ng")),
          r.stderr.decode(errors="replace"))
    s.start(ubus=False)                              # TASKS #632 N2.7: no ubusd either — the daemon runs and retries
    time.sleep(2.5)
    check("missing.alive", s.proc.poll() is None)
    check("missing.cfg_zero", "cfg" not in s.ndoc() and rec_on(s) is True, json.dumps(s.ndoc().get("trace")))
    check("missing.no_ubusd_logged_once", s.daemon_log().count("ubusd is not reachable") == 1 and
          s.ndoc().get("ubus", {}).get("connected") is False, s.daemon_log()[-400:])
    s.write_gpon(GPON.replace("omci_record '1'", "omci_record '0'"))
    ok = wait_for(lambda: rec_on(s) is False, 8, 0.5)
    check("missing.appears_then_read", bool(ok), json.dumps(s.ndoc().get("trace")))
    s.rm("etc/config/gpon")
    time.sleep(2.5)
    check("missing.removed_keeps_last", s.proc.poll() is None and rec_on(s) is False)
    s.ub.start()                                     # ubusd comes up late: the daemon connects within its retry period
    check("missing.late_ubusd_connected", bool(wait_for(lambda: s.ndoc().get("ubus", {}).get("connected") is True, 8, 0.3)),
          json.dumps(s.ndoc().get("ubus")))
    s.stop()


def scen_page(top, binary):
    """TASKS #632 W832: the stats page is GONE — OUR omcid counts in its own memory and publishes omci_stats.json. --prepare makes
    the directory alone (no page, no prepare.lock, no temp file); an older image's page left in it is neither read nor touched;
    the daemon's 2-s looks run (./looks); removing that leftover changes nothing. RETIRED with the page (each was the page's
    WRITER side): stats.created_by_prepare / zero_counters / mode_0644 / clock_ticks / kept_by_start / kept_across_restart /
    extended_page_kept / invalid_replaced, and statsgone.exits_rc1_for_respawn (the daemon left for a procd respawn when the
    page's inode went: nothing of it is held any more)"""
    s = Sbx(top, "page", binary)
    r = s.run_once("--prepare")
    check("prepare.directory_only", r.returncode == 0 and os.listdir(s.p("var/run/omci-ng")) == [],
          "%s %s" % (r.returncode, os.listdir(s.p("var/run/omci-ng"))))
    # TASKS #632 N2.6: --prepare creates no OMCI recording either: the recording is OUR omcid's own log, which omcid creates
    check("prepare.no_recording_ring_created", s.read("var/run/omci-ng/trace") is None and
          s.read("var/run/omci-ng/omci.log") is None)
    old = struct.pack(">6I", MAGIC_STATS, 1, 1024, 5, 5, 7) + bytes(4) * 3 + struct.pack(">I", 3) + bytes(1024 - 40)
    with open(s.p(STATS), "wb") as f:                 # an older image's page: attaches 7, mib_reset 3
        f.write(old)
    ino = os.stat(s.p(STATS)).st_ino
    s.start()
    check("looks.run", looks_after(s, 2), "looks %d" % s.looks())
    check("oldpage.untouched", s.read(STATS) == old and os.stat(s.p(STATS)).st_ino == ino)
    check("oldpage.counters_not_read", s.state().get("resets", "0") == "0" and "omci" not in s.ndoc(), str(s.state()))
    s.rm(STATS)
    time.sleep(2.5)
    check("oldpage.removed_daemon_stays", s.proc.poll() is None, str(s.proc.poll()))


def scen_json(top, binary):
    """ngd.json: the envelope, the state, the OLT id, the ubus connection; at most one write per 5 s, none when nothing changed;
    SIGUSR1 writes at once"""
    canary = "CANARYLOID77"
    s = Sbx(top, "json", binary, gpon=GPON + "\toption loid '%s'\n\toption lpwd '%sPW'\n\toption ploam_password '%sPL'\n"
            % (canary, canary, canary))
    s.start()
    wait_for(lambda: s.doc() is not None, 15)
    d = s.doc()
    errs = status_check.validate_doc(d, "omci_ngd", [canary]) if d is not None else ["no document"]
    check("json.envelope", not errs, "; ".join(errs))
    sec = (d or {}).get("omci_ngd", {})
    check("json.at_start", sec.get("olt", {}).get("known") is False and not gone_keys(sec) and
          sec.get("ubus", {}).get("connected") is True, json.dumps(sec)[:400])
    # TASKS #632 N2.6: `trace` = omcid's own log, read (no log yet: present false, records 0, enabled = gpon.onu.omci_record);
    # a log header written as omcid writes it (magic 'OMLG', version 3, head 5, enabled 0) is shown as it is
    check("json.trace_no_log", sec.get("trace") == {"present": False, "records": 0, "enabled": True}, json.dumps(sec.get("trace")))
    hdr = struct.pack(">16I", 0x4F4D4C47, 3, 131072, 64, 131072 - 64, 5, 340, 0, 1, 7, 0, 1, 0, 0, 0, 0)
    open(s.p("var/run/omci-ng/omci.log"), "wb").write(hdr + bytes(131072 - 64))
    t5 = s.ndoc().get("trace")
    check("json.trace_reads_omcids_log", t5 == {"present": True, "records": 5, "enabled": False}, json.dumps(t5))
    os.unlink(s.p("var/run/omci-ng/omci.log"))
    s.omcid(3)
    s.subscribed()
    s.ndoc()
    # unchanged for 8 s: never rewritten (same inode AND same mtime)
    k0 = s.json_ino_mtime()
    time.sleep(8.0)
    check("json.not_rewritten_when_unchanged", s.json_ino_mtime() == k0, "%s -> %s" % (k0, s.json_ino_mtime()))
    # the OLT names itself: published within one rate-limit window
    t_ev = time.time()
    s.ev(U.ev_olt(b"HWTC", mask=0xc000, equip=b"MA5800-X7" + bytes(11)))
    ok = wait_for(lambda: (s.doc() or {}).get("omci_ngd", {}).get("olt", {}).get("known"), 10.0)
    dt = time.time() - t_ev
    sec = (s.doc() or {}).get("omci_ngd", {})
    check("json.olt", ok and sec["olt"] == {"known": True, "hex": "48575443", "ascii": "HWTC", "vendor_id": "HWTC",
                                            "equipment_id": "MA5800-X7", "olt_version": None} and
          sec["state"]["olts"] == 1 and sec["state"]["instances"] == 1, json.dumps(sec.get("olt")))
    # a second change right after: not written before 5 s after the previous write
    k1 = s.json_ino_mtime()
    t1 = time.time()
    s.ev(U.ev_olt(b"ALCL"))
    wait_for(lambda: s.json_ino_mtime() != k1, 12.0, 0.02)
    gap = time.time() - t1
    sec = (s.doc() or {}).get("omci_ngd", {})
    check("json.rate_limited", sec.get("olt", {}).get("hex") == "414c434c" and gap >= 3.5,
          "second write %.2f s after the change (first write came %.2f s after its change)" % (gap, dt))
    # SIGUSR1 writes at once, past the 5-s rate limit (W808: measured as the gap between the forced write and the write before
    # it — both the kernel's mtimes; at most 3 tries when the test itself was slow)
    s.ev(U.ev_mib_reset())
    gaps = []
    for _ in range(3):
        k_prev = s.json_ino_mtime()
        s.proc.send_signal(signal.SIGUSR1)
        wait_for(lambda: s.json_ino_mtime() != k_prev, 10.0, 0.02)
        k_new = s.json_ino_mtime()
        gaps.append(None if k_new == k_prev or k_new is None or k_prev is None else (k_new[1] - k_prev[1]) / 1e9)
        if gaps[-1] is None or gaps[-1] < 4.0:
            break
    check("json.sigusr1_immediate", gaps[-1] is not None and gaps[-1] < 4.0,
          "forced write's gap to the write before it, per try: %s s" % gaps)
    # the mib.reset event above and the forced write race: under load the write could land before omci_ngd had counted the event
    # (2026-10-21 suite: "mib_reset": 0, the rest right). Force writes until the document carries the counts or 10 s pass — a
    # daemon that never counts the event still fails.
    def _ubus_counts_ok(sec):
        u = sec.get("ubus", {})
        return u.get("events", {}).get("olt_identity") == 2 and u.get("events", {}).get("mib_reset") == 1
    sec = (s.doc() or {}).get("omci_ngd", {})
    t_end = time.time() + 10.0
    while not _ubus_counts_ok(sec) and time.time() < t_end:
        k_prev = s.json_ino_mtime()
        s.proc.send_signal(signal.SIGUSR1)
        wait_for(lambda: s.json_ino_mtime() != k_prev, 3.0, 0.02)
        sec = (s.doc() or {}).get("omci_ngd", {})
    check("json.ubus_counted", sec.get("ubus", {}).get("events", {}).get("olt_identity") == 2 and
          sec["ubus"]["events"].get("mib_reset") == 1 and sec["ubus"].get("subscribed") is True and sec["ubus"].get("bad") == 0,
          json.dumps(sec.get("ubus")))
    errs = status_check.validate_doc(s.doc(), "omci_ngd", [canary])
    check("json.no_secrets_after_traffic", not errs, "; ".join(errs))
    if KEEP:                                         # test-status-json's ngd.json (THIS daemon's: test-omci_ngd-json-status)
        k = os.path.join(KEEP, "omci_ngd")
        os.makedirs(k, exist_ok=True)
        open(os.path.join(k, "omci_ngd.json"), "wb").write(s.read(JSONF))
        open(os.path.join(k, "omci_ngd.canaries"), "w").write("\n".join([canary, canary + "PW", canary + "PL"]) + "\n")
    # SIGUSR1 with nothing changed still rewrites (dump now)
    k3 = s.json_ino_mtime()
    s.proc.send_signal(signal.SIGUSR1)
    wait_for(lambda: s.json_ino_mtime() != k3, 2.0, 0.02)
    check("json.sigusr1_even_unchanged", s.json_ino_mtime() != k3)
    # the document is removed: recreated at the next SIGUSR1
    s.rm(JSONF)
    s.proc.send_signal(signal.SIGUSR1)
    ok = wait_for(lambda: s.doc() is not None, 2.0, 0.02)
    check("json.recreated_on_dump", bool(ok))
    rc = s.stop()
    check("json.sigterm_rc0", rc == 0, str(rc))
    # read once the daemon has ended: while it runs, live_now.json's writer (a temporary file, then a rename, every tick) may
    # have its .tmp in the folder at any instant — a listing then is a race, not a file left behind (a loaded mutation run, 2026-11-29)
    check("json.no_temp_left", not [n for n in os.listdir(s.p("var/run/omci-ng")) if n.endswith(".tmp")],
          str(os.listdir(s.p("var/run/omci-ng"))))


def scen_reconnect(top, binary):
    """TASKS #632 N2.7: omcid dies, ubusd dies, ubusd stops answering — the daemon reconnects, re-subscribes and never wedges
    (its document keeps answering SIGUSR1 at once, its 2-s look keeps the page's clock)"""
    s = Sbx(top, "reconnect", binary)
    s.start()
    s.omcid(41)
    check("rc.subscribed", bool(s.subscribed()), json.dumps(s.ndoc().get("ubus")))
    s.ev(U.ev_olt(b"HWTC"))
    wait_for(lambda: s.state().get("olts") == "1", 6)
    # omcid ends (its object goes): noted, nothing else; a new omcid (a new pid) is followed at once
    s.om.close()
    s.om = None
    check("rc.omcid_gone_noted", bool(wait_for(lambda: "omcid's ubus object went away" in s.daemon_log(), 6)), s.daemon_log()[-400:])
    check("rc.omcid_gone_alive", s.proc.poll() is None and s.ndoc().get("ubus", {}).get("connected") is True,
          json.dumps(s.ndoc().get("ubus")))
    s.omcid(42)
    wait_for(lambda: s.state().get("instances") == "2", 8)
    s.ev(U.ev_olt(b"ALCL"))
    check("rc.new_omcid_followed", bool(wait_for(lambda: s.state().get("olts") == "2", 6)) and s.state().get("last_pid") == "42",
          str(s.state()))
    # ubusd is killed: the connection is lost, logged once; the daemon keeps working (a forced document at once, the look's clock)
    s.om.close()
    s.om = None
    s.ub.kill()
    check("rc.ubusd_lost_logged", bool(wait_for(lambda: "connection to ubusd was lost" in s.daemon_log(), 8)), s.daemon_log()[-400:])
    k0 = s.json_ino_mtime()
    t0 = time.time()
    s.proc.send_signal(signal.SIGUSR1)
    ok = wait_for(lambda: s.json_ino_mtime() != k0, 3.0, 0.02)
    check("rc.ubusd_down_never_wedged", bool(ok) and time.time() - t0 < 3.0 and looks_after(s, 2, 8.0) and
          s.ndoc().get("ubus", {}).get("connected") is False, "%.2f s, %s" % (time.time() - t0, json.dumps(s.ndoc().get("ubus"))))
    # ubusd and omcid come back (in either order): reconnected, re-subscribed, events flow again
    s.ub.start()
    check("rc.reconnected", bool(wait_for(lambda: s.ndoc().get("ubus", {}).get("connected") is True, 8, 0.3)),
          json.dumps(s.ndoc().get("ubus")))
    s.omcid(42)                                      # the same omcid process re-adds its object on the new ubusd
    check("rc.resubscribed", bool(s.subscribed()), json.dumps(s.ndoc().get("ubus")))
    s.ev(U.ev_mib_reset())
    check("rc.events_after_restart", bool(wait_for(lambda: s.state().get("resets") == "1", 6)) and
          s.state().get("instances") == "2", str(s.state()))
    u = s.ndoc().get("ubus", {})
    check("rc.counted", u.get("connects") == 2 and u.get("lost") == 1 and u.get("objects") >= 3 and u.get("removed") >= 1, json.dumps(u))
    # ubusd STOPPED (SIGSTOP: a wedged ubusd) while the daemon must reconnect: each attempt ends within NGD_UB_SYNC_MS (2 s, a
    # timeout counted), the heartbeat and the document never stop
    s.om.close()
    s.om = None
    n_lost = s.daemon_log().count("connection to ubusd was lost")
    s.ub.kill()
    wait_for(lambda: s.daemon_log().count("connection to ubusd was lost") > n_lost, 6)
    s.ub.start()
    s.ub.pause()
    time.sleep(3.0)
    worst = 0.0
    for _ in range(4):
        k0 = s.json_ino_mtime()
        t0 = time.time()
        s.proc.send_signal(signal.SIGUSR1)
        wait_for(lambda: s.json_ino_mtime() != k0, 6.0, 0.02)
        worst = max(worst, time.time() - t0)
        time.sleep(0.7)
    to = s.ndoc().get("ubus", {}).get("timeouts", 0)
    check("rc.wedged_ubusd_bounded", worst < 3.5 and s.proc.poll() is None and to >= 1,
          "worst SIGUSR1 answer %.2f s, timeouts %s" % (worst, to))
    s.ub.resume()
    check("rc.wedged_ubusd_recovered", bool(wait_for(lambda: s.ndoc().get("ubus", {}).get("connected") is True, 10, 0.3)),
          json.dumps(s.ndoc().get("ubus")))
    check("rc.no_zombie", s.zombies() == [], str(s.zombies()))
    s.stop()


SCEN = {"main": scen_main, "restart": scen_restart, "second": scen_second, "missing": scen_missing,
        "page": scen_page, "json": scen_json, "reconnect": scen_reconnect}
PARTS = {}
# seconds per scenario (sbx_par.py starts the long ones first; order only) — measured one per process
EST = {"reconnect": 45, "json": 30, "main": 30, "restart": 12, "page": 14, "missing": 14, "second": 6}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--root", required=True)
    ap.add_argument("--bin", required=True)
    ap.add_argument("--scen", default="all")
    ap.add_argument("--keep-status", help="ngd.json + canaries go to <dir>/omci_ngd/ (make test-status-json)")
    ap.add_argument("--worker", action="store_true", help=argparse.SUPPRESS)   # sbx_par.py: one scenario, its result line
    ap.add_argument("--part", type=int, help=argparse.SUPPRESS)                  # sbx_par.py: one part of a PARTS scenario
    a = ap.parse_args()
    global KEEP
    KEEP = os.path.realpath(a.keep_status) if a.keep_status else None
    top = os.path.realpath(a.root)
    if not os.path.isdir(top) or (os.listdir(top) and not a.worker):
        print("integ: BROKEN PROBE: --root must be an existing EMPTY dir: %s" % top); return 2
    names = list(SCEN) if a.scen == "all" else a.scen.split(",")
    for n in names:
        if n not in SCEN:
            print("integ: unknown scenario %s" % n); return 2
    U.ensure_userns(top)                             # TASKS #632 N2.7: ubusd, the daemon and this harness as one uid 0 (W1144: top a tmpfs)
    U.broken_without_image()
    # TASKS #512: every scenario in its own process (sbx_par.py), output replayed in scenario order
    import sbx_par
    par = None if a.worker else sbx_par.run(__file__, sbx_par.units(names, PARTS), lambda n, k: ["--root", top, "--bin", a.bin,
                                            "--scen", n] + (["--keep-status", KEEP] if KEEP else []), est=EST, label="integ")
    if par is not None:
        rc = sbx_par.replay(par, PASSES, FAILS)
        if rc is not None:
            return rc
    for n in ([] if par is not None else names):
        if a.part is not None:                       # one part of a scenario (a worker): its "==" line once, from part 0
            if a.part == 0:
                print("== %s" % n)
            PARTS[n][a.part](top, a.bin)
            continue
        print("== %s" % n)
        SCEN[n](top, a.bin)
    if a.worker:
        sbx_par.worker_result(PASSES, FAILS)
        return 0
    print("integ: %d passed, %d failed%s" % (len(PASSES), len(FAILS), (": " + ", ".join(FAILS)) if FAILS else ""))
    if not PASSES:
        print("integ: BROKEN PROBE: nothing asserted"); return 2
    return 1 if FAILS else 0


sys.exit(main())
