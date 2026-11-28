#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""cli_convention.py — every omng applet answers a help request, a bare call and a bad argument by ONE convention (W855).

WHY (2026-10-22, a tester on r659): `monitor --help` started a second monitor daemon, `ocal --help` a second pipe server that
never returned, `omci_pipe --help` sent "--help" to omcid as a command, `config_onu <typo>` exited 0 silently, `--help` exited
0/1/2/3/127/255 depending on the tool, and range errors reprinted the whole usage without naming the bad argument.

THE CONVENTION (checked per applet, the applet list read from `omng --help`):
  --help         the usage on STDOUT, nothing on stderr, rc 0, within the timeout (never a daemon, never a pipe command)
  -h             the same as --help, unless the applet's ledger row says -h is one of its own options
  unknown flag   `<applet> --no-such-flag-w855`: rc 2, a message on STDERR that NAMES the flag, nothing on stdout, no hang
  unknown verb   (verb-style applets, VERBS below) `<applet> no-such-verb-w855`: rc 2, stderr names it, stdout empty
  bare call      (no arguments) whatever the applet's default is, but: no hang (a daemon when bare is a LEDGER row), and a
                 non-zero rc carries a message on stderr (a silent failure is the defect `omci_trace --pcap` had)
  missing device (the IN_DOCUMENT producers, W858) a path that does not exist: rc 0 and ONE omci-ng/1 document whose
                 errors hold the code (open_failed) — the error is in the document BY DESIGN (the table says why) — and
                 their --help names that code
  every output   no internal jargon (plain_msg_check.py's PATTERNS + RUNTIME_JARGON below: "BROKEN PROBE", a raw negative
                 code in parentheses such as "(-14)", "errno")
Each case runs `qemu-mips-static <build/mips>/<applet> …` inside bubblewrap: the root read-only, /tmp and /run empty tmpfs,
no network, its own pid namespace, stdin /dev/null, a timeout. The cases run through tools/test_slots.py's machine-wide pool.

USAGE  cli_convention.py --bin <build/mips> [--qemu qemu-mips-static] [--timeout S] [--only a,b] [--list] [--selftest]
  --list      print every case's rc and first output lines (the survey form) and judge nothing
  --selftest  known-answer checks of the judge itself on synthetic results (a correct applet passes; a --help on stderr, rc 1,
              a hang, an unnamed bad flag, a silent failure and a jargon line each fail), then the real run
EXIT 0 every case keeps the convention or is a LEDGER row · 1 a violation (applet, case, what) · 2 BROKEN PROBE (no omng, no
     bwrap/qemu, the applet list empty, or every case failed to start — a sandbox that ran nothing must not pass) · 3 usage
LEDGER: (applet, case) -> the deliberate exception and its reason; a row whose exception no longer happens is reported STALE
     (rc 1) so the ledger never outlives its reason.
LIMITATIONS: it checks the THREE generic calls (and one unknown verb for the verb tools), not every option's range error — a
     tool that names its bad flag but reprints the usage on a bad VALUE is only caught where a test of that tool checks it;
     the sandbox has no unit (no /dev/onu0, no ubus, no uci), so a bare call measures the no-unit path, not the unit's;
     "names the flag" is a substring test; jargon is a pattern list (it cannot judge plain words).
