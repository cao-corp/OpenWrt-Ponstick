#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""omci_encode.py - TASKS #375 harness phase 3: a tester recording's downstream text -> the exact OMCI request frames, for
omcid_exec_diff.py (which imports it) and on its own as the coverage report.

    omci_encode.py --recording <run-omci_trace.scrubbed.txt> [--mib <run-mib.scrubbed.txt>] [--helper <trace_bytes>]
                   [--json OUT] [--list]                     (the encoding of one recording, frame by frame)
    omci_encode.py --corpus <port_scoping/tester_logs> [--json OUT]       (every recording: encoded / refused per kind)
    omci_encode.py --selftest                                 (the extended-format and model unit cases; rc 0/1)

WHERE EACH BYTE COMES FROM (a frame carries one SOURCE per byte range; its VERDICT is the worst of them):
  RAW      a RAW recording (`omci_trace --raw`: "seq clock up|down len 0xFLAGS hex96") holds every byte: the downstream
           frame is fed VERBATIM (a masked dump's zeroed credential bytes: SUBST; a record the ring truncated: refused); the
           text side is the real decoder's rendering of the same bytes (trc_text), written into the caller's work dir
  TEXT    the recording's text fixes it: src/trace/rec_parse.c rp_parse (the tested text->bytes path, compiled into the
           host helper trace_bytes.c) gives a per-BIT known mask; header words, masks, every value
           the decoder printed (src/trace/trace_dec.c trc_attr_table: 16 classes).
  G988     a byte the text never prints whose value the standard fixes, given the session (INFERENCE, G.988 A.2 / 11.2):
           the MT byte's DB/AK bits 0, AR 1; device 0x0a; the baseline trailer 00 00 00 28 and the MIC (CRC-32 I.363.5 over
           bytes 0..43); padding zeros; MIB upload next / Get all alarms next sequence numbers COUNTED from the last MIB
           upload / Get all alarms; the Get all alarms retrieval mode 0; Get next = the mask of the last Get on the same
           ME + a sequence number counted from it; Test on ANI-G / ONU-G / circuit pack: select test 0x07 (self test);
           Synchronize time: the 7 time bytes zero (no time given).
  SNAP     an attribute value the text does not print (Create content in a recording made before W996 — the decoder
           prints a Create's set-by-create body since then, and those values are TEXT; Set values of the classes the decoder
           does not lay out) taken from the tester's own MIB SNAPSHOT (run-mib.scrubbed.txt: a pon_watch `meg` dump
           or omci-ng mib.json) when it is VALID for this write: the snapshot was taken after this record, holds the ME,
           the value is not scrubbed, and no later write reaches that attribute before the snapshot (a Create, a Set with
           it in the mask, a Delete, a MIB reset, or a write lib_hook injected - visible only as its "[not sent: the answer
           to a message the OLT did not send]" answer, so it counts against EVERY attribute of its ME).
  STALE    the same, but a later write intervenes (the value is the LATER one: a session that re-provisions after a MIB reset
           usually repeats itself - INFERENCE, not a fact).
  SUBST    a value the recording or the snapshot SCRUBBED (tester_report / pon_watch "[masked…]", "[blanked…]", omci_trace
           "[masked]"): substituted deterministically - an attribute of format STR by ASCII 'X' x size, any other by zeros -
           and listed in the frame's "subst" (never silent).
  ZERO     no source at all (no snapshot; the snapshot lacks the ME or holds a value of another size than omcid's table; a
           table attribute's row; a Test on a class whose select byte the standard leaves class-specific; a Create of a class
           omcid's table does not define, which the daemon refuses by class): zero bytes, the frame is fed with its kind
           recorded ("fed zero: ...").
Verdict order: RAW = TEXT < G988 < SNAP < STALE < SUBST < ZERO. REFUSED and NOT fed: a request the encoder cannot lay out at all -
a Set / Set table of a class omcid's table does not define (no attribute sizes), a mask bit for an attribute it does not
define, values that do not fit a baseline message, a Set table in a baseline message, a message the ring kept only 48
bytes of, Reboot / Commit / Activate software / the software download messages (the corpus holds none of them, 2026-10-14).

FRAME LAYOUT (G.988 Annex A, INFERENCE from the standard; the attribute model is OMCID'S OWN compiled table,
src/omcid/me_desc/omcid751_me.json - sizes, formats, the property string 'RWSAOUTPNEY' whose S = set-by-create):
  baseline: tci(2) mt(1) dev 0x0a(1) class(2) inst(2) content(32) trailer 00 00 00 28 MIC(4) = 48 bytes
  extended: tci mt dev 0x0b class inst len(2) content(len) MIC(4)
  Create: the set-by-create attributes in attribute order (+ an attribute OUR omcid appends, omcid819_later.json, fed only
  when the recording prints it — W996) · Set: mask(2) + the values in mask order · Get / Get current data:
  mask(2) · Get next: mask(2) seq(2) · Delete / MIB reset / MIB upload: none · Test: select test(1) · Synchronize time:
  year(2) month day hour minute second.

THE PROOF (run by --corpus and by omcid_exec_diff.py): every encoded frame is rendered back through the REAL decoder
(trace_bytes render = trc_text) and must give the recording's own line, header and every printed attribute value
(a scrubbed recorded value is a wildcard): decoder(encoder(line)) == line. And every bit the text fixes (rp_parse's known
mask) equals the encoded bit: encoder(decoder(frame)) == frame wherever the text holds the frame (all of it for TEXT frames).
A Create in a recording made before W996 has no attribute lines while the decoder now prints its body: such a record is
compared on its header only (its body is the snapshot's, SNAP/STALE/ZERO, exactly as before). The same for a Set of a class the
recording's decoder did not lay out (ME 281 / 310 before W1060): no attribute line, compared on its header.

LIMITS: the snapshot is the TESTER'S omcid's stored MIB, not the received bytes - a daemon that rewrites a set-by-create
value on store would make SNAP wrong (the readback check of omcid_exec_diff.py --readback measures it). G988 values are
assumptions about an OLT the text does not show. Extended-format requests: none in the corpus (2026-10-14); encoded, unit-
tested only."""
import argparse, glob, json, os, re, struct, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.normpath(os.path.join(HERE, "..", "..", "src"))
MODEL_JSON = os.path.join(SRC, "omcid", "me_desc", "omcid751_me.json")
LATER_JSON = os.path.join(SRC, "omcid", "me_desc", "omcid819_later.json")   # W996: OUR omcid's appended attributes
PURE = ["lib/str/str.c", "lib/parse/parse.c", "lib/arena/arena.c", "lib/crc32/crc32.c", "lib/sha256/sha256.c", "lib/ucf/ucf.c", "lib/uenv/uenv.c"]

ACT = {"Create": 4, "Delete": 6, "Set": 8, "Get": 9, "Get all alarms": 11, "Get all alarms next": 12, "MIB upload": 13,
       "MIB upload next": 14, "MIB reset": 15, "Test": 18, "Start software download": 19, "Download section": 20,
       "End software download": 21, "Activate software": 22, "Commit software": 23, "Synchronize time": 24, "Reboot": 25,
       "Get next": 26, "Get current data": 28, "Set table": 29}
ACT_NAME = {v: k for k, v in ACT.items()}
RANK = {"RAW": 0, "TEXT": 0, "G988": 1, "SNAP": 2, "STALE": 3, "SUBST": 4, "ZERO": 5}
TEST_SELF = {256, 263, 6}           # G.988 A.2.27: ONU-G, ANI-G, circuit pack - select test 0x07 = self test (INFERENCE)


# ------------------------------------------------------------------ framing --------------------------------------
def _crc_table():
    t = []
    for i in range(256):
        c = i << 24
        for _ in range(8):
            c = ((c << 1) ^ 0x04C11DB7) if c & 0x80000000 else (c << 1)
        t.append(c & 0xffffffff)
    return t


CRC_T = _crc_table()


def crc32_i363(data):
    c = 0xffffffff
    for b in data:
        c = ((c << 8) & 0xffffffff) ^ CRC_T[((c >> 24) ^ b) & 0xff]
    return c ^ 0xffffffff


def frame_baseline(tci, action, cls, inst, content=b""):
    if len(content) > 32:
        raise ValueError("baseline content %d > 32 bytes" % len(content))
    body = struct.pack(">HBBHH", tci, 0x40 | action, 0x0A, cls, inst) + content.ljust(32, b"\0") + b"\x00\x00\x00\x28"
    return body + struct.pack(">I", crc32_i363(body))


def frame_extended(tci, action, cls, inst, content=b""):
    if len(content) > 1966:
        raise ValueError("extended content %d > 1966 bytes" % len(content))
    body = struct.pack(">HBBHHH", tci, 0x40 | action, 0x0B, cls, inst, len(content)) + content
    return body + struct.pack(">I", crc32_i363(body))


# ------------------------------------------------------------------ omcid's own ME model --------------------------
class Model:
    """src/omcid/me_desc/omcid751_me.json (medesc.py's read of stock2's omcid ME table): per class the attributes with size,
    format and property string; S (index 2) = set-by-create"""
    def __init__(self, path=MODEL_JSON):
        d = json.load(open(path))
        self.md5 = d.get("md5")
        self.cls = {int(k): {a["n"]: a for a in v["attrs"]} for k, v in d["classes"].items()}

    def attr(self, cls, n):
        return self.cls.get(cls, {}).get(n)

    def sbc(self, cls):
        return [a for n, a in sorted(self.cls.get(cls, {}).items()) if a["prop"][2] == "S"]

    def sbc_later(self, cls):
        """W996: the set-by-create attributes OUR omcid APPENDS after stock2's (omcid819_later.json `append`, gen_model.py;
        e.g. ME 268 attribute 10) — part of the Create body the recording prints (src/trace/trace_sbc.h), NOT of the model
        above: the encoder feeds one only where the recording's text holds its value (else the byte stays padding, as it was)"""
        if not hasattr(self, "_later"):
            try:
                self._later = {int(k): v for k, v in json.load(open(LATER_JSON)).get("append", {}).items()}
            except (OSError, ValueError):
                self._later = {}
        return [a for a in self._later.get(cls, []) if a["prop"][2] == "S"]


# ------------------------------------------------------------------ the recording ------------------------------------
HDR = re.compile(r"^#(\d+) t=(\d+)s (down|up) (?:OLT>ONU|ONU>OLT) tci=0x([0-9a-f]+) (.*)$")
CNAME = r"(?: \((?:[^()]|\([^()]*\))*\))?"              # "(CTC LOID authentication (vendor-specific))"
REQ = re.compile(r"^(?P<act>[A-Za-z ]+?) request class (?P<cls>\d+)" + CNAME + r" inst 0x(?P<inst>[0-9a-f]+)"
                 r"(?: mask 0x(?P<mask>[0-9a-f]+))?(?P<rest>.*)$")
INJ = re.compile(r"^(?P<act>[A-Za-z ]+?) response class (?P<cls>\d+)" + CNAME + r" inst 0x(?P<inst>[0-9a-f]+).*"
                 r"\[not sent: the answer to a message the OLT did not send\]")
FLAGS = re.compile(r"( \[(?:secret|masked|redacted)\])+$")
ATTR_TXT = re.compile(r"^attr (\d+)(?: (.+?))? = (.*?)( \[secret\])?$")
# a header's class name, "class 441 (ONU3-G) inst" (W1138: a recording made before its class was named prints none)
CLASS_NAME = re.compile(r"( class \d+) \([^)]*\)( inst )")


def parse_text(path):
    """the records' TEXT (header after the tci + the attribute lines), keyed by seq; also the dump banners (pon_watch tick,
    uptime, records written) for the snapshot positions"""
    recs, dumps, cur_tick = {}, [], None
    last, headers_only = None, False
    for line in open(path, encoding="utf-8", errors="replace"):
        line = line.rstrip("\n")
        if line.startswith("===== omci-trace:"):
            headers_only = "message headers only" in line   # pon_watch left every attribute line out of this dump
            continue
        m = re.match(r"^# pon_watch tick=(\d+) uptime=([\d.]+)", line)
        if m:
            cur_tick = (int(m.group(1)), float(m.group(2)))
            continue
        m = re.match(r"^# omci_trace: (\d+) record\(s\) shown, (\d+) written", line)
        if m and cur_tick:
            dumps.append({"tick": cur_tick[0], "uptime": cur_tick[1], "written": int(m.group(2))})
            continue
        m = HDR.match(line)
        if m:
            seq = int(m.group(1))
            last = recs.setdefault(seq, {"seq": seq, "t": int(m.group(2)), "dir": m.group(3), "tci": int(m.group(4), 16),
                                         "text": m.group(5), "attrs": [], "headers_only": headers_only})
            if last["attrs"] and last["text"] == m.group(5):
                last = None           # a duplicate of a record already read (overlapping dumps): keep the first copy
            continue
        if last is not None and line.startswith("      ") and line.strip():
            last["attrs"].append(line.strip())
        elif not line.startswith("      "):
            last = None
    return recs, dumps


class Helper:
    """trace_bytes (host): `parse` = rp_parse, `render` = trc_text"""
    def __init__(self, path=None, workdir=None, cc="gcc"):
        if path:
            self.path = path
            return
        self.path = os.path.join(workdir, "trace_bytes")
        cmd = [cc, "-std=gnu11", "-O1", "-Wall", "-Wextra", "-Wno-unused-parameter", "-DHOST_TEST"] + \
              ["-I" + os.path.join(SRC, "..", d) for d in ("lib",)] + \
              ["-I" + os.path.join(SRC, d) for d in ("common", "omci_ngd", "trace")] + \
              ["-o", self.path, os.path.join(HERE, "trace_bytes.c"), os.path.join(SRC, "trace", "rec_parse.c"),
               os.path.join(SRC, "trace", "trace_dec.c"), os.path.join(SRC, "common", "omng_status.c")] + \
              [os.path.join(SRC, "..", p) for p in PURE]
        r = subprocess.run(cmd, capture_output=True, text=True)
        if r.returncode:
            raise RuntimeError("trace_bytes build failed: " + (r.stderr or r.stdout)[:600])

    def parse(self, recording):
        r = subprocess.run([self.path, "parse", recording], capture_output=True, text=True)
        if r.returncode:
            raise RuntimeError("trace_bytes parse failed (rc %d): %s" % (r.returncode, r.stderr[:300]))
        head, out = None, {}
        for l in r.stdout.splitlines():
            if l.startswith("#"):
                head = l
                continue
            seq, d, fl, ln, line, clk, msg, known = l.split()
            out[int(seq)] = {"seq": int(seq), "dir": int(d), "flags": int(fl), "len": int(ln), "line": int(line),
                             "clock_s": int(clk), "msg": bytes.fromhex(msg), "known": bytes.fromhex(known)}
        return head, out

    def render(self, items, mask=False):
        """items: (seq, clock, dir, len, flags, 48 bytes) -> the trc_text of each"""
        inp = "".join("%d %d %d %d %d %s\n" % (s, c, d, ln, f, m[:48].ljust(48, b"\0").hex()) for s, c, d, ln, f, m in items)
        r = subprocess.run([self.path, "render"] + (["--mask"] if mask else []), input=inp, capture_output=True, text=True)
        if r.returncode:
            raise RuntimeError("trace_bytes render failed (rc %d)" % r.returncode)
        return r.stdout.split("@@\n")[:-1]


# ------------------------------------------------------------------ the MIB snapshots ---------------------------------
MASKED, TABLE = "MASKED", "TABLE"
MEG_ME = re.compile(r"^me (\d+) 0x([0-9a-f]{4}) ")
MEG_ATTR = re.compile(r"^  attr (\d+) (.*?) (\d+)b (\w+) ([-A-Z]{11}) = (.*)$")


def _meg_value(size, v):
    if v.startswith("["):
        return MASKED
    if v == "(empty)" or v.startswith("row "):
        return TABLE
    m = re.match(r"^0x([0-9a-f]+) \(-?\d+\)$", v)
    if m:
        x = int(m.group(1), 16)
        return x.to_bytes(size, "big") if x < (1 << (8 * size)) else None
    if re.fullmatch(r"[0-9a-f]+", v) and len(v) == 2 * size:
        return bytes.fromhex(v)
    if "<" in v:                    # partly scrubbed ("41424344<tester>")
        return MASKED
    return None


def load_snapshots(mib_path, dumps, recs_text):
    """[{source, label, lo, hi, values {(cls, inst): {n: bytes|MASKED|TABLE|None}}}]: records with seq <= lo were before
    the snapshot, seq > hi after it, the rest AMBIGUOUS (treated as possibly before AND after: never a valid source)"""
    if not mib_path or not os.path.isfile(mib_path):
        return []
    lines = open(mib_path, encoding="utf-8", errors="replace").read().splitlines()
    snaps, tick, cur = [], None, None
    by_t = sorted((r["t"], s) for s, r in recs_text.items())

    def position(t0, t1, hard_hi=None):
        """lo = the last seq whose clock is before t0 (and every seq before it); hi = the last seq whose clock is <= t1"""
        lo = hi = 0
        for t, s in by_t:
            if t < int(t0):
                lo = max(lo, s)
            if t <= t1:
                hi = max(hi, s)
        # the trace dumps bound it too: a dump taken before the snapshot began saw `written` records, all before it; a
        # dump taken after the snapshot ended bounds what can have been before it
        for d in dumps:
            if d["uptime"] <= t0:
                lo = max(lo, d["written"])
            elif d["uptime"] > t1 and (hard_hi is None or d["written"] < hard_hi):
                hard_hi = d["written"]
        if hard_hi is not None:
            hi = min(max(hi, lo), hard_hi)
        return lo, max(hi, lo)
    for i, l in enumerate(lines):
        m = re.match(r"^# pon_watch tick=(\d+) uptime=([\d.]+)", l)
        if m:
            tick = (int(m.group(1)), float(m.group(2)))
            continue
        if l.startswith("===== omci-mib: dump"):
            dur = 0.0
            for l2 in lines[i:]:
                m2 = re.match(r"^# omci-mib: .* (\d+) ms$", l2)
                if m2:
                    dur = int(m2.group(1)) / 1000.0
                    break
            lo, hi = position(tick[1] if tick else 0, (tick[1] if tick else 0) + dur + 1)
            cur = {"source": "meg dump %s" % l[6:60], "label": "tick %s" % (tick[0] if tick else "?"), "lo": lo, "hi": hi,
                   "values": {}}
            snaps.append(cur)
            me = None
            for l2 in lines[i + 1:]:
                if l2.startswith("=====") or l2.startswith("# pon_watch"):
                    break
                m2 = MEG_ME.match(l2)
                if m2:
                    me = cur["values"].setdefault((int(m2.group(1)), int(m2.group(2), 16)), {})
                    continue
                m2 = MEG_ATTR.match(l2)
                if m2 and me is not None:
                    me[int(m2.group(1))] = _meg_value(int(m2.group(3)), m2.group(6))
            continue
        if l.startswith("{") and re.search(r'"tool": *"mib"', l[:80]):
            try:
                j = json.loads(l)["mib"]
            except (ValueError, KeyError):
                continue
            # src/mib/mib.uc build(): built_s = uptime_s() when the build STARTS; the omcid pipe dump (md + one meg per ME)
            # is its first phase, then template, recording (the ring read: last_seq), parse, ... - so the MIB was read in
            # [built_s, built_s + build_ms - the later phases]; a MIB reset inside it makes mib.uc write a settling
            # document instead (W760), so a complete document saw no reset in that window
            built, dur = float(j.get("built_s") or 0), float(j.get("build_ms") or 0) / 1000.0
            later = sum(v for k, v in (j.get("phase_ms") or {}).items() if k != "pipe") / 1000.0
            last = (j.get("recording") or {}).get("last_seq")
            if not j.get("complete"):
                continue
            lo, hi = position(built, built + max(dur - later, 0.0) + 1, hard_hi=last)
            cur = {"source": "mib.json built_s %s" % j.get("built_s"), "label": "tick %s" % (tick[0] if tick else "?"),
                   "lo": lo, "hi": hi, "values": {}}
            snaps.append(cur)
            for me in j.get("mes", []):
                vals = cur["values"].setdefault((me["class"], me["inst"]), {})
                for n, a in (me.get("attrs") or {}).items():
                    raw = a.get("raw")
                    if "rows" in a:
                        vals[int(n)] = TABLE
                    elif isinstance(raw, str) and re.fullmatch(r"(?:[0-9a-f]{2})+", raw):
                        vals[int(n)] = bytes.fromhex(raw)
                    else:
                        vals[int(n)] = MASKED
    return snaps


# ------------------------------------------------------------------ the encoder ------------------------------------
class Encoder:
    def __init__(self, model, helper, recording, mib=None, rendered_dir=None):
        self.model = model
        self.helper = helper
        self.recording = recording
        self.head, self.bytes = helper.parse(recording)
        # a RAW recording (`omci_trace --raw`: "seq clock dir len 0xFLAGS hex96") holds every byte: its downstream frames
        # are fed VERBATIM; its text is the REAL decoder's rendering of the same bytes (trc_text), written into the caller's
        # work dir (else a temp dir) as `<recording>.rendered.txt`, so every text-side consumer (the snapshot positions, the comparison with the
        # recorded replies) reads what omci_trace itself would have printed
        # RAW records (a raw dump, or the raw part of a MIXED recording - rp_parse reads both): the records rp_parse returned
        # that are not text records of the file
        text0, _ = parse_text(recording)
        self.raw_seqs = {sq for sq in self.bytes if sq not in text0}
        self.raw = bool(self.raw_seqs)
        self.rendered = None
        if self.raw:
            recs = [self.bytes[sq] for sq in sorted(self.raw_seqs)]
            txt = helper.render([(r["seq"], r.get("clock_s", 0), r["dir"], r["len"], r["flags"], r["msg"]) for r in recs])
            # never beside the recording (a fixture directory is read-only by contract): the caller's work dir or a temp dir
            import tempfile
            self.rendered = os.path.join(rendered_dir or tempfile.mkdtemp(prefix="omenc_raw."),
                                         os.path.basename(recording) + ".rendered.txt")
            with open(self.rendered, "w") as f:
                for l in open(recording, encoding="utf-8", errors="replace"):   # the file's own text lines first
                    if not re.match(r"^\d+ \d+ (up|down) ", l):
                        f.write(l if l.endswith("\n") else l + "\n")
                f.write("# omci_encode: the REAL decoder's rendering (trc_text) of the %d raw record(s) of %s\n" % (len(recs),
                        recording))
                for t in txt:
                    f.write(t)
            recording = self.rendered
        self.text, self.dumps = parse_text(recording)
        self.masked_dump = any("credentials MASKED" in l for l in open(recording, encoding="utf-8", errors="replace")
                               if l.startswith("# omci_trace:"))
        self.snaps = load_snapshots(mib, self.dumps, self.text)
        self.writes = self._writes()
        self.fidelity = []          # (seq, cls, inst, attr, snapshot == text) for every TEXT value that has a valid snapshot

    @staticmethod
    def partial(off, size, c0, known):
        """'' when the text fixes no bit of the value at content offset off, else a note of what it leaves out"""
        p = c0 + off
        ks = known[p:p + size] if p + size <= 48 else b""
        if not ks or not any(ks):
            return ""
        miss = sum(8 - bin(k).count("1") for k in ks)
        return "%d bit(s) not printed" % miss

    # every write to the MIB the recording shows (or implies): (seq, cls, inst, attrs|None=ALL, kind)
    def _writes(self):
        w = []
        for s in sorted(self.text):
            r = self.text[s]
            if r["dir"] == "down":
                m = REQ.match(r["text"])
                if not m:
                    continue
                act, cls, inst = m.group("act"), int(m.group("cls")), int(m.group("inst"), 16)
                if act == "Create":
                    w.append((s, cls, inst, None, "create"))
                elif act == "Set" and m.group("mask"):
                    mk = int(m.group("mask"), 16)
                    w.append((s, cls, inst, {i + 1 for i in range(16) if mk & (0x8000 >> i)}, "set"))
                elif act == "Delete":
                    w.append((s, cls, inst, None, "delete"))
                elif act == "MIB reset":
                    w.append((s, None, None, None, "mib reset"))
            else:
                m = INJ.match(r["text"])
                if m and m.group("act") in ("Create", "Set", "Delete", "Set table"):
                    w.append((s, int(m.group("cls")), int(m.group("inst"), 16), None, "lib_hook " + m.group("act")))
        return w

    def _later_write(self, seq, upto, cls, inst, n):
        for s, c, i, attrs, kind in self.writes:
            if seq < s <= upto and (c is None or (c == cls and i == inst)) and (attrs is None or n in attrs):
                return (s, kind)
        return None

    def snapshot_value(self, seq, cls, inst, n, size=None):
        """(bytes|None, source, detail) for attribute n of (cls, inst) as written by record seq; a value whose length is
        not `size` (omcid's table) is no source at all"""
        v, s, d = self._snapshot_value(seq, cls, inst, n)
        if isinstance(v, bytes) and size is not None and len(v) != size:
            return None, "ZERO", "the snapshot's value is %d bytes, omcid's table says %d" % (len(v), size)
        return v, s, d

    def _snapshot_value(self, seq, cls, inst, n):
        stale, me_seen = None, False
        for sn in self.snaps:
            if sn["lo"] < seq:            # not certainly after this record
                continue
            me_seen = me_seen or (cls, inst) in sn["values"]
            v = sn["values"].get((cls, inst), {}).get(n, "absent")
            if isinstance(v, str) and v == "absent":
                continue
            lw = self._later_write(seq, sn["hi"], cls, inst, n)
            if v is MASKED:
                return None, "SUBST", "scrubbed in the snapshot (%s)" % sn["label"]
            if v is TABLE or v is None:
                return None, "ZERO", "the snapshot holds a table / an unparsed value (%s)" % sn["label"]
            if lw is None:
                return v, "SNAP", sn["label"]
            if stale is None:
                stale = (v, "STALE", "%s; superseded by #%d (%s)" % (sn["label"], lw[0], lw[1]))
        if stale:
            return stale
        if not self.snaps:
            why = "no MIB snapshot"
        elif me_seen:
            why = "the snapshot holds ME %d 0x%04x without attr %d (not printed by meg)" % (cls, inst, n)
        else:
            why = "no snapshot after #%d holds ME %d 0x%04x" % (seq, cls, inst)
        return None, "ZERO", why

    def encode(self, seq, ctx):
        """one downstream record -> {frame, verdict, parts, subst, refusal} (frame None = refused, not fed)"""
        t = self.text.get(seq)
        b = self.bytes.get(seq)
        out = {"rec_seq": seq, "parts": [], "subst": [], "refusal": None, "frame": None, "verdict": None}
        if t is None or b is None:
            out["refusal"] = "record not parsed by rp_parse"
            return out
        m = REQ.match(t["text"])
        if not m:
            out["refusal"] = "not a request: " + t["text"][:60]
            return out
        act, cls, inst = m.group("act"), int(m.group("cls")), int(m.group("inst"), 16)
        out.update({"tci": t["tci"], "act": ACT.get(act), "act_name": act, "cls": cls, "inst": inst})
        if act not in ACT:
            out["refusal"] = "unknown message type %r" % act
            return out
        ext = "[extended]" in t["text"]
        if "first 48 kept]" in t["text"]:
            out["refusal"] = "%s: the ring kept only the first 48 bytes of a longer message" % act
            return out
        a = ACT[act]
        known, msg = b["known"], b["msg"]
        if seq in self.raw_seqs:                             # every byte recorded: fed verbatim
            if b["flags"] & 0x01:
                out["refusal"] = "%s: the ring kept only the first 48 bytes of a %d-byte message" % (act, b["len"])
                return out
            fr = bytes(msg[:b["len"]])
            hole = [i for i in range(len(fr)) if known[i] != 0xff]   # a masked dump's credential bytes (zeros)
            out["frame"] = fr
            out["parts"] = [{"off": 0, "len": len(fr), "src": "SUBST" if hole else "RAW",
                             "what": "the recorded bytes, verbatim" + (" (bytes %s masked by the dump: zeros)" % hole
                                                                       if hole else "")}]
            out["verdict"] = "SUBST" if hole else "RAW"
            if hole:
                out["subst"].append({"bytes": hole, "why": "masked in the raw dump"})
            return out
        c0 = 10 if ext else 8
        content, src = bytearray(), []      # src: per content byte (source, detail)

        def add(bs, s, d):
            content.extend(bs)
            src.extend([(s, d)] * len(bs))

        def text_bytes(off, n):
            """the n content bytes at content offset off if the text fixes every bit of them"""
            p = c0 + off
            if p + n > 48 or any(known[p + i] != 0xff for i in range(n)):
                return None
            return msg[p:p + n]
        attr_txt = {}
        for l in t["attrs"]:
            ma = ATTR_TXT.match(l)
            if ma:
                attr_txt[int(ma.group(1))] = ma.group(3)
        if a in (9, 28):                                     # Get / Get current data: the mask
            mk = text_bytes(0, 2)
            if mk is None:
                out["refusal"] = "%s: no mask in the text" % act
                return out
            add(mk, "TEXT", "mask")
            ctx["last_get"][(cls, inst)] = (mk, 0)
        elif a in (6, 15, 13, 25, 23, 22):                   # Delete, MIB reset, MIB upload, Reboot, Commit, Activate
            if a in (25, 23, 22):
                out["refusal"] = "%s: its content is not in the text and a daemon would act on it" % act
                return out
            if a in (15, 13):
                ctx["up_seq"] = 0
        elif a == 14:
            add(struct.pack(">H", ctx["up_seq"]), "G988", "MIB upload next sequence number, counted")
            ctx["up_seq"] += 1
        elif a == 11:
            add(b"\x00", "G988", "Get all alarms retrieval mode 0 (assumed)")
            ctx["aa_seq"] = 0
        elif a == 12:
            add(struct.pack(">H", ctx["aa_seq"]), "G988", "Get all alarms next sequence number, counted")
            ctx["aa_seq"] += 1
        elif a == 26:                                        # Get next: mask + seq
            lg = ctx["last_get"].get((cls, inst))
            if not lg:
                out["refusal"] = "Get next: no earlier Get on the ME to take the table mask from"
                return out
            add(lg[0], "G988", "Get next mask = the last Get's on the ME")
            add(struct.pack(">H", lg[1]), "G988", "Get next sequence number, counted from that Get")
            ctx["last_get"][(cls, inst)] = (lg[0], lg[1] + 1)
        elif a == 18:                                        # Test
            if cls in TEST_SELF:
                add(b"\x07", "G988", "Test select = 0x07 self test (assumed)")
            elif cls not in self.model.cls:
                add(b"", "G988", "Test on a class omcid does not define: no content")
            else:
                add(b"\0", "ZERO", "Test on class %d: its select-test byte is class specific and not in the text" % cls)
        elif a == 24:
            add(b"\0" * 7, "G988", "Synchronize time: the time of day not given (zeros, assumed)")
        elif a == 4:                                         # Create: the set-by-create attributes in attribute order
            if cls not in self.model.cls:            # stock2 refuses the class itself (unknown ME): fed with no content
                add(b"\0" * 32, "ZERO", "Create of class %d: not in omcid's ME table (no set-by-create layout)" % cls)
            # W996 (W991 G13): a recording made since W996 PRINTS the Create's set-by-create body (the decoder's attribute
            # lines; rp_parse's known bits): those values are the OLT's own and are fed as TEXT. A recording made before it
            # holds none, and every value comes from the snapshot as before (the END state — W961 limit 3)
            for at in self.model.sbc(cls):
                off = len(content)
                tb = text_bytes(off, at["size"])
                rv = attr_txt.get(at["n"])
                if tb is not None:
                    add(tb, "TEXT", "attr %d %s: the recorded Create body" % (at["n"], at["name"]))
                    sv, ss, _ = self.snapshot_value(seq, cls, inst, at["n"], at["size"])
                    if ss == "SNAP" and sv is not None and len(sv) == len(tb):   # the snapshot's fidelity, measured
                        self.fidelity.append((seq, cls, inst, at["n"], sv == tb))
                    continue
                pk = self.partial(off, at["size"], c0, known)
                v, s, d = self.snapshot_value(seq, cls, inst, at["n"], at["size"])
                if pk:                                          # the text fixes SOME bits (ME 84's CFI bits are not printed)
                    if s != "SNAP" or v is None or len(v) != at["size"]:
                        v, s, d = b"\0" * at["size"], "G988", "bits the text does not print assumed 0 (%s)" % pk
                    p0 = c0 + off
                    v = bytes((msg[p0 + k] & known[p0 + k]) | (v[k] & ~known[p0 + k] & 0xff) for k in range(at["size"]))
                    add(v, s, "attr %d %s: the recorded Create body + %s" % (at["n"], at["name"], d))
                    continue
                if rv is not None and rv.startswith("[") and s != "SNAP":   # printed, but scrubbed: substitute
                    v, s, d = None, "SUBST", "recorded %s" % rv[:40]
                if s == "SUBST":
                    v = (b"X" * at["size"]) if at["fmt"] == "STR" else b"\0" * at["size"]
                    out["subst"].append({"attr": at["n"], "name": at["name"], "value": v.hex(), "why": d})
                elif v is None:
                    v = b"\0" * at["size"]
                add(v, s, "attr %d %s: %s" % (at["n"], at["name"], d))
            for at in self.model.sbc_later(cls):             # W996: an appended attribute, only when the text holds it
                tb = text_bytes(len(content), at["size"])
                if tb is None:
                    break
                add(tb, "TEXT", "attr %d %s: the recorded Create body" % (at["n"], at["name"]))
        elif a in (8, 29):                                   # Set / Set table: mask + values in mask order
            mk = text_bytes(0, 2)
            if mk is None:
                out["refusal"] = "%s: no mask in the text" % act
                return out
            add(mk, "TEXT", "mask")
            mask = struct.unpack(">H", mk)[0]
            if cls not in self.model.cls:
                out["refusal"] = "%s of class %d: not in omcid's ME table (no attribute sizes)" % (act, cls)
                return out
            for i in range(16):
                if not mask & (0x8000 >> i):
                    continue
                at = self.model.attr(cls, i + 1)
                if not at:
                    out["refusal"] = "%s: mask bit for attr %d, which omcid's class %d does not define" % (act, i + 1, cls)
                    return out
                off = len(content)
                tb = text_bytes(off, at["size"])
                rv = attr_txt.get(i + 1)
                if tb is not None:
                    add(tb, "TEXT", "attr %d %s" % (i + 1, at["name"]))
                    sv, ss, _ = self.snapshot_value(seq, cls, inst, i + 1, at["size"])
                    if ss == "SNAP" and sv is not None and len(sv) == len(tb):   # the snapshot's fidelity, measured
                        self.fidelity.append((seq, cls, inst, i + 1, sv == tb))
                    continue
                pk = self.partial(off, at["size"], c0, known)
                if pk:                                          # the text fixes SOME bits (ME 84's CFI bits are not printed)
                    sv, ss, d = self.snapshot_value(seq, cls, inst, i + 1, at["size"])
                    if ss != "SNAP" or sv is None or len(sv) != at["size"]:
                        sv, ss, d = b"\0" * at["size"], "G988", "bits the text does not print assumed 0 (%s)" % pk
                    p0 = c0 + off
                    v = bytes((msg[p0 + k] & known[p0 + k]) | (sv[k] & ~known[p0 + k] & 0xff) for k in range(at["size"]))
                    add(v, ss, "attr %d %s: text + %s" % (i + 1, at["name"], d))
                    continue
                if rv is not None and rv.startswith("["):     # printed, but scrubbed: substitute
                    v, s, d = self.snapshot_value(seq, cls, inst, i + 1, at["size"])
                    if s not in ("SNAP",):
                        v = (b"X" * at["size"]) if at["fmt"] == "STR" else b"\0" * at["size"]
                        s, d = "SUBST", "recorded %s" % rv[:40]
                        out["subst"].append({"attr": i + 1, "name": at["name"], "value": v.hex(), "why": d})
                    add(v, s, "attr %d %s: %s" % (i + 1, at["name"], d))
                    continue
                if at["fmt"] == "TBL" and a == 8:
                    v, s, d = None, "ZERO", "a table row the text does not print (the snapshot holds the whole table)"
                else:
                    v, s, d = self.snapshot_value(seq, cls, inst, i + 1, at["size"])
                if s == "SUBST":
                    v = (b"X" * at["size"]) if at["fmt"] == "STR" else b"\0" * at["size"]
                    out["subst"].append({"attr": i + 1, "name": at["name"], "value": v.hex(), "why": d})
                elif v is None:
                    v = b"\0" * at["size"]
                add(v, s, "attr %d %s: %s" % (i + 1, at["name"], d))
            if not ext and len(content) > 32:
                out["refusal"] = "Set: the values of mask 0x%04x (%d bytes) do not fit a baseline message" % (mask, len(content) - 2)
                return out
            if a == 29 and not ext:
                out["refusal"] = "Set table in a baseline message"
                return out
        else:
            out["refusal"] = "%s: the encoder does not lay out this message type" % act
            return out
        try:
            fr = (frame_extended if ext else frame_baseline)(t["tci"], a, cls, inst, bytes(content))
        except ValueError as e:
            out["refusal"] = "%s: %s" % (act, e)
            return out
        # the header must be what the text fixes (rp_parse known bits)
        for i in range(c0 if not ext else 8):
            if (fr[i] ^ msg[i]) & known[i]:
                out["refusal"] = "BUG: header byte %d disagrees with the text" % i
                return out
        out["frame"] = fr
        # parts: runs of one source over the CONTENT (padding after the last byte = G988)
        parts, cur = [], None
        for k, (s, d) in enumerate(src):
            if cur and cur[2] == s and cur[3] == d:
                cur[1] += 1
            else:
                cur = [c0 + k, 1, s, d]
                parts.append(cur)
        out["parts"] = [{"off": p[0], "len": p[1], "src": p[2], "what": p[3]} for p in parts]
        out["verdict"] = max([p[2] for p in parts] + ["TEXT"], key=lambda s: RANK[s]) if parts else "TEXT"
        if out["verdict"] == "ZERO":
            out["refusal_fed"] = sorted({p[3].split(": ", 1)[-1] for p in parts if p[2] == "ZERO"})
        return out

    def encode_all(self):
        ctx = {"up_seq": 0, "aa_seq": 0, "last_get": {}}
        res = []
        for s in sorted(self.text):
            if self.text[s]["dir"] != "down":
                continue
            res.append(self.encode(s, ctx))
        return res

    def trust(self, frames):
        """each frame's TRUST: the worst verdict of itself and of every earlier frame that wrote its ME (a Create filled
        with zeros taints every later Set on that ME). Pointers between MEs are not followed (LIMITS)."""
        worst = {}
        for f in frames:
            if f["frame"] is None:
                continue
            key = (f["cls"], f["inst"])
            t = max([f["verdict"], worst.get(key, "TEXT")], key=lambda v: RANK[v])
            f["trust"] = t
            if f["act"] in (4, 8, 29):
                worst[key] = max([worst.get(key, "TEXT"), f["verdict"]], key=lambda v: RANK[v])
            elif f["act"] == 15:
                worst = {}
        injected = {(c, i) for s, c, i, at, k in self.writes if k.startswith("lib_hook")}
        for f in frames:
            f["lib_hook_me"] = (f.get("cls"), f.get("inst")) in injected
        return frames

    def readback(self, frames, tci0=0x7f00):
        """Get frames that read back every attribute value the feed wrote from a VALID snapshot that no later record
        overwrites: the daemon's stored value must equal the tester's snapshot - the end-to-end proof that a SNAP byte sits
        where omcid reads it (Create layout = omcid's own table). A value a later MIB reset wipes is read back just BEFORE
        that reset (each Get carries "before_seq", None = after the whole feed); one a later Create / Set / Delete / lib_hook
        write touches is not read back."""
        last = max(self.text) if self.text else 0
        want = {}
        for f in frames:
            if f["frame"] is None or f["act"] not in (4, 8):
                continue
            for p in f["parts"]:
                m = re.match(r"attr (\d+) ", p["what"])
                if p["src"] != "SNAP" or not m:
                    continue
                n = int(m.group(1))
                at = self.model.attr(f["cls"], n)
                if not at or at["prop"][0] != "R" or at["fmt"] == "TBL":
                    continue
                lw = self._later_write(f["rec_seq"], last, f["cls"], f["inst"], n)
                if lw and lw[1] != "mib reset":
                    continue
                want.setdefault((lw[0] if lw else None, f["cls"], f["inst"]), {})[n] = f["frame"][p["off"]:p["off"] + p["len"]]
        out, k = [], 0
        for (before, cls, inst), attrs in sorted(want.items(), key=lambda kv: (kv[0][0] or 1 << 40, kv[0][1], kv[0][2])):
            chunk, size = {}, 0
            for n in sorted(attrs):
                if size + len(attrs[n]) > 25 and chunk:
                    out.append((before, cls, inst, chunk))
                    chunk, size = {}, 0
                chunk[n] = attrs[n]
                size += len(attrs[n])
            if chunk:
                out.append((before, cls, inst, chunk))
        res = []
        for before, cls, inst, chunk in out:
            mask = 0
            for n in chunk:
                mask |= 0x8000 >> (n - 1)
            tci = tci0 + k
            k += 1
            res.append({"rec_seq": None, "tci": tci, "act": 9, "cls": cls, "inst": inst, "label": "readback",
                        "frame": frame_baseline(tci, 9, cls, inst, struct.pack(">H", mask)), "verdict": "TEXT",
                        "before_seq": before, "readback": {n: v.hex() for n, v in chunk.items()}})
        return res

    def mibcompare(self, tci0=0x7a00):
        """Gets of EVERY readable, non-table attribute of every ME the LAST snapshot holds (its bytes known), appended after
        the feed: the daemon's whole MIB against the unit's end state (each frame carries "mibcompare": the expected bytes).
        Unlike --readback these values were not all WRITTEN by the feed (template defaults, ONU-owned state, counters), so
        a difference is reported, not failed; between two daemons the replies are compared byte for byte."""
        if not self.snaps:
            return []
        res, k = [], 0
        for (cls, inst), vals in sorted(self.snaps[-1]["values"].items()):
            chunk, size = {}, 0
            outs = []
            for n in sorted(vals):
                v, at = vals[n], self.model.attr(cls, n)
                if not isinstance(v, bytes) or not at or at["prop"][0] != "R" or at["fmt"] == "TBL" or len(v) != at["size"] \
                        or len(v) > 25:
                    continue
                if size + len(v) > 25 and chunk:
                    outs.append(chunk)
                    chunk, size = {}, 0
                chunk[n] = v
                size += len(v)
            if chunk:
                outs.append(chunk)
            for ch in outs:
                mask = 0
                for n in ch:
                    mask |= 0x8000 >> (n - 1)
                tci = tci0 + k
                k += 1
                res.append({"rec_seq": None, "tci": tci, "act": 9, "cls": cls, "inst": inst, "label": "mibcompare",
                            "frame": frame_baseline(tci, 9, cls, inst, struct.pack(">H", mask)), "verdict": "TEXT",
                            "mibcompare": {n: v.hex() for n, v in ch.items()}})
        return res

    # ---- the proof ----
    def prove(self, frames):
        """decoder(encoder(line)) == line (trc_text on the encoded frame vs the recorded text; a recorded value in
        brackets is a wildcard) and encoder(decoder(frame)) == frame on every bit the text fixes. Returns a summary."""
        items, idx = [], []
        for f in frames:
            if f["frame"] is None:
                continue
            t = self.text[f["rec_seq"]]
            b = self.bytes[f["rec_seq"]]
            items.append((f["rec_seq"], t["t"], 0, b["len"], b["flags"], f["frame"]))
            idx.append(f)
        rendered = self.helper.render(items, mask=self.masked_dump) if items else []
        # D38 (W815): a recording made before W815 carries " [secret]" (and, masked, " [masked]") on classes the CURRENT
        # credential rule no longer holds (IP host config data, large string: PERSONAL since W815). The decoder fails closed
        # on such a record (the SECRET flag, no credential byte: everything past the header is masked, the attribute mask
        # too). Those records are rendered again WITHOUT the flag: when the current rule finds no credential in them (no
        # " [secret]" of its own), their header is compared without the trailing marks — the recorded values in brackets
        # stay wildcards, as for any scrubbed value. Counted in "pre_d38_secret" (DATA, W820: 8 tester sessions failed the
        # round trip on their ME 134 Sets after W815).
        pre = [i for i, (f, txt) in enumerate(zip(idx, rendered))
               if self.text[f["rec_seq"]]["text"].endswith("[secret]") and (items[i][4] & 0x02)]
        again = {}
        if pre:
            items2 = [(it[0], it[1], it[2], it[3], it[4] & ~0x02, it[5]) for it in (items[i] for i in pre)]
            for i, txt in zip(pre, self.helper.render(items2, mask=False)):
                again[i] = txt
        n_pre = n_post = n_unnamed = 0
        bad_text, bad_bits, n_bits = [], [], 0
        for k, (f, txt) in enumerate(zip(idx, rendered)):
            t = self.text[f["rec_seq"]]
            b = self.bytes[f["rec_seq"]]
            lines = txt.rstrip("\n").split("\n")
            want_hdr = "#%d t=%ds down OLT>ONU tci=0x%04x %s" % (t["seq"], t["t"], t["tci"], t["text"])
            if t["headers_only"]:
                # pon_watch's headers-only dump: no attribute line, and a credential record's " [secret]" (omci_trace
                # without --mask) became " [redacted]"
                ok = FLAGS.sub("", lines[0]) == FLAGS.sub("", want_hdr)
            else:
                ok = lines[0] == want_hdr
            if not ok and k in again:
                l2 = again[k].rstrip("\n").split("\n")
                if "[secret]" not in l2[0] and FLAGS.sub("", l2[0]) == FLAGS.sub("", want_hdr):
                    lines, ok = l2, True
                    n_pre += 1
            # W1447 FH: the reverse of D38's case — a class the credential rule took in AFTER the recording was made (W1439:
            # 65323, 65349) is printed by the current decoder with its trailing " [masked] [secret]", the recording without:
            # the header is compared without those marks; an attribute line the recording printed still has to match
            if not ok and FLAGS.search(lines[0]) and not FLAGS.search(want_hdr) and FLAGS.sub("", lines[0]) == want_hdr:
                lines = [want_hdr] + lines[1:]
                ok = True
                n_post += 1
            # W1138: a class the RECORDING's decoder had no name for (ME 441 before W1135) prints "class 441 inst"; the current
            # decoder names it ("class 441 (ONU3-G) inst"). Only the name is new: the header is compared without it.
            if not ok and CLASS_NAME.search(lines[0]) and not CLASS_NAME.search(want_hdr) and \
                    CLASS_NAME.sub(r"\1\2", lines[0]) == want_hdr:
                lines = [want_hdr] + lines[1:]
                ok = True
                n_unnamed += 1
            got_attrs = [] if t["headers_only"] else [l.strip() for l in lines[1:]]
            # W996: the decoder prints a Create request's set-by-create body since W996; a recording made before it holds
            # none of those lines, so its Create is compared on the header (its body's source is the snapshot: SNAP/STALE)
            if f.get("act") == 4 and not t["attrs"]:
                got_attrs = []
            # W1060: likewise a Set of a class the RECORDING's decoder did not lay out (ME 281 / 310 until W1060): it printed no
            # attribute line — a decoder that lays a class out prints at least one for any non-zero mask (a value or the
            # note that ends its walk) — so it is compared on the header, its values the snapshot's (SNAP/STALE/ZERO) as before
            if f.get("act") == 8 and not t["attrs"] and not t["headers_only"]:
                got_attrs = []
            if ok and len(got_attrs) != len(t["attrs"]):
                ok = False
            if ok:
                for g, w in zip(got_attrs, t["attrs"]):
                    mw = ATTR_TXT.match(w)
                    mg = ATTR_TXT.match(g)
                    if mw and mw.group(3).startswith("["):
                        if not mg or mg.group(1) != mw.group(1):
                            ok = False
                    elif g != w:
                        ok = False
            f["roundtrip_text"] = ok
            if not ok:
                bad_text.append({"seq": f["rec_seq"], "want": [want_hdr] + t["attrs"], "got": lines})
            fr = f["frame"].ljust(48, b"\0")
            n_bits += sum(bin(k).count("1") for k in b["known"])
            diff = [i for i in range(48) if (fr[i] ^ b["msg"][i]) & b["known"][i]]
            f["roundtrip_bits"] = not diff
            if diff:
                bad_bits.append({"seq": f["rec_seq"], "bytes": diff})
        fid_bad = [x for x in self.fidelity if not x[4]]
        return {"frames": len(idx), "text_equal": len(idx) - len(bad_text), "bits_equal": len(idx) - len(bad_bits),
                "pre_d38_secret": n_pre, "post_rule_secret": n_post, "unnamed_class": n_unnamed,
                "known_bits": n_bits, "bad_text": bad_text[:20], "bad_bits": bad_bits[:20],
                "headers_only": sum(1 for f in idx if self.text[f["rec_seq"]]["headers_only"]),
                "snapshot_fidelity": {"compared": len(self.fidelity), "differ": len(fid_bad),
                                      "differ_rows": [list(x[:4]) for x in fid_bad[:20]]}}


def summarise(frames):
    from collections import Counter, defaultdict
    by_v, kinds, per = Counter(), Counter(), defaultdict(Counter)
    for f in frames:
        v = "REFUSED" if f["frame"] is None else f["verdict"]
        by_v[v] += 1
        per[f.get("act_name", "?")][v] += 1
        if f["frame"] is None:
            kinds[re.sub(r"\d+", "N", f["refusal"] or "?")] += 1
        elif f["verdict"] == "ZERO":
            for k in f.get("refusal_fed", []):
                kinds["fed zero: " + re.sub(r"0x[0-9a-f]+|#\d+|\d+", "N", k)] += 1
    return {"verdicts": dict(by_v), "per_type": {k: dict(v) for k, v in per.items()}, "refusal_kinds": dict(kinds)}


def selftest():
    fails = 0

    def ck(name, cond):
        nonlocal fails
        print(("ok   " if cond else "FAIL ") + name)
        fails += not cond
    f = frame_baseline(0x1234, 9, 257, 0, b"\x40\x00")
    ck("baseline: 48 bytes, trailer 00000028, MIC over 0..43", len(f) == 48 and f[40:44] == b"\0\0\0\x28" and
       struct.unpack(">I", f[44:])[0] == crc32_i363(f[:44]))
    # the phase-1 frame builder's output for the same request (omcid_exec_diff.baseline) - byte for byte
    ck("baseline: equals phase 1's builder (Get ONU2-G 0x4000)", f.hex() ==
       "1234490a010100004000" + "00" * 30 + "00000028" + "%08x" % crc32_i363(bytes.fromhex("1234490a010100004000" + "00" * 30 + "00000028")))
    e = frame_extended(0x0001, 8, 171, 0x0101, b"\x04\x00" + bytes(range(16)))
    ck("extended: dev 0x0b, length word, content, MIC over header+content", e[3] == 0x0B and
       struct.unpack(">H", e[8:10])[0] == 18 and e[10:28] == b"\x04\x00" + bytes(range(16)) and
       struct.unpack(">I", e[-4:])[0] == crc32_i363(e[:-4]) and len(e) == 10 + 18 + 4)
    try:
        frame_baseline(1, 4, 268, 1, b"\0" * 33)
        ck("baseline: refuses content > 32 bytes", False)
    except ValueError:
        ck("baseline: refuses content > 32 bytes", True)
    mdl = Model()
    sbc = [(a["n"], a["size"]) for a in mdl.sbc(268)]
    ck("model: ME 268 set-by-create = 1,2,3,4,5,7,9 (Port-ID 2, T-CONT 2, dir 1, TM US 2, TD US 2, PQ DS 2, TD DS 2)",
       sbc == [(1, 2), (2, 2), (3, 1), (4, 2), (5, 2), (7, 2), (9, 2)])
    ck("model: ME 262 T-CONT has no set-by-create attribute (an ONU-created ME)", mdl.sbc(262) == [])
    ck("meg value: 0x0107 (263) -> 2 bytes", _meg_value(2, "0x0107 (263)") == b"\x01\x07")
    ck("meg value: hex string of the size", _meg_value(4, "48575443") == b"HWTC")
    ck("meg value: scrubbed -> MASKED", _meg_value(4, "[masked: personal, no consent]") is MASKED and
       _meg_value(8, "41424344<tester>") is MASKED)
    ck("meg value: a table -> TABLE", _meg_value(8, "(empty)") is TABLE and _meg_value(8, "row 001e<mac>") is TABLE)
    return 1 if fails else 0


def find_mib(recording):
    p = os.path.join(os.path.dirname(recording), "run-mib.scrubbed.txt")
    return p if os.path.isfile(p) else None


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--recording")
    ap.add_argument("--mib", default=None, help="the MIB snapshot (default: run-mib.scrubbed.txt beside the recording)")
    ap.add_argument("--corpus", help="every */run-omci_trace.scrubbed.txt under this directory")
    ap.add_argument("--helper", default=None, help="a built trace_bytes (default: built into a temp dir with gcc)")
    ap.add_argument("--list", action="store_true", help="print every frame's verdict and sources")
    ap.add_argument("--json", default="")
    ap.add_argument("--selftest", action="store_true")
    a = ap.parse_args()
    if a.selftest:
        return selftest()
    import tempfile
    tmp = tempfile.mkdtemp(prefix="omenc.")
    try:
        helper = Helper(a.helper, tmp)
    except RuntimeError as e:
        print("omci_encode: BROKEN PROBE: %s" % e)
        return 2
    model = Model()
    recs = [a.recording] if a.recording else sorted(glob.glob(os.path.join(a.corpus or "", "*", "run-omci_trace.scrubbed.txt")))
    if not recs:
        print("omci_encode: BROKEN PROBE: no recording")
        return 2
    report, rc = {}, 0
    for r in recs:
        mib = a.mib if (a.mib and a.recording) else find_mib(r)
        enc = Encoder(model, helper, r, mib, rendered_dir=tmp)
        frames = enc.encode_all()
        proof = enc.prove(frames)
        s = summarise(frames)
        name = os.path.basename(os.path.dirname(r))
        report[name] = {"snapshots": [{k: v for k, v in sn.items() if k != "values"} for sn in enc.snaps],
                        "rp_parse": enc.head, "summary": s, "proof": proof}
        print("== %s (%d downstream; snapshots: %s)" % (name, len(frames),
              "; ".join("%s lo #%d hi #%d" % (sn["source"][:30], sn["lo"], sn["hi"]) for sn in enc.snaps) or "none"))
        print("   verdicts %s" % json.dumps(s["verdicts"], sort_keys=True))
        for k, v in sorted(s["per_type"].items()):
            print("     %-22s %s" % (k, json.dumps(v, sort_keys=True)))
        for k, v in sorted(s["refusal_kinds"].items(), key=lambda kv: -kv[1]):
            print("     refused/zero x%-4d %s" % (v, k))
        print("   PROOF: %d encoded; decoder(encoder(line)) == line for %d (%d of them header-only); every text-fixed bit "
              "equal for %d (%d bits); snapshot vs printed value (valid snapshots): %d compared, %d differ"
              % (proof["frames"], proof["text_equal"], proof["headers_only"], proof["bits_equal"], proof["known_bits"],
                 proof["snapshot_fidelity"]["compared"], proof["snapshot_fidelity"]["differ"]))
        for x in proof["bad_text"][:3]:
            print("     TEXT DIFF #%d\n       want %s\n       got  %s" % (x["seq"], x["want"], x["got"]))
        for x in proof["bad_bits"][:3]:
            print("     BITS DIFF #%d bytes %s" % (x["seq"], x["bytes"]))
        if proof["text_equal"] != proof["frames"] or proof["bits_equal"] != proof["frames"]:
            rc = 1
        if a.list:
            for f in frames:
                print("   #%-5d %-20s %3s 0x%04x %-7s %s" % (f["rec_seq"], f.get("act_name", "?"), f.get("cls", ""),
                      f.get("inst", 0), "REFUSED" if f["frame"] is None else f["verdict"],
                      f["refusal"] or "; ".join("%s@%d+%d %s" % (p["src"], p["off"], p["len"], p["what"][:50])
                                                for p in f["parts"] if p["src"] != "TEXT")))
        report[name]["frames"] = [{k: (v.hex() if isinstance(v, bytes) else v) for k, v in f.items()} for f in frames]
    if a.json:
        json.dump(report, open(a.json, "w"), indent=1)
    import shutil
    shutil.rmtree(tmp, ignore_errors=True)
    return rc


if __name__ == "__main__":
    sys.exit(main())
