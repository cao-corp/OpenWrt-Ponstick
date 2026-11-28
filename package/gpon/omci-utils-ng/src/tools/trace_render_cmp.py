#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""trace_render_cmp.py — TEST ONLY: omci_trace renders two recordings of the same messages (OUR omcid's logs, e.g. two omcid
builds fed one OLT session: omcid_exec_diff --ours-b) EXACTLY alike, except the DECLARED differences.

    trace_render_cmp.py --trace OMCI_TRACE [--qemu QEMU] OLD NEW [--json-report FILE] [--quiet]

OLD, NEW = two omcid logs of the same session (the same messages in the same order). (Until W1352 OLD could be the old hook
library's version-2 ring — the rules below still name its differences; omci_trace no longer reads it.) omci_trace renders both in every
mode — text, --json, --raw, --assist, --pcap - and the --mask form of each — and every record the two hold IN COMMON (by seq)
must render byte for byte the same once the declared differences are normalised (DESIGN_N2_POLICY_STAGE.md §2.11,
IMPL_P1_RECORDER.md §3):
  D1 the clock: format 2's t= / clock_s is the stats page's 2-s clock (0 without omci_ngd), format 3's the writer's own
     CLOCK_MONOTONIC second (pcap: + its milliseconds) — every clock value is compared as "?"
  D2 the header: "it holds the last N" (format 2 its 1023 slots, format 3 the records it holds), the record count shown, the
     JSON ring's slots / created_s and format 3's "format" / "bytes"; --assist's "held" / "total" / "count"
  D3 a message longer than 48 bytes: format 2 kept 48 ("[N bytes, first 48 kept]", flag 0x01), format 3 keeps it whole — its
     record is compared on the header line without the marker (text), on seq / dir / len (JSON, raw, pcap) only
  D4 format 3's "mono_ms" / "origin" on every JSON record — dropped, on BOTH sides when OLD is a format-3 log too
     (two omcid builds after N2.6, `omcid_exec_diff --ours-b`: their own clocks; TASKS #632 N2.5, W825)
  D5 the records held: format 3 may hold OLDER records than format 2's 1023 slots — only seqs both hold are compared, and
     format 2 may hold none that format 3 lacks
Exit 0 every rendering equal after D1-D5 · 1 a difference (printed: mode, seq, both lines) · 2 broken (a recording does not
read, omci_trace fails, no common record). Importable: compare(trace, qemu, old, new) -> (ok, report dict)."""
import argparse, json, os, re, struct, subprocess, sys

T_CLOCK = re.compile(r"^(#\d+ )t=\d+s ")
HOLDS = re.compile(r"\(it holds the last \d+\)")
SHOWN = re.compile(r"^# omci_trace: \d+ record\(s\) shown, ")
TRUNC_MARK = re.compile(r" \[(\d+) bytes, first \d+ kept\]")
REC_HDR = re.compile(r"^#(\d+) ")


def run(trace, qemu, path, args):
    cmd = ([qemu] if qemu else []) + [trace, "--file", path] + args
    env = dict(os.environ)
    env.setdefault("QEMU_CPU", "34Kf")
    p = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, env=env, timeout=120)
    return p.returncode, p.stdout


def text_blocks(out):
    """{seq: [lines]} of a text rendering (the header line apart)"""
    blocks, cur = {}, None
    lines = out.decode("latin-1").split("\n")
    head = lines[0] if lines and lines[0].startswith("# omci_trace:") else None
    for ln in lines[1 if head else 0:]:
        m = REC_HDR.match(ln)
        if m:
            cur = int(m.group(1))
            blocks[cur] = [T_CLOCK.sub(r"\1t=? ", ln)]
        elif cur is not None and ln:
            blocks[cur].append(ln)
    if head:
        head = HOLDS.sub("(it holds the last ?)", SHOWN.sub("# omci_trace: ? record(s) shown, ", head))
    return head, blocks


def cmp_text(a, b, diffs, mode):
    ha, ba = text_blocks(a)
    hb, bb = text_blocks(b)
    if ha != hb:
        diffs.append((mode, "header", ha, hb))
    common = sorted(set(ba) & set(bb))
    for s in sorted(set(ba) - set(bb)):
        diffs.append((mode, s, "\n".join(ba[s]), "(not in the new recording)"))
    for s in common:
        x, y = ba[s], bb[s]
        if TRUNC_MARK.search(x[0]):                       # D3: the new record is whole — its header line, marker out
            if TRUNC_MARK.sub("", x[0]) != y[0]:
                diffs.append((mode, s, x[0], y[0]))
            continue
        if x != y:
            diffs.append((mode, s, "\n".join(x), "\n".join(y)))
    return len(common)


def cmp_raw(a, b, diffs, mode):
    ra = {int(l.split()[0]): l.split(" ") for l in a.decode().splitlines() if l}
    rb = {int(l.split()[0]): l.split(" ") for l in b.decode().splitlines() if l}
    for s in sorted(set(ra) - set(rb)):
        diffs.append((mode, s, " ".join(ra[s]), "(not in the new recording)"))
    for s in sorted(set(ra) & set(rb)):
        x, y = list(ra[s]), list(rb[s])
        x[1] = y[1] = "?"
        if int(x[4], 16) & 1:                             # D3
            x[4] = "0x%02x" % (int(x[4], 16) & ~1)
            y[5] = y[5][:96]
        if x != y:
            diffs.append((mode, s, " ".join(ra[s]), " ".join(rb[s])))
    return len(set(ra) & set(rb))


def json_records(out):
    d = json.loads(out.decode())
    return d, {r["seq"]: r for r in d.get("records", [])}


def cmp_json(a, b, diffs, mode):
    da, ra = json_records(a)
    db, rb = json_records(b)
    ha, hb = dict(da), dict(db)
    for h in (ha, hb):
        h.pop("records", None)
        ring = dict(h.get("ring") or {})
        for k in ("slots", "created_s", "format", "bytes"):
            ring.pop(k, None)
        h["ring"] = ring
    if ha != hb:
        diffs.append((mode, "header", json.dumps(ha, sort_keys=True), json.dumps(hb, sort_keys=True)))
    for s in sorted(set(ra) - set(rb)):
        diffs.append((mode, s, json.dumps(ra[s]), "(not in the new recording)"))
    for s in sorted(set(ra) & set(rb)):
        x, y = dict(ra[s]), dict(rb[s])
        for k in ("mono_ms", "origin"):
            y.pop(k, None)
            x.pop(k, None)                                # (OLD a format-3 log too — two omcid builds, W825: the same rule)
        x["clock_s"] = y["clock_s"] = "?"
        if x.get("truncated"):                            # D3
            x = {k: x.get(k) for k in ("seq", "dir", "len", "tci", "type", "class", "inst")}
            y = {k: y.get(k) for k in ("seq", "dir", "len", "tci", "type", "class", "inst")}
        if x != y:
            diffs.append((mode, s, json.dumps(ra[s], sort_keys=True), json.dumps(rb[s], sort_keys=True)))
    return len(set(ra) & set(rb))


def cmp_assist(a, b, diffs, mode):
    da, db = json.loads(a.decode()), json.loads(b.decode())
    for d in (da, db):
        for k in ("held", "total", "count"):
            d.pop(k, None)
    ra = {r["seq"]: r for r in da.get("records", [])}
    rb = {r["seq"]: r for r in db.get("records", [])}
    ia = {r["seq"]: r for r in da.get("identity", [])}
    ib = {r["seq"]: r for r in db.get("identity", [])}
    for src, dst, what in ((ra, rb, "records"), (ia, ib, "identity")):
        for s in sorted(set(src) - set(dst)):
            diffs.append((mode, s, json.dumps(src[s]), "(not in the new %s)" % what))
        for s in sorted(set(src) & set(dst)):
            x, y = dict(src[s]), dict(dst[s])
            x["t"] = y["t"] = "?"
            if x != y:
                diffs.append((mode, s, json.dumps(src[s], sort_keys=True), json.dumps(dst[s], sort_keys=True)))
    if {k: v for k, v in da.items() if k not in ("records", "identity")} != \
            {k: v for k, v in db.items() if k not in ("records", "identity")}:
        diffs.append((mode, "header", json.dumps(da)[:200], json.dumps(db)[:200]))
    return len(set(ra) & set(rb)) + len(set(ia) & set(ib))


def pcap_frames(b):
    out, o = [], 24
    while o + 16 <= len(b):
        ts, us, cap, orig = struct.unpack(">IIII", b[o:o + 16])
        out.append((cap, orig, b[o + 16:o + 16 + cap]))
        o += 16 + cap
    return out


def cmp_pcap(a, b, seqs_a, seqs_b, diffs, mode):
    fa, fb = pcap_frames(a), pcap_frames(b)
    if len(fa) != len(seqs_a) or len(fb) != len(seqs_b):
        diffs.append((mode, "frames", "%d frames / %d records" % (len(fa), len(seqs_a)), "%d / %d" % (len(fb), len(seqs_b))))
        return 0
    ma, mb = dict(zip(seqs_a, fa)), dict(zip(seqs_b, fb))
    for s in sorted(set(ma) & set(mb)):
        (ca, oa, pa), (cb, ob, pb) = ma[s], mb[s]
        if oa != ca:                                      # D3: format 2 cut it — the first 62 bytes and orig_len
            if oa != ob or pa != pb[:ca]:
                diffs.append((mode, s, pa.hex(), pb.hex()))
            continue
        if (ca, oa, pa) != (cb, ob, pb):
            diffs.append((mode, s, pa.hex(), pb.hex()))
    return len(set(ma) & set(mb))


def compare(trace, qemu, old, new, workdir=None):
    """(ok, report): report = {mode: compared records, 'diffs': [...], 'broken': None|why}"""
    rep = {"diffs": [], "broken": None}
    seqs = {}
    for path, tag in ((old, "old"), (new, "new")):
        rc, out = run(trace, qemu, path, ["--raw"])
        if rc != 0:
            rep["broken"] = "omci_trace --raw on the %s recording: rc %d" % (tag, rc)
            return False, rep
        seqs[tag] = [int(l.split()[0]) for l in out.decode().splitlines() if l]
    if not set(seqs["old"]) & set(seqs["new"]):
        rep["broken"] = "no record in common (old %d, new %d)" % (len(seqs["old"]), len(seqs["new"]))
        return False, rep
    for mask in ([], ["--mask"]):
        for mode in ("text", "json", "raw", "assist", "pcap"):
            args = list(mask) + ({"text": [], "json": ["--json"], "raw": ["--raw"], "assist": ["--assist"],
                                  "pcap": ["--pcap", "-"]}[mode])
            name = mode + ("+mask" if mask else "")
            ra, oa = run(trace, qemu, old, args)
            rb, ob = run(trace, qemu, new, args)
            if ra != 0 or rb != 0:
                rep["diffs"].append((name, "rc", str(ra), str(rb)))
                continue
            if mode == "text":
                rep[name] = cmp_text(oa, ob, rep["diffs"], name)
            elif mode == "json":
                rep[name] = cmp_json(oa, ob, rep["diffs"], name)
            elif mode == "raw":
                rep[name] = cmp_raw(oa, ob, rep["diffs"], name)
            elif mode == "assist":
                rep[name] = cmp_assist(oa, ob, rep["diffs"], name)
            else:
                rep[name] = cmp_pcap(oa, ob, seqs["old"], seqs["new"], rep["diffs"], name)
    rep["old_records"], rep["new_records"] = len(seqs["old"]), len(seqs["new"])
    rep["common"] = len(set(seqs["old"]) & set(seqs["new"]))
    return not rep["diffs"], rep


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--trace", required=True)
    ap.add_argument("--qemu", default="")
    ap.add_argument("--json-report")
    ap.add_argument("--quiet", action="store_true")
    ap.add_argument("old")
    ap.add_argument("new")
    a = ap.parse_args()
    ok, rep = compare(a.trace, a.qemu, a.old, a.new)
    if a.json_report:
        with open(a.json_report, "w") as f:
            json.dump(rep, f, indent=1, default=str)
    if rep["broken"]:
        print("trace_render_cmp: BROKEN PROBE: " + rep["broken"])
        sys.exit(2)
    for d in rep["diffs"][:40]:
        print("DIFF %s seq %s\n  old: %s\n  new: %s" % d)
    if not a.quiet or not ok:
        print("trace_render_cmp: %s — %d old / %d new records, %d in common; compared per mode: %s"
              % ("EQUAL" if ok else "DIFFERENT (%d)" % len(rep["diffs"]), rep["old_records"], rep["new_records"], rep["common"],
                 ", ".join("%s %d" % (k, v) for k, v in rep.items() if isinstance(v, int) and k not in
                           ("old_records", "new_records", "common"))))
    sys.exit(0 if ok else 1)


if __name__ == "__main__":
    main()
