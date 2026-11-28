#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""omci_pipe_fe.py — omci_pipe is the front end of OUR omcid's ubus method `cli` (W914, TASKS #658 D3: omcid has ONE transport).

Until W914 omci_pipe was a lib_cli FIFO client (pipes_test.py compared it with stock2's ELF on a fake FIFO server). omcid's FIFO
pipe went; the vendor's command line stays: `omci_pipe [0] <command> [args...]` -> one request, the reply on stdout, rc 0 / 1.
This file proves the front end's OWN half with no omcid: the applet (build/mips/omng, the shipped program, as
/usr/sbin/omci_pipe) in a user-namespace chroot under qemu (binfmt), /bin/ubus a recorder (src/pipes/test/fake_ubus.c:
each call's argv, a canned reply and exit code per call), so:

  the request    `ubus -t S call omcid cli {"line": …}` — the line BYTE-EXACT as the ubus CLI's json-c reads it (quotes,
                 backslashes, tabs, control bytes, UTF-8, a byte that is not UTF-8), the argv joined by one space + "\\n" as
                 the FIFO request was; S = OMCI_PIPE_TOTAL_MS rounded up to seconds (default 30)
  the answer     stdout = the reply's text, byte for byte (as the ubus CLI prints a blobmsg string: '"', '\\\\' and the bytes
                 below 0x20 escaped, the rest raw); a long reply's pages (`more`) asked for in turn and written in order
  busy           omcid's queue full: asked again (nothing ran), then answered
  the failures   a refusal (ok false: invalid / gone, its detail said), a page lost midway (the first page stays written), ubus
                 exit 4 / 249 (its timeout as 256 - 7) / 253 (no `cli` method: 256 - 3) / 255 (no ubusd), a reply without
                 text, a page over OMCI_CLI_PAGE: rc 1 and ONE plain stderr line
  no call        the empty request (no argument: lib_cli ran nothing for it), a newline in an argument, a request over 63999
                 bytes, pipe 1 / 2, --help (rc 0, stdout), an unknown option and the retired --batch (rc 2): ubus NEVER started

