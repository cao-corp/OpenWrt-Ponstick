#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""reset_report_test.py --rootfs ROOT --script FILE --stub FILE --say FILE --omng BUILD/MIPS/OMNG --pon-watch pon_watch.c
                        --work DIR [--mutants] [-v]
— W1403 (W1334 §5.5.1): the values of the identity settings an upgrade reset never reach a REPORT. The record
/etc/omci-ng/identity_reset holds them for the owner (the unit's page, `omng config_onu notice`); the logger collects a FIXED list
(its named /var/run/omci-ng documents through the stripper, `uci show`, syslog, two files of /etc/omci-ng) and knows nothing of a
retired option's value, so none may enter a collected file.
THE RUN: the migration table (--script, through its uci-defaults caller --stub) runs in the image box of migrate_test.py (the
image's busybox sh + uci under qemu, the image's omng) on an r682-shaped configuration — the credentials beside the old option,
which holds a distinct planted value in each shape (a list of four items: plain, a blank, a quote, a tab), a step 6 option
(K2: gpon.onu.persona_answer), the carry row's option holding a value it cannot keep (K2b: gpon.onu.tm_option, a distinct text
outside its range: listed as reset, its reason in the syslog line — a value it CAN keep is one of 0, 1, 2, which no needle can
tell apart, and goes to the configuration, not the record) and an installed profile of r682 (/etc/omci-ng/profiles/x_NAME.json: its own label and its file
name are recorded, never said — the syslog line names the table's label "Made on this module"). Then the REAL logger
(pon_watch.c built for the host by pw_hostbuild.py, in pon_watch_cred_e2e.py's fake root) runs as a daemon (1-s ticks, every tick
slow, a pack every slow tick) on the state the table left: syslog = the table's own lines (its logger stub's, as logd holds them)
+ a control line; `uci show gpon` = the box's after the run; the omci-ng directory = the box's /var/run/omci-ng documents + a
control boot.json; the record at <root>/etc/omci-ng/identity_reset. In BOTH consent modes every file of the run directory and
every member of the pack must hold NONE of the planted values — in clear, with its tab as a blank, in the record's escaped form, or as the hex of its bytes.
BROKEN PROBE (never a pass) when the table did not record the values, or the report lacks the control line, the control
document's member or the table's own line (the labels): a run that collected nothing proves nothing.
--mutants: the table saying the values in its syslog line; the table copying a value into a collected document (omcid.json's
`config`, a member the stripper keeps) — each must make the report hold a planted value.
rc 0 PASS · 1 a value in the report / a mutant survived · 2 BROKEN PROBE · 3 usage.
LIMITS: a host build of the logger (gcc, glibc), not the MIPS binary; the logger's two /etc/omci-ng files are read by absolute path
(a shell line of its plan), so the record placed in the fake root is not where that line looks — the line's paths are pinned by
gate 2hs (pon_plan_check.py: exactly those two files, no path of the record). Synthetic values only.
"""
import argparse, glob, json, os, re, shutil, signal, subprocess, sys, tarfile, tempfile, time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import migrate_test as MT                       # noqa: E402  (THE image box of the migration table)
sys.path.insert(0, os.path.abspath(os.path.join(HERE, "..", "..", "..", "..", "port_scoping", "scripts")))
import pw_hostbuild                             # noqa: E402  (THE host build of the logger, W911)
import pon_watch_cred_e2e as E2E                # noqa: E402  (its fake root and collector)

SCHEMA = os.path.abspath(os.path.join(HERE, "..", "..", "common", "status_schema_v1.json"))
PLANT = ["QXRSTONE1", "QX RST TWO2", "QX'RSTTHREE3", "QX\tRSTFOUR4"]     # gpon.onu.persona_stack's items (synthetic)
ANSWER = "QXRSTANSWER6"                                                    # K2: gpon.onu.persona_answer's (synthetic)
TMBAD = "QXRSTTM8"                                                         # K2b: gpon.onu.tm_option's, not kept (synthetic)
PROFILE = ("x_qxrstfile7", "QXRSTPROFILE5")                                # K2: an installed profile: its name, its own label
CONTROL = "CONTROL-KEEP reset-e2e"
CONTROL_DOC = "CONTROL-BOOTDOC-KEEP"
LINE = ("Earlier identity settings were reset by this firmware: Software family; Traffic Management Option (its value was not "
        "in use); Answer Rows; Made on this module.")
MUTANTS = [
    ("a value in the syslog line", "reset by this firmware: $labels.", "reset by this firmware: $labels: ${lines//$nl/ }."),
    ("a value copied into omcid.json", '\tfor opt in $opts; do\n\t\tuci -q delete "gpon.onu.$opt" && changed gpon\n',
     "\tmkdir -p /var/run/omci-ng && printf '{\"schema\":\"omci-ng/1\",\"tool\":\"omcid\",\"version\":\"x\",\"pid\":1,\"omcid\":"
     "{\"version\":1,\"config\":\"%s\"},\"uptime_s\":1,\"updated_s\":1}\\n' \"${item//$tab/ }\" > /var/run/omci-ng/omcid.json\n"
     '\tfor opt in $opts; do\n\t\tuci -q delete "gpon.onu.$opt" && changed gpon\n'),
]


class Broken(Exception):
    pass


def needles():
    out = []
    for v in PLANT + [ANSWER, TMBAD, PROFILE[0], PROFILE[1]]:
        for w in {v, v.replace("\t", " "), MT.rec_esc(v)}:
            out += [w, E2E.hexs(w)]
    return out


def table_run(a, script_text):
    """the table in the image box -> (syslog lines as logd holds them, `uci show gpon`, {document: text}, the record)"""
    d = tempfile.mkdtemp(prefix="rrt.", dir=a.work)
    try:
        MT.build_box(a.rootfs, d, a.say_text)
        MT.install_reader(a, d)
        sp = os.path.join(d, MT.TABLE.lstrip("/"))
        open(sp, "w").write(script_text)
        os.chmod(sp, 0o755)
        shutil.copy2(a.stub, os.path.join(d, MT.STUB.lstrip("/")))
        os.chmod(os.path.join(d, MT.STUB.lstrip("/")), 0o755)
        q = "'\\''"
        items = "".join("\tlist persona_stack '%s'\n" % v.replace("'", q) for v in PLANT)
        items += "\toption persona_answer '%s'\n" % ANSWER
        items += "\toption tm_option '%s'\n" % TMBAD
        open(os.path.join(d, "etc/config/gpon"), "w").write(MT.onu_with(items))
        for name, label, files in (MT.PROF(PROFILE[0], PROFILE[1]),):
            os.makedirs(os.path.join(d, "etc/omci-ng/profiles"), exist_ok=True)
            for e, data in files.items():
                open(os.path.join(d, "etc/omci-ng/profiles", "%s.%s" % (name, e)), "wb").write(data)
        r = MT.run_box(d, MT.STUB)
        if r.returncode:
            raise Broken("the table rc %d: %s" % (r.returncode, r.stderr[-300:]))
        rec = os.path.join(d, "etc", MT.RECORD)
        record = open(rec, "rb").read() if os.path.exists(rec) else b""
        if any(MT.rec_esc(v).encode() not in record for v in PLANT + [ANSWER, TMBAD, PROFILE[0] + ".json", PROFILE[1]]):
            raise Broken("the record does not hold the planted values (the table did not run): %r" % record[:200])
        lp = os.path.join(d, "tmp/logger.out")
        raw = open(lp).read() if os.path.exists(lp) else ""
        lines = []
        for ent in re.split(r"(?m)^(?=-t )", raw):          # the stub's `echo "$*"`: -t TAG -p PRIORITY TEXT (TEXT may hold \n)
            m = re.match(r"-t (\S+) -p (\S+) (.*)$", ent.rstrip("\n"), re.S)
            if m:
                lines.append("Mon Nov 17 20:00:01 2026 %s %s: %s" % (m.group(2), m.group(1), m.group(3).replace("\n", " ")))
        show = MT.box_sh(d, "uci -q show gpon\n").stdout
        docs = {}
        ng = os.path.join(d, "var/run/omci-ng")
        for f in sorted(os.listdir(ng)) if os.path.isdir(ng) else []:
            docs[f] = open(os.path.join(ng, f)).read()
        return lines, show, docs, record
    finally:
        shutil.rmtree(d, ignore_errors=True)


def control_doc():
    return json.dumps({"schema": "omci-ng/1", "tool": "boot", "version": "t", "pid": 1,
                       "boot": {"complete": False, "incomplete": CONTROL_DOC, "steps": [], "refused": []},
                       "uptime_s": 1, "updated_s": 1}) + "\n"


def report(exe, a, tag, consent, state):
    lines, show, docs, record = state
    r = E2E.mkroot(a.work, tag, E2E.env_text(E2E.A, None), show)
    open(os.path.join(r, "dev/onu0"), "w").close()
    os.makedirs(os.path.join(r, "etc/omci-ng"))
    with open(os.path.join(r, "etc/omci-ng/identity_reset"), "wb") as f:
        f.write(record)
    ng = os.path.join(r, "omci-ng")
    os.makedirs(ng)
    open(os.path.join(ng, "boot.json"), "w").write(control_doc())
    for f, t in docs.items():
        open(os.path.join(ng, f), "w").write(t)
    E2E.append_syslog(r, lines + ["Mon Nov 17 20:00:02 2026 user.notice syslog: " + CONTROL])
    pack = os.path.join(r, "report.tgz")
    args = [exe, "--daemon", "--interval", "1", "--slow-every", "1", "--defer-start", "0", "--pack", pack, "--pack-every", "1",
            "--cap-kb", "0", "--status", os.path.join(r, "status.json"), "--no-dmesg", "--onu-dev", os.path.join(r, "dev/onu0"),
            "--optic-dev", os.path.join(r, "dev/onu0"), "--dir", os.path.join(r, "out"), "--omci-ng-dir", ng, "--schema", SCHEMA,
            "--omci-trace", "", "--omci-mib", "", "--guide", os.path.join(r, "nonexistent_guide.md"),
            "--lock", os.path.join(r, "pw.lock")] + (["--collect-personal"] if consent else [])
    proc = subprocess.Popen(args, env=E2E.run_env(r), stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                            start_new_session=True)
    t0 = time.time()
    while time.time() - t0 < 90 and proc.poll() is None and not (
            len(glob.glob(os.path.join(r, "out", "*-*", "[0-9][0-9][0-9][0-9].txt"))) >= 3 and os.path.exists(pack)):
        time.sleep(0.2)
    try:
        os.killpg(proc.pid, signal.SIGTERM)
    except ProcessLookupError:
        pass
    try:
        proc.communicate(timeout=60)
    except subprocess.TimeoutExpired:
        os.killpg(proc.pid, signal.SIGKILL)
        proc.communicate()
    texts = E2E.collect(r, pack)
    if not a.keep:
        shutil.rmtree(r, ignore_errors=True)
    return texts


def judge(texts):
    """-> (the lines holding a planted value, the controls missing)"""
    hits = []
    for name, t in texts:
        low = t.lower()
        for n in needles():
            if n.lower() in low:
                ln = next((l for l in t.splitlines() if n.lower() in l.lower()), "")
                hits.append("%s: %s  <- %r" % (name, ln.strip()[:160], n))
    alltext = "".join(t for _, t in texts)
    missing = [c for c in (CONTROL, CONTROL_DOC, LINE) if c not in alltext]
    if not any(n.startswith("pack:") for n, _ in texts):
        missing.append("a pack member")
    return hits, missing


def main():
    ap = argparse.ArgumentParser()
    for k in ("rootfs", "script", "stub", "say", "omng", "pon-watch", "work"):
        ap.add_argument("--" + k, required=True)
    ap.add_argument("--mutants", action="store_true")
    ap.add_argument("--keep", action="store_true")
    ap.add_argument("-v", "--verbose", action="store_true")
    a = ap.parse_args()
    a.work = os.path.abspath(a.work)
    a.reader = ("omng", os.path.abspath(a.omng))
    try:
        for f in (a.script, a.stub, a.say, a.omng, a.pon_watch, SCHEMA):
            if not os.path.isfile(f):
                raise Broken("no %s" % f)
        cc = shutil.which("gcc") or shutil.which("cc")
        if not cc:
            raise Broken("no host compiler")
        os.makedirs(a.work, exist_ok=True)
        a.say_text = open(a.say).read()
        text = open(a.script).read()
        exe = os.path.join(a.work, "pw_seam")
        rc, err = pw_hostbuild.build(a.pon_watch, exe, extra=["-DPW_TEST_SEAM"], selftest=False, cc=cc, opt="-O1")
        if rc:
            raise Broken("the logger does not build: %s" % (err or "")[-400:])
        bad = 0
        state = table_run(a, text)
        for consent in (0, 1):
            hits, missing = judge(report(exe, a, "plain_%d" % consent, consent, state))
            if missing:
                raise Broken("consent=%d: the report lacks %s" % (consent, missing))
            print("  %-6s consent=%d  %d planted value(s) in the report" % ("PASS" if not hits else "FAIL", consent, len(hits)))
            for h in hits[: 20 if a.verbose else 4]:
                print("         " + h)
            bad += bool(hits)
        survived = 0
        if a.mutants and not bad:
            for label, needle, repl in MUTANTS:
                if text.count(needle) != 1:
                    raise Broken("mutant %r: the needle matches %d times" % (label, text.count(needle)))
                st = table_run(a, text.replace(needle, repl))
                n = 0
                for consent in (0, 1):
                    hits, missing = judge(report(exe, a, "mut_%d" % consent, consent, st))
                    n += len(hits)
                print("  mutant %-36s %s" % (label, "caught (%d hits)" % n if n else "SURVIVED"))
                survived += not n
        print("reset_report_test: %s" % ("PASS" if not bad and not survived else "FAIL"))
        return 1 if bad or survived else 0
    except Broken as e:
        print("reset_report_test: BROKEN PROBE: %s" % e)
        return 2
    finally:
        if not a.keep and os.path.basename(a.work).startswith("reset_report"):
            shutil.rmtree(a.work, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main())