"""
import argparse, json, os, re, shutil, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import test_slots  # noqa: E402

BAD_FLAG = "--no-such-flag-w855"
BAD_VERB = "no-such-verb-w855"

# applets whose first argument is a VERB (an unknown one is a usage error, rc 2); omng's verb is the applet name
VERBS = {"omng", "config_onu", "unit_env", "flash_test", "flash_map", "profile", "lldp_mndp"}

# deliberate exceptions: (applet, case) -> reason. case: help | h | bad_flag | bad_verb | bare. A "bare" row is not run (it
# would not return); every other row is run, and reported STALE once the case keeps the convention.
LEDGER = {
    ("monitor", "bare"): "bare `monitor` IS the daemon: procd's command line (/etc/init.d/monitor) is the program with no "
                         "argument; it runs until stopped (src/common/single_instance_test.py proves its help, its refusal "
                         "of an unknown argument and of a second copy)",
    ("omci_ngd", "bare"): "bare `omci_ngd` IS the daemon: procd's command line (/etc/init.d/omci_ngd) is the program with no "
                          "argument; it runs until stopped (an omng applet again since TASKS #663; its sandboxes and "
                          "src/omci_ngd/sandbox/mod_crash.py run it)",
    ("mib", "help"): "`omng mib` hands every argument to /usr/bin/omci_mib, a ucode program the sandbox does not have (it "
                     "answers 'not installed', rc 2); omci_mib's own --help (rc 0, stdout) and usage errors are checked by "
                     "make test-mib under the image's ucode",
    ("mib", "h"): "as mib's --help row",
    ("mib", "bad_flag"): "as mib's --help row; omci_mib's usage error is rc 3, kept: its rc 2 means 'no MIB', which the "
                         "logger and LuCI read",
}

# producers whose failure to read their input is an error INSIDE the document they print, with rc 0 — BY DESIGN: rpcd's
# reader (luci.gpon) takes the reason from the document's `errors`, and a script must read them too, not $?. Case
# "missing": the applet given a path that does not exist prints one omci-ng/1 document (tool = the applet) whose errors hold
# the code, rc 0; and its --help must name that code (the usage says the design). A change to either is a FAIL here, so
# the design cannot change without this table and the docs (TOOLS.md, the usage) changing with it. (W855 §4, W858)
IN_DOCUMENT = {
    "slot_inspect": (["/nonexistent-w858/mtd9"], "open_failed",
                     "luci.gpon slot_inspect shows the document's errors (the slot inspector card's error line); a missing "
                     "slot device is a reading, not a usage error"),
    "uboot_inspect": (["/nonexistent-w858/mtd9"], "open_failed",
                      "luci.gpon uboot_inspect reads the reason from the document (the U-Boot card says 'no_partition' / "
                      "the error); the same holds for env_partition (U-Boot's environment partition given instead)"),
}

RUNTIME_JARGON = [
    ("BROKEN PROBE", re.compile(r"BROKEN PROBE")),
    ("raw-code", re.compile(r"\(-\d+\)")),
    ("errno", re.compile(r"\berrno\b")),
]


def plain_patterns():
    """gate 2kp's patterns (plain_msg_check.py), the one list of what is internal bookkeeping"""
    p = os.path.join(HERE, "..", "..", "port_scoping", "scripts")
    sys.path.insert(0, os.path.abspath(p))
    try:
        import plain_msg_check
        return list(plain_msg_check.PATTERNS)
    except ImportError:
        return None


def sandbox_argv(qemu, binp, applet, args):
    return ["bwrap", "--ro-bind", "/", "/", "--dev", "/dev", "--proc", "/proc", "--tmpfs", "/tmp", "--tmpfs", "/run",
            "--unshare-net", "--unshare-pid", "--die-with-parent", "--chdir", "/tmp",
            "--setenv", "PATH", "/usr/sbin:/usr/bin:/sbin:/bin", "--setenv", "QEMU_CPU", os.environ.get("QEMU_CPU", "34Kf"),
            "--", qemu, os.path.join(binp, applet)] + list(args)


def run_case(item):
    qemu, binp, applet, case, args, timeout = item
    try:
        p = subprocess.run(sandbox_argv(qemu, binp, applet, args), stdin=subprocess.DEVNULL, capture_output=True,
                           timeout=timeout, env={"PATH": os.environ.get("PATH", "/usr/bin:/bin")})
        return dict(applet=applet, case=case, args=args, rc=p.returncode, out=p.stdout.decode("utf-8", "replace"),
                    err=p.stderr.decode("utf-8", "replace"), hang=False)
    except subprocess.TimeoutExpired as e:
        return dict(applet=applet, case=case, args=args, rc=None, out=(e.stdout or b"").decode("utf-8", "replace"),
                    err=(e.stderr or b"").decode("utf-8", "replace"), hang=True)


