#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""trace_equiv.py — W714 P1 (r626): the C reading of the OMCI recording, `omci_trace --assist`, is held to the REFERENCE, diagnose.uc
trace_norm over `omci_trace --json`, so the two selection rules cannot drift.

    trace_equiv.py --rootfs <root-lantiq> --lib <dir of diagnose.uc> --trace <omci_trace> --mkring <trace_mkring>
                   --corpus <port_scoping/tester_logs> --work <abs dir> [-v]

RECORDINGS (each written by trace_mkring as OUR omcid's log, with omcid's own writer, big-endian, run under qemu — the --json the
reference reads carries the log's extras, mono_ms / origin; W1352: no version-2 ring any more):
  golden / off / wrap   trace_mkring's sessions (an ME 148 password, extended and short messages, recording off, 2051 records)
  real330               the golden session's --raw records cycled to 330 (W714's "real300": the ~540 B/record of a real ring)
  tester                EVERY port_scoping/tester_logs/*/run-omci_trace.scrubbed.txt, rebuilt by omci_rules replay's own parser
                        (`trace_mkring text FILE FILL`), each with the unknown bytes 00, ff and 5a (three different results /
                        attribute values where the recording blanked them)
  fixtures              every assistant scenario's recording (assist_test.py SCENARIOS) turned into messages (--raw lines)
VIEWS per ring: --last 300 (what the engine reads) and the whole ring; on some rings also --mask and --since 100.
CHECKS
  pair      for every (ring, view): `%J` of trace_norm(--json) == `%J` of trace_assist_doc(--assist) — one target-ucode
            process for all pairs (trace_equiv.uc); --assist printed a document read_trace accepts (c_doc)
  rc        a ring that is not one (bad magic, too small, missing): --assist exits like --json (2, nothing on stdout, the reason
            on stderr); --assist with --json is a usage error (2)
  collect   D.collect on a root with the REAL omci_trace reads the --assist document == trace_norm(--json), argv --assist
            --last 300; an omci_trace that refuses --assist (rc 1) is NOT read again as --json (#658 W910 D1: omci_trace
            ships in the package assist depends on): the recording is unavailable, reason rc-1, and --json never runs
  coverage  the pairs carry > 2000 records, identity reads, >= 20 records with attrs (W771: T-CONT Sets), recording-off
            documents, every tester recording, >= 20 fixtures
rc 0 PASS · 1 a check failed · 2 BROKEN PROBE (no qemu / ucode / binaries / corpus, the driver printed no JSON).
LIMITATIONS: the C decoder decodes no Create values, so `attrs` of a downstream Create of ME 47 / 171 is {} on both sides for
every ring here (the rule is compared, the attrs branch only through the decoder's other classes: none reach it). The attrs
of a downstream Set of ME 262 (W771) ARE compared: every tester recording's T-CONT Sets and the edge lines' 0x00FF / 0xFFFF; the
fixtures' tolerant spellings (IMPL §2.3) are not omci_trace's — their messages are rebuilt from the fields, not the spellings.
"""
import argparse, concurrent.futures, glob, hashlib, json, os, shutil, subprocess, sys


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
QEMU = shutil.which("qemu-mips-static")
TYPES_AK_ONLY = (16, 17)          # Alarm, AVC: neither AR nor AK


class Run:
    def __init__(self, a, check):
        self.a, self.check = a, check
        self.env = dict(os.environ, QEMU_CPU="34Kf")

    def mips(self, argv, timeout=120):
        p = subprocess.run([QEMU, "-cpu", "34Kf"] + argv, capture_output=True, timeout=timeout, env=self.env)
        return p.returncode, p.stdout, p.stderr

    def ucode(self, script, args, timeout=900):
        e = dict(self.env, OMCI_ASSIST_LIB=self.a.lib)
        p = subprocess.run([QEMU, "-cpu", "34Kf", "-L", self.a.rootfs] + qemu_target.args(self.a.rootfs) + [os.path.join(self.a.rootfs, "usr/bin/ucode"), "-L",
                            os.path.join(self.a.rootfs, "usr/lib/ucode"), script] + list(args),
                           capture_output=True, text=True, timeout=timeout, env=e)
        return p.returncode, p.stdout, p.stderr


def raw_of_fixture(recs):
    """the assistant's fixture records -> omci_trace --raw lines (baseline messages rebuilt from the fields)"""
    out = []
    for i, r in enumerate(recs):
        if not isinstance(r, dict):
            continue
        d = {"down": 0, "up": 1}.get(r.get("dir"))
        ty, cls, inst = r.get("type"), r.get("class"), r.get("inst", 0)
        if d is None or not isinstance(ty, int) or not isinstance(cls, int) or not isinstance(inst, int):
            continue
        m = bytearray(48)
        tci = 0x8000 + (i & 0x7fff)
        m[0], m[1] = tci >> 8, tci & 0xff
        m[2] = (ty & 0x1f) | (0 if (d and ty in TYPES_AK_ONLY) else (0x20 if d else 0x40))
        m[3] = 0x0a
        m[4], m[5], m[6], m[7] = cls >> 8, cls & 0xff, (inst >> 8) & 0xff, inst & 0xff
        res = r.get("result")
        attrs = [x for x in (r.get("attrs") or []) if isinstance(x, dict) and isinstance(x.get("index"), int)
                 and isinstance(x.get("raw"), str)]
        mask = 0
        vals = b""
        for x in sorted(attrs, key=lambda x: x["index"]):
            mask |= 0x8000 >> (x["index"] - 1)
            vals += bytes.fromhex(x["raw"])
        up = r.get("uploaded")
        if d and ty == 14 and isinstance(up, dict) and isinstance(up.get("class"), int):
            c = bytes([up["class"] >> 8, up["class"] & 0xff, (up.get("inst", 0) >> 8) & 0xff, up.get("inst", 0) & 0xff,
                       mask >> 8, mask & 0xff]) + vals
        elif d and isinstance(res, int):
            c = bytes([res & 0xff]) + ((bytes([mask >> 8, mask & 0xff]) + vals) if ty == 9 else b"")
        else:
            c = b""
        c = c[:32]
        m[8:8 + len(c)] = c
        m[43] = 0x28
        ln = 44 if d else 48
        seq = r["seq"] if isinstance(r.get("seq"), int) and r["seq"] > 0 else i + 1
        clk = r["clock_s"] if isinstance(r.get("clock_s"), int) and r["clock_s"] >= 0 else 0
        out.append("%d %d %s %d 0x00 %s" % (seq, clk, "up" if d else "down", ln, m.hex()))
    return out


def edge_lines():
    """the rule's corners, as --raw lines: every answer result (busy 6 among them), identity reads that failed or carry other
    attributes too, an identity upload of instance 1, Creates of 47 / 171 both ways, an AVC, an extended Get answer, a short
    message and a foreign device id"""
    out, seq = [], [0]

    def msg(d, mt, cls, inst, content, dev=0x0A, ln=None):
        m = bytearray(48)
        seq[0] += 1
        m[0], m[1] = 0x90, seq[0] & 0xff
        m[2], m[3] = mt, dev
        m[4], m[5], m[6], m[7] = cls >> 8, cls & 0xff, inst >> 8, inst & 0xff
        c = bytes(content)[:40 if dev == 0x0B else 32]
        m[8:8 + len(c)] = c
        if dev == 0x0A:
            m[43] = 0x28
        out.append("%d %d %s %d 0x00 %s" % (seq[0], 500 + seq[0], "up" if d else "down", ln or (44 if d else 48), m.hex()))

    AR, AK = 0x40, 0x20
    vid, ver, eq = b"HWTC", b"V5.0".ljust(14, b"\0"), b"EQ-EDGE".ljust(20, b"\0")
    for res in (0, 1, 2, 3, 4, 5, 6, 7, 9, 15):             # answers to a Set / a Create of 268 / a Create of 47 and 171
        msg(1, AK | 8, 262, 0x8001, [res])
        msg(1, AK | 4, 268, 0x0101, [res])
        msg(1, AK | 4, 47, 0x0102, [res])
        msg(1, AK | 4, 171, 0x0103, [res])
        # an identity Get answered with this result: ONU-G vendor + version, ONU2-G equipment id + OMCC, software image version
        msg(1, AK | 9, 256, 0, bytes([res, 0xC0, 0x00]) + vid + ver)
        msg(1, AK | 9, 257, 0, bytes([res, 0xC0, 0x00]) + eq + b"\xa0")
        msg(1, AK | 9, 7, 1, bytes([res, 0x80, 0x00]) + ver)
    msg(0, AR | 4, 47, 0x0102, bytes([0, 1, 1, 1, 0x01, 0x01]))      # Creates downstream
    msg(0, AR | 4, 171, 0x0103, bytes([2, 0, 8]))
    # W771 (#526 FX1, IOP 0x02): the T-CONT's Alloc-ID written downstream — a real one, the GPON "unassigned" 0x00FF, the
    # XG-PON 0xFFFF, and a Set of the policy only (attrs {"3": …}); the attrs of a downstream Set of ME 262 are compared
    for v in (519, 0x00FF, 0xFFFF):
        msg(0, AR | 8, 262, 0x8000, bytes([0x80, 0x00, v >> 8, v & 0xff]))
    msg(0, AR | 8, 262, 0x8001, bytes([0x20, 0x00, 0x01]))
    msg(1, AK | 14, 2, 0, bytes([0, 7, 0, 1, 0x80, 0]) + ver)         # MIB upload next: software image 1, ONU-G (3 attrs), 257
    msg(1, AK | 14, 2, 0, bytes([1, 0, 0, 0, 0xE0, 0]) + vid + ver + b"SN000001")
    msg(1, AK | 14, 2, 0, bytes([1, 1, 0, 0, 0xC0, 0]) + eq + b"\xa0")
    msg(1, AK | 14, 2, 0, bytes([1, 1, 0, 0]))                       # cut: no mask
    msg(1, 17, 256, 0, bytes([0x01, 0x00, 0x01]))                    # AVC
    msg(1, AK | 9, 256, 0, bytes([0, 0xC0, 0]) + vid + ver, dev=0x0B, ln=48)   # extended
    msg(0, AR | 9, 256, 0, bytes([0xC0, 0]))
    msg(1, AK | 9, 999, 3, bytes([4]))
    out.append("%d 900 up 5 0x00 %s" % (seq[0] + 1, (b"\x81\x01\x29\x0a\x00" + bytes(43)).hex()))   # short
    m = bytearray(48); m[0:8] = b"\x81\x02\x29\x0c\x01\x00\x00\x00"
    out.append("%d 901 down 48 0x00 %s" % (seq[0] + 2, m.hex()))                                      # foreign device id
    return out


def main_run(a, check, verbose=False):
    R = Run(a, check)
    W = os.path.abspath(a.work)
    if os.path.lexists(W):
        shutil.rmtree(W)
    os.makedirs(W)
    rings = {}                                         # name -> path

    def mk(name, *args):
        p = os.path.join(W, name + ".log")
        rc, o, e = R.mips([a.mkring, p] + list(args))
        if rc:
            return None
        rings[name] = p
        return p

    for sc in ("golden", "off", "wrap"):
        if not mk(sc, sc):
            print("trace_equiv: BROKEN PROBE: trace_mkring %s failed" % sc)
            return 2
    # real330: the golden session's records cycled (seq / clock renumbered)
    rc, raw, _ = R.mips([a.trace, "--raw", "--file", rings["golden"]])
    lines = [l for l in raw.decode().splitlines() if l.strip()]
    cyc = []
    for k in range(330):
        f = lines[k % len(lines)].split(" ")
        f[0], f[1] = str(k + 1), str(1000 + k // 3)
        cyc.append(" ".join(f))
    p = os.path.join(W, "real330.raw")
    open(p, "w").write("\n".join(cyc) + "\n")
    mk("real330", "text", p, "00")
    p = os.path.join(W, "edge.raw")
    open(p, "w").write("\n".join(edge_lines()) + "\n")
    if not mk("edge", "text", p, "00"):
        print("trace_equiv: BROKEN PROBE: trace_mkring text (edge) failed")
        return 2
    # every tester recording, three fills
    tester = sorted(glob.glob(os.path.join(a.corpus, "*", "run-omci_trace.scrubbed.txt")))
    if not tester:
        print("trace_equiv: BROKEN PROBE: no tester recording under %s" % a.corpus)
        return 2
    tnames = []
    for path in tester:
        lab = os.path.basename(os.path.dirname(path))
        for fill in ("00", "ff", "5a"):
            if mk("t_%s_%s" % (lab, fill), "text", path, fill):
                tnames.append(lab)
    # the assistant's fixture recordings (assist_test.py builders), each distinct one once
    sys.path.insert(0, HERE)
    import assist_test as T                            # noqa: E402
    seen, nfix = set(), 0
    for name in sorted(T.SCENARIOS):
        try:
            b = T.build(name)
        except Exception:                              # a builder needing a resource absent here: not a fixture ring
            continue
        tr = b.get("trace")
        recs = tr.get("records") if isinstance(tr, dict) else None
        if not isinstance(recs, list) or not recs:
            continue
        rl = raw_of_fixture(recs)
        h = hashlib.md5("\n".join(rl).encode()).hexdigest()
        if not rl or h in seen:
            continue
        seen.add(h)
        p = os.path.join(W, "fx_%s.raw" % name)
        open(p, "w").write("\n".join(rl) + "\n")
        if mk("fx_" + name, "text", p, "00"):
            nfix += 1
    # the views
    jobs = []
    extra = {"golden", "real330", "off", "edge"} | {n for n in rings if n.startswith("t_2026-10-07")}
    for n, p in sorted(rings.items()):
        views = [["--last", "300"], []]
        if n in extra:
            views += [["--mask", "--last", "300"], ["--since", "100"]]
        for v in views:
            jobs.append((n, p, v))

    def one(j):
        n, p, v = j
        tag = "%s%s" % (n, ("_" + "_".join(x.strip("-") for x in v)) if v else "_all")
        jf, af = os.path.join(W, tag + ".json"), os.path.join(W, tag + ".assist")
        r1, o1, e1 = R.mips([a.trace, "--json", "--file", p] + v)
        r2, o2, e2 = R.mips([a.trace, "--assist", "--file", p] + v)
        open(jf, "wb").write(o1)
        open(af, "wb").write(o2)
        return tag, r1, r2, jf, af, len(o1), len(o2)

    with concurrent.futures.ThreadPoolExecutor(max_workers=min(8, os.cpu_count() or 2)) as ex:
        res = list(ex.map(one, jobs))
    pairs = []
    for tag, r1, r2, jf, af, n1, n2 in res:
        check(r1 == 0 and r2 == 0, "trace_equiv %s: --json and --assist exit 0 (%d, %d)" % (tag, r1, r2))
        pairs.append(("pair:%s:%s" % (jf, af), tag, n1, n2))
    # the rings that are not rings: --assist exits as --json does, nothing on stdout
    for sc in ("badmagic", "small"):
        mk(sc, sc)
    for n, p in (("badmagic", rings.get("badmagic")), ("small", rings.get("small")), ("missing", os.path.join(W, "none.ring"))):
        r1, o1, _ = R.mips([a.trace, "--json", "--file", p])
        r2, o2, e2 = R.mips([a.trace, "--assist", "--file", p])
        # (W855: the reason is plain text — "... is not an OMCI recording" / "no OMCI recording" — never "BROKEN PROBE")
        check(r1 == r2 == 2 and o2 == b"" and b"OMCI recording" in e2 and b"BROKEN PROBE" not in e2,
              "trace_equiv rc %s: --assist exits 2 like --json, nothing on stdout, the reason on stderr (%d, %d)" % (n, r1, r2))
    rc, out, err = R.mips([a.trace, "--assist", "--json", "--file", rings["golden"]])
    check(rc == 2 and out == b"", "trace_equiv rc: --assist with --json is a usage error (rc %d; W855: usage errors are rc 2)" % rc)
    # collect end to end: the REAL omci_trace (and one that refuses --assist: no --json fallback since W910) in a root
    croots = []
    for kind, ring in (("real", rings.get("t_%s_00" % tnames[-1])), ("old", rings.get("t_%s_00" % tnames[-1])),
                       ("off", rings["off"])):
        r = os.path.join(W, "root_" + kind)
        os.makedirs(os.path.join(r, "var/run/omci-ng"))
        os.makedirs(os.path.join(r, "usr/sbin"))
        shutil.copy(ring, os.path.join(r, "var/run/omci-ng/omci.log"))       # (TASKS #632 N2.6: diagnose.uc looks for omcid's log)
        w = os.path.join(r, "usr/sbin/omci_trace")
        refuse = '[ "$1" = --assist ] && { echo "usage" >&2; exit 1; }\n' if kind == "old" else ""
        open(w, "w").write('#!/bin/sh\necho "$*" > "%s/trace.argv"\n%sexec env QEMU_CPU=34Kf %s -cpu 34Kf %s --file %s "$@"\n' % (
            r, refuse, QEMU, os.path.abspath(a.trace), os.path.join(r, "var/run/omci-ng/omci.log")))
        os.chmod(w, 0o755)
        rc, o, _ = R.mips([a.trace, "--json", "--last", "300", "--file", ring])
        open(os.path.join(r, "ref.json"), "wb").write(o)
        croots.append((kind, r))
    rc, out, err = R.ucode(os.path.join(HERE, "trace_equiv.uc"), [p[0] for p in pairs] + ["collect:" + r for _, r in croots])
    try:
        got = json.loads(out)
    except ValueError:
        print("trace_equiv: BROKEN PROBE: the driver printed no JSON (rc %d): %s" % (rc, err[-1500:]))
        return 2
    tot = {"records": 0, "identity": 0, "off": 0, "attrs": 0, "bytes_json": 0, "bytes_assist": 0}
    for arg, tag, n1, n2 in pairs:
        x = got.get(arg, {})
        check(x.get("same") is True and x.get("c_doc") is True,
              "trace_equiv %s: --assist == trace_norm(--json) (%s)" % (tag, json.dumps(x.get("diff") or x)[:2500]))
        if verbose:
            print("     %s: records %s identity %s count %s total %s held %s; %d B json, %d B assist" % (
                tag, x.get("records"), x.get("identity"), x.get("count"), x.get("total"), x.get("held"), n1, n2))
        tot["records"] += x.get("records") or 0
        tot["identity"] += x.get("identity") or 0
        tot["attrs"] += x.get("attrs") or 0
        tot["off"] += x.get("available") is False
        if tag.endswith("_last_300") and not tag.endswith("_mask_last_300"):
            tot["bytes_json"] += n1
            tot["bytes_assist"] += n2
    for kind, r in croots:
        x = got.get("collect:" + r, {})
        if kind == "old":
            # (the wrapper logs its argv BEFORE refusing: a --json run after the refusal would overwrite it)
            check(x.get("argv") == "--assist --last 300" and x.get("reason") == "rc-1" and x.get("records") == 0,
                  "trace_equiv collect (an omci_trace refusing --assist): the recording is unavailable (rc-1), no --json "
                  "fallback (%s)" % json.dumps(x)[:1500])
            continue
        check(x.get("same") is True and (x.get("argv") == "--assist --last 300") and (x.get("records", 0) > 0 or kind == "off"),
              "trace_equiv collect (%s omci_trace): D.collect's recording == trace_norm(--json) (%s)" % (
                  kind, json.dumps(x)[:1500]))
    # W771: records carrying decoded attrs (downstream T-CONT Sets: the tester recordings' and the edge lines') — the attrs
    # branch of the rule is compared only when some pair carries them
    check(tot["records"] > 2000 and tot["identity"] > 10 and tot["off"] >= 2 and tot["attrs"] >= 20 and
          len(set(tnames)) == len(tester) and nfix >= 10,
          "trace_equiv coverage: %d pairs, %d records, %d identity reads, %d with attrs, %d recording-off documents, "
          "%d tester recordings x3, %d fixture recordings" % (len(pairs), tot["records"], tot["identity"], tot["attrs"], tot["off"],
                                                              len(set(tnames)), nfix))
    print("trace_equiv: %d pairs; --last 300 views: %d B of --json vs %d B of --assist" % (
        len(pairs), tot["bytes_json"], tot["bytes_assist"]))
    return 0


def main():
    ap = argparse.ArgumentParser()
    for k in ("rootfs", "lib", "trace", "mkring", "corpus", "work"):
        ap.add_argument("--" + k, required=True)
    ap.add_argument("-v", "--verbose", action="store_true")
    a = ap.parse_args()
    if not QEMU or not os.access(os.path.join(a.rootfs, "usr/bin/ucode"), os.X_OK) or not os.access(a.trace, os.X_OK) or \
            not os.access(a.mkring, os.X_OK):
        print("trace_equiv: BROKEN PROBE: no qemu-mips-static, target ucode, omci_trace or trace_mkring")
        return 2
    fails = []

    def check(c, what):
        if not c:
            fails.append(what)
            print("FAIL " + what)
        elif a.verbose:
            print("ok   " + what)
        return c
    rc = main_run(a, check, a.verbose)
    if rc:
        return rc
    print("trace_equiv: %s (%d failed)" % ("FAIL" if fails else "PASS", len(fails)))
    if not fails:
        shutil.rmtree(os.path.abspath(a.work), ignore_errors=True)     # (kept on a failure, to be read)
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
