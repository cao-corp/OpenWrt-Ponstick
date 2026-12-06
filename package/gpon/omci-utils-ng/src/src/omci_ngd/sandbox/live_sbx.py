#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""live_sbx.py — omci_ngd's "live" sampler (TASKS #498 phases 1 + 1b) in the NGD_SANDBOX build under qemu, against a FAKE /proc
(stat, meminfo, interrupts, driver/onu/pe_live, …), the event fake of events_sbx.py, and the sampler's OWN fake handles
./dev/onu0.live and ./dev/optic0.live (LiveDev: IOCT = a typed getter with canned struct bytes, CLIQ = a CLI verb with a canned
reply built from counters that advance with time; every command received is logged).

    live_sbx.py --root <empty sandbox dir> --bin <omci_ngd.sbx> [--scen all|a,b] [--keep-status <dir>]
    live_sbx.py --root <empty dir> --bin <omci_ngd.sbx> --latency-only [--label NAME]   print the drain-latency numbers only
                                                                                        (any build: the "before" binary too)

Scenarios (each a FRESH tree <root>/<name>/, its own daemon; cwd and $OMCI_NGD_ROOT = the tree; the sandbox build samples
SLOW every 6 s instead of 60 s, FAST at the real 1 s). W900 (TASKS #657 C1): every tree runs the image's ubusd; the rings are
read through `ubus call omci_ngd live` (watch: false) — the names TAIL / FAST / SLOW / SLOWTAIL / INDEX are the documents those
retired files held, answered by the method (see "W900" below) — and a page's heartbeat is a `live` call:
  lv_basic     files at start (live_now.json, live_inv.json; golden schema of every document, credential canaries planted in
               the fake /proc/cmdline), the retired files never written, no FAST
               without a heartbeat (the reads are not one), FAST within one wake-up of a `live` call, 1 s spacing, every
               phase-1b id from its source (typed getters, CLI verbs, /proc/interrupts, pe_live), MID rows every 5th sample,
               only DESIGN §15's commands sent, SLOW during FAST = the aggregate, FAST stops 10 s after the last call, SLOW
               keeps running (the sidecar), the reply's numbers, live_inv.json rewritten only on a change
  lv_restart   the SLOW ring and its seq restored after a daemon restart (same boot), FAST empty; a live_slow.bin whose
               samples lie in the future (another boot) is not restored
  lv_cli       the test-only `cli` row (./etc/live_cli.test): the command received has the reset mask 0, the canned reply's
               ` value=` parsed, a reply without the field = null
  lv_nodev     no sampler device: its ids null, /proc ids read, one log line
  lv_latency   the ONU-FIFO drain latency (element sent -> the daemon's first READ) with FAST running vs not: every element
               under the guardian's 200 ms grace, no suspension; the numbers are printed (IMPL_OMCI_NGD.md § live sampler)
  lv_slow_yield  the drain latency while a page open's `live` call renders a page of a FULL 24 h ring (the yield between 8 KiB
               chunks; W900: no ring file is written any more — the call is the largest render)
  lv_views     W659 (TASKS #546): W653's three driver views — pe_live's tse*/fsqm_peak* lines and /proc/driver/onu/gtc_alarm in
               W653's exact formats (a sig_fail acknowledge count that rises): every new id from its line, the counts rising
               sample by sample, the SLOW sample = the last value; then an older driver (no new line, no gtc_alarm) and an EMPTY
               gtc_alarm (GTC not mapped): every new id null, never 0
  lv_tcg       W659 §6: /proc/driver/onu/tcont_grant (W653 §6.1's exact format) in live_slow's tcont_grant — a fibre-like read
               (two data Alloc-IDs + the OMCC; the SStart / SStop range on one, W1179), the bench's all-zero read, a torn-heavy
               read, the driver's widest file (24 records, > 4 KiB), an absent file (null); then a SLOW read
               (a FIFO whose writer holds the read 600 ms, as the driver's 64 sleeps do): FAST samples stay 1 s apart and an ONU
               FIFO element sent DURING the blocked read is drained within the guardian's grace — the worker thread, not the loop,
               blocks
  lv_rpcd      W900: rpcd's luci.gpon (the shipped plugin, the image's ucode) on the real object — page open through the
               pages, the call as heartbeat, steady polls, object mode, inventory_get, events_get, the assistant's reads
  lv_shaper    W650: the upload shapers' state in the SLOW documents (Gpe: the fake's shaper / queue / T-CONT configuration) — the
               listed set and its attribution, one status read per listed shaper per tick and none for another index, the
               verdicts and counters, an OMCI MIB reset re-scanning at the next tick, a refusing read null and named
Every assertion is named "live.*"; test/mutate.py keys on them. rc 0 all pass · 1 a failure · 2 broken probe · 75 no failure,
but a TIMING row was left unmeasured by a starved host ("BRKN <row> -- BROKEN PROBE (host starved: …)"; W837,
tools/host_starve.py: each sample's bound is checked on the wall clock and again with the run-queue wait of the daemon and
its fakes taken off — a row that holds only the second way is BROKEN, never PASS; one that fails both ways FAILS). W1056 (TASKS
#677): the wait includes the measured threads' TRACER (suite_stamp's strace: a traced syscall waits for it), and lv_basic's
timed rows — the FAST start / cadence / stop, every rate over a gap (whose counters the /proc FEEDER thread advances: its wait
counts too) — go through Window; `live_sbx.py --selftest` proves Window's verdicts on a synthetic history and 4 mutants of it.
--keep-status: lv_basic's `live` tail and whole SLOW ring (the method's documents) and live_inv.json + their canaries go to
<dir>/<tool>/.

LIMITS: qemu-user on the host kernel: this proves the daemon's logic, files and bounds, not the real /proc of 6.12 or the
real ioctls (the bench does that). The latency numbers are qemu's (a relative comparison, not the 34Kc's).
"""
import argparse, json, os, random, re, shutil, signal, socket, struct, subprocess, sys, threading, time


def _qemu_target_dir():
    """omci-utils-ng/tools (qemu_target.py), walking up from this file: a COPY of it under build/scratch finds it too (W1257)"""
    d = os.path.dirname(os.path.realpath(__file__))
    while True:
        for t in ("tools", "omci-utils-ng/tools"):
            if os.path.isfile(os.path.join(d, t, "qemu_target.py")):
                return os.path.join(d, t)
        if d == os.path.dirname(d):
            sys.exit("BROKEN PROBE: no tools/qemu_target.py above " + os.path.realpath(__file__))
        d = os.path.dirname(d)


sys.path.insert(0, _qemu_target_dir())
import qemu_target  # noqa: E402  (the image's library path under a qemu prefix — Arch's /lib is x86, 2026-11-11)

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import events_sbx as E  # noqa: E402  (FakeDev, Tree, el, children, status_check)
SC = E.status_check

# (TAIL, FAST, SLOW, SLOWTAIL, INDEX: retired files since W900 — handles of the method's documents, RETIRED below)
TAIL, FAST, SLOW, INV, BIN, NOW, SLOWTAIL, INDEX = ("var/run/omci-ng/" + f for f in
                                                    ("live_tail.json", "live_fast.json", "live_slow.json", "live_inv.json",
                                                     "live_slow.bin", "live_now.json", "live_slow_tail.json", "live_index"))
WANT = "var/run/omci-ng/live.want"
PEAK = "var/run/omci-ng/live_peak.bin"          # W629: the boot's GEM peaks (binary, native endian)
CANARIES = ["GOICANARY77", "PWCANARY42", "0123456789abcdef01234"]
CMDLINE = ("console=ttyLTQ0,115200 goi_config=GOICANARY77 nPassword=PWCANARY42 blob=0123456789abcdef01234 mem=63M "
           "maxvpes=1\n")
CPUINFO = "system type\t\t: SoC Lantiq FALC-ON\ncpu model\t\t: MIPS 34Kc V5.6\nBogoMIPS\t\t: 265.42\n"
MEMINFO = ("MemTotal:          61440 kB\nMemFree:           10240 kB\nMemAvailable:      30000 kB\nCached:             9000 kB\n"
           "Shmem:               512 kB\n")
# W638: /proc/driver/onu/status in our driver's format (drv_onu_linux.c "%7s-isr max duration = %8u ticks (%5u usec)")
ONU_STATUS = ("spinlocks\n     ictrlc-spinlock max duration =        0 ticks (    0 usec) fname = (null) count = 0 flags = 0x0\n"
              "PLOAM[0]\ncurrent state = 5\n gtc_ds-isr max duration =    41000 ticks (  205 usec)\n"
              " gtc_us-isr max duration =      400 ticks (    2 usec)\n    iqm-isr max duration =        0 ticks (    0 usec)\n"
              "    tmu-isr max duration =  2000000 ticks (10000 usec)\n   link-isr max duration =        0 ticks (    0 usec)\n"
              " config-isr max duration =     1000 ticks (    5 usec)\nploam-state[5] max gtc_ds duration =    41000 ticks (  205 usec)\n")
GRANT_BPS, GRANT_BASE, ALLOC_PS = 812500, 2 ** 32 - 3 * 812500, 16000   # W638: 6.5 Mbit/s granted, wrapping 3 s after start
REFUSED_PS, LANE_ERR_PS = 400, 12                # W1437 YL: refused upstream allocations, router-lane code errors per second
# W1437 YL: the driver's GEM port view (gpe_gem_port_dump's format): the OMCI channel, two data ports (one decrypted), an
# upstream-only port and the multicast port -> pon.ds_ports 2, pon.ds_ports_enc 1
GEM_PORT_VIEW = "GEM PORT ID  GEM PORT IDX  OMCI  MC  ENCRYPT  DIR\n" + "".join(
    "%11d  %12d  %4d  %2d  %7d  %3d\n" % r for r in ((1, 0, 1, 0, 0, 3), (1100, 1, 0, 0, 1, 3), (1101, 2, 0, 0, 0, 2),
                                                     (1102, 3, 0, 0, 1, 1), (4000, 4, 0, 1, 0, 2)))
# W1437 YL: the router lane view (B56 / B62 / B63 keys): 3 + 1 + 2 + 1 absorbed losses, 1 + 1 that took the link down
HOST_LANE = ("port=0\npoll=serdes\nspeed=2500\nan=on\nin_sync=yes\ndecision=page\npolls=1200\nsync_losses=9\nrekicks=1\n"
             "rate_switches=0\nbringups=1\nan_pages=2\nan_fallbacks=0\nsgmii_swaps=0\nlink=up\nlook=none\nlooks=40\n"
             "loss_gone_reread=3\nloss_gone_4ms=1\nloss_gone_12ms=0\nloss_gone_28ms=2\nloss_gone_60ms=0\nloss_gone_124ms=1\n"
             "loss_down_1s=1\nloss_down_10s=0\nloss_down_longer=1\nloss_down_open=0\nrx_code_errors=%d\nrx_code_errors_full=0\n")
# W659: W653's views. §1.1 + §3.1 lines appended to pe_live (TSE 1 never RUN, TSE 2 half, TSE 3 one idle read, TSE 4/5 always RUN)
PE_W653 = ("tse_samples=1024\ntsestat_and=0x31\ntsestat_or=0x3d\ntse0_idle=0\ntse1_idle=1024\ntse2_idle=512\ntse3_idle=1\n"
           "tse4_idle=0\ntse5_idle=0\nfsqm_peak_state=1\nfsqm_pool=18368\nfsqm_min_free=18303\nfsqm_peak_used=65\n"
           "fsqm_threshold=18272\nfsqm_t4u_irqs=2\nfsqm_t4u_unconfirmed=0\nfsqm_peak_arms=1\n")
# §2.1: gtcag's fields in its order; the first 14 latch-backed. The id of the four carrying "frame" is their latch bit's name
GA_FIELDS = ["sig_fail", "sig_degrade", "loss_of_signal", "loss_of_gem_frame", "gem_frame_starvation", "loss_of_gtc_frame",
             "loss_of_gtc_superframe", "ploam_rx_error", "ploam_rx_buffer_error", "ploam_tx_buffer_error", "counter_overflow",
             "plen_warning", "plen_error", "loss_of_allocation", "ploam_dis", "ploam_dact", "ploam_mis", "ploam_mem", "ploam_suf"]
GA_ID = {"loss_of_gem_frame": "gem_lof", "gem_frame_starvation": "gem_stv", "loss_of_gtc_frame": "gtc_lof",
         "loss_of_gtc_superframe": "gtc_lsf"}
W659_IDS = (["tse.%d.busy_pm" % n for n in range(6)] +
            ["fsqm.peak_used", "fsqm.min_free", "fsqm.pool", "fsqm.peak_state", "fsqm.t4u_irqs", "alarm.any"] +
            ["alarm." + GA_ID.get(f, f) for f in GA_FIELDS] + ["alarm.%s.sets" % GA_ID.get(f, f) for f in GA_FIELDS[:14]] +
            ["alarm.sets", "alarm.latch_resets"])


# W659 §6: /proc/driver/onu/tcont_grant as the driver prints it (W653 §6.1)
def tcg_text(recs, samples=64, torn=0, invalid=0, repeat=0, changed=0, used=None, nonzero=None, window_ns=96215040):
    if used is None:
        used = 0
        for r in recs:
            if r[1] < 32:
                used |= 1 << r[1]
    if nonzero is None:
        nonzero = sum(r[3] for r in recs)
    out = ["samples=%d" % samples, "window_ns=%d" % window_ns, "entries_nonzero=%d" % nonzero, "entries_torn=%d" % torn,
           "entries_invalid=%d" % invalid, "entries_repeat=%d" % repeat, "ids_dropped=0", "tcont_used=0x%08x" % used,
           "tcont_changed=%d" % changed, "ids=%d" % len(recs)]
    for r in recs:                                    # an 8th element = the SStart / SStop range (patch 999zzzzzzzzzzzzz4, W1179)
        alloc, slot, omcc, hits, nbytes, idx, flags = r[:7]
        line = ("alloc=%d slot=%d omcc=%d hits=%d bytes=%d bytes_per_s=%d idx_mask=0x%08x flags_or=0x%03x"
                % (alloc, slot, omcc, hits, nbytes, nbytes * 125, idx, flags))
        if len(r) > 7:
            line += " sstart_min=%d sstart_max=%d sstop_min=%d sstop_max=%d" % r[7]
        out.append(line)
    return "\n".join(out) + "\n"


# 1024 as a W1179 driver prints it (the range), 1025 and the OMCC as an older one does (none)
TCG_FIBRE = tcg_text([(1024, 0, 0, 64, 61440, 1, 0x40, (16, 40, 975, 999)), (1025, 1, 0, 32, 6400, 2, 0x40),
                      (12, 31, 1, 64, 1280, 1 << 31, 0xc0)], repeat=3)
# W1179: 24 records at their widest — the driver's worst case is 4,384 bytes, more than the 4 KiB the reader once took
TCG_WIDE = tcg_text([(4072 + i, 32, 0, 2048, 39813120, 0xffffffff, 0xfff, (19439, 19439, 19439, 19439)) for i in range(24)],
                    used=0, window_ns=18446744073709551615)
assert len(TCG_WIDE) > 4096
TCG_BENCH = tcg_text([(255, 31, 1, 0, 0, 0, 0)], window_ns=70000000)
TCG_TORN = tcg_text([(1024, 0, 0, 20, 20000, 1, 0x40), (777, 32, 0, 5, 500, 2, 0xfff)], torn=1500, invalid=7, repeat=30, changed=1,
                    used=0x80000001)


def gtc_alarm_text(lvl, latch, acks, resets):
    """/proc/driver/onu/gtc_alarm as the driver prints it (W653 §2.1, gtc_ll_alarm_view): the four raw words, alarm, the 21 gtcag
    fields (physical_equipment_error before loss_of_allocation), the 14 _latch/_acks pairs, latch_resets"""
    out = ["dsstat_1=0x00002000", "dsistat_1=0x00001ec0", "usistat=0x00000000", "bwmstat=0x%08x" % lvl.get("loss_of_allocation", 0),
           "alarm=%d" % (1 if any(lvl.values()) else 0)]
    for f in GA_FIELDS:
        if f == "loss_of_allocation":
            out.append("physical_equipment_error=0")
        out.append("%s=%d" % (f, lvl.get(f, 0)))
    for f in GA_FIELDS[:14]:
        out += ["%s_latch=%d" % (f, latch.get(f, 0)), "%s_acks=%d" % (f, acks.get(f, 0))]
    out.append("latch_resets=%d" % resets)
    return "\n".join(out) + "\n"

def frm_text(frm):
    """W1282 (DEVIATIONS B55): the FRM_RANGE latch lines gtc_ll_alarm_view appends — none for a driver before B55 (frm None);
    frm_range_last / _last_age_ms only once the PSM thread has reset (resets > 0)"""
    if frm is None:
        return ""
    resets, last, age, now = frm
    return ("frm_range_resets=%d\n" % resets + ("frm_range_last=0x%08x\nfrm_range_last_age_ms=%d\n" % (last, age) if resets else "")
            + "frm_range_now=0x%08x\n" % now)


IDS = ["cpu.util_pm", "cpu.load1_x100", "cpu.ctxt_hz", "cpu.irq_hz", "mem.avail_kb", "mem.free_kb", "mem.cached_kb",
       "mem.shmem_kb", "net.conntrack", "pon.state", "pon.prev_state", "live.sample_us"]
SLOW_MS = 6000
# DESIGN §15: the only commands the sampler may send (a gate on what the fake RECEIVES); never a never-list verb
EXPECTED_CMDS = {"lanpsg 0", "lantcg 0", "gtctcg", "gtcrg", "gpeigsg", "gpetgsg", "scesg", "gpe_sce_counter_get 10 0",
                 "gtcsg", "gpesg", "opticvg"} | {"gpe_sce_counter_get 3 %d" % q for q in range(9)} | \
                {"gpegtcg %d" % i for i in range(16)}       # DESIGN §17.2 (phase 5): the per-GEM totals, NONE
NEVER = ("gtcag", "gtc_counter_get", "gpegcg", "lan_counter_get", "psm_counter_get", "gtctcr", "lanplsg", "calmr1490g",
         "gtccg", "gtcpg", "wolcg", "onurg")
# W1269 (TASKS #771) / W1282 (TASKS #777 R6): the PON tree rows read the driver's FRM_RANGE latch in gtc_alarm (DEVIATIONS B55)
TREE_IDS = ("pon.tree_us_pm", "pon.tree_us_max_pm", "pon.tree_us_class")
FAILS, PASSES = [], []
BROKEN = []                                     # W837: timing rows the HOST starved — not passed, not failed (rc 75)
HS = E.HS                                       # tools/host_starve.py


def check(name, cond, detail=""):
    (PASSES if cond else FAILS).append(name)
    print("%s %s%s" % ("ok  " if cond else "FAIL", name, (" -- " + str(detail)[:700]) if (detail and not cond) else ""))
    return cond


def check_timed(name, raw_ok, corrected_ok, detail="", starve=""):
    """W837: a TIMING row — PASS when the bound held on the wall clock; BROKEN PROBE (host starved) when it held only once each
    sample's run-queue wait is subtracted (host_starve.py: time the daemon / the fake sat RUNNABLE without a CPU); FAIL when
    it fails either way. The bound is the row's own, never widened: a defect is time the daemon RUNS or is BLOCKED."""
    v = HS.verdict(raw_ok, corrected_ok)
    if v == "BROKEN":
        BROKEN.append(name)
        txt = "host starved: %s; raw: %s" % (starve, detail)
        print("BRKN %s -- BROKEN PROBE (%s)" % (name, txt[:900]))
        HS.note_starved(name, txt[:900])
        return None
    return check(name, v == "PASS", "%s; %s" % (detail, starve) if starve else detail)


def chain_meter(t, devs=()):
    """W837: the threads on a drain's path — every thread of the daemon (qemu-user: one host thread per guest thread) as
    "daemon", and the harness threads that answer it (the event fakes' servers, the sampler fakes' per-connection servers) as
    "fake" (max per label, labels summed: host_starve.py)"""
    m = HS.Meter().add_proc("daemon", t.proc.pid)
    # "sum": these threads block in recv() and run only to answer the daemon, which blocks on the answer — every wait of
    # theirs is on the path, one after another (host_starve.py's rule for "sum")
    m.add_threads_fn("fake", lambda: [d.tid for d in devs if d.tid] + [x for L in (t.lonu, t.lopt) for x in list(L.tids)],
                     agg="sum")
    return m


class Hook:
    """W837: a run-queue snapshot taken BY the fake device's thread at each READ / SUSP / ENAB it receives (the window's end);
    the harness waits on it instead of polling (a 1 ms poll loop holds the GIL the fakes need)"""

    def __init__(self, m):
        self.m, self.ev, self.cv = m, [], threading.Condition()

    def __call__(self, kind):
        s = self.m.snap()
        with self.cv:
            self.ev.append((kind, s.wall, s))
            self.cv.notify_all()

    def _first(self, kind, t0, t1=None):
        return next((x for x in self.ev if x[0] == kind and x[1] >= t0 and (t1 is None or x[1] <= t1)), None)

    def first(self, kind, t0, t1=None):
        with self.cv:
            return self._first(kind, t0, t1)

    def wait(self, kinds, t0, timeout):
        with self.cv:
            return self.cv.wait_for(lambda: any(self._first(k, t0) for k in kinds), timeout)

    def all(self, kind):
        with self.cv:
            return [x for x in self.ev if x[0] == kind]


def drain_sample(onu, hk, timeout=2.0):
    """one element sent, the latency to the daemon's first READ (raw, s) and the same with the chain's run-queue wait taken off
    (corrected, s). A guardian SUSP inside the window deletes the element with the FIFO, so no READ answers it; the daemon's
    response is then its RE-ENABLE (ENAB: guard_beat runs first at every wake-up of the loop), and the corrected value is the
    time to that ENAB minus the wait. (Ending the window at the SUSP itself would cap every such sample at the guardian's own
    200 ms + its lateness — a defect could never read as more than the grace, so under load it would pass as starvation.)
    Such a sample's RAW time is the timeout (exactly 2000 ms) whenever the re-enable came from a yield inside a wake-up: the
    ENAB's reply consumes the element's WAKE and the yield's poll finds nothing, so no READ follows (W1144, TASKS #724: a
    2000 ms sample is a suspension, never a 2-s wait of the daemon's)"""
    a = hk.m.snap()
    k = len(onu.read_times)
    ts = time.time()
    onu.send(E.el(14))
    with hk.cv:                                   # the READ hook notifies after read_times got the stamp
        hk.cv.wait_for(lambda: any(x >= ts for x in onu.read_times[k:]), timeout)
    with onu.lock:
        first = next((x for x in onu.read_times[k:] if x >= ts), None)
    if first is not None and first - ts > timeout:
        first = None
    lat = (first - ts) if first is not None else timeout
    end = ts + lat
    su = hk.first("SUSP", ts, end)
    rd = hk.first("READ", ts) if first is not None else None
    if su is not None:
        hk.wait(("ENAB",), su[1], timeout)
        en = hk.first("ENAB", su[1])
        if en is not None:
            b, span = en[2], en[1] - ts
        else:
            b = hk.m.snap()
            span = b.wall - ts
    elif rd is not None:
        b, span = rd[2], lat
    else:
        b, span = hk.m.snap(), lat
    w = hk.m.waits(a, b)
    return {"lat": lat, "corr": span - HS.total(w) / 1000.0, "wait": w, "susp": su is not None}


def fast_gaps(m, ts_):
    """W837: [(raw gap ms, corrected gap ms, waits)] between consecutive FAST sample stamps (the daemon's CLOCK_MONOTONIC, the
    host's under qemu-user), the correction from the meter's history inside the gap"""
    out = []
    for a, b in zip(ts_, ts_[1:]):
        w = m.wait_between(a, b)
        out.append((b - a, b - a - HS.total(w), w))
    return out


def gaps_text(gaps, bound):
    bad = [x for x in gaps if x[0] > bound]
    return "%d of %d FAST gaps over %d ms%s" % (len(bad), len(gaps), bound, (": " + "; ".join(
        "raw %d ms, run-queue wait %s ms, corrected %.0f ms" % (x[0], {k: round(v) for k, v in x[2].items()}, x[1])
        for x in bad[:6])) if bad else "")


def starve_text(recs, bound):
    """the over-bound samples, with their numbers — the worst CORRECTED first (the ones that decide the verdict)"""
    bad = sorted([r for r in recs if r["lat"] >= bound], key=lambda r: -r["corr"])
    return "%d of %d samples over %d ms (%d still over once the wait is off): %s" % (
        len(bad), len(recs), bound * 1000, sum(1 for r in bad if r["corr"] >= bound), "; ".join(
        "raw %.0f ms, run-queue wait %s ms, corrected %.0f ms%s" % (1000 * r["lat"], {k: round(v) for k, v in r["wait"].items()},
                                                                   1000 * r["corr"], " (SUSP)" if r["susp"] else "")
        for r in bad[:6]))


class Window:
    """W1056 (TASKS #677): lv_basic's FAST window measured — the run-queue history of the daemon, its fakes, the /proc feeder
    (Proc: its counters advance one step per 0.25 s of ITS progress, so a starved feeder is a slower counter) and their tracer
    (host_starve.py: a traced syscall waits for strace). Each timed row below is checked on the raw numbers and again with the
    measured wait taken off; the bound itself is the row's own, never widened."""

    CHAIN = ("daemon", "fake", HS.TRACER)           # a FAST sample's own path (its stamp, its reads)

    def __init__(self, t, devs, pr):
        self.m = chain_meter(t, devs)
        self.m.add_thread("feeder", pr.native_id)
        self.m.start()

    def wait(self, a, b, labels):
        return HS.total(self.m.wait_between(a, b), labels)

    def gap_wait(self, a, b):                      # a gap's own wait (the sample at b ran late)
        return self.wait(a, b, self.CHAIN)

    def prev_wait(self, a, hi):                    # the wait before the gap's start (the sample at a ran late)
        return self.wait(a - hi, a, self.CHAIN)

    def rate_wait(self, a, end):                   # a rate's window: the chain and the feeder
        return self.wait(a, end, self.CHAIN + ("feeder",))

    def cadence(self, ts_, lo, hi):
        """FAST gaps in [lo, hi]: (raw_ok, corrected_ok, text). A LONG gap is explained only by the wait inside it (the sample
        ran late); a SHORT one only by the wait in the hi ms before the PREVIOUS stamp (that sample ran late; this one is back
        on the daemon's schedule). No gap explained either way -> the row FAILS at any load."""
        rows = []
        for a, b in zip(ts_, ts_[1:]):
            g, w_in, w_prev = b - a, self.gap_wait(a, b), self.prev_wait(a, hi)
            rows.append((g, w_in, w_prev, lo <= g <= hi, g - w_in <= hi and g + w_prev >= lo))
        bad = [r for r in rows if not r[3]]
        return (bool(rows) and all(r[3] for r in rows), bool(rows) and all(r[4] for r in rows),
                "%d of %d FAST gaps outside %d..%d ms%s" % (len(bad), len(rows), lo, hi, (": " + "; ".join(
                    "gap %d ms, run-queue wait in it %.0f ms, before its start %.0f ms" % r[:3] for r in bad[:6])) if bad else ""))

    def rate(self, ts_, sample_us, vals, lo, hi, n, period, skip_none):
        """the last n samples of one rate id in [lo, hi] (skip_none: a null sample is not checked — the row's own rule):
        (raw_ok, corrected_ok, text). A rate is a counter delta over the gap W between two stamps; the counter's progress
        inside the gap can be off by at most the wait S of the chain AND the feeder from 1400 ms before the previous stamp to
        the end of this sample's reads (the stamp-to-read skew of both ends, a late feeder), so the corrected check is
        lo*(W-S)/W <= v <= hi*(W+S)/W — with no wait, the bound itself. (The tail's first sample has no previous stamp in the
        tail: W = the period, S from 2 x 1400 ms before it.)"""
        rows = []
        if len(vals) != len(ts_):
            return False, False, "%d values for %d stamps" % (len(vals), len(ts_))
        for j in range(max(0, len(ts_) - n), len(ts_)):
            v = vals[j]
            if v is None and skip_none:
                continue
            a = ts_[j - 1] if j else ts_[j] - 1400
            W = ts_[j] - ts_[j - 1] if j else period
            end = ts_[j] + (sample_us[j] or 0) / 1000.0 if j < len(sample_us) else ts_[j]
            S = min(self.rate_wait(a - 1400, end), W)
            raw = v is not None and lo <= v <= hi
            cor = v is not None and W > 0 and lo * (W - S) / W <= v <= hi * (W + S) / W
            rows.append((v, W, S, raw, cor))
        bad = [r for r in rows if not r[3]]
        return (bool(rows) and all(r[3] for r in rows), bool(rows) and all(r[4] for r in rows),
                "%d of %d outside %s..%s%s" % (len(bad), len(rows), lo, hi, (": " + "; ".join(
                    "%s over a %d ms gap, run-queue wait %.0f ms" % r[:3] for r in bad[:4])) if bad else ""))

    def rates(self, tl, spec, n=1, skip_none=False):
        """spec: {id: (lo, hi)} -> (raw_ok, corrected_ok, text) over every id"""
        ts_, m = tl.get("t") or [], tl.get("m", {})
        su = m.get("live.sample_us") or []
        res = {i: self.rate(ts_, su, m.get(i) or [], lo, hi, n, tl.get("period_ms") or 1000, skip_none)
               for i, (lo, hi) in spec.items()}
        return (all(r[0] for r in res.values()), all(r[1] for r in res.values()),
                "; ".join("%s %s" % (i, r[2]) for i, r in res.items() if not r[0]))

    def stop(self):
        self.m.stop()


def selftest():
    """W1056 (TASKS #677): Window's verdicts on a synthetic run-queue history with known answers (PASS / BROKEN / FAIL), then each
    mutant of the detector must change its case's verdict. rc 0 / 1"""
    def hist(waits):
        """waits: [(t_ms, label, cumulative wait ms)] -> one history Snap per t (every label's last value)"""
        cur, out = {}, []
        for t_, lb, w_ in sorted(waits):
            cur[(lb, 1, 1)] = (0, int(w_ * 1e6))
            out.append(HS.Snap(t_ / 1000.0, float(t_), dict(cur)))
        return out

    def win(waits, cls=Window):
        w = object.__new__(cls)
        w.m = HS.Meter()
        base = [(t_, lb, 0) for t_ in range(-3000, 13000, 20) for lb in ("daemon", "fake", HS.TRACER, "feeder")]
        acc = {}
        for t_, lb, w_ in sorted(waits):          # a step of w_ ms at t_: cumulative from then on
            acc.setdefault(lb, []).append((t_, w_))
        rows = [(t_, lb, sum(w_ for t1, w_ in acc.get(lb, []) if t1 <= t_)) for t_, lb, _ in base]
        w.m.hist = hist(rows)
        return w

    def v(r):
        return HS.verdict(r[0], r[1])
    even = [1000 * i for i in range(10)]
    late = even[:4] + [3000 + 2231] + [5231 + 1000 * i for i in range(5)]
    catch = even[:4] + [4600, 5000, 6000, 7000, 8000, 9000]
    tl = lambda vals, ts_: {"t": ts_, "period_ms": 1000, "m": {"x": vals, "live.sample_us": [1000] * len(ts_)}}
    cases = [
        ("quiet, 1 s apart", lambda c: c([]).cadence(even, 800, 1400), "PASS"),
        ("a 2231 ms gap, 1500 ms of the daemon's wait inside it", lambda c: c([(4000, "daemon", 1500)]).cadence(late, 800, 1400), "BROKEN"),
        ("a 2231 ms gap, no wait (a defect)", lambda c: c([]).cadence(late, 800, 1400), "FAIL"),
        ("a 2231 ms gap, 1500 ms of the TRACER's wait inside it", lambda c: c([(4000, HS.TRACER, 1500)]).cadence(late, 800, 1400), "BROKEN"),
        ("a 1600 ms gap then a 400 ms one (back on schedule), 800 ms of wait in the first",
         lambda c: c([(4000, "daemon", 800)]).cadence(catch, 800, 1400), "BROKEN"),
        ("a rate at 600 for 800..1200, the feeder waited 500 ms in its gap",
         lambda c: c([(8500, "feeder", 500)]).rates(tl([1000] * 9 + [600], even), {"x": (800, 1200)}), "BROKEN"),
        ("a rate at 600 for 800..1200, no wait (a defect)", lambda c: c([]).rates(tl([1000] * 9 + [600], even), {"x": (800, 1200)}), "FAIL"),
        ("a rate in its bound", lambda c: c([]).rates(tl([1000] * 10, even), {"x": (800, 1200)}), "PASS"),
    ]

    class NoGap(Window):
        def gap_wait(self, a, b): return 0.0

    class NoTracer(Window):
        CHAIN = ("daemon", "fake")

    class NoPrev(Window):
        def prev_wait(self, a, hi): return 0.0

    class NoRate(Window):
        def rate_wait(self, a, end): return 0.0
    mutants = [("the gap's wait not taken off", NoGap, 1), ("the tracer's wait not counted", NoTracer, 3),
               ("a short gap not explained by the previous sample's wait", NoPrev, 4), ("a rate's wait not taken off", NoRate, 5)]
    ok = True
    for name, fn, want in cases:
        got = v(fn(win))
        ok &= got == want
        print("  %s  %s -> %s" % ("PASS" if got == want else "FAIL", name, got))
    for name, cls, k in mutants:
        got = v(cases[k][1](lambda w_: win(w_, cls)))
        caught = got != cases[k][2]
        ok &= caught
        print("  %s  mutant %r: %s -> %s (want not %s)" % ("PASS" if caught else "FAIL", name, cases[k][0], got, cases[k][2]))
    print("live_sbx: selftest %s (%d known answers, %d mutants)" % ("PASSED" if ok else "FAILED", len(cases), len(mutants)))
    return 0 if ok else 1


def put(tree, rel, text):
    p = tree.p(rel)
    os.makedirs(os.path.dirname(p), exist_ok=True)
    with open(p + ".w", "w") as f:
        f.write(text)
    os.replace(p + ".w", p)                    # the daemon never reads a torn file


class Proc(threading.Thread):
    """the fake /proc: a counter feeder (per 0.25 s: ctxt +250, intr +100, cpu 25 of 100 jiffies busy -> 1000/s, 400/s,
    250 per mille)"""

    def __init__(self, tree):
        super().__init__(daemon=True)
        self.t, self.stop_flag = tree, False
        self.ctxt, self.intr, self.busy, self.idle = 5000, 2000, 1000, 9000
        self.timer, self.iqt5 = 1000, 7
        self.irqj, self.sirqj, self.gtcds_ticks = 0, 0, 100     # W638: irq 3 + softirq 2 of the 25 busy jiffies; one irq thread
        self.views, self.gtca = False, "absent"                 # W659: W653's lines in pe_live; gtc_alarm "file" | "empty" | absent
        self.frm = None                                         # W1282: (resets, last, last_age_ms, now) of B55's lines, or None
        self.sf_acks = 3                                        # W659: sig_fail's acknowledges (+1 per 0.25 s while views)
        self.lane_err = 2 ** 32 - 20                            # W1437 YL: host_lane rx_code_errors (wraps 32-bit within 2 s)
        put(tree, "proc/driver/onu/gpe_gem_port", GEM_PORT_VIEW)
        put(tree, "proc/driver/onu/status", ONU_STATUS)
        put(tree, "proc/1/stat", "1 (procd) S 0 1 1 0 -1 4194560 900 0 0 0 50 60 0 0 20 0 1 0 12 0 0\n")
        put(tree, "proc/302/stat", "302 (irq/84-tmu) S 2 0 0 0 -1 2129984 0 0 0 0 0 9 0 0 -51 0 1 0 15 0 0\n")
        put(tree, "proc/303/stat", "303 (irq/102-s-gtc_us) S 2 0 0 0 -1 2129984 0 0 0 0 0 77 0 0 -51 0 1 0 15 0 0\n")
        put(tree, "proc/loadavg", "0.52 0.40 0.33 1/55 123\n")
        put(tree, "proc/meminfo", MEMINFO)
        put(tree, "proc/sys/net/netfilter/nf_conntrack_count", "37\n")
        put(tree, "proc/sys/kernel/osrelease", "6.12.94\n")
        put(tree, "proc/cmdline", CMDLINE)
        put(tree, "proc/cpuinfo", CPUINFO)
        self.write()
        self.start()

    def write(self):
        u = self.busy - self.irqj - self.sirqj
        put(self.t, "proc/stat", "cpu  %d 0 0 %d 0 %d %d 0 0 0\ncpu0 %d 0 0 %d 0 %d %d 0 0 0\nintr %d 0 0 5\nctxt %d\nbtime 1\n"
            % (u, self.idle, self.irqj, self.sirqj, u, self.idle, self.irqj, self.sirqj, self.intr, self.ctxt))
        put(self.t, "proc/301/stat", "301 (irq/101-gtc_ds) S 2 0 0 0 -1 2129984 0 0 0 0 3 %d 0 0 -51 0 1 0 15 0 0\n"
            % self.gtcds_ticks)
        put(self.t, "proc/driver/onu/host_lane", HOST_LANE % (self.lane_err % 2 ** 32))
        put(self.t, "proc/interrupts", "           CPU0       \n  7:  %10d       MIPS   7  timer\n 83:          0       icu  83  fsqm\n"
            " 84:       1059       icu  84  tmu\n101:          4       icu 101  gtc_ds\n147:        500       icu 147  fsqm_err\n"
            % self.timer)
        put(self.t, "proc/driver/onu/pe_live", "samples=4096\nwindow_ticks=200000\ntctrl0=0x00000777\npe0_vm0=1024\n"
            "pe0_vm1=0\npe0_vm2=2048\npe1_vm0=409\n" + "".join("iqt4_%d=%d\n" % (q, self.iqt5 if q == 5 else 0) for q in range(9))
            + "fsqm_free=18426\n" + (PE_W653 if self.views else ""))
        if self.gtca == "file":
            put(self.t, "proc/driver/onu/gtc_alarm", gtc_alarm_text(
                {"sig_fail": 1, "loss_of_signal": 1, "loss_of_allocation": 0x80000001, "ploam_mis": 1},
                {"sig_fail": 1, "loss_of_gem_frame": 1, "loss_of_allocation": 1},
                {"sig_fail": self.sf_acks, "sig_degrade": 7, "loss_of_allocation": 2}, 1) + frm_text(self.frm))
        elif self.gtca == "empty":
            put(self.t, "proc/driver/onu/gtc_alarm", "")
        else:
            try:
                os.unlink(self.t.p("proc/driver/onu/gtc_alarm"))
            except FileNotFoundError:
                pass

    def run(self):
        while not self.stop_flag:
            time.sleep(0.25)
            self.ctxt += 250
            self.intr += 100
            self.busy += 25
            self.idle += 75
            self.irqj += 3                     # W638: cpu.irq_pm = (3 + 2) / 100 = 50 per mille
            self.sirqj += 2
            self.gtcds_ticks += 1              # W638: 4 USER_HZ ticks per second = 40 per mille
            self.timer += 25                   # 100 interrupts per second
            self.iqt5 += 500                   # 2000 packets per second through ingress queue 5
            self.lane_err += LANE_ERR_PS // 4  # W1437 YL: 12 code errors per second on the router lane
            if self.views:
                self.sf_acks += 1              # W659: sig_fail acknowledged 4 times per second
            self.write()


# ---- W900 (TASKS #657 C1): the readers' files the `live` method replaced (live_tail / live_fast / live_slow / live_slow_tail.json,
# live_index, live.want) are not written any more. The names stay as handles: doc() / sec() / key() / validate() of one of
# them answer from `ubus call omci_ngd live` with watch: false (a read, not a page: FAST is neither started nor extended) — the
# document that file held at that moment: TAIL = the newest 16 FAST samples, FAST / SLOW = the whole ring (every page), SLOWTAIL
# = the newest 16 SLOW samples, INDEX = the reply's numbers. touch() is a `live` call (the heartbeat). live_now.json and
# live_inv.json stay files.
RETIRED = (TAIL, FAST, SLOW, SLOWTAIL, INDEX, WANT)
NEWEST = 2 ** 32 - 1                            # a cursor past every sample: the newest only
_CL = {}
_LAST_TOUCH = {}


class LTree(E.Tree):
    """the sandbox tree with its ubusd running whenever the daemon does (the method is the rings' only reader); every start
    is a new generation of clients (a restarted daemon is a new object)"""
    gen = 0

    def start(self):
        if self.ub.proc is None:
            self.ub.start()
        self.gen += 1
        E.Tree.start(self)

    def stop_daemon(self):
        rc = E.Tree.stop_daemon(self)
        self.gen += 1
        return rc


# ubus_wire.Client connects by chdir()ing to the socket's directory (sun_path is 108 bytes): a PROCESS-wide change, so two threads
# making a client at once (the Toucher's and the main thread's) raced — one connected to a relative name in the other's cwd
# (FileNotFoundError, seen in mutate.py's control run, 2026-10-24). Every client of this harness is made under one lock.
_UB_LOCK = threading.Lock()


def new_client(sock):
    with _UB_LOCK:
        return E.U.uw.Client(sock, timeout=20)


def client(t):
    """this thread's client of the tree's ubusd once the object omci_ngd is there (None: it never came in 12 s)"""
    k = (id(t), t.gen, threading.get_ident())
    if k not in _CL:
        end, c = time.time() + 12.0, None
        while time.time() < end:
            try:
                c = c or new_client(t.p(E.U.SOCK))
                c.lookup("omci_ngd")
                break
            except Exception:                      # (no socket yet, or no object yet)
                time.sleep(0.2)
        else:
            return None
        _CL[k] = c
    return _CL[k]


def live_call(t, args):
    """one `live` call -> the reply (ok) or None"""
    c = client(t)
    if c is None:
        return None
    try:
        st, r = c.call("omci_ngd", "live", dict(args))
    except (OSError, ValueError):
        _CL.pop((id(t), t.gen, threading.get_ident()), None)
        return None
    return r if st == 0 and r and r.get("ok") is True else None


def last_n(sec_, n):
    """a section cut to its newest n samples (t and every column)"""
    out = dict(sec_)
    out["t"] = (sec_.get("t") or [])[-n:] if n else []
    out["m"] = {k: (v or [])[-n:] if n else [] for k, v in (sec_.get("m") or {}).items()}
    return out


def ring_pages(t, slow, args=None):
    """every page of one ring, oldest first (watch: false) -> (merged section, [document texts]) or (None, texts)"""
    since, texts, merged = 0, [], None
    tool = "live_slow" if slow else "live"
    for _ in range(64):
        a = {"since": NEWEST, "slow": True, "slow_since": since} if slow else {"since": since}
        a["watch"] = False
        a.update(args or {})
        r = live_call(t, a)
        if r is None or len(r.get("docs") or []) < (2 if slow else 1):
            return merged, texts
        txt = r["docs"][1 if slow else 0]
        texts.append(txt)
        d = json.loads(txt)[tool]
        if merged is None:
            merged = dict(d, t=list(d["t"]), m={k: list(v) for k, v in d["m"].items()})
        else:
            for k, v in d.items():
                if k not in ("t", "m"):
                    merged[k] = v
            merged["t"] += d["t"]
            for k, v in d["m"].items():
                merged["m"].setdefault(k, []).extend(v)
        since = d["seq"]
        if not r.get("slow_more" if slow else "more"):
            break
    return merged, texts


def vdoc(t, rel):
    """the document the retired file `rel` held, from the method -> (doc dict, its text) or (None, None)"""
    n = live_call(t, {"watch": False})
    if n is None:
        return None, None
    if rel == INDEX:
        return {"pid": n["pid"], "seq": n["seq"], "slow_seq": n["slow_seq"], "tier": n["tier"], "inv_seq": n["inv_seq"]}, None
    slow = rel in (SLOW, SLOWTAIL)
    tool = "live_slow" if slow else "live"
    if slow and not n.get("slow_seq"):              # no SLOW sample yet: the empty ring
        d = {"schema": "omci-ng/1", "tool": tool, "version": "sbx", "pid": n["pid"],
             tool: {"seq": 0, "ring": "slow", "tier": "slow", "period_ms": SLOW_MS, "inv_seq": n["inv_seq"], "t": [], "m": {}},
             "uptime_s": 0, "updated_s": 0}
        return d, None
    if rel in (TAIL, SLOWTAIL):
        a = {"since": NEWEST, "slow": True, "slow_since": max(0, n["slow_seq"] - 16)} if slow else \
            {"since": max(0, n["seq"] - 16)}
        a["watch"] = False
        r = live_call(t, a)
        if r is None or len(r.get("docs") or []) < (2 if slow else 1):
            return None, None
        txt = r["docs"][1 if slow else 0]
        d = json.loads(txt)
        d[tool] = last_n(d[tool], 16)
        return d, txt
    merged, texts = ring_pages(t, slow)
    if merged is None:
        return None, None
    last = json.loads(texts[-1])                    # the envelope of the newest page (its version, pid, times)
    d = {k: v for k, v in last.items()}
    d[tool] = merged
    d["uptime_s"], d["updated_s"] = d.pop("uptime_s"), d.pop("updated_s")   # (the envelope's last two keys)
    return d, json.dumps(d) + "\n"


def doc(tree, rel):
    if rel in RETIRED:
        return vdoc(tree, rel)[0]
    try:
        return json.loads(open(tree.p(rel)).read())
    except (OSError, ValueError):
        return None


def sec(tree, rel, tool="live"):
    d = doc(tree, rel)
    return (d or {}).get(tool) or {}


def key(tree, rel):
    if rel in RETIRED:
        s_ = sec(tree, rel, "live_slow" if rel in (SLOW, SLOWTAIL) else "live")
        return (s_.get("seq"), len(s_.get("t") or [])) if s_ else None
    try:
        s = os.stat(tree.p(rel))
        return (s.st_ino, s.st_mtime_ns)
    except FileNotFoundError:
        return None


def touch(tree):
    """the heartbeat: a `live` call (what rpcd's live_get makes since W900; the live.want file is retired)"""
    live_call(tree, {})
    _LAST_TOUCH[id(tree)] = time.time()


def validate(tree, rel, tool, strip_keys=()):
    txt = vdoc(tree, rel)[1] if rel in RETIRED else open(tree.p(rel), encoding="latin1").read()
    if txt is None:
        return ["no document: %s" % os.path.basename(rel)]
    if strip_keys:
        d = json.loads(txt)
        for k in strip_keys:
            d[tool]["m"].pop(k, None)
        txt = json.dumps(d) + "\n"
    return SC.validate_text(txt, tool, CANARIES)


def retired_present(t):
    return [os.path.basename(r) for r in RETIRED if os.path.exists(t.p(r)) or os.path.exists(t.p(r) + ".tmp")]


class Toucher(threading.Thread):
    def __init__(self, tree, period=1.0):
        super().__init__(daemon=True)
        self.t, self.period, self.stop_flag = tree, period, False
        self.start()

    def run(self):
        while not self.stop_flag:
            touch(self.t)
            time.sleep(self.period)


def be(fmt, *v):
    return struct.pack(">" + fmt, *v)


class LiveDev(threading.Thread):
    """./dev/<name>.live — the sampler's own handle. Every connection is served (a thread each): "IOCT" req len -> "RPLY" 0
    error <len bytes> (error 1 for an unknown request); "CLIQ" dev <cmd> -> "RPLY" rc <reply> (rc -5 for an unknown verb).
    Counters in the replies advance with the wall clock since the fake started (rates fixed below)."""

    def __init__(self, tree, name):
        super().__init__(daemon=True)
        self.name, self.t0, self.log, self.lock, self.stop_flag = name, time.time(), [], threading.Lock(), False
        self.cli_over = {}                      # verb -> reply text (a test's override)
        self.typed_over = {}                    # W1269: request -> reply bytes (a test's override)
        self.tids = []
        self.gpe = Gpe()                        # W650: the shaper / queue / T-CONT configuration the shaper sampler scans
        os.chdir(tree.d)
        self.srv = socket.socket(socket.AF_UNIX, socket.SOCK_SEQPACKET)
        self.srv.bind("dev/%s.live" % name)
        self.srv.listen(8)
        self.start()

    def typed(self, req):
        if req in self.typed_over:
            return self.typed_over[req]
        s = lambda b: b.ljust(80, b"\0")[:80]
        return {0x400c0604: be("III", 5, 4, 100), 0x40080802: be("II", 0, 0),
                0x41e00104: s(b"7.5.1.0") + s(b"9.90.6.1") + s(b"3.16") + s(b"1.0") + s(b"FALC ON") + s(b"MA5671A"),
                0x4020cf0c: be("II4HIIII", 1, 1024, 0, 0, 0, 0, 0, 0, 0, 0),
                0x4018cf0d: be("IHHIHHII", 1, 12 * 256 + 128, 30 * 256, 0, 8 * 256, 20 * 64, 0, 0),
                0x4002cb03: be("H", 318), 0x4002cb02: be("H", 330), 0x4004cb0a: be("HH", 0, 54067)}.get(req)

    def cli(self, cmd):
        el = time.time() - self.t0
        verb = cmd.split()[0]
        if verb in self.cli_over:
            return self.cli_over[verb]
        if verb == "lanpsg":
            return "errorcode=0 pport=0 mode=15 enable=1 link_status=5 phy_duplex=1 "
        if verb == "lantcg":                    # 10 Mbit/s up (1.25 MB/s), 20 Mbit/s down, 1000 / 2000 frames per second
            return ("errorcode=0 lport=0 rx_frames=%d rx_bytes=%d rx_undersized_frames=0 tx_frames=%d tx_bytes=%d tx_drop_events=0 "
                    % (1000 * el, 1250000 * el, 2000 * el, 2500000 * el))
        if verb == "gtctcg":                    # 2 corrected HEC errors per second, nothing else
            return ("errorcode=0 bip=0 hec_error_corr=%d hec_error_uncorr=0 bwmap_error_corr=0 bwmap_error_uncorr=0 fec_error_corr=0 "
                    "fec_words_corr=0 fec_words_uncorr=0 fec_words_total=0 fec_seconds=0 tx_gem_frames_total=0 tx_gem_bytes_total=%d "
                    "tx_gem_idle_frames_total=0 rx_gem_frames_total=0 rx_gem_bytes_total=0 rx_gem_frames_dropped=0 omci_drop=0 "
                    "drop=0 rx_oversized_frames=0 allocations_total=%d allocations_lost=%d "
                    % (2 * el, int(GRANT_BASE + GRANT_BPS * el) % 2 ** 32, int(ALLOC_PS * el), int(REFUSED_PS * el)))
        if verb == "gtcrg":
            return "errorcode=0 ranged_delay_enable=1 random_delay=0 preassigned_delay=0 ranged_delay=1234 "
        if verb == "gpeigsg":
            return "errorcode=0 gocc=3 gpdc=0 sfree0=0x0 sfree1=0x0 "
        if verb == "gpetgsg":
            return 'errorcode=0 fpcr=9216 gocc=4 gpdc="1 0 0 0" qfill="0x0 0x0 0x0 0x0 0x0 0x0 0x0 0x0" epf="0x0 0x0 0x0" '
        if verb == "scesg":
            return "errorcode=0 tstat0=0 terr=0 tctrl0=1911 tdebug0=0 bctrl0=0 bstat0=0 bdis0=0 "
        if verb == "gpe_sce_counter_get":
            a = cmd.split()
            return "errorcode=0 cnt_type=%s index=%s counter=0 " % (a[1], a[2])
        if verb == "gtcsg":
            return "errorcode=0 ds_fec_enable=1 us_fec_enable=0 onu_id=1 gtc_ds_delay=0 onu_response_time=34989 "
        if verb == "gpesg":
            return "errorcode=0 dbru_mode=0 ssb_size=18432 num_pe=4 misc_feature_mask=0 olt_type=0 "
        if verb == "opticvg":
            return 'errorcode=0 version="7.5.1.0" device_type="FALC ON" '
        if verb in Gpe.VERBS:                   # W650
            return self.gpe.reply(verb, int(cmd.split()[1]))
        if verb == "gpegtcg":                   # GEM index 0: 5 Mbit/s down only; 1: 2 down / 1 up; 2..7 never counted
            i = int(cmd.split()[1])
            rx, tx = {0: (625000, 0), 1: (250000, 125000)}.get(i, (0, 0))
            f = lambda b: (100 + int(b * el / 1000)) if b else 0
            return "errorcode=0 val=%d rx_frames=%d rx_bytes=%d tx_frames=%d tx_bytes=%d " % (
                i, f(rx), 64000 + int(rx * el) if rx else 0, f(tx), 64000 + int(tx * el) if tx else 0)
        return None

    def serve(self, c):
        self.tids.append(threading.get_native_id())     # W837: on the sampler's path (chain_meter)
        while not self.stop_flag:
            try:
                req = c.recv(512)
            except OSError:
                return
            if not req:
                return
            tag = req[:4]
            if tag == b"IOCT":
                rq, ln = struct.unpack(">II", req[4:12])
                with self.lock:
                    self.log.append("IOCT 0x%08x" % rq)
                b = self.typed(rq)
                out = be("4sii", b"RPLY", 0, 0) + b[:ln].ljust(ln, b"\0") if b is not None else be("4sii", b"RPLY", 0, -1)
            elif tag == b"CLIQ":
                cmd = req[8:].split(b"\0")[0].decode("latin1")
                with self.lock:
                    self.log.append(cmd)
                r = self.cli(cmd)
                out = be("4si", b"RPLY", 0) + r.encode() if r is not None else be("4si", b"RPLY", -5)
            else:
                out = be("4si", b"RPLY", -22)
            try:
                c.send(out)
            except OSError:
                return

    def run(self):
        while not self.stop_flag:
            try:
                c, _ = self.srv.accept()
            except OSError:
                return
            threading.Thread(target=self.serve, args=(c,), daemon=True).start()

    def cmds(self):
        with self.lock:
            return [x for x in self.log if not x.startswith("IOCT")]


RATE_MAX = 312500000                            # ONU_GPE_TBS_CIR_MAX = PIR_MAX (W119): the driver's maximum


class Gpe:
    """W650: a GPE configuration behind the fake CLI, in the driver's reply formats (qos_hw's field names; gpetbssg in W648 §1.4's
    order). Default: T-CONT 0 on egress port 0; queue 0 on port 0 (scheduler input 8), queue 5 on port 64 (input 40); shaper 0 at
    the maximum rate on input 8 (an upstream queue: listed), shaper 1 capped on input 40 (listed; its queue has no T-CONT),
    shaper 2 at the maximum on input 41 (no queue: not listed). Shaper 1 throttles (a PDU waits, bucket 0 cannot pass it)."""
    VERBS = ("gpe_tcont_get", "gpetbscg", "gpetbsg", "gpeeqcg", "gpeeqg", "gpetbssg")

    def __init__(self):
        self.tconts = {0: (1024, 0, 127)}                         # idx -> (alloc_id, reg_egress_port, pre_egress_port)
        self.queues = {0: (0, 8), 5: (64, 40)}                    # idx -> (egress_port, scheduler_input)
        self.shapers = {0: (RATE_MAX, RATE_MAX, 16000000, 16000000, 8), 1: (1250000, 2500000, 2000, 4000, 40),
                        2: (RATE_MAX, RATE_MAX, 16000000, 16000000, 41)}   # idx -> (cir, pir, cbs, pbs, sbin)
        # idx -> (pass0, pass1, src0, src1, tbc0, tbc1, col, qosl, ts_tacc)
        self.status = {0: (1, 1, 2500, 2500, 16000000, 8000000, 0, 0, 77), 1: (0, 1, 40, 20, 100, 3000, 1, 1514, 4321)}
        self.status_code = {}

    def listed(self):
        """the selection rule, written independently of the C: capped, or on the input of a queue whose port is a T-CONT's"""
        tc_ports = {p for a, r, q in self.tconts.values() for p in (r, q)}
        q_at = {}
        for q in sorted(self.queues):
            q_at.setdefault(self.queues[q][1], q)
        out = []
        for i in sorted(self.shapers):
            cir, pir, cbs, pbs, sbin = self.shapers[i]
            q = q_at.get(sbin)
            if cir < RATE_MAX or pir < RATE_MAX or (q is not None and self.queues[q][0] in tc_ports):
                out.append(i)
        return out[:32]

    def allowed(self):
        """every command the shaper sampler may send against this configuration (exact strings)"""
        a = {"gpetbscg %d" % i for i in range(256)} | {"gpetbsg %d" % i for i in self.shapers} | \
            {"gpetbssg %d" % i for i in self.listed()}
        if self.shapers:
            a |= {"gpe_tcont_get %d" % i for i in range(32)} | {"gpeeqcg %d" % q for q in range(256)} | \
                {"gpeeqg %d" % q for q in self.queues}
        return a

    def reply(self, verb, i):
        if verb == "gpe_tcont_get":
            al, r, q = self.tconts.get(i, (255, 127, 127))
            return "errorcode=0 tcont_idx=%d alloc_id=%d reg_egress_port=%d pre_egress_port=%d " % (i, al, r, q)
        if verb == "gpetbscg":
            cir, pir, cbs, pbs, _ = self.shapers.get(i, (0, 0, 0, 0, 0))
            return "errorcode=0 index=%d enable=%d mode=1 cir=%d pir=%d cbs=%d pbs=%d " % (i, i in self.shapers, cir, pir, cbs, pbs)
        if verb == "gpetbsg":
            return "errorcode=0 index=%d tbs_scheduler_block_input=%d " % (i, self.shapers.get(i, (0, 0, 0, 0, 0))[4])
        if verb == "gpeeqcg":
            return "errorcode=0 index=%d enable=%d sbin_enable=1 weight=0 " % (i, i in self.queues)
        if verb == "gpeeqg":
            ep, sb = self.queues.get(i, (0, 0))
            return "errorcode=0 index=%d egress_port_number=%d scheduler_input=%d " % (i, ep, sb)
        w = self.status.get(i, (0,) * 9)                          # gpetbssg
        return ("errorcode=%d index=%d pass0=%d pass1=%d src0=%d src1=%d tbc0=%d tbc1=%d col=%d qosl=%d ts_tacc=%d "
                % ((self.status_code.get(i, 0), i) + tuple(w)))


def new_tree(top, name, binary, pstate=(5, 4, 100)):
    t = LTree(top, name, binary)
    onu, opt = t.dev("onu0", pstate=pstate), t.dev("optic0")
    t.lonu, t.lopt = LiveDev(t, "onu0"), LiveDev(t, "optic0")
    pr = Proc(t)
    return t, onu, opt, pr


# ------------------------------------------------------------------------------------------------ scenarios
def last_of(m, i):
    return (m.get(i) or [None])[-1]


def gate_cmds(t, name):
    """every command the sampler sent is one DESIGN §15 allows (exact strings: no reset mask can hide in an argument) or one the
    shaper sampler may send against the fake's configuration (W650: a status read only for a listed shaper)"""
    got = set(t.lonu.cmds()) | set(t.lopt.cmds())
    bad = sorted(c for c in got if (c not in EXPECTED_CMDS and c not in t.lonu.gpe.allowed()) or c.split()[0] in NEVER)
    bad += sorted(c for c in set(t.lopt.cmds()) if c.split()[0] in Gpe.VERBS)     # the shaper verbs go to the ONU handle only
    check(name, got and not bad, "unexpected %s (all: %s)" % (bad, sorted(got)))


def scen_basic(top, binary, keep):
    t, onu, opt, pr = new_tree(top, "lv_basic", binary)
    t.start()
    ok = E.wait_for(lambda: all(os.path.exists(t.p(x)) for x in (INV, NOW)), 6.0) and client(t) is not None
    check("live.files_at_start", ok, os.listdir(t.p("var/run/omci-ng")))
    for rel, tool in ((TAIL, "live"), (FAST, "live"), (INV, "live_inv"), (NOW, "live")):
        errs = validate(t, rel, tool)
        check("live.golden_schema:" + os.path.basename(rel), not errs, "; ".join(errs[:4]))
    inv = sec(t, INV, "live_inv")
    check("live.inventory", inv.get("kernel") == "6.12.94" and inv.get("cpu_model") == "MIPS 34Kc V5.6" and
          inv.get("bogomips_x100") == 26542 and inv.get("mem_total_kb") == 61440 and inv.get("inv_seq") == 1 and
          "goi_config=*" in (inv.get("cmdline") or "") and "maxvpes=1" in (inv.get("cmdline") or "") and
          (inv.get("cmdline_credentials") or {}).get("secret") is True and
          "goi_config=GOICANARY77" in (inv.get("cmdline_credentials") or {}).get("text", "") and
          "nPassword=PWCANARY42" in (inv.get("cmdline_credentials") or {}).get("text", ""), inv)
    check("live.inventory_1b", inv.get("onu_version") == "7.5.1.0" and inv.get("pe_fw_version") == "9.90.6.1" and
          inv.get("cop_versions") == "3.16" and inv.get("optic_version") == "7.5.1.0" and inv.get("onu_id") == 1 and
          inv.get("pe_count") == 4 and inv.get("pe_vms") == 3 and inv.get("pool_segments") == 18432, inv)
    # #559: GTC FEC-enable + ONU response time flow from the SAME gtcsg reply (no extra COR(o) call)
    check("live.inventory_gtc_fec", inv.get("ds_fec") is True and inv.get("us_fec") is False and
          inv.get("response_time") == 34989, inv)
    check("live.inventory_gem_in_use", inv.get("gem_in_use") == [0, 1], inv.get("gem_in_use"))
    # TASKS #521: the credential-named cmdline values are KEPT in live_inv.json's cmdline_credentials (class secret) —
    # and nowhere else: no other file, and not in live_inv.json once its secret fields are removed
    leaks = t.files_with([c.encode() for c in CANARIES])
    inv_doc = json.loads(open(t.p(INV), "rb").read())
    clean = json.dumps(SC.remove_secrets(inv_doc, "live_inv"))
    check("live.no_credential_outside_cmdline_credentials",
          not [h for h in leaks if not h.startswith("proc/") and not h.startswith(INV + ":")] and
          not any(c in clean for c in CANARIES) and any(h.startswith(INV + ":") for h in leaks), leaks)
    tl = sec(t, TAIL)
    check("live.idle_tail_slow", tl.get("tier") == "slow" and tl.get("seq") == 0 and tl.get("t") == [], tl)
    time.sleep(2.5)
    check("live.no_fast_without_heartbeat", sec(t, TAIL).get("seq") == 0 and "FAST sampling on" not in t.logtext(),
          sec(t, TAIL))
    # FAST on: within one wake-up (the daemon wakes at least every 2 s)
    t0 = time.time()
    n_lantcg0 = t.lonu.cmds().count("lantcg 0")
    n_gtctcg0 = t.lonu.cmds().count("gpeigsg")      # W638: gtctcg is FAST now (pon.us_grant_kbps); gpeigsg stays MID-only
    n_gem0, n_gem2 = t.lonu.cmds().count("gpegtcg 0"), t.lonu.cmds().count("gpegtcg 2")
    nf0 = sec(t, TAIL).get("seq", 0)
    win = Window(t, (onu, opt), pr)                 # W1056 (TASKS #677): the window's run-queue history
    m0 = HS.mono_ms()
    touch(t)
    started = E.wait_for(lambda: sec(t, TAIL).get("tier") == "fast" and sec(t, TAIL).get("seq", 0) >= 1, 4.0, 0.02)
    lat = time.time() - t0
    w_start = win.wait(m0, HS.mono_ms(), Window.CHAIN)
    print("info live: FAST started %.2f s after the heartbeat" % lat)
    # (not started within the 4 s wait: a FAIL only if the daemon had more than 2.6 s of it un-starved — slow_while_idle's rule)
    check_timed("live.fast_starts", bool(started) and lat <= 2.6, lat - w_start / 1000.0 <= 2.6,
                "%.2f s%s" % (lat, "" if started else " (FAST never started)"), "run-queue wait %.0f ms in it" % w_start)
    tc = Toucher(t, 1.0)
    time.sleep(10.5)
    tl = sec(t, TAIL)
    ts = tl.get("t") or []
    gaps = [b - a for a, b in zip(ts, ts[1:])]
    cr, cc, ctxt = win.cadence(ts, 800, 1400)
    shape = len(ts) >= 9 and tl.get("period_ms") == 1000
    check_timed("live.fast_one_per_second", shape and cr, shape and cc, gaps, ctxt)
    m = tl.get("m", {})
    last = lambda i: last_of(m, i)
    check("live.values_from_sources", last("pon.state") == 5 and last("pon.prev_state") == 4 and last("mem.avail_kb") == 30000
          and last("mem.free_kb") == 10240 and last("mem.cached_kb") == 9000 and last("mem.shmem_kb") == 512 and
          last("net.conntrack") == 37 and last("cpu.load1_x100") == 52 and isinstance(last("live.sample_us"), int),
          {k: last(k) for k in IDS})
    want = {"pon.los": 0, "pon.lol": 0, "optic.rx_nw": 7813, "optic.tx_nw": 390000, "optic.tx_on": 1, "optic.bias_ua": 12500,
            "optic.mod_ua": 30000, "optic.laser_c100": 4485, "soc.die_c100": 5685, "optic.vcc_mv": 3300, "uni.link": 5,
            "uni.duplex": 1, "gtc.eqd": 1234, "psm.state": 0, "pe.busy_pm": 300, "pe.0.busy_pm": 500, "pe.1.busy_pm": 100,
            "pe.2.busy_pm": None, "pe.4.busy_pm": None, "pe.5.busy_pm": None, "pe.pool_free": 18426, "pe.view_us": 1000, "iqm.occ": 3, "tmu.occ": 4, "tmu.free_pdu": 9216,
            "pe.health": 0, "irq.fsqm_hz": 0,
            # W638: lanpsg link_status 5 = 2.5G; the ISR maxima of /proc/driver/onu/status; no thread = null
            "uni.speed_mbps": 2500, "irq.gtc_ds.max_us": 205, "irq.gtc_us.max_us": 2, "irq.tmu.max_us": 10000,
            "irq.link.max_us": 0, "irq.config.max_us": 5, "irq.gtc_us.cpu_pm": None, "irq.link.cpu_pm": None,
            "irq.config.cpu_pm": None, "irq.tmu.cpu_pm": 0,
            # W1437 YL: the GEM port view counted (2 data ports, 1 decrypted); the router lane's sums
            "pon.ds_ports": 2, "pon.ds_ports_enc": 1, "lane.loss_absorbed": 7, "lane.loss_down": 2}
    want.update({"gem.%d.%s_kbps" % (i, d): None for i in range(2, 8) for d in ("rx", "tx")})   # not in use: null (§17.2)
    want.update({i: None for i in W659_IDS})       # W659: the default fake is an older driver (no W653 line, no gtc_alarm): null
    got = {k: last(k) for k in want}
    check("live.values_1b", got == want, {k: (got[k], want[k]) for k in want if got[k] != want[k]})
    near = lambda v, x, tol: v is not None and abs(v - x) <= tol * x
    rates = {k: last(k) for k in ("uni.rx_kbps", "uni.tx_kbps", "uni.rx_pps", "uni.tx_pps", "irq.timer_hz", "iqm.q5_pps",
                                  "gtc.hec_corr_ps", "tmu.drop_ps", "sce.exc_lost_ps", "sce.discard_ps")}
    # W1056: each time-based rate checked raw and with the window's wait off (Window.rate); the zero rates stay exact
    span = lambda x, tol: (x * (1 - tol), x * (1 + tol))
    zero = rates["tmu.drop_ps"] == 0 and rates["sce.exc_lost_ps"] == 0 and rates["sce.discard_ps"] == 0
    rr, rc, rtxt = win.rates(tl, {"uni.rx_kbps": span(10000, 0.25), "uni.tx_kbps": span(20000, 0.25), "uni.rx_pps": span(1000, 0.25),
                                  "uni.tx_pps": span(2000, 0.25), "irq.timer_hz": span(100, 0.3), "iqm.q5_pps": span(2000, 0.3)})
    # (gtc.hec_corr_ps is a MID row: read every 5th sample, so its delta spans 5 gaps — exact on its own value, below)
    hec = near(rates["gtc.hec_corr_ps"], 2000, 0.25)
    check_timed("live.rates_1b", zero and hec and rr, zero and hec and rc, rates, rtxt)
    w638 = {k: last(k) for k in ("cpu.irq_pm", "pon.us_grant_kbps", "pon.us_alloc_ps", "irq.gtc_ds.cpu_pm")}
    grants = [x for x in (m.get("pon.us_grant_kbps") or []) if x is not None]
    # W1056: cpu.irq_pm is a ratio of two deltas of one file (no time base): exact; the others are rates over the gap
    wr, wc, wtxt = win.rates(tl, {"pon.us_alloc_ps": span(16000000, 0.25), "irq.gtc_ds.cpu_pm": span(40, 0.5),
                                  "pon.us_refused_ps": span(REFUSED_PS * 1000, 0.25),     # W1437 YL: the same gtctcg reply
                                  "lane.rx_err_ps": span(LANE_ERR_PS * 1000, 0.3)})      # W1437 YL: across the 32-bit wrap
    gr, gc, gtxt = win.rates(tl, {"pon.us_grant_kbps": span(6500, 0.25)}, n=16, skip_none=True)   # every non-null grant
    wshape = near(w638["cpu.irq_pm"], 50, 0.3) and len(grants) >= 8 and w638["pon.us_grant_kbps"] is not None
    check_timed("live.w638_rates", wshape and wr and gr, wshape and wc and gc, (w638, (m.get("pon.us_grant_kbps") or [])[-12:]),
                "; ".join(x for x in (wtxt, gtxt) if x))
    # the fake's 32-bit TXTCNT wraps 3 s after start (GRANT_BASE): a wrap is a delta, never "went back"
    check("live.w638_grant_wrap_not_a_reset", "pon.us_grant_kbps went back" not in t.logtext() and
          int(GRANT_BASE + GRANT_BPS * (time.time() - t.lonu.t0)) >= 2 ** 32,
          [l for l in t.logtext().splitlines() if "went back" in l][-3:])
    gem = {k: last(k) for k in ("gem.0.rx_kbps", "gem.0.tx_kbps", "gem.1.rx_kbps", "gem.1.tx_kbps")}
    er, ec, etxt = win.rates(tl, {"gem.0.rx_kbps": span(5000, 0.25), "gem.1.rx_kbps": span(2000, 0.25),
                                  "gem.1.tx_kbps": span(1000, 0.25)})
    check_timed("live.gem_rates", gem["gem.0.tx_kbps"] == 0 and er, gem["gem.0.tx_kbps"] == 0 and ec, gem, etxt)
    # a GEM index not in use is never read by a FAST sample (only the inventory's probe asks it); one in use, every sample
    n_g0 = t.lonu.cmds().count("gpegtcg 0") - n_gem0
    n_g2 = t.lonu.cmds().count("gpegtcg 2") - n_gem2
    nf_ = sec(t, TAIL).get("seq", 0) - nf0
    check("live.gem_read_only_in_use", nf_ >= 9 and abs(n_g0 - n_g2 - nf_) <= 1 and n_g2 <= 3,
          "gpegtcg 0: %d, gpegtcg 2: %d, FAST samples %d" % (n_g0, n_g2, nf_))
    # cadence (2026-09-30, measured on the unit: lantcg 196 µs ⇒ FAST): lantcg every FAST sample, gpeigsg (MID) every 5th;
    # gtctcg is read every FAST sample since W638 (pon.us_grant_kbps) while its MID rows still change every 5th sample only
    n_uni = t.lonu.cmds().count("lantcg 0") - n_lantcg0
    n_mid = t.lonu.cmds().count("gpeigsg") - n_gtctcg0
    nf = sec(t, TAIL).get("seq", 0)
    check("live.uni_every_fast", nf >= 10 and abs(n_uni - nf) <= 1, "lantcg %d for %d FAST samples" % (n_uni, nf))
    check("live.mid_every_5", nf >= 10 and abs(n_mid - (nf + 4) // 5) <= 1 and len(set(m.get("gtc.hec_corr_ps", [])[-3:])) <= 2,
          "gpeigsg %d for %d FAST samples; %s" % (n_mid, nf, m.get("gtc.hec_corr_ps", [])[-6:]))
    gate_cmds(t, "live.only_allowed_commands")
    ctx = [x for x in (m.get("cpu.ctxt_hz") or [])[-4:] if x is not None]
    util = [x for x in (m.get("cpu.util_pm") or [])[-4:] if x is not None]
    irq = [x for x in (m.get("cpu.irq_hz") or [])[-4:] if x is not None]
    # W1056: ctxt / intr are the feeder's counters over the gap (Window.rate); util is a ratio of two deltas of one file: exact
    fr, fc, ftxt = win.rates(tl, {"cpu.ctxt_hz": (500, 1600), "cpu.irq_hz": (200, 650)}, n=4, skip_none=True)
    ushape = bool(ctx) and bool(irq) and bool(util) and all(200 <= x <= 300 for x in util)
    check_timed("live.rates_from_counters", ushape and fr, ushape and fc, (ctx, util, irq), ftxt)
    check("live.tail_at_most_16", len(ts) <= 16 and len(ts) == len(m.get("cpu.util_pm") or []))
    nw = sec(t, NOW)
    check("live.now_is_the_newest", nw.get("tier") == "fast" and len(nw.get("t", [])) == 1 and
          nw.get("seq", 0) >= tl.get("seq", 0) and nw["t"][-1] >= ts[-1], (nw.get("seq"), tl.get("seq")))
    ix = doc(t, INDEX) or {}                       # (the `live` reply's numbers: what live_index said)
    check("live.index", ix.get("pid") == t.proc.pid and ix.get("seq", 0) >= sec(t, TAIL)["seq"] and ix.get("tier") == "fast"
          and ix.get("slow_seq") == sec(t, SLOW, "live_slow").get("seq", 0), ix)
    errs = validate(t, TAIL, "live")
    check("live.golden_schema:fast_tail", not errs, "; ".join(errs[:4]))
    # SLOW during FAST = the aggregate of the FAST samples of its interval
    s0 = sec(t, SLOW, "live_slow").get("seq", 0)
    E.wait_for(lambda: sec(t, SLOW, "live_slow").get("seq", 0) >= s0 + 1, SLOW_MS / 1000 + 3)
    for rel in (SLOW, SLOWTAIL):
        errs = validate(t, rel, "live_slow")
        check("live.golden_schema:" + os.path.basename(rel), not errs, "; ".join(errs[:4]))
    if keep:                                       # the method's documents (the tail, the whole SLOW ring) + live_inv.json
        for tool, rel in (("live", TAIL), ("live_slow", SLOW), ("live_inv", INV)):
            d = os.path.join(keep, tool)
            os.makedirs(d, exist_ok=True)
            txt = vdoc(t, rel)[1] if rel in RETIRED else open(t.p(rel), encoding="latin1").read()
            open(os.path.join(d, tool + ".json"), "w", encoding="latin1").write(txt or "")
            open(os.path.join(d, tool + ".canaries"), "w").write("\n".join(CANARIES) + "\n")
    sl = sec(t, SLOW, "live_slow")
    sm = sl.get("m", {})
    check("live.slow_during_fast", sl.get("seq", 0) >= s0 + 1 and last_of(sm, "mem.avail_kb") == 30000 and
          last_of(sm, "pon.state") == 5 and 500 <= (last_of(sm, "cpu.ctxt_hz") or 0) <= 1600 and
          near(last_of(sm, "uni.rx_kbps"), 10000, 0.25) and "uni.duplex" not in sm and "irq.timer_hz" not in sm, sl)
    # §17.2 (kept 24 h, orchestrator 2026-09-30): a SLOW sample of a GEM rate = the minute's average; null for an index not in use
    gs = {k: last_of(sm, k) for k in ("gem.0.rx_kbps", "gem.0.tx_kbps", "gem.1.tx_kbps", "gem.2.rx_kbps", "gem.7.tx_kbps")}
    check("live.gem_slow_aggregate", near(gs["gem.0.rx_kbps"], 5000, 0.25) and gs["gem.0.tx_kbps"] == 0 and
          near(gs["gem.1.tx_kbps"], 1000, 0.25) and "gem.2.rx_kbps" in sm and gs["gem.2.rx_kbps"] is None and
          gs["gem.7.tx_kbps"] is None, gs)
    # stop the heartbeat: FAST ends 10 s after the last touch, SLOW keeps running
    tc.stop_flag = True
    tc.join()
    t_last = _LAST_TOUCH[id(t)]
    stopped = E.wait_for(lambda: sec(t, TAIL).get("tier") == "slow", 14.0, 0.05)
    after = time.time() - t_last
    # W1056: a LATE stop is explained only by the chain's run-queue wait since the last touch; an EARLY one never is
    w_stop = HS.total(win.m.wait_between(t_last, time.time(), clock="wall"), Window.CHAIN)
    win.stop()
    print("info live: FAST stopped %.2f s after the last heartbeat" % after)
    one_off = t.logtext().count("FAST sampling off") == 1
    check_timed("live.fast_stops", bool(stopped) and 9.5 <= after <= 12.8 and one_off,
                9.5 <= after and after - w_stop / 1000.0 <= 12.8 and (one_off or not stopped),
                "%.2f s; log %d" % (after, t.logtext().count("FAST sampling off")), "run-queue wait %.0f ms since the last touch" % w_stop)
    seq_stop = sec(t, TAIL).get("seq")
    check("live.tail_last_16", seq_stop > 16 and len(sec(t, TAIL).get("t", [])) == 16 and
          sec(t, TAIL)["t"] == sec(t, FAST)["t"][-16:], (seq_stop, len(sec(t, TAIL).get("t", []))))
    check("live.fast_ring_holds_session", sec(t, FAST).get("seq") == seq_stop and len(sec(t, FAST).get("t", [])) == seq_stop,
          (sec(t, FAST).get("seq"), seq_stop))
    s1 = sec(t, SLOW, "live_slow").get("seq", 0)
    st1 = sec(t, SLOWTAIL, "live_slow").get("seq", 0)
    # the bound only ends the wait — the property is that a SLOW sample arrives at all while FAST is off. One period + 3 s
    # failed once in a bless (r629, 2026-10-08): the suite runs in parallel and this daemon is emulated (qemu), so a 6 s tick
    # can land late; 3 periods + 3 s failed again in r636's bless (2026-10-09) and passed alone twice. A healthy daemon ends the
    # wait at its next tick, so the bound costs nothing then: 8 periods.
    # W837: what is watched is the RING's own seq (live_slow.bin's header), not the file's (inode, mtime): the daemon writes the
    # ring through a shared mapping, and on tmpfs (/dev/shm — and the unit's /var/run) a store through a mapping does not move
    # mtime, so the old key read "no sample" while the ring advanced (W830: failed only in a /dev/shm copy; reproduced 2026-10-21).
    # And a wait that ends with no sample is a FAIL only if the daemon RAN for a period + 3 s of it (its run-queue wait taken off,
    # host_starve.py); a daemon starved through most of 51 s measured nothing (BROKEN PROBE, host starved).
    sbin = bin_read(t)[3]
    mw = chain_meter(t, (onu, opt))
    a_, tw0 = mw.snap(), time.time()
    E.wait_for(lambda: bin_read(t)[3] > sbin, 8 * SLOW_MS / 1000 + 3)
    waited, w_idle = time.time() - tw0, mw.waits(a_, mw.snap())
    time.sleep(1.2)
    got_ = bin_read(t)[3] > sbin
    still = sec(t, TAIL).get("seq") == seq_stop
    check_timed("live.slow_while_idle", got_ and still, still and (got_ or 1000 * waited - HS.total(w_idle) < SLOW_MS + 3000),
                (sbin, bin_read(t)[3]), "waited %.1f s for a SLOW sample, run-queue wait %s ms" % (
                    waited, {k: round(v) for k, v in w_idle.items()}))
    # W900: nothing writes a retired file — not at FAST start, not at a SLOW tick, not when FAST stops
    check("live.retired_files_absent", not retired_present(t), retired_present(t))
    # live r640 (2026-10-10): the assistant reads the newest 16 SLOW samples as its upstream evidence with NO page open (engine,
    # logger) — they advance at every SLOW tick whether a page watches or not (the method since W900, live_slow_tail.json before)
    st2 = sec(t, SLOWTAIL, "live_slow").get("seq", 0)
    check("live.slow_tail_while_idle", st2 > st1 and len(sec(t, SLOWTAIL, "live_slow").get("t", [])) <= 16, (st1, st2))
    # the next page sees the idle minutes: the SLOW ring with the direct SLOW samples
    touch(t)
    E.wait_for(lambda: sec(t, SLOW, "live_slow").get("seq", 0) > s1, 4.0)
    # W1056: the ring and the tail are two calls — a SLOW tick between them is not a mismatch; a pair is compared only when
    # the ring's seq did not move across the tail's read (at most 5 tries; the property itself is unchanged)
    for _ in range(5):
        sd = sec(t, SLOW, "live_slow")
        st_ = sec(t, SLOWTAIL, "live_slow")
        if sec(t, SLOW, "live_slow").get("seq") == sd.get("seq"):
            break
    check("live.slow_tail_matches_ring", st_.get("seq") == sd.get("seq") and st_.get("t") == sd.get("t", [])[-16:],
          (st_.get("seq"), sd.get("seq")))
    check("live.slow_direct_rates", sd.get("seq", 0) > s1 and 500 <= (sd["m"]["cpu.ctxt_hz"][-1] or 0) <= 1600 and
          sd["period_ms"] == SLOW_MS and sd["tier"] == "slow" and sd["ring"] == "slow", sd.get("m", {}).get("cpu.ctxt_hz", [])[-3:])
    check("live.gem_slow_direct", near(sd["m"].get("gem.1.rx_kbps", [None])[-1], 2000, 0.25) and
          sd["m"].get("gem.3.rx_kbps", [0])[-1] is None, {k: sd["m"].get(k, [])[-2:] for k in ("gem.1.rx_kbps", "gem.3.rx_kbps")})
    # live_inv.json: not rewritten while nothing changed (SLOW ticks re-read it; SIGUSR1 too), rewritten on a change
    k0 = key(t, INV)
    t.proc.send_signal(signal.SIGUSR1)
    time.sleep(1.0)
    E.wait_for(lambda: False, SLOW_MS / 1000 + 0.5)
    check("live.inv_not_rewritten", key(t, INV) == k0 and sec(t, INV, "live_inv").get("inv_seq") == 1, (k0, key(t, INV)))
    put(t, "proc/cpuinfo", CPUINFO.replace("265.42", "266.24"))
    t.proc.send_signal(signal.SIGUSR1)
    ok = E.wait_for(lambda: sec(t, INV, "live_inv").get("bogomips_x100") == 26624, 3.0)
    check("live.inv_rewritten_on_change", ok and sec(t, INV, "live_inv").get("inv_seq") == 2 and
          sec(t, TAIL).get("inv_seq") == 2, sec(t, INV, "live_inv"))
    check("live.no_process_started", len(E.children(t.proc.pid)) == 1 and not os.path.exists(t.p("injector.log")),
          E.children(t.proc.pid))
    check("live.no_fifo_trouble", onu.lines == 0 and onu.susp == 0 and opt.susp == 0, (onu.lines, onu.susp, opt.susp))
    gate_cmds(t, "live.only_allowed_commands_end")
    check("live.retired_files_absent_end", not retired_present(t), retired_present(t))
    pr.stop_flag = True
    t.stop()


BIN2_HDR = 64


def bin_slot(b, k):
    """r626 (W713 P7): live_slow.bin version 2 (ngd_live.h struct ngd_live_bin2, native = big-endian here): the slot of the
    k-th oldest sample, and the byte offset of its time (u64) in the file"""
    cap, n, head = struct.unpack(">I", b[16:20])[0], struct.unpack(">I", b[24:28])[0], struct.unpack(">I", b[28:32])[0]
    s = (head + cap - n + k) % cap
    return s, BIN2_HDR + 8 * s


def bin_read(t):
    b = open(t.p(BIN), "rb").read()
    ver, ncol, cap = struct.unpack(">III", b[4:8] + b[8:12] + b[16:20])
    n, seq = struct.unpack(">I", b[24:28])[0], struct.unpack(">I", b[32:36])[0]
    if ver != 2 or len(b) != BIN2_HDR + cap * (8 + 4 * ncol):
        return b, ncol, 0, 0, []
    ts = [struct.unpack(">Q", b[bin_slot(b, k)[1]:bin_slot(b, k)[1] + 8])[0] for k in range(n)]
    return b, ncol, n, seq, ts


def scen_restart(top, binary, keep):
    t, onu, opt, pr = new_tree(top, "lv_restart", binary)
    t.start()
    ok = E.wait_for(lambda: os.path.exists(t.p(BIN)) and bin_read(t)[2] >= 2, 2 * SLOW_MS / 1000 + 4)
    check("live.slow_collects", ok, os.listdir(t.p("var/run/omci-ng")))
    # W1184: the GTC error totals since boot — the fake gtctcg counts 2 corrected HEC errors a second from the fake device's
    # start: the total is the register (the first read is the since-boot count), the other counters 0, the state file written
    g0 = sec(t, SLOW, "live_slow").get("gtc_totals") or {}
    st0 = open(t.p("var/run/omci-ng/live_gtc.state")).read() if os.path.exists(t.p("var/run/omci-ng/live_gtc.state")) else ""
    check("live.gtot_counts", g0.get("hec_corrected", 0) >= 2 and g0.get("bip") == 0 and g0.get("fec_uncorrectable_codewords") == 0
          and g0.get("reads", 0) >= 2 and g0.get("restored") is False and st0.startswith("gtc_totals 1 "), (g0, st0))
    t.stop_daemon()                              # the fake devices accept the next daemon's handles
    _, ncol, n, seq, times = bin_read(t)
    st1 = open(t.p("var/run/omci-ng/live_gtc.state")).read() if os.path.exists(t.p("var/run/omci-ng/live_gtc.state")) else ""
    hec1 = int(st1.split()[-5]) if st1.count(" ") >= 17 else -1      # the last hec_corrected total the stopped daemon counted
    t.start()
    ok = E.wait_for(lambda: "SLOW history restored (%d samples, seq %d)" % (n, seq) in t.logtext(), 5.0)
    mine = lambda: (doc(t, INDEX) or {}).get("pid") == t.proc.pid
    ok2 = E.wait_for(lambda: mine() and sec(t, SLOW, "live_slow").get("seq", -1) >= seq, 5.0)
    after = sec(t, SLOW, "live_slow")
    check("live.slow_restored", ok and ok2 and after.get("t", [])[:n] == times and after.get("seq", 0) >= seq,
          (seq, after.get("seq"), times, after.get("t")))
    g1 = after.get("gtc_totals") or {}
    check("live.gtot_carried_over", "GTC error totals carried over" in t.logtext() and g1.get("restored") is True and
          hec1 >= 2 and g1.get("hec_corrected", -1) >= hec1 and g1.get("since_ms") == g0.get("since_ms"),
          (hec1, g0, g1, t.logtext()[-300:]))
    check("live.fast_empty_after_restart", sec(t, TAIL).get("seq", 99) <= 2, sec(t, TAIL).get("seq"))
    # another boot's file (its samples later than this uptime) is not restored
    t.stop_daemon()
    b, ncol, n, seq, times = bin_read(t)
    check("live.bin_has_samples", n >= 2, n)
    b = bytearray(b)
    last = bin_slot(b, n - 1)[1]
    b[last:last + 4] = struct.pack(">I", 0x7fffffff)      # t_hi of the newest sample: far past any uptime
    open(t.p(BIN), "wb").write(bytes(b))
    t.start()
    E.wait_for(lambda: "not restored" in t.logtext(), 5.0)
    touch(t)
    E.wait_for(lambda: mine(), 5.0)
    check("live.slow_other_boot_refused", sec(t, SLOW, "live_slow").get("seq") == 0 and "not restored" in t.logtext(),
          (sec(t, SLOW, "live_slow").get("seq"), t.logtext()[-400:]))
    # W908 (D2 #658): a pre-r626 VERSION-1 file of this boot (the format a daemon before r626 rewrote every minute) is NOT
    # read any more (until W908 it was converted): not restored, a new empty version-2 ring in its place
    t.stop_daemon()
    b, ncol, n, seq, times = bin_read(t)
    now = int(time.clock_gettime(time.CLOCK_MONOTONIC) * 1000) - 1000
    v1 = b[:4] + struct.pack(">I", 1) + b[8:20] + struct.pack(">III", 5, 77, 0)
    for k in range(5):
        tt = now - (4 - k) * SLOW_MS
        v1 += struct.pack(">II", tt >> 32, tt & 0xffffffff) + struct.pack(">%di" % ncol, *[100 * k + j for j in range(ncol)])
    open(t.p(BIN), "wb").write(v1)
    t.start()
    ok = E.wait_for(lambda: "live_slow.bin not restored" in t.logtext(), 5.0)
    E.wait_for(lambda: mine(), 5.0)
    b2 = bin_read(t)
    check("live.slow_v1_not_read", ok and "SLOW history restored (5 samples, seq 77)" not in t.logtext() and
          struct.unpack(">I", b2[0][4:8])[0] == 2 and b2[3] < 77, (b2[2], b2[3], t.logtext()[-300:]))
    pr.stop_flag = True                     # (a version-2 ring's restart memory: live.slow_restored above)
    t.stop()


def scen_peak(top, binary, keep):
    """W629: the per-GEM since-boot peaks — read at 1 s with no page open (the in-use GEM indices only), published in every
    live document as the columnar `peak`, persisted across a daemon restart"""
    t, onu, opt, pr = new_tree(top, "lv_peak", binary)
    t.start()
    E.wait_for(lambda: os.path.exists(t.p(NOW)), 6.0)
    c0 = {i: t.lonu.cmds().count("gpegtcg %d" % i) for i in (1, 2)}
    t0 = time.time()
    time.sleep(4.2)
    el = time.time() - t0
    n1 = t.lonu.cmds().count("gpegtcg 1") - c0[1]
    n2 = t.lonu.cmds().count("gpegtcg 2") - c0[2]
    check("live.peak_reads_without_page", sec(t, TAIL).get("tier") == "slow" and el - 2 <= n1 <= el + 3 and n2 <= 2,
          "gpegtcg 1: %d, gpegtcg 2 (not in use): %d in %.1f s" % (n1, n2, el))
    check("live.peak_persisted", os.path.exists(t.p(PEAK)) and os.path.getsize(t.p(PEAK)) == 16 + 33 * 16,
          os.listdir(t.p("var/run/omci-ng")))
    touch(t)
    E.wait_for(lambda: sec(t, NOW).get("tier") == "fast", 4.0, 0.02)
    pk = sec(t, NOW).get("peak") or {}
    got = dict(zip(pk.get("id", []), zip(pk.get("v", []), pk.get("t_ms", []), pk.get("win_ms", []))))
    near = lambda v, x: v is not None and abs(v - x) <= 0.25 * x
    check("live.peak_published", set(got) == {"gem.0.rx_kbps", "gem.0.tx_kbps", "gem.1.rx_kbps", "gem.1.tx_kbps",
                                              "pon.us_grant_kbps"} and near(got["pon.us_grant_kbps"][0], 6500) and
          near(got["gem.0.rx_kbps"][0], 5000) and got["gem.0.tx_kbps"][0] == 0 and near(got["gem.1.rx_kbps"][0], 2000) and
          near(got["gem.1.tx_kbps"][0], 1000) and all(500 <= w <= 2500 for _, _, w in got.values()), got)
    errs = validate(t, NOW, "live")
    check("live.peak_schema", not errs, "; ".join(errs[:4]))
    stamp = got.get("gem.1.tx_kbps", (None, None))[1]
    t.stop_daemon()
    t.start()
    ok = E.wait_for(lambda: "peaks restored" in t.logtext() and (doc(t, NOW) or {}).get("pid") == t.proc.pid, 5.0)
    pk2 = sec(t, NOW).get("peak") or {}
    got2 = dict(zip(pk2.get("id", []), pk2.get("t_ms", [])))
    # the restored stamp holds unless a later 1 s rate beat it (the fake's rate is constant: within ±25 %)
    check("live.peak_restored", ok and set(got2) == set(got), (ok, got2, stamp))
    pr.stop_flag = True
    t.stop()


def scen_shaper(top, binary, keep):
    """W650: the upload shapers' state in the SLOW files — the scan at the first SLOW tick (attribution, the listed set), one
    status read per listed shaper per tick and nothing else, the verdicts and counters, an OMCI MIB reset re-scanning at the
    next tick (a new shaper listed, a refusing read null and named)"""
    t, onu, opt, pr = new_tree(top, "lv_shaper", binary)
    g = t.lonu.gpe
    t.start()
    tc = Toucher(t, 1.0)                                  # a page watches (the SLOW documents carry the shapers either way)
    E.wait_for(lambda: (sec(t, SLOW, "live_slow").get("shaper_state") or {}).get("ticks", 0) >= 1, SLOW_MS / 1000 + 6, 0.02)
    s1 = sec(t, SLOW, "live_slow").get("shaper_state") or {}
    print("info live: shaper scan tick: %s commands, %s us (qemu + the Python fake: relative only)" % (s1.get("calls"),
                                                                                                    s1.get("cost_us")))
    check("live.shaper_scan_commands", s1.get("ticks") == 1 and s1.get("calls") == 256 + 3 + 32 + 256 + 2 + 2, s1)
    ok = E.wait_for(lambda: (sec(t, SLOW, "live_slow").get("shaper_state") or {}).get("ticks", 0) >= 2, 2 * SLOW_MS / 1000 + 6)
    ss = sec(t, SLOW, "live_slow").get("shaper_state") or {}
    sh = {x["idx"]: x for x in ss.get("shapers", [])}
    check("live.shaper_listed", ok and sorted(sh) == g.listed() == [0, 1] and ss.get("enabled") == 3 and ss.get("skipped") == 0,
          ss)
    check("live.shaper_attribution", sh.get(0, {}).get("queue") == 0 and sh.get(0, {}).get("tcont") == 0 and
          sh.get(1, {}).get("queue") == 5 and sh.get(1, {}).get("tcont") is None and sh.get(1, {}).get("cir") == 1250000 and
          sh.get(1, {}).get("pbs") == 4000 and sh.get(1, {}).get("capped") is True and sh.get(0, {}).get("capped") is False, sh)
    n = ss.get("ticks", 0)
    check("live.shaper_verdicts", ss.get("measurable") is True and sh.get(1, {}).get("throttling") is True and
          sh.get(1, {}).get("qosl") == 1514 and sh.get(1, {}).get("fill0_pm") == 50 and sh.get(1, {}).get("fill1_pm") == 750 and
          sh.get(1, {}).get("samples") == n and sh.get(1, {}).get("throttled") == n and sh.get(1, {}).get("throttled_1h") == n and
          sh.get(0, {}).get("throttling") is False and sh.get(0, {}).get("throttled") == 0 and sh.get(0, {}).get("fill0_pm") == 1000
          and ss.get("t_ms") and ss.get("scans") == 1 and ss.get("errors") == [], ss)
    cmds = t.lonu.cmds()
    st = [c for c in cmds if c.startswith("gpetbssg ")]
    check("live.shaper_reads_listed_only", st and set(st) == {"gpetbssg 0", "gpetbssg 1"} and
          abs(len(st) - 2 * n) <= 2 and cmds.count("gpetbscg 0") == 1 and cmds.count("gpetbscg 255") == 1,
          (len(st), n, sorted(set(st)), cmds.count("gpetbscg 0")))
    check("live.shaper_calls_per_tick", ss.get("calls") == 2 and isinstance(ss.get("cost_us"), int), ss.get("calls"))
    errs = validate(t, SLOW, "live_slow")
    check("live.shaper_schema", not errs, "; ".join(errs[:4]))
    gate_cmds(t, "live.shaper_only_allowed_commands")
    # an OMCI MIB reset: the next SLOW tick re-scans — shaper 2 now capped (listed), shaper 1's read refused (null, named)
    g.shapers[2] = (500000, RATE_MAX, 1000, 16000000, 41)
    g.status_code[1] = -5
    scans0 = ss.get("scans")
    # TASKS #632 N2.7: the OLT's MIB reset as omcid's ubus event (mib.reset by "olt"); N2.3-N2.6 the stats page's counter
    t.omcid(51)
    t.ev(E.U.ev_mib_reset())
    ok = E.wait_for(lambda: (sec(t, SLOW, "live_slow").get("shaper_state") or {}).get("ticks", 0) >= n + 2, 2 * SLOW_MS / 1000 + 6)
    s2 = sec(t, SLOW, "live_slow").get("shaper_state") or {}
    sh2 = {x["idx"]: x for x in s2.get("shapers", [])}
    check("live.shaper_rescan_after_mib_reset", ok and s2.get("scans", 0) >= scans0 + 2 and sorted(sh2) == [0, 1, 2] and
          s2.get("t_ms") == s2.get("scan_t_ms") and sh2.get(2, {}).get("samples") == 0 and sh2.get(2, {}).get("throttling") is None
          and "gpetbssg 2" in t.lonu.cmds(), s2)
    check("live.shaper_refused_read_null", sh2.get(1, {}).get("throttling") is None and sh2.get(1, {}).get("pass0") is None and
          s2.get("errors") == ["code:gpetbssg"] and sh2.get(1, {}).get("samples") == n + (s2.get("ticks", 0) - n - 2), s2)
    errs = validate(t, SLOW, "live_slow")
    check("live.shaper_schema_after_rescan", not errs, "; ".join(errs[:4]))
    gate_cmds(t, "live.shaper_only_allowed_commands_end")
    tc.stop_flag = True
    pr.stop_flag = True
    t.stop()


def scen_cli(top, binary, keep):
    t, onu, opt, pr = new_tree(top, "lv_cli", binary)
    open(t.p("etc/live_cli.test"), "w").write("1\n")
    t.lonu.cli_over["sbxget"] = "errorcode=0 other=7 value=-42 more=1\n"
    t.start()
    tc = Toucher(t, 1.0)
    ok = E.wait_for(lambda: len(sec(t, TAIL).get("t", [])) >= 3, 8.0)
    m = sec(t, TAIL).get("m", {})
    check("live.cli_parsed", ok and "sbx.cli" in m and m["sbx.cli"][-1] == -42 and m["sbx.cli"][-2] == -42, m.get("sbx.cli"))
    cmds = sorted(c for c in set(t.lonu.cmds()) | set(t.lopt.cmds()) if c.startswith("sbxget"))
    check("live.cli_no_reset_mask", cmds == ["sbxget 7 0"], cmds)
    errs = validate(t, TAIL, "live", strip_keys=("sbx.cli",))
    check("live.cli_doc_schema_without_test_row", not errs, errs[:3])
    t.lonu.cli_over["sbxget"] = "errorcode=-1\n"
    n0 = sec(t, TAIL).get("seq", 0)
    E.wait_for(lambda: sec(t, TAIL).get("seq", 0) >= n0 + 2, 5.0)
    check("live.cli_absent_field_null", sec(t, TAIL)["m"]["sbx.cli"][-1] is None, sec(t, TAIL)["m"]["sbx.cli"][-3:])
    # the sampler's handles are its own: a missing live device is null for its ids, the event subscription unaffected
    tc.stop_flag = True
    pr.stop_flag = True
    t.stop()


def scen_views(top, binary, keep):
    """W659 (TASKS #546): W653's views in the daemon — values, rising counts, the SLOW sample, and the absent cases"""
    t, onu, opt, pr = new_tree(top, "lv_views", binary)
    pr.views, pr.gtca = True, "file"
    pr.write()
    t.start()
    touch(t)
    tc = Toucher(t, 1.0)
    E.wait_for(lambda: len(sec(t, TAIL).get("t", [])) >= 5, 10.0)
    m = sec(t, TAIL).get("m", {})
    last = lambda i: last_of(m, i)
    want = {"tse.0.busy_pm": 1000, "tse.1.busy_pm": 0, "tse.2.busy_pm": 500, "tse.3.busy_pm": 999, "tse.4.busy_pm": 1000,
            "tse.5.busy_pm": 1000, "fsqm.peak_used": 65, "fsqm.min_free": 18303, "fsqm.pool": 18368, "fsqm.peak_state": 1,
            "fsqm.t4u_irqs": 2, "pe.pool_free": 18426, "alarm.any": 1, "alarm.sig_fail": 1, "alarm.sig_degrade": 0,
            "alarm.loss_of_signal": 1, "alarm.gem_lof": 0, "alarm.gtc_lsf": 0, "alarm.loss_of_allocation": 1, "alarm.ploam_mis": 1,
            "alarm.ploam_suf": 0, "alarm.gem_lof.sets": 1, "alarm.sig_degrade.sets": 7, "alarm.loss_of_allocation.sets": 3,
            "alarm.gtc_lsf.sets": 0, "alarm.latch_resets": 1}
    got = {k: last(k) for k in want}
    check("live.w659_values", got == want, {k: (got[k], want[k]) for k in want if got[k] != want[k]})
    sf = [x for x in (m.get("alarm.sig_fail.sets") or []) if x is not None]
    tot = [x for x in (m.get("alarm.sets") or []) if x is not None]
    check("live.w659_sets_rise", len(sf) >= 5 and all(b >= a for a, b in zip(sf, sf[1:])) and sf[-1] - sf[0] >= 8 and
          len(tot) == len(sf) and all(t_ - s_ == 1 + 7 + 3 for s_, t_ in zip(sf, tot)), (sf, tot))
    for rel in (TAIL, NOW):
        errs = validate(t, rel, "live")
        check("live.golden_schema:w659_" + os.path.basename(rel), not errs, "; ".join(errs[:4]))
    # the SLOW sample of a STATE row is the last value read in its interval
    s0 = sec(t, SLOW, "live_slow").get("seq", 0)
    E.wait_for(lambda: sec(t, SLOW, "live_slow").get("seq", 0) > s0, SLOW_MS / 1000 + 3, 0.05)
    sl = sec(t, SLOW, "live_slow")
    sm = sl.get("m", {})
    tl = sec(t, TAIL)
    st_ = (sl.get("t") or [0])[-1]
    pairs = [(ft, v) for ft, v in zip(tl.get("t", []), tl.get("m", {}).get("alarm.sets") or []) if ft <= st_]
    lastfast = pairs[-1][1] if pairs else None       # the newest FAST read the SLOW sample's interval holds
    check("live.w659_slow", last_of(sm, "fsqm.peak_used") == 65 and last_of(sm, "alarm.any") == 1 and
          lastfast is not None and last_of(sm, "alarm.sets") == lastfast and
          "alarm.sig_fail" not in sm and not validate(t, SLOW, "live_slow"),
          ({k: last_of(sm, k) for k in ("fsqm.peak_used", "alarm.any", "alarm.sets")}, st_, pairs[-4:]))
    # an older driver: no W653 line in pe_live, no gtc_alarm — every new id null (not 0), the old pe rows still read
    pr.views, pr.gtca = False, "absent"
    pr.write()
    n0 = sec(t, TAIL).get("seq", 0)
    E.wait_for(lambda: sec(t, TAIL).get("seq", 0) >= n0 + 3, 6.0)
    m = sec(t, TAIL).get("m", {})
    check("live.w659_absent_null", all(last_of(m, i) is None for i in W659_IDS) and last_of(m, "pe.pool_free") == 18426,
          {i: last_of(m, i) for i in W659_IDS if last_of(m, i) is not None})
    # an EMPTY gtc_alarm (the GTC block not mapped): the alarm ids null; the pe_live views back
    pr.views, pr.gtca = True, "empty"
    pr.write()
    n0 = sec(t, TAIL).get("seq", 0)
    E.wait_for(lambda: sec(t, TAIL).get("seq", 0) >= n0 + 3, 6.0)
    m = sec(t, TAIL).get("m", {})
    ga = [i for i in W659_IDS if i.startswith("alarm.")]
    check("live.w659_empty_gtc_alarm_null", all(last_of(m, i) is None for i in ga) and last_of(m, "fsqm.peak_used") == 65 and
          last_of(m, "tse.2.busy_pm") == 500, {i: last_of(m, i) for i in ga if last_of(m, i) is not None})
    gate_cmds(t, "live.w659_commands_unchanged")
    tc.stop_flag = True
    pr.stop_flag = True
    t.stop()


def scen_tree(top, binary, keep):
    """W1269 (TASKS #771) / W1282 (TASKS #777 R6): the PON tree rows in the daemon, from the driver's FRM_RANGE latch in gtc_alarm
    (DEVIATIONS B55) — null (class unknown in O5) on a driver before B55 and before its first reset; with a fresh latch: the
    extent, the window's highest, pinned after PIN_MS (3 s here) at the frame end, varies at the first low value (sticky); a
    stale latch (the driver stopped resetting) not counted; all null out of O5; the SLOW sample keeping the window's highest and
    the class; never a register read (onurg)"""
    t, onu, opt, pr = new_tree(top, "lv_tree", binary)
    pr.gtca, pr.frm = "file", None                          # a driver before B55: no frm_range_* line
    t.start()
    tc = Toucher(t, 1.0)
    E.wait_for(lambda: len(sec(t, TAIL).get("t", [])) >= 3, 8.0)
    m = sec(t, TAIL).get("m", {})
    onurg = lambda: sorted(c for c in set(t.lonu.cmds()) | set(t.lopt.cmds()) if c.split()[0] in ("onurg", "onu_register_get"))
    check("live.tree_no_latch_null", last_of(m, "pon.tree_us_pm") is None and last_of(m, "pon.tree_us_max_pm") is None and
          last_of(m, "pon.tree_us_class") == 0, {i: last_of(m, i) for i in TREE_IDS})
    pr.frm = (0, 0, 0, 0xffff0000)                          # B55, before the PSM thread's first reset: no latch yet
    n0 = sec(t, TAIL).get("seq", 0)
    E.wait_for(lambda: sec(t, TAIL).get("seq", 0) >= n0 + 2, 6.0)
    m = sec(t, TAIL).get("m", {})
    check("live.tree_before_first_reset_null", last_of(m, "pon.tree_us_pm") is None and last_of(m, "pon.tree_us_class") == 0,
          {i: last_of(m, i) for i in TREE_IDS})
    pr.frm = (100, 0x264bef, 400, 0x1000)                   # a fresh latch at the frame end (the running period: ignored)
    n0 = sec(t, TAIL).get("seq", 0)
    E.wait_for(lambda: sec(t, TAIL).get("seq", 0) >= n0 + 6, 12.0)
    m = sec(t, TAIL).get("m", {})
    check("live.tree_pinned", last_of(m, "pon.tree_us_pm") == 1000 and last_of(m, "pon.tree_us_max_pm") == 1000 and
          last_of(m, "pon.tree_us_class") == 2, {i: (m.get(i) or [])[-4:] for i in TREE_IDS})
    pr.frm = (101, 0x27f3, 300, 0x4bef)                     # MAX SSTOP 10227: 526 per mille
    n0 = sec(t, TAIL).get("seq", 0)
    E.wait_for(lambda: sec(t, TAIL).get("seq", 0) >= n0 + 2, 6.0)
    m = sec(t, TAIL).get("m", {})
    check("live.tree_varies", last_of(m, "pon.tree_us_pm") == 526 and last_of(m, "pon.tree_us_max_pm") == 1000 and
          last_of(m, "pon.tree_us_class") == 1, {i: (m.get(i) or [])[-4:] for i in TREE_IDS})
    pr.frm = (102, 0x264bef, 700, 0x10)
    n0 = sec(t, TAIL).get("seq", 0)
    E.wait_for(lambda: sec(t, TAIL).get("seq", 0) >= n0 + 8, 14.0)
    m = sec(t, TAIL).get("m", {})
    check("live.tree_varies_sticky", last_of(m, "pon.tree_us_class") == 1 and last_of(m, "pon.tree_us_pm") == 1000,
          {i: (m.get(i) or [])[-4:] for i in TREE_IDS})
    s0 = sec(t, SLOW, "live_slow").get("seq", 0)
    E.wait_for(lambda: sec(t, SLOW, "live_slow").get("seq", 0) > s0, SLOW_MS / 1000 + 3, 0.05)
    sm = sec(t, SLOW, "live_slow").get("m", {})
    check("live.tree_slow", last_of(sm, "pon.tree_us_max_pm") == 1000 and last_of(sm, "pon.tree_us_class") == 1 and
          "pon.tree_us_pm" not in sm and not validate(t, SLOW, "live_slow"), {k: sm.get(k) for k in TREE_IDS})
    pr.frm = (102, 0x2000, 60000, 0x2000)                   # the driver stopped resetting: the latch only ages
    n0 = sec(t, TAIL).get("seq", 0)
    E.wait_for(lambda: sec(t, TAIL).get("seq", 0) >= n0 + 2, 6.0)
    m = sec(t, TAIL).get("m", {})
    check("live.tree_stale_latch_null", last_of(m, "pon.tree_us_pm") is None and last_of(m, "pon.tree_us_class") == 1,
          {i: (m.get(i) or [])[-3:] for i in TREE_IDS})
    pr.frm = (103, 0x264bef, 200, 0x10)                     # fresh again, but out of O5
    t.lonu.typed_over[0x400c0604] = be("III", 2, 5, 100)   # out of O5
    n0 = sec(t, TAIL).get("seq", 0)
    E.wait_for(lambda: sec(t, TAIL).get("seq", 0) >= n0 + 2, 6.0)
    m = sec(t, TAIL).get("m", {})
    check("live.tree_out_of_o5_null", all(last_of(m, i) is None for i in TREE_IDS), {i: (m.get(i) or [])[-3:] for i in TREE_IDS})
    check("live.tree_no_register_read", onurg() == [], onurg())
    for rel in (TAIL, NOW):
        errs = validate(t, rel, "live")
        check("live.golden_schema:tree_" + os.path.basename(rel), not errs, "; ".join(errs[:4]))
    gate_cmds(t, "live.tree_commands")
    tc.stop_flag = True
    pr.stop_flag = True
    t.stop()


def scen_tcg(top, binary, keep):
    """W659 §6: tcont_grant at the SLOW tier, read by the worker thread; the event loop never blocks on it"""
    t, onu, opt, pr = new_tree(top, "lv_tcg", binary)
    TG = "proc/driver/onu/tcont_grant"
    put(t, TG, TCG_FIBRE)
    t_start = time.clock_gettime(time.CLOCK_MONOTONIC) * 1000
    t.start()
    t.dump(lambda s_: s_["onu"]["subscribed"] and s_["guard"]["running"])
    touch(t)
    tc = Toucher(t, 1.0)
    # W837: the run-queue history of the daemon and its fakes (20 ms), for the FAST gaps and the null's deadline below
    meter = chain_meter(t, (onu, opt)).start()
    hk = Hook(meter)
    onu.hook = hk

    def next_slow():
        s0 = sec(t, SLOW, "live_slow").get("seq", 0)
        E.wait_for(lambda: sec(t, SLOW, "live_slow").get("seq", 0) > s0, SLOW_MS / 1000 + 4, 0.05)
        return sec(t, SLOW, "live_slow")

    def mono():
        return time.clock_gettime(time.CLOCK_MONOTONIC) * 1000

    def slow_after(t_put, n=3, skip_null=False):
        """W837: the first SLOW sample whose tcont_grant was READ after t_put (tcont_grant.t_ms, the daemon's CLOCK_MONOTONIC ms),
        or (unless skip_null) whose grant is null — at most n samples. The worker reads NGD_TCG_LEAD_MS ahead of each tick, so a
        sample read before the harness's put shows the OLD file by design; a starved harness made its put land after that read
        and checked the old content (2026-10-21, nice 17: tcg_fibre / tcg_bench_zero_present / tcg_torn FAILED on a correct
        daemon). Waiting for the read the put can have reached counts the daemon's own ticks, not the wall clock."""
        sl = {}
        for _ in range(n):
            sl = next_slow()
            g = sl.get("tcont_grant")
            # the read's START (t_ms is its end, read_ms its length): a read that opened the old file before the put and ended
            # after it shows the old content
            if (g is None and not skip_null) or (g is not None and (g.get("t_ms") or 0) - (g.get("read_ms") or 0) >= t_put):
                return sl
        return sl

    # the first SLOW tick comes at start, before any read (null by design): the wait for it only ends the wait (W837: a starved
    # start missed the old 4 s and took THAT tick as the read's)
    E.wait_for(lambda: os.path.exists(t.p(SLOW)), SLOW_MS / 1000 + 8)
    sl = slow_after(t_start, skip_null=True)
    g = sl.get("tcont_grant") or {}
    al = {a["alloc"]: a for a in g.get("allocs", [])}
    st_ = (sl.get("t") or [0])[-1]
    check("live.tcg_fibre", g.get("samples") == 64 and g.get("window_us") == 96215 and g.get("tcont_used") == 0x80000003 and
          g.get("tcont_changed") is False and g.get("entries_repeat") == 3 and sorted(al) == [12, 1024, 1025] and
          al[1024]["slot"] == 0 and al[1024]["share_pm"] == 1000 and al[1024]["kbps"] == 61440 and al[1025]["share_pm"] == 500 and
          al[1025]["kbps"] == 6400 and al[12]["omcc"] is True and al[12]["slot"] == 31 and g.get("sum_kbps") == 69120, g)
    # W1179: the driver's SStart / SStop range where it printed one, null where it did not (an older driver's line)
    rng = ("sstart_min", "sstart_max", "sstop_min", "sstop_max")
    check("live.tcg_range", 1024 in al and 1025 in al and [al[1024].get(k) for k in rng] == [16, 40, 975, 999] and
          all(k in al[1025] and al[1025][k] is None for k in rng), {a: [al[a].get(k, "missing") for k in rng] for a in al})
    # the read ENDED strictly before the SLOW sample it is shown with (W900: the `live` method renders the CURRENT grant at the
    # call, after the loop collected a read requested AT the tick — the mutant tcg_requested_at_the_tick then shows t_ms == the
    # sample's; the file written at the tick could not have held that read yet)
    tm_ok = isinstance(g.get("t_ms"), int) and isinstance(g.get("read_ms"), int) and g["t_ms"] < st_
    w_lead = HS.total(meter.wait_between(g["t_ms"], st_)) if tm_ok else 0.0
    print("info live: tcont_grant read ended %s ms before the SLOW sample it is shown with (t_ms %s, sample %s)" % (
        (st_ - g["t_ms"]) if isinstance(g.get("t_ms"), int) else None, g.get("t_ms"), st_))
    check_timed("live.tcg_read_just_before_the_slow_tick", tm_ok and st_ - 2500 <= g["t_ms"],
                tm_ok and st_ - g["t_ms"] - w_lead <= 2500, (g.get("t_ms"), st_),
                "the read %s ms before the tick, run-queue wait between them %.0f ms" % (st_ - g["t_ms"] if tm_ok else None, w_lead))
    errs = validate(t, SLOW, "live_slow")
    check("live.golden_schema:tcg_live_slow.json", not errs, "; ".join(errs[:4]))
    put(t, TG, TCG_BENCH)
    g = slow_after(mono()).get("tcont_grant") or {}
    check("live.tcg_bench_zero_present", g.get("entries_nonzero") == 0 and len(g.get("allocs", [])) == 1 and
          g["allocs"][0]["hits"] == 0 and g["allocs"][0]["kbps"] == 0 and g["allocs"][0]["omcc"] is True, g)
    put(t, TG, TCG_TORN)
    g = slow_after(mono()).get("tcont_grant") or {}
    al = {a["alloc"]: a for a in g.get("allocs", [])}
    check("live.tcg_torn", g.get("entries_torn") == 1500 and g.get("entries_invalid") == 7 and g.get("tcont_changed") is True and
          777 in al and al[777]["slot"] is None, g)
    put(t, TG, TCG_WIDE)
    g = slow_after(mono()).get("tcont_grant") or {}
    al = {a["alloc"]: a for a in g.get("allocs", [])}
    check("live.tcg_wide_file", len(al) == 24 and 4095 in al and al[4095].get("sstop_max") == 19439 and
          al[4095].get("hits") == 2048, "%d bytes put: %s" % (len(TCG_WIDE), str(g)[:200] if g else "null"))
    os.unlink(t.p(TG))
    sl = slow_after(mono())
    check("live.tcg_absent_null", "tcont_grant" in sl and sl["tcont_grant"] is None, sl.get("tcont_grant", "missing"))
    put(t, TG, "")
    # null before (absent) and null after: no read time tells the two apart, so TWO samples after the put, both null (W837)
    sl, sl2 = next_slow(), next_slow()
    check("live.tcg_empty_null", "tcont_grant" in sl and sl["tcont_grant"] is None and "tcont_grant" in sl2 and
          sl2["tcont_grant"] is None, (sl.get("tcont_grant", "missing"), sl2.get("tcont_grant", "missing")))
    # the blocking read: a FIFO whose writer holds the reader 600 ms (the driver's 64 sleeps take 64-130 ms) — an ONU element is
    # sent while the read blocks, and the FAST samples around it are timed
    fifo = t.p(TG)
    os.unlink(fifo)
    os.mkfifo(fifo)
    lat, held = [], []

    def writer():
        for _ in range(1):                           # ONE read: a re-open could race the reader's close (EPIPE)
            try:
                with open(fifo, "w") as f:           # returns when the worker thread opened the FIFO
                    held.append(time.time())
                    time.sleep(0.15)
                    lat.append(drain_sample(onu, hk))
                    time.sleep(0.45)
                    f.write(TCG_FIBRE)
            except OSError:
                return

    w = threading.Thread(target=writer, daemon=True)
    w.start()
    sl = next_slow()
    w.join(SLOW_MS / 1000 + 5)
    if not (sl.get("tcont_grant") or {}).get("read_ms"):  # the read may complete after a tick that was already due: one more
        sl = next_slow()
    tl = sec(t, TAIL)
    ts_ = tl.get("t") or []
    gaps = fast_gaps(meter, ts_)
    g = sl.get("tcont_grant") or {}
    rest = bool(held) and bool(lat) and bool(gaps) and g.get("samples") == 64 and (g.get("read_ms") or 0) >= 550
    check_timed("live.tcg_blocking_read_off_the_loop",
                rest and max(x["lat"] for x in lat) < 0.2 and max(x[0] for x in gaps) <= 1400,
                rest and max(x["corr"] for x in lat) < 0.2 and max(x[1] for x in gaps) <= 1400,
                {"latency_ms": [round(1000 * x["lat"], 1) for x in lat], "fast_gaps": [x[0] for x in gaps][-8:],
                 "read_ms": g.get("read_ms"), "held": [round(x - held[0], 2) for x in held], "slow_t": (sl.get("t") or [None])[-1],
                 "tcg": sl.get("tcont_grant")},
                "latency: %s; %s" % (starve_text(lat, 0.2), gaps_text(gaps, 1400)))
    # the next request finds the FIFO with no writer: the worker stays blocked in open() — the last read is published until it is
    # two SLOW periods old, then null (a stuck read never passes off an old grant as current); FAST keeps running
    t_read = g.get("t_ms") or 0
    nulled, last_slow = None, 0
    for _ in range(4):
        sl = next_slow()
        last_slow = max(last_slow, (sl.get("t") or [0])[-1])
        if sl.get("tcont_grant") is None:
            nulled = (sl.get("t") or [0])[-1]
            break
    gaps = fast_gaps(meter, sec(t, TAIL).get("t", []))
    dl = 3 * SLOW_MS + 2000                       # the deadline: the first SLOW tick past two periods, + 2 s of slack
    if nulled is not None:
        # the null is due at the first SLOW tick after t_read + 2 periods: a LATE null is explained only by the run-queue wait
        # after that point (the tick was due by then); an EARLY one never is
        w_null = HS.total(meter.wait_between(t_read + 2 * SLOW_MS, nulled))
        raw_null = 2 * SLOW_MS <= nulled - t_read <= dl
        corr_null = 2 * SLOW_MS <= nulled - t_read and nulled - t_read - w_null <= dl
        null_txt = "null %d ms after the read (deadline %d), run-queue wait after the due point %.0f ms" % (nulled - t_read, dl, w_null)
    else:
        # never null: a defect when the daemon's SLOW ticks went past the deadline; when they did not even get there (a
        # starved run), the row measured nothing
        raw_null = False
        corr_null = last_slow - t_read < dl
        null_txt = "never null; the last SLOW sample %d ms after the read (deadline %d)" % (last_slow - t_read, dl)
    check_timed("live.tcg_stuck_read_goes_null", raw_null and bool(gaps) and max(x[0] for x in gaps) <= 1400,
                corr_null and bool(gaps) and max(x[1] for x in gaps) <= 1400,
                (t_read, nulled, [x[0] for x in gaps][-6:]), "%s; %s" % (null_txt, gaps_text(gaps, 1400)))
    meter.stop()
    check("live.tcg_no_process_started", len(E.children(t.proc.pid)) == 1, E.children(t.proc.pid))
    gate_cmds(t, "live.tcg_commands_unchanged")
    tc.stop_flag = True
    pr.stop_flag = True
    try:
        os.unlink(fifo)
    except OSError:
        pass
    t.stop()


def scen_nodev(top, binary, keep):
    """no ./dev/*.live (e.g. the drivers not loaded): every driver-sourced id is null, /proc ids still read, one log line"""
    t = LTree(top, "lv_nodev", binary)
    t.dev("onu0"), t.dev("optic0")
    pr = Proc(t)
    t.start()
    touch(t)
    tc = Toucher(t, 1.0)
    E.wait_for(lambda: len(sec(t, TAIL).get("t", [])) >= 3, 8.0)
    m = sec(t, TAIL).get("m", {})
    drv = ("pon.state", "optic.rx_nw", "uni.link", "uni.rx_kbps", "gtc.eqd", "psm.state", "pe.health")
    check("live.no_device_nulls", all(last_of(m, i) is None for i in drv) and last_of(m, "mem.avail_kb") == 30000 and
          last_of(m, "pe.pool_free") == 18426, {i: last_of(m, i) for i in drv})
    check("live.no_device_one_log_line", t.logtext().count("live: onu handle failed") == 1, t.logtext()[-500:])
    tc.stop_flag = True
    pr.stop_flag = True
    t.stop()


def pct(xs, p):
    xs = sorted(xs)
    return xs[min(len(xs) - 1, int(round(p / 100.0 * (len(xs) - 1))))] if xs else float("nan")


def measure(t, onu, n, rng, hk):
    recs = []
    for i in range(n):
        time.sleep(rng.uniform(0.03, 0.25))
        recs.append(drain_sample(onu, hk))
    return recs


def measure_aligned(t, onu, n, rng, hk):
    """the worst case: each element sent 0-2 ms after a FAST tick starts (the tick times are the tail's own t[], the same
    CLOCK_MONOTONIC qemu-user reads), so it arrives while the sampler works and waits for the tick to end"""
    recs = []
    for i in range(n):
        ts_ = (sec(t, TAIL).get("t") or [0])[-1]
        if not ts_:
            return recs
        now = time.clock_gettime(time.CLOCK_MONOTONIC) * 1000
        nxt = ts_ + 1000 * (int((now - ts_) / 1000) + 1) + rng.uniform(0.0, 2.0)
        time.sleep(max(0.0, (nxt - now) / 1000.0))
        recs.append(drain_sample(onu, hk))
    return recs


def latency(top, binary, label, n=80):
    t, onu, opt, pr = new_tree(top, "lv_latency_" + label, binary)
    t.start()
    t.dump(lambda s: s["onu"]["subscribed"] and s["guard"]["running"])
    hk = Hook(chain_meter(t, (onu, opt)))
    onu.hook = hk
    rng = random.Random(498)
    off = measure(t, onu, n, rng, hk)
    tc = Toucher(t, 0.5)
    E.wait_for(lambda: sec(t, TAIL).get("tier") == "fast", 4.0)
    fast = sec(t, TAIL).get("tier") == "fast"
    on = measure(t, onu, n, rng, hk)
    al = measure_aligned(t, onu, 40, rng, hk) if fast else []
    tc.stop_flag = True
    s = t.dump()
    res = {"label": label, "fast_ran": fast, "off": [r["lat"] for r in off], "on": [r["lat"] for r in on],
           "aligned": [r["lat"] for r in al], "recs": off + on + al, "susp_seen": hk.all("SUSP"), "suspends": s["guard"]["suspends"],
           "lines": onu.lines, "cost": sec(t, TAIL).get("cost")}
    for k, what in (("off", "FAST off, random times"), ("on", "FAST on, random times"),
                    ("aligned", "FAST on, sent 0-2 ms into a tick")):
        xs = [1000 * x for x in res[k]]
        if xs:
            print("info live: drain latency [%s] %s: n=%d p50=%.2f ms p95=%.2f ms max=%.2f ms" %
                  (label, what, len(xs), pct(xs, 50), pct(xs, 95), max(xs)))
    print("info live: [%s] sampler cost %s, guardian suspends %d, overflow lines %d" % (label, res["cost"], res["suspends"],
                                                                                         res["lines"]))
    pr.stop_flag = True
    t.stop()
    return res


def seed_full(t):
    """a FULL SLOW ring (1440 samples) in live_slow.bin, the version-2 file the daemon attaches where it is (ngd_live.h struct
    ngd_live_bin2; W908: until then a pre-r626 VERSION-1 file the daemon converted): the header copied from the file the daemon
    wrote (magic, version, columns, registry CRC, cap) with gen 0 (consistent), n = cap, head 0, seq 1440; the samples
    synthetic, 6 s apart, ending 1 s ago (CLOCK_MONOTONIC), slot k = the k-th oldest. ⚠ A host up less than 1440 × 6 s (2.4 h —
    e.g. right after a reboot, 2026-10-14) has no room for that on its monotonic clock, so the spacing shrinks to fit (the
    attach needs only non-decreasing stamps <= now) — the test measures the ring WRITE, the same size whatever the stamps are."""
    b, ncol, n, seq, times = bin_read(t)
    cap = struct.unpack(">I", b[16:20])[0]
    newest = int(time.clock_gettime(time.CLOCK_MONOTONIC) * 1000) - 1000
    step = min(SLOW_MS, max(1, newest // cap))
    out = bytearray(b[:20] + struct.pack(">IIII", 0, cap, 0, cap) + bytes(BIN2_HDR - 36))
    out += b"".join(struct.pack(">Q", newest - (cap - 1 - s) * step) for s in range(cap))
    out += b"".join(struct.pack(">%di" % ncol, *[1000000 + s * 7 + j for j in range(ncol)]) for s in range(cap))
    open(t.p(BIN), "wb").write(bytes(out))


def slow_aligned(top, binary, label, ticks=4, per=6):
    """the largest render (W900: no SLOW file any more — the largest work in the loop is a page open's `live` call through a
    FULL SLOW ring, 1440 samples: 192-sample pages of up to 64 KiB rendered in the call): elements sent 1-4 ms after such a
    call left the harness; with the yield between 8 KiB chunks they are drained within one chunk, not after the page"""
    t, onu, opt, pr = new_tree(top, "lv_slow_" + label, binary)
    t.start()
    if not E.wait_for(lambda: os.path.exists(t.p(BIN)), SLOW_MS / 1000 + 4):
        print("live_sbx: BROKEN PROBE: no live_slow.bin to take the header from")
        sys.exit(2)
    t.stop_daemon()
    seed_full(t)
    t.start()
    # Tree.start returns at once when events.json exists (it does: the first run wrote it) — a SIGUSR1 before the new daemon
    # installed its handlers would kill it: wait for its own object first
    E.wait_for(lambda: (doc(t, INDEX) or {}).get("pid") == t.proc.pid, 8.0)
    t.dump(lambda s: s["onu"]["subscribed"] and s["guard"]["running"])
    tc = Toucher(t, 1.0)
    if not E.wait_for(lambda: len(sec(t, SLOWTAIL, "live_slow").get("t", [])) == 16 and
                      (doc(t, INDEX) or {}).get("slow_seq", 0) >= 1440, 8.0):
        print("live_sbx: BROKEN PROBE: the seeded SLOW ring was not restored: %s" % t.logtext()[-300:])
        sys.exit(2)
    rng = random.Random(4981)
    lat, pages = [], []
    pc = new_client(t.p(E.U.SOCK))                        # the page's own connection (a thread of its own below)
    for k in range(ticks):
        for j in range(per):
            done = threading.Event()

            def page_open():
                st, r = pc.call("omci_ngd", "live", {"since": NEWEST, "slow": True, "slow_since": 0, "watch": False})
                pages.append(len((r or {}).get("docs", ["", ""])[-1]) if st == 0 else -st)
                done.set()
            th = threading.Thread(target=page_open, daemon=True)
            th.start()
            time.sleep(rng.uniform(0.001, 0.004))
            c = len(onu.read_times)
            ts = time.time()
            onu.send(E.el(14))
            ok = E.wait_for(lambda: len(onu.read_times) > c and onu.read_times[-1] >= ts, 2.0, 0.0005)
            with onu.lock:
                first = next((x for x in onu.read_times[c:] if x >= ts), ts + 2.0) if ok else ts + 2.0
            lat.append(first - ts)
            done.wait(10.0)
            th.join(1.0)
    tc.stop_flag = True
    s = t.dump()
    xs = [1000 * x for x in lat]
    print("info live: drain latency [%s] during a page open's SLOW page (1440 held, 192-sample pages): n=%d p50=%.2f ms "
          "p95=%.2f ms max=%.2f ms; page documents %s B; sampler cost %s; suspends %d" % (
              label, len(xs), pct(xs, 50), pct(xs, 95), max(xs), sorted(set(pages))[:3], sec(t, TAIL).get("cost"),
              s["guard"]["suspends"]))
    pr.stop_flag = True
    t.stop()
    return lat, s["guard"]["suspends"], pages


def scen_slow_yield(top, binary, keep):
    lat, susp, pages = slow_aligned(top, binary, "after")
    check("live.slow_render_yields", max(lat) < 0.05 and susp == 0 and pages and min(pages) > 30000,
          "max %.1f ms, suspends %d, page documents %s" % (1000 * max(lat), susp, sorted(set(pages))[:4]))


def scen_latency(top, binary, keep):
    r = latency(top, binary, "after")
    check("live.latency_fast_ran", r["fast_ran"])
    recs = r["recs"]
    st = starve_text(recs, 0.2)
    # W837: every sample's own bound, on the wall clock (raw) and with the chain's run-queue wait taken off (corrected)
    check_timed("live.latency_under_grace",
                max(r["on"]) < 0.2 and max(r["off"]) < 0.2 and bool(r["aligned"]) and max(r["aligned"]) < 0.2,
                bool(r["aligned"]) and all(x["corr"] < 0.2 for x in recs),
                "max on %.3f off %.3f aligned %s s" % (max(r["on"]), max(r["off"]), r["aligned"] and max(r["aligned"])), st)
    # a suspension is the guardian seeing an element unread for its grace: explained only when it fell inside a sample whose
    # corrected time is under the grace (the starved READ), and the daemon counted no suspension the fake did not see
    starved = [x for x in recs if x["lat"] >= 0.2 and x["corr"] < 0.2]
    n_seen = len(r["susp_seen"])
    explained = sum(1 for x in recs if x["susp"] and x["corr"] < 0.2)
    check_timed("live.latency_no_suspension", r["suspends"] == 0 and r["lines"] == 0,
                r["lines"] == 0 and r["suspends"] <= n_seen and explained == n_seen and bool(starved),
                (r["suspends"], r["lines"]), "%d suspension(s) seen by the fake, %d inside starved samples; %s" % (n_seen, explained, st))


def scen_events_watched(top, binary, keep):
    """r626 (W713 P3): while a page watches (FAST), events.json's counters-only changes are published within NGD_PUB_MIN_MS like
    material ones (NGD_EV_LAZY_MS, 12 s in NGD_SANDBOX, otherwise)"""
    t, onu, opt, pr = new_tree(top, "lv_events_watched", binary)
    t.start()
    t.dump(lambda s: s["onu"]["subscribed"] and s["guard"]["running"])
    tc = Toucher(t, 0.5)
    E.wait_for(lambda: sec(t, TAIL).get("tier") == "fast", 4.0)

    def n_rei():
        return ((t.sec() or {}).get("onu") or {}).get("by_id", [0] * 3)[2]

    onu.send(E.rei(0))                          # material: written within the gap
    E.wait_for(lambda: n_rei() == 1, 6.5, 0.02)
    tw = time.time()

    def feed():                                 # counters only, every 0.5 s: the file shows them NGD_PUB_MIN_MS after the
        for i in range(1, 25):                  # last rendering while watched (NGD_EV_LAZY_MS = 12 s otherwise)
            onu.send(E.rei(i))
            time.sleep(0.5)
    th = threading.Thread(target=feed, daemon=True)
    th.start()
    ok = E.wait_for(lambda: n_rei() > 1, 8.5, 0.02)
    dt = time.time() - tw
    th.join()
    check("live.events_counters_when_watched", ok and dt < 8.5 and sec(t, TAIL).get("tier") == "fast", "%s after %.1f s" % (n_rei(), dt))
    tc.stop_flag = True
    pr.stop_flag = True
    t.stop()


# ------------------------------------------------------------------------------------------------ W895: `omci_ngd live` / `inventory`
def body_of(b):
    """a document's bytes before its envelope tail (,"uptime_s":N,"updated_s":N}\n — the time it was rendered)"""
    i = b.rfind(b',"uptime_s":')
    return b[:i] if i > 0 else b


class Caller(threading.Thread):
    """a page that polls `ubus call omci_ngd live` (no live.want: the call IS the heartbeat) every period"""

    def __init__(self, tree, period=1.0):
        super().__init__(daemon=True)
        self.t, self.period, self.stop_flag, self.calls, self.fails, self.last = tree, period, False, 0, 0, 0.0
        self.c = new_client(tree.p(E.U.SOCK))
        self.start()

    def run(self):
        while not self.stop_flag:
            st, _ = self.c.call("omci_ngd", "live", {})
            self.last = time.time()
            self.calls += 1
            self.fails += st != 0
            time.sleep(self.period)


def samples(doc_txt, tool):
    """{seq: (t, {id: v})} of one live document (its seq = the newest sample in it)"""
    d = json.loads(doc_txt)[tool]
    n = len(d["t"])
    s0 = d["seq"] - n + 1
    return {s0 + k: (d["t"][k], {i: col[k] for i, col in d["m"].items()}) for k in range(n)}


def page_through(c, slow, page_note):
    """call live from since 0 (FAST) or slow_since 0 (SLOW) forward by each document's seq until `more` is false: the
    samples, the per-page counts, whether every page started right after the previous one"""
    got, sizes, contiguous, since, last_seq = {}, [], True, 0, None
    for _ in range(80):
        args = {"since": since} if not slow else {"since": 2 ** 31, "slow": True, "slow_since": since}
        args["watch"] = False                     # (W900: a read — the rings are compared while nothing samples FAST)
        st, r = c.call("omci_ngd", "live", args)
        if st != 0:
            return None, sizes, False
        docs = r.get("docs") or []
        txt = docs[1] if slow else docs[0]
        sm = samples(txt, "live_slow" if slow else "live")
        if sm and min(sm) != since + 1 and since != 0:
            contiguous = False
        sizes.append(len(sm))
        got.update(sm)
        page_note.append(len(txt))
        last_seq = json.loads(txt)["live_slow" if slow else "live"]["seq"]
        since = last_seq
        if not r.get("slow_more" if slow else "more"):
            break
    return got, sizes, contiguous


ENV_STAMPS = re.compile(rb',"uptime_s":\d+,"updated_s":\d+\}\n$')


def render_stamps_out(doc):
    """a document without its envelope's closing render stamps (omng_env_close: uptime_s / updated_s, the SECOND it was rendered):
    the file and a call render the same content at two moments, and under load those straddle a second (r669 / r670 blesses)"""
    return None if doc is None else ENV_STAMPS.sub(b',"uptime_s":0,"updated_s":0}\n', doc)


def first_diff(a, b):
    """where two documents first differ: (offset, 40 bytes of each around it) — the failure detail of a byte comparison"""
    if a is None or b is None:
        return (None, a and a[:60], b and b[:60])
    i = next((k for k in range(min(len(a), len(b))) if a[k] != b[k]), min(len(a), len(b)))
    return (i, a[max(0, i - 20):i + 40], b[max(0, i - 20):i + 40])


def scen_api(top, binary, keep):
    """W895 (TASKS #657 C1): `ubus call omci_ngd live` and `inventory` — the inventory byte for byte as live_inv.json, its
    inv_seq version; a `live` call IS the heartbeat (FAST starts within a wake-up of the first call, runs while calls come, stops
    10 s after the last — no live.want written); the newest-sample document of a call = live_now.json of the same moment (a
    SIGUSR1 rewrites it) byte for byte; once FAST stopped (the rings still), paging forward from 0 in small pages (./api.page)
    = the rings as the built-in pages give them, sample for sample; a page that does not fit the reply is cut to its oldest
    half; W900: a `watch: false` call is not a heartbeat; no retired file is written"""
    t, onu, opt, pr = new_tree(top, "lv_api", binary)
    t.start()
    t.omcid(4242)
    c = client(t)
    if not check("live.api_object", c is not None, t.logtext()[-600:]):
        pr.stop_flag = True
        t.stop()
        return
    r, f, miss = E.api_identity(t, c, "inventory", INV)
    check("live.api_inventory_identity", r is not None and r.get("inv_seq") == json.loads(f)["live_inv"]["inv_seq"], miss[:4])
    iv = (r or {}).get("inv_seq", 0)
    st, u = c.call("omci_ngd", "inventory", {"inv_seq": iv})
    st2, u2 = c.call("omci_ngd", "inventory", {"inv_seq": iv + 1})
    check("live.api_inventory_unchanged", st == 0 and u == {"ok": True, "inv_seq": iv, "unchanged": True} and st2 == 0 and
          u2.get("doc", "").encode("latin1") == t.raw(INV), (u, st2, (u2 or {}).get("inv_seq")))
    # before any page: the empty FAST ring's document = live_now.json's of the same moment (a SIGUSR1 rewrites it). ONE call:
    # the call itself starts FAST, whose samples rewrite live_now.json — so every version the file holds from just before the call
    # to just after it is kept (a poller during the call) and the document must equal one of them (r666 bless: read only after, a
    # slow sanitised run saw FAST's rewrite; r669 bless: read before AND after, a sanitised run saw TWO rewrites inside one call
    # and the document was the middle one; a retry can never pass, the ring is no longer empty). Compared without the envelope's
    # render stamps (render_stamps_out): r670's traced bless rendered the file and the reply in two different seconds.
    k = key(t, NOW)
    t.proc.send_signal(signal.SIGUSR1)
    E.wait_for(lambda: key(t, NOW) != k, 2.0, 0.02)
    seen, done = [t.raw(NOW)], threading.Event()

    def poll_now():
        while not done.is_set():
            v = t.raw(NOW)
            if v and v != seen[-1]:
                seen.append(v)
            time.sleep(0.002)
    th = threading.Thread(target=poll_now, daemon=True)
    th.start()
    st, r0 = c.call("omci_ngd", "live", {})
    done.set()
    th.join()
    fa = t.raw(NOW)
    if fa != seen[-1]:
        seen.append(fa)
    d0 = r0["docs"][0].encode("latin1") if st == 0 and r0.get("docs") else None
    eq = r0 if d0 is not None and render_stamps_out(d0) in [render_stamps_out(v) for v in seen] else None
    check("live.api_empty_ring_doc", eq is not None and eq["tier"] == "slow" and eq["seq"] == 0 and len(eq["docs"]) == 1 and
          not os.path.exists(t.p(WANT)), {"versions_seen": len(seen), "tier": (r0 or {}).get("tier"), "seq": (r0 or {}).get("seq"),
                                          "docs": len((r0 or {}).get("docs") or []), "first_diff": first_diff(d0, seen[-1])})
    # R3: that call started FAST — with no live.want
    t0 = time.time()
    started = E.wait_for(lambda: sec(t, TAIL).get("tier") == "fast" and sec(t, TAIL).get("seq", 0) >= 1, 4.0, 0.02)
    lat = time.time() - t0
    check("live.api_call_starts_fast", bool(started) and lat <= 2.6 and not os.path.exists(t.p(WANT)) and
          "FAST sampling on" in t.logtext(), "%.2f s" % lat)
    cl = Caller(t, 1.0)
    time.sleep(12.0)
    tl = sec(t, TAIL)
    check("live.api_calls_keep_fast", tl.get("tier") == "fast" and tl.get("seq", 0) >= 10 and cl.fails == 0 and
          t.logtext().count("FAST sampling off") == 0 and not os.path.exists(t.p(WANT)), (tl.get("seq"), cl.calls, cl.fails))
    # the newest-sample document of a call = live_now.json of the same moment, byte for byte (W900: the only FAST file left)
    exact, body_bad = 0, []
    for _ in range(15):
        k = key(t, NOW)
        t.proc.send_signal(signal.SIGUSR1)
        E.wait_for(lambda: key(t, NOW) != k, 2.0, 0.02)
        st, n0 = c.call("omci_ngd", "live", {"watch": False})
        if st or not n0:
            continue
        st1, rn = c.call("omci_ngd", "live", {"since": max(0, n0["seq"] - 1), "watch": False})
        fn = t.raw(NOW)
        if st1 or not rn:
            body_bad.append(("status", st1))
            continue
        d = rn["docs"][0].encode("latin1")
        if d == fn:
            exact += 1
            break
        if json.loads(d)["live"]["seq"] == json.loads(fn)["live"]["seq"] and \
                json.loads(d)["live"]["cost"] == json.loads(fn)["live"]["cost"] and body_of(d) != body_of(fn):
            body_bad.append(("now", body_of(d)[-80:], body_of(fn)[-80:]))
    print("info live: api identity: exact now %d" % exact)
    check("live.api_live_identity", exact and not body_bad, body_bad[:3])
    # the calls stop: FAST ends 10 s after the last one
    cl.stop_flag = True
    cl.join()
    t_last = cl.last
    stopped = E.wait_for(lambda: sec(t, TAIL).get("tier") == "slow", 15.0, 0.05)
    after = time.time() - t_last
    print("info live: FAST stopped %.2f s after the last live call" % after)
    check("live.api_fast_stops_after_last_call", bool(stopped) and 9.5 <= after <= 12.8 and
          t.logtext().count("FAST sampling off") == 1 and not os.path.exists(t.p(WANT)), "%.2f s" % after)
    # the FAST ring is now still: paging (./api.page "4 1 0": FAST pages of 4, SLOW of 1) forward from 0 = the ring as the
    # built-in pages give it, sample for sample — every call watch: false (W900), and none of them starts FAST again
    n_on = t.logtext().count("FAST sampling on")
    same, sf, ss, cf, cs, ring_f, ring_s, notes = False, [], [], False, False, {}, {}, []
    for _ in range(3):                             # (a SLOW tick between the two readings: read again)
        n1 = live_call(t, {"watch": False}) or {}
        mf, _x = ring_pages(t, False)
        ms, _x = ring_pages(t, True)
        ring_f = samples(json.dumps({"live": mf}), "live") if mf else {}
        ring_s = samples(json.dumps({"live_slow": ms}), "live_slow") if ms else {}
        put(t, "api.page", "4 1 0\n")
        gf, sf, cf = page_through(c, False, notes)
        gs, ss, cs = page_through(c, True, notes)
        os.unlink(t.p("api.page"))
        n2 = live_call(t, {"watch": False}) or {}
        if n1.get("slow_seq") == n2.get("slow_seq") and n1.get("seq") == n2.get("seq"):
            same = gf == ring_f and gs == ring_s
            break
    check("live.api_pages_cover_ring", same and cf and cs and len(sf) >= 3 and max(sf) <= 4 and len(ss) >= 2 and max(ss) == 1 and
          len(ring_f) >= 12 and len(ring_s) >= 2 and min(ring_f) == 1, (sf, ss, cf, cs, len(ring_f), len(ring_s),
                                                                       sorted(set(ring_f) - set(gf or {}))[:5]))
    print("info live: api pages FAST %s SLOW %s; document bytes %s" % (sf, ss, notes[:6]))
    # a page that does not fit the reply's documents' budget is cut to its oldest half (until it fits)
    put(t, "api.page", "64 2 6000\n")
    st, rc_ = c.call("omci_ngd", "live", {"since": 0, "watch": False})
    os.unlink(t.p("api.page"))
    d0 = json.loads(rc_["docs"][0])["live"] if st == 0 else {}
    first = d0.get("seq", 0) - len(d0.get("t", [])) + 1
    check("live.api_page_cut_to_fit", st == 0 and rc_.get("more") is True and 0 < len(d0["t"]) < min(64, len(ring_f)) and
          len(rc_["docs"][0]) <= 6000 and first == min(ring_f or [0]),
          (st, len(d0.get("t", [])), len(ring_f), len((rc_ or {}).get("docs", [""])[0]), first))
    # W900: `watch: false` is a read, not a page — the calls above came after FAST stopped and none started it again
    time.sleep(2.5)
    check("live.api_watch_false_not_a_heartbeat", t.logtext().count("FAST sampling on") == n_on and
          sec(t, TAIL).get("tier") == "slow", (n_on, t.logtext().count("FAST sampling on")))
    check("live.api_no_retired_file", not retired_present(t), retired_present(t))
    pr.stop_flag = True
    t.stop()


# ------------------------------------------------------------------------------------------------ W900: rpcd's luci.gpon on the object
def _repo_file(rel):
    d = HERE
    while True:
        if os.path.exists(os.path.join(d, rel)):
            return os.path.join(d, rel)
        up = os.path.dirname(d)
        if up == d:
            return None
        d = up


PLUGIN = os.environ.get("LUCI_GPON_PLUGIN") or _repo_file(
    "openwrt-build/openwrt/package/luci-app-gpon/root/usr/share/rpcd/ucode/luci.gpon")
DIAGNOSE = os.environ.get("NGD_DIAGNOSE_UC") or os.path.join(HERE, "..", "..", "assist", "diagnose.uc")
DRIVER_UC = r"""'use strict';
import { readfile } from 'fs';
const PLAN = json(readfile(ARGV[0]));
const M = loadfile(PLAN.plugin)()['luci.gpon'];
const D = PLAN.diagnose ? loadfile(PLAN.diagnose)() : null;
let newest = 0;
for (let i, st in PLAN.steps) {
	if (st.sleep_ms)
		sleep(st.sleep_ms);
	const a = { ...(st.args ?? {}) };
	if (st.since == 'newest')
		a.since = newest;
	let r;
	try {
		if (st.m == 'collect') {
			const inp = D.collect({ root: PLAN.root, ubus_socket: './var/run/ubus/ubus.sock', no_trace: true });
			r = { live: inp.live, live_up: inp.live_up };
		} else
			r = M[st.m].call({ args: a });
	} catch (e) { r = { exception: '' + e }; }
	if (type(r) == 'object' && r.raw === true)
		for (let d in r.docs) {
			let x = null;
			try { x = json(d); } catch (e) { x = null; }
			if (x && x.tool == 'live' && x.live.seq > newest)
				newest = x.live.seq;
		}
	print(sprintf('%J\n', { i, m: st.m, args: a, r }));
}
"""


def rpcd_run(t, steps, with_diag=False):
    """the SHIPPED luci.gpon (its LIVE_DIR = the tree, its ubus connection = the tree's ubusd by a relative socket path: a
    sun_path is 108 bytes) in the IMAGE's ucode, cwd the tree; steps run in ONE process -> [answers]"""
    src = open(PLUGIN).read()
    for old, new in (("const LIVE_DIR = '/var/run/omci-ng';", "const LIVE_DIR = %s;" % json.dumps(t.p("var/run/omci-ng"))),
                     ("omcid_ubus_c = U ? U.connect(null, OMCID_UBUS_S) : null;",
                      "omcid_ubus_c = U ? U.connect('./var/run/ubus/ubus.sock', OMCID_UBUS_S) : null;")):
        if src.count(old) != 1:
            print("live_sbx: BROKEN PROBE: the plugin's line %r is not exactly once" % old)
            sys.exit(2)
        src = src.replace(old, new)
    w = t.p("rpcd")
    os.makedirs(w, exist_ok=True)
    open(os.path.join(w, "luci.gpon"), "w").write(src)
    open(os.path.join(w, "driver.uc"), "w").write(DRIVER_UC)
    plan = {"plugin": os.path.join(w, "luci.gpon"), "steps": steps, "root": t.d,
            "diagnose": os.path.realpath(DIAGNOSE) if with_diag else None}
    open(os.path.join(w, "plan.json"), "w").write(json.dumps(plan))
    env = {"QEMU_LD_PREFIX": E.U.IMAGE_ROOT, "QEMU_CPU": "34Kf", "PATH": "/usr/bin:/bin", **qemu_target.env(E.U.IMAGE_ROOT)}
    stop = threading.Event()

    def uptime():                                  # the assistant's now (its root's proc/uptime) = the daemon's clock
        while not stop.is_set():
            put(t, "proc/uptime", "%.2f 0.00\n" % time.clock_gettime(time.CLOCK_MONOTONIC))
            stop.wait(0.2)
    th = threading.Thread(target=uptime, daemon=True)
    th.start()
    try:
        p = subprocess.run([os.path.join(E.U.IMAGE_ROOT, "usr/bin/ucode"), "-L", os.path.join(E.U.IMAGE_ROOT, "usr/lib/ucode"),
                            os.path.join(w, "driver.uc"), os.path.join(w, "plan.json")],
                           cwd=t.d, env=env, capture_output=True, text=True, timeout=600)
    finally:
        stop.set()
        th.join()
    out = []
    for line in p.stdout.splitlines():
        try:
            out.append(json.loads(line))
        except ValueError:
            pass
    if len(out) != len(steps):
        print("live_sbx: BROKEN PROBE: the plugin driver answered %d of %d steps: %s %s" % (len(out), len(steps), p.stdout[-600:],
                                                                                            p.stderr[-900:]))
        sys.exit(2)
    return [x["r"] for x in out]


def merge_raw(r, since, slow_since):
    """a RAW answer's documents merged as a client merges them -> ({seq: (t, m)} FAST, {…} SLOW, documents per tool)"""
    held = {"live": since, "live_slow": slow_since}
    got, nd = {"live": {}, "live_slow": {}}, {"live": 0, "live_slow": 0}
    for txt in r.get("docs") or []:
        d = json.loads(txt)
        if d.get("tool") not in got or d.get("pid") != r.get("pid"):
            continue
        nd[d["tool"]] += 1
        for q, v in sorted(samples(txt, d["tool"]).items()):
            if q > held[d["tool"]]:
                got[d["tool"]][q] = v
                held[d["tool"]] = q
    return got["live"], got["live_slow"], nd


def scen_rpcd(top, binary, keep):
    """W900 (TASKS #657 C1 / C3): rpcd's luci.gpon — the SHIPPED plugin in the image's ucode — on the REAL daemon's object: a
    page open (since -1, slow from 0) followed through omci_ngd's pages (./api.page "4 1 0": several calls) = the rings sample
    for sample; that call IS the heartbeat (FAST on, no live.want); the steady polls (since = the newest held) add one sample
    each (W908: live_get's object mode left rpcd with D3 #658 — `raw` is its one answer — and its check with it);
    inventory_get = live_inv.json; events_get = events.json's text and the newest SLOW
    document; the assistant's live reads (diagnose.uc collect) fresh while the page polls; after the page: events_get and the
    assistant's reads (watch: false) never start FAST again"""
    if not PLUGIN or not os.path.isfile(PLUGIN) or not os.access(os.path.join(E.U.IMAGE_ROOT, "usr/bin/ucode"), os.X_OK):
        print("live_sbx: BROKEN PROBE: no luci.gpon plugin (%s) or no image ucode (%s)" % (PLUGIN, E.U.IMAGE_ROOT))
        sys.exit(2)
    t, onu, opt, pr = new_tree(top, "lv_rpcd", binary)
    t.start()
    if not check("live.rpcd_object", client(t) is not None, t.logtext()[-600:]):
        pr.stop_flag = True
        t.stop()
        return
    os.makedirs(t.p("proc/%d" % t.proc.pid), exist_ok=True)        # the assistant's alive(): the daemon's /proc entry
    # some history first (no page: SLOW only), then a page fills a FAST ring of ~12 samples
    E.wait_for(lambda: (doc(t, INDEX) or {}).get("slow_seq", 0) >= 2, 3 * SLOW_MS / 1000 + 4)
    tc = Toucher(t, 1.0)
    E.wait_for(lambda: (doc(t, INDEX) or {}).get("seq", 0) >= 12, 20.0)
    tc.stop_flag = True
    tc.join()
    E.wait_for(lambda: sec(t, TAIL).get("tier") == "slow", 14.0, 0.1)     # the page went: rpcd's first call must start FAST
    n_on = t.logtext().count("FAST sampling on")
    put(t, "api.page", "4 1 0\n")
    steps = [{"m": "live_get", "args": {"since": -1, "raw": True, "slow": True, "slow_since": 0}}]
    steps += [{"m": "live_get", "args": {"raw": True}, "since": "newest", "sleep_ms": 1000} for _ in range(6)]
    rr = rpcd_run(t, steps)
    os.unlink(t.p("api.page"))                     # (the knob would page the assistant's 16-sample read too)
    rr += rpcd_run(t, [{"m": "live_get", "args": {"since": NEWEST}}, {"m": "inventory_get"}, {"m": "inventory_get"},
                       {"m": "events_get", "args": {"slow": True}}, {"m": "collect"}], with_diag=True)
    del rr[7]                                       # (that steady poll only keeps the page watching)
    ev_file, inv_file = t.raw(E.EVENTS), json.loads(t.raw(INV))["live_inv"]
    ring_f = samples(json.dumps({"live": ring_pages(t, False)[0] or {}}), "live")
    ring_s = samples(json.dumps({"live_slow": ring_pages(t, True)[0] or {}}), "live_slow")
    po = rr[0]
    gf, gs, nd = merge_raw(po, 0, 0)
    common_f = [q for q in gf if q in ring_f]
    check("live.rpcd_page_open_follows_pages", set(po) == {"raw", "seq", "pid", "inv_seq", "tier", "period_ms", "docs"} and
          po["pid"] == t.proc.pid and gf and min(gf) == min(ring_f) and sorted(gf) == list(range(min(gf), max(gf) + 1)) and
          len(gf) >= 12 and all(gf[q] == ring_f[q] for q in common_f) and len(common_f) == len(gf) and nd["live"] >= 3 and
          gs == {q: v for q, v in ring_s.items() if q <= max(gs or [0])} and len(gs) >= 2 and nd["live_slow"] == len(gs),
          (nd, len(gf), len(ring_f), sorted(gf)[:3], sorted(gs), sorted(ring_s)))
    steady = rr[1:7]
    adds = []
    newest = max(gf) if gf else 0
    for r in steady:
        f_, _s, n_ = merge_raw(r, newest, 0)
        adds.append(len(f_))
        newest = max([newest] + list(f_))
    check("live.rpcd_call_is_the_heartbeat", t.logtext().count("FAST sampling on") == n_on + 1 and not os.path.exists(t.p(WANT))
          and all(r.get("tier") == "fast" for r in steady[2:]) and sum(adds[2:]) >= 3 and max(adds) <= 2 and
          all(len(r.get("docs") or []) == 1 for r in steady), (n_on, t.logtext().count("FAST sampling on"), adds,
                                                                [r.get("tier") for r in steady]))
    check("live.rpcd_inventory", rr[7] == inv_file and rr[8] == inv_file, (rr[7], inv_file))
    eg = rr[9]
    sd = json.loads(eg.get("slow") or "null") or {}
    evd = json.loads(eg["events"]) if isinstance(eg.get("events"), str) else {}
    evf = json.loads(ev_file)
    ss_ = samples(eg["slow"], "live_slow") if isinstance(eg.get("slow"), str) else {}
    check("live.rpcd_events_get", evd.get("tool") == "ngd_events" and evd.get("pid") == evf.get("pid") == t.proc.pid and
          set(evd.get("ngd_events") or {}) == set(evf.get("ngd_events") or {}) and sd.get("tool") == "live_slow" and
          len(ss_) == 1 and all(ring_s.get(q) == v for q, v in ss_.items()) and "shaper_state" in sd["live_slow"],
          (eg.get("events", "")[:120], sorted(ss_), sorted(ring_s)[-3:]))
    co = rr[10]
    lv, up = co.get("live") or {}, co.get("live_up") or {}
    ft = {v[0] for v in ring_f.values()}
    # TASKS #672: the FAST tail only (the SLOW minutes fed vlan.router_tags, deleted with the model)
    check("live.rpcd_assistant_reads_object", lv.get("state") == "fresh" and len(lv.get("t") or []) >= 3 and
          set(lv["t"]) <= ft and not up.get("slow"), (lv.get("state"), lv.get("age_s"), (up.get("slow") or {}).get("t")))
    # the page is gone: FAST stops 10 s after rpcd's last live_get; once its newest sample is older than the assistant's 10 s
    # freshness, Under the hood's events_get and the assistant's read (watch: false) neither start FAST again nor read fresh
    E.wait_for(lambda: sec(t, TAIL).get("tier") == "slow", 14.0, 0.1)
    time.sleep(11.0)
    n_on2 = t.logtext().count("FAST sampling on")
    r2 = rpcd_run(t, [{"m": "events_get", "args": {"slow": True}}, {"m": "collect", "sleep_ms": 1500},
                      {"m": "events_get", "args": {"slow": True}, "sleep_ms": 1500}], with_diag=True)
    time.sleep(2.5)
    check("live.rpcd_reads_are_not_heartbeats", sec(t, TAIL).get("tier") == "slow" and
          t.logtext().count("FAST sampling on") == n_on2 and (r2[1].get("live") or {}).get("state") == "not-watched" and
          isinstance(r2[0].get("slow"), str) and isinstance(r2[2].get("events"), str),
          (n_on2, t.logtext().count("FAST sampling on"), (r2[1].get("live") or {}).get("state")))
    check("live.rpcd_no_retired_file", not retired_present(t), retired_present(t))
    pr.stop_flag = True
    t.stop()


SCEN = {"lv_basic": scen_basic, "lv_restart": scen_restart, "lv_peak": scen_peak, "lv_cli": scen_cli, "lv_nodev": scen_nodev,
        "lv_latency": scen_latency, "lv_slow_yield": scen_slow_yield, "lv_shaper": scen_shaper, "lv_views": scen_views,
        "lv_tcg": scen_tcg, "lv_events_watched": scen_events_watched, "lv_api": scen_api, "lv_rpcd": scen_rpcd,
        "lv_tree": scen_tree}
# seconds per scenario, measured one per process 2026-10-01 (sbx_par.py starts the long ones first; order only)
EST = {"lv_latency": 64, "lv_events_watched": 24, "lv_basic": 40, "lv_peak": 14, "lv_slow_yield": 35, "lv_restart": 16, "lv_cli": 6, "lv_nodev": 4,
       "lv_shaper": 30, "lv_views": 25, "lv_tcg": 70, "lv_api": 55, "lv_rpcd": 90, "lv_tree": 40}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--root", required=True)
    ap.add_argument("--bin", required=True)
    ap.add_argument("--scen", default="all")
    ap.add_argument("--keep-status")
    ap.add_argument("--worker", action="store_true", help=argparse.SUPPRESS)   # sbx_par.py: one scenario, its result line
    ap.add_argument("--latency-only", action="store_true")
    ap.add_argument("--label", default="run")
    if sys.argv[1:] == ["--selftest"]:
        return selftest()
    a = ap.parse_args()
    top = os.path.realpath(a.root)
    binary = os.path.realpath(a.bin)
    keep = os.path.realpath(a.keep_status) if a.keep_status else None
    if not os.path.isdir(top) or (os.listdir(top) and not a.worker) or top.count("/") < 3:
        print("live_sbx: BROKEN PROBE: --root must be an existing EMPTY absolute dir: %s" % top); return 2
    E.U.ensure_userns(top)                        # TASKS #632 N2.7: ubusd, the daemon and this harness as one uid 0 (W1144: top a tmpfs)
    if a.latency_only:
        latency(top, binary, a.label)
        slow_aligned(top, binary, a.label)
        return 0
    names = list(SCEN) if a.scen == "all" else a.scen.split(",")
    for n in names:
        if n not in SCEN:
            print("live_sbx: unknown scenario %s" % n); return 2
    # TASKS #512: every scenario in its own process (sbx_par.py), output replayed in scenario order
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    import sbx_par
    par = None if a.worker else sbx_par.run(__file__, sbx_par.units(names, {}), lambda n, k: ["--root", top, "--bin", binary,
                                            "--scen", n] + (["--keep-status", keep] if keep else []), est=EST, label="live_sbx")
    if par is not None:
        rc = sbx_par.replay(par, PASSES, FAILS, BROKEN)
        if rc is not None:
            return rc
    for n in ([] if par is not None else names):
        print("== %s" % n)
        SCEN[n](top, binary, keep if n == "lv_basic" else None)
    if a.worker:
        sbx_par.worker_result(PASSES, FAILS, BROKEN)
        return 0
    print("live_sbx: %d passed, %d failed%s%s" % (len(PASSES), len(FAILS), (": " + ", ".join(FAILS)) if FAILS else "",
                                                 ("; %d BROKEN PROBE (host starved, rc %d unless a row failed): %s"
                                                  % (len(BROKEN), HS.RC_STARVED, ", ".join(BROKEN))) if BROKEN else ""))
    if not PASSES and not FAILS and not BROKEN:
        print("live_sbx: BROKEN PROBE: nothing asserted"); return 2
    return HS.end_rc(len(FAILS), len(BROKEN))


if __name__ == "__main__":
    sys.exit(main())
