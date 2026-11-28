#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""mecmgr_sweep.py — W1342 (W1334 step 2, W1306 S3): THE MecMgr SWEEP — a generated OLT session that asks the G-010G-R's own
OMCI daemon about every class it answers in its ALU mode, and its answers kept as a fixture beside the recorded sessions
(tools/corpus/mecmgr_sweep/), so what OUR omcid shows the OLT under the g010g_r persona can be diffed against the OEM's own
answer class by class — not only on the classes six recorded sessions happened to use (W1306 §2.5).

THE FEED (`feed`): a MIB reset, then per class of the G-010G-R's table document in its default (ALU) mode — the classes
gen_oem_classes.expand() gives the g010g_r device, per class the default mode's own entry (`mode` alu) or else the entry of no
mode, not `known: false`, release variants (`when`) left out (classes()) — in class order:
  Get      of the instance the G-010G-R's template creates (persona/g010g_r.ini: MecMgr's ALU-mode upload, W1137), every
           attribute the OEM's class defines, in masks whose values fit one baseline answer (25 bytes; a table attribute alone),
           as an OLT asks — one Get naming all fourteen of ME 65301's attributes crashed MecMgr in the harness (SIGSEGV, W1342)
  Create   of instance 0x0f01 (an id no template uses), set-by-create content all zero
  Set      of that template instance (else 0x0f01) — the OEM-writable attributes whose values fit one baseline frame, zero; a
           class with none: its first attribute (a Set of a read-only attribute)
  Get      of instance 0xfffe (absent everywhere), its first attribute
each a baseline frame (48 bytes: TCI, AR | type, 0x0a, class, instance, 32 content bytes, 00 00 00 28, the AAL5 CRC-32), one
`k hex96` line per frame — the feed W1171's harness takes.
THE ANSWERS: MecMgr (3FE49717AOCK38) run offline in its image box on that feed (W1137's harness, W1171's run_feed.sh — outside
the repository: the image is not ours to ship) and mec2rec.py's recording of it, stored as tools/corpus/mecmgr_sweep/
run-omci_trace.txt (+ BUILD.txt, the identity the replay types: the G-010G-R's) — a household-form session corpus_run.py
replays (`--household tools/corpus/mecmgr_sweep --config identity`) and oem_answer_diff.py diffs (`--ledger
oem_ledgers/cig_g010gr.json --expect-open mecmgr_sweep/open_rows.json`). THE SWEEP'S EXIT IS ITS REGISTER (W1334 §5.3 M1b finding
2), never "0 OPEN": open_rows.json holds every difference expected OPEN, each under its cause and, where no part closes the
cause, the question that settles the row; the diff is rc 0 iff the OPEN set equals it (a NEW difference or a STALE row fails),
and a row leaves in the commit that closes it.

    mecmgr_sweep.py feed --out FILE      write the feed
    mecmgr_sweep.py feed-m1 --out FILE   write M1's feed (below)
    mecmgr_sweep.py check                each fixture's feed equals what its generator writes now (the table document or
                                         the template moved: re-run MecMgr), and the register loads and names only requests
                                         the fixture holds — rc 0 · 1 a feed differs or the register is refused · 2 absent