def judge(r, patterns):
    """the convention's verdict on one case: a list of what is wrong (empty = keeps it)"""
    bad, case, rc, out, err = [], r["case"], r["rc"], r["out"], r["err"]
    if r["hang"]:
        return ["did not return within the timeout"]
    if case in ("help", "h"):
        if rc != 0: bad.append("rc %s, want 0" % rc)
        if not out.strip(): bad.append("no usage on stdout")
        if err.strip(): bad.append("stderr not empty: %r" % err.strip().splitlines()[0][:100])
        if r["applet"] in IN_DOCUMENT and IN_DOCUMENT[r["applet"]][1] not in out:
            bad.append("the usage does not say a missing device is %r inside the document" % IN_DOCUMENT[r["applet"]][1])
    elif case == "missing":
        code = IN_DOCUMENT[r["applet"]][1]
        try:
            d = json.loads(out)
        except ValueError:
            d = None
        if rc != 0: bad.append("rc %s, want 0 (the error is in the document by design)" % rc)
        if not (isinstance(d, dict) and d.get("schema") == "omci-ng/1" and d.get("tool") == r["applet"]):
            bad.append("no omci-ng/1 document of tool %s on stdout" % r["applet"])
        elif code not in ((d.get(r["applet"]) or {}).get("errors") or []):
            bad.append("the document's errors do not hold %r: %r" % (code, (d.get(r["applet"]) or {}).get("errors")))
    elif case in ("bad_flag", "bad_verb"):
        word = BAD_FLAG if case == "bad_flag" else BAD_VERB
        if rc != 2: bad.append("rc %s, want 2" % rc)
        if word not in err: bad.append("stderr does not name %s" % word)
        if out.strip(): bad.append("stdout not empty: %r" % out.strip().splitlines()[0][:100])
    elif case == "bare":
        if rc not in (0, None) and not err.strip(): bad.append("rc %s with nothing on stderr" % rc)
    for name, rx in (patterns or []) + RUNTIME_JARGON:
        for line in (out + "\n" + err).splitlines():
            if rx.search(line):
                bad.append("jargon (%s): %r" % (name, line.strip()[:120]))
                break
    return bad


def applet_list(qemu, binp):
    """`omng --help`'s list (stdout since W855), with omng itself first: its own help / usage errors are cases too"""
    p = subprocess.run(sandbox_argv(qemu, binp, "omng", ["--help"]), stdin=subprocess.DEVNULL, capture_output=True,
                       text=True, timeout=30)
    m = re.search(r"^applets:(.*)$", p.stdout + p.stderr, re.M)
    return ["omng"] + m.group(1).split() if m else []


def cases_for(applet):
    c = [("help", ["--help"]), ("h", ["-h"]), ("bad_flag", [BAD_FLAG]), ("bare", [])]
    if applet in VERBS:
        c.append(("bad_verb", [BAD_VERB]))
    if applet in IN_DOCUMENT:
        c.append(("missing", IN_DOCUMENT[applet][0]))
    return c


def selftest(patterns):
    ok = dict(applet="x", args=[], hang=False)
    known = [
        (dict(ok, case="help", rc=0, out="usage: x\n", err=""), True),
        (dict(ok, case="help", rc=0, out="", err="usage: x\n"), False),
        (dict(ok, case="help", rc=1, out="usage: x\n", err=""), False),
        (dict(ok, case="help", rc=None, out="", err="", hang=True), False),
        (dict(ok, case="bad_flag", rc=2, out="", err="x: unknown option %s\n" % BAD_FLAG), True),
        (dict(ok, case="bad_flag", rc=2, out="", err="usage: x\n"), False),
        (dict(ok, case="bad_flag", rc=0, out="", err="x: unknown option %s\n" % BAD_FLAG), False),
        (dict(ok, case="bare", rc=3, out="", err=""), False),
        (dict(ok, case="bare", rc=1, out="", err="x: cannot open /dev/onu0\n"), True),
        (dict(ok, case="bare", rc=0, out="BROKEN PROBE: nothing\n", err=""), False),
        (dict(ok, case="bare", rc=1, out="", err="the pipe refuses (-14)\n"), False),
        (dict(ok, case="help", rc=0, out="usage: x (TASKS #999)\n", err=""), patterns is None),
        # IN_DOCUMENT (W858): a producer's missing device is rc 0 + the code in its document, and its usage says so
        (dict(ok, applet="slot_inspect", case="missing", rc=0, err="",
              out='{"schema":"omci-ng/1","tool":"slot_inspect","slot_inspect":{"errors":["open_failed"]}}'), True),
        (dict(ok, applet="slot_inspect", case="missing", rc=2, err="slot_inspect: cannot open\n",
              out='{"schema":"omci-ng/1","tool":"slot_inspect","slot_inspect":{"errors":["open_failed"]}}'), False),
        (dict(ok, applet="slot_inspect", case="missing", rc=0, err="",
              out='{"schema":"omci-ng/1","tool":"slot_inspect","slot_inspect":{"errors":[]}}'), False),
        (dict(ok, applet="slot_inspect", case="help", rc=0, out="usage: slot_inspect <device>\n", err=""), False),
    ]
    fails = 0
    for r, want in known:
        got = not judge(r, patterns)
        if got != want:
            fails += 1
            print("SELFTEST FAIL: %s rc %s out %r err %r: judged %s, want %s" % (r["case"], r["rc"], r["out"], r["err"],
                                                                               got, want))
    print("selftest: %d/%d known answers right" % (len(known) - fails, len(known)))
    return fails == 0


