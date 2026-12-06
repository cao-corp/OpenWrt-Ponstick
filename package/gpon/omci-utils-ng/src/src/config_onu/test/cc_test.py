#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""cc_test.py — TASKS #572 (W747): did a GPON credential CHANGE since the previous boot? — booleans only, end to end.

Three parts (port_scoping/a4_specs/W747_572_credential_change_booleans.md §7):
  unit   build/host/cc_host (co_cred.c + co_pure.c + the runtime, ASan/UBSan): the keyed digest equals python's
         hmac(sha256, salt, "omng-cred-change 1" 0 <key> 0 <form> 0 <bytes>) — keyed by the SALT (another salt, another
         digest) and domain-separated per credential; the serial's wire form (12-character and 16-hex notations agree); the
         PLOAM vendor-default test DECODES the env value (ten 0x30 in either notation = default, ten 0x00 = not); the record
         parses back exactly what it renders and refuses anything else; every per-credential transition (not set, newly set,
         no longer set, unchanged, changed) in the log line and the document; first boot and "previous unreadable" say
         nothing compared; every section validates as status tool `cred_change` with the inputs as canaries.
  e2e    the SHIPPED config_onu (build/mips/config_onu -> omng) in a qemu chroot (ident_test.py's method: unshare, a FILE-backed
         U-Boot env from mkenv_ng.py, a syslog listener on /dev/log), one root per scenario, boots simulated by rewriting the
         env and removing /var/run/omci-ng (RAM). Checks after every step: rc, the ONE log line (exact words), the document
         (validated with the env's credentials as canaries), the record (/etc/omci-ng/cred_change.state: mode 0600, its
         digests = python's HMAC of the values under ITS salt), and NO LEAK — no credential value (as text or hex) and no
         16-hex-digit run of the record's salt or digests in any log line or document.
  mutants (--mutants) each defect below, put into a COPY of the sources, must make its NAMED case FAIL (a control build of
         the unmutated copy must pass every case first): the digest logged, an unsalted digest, "unchanged" always, the
         default found by a byte-is-zero test, the once-per-boot marker ignored, a world-readable record, the record rewritten
         every boot, the serial compared as text only, no config fallback for the PLOAM password, an unreadable env
         overwriting the record, HMAC's inner pad wrong (the runtime), (W876) the LOID pair read from the env only again
         (loid_configured: a configured pair over the env pair `sfp_i2c -g` empties, read as omcid reads it — src/common/omng_loid.h),
         a configured text taken where omcid takes the env's (loid_config_unusable: blank, a byte >= 0x80).

usage: cc_test.py --cc-host <build/host/cc_host> --co <build/mips/config_onu> --work <dir> [--keep-status DIR] [--only RE]
                  [--mutants --top <omci-utils-ng> --cc CC --cflags F --ldflags F --strip STRIP --hostcc HC --hostfl F --pure "lib/…"]
rc 0 all PASS (and every mutant caught) · 1 a FAIL / a mutant survived · 2 BROKEN PROBE
"""
import argparse, hashlib, hmac, json, os, re, shutil, stat, subprocess, sys

sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import ident_test as it  # noqa: E402  (Syslog, run_verb)
import test_slots  # noqa: E402  (on the path ident_test set: omci-utils-ng/tools)
sys.path.insert(0, os.path.join(HERE, "..", "..", "common"))
import status_check as sc  # noqa: E402
import mkvars  # noqa: E402  (omci-utils-ng/tools: config_onu's program as make expands it — 2026-10-25)
IN_CO, OTHERS = mkvars.co_program(os.path.abspath(os.path.join(HERE, "..", "..", "..")))

MKENV = os.path.join(HERE, "..", "sandbox", "mkenv_ng.py")
HDR = b"omng-cred-change 1\0"
KEYS = ("serial", "ploam", "logical_id", "logical_id_auth")
TEXT, WIRE = 0, 1
STATE = "etc/omci-ng/cred_change.state"
DOC = "var/run/omci-ng/cred_change.json"
# synthetic credentials (D12: never a real unit's); distinctive, so a leak is unambiguous
SN, SN2 = "SYNT9A8B7C6D", "SYNT9A8B7C6E"
PW_TXT, PW2_TXT = b"CANARYPW42", b"CANARYPW43"
LOID, LPWD = "CANARYLOID77", "CANARYLPW88"
ZERO_TXT = b"0000000000"


def tokens(b):
    return " ".join("0x%02x" % c for c in b)


def ref_digest(salt, which, form, value):
    return hmac.new(salt, HDR + KEYS[which].encode() + b"\0" + str(form).encode() + b"\0" + value, hashlib.sha256).hexdigest()


def serial_wire(s):
    """the reference of co_cred_serial_wire: 4 printable + 8 hex, or 16 hex -> 8 bytes; else None"""
    if len(s) == 12 and all(0x21 <= ord(c) <= 0x7e for c in s[:4]) and re.fullmatch(r"[0-9A-Fa-f]{8}", s[4:]):
        return s[:4].encode() + bytes.fromhex(s[4:])
    if len(s) == 16 and re.fullmatch(r"[0-9A-Fa-f]{16}", s):
        return bytes.fromhex(s)
    return None


def run(cmd, **kw):
    return subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, errors="replace", **kw)


# ======================================================================================================== part 1: unit
def unit_cases(host):
    """[(name, error or None)]"""
    out = []

    def ok(name, cond, why=""):
        out.append((name, None if cond else (why or "failed")))

    def h(*a):
        p = run([host] + list(a))
        if p.returncode:
            raise RuntimeError("cc_host %s: rc %d %s" % (a[:2], p.returncode, p.stderr[-300:]))
        return p.stdout
    salt = bytes(range(32))
    salt2 = bytes(range(1, 33))
    for which, form, val in ((0, WIRE, b"HWTC\x5e\xed\x1a\x2b"), (1, WIRE, PW_TXT), (2, TEXT, LOID.encode()),
                             (3, TEXT, LPWD.encode()), (2, TEXT, b"x" * 300)):
        got = h("digest", salt.hex(), str(which), str(form), val.hex()).strip()
        ok("digest_is_hmac_%s_%d" % (KEYS[which], len(val)), got == ref_digest(salt, which, form, val),
           "%s != python %s" % (got, ref_digest(salt, which, form, val)))
    d1 = h("digest", salt.hex(), "1", "1", PW_TXT.hex()).strip()
    d2 = h("digest", salt2.hex(), "1", "1", PW_TXT.hex()).strip()
    ok("digest_keyed_by_salt", d1 != d2, "two salts gave the same digest (unsalted?)")
    ok("digest_not_plain_sha256", d1 not in (hashlib.sha256(PW_TXT).hexdigest(),
                                              hashlib.sha256(HDR + b"ploam\0" + b"1\0" + PW_TXT).hexdigest()),
       "the digest is an UNKEYED sha256")
    d3 = h("digest", salt.hex(), "3", "0", LOID.encode().hex()).strip()
    d4 = h("digest", salt.hex(), "2", "0", LOID.encode().hex()).strip()
    ok("digest_domain_per_credential", d3 != d4, "the LOID and the LOID password digest alike for the same value")
    for s, want in (("HWTC5EED1A2B", "wire 485754435eed1a2b"), ("485754435EED1A2B", "wire 485754435eed1a2b"),
                    ("HWTC5EED1A2b", "wire 485754435eed1a2b"), ("HWTC5EED1A2", "text"), ("HWTC5EED1A2BX", "text"),
                    ("HW C5EED1A2B", "text"), ("HWTC5EED1A2G", "text"), ("SPTC00000001", "wire 5350544300000001")):
        got = h("serial", s).strip()
        ok("serial_%s" % s.replace(" ", "_"), got == want, "%r -> %r (want %r)" % (s, got, want))
    for v, want in ((tokens(ZERO_TXT), "default=1"), (ZERO_TXT.hex(), "default=1"), (tokens(bytes(10)), "default=0"),
                    (tokens(b"1000000000"), "default=0"), (tokens(b"000000000"), "default=0"), ("bogus", "default=0"),
                    (tokens(PW_TXT), "default=0")):
        got = h("ploam", v).strip()
        ok("ploam_default_%s" % re.sub(r"\W", "_", v)[:30], got.endswith(want), "%r -> %r (want %s)" % (v, got, want))
    return out


def cmp_cases(host, work):
    """the comparison through cc_host cmp: transitions, wording, the section's schema, no leak"""
    out = []

    def ok(name, cond, why=""):
        out.append((name, None if cond else (why or "failed")))
    salt = bytes(range(32))
    rec = os.path.join(work, "prev.state")
    os.makedirs(work, exist_ok=True)

    def cmp(prev, items, src=1, vdef=0, saved=1):
        p = run([host, "cmp", prev, salt.hex(), str(src), str(vdef), str(saved)] + items)
        if p.returncode:
            raise RuntimeError("cc_host cmp rc %d %s" % (p.returncode, p.stderr[-300:]))
        lines = p.stdout.split("\n")
        return lines[0], json.loads(lines[1]), "\n".join(lines[2:])
    A = ["1:" + b"HWTC\x5e\xed\x1a\x2b".hex(), "1:" + PW_TXT.hex(), "0:" + LOID.encode().hex(), "-"]
    line, sec, new = cmp("-", A)
    open(rec, "w").write(new)
    ok("first_no_previous", sec["state"] == "no_previous" and all(sec[k]["changed"] is None for k in KEYS) and
       "no record of a previous boot" in line and "nothing is compared" in line, "%s / %s" % (line, sec))
    ok("first_set_flags", [sec[k]["set"] for k in KEYS] == [True, True, True, False], str(sec))
    p = run([host, "parse", rec])
    ok("record_roundtrip", p.stdout == "ok\n" + new, "parse/render differ: %r" % p.stdout[:200])
    ok("record_shape", re.fullmatch(r"omng-cred-change 1\nsalt [0-9a-f]{64}\nserial [0-9a-f]{64}\nploam [0-9a-f]{64}\n"
                                    r"logical_id [0-9a-f]{64}\nlogical_id_auth -\n", new) is not None, repr(new))
    ok("record_digest_is_hmac", ("ploam " + ref_digest(salt, 1, 1, PW_TXT)) in new, "the record's ploam digest is not python's")
    # transitions: serial same, ploam changed, LOID gone, LOID password new
    B = ["1:" + b"HWTC\x5e\xed\x1a\x2b".hex(), "1:" + PW2_TXT.hex(), "-", "0:" + LPWD.encode().hex()]
    line, sec, _ = cmp(rec, B)
    ok("transitions_line", line == "Credentials since the previous boot: GPON serial unchanged; PLOAM password changed; "
       "LOID changed (no longer set); LOID password changed (newly set); PLOAM password is the vendor default: no.", line)
    ok("transitions_doc", (sec["state"], [sec[k]["changed"] for k in KEYS], [sec[k]["was_set"] for k in KEYS],
                           [sec[k]["set"] for k in KEYS]) ==
       ("compared", [False, True, True, True], [True, True, True, False], [True, True, False, True]), str(sec))
    line, sec, new2 = cmp(rec, A)
    ok("unchanged_all", sec["state"] == "compared" and [sec[k]["changed"] for k in KEYS] == [False] * 4 and
       "GPON serial unchanged; PLOAM password unchanged; LOID unchanged; LOID password not set" in line, line)
    ok("unchanged_same_record", new2 == new, "an unchanged boot renders another record (the flash would be written)")
    line, sec, _ = cmp(rec, A, src=2, vdef=1)
    ok("vendor_default_words", line.endswith("PLOAM password is the vendor default: YES.") and sec["ploam"]["vendor_default"] is True
       and sec["ploam"]["source"] == "default"
       and "(the vendor default: neither the settings nor the U-Boot environment hold one)" in line, line)
    line, sec, _ = cmp(rec, A[:1] + ["-"] + A[2:], src=0, vdef=0)
    ok("no_ploam_words", "PLOAM password changed (no longer set)" in line and line.endswith("vendor default: no (none set).")
       and sec["ploam"]["vendor_default"] is False and sec["ploam"]["source"] == "none", line)
    line, sec, _ = cmp(rec, A, vdef=-1)
    ok("vendor_default_unknown", "vendor default: unknown" in line and sec["ploam"]["vendor_default"] is None, line)
    line, sec, _ = cmp(rec, A, saved=0)
    ok("not_saved_words", sec["saved"] is False and "could not be saved" in line, line)
    open(os.path.join(work, "junk.state"), "w").write("omng-cred-change 1\nsalt zz\n")
    line, sec, _ = cmp("bad:" + os.path.join(work, "junk.state"), A)
    ok("previous_unreadable", sec["state"] == "previous_unreadable" and "could not be read" in line and
       all(sec[k]["changed"] is None for k in KEYS), line)
    for st, name, words in ((3, "env_unreadable", "the U-Boot environment cannot be read"), (4, "no_salt", "no random salt")):
        p = run([host, "unknown", str(st)])
        l0, s0 = p.stdout.split("\n")[0], json.loads(p.stdout.split("\n")[1])
        ok("unknown_" + name, s0["state"] == name and words in l0 and all(s0[k]["set"] is None for k in KEYS), p.stdout)
        errs = sc.validate_doc(envelope(s0), "cred_change", ["NOCANARY"])
        ok("schema_" + name, not errs, "; ".join(errs))
    # every rendered section validates with the inputs as canaries
    for items in (A, B):
        _, sec, new = cmp(rec, items)
        errs = sc.validate_doc(envelope(sec), "cred_change", [SN, PW_TXT.decode(), PW2_TXT.decode(), LOID, LPWD])
        ok("schema_section_%d" % len(out), not errs, "; ".join(errs))
    # the parser refuses anything but a version-1 record
    good = open(rec).read()
    bad = {"wrong_header": good.replace("change 1", "change 2"), "uppercase_hex": good.replace("salt ", "salt ").upper(),
           "missing_line": "\n".join(good.split("\n")[:-2]) + "\n", "trailing": good + "x\n", "short_salt":
           re.sub(r"salt [0-9a-f]{64}", "salt " + "00" * 31, good), "empty": "", "no_newline": good.rstrip("\n"),
           "dash_with_hex": good.replace("logical_id_auth -", "logical_id_auth -0")}
    for k, v in bad.items():
        f = os.path.join(work, "bad_%s.state" % k)
        open(f, "w").write(v)
        ok("parse_refuses_" + k, run([host, "parse", f]).stdout == "bad\n", "accepted a %s record" % k)
    return out


def envelope(sec):
    return {"schema": "omci-ng/1", "tool": "cred_change", "version": "t", "pid": 1, "cred_change": sec, "uptime_s": 0,
            "updated_s": 0}


# ======================================================================================================== part 2: e2e
def env_args(sn=SN, pw=PW_TXT, loid=LOID, lpwd=LPWD, pw_raw=None):
    a = ["nSerial=" + (sn or ""), "omci_loid=" + (loid or ""), "omci_lpwd=" + (lpwd or "")]
    a.append("nPassword=" + (pw_raw if pw_raw is not None else (tokens(pw) if pw else "")))
    return a


def gpon_onu(R, onu_extra="", gpon_ploam=None):
    """/etc/config/gpon: the onu section (+ onu_extra option lines), the optional ploam section"""
    g = "config gpon 'onu'\n\toption iopmask '1'\n" + onu_extra
    if gpon_ploam is not None:
        g += "\nconfig gpon 'ploam'\n\toption nPassword '%s'\n" % gpon_ploam
    open(os.path.join(R, "etc/config/gpon"), "w").write(g)


def build_root(R, co, gpon_ploam=None):
    if os.path.lexists(R):
        shutil.rmtree(R)
    for d in ("etc/config", "dev", "proc", "tmp", "var/lock", "var/run", "usr/sbin", "usr/libexec/omci-ng"):
        os.makedirs(os.path.join(R, d))
    shutil.copy(co, os.path.join(R, "usr/sbin/config_onu"))
    os.chmod(os.path.join(R, "usr/sbin/config_onu"), 0o755)
    open(os.path.join(R, "dev/null"), "w").close()
    open(os.path.join(R, "proc/mtd"), "w").write('dev:    size   erasesize  name\nmtd1: 00080000 00010000 "uboot_env"\n')
    g = "config gpon 'onu'\n\toption iopmask '1'\n"
    if gpon_ploam is not None:
        g += "\nconfig gpon 'ploam'\n\toption nPassword '%s'\n" % gpon_ploam
    open(os.path.join(R, "etc/config/gpon"), "w").write(g)
    set_env_dev(R, True)


def set_env_dev(R, readable):
    dev = "/dev/envfile" if readable else "/dev/no_such_env"
    open(os.path.join(R, "etc/fw_env.config"), "w").write("%s 0x0 0x10000 0x10000\n%s 0x40000 0x10000 0x10000\n" % (dev, dev))


def write_env(R, args):
    subprocess.run([sys.executable, MKENV, os.path.join(R, "dev/envfile")] + args, check=True)


def reboot(R):
    """a new boot: /var/run is RAM"""
    shutil.rmtree(os.path.join(R, "var/run"))
    os.makedirs(os.path.join(R, "var/run"))


def boot(R, verb="cred_check"):
    """run one verb; returns (rc, [log lines], doc text or None, record text or None, record stat or None)"""
    if os.path.lexists(os.path.join(R, "dev/log")):    # the previous boot's listener socket
        os.unlink(os.path.join(R, "dev/log"))
    log = it.Syslog(os.path.join(R, "dev"))
    try:
        p = it.run_verb(R, verb)
    finally:
        log.close()
    if p.returncode == 90:
        raise RuntimeError("cannot bind /dev/null in the namespace")
    dp, rp = os.path.join(R, DOC), os.path.join(R, STATE)
    doc = open(dp, encoding="latin-1").read() if os.path.exists(dp) else None
    recd = open(rp, encoding="latin-1").read() if os.path.exists(rp) else None
    st = os.stat(rp) if os.path.exists(rp) else None
    return p.returncode, [l for l in log.lines if "Credential" in l], doc, recd, st, log.lines


def leak_check(why, texts, values, recd):
    """no credential value (text, lower/upper hex) and no 16-hex window of the record's salt/digests in texts"""
    needles = []
    for v in values:
        b = v if isinstance(v, bytes) else v.encode()
        needles += [b.decode("latin-1"), b.hex(), b.hex().upper()]
    hexes = re.findall(r"[0-9a-f]{64}", recd or "")
    for t in texts:
        if t is None:
            continue
        for n in needles:
            if n and n in t:
                why.append("LEAK: a credential value (%r) is in %r" % (n[:6] + "…", t[:80]))
        for hx in hexes:
            for i in range(0, 64 - 16 + 1, 8):
                if hx[i:i + 16] in t or hx[i:i + 16].upper() in t:
                    why.append("LEAK: 16 hex digits of the record (salt/digest) are in %r" % t[:80])
                    break


def rec_parse(recd):
    m = re.fullmatch(r"omng-cred-change 1\nsalt ([0-9a-f]{64})\nserial ([0-9a-f]{64}|-)\nploam ([0-9a-f]{64}|-)\n"
                     r"logical_id ([0-9a-f]{64}|-)\nlogical_id_auth ([0-9a-f]{64}|-)\n", recd or "")
    return m.groups() if m else None


def expect(why, res, *, rc=0, line=None, line_has=(), state=None, changed=None, sets=None, values=(), canon=None,
           mode=0o600, doc=True):
    """the common checks of one boot step"""
    r, lines, doct, recd, st, all_lines = res
    if r != rc:
        why.append("rc %d (want %d)" % (r, rc))
    if line is not None or line_has:
        if len(lines) != 1:
            why.append("%d Credential log lines (want 1): %r" % (len(lines), lines[-3:]))
        got = lines[-1] if lines else ""
        if line is not None and not got.endswith("[config_onu] " + line):
            why.append("log line %r (want %r)" % (got[-200:], line))
        for s in line_has:
            if s not in got:
                why.append("log line lacks %r: %r" % (s, got[-200:]))
    if doc:
        if doct is None:
            why.append("no %s" % DOC)
        else:
            errs = sc.validate_text(doct, "cred_change", [v.decode("latin-1") if isinstance(v, bytes) else v for v in values]
                                    or ["NOCANARY"])
            if errs:
                why.append("document: " + "; ".join(errs[:3]))
            d = json.loads(doct)["cred_change"]
            if state is not None and d["state"] != state:
                why.append("state %r (want %r)" % (d["state"], state))
            if changed is not None and [d[k]["changed"] for k in KEYS] != changed:
                why.append("changed %r (want %r)" % ([d[k]["changed"] for k in KEYS], changed))
            if sets is not None and [d[k]["set"] for k in KEYS] != sets:
                why.append("set %r (want %r)" % ([d[k]["set"] for k in KEYS], sets))
    if mode is not None:
        if st is None:
            why.append("no record")
        elif stat.S_IMODE(st.st_mode) != mode:
            why.append("record mode %o (want %o)" % (stat.S_IMODE(st.st_mode), mode))
    if canon is not None:                      # the record's digests = python's HMAC of the canonical values under ITS salt
        g = rec_parse(recd)
        if not g:
            why.append("record does not parse: %r" % (recd or "")[:120])
        else:
            salt = bytes.fromhex(g[0])
            for i, c in enumerate(canon):
                want = "-" if c is None else ref_digest(salt, i, c[0], c[1])
                if g[1 + i] != want:
                    why.append("record %s digest is not HMAC(salt, %s)" % (KEYS[i], KEYS[i]))
    leak_check(why, all_lines + [doct], values, recd)


def C(sn=SN, pw=PW_TXT, loid=LOID, lpwd=LPWD):
    """the canonical (form, bytes) per credential, as the reference expects them"""
    w = serial_wire(sn) if sn else None
    return [None if not sn else ((WIRE, w) if w else (TEXT, sn.encode())), None if not pw else (WIRE, pw.ljust(10, b"\0")),
            None if not loid else (TEXT, loid.encode()), None if not lpwd else (TEXT, lpwd.encode())]


VALS = (SN, PW_TXT, PW2_TXT, LOID, LPWD)
ALLSAME = "Credentials since the previous boot: GPON serial unchanged; PLOAM password unchanged; LOID unchanged; " \
          "LOID password unchanged; PLOAM password is the vendor default: no."


def sc_first_then_same(R, co):
    why = []
    build_root(R, co)
    write_env(R, env_args())
    r1 = boot(R)
    expect(why, r1, line_has=("Credentials: no record of a previous boot", "GPON serial set; PLOAM password set; LOID set; "
                              "LOID password set; PLOAM password is the vendor default: no."),
           state="no_previous", changed=[None] * 4, sets=[True] * 4, values=VALS, canon=C())
    if not os.path.isdir(os.path.join(R, "etc/omci-ng")):
        why.append("/etc/omci-ng not created")
    reboot(R)
    r2 = boot(R)
    expect(why, r2, line=ALLSAME, state="compared", changed=[False] * 4, values=VALS, canon=C())
    if r1[4] and r2[4] and (r1[4].st_ino, r1[4].st_mtime_ns) != (r2[4].st_ino, r2[4].st_mtime_ns):
        why.append("an unchanged boot rewrote the record (flash written every boot)")
    return why, r1


def sc_once_per_boot(R, co):
    why = []
    build_root(R, co)
    write_env(R, env_args())
    boot(R)
    st0 = os.stat(os.path.join(R, DOC))
    write_env(R, env_args(pw=PW2_TXT))                 # a change within the boot is NOT compared again
    r = boot(R)
    if r[0] != 0 or r[1]:
        why.append("a second run in the same boot logged %r (rc %d)" % (r[1], r[0]))
    st1 = os.stat(os.path.join(R, DOC))
    if (st0.st_ino, st0.st_mtime_ns) != (st1.st_ino, st1.st_mtime_ns):
        why.append("a second run in the same boot rewrote the document")
    reboot(R)
    r = boot(R)
    expect(why, r, line_has=("PLOAM password changed",), changed=[False, True, False, False], values=VALS)
    return why, None


def sc_via_omcid_start(R, co):
    """TASKS #620: omcid.sh runs `config_onu cred_check` at every omcid start (it ran `omcid_record`, which carried the check,
    until the start record retired) — the first start of a boot compares, a later start in the same boot says nothing"""
    why = []
    build_root(R, co)
    write_env(R, env_args())
    r = boot(R, "cred_check")
    expect(why, r, line_has=("Credentials: no record of a previous boot",), state="no_previous", values=VALS, canon=C())
    r = boot(R, "cred_check")                         # omcid restarted later in the same boot: nothing again
    if r[1]:
        why.append("a restart in the same boot logged %r" % r[1])
    return why, None


def sc_ploam_changed(R, co):
    why = []
    build_root(R, co)
    write_env(R, env_args())
    r1 = boot(R)
    reboot(R)
    write_env(R, env_args(pw=PW2_TXT))
    r2 = boot(R)
    expect(why, r2, line="Credentials since the previous boot: GPON serial unchanged; PLOAM password changed; LOID unchanged; "
           "LOID password unchanged; PLOAM password is the vendor default: no.", changed=[False, True, False, False],
           values=VALS, canon=C(pw=PW2_TXT))
    if r1[3] == r2[3]:
        why.append("the record did not change with the PLOAM password")
    reboot(R)
    write_env(R, env_args(pw=PW2_TXT))
    expect(why, boot(R), line=ALLSAME, changed=[False] * 4, values=VALS)
    return why, None


def sc_loid_new_then_gone(R, co):
    why = []
    build_root(R, co)
    write_env(R, env_args(loid="", lpwd=""))
    boot(R)
    reboot(R)
    write_env(R, env_args())
    expect(why, boot(R), line_has=("LOID changed (newly set); LOID password changed (newly set)",),
           changed=[False, False, True, True], sets=[True] * 4, values=VALS)
    reboot(R)
    write_env(R, env_args(loid="", lpwd=""))
    expect(why, boot(R), line_has=("LOID changed (no longer set); LOID password changed (no longer set)",),
           changed=[False, False, True, True], sets=[True, True, False, False], values=VALS, canon=C(loid=None, lpwd=None))
    reboot(R)
    expect(why, boot(R), line_has=("LOID not set; LOID password not set",), changed=[False] * 4, values=VALS)
    return why, None


LOID2 = "CANARYLOID78"
LOIDLONG = "CANARYLOIDLONG0123456789ABCDEF"          # 30 bytes: omcid sends the A2 field's 24


def sc_loid_configured(R, co):
    """W876: a configured LOID pair + PLOAM password — `sfp_i2c -g` empties the env pair at every boot, omcid registers with the
    configured texts (DECISIONS D37, omng_loid.h): the check reads them as omcid does — set, a change seen ONCE, then unchanged;
    the record's digests are the configured texts' (the A2 fields' bytes: a 30-byte LOID digested as its first 24)"""
    why = []
    build_root(R, co)
    gpon_onu(R, "\toption omci_loid '%s'\n\toption omci_lpwd '%s'\n" % (LOID, LPWD))
    write_env(R, env_args(loid="", lpwd=""))
    expect(why, boot(R), line_has=("GPON serial set; PLOAM password set; LOID set; LOID password set;",), sets=[True] * 4,
           values=VALS + (LOID2,), canon=C())
    reboot(R)
    expect(why, boot(R), line=ALLSAME, changed=[False] * 4, values=VALS + (LOID2,), canon=C())
    reboot(R)
    gpon_onu(R, "\toption omci_loid '%s'\n\toption omci_lpwd '%s'\n" % (LOID2, LPWD))
    expect(why, boot(R), line="Credentials since the previous boot: GPON serial unchanged; PLOAM password unchanged; LOID changed; "
           "LOID password unchanged; PLOAM password is the vendor default: no.", changed=[False, False, True, False],
           values=VALS + (LOID2,), canon=C(loid=LOID2))
    reboot(R)
    expect(why, boot(R), line=ALLSAME, changed=[False] * 4, values=VALS + (LOID2,), canon=C(loid=LOID2))
    reboot(R)                                         # the configured text wins over an env pair (omcid reads the option)
    write_env(R, env_args(loid=LOID, lpwd="OTHERLPW"))
    expect(why, boot(R), line_has=("LOID unchanged; LOID password unchanged",), changed=[False] * 4, values=VALS + (LOID2,),
           canon=C(loid=LOID2))
    reboot(R)
    gpon_onu(R, "\toption omci_loid '%s'\n\toption omci_lpwd '%s'\n" % (LOIDLONG, LPWD))
    r = boot(R)
    g = rec_parse(r[3])
    if not g or g[3] != ref_digest(bytes.fromhex(g[0]), 2, TEXT, LOIDLONG[:24].encode()):
        why.append("a 30-byte configured LOID is not digested as the 24 bytes omcid sends")
    expect(why, r, line_has=("LOID changed;",), values=VALS + (LOID2, LOIDLONG))
    return why, None


def sc_loid_config_unusable(R, co):
    """W876: an option omcid does not use leaves the env, as omcid does: blank (blanks only — trimmed as config_onu reads it)
    and a byte >= 0x80 (sfp_i2c counts that write as a clear: omcid sends the env's) — the record unchanged from the env-only
    reading, so a unit without a usable configured LOID sees no difference"""
    why = []
    build_root(R, co)
    write_env(R, env_args())
    r0 = boot(R)
    for extra in ("\toption omci_loid '   '\n\toption omci_lpwd ''\n", "\toption omci_loid 'X\xe9Y'\n\toption omci_lpwd '\t'\n"):
        reboot(R)
        gpon_onu(R, extra)
        r = boot(R)
        expect(why, r, line=ALLSAME, changed=[False] * 4, values=VALS, canon=C())
        if r[3] != r0[3]:
            why.append("an unusable configured LOID changed the record")
    return why, None


def sc_serial_form(R, co):
    why = []
    build_root(R, co)
    write_env(R, env_args(sn="HWTC5EED1A2B"))
    boot(R)
    reboot(R)
    write_env(R, env_args(sn="485754435EED1A2B"))      # the same 8 bytes on the wire, the other notation
    expect(why, boot(R), line=ALLSAME, changed=[False] * 4, values=VALS)
    reboot(R)
    write_env(R, env_args(sn="HWTC5EED1A2C"))
    expect(why, boot(R), line_has=("GPON serial changed;",), changed=[True, False, False, False], values=VALS)
    return why, None


def sc_configured_first(R, co):
    """W922 (TASKS #657 D2 step 1): the boot registers the CONFIGURED serial / PLOAM password when the driver can take them, so
    the check reads them as the boot does — over different env anchors; a removed option falls back to the anchors"""
    why = []
    vals = VALS + (SN2,)
    build_root(R, co)
    write_env(R, env_args())                            # anchors: SN / PW_TXT
    gpon_onu(R, "\toption nSerial '%s'\n\toption ploam_password '%s'\n" % (SN2[:4] + SN2[4:].lower(), PW2_TXT.decode()))
    r = boot(R)
    expect(why, r, line_has=("GPON serial set; PLOAM password set;",), values=vals, canon=C(sn=SN2, pw=PW2_TXT))
    d = json.loads(r[2])["cred_change"]["ploam"] if r[2] else {}
    if d.get("source") != "settings":
        why.append("ploam source %r (want settings)" % d.get("source"))
    if "(the vendor default:" in (r[1][-1] if r[1] else ""):
        why.append("the configured password logged as the vendor default")
    reboot(R)
    expect(why, boot(R), line=ALLSAME, changed=[False] * 4, values=vals)
    reboot(R)
    gpon_onu(R)                                         # both options removed: the anchors
    expect(why, boot(R), line_has=("GPON serial changed;", "PLOAM password changed;"), changed=[True, True, False, False],
           values=vals, canon=C())
    reboot(R)
    gpon_onu(R, "\toption nSerial 'SY*T9A8B7C6D'\n\toption ploam_password 'TOOLONGPASSWORD'\n")   # unusable: the anchors too
    expect(why, boot(R), line=ALLSAME, changed=[False] * 4, values=vals)
    return why, None


def sc_serial_stored(R, co):
    """W922 (TASKS #657 D2 step 2): no configured serial and no env anchor -> the boot registers the serial the stored EEPROM
    image holds (`sfp_i2c -g`, which no longer mirrors it into the env); the check reads the same one in process (sfp_img.h's
    rule). A serial the driver can take in the env comes first; the configured one before both."""
    why = []
    img = bytearray(it.a2_image())
    img[233:241] = b"SYNT" + bytes.fromhex("9A8B7C6E")      # SN2's wire bytes, stored only in the EEPROM image
    a2 = "sfp_a2_info=" + it.sfp_encode("sfp_a2_info", bytes(img))
    vals = VALS + (SN2,)
    build_root(R, co)
    write_env(R, env_args(sn=None) + [a2])
    r = boot(R)
    expect(why, r, line_has=("GPON serial set;",), values=vals, canon=C(sn=SN2))
    reboot(R)
    write_env(R, env_args() + [a2])                      # an env anchor the driver can take: it comes first
    expect(why, boot(R), line_has=("GPON serial changed;",), values=vals, canon=C(sn=SN))
    reboot(R)
    write_env(R, env_args(sn="SY*T9A8B7C6D") + [a2])     # one it cannot take: the stored image again
    expect(why, boot(R), line_has=("GPON serial changed;",), values=vals, canon=C(sn=SN2))
    return why, None


def sc_vendor_default(R, co):
    why = []
    build_root(R, co)
    write_env(R, env_args(pw=ZERO_TXT))
    r = boot(R)
    expect(why, r, line_has=("PLOAM password is the vendor default: YES.",), values=(SN, LOID, LPWD), canon=C(pw=ZERO_TXT))
    d = json.loads(r[2])["cred_change"]["ploam"] if r[2] else {}
    if (d.get("vendor_default"), d.get("source")) != (True, "env"):
        why.append("ploam %r (want vendor_default true, source env)" % d)
    reboot(R)
    write_env(R, env_args(pw_raw=ZERO_TXT.hex()))       # the other env notation, the same 10 bytes
    expect(why, boot(R), line_has=("PLOAM password unchanged", "vendor default: YES."), changed=[False] * 4,
           values=(SN, LOID, LPWD))
    return why, None


def sc_vendor_default_config(R, co):
    """W922 step 4: neither the settings nor the env hold a password — the boot registers the vendor default (config_onu's
    constant); a value left in the RETIRED option gpon.ploam.nPassword is not read (until W922 it was this fallback)"""
    why = []
    build_root(R, co, gpon_ploam=tokens(b"QXCANARY77"))
    write_env(R, env_args(pw=None))                     # no nPassword in the env
    r = boot(R)
    expect(why, r, line_has=("PLOAM password set (the vendor default: neither the settings nor the U-Boot environment hold one)",
                             "vendor default: YES."), values=(SN, LOID, LPWD), canon=C(pw=ZERO_TXT))
    d = json.loads(r[2])["cred_change"]["ploam"] if r[2] else {}
    if (d.get("vendor_default"), d.get("source"), d.get("set")) != (True, "default", True):
        why.append("ploam %r (want vendor_default true, source default, set)" % d)
    return why, None


def sc_zero_bytes(R, co):
    why = []
    build_root(R, co)
    write_env(R, env_args(pw_raw=tokens(bytes(10))))     # the spare's shape: ten 0x00 — set, NOT the vendor default
    r = boot(R)
    expect(why, r, line_has=("PLOAM password set;", "vendor default: no."), sets=[True] * 4, values=(SN, LOID, LPWD),
           canon=C(pw=bytes(10)))
    return why, None


def sc_env_unreadable(R, co):
    why = []
    build_root(R, co)
    write_env(R, env_args())
    r1 = boot(R)
    reboot(R)
    set_env_dev(R, False)
    r2 = boot(R)
    expect(why, r2, rc=1, line_has=("not compared with the previous boot: the U-Boot environment cannot be read",),
           state="env_unreadable", changed=[None] * 4, sets=[None] * 4, values=VALS)
    if r1[3] != r2[3] or (r1[4].st_ino, r1[4].st_mtime_ns) != (r2[4].st_ino, r2[4].st_mtime_ns):
        why.append("an unreadable env changed the record")
    reboot(R)
    set_env_dev(R, True)
    expect(why, boot(R), line=ALLSAME, values=VALS)     # the next readable boot still compares with the kept record
    return why, None


def sc_record_corrupt(R, co):
    why = []
    build_root(R, co)
    write_env(R, env_args())
    r1 = boot(R)
    reboot(R)
    rp = os.path.join(R, STATE)
    open(rp, "w").write("garbage\n")
    os.chmod(rp, 0o600)
    r2 = boot(R)
    expect(why, r2, line_has=("the previous boot's record could not be read",), state="previous_unreadable",
           changed=[None] * 4, values=VALS, canon=C())
    g1, g2 = rec_parse(r1[3]), rec_parse(r2[3])
    if not g1 or not g2 or g1[0] == g2[0]:
        why.append("a new record must have a NEW salt")
    return why, None


def sc_two_units_salted(R, co):
    why = []
    recs = []
    for u in ("a", "b"):
        Ru = R + "_" + u
        build_root(Ru, co)
        write_env(Ru, env_args())
        r = boot(Ru)
        expect(why, r, values=VALS, canon=C())
        recs.append(rec_parse(r[3]))
        shutil.rmtree(Ru)
    if None in recs or recs[0][0] == recs[1][0] or any(recs[0][i] == recs[1][i] for i in range(1, 5)):
        why.append("two units with the same credentials have the same salt or a same digest (not salted per unit)")
    return why, None


def sc_perm_fix(R, co):
    why = []
    build_root(R, co)
    write_env(R, env_args())
    boot(R)
    os.chmod(os.path.join(R, STATE), 0o644)
    reboot(R)
    expect(why, boot(R), line=ALLSAME, values=VALS, mode=0o600)
    return why, None


SCENARIOS = [("first_then_same", sc_first_then_same), ("once_per_boot", sc_once_per_boot),
             ("via_omcid_start", sc_via_omcid_start), ("ploam_changed", sc_ploam_changed),
             ("loid_new_then_gone", sc_loid_new_then_gone), ("loid_configured", sc_loid_configured),
             ("loid_config_unusable", sc_loid_config_unusable), ("serial_form", sc_serial_form),
             ("configured_first", sc_configured_first), ("serial_stored", sc_serial_stored),
             ("vendor_default", sc_vendor_default), ("vendor_default_config", sc_vendor_default_config),
             ("zero_bytes_not_default", sc_zero_bytes), ("env_unreadable", sc_env_unreadable),
             ("record_corrupt", sc_record_corrupt), ("two_units_salted", sc_two_units_salted), ("perm_fix", sc_perm_fix)]


def run_e2e(co, work, only=None, keep_status=None):
    os.makedirs(work, exist_ok=True)
    sel = [s for s in SCENARIOS if not only or re.search(only, s[0])]

    def one(s):
        name, fn = s
        R = os.path.join(work, "root", name)
        os.makedirs(os.path.dirname(R), exist_ok=True)
        try:
            why, extra = fn(R, co)
        except Exception as e:                       # noqa: BLE001 — a harness failure is BROKEN, never a pass
            return name, "BROKEN", "%s: %s" % (type(e).__name__, e), None
        return name, "FAIL" if why else "PASS", "; ".join(why), extra
    res = test_slots.pmap(one, sel, rss_mb=150, label="cc_e2e")
    if keep_status:                                  # the first boot's document + its canaries for test-status-json
        for name, verdict, _, extra in res:
            if name == "first_then_same" and verdict == "PASS" and extra and extra[2]:
                d = os.path.join(keep_status, "cred_change")
                os.makedirs(d, exist_ok=True)
                open(os.path.join(d, "cred_change.json"), "w").write(extra[2])
                open(os.path.join(d, "cred_change.canaries"), "w").write("\n".join([SN, PW_TXT.decode(), LOID, LPWD]) + "\n")
    return [(n, v, w) for n, v, w, _ in res]


# ======================================================================================================== part 3: mutants
# (id, file under src/config_onu or lib/, old, new, the case that must FAIL: "unit:<name prefix>" or "e2e:<scenario>")
MUTANTS = [
    ("log_digest", "co_cred_sys.c", "\tif (!cmp.saved) rc = 1;\n\treport(&cmp);",
     "\tif (!cmp.saved) rc = 1;\n\tco_log(\"%s\", curtxt);\n\treport(&cmp);", "e2e:first_then_same"),
    ("unsalted", "co_cred.c", "hmac_sha256_init(&m, salt, CO_CRED_SALT);", "hmac_sha256_init(&m, salt, 0);",
     "e2e:two_units_salted"),
    ("unsalted_unit", "co_cred.c", "hmac_sha256_init(&m, salt, CO_CRED_SALT);", "hmac_sha256_init(&m, salt, 0);",
     "unit:digest_keyed_by_salt"),
    ("always_unchanged", "co_cred.c", "else out->changed[i] = !same_digest(prev->dig[i], cur->dig[i]);",
     "else out->changed[i] = 0;", "e2e:ploam_changed"),
    ("default_byte_zero", "co_cred.c", "if (b[i] != '0') return false;", "if (b[i] != 0) return false;",
     "e2e:vendor_default"),
    ("marker_ignored", "co_cred_sys.c", "if (fd == -EEXIST) return 0;",
     "if (fd == -EEXIST) fd = open(CRED_MARK, O_WRONLY | O_CLOEXEC);", "e2e:once_per_boot"),
    ("record_world_readable", "co_cred_sys.c", "io_replace_file(CRED_STATE, curtxt, sb.len, 0600);",
     "io_replace_file(CRED_STATE, curtxt, sb.len, 0644);", "e2e:first_then_same"),
    ("rewrite_every_boot", "co_cred_sys.c", "bool same = have_prev &&", "bool same = false && have_prev &&",
     "e2e:first_then_same"),
    ("serial_text_only", "co_cred.c", "\tsize_t n = strlen(s);\n\tif (n == 12) {",
     "\tsize_t n = strlen(s) + 100;\n\tif (n == 12) {", "e2e:serial_form"),
    # W922 step 4: the vendor default is the boot's last fallback (a constant since gpon.ploam.nPassword was retired)
    ("no_default_fallback", "co_cred_sys.c", "\t\tploam_input(in, g_cfgpw, CC_SRC_DEFAULT);",
     "\t\tin->ploam_src = CC_SRC_NONE;\n\t\tin->vendor_default = 0;", "e2e:vendor_default_config"),
    ("retired_option_read", "co_cred_sys.c", "\t\tstrlcpy(g_cfgpw, CO_PW_VENDOR_DEFAULT_WORDS, sizeof g_cfgpw);",
     "\t\tif (co_uci_get(\"gpon.ploam.nPassword\", g_cfgpw, sizeof g_cfgpw) != 0) g_cfgpw[0] = 0;", "e2e:vendor_default_config"),
    ("env_unreadable_overwrites", "co_cred_sys.c", "\tif (!co_env_readable()) {", "\tif (0) {", "e2e:env_unreadable"),
    # W876: the LOID pair read from the env only again (omcid registers with the configured texts — D37)
    ("loid_env_only", "co_cred_sys.c", "if (co_uci_get(OMNG_LOID_KEY(i), g_cfgraw, sizeof g_cfgraw) == 0)", "if (0)",
     "e2e:loid_configured"),
    # the configured text taken whatever omcid does with it (blank / a byte >= 0x80: omcid reads the env)
    ("loid_config_unconditional", "co_cred_sys.c", "\t\tif (src == OMNG_LOID_CONFIG) {", "\t\tif (src != OMNG_LOID_ENV) {",
     "e2e:loid_config_unusable"),
    ("hmac_ipad", "lib/sha256/sha256.c", "pad[i] = k[i] ^ 0x36;", "pad[i] = k[i] ^ 0x37;", "unit:digest_is_hmac"),
    # W922: the serial / password read from the env only again (the boot registers the configured ones)
    ("serial_env_only", "co_cred_sys.c", "if (co_sn_config(g_sncfg, g_sn) == CO_ID_SET) s = g_sn;", "if (0) s = g_sn;",
     "e2e:configured_first"),
    ("serial_no_stored", "co_cred_sys.c", "else if (stored_serial(g_stored, sizeof g_stored) && g_stored[0]) s = g_stored;",
     "else if (0) s = g_stored;", "e2e:serial_stored"),
    ("ploam_env_first", "co_cred_sys.c", "\tif (cfg == CO_ID_SET) {\n\t\tploam_input(in, g_pwwords, CC_SRC_SETTINGS);",
     "\tif (0) {\n\t\tploam_input(in, g_pwwords, CC_SRC_SETTINGS);", "e2e:configured_first"),
]


def run_mutants(a):
    top = a.top
    work = os.path.join(a.work, "mut")
    if os.path.isdir(work):
        shutil.rmtree(work)
    os.makedirs(work)

    def build(d, mid=None, fn=None, old=None, new=None):
        """a copy of src/config_onu (+ the one lib/ file mutated) -> (cc_host, config_onu) or raises"""
        src = os.path.join(d, "src")
        os.makedirs(src)
        shutil.copytree(os.path.join(top, "src", "config_onu"), os.path.join(src, "config_onu"),
                        ignore=shutil.ignore_patterns("__pycache__"))
        for other in mkvars.CO_SIBLINGS:       # tools/mkvars.py's ONE list (W908: F-B's cb_steps.c includes ../../goi_decode/gd.h)
            os.symlink(os.path.join(top, "src", other), os.path.join(src, other))
        pure = a.pure.split()
        if fn:
            if fn.startswith("lib/"):
                p = os.path.join(d, fn)
                os.makedirs(os.path.dirname(p), exist_ok=True)
                shutil.copy(os.path.join(top, fn), p)
                pure = [p if x == fn else x for x in pure]
            else:
                p = os.path.join(src, "config_onu", fn)
            t = open(p).read()
            if t.count(old) != 1:
                raise RuntimeError("BROKEN: the anchor of %s occurs %d times in %s" % (mid, t.count(old), fn))
            open(p, "w").write(t.replace(old, new))
        co = os.path.join(src, "config_onu")
        host = os.path.join(d, "cc_host")
        p = run(a.hostcc.split() + a.hostfl.split() + ["-I" + co, "-o", host, os.path.join(co, "test", "cc_host.c"),
                                                        os.path.join(co, "co_cred.c"), os.path.join(co, "co_pure.c")] + pure,
                cwd=top)
        if p.returncode:
            raise RuntimeError("host build: " + p.stderr[-600:])
        # config_onu's standalone program as MAKE expands it (CO_PROG, tools/mkvars.py: never a model of tool.mk text — this
        # file's own recursive one handed the linker "$(CO_BOOT)" until 2026-10-25): its src/config_onu files from the copy
        files = [os.path.join(co, x) for x in IN_CO] + [os.path.join(top, x) for x in OTHERS]
        mips = os.path.join(d, "config_onu")
        p = run([a.cc] + a.cflags.split() + ["-Wno-error", "-DCONFIG_ONU_MTD_WRITE=1", "-I" + co, "-I" + os.path.join(top, "lib"),
                 "-I" + os.path.join(top, "src", "goi_decode"), "-I" + os.path.join(top, "src", "common")]
                + a.ldflags.split() + ["-o", mips + ".full"] + files + [os.path.join(top, "build", "mips", "libng.a"), "-lm"],
                cwd=top)
        if p.returncode:
            raise RuntimeError("mips build: " + p.stderr[-800:])
        run([a.strip, "-o", mips, mips + ".full"])
        return host, mips

    def judge(d, host, mips, target):
        kind, name = target.split(":", 1)
        if kind == "unit":
            res = unit_cases(host) + cmp_cases(host, os.path.join(d, "cmp"))
            return [(n, e) for n, e in res if e is not None and n.startswith(name)], [n for n, e in res if e is not None]
        res = run_e2e(mips, os.path.join(d, "e2e"), only="^%s$" % re.escape(name))
        return [(n, w) for n, v, w in res if v == "FAIL" and n == name], [n for n, v, _ in res if v != "PASS"]
    try:
        ch, cm = build(os.path.join(work, "control"))
    except RuntimeError as e:
        print("cc_test: BROKEN PROBE: control build: %s" % e)
        return 2
    bad = [n for n, e in unit_cases(ch) + cmp_cases(ch, os.path.join(work, "control", "cmp")) if e] + \
          [n for n, v, _ in run_e2e(cm, os.path.join(work, "control", "e2e")) if v != "PASS"]
    if bad:
        print("cc_test: BROKEN PROBE: the unmutated control fails %s" % bad)
        return 2
    print("cc_test: mutants: control build passes every case")

    def one(m):
        mid, fn, old, new, target = m
        d = os.path.join(work, mid)
        try:
            host, mips = build(d, mid, fn, old, new)
        except RuntimeError as e:
            return mid, "BROKEN", str(e)[:300]
        hit, failing = judge(d, host, mips, target)
        return mid, "caught" if hit else "SURVIVED", ("%s failed: %s" % (target, hit[0][1][:160])) if hit else \
            "%s did not fail; failing: %s" % (target, failing[:5])
    res = test_slots.pmap(one, MUTANTS, rss_mb=300, label="cc_mut")
    rc = 0
    for mid, v, why in res:
        print("cc_test: mutant %-26s %s  (%s)" % (mid, v, why))
        rc = max(rc, 2 if v == "BROKEN" else 1 if v != "caught" else 0)
    print("cc_test: mutants: %d of %d caught" % (sum(v == "caught" for _, v, _ in res), len(res)))
    return rc


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--cc-host", required=True)
    ap.add_argument("--co", required=True)
    ap.add_argument("--work", required=True)
    ap.add_argument("--keep-status")
    ap.add_argument("--only")
    ap.add_argument("--mutants", action="store_true")
    for o in ("--top", "--cc", "--cflags", "--ldflags", "--strip", "--hostcc", "--hostfl", "--pure"):
        ap.add_argument(o, default="")
    a = ap.parse_args()
    for p in (a.cc_host, a.co):
        if not os.path.exists(p):
            print("cc_test: BROKEN PROBE: %s missing" % p)
            return 2
    if os.path.isdir(a.work):
        shutil.rmtree(a.work)
    os.makedirs(a.work)
    rc = 0
    try:
        res = unit_cases(a.cc_host) + cmp_cases(a.cc_host, os.path.join(a.work, "cmp"))
    except RuntimeError as e:
        print("cc_test: BROKEN PROBE: %s" % e)
        return 2
    res = [r for r in res if not a.only or re.search(a.only, r[0])]
    for n, e in res:
        print("%s unit %s%s" % ("PASS" if e is None else "FAIL", n, "" if e is None else ": " + e))
    nfail = sum(e is not None for _, e in res)
    e2e = run_e2e(a.co, os.path.join(a.work, "e2e"), a.only, a.keep_status)
    for n, v, w in e2e:
        print("%s e2e %s%s" % (v, n, (": " + w) if w else ""))
    nfail += sum(v == "FAIL" for _, v, _ in e2e)
    broken = sum(v == "BROKEN" for _, v, _ in e2e)
    total = len(res) + len(e2e)
    if total < 40 and not a.only:
        print("cc_test: BROKEN PROBE: only %d checks ran" % total)
        return 2
    print("cc_test: %d checks (%d unit, %d e2e scenarios), %d failed, %d broken" % (total, len(res), len(e2e), nfail, broken))
    rc = 2 if broken else 1 if nfail else 0
    if a.mutants and rc == 0:
        rc = run_mutants(a)
    return rc


if __name__ == "__main__":
    sys.exit(main())
