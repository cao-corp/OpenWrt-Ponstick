#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""player.py — W476 monitor scenario player (TEST ONLY; never touches a device, never the live unit).

Runs ONE scenario against either monitor inside the sandbox made by sbx/setup.sh:
  ours  = /cfg/w476/bin/monitor_sim  (the shipped objects + the fake driver mon_sim.c)   clock: --scale ms per second,
          on this player's VIRTUAL clock (W817, class Vclock + mon_vclock.c) unless --real or --strace
  stock = stock2's /opt/lantiq/bin/monitor (real onu/optic tools via clishim.c)           clock: always 1000 ms, real
  shipped = /cfg/w476/bin/monitor, the SHIPPED binary (no fake driver: its ioctls hit regular files -> ENOTTY); real clock
Virtual clock (the fast suite): every monitor second is --scale VIRTUAL ms; the timeline is applied at exact monitor seconds
counted from the monitor's own start; a program the monitor runs (a stub, the real fw_setenv) takes no virtual time; a stub
that must be slow sleeps on the virtual clock (mon_vsleep); the run ends at the scenario's virtual end. The host's load changes
how long a run takes, never what it observes. A run whose clock broke (stall, real cap) says so in "vclock".broken — check.py
fails it by name, never a silent pass.
Both see the SAME driver: this player renders a driver-state model into /cfg/w476/cli/<dev>.<verb>.txt (read by
mon_sim.c and by clishim.c), the kernel log into /cfg/dmesg.out (stock's `dmesg` stub) AND /dev/kmsg (ours), the OLT-type
replies into /cfg/omci_pipe.meadg.out (stock's `omci_pipe meadg`) AND /cfg/ubus.call.out (ours since W908: `ubus call omcid
me.get`, the attribute as `raw` hex), ping output into /cfg/ping.out (W467 stubs, used by both), and this boot's kernel command
line into /proc/cmdline (ethaddr= = the env's at the start, as U-Boot's addmisc passes it: the restore's MACs).
The U-Boot env is W467's SYNTHETIC env in a FILE (/dev/mtd1); uci and fw_setenv are stock2's real binaries.

usage: player.py <workdir> <scenario> <ours|stock|shipped> <out.json> [--scale MS] [--strace] [--real]
       player.py --list
Output: one JSON document with every observable (see collect()). Timeline times are MONITOR SECONDS.
⛔ Every host path is resolved and must stay inside <workdir>/sbx/root (the rootfs has absolute symlinks: var -> /tmp).
"""
import collections, ctypes, hashlib, json, os, re, select, shutil, signal, socket, struct, subprocess, sys, threading, time, zlib

# #452: a LOID / password planted in the monitor's own config; no status file may ever carry it (check.py asserts)
CANARY_UCI = {"loid": "CANARYLOID77", "lpwd": "CANARYPWD77", "ploam_password": "CANARYPLOAM77"}
STATUS_REL = "tmp/run/omci-ng/monitor.json"   # /var/run/omci-ng/monitor.json inside (var -> /tmp in the stock2 rootfs)


def legacy_view(doc):
    """monitor.json -> the pre-#452 key=value names with string values, so the scenario assertions stay as written"""
    if not isinstance(doc, dict) or not isinstance(doc.get("monitor"), dict):
        return {}
    m = doc["monitor"]
    def s(v):
        return "unknown" if v is None else ("1" if v is True else "0" if v is False else str(v))
    o = {"schema": doc.get("schema"), "tool": doc.get("version"), "pid": s(doc.get("pid")), "uptime_s": s(doc.get("uptime_s")),
         "tick": s(m.get("tick"))}
    pl = m.get("ploam", {})
    o["ploam_state"] = "unknown" if pl.get("state") is None else "O%d" % pl["state"]
    o["ploam_previous"] = "unknown" if pl.get("previous") is None else "O%d" % pl["previous"]
    op = m.get("optic", {})
    for k in ("los", "rx_power_raw", "tx_enable", "tx_bias_raw", "tx_mod_raw"):
        o[k] = s(op.get(k))
    ck = m.get("checks", {})
    o["sigstatus"] = "on" if ck.get("sigstatus") else "off"
    o["txstatus"] = "on" if ck.get("txstatus") else "off"
    o["cop_reboot"] = "on" if ck.get("cop_reboot") else "off"
    lo = m.get("los", {})
    o["los_edges"], o["los_edges_window"] = s(lo.get("edges")), s(lo.get("edges_window"))
    o["los_restore"], o["los_restore_window_s"] = str(lo.get("restore")), s(lo.get("window_s"))
    o["tx_reenables"] = s(m.get("tx_reenables"))
    if isinstance(m.get("kmsg"), dict):
        o["fsm_o5_lines"] = s(m["kmsg"].get("fsm_o5"))
        o["ploam_lost_lines"] = s(m["kmsg"].get("ploam_lost"))
        o["fifo_overflow_lines"] = s(m["kmsg"].get("fifo_overflow"))
    if m.get("cop_errorcode") is not None:
        o["cop_errorcode"] = s(m["cop_errorcode"])
    o["olt_vendor"] = m.get("olt_vendor")
    rb = m.get("reboot", {})
    o["reboottrynum"], o["rebootwaitnum"] = s(rb.get("trynum")), s(rb.get("waitnum"))
    if rb.get("env_reboottry") is not None:
        o["env_reboottry"], o["env_rebootcause"] = rb["env_reboottry"], rb.get("env_rebootcause")
    for k in ("lct_restarts", "env_writes", "env_failures", "spawns", "lct_port_off", "tx_guard"):
        o[k] = s(m.get(k))
    o["last_env_write"], o["last_action"] = m.get("last_env_write"), m.get("last_action")
    return o

# ------------------------------------------------------------------------------------------ driver-state model
DEFAULT = dict(ploam=5, prev=4, los=0, tx=1, pth_high=0, gpetr=0, fifo=0, fsm_o5=1, ploam_lost=0,
               meadg="48 57 54 43", rc75=0, ping="ok", tx_hold=False, power=100, psm=1, rx_gone=False,
               page=None, dls=0, dle=0, drv=None,   # TASKS #583: omcid's OMCI count (omcid.json; None = no document), mod_onu's
               omcid=4242,                          # W757: the pid of the running omcid (/proc/<pid>/exe), None = none
               rsp=None)                            # W757: omcid's upstream responses, None = one per downstream message

FILES = {
    "ploam": "onu.ploamsg", "prev": "onu.ploamsg",
    "los": "optic.bosa_rx_status_get", "power": "optic.bosa_rx_status_get",
    "tx": "optic.bosa_tx_status_get", "pth_high": "optic.bosa_tx_status_get",
    "gpetr": "onu.gpetr",
    "psm": "onu.psm_fsm_state_get",
    "rx_gone": "optic.bosa_rx_status_get",
}


def render_cli(st, name):
    if name == "onu.ploamsg":
        return "errorcode=0 curr_state=%d previous_state=%d elapsed_msec=1000 \n" % (st["ploam"], st["prev"])
    if name == "optic.bosa_rx_status_get":
        return ("errorcode=0 rx_enable=1 meas_power_1490_rssi=%d meas_voltage_1490_rssi=1 meas_current_1490_rssi=1 "
                "meas_voltage_1550_rf=0 meas_voltage_1550_rssi=0 loss_of_signal=%d loss_of_lock=0 power_threshold_high=0 "
                "power_threshold_low=0 \n" % (st["power"], st["los"]))
    if name == "optic.bosa_tx_status_get":
        return ("errorcode=0 tx_enable=%d bias_current=1 modulation_current=1 power=0 laser_threshold=1 slope_efficiency=1 "
                "power_threshold_high=%d power_threshold_low=0 \n" % (st["tx"], st["pth_high"]))
    if name == "onu.gpetr":
        return "errorcode=%d index=10 valid=1 \n" % st["gpetr"]
    if name == "onu.psm_fsm_state_get":                # W492: oracle CLI reply format (strings of mod_onu.ko)
        return "errorcode=0 state_curr=%d state_prev=1 \n" % st["psm"]
    raise KeyError(name)


def omcid_doc(st, pid):
    """TASKS #632 step 3 (W830): OUR omcid's status document /var/run/omci-ng/omcid.json as the monitor reads it (until then
    lib_hook.so's stats page): the envelope (tool omcid, pid = the omcid that wrote it — a dead one's stays), and the omcid
    section's `omci` counts (omcid_ubusapi.c's rendering): down = requests = `page` (every downstream message an OLT request),
    answers = `rsp`, or every request answered when rsp is None (W757); the software download counts dls / dle."""
    page = st["page"]
    ans = page if st.get("rsp") is None else st["rsp"]
    return json.dumps({"schema": "omci-ng/1", "tool": "omcid", "version": "omci-utils-ng omcid 1", "pid": pid,
                       "omcid": {"version": 1, "mib_state": {"gen": 1, "resets": {"olt": 0}},
                                 "olt": {"known": False},
                                 "omci": {"down": page, "requests": page, "answers": ans, "send_failed": 0,
                                          "sw_download": {"start": st["dls"], "end": st["dle"]}}},
                       "uptime_s": 1, "updated_s": 1}, separators=(",", ":")) + "\n"


def onu_status(st):
    """TASKS #583: mod_onu's /proc/driver/onu/status, the lines around "OMCI downstream" (a signed %d)"""
    v = st["drv"] & 0xffffffff
    v = v - (1 << 32) if v >= 1 << 31 else v
    return ("spinlocks\nPLOAM[0]\ncurrent state = %d\nprevious state = %d\nNFC FIFO mask = 0x0\n"
            "OMCI downstream = %d\nOMCI dropped downstream = 0\nOMCI upstream = %d\n" % (st["ploam"], st["prev"], v, v))


def stuck_tl(still_at, until, drv0=1000, step=1, page0=10, moves=5):
    """TASKS #583: the page moves once a second up to `still_at` (page0+1 .. page0+moves), then stands; the driver counts
    `step` OLT frames a second from still_at+1 to `until`"""
    tl = [(still_at - moves + k, dict(page=page0 + k)) for k in range(1, moves + 1)]
    tl += [(t, dict(drv=drv0 + (t - still_at) * step)) for t in range(still_at + 1, until + 1)]
    return tl


def flap_tl(still_at, until, out, drv0=1000, page0=10, moves=5):
    """W757 (the r637 live stall): the page moves once a second up to `still_at`, then stands; the PON leaves O5 over each
    [a, b) in `out` (curr_state 1) and comes back; the OLT's frames reach the driver one a second only while in O5"""
    tl = [(still_at - moves + k, dict(page=page0 + k)) for k in range(1, moves + 1)]
    drv = drv0
    for t in range(still_at + 1, until + 1):
        ev = {}
        for a, b in out:
            if t == a:
                ev.update(ploam=1, prev=5)
            if t == b:
                ev.update(ploam=5, prev=4)
        if not any(a <= t < b for a, b in out):
            drv += 1
            ev["drv"] = drv
        if ev:
            tl.append((t, ev))
    return tl


def deaf_tl(stop_at, until, drv0=1000, page0=10, moves=5):
    """W757 verdict B: the page moves once a second throughout (omcid's reader takes every frame, the driver count follows),
    the answers stop at `stop_at` (rsp frozen at the page count then)"""
    tl = [(stop_at - moves + k, dict(page=page0 + k, drv=drv0 + k)) for k in range(1, moves + 1)]
    tl.append((stop_at, dict(rsp=page0 + moves)))
    tl += [(t, dict(page=page0 + moves + (t - stop_at), drv=drv0 + moves + (t - stop_at))) for t in range(stop_at + 1, until + 1)]
    return tl


def kmsg_lines(st):
    L = ["Linux version 3.10.108 (sandbox)"]
    L += ["[gpon] FSM O5 entered"] * st["fsm_o5"]
    L += ["[gpon] PLOAM Rx - message lost"] * st["ploam_lost"]
    L += ["onu: FIFO[device] overflow"] * st["fifo"]
    return L


# ------------------------------------------------------------------------------------------ scenarios
# each: dur (monitor seconds), uci (gpon.onu options), init (state overrides), tl [(t, {changes})], note
def los_flaps(t0, n, period=4, on=2):
    """n plug cycles: signal lost at t0 + k*period, back `on` s later"""
    tl = []
    for k in range(n):
        tl.append((t0 + k * period, {"los": 1}))
        tl.append((t0 + k * period + on, {"los": 0}))
    return tl


FWSLOW_LCT = 25      # W1038: virtual seconds the lct_term_fwslow write takes (it must still be running at the TERM)

SCEN = {
    "o5_steady": dict(dur=65, uci={}, init={}, tl=[],
                      note="O5, signal present, all options default: the steady state"),
    # TASKS #632 step 3 (W830): o5_mib_settling (W760: the OLT-type reads refused by omci_pipe's MIB-quiet gate, exit 75) became
    # this guard when the gate left — omci_pipe's rc is not read, as stock: an answer with exit 75 is parsed at the first read
    "o5_pipe_rc_ignored": dict(dur=20, uci={}, init=dict(rc75=1), tl=[],
                               note="O5, the OLT-type reader answering but exiting non-zero (stock's omci_pipe 75, ours' ubus 4): "
                                    "parsed at the first read, as stock — the OLT type at once, one read of ME 131"),
    "o5_env_zero": dict(dur=40, uci={}, init={}, env=dict(reboottry="0"), tl=[(8, dict(ploam=1, prev=5)), (16, dict(ploam=5, prev=4))],
                        note="#395: env reboottry already 0, O5 -> O1 -> O5: NO env write at all"),
    "respawn_json": dict(dur=12, uci={}, init={}, env=dict(reboottry="0"), tl=[], prestatus="json",
                         note="#452: monitor.json left by a previous instance: env_writes / last_env_write carried over"),
    "respawn_legacy": dict(dur=12, uci={}, init={}, env=dict(reboottry="0"), tl=[], prestatus="legacy",
                           note="W908 (D2 #658): the pre-#452 /tmp/gpon_monitor.status is neither read nor removed"),
    "o5_from_o1": dict(dur=40, uci={}, init=dict(ploam=1, prev=0, fsm_o5=0), tl=[(12, dict(ploam=5, prev=4, fsm_o5=1))],
                       note="O1 -> O5 transition: O5 log, reboottry reset once, oltstatus, OLT type"),
    "los_default": dict(dur=100, uci={}, init={}, tl=los_flaps(4, 20),
                        note="20 fibre re-plugs (a flapping fibre), options default: stock restores by default; D1 off"),
    "los_restore": dict(dur=50, uci=dict(los_restore="1", los_restore_window="120"), init={}, tl=los_flaps(4, 5),
                        note="D1 on: 5 re-plugs within the window, then the signal stays; the unit's valid ethaddr is KEPT (F13-equivalent)"),
    "los_restore_noeth": dict(dur=50, uci=dict(los_restore="1", los_restore_window="120"), init={}, env=dict(ethaddr=""),
                              tl=los_flaps(4, 5),
                              note="D1 on, env ethaddr ABSENT: restore writes stock's ac:9a:96:00:00:00 (F13-equivalent)"),
    "los_restore_lctdef": dict(dur=50, uci=dict(los_restore="1", los_restore_window="120"), init={},
                               env=dict(ipaddr="192.168.1.1", gatewayip=""), tl=los_flaps(4, 5),
                               note="D1 on, env already at the reset defaults (W861: 192.168.1.1, no gatewayip): only reboottry written"),
    # the MACs' one home (N3; src/common/omng_mac_home.h): a configuration whose lct names its device, with an (anonymous,
    # config_generate's) `config device` for lct0 and one for host (host named by the interface's legacy ifname) — the restore's
    # derived MACs go into THOSE sections, the ones netifd honours; the interfaces' own macaddr (netifd ignores them beside the
    # sections) are left as they were
    "los_restore_devsec": dict(dur=50, uci=dict(los_restore="1", los_restore_window="120"), init={}, tl=los_flaps(4, 5),
                               netrep=[("\toption ifname 'lct0'\n", "\toption ifname 'lct0'\n\toption device 'lct0'\n")],
                               netadd="\nconfig device\n\toption name 'lct0'\n\toption macaddr '02:aa:bb:cc:dd:01'\n"
                                      "\nconfig device\n\toption name 'host'\n\toption macaddr '02:aa:bb:cc:dd:09'\n",
                               note="D1 on, lct0 and host have device sections: the derived MACs land in them, not in the interfaces"),
    "los_cancel": dict(dur=50, uci=dict(los_restore="1", los_restore_window="120"), init={},
                       tl=los_flaps(4, 5) + [(29, {"los": 1}), (31, {"los": 0})],
                       note="D1 on: 5 re-plugs, then one more loss inside the confirmation period -> cancel"),
    "los_window": dict(dur=70, uci=dict(los_restore="1", los_restore_window="20"), init={},
                       tl=los_flaps(4, 3, 4) + los_flaps(40, 2, 4),
                       note="D1 on, window 20 s: 3 re-plugs, a pause, 2 more -> never 5 inside the window"),
    "tx_off_o5": dict(dur=30, uci=dict(enable_txstatus="1"), init=dict(tx=1),
                      tl=[(6, dict(tx=0, ploam=7, prev=5)), (12, dict(ploam=2, prev=7))],
                      note="D2: TX off by O7 (the OLT), O7 ends and TX stays off -> re-enabled once, logged"),
    "tx_on_o5": dict(dur=30, uci=dict(enable_txstatus="1"), init=dict(tx=1, pth_high=0), tl=[],
                     note="D2: txstatus on, TX on (power_threshold_high=0) -> stock re-enables every tick (field 8)"),
    "tx_off_o7": dict(dur=30, uci=dict(enable_txstatus="1"), init=dict(tx=1, ploam=2, prev=1),
                      tl=[(6, dict(tx=0, ploam=7, prev=2))],
                      note="D2: txstatus on, TX switched off by O7 (emergency stop) -> never re-enabled"),
    "tx_held": dict(dur=60, uci=dict(enable_txstatus="1"), init=dict(tx=1),
                    tl=[(4, dict(tx=0, ploam=7, prev=5, tx_hold=True)), (8, dict(ploam=5, prev=7))],
                    note="D2: TX off by O7, O7 ends, TX will not stay on -> bounded retries, each logged"),
    # stock's FIFO overflow reboot is the image's fifo_overflow_action=reboot (the default is restart: the img_* scenarios)
    "fifo26": dict(dur=20, uci=dict(fifo_overflow_action="reboot"), init=dict(fifo=26), tl=[],
                   note="26 FIFO overflow lines, action reboot -> rebootcause 2 + reboot (tick 0)"),
    # dur = a cap (#512): the monitor exits by itself ~326 monitor-s in (300 + the second run's 20-s grace + 5); at scale 20
    # a tight cap left too little real slack under CPU load (the run was cut at the cap, rc 124, before that exit)
    "fifo26_force": dict(dur=600, uci=dict(fifo_overflow_action="reboot"), init=dict(fifo=26), tl=[], scale=20,
                         note="#543: the unit never resets (sandbox): 300 monitor-s later the monitor runs the reboot again, exit 0"),
    "fifo26_refused": dict(dur=20, uci=dict(fifo_overflow_action="reboot"), init=dict(fifo=26), tl=[],
                           cfg={"reboot.rc": "1"}, note="#543: `reboot` (clean) exits 1: logged, sysrq-b 20 s later all the same"),
    "fifo26_ubus_down": dict(dur=20, uci=dict(fifo_overflow_action="reboot"), init=dict(fifo=26), tl=[],
                             cfg={"ubus.-t.rc": "4", "ubus.-t.out": ""},
                             note="#543: procd does not answer the watchdog stop: logged, `reboot` and sysrq-b all the same"),
    # W808 (r658's bless: fifo26_force logged "could not stop procd's watchdog feeding (ubus: -145)" on a loaded host): the
    # bound on ubus is WALL-CLOCK (omng_reboot.c child_ms) — the fast clock must not turn a slow answer into a timeout. Here
    # procd answers 2 REAL s late = 20 monitor-s at scale 100, past the old tick-scaled 10-monitor-s bound
    "fifo26_ubus_slow": dict(dur=50, uci=dict(fifo_overflow_action="reboot"), init=dict(fifo=26), tl=[],
                             cfg={"ubus.-t.delay": "2"},
                             note="W808: procd answers the watchdog stop 2 real s late: still 'stopped', logged once"),
    # W808: the same rule for the monitor's OWN children (monitor.c child_ms): fw_setenv takes 1 REAL s (a slow erase) =
    # 50 monitor-s at scale 20, past the old tick-scaled 30-monitor-s bound (600 ms): "fw_setenv rebootcause failed (-145)"
    # and rebootcause never written — what a loaded host did to fifo26_force (2 of 12 runs, W808)
    "fifo26_fwslow": dict(dur=300, uci=dict(fifo_overflow_action="reboot"), init=dict(fifo=26), tl=[], fwslow=1, scale=20,
                          note="W808: fw_setenv takes 1 real s at a 20-ms monitor second: the cause is still written"),
    "fifo25": dict(dur=20, uci={}, init=dict(fifo=25), tl=[], note="25 lines -> nothing"),
    "cop_default": dict(dur=25, uci={}, init=dict(gpetr=-4001), tl=[],
                        note="gpetr 10 1 errorcode -4001, options default"),
    "cop_optin": dict(dur=25, uci=dict(cop_reboot="1"), init=dict(gpetr=-4001), tl=[],
                      note="gpetr -4001 with the new opt-in cop_reboot=1 (ours only; stock has no such option)"),
    "retry_o1": dict(dur=50, uci=dict(tryreboot="1", totalrebootwait="2", totalreboottry="3"),
                     init=dict(ploam=1, prev=0, fsm_o5=0), tl=[],
                     note="stuck in O1 with signal, tryreboot on: 2 waits then reboottry/rebootcause + reboot"),
    "lct_lost": dict(dur=70, uci=dict(lct_restart_try="1", total_lct_wait="1", total_lct_try="2",
                                      trackip1="192.168.1.2", trackip2="192.168.1.3"),
                     init=dict(ping="lost"), tl=[],
                     note="LCT tracking on, both track IPs 100% lost"),
    "nodriver": dict(dur=15, uci={}, init=dict(nodrv=True), tl=[],
                     note="no /dev/onu0 or /dev/optic0 answer (driver absent)"),
    # ---- W492: regression scenarios for the W490 review findings (each FAILED on the pre-W492 binary)
    "los_off_confirm": dict(dur=90, uci=dict(los_restore="1", los_restore_window="120"), init={},
                            tl=los_flaps(4, 5) + [(25, {"_delta": {"disable_sigstatus": "1"}}), (70, {"_delta_clear": 1})],
                            note="F1 (W490 w490_freeze): D1 confirming, LOS check switched off by an uncommitted uci set, then back on"),
    "los_unreadable": dict(dur=70, uci=dict(los_restore="1", los_restore_window="120"), init={},
                           tl=los_flaps(4, 5) + [(25, dict(rx_gone=True)), (40, dict(rx_gone=False))],
                           note="F1: D1 confirming, the optic driver unreadable for 15 s, then readable (signal present)"),
    # term_on (#512, 2026-10-01): the SIGTERM must land inside the 5-s window, which opened at ~29 of the old fixed 33 monitor-s
    # — 0.4 s of real time at --scale 100; under CPU load the qemu-run ping checks open it later and a clock-timed TERM missed
    # it (r601's bless). The player now sends TERM 1 monitor-s after the window OPENS (the fake driver's lan_port_disable 0);
    # dur is only the cap.
    "lct_term": dict(dur=90, uci=dict(lct_restart_try="1", total_lct_wait="1", total_lct_try="2",
                                      trackip1="192.168.1.2", trackip2="192.168.1.3"),
                     init=dict(ping="lost"), tl=[], term_on=("lan_port_disable 0", 1),
                     note="F4 (W490 w490_lct_term): SIGTERM (procd stop/reload) inside the 5-s LAN port 0 restart window"),
    # W1038 (R4 #2): the same TERM while an asynchronous fw_setenv is in flight (the first O5 check's reboottry reset, made
    # slow): the stop must re-enable port 0 BEFORE it waits for that write (up to its 30-s deadline, past procd's 5-s
    # term_timeout) — until W1038 it waited first, and a SIGKILL inside the wait left the host lane disabled
    "lct_term_fwslow": dict(dur=90, uci=dict(lct_restart_try="1", total_lct_wait="1", total_lct_try="2",
                                             trackip1="192.168.1.2", trackip2="192.168.1.3"),
                            init=dict(ping="lost"), tl=[], term_on=("lan_port_disable 0", 1), fwslow=FWSLOW_LCT,
                            note="F4 (W1038): SIGTERM inside the LAN port 0 restart window while a slow fw_setenv runs"),
    "lct_resume": dict(dur=8, uci={}, init={}, env=dict(reboottry="0"), tl=[], prestatus="lct_off",
                       note="F4: a previous monitor was killed inside the window (monitor.json lct_port_off=true)"),
    "tx_off_start": dict(dur=30, uci=dict(enable_txstatus="1"), init=dict(tx=0), tl=[],
                         note="F11: TX off since the monitor started, O5: origin unknown, never re-enabled"),
    "tx_deliberate": dict(dur=30, uci=dict(enable_txstatus="1"), init=dict(tx=1), tl=[(6, dict(tx=0))],
                          note="F11: TX switched off in O5 while it was on, not by O7/PSM (bosa_tx_disable): never re-enabled"),
    "tx_psm": dict(dur=40, uci=dict(enable_txstatus="1"), init=dict(tx=1, psm=1),
                   tl=[(6, dict(tx=0, psm=4)), (12, dict(psm=6)), (22, dict(psm=1))],
                   note="F6: the driver's power save switches TX off (ASLEEP, WATCH); re-enabled only after ACTIVE and still off"),
    "o5_fwfail": dict(dur=65, uci={}, init={}, tl=[], fwfail=True,
                      note="F8 (W490 w490_fwfail): fw_setenv fails in O5: backs off, failures counted"),
    # ---- r626 D3 (W715 P9): the O5 reboottry reset runs beside the tick; /tmp/oltstatus* kept in memory
    "o5_fwslow": dict(dur=45, uci={}, init={}, tl=[(15, {"_rm": "tmp/oltstatus1"})], fwslow=1,
                      note="D3: fw_setenv takes 1 real s (a slow sector erase): the 1-s LOS reads go on meanwhile; "
                           "/tmp/oltstatus1 removed at 15 s is re-created at the next O5 check"),
    "nodrv_retry": dict(dur=40, uci=dict(tryreboot="1", totalrebootwait="2", totalreboottry="3"), init=dict(nodrv=True), tl=[],
                        note="F5 (W490 w490_nodrv_retry): driver unreadable + tryreboot on: unknown is not 'not O5'"),
    "o5_power_noise": dict(dur=40, uci={}, init={}, tl=[(t, dict(power=100 + t)) for t in range(1, 40)],
                           note="F2: the raw RX power moves every second: monitor.json follows at most every 5 s"),
    "kmsg_append": dict(dur=50, uci=dict(fifo_overflow_action="reboot"), init=dict(fifo=20), tl=[(20, dict(fifo=26))],
                        note="F10: FIFO overflow lines arrive after start (the persistent reader must see new records)"),
    # ---- TASKS #465 (W518, user decision Q7): OUR IMAGE's gpon.onu.fifo_overflow_action. img=True marks the scenarios of
    #      this option; /usr/sbin/config_onu is a stub (its `omcid_restart_process` exit code from cfg).
    #      scale caps the monitor second for the long ones (the 300-s restart gap).
    "img_fifo_restart": dict(dur=20, uci={}, init=dict(fifo=26), tl=[], img=True,
                             note="image, option absent: 26 lines -> omcid restarted through config_onu, no reboot"),
    "img_fifo25": dict(dur=20, uci={}, init=dict(fifo=25), tl=[], img=True, note="image: 25 lines -> nothing"),
    "img_fifo_reboot": dict(dur=20, uci=dict(fifo_overflow_action="reboot"), init=dict(fifo=26), tl=[], img=True,
                            note="image, fifo_overflow_action=reboot: stock's reboot, rebootcause 2"),
    "img_fifo_log": dict(dur=50, uci=dict(fifo_overflow_action="log"), init=dict(fifo=26), tl=[], img=True,
                         note="image, fifo_overflow_action=log: one line per episode, nothing else"),
    "img_fifo_bad": dict(dur=20, uci=dict(fifo_overflow_action="sometimes"), init=dict(fifo=26), tl=[], img=True,
                         note="image, an unknown value: warned once, the default (restart) applies"),
    "img_fifo_notrunning": dict(dur=35, uci={}, init=dict(fifo=26), tl=[], img=True,
                                cfg={"config_onu.omcid_restart_process.rc": "1"},
                                note="image: config_onu omcid_restart_process exits 1 (omcid not running): logged, no reboot"),
    "img_fifo_failed": dict(dur=20, uci={}, init=dict(fifo=26), tl=[], img=True, cfg={"config_onu.omcid_restart_process.rc": "2"},
                            note="image: config_onu omcid_restart_process exits 2 (failed): logged, no reboot"),
    "img_fifo_old_lines": dict(dur=400, uci={}, init=dict(fifo=26), tl=[], img=True, scale=50,
                               note="image: after the restart the old lines stay in the kernel ring; only NEW ones count"),
    "img_fifo_again": dict(dur=400, uci={}, init=dict(fifo=26), tl=[(20, dict(fifo=56))], img=True, scale=50,
                           note="image: 30 new lines 20 s after a restart wait for the 300-s gap, then restart again"),
    # ---- TASKS #574 (W727): the monitor's gpon reader. It read /etc/config/gpon into 64 KiB and ran on its DEFAULTS past that
    #      (the user's options ignored); now the buffers grow as config_onu's do (ucf_load_grow). pad = an extra section with
    #      one option of that many bytes (a pasted goi_config); _break = the file becomes unparsable (a stray line)
    "big_gpon": dict(dur=30, uci=dict(enable_txstatus="1"), pad=300000, init=dict(tx=1),
                     tl=[(6, dict(tx=0, ploam=7, prev=5)), (12, dict(ploam=2, prev=7))],
                     note="#574: a 300 KB gpon file with enable_txstatus=1: the option is honoured (TX re-enabled after O7)"),
    "gpon_breaks": dict(dur=30, uci=dict(enable_txstatus="1"), init=dict(tx=1),
                        tl=[(4, {"_break": 1}), (8, dict(tx=0, ploam=7, prev=5)), (14, dict(ploam=2, prev=7))],
                        note="#574: the gpon file becomes unreadable at 4 s: logged, the options last read stay in force"),
    "gpon_unreadable_start": dict(dur=20, uci=dict(enable_txstatus="1"), init=dict(tx=1), brk=True, tl=[],
                                  note="#574: an unreadable gpon file at start: logged as an error, stock's defaults apply"),
    "img_kmsg_append": dict(dur=50, uci={}, init=dict(fifo=20), tl=[(20, dict(fifo=26))], img=True,
                            note="image: lines that arrive after start count with the old ones until the first action"),
    # ---- TASKS #583 (W740): omcid stuck — the OLT's OMCI reaches the driver (/proc/driver/onu/status) while omcid's own count
    #      (omcid.json `omci`; lib_hook's stats page until TASKS #632 step 3) stands still. page/drv = the two counts; the
    #      count moves until 10 s, then stands.
    "img_stuck": dict(dur=60, uci={}, init=dict(page=5, drv=1000), tl=stuck_tl(10, 58), img=True,
                      note="image: the page stands from 10 s, the driver counts one OLT frame a second -> omcid restarted once"),
    "img_stuck_idle": dict(dur=60, uci={}, init=dict(page=5, drv=1000), tl=stuck_tl(10, 58, step=0), img=True,
                           note="image: the page stands and so does the driver (a silent OLT): nothing"),
    "img_stuck_nohook": dict(dur=60, uci={}, init=dict(page=10, drv=1000), tl=[(t, dict(drv=1000 + t)) for t in range(1, 59)],
                             img=True, note="image: the page never moves (lib_hook not in this omcid), the driver counts: nothing"),
    "img_stuck_dl": dict(dur=60, uci={}, init=dict(page=5, drv=1000), tl=[(8, dict(dls=1))] + stuck_tl(10, 58), img=True,
                         note="image: a software download started (no End): the driver consumes its sections: nothing"),
    "img_stuck_log": dict(dur=60, uci=dict(fifo_overflow_action="log"), init=dict(page=5, drv=1000), tl=stuck_tl(10, 58),
                          img=True, note="image, fifo_overflow_action=log: one line, nothing restarted"),
    "img_stuck_reboot": dict(dur=60, uci=dict(fifo_overflow_action="reboot"), init=dict(page=5, drv=1000),
                             tl=stuck_tl(10, 58), img=True,
                             note="image, fifo_overflow_action=reboot: rebootcause 2 + the shared reboot"),
    "img_stuck_noproc": dict(dur=60, uci={}, init=dict(page=5), tl=stuck_tl(10, 58)[:5], img=True,
                             note="image: /proc/driver/onu/status absent: logged once, nothing restarted"),
    "img_stuck_o1": dict(dur=60, uci={}, init=dict(page=5, drv=1000), tl=stuck_tl(10, 58) + [(20, dict(ploam=1, prev=5))],
                         img=True, note="image: O5 left at 20 s (before the verdict) and never back: nothing"),
    # W757: the r637 live stall's shape — the PON leaves O5 twice after omcid stopped (the OLT re-ranges the ONU); pre-W757
    #       the first exit ended the episode for good (a deaf omcid never moves the page again)
    "img_stuck_flap": dict(dur=80, uci={}, init=dict(page=5, drv=1000), tl=flap_tl(10, 78, [(18, 24), (38, 44)]), img=True,
                           note="image: page stands from 10, O5 left 18-24 and 38-44, the OLT's frames while in O5: one restart"),
    # W757: omcid dies at 13 and procd respawns it at 20 (a new pid); the new one has not taken a frame yet: nothing
    "img_stuck_respawn": dict(dur=80, uci={}, init=dict(page=5, drv=1000),
                              tl=stuck_tl(10, 78) + [(13, dict(omcid=None)), (20, dict(omcid=4343))], img=True,
                              note="image: omcid respawned (pid 4242 -> 4343), the new one slow to start: nothing"),
    # W757 verdict B: omcid's reader still takes every frame (the page and the driver count move together) but omcid answers
    #       none from 10 (a deadlock behind the reader): A and the FIFO overflow can never see it
    "img_stuck_deaf": dict(dur=60, uci={}, init=dict(page=5, drv=1000), tl=deaf_tl(10, 58), img=True,
                           note="image: the page moves, no answer from 10: one restart (answers no OMCI)"),
    # W757: the respawned omcid takes frames 30-34, then stops: its own episode gets the verdict
    "img_stuck_respawn2": dict(dur=90, uci={}, init=dict(page=5, drv=1000),
                               tl=sorted(stuck_tl(10, 88) + [(13, dict(omcid=None)), (20, dict(omcid=4343))] +
                                         [(30 + k, dict(page=20 + k)) for k in range(5)], key=lambda e: e[0]), img=True,
                               note="image: the respawned omcid takes frames 30-34, then none: one restart"),
    # TASKS #632 step 3 (W830): omcid dies at 13 and is NOT respawned — its last omcid.json stays (RAM) naming the dead pid, the
    #       OLT's frames still reach the driver: no verdict (the instance is the document's omcid only while it RUNS; with
    #       nothing running the FIFO / procd paths own it)
    "img_stuck_dead": dict(dur=60, uci={}, init=dict(page=5, drv=1000), tl=stuck_tl(10, 58) + [(13, dict(omcid=None))], img=True,
                           note="image: omcid exited at 13, never respawned, its document stays: nothing"),
    # TASKS #632 step 3 (W830): a restart inside one tick — at 20 the document names a NEW omcid (4343) whose counts start at 0
    #       (a new process counts from 0), with no tick between where none runs; the new one takes no frame: nothing (its
    #       episode needs its own count to move first). Without the monitor's instance reset the 15 -> 0 drop reads as "moved"
    "img_stuck_swap": dict(dur=70, uci={}, init=dict(page=5, drv=1000),
                           tl=sorted(stuck_tl(10, 68) + [(20, dict(omcid=4343, page=0))], key=lambda e: e[0]), img=True,
                           note="image: omcid replaced within a tick (4242 -> 4343, counts from 0), the new one slow: nothing"),
}


# ------------------------------------------------------------------------------------------ sandbox
# W492: W467's stub.sh / wrap.sh log one argv line with SEVERAL write()s, so two stubs running at once (a synchronous
# `debug` next to an async `omci_pipe meadg` job) interleave their lines in /cfg/stub.log ("debug1790342983 omci_pipe"
# broke cop_optin now and then). These variants build the line first and append it with ONE printf (one write, O_APPEND);
# everything else is W467's logic unchanged. reset() installs them over W467's copies at every run. W808: cfg "<key>.delay"
# (whole seconds) makes that stub answer late (fifo26_ubus_slow: a slow procd). W817: the time stamp and the delay are the
# SANDBOX CLOCK's — the virtual one when the player keeps one (/cfg/w476/vc/now = "<V ms> <epoch ms>"; mon_vsleep parks on
# it), else the real clock (`date +%s`, a real sleep): a stub's own run takes no virtual time, its declared delay exactly that.
VC_NOW = 'if [ -r /cfg/w476/vc/now ]; then read t _ < /cfg/w476/vc/now; else t=$(date +%s); fi'
# mon_vsleep is OUR static MIPS program (-mdsp, as musl): the stub's minimal environment has no QEMU_CPU, so it is set here; a
# failing sleep is logged to the fake driver's log, where check.py fails the run on it (a delay that did not happen)
def vc_sleep(ms_expr):
    return ('QEMU_CPU=34Kf /cfg/w476/bin/mon_vsleep %s || echo "0 MON_VSLEEP FAILED rc $?" >> /cfg/w476/ioctl.log' % ms_expr)
STUB_ATOMIC = r"""#!/bin/sh
n=${0##*/}
""" + VC_NOW + r"""
l="$t $n"; for a in "$@"; do l="$l [$a]"; done; printf '%s\n' "$l" >> /cfg/stub.log
key="$n"; [ -n "$1" ] && key="$n.$1"
if [ -f "/cfg/$key.delay" ]; then """ + vc_sleep('"$(( $(cat "/cfg/$key.delay") * 1000 ))"') + r"""; fi
if [ -f "/cfg/$key.seq" ]; then
  line=$(head -n1 "/cfg/$key.seq"); tail -n +2 "/cfg/$key.seq" > "/cfg/$key.seq.t"
  if [ -s "/cfg/$key.seq.t" ]; then mv "/cfg/$key.seq.t" "/cfg/$key.seq"; else rm -f "/cfg/$key.seq.t"; fi
  printf '%b' "$line"
elif [ -f "/cfg/$key.out" ]; then cat "/cfg/$key.out"
elif [ -f "/cfg/$n.out" ]; then cat "/cfg/$n.out"
fi
rc=0; [ -f "/cfg/$key.rc" ] && rc=$(cat "/cfg/$key.rc")
exit $rc
"""
WRAP_ATOMIC = r"""#!/bin/sh
n=${0##*/}
""" + VC_NOW + r"""
l="$t $n"; for a in "$@"; do l="$l [$a]"; done; printf '%s\n' "$l" >> /cfg/stub.log
exec /realbin/$n "$@"
"""
STUB_PATHS = ("opt/lantiq/bin/omci_pipe", "opt/lantiq/bin/sfp_i2c", "opt/lantiq/bin/debug", "opt/lantiq/bin/gpio_setup.sh",
              "sbin/reboot", "bin/passwd", "bin/ping", "bin/dmesg",
              "opt/lantiq/bin/config_onu",        # #465: the image monitor's omcid restart; stock2's monitor never runs it
              "bin/ubus",                         # #543 (W637): the shared reboot's watchdog stop (procd's answer: UBUS_STOPPED)
              # TASKS #657 D1: the same programs where OUR monitor calls them (omng_paths.h: OpenWrt's layout); stock2's
              # monitor calls the vendor paths above. Both log the basename, so the two sides' stub lines compare as before.
              "usr/sbin/omci_pipe", "usr/sbin/sfp_i2c", "usr/libexec/omci-ng/debug", "usr/sbin/gpio_setup.sh",
              "usr/sbin/config_onu")
# #543: what procd answers `ubus call system watchdog '{"stop":true}'` (procd system.c watchdog_set: status/timeout/frequency/magicclose)
UBUS_STOPPED = '{\n\t"status": "stopped",\n\t"timeout": 30,\n\t"frequency": 5,\n\t"magicclose": false\n}\n'
# #543: proc/sysrq-trigger is a REGULAR FILE in the sandbox (the chroot's /proc is a plain directory): the reboot's sysrq-b lands here
WRAP_PATHS = ("usr/sbin/fw_printenv", "usr/sbin/fw_setenv", "sbin/uci")
# W1363 (TASKS #792 X3): OUR monitor writes the env in a child of ITSELF (`monitor --env-write NAME VALUE …`, omng_env.h's write
# sequence); the program at that path is this wrapper: it logs the call like the others and runs the binary under test
# (/cfg/w476/self, written per run). stock2's monitor still runs fw_setenv (the wrapper above). fw_slow / fw_fail apply to both.
ENVW_REL = "usr/libexec/omci-ng/monitor"
ENVW_LOG = "l=\"$t monitor\"; for a in \"$@\"; do l=\"$l [$a]\"; done; printf '%s\\n' \"$l\" >> /cfg/stub.log\n"
ENVW_EXEC = "read -r self < /cfg/w476/self\nQEMU_CPU=34Kf exec \"$self\" \"$@\"\n"
ENVW_WRAP = "#!/bin/sh\n" + VC_NOW + "\n" + ENVW_LOG + ENVW_EXEC


class Sbx:
    def __init__(self, W):
        self.W = os.path.realpath(W)
        if not self.W or self.W == "/":
            sys.exit("BROKEN: bad workdir")
        self.R = os.path.join(self.W, "sbx", "root")
        for d in ("cfg", "realbin", "cfg/w476/cli", "cfg/w476/bin"):
            if not os.path.isdir(os.path.join(self.R, d)):
                sys.exit("BROKEN SANDBOX: %s/%s missing (run sbx/setup.sh)" % (self.R, d))
        if os.path.islink(os.path.join(self.R, "tmp")):
            sys.exit("BROKEN SANDBOX: tmp is a symlink")

    def p(self, rel):
        path = os.path.realpath(os.path.join(self.R, rel.lstrip("/")))
        if not path.startswith(self.R + "/"):
            sys.exit("REFUSING: %s resolves outside the sandbox (%s)" % (rel, path))
        return path

    def put(self, rel, data):
        path = self.p(rel)
        tmp = path + ".w476tmp"
        with open(tmp, "wb" if isinstance(data, bytes) else "w") as f:
            f.write(data)
        os.replace(tmp, path)

    def get(self, rel):
        try:
            with open(self.p(rel), "rb") as f:
                return f.read()
        except FileNotFoundError:
            return None

    def reset(self):
        shutil.copyfile(os.path.join(self.W, "env_initial.bin"), self.p("dev/mtd1"))
        shutil.copyfile(os.path.join(self.W, "gpon.default"), self.p("etc/config/gpon"))
        shutil.copyfile(os.path.join(self.W, "network.default"), self.p("etc/config/network"))
        keep = {"stub.sh", "wrap.sh", "uciset.sh"}
        for n in os.listdir(self.p("cfg")):
            fp = os.path.join(self.p("cfg"), n)
            if os.path.isfile(fp) and not os.path.islink(fp) and n not in keep:
                os.unlink(fp)
        for d in ("cfg/w476/cli",):
            for n in os.listdir(self.p(d)):
                os.unlink(os.path.join(self.p(d), n))
        for n in ("cfg/w476/ioctl.log", "cfg/w476/tx_hold"):
            if os.path.exists(self.p(n)):
                os.unlink(self.p(n))
        vcd = os.path.join(self.R, "cfg", "w476", "vc")    # W817: the virtual clock's files (regular files and FIFOs only)
        if os.path.isdir(vcd) and not os.path.islink(vcd):
            for n in os.listdir(vcd):
                os.unlink(os.path.join(vcd, n))
            os.rmdir(vcd)
        tmpd = self.p("tmp")
        for n in os.listdir(tmpd):
            fp = os.path.join(tmpd, n)
            if os.path.isfile(fp) and not os.path.islink(fp):
                os.unlink(fp)
        if os.path.isdir(os.path.join(tmpd, ".uci")) and not os.path.islink(os.path.join(tmpd, ".uci")):
            shutil.rmtree(os.path.join(tmpd, ".uci"))
        sd = self.p("tmp/run/omci-ng") if os.path.isdir(os.path.join(tmpd, "run", "omci-ng")) else None
        if sd and not os.path.islink(sd):                  # the status directory: files only, never a recursive delete
            for n in os.listdir(sd):
                fp = os.path.join(sd, n)
                if os.path.isfile(fp) and not os.path.islink(fp):
                    os.unlink(fp)
        os.makedirs(os.path.join(tmpd, "lock"), exist_ok=True)
        os.makedirs(os.path.join(tmpd, "log"), exist_ok=True)
        self.put("dev/kmsg", "")
        self.kmsg_n = {"fsm_o5": 0, "ploam_lost": 0, "fifo": 0}
        self.kmsg_seq = 0
        for rel in STUB_PATHS + WRAP_PATHS + (ENVW_REL,):   # W492: atomic logging (also undoes a failing write: fwfail)
            fp = self.p(rel)
            if os.path.islink(fp):
                sys.exit("BROKEN SANDBOX: %s is a symlink" % rel)
            os.makedirs(os.path.dirname(fp), exist_ok=True)     # TASKS #657 D1: usr/libexec/omci-ng is not in stock2's tree
            self.put(rel, STUB_ATOMIC if rel in STUB_PATHS else ENVW_WRAP if rel == ENVW_REL else WRAP_ATOMIC)
            os.chmod(fp, 0o755)
        self.put("cfg/ubus.-t.out", UBUS_STOPPED)       # a scenario's cfg may override it (written after reset)
        self.put("proc/sysrq-trigger", "")
        self.omcid_proc(None)                              # W757: no omcid process until the scenario's state says so
        fp = self.p("proc/driver/onu/status") if os.path.isdir(os.path.join(self.R, "proc", "driver", "onu")) else None
        if fp and os.path.isfile(fp):                      # TASKS #583: mod_onu's status file, per scenario
            os.unlink(fp)

    def omcid_proc(self, pid):
        """W757: the omcid process the monitor looks for — /proc/<pid>/exe -> /usr/sbin/omcid (TASKS #657 D1; the chroot's /proc is a
        plain directory, so the link is only read, never followed); None = no omcid. Only digit-named directories holding
        nothing but that link are ever removed (the link is not resolved: it names the HOST path once outside the chroot)."""
        pd = self.p("proc")
        for n in os.listdir(pd):
            d = os.path.join(pd, n)
            if n.isdigit() and os.path.isdir(d) and not os.path.islink(d):
                for m in os.listdir(d):
                    if m != "exe" or not os.path.islink(os.path.join(d, m)):
                        sys.exit("BROKEN SANDBOX: unexpected %s/%s" % (d, m))
                    os.unlink(os.path.join(d, m))
                os.rmdir(d)
        if pid is not None:
            d = os.path.join(pd, str(int(pid)))
            os.mkdir(d)
            os.symlink("/usr/sbin/omcid", os.path.join(d, "exe"))

    def fw_slow(self, secs):
        """r626 D3: the env write — /usr/sbin/fw_setenv (stock2's monitor) and OUR monitor's own `--env-write` child (W1363) —
        logs its argv like the wrapper, marks its start and end in the fake driver's ioctl.log (the monitor's ioctl lines land in
        the same file, in order), sleeps `secs` seconds on the sandbox clock (W817: mon_vsleep — VIRTUAL seconds under the
        player's clock), then runs the real program (reset() restores)"""
        slow = lambda log, run: ("#!/bin/sh\n" + VC_NOW + "\n" + log + "echo \"$t ENVWRITE start\" >> /cfg/w476/ioctl.log\n" +
                                 vc_sleep(str(int(secs * 1000))) + "\n" + run + "rc=$?\n" + VC_NOW + "\n"
                                 "echo \"$t ENVWRITE end\" >> /cfg/w476/ioctl.log\nexit $rc\n")
        self.put("usr/sbin/fw_setenv", slow("l=\"$t fw_setenv\"; for a in \"$@\"; do l=\"$l [$a]\"; done; "
                                            "printf '%s\\n' \"$l\" >> /cfg/stub.log\n", "/realbin/fw_setenv \"$@\"\n"))
        self.put(ENVW_REL, slow(ENVW_LOG, "read -r self < /cfg/w476/self\nQEMU_CPU=34Kf \"$self\" \"$@\"\n"))
        os.chmod(self.p("usr/sbin/fw_setenv"), 0o755)
        os.chmod(self.p(ENVW_REL), 0o755)

    def fw_fail(self):
        """W492 (F8): the env write (fw_setenv for stock2's monitor, OUR monitor's `--env-write` child) logs its argv like the
        wrapper, then fails WITHOUT writing (reset() restores)"""
        self.put("usr/sbin/fw_setenv", "#!/bin/sh\n" + VC_NOW + "\nl=\"$t fw_setenv\"; for a in \"$@\"; do l=\"$l [$a]\"; done; "
                 "printf '%s\\n' \"$l\" >> /cfg/stub.log\nexit 1\n")
        self.put(ENVW_REL, "#!/bin/sh\n" + VC_NOW + "\n" + ENVW_LOG + "exit 1\n")
        os.chmod(self.p("usr/sbin/fw_setenv"), 0o755)
        os.chmod(self.p(ENVW_REL), 0o755)

    def set_uci(self, opts):
        if not opts:
            return
        txt = self.get("etc/config/gpon").decode()
        add = "".join("\toption %s '%s'\n" % kv for kv in opts.items())
        new, n = re.subn(r"(config gpon 'onu'\n)", lambda m: m.group(1) + add, txt)
        assert n == 1, "no onu section"
        self.put("etc/config/gpon", new)

    def apply(self, st, changed):
        names = {FILES[k] for k in changed if k in FILES}
        for n in names:
            if n == "optic.bosa_rx_status_get" and st.get("rx_gone"):    # W492: the optic driver stops answering
                fp = self.p("cfg/w476/cli/%s.txt" % n)
                if os.path.exists(fp):
                    os.unlink(fp)
                continue
            self.put("cfg/w476/cli/%s.txt" % n, render_cli(st, n))
        if changed & {"fifo", "fsm_o5", "ploam_lost"}:
            L = kmsg_lines(st)
            self.put("cfg/dmesg.out", "".join("[%6d.000000] %s\n" % (i, l) for i, l in enumerate(L)))
            # /dev/kmsg only ever GROWS (W492, F10: our monitor keeps one reader open): new records are APPENDED to the
            # same file with increasing sequence numbers, never rewritten; a model that shrinks is refused
            want = {"fsm_o5": st["fsm_o5"], "ploam_lost": st["ploam_lost"], "fifo": st["fifo"]}
            text = {"fsm_o5": "[gpon] FSM O5 entered", "ploam_lost": "[gpon] PLOAM Rx - message lost",
                    "fifo": "onu: FIFO[device] overflow"}
            add = []
            if self.kmsg_seq == 0:
                add.append("Linux version 3.10.108 (sandbox)")
            for k in ("fsm_o5", "ploam_lost", "fifo"):
                if want[k] < self.kmsg_n[k]:
                    raise SystemExit("BROKEN SCENARIO: the kernel log model cannot shrink (%s)" % k)
                add += [text[k]] * (want[k] - self.kmsg_n[k])
                self.kmsg_n[k] = want[k]
            with open(self.p("dev/kmsg"), "a") as f:
                for l in add:
                    f.write("6,%d,%d,-;%s\n" % (self.kmsg_seq, self.kmsg_seq * 1000, l))
                    self.kmsg_seq += 1
        if st.get("omcid") is not None:
            self.doc_pid = st["omcid"]                      # the omcid that writes the document (a dead one's pid stays)
        if changed & {"page", "dls", "dle", "rsp", "omcid"}:   # TASKS #583 (+ W757 rsp); step 3: omcid.json, not the page
            fp = self.p("tmp/run/omci-ng/omcid.json")
            if st.get("page") is None:
                if os.path.isfile(fp):
                    os.unlink(fp)
            else:
                os.makedirs(self.p("tmp/run/omci-ng"), exist_ok=True)
                self.put("tmp/run/omci-ng/omcid.json", omcid_doc(st, getattr(self, "doc_pid", 4242)))
        if "omcid" in changed:                             # W757
            self.omcid_proc(st.get("omcid"))
        if changed & {"drv", "ploam", "prev"}:
            if st.get("drv") is None:
                fp = self.p("proc/driver/onu/status")
                if os.path.isfile(fp):
                    os.unlink(fp)
            else:
                os.makedirs(self.p("proc/driver/onu"), exist_ok=True)
                self.put("proc/driver/onu/status", onu_status(st))
        if "meadg" in changed:
            self.put("cfg/omci_pipe.meadg.out", "errorcode=0 attr_data=%s \n" % st["meadg"] if st["meadg"] else "errorcode=-1 \n")
            # ours (W908): omcid's me.get as the ubus CLI prints it — the attribute's bytes as `raw`, lowercase hex
            self.put("cfg/ubus.call.out", ('{\n\t"ok": true,\n\t"class": 131,\n\t"inst": 0,\n\t"attrs": {\n\t\t"1": {\n'
                                           '\t\t\t"raw": "%s"\n\t\t}\n\t}\n}\n' % st["meadg"].replace(" ", "").lower())
                     if st["meadg"] else '{\n\t"ok": false,\n\t"error": "no_me",\n\t"errorcode": -11\n}\n')
        if "rc75" in changed:                              # the reader exiting non-zero while it prints the answer on stdout:
            for f in ("cfg/omci_pipe.meadg.rc", "cfg/ubus.call.rc"):   # only the rc differs (omci_pipe's 75, ubus's 4)
                if st["rc75"]:
                    self.put(f, "75" if "omci_pipe" in f else "4")
                elif os.path.exists(self.p(f)):
                    os.unlink(self.p(f))
        if "ping" in changed:
            rcv = 0 if st["ping"] == "lost" else 3
            self.put("cfg/ping.out", "PING x (x): 56 data bytes\n\n--- x ping statistics ---\n3 packets transmitted, %d packets "
                     "received, %d%% packet loss\n" % (rcv, 100 if rcv == 0 else 0))
            if rcv == 0:
                self.put("cfg/ping.-W.rc", "1")
            elif os.path.exists(self.p("cfg/ping.-W.rc")):
                os.unlink(self.p("cfg/ping.-W.rc"))
        if "tx_hold" in changed:
            if st["tx_hold"]:
                self.put("cfg/w476/tx_hold", "1")
            elif os.path.exists(self.p("cfg/w476/tx_hold")):
                os.unlink(self.p("cfg/w476/tx_hold"))
        for n in ("bosa_tx_enable",):
            self.put("cfg/w476/cli/optic.%s.txt" % n, "errorcode=0 \n")
        for n in ("lan_port_disable", "lan_port_enable"):
            self.put("cfg/w476/cli/onu.%s.txt" % n, "errorcode=0 \n")


def env_parse(img):
    out = {"copies": []}
    for base in (0, 0x40000):
        blk = img[base:base + 0x10000]
        crc = struct.unpack(">I", blk[:4])[0]
        flag = blk[4]
        body = blk[5:]
        ok = zlib.crc32(body) & 0xffffffff == crc
        vars_ = {}
        for v in body.split(b"\0\0")[0].split(b"\0"):
            if v:
                k, _, val = v.decode("latin1").partition("=")
                vars_[k] = val
        out["copies"].append({"flag": flag, "crc_ok": ok, "vars": vars_})
    c0, c1 = out["copies"]
    # fw_env INCREMENTAL selection (file-backed env): the newer counter wins, 255 -> 0 wraps; one bad CRC -> the other
    if c0["crc_ok"] and c1["crc_ok"]:
        f0, f1 = c0["flag"], c1["flag"]
        cur = 1 if (f0 == 0xff and f1 == 0) else 0 if (f1 == 0xff and f0 == 0) else (1 if f1 > f0 else 0)
    else:
        cur = 0 if c0["crc_ok"] else 1 if c1["crc_ok"] else None
    out["vars"] = out["copies"][cur]["vars"] if cur is not None else {}
    for c in out["copies"]:
        del c["vars"]
    out["maxflag"] = max(c["flag"] for c in out["copies"])
    return out


def parse_strace(path, binpath):
    """processes created by the monitor (direct = its own non-thread clones) and in its whole subtree"""
    try:
        lines = open(path, errors="replace").read().splitlines()
    except FileNotFoundError:
        return None
    mon = None
    tree = set()
    direct = total = 0
    execs = 0
    t_first = t_last = None
    for ln in lines:
        m = re.match(r"^(\d+)\s+(?:(\d+\.\d+)\s+)?(.*)$", ln)
        if not m:
            continue
        pid, ts, rest = int(m.group(1)), m.group(2), m.group(3)
        if mon is None:
            if rest.startswith('execve("%s"' % binpath) and rest.rstrip().endswith("= 0"):
                mon = pid
                tree.add(pid)
                t_first = float(ts) if ts else None
            continue
        if ts:
            t_last = float(ts)
        if pid not in tree:
            continue
        cm = re.match(r"^(clone|clone3|fork|vfork)\((.*)\)\s+=\s+(\d+)", rest)
        if cm and "CLONE_THREAD" not in cm.group(2):
            child = int(cm.group(3))
            tree.add(child)
            total += 1
            if pid == mon:
                direct += 1
        if rest.startswith("execve(") and rest.rstrip().endswith("= 0"):
            execs += 1
    return {"monitor_pid_found": mon is not None, "direct_children": direct, "processes": total, "execs": execs}


_KIDS = []                                                 # helpers to kill when the player dies abnormally (main)


def wait_syslogd(path, syslogd):
    """W817: start the monitor only once the sandbox's /dev/log ANSWERS (a connect succeeds: bound, not the previous run's
    stale file). A fixed 0.3-s sleep was too short on a loaded host: the monitor's first lines fell back to /dev/kmsg —
    a REGULAR FILE here, the fake kernel log the monitor counts — so "Daemon started" was missing and the FIFO / FSM counts
    were corrupted (DATA: img_fifo_restart, img_stuck_o1, 1 of 4 each under 32 burners + 32 lanes)."""
    # the sandbox path is longer than sun_path (108): syslogd.py binds it relative to its directory, and this connects
    # through /proc/self/fd/<the directory> — short whatever the workdir
    dfd = os.open(os.path.dirname(path), os.O_RDONLY | os.O_DIRECTORY)
    short = "/proc/self/fd/%d/%s" % (dfd, os.path.basename(path))
    try:
        t_end = time.monotonic() + 60
        while time.monotonic() < t_end:
            if syslogd.poll() is not None:
                sys.exit("BROKEN: the sandbox syslogd exited (%s)" % syslogd.returncode)
            c = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)
            try:
                c.connect(short)
                return
            except (ConnectionRefusedError, FileNotFoundError):
                time.sleep(0.01)                      # not bound yet (or the previous run's stale file)
            finally:
                c.close()
        syslogd.kill()
        sys.exit("BROKEN: the sandbox syslogd did not bind %s in 60 s" % path)
    finally:
        os.close(dfd)


def _proc_root(pid):
    try:
        return os.path.realpath(os.readlink("/proc/%s/root" % pid))
    except OSError:
        return None


# ------------------------------------------------------------------------------------------ the virtual clock (W817)
# The fast suite's runs of OUR monitor_sim live on a VIRTUAL clock that this player keeps (the C half: src/monitor/mon_vclock.c,
# whose header has the protocol). V moves only while every process of the sandbox waits for it — so the scenario's timeline
# is applied at exact monitor seconds counted from the monitor's own start, a program the monitor runs takes no virtual time,
# and a loaded host changes how long a run takes, never what it observes (W808 §5 / W817: tx_held, cop_optin).
VC_REL = "cfg/w476/vc"
VC_V0 = 10000000          # CLOCK_MONOTONIC (ms) the monitor reads at its start
VC_STALL_S = 120          # real seconds with something real running and no state change at all: BROKEN (never a verdict)
VC_REAL_CAP_S = 900       # `timeout`'s real safety cap: reached = BROKEN (the virtual end sends SIGALRM long before)
PR_SET_CHILD_SUBREAPER = 36
# Diagnostics: VCDEBUG=lane writes one line per quiescent point (V, the process tree, the parked registrations and the fds each
# parks on) to <workdir>/vcdebug.log; VCDEBUG=all adds every scan. Never read by a check.


def _proc(pid):
    """(state, ppid, pgid, wchan) of a host process, None once it is gone; state "X" = a zombie not yet fully exited"""
    try:
        with open("/proc/%d/stat" % pid) as f:
            s = f.read()
        with open("/proc/%d/wchan" % pid) as f:
            w = f.read().strip()
    except (OSError, ValueError):
        return None
    f = s[s.rindex(")") + 2:].split()
    state = f[0]
    if state == "Z" and not _exited(pid):
        state = "X"                                       # a zombie leader whose threads are still being released
    return state, int(f[1]), int(f[2]), w


def _exited(pid):
    """the kernel's own "this process has exited" (its pidfd is readable: thread_group_exited) — a qemu-user process shows
    state Z while its other threads are still being released, and until then neither its pidfd nor (its files being shared)
    its pipes have told the parent (W817: the monitor's pidfd wait looked unwatched, V moved, the reboot came 300 ms late)"""
    try:
        fd = os.pidfd_open(pid)
    except OSError:
        return True                                       # reaped meanwhile
    try:
        p = select.poll()
        p.register(fd, select.POLLIN)
        return bool(p.poll(0))
    finally:
        os.close(fd)


def _kids(pid):
    out = []
    try:
        tids = os.listdir("/proc/%d/task" % pid)
    except OSError:
        return out
    for t in tids:
        try:
            with open("/proc/%d/task/%s/children" % (pid, t)) as f:
                out += [int(x) for x in f.read().split()]
        except (OSError, ValueError):
            pass
    return out


class Vclock:
    """The player's half of the virtual clock (mon_vclock.c): the process tree of this run (this player is the CHILD
    SUBREAPER, so the detached reboot process stays in it), each process's park registration vc/p.<pid> = "<seq> <deadline ms
    |-1> <nfds>", the wake FIFOs vc/f.<pid>, the doorbell vc/bell. V moves to the earliest of (a parked deadline, the next
    timeline event, the scenario's end, a scheduled SIGTERM) only when the run is QUIESCENT: every process is parked with a
    registration newer than the last wake/signal it got, or waits in the kernel for a live child (wchan do_wait: a stub
    shell waiting for mon_vsleep), or is a zombie whose parked parent has re-parked after being asked to look (so it does not
    watch that child: a death it watches is an fd event it takes BEFORE V moves). Everything real (a stub, fw_setenv, `sync`)
    keeps the run non-quiescent until it ends: a program takes no virtual time."""

    def __init__(self, sbx):
        self.sbx = sbx
        self.dir = sbx.p(VC_REL)
        os.mkdir(self.dir)
        self.v = VC_V0
        self.epoch = int(time.time() * 1000) - VC_V0
        self.write_now()
        os.mkfifo(os.path.join(self.dir, "bell"), 0o600)
        self.bell = os.open(os.path.join(self.dir, "bell"), os.O_RDWR | os.O_NONBLOCK)
        self.consumed, self.poked, self.confirmed = {}, {}, set()
        self.stats = collections.Counter()

    def write_now(self):
        tmp = os.path.join(self.dir, ".now.t")
        with open(tmp, "w") as f:
            f.write("%d %d\n" % (self.v, self.epoch))
        os.replace(tmp, os.path.join(self.dir, "now"))

    def regs(self):
        out = {}
        for n in os.listdir(self.dir):
            if not n.startswith("p."):
                continue
            try:
                with open(os.path.join(self.dir, n)) as f:
                    seq, dl, nfds = (int(x) for x in f.read().split()[:3])   # then the fds (diagnostics)
            except (OSError, ValueError):
                continue                                   # removed while read: the process runs
            out[int(n[2:])] = (seq, dl, nfds)
        return out

    def wake(self, pid, seq, why):
        """a byte on the process's wake FIFO; its registration `seq` no longer counts as parked"""
        self.consumed[pid] = seq
        self.stats[why] += 1
        try:
            fd = os.open(os.path.join(self.dir, "f.%d" % pid), os.O_WRONLY | os.O_NONBLOCK)
        except OSError:
            return                                         # it died meanwhile (no reader): its exit is the event
        try:
            os.write(fd, b"w")
        except OSError:
            pass
        os.close(fd)

    @staticmethod
    def _walk(me, skip):
        T, stack = {}, [p for p in _kids(me) if p not in skip]
        while stack:
            p = stack.pop()
            if p in T:
                continue
            i = _proc(p)
            if i is None:
                continue
            k = _kids(p)
            T[p] = i + (k,)
            stack += k
        return T

    def tree(self, me, skip):
        """every process of this run: {pid: (state, ppid, pgid, wchan, children)}. Walked until two walks agree: an orphan
        reparented to this subreaper DURING a walk (omng_reboot_start's detached process, when its intermediate parent
        exits) is under neither parent at the moment each was read — it was missed once (W817: the reboot's `ubus` ran at
        the scenario's end, V having moved while it ran); a reparenting is one atomic step, so the next walk sees it."""
        a = self._walk(me, skip)
        while True:
            b = self._walk(me, skip)
            if set(a) == set(b):
                return b
            a = b

    def run(self, proc, events, apply_ev, cap_v, term_on, post_ms, seen, syslogd_pid):
        """drive the run; returns the vclock record for the result JSON (broken = None on a clean run)"""
        try:
            libc = ctypes.CDLL(None, use_errno=True)
            if libc.prctl(PR_SET_CHILD_SUBREAPER, 1, 0, 0, 0) != 0:
                raise OSError(ctypes.get_errno(), "prctl")
        except (OSError, AttributeError) as e:
            return {"broken": "cannot become the child subreaper (%s)" % e}
        me, tpid = os.getpid(), proc.pid
        ev = list(events)
        ended = post_cap = term_at = None
        term_seen = started = False
        broken = None
        poller = select.poll()
        poller.register(self.bell, select.POLLIN)
        pidfds = {}
        last_sig, last_change = None, time.monotonic()
        lp, sp = self.sbx.p("cfg/w476/ioctl.log"), self.sbx.p(STATUS_REL)

        def sample():
            try:
                x = os.stat(sp)
                seen.add((x.st_ino, x.st_mtime_ns))
            except FileNotFoundError:
                pass

        while True:
            try:
                while os.read(self.bell, 4096):
                    pass
            except BlockingIOError:
                pass
            if ended is None and proc.poll() is not None:   # the monitor ended by itself (exit 0 after its own reboot run)
                ended, post_cap = "exit", self.v + post_ms
            # registrations, the tree, registrations again: a registration counts only if it is in BOTH reads, i.e. its
            # process stayed parked for the whole walk — a process that ran during it may have spawned a child the walk
            # did not see yet, or reaped one after removing its registration (W817: both seen under load)
            R0 = self.regs()
            T = self.tree(me, {syslogd_pid})
            for pid, i in list(T.items()):
                if i[0] == "Z" and i[1] == me and pid != tpid:
                    try:
                        os.waitpid(pid, os.WNOHANG)     # an orphan (the detached reboot process): ours to reap
                    except ChildProcessError:
                        pass
                    del T[pid]
            for d in (self.consumed, self.poked):       # a pid that is gone may come back as another process
                for p in [p for p in d if p not in T]:
                    del d[p]
            self.confirmed &= set(T)
            R = self.regs()
            fresh = {p: r for p, r in R.items() if p in T and R0.get(p) == r and r[0] > self.consumed.get(p, 0)}
            mon_alive = any(T[k][0] != "Z" for k in T.get(tpid, (0, 0, 0, 0, []))[4] if k in T)
            started = started or mon_alive
            blocking = []
            for pid, (state, ppid, pgid, wchan, kids) in T.items():
                if pid == tpid:
                    continue
                if state == "X":                        # still exiting: its parent has not been told yet
                    blocking.append(pid)
                elif state == "Z":
                    par = fresh.get(ppid)
                    if par is None:
                        blocking.append(pid)            # its parent runs (or waits for it in the kernel): it reaps first
                    elif pid in self.confirmed:
                        pass
                    elif pid in self.poked:             # the parent parked again after the look: it does not watch this one
                        self.confirmed.add(pid)
                    else:                               # ask the parent to look: a death it watches is an fd event now
                        self.poked[pid] = par[0]
                        self.wake(ppid, par[0], "pokes")
                        del fresh[ppid]
                        blocking.append(pid)
                elif pid in fresh:
                    pass
                elif wchan == "do_wait" and any(k in T and T[k][0] != "Z" for k in kids):
                    pass                                # waits for a live child (a stub shell for mon_vsleep)
                else:
                    blocking.append(pid)
            if os.environ.get("VCDEBUG") == "all":
                with open(os.path.join(self.sbx.W, "vcdebug.log"), "a") as f:
                    f.write("S V+%d T=%s R=%s cons=%s blk=%s\n" % (self.v - VC_V0, {p: i[:4] + (i[4],) for p, i in T.items()}, R,
                                                               self.consumed, blocking))
            if not mon_alive and proc.poll() is None:
                blocking.append(tpid)                   # the monitor not exec'd yet, or gone and `timeout` not yet exited
            if ended is not None and not any(p != tpid for p in T) and proc.poll() is not None:
                break                                   # the monitor and every process of the sandbox are gone
            if blocking:
                # wake-ups: a park rings the bell; an exit fires the process's pidfd (a zombie's has fired already:
                # watch its parent, which reaps it and then parks or exits); anything else is seen by the 100-ms rescan
                watch = {T[p][1] if p in T and T[p][0] == "Z" else p for p in blocking}
                for pid in watch:
                    if pid not in pidfds and (pid in T or pid == tpid) and pid != me:
                        try:
                            pidfds[pid] = os.pidfd_open(pid)
                            poller.register(pidfds[pid], select.POLLIN)
                        except OSError:
                            pass
                poller.poll(20 if not started else 100)
                for pid in [p for p in pidfds if p not in T and p != tpid]:
                    poller.unregister(pidfds[pid])
                    os.close(pidfds.pop(pid))
                sig = (tuple(sorted((p, i[0], i[3]) for p, i in T.items())), tuple(sorted(R.items())), ended)
                now = time.monotonic()
                if sig != last_sig:
                    last_sig, last_change = sig, now
                elif now - last_change > VC_STALL_S:
                    broken = "stalled %d real s at V+%d ms; blocking %s" % (VC_STALL_S, self.v - VC_V0,
                             ["%d:%s:%s" % (p, T[p][0], T[p][3]) for p in blocking if p in T])
                    break
                continue
            # ---- QUIESCENT: nothing of the sandbox can act before V moves
            self.stats["quiescent"] += 1
            if os.environ.get("VCDEBUG"):
                with open(os.path.join(self.sbx.W, "vcdebug.log"), "a") as f:
                    fdn = {}
                    for p in fresh:
                        try:
                            fl = open(os.path.join(self.dir, "p.%d" % p)).read().split()[3:]
                            fdn[p] = [os.readlink("/proc/%d/fd/%s" % (p, x)) for x in fl]
                        except OSError as e:
                            fdn[p] = str(e)
                    f.write("Q V+%d T=%s fresh=%s conf=%s fds=%s\n" % (self.v - VC_V0, {p: i[:4] for p, i in T.items()}, fresh,
                                                                    sorted(self.confirmed), fdn))
            sample()
            if term_on and not term_seen:
                try:
                    term_seen = term_on[0] in open(lp, errors="replace").read()
                except OSError:
                    pass
                if term_seen:
                    term_at = self.v + term_on[1]
            cands = [r[1] for r in fresh.values() if r[1] >= 0]
            if ev:
                cands.append(ev[0][0])
            if ended is None:
                cands.append(cap_v)
            if term_at is not None:
                cands.append(term_at)
            if post_cap is not None:
                cands.append(post_cap)
            if not cands:
                broken = "every process waits forever at V+%d ms" % (self.v - VC_V0)
                break
            n = max(min(cands), self.v)
            if n > self.v:
                self.v = n
                self.write_now()
                self.stats["advances"] += 1
            while ev and ev[0][0] <= self.v:
                apply_ev(ev.pop(0)[1])
            signalled = False
            if term_at is not None and self.v >= term_at:   # `timeout` forwards it to the monitor's process group
                proc.send_signal(signal.SIGTERM)
                term_at, signalled = None, True
            if ended is None and self.v >= cap_v:         # the scenario's end: `timeout`'s own expiry path (exit 124)
                proc.send_signal(signal.SIGALRM)
                ended, post_cap, signalled = "cap", self.v + post_ms, True
            if signalled:                                  # the group's parked processes are woken by the signal
                for pid, r in list(fresh.items()):
                    if T[pid][2] == tpid:
                        self.consumed[pid] = r[0]
                        del fresh[pid]
            if post_cap is not None and self.v >= post_cap:
                break
            for pid, r in fresh.items():
                if 0 <= r[1] <= self.v:
                    self.wake(pid, r[0], "wakes")
        # ---- the end: what is left of the sandbox (the detached reboot process past its grace) is killed, as before
        sample()
        for pid in self.tree(me, {syslogd_pid}):
            if pid != tpid:
                try:
                    os.kill(pid, signal.SIGKILL)
                except OSError:
                    pass
        try:
            proc.wait(timeout=30)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait()
            broken = broken or "timeout did not exit"
        for pid in self.tree(me, {syslogd_pid}):   # orphans killed above: reap
            try:
                os.waitpid(pid, os.WNOHANG)
            except ChildProcessError:
                pass
        for fd in pidfds.values():
            os.close(fd)
        os.close(self.bell)
        if ended is None:
            broken = broken or "the run ended before its virtual end"
        elif proc.returncode == 124 and ended == "exit":
            broken = broken or "timeout's REAL cap (%d s) ended the run" % VC_REAL_CAP_S
        out = {"v0_ms": VC_V0, "v_end_ms": self.v - VC_V0, "end": ended, "broken": broken}
        out.update(self.stats)
        return out


def net_macs(text):
    """{section: macaddr} of a network file (an anonymous section is "@TYPE", then "@TYPE:NAME" by its `name`)"""
    macs, sec = {}, None
    for l in text.splitlines():
        m = re.match(r"\s*config (\S+)(?: '?([^'\s]+)'?)?", l)
        if m:
            sec = m.group(2) or "@" + m.group(1)
            continue
        m = re.match(r"\s*option name '?([^'\s]*)'?", l)
        if m and sec and sec.startswith("@") and ":" not in sec:
            sec = sec + ":" + m.group(1)
            continue
        m = re.match(r"\s*option macaddr '?([^'\s]*)'?", l)
        if m and sec:
            macs[sec] = m.group(1)
    return macs


def run(sbx, name, which, out, scale, use_strace, vclock=True):
    sc = SCEN[name]
    sbx.reset()
    st = dict(DEFAULT)
    nodrv = sc["init"].get("nodrv", False)
    st.update({k: v for k, v in sc["init"].items() if k != "nodrv"})
    sbx.set_uci(CANARY_UCI)
    sbx.set_uci(sc["uci"])
    if sc.get("pad"):                                      # #574: a big gpon file
        sbx.put("etc/config/gpon", sbx.get("etc/config/gpon").decode() + "\nconfig gpon 'w727pad'\n\toption pad '%s'\n"
                % ("A" * sc["pad"]))
    if sc.get("brk"):                                      # #574: unparsable from the start
        sbx.put("etc/config/gpon", sbx.get("etc/config/gpon").decode() + "bogus line\n")
    if sc.get("netrep") or sc.get("netadd"):               # a network configuration of the scenario's own (los_restore_devsec)
        t = sbx.get("etc/config/network").decode()
        for a, b in sc.get("netrep", []):
            assert t.count(a) == 1, a
            t = t.replace(a, b)
        sbx.put("etc/config/network", t + sc.get("netadd", ""))
    for n, v in sc.get("cfg", {}).items():                 # canned stub answers (/cfg/<name>.<arg1>.{rc,out})
        sbx.put("cfg/" + n, v)
    pre = sc.get("prestatus")
    if pre == "json":                                      # what a previous instance (procd respawn) left behind
        os.makedirs(sbx.p("tmp/run/omci-ng"), exist_ok=True)
        sbx.put(STATUS_REL, '{"schema":"omci-ng/1","tool":"monitor","version":"x","pid":1,"monitor":{"tick":3,'
                '"env_writes":7,"last_env_write":"a\\"b\\u00e9@3","spawns":0},"uptime_s":9,"updated_s":9}\n')
    elif pre == "lct_off":                                 # W492 (F4): the previous instance died inside the window
        os.makedirs(sbx.p("tmp/run/omci-ng"), exist_ok=True)
        sbx.put(STATUS_REL, '{"schema":"omci-ng/1","tool":"monitor","version":"x","pid":1,"monitor":{"tick":3,'
                '"lct_port_off":true,"env_writes":0,"last_env_write":"","spawns":0},"uptime_s":9,"updated_s":9}\n')
    elif pre == "legacy":
        sbx.put("tmp/gpon_monitor.status", "version=1\nenv_writes=5\nlast_env_write=reboottry@2\nspawns=0\n")
    for k, v in sc.get("env", {}).items():                 # pre-seed with stock2's REAL fw_setenv on the env FILE
        subprocess.run(["unshare", "-r", "-n", "chroot", sbx.R, "/realbin/fw_setenv", k, v], check=True,
                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    if not nodrv:
        sbx.apply(st, set(DEFAULT))
    else:
        sbx.apply(st, set(DEFAULT) - set(FILES))
    if sc.get("fwfail"):
        sbx.fw_fail()
    if sc.get("fwslow"):
        sbx.fw_slow(sc["fwslow"])
    env0 = env_parse(sbx.get("dev/mtd1"))
    # this boot's kernel command line: U-Boot's addmisc passes the env's ethaddr (absent there: none on the line)
    eth0 = env0["vars"].get("ethaddr")
    sbx.put("proc/cmdline", "root=/dev/mtdblock2 rootfstype=squashfs%s machtype=SFP\n"
            % (" ethaddr=" + eth0 if eth0 else ""))
    gpon0 = sbx.get("etc/config/gpon").decode()
    net0 = sbx.get("etc/config/network").decode()
    scale = min(scale, sc.get("scale", scale)) if which == "ours" else 1000   # stock2's ELF and the shipped binary: real clock
    vclock = vclock and which == "ours" and not use_strace  # W817: stock2's ELF / the shipped binary / an strace run: real time
    binpath = {"stock": "/opt/lantiq/bin/monitor", "ours": "/cfg/w476/bin/monitor_sim", "shipped": "/cfg/w476/bin/monitor"}[which]
    sbx.put("cfg/w476/self", binpath + "\n")             # W1363: what OUR monitor's env write child runs (ENVW_WRAP)
    dur = sc["dur"] * scale / 1000.0
    sl_path = sbx.p("cfg/syslog.log")
    syslogd = subprocess.Popen([sys.executable, os.path.join(sbx.W, "syslogd.py"), sbx.p("dev/log"), sl_path])
    _KIDS.append(syslogd)                                  # killed if this run dies (an orphan holds the caller's pipes)
    wait_syslogd(sbx.p("dev/log"), syslogd)
    # vclock: `timeout` is only the REAL safety net (VC_REAL_CAP_S); the run ends at the scenario's VIRTUAL end, when the player
    # sends `timeout` SIGALRM — its own expiry path: TERM to the monitor's process group, exit 124 (as a real-time run ends)
    cmd = ["timeout", "-s", "TERM", "-k", "60" if vclock else "3", "%.2f" % (VC_REAL_CAP_S if vclock else dur), "unshare", "-r", "-n", "chroot",
           sbx.R, "/usr/bin/env", "-i", "PATH=/usr/sbin:/usr/bin:/sbin:/bin", "HOME=/root",
           # our binaries carry DSP ASE instructions (-mdsp): the binfmt qemu of the exec'd program needs a 34K model
           "QEMU_CPU=" + os.environ.get("QEMU_CPU", "34Kf")]
    if which == "ours":
        cmd.append("MON_SIM_TICK_MS=%d" % scale)
    cmd.append(binpath)
    trace = os.path.join(sbx.W, "out", "%s.%s.strace" % (name, which))
    if use_strace:
        cmd = ["strace", "-f", "-qq", "-ttt", "-e", "trace=execve,clone,clone3,fork,vfork", "-e", "signal=none", "-o", trace] + cmd
    term_on = sc.get("term_on")                            # (pattern in the fake driver's ioctl.log, monitor-s after it)

    def apply_ev(ch):
        ch = dict(ch)
        dl = ch.pop("_delta", None)                        # W490/W492: an UNCOMMITTED `uci set` (the monitor reloads it)
        if dl is not None:
            os.makedirs(sbx.p("tmp/.uci"), exist_ok=True)
            sbx.put("tmp/.uci/gpon", "".join("gpon.onu.%s='%s'\n" % kv for kv in dl.items()))
        rm = ch.pop("_rm", None)                           # r626: a file removed by someone else (e.g. /tmp/oltstatus1)
        if rm is not None and os.path.isfile(sbx.p(rm)):
            os.unlink(sbx.p(rm))
        if ch.pop("_break", None):                         # #574: the gpon file becomes unparsable (new inode)
            sbx.put("etc/config/gpon", sbx.get("etc/config/gpon").decode() + "bogus line\n")
        if ch.pop("_delta_clear", None):
            fp = sbx.p("tmp/.uci/gpon")
            if os.path.exists(fp):
                os.unlink(fp)
        st.update(ch)
        sbx.apply(st, set(ch))

    timeline = sorted(sc["tl"], key=lambda x: x[0])
    seen = set()                                           # W492 (F2): every distinct monitor.json (inode, mtime) = one write
    vres = None
    if vclock:
        vc = Vclock(sbx)                                   # before the monitor starts: its first clock read finds vc/now
        so_f, se_f = (open(os.path.join(sbx.W, "out", "%s.%s.%s" % (name, which, k)), "w+b") for k in ("stdout", "stderr"))
        t0 = time.monotonic()
        proc = subprocess.Popen(cmd, stdout=so_f, stderr=se_f)
        vres = vc.run(proc, [(VC_V0 + t * scale, ch) for t, ch in timeline], apply_ev, VC_V0 + sc["dur"] * scale,
                      (term_on[0], term_on[1] * scale) if term_on else None, 30 * scale, seen, syslogd.pid)
        elapsed = time.monotonic() - t0
        so_f.seek(0); se_f.seek(0)
        so, se = so_f.read(), se_f.read()
        so_f.close(); se_f.close()
    else:
        t0 = time.monotonic()
        proc = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        if term_on:
            def terminator():
                lp = sbx.p("cfg/w476/ioctl.log")
                while proc.poll() is None:
                    try:
                        seen_it = term_on[0] in open(lp, errors="replace").read()
                    except OSError:
                        seen_it = False
                    if seen_it:
                        time.sleep(term_on[1] * scale / 1000.0)
                        if proc.poll() is None:
                            proc.send_signal(signal.SIGTERM)   # `timeout` passes it on to the monitor (one exec chain)
                        return
                    time.sleep(0.01)
            threading.Thread(target=terminator, daemon=True).start()
        # sampled every 5 ms (a tick is >= 100 ms)
        stop = threading.Event()
        def sampler():
            sp = sbx.p(STATUS_REL)
            while not stop.is_set():
                try:
                    x = os.stat(sp)
                    seen.add((x.st_ino, x.st_mtime_ns))
                except FileNotFoundError:
                    pass
                time.sleep(0.005)
        th = threading.Thread(target=sampler, daemon=True)
        th.start()
        for t, ch in timeline:
            delay = t0 + t * scale / 1000.0 - time.monotonic()
            if delay > 0:
                time.sleep(delay)
            apply_ev(ch)
        so, se = proc.communicate(timeout=dur + 30)
        stop.set()
        th.join()
        elapsed = time.monotonic() - t0
        # #543 (W637): the shared reboot runs in a DETACHED process (setsid: `timeout` does not reach it) that ends ~25
        # monitor-s after it started (sysrq-b at 20 s, "still up" 5 s later). Wait for every process left in this chroot
        # (bounded), so its syslog lines and its sysrq-b are part of THIS run; then kill what is left (never a pattern kill:
        # root == this sandbox). The vclock run does the same on the virtual clock (Vclock.run's post phase).
        left = lambda: [d for d in os.listdir("/proc") if d.isdigit() and _proc_root(d) == sbx.R]
        deadline = time.monotonic() + 30 * scale / 1000.0 + 3
        while left() and time.monotonic() < deadline:
            time.sleep(0.05)
        for d in left():
            try:
                os.kill(int(d), signal.SIGKILL)
            except OSError:
                pass
    time.sleep(0.2)
    syslogd.terminate()
    syslogd.wait()
    env1 = env_parse(sbx.get("dev/mtd1"))
    env1_sha = hashlib.sha256(sbx.get("dev/mtd1") or b"").hexdigest()
    res = {
        "scenario": name, "which": which, "scale_ms": scale, "dur_s": sc["dur"], "elapsed_real_s": round(elapsed, 2),
        "rc": proc.returncode, "stdout": so.decode("latin1"), "stderr": se.decode("latin1")[-2000:],
        "note": sc["note"], "uci": sc["uci"], "img": bool(sc.get("img")), "vclock": vres,
    }
    stub = (sbx.get("cfg/stub.log") or b"").decode("latin1").splitlines()
    res["calls"] = [re.sub(r"^\d+ ", "", l) for l in stub]
    # N12: each stub's start, in SECONDS of its clock (vclock: the virtual ms /1000, exact; real: `date +%s`)
    res["stub_times"] = [(int(m.group(1)) / 1000.0 if vclock else int(m.group(1)), m.group(2))
                         for m in (re.match(r"^(\d+) (.*)$", l) for l in stub) if m]
    res["ioctl"] = [re.sub(r"^\d+ ", "", l) for l in (sbx.get("cfg/w476/ioctl.log") or b"").decode("latin1").splitlines()]
    syslog = []
    for l in (sbx.get("cfg/syslog.log") or b"").decode("latin1").splitlines():
        m = re.match(r"^[\d.]+ <(\d+)>(?:\w{3} [ \d]\d \d\d:\d\d:\d\d )?([^:]*): (.*)$", l)
        if m:
            syslog.append({"pri": int(m.group(1)), "tag": re.sub(r"\[\d+\]$", "", m.group(2)), "msg": m.group(3)})
        else:
            syslog.append({"raw": l})
    res["syslog"] = syslog
    res["env_before"] = env0["vars"]
    res["env_after"] = env1["vars"]
    res["env_changed"] = {k: (env0["vars"].get(k), env1["vars"].get(k)) for k in set(env0["vars"]) | set(env1["vars"])
                          if env0["vars"].get(k) != env1["vars"].get(k)}
    res["env_writes"] = env1["maxflag"] - env0["maxflag"]
    res["env_sha256"] = env1_sha                           # W1363: the env FILE's bytes after the run (both copies, the gaps)
    res["env_copies"] = env1["copies"]
    res["gpon_changed"] = gpon0 != sbx.get("etc/config/gpon").decode()
    net1 = sbx.get("etc/config/network").decode()
    res["network_diff"] = [l for l in net1.splitlines() if l not in net0.splitlines()]
    res["network_macs"] = net_macs(net1)                  # W908: each section's macaddr after the run (the restore's)
    res["network_macs_before"] = net_macs(net0)           # N3: … and before it (the interfaces' copies must stay as they were)
    tmpfiles = {}
    for n in sorted(os.listdir(sbx.p("tmp"))):
        fp = os.path.join(sbx.p("tmp"), n)
        if os.path.isfile(fp) and not os.path.islink(fp):
            tmpfiles[n] = open(fp, "rb").read()[:1500].decode("latin1")
    res["tmp"] = tmpfiles
    res["sysrq"] = (sbx.get("proc/sysrq-trigger") or b"").decode("latin1")   # #543: "b" = the reboot reached sysrq-b
    # TASKS #661: the reboot's kernel-log line (dev/kmsg is a regular file here, the player's records + what the reboot appended)
    res["kmsg_reboot"] = [l for l in (sbx.get("dev/kmsg") or b"").decode("latin1").splitlines() if "reboot requested by" in l]
    raw = sbx.get(STATUS_REL)
    res["status_doc"] = raw.decode("latin1") if raw is not None else None
    res["pre_env_writes"] = {"json": 7}.get(pre, 0)    # (W908: the legacy file's 5 are no longer carried over)
    res["status_writes"] = len(seen) - (1 if pre in ("json", "lct_off") else 0)
    try:
        res["status"] = legacy_view(json.loads(raw)) if raw is not None else {}
    except ValueError:
        res["status"] = {"_invalid": True}
    res["canaries"] = list(CANARY_UCI.values()) + [env0["vars"].get(k) for k in ("omci_loid", "omci_lpwd", "nPassword")
                                                  if env0["vars"].get(k)]
    goi = env0["vars"].get("goi_config") or ""
    if "@" in goi:
        res["canaries"].append(goi.split("@", 1)[1][:24])
    if use_strace:
        res["spawns"] = parse_strace(trace, binpath)
    with open(out, "w") as f:
        json.dump(res, f, indent=1, sort_keys=True)
    return res


def main():
    if len(sys.argv) > 1 and sys.argv[1] == "--list":
        for k, v in SCEN.items():
            print("%-12s %3ds  %s" % (k, v["dur"], v["note"]))
        return
    a = sys.argv[1:]
    scale, strace, vclock = 1000, False, True
    if "--scale" in a:
        i = a.index("--scale"); scale = int(a[i + 1]); del a[i:i + 2]
    if "--strace" in a:
        a.remove("--strace"); strace = True
    if "--real" in a:
        a.remove("--real"); vclock = False
    if len(a) != 4 or a[1] not in SCEN or a[2] not in ("ours", "stock", "shipped"):
        sys.exit(__doc__)
    sbx = Sbx(a[0])
    os.makedirs(os.path.join(sbx.W, "out"), exist_ok=True)
    try:
        run(sbx, a[1], a[2], a[3], scale, strace, vclock)
    except BaseException:                                  # a crash / BROKEN exit: no helper outlives the player
        for k in _KIDS:
            if k.poll() is None:
                k.kill()
        raise


if __name__ == "__main__":
    main()
