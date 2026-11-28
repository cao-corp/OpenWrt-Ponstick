#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""mem_budget_check.py — the unit's memory budget has ONE set of numbers (TASKS #636 W832, TASKS #643 W857).

    mem_budget_check.py [--header src/common/omng_mem.h] [--yield-header src/common/omng_yield.h] [--pon-watch <pon_watch.c>]
    mem_budget_check.py --selftest

src/common/omng_mem.h holds the MemAvailable levels every elastic /tmp writer respects — OMNG_MEM_FLOOR_KB, OMNG_MEM_STEP_KB (the
logger's yield level is the floor + the step, W857), OMNG_MEM_BACK_KB, and the capture's OMNG_MEM_RESERVE_KB; src/common/omng_yield.h
the door through which a program asks the logger for memory (OMNG_YIELD_DIR, OMNG_YIELD_MAGIC, OMNG_YIELD_LOCK); src/omcid/omcid_oltreq.h
the OLT-image capture's files (OMCID_SWDL_CAPTURE_PART / _FILE: while one exists the logger yields at the reserve). The logger,
pon_watch, is its own package (openwrt-build/openwrt/package/gpon/gpon-pon-watch, built alone from its src/ — it includes nothing
of omci-utils-ng), so it carries a DOCUMENTED DUPLICATE: MEM_FLOOR_KB, MEM_STEP_KB, MEM_BACK_KB, MEM_RESERVE_KB, YIELD_DIR,
YIELD_MAGIC, CAPTURE_PART, CAPTURE_FILE and its lock_path default in pon_watch.c — and both sides must define the yield level as floor + step. This check fails when a copy
differs — a change is made in both places or in neither.

pon_watch.c is found in the checkout that holds openwrt-build/ (this tree's parent, or — in a git worktree — the main checkout
of the same repository), unless --pon-watch names it.
rc 0 equal · 1 a value differs (printed) · 2 BROKEN PROBE (a file or a #define missing: never a pass).
--selftest: a copy with each value changed must fail, the real pair must pass (rc 0 only if all hold).
LIMITS: it compares the #define values as written (decimal literals with an optional `u`, string literals); a value set elsewhere
(pon_watch's --mem-yield-kb / uci mem_yield_kb and --yield-dir override them at run time — the user's choice; a test build's
--lock too) is not seen.
"""
import os, re, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
NG = os.path.dirname(HERE)
PAIRS = (("OMNG_MEM_FLOOR_KB", "MEM_FLOOR_KB"), ("OMNG_MEM_STEP_KB", "MEM_STEP_KB"), ("OMNG_MEM_BACK_KB", "MEM_BACK_KB"),
         ("OMNG_MEM_RESERVE_KB", "MEM_RESERVE_KB"))
# string pairs: (omng_yield.h name, pon_watch.c regex capturing the value)
SPAIRS = (("OMNG_YIELD_DIR", r'^\s*#\s*define\s+YIELD_DIR\s+"([^"]*)"'),
          ("OMNG_YIELD_MAGIC", r'^\s*#\s*define\s+YIELD_MAGIC\s+"([^"]*)"'),
          ("OMNG_YIELD_LOCK", r'^static const char \*lock_path = "([^"]*)";'),
          # the OLT-image capture's files (omcid_oltreq.h): while one exists the logger yields at the reserve (W857)
          ("OMCID_SWDL_CAPTURE_PART", r'^\s*#\s*define\s+CAPTURE_PART\s+"([^"]*)"'),
          ("OMCID_SWDL_CAPTURE_FILE", r'^\s*#\s*define\s+CAPTURE_FILE\s+"([^"]*)"'))
# the yield level is floor + step on both sides
YIELD_H = r"^\s*#\s*define\s+OMNG_MEM_YIELD_KB\s+\(\s*OMNG_MEM_FLOOR_KB\s*\+\s*OMNG_MEM_STEP_KB\s*\)"
YIELD_P = r"^\s*#\s*define\s+MEM_YIELD_KB\s+\(\s*MEM_FLOOR_KB\s*\+\s*MEM_STEP_KB\s*\)"
PW_REL = "openwrt-build/openwrt/package/gpon/gpon-pon-watch/src/pon_watch.c"


def pon_watch_default():
    top = os.path.dirname(NG)
    cands = [os.path.join(top, PW_REL)]
    try:
        common = subprocess.run(["git", "-C", top, "rev-parse", "--path-format=absolute", "--git-common-dir"],
                                capture_output=True, text=True).stdout.strip()
        if common:
            cands.append(os.path.join(os.path.dirname(common), PW_REL))
    except OSError:
        pass
    return next((c for c in cands if os.path.isfile(c)), cands[0])


def defines(text, names):
    """{name: int} of `#define NAME <decimal>[u]` (the first definition of each; a pon_watch #ifndef default counts)"""
    out = {}
    for n in names:
        m = re.search(r"^\s*#\s*define\s+%s\s+(\d+)u?\b" % re.escape(n), text, re.M)
        if m:
            out[n] = int(m.group(1))
    return out


def strings(ytext, ptext):
    """({name: value} of omng_yield.h, {name: value} of pon_watch.c) for SPAIRS"""
    y, p = {}, {}
    for n, rx in SPAIRS:
        m = re.search(r'^\s*#\s*define\s+%s\s+"([^"]*)"' % re.escape(n), ytext, re.M)
        if m:
            y[n] = m.group(1)
        m = re.search(rx, ptext, re.M)
        if m:
            p[n] = m.group(1)
    return y, p


def check(htext, ptext, ytext, quiet=False):
    """(rc, lines)"""
    h = defines(htext, [a for a, _ in PAIRS])
    p = defines(ptext, [b for _, b in PAIRS])
    ys, ps = strings(ytext, ptext)
    miss = [a for a, _ in PAIRS if a not in h] + [b for _, b in PAIRS if b not in p]
    miss += ["%s (omng_yield.h / omcid_oltreq.h)" % n for n, _ in SPAIRS if n not in ys] + ["%s's copy (pon_watch.c)" % n for n, _ in SPAIRS if n not in ps]
    if not re.search(YIELD_H, htext, re.M):
        miss.append("OMNG_MEM_YIELD_KB as (OMNG_MEM_FLOOR_KB + OMNG_MEM_STEP_KB)")
    if not re.search(YIELD_P, ptext, re.M):
        miss.append("MEM_YIELD_KB as (MEM_FLOOR_KB + MEM_STEP_KB)")
    if miss:
        return 2, ["mem_budget_check: BROKEN PROBE: no #define for %s" % ", ".join(miss)]
    bad = ["%s %d (omng_mem.h) != %s %d (pon_watch.c)" % (a, h[a], b, p[b]) for a, b in PAIRS if h[a] != p[b]]
    bad += ["%s \"%s\" (omci-utils-ng) != \"%s\" (pon_watch.c)" % (n, ys[n], ps[n]) for n, _ in SPAIRS if ys[n] != ps[n]]
    if bad:
        return 1, ["mem_budget_check: DIFFERS: " + x for x in bad]
    return 0, ["mem_budget_check: equal — floor %d kB, step %d kB (yield %d kB), back %d kB, reserve %d kB; the door %s (%s, lock "
               "%s); the capture %s / %s — in omng_mem.h / omng_yield.h / omcid_oltreq.h and pon_watch.c" % (
               h["OMNG_MEM_FLOOR_KB"], h["OMNG_MEM_STEP_KB"], h["OMNG_MEM_FLOOR_KB"] + h["OMNG_MEM_STEP_KB"], h["OMNG_MEM_BACK_KB"],
               h["OMNG_MEM_RESERVE_KB"], ys["OMNG_YIELD_DIR"], ys["OMNG_YIELD_MAGIC"], ys["OMNG_YIELD_LOCK"],
               ys["OMCID_SWDL_CAPTURE_PART"], ys["OMCID_SWDL_CAPTURE_FILE"])]


def selftest(hpath, ppath, ypaths):
    ht, pt, yt = open(hpath).read(), open(ppath).read(), "".join(open(y).read() for y in ypaths)
    ok = check(ht, pt, yt)[0] == 0
    print("%s  the real pair passes" % ("PASS" if ok else "FAIL"))
    for a, b in PAIRS:
        for side, text, name in (("header", ht, a), ("pon_watch", pt, b)):
            m = re.search(r"^(\s*#\s*define\s+%s\s+)(\d+)" % re.escape(name), text, re.M)
            mut = text[:m.start(2)] + str(int(m.group(2)) + 1) + text[m.end(2):] if m else text
            rc = check(mut, pt, yt)[0] if side == "header" else check(ht, mut, yt)[0]
            good = rc == 1
            ok = ok and good
            print("%s  %s's %s + 1 -> rc %d (want 1)" % ("PASS" if good else "FAIL", side, name, rc))
    for n, rx in SPAIRS:
        ys, ps = strings(yt, pt)
        for side in ("omci-utils-ng", "pon_watch"):
            if side == "omci-utils-ng":
                rc = check(ht, pt, yt.replace('"%s"' % ys.get(n, "?"), '"%sX"' % ys.get(n, "?"), 1))[0]
            else:
                m = re.search(rx, pt, re.M)
                mut = pt[:m.start(1)] + m.group(1) + "X" + pt[m.end(1):] if m else pt
                rc = check(ht, mut, yt)[0]
            good = rc == 1
            ok = ok and good
            print("%s  %s's %s changed -> rc %d (want 1)" % ("PASS" if good else "FAIL", side, n, rc))
    rc = check(ht, pt.replace("MEM_FLOOR_KB", "MEM_FLOOR_XX"), yt)[0]
    ok = ok and rc == 2
    print("%s  a #define missing -> rc %d (want 2, never a pass)" % ("PASS" if rc == 2 else "FAIL", rc))
    rc = check(ht, re.sub(YIELD_P, "#define MEM_YIELD_KB 16416", pt, flags=re.M), yt)[0]
    ok = ok and rc == 2
    print("%s  pon_watch's yield level not floor + step -> rc %d (want 2)" % ("PASS" if rc == 2 else "FAIL", rc))
    print("mem_budget_check selftest: %s" % ("PASS" if ok else "FAIL"))
    return 0 if ok else 1


def main():
    args = sys.argv[1:]
    hpath = os.path.join(NG, "src", "common", "omng_mem.h")
    ypath = os.path.join(NG, "src", "common", "omng_yield.h")
    opath = os.path.join(NG, "src", "omcid", "omcid_oltreq.h")
    ppath = None
    st = False
    while args:
        a = args.pop(0)
        if a == "--header" and args:
            hpath = args.pop(0)
        elif a == "--yield-header" and args:
            ypath = args.pop(0)
        elif a == "--pon-watch" and args:
            ppath = args.pop(0)
        elif a == "--selftest":
            st = True
        else:
            print(__doc__)
            return 2
    ppath = ppath or pon_watch_default()
    for f in (hpath, ppath, ypath, opath):
        if not os.path.isfile(f):
            print("mem_budget_check: BROKEN PROBE: %s not found" % f)
            return 2
    if st:
        return selftest(hpath, ppath, (ypath, opath))
    rc, lines = check(open(hpath).read(), open(ppath).read(), open(ypath).read() + open(opath).read())
    print("\n".join(lines))
    return rc


if __name__ == "__main__":
    sys.exit(main())