def main():
    ap = argparse.ArgumentParser(description="every omng applet keeps one help / usage-error convention")
    ap.add_argument("--bin", required=True)
    ap.add_argument("--qemu", default="qemu-mips-static")
    ap.add_argument("--timeout", type=float, default=15.0)
    ap.add_argument("--only", default="")
    ap.add_argument("--list", action="store_true")
    ap.add_argument("--selftest", action="store_true")
    a = ap.parse_args()
    binp = os.path.abspath(a.bin)
    if not os.path.isfile(os.path.join(binp, "omng")) or not shutil.which("bwrap") or not shutil.which(a.qemu):
        print("cli_convention: BROKEN PROBE: no %s/omng, or no bwrap / %s" % (binp, a.qemu)); return 2
    patterns = plain_patterns()
    if patterns is None:
        print("cli_convention: BROKEN PROBE: plain_msg_check.py (gate 2kp's patterns) not importable"); return 2
    if a.selftest and not selftest(patterns):
        return 1
    apps = applet_list(a.qemu, binp)
    if not apps:
        print("cli_convention: BROKEN PROBE: `omng --help` listed no applet"); return 2
    only = set(x for x in a.only.split(",") if x)
    if only - set(apps):
        print("cli_convention: --only names no applet: %s" % " ".join(sorted(only - set(apps)))); return 3
    items = [(a.qemu, binp, ap_, c, args, a.timeout) for ap_ in apps if not only or ap_ in only
             for c, args in cases_for(ap_)]
    # the bare call of a daemon is a ledger row: do not start it (it would only time out)
    items = [it for it in items if not (it[3] == "bare" and (it[2], "bare") in LEDGER)]
    res = test_slots.pmap(run_case, items, label="cli_convention")
    started = [r for r in res if r["hang"] or not (r["rc"] == 1 and "bwrap:" in r["err"])]
    if not started:
        print("cli_convention: BROKEN PROBE: no case started (bwrap?): %s" % res[0]["err"][:200]); return 2
    viol, stale = [], []
    for r in res:
        key = (r["applet"], r["case"])
        if a.list:
            first = (r["out"].strip().splitlines() or [""])[0][:90]
            efirst = (r["err"].strip().splitlines() or [""])[0][:90]
            print("%-16s %-8s rc %-4s out %r err %r" % (r["applet"], r["case"], "HANG" if r["hang"] else r["rc"],
                                                       first, efirst))
            continue
        bad = judge(r, patterns)
        if bad and key in LEDGER:
            continue
        if not bad and key in LEDGER:
            stale.append(key)
        for b in bad:
            viol.append("%s %s (%s): %s" % (r["applet"], r["case"], " ".join(r["args"]) or "no arguments", b))
    if a.list:
        return 0
    for v in viol:
        print("FAIL  " + v)
    for k in stale:
        print("STALE ledger row %s %s: the case now keeps the convention — delete the row" % k)
    # W1008: a VERBS / LEDGER name that is no applet any more (omci_rules stayed in VERBS after TASKS #672 deleted it) is stale
    for name in sorted((VERBS | {k[0] for k in LEDGER}) - set(apps)):
        if not only:
            stale.append((name, "-"))
            print("STALE row %s: VERBS or the LEDGER names an applet `omng --help` does not list — delete it" % name)
    print("cli_convention: %s — %d applets, %d cases, %d violations, %d stale ledger rows, %d ledger rows"
          % ("PASS" if not viol and not stale else "FAIL", len(set(r["applet"] for r in res)), len(res), len(viol),
             len(stale), len(LEDGER)))
    return 1 if viol or stale else 0


if __name__ == "__main__":
    sys.exit(main())
