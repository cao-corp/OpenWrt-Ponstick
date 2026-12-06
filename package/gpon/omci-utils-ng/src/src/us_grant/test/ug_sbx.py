#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""ug_sbx.py — `omng us_grant` as a PROGRAM under qemu (TASKS #593, W769).

    ug_sbx.py --sbx <us_grant.sbx> --mips <us_grant> --omng <omng> --qemu Q --work DIR [--only sbx,mips,schema]
    ug_sbx.py --json-only --sbx <us_grant.sbx> --qemu Q --work DIR --status-json DIR    (the test-status-json fixture)

Groups (each check prints PASS/FAIL <name>; the mutation runner keys on the names):
  sbx.*     the UG_SANDBOX build over synthetic sample series written here (./sbx/octrlg.<n> with its "t_us=" clock,
            status.0/1, tcont_grant). EVERY expected value is recomputed by this file's own model (model() below: the
            sampling loop, the interval rules, the rates with round-half-up) — never read back from ug_core.c. Scenarios: a
            400 Mbit/s full line, IRREGULAR sampling (150-260 ms: the rate must use the measured clock, never the nominal
            200 ms), a 32-bit wrap of every counter mid-window, Wacke's idle grant, partial, a 25 s stall, a counter reset,
            the view vanishing mid-window (octrlg_lost, the intervals before it kept), a SIGTERM mid-window (the document is
            still printed, "interrupted", rc 0), leaving O5, no status, no tcont_grant, "octrlg not activated" (rc 2), a
            canary planted in every input (never echoed)
  mips.*    the REAL program: read-only by `qemu -strace` (opens of the three /proc/driver/onu views only, all O_RDONLY, no
            ioctl, no write but fd 1, nothing created/renamed/removed), the real clock and sleep against a /proc tree served
            through QEMU_LD_PREFIX whose octrlg is a FIFO served at the moment of each read at a known rate (grant within 6 %;
            judged with the host's run-queue wait taken off, W858), usage rc 2, no
            view rc 2, `omng us_grant` dispatch
  schema.*  every document validates against the golden schema (status_check.py, tool us_grant) with the canaries
rc 0 all passed · 1 a check failed · 2 BROKEN PROBE (a tool or an input missing: nothing was measured) · 75 nothing failed but
the one TIMED row, mips.real_rate, was left unmeasured by a starved host ("BRKN", tools/host_starve.py; W858)
LIMITS: the sandbox replaces exactly three functions of us_grant.c (read a view, read the clock, sleep); the mips group runs the
real ones, but against files, not the driver — the driver's own octrlg_dump / onu_proc_status_get text is pinned by the unit
test's fibre-capture strings, not by a live unit. Nothing here can show the OLT's DBA behaviour (W769 §4.2 limit).
"""
import argparse, json, os, re, shutil, subprocess, sys, threading, time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "tools"))
import host_starve as HS  # noqa: E402  (W858: the timed mips.real_rate row)

HERE = os.path.dirname(os.path.abspath(__file__))
STATUS_CHECK = os.path.join(HERE, "..", "..", "common", "status_check.py")
CANARY = "ZZUGCANARY7731"
LINE_BPS, LINE_KBPS, FPS, IDLE = 155520000, 1244160, 8000, 5
STALL_US, FULL_PM = 20000000, 50
BUCKET_US, LOADED_PM, SPREAD_PM, MIN_BUCKETS = 1000000, 850, 50, 3
LIVE = os.path.join(HERE, "fixtures", "US_GRANT_live_r639_20261009.txt")
FIELDS = ("ctrl", "txtpcnt", "txttcnt", "txticnt", "txtcnt", "txtbcntl")
M32 = 0xffffffff

results = {"fail": 0, "n": 0}


def check(name, cond, detail=""):
    results["n"] += 1
    if cond:
        print("PASS %s" % name)
    else:
        results["fail"] += 1
        print("FAIL %s %s" % (name, str(detail)[:900]))


def broken(msg):
    print("BROKEN PROBE: " + msg)
    sys.exit(2)


_QPIN = []


def strace_qemu():
    """The qemu-mips-static of the TRACED runs (`qemu -strace`): port_scoping/scripts/qemu_strace_pin.sh's pinned 8.2.2. Arch's qemu
    11.1.2 crashes inside its own syscall tracer and the traced program then hangs until the timeout (r682's bless: mips.real_rate
    'served 14' then 60.06 s, mips.readonly with it). Found by walking up from this file, so a mutant copy under build/scratch finds
    it too; missing or unverified = BROKEN PROBE, never the host's qemu in its place. The untraced runs keep --qemu."""
    if not _QPIN:
        d = os.path.dirname(os.path.realpath(__file__)); pin = None
        while True:
            c = os.path.join(d, "port_scoping", "scripts", "qemu_strace_pin.sh")
            if os.path.isfile(c):
                pin = c; break
            up = os.path.dirname(d)
            if up == d: break
            d = up
        if not pin:
            broken("no port_scoping/scripts/qemu_strace_pin.sh above %s: the traced runs need the pinned qemu" % __file__)
        r = subprocess.run([pin, "--path"], capture_output=True, text=True)
        if r.returncode != 0 or not os.access(r.stdout.strip(), os.X_OK):
            broken("the traced runs need the pinned qemu: run port_scoping/scripts/qemu_strace_pin.sh (%s)" % r.stderr.strip()[:200])
        _QPIN.append(r.stdout.strip())
    return _QPIN[0]


def rnd(a, b):
    return (a + b // 2) // b if b else 0


# ------------------------------------------------------------------------------------------------ the independent model
def series(start, steps):
    """start = dict of counters (+ t); steps = [(dt_us, {field: delta}), ...] -> the samples [(t_us, dict)]"""
    t = start.get("t", 1000000)
    cur = {f: start.get(f, 0) & M32 for f in FIELDS}
    cur["ctrl"] = start.get("ctrl", 1)
    out = [(t, dict(cur))]
    for dt, d in steps:
        t += dt
        for f in FIELDS[1:]:
            cur[f] = (cur[f] + d.get(f, 0)) & M32
        if "ctrl" in d:
            cur["ctrl"] = d["ctrl"]
        out.append((t, dict(cur)))
    return out


def model(samples, window_ms, s0=5, s1=5, signal_at=None, ids=None, split=True, lost=(0, 0)):
    """what us_grant must print for these samples: the sampling loop of us_grant.c main() and ug_core.c's rules, re-written.
    lost: gtc_alarm's allocations_lost at the window's start and end (None = no gtc_alarm view)"""
    t0 = samples[0][0]
    deadline = t0 + window_ms * 1000
    errs, used = set(), 0
    iv = []
    prev_t, prev = samples[0]
    i, stop = 1, False
    while True:
        if stop:
            errs.add("interrupted")
            break
        if prev_t >= deadline:
            break
        if i >= len(samples):
            errs.add("octrlg_lost")
            break
        t, cur = samples[i]
        iv.append((t - prev_t, prev, cur))
        if signal_at is not None and i == signal_at:
            stop = True
        prev_t, prev = t, cur
        i += 1
    used = i
    acc = dict(valid=0, full=0, stalled=0, implausible=0, off=0, grant=0, data=0, idle=0, allocs=0, dt=0, kb=[])
    buckets, opn, gap, seen = [], None, False, 0
    for dt, p, c in iv:
        if dt == 0:
            continue
        start, seen = seen, seen + dt
        if not (p["ctrl"] & 1) or not (c["ctrl"] & 1):
            acc["off"] += 1
            opn, gap = None, True
            continue
        if dt > STALL_US:
            acc["stalled"] += 1
            opn, gap = None, True
            continue
        g = (c["txtcnt"] - p["txtcnt"]) & M32
        da = (c["txtbcntl"] - p["txtbcntl"]) & M32
        idl = ((c["txticnt"] - p["txticnt"]) & M32) * IDLE
        al = (c["txttcnt"] - p["txttcnt"]) & M32
        lim = LINE_BPS * dt // 1000000
        lim += lim // 50 + 1024
        if g > lim or idl > g + 1024 or da > g + 1024:
            acc["implausible"] += 1
            opn, gap = None, True
            continue
        acc["valid"] += 1
        acc["grant"] += g
        acc["data"] += da
        acc["idle"] += idl
        acc["allocs"] += al
        acc["dt"] += dt
        acc["kb"].append(rnd(g * 8000, dt))
        if g and idl * 1000 <= FULL_PM * g:
            acc["full"] += 1
        if opn is None:
            opn = dict(g=0, d=0, i=0, dt=0, start=start, gap=gap)
        opn["g"] += g
        opn["d"] += da
        opn["i"] += idl
        opn["dt"] += dt
        if opn["dt"] >= BUCKET_US:
            buckets.append(opn)
            opn, gap = None, False
    loaded = [b["g"] > 0 and b["d"] * 1000 >= LOADED_PM * b["g"] for b in buckets]
    best = None                                   # (count, grant, dt, first, mn, mx, data, idle)
    for i in range(len(buckets)):
        if not loaded[i]:
            continue
        cnt = g = dt = da = idl = 0
        mn = mx = None
        for j in range(i, len(buckets)):
            b = buckets[j]
            k = rnd(b["g"] * 8000, b["dt"])
            if not loaded[j] or (j > i and b["gap"]):
                break
            nmn, nmx = min(k, mn if mn is not None else k), max(k, mx if mx is not None else k)
            if (nmx - nmn) * 1000 > SPREAD_PM * nmx:
                break
            mn, mx = nmn, nmx
            cnt, g, dt, da, idl = cnt + 1, g + b["g"], dt + b["dt"], da + b["d"], idl + b["i"]
        if best is None or cnt > best[0] or (cnt == best[0] and g * best[2] > best[1] * dt):
            best = (cnt, g, dt, i, mn, mx, da, idl)
    plateau = best if best and best[0] >= MIN_BUCKETS else None
    o5 = s0 == 5 and s1 == 5
    have = acc["valid"] > 0 and acc["dt"] > 0
    gk = rnd(acc["grant"] * 8000, acc["dt"]) if have else None
    load = None
    if o5 and acc["valid"] and not acc["off"]:
        if not acc["grant"]:
            load = "none"
        elif plateau:
            load = "capped"
        elif any(loaded):
            load = "loaded"
        else:
            load = "idle"
    # W1437 SO: the allocations the module refused during the window — any while loaded: "refused", no OLT cap measured
    la = lost[1] - lost[0] if lost is not None and lost[1] >= lost[0] else None
    if la is None:
        errs.add("no_lost")
    if load in ("capped", "loaded") and la:
        load = "refused"
    out = {
        "intervals": {"valid": acc["valid"], "full": acc["full"], "stalled": acc["stalled"], "implausible": acc["implausible"]},
        "elapsed_ms": rnd(samples[used - 1][0] - t0, 1000), "measured_ms": rnd(acc["dt"], 1000),
        "ploam_state": {"start": s0 if s0 >= 0 else None, "end": s1 if s1 >= 0 else None}, "o5": o5, "load": load,
        "grant_kbps": gk,
        "buckets": {"count": len(buckets), "loaded": sum(loaded)},
        "cap_kbps": rnd(plateau[1] * 8000, plateau[2]) if (o5 and load and plateau and load != "refused") else None,
        "lost_allocs": la,
        "plateau": None if not plateau else {
            "kbps": rnd(plateau[1] * 8000, plateau[2]), "min_kbps": plateau[4], "max_kbps": plateau[5],
            "spread_pm": rnd((plateau[5] - plateau[4]) * 1000, plateau[5]), "buckets": plateau[0], "ms": rnd(plateau[2], 1000),
            "start_ms": rnd(buckets[plateau[3]]["start"], 1000),
            "data_kbps": rnd(plateau[6] * 8000, plateau[2]), "data_pm": rnd(plateau[6] * 1000, plateau[1]),
            "idle_pm": rnd(plateau[7] * 1000, plateau[1])},
        "data_kbps": rnd(acc["data"] * 8000, acc["dt"]) if have else None,
        "idle_kbps": rnd(acc["idle"] * 8000, acc["dt"]) if have else None,
        "idle_pm": rnd(acc["idle"] * 1000, acc["grant"]) if have and acc["grant"] else None,
        "data_pm": rnd(acc["data"] * 1000, acc["grant"]) if have and acc["grant"] else None,
        "line_pm": rnd(gk * 1000, LINE_KBPS) if have else None,
        "bytes_per_125us": rnd(acc["grant"] * 1000000, acc["dt"] * FPS) if have else None,
        "allocs_per_s": rnd(acc["allocs"] * 1000000, acc["dt"]) if have else None,
        "allocs_per_125us_pm": rnd(acc["allocs"] * 10 ** 9, acc["dt"] * FPS) if have else None,
        "bytes_per_alloc": rnd(acc["grant"], acc["allocs"]) if have and acc["allocs"] else None,
        "spread_kbps": {"min": min(acc["kb"]), "max": max(acc["kb"])} if have else None,
    }
    if acc["stalled"]:
        errs.add("stalled")
    if acc["implausible"]:
        errs.add("implausible")
    if acc["off"]:
        errs.add("octrlg_off")
    if not acc["valid"]:
        errs.add("too_short")
    if (s0 >= 0 or s1 >= 0) and not o5:
        errs.add("not_o5")
    if not split:
        ids = None
    if s0 < 0 or s1 < 0:
        errs.add("no_status")
    if ids is None:
        if split:
            errs.add("no_split")
        out["split"], out["alloc_ids"] = None, []
    else:
        tot = sum(b for _, _, _, _, b in ids)
        out["split"] = "tcont_grant"
        out["alloc_ids"] = []
        for al, sl, om, hi, by in ids:
            sh = rnd(by * 1000, tot) if tot else None
            out["alloc_ids"].append({"alloc": al, "slot": sl if sl < 32 else None, "omcc": bool(om), "hits": hi,
                                     "bytes_per_hit": rnd(by, hi), "share_pm": sh,
                                     "est_kbps": rnd(gk * sh, 1000) if (tot and have and o5) else None})
    order = ["no_octrlg", "octrlg_inactive", "parse", "octrlg_off", "no_status", "not_o5", "stalled", "implausible",
             "interrupted", "no_split", "split_parse", "octrlg_lost", "too_short", "no_lost"]
    out["errors"] = [e for e in order if e in errs]
    return out, used


# ------------------------------------------------------------------------------------------------ the sandbox runs
IDS = [(517, 0, 0, 44, 419849), (13, 31, 1, 44, 2508)]


def octrlg_text(t, c, extra=""):
    """the shape of our octrlg_dump ("%-14s = 0x%08x"), the sandbox clock line first, a canary line last"""
    rows = [("ctrl", c["ctrl"]), ("cfg0", 0x040402aa), ("cfg1", 0xfff), ("dctrl", 1)] + \
           [(f, c[f]) for f in ("txtpcnt", "txttcnt", "txticnt", "txtcnt", "txtbcntl")] + \
           [("txtbcnth", 0), ("txbcntl", 0x010610e2), ("tcreq", 0x08152528), ("tcstate", 0x7f050000), ("irnicr", 0x00200008)]
    s = "t_us=%d\n" % t + "".join("%-14s = 0x%08x\n" % r for r in rows)
    return s + "password       = %s\n" % CANARY + extra


def write_case(root, samples, s0=5, s1=5, ids=IDS, signal_at=None, inactive=False, lost=(0, 0)):
    shutil.rmtree(root, ignore_errors=True)
    os.makedirs(os.path.join(root, "sbx"))
    if lost is not None:            # gtc_alarm's shape around the one line read (W1437 SO), a canary in it
        for n, v in enumerate(lost):
            open(os.path.join(root, "sbx", "gtc_alarm.%d" % n), "w").write(
                "alarm=0\nbwm_early_cur=3\nstart_offset_enable=0\nstart_offset_mode=auto\nstart_offset_bytes=0\n"
                "allocations_lost=%d\nstart_offset_streak=0\nnote=%s\n" % (v, CANARY))
    for i, (t, c) in enumerate(samples):
        extra = "signal=15\n" if signal_at == i else ""
        txt = "octrlg not activated\n" if (inactive and i == 0) else octrlg_text(t, dict(c), extra)
        open(os.path.join(root, "sbx", "octrlg.%d" % i), "w").write(txt)
    for n, s in ((0, s0), (1, s1)):
        if s is not None and s >= 0:
            open(os.path.join(root, "sbx", "status.%d" % n), "w").write(
                "spinlocks\nPLOAM[0]\ncurrent state = %d\nprevious state = 4\nloid %s\n" % (s, CANARY))
    if ids is not None:
        open(os.path.join(root, "sbx", "tcont_grant"), "w").write(
            "samples=64\nwindow_ns=1\nids=%d\n" % len(ids) + "".join(
                "alloc=%d slot=%d omcc=%d hits=%d bytes=%d bytes_per_s=1 idx_mask=0x1 flags_or=0x0 note=%s\n" % (r + (CANARY,))
                for r in ids))


def qenv(extra=None):
    e = dict(os.environ)
    e.setdefault("QEMU_CPU", "34Kf")
    e.update(extra or {})
    return e


def run_sbx(a, root, *args):
    p = subprocess.run([shutil.which(a.qemu), a.sbx] + list(args), cwd=root, capture_output=True, text=True, timeout=120,
                       env=qenv())
    try:
        return json.loads(p.stdout), p
    except ValueError:
        return None, p


def sec(d):
    return (d or {}).get("us_grant") or {}


def compare(name, d, want):
    s = sec(d)
    bad = {k: (s.get(k, "<absent>"), v) for k, v in want.items() if s.get(k, "<absent>") != v}
    check(name, d is not None and not bad, bad or "no document")


DOCS = []


def scenario(a, name, samples, window_ms=3000, s0=5, s1=5, ids=IDS, signal_at=None, rc=0, args=(), lost=(0, 0)):
    root = os.path.join(a.work, "sbx_" + name)
    write_case(root, samples, s0, s1, ids, signal_at, lost=lost)
    want, used = model(samples, window_ms, s0 if s0 is not None else -1, s1 if s1 is not None else -1, signal_at, ids,
                       split="--no-split" not in args, lost=lost)
    d, p = run_sbx(a, root, "--window", str(window_ms), *args)
    compare("sbx.%s" % name, d, want)
    check("sbx.%s.rc" % name, p.returncode == rc, (p.returncode, p.stderr[-300:]))
    if d is not None:
        DOCS.append(("sbx." + name, p.stdout))
    return d, want, used


def full(n, dt=200000, g=10000000, da=9600000, idl=40000, al=3200):
    return [(dt, {"txtcnt": g, "txtbcntl": da, "txticnt": idl, "txttcnt": al, "txtpcnt": 100})] * n


def g_sbx(a):
    # a 400 Mbit/s cap, the line full (the unit test's numbers, recomputed by the model)
    d, want, _ = scenario(a, "full_400", series({}, full(16)))
    check("sbx.full_400.values", sec(d).get("cap_kbps") == 400000 and sec(d).get("load") == "capped", sec(d))
    # irregular sampling: dt 150..260 ms and a rate that changes with it — the measured clock decides every rate
    steps = []
    for k in range(25):
        dt = (150, 260, 180, 230, 205)[k % 5] * 1000
        steps.append((dt, {"txtcnt": 30 * dt, "txtbcntl": 29 * dt, "txticnt": dt // 10, "txttcnt": dt // 60}))
    d, want, used = scenario(a, "irregular", series({}, steps))
    check("sbx.irregular.not_nominal", sec(d).get("grant_kbps") == 240000 and used < 26, (sec(d).get("grant_kbps"), used))
    # a 32-bit wrap of every counter in the middle of the window
    scenario(a, "wrap", series({"txtcnt": M32 - 30000000, "txtbcntl": M32 - 25000000, "txticnt": M32 - 1000,
                                "txttcnt": M32 - 5000, "txtpcnt": M32 - 10}, full(16)))
    # Wacke's idle ONU (W769 §3.4)
    scenario(a, "idle", series({}, full(16, g=3744000, da=600, idl=716800, al=803)))
    # partial: 7 full intervals, 8 idle ones
    scenario(a, "partial", series({}, full(7, g=7500000, da=7400000, idl=0, al=1600) +
                                  full(9, g=2500000, da=0, idl=500000, al=1600)))
    # a 25 s stall in the middle (dropped), a counter reset (dropped), OCTRLG switched off for one sample
    st = full(5) + [(25000000, {"txtcnt": 10000000})] + full(3)
    scenario(a, "stall", series({}, st), window_ms=20000)
    rs = full(4) + [(200000, {"txtcnt": (M32 - 2000000000)})] + full(12)
    scenario(a, "reset", series({}, rs))
    off = full(4) + [(200000, {"ctrl": 0})] + [(200000, {"ctrl": 1})] + full(12)
    scenario(a, "octrlg_off", series({}, off))
    # the view vanishes after sample 5 (window not reached): octrlg_lost, the 5 intervals before it kept
    d, _, _ = scenario(a, "vanish", series({}, full(16))[:6])
    check("sbx.vanish.kept", sec(d).get("intervals", {}).get("valid") == 5 and "octrlg_lost" in sec(d).get("errors", []), sec(d))
    # SIGTERM raised by the program itself after reading sample 6: the window ends, the document is printed
    d, _, _ = scenario(a, "signal", series({}, full(16)), signal_at=6)
    check("sbx.signal.interrupted", "interrupted" in sec(d).get("errors", []) and sec(d).get("intervals", {}).get("valid") == 6,
          sec(d))
    # the PLOAM state: left O5, unknown; no tcont_grant
    scenario(a, "left_o5", series({}, full(16)), s1=2)
    scenario(a, "no_status", series({}, full(16)), s0=None, s1=None)
    scenario(a, "no_split", series({}, full(16)), ids=None)
    d, _, _ = scenario(a, "no_split_flag", series({}, full(16)), args=("--no-split",))   # the file exists: never read
    check("sbx.no_split_flag.unread", sec(d).get("split") is None and sec(d).get("alloc_ids") == [], sec(d))
    # W1437 SO: grants the module refused during the 400 Mbit/s plateau — "refused", no cap, the count; idle stays idle; no
    # gtc_alarm view (an older driver) or a count that went back (an interval reset): no_lost, the verdict as before
    d, _, _ = scenario(a, "refused_400", series({}, full(16)), lost=(1000, 5200))
    check("sbx.refused_400.values", sec(d).get("load") == "refused" and sec(d).get("cap_kbps") is None and
          sec(d).get("lost_allocs") == 4200 and (sec(d).get("plateau") or {}).get("kbps") == 400000, sec(d))
    scenario(a, "refused_idle", series({}, full(16, g=3744000, da=600, idl=716800, al=803)), lost=(10, 99))
    d, _, _ = scenario(a, "no_lost", series({}, full(16)), lost=None)
    check("sbx.no_lost.values", sec(d).get("load") == "capped" and sec(d).get("lost_allocs") is None and
          "no_lost" in sec(d).get("errors", []), sec(d))
    scenario(a, "lost_back", series({}, full(16)), lost=(5000, 10))
    g_live(a)
    # "octrlg not activated": rc 2, the document says why
    root = os.path.join(a.work, "sbx_inactive")
    write_case(root, series({}, full(3)), inactive=True)
    d, p = run_sbx(a, root)
    check("sbx.inactive", p.returncode == 2 and sec(d).get("errors") == ["octrlg_inactive"] and sec(d).get("grant_kbps") is None
          and sec(d).get("split") is None, (p.returncode, sec(d)))
    # no canary anywhere in any document (they are in every input file)
    leaks = [n for n, txt in DOCS if CANARY in txt]
    check("sbx.no_echo", DOCS and not leaks, leaks)


# ------------------------------------------------------------------------------------------------ the live MEO capture
def live_sections():
    """fixtures/US_GRANT_live_r639_20261009.txt (the live unit r639 on MEO, octrlg each ~1 s, read-only; W769 §3.6) ->
    {section: [(t_us, counters)]}; the capture has no txtpcnt line (not needed by any rule): 0"""
    out, sec_, cur = {}, None, None
    for l in open(LIVE):
        l = l.strip()
        if l.startswith("## "):
            sec_ = l[3:].strip()
            out[sec_] = []
            continue
        m = re.match(r"^T ([0-9.]+)$", l)
        if m:
            cur = {"ctrl": 1, "txtpcnt": 0}
            out[sec_].append((int(round(float(m.group(1)) * 1e6)), cur))
            continue
        m = re.match(r"^(\w+)\s+= 0x([0-9a-f]+)$", l)
        if m and cur is not None:
            cur[m.group(1)] = int(m.group(2), 16)
    return out


def g_live(a):
    if not os.path.isfile(LIVE):
        broken("the live fixture %s is missing" % LIVE)
    secs = live_sections()
    sp, idle = secs.get("speedtest", []), secs.get("idle", [])
    if len(sp) < 60 or len(idle) < 8 or any(set(c) < set(FIELDS) for _, c in sp + idle):
        broken("the live fixture does not have its shape (speedtest %d, idle %d samples)" % (len(sp), len(idle)))
    # the idle baseline (household traffic, 127-318 Mbit/s granted, data 554-786 per mille): NOT a cap
    d, want, _ = scenario(a, "live_idle", idle, window_ms=9000)
    check("sbx.live_idle.no_cap", sec(d).get("cap_kbps") is None and sec(d).get("plateau") is None and
          sec(d).get("load") in ("idle", "loaded"), sec(d))
    # the speed test (user-measured upload 401 Mbit/s): a 20 s window from 3 s before the ramp must find the ~505 Mbit/s cap,
    # though the 5 % FULL rule accepts only 3 of its intervals
    t_ramp = [t for t, c in sp if abs(t - 3434880000) < 20000]
    i0 = [k for k, (t, _) in enumerate(sp) if t <= (t_ramp[0] if t_ramp else 0) - 3000000][-1]
    d, want, _ = scenario(a, "live_speedtest", sp[i0:], window_ms=20000)
    s = sec(d)
    check("sbx.live_speedtest.cap", s.get("load") == "capped" and 498000 <= (s.get("cap_kbps") or 0) <= 510000 and
          (s.get("plateau") or {}).get("buckets", 0) >= 12 and (s.get("plateau") or {}).get("spread_pm", 999) <= 30 and
          s.get("intervals", {}).get("full") == 3, s)
    # every 20 s window sliding over the speed test: a cap is either the ~505 plateau or nothing (never the download
    # phase, the ramp or household traffic); each window's whole document equals the model's
    caps = []
    for i in range(0, len(sp) - 5, 4):
        d, want, _ = scenario(a, "live_slide_%02d" % i, sp[i:], window_ms=20000)
        c = sec(d).get("cap_kbps")
        caps.append(c)
        if c is not None and not 498000 <= c <= 510000:
            check("sbx.live_slide.band", False, (i, c))
            return
    check("sbx.live_slide.band", any(caps) and None in caps, caps)


# ------------------------------------------------------------------------------------------------ the real program
def strace_lines(err):
    return [l for l in err.splitlines() if re.match(r"^\d+ \w+\(", l)]


class Writer(threading.Thread):
    """serves <prefix>/proc/driver/onu/octrlg ON DEMAND at RATE bytes/s (W858). The path is a FIFO: each time the program
    opens it, this thread's blocking open() returns, the counters are computed from time.monotonic() AT THAT MOMENT and
    written, a NEW FIFO is renamed over the path, and only then is the served one's write end closed (the program reads it to
    EOF). So a read sees the counters of the moment it was served, like the driver's /proc view, which formats at read time,
    and every read gets exactly one sample: the program cannot open the path again before that EOF, by then the path names the
    next FIFO, and this thread is already blocked opening it. The file this replaced was rewritten every 20 ms by a sleeping
    thread: a read saw counters 0-20 ms old (more when the thread was late), which alone moved a 1-s bucket's rate by up to
    ~40 per mille — spread_pm 37 measured on a quiet host, the plateau rule's limit is 50 (W858).
    WHY A FRESH FIFO PER SAMPLE (W1258): from W858 to W1257 the thread reused ONE FIFO and, after each sample, waited for the
    reader's close (inotify IN_CLOSE_NOWRITE) before opening it again. The kernel queues that event in __fput BEFORE the
    pipe's release drops its reader, so the woken thread could open the FIFO while the program's closed file still counted as
    a reader: the next sample went into a pipe nobody would read, no further close event came, and the program's next open
    blocked until the 60-s timeout (mips.real_rate + mips.readonly FAILED: r682's bless three times). Measured (W1258,
    2026-11-13): at every hang the server waited for a close with served = k and k-1 close events, the program sat in
    wait_for_partner on its k-th open, and no process held the FIFO; it hung in 4 of 4 runs beside 14 busy loops on the run's
    CPUs (no recorder, no other row) and in 2 of 3 runs of the bless's runner with the rows it runs beside; it passed alone.
    This version: 8 of 8 beside 14 loops, 6 of 6 beside 28. When the release came first, the write got EPIPE instead — the
    "stray opener" W1257 handled (INFERENCE: the same race; fsrec recorded no other process opening the FIFO). Nothing here
    waits on another process's close any more.
    A sample whose write gets EPIPE (its opener left before it: a process that opens the FIFO O_NONBLOCK, as `grep -r` does to
    skip it) is dropped (not counted in `served`, counted in `dropped`) and the next FIFO is served. Any other exception is
    kept in `error`, and g_mips reports it as BROKEN PROBE — a dead server measured nothing, it is never the program's FAIL.
    LIMIT: a stray process that opens the FIFO for reading at the moment the program does shares that one sample with it; the
    program may then read an empty view (a stray that reads takes it). Nothing in the suites does: W1258 measured none."""
    RATE = 25000000

    def __init__(self, path):
        super().__init__(daemon=True)
        self.path, self.stop, self.t0, self.served, self.dropped, self.error = path, False, time.monotonic(), [], 0, None
        self.phase = "init"                             # where the thread is, for a hang's report (hang_state)
        if os.path.lexists(path):
            os.unlink(path)
        os.mkfifo(path, 0o644)

    def text(self):
        dt = time.monotonic() - self.t0
        g = int(self.RATE * dt)
        c = {"ctrl": 1, "txtpcnt": int(dt * 1000) & M32, "txttcnt": int(dt * 16000) & M32, "txticnt": 0,
             "txtcnt": g & M32, "txtbcntl": int(g * 0.97) & M32}
        return "".join("%-14s = 0x%08x\n" % (f, c[f]) for f in FIELDS)

    def next_fifo(self):
        """a new FIFO at the path, atomically (the served one stays open, unnamed, until its write end is closed)"""
        tmp = self.path + ".next"
        if os.path.lexists(tmp):
            os.unlink(tmp)
        os.mkfifo(tmp, 0o644)
        os.rename(tmp, self.path)

    def run(self):
        try:
            self.serve()
        except Exception as e:                          # kept for g_mips: a dead server is a BROKEN PROBE, never a FAIL
            self.error = "%s: %s" % (type(e).__name__, e)

    def serve(self):
        while not self.stop:
            self.phase = "open"
            fd = os.open(self.path, os.O_WRONLY)       # blocks until the program (or end()) opens this FIFO for reading
            if self.stop:
                os.close(fd)
                break
            self.phase = "write"
            try:
                os.write(fd, self.text().encode())
                self.served.append(time.monotonic())
            except BrokenPipeError:                    # the opener left before the sample: not a read
                self.dropped += 1
            self.next_fifo()                           # BEFORE the close: the reader's EOF comes after the path moved on
            os.close(fd)

    def holders(self):
        """every process holding the FIFO now at the path open: (pid, comm, open flags octal, command line)"""
        try:
            st = os.stat(self.path)
        except OSError:
            return []
        out = []
        for pid in (x for x in os.listdir("/proc") if x.isdigit()):
            try:
                fds = os.listdir("/proc/%s/fd" % pid)
            except OSError:
                continue
            for fd in fds:
                try:
                    s = os.stat("/proc/%s/fd/%s" % (pid, fd))
                    if (s.st_ino, s.st_dev) != (st.st_ino, st.st_dev):
                        continue
                    comm = open("/proc/%s/comm" % pid).read().strip()
                    fl = re.search(r"flags:\s*(\d+)", open("/proc/%s/fdinfo/%s" % (pid, fd)).read())
                    cmd = open("/proc/%s/cmdline" % pid, "rb").read().replace(b"\0", b" ").decode(errors="replace")[:160]
                    out.append((int(pid), comm, fl.group(1) if fl else "?", cmd))
                except OSError:
                    continue
        return out

    def end(self):
        """stop: release the thread's blocked open() (a non-blocking reader on the FIFO now at the path) until it has ended"""
        self.stop = True
        t_end = time.monotonic() + 5
        while self.is_alive() and time.monotonic() < t_end:
            try:
                fd = os.open(self.path, os.O_RDONLY | os.O_NONBLOCK)
                time.sleep(0.05)
                os.close(fd)
            except OSError:
                time.sleep(0.05)
        self.join(0.1)


REAL_WINDOW_MS, REAL_TOL, REAL_VALID_MIN, REAL_VALID_MAX = 4000, 0.06, 15, 22


def real_rate_row(s, rc, wall, wq_ms, served, tail):
    """W858: mips.real_rate. The bounds are the ones the row always had (rate and cap within 6 %, "capped", 15-22 valid
    intervals of the 4-s window, rc 0, O5, the window not cut short). What a starved host can move, and how much at most:
      · a sample's counters vs the clock the program takes after reading them: late by at most the chain's run-queue wait
        W (Writer -> program) -> a rate over the window is off by at most W / window, a 1-s bucket's by 2W / 1 s, the
        spread of two buckets by 4W / 1 s;
      · the intervals: each is a sleep plus the program's work plus its run-queue wait -> the MEAN interval with W taken
        off must stay within window / 15.
    Raw within every bound = PASS; within them only with W taken off = BROKEN PROBE (host starved); else FAIL. rc, O5, the
    upper interval bound, the window length and the document are not timing: they FAIL at any load."""
    want = Writer.RATE * 8 // 1000
    g, cap = s.get("grant_kbps") or 0, s.get("cap_kbps") or 0
    iv = s.get("intervals", {}).get("valid", 0)
    plat = s.get("plateau") or {}
    fixed = rc == 0 and s.get("o5") is True and iv <= REAL_VALID_MAX and wall >= 3.9 and served >= 4
    raw = (fixed and abs(g - want) <= want * REAL_TOL and abs(cap - want) <= want * REAL_TOL and s.get("load") == "capped"
           and iv >= REAL_VALID_MIN)
    W = wq_ms / 1000.0
    win = REAL_WINDOW_MS / 1000.0
    span = (s.get("elapsed_ms") or REAL_WINDOW_MS) / 1000.0

    def rate_ok(v, over_s):                    # the deviation a lag of W can cause over `over_s` seconds, taken off
        return over_s > 0 and abs(v - want) <= want * (REAL_TOL + W / over_s)
    # not "capped": its spread rule (50 per mille) could have been crossed only by a lag of 4W / 1 s >= 50 per mille
    capped_ok = s.get("load") == "capped" or (s.get("load") == "loaded" and 4.0 * W >= 0.050)
    cap_ok = rate_ok(cap, (plat.get("ms") or 0) / 1000.0) if s.get("load") == "capped" else capped_ok
    corr = fixed and rate_ok(g, span) and cap_ok and capped_ok and iv > 0 and (win - W) / iv <= win / REAL_VALID_MIN
    v = HS.verdict(raw, corr)
    detail = (rc, g, want, cap, s.get("load"), plat.get("spread_pm"), s.get("intervals"), round(wall, 2),
              "run-queue wait %.0f ms" % wq_ms, "served %d" % served, tail)
    if v == "BROKEN":
        results["broken"] = results.get("broken", 0) + 1
        print("BRKN mips.real_rate BROKEN PROBE (host starved: %s)" % (detail,))
        HS.note_starved("mips.real_rate", str(detail))
    else:
        check("mips.real_rate", v == "PASS", detail)
    print("     mips.real_rate numbers: %s" % (detail,))


def hang_state(pid, w):
    """a timed-out real run: the octrlg server's phase, every holder of the FIFO, each program thread's state + wchan"""
    th = []
    for t in sorted(os.listdir("/proc/%d/task" % pid) if os.path.isdir("/proc/%d/task" % pid) else []):
        try:
            st = open("/proc/%d/task/%s/stat" % (pid, t)).read().rsplit(")", 1)[1].split()[0]
            wc = open("/proc/%d/task/%s/wchan" % (pid, t)).read().strip()
            th.append("%s:%s:%s" % (t, st, wc))
        except OSError:
            continue
    return {"server": w.phase, "served": len(w.served), "dropped": w.dropped, "fifo_holders": w.holders(),
            "program_threads": th}


def g_mips(a):
    q = shutil.which(a.qemu)
    empty = os.path.join(a.work, "mips_empty")
    os.makedirs(empty, exist_ok=True)
    # no view: rc 2, document printed, read-only by strace
    p = subprocess.run([strace_qemu(), "-strace", a.mips, "--window", "3000"], capture_output=True, text=True, timeout=60,
                       env=qenv({"QEMU_LD_PREFIX": empty}))
    try:
        d = json.loads(p.stdout)
    except ValueError:
        d = None
    check("mips.no_view", p.returncode == 2 and sec(d).get("errors") == ["no_octrlg", "no_status"], (p.returncode, sec(d)))
    # the real clock + sleep + reads against a moving octrlg (QEMU_LD_PREFIX serves /proc/driver/onu/* from files)
    pre = os.path.join(a.work, "mips_root")
    onu = os.path.join(pre, "proc", "driver", "onu")
    shutil.rmtree(pre, ignore_errors=True)
    os.makedirs(onu)
    open(os.path.join(onu, "status"), "w").write("PLOAM[0]\ncurrent state = 5\nprevious state = 4\n")
    open(os.path.join(onu, "gtc_alarm"), "w").write("alarm=0\nallocations_lost=6835\nstart_offset_mode=auto\n")
    open(os.path.join(onu, "tcont_grant"), "w").write(
        "samples=64\nalloc=517 slot=0 omcc=0 hits=4 bytes=38052 bytes_per_s=1 idx_mask=0x2 flags_or=0x080\n")
    w = Writer(os.path.join(onu, "octrlg"))
    w.start()
    # W858: a TIMED row, judged by tools/host_starve.py's rule. The run-queue wait of the program (qemu, every thread, max)
    # and of the Writer thread (the two are one chain: the Writer serves, then the program reads and takes its clock) is
    # measured over the run; the row is judged on the raw numbers and again with that wait taken off — PASS / BROKEN PROBE
    # (host starved) / FAIL. A defect (a wrong clock, a wrong sleep, a wrong rate) is time the program RUNS or SLEEPS, never
    # run-queue wait, so it fails at any load.
    m = HS.Meter().add_thread("writer", w.native_id)
    t0 = time.monotonic()
    pr = subprocess.Popen([strace_qemu(), "-strace", a.mips, "--window", "4000"], stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                          text=True, env=qenv({"QEMU_LD_PREFIX": pre}))
    m.add_proc("program", pr.pid, children=True)
    m.start()
    s0 = m.snap()
    hang = None
    try:
        out, err = pr.communicate(timeout=60)
    except subprocess.TimeoutExpired:
        hang = hang_state(pr.pid, w)                   # before the kill: where the program and the octrlg server wait
        pr.kill()
        out, err = pr.communicate()
    wall = time.monotonic() - t0
    m.stop()
    # the run's wait: the last history snap in which the program still had threads (it drops out once reaped)
    wq = max([HS.total(m.waits(s0, h)) for h in m.hist] or [0.0])
    w.end()
    p = subprocess.CompletedProcess(pr.args, pr.returncode, out, err)
    try:
        d = json.loads(p.stdout)
    except ValueError:
        d = None
    s = sec(d)
    if w.error:                                        # the octrlg server died — the program was not measured
        broken("the octrlg FIFO server died during the real run (%s; %d reads served): mips.real_rate and mips.readonly "
               "measured nothing" % (w.error, len(w.served)))
    if w.dropped:
        print("     mips.real_rate: %d sample(s) of the octrlg FIFO had no reader left when written (dropped)" % w.dropped)
    if hang:
        print("HANG mips.real_rate %s" % (hang,))
        print("HANG mips.real_rate the program's last trace lines: %r" % (p.stderr.splitlines()[-3:],))
    real_rate_row(s, p.returncode, wall, wq, len(w.served), p.stderr[-300:] if not d else "")
    sl = strace_lines(p.stderr)
    opens = [l for l in sl if re.search(r" open(at)?\(", l)]
    paths = set(re.findall(r'open(?:at)?\((?:[^,]*,)?"([^"]+)"', " ".join(opens)))
    ok_paths = {"/proc/driver/onu/octrlg", "/proc/driver/onu/status", "/proc/driver/onu/tcont_grant", "/proc/driver/onu/gtc_alarm"}
    rw = [l for l in opens if re.search(r"O_(WRONLY|RDWR|CREAT|TRUNC|APPEND)", l)]
    writes = [l for l in sl if re.search(r" (write|writev|pwrite64|pwritev)\(", l) and not re.search(r" (write|writev)\(1,", l)]
    forbidden = [l for l in sl if re.search(r" (ioctl|unlink|unlinkat|rename|renameat2?|mkdir|mkdirat|ftruncate64|truncate64|"
                                            r"fsync|sync|mount|umount2?|chmod|fchmod|socket|connect)\(", l)]
    shared = [l for l in sl if " mmap" in l and "MAP_SHARED" in l]
    n_octrlg = sum(1 for l in opens if "/proc/driver/onu/octrlg" in l)
    check("mips.readonly", d is not None and paths <= ok_paths and not rw and not writes and not forbidden and not shared and
          n_octrlg >= 4 and len(sl) > 10,
          {"paths": sorted(paths), "rw": rw[:3], "writes": writes[:3], "forbidden": forbidden[:3], "shared": shared[:2],
           "octrlg_reads": n_octrlg})
    if d is not None:
        DOCS.append(("mips.real_rate", p.stdout))
    # W855: --help = the usage on stdout, rc 0
    p = subprocess.run([q, a.mips, "--help"], capture_output=True, text=True, timeout=30, env=qenv({"QEMU_LD_PREFIX": empty}))
    check("mips.help_rc0", p.returncode == 0 and p.stdout.startswith("usage: us_grant") and not p.stderr, (p.returncode, p.stderr[:100]))
    # usage
    for args in (["--window", "2999"], ["--window", "20001"], ["--window", "x"], ["--bogus"], ["--window"]):
        p = subprocess.run([q, a.mips] + args, capture_output=True, text=True, timeout=30, env=qenv({"QEMU_LD_PREFIX": empty}))
        check("mips.usage%s" % "_".join([""] + [re.sub(r"\W", "", x) for x in args]), p.returncode == 2 and not p.stdout and
              "usage: us_grant" in p.stderr and ("'%s'" % args[-1]) in p.stderr.split("usage:")[0], (p.returncode, p.stdout[:100], p.stderr[:200]))
    # `omng us_grant`
    if a.omng:
        p = subprocess.run([q, a.omng, "us_grant", "--window", "3000"], capture_output=True, text=True, timeout=60,
                           env=qenv({"QEMU_LD_PREFIX": empty}))
        try:
            d = json.loads(p.stdout)
        except ValueError:
            d = None
        check("mips.omng_dispatch", p.returncode == 2 and d and d.get("tool") == "us_grant", (p.returncode, p.stdout[:200]))


def g_schema(a):
    if not DOCS:
        check("schema.docs", False, "no document to validate")
        return
    for name, txt in DOCS:
        f = os.path.join(a.work, "doc_%s.json" % re.sub(r"\W", "_", name))
        open(f, "w").write(txt)
        p = subprocess.run([sys.executable, STATUS_CHECK, "--tool", "us_grant", "--canary", CANARY, f], capture_output=True,
                           text=True)
        check("schema.%s" % name, p.returncode == 0, p.stdout[-500:])


def json_only(a):
    write_case(os.path.join(a.work, "json"), series({}, full(16)))
    d, p = run_sbx(a, os.path.join(a.work, "json"))
    if d is None or p.returncode != 0:
        broken("the sandbox produced no document: rc %d %s" % (p.returncode, p.stderr[-300:]))
    out = os.path.join(a.status_json, "us_grant")
    os.makedirs(out, exist_ok=True)
    open(os.path.join(out, "us_grant.json"), "w").write(p.stdout)
    open(os.path.join(out, "us_grant.canaries"), "w").write(CANARY + "\n")
    print("ug_sbx: wrote %s" % os.path.join(out, "us_grant.json"))
    return 0


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--sbx", required=True)
    ap.add_argument("--mips")
    ap.add_argument("--omng")
    ap.add_argument("--qemu", required=True)
    ap.add_argument("--work", required=True)
    ap.add_argument("--only", default="")
    ap.add_argument("--json-only", action="store_true")
    ap.add_argument("--status-json")
    a = ap.parse_args()
    for k in ("sbx", "mips", "omng", "work", "status_json"):     # the sandbox runs with cwd = its case directory
        if getattr(a, k):
            setattr(a, k, os.path.abspath(getattr(a, k)))
    if not shutil.which(a.qemu):
        broken("qemu %s not found" % a.qemu)
    for f in [a.sbx] + ([a.mips] if a.mips else []):
        if not os.path.isfile(f):
            broken("%s missing" % f)
    os.makedirs(a.work, exist_ok=True)
    if a.json_only:
        if not a.status_json:
            broken("--json-only needs --status-json")
        return json_only(a)
    only = set(x for x in a.only.split(",") if x)
    if not only or "sbx" in only:
        g_sbx(a)
    if (not only or "mips" in only):
        if not a.mips:
            broken("--mips missing")
        g_mips(a)
    if not only or "schema" in only:
        g_schema(a)
    print("ug_sbx: %d checks, %d failed%s" % (results["n"], results["fail"],
          ", %d BROKEN PROBE (host starved)" % results["broken"] if results.get("broken") else ""))
    return HS.end_rc(results["fail"], results.get("broken", 0))


if __name__ == "__main__":
    sys.exit(main())
