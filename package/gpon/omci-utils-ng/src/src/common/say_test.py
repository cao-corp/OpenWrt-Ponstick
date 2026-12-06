#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""say_test.py --say FILE --owrt OPENWRT_DIR --work DIR [-v]
— THE shell log helper, src/common/files/omng_say.sh (/lib/functions/omng_say.sh on the unit, W1025), and the rule that every
shell script of ours running before logd logs through it.

WHY: the uci-defaults run from /etc/init.d/boot at START=10 and logd starts at START=12; with no /dev/log socket busybox logger's
line is lost and musl's syslog says nothing. W1023 found it in gpon_config_migrate (an upgrade's "Settings renamed …" never
reached logread) and fixed it there with a local say(); a luci-app-gpon uci-defaults script (removed since, W1353) had the same
two lost lines and 95_uboot_sf_fast wrote the kernel log by hand. W1025 made the rule ONE helper, sourced by all of them.
CLAUSES:
  H  the helper, sourced by the host's sh (IPKG_INSTROOT = a scratch root, `logger` a stub on PATH): with a /dev/log socket
     node, `logger -t TAG -p user.<sev> TEXT` and nothing in the kernel log; without one, ONE kernel-log line "<PRI>TAG: TEXT"
     (user facility: info 14, notice 13 — the default and an unknown severity —, warn 12, err 11) and no logger call; the text
     verbatim (a %, a backslash, a leading dash).
  M  each mutant of the helper (the socket test inverted either way, another priority, the text through printf's format) must
     make H fail.
  S  the SOURCE: every shell script of ours that runs before logd — the uci-defaults of omci-utils-ng (src/*/files/NN_*),
     luci-app-gpon (root/etc/uci-defaults), package/gpon/*/files/etc/uci-defaults, falcon's base-files and uboot-envtools'
     files/lantiq (30_uboot-envtools: ours in its Falcon arm, W1434 part ZB); every init script of
     ours with START <= 12; and every /usr/libexec/omci-ng/<name> shell script one of them runs (omci-utils-ng src/*/files/<name>)
     — calls no `logger` and writes no /dev/kmsg itself (comment lines aside), and a script that calls omng_say sources
     /lib/functions/omng_say.sh. Its controls: a copy of gpon_config_migrate back on logger, of 95_uboot_sf_fast back on
     its own kernel-log echo, and of gpon_config_migrate without the source line must each FAIL; fewer than MIN_EARLY scripts
     read is a BROKEN PROBE.
Exit: 0 PASS · 1 a clause failed · 2 BROKEN PROBE (no sh, a missing input, too few scripts, a mutant or control needle not
found exactly once) · 3 usage.
LIMITATIONS: H runs the host's sh (dash); the image's busybox ash runs the helper in migrate_test.py (test-config_onu-migrate:
the before-logd and logd-up cases through gpon_config_migrate) and uboot_hook_test.py. S is a text scan: a logger reached
through a variable or a function of another file is invisible, "early" is START <= 12 or a uci-defaults path (a script started
from an early one other than through /usr/libexec/omci-ng/<name> is not followed), and a line is a comment only when its first
non-blank character is '#'.
"""
import argparse, glob, os, re, shutil, stat, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ONG = os.path.dirname(os.path.dirname(HERE))
MIN_EARLY = 6

LOGGER_STUB = '#!/bin/sh\nprintf "%s\\n" "$*" >> "$IPKG_INSTROOT/logger.out"\n'

MUTANTS = [
    ("logger before logd (the line lost at S10)", '\tif [ -S "$IPKG_INSTROOT/dev/log" ]; then', "\tif true; then"),
    ("the kernel log always (a second copy once logd runs)", '\tif [ -S "$IPKG_INSTROOT/dev/log" ]; then', "\tif false; then"),
    ("notice at the kernel facility's priority", "local pri=13 sev=notice", "local pri=5 sev=notice"),
    ("warn at notice", "\twarn) pri=12 sev=warn ;;\n", ""),
    ("the text as printf's format", "printf '<%d>%s: %s\\n' \"$pri\" \"$1\" \"$2\"", "printf \"<%d>%s: $2\\n\" \"$pri\" \"$1\""),
]


class Broken(Exception):
    pass


def say(helper_text, work, socket, tag, text, sev=None):
    """-> (logger lines, kernel-log lines) of one omng_say call"""
    R = tempfile.mkdtemp(prefix="say.", dir=work)
    try:
        os.makedirs(os.path.join(R, "dev"))
        os.makedirs(os.path.join(R, "bin"))
        open(os.path.join(R, "dev/kmsg"), "w").close()
        if socket:
            os.mknod(os.path.join(R, "dev/log"), stat.S_IFSOCK | 0o666)
        open(os.path.join(R, "bin/logger"), "w").write(LOGGER_STUB)
        os.chmod(os.path.join(R, "bin/logger"), 0o755)
        open(os.path.join(R, "omng_say.sh"), "w").write(helper_text)
        args = ["sh", "-c", '. "$IPKG_INSTROOT/omng_say.sh"; omng_say "$@"', "sh", tag, text] + ([sev] if sev else [])
        p = subprocess.run(args, env=dict(os.environ, IPKG_INSTROOT=R, PATH=os.path.join(R, "bin") + ":/usr/bin:/bin"),
                           capture_output=True, text=True, timeout=20)
        lo = os.path.join(R, "logger.out")
        return (open(lo).read().splitlines() if os.path.exists(lo) else [],
                open(os.path.join(R, "dev/kmsg")).read().splitlines(), p.returncode)
    finally:
        shutil.rmtree(R, ignore_errors=True)


H_CASES = [
    # (name, socket, tag, text, sev, expected logger lines, expected kernel-log lines)
    ("logd up, notice", True, "gpon", "a line", None, ["-t gpon -p user.notice a line"], []),
    ("logd up, warn", True, "uboot_sf", "rc=2 refused", "warn", ["-t uboot_sf -p user.warn rc=2 refused"], []),
    ("logd up, err", True, "x", "y", "err", ["-t x -p user.err y"], []),
    ("before logd, notice", False, "config_onu", "Settings renamed: a b.", None, [], ["<13>config_onu: Settings renamed: a b."]),
    ("before logd, info", False, "t", "i", "info", [], ["<14>t: i"]),
    ("before logd, warn", False, "uboot_sf", "rc=3 failed", "warn", [], ["<12>uboot_sf: rc=3 failed"]),
    ("before logd, err", False, "t", "e", "err", [], ["<11>t: e"]),
    ("before logd, an unknown severity is notice", False, "t", "u", "bogus", [], ["<13>t: u"]),
    ("before logd, the text verbatim", False, "luci-app-gpon", "100% \\n -x '\" $HOME", None, [],
     ["<13>luci-app-gpon: 100% \\n -x '\" $HOME"]),
]


def clause_h(helper_text, work):
    bad = []
    for name, sock, tag, text, sev, want_log, want_k in H_CASES:
        lg, km, rc = say(helper_text, work, sock, tag, text, sev)
        if rc != 0 or lg != want_log or km != want_k:
            bad.append("%s: rc %d, logger %r (want %r), kernel log %r (want %r)" % (name, rc, lg, want_log, km, want_k))
    return bad


COMMENT = re.compile(r"^\s*#")
LOGGER = re.compile(r"(^|[\s;&|(`])logger(\s|$)")
SOURCES = re.compile(r'^\s*\.\s+"?(\$IPKG_INSTROOT|\$\{IPKG_INSTROOT\})?/lib/functions/omng_say\.sh"?\s*$', re.M)
LIBEXEC = re.compile(r"/usr/libexec/omci-ng/([A-Za-z0-9_.-]+)")


def scan(name, text):
    """-> the S findings of one early script"""
    out = []
    code = [l for l in text.splitlines() if not COMMENT.match(l)]
    for l in code:
        if LOGGER.search(l):
            out.append("%s: calls logger (lost before logd): %s" % (name, l.strip()[:120]))
        if "/dev/kmsg" in l:
            out.append("%s: writes the kernel log itself: %s" % (name, l.strip()[:120]))
    if any(re.search(r"(^|[\s;&|(])omng_say\s", l) for l in code) and not SOURCES.search(text):
        out.append("%s: calls omng_say without sourcing /lib/functions/omng_say.sh" % name)
    return out


def is_shell(path):
    try:
        with open(path, "rb") as f:
            return f.read(12).startswith(b"#!/bin/sh")
    except OSError:
        return False


def early_scripts(owrt):
    """-> {display name: path} of every shell script of ours that runs before logd"""
    found = {}
    pats = [os.path.join(ONG, "src/*/files/[0-9][0-9]_*"),
            os.path.join(owrt, "package/luci-app-gpon/root/etc/uci-defaults/*"),
            os.path.join(owrt, "package/gpon/*/files/etc/uci-defaults/*"),
            os.path.join(owrt, "target/linux/lantiq/falcon/base-files/etc/uci-defaults/*"),
            os.path.join(owrt, "package/boot/uboot-tools/uboot-envtools/files/lantiq")]
    for pat in pats:
        for p in glob.glob(pat):
            if os.path.isfile(p) and not p.endswith("~"):
                found[os.path.relpath(p, os.path.dirname(ONG))] = p
    inits = (glob.glob(os.path.join(ONG, "src/*/files/*.init")) +
             glob.glob(os.path.join(owrt, "package/gpon/*/files/etc/init.d/*")) +
             glob.glob(os.path.join(owrt, "package/luci-app-gpon/root/etc/init.d/*")) +
             glob.glob(os.path.join(owrt, "target/linux/lantiq/falcon/base-files/etc/init.d/*")))
    for p in inits:
        m = re.search(r"^START=(\d+)", open(p, errors="replace").read(), re.M)
        if m and int(m.group(1)) <= 12:
            found[os.path.relpath(p, os.path.dirname(ONG))] = p
    # what an early script runs from /usr/libexec/omci-ng (omci-utils-ng's src/*/files/<name>), followed once
    for p in list(found.values()):
        for n in set(LIBEXEC.findall(open(p, errors="replace").read())):
            for q in glob.glob(os.path.join(ONG, "src/*/files", n)):
                if is_shell(q):
                    found[os.path.relpath(q, os.path.dirname(ONG))] = q
    return found


def one_needle(text, needle, label):
    if text.count(needle) != 1:
        raise Broken("say_test: BROKEN PROBE: %s: the needle is found %d times" % (label, text.count(needle)))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--say", required=True)
    ap.add_argument("--owrt", required=True)
    ap.add_argument("--work", required=True)
    ap.add_argument("-v", action="store_true")
    a = ap.parse_args()
    try:
        if not shutil.which("sh"):
            raise Broken("say_test: BROKEN PROBE: no sh")
        for p in (a.say, a.owrt):
            if not os.path.exists(p):
                raise Broken("say_test: BROKEN PROBE: no %s" % p)
        os.makedirs(a.work, exist_ok=True)
        work = tempfile.mkdtemp(prefix="say_test.", dir=os.path.abspath(a.work))
        helper = open(a.say).read()
        fails = 0
        # H
        bad = clause_h(helper, work)
        for b in bad:
            print("FAIL H " + b)
        print("say_test: H %d cases, %d failed" % (len(H_CASES), len(bad)))
        fails += len(bad)
        # M
        for label, needle, repl in MUTANTS:
            one_needle(helper, needle, "mutant " + label)
            caught = clause_h(helper.replace(needle, repl), work)
            print("  mutant %-52s %s" % (label, "caught (%d cases)" % len(caught) if caught else "SURVIVED"))
            fails += not caught
        # S
        early = early_scripts(a.owrt)
        if len(early) < MIN_EARLY:
            raise Broken("say_test: BROKEN PROBE: %d early scripts read (< %d): %s" % (len(early), MIN_EARLY, sorted(early)))
        sf = []
        for name in sorted(early):
            got = scan(name, open(early[name], errors="replace").read())
            sf += got
            if a.v:
                print("  S %-80s %s" % (name, "FAIL" if got else "ok"))
        for f in sf:
            print("FAIL S " + f)
        print("say_test: S %d early scripts, %d findings" % (len(early), len(sf)))
        fails += len(sf)
        # S's controls: each must FAIL
        by = {os.path.basename(n): early[n] for n in early}
        for label, base, needle, repl in (
                ("gpon_config_migrate back on logger", "gpon_config_migrate",
                 '\t\tomng_say config_onu "Removed the setting $cfg.$sec.$opt,', '\t\tlogger -t config_onu "Removed the setting $cfg.$sec.$opt,'),
                ("95_uboot_sf_fast back on its own kernel-log echo", "95_uboot_sf_fast",
                 'omng_say uboot_sf "rc=$rc $(echo "$out" | tail -n 1)" $sev',
                 'echo "<5>uboot_sf: rc=$rc" > "$IPKG_INSTROOT/dev/kmsg"'),
                ("gpon_config_migrate without the source line", "gpon_config_migrate", ". /lib/functions/omng_say.sh\n", "")):
            if base not in by:
                raise Broken("say_test: BROKEN PROBE: control %s: %s is not among the early scripts" % (label, base))
            t = open(by[base], errors="replace").read()
            one_needle(t, needle, "control " + label)
            got = scan(base, t.replace(needle, repl))
            print("  control %-50s %s" % (label, "FAILS as it must" if got else "PASSED (the scan is blind)"))
            fails += not got
        shutil.rmtree(work, ignore_errors=True)
        print("say_test: %s" % ("PASS" if not fails else "FAIL"))
        return 1 if fails else 0
    except Broken as e:
        print(e)
        return 2
    except subprocess.TimeoutExpired as e:
        print("say_test: BROKEN PROBE: timeout %s" % e)
        return 2


if __name__ == "__main__":
    sys.exit(main())
