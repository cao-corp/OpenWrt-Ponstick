#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""lm_mutate.py — a test of lm_check.py (TASKS #789, W1337): each mutant of `omng lldp_mndp` or its service must make a NAMED check
of lm_check.py fail, and the unmutated copy (the control) must pass the same parts.

USAGE  lm_mutate.py --top <omci-utils-ng> --work DIR --mips-cc "CC FLAGS"
                    --mips-src "$(OMNG_SRC_lldp_mndp)" --mips-link "OBJECTS ARCHIVES LIBS" --image <root-lantiq> [--only NAME,…]
Each mutant is a copy of src/lldp_mndp with ONE text replaced (the needle must occur exactly once, or the mutant is BROKEN — a
needle that rotted must not pass as "caught"); the host frame tool (build/host/lm_frames's own command, mutlib.compile_cmd)
and, for the Q mutants, a standalone MIPS build of the applet
are built from the copy and lm_check.py runs the parts the mutant concerns. The applet's files are make's ONE list
(--mips-src = OMNG_SRC_lldp_mndp, each mapped into the copy) and it is linked with what omng links beside it (--mips-link: the
shared objects, libng.a, the ubus archives — src/lldp_mndp/tool.mk passes them), so this build cannot drift from omng's (W1341).
EXIT 0 every mutant caught and the control passed · 1 a mutant survived (or was caught only by unnamed checks) · 2 BROKEN
"""
import argparse, os, shutil, subprocess, sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "tools"))
import mutlib  # noqa: E402

# name, file, needle, replacement, parts, the checks that must fail (any of them)
MUTANTS = [
    ("lldp-tlv-length", "lm_core.c", "(len & 0x1ffu)", "((len + 1) & 0x1ffu)", "H", {"lldp-decode", "tcpdump-clean", "tcpdump-chassis"}),
    ("lldp-mgmt-ifindex", "lm_core.c", "put32(w, ifindex);", "put32(w, 0);", "H", {"lldp-mgmt"}),
    ("lldp-ttl-order", "lm_core.c", "lldp_tlv(&w, 3, 2);", "lldp_tlv(&w, 3, 2); put16(&w, 0); lldp_tlv(&w, 127, 0);", "H",
     {"lldp-decode", "tcpdump-clean"}),
    ("mndp-uptime-big-endian", "lm_core.c", "u8 up[4] = { (u8)in->uptime_s, (u8)(in->uptime_s >> 8), (u8)(in->uptime_s >> 16), "
     "(u8)(in->uptime_s >> 24) };", "u8 up[4] = { (u8)(in->uptime_s >> 24), (u8)(in->uptime_s >> 16), (u8)(in->uptime_s >> 8), "
     "(u8)in->uptime_s };", "H", {"mndp-uptime"}),
    ("udp-checksum", "lm_core.c", "if (!c) c = 0xffffu;", "c ^= 1u;", "H", {"mndp-decode", "tcpdump-udp", "tcpdump-clean"}),
    ("ip-checksum", "lm_core.c", "buf[14 + 11] = (u8)c;", "buf[14 + 11] = (u8)(c + 1u);", "H",
     {"mndp-decode", "tcpdump-clean", "tcpdump-udp"}),
    ("guard-any-name", "lm_core.c", "return name && name[0] == 'l'", "return name; return name && name[0] == 'l'", "H,Q",
     {"guard-table", "q-guard", "q-bridge", "q-guard-silent"}),
    ("no-shutdown-frame", "lldp_mndp.c", "round_send(sock, dev, 0);", "(void)0;", "Q", {"q-run-rounds"}),
    ("term-not-handled", "lldp_mndp.c", "sigaddset(&set, SIGTERM);", "(void)0;", "Q", {"q-run-rounds", "q-run-rc"}),
    ("mndp-mac-not-first", "lm_core.c", "	mndp_tlv(&w, 1, in->mac, 6);              /* MAC address */\n	mndp_text(&w, 5, in->hostname);           /* Identity */",
     "	mndp_text(&w, 5, in->hostname);           /* Identity */\n	mndp_tlv(&w, 1, in->mac, 6);              /* MAC address */", "H",
     {"mndp-first-mac"}),
    ("init-ignores-the-option", "files/lldp_mndp.init", '[ "$#" = 1 ] && [ "$1" = 1 ] || return 0', ":", "I", {"init-off"}),
    ("init-default-on", "files/lldp_mndp.init", '[ "$1" = 1 ]', '[ "$1" != 0 ]', "I", {"init-off"}),
]


def run(cmd, **kw):
    return subprocess.run(cmd, shell=isinstance(cmd, str), capture_output=True, text=True, **kw)


def build(a, src, out, mips):
    os.makedirs(out, exist_ok=True)
    try:                                   # build/host/lm_frames's own command (mutlib.compile_cmd), src/lldp_mndp from the copy
        mutlib.rebuild(a.top, a.host_base, "build/host/lm_frames", mutlib.dir_swaps(a.host_base, "src/lldp_mndp", src),
                       os.path.join(out, "lm_frames"))
    except mutlib.Broken as e:
        return "host build: " + str(e)[-400:]
    if mips:
        srcs = []
        for f in a.mips_src.split():
            if not f.startswith("src/lldp_mndp/"):
                return "MIPS build: %s in OMNG_SRC_lldp_mndp is outside src/lldp_mndp (the copy cannot hold it)" % f
            srcs.append(os.path.join(src, f[len("src/lldp_mndp/"):]))
        if not srcs:
            return "MIPS build: --mips-src is empty"
        r = run("%s -I%s -o %s/lldp_mndp %s %s" % (a.mips_cc, src, out, " ".join(srcs), a.mips_link), cwd=a.top)
        if r.returncode:
            return "MIPS build: " + r.stderr[-400:]
    return None


def check(a, src, out, parts):
    cmd = [sys.executable, os.path.join(a.top, "src/lldp_mndp/test/lm_check.py"), "--parts", parts, "--frames",
           os.path.join(out, "lm_frames"), "--omng", os.path.join(out, "lldp_mndp"), "--init",
           os.path.join(src, "files/lldp_mndp.init"), "--image", a.image]
    return run(cmd, cwd=a.top, timeout=1800)


def main():
    ap = argparse.ArgumentParser()
    for o in ("--top", "--work", "--mips-cc", "--mips-src", "--mips-link", "--image"):
        ap.add_argument(o, required=True)
    ap.add_argument("--only")
    a = ap.parse_args()
    a.top = os.path.abspath(a.top)
    try:
        a.host_base = mutlib.compile_cmd(a.top, "build/host/lm_frames", "src/lldp_mndp/lm_core.c")
    except mutlib.Broken as e:
        print("BROKEN PROBE: %s" % e)
        return 2
    only = set(a.only.split(",")) if a.only else None
    base = os.path.join(a.top, "src/lldp_mndp")
    os.makedirs(a.work, exist_ok=True)
    bad = 0
    # the control: the unmutated copy passes every part
    src = os.path.join(a.work, "control")
    shutil.rmtree(src, ignore_errors=True)
    shutil.copytree(base, src)
    e = build(a, src, os.path.join(src, "out"), True)
    if e:
        print("BROKEN PROBE: control: %s" % e)
        return 2
    r = check(a, src, os.path.join(src, "out"), "H,Q,I")
    if r.returncode != 0:
        print("BROKEN PROBE: the control fails lm_check (rc %d):\n%s" % (r.returncode, (r.stdout + r.stderr)[-1500:]))
        return 2
    print("control: PASS")
    for name, f, needle, repl, parts, want in MUTANTS:
        if only and name not in only:
            continue
        src = os.path.join(a.work, name)
        shutil.rmtree(src, ignore_errors=True)
        shutil.copytree(base, src)
        p = os.path.join(src, f)
        t = open(p).read()
        if t.count(needle) != 1:
            print("BROKEN PROBE: %s: the needle occurs %d times in %s" % (name, t.count(needle), f))
            return 2
        open(p, "w").write(t.replace(needle, repl))
        e = build(a, src, os.path.join(src, "out"), "Q" in parts)
        if e:
            print("BROKEN PROBE: %s: %s" % (name, e))
            return 2
        r = check(a, src, os.path.join(src, "out"), parts)
        failed = {l.split()[1].rstrip(":") for l in r.stdout.splitlines() if l.startswith("FAIL ")}
        if r.returncode == 2:
            print("BROKEN PROBE: %s: lm_check rc 2:\n%s" % (name, r.stdout[-800:]))
            return 2
        if r.returncode == 1 and failed & want:
            print("%s: caught by %s" % (name, " ".join(sorted(failed & want))))
            shutil.rmtree(src, ignore_errors=True)
        else:
            bad += 1
            print("SURVIVED %s: rc %d, failed %s, want one of %s" % (name, r.returncode, sorted(failed), sorted(want)))
    if bad:
        print("[lm_mutate] FAIL: %d mutant(s) survived" % bad)
        return 1
    shutil.rmtree(os.path.join(a.work, "control"), ignore_errors=True)
    print("[lm_mutate] PASS: every mutant caught by a named check; the control passes")
    return 0


if __name__ == "__main__":
    sys.exit(main())
