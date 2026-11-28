#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""fuzz_smoke.py - TASKS #375: `make test-omcid-fuzz-smoke`. Proves the fuzzer's detectors bite, then runs a short fixed-seed
fuzz of OUR omcid's PURE tier (build/host/omcid_fuzz, ASan + UBSan).

  1. POSITIVE CONTROLS (each a planted defect; omcid_fuzz --selftest MODE must exit 1 and name it):
       asan  a heap read one byte past a malloc(16) at step 5 -> FATAL with a sanitizer report (UBSan's object-size check
             fires before ASan's redzone: both are on), the reproducer saved, shrunk, and the shrunk file REPLAYS (with
             the same --selftest) to the SAME signature (rc 1)
       hang  a step that never returns -> "FATAL ... TIMEOUT"
       leak  an ME created behind the dispatcher's back during a Create/Delete storm -> SOFT storm-me-leak
       soft  a planted soft finding with --strict-soft -> rc 1
       netshape  a netifd request with an option omci_host does not take under its proto (a static address under dhcp),
             through the daemon's own hook table -> SOFT net-shape, rc 1 (the detector of the OLT's IP-host path, OMCID-FIX(ip host via netifd), W1029)
     and the BROKEN-PROBE path: an unknown argument and a missing template -> rc 2.
  2. A clean run: --seed 375, 12 episodes (two storms), with the tester-recording prefixes when --prefix is given; rc 0 and
     no soft finding outside KNOWN below.
     An IP-host run (W1029): --seed 675, 12 episodes, --iphost 10 over data_1v_8q.ini (it holds ME 134 instance 0 and ME 347):
     rc 0, no soft finding outside KNOWN, and BOTH interfaces reached netifd — omci_host (ME 134) and omci_host6 (ME 347) each
     at least one add_dynamic and one remove (a 0 means the path was not exercised, and the net-shape check measured nothing).
  3. --repro DIR (`make test-omcid-fuzz-repro`): every saved reproducer of a finding must replay without a fatal finding -
     a REGRESSION test that FAILS while the defect it reproduces is open (tools/omcid_fuzz/repro/README.md lists them).
