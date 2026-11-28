#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""check.py — W476 monitor suite assertions (TEST ONLY).

usage: check.py fast <dir>            asserts every <scenario>.ours.json (+ nodriver.shipped.json)
       check.py sbs <dir> <table.txt> asserts every <scenario>.ours.json and writes the stock-vs-ours table
A missing result file is a FAILURE (a scenario that did not run is not a pass). rc 0 = all assertions hold.
W817: no check may crash on a value the monitor publishes (num(): "unknown" -> the expectation fails by its name), a checker
that crashes anyway is a FAILURE naming it (run_check) and the remaining scenarios are still checked; in `fast` every OUR run
must have run on player.py's virtual clock, unbroken (vclock_ok).
"""
import collections, glob, json, os, re, sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "common"))
import status_check  # noqa: E402  (src/common/status_check.py)

FAILS = []


def msgs(r):
    return [m.get("msg", m.get("raw", "")).rstrip("\0") for m in r["syslog"]]


def has_msg(r, s):
    return sum(1 for m in msgs(r) if s in m)


def calls(r, prefix):
    return [c for c in r["calls"] if c == prefix or c.startswith(prefix + " ")]


def envw(r):
    """W1363: OUR monitor's env writes — its own `--env-write` child (omng_env.h's write sequence); fw_setenv until W1363"""
    return calls(r, "monitor [--env-write]")


def ioctl(r, s):
    return sum(1 for l in r["ioctl"] if s in l)


def expect(r, cond, what):
    if not cond:
        FAILS.append("%s/%s: %s" % (r["scenario"], r["which"], what))


def num(v):
    """a published value as an int, None when it is not one ("unknown" before the first read, absent, a JSON null): the
    caller's expectation then FAILS by its own name — a value the monitor may legitimately publish never crashes the checker
    (W815's run: int('unknown') on rx_power_raw aborted every check after it)"""
    try:
        return int(v)
    except (TypeError, ValueError):
        return None


def common(r):
    expect(r, r["stdout"] == "", "prints nothing on stdout")
    expect(r, has_msg(r, "Daemon started successfully (O5 monitoring, Optic tracking).") == 1, "startup line")
    expect(r, all(c.get("crc_ok") for c in r["env_copies"]), "both env copies keep a good CRC")
    for k in ("goi_config", "nSerial", "nPassword", "omci_lpwd", "omci_loid"):
        expect(r, k not in r["env_changed"], "never touches %s" % k)
    st = r["status"]
    expect(r, r.get("status_doc") is not None and st.get("schema") == "omci-ng/1" and "env_writes" in st and
           "ploam_state" in st, "status file written (monitor.json)")
    if r.get("status_doc") is not None:
        errs = status_check.validate_text(r["status_doc"], "monitor", r.get("canaries", []))
        expect(r, not errs, "monitor.json: envelope, v1 schema, no secret (%s)" % "; ".join(errs[:4]))
    if r["scenario"] != "respawn_legacy":
        expect(r, "gpon_monitor.status" not in r["tmp"], "no /tmp/gpon_monitor.status (the pre-#452 name)")
    expect(r, st.get("env_writes") == str(max(r["env_writes"], 0) + r.get("pre_env_writes", 0)) or r["rc"] == 0,
           "status env_writes (%s) == measured flag advance (%s)" % (st.get("env_writes"), r["env_writes"]))
    expect(r, not calls(r, "uci") and not calls(r, "fw_printenv") and not calls(r, "dmesg") and not calls(r, "onu")
           and not calls(r, "optic"), "no uci/fw_printenv/dmesg/onu/optic process ever")


UBUS_STOP = 'ubus [-t] [5] [call] [system] [watchdog] [{"stop":true}]'
UBUS_WD = "ubus [-t]"          # the reboot's watchdog stop (W908: the OLT-type reads are `ubus [call] [omcid] …`, no -t)


def reboot_seq(r):
    """the reset-relevant calls in stub-log order: the watchdog stop and every `reboot`"""
    return [c for c in r["calls"] if c.startswith(UBUS_WD) or c == "reboot" or c.startswith("reboot ")]


# TASKS #661: the plain reason each reboot action hands the reboot process (monitor.c reboot_now's text): it logs it and writes it to
# the kernel log as "omci-ng: reboot requested by monitomcid: <text>" (a prefix where the text carries a value)
REBOOT_TEXT = {
    "reboot-not-o5": "the PON link did not reach operation (O5) within the reboot wait (gpon.onu.tryreboot)",
    "reboot-fifo-overflow": "the OMCI message queue from the driver overflowed (gpon.onu.fifo_overflow_action=reboot)",
    "reboot-cop": "the packet engine reported error ",
    "restore-defaults": "default settings restored after repeated losses of the fibre signal (gpon.onu.los_restore)",
    "reboot-omcid-stuck": "omcid stopped handling the OLT's OMCI messages (gpon.onu.fifo_overflow_action=reboot)",
}


def reboot_ok(r, cause, action=None, forced=False):
    """N12 (W619) + TASKS #543 (W637): the shared reboot (src/common/omng_reboot.h), started in a DETACHED process: procd's
    watchdog feeding stopped FIRST (ubus), then ONE clean `reboot` (never -f), then — the sandbox never resets — sysrq-b 20
    monitor-s later (proc/sysrq-trigger = "b"). The monitor itself waits, so the run ends by its timeout (rc 124).
    forced=True: the scenario outlasts OMNG_REBOOT_RETRY_AFTER_S (300 monitor-s): the monitor runs the same sequence once
    more itself and exits 0."""
    n = 2 if forced else 1
    expect(r, reboot_seq(r) == [UBUS_STOP, "reboot"] * n, "#543: watchdog stop FIRST, then one clean `reboot`, never -f, "
           "x%d (%s)" % (n, reboot_seq(r)))
    expect(r, r.get("sysrq") == "b", "#543: sysrq-b once the grace is over (proc/sysrq-trigger %r)" % r.get("sysrq"))
    if action:
        text = REBOOT_TEXT[action]
        expect(r, has_msg(r, "rebooting (%s" % text) == n, "#543: the reason logged by the reboot process x%d" % n)
        km = r.get("kmsg_reboot") or []
        expect(r, len(km) == n and all(l.startswith("<5>omci-ng: reboot requested by monitomcid: " + text) for l in km),
               "TASKS #661: the kernel log names the requester x%d (%s)" % (n, km))
        expect(r, has_msg(r, "reboot: watchdog feeding stopped") == n, "#543: the watchdog stop logged x%d" % n)
    if forced:
        expect(r, r["rc"] == 0, "exits 0 after running the sequence itself (rc %s)" % r["rc"])
        expect(r, has_msg(r, "is still up 300 s after the reboot started: running it again") == 1, "the second run is logged")
    else:
        expect(r, r["rc"] == 124, "still waiting for the reboot at the end (rc %s)" % r["rc"])
        expect(r, has_msg(r, "reboot started (%s)" % action) == 1 if action else True, "the start is logged")
        expect(r, not has_msg(r, "running it again"), "nothing run twice")
    if action is not None:                        # F9 (W490): the reason is published BEFORE the reboot is issued
        la = r["status"].get("last_action") or ""
        expect(r, la.startswith(action + "@"), "F9: last_action names the reboot (%r)" % la)
    if cause is not None:
        expect(r, r["env_after"].get("rebootcause") == cause, "rebootcause=%s (got %s)" % (cause, r["env_after"].get("rebootcause")))
        # #543: every reason write precedes the reset — the env write (the monitor's own child) comes before the watchdog stop
        c = r["calls"]
        iw = [i for i, x in enumerate(c) if x.startswith("monitor [--env-write]")]
        iu = [i for i, x in enumerate(c) if x == UBUS_STOP]
        expect(r, iw and iu and max(iw) < min(iu), "#543: rebootcause written BEFORE the watchdog stop (%s / %s)" % (iw, iu))


def no_reboot(r):
    expect(r, r["rc"] == 124, "still running at the end (rc %s)" % r["rc"])
    expect(r, not calls(r, "reboot") and not calls(r, "passwd"), "no reboot / passwd")
    expect(r, not any(c.startswith(UBUS_WD) for c in r["calls"]) and not r.get("sysrq"), "#543: no watchdog stop, no sysrq-b")


def ck_o5_steady(r):
    common(r); no_reboot(r)
    expect(r, r["env_changed"] == {"reboottry": ["2", "0"]}, "env: only reboottry 2 -> 0 (%s)" % r["env_changed"])
    expect(r, r["env_writes"] == 1, "#395: exactly ONE env write (%s)" % r["env_writes"])
    expect(r, len(envw(r)) == 1 and not calls(r, "fw_setenv"), "one env write child, no fw_setenv")
    expect(r, len(calls(r, "ubus [call] [omcid] [me.get]")) == 2 and not calls(r, "omci_pipe"),
           "OLT type: omcid's me.get of 131 + 45 once, no omci_pipe child (W908)")
    expect(r, "collect" not in r["tmp"] and r["status"].get("olt_vendor") == "48575443",
           "the OLT type in monitor.json, no /tmp/collect (W978: nothing reads it) (%r)" % r["status"].get("olt_vendor"))
    expect(r, r["tmp"].get("oltstatus1") == "1" and "oltstatus2" not in r["tmp"], "oltstatus files")
    expect(r, has_msg(r, "[vlanexec_monitor] ONU reached O5 state...") == 1, "O5 line once")
    expect(r, has_msg(r, "[vlanexec_monitor] FSM O5 detected ...") == 1, "FSM O5 line once")
    expect(r, r["status"].get("spawns") == "3", "3 spawns in total (%s)" % r["status"].get("spawns"))
    t, u = num(r["status"].get("tick")), num(r["status"].get("uptime_s"))
    expect(r, t is not None and u is not None and abs(u // 2 % 60 - t) <= 1,
           "2-s stock tick with signal present (tick %s at %s s)" % (t, u))
    # F2 (W490: 33 renames in 65 s): monitor.json is written when something but the tick changes, not every tick
    expect(r, 1 <= r.get("status_writes", 99) <= 12, "F2: write-on-change (%s writes in 65 s)" % r.get("status_writes"))
    sk = [l for l in r["ioctl"] if "status_verify 20 ticks" in l]
    m = re.search(r"status_verify 20 ticks, (\d+) skipped", sk[0]) if sk else None
    expect(r, m is not None and int(m.group(1)) > 0, "D1: unchanged ticks were skipped AND checked (%s)" % sk)


def ck_o5_pipe_rc_ignored(r):                      # TASKS #632 step 3 (W830): was ck_o5_mib_settling (W760)
    common(r); no_reboot(r)
    n131 = len(calls(r, 'ubus [call] [omcid] [me.get] [{"class":131,"inst":0,"attrs":[1]}]'))
    expect(r, n131 == 1, "the reader's rc is not read: the OLT type is known at the first read (%d reads of 131)" % n131)
    expect(r, r["status"].get("olt_vendor") == "48575443", "the OLT type from the first read (%r)" % r["status"].get("olt_vendor"))
    expect(r, has_msg(r, "[vlanexec_monitor] olt type and spanning tree not detected, waiting ...") == 0,
           "an answered read is never 'not detected'")


def ck_respawn_json(r):
    common(r); no_reboot(r)
    expect(r, r["status"].get("env_writes") == "7" and r["status"].get("last_env_write") == 'a"b\u00e9@3',
           "respawn: env_writes / last_env_write read back from monitor.json (%r %r)" % (
               r["status"].get("env_writes"), r["status"].get("last_env_write")))


def ck_respawn_legacy(r):                             # W908 (D2 #658): only a same-boot upgrade from before #452 left it
    common(r); no_reboot(r)
    expect(r, r["status"].get("env_writes") != "5" and r["status"].get("last_env_write") != "reboottry@2",
           "the pre-#452 key=value file is not read (%r)" % r["status"].get("env_writes"))
    expect(r, "gpon_monitor.status" in r["tmp"], "the pre-#452 file is left alone")


def ck_o5_env_zero(r):
    common(r); no_reboot(r)
    expect(r, r["env_writes"] == 0 and not envw(r) and not calls(r, "fw_setenv"),
           "#395: reboottry already 0 -> never written (%s)" % r["env_writes"])
    expect(r, has_msg(r, "ONU reached O5 state...") == 2, "O5 entered twice")


def ck_o5_from_o1(r):
    common(r); no_reboot(r)
    expect(r, has_msg(r, "reboot try not enabled or params not set, waiting ...") == 1, "not-O5 line once")
    expect(r, has_msg(r, "ONU reached O5 state...") == 1, "O5 line")
    expect(r, r["env_writes"] == 1 and r["env_after"].get("reboottry") == "0", "reboottry reset once on O5 entry")
    expect(r, r["tmp"].get("oltstatus1") == "1", "oltstatus1 counts the O5 line that appeared")


def ck_los_default(r):
    common(r); no_reboot(r)
    expect(r, r["status"].get("los_edges") == "20", "20 signal losses counted (%s)" % r["status"].get("los_edges"))
    expect(r, has_msg(r, "restoring default settings is off") == 1, "D1 off: one notice")
    expect(r, not has_msg(r, "Restoring default settings"), "D1 off: never restores")
    expect(r, set(r["env_changed"]) <= {"reboottry"} and not r["network_diff"], "no env/network change")


def ck_los_restore(r):
    common(r); reboot_ok(r, None, "restore-defaults")
    m = msgs(r)
    i_arm = next((i for i, x in enumerate(m) if "default settings will be restored" in x), None)
    i_do = next((i for i, x in enumerate(m) if "Restoring default settings and rebooting ..." in x), None)
    expect(r, i_arm is not None and i_do is not None and i_arm < i_do, "D1: logs before acting")
    expect(r, has_msg(r, "signal back: restoring default settings in") == 1, "confirmation notice")
    ea, eb = r["env_after"], r["env_before"]
    # W861: the reset defaults (src/common/omng_lct.h, the user's Q2): 192.168.1.1/24 and NO gateway (stock: .10 + 192.168.2.0)
    expect(r, (ea.get("ipaddr"), ea.get("netmask"), ea.get("gatewayip")) == ("192.168.1.1", "255.255.255.0", None),
           "restored network env values (%s %s %s)" % (ea.get("ipaddr"), ea.get("netmask"), ea.get("gatewayip")))
    if r["scenario"] in ("los_restore", "los_restore_lctdef", "los_restore_devsec"):   # F13-equivalent: a valid per-unit MAC is kept, and the keep is logged
        expect(r, ea.get("ethaddr") == eb.get("ethaddr") == "e8:68:19:00:00:01", "F13: the unit's ethaddr kept (%s)" % ea.get("ethaddr"))
        expect(r, has_msg(r, "Restore keeps this unit's ethaddr.") == 1, "F13: keep logged")
        expect(r, not has_msg(r, "e8:68:19"), "N7: the MAC is not written to syslog")
        if r["scenario"] in ("los_restore", "los_restore_devsec"):   # the env held stock's .10 + 192.168.2.0: ONE batch moves both
            expect(r, r["env_writes"] == 2, "only CHANGED vars written: reboottry + the LCT batch (%s)" % r["env_writes"])
        else:                                     # W861: already the defaults, gatewayip absent: a delete of nothing is no write
            # W1363: and no write ATTEMPTED — the env write child (whose sequence would also find nothing to write) is not
            # even started for it: one child, the reboottry reset's
            expect(r, r["env_writes"] == 1 and len(envw(r)) == 1, "only CHANGED vars written: reboottry only (%s writes, "
                   "%d env write children)" % (r["env_writes"], len(envw(r))))
    else:                                         # ethaddr absent -> stock's value
        expect(r, eb.get("ethaddr") is None and ea.get("ethaddr") == "ac:9a:96:00:00:00", "F13: absent ethaddr -> stock value (%s)" % ea.get("ethaddr"))
        expect(r, not has_msg(r, "Restore keeps"), "F13: no keep line")
        expect(r, r["env_writes"] == 2, "only CHANGED vars written: reboottry + ethaddr (%s)" % r["env_writes"])
    # W908 (one way): the MACs from THE rule in process (omng_mac_unit: this boot's ethaddr= + the port's offset on octet 5,
    # the vendor base without one) — no /lib/falcon.sh shell
    base = eb.get("ethaddr")
    want = sorted(["e8:68:19:00:02:01", "e8:68:19:00:00:01"] if base else ["ac:9a:96:00:02:00", "ac:9a:96:00:00:00"])
    devsec = r["scenario"] == "los_restore_devsec"   # the MACs' one home (N3): each interface's device section where it has one
    lct, host = ("@device:lct0", "@device:host") if devsec else ("lct", "host")
    got = sorted(r["network_macs"].get(s, "") for s in (lct, host))
    expect(r, got == want, "lct + host macaddr derived from this boot's ethaddr, in their homes (%s, want %s)" % (got, want))
    if devsec:
        before = {s: m for s, m in r.get("network_macs_before", {}).items() if s in ("lct", "host")}
        after = {s: m for s, m in r["network_macs"].items() if s in ("lct", "host")}
        expect(r, before and after == before,
               "the interfaces' own macaddr left as they were (%s, before %s): the restore wrote the device sections" % (after, before))
    expect(r, calls(r, "passwd") == ["passwd [-d] [root]"], "passwd -d root")
    expect(r, not any(c.startswith("falcon_") for c in r["calls"]), "no /lib/falcon.sh function run")


def ck_los_restore_noeth(r):
    ck_los_restore(r)


def ck_los_restore_lctdef(r):
    ck_los_restore(r)


def ck_los_restore_devsec(r):
    ck_los_restore(r)


def ck_los_cancel(r):
    common(r); no_reboot(r)
    expect(r, has_msg(r, "default settings will be restored") == 1, "armed")
    expect(r, has_msg(r, "[monit_optic] Cancelling restore default settings ...") == 1, "D1: the cancel arm works")
    expect(r, not has_msg(r, "Restoring default settings and rebooting"), "no restore")


def ck_los_window(r):
    common(r); no_reboot(r)
    expect(r, r["status"].get("los_edges") == "5", "5 losses in total (%s)" % r["status"].get("los_edges"))
    expect(r, not has_msg(r, "default settings will be restored"), "D1: never 5 inside the window -> never armed")


def ck_tx_off_o5(r):
    common(r); no_reboot(r)
    expect(r, ioctl(r, "optic bosa_tx_enable") == 1, "D2: TX re-enabled once after O7 ended (%d)" % ioctl(r, "optic bosa_tx_enable"))
    expect(r, has_msg(r, "optic tx disabled detected, re-renabled tx ...") == 1, "and logged")
    expect(r, has_msg(r, "emergency stop by the OLT") == 1, "O7 logged once while it lasted")
    expect(r, r["status"].get("tx_enable") == "1" and r["status"].get("tx_guard") == "tx_on", "TX on at the end")


def ck_tx_on_o5(r):
    common(r); no_reboot(r)
    expect(r, ioctl(r, "optic bosa_tx_enable") == 0, "D2: TX on -> never touched (stock: every tick)")


def ck_tx_off_o7(r):
    common(r); no_reboot(r)
    expect(r, ioctl(r, "optic bosa_tx_enable") == 0, "D2: O7 -> never re-enabled")
    expect(r, has_msg(r, "emergency stop by the OLT") == 1, "O7 logged once")
    expect(r, r["status"].get("tx_guard") == "wait_o7", "tx_guard wait_o7 (%s)" % r["status"].get("tx_guard"))
    expect(r, r["env_writes"] == 0, "not in O5: no env write")


def ck_tx_held(r):
    common(r); no_reboot(r)
    n = ioctl(r, "optic bosa_tx_enable")
    expect(r, 3 <= n <= 8, "D2: bounded retries while TX will not stay on (%d in 60 s)" % n)
    expect(r, has_msg(r, "re-renabled tx") == n, "every attempt logged")


def ck_fifo26(r):
    common(r); reboot_ok(r, "2", "reboot-fifo-overflow")
    expect(r, has_msg(r, "CRITICAL: FIFO[device] overflow count 26, rebooting...") == 1, "EMERG line")
    expect(r, [m["pri"] for m in r["syslog"] if "CRITICAL" in m.get("msg", "")] == [24], "LOG_DAEMON|LOG_EMERG")
    expect(r, not calls(r, "debug"), "rebootlog off: no debug")


def ck_fifo26_force(r):                           # the unit outlives OMNG_REBOOT_RETRY_AFTER_S: the monitor runs it again
    common(r); reboot_ok(r, "2", "reboot-fifo-overflow", forced=True)
    m = msgs(r)
    i_req = next((i for i, x in enumerate(m) if "reboot started (reboot-fifo-overflow)" in x), None)
    i_again = next((i for i, x in enumerate(m) if "still up 300 s after the reboot started" in x), None)
    expect(r, i_req is not None and i_again is not None and i_req < i_again, "started, then run again after 300 s")
    st = [x for x in r.get("stub_times", []) if x[1].startswith("reboot")]
    slack = 0 if r.get("vclock") else 1           # W817: virtual ms are exact; `date +%s` (a real run) rounds to 1 s
    expect(r, (len(st) == 2 and st[1][0] - st[0][0] >= 300 * r["scale_ms"] / 1000.0 - slack),
           "the second run waited the full 300 s (%s)" % st)


def ck_fifo26_refused(r):                         # #543: `reboot` itself fails -> sysrq-b still comes, the monitor waits
    common(r); reboot_ok(r, "2", "reboot-fifo-overflow")
    expect(r, has_msg(r, "reboot: `reboot` failed (1)") == 1, "#543: the failed request is logged")
    expect(r, has_msg(r, "the clean reboot did not complete within 20 s: sysrq-b") == 1, "#543: sysrq-b is logged")


def ck_fifo26_ubus_down(r):                       # #543: procd does not answer: `reboot` and sysrq-b all the same
    common(r); reboot_ok(r, "2", None)
    expect(r, has_msg(r, "could not stop procd's watchdog feeding (ubus exit 4)") == 1, "#543: the ubus failure is logged")
    expect(r, has_msg(r, "rebooting (%s)" % REBOOT_TEXT["reboot-fifo-overflow"]) == 1, "the reason is logged")


def ck_fifo26_ubus_slow(r):                       # W808: a slow procd answer (2 REAL s) is an answer, whatever the clock
    common(r); reboot_ok(r, "2", "reboot-fifo-overflow")
    expect(r, not has_msg(r, "could not stop procd's watchdog feeding"), "W808: a slow ubus answer is no timeout")


def ck_fifo26_fwslow(r):                          # W808: a slow env write (1 REAL s) finishes, whatever the clock
    common(r); reboot_ok(r, "2", "reboot-fifo-overflow")
    expect(r, not has_msg(r, "U-Boot env write of rebootcause failed") and not has_msg(r, "fw_setenv rebootcause failed"),
           "W808: a slow env write is no timeout")


def ck_fifo25(r):
    common(r); no_reboot(r)
    expect(r, r["status"].get("fifo_overflow_lines") == "25", "counted 25")


def ck_cop_default(r):
    common(r); no_reboot(r)
    expect(r, r["status"].get("cop_errorcode") == "-4001", "errorcode read (%s)" % r["status"].get("cop_errorcode"))
    expect(r, has_msg(r, "rebooting on it is off (gpon.onu.cop_reboot)") == 1, "one notice")
    expect(r, "rebootcause" not in r["env_changed"], "no rebootcause")


def ck_cop_optin(r):
    common(r); reboot_ok(r, "4", "reboot-cop")
    expect(r, has_msg(r, "copreboot triggered: errorcode -4001") == 1, "ERR line")
    expect(r, calls(r, "debug") == ["debug"], "debug collected")
    # W914 (TASKS #658 D3, omcid's ONE transport): stock's `omci_pipe meas 256 0 6 1` is omcid's `cli` method, called directly
    expect(r, calls(r, "ubus [call] [omcid] [cli]") == [r'ubus [call] [omcid] [cli] [{"line":"meas 256 0 6 1\n"}]']
           and not calls(r, "omci_pipe"), "ubus call omcid cli meas 256 0 6 1, no omci_pipe child")


def ck_retry_o1(r):
    common(r); reboot_ok(r, "1", "reboot-not-o5")
    expect(r, has_msg(r, "current reboot wait times: 0") == 1 and has_msg(r, "current reboot wait times: 1") == 1, "2 waits")
    expect(r, has_msg(r, "total rebootwait times reached, rebooting ...") == 1, "reboot line")
    expect(r, r["env_after"].get("reboottry") == "1", "reboottry n+1 = 1")
    expect(r, r["env_writes"] == 1, "reboottry + rebootcause in ONE batched write (%s)" % r["env_writes"])
    expect(r, len(envw(r)) == 1 and "[reboottry] [1]" in envw(r)[0] and "[rebootcause] [1]" in envw(r)[0],
           "ONE env write child for the batch (%s)" % envw(r))


def ck_lct_lost(r):
    common(r); no_reboot(r)
    expect(r, len(calls(r, "ping")) >= 4 and all(c.startswith("ping [-W] [1] [-c] [3] [192.168.1.") for c in calls(r, "ping")),
           "ping -W 1 -c 3 <ip> (argv, no shell)")
    expect(r, has_msg(r, "LCT link error, wait count: 0") >= 1, "wait logged")
    expect(r, has_msg(r, "LCT timeout, restarting port...") == 1, "restart logged")
    expect(r, ioctl(r, "lan_port_disable 0") == 1 and ioctl(r, "lan_port_enable 0") == 1, "port 0 disabled then enabled")
    expect(r, r["status"].get("lct_port_off") == "0", "F4: lct_port_off false after the window")


# ---- W492: regression checks for the W490 review findings
def ck_los_off_confirm(r):                        # F1
    common(r); no_reboot(r)
    expect(r, has_msg(r, "signal back: restoring default settings in") == 1, "confirming when the check was switched off")
    expect(r, has_msg(r, "LOS check switched off (gpon.onu.disable_sigstatus): restore cancelled") == 1, "F1: cancelled, logged")
    expect(r, has_msg(r, "Cancelling restore default settings ...") == 1, "F1: stock's cancel line")
    expect(r, not has_msg(r, "Restoring default settings and rebooting"), "F1: never restores when the check comes back")
    expect(r, r["status"].get("los_restore") == "idle", "F1: gesture idle at the end (%s)" % r["status"].get("los_restore"))


def ck_los_unreadable(r):                         # F1: an unreadable sample is never "signal present"
    common(r); no_reboot(r)
    expect(r, has_msg(r, "signal back: restoring default settings in") == 1, "confirming when the driver went away")
    expect(r, has_msg(r, "not read every second during the confirmation: restore cancelled") == 1, "F1: cancelled, logged")
    expect(r, not has_msg(r, "Restoring default settings and rebooting"), "F1: never restores after the driver is back")


def ck_lct_term(r):                               # F4
    common(r)
    expect(r, r["rc"] in (0, 124) and not calls(r, "reboot"), "stopped by TERM (rc %s)" % r["rc"])
    expect(r, has_msg(r, "stopping (signal 15)") == 1, "TERM received")
    expect(r, ioctl(r, "lan_port_disable 0") == 1, "the restart window was open")
    expect(r, ioctl(r, "lan_port_enable 0") == 1, "F4: port 0 re-enabled on SIGTERM inside the window")
    expect(r, has_msg(r, "LAN port 0 re-enabled (stopping)") == 1, "F4: logged")
    expect(r, r["status"].get("lct_port_off") == "0", "F4: monitor.json says the port is back")


def ck_lct_term_fwslow(r):                        # F4, W1038 (R4 #2): the lane before the wait for an env write in flight
    ck_lct_term(r)
    io, m = r["ioctl"], msgs(r)
    i_fw = next((i for i, l in enumerate(io) if "ENVWRITE start" in l), None)
    i_off = next((i for i, l in enumerate(io) if "lan_port_disable 0" in l), None)
    expect(r, i_fw is not None and i_off is not None and i_fw < i_off and not ioctl(r, "ENVWRITE end"),
           "the reboottry write was still running when the window opened (the scenario's premise)")
    i_en = next((i for i, l in enumerate(m) if "LAN port 0 re-enabled (stopping)" in l), None)
    i_job = next((i for i, l in enumerate(m) if "U-Boot env write of reboottry" in l or "reboottry reset" in l), None)
    expect(r, i_en is not None and (i_job is None or i_en < i_job),
           "W1038: port 0 re-enabled BEFORE the stop settles the env write in flight (enable at %s, the write's end at %s)"
           % (i_en, i_job))


def ck_lct_resume(r):                             # F4: a SIGKILLed instance's window is repaired by the next one
    common(r); no_reboot(r)
    expect(r, ioctl(r, "lan_port_enable 0") == 1 and ioctl(r, "lan_port_disable 0") == 0, "F4: port 0 enabled once")
    i_en = next((i for i, l in enumerate(r["ioctl"]) if "lan_port_enable 0" in l), None)
    i_rx = next((i for i, l in enumerate(r["ioctl"]) if "bosa_rx_status_get" in l), None)
    expect(r, i_en is not None and i_rx is not None and i_en < i_rx, "F4: ... at START, before the first tick")
    expect(r, not has_msg(r, "LAN port 0 re-enabled (stopping)"), "F4: not left for the SIGTERM path")
    expect(r, has_msg(r, "LAN port 0 re-enabled (left disabled by the previous monitor)") == 1, "F4: logged")
    expect(r, r["status"].get("lct_port_off") == "0", "F4: cleared")


def ck_tx_off_start(r):                           # F11
    common(r); no_reboot(r)
    expect(r, ioctl(r, "optic bosa_tx_enable") == 0, "F11: TX off since start -> never re-enabled")
    expect(r, has_msg(r, "has not been on since the monitor started") == 1, "F11: logged once")
    expect(r, r["status"].get("tx_guard") == "hold_start", "tx_guard hold_start (%s)" % r["status"].get("tx_guard"))


def ck_tx_deliberate(r):                          # F11
    common(r); no_reboot(r)
    expect(r, ioctl(r, "optic bosa_tx_enable") == 0, "F11: a deliberate disable is never undone")
    expect(r, has_msg(r, "not by the OLT (O7) or power saving: treated as deliberate") == 1, "F11: logged once")
    expect(r, r["status"].get("tx_guard") == "hold_deliberate" and r["status"].get("tx_enable") == "0",
           "tx_guard hold_deliberate, TX still off (%s)" % r["status"].get("tx_guard"))


def ck_tx_psm(r):                                 # F6
    common(r); no_reboot(r)
    expect(r, ioctl(r, "psm_fsm_state_get") >= 1, "the PSM state is read by ioctl")
    expect(r, has_msg(r, "power-save state 4 (the driver's own sleep): not re-enabling") == 1, "F6: logged once")
    expect(r, ioctl(r, "optic bosa_tx_enable") == 1, "F6: re-enabled once, after ACTIVE (%d)" % ioctl(r, "optic bosa_tx_enable"))
    i_en = next((i for i, l in enumerate(r["ioctl"]) if "optic bosa_tx_enable" in l), None)
    i_act = next((i for i, l in enumerate(r["ioctl"]) if "psm_fsm_state_get -> 1" in l), None)
    expect(r, i_en is not None and i_act is not None and i_act < i_en, "F6: the enable comes after PSM read ACTIVE again")


def ck_o5_fwfail(r):                              # F8
    common(r); no_reboot(r)
    n = len(envw(r))
    expect(r, 1 <= n <= 2 and not calls(r, "fw_setenv"), "F8: a failing env write backs off (%d calls in 65 s; W490 measured 7)" % n)
    expect(r, r["status"].get("env_failures") == str(n) and r["status"].get("env_writes") == "0",
           "F8: failures counted (%s), no write claimed" % r["status"].get("env_failures"))
    expect(r, has_msg(r, "reboottry reset failed") == n and has_msg(r, "next try in 60 s") == 1, "F8: one line per step")


def ck_o5_fwslow(r):                              # r626 D3 (W715 P9a/b)
    common(r); no_reboot(r)
    expect(r, r["env_changed"] == {"reboottry": ["2", "0"]} and r["env_writes"] == 1, "the reset is written once (%s)" % r["env_changed"])
    expect(r, r["status"].get("env_writes") == "1" and (r["status"].get("last_env_write") or "").startswith("reboottry@"),
           "the asynchronous write is counted and published")
    io = r["ioctl"]
    a = next((i for i, l in enumerate(io) if "ENVWRITE start" in l), None)
    b = next((i for i, l in enumerate(io) if "ENVWRITE end" in l), None)
    n = sum(1 for l in io[a:b] if "bosa_rx_status_get" in l) if a is not None and b is not None else -1
    expect(r, n >= 3, "P9a: the 1-s LOS reads go on while the env write runs (%d reads inside its 1 real s = 10 monitor-s; "
           "the pre-r626 synchronous write: 0)" % n)
    expect(r, r["tmp"].get("oltstatus1") == "1", "P9b: /tmp/oltstatus1 re-created after its removal (%r)" % r["tmp"].get("oltstatus1"))
    expect(r, has_msg(r, "[vlanexec_monitor] FSM O5 detected ...") == 2,
           "P9b: a removed oltstatus1 reads as 0 again, as before r626 (FSM O5 line x%d)" % has_msg(r, "[vlanexec_monitor] FSM O5 detected ..."))


def ck_nodrv_retry(r):                            # F5
    expect(r, r["rc"] == 124 and not calls(r, "reboot") and not envw(r) and not calls(r, "fw_setenv"), "F5: no reboot, no env write")
    expect(r, has_msg(r, "PLOAM state or LOS unreadable: not counted toward a reboot") == 1, "F5: logged once")
    expect(r, not has_msg(r, "waiting for reboot"), "F5: no wait counted")


def ck_o5_power_noise(r):                         # F2: live words rate-limited
    common(r); no_reboot(r)
    n = r.get("status_writes", 0)
    expect(r, 3 <= n <= 40 // 5 + 8, "F2: live values published at most every 5 s (%d writes in 40 s)" % n)
    p = num(r["status"].get("rx_power_raw"))
    expect(r, p is not None and p >= 130, "F2: the value is still published (%s)" % r["status"].get("rx_power_raw"))


def ck_kmsg_append(r):                            # F10
    common(r); reboot_ok(r, "2", "reboot-fifo-overflow")
    expect(r, has_msg(r, "CRITICAL: FIFO[device] overflow count 26, rebooting...") == 1, "F10: new records counted with the old")


# ---- TASKS #465 (W518): OUR IMAGE's gpon.onu.fifo_overflow_action (the img_* scenarios)
RESTART_CALL = "config_onu [omcid_restart_process] [monitor-fifo_overflow]"


def img_common(r):
    common(r)
    expect(r, r.get("img") is True, "ran the IMAGE build")
    want = {"img_fifo_reboot": "reboot", "img_fifo_log": "log"}.get(r["scenario"], "restart")
    expect(r, has_msg(r, "[unified_monitor] fifo_overflow_action=%s" % want) == 1, "the action is logged at start")
    expect(r, "rebootcause" not in r["env_changed"], "no rebootcause")


def ck_img_fifo_restart(r):
    img_common(r); no_reboot(r)
    expect(r, calls(r, "config_onu") == [RESTART_CALL], "one omcid restart through config_onu (%s)" % calls(r, "config_onu"))
    expect(r, has_msg(r, "FIFO[device] overflow: 26 new lines, an event subscriber stopped reading; restarting omcid") == 1,
           "the restart is logged once")
    expect(r, has_msg(r, "omcid restarted after the FIFO overflow") == 1, "its result is logged")
    expect(r, not has_msg(r, "CRITICAL"), "no reboot line")


def ck_img_fifo25(r):
    img_common(r); no_reboot(r)
    expect(r, not calls(r, "config_onu"), "25 lines: nothing")


def ck_img_fifo_reboot(r):
    common(r)
    expect(r, r.get("img") is True, "ran the IMAGE build")
    expect(r, has_msg(r, "[unified_monitor] fifo_overflow_action=reboot") == 1, "the action is logged at start")
    reboot_ok(r, "2", "reboot-fifo-overflow")
    expect(r, has_msg(r, "CRITICAL: FIFO[device] overflow count 26, rebooting...") == 1, "stock's EMERG line")
    expect(r, not calls(r, "config_onu"), "no restart")


def ck_img_fifo_log(r):
    img_common(r); no_reboot(r)
    expect(r, not calls(r, "config_onu"), "log: nothing restarted")
    expect(r, has_msg(r, "FIFO[device] overflow: 26 new lines; no action (gpon.onu.fifo_overflow_action=log)") == 1,
           "one line per episode (50 s = 4 checks)")


def ck_img_fifo_bad(r):
    img_common(r); no_reboot(r)
    expect(r, has_msg(r, "gpon.onu.fifo_overflow_action is not restart, reboot or log: using restart") == 1, "warned once")
    expect(r, calls(r, "config_onu") == [RESTART_CALL], "the default applies: restart")


def ck_img_fifo_notrunning(r):
    img_common(r); no_reboot(r)
    expect(r, calls(r, "config_onu") == [RESTART_CALL], "one attempt")
    expect(r, has_msg(r, "omcid is not running: the FIFO overflow lines were not its; nothing restarted") == 1, "logged")


def ck_img_fifo_failed(r):
    img_common(r); no_reboot(r)
    expect(r, has_msg(r, "omcid restart after the FIFO overflow failed (config_onu omcid_restart_process exit 2)") == 1, "logged")


def ck_img_fifo_old_lines(r):
    img_common(r); no_reboot(r)
    expect(r, calls(r, "config_onu") == [RESTART_CALL], "the old lines never count again (%d restarts in 400 s; img_fifo_again, the same length, proves a check after the gap)"
           % len(calls(r, "config_onu")))


def ck_img_fifo_again(r):
    img_common(r); no_reboot(r)
    expect(r, calls(r, "config_onu") == [RESTART_CALL] * 2, "two restarts: at 0 and after the 300-s gap (%d)"
           % len(calls(r, "config_onu")))
    expect(r, has_msg(r, "FIFO[device] overflow: 30 new lines; omcid was restarted") == 1, "the wait is logged once")
    expect(r, has_msg(r, "FIFO[device] overflow: 30 new lines, an event subscriber stopped reading") == 1,
           "the second restart counts only the 30 new lines")


def ck_img_kmsg_append(r):
    img_common(r); no_reboot(r)
    expect(r, calls(r, "config_onu") == [RESTART_CALL], "lines arriving later count with the first 20")


# ---- TASKS #574 (W727): the gpon reader
GPON_ERR = "cannot read /etc/config/gpon"


def gpon_err_pris(r):
    return [m["pri"] & 7 for m in r["syslog"] if GPON_ERR in m.get("msg", "")]


def ck_big_gpon(r):
    common(r); no_reboot(r)
    expect(r, not has_msg(r, GPON_ERR) and not has_msg(r, "cannot read uci gpon"), "#574: a 300 KB gpon file is read (no error)")
    expect(r, r["status"].get("txstatus") == "on", "#574: the user's enable_txstatus=1 is in force (%s)" % r["status"].get("txstatus"))
    expect(r, ioctl(r, "optic bosa_tx_enable") == 1, "#574: TX re-enabled once after O7 (the option acts: %d)"
           % ioctl(r, "optic bosa_tx_enable"))


def ck_gpon_breaks(r):
    common(r); no_reboot(r)
    expect(r, gpon_err_pris(r) == [3], "#574: ONE error line (LOG_ERR) when the file became unreadable (%s)" % gpon_err_pris(r))
    expect(r, has_msg(r, "the settings read before stay in force") == 1, "#574: says what applies")
    expect(r, r["status"].get("txstatus") == "on", "#574: the options last read stay in force (%s)" % r["status"].get("txstatus"))
    expect(r, ioctl(r, "optic bosa_tx_enable") == 1, "#574: and act: TX re-enabled once after O7 (%d)" % ioctl(r, "optic bosa_tx_enable"))


def ck_gpon_unreadable_start(r):
    common(r); no_reboot(r)
    expect(r, gpon_err_pris(r) == [3], "#574: ONE error line (LOG_ERR) at start (%s)" % gpon_err_pris(r))
    expect(r, has_msg(r, "the built-in defaults apply until it can be read") == 1, "#574: says what applies")
    expect(r, r["status"].get("txstatus") == "off", "#574: nothing was read: the defaults (txstatus off) — stock's "
           "behaviour on a failed `uci get` (%s)" % r["status"].get("txstatus"))


def ck_nodriver(r):
    expect(r, r["rc"] == 124, "shipped binary keeps running without a driver (rc %s)" % r["rc"])
    expect(r, has_msg(r, "Daemon started successfully") == 1, "startup line")
    expect(r, r["status"].get("ploam_state") == "unknown" and r["status"].get("los") == "unknown", "status says unknown")
    expect(r, r["env_writes"] == 0 and not r["calls"], "no action, no spawn, no env write")


def d1_verify(r):
    """D1 (r626, W715 P1): monitor_sim re-renders monitor.json every tick and checks the write decision monitor.c took from
    the document's INPUTS against the decision the pre-r626 monitor took from its TEXT (mon_sim.c mon_sim_status_check).
    Every tick of every scenario must agree; the hook must have run (a build without it would pass vacuously)."""
    expect(r, ioctl(r, "status_verify on") == 1, "D1: the status decision check ran (status_verify on)")
    bad = [l for l in r["ioctl"] if "STATUS_VERIFY MISMATCH" in l]
    expect(r, not bad, "D1: the input-based write decision == the text-based one on every tick (%s)" % bad[:2])



# ---- TASKS #583 (W740): omcid stuck (the img_stuck_* scenarios)
STUCK_CALL = "config_onu [omcid_restart_process] [monitor-omcid_stuck]"
STUCK_LINE = "omcid takes no OMCI: "


def stuck_common(r, want_action="restart"):
    common(r)
    expect(r, r.get("img") is True, "ran the IMAGE build")
    expect(r, has_msg(r, "[unified_monitor] fifo_overflow_action=%s" % want_action) == 1, "the action is logged at start")
    expect(r, not calls(r, "config_onu [omcid_restart_process] [monitor-fifo_overflow]"), "no FIFO-overflow restart (no lines)")


def ck_img_stuck(r):
    stuck_common(r); no_reboot(r)
    expect(r, calls(r, "config_onu") == [STUCK_CALL], "one omcid restart through config_onu (%s)" % calls(r, "config_onu"))
    m = [x for x in msgs(r) if STUCK_LINE in x]
    expect(r, len(m) == 1 and "restarting omcid (gpon.onu.fifo_overflow_action=restart)" in m[0], "the verdict logged once (%s)" % m)
    if m:
        g = re.search(r"(\d+) messages from the OLT reached the driver in (\d+) s", m[0])
        expect(r, g is not None and int(g.group(1)) >= 5 and 20 <= int(g.group(2)) <= 30,
               "the verdict 20-30 s after the page stopped, >= 5 frames counted (%s)" % (str(g.groups()) if g else m[0],))
    expect(r, has_msg(r, "omcid restarted: it had stopped taking the OLT's OMCI messages") == 1, "its result logged")
    t = [ts for ts, c in r["stub_times"] if c.startswith("config_onu")]
    expect(r, len(t) == 1, "one config_onu run (%d)" % len(t))


def ck_img_stuck_idle(r):
    stuck_common(r); no_reboot(r)
    expect(r, not calls(r, "config_onu") and not has_msg(r, STUCK_LINE), "a silent OLT is not a stuck omcid")


def ck_img_stuck_nohook(r):
    stuck_common(r); no_reboot(r)
    expect(r, not calls(r, "config_onu") and not has_msg(r, STUCK_LINE), "a page that never moved proves nothing")


def ck_img_stuck_dl(r):
    stuck_common(r); no_reboot(r)
    expect(r, not calls(r, "config_onu") and not has_msg(r, STUCK_LINE), "a running download: no verdict")


def ck_img_stuck_log(r):
    stuck_common(r, "log"); no_reboot(r)
    expect(r, not calls(r, "config_onu"), "log: nothing restarted")
    expect(r, has_msg(r, "none reached omcid; no action (gpon.onu.fifo_overflow_action=log)") == 1, "one line for the episode")


def ck_img_stuck_reboot(r):
    common(r)
    expect(r, r.get("img") is True, "ran the IMAGE build")
    reboot_ok(r, "2", "reboot-omcid-stuck")
    expect(r, r["env_changed"].get("rebootcause", [None, None])[1] == "2", "rebootcause 2 (%s)" % r["env_changed"])
    expect(r, has_msg(r, "CRITICAL: omcid takes no OMCI (") == 1, "the EMERG line")
    expect(r, not calls(r, "config_onu"), "no restart")


def ck_img_stuck_noproc(r):
    stuck_common(r); no_reboot(r)
    expect(r, not calls(r, "config_onu"), "no driver count: nothing restarted")
    expect(r, has_msg(r, "cannot read the OMCI count in /proc/driver/onu/status") == 1, "logged once")


def ck_img_stuck_o1(r):
    stuck_common(r); no_reboot(r)
    expect(r, not calls(r, "config_onu") and not has_msg(r, STUCK_LINE), "O5 left before the verdict and never back: nothing")


def stuck_one(r, lo, hi):
    """W757: exactly one stuck restart, its verdict line naming >= 5 frames and lo..hi s of page standing still"""
    expect(r, calls(r, "config_onu") == [STUCK_CALL], "one omcid restart through config_onu (%s)" % calls(r, "config_onu"))
    m = [x for x in msgs(r) if STUCK_LINE in x]
    expect(r, len(m) == 1 and "restarting omcid (gpon.onu.fifo_overflow_action=restart)" in m[0], "the verdict logged once (%s)" % m)
    if m:
        g = re.search(r"(\d+) messages from the OLT reached the driver in (\d+) s", m[0])
        expect(r, g is not None and int(g.group(1)) >= 5 and lo <= int(g.group(2)) <= hi,
               "the verdict %d-%d s after the page stopped, >= 5 frames counted (%s)" % (lo, hi, str(g.groups()) if g else m[0]))
    expect(r, has_msg(r, "omcid restarted: it had stopped taking the OLT's OMCI messages") == 1, "its result logged")


def ck_img_stuck_flap(r):
    stuck_common(r); no_reboot(r)
    expect(r, has_msg(r, "[vlanexec_monitor] ONU reached O5 state...") >= 2, "the monitor saw the O5 exits (re-entries logged)")
    stuck_one(r, 20, 60)


def ck_img_stuck_deaf(r):
    stuck_common(r); no_reboot(r)
    expect(r, calls(r, "config_onu") == [STUCK_CALL], "one omcid restart through config_onu (%s)" % calls(r, "config_onu"))
    m = [x for x in msgs(r) if "omcid answers no OMCI: " in x]
    expect(r, len(m) == 1 and "restarting omcid (gpon.onu.fifo_overflow_action=restart)" in m[0], "verdict B logged once (%s)" % m)
    if m:
        g = re.search(r"omcid read (\d+) requests from the OLT and answered none in (\d+) s", m[0])
        # W817: on the virtual clock the verdict is the FIRST tick at or after MON_STUCK_S (20 s) of silence — ticks are 2 s
        # apart with the signal present, counted from the tick that saw the last answer — so 20 (a tick early is 18, a tick
        # late 22: mutants stall_early / stall_late); a real-time run (sbs) keeps the 20-30 s window of its noisy clock
        hi = 21 if r.get("vclock") else 30
        expect(r, g is not None and int(g.group(1)) >= 5 and 20 <= int(g.group(2)) <= hi,
               "verdict B 20-%d s after the last answer, >= 5 requests (%s)" % (hi, str(g.groups()) if g else m[0],))
    expect(r, not has_msg(r, STUCK_LINE), "no verdict A: omcid reads every frame")
    expect(r, has_msg(r, "omcid restarted: it had stopped taking the OLT's OMCI messages") == 1, "its result logged")


def ck_img_stuck_respawn(r):
    stuck_common(r); no_reboot(r)
    expect(r, not calls(r, "config_onu") and not has_msg(r, STUCK_LINE),
           "a respawned omcid that has not taken a frame yet is not stuck (%s)" % calls(r, "config_onu"))


def ck_img_stuck_dead(r):
    stuck_common(r); no_reboot(r)
    expect(r, not calls(r, "config_onu") and not has_msg(r, STUCK_LINE),
           "the document of an omcid that has exited names no instance (%s)" % calls(r, "config_onu"))


def ck_img_stuck_swap(r):
    stuck_common(r); no_reboot(r)
    expect(r, not calls(r, "config_onu") and not has_msg(r, STUCK_LINE),
           "a new omcid's document (its own pid, counts from 0) starts a new instance (%s)" % calls(r, "config_onu"))


def ck_img_stuck_respawn2(r):
    stuck_common(r); no_reboot(r)
    stuck_one(r, 20, 35)

def vclock_ok(r, mode):
    """W817: in the fast suite OUR runs live on player.py's virtual clock; a run whose clock broke (a stall, the real safety
    cap, a run that ended before its virtual end) is a failure by name, never a verdict; a stub delay (mon_vsleep) that did
    not happen fails too (a slow-program scenario would otherwise pass vacuously)"""
    vc = r.get("vclock")
    if mode == "fast":
        expect(r, vc is not None, "W817: ran on the virtual clock (player.py without --real/--strace)")
    if vc is not None:
        expect(r, not vc.get("broken"), "W817: BROKEN virtual clock: %s" % vc.get("broken"))
    expect(r, not ioctl(r, "MON_VSLEEP FAILED"), "W817: a stub's mon_vsleep failed (%s)" % [l for l in r["ioctl"] if "MON_VSLEEP" in l])


def run_check(fn, r, *a):
    """one checker on one result: a crash is a FAILURE by name (the other scenarios are still checked)"""
    try:
        fn(r, *a)
    except Exception as e:                            # noqa: BLE001 — any crash of a check is a defect of the check
        FAILS.append("%s/%s: CHECKER CRASHED in %s: %r" % (r.get("scenario"), r.get("which"), fn.__name__, e))


CHECKS = {k[3:]: v for k, v in globals().items() if k.startswith("ck_")}


def load(d, s, which):
    p = os.path.join(d, "%s.%s.json" % (s, which))
    if not os.path.exists(p):
        FAILS.append("%s/%s: RESULT MISSING (%s) — the scenario did not run" % (s, which, p))
        return None
    return json.load(open(p))


def row(r):
    if r is None:
        return ["(missing)"] * 7
    c = collections.Counter(x.split(" [")[0] for x in r["calls"])
    act = []
    if calls(r, "reboot"): act.append("REBOOT")
    if calls(r, "passwd"): act.append("passwd -d")
    txe = ioctl(r, "bosa_tx_enable") + len(calls(r, "optic [bosa_tx_enable]"))
    if txe: act.append("tx_enable x%d" % txe)
    lp = ioctl(r, "lan_port_disable") + len(calls(r, "onu [lan_port_disable]"))
    if lp: act.append("lan_port toggle x%d" % lp)
    env = ",".join("%s=%s" % (k, v[1]) for k, v in sorted(r["env_changed"].items()) if k != "reboottry") or "-"
    sp = r.get("spawns") or {}
    rate = "%.1f" % (60.0 * sp.get("direct_children", 0) / max(r["elapsed_real_s"], 1)) if sp else "?"
    return [" ".join(act) or "-", "reboottry" + ("->" + r["env_after"].get("reboottry", "?") if "reboottry" in r["env_changed"] else " same"),
            env, str(r["env_writes"]), str(sp.get("direct_children", "?")), rate, str(sp.get("processes", "?"))]


def main():
    mode, d = sys.argv[1], sys.argv[2]
    names = [k for k in CHECKS if k != "nodriver"]
    for s in names:
        r = load(d, s, "ours")
        if r:
            run_check(CHECKS[s], r)
            run_check(d1_verify, r)
            run_check(vclock_ok, r, mode)
    if mode == "fast":
        r = load(d, "nodriver", "shipped")
        if r: run_check(ck_nodriver, r)
    else:
        r = load(d, "nodriver", "ours")
        if r: run_check(ck_nodriver, r)
        hdr = ["scenario", "who", "actions", "reboottry", "other env changes", "env writes", "spawned", "spawned/min", "procs"]
        lines = []
        for s in names + ["nodriver"]:
            for w in ("stock", "ours"):
                rr = load(d, s, w)
                lines.append([s, w] + row(rr))
        wid = [max(len(str(x[i])) for x in [hdr] + lines) for i in range(len(hdr))]
        with open(sys.argv[3], "w") as f:
            for x in [hdr] + lines:
                f.write(" | ".join(str(v).ljust(wid[i]) for i, v in enumerate(x)).rstrip() + "\n")
        print(open(sys.argv[3]).read())
    keep = os.environ.get("MON_STATUS_KEEP")            # test-status-json: the o5_steady document + its canaries
    r = load(d, "o5_steady", "ours") if keep else None
    if r and r.get("status_doc") and not FAILS:
        os.makedirs(keep, exist_ok=True)
        with open(os.path.join(keep, "monitor.json"), "w", encoding="latin1") as f:
            f.write(r["status_doc"])
        with open(os.path.join(keep, "monitor.canaries"), "w") as f:
            f.write("\n".join(r.get("canaries", [])) + "\n")
    for f in FAILS:
        print("FAIL", f)
    n = len(names) + 1
    print("check.py %s: %d scenario(s), %d failed assertion(s)" % (mode, n, len(FAILS)))
    sys.exit(1 if FAILS else 0)


if __name__ == "__main__":
    main()