USAGE  omci_pipe_fe.py --omng build/mips/omng --fake build/mips/test/fake_ubus [--work DIR] [-v]
       omci_pipe_fe.py --mutants --top omci-utils-ng --fake … [--work DIR] [--only a,b]   (CC / STATICFL / LDSTATIC in the
                 environment: `make test-pipes-mutate`) — each MUTANT of the front end, applied in a copy and built as a
                 standalone static omci_pipe (the applet's own sources), must FAIL a case of the group it names
EXIT 0 PASS (every mutant caught) · 1 a case failed (a mutant survived) · 2 BROKEN PROBE (no omng / fake, the chroot did not
     run, a mutant's needle not found once or its build failed)
LIMITATIONS: omcid is a recorder here — what omcid ANSWERS (the text, the pages, busy, gone) is t_api_cli's (omcid_test_api.c) and
     cli_xdiff.py's (OUR omcid on the image's ubusd vs stock2's FIFO, `@run omci_pipe` on each side); the ubus CLI is a recorder
     too, so its JSON printing is MODELLED here (cli_json below = libubox blobmsg_format_string's escapes, read 2026-10-25) —
     the image's real CLI is the path cli_xdiff and api_xdiff run. The host's argv limit (128 KiB per argument) is the unit's
     (512 KiB on 16-KiB pages) only for the cases here, which stay under it.
"""
import argparse, os, shlex, shutil, subprocess, sys, tempfile
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "tools"))
from image_box import run_root  # noqa: E402  (W929: THE image box)

FAILS, PASSES = [], []
VERBOSE = False
PAGE = 256 * 1024                  # src/common/omci_cli.h OMCI_CLI_PAGE


def check(name, cond, detail=""):
    (PASSES if cond else FAILS).append(name)
    if not cond or VERBOSE:
        print("%s %s%s" % ("PASS" if cond else "FAIL", name, ("  " + str(detail)[:600]) if not cond else ""))


def cli_str(b):
    """a string as the image's ubus CLI prints it (libubox blobmsg_json.c blobmsg_format_string): \\b \\n \\t \\r, '"' and
    '\\\\' escaped by a backslash, every other byte below 0x20 as \\u00xx, every other byte as it is (UTF-8 or not)"""
    out = bytearray(b'"')
    for c in b:
        if c in (0x08, 0x0a, 0x09, 0x0d):
            out += b"\\" + {0x08: b"b", 0x0a: b"n", 0x09: b"t", 0x0d: b"r"}[c]
        elif c in (0x22, 0x5c):
            out += bytes([0x5c, c])
        elif c < 0x20:
            out += b"\\u%04x" % c
        else:
            out.append(c)
    return bytes(out + b'"')


def cli_json(**kv):
    """a reply table as the CLI prints it (blobmsg_format_json_indent: tabs, "key": value, the members in order)"""
    parts = []
    for k, v in kv.items():
        if isinstance(v, bool):
            val = b"true" if v else b"false"
        elif isinstance(v, int):
            val = b"%d" % v
        else:
            val = cli_str(v if isinstance(v, bytes) else v.encode())
        parts.append(b'\t"%s": %s' % (k.encode(), val))
    return b"{\n" + b",\n".join(parts) + b"\n}\n"


def jsonc_str(b, i):
    """the JSON string starting after the quote at b[i-1], decoded as json-c decodes it (\\uXXXX -> the code point's UTF-8;
    every other byte, UTF-8 or not, as it is) -> (bytes, index after the closing quote)"""
    out = bytearray()
    while b[i] != 0x22:
        c = b[i]
        if c != 0x5c:
            out.append(c)
            i += 1
            continue
        e = b[i + 1]
        if e == 0x75:
            cp = int(b[i + 2:i + 6], 16)
            i += 6
            out += chr(cp).encode("utf-8", "surrogatepass")
            continue
        out += {0x6e: b"\n", 0x74: b"\t", 0x72: b"\r", 0x62: b"\b", 0x66: b"\f"}.get(e, bytes([e]))
        i += 2
    return bytes(out), i + 1


def call_of(av):
    """(secs, {key: bytes | int}) of one `ubus -t S call omcid cli JSON`, the JSON read as the CLI's json-c reads it; None if
    the argv is anything else"""
    if not av or len(av) != 7 or av[0] != b"/bin/ubus" or av[1] != b"-t" or av[3:6] != [b"call", b"omcid", b"cli"]:
        return None
    b, i, d = av[6], 1, {}
    try:
        if b[:1] != b"{":
            return None
        while b[i] != 0x7d:
            if b[i] == 0x2c:
                i += 1
            k, i = jsonc_str(b, i + 1)
            i += 1                                        # ':'
            if b[i] == 0x22:
                v, i = jsonc_str(b, i + 1)
                d[k.decode()] = v
            else:
                j = i
                while chr(b[j]).isdigit():
                    j += 1
                d[k.decode()], i = int(b[i:j]), j
    except (IndexError, ValueError):
        return None
    return int(av[2]), d


def build_root(R, omng, fake):
    if os.path.lexists(R):
        shutil.rmtree(R)
    for d in ("bin", "usr/sbin", "usr/libexec/omci-ng", "tmp", "dev"):
        os.makedirs(os.path.join(R, d))
    shutil.copy(omng, os.path.join(R, "usr/sbin/omci_pipe"))
    shutil.copy(fake, os.path.join(R, "bin/ubus"))
    open(os.path.join(R, "dev/null"), "w").close()


def run(R, args, replies=(), rcs=(), env=None):
    """omci_pipe ARGS in the chroot; replies[k] / rcs[k] = the fake's k-th call -> (rc, stdout, stderr, [calls' argv])"""
    for f in os.listdir(os.path.join(R, "tmp")):
        os.unlink(os.path.join(R, "tmp", f))
    for k, rep in enumerate(replies):
        open(os.path.join(R, "tmp/ubus.reply.%d" % k), "wb").write(rep)
    for k, rc in enumerate(rcs):
        if rc is not None:
            open(os.path.join(R, "tmp/ubus.rc.%d" % k), "w").write(str(rc))
    e = {"PATH": "/usr/sbin:/usr/bin:/sbin:/bin", "QEMU_CPU": "34Kf"}
    e.update(env or {})
    p = run_root(R, ["/usr/sbin/omci_pipe"] + args, kill_after=120, env=e, text=False)
    calls, k = [], 0
    while os.path.exists(os.path.join(R, "tmp/ubus.argv.%d" % k)):
        calls.append(open(os.path.join(R, "tmp/ubus.argv.%d" % k), "rb").read().split(b"\0")[:-1])
        k += 1
    return p.returncode, p.stdout, p.stderr, calls


def one_line(err):
    return err.count(b"\n") == 1 and err.endswith(b"\n")


def cases(R):
    TEXT = b"Found 2 Managed Entities in the MIB:\n|    256 |     0 (0x0000) | ONU-G\nerrorcode=0\n"
    # ---- the request and the answer
    rc, out, err, calls = run(R, ["md"], [cli_json(ok=True, text=TEXT)])
    c = call_of(calls[0]) if len(calls) == 1 else None
    check("request: omci_pipe md -> ONE `ubus -t 30 call omcid cli {\"line\": \"md\\n\"}`", c == (30, {"line": b"md\n"}), calls)
    check("answer: stdout = the reply's text byte for byte, rc 0, stderr empty", (rc, out, err) == (0, TEXT, b""),
          (rc, out[:200], err))
    rc, out, err, calls = run(R, ["0", "meadg", "2", "0", "1"], [cli_json(ok=True, text=b"errorcode=0 attr_data=05 \n")])
    c = call_of(calls[0]) if len(calls) == 1 else None
    check("request: the vendor's pipe number 0 is dropped, the words joined by one space + \\n",
          c == (30, {"line": b"meadg 2 0 1\n"}) and out == b"errorcode=0 attr_data=05 \n" and rc == 0, (c, out, rc))
    tricky = ['q"uo"te', "back\\slash", "tab\there", "ctl\x01\x1f", "é—utf8", "x"]
    tricky_b = [w.encode("utf-8") for w in tricky] + [b"\xff\xfenotutf8"]
    TRICKY_TEXT = bytes(range(1, 256)) + b"\n" + "—".encode() + b"\xff\n"
    rc, out, err, calls = run(R, tricky_b, [cli_json(ok=True, text=TRICKY_TEXT)])
    c = call_of(calls[0]) if len(calls) == 1 else None
    check("request: quotes, backslashes, tabs, control bytes, UTF-8 and a non-UTF-8 byte reach json-c BYTE-EXACT",
          c is not None and c[1].get("line") == b" ".join(tricky_b) + b"\n", (c, calls[:1]))
    check("answer: every byte 0x01-0xff of the text (as the CLI prints it) comes out as it was", out == TRICKY_TEXT and rc == 0,
          (rc, out[:120], err))
    # ---- pages
    A, B, C = b"A" * 1000 + b"\n", b"B" * 77 + b"\n", b"C\tc\n"
    rc, out, err, calls = run(R, ["mda"], [cli_json(ok=True, more=7, left=len(B) + len(C), text=A),
                                           cli_json(ok=True, more=7, left=len(C), text=B), cli_json(ok=True, text=C)])
    cs = [call_of(x) for x in calls]
    check("pages: a reply with `more` is fetched page by page (cli {more: T}) and written in order",
          (rc, out, err) == (0, A + B + C, b"") and cs == [(30, {"line": b"mda\n"}), (30, {"more": 7}), (30, {"more": 7})],
          (rc, out[:60], err, cs))
    # ---- busy, asked again
    rc, out, err, calls = run(R, ["md"], [cli_json(ok=False, error="busy", detail="the request queue is full"),
                                          cli_json(ok=False, error="busy", detail="the request queue is full"),
                                          cli_json(ok=True, text=TEXT)])
    cs = [call_of(x) for x in calls]
    check("busy: omcid's full queue is asked again (the same line) until it answers",
          (rc, out, err) == (0, TEXT, b"") and cs == [(30, {"line": b"md\n"})] * 3, (rc, out[:40], err, cs))
    rc, out, err, calls = run(R, ["md"], [cli_json(ok=False, error="busy", detail="the request queue is full")] * 30,
                              env={"OMCI_PIPE_TOTAL_MS": "300"})
    check("busy: past OMCI_PIPE_TOTAL_MS it fails, rc 1, one line, nothing on stdout",
          rc == 1 and out == b"" and one_line(err) and b"busy" in err and 1 <= len(calls) <= 5, (rc, err, len(calls)))
    # ---- the failures
    rc, out, err, calls = run(R, ["md"], [cli_json(ok=False, error="invalid", detail="line: at most 63999 bytes")])
    check("refusal: ok false -> rc 1, its detail said in one line, nothing on stdout",
          rc == 1 and out == b"" and one_line(err) and b"line: at most 63999 bytes" in err, (rc, out, err))
    rc, out, err, calls = run(R, ["mda"], [cli_json(ok=True, more=3, left=9, text=A),
                                           cli_json(ok=False, error="gone", detail="the rest of that answer is no longer kept")])
    check("a page lost midway: the first page stays written, rc 1, the loss said",
          rc == 1 and out == A and one_line(err) and b"no longer keeps the rest" in err, (rc, len(out), err))
    for code, word in ((4, b"not running"), (249, b"Timeout"), (253, b"no command line method"), (255, b"cannot connect"),
                       (254, b"exit 254")):
        rc, out, err, calls = run(R, ["md"], [b""], [code])
        check("ubus exit %d -> rc 1, one plain line (%s)" % (code, word.decode()),
              rc == 1 and out == b"" and one_line(err) and word in err and len(calls) == 1, (rc, out, err))
    rc, out, err, calls = run(R, ["md"], [cli_json(ok=True)])
    check("a reply without text -> rc 1, said", rc == 1 and out == b"" and one_line(err) and b"no text" in err, (rc, err))
    rc, out, err, calls = run(R, ["md"], [cli_json(ok=True, text=b"x" * (PAGE + 1))])
    check("a page over OMCI_CLI_PAGE -> rc 1 (never a silent cut)", rc == 1 and out == b"" and b"larger than one page" in err,
          (rc, len(out), err))
    rc, out, err, calls = run(R, ["md"], [cli_json(ok=True, text=TEXT)], env={"OMCI_PIPE_TOTAL_MS": "2500"})
    check("OMCI_PIPE_TOTAL_MS 2500 -> ubus -t 3", calls and call_of(calls[0]) and call_of(calls[0])[0] == 3 and rc == 0,
          calls[:1])
    # ---- no call at all
    for name, args, want_rc, where, word in (
            ("the empty request (no argument)", [], 0, None, None),
            ("a newline in an argument", ["md\nmda"], 1, "err", b"newline in argument 1"),
            ("a request over 63999 bytes", ["x" * 64000], 1, "err", b"too long"),
            ("pipe 1", ["1", "md"], 1, "err", b"only pipe 0"),
            ("pipe 2", ["2", "md"], 1, "err", b"only pipe 0"),
            ("--help", ["--help"], 0, "out", b"usage: omci_pipe [0] <command>"),
            ("-h", ["-h"], 0, "out", b"usage: omci_pipe [0] <command>"),
            ("the retired --batch", ["--batch", "M"], 2, "err", b"unknown option '--batch'"),
            ("an unknown option", ["-x"], 2, "err", b"unknown option '-x'")):
        rc, out, err, calls = run(R, args, [cli_json(ok=True, text=TEXT)])
        ok = rc == want_rc and not calls
        if where == "err":
            ok = ok and out == b"" and word in err
        elif where == "out":
            ok = ok and err == b"" and out.startswith(word)
        else:
            ok = ok and out == b"" and err == b""
        check("no call: %s -> rc %d%s, ubus never started" % (name, want_rc, (", " + word.decode()) if word else ""), ok,
              (rc, out[:120], err[:200], len(calls)))


# each mutant: (id, file under src/, the needle (exactly once), its replacement, the case-name group that must FAIL)
MUTANTS = [
    ("no-pages", "pipes/omci_cli_call.c", '\t\tif (!omng_json_member_u32(rep, "more", &more))\n\t\t\treturn 0;',
     '\t\tif (1 || !omng_json_member_u32(rep, "more", &more))\n\t\t\treturn 0;', "pages:"),
    ("no-busy-retry", "pipes/omci_cli_call.c", 'if (str_eq(e, "busy") && mono_ms() + BUSY_MS < end) {', "if (0) {", "busy: omcid"),
    ("raw-line", "pipes/omci_cli_call.c", "\tomng_json_raw(&sb, req, len);",
     "\tsb_putc(&sb, '\"');\n\tsb_putn(&sb, req, len);\n\tsb_putc(&sb, '\"');", "request: quotes"),
    ("empty-sent", "pipes/omci_cli_call.c", "\tif (len == 1u && req[0] == '\\n')\n\t\treturn 0;", "\tif (0)\n\t\treturn 0;",
     "no call: the empty request"),
    ("no-page-guard", "pipes/omci_cli_call.c", "\t\tif (n < 0 || n > (long)OMCI_CLI_PAGE) {", "\t\tif (n < 0) {",
     "a page over OMCI_CLI_PAGE"),
    ("secs-floor", "pipes/omci_cli_call.c", "(left + 999u) / 1000u", "left / 1000u", "OMCI_PIPE_TOTAL_MS 2500"),
    ("exit-unmapped", "pipes/omci_cli_call.c", "\tint st = rc > 128 ? 256 - rc : rc;", "\tint st = rc;", "ubus exit 249"),
    ("detail-lost", "pipes/omci_cli_call.c",
     '\t\t\tif (omng_json_member_str(rep, "detail", d, sizeof d) < 0)\n\t\t\t\tstrlcpy(d, e, sizeof d);',
     "\t\t\tstrlcpy(d, e, sizeof d);", "refusal: ok false"),
    ("pipe-any", "pipes/omci_pipe.c", "\tif (num != 0) {", "\tif (0) {", "no call: pipe 1"),
]
APPLET = ["pipes/omci_pipe.c", "pipes/pipe_cli.c", "pipes/pipe_client.c", "pipes/omci_cli_call.c", "common/omng_ubus.c"]


def mutant(a, m, fake):
    """build the mutant in a copy and run every case on it -> (id, caught | survived | BROKEN, detail)"""
    mid, f, old, new, group = m
    d = os.path.join(a.work, "mut_" + mid)
    if os.path.lexists(d):
        shutil.rmtree(d)
    for sub in ("pipes", "common"):
        os.makedirs(os.path.join(d, "src", sub))
        for n in os.listdir(os.path.join(a.top, "src", sub)):
            if n.endswith((".c", ".h")):
                shutil.copy(os.path.join(a.top, "src", sub, n), os.path.join(d, "src", sub, n))
    p = os.path.join(d, "src", f)
    s = open(p).read()
    if s.count(old) != 1:
        return mid, "BROKEN", "needle found %dx in %s" % (s.count(old), f)
    open(p, "w").write(s.replace(old, new))
    exe = os.path.join(d, "omci_pipe")
    r = subprocess.run([os.environ["CC"]] + shlex.split(os.environ["STATICFL"]) + ["-Wno-error", "-I" + os.path.join(a.top, "lib"),
                        "-I" + os.path.join(d, "src", "pipes"), "-I" + os.path.join(d, "src", "common")] +
                       shlex.split(os.environ["LDSTATIC"]) + ["-o", exe] + [os.path.join(d, "src", x) for x in APPLET] +
                       [os.path.join(a.top, "build/mips/libng.a")], capture_output=True, text=True)
    if r.returncode:
        return mid, "BROKEN", "build: " + r.stderr[-300:]
    R = os.path.join(d, "root")
    build_root(R, exe, fake)
    del FAILS[:], PASSES[:]
    cases(R)
    hit = [n for n in FAILS if group in n]
    return mid, ("caught" if hit else "survived"), (hit[0] if hit else "failed: %s" % FAILS[:3])


def main():
    global VERBOSE
    ap = argparse.ArgumentParser(description="omci_pipe, the front end of omcid's `cli` method (W914)")
    ap.add_argument("--omng")
    ap.add_argument("--fake", required=True)
    ap.add_argument("--work")
    ap.add_argument("--mutants", action="store_true")
    ap.add_argument("--top")
    ap.add_argument("--only", default="")
    ap.add_argument("-v", action="store_true")
    a = ap.parse_args()
    VERBOSE = a.v
    if a.mutants:
        if not a.top or not all(os.environ.get(k) for k in ("CC", "STATICFL", "LDSTATIC")) or not os.path.isfile(a.fake):
            print("omci_pipe_fe: BROKEN PROBE: --mutants needs --top, --fake and CC / STATICFL / LDSTATIC (run it via make)")
            return 2
        a.top = os.path.abspath(a.top)
        a.work = os.path.abspath(a.work or tempfile.mkdtemp(prefix="omci_pipe_fe_mut."))
        os.makedirs(a.work, exist_ok=True)
        sel = [m for m in MUTANTS if not a.only or m[0] in a.only.split(",")]
        res = [mutant(a, m, os.path.abspath(a.fake)) for m in sel]
        for mid, verdict, detail in res:
            print("MUTANT %-14s %-8s %s" % (mid, verdict, detail))
        bad = sum(v != "caught" for _, v, _ in res)
        print("omci_pipe_fe --mutants: %d of %d caught" % (len(res) - bad, len(res)))
        return 2 if any(v == "BROKEN" for _, v, _ in res) else (1 if bad else 0)
    for f in (a.omng, a.fake):
        if not f or not os.path.isfile(f):
            print("omci_pipe_fe: BROKEN PROBE: %s is missing" % f)
            return 2
    work = os.path.abspath(a.work or tempfile.mkdtemp(prefix="omci_pipe_fe."))
    os.makedirs(work, exist_ok=True)
    R = os.path.join(work, "root")
    build_root(R, os.path.abspath(a.omng), os.path.abspath(a.fake))
    rc, out, err, calls = run(R, ["md"], [cli_json(ok=True, text=b"probe\n")])
    if rc == 90 or (rc != 0 and not calls):
        print("omci_pipe_fe: BROKEN PROBE: the chroot did not run omci_pipe (rc %s): %r" % (rc, err[-300:]))
        return 2
    cases(R)
    print("omci_pipe_fe: %d passed, %d failed" % (len(PASSES), len(FAILS)))
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