M1 (W1334 §5.3 3a, a MEASUREMENT — the architect's positive control of W1342's ME 24 run, kept as a fixture: m1_created/):
MIB reset; MIB upload + 232 upload-next; Create ME 45 #0x0f01 and ME 130 #0x0f01 (created by the OLT, not PM) and ME 24
#0x0101 (PM); a Get of each (attribute 1); MIB upload + 232 upload-next. MecMgr answers each Create 0 and its second upload
announces 217: ME 45, ME 130 and the two MEs it makes beside them (46 #0x0f01, 305 #0x0f01), and no ME 24. Replayed through
this module under g010g_r and diffed (oem_answer_diff, upload by upload), it answers whether the module makes what MecMgr
makes beside an OLT bridge / mapper; its rows are REPORTED, not fixed (W1334 §8.3).
    mecmgr_sweep.py --selftest           the frame encoding (a recorded frame re-encoded byte for byte) and the feed's shape

LIMITS. One mode (ALU, the template's); one instance per class (the template's first, else the created one); zero values —
a Set the OEM refuses for its VALUE is MecMgr's answer to zero, not to a real configuration; the answers are those of
MecMgr in W1137's harness (no EEPROM, optics, LAN PHY or second image slot: W1137 §5), so a value the harness cannot produce
differs for that reason (the ledger's rows say which).
"""
import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
PRESETS = os.path.join(HERE, "..", "..", "src", "presets")
FIXTURE = os.path.join(HERE, "mecmgr_sweep")
REGISTER = os.path.join(FIXTURE, "open_rows.json")
sys.path.insert(0, PRESETS)
sys.path.insert(0, HERE)
import gen_oem_classes  # noqa: E402

DOC = "cig_3FE49717AOCK38"
TEMPLATE = os.path.join(PRESETS, "persona", "g010g_r.ini")
NEW_INST, ABSENT_INST = 0x0F01, 0xFFFE
MT_CREATE, MT_SET, MT_GET, MT_MIB_RESET = 4, 8, 9, 15


def aal5_crc(data):
    crc = 0xFFFFFFFF
    for b in data:
        crc ^= b << 24
        for _ in range(8):
            crc = ((crc << 1) ^ 0x04C11DB7) & 0xFFFFFFFF if crc & 0x80000000 else (crc << 1) & 0xFFFFFFFF
    return crc ^ 0xFFFFFFFF


def frame(tci, mt, cls, inst, content=b""):
    """a baseline OMCI frame of 48 bytes, AR set"""
    body = tci.to_bytes(2, "big") + bytes([0x40 | mt, 0x0A]) + cls.to_bytes(2, "big") + inst.to_bytes(2, "big") + \
        content[:32].ljust(32, b"\0") + bytes([0, 0, 0, 0x28])
    return body + aal5_crc(body).to_bytes(4, "big")


def template_instances(path=TEMPLATE):
    """{class: first instance} of the template's lines (`[*?]CLASS INSTANCE …`)"""
    out = {}
    for line in open(path, encoding="utf-8"):
        f = line.split()
        if not f or f[0].startswith(("#", ";")):
            continue
        if f[0] in ("*", "?"):
            f = f[1:]
        if len(f) < 2:
            continue
        try:
            c, i = int(f[0], 0), int(f[1], 0)
        except ValueError:
            continue
        out.setdefault(c, i)
    return out


def classes():
    """[(class, [attrs])] of the table document's DEFAULT mode — its last, unconditional one (CIG: alu) — in class order, read in
    the entry form of W1344 (gen_oem_classes.expand, "a variant"): per class the default mode's own entry (`mode` = its name)
    where it has one, else the entry of no mode; an entry of another mode, and a release variant (`when`: an OLT-G version, which
    a MIB reset's blank row is not), are not the default mode's; `known: false` = the class is not answered in that mode.
    (W1400: until then this read step 2's form — a mode's entries marked by `when` alone — and so, from step 4 on, took the
    cig mode's six classes 289, 350-353, 367 into the ALU feed through their entry of no mode.) An attribute the entry lists
    and names `unsupported` (W1334 part M31: the OEM's record HOLDS it — a Create's content carries it — and answers no Get, Set
    or upload of it) is not one the OEM's class defines, so the sweep asks no Get or Set of it (W1334 part M34: from part M31
    the generator read the five vendor classes 502, 505, 508, 509, 529 — every attribute held — as classes with attributes,
    and so wrote a Set and a Get MecMgr was never asked: the feed DIFFERED from the fixture)"""
    known, entries, _ = gen_oem_classes.expand({"file": DOC}, PRESETS, template=True)
    dflt = gen_oem_classes.modes_of(gen_oem_classes.load_tables(DOC, PRESETS), DOC)[-1]["name"]
    own, base = {}, {}
    for e in entries:
        if "when" in e or e["class"] not in known:
            continue
        if e.get("mode") == dflt:
            own.setdefault(e["class"], e)
        elif "mode" not in e:
            base.setdefault(e["class"], e)
    out = {}
    for cls in sorted(set(own) | set(base)):
        e = own.get(cls, base.get(cls))
        if e.get("known") is not False:
            held = set(e.get("unsupported") or [])
            out[cls] = [a for a in e.get("attrs") or [] if a["n"] not in held]   # (part M34: a held attribute is not asked)
    return sorted(out.items())


def mask_of(ns):
    m = 0
    for n in ns:
        m |= 0x8000 >> (n - 1)
    return m


def get_groups(attrs, budget=25):
    """the attributes in consecutive groups whose values fit one baseline Get answer (a table attribute, or one larger than the
    budget, alone)"""
    out, cur, used = [], [], 0
    for a in attrs:
        big = a.get("table") or a["size"] > budget
        if cur and (big or used + a["size"] > budget):
            out.append(cur)
            cur, used = [], 0
        cur.append(a["n"])
        used += a["size"]
        if big:
            out.append(cur)
            cur, used = [], 0
    if cur:
        out.append(cur)
    return out


def feed():
    """[(k, frame bytes)]"""
    inst = template_instances()
    out, tci = [], 0x0100

    def put(mt, cls, i, content=b""):
        nonlocal tci
        out.append((len(out), frame(tci, mt, cls, i, content)))
        tci += 1
    put(MT_MIB_RESET, 2, 0)
    for cls, attrs in classes():
        here = inst.get(cls)
        if here is not None and attrs:
            for grp in get_groups(attrs):
                put(MT_GET, cls, here, mask_of(grp).to_bytes(2, "big"))
        put(MT_CREATE, cls, NEW_INST)
        wr, used = [], 0
        for a in attrs:
            if "W" in a.get("access", "") and not a.get("table") and used + a["size"] <= 30:
                wr.append(a["n"])
                used += a["size"]
        if not wr and attrs:
            wr, used = [attrs[0]["n"]], min(attrs[0]["size"], 30)
        if wr:
            put(MT_SET, cls, here if here is not None else NEW_INST, mask_of(wr).to_bytes(2, "big") + bytes(used))
        if attrs:
            put(MT_GET, cls, ABSENT_INST, mask_of([attrs[0]["n"]]).to_bytes(2, "big"))
    return out


def feed_m1():
    """[(k, frame bytes)] — M1's feed, byte for byte the one MecMgr answered (W1334's s/rev3_ctl_feed.py: TCI from 0x0300)"""
    out, tci = [], 0x0300

    def put(mt, cls, i, content=b""):
        nonlocal tci
        out.append((len(out), frame(tci, mt, cls, i, content)))
        tci += 1
    put(MT_MIB_RESET, 2, 0)
    for r in range(2):
        if r == 1:
            put(MT_CREATE, 45, NEW_INST)
            put(MT_CREATE, 130, NEW_INST)
            put(MT_CREATE, 24, 0x0101, b"\x00\x00")
            for cls, i in ((45, NEW_INST), (130, NEW_INST), (24, 0x0101)):
                put(MT_GET, cls, i, b"\x80\x00")
        put(13, 2, 0)
        for q in range(232):
            put(14, 2, 0, q.to_bytes(2, "big"))
    return out


def register_check(path=REGISTER, trace=os.path.join(FIXTURE, "run-omci_trace.txt")):
    """the register (open_rows.json) loads under oem_answer_diff's own rules, and every row names a request the fixture holds —
    its sequence number a downstream frame of that action, class and instance (a row no replay could produce is refused here,
    before a replay). -> 0 · 1 refused · 2 absent"""
    import oem_answer_diff as OD
    if not os.path.exists(path):
        print("mecmgr_sweep: no register at %s" % path)
        return 2
    try:
        reg = OD.load_register(path)
    except (OD.Broken, ValueError) as e:
        print("mecmgr_sweep: the register is refused: %s" % e)
        return 1
    down = {s: b for s, d, b in OD.records(trace) if d == "down"}
    bad = []
    for r in reg.values():
        b = down.get(r["seq"])
        if b is None or OD.ACT.get(b[2] & 0x1F) != r["action"] or (b[4] << 8 | b[5], b[6] << 8 | b[7]) != (r["class"], r["inst"]):
            bad.append(r)
    for r in bad:
        print("mecmgr_sweep: register row names no such request of the fixture: %s" % json.dumps(r))
    print("mecmgr_sweep: %s %s (%d rows)" % (os.path.relpath(path, HERE) if path == REGISTER else os.path.basename(path),
                                             "names the fixture's requests" if not bad else "REFUSED", len(reg)))
    return 1 if bad else 0


def text(frames):
    return "".join("%d %s\n" % (k, f.hex()) for k, f in frames)


def selftest():
    bad = 0
    rec = "4bcf4f0a000200000000000000000000000000000000000000000000000000000000000000000000000000289741e146"
    got = frame(0x4BCF, MT_MIB_RESET, 2, 0)
    got = bytes([got[0], got[1], 0x4F]) + got[3:44]
    got = got + aal5_crc(got).to_bytes(4, "big")
    ok = got.hex() == rec
    bad += not ok
    print("  %-4s a recorded MIB reset re-encoded byte for byte (the AAL5 CRC-32)" % ("PASS" if ok else "FAIL"))
    fr = feed()
    ok = len(fr) > 100 and fr[0][1][2] == 0x40 | MT_MIB_RESET and all(len(f) == 48 for _, f in fr)
    bad += not ok
    print("  %-4s the feed: a MIB reset first, %d frames of 48 bytes" % ("PASS" if ok else "FAIL", len(fr)))
    cl = [c for c, _ in classes()]
    ok = 7 in cl and 268 in cl and 287 not in cl and 441 not in cl
    bad += not ok
    print("  %-4s the classes: ME 7 and 268 asked, 287 / 441 (not the G-010G-R's) not" % ("PASS" if ok else "FAIL"))
    # W1400: the default mode read in W1344's entry form — the cig mode's classes (an entry of no mode beside an alu entry
    # `known: false`) are not asked; the step-2 reading (`when` alone marks a mode) took them in
    cig = (289, 350, 351, 352, 353, 367)
    ok = not any(c in cl for c in cig)
    bad += not ok
    print("  %-4s the classes: the cig mode's own (289, 350-353, 367: not known in alu) not asked" % ("PASS" if ok else "FAIL"))
    # W1334 part M34: an attribute the entry names `unsupported` (held by the OEM's record, answered by no Get or Set: part M31)
    # is not asked — a class whose every attribute is held gets its Create alone (502, one of the G-010G-R's five vendor classes)
    known, entries, _ = gen_oem_classes.expand({"file": DOC}, PRESETS, template=True)
    held = {e["class"] for e in entries if e.get("unsupported") and "when" not in e}
    kinds = [(f[2] & 0x1F, f[4] << 8 | f[5]) for _, f in fr]
    ok = 502 in held and dict(classes()).get(502) == [] and [k for k, c in kinds if c == 502] == [MT_CREATE]
    bad += not ok
    print("  %-4s the classes: an attribute held unsupported is not asked (502: every attribute held -> its Create alone)" %
          ("PASS" if ok else "FAIL"))
    # the register check refuses a row naming a request the fixture does not hold (here: the right sequence number, another class)
    import tempfile
    reg = json.load(open(REGISTER))
    with tempfile.TemporaryDirectory(prefix="mecsweep_") as td:
        p = os.path.join(td, "r.json")
        json.dump(reg, open(p, "w"))
        ok_ctl = register_check(p) == 0
        reg["rows"][0]["class"] += 1
        json.dump(reg, open(p, "w"))
        ok = ok_ctl and register_check(p) == 1
    bad += not ok
    print("  %-4s the register: the committed one passes, a row naming another class at its sequence number is refused" %
          ("PASS" if ok else "FAIL"))
    print("mecmgr_sweep selftest: %s" % ("FAIL" if bad else "OK"))
    return 1 if bad else 0


def main(argv):
    if argv[1:] == ["--selftest"]:
        return selftest()
    gens = {"feed": feed, "feed-m1": feed_m1}
    if len(argv) == 4 and argv[1] in gens and argv[2] == "--out":
        fr = gens[argv[1]]()
        open(argv[3], "w").write(text(fr))
        print("mecmgr_sweep: %d frames -> %s" % (len(fr), argv[3]))
        return 0
    if argv[1:] == ["check"]:
        rc = 0
        for p, gen in ((os.path.join(FIXTURE, "feed.hex"), feed), (os.path.join(FIXTURE, "m1_created", "feed.hex"), feed_m1)):
            if not os.path.exists(p):
                print("mecmgr_sweep: no fixture at %s" % p)
                rc = max(rc, 2)
                continue
            same = open(p).read() == text(gen())
            print("mecmgr_sweep: %s %s" % (os.path.relpath(p, HERE), "is current" if same else "DIFFERS from what its generator "
                                           "writes now: re-run MecMgr on it (the table document or the template moved)"))
            rc = max(rc, 0 if same else 1)
        rc = max(rc, register_check())
        return rc
    # the usage block: the docstring's paragraph of the command lines (it printed the M1 paragraph by index until T3); --help on
    # stdout, rc 0 — a usage error on stderr, rc 2
    asked = argv[1:] in (["-h"], ["--help"])
    print(next(p for p in __doc__.split("\n\n") if p.startswith("    mecmgr_sweep.py")), file=sys.stdout if asked else sys.stderr)
    return 0 if asked else 2


if __name__ == "__main__":
    sys.exit(main(sys.argv))