EXIT: 0 every check passed; 1 a check failed; 2 BROKEN PROBE (the fuzzer binary is missing / does not run).
"""
import argparse, os, re, shutil, subprocess, sys

# soft findings the clean run may show: (name, a regex every occurrence's MESSAGE must match, the triage) - matched against
# <out>/soft.log line by line, so the same name with another class / condition still fails the smoke
KNOWN = [
    ("storm-rows-leak", r"^class 45: ",
     "ME 45 (MAC bridge service profile) Delete leaves its PE 76 bridge row programmed: omci_api_mac_bridge_service_profile_"
     "destroy issues no ioctl, as stock2's (0x43d990) - the row is re-initialised by the next Create of that bridge index "
     "(bridge_init). Confirmed against stock2 by omcid_difffuzz (FUZZ_SOAK_RESULTS.md)"),
]

FAILS = []


def check(name, cond, detail=""):
    print("%s %s%s" % ("PASS" if cond else "FAIL", name, (" - " + detail) if (detail and not cond) else ""))
    if not cond:
        FAILS.append(name)


def run(cmd, cwd):
    p = subprocess.run(cmd, cwd=cwd, capture_output=True, text=True, timeout=900)
    return p.returncode, p.stdout + p.stderr


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--fuzz", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--prefix", default="", help="a directory of omcid_corpus.py prefix files (optional)")
    ap.add_argument("--repro", default="", help="REGRESSION mode: replay every *.txt in this directory (the saved reproducers "
                    "of findings, tools/omcid_fuzz/repro/); each must replay WITHOUT a fatal finding - it fails while the defect "
                    "it reproduces is open")
    ap.add_argument("--top", default=os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."),
                    help="omci-utils-ng/ (the template paths are relative to it)")
    a = ap.parse_args()
    if not os.path.isfile(a.fuzz) or not os.access(a.fuzz, os.X_OK):
        print("fuzz_smoke: BROKEN PROBE: no fuzzer binary %s" % a.fuzz)
        return 2
    os.makedirs(a.out, exist_ok=True)
    top = os.path.abspath(a.top)
    if a.repro:
        files = sorted(f for f in os.listdir(a.repro) if f.endswith(".txt"))
        if not files:
            print("fuzz_smoke: BROKEN PROBE: no reproducer in %s" % a.repro)
            return 2
        for f in files:
            rc, out = run([a.fuzz, "--replay", os.path.join(os.path.abspath(a.repro), f), "--out",
                           os.path.join(a.out, "repro_" + f[:-4])], top)
            m = re.search(r"^REPLAY FATAL: (.*)$", out, re.M)
            check("reproducer %s replays without a fatal finding" % f, rc == 0 and not m,
                  "rc %d%s" % (rc, (": " + m.group(1)) if m else ""))
        print("fuzz_smoke: %s" % ("FAIL: " + ", ".join(FAILS) if FAILS else "every reproducer passes"))
        return 1 if FAILS else 0

    rc, out = run([a.fuzz, "--seed", "9", "--selftest", "asan", "--out", os.path.join(a.out, "st_asan")], top)
    m = re.search(r"shrunk to (\d+) record\(s\): (\S+)", out)
    sig = re.search(r"^FATAL in episode \d+ \(seed \d+\): (.*)$", out, re.M)
    check("control asan: rc 1, FATAL sanitizer report (UBSan's object-size check or ASan's heap redzone), reproducer saved "
          "and shrunk", rc == 1 and sig is not None and ("AddressSanitizer" in sig.group(1) or "runtime error" in sig.group(1))
          and "reproducer" in out and m is not None, out[-600:])
    if m and sig:
        rc2, out2 = run([a.fuzz, "--selftest", "asan", "--replay", m.group(2), "--out", os.path.join(a.out, "st_asan_replay")],
                        top)
        check("control asan: the shrunk reproducer (%s records) replays to the same fatal finding" % m.group(1),
              rc2 == 1 and ("REPLAY FATAL: " + sig.group(1)) in out2, out2[-400:])
    rc, out = run([a.fuzz, "--seed", "9", "--selftest", "hang", "--no-shrink", "--out", os.path.join(a.out, "st_hang")], top)
    check("control hang: rc 1, FATAL TIMEOUT", rc == 1 and "TIMEOUT" in out, out[-400:])
    rc, out = run([a.fuzz, "--seed", "9", "--selftest", "leak", "--out", os.path.join(a.out, "st_leak")], top)
    check("control leak: rc 1, SOFT storm-me-leak", rc == 1 and re.search(r"SOFT storm-me-leak +x\d+", out) is not None,
          out[-600:])
    rc, out = run([a.fuzz, "--seed", "9", "--selftest", "soft", "--out", os.path.join(a.out, "st_soft")], top)
    check("control soft: rc 1 with --strict-soft", rc == 1 and "selftest-soft" in out, out[-400:])
    rc, out = run([a.fuzz, "--seed", "9", "--selftest", "netshape", "--out", os.path.join(a.out, "st_netshape")], top)
    check("control netshape: rc 1, SOFT net-shape naming the option", rc == 1 and
          re.search(r"SOFT net-shape +x\d+ .*option ipaddr under proto dhcp", out) is not None, out[-400:])
    rc, out = run([a.fuzz, "--no-such-flag"], top)
    check("BROKEN PROBE: an unknown argument -> rc 2", rc == 2, out[-200:])
    rc, out = run([a.fuzz, "--iters", "1", "--template", "/nonexistent.ini", "--out", os.path.join(a.out, "st_bad")], top)
    check("BROKEN PROBE: a missing template -> rc 2", rc == 2, out[-200:])

    shutil.rmtree(os.path.join(a.out, "clean"), ignore_errors=True)    # soft.log is appended to: start empty
    cmd = [a.fuzz, "--seed", "375", "--iters", "12", "--out", os.path.join(a.out, "clean")]
    if a.prefix:
        cmd += ["--prefix", a.prefix]
    rc, out = run(cmd, top)
    print("\n".join(l for l in out.splitlines() if not l.startswith("      ")))
    soft = re.findall(r"^   SOFT (\S+) +x(\d+)", out, re.M)
    unknown = []
    try:
        lines = open(os.path.join(a.out, "clean", "soft.log")).read().splitlines()
    except OSError:
        lines = []
    for l in lines:
        m = re.match(r"^seed \d+ ep \d+ step \d+ (\S+): (.*)$", l)
        if not m:
            continue
        if not any(m.group(1) == n and re.search(rx, m.group(2)) for n, rx, _ in KNOWN):
            unknown.append("%s: %s" % (m.group(1), m.group(2)[:100]))
    check("clean run (seed 375, 12 episodes): rc 0, no fatal finding", rc == 0 and "FATAL" not in out, out[-400:])
    check("clean run: every soft finding is a KNOWN one (%s)" % (", ".join("%s x%s" % s for s in soft) or "none"),
          not unknown, "not in KNOWN: %s" % "; ".join(unknown[:5]))
    shutil.rmtree(os.path.join(a.out, "iphost"), ignore_errors=True)
    rc, out = run([a.fuzz, "--seed", "675", "--iters", "12", "--iphost", "10", "--template",
                   "src/omcid/test/fixtures/mibs/data_1v_8q.ini", "--out", os.path.join(a.out, "iphost")], top)
    print("\n".join(l for l in out.splitlines() if l.startswith("omcid_fuzz:") or "netifd" in l or "SOFT" in l))
    m = re.search(r"netifd requests .*: ME 134 omci_host (\d+) set / (\d+) remove, ME 347 omci_host6 (\d+) set / (\d+) remove", out)
    if not m:
        print("fuzz_smoke: BROKEN PROBE: the IP-host run printed no netifd request line")
        return 2
    n = [int(x) for x in m.groups()]
    unknown = []
    try:
        lines = open(os.path.join(a.out, "iphost", "soft.log")).read().splitlines()
    except OSError:
        lines = []
    for l in lines:
        mm = re.match(r"^seed \d+ ep \d+ step \d+ (\S+): (.*)$", l)
        if mm and not any(mm.group(1) == nn and re.search(rx, mm.group(2)) for nn, rx, _ in KNOWN):
            unknown.append("%s: %s" % (mm.group(1), mm.group(2)[:100]))
    check("IP-host run (seed 675, --iphost 10, data_1v_8q.ini): rc 0, no fatal finding", rc == 0 and "FATAL" not in out, out[-400:])
    check("IP-host run: ME 134 and ME 347 each reached netifd (omci_host %d set / %d remove, omci_host6 %d set / %d remove)"
          % tuple(n), min(n) > 0, "an interface with 0 requests: the path was not exercised")
    check("IP-host run: every soft finding is a KNOWN one", not unknown, "not in KNOWN: %s" % "; ".join(unknown[:5]))
    print("fuzz_smoke: %s" % ("FAIL: " + ", ".join(FAILS) if FAILS else "every check passed"))
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
