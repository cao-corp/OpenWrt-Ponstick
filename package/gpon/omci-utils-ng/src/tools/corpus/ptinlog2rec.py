#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""ptinlog2rec.py - an OEM ONT's OWN OMCI frame print (PT Inovacao's GPON-SFU stack, ptin_gpon_sfu_core.ko, as the ONT7-SFU on
BroadLight runs it) -> every frame the ONT received and sent, requests paired with their answers, for the persona work: an
oem_session.json (what the OLT asked, what the OEM ONT answered) and an omci_trace RAW recording that corpus_run.py replays into
OUR omcid and oem_answer_diff.py compares with our answers (the recording carries the OEM's answers as `up` records, like
pcap2rec.py's). W1417, 2026-11-19.

    ptinlog2rec.py DUMP OUTDIR          writes OUTDIR/oem_session.json and OUTDIR/run-omci_trace.txt, prints a summary
    ptinlog2rec.py --relation A B       how two dumps relate: one dump, one extending the other, or two runs
    ptinlog2rec.py --selftest           a synthetic dump through every rule, plus its mutants (< 1 s)

THE INPUT: the module's log table as its console dump prints it (`buga 0 <n>`): one line per entry, `#<n> <text>`, n counting up
from 0 with no gap, blank lines between. A line without `#<n>` is not an entry: the dump program's banner (`buga`, `Bye bye
buga!!!!`) or a console line printed into the transcript - counted and shown by line number and length (never its text).
WHAT THE MODULE PRINTS (DATA, bank B's ptin_gpon_sfu_core.ko, read with llvm-objdump; every print goes through newentry_logtable):
  a request       ptin_check_omci_message @0x4f3e4, before it runs the request: the message type's name (`OMCI_MESSAGE_TYPE_<NAME>
                  (0x..)`; NOT printed for MIB upload 13, MIB upload next 14, download section 20 - the cases at 0x4f788 /
                  0x4f940 / 0x4f660 jump past it), the class's name (`OMCI_ME_<NAME> (0x....)`; a class past 0x138 or without a
                  name: ` ** [PTIN_OMCI]: Unkown Managed Entity (0x....)`; some named classes print nothing), then the whole
                  received frame through ptin_print_omci_message @0x2bf6c (six entries of eight bytes, `%.02X` each) - except
                  for the message types that clear the print flag ($18: 13, 14, 17, 20), which print their names only
  an answer       the handler that builds it prints the frame it sent (after its CRC is computed), when that handler prints at
                  all: ptin_omci_default_reply_successfuly and ~150 named handlers do; others (Get of software image 7, MIB
                  upload next, Set of 350, Get all alarms) send without printing. A line the dispatcher prints before a default
                  answer (`Action not supported:reply_successfuly <site>`) and a sender's own line (`Send Alarm Eth Uni`) are
                  kept as the NOTE of the frame printed in the entry right after them
  unasked         alarms (16), AVCs (17) and test results (27) are printed by their senders like an answer
EVERY FRAME is six consecutively numbered row entries of exactly eight bytes whose 48 bytes are a baseline OMCI frame (device id
0x0A) with a valid MIC (CRC-32 of bytes 0-43, the OMCI trailer's; every frame of the 2026-11-19 captures passes it). Rows that
cannot form one - a block printed around another context's print (the module logs from several contexts: an alarm sent while an
answer is being printed splits it), a numbering gap (entries lost), a row of another length - are COUNTED and SHOWN in `left_out`
(`cut`), never joined or padded. A note whose frame does not follow it in the very next entry is shown, not attached.
DIRECTION comes from the frame alone (its message type byte), never from where it is printed: AR set and AK clear = a request
(down), AK set = an answer (up), neither = an unasked message for Alarm 16 / AVC 17 / Test result 27 (up) or a download section
20 (down); anything else is UNDECIDED (shown). THE PAIRING: an answer pairs with the EARLIEST unanswered request printed before
it with the same TCI, message type, class and instance (an OLT retransmission - the same TCI twice - pairs in order); an answer
no request matches is shown (`unpaired_answer`), a request with no printed answer keeps `oem.answer` null and says why. A test
result pairs with its test by TCI (the ONT sends it with the test's TCI).
REQUESTS THE MODULE PRINTS BY NAME ONLY: a MIB upload (its class name, then its answer's frame) - the request is RECONSTRUCTED
from the answer (G.988: TCI, AR, class 2 instance 0, no content: every byte known); MIB upload next (one class-name line each, no
frame, no answer printed) - reconstructed for the replay with the sequence numbers 0, 1, … of their upload (G.988 A.2.30: the
OLT asks the commands in order; the module does not print them: INFERENCE) and TCIs the dump uses nowhere, taken in order after
the TCI printed before them and below the next printed one (refused - `left_out` - when they do not fit); each is marked
`reconstructed` with why. Their ANSWERS are not in the dump: the OEM's upload RECORDS are unknown (`mib_upload.records` null) -
only the announced count and how many upload-next requests the OLT sent (the class-name lines) are DATA.
OUTPUT
  oem_session.json   {"source", "format", "counts", "rounds": [per MIB reset: TCIs, requests, upload count, upload-next lines,
                     MIB data sync values], "session": {"requests": [{seq, tci, type, mt, class, inst, mask, content, printed,
                     reconstructed?, header, oem: {answer, result, notes, answer_lost?}}], "unasked": [...], "mib_upload": [...],
                     "mib_sync": [...], "left_out": [...]}} - the frames in hex: PERSONAL DATA (the Get answers carry the line's
                     serial, the upload its identity)
  run-omci_trace.txt every frame in print order as omci_trace RAW records ("seq 0 down|up 48 0x00 <hex96>",
                     src/trace/rec_parse.c raw_line; the reconstructed requests included, at the place of their name line); the
                     header says every record since the ring was created, so corpus_run.py feeds it whole. The clock is 0: the
                     log table keeps no time
Write both OUTSIDE the repository, beside the capture or in a private area (D12).
Exit: 0 written · 1 the dump holds no frame (nothing written) · 2 usage / unreadable. --relation: 0. Selftest 0 / 1.
LIMITS: built on ONE module's print (bank B of the ONT7-SFU's 3FE7SW00000089; bank A's ONT7SW0000005F prints the same way by its
code - not run); a handler that prints no answer leaves its request's answer unknown (not "no answer was sent"); the module's
type and class names are the NAMES it prints - the class number comes from the frame; the upload-next requests' TCIs and
sequence numbers are reconstructed (above); the log table is a ring: a dump of a long run starts mid-session (its first entries
are then gone - the numbering still starts at 0 in a dump; a request whose answer's print lies before the dump's start is
unpaired)."""
import json, os, re, sys

sys.dont_write_bytecode = True

MT_NAME = {4: "Create", 6: "Delete", 8: "Set", 9: "Get", 11: "Get All Alarms", 12: "Get All Alarms Next", 13: "MIB Upload",
           14: "MIB Upload Next", 15: "MIB Reset", 16: "Alarm", 17: "AVC", 18: "Test", 19: "Start Software Download",
           20: "Download Section", 21: "End Software Download", 22: "Activate Software", 23: "Commit Software",
           24: "Synchronize Time", 25: "Reboot", 26: "Get Next", 27: "Test Result", 28: "Get Current Data", 29: "Set Table"}
UP_UNASKED = {16, 17, 27}
DOWN_NOAR = {20}
MASKED = {8, 9, 28}                 # message types whose content starts with an attribute mask

ENTRY = re.compile(r"^#(\d+)(?: (.*))?$")
ROW = re.compile(r"^(?:[0-9A-Fa-f]{2} ){7}[0-9A-Fa-f]{2}$")
HEXISH = re.compile(r"^(?:[0-9A-Fa-f]{2})(?: +[0-9A-Fa-f]{2})*$")
TYPE = re.compile(r"^OMCI_MESSAGE_TYPE_(\w+) \(0x([0-9A-Fa-f]{2})\)$")
ME = re.compile(r"^OMCI_ME_(\w+) \(0x([0-9A-Fa-f]{4})\)$")
UNK_ME = re.compile(r"\*\* \[PTIN_OMCI\]: Unkown Managed Entity \(0x([0-9A-Fa-f]{4})\)")
UNK_MT = re.compile(r"\*\* \[PTIN_OMCI\]: UKNOWN_MESSAGE_TYPE \(0x([0-9A-Fa-f]{2})\)")
BANNER = {"buga", "Bye bye buga!!!!"}


_TABLE = []
for _i in range(256):
    _c = _i << 24
    for _ in range(8):
        _c = ((_c << 1) ^ 0x04C11DB7) if _c & 0x80000000 else (_c << 1)
    _TABLE.append(_c & 0xFFFFFFFF)


def mic(b):
    """the OMCI baseline MIC: CRC-32 (AAL5: polynomial 0x04C11DB7, MSB first, init and final xor all ones) of bytes 0-43"""
    c = 0xFFFFFFFF
    for x in b:
        c = ((c << 8) & 0xFFFFFFFF) ^ _TABLE[((c >> 24) ^ x) & 0xFF]
    return c ^ 0xFFFFFFFF


def frame_ok(b):
    """a whole baseline frame: 48 bytes, device id 0x0A, its MIC valid"""
    return len(b) == 48 and b[3] == 0x0A and mic(b[:44]) == int.from_bytes(b[44:48], "big")


def direction(b):
    """'down' | 'up' | None (undecided) - from the message type byte alone"""
    ar, ak, mt = b[2] & 0x40, b[2] & 0x20, b[2] & 0x1F
    if ar and not ak:
        return "down"
    if ak and not ar:
        return "up"
    if not ar and not ak:
        if mt in UP_UNASKED:
            return "up"
        if mt in DOWN_NOAR:
            return "down"
    return None


def read_entries(lines):
    """the dump's lines -> ([entry], [foreign line]); entry = {ln, n, kind, ...}"""
    ents, foreign = [], []
    for ln, raw in enumerate(lines, 1):
        s = raw.rstrip("\r\n").rstrip()
        if not s.strip():
            continue
        m = ENTRY.match(s)
        if not m:
            foreign.append({"line": ln, "length": len(s), "banner": s.strip() in BANNER})
            continue
        n, text = int(m.group(1)), (m.group(2) or "").strip()
        e = {"ln": ln, "n": n}
        if ROW.match(text):
            e.update(kind="row", bytes=bytes.fromhex(text.replace(" ", "")))
        elif HEXISH.match(text):
            e.update(kind="badrow", size=len(text.split()))
        elif TYPE.match(text):
            t = TYPE.match(text)
            e.update(kind="type", name=t.group(1), mt=int(t.group(2), 16))
        elif ME.match(text):
            t = ME.match(text)
            e.update(kind="me", name=t.group(1), cls=int(t.group(2), 16))
        elif UNK_ME.search(text):
            e.update(kind="me", name=None, cls=int(UNK_ME.search(text).group(1), 16))
        elif UNK_MT.search(text):
            e.update(kind="type", name=None, mt=int(UNK_MT.search(text).group(1), 16))
        else:
            e.update(kind="note", text=text)
        ents.append(e)
    return ents, foreign


def assemble(ents):
    """the entries -> (items, cuts): items in print order, each a header line, a note or a whole frame; cuts = the rows that
    form no frame (a run cut by a numbering gap, another print, a row of another length), each shown"""
    items, cuts = [], []
    run = []

    def close():
        i = 0
        stray = []
        while i < len(run):
            cand = run[i:i + 6]
            b = b"".join(e["bytes"] for e in cand)
            if len(cand) == 6 and frame_ok(b):
                if stray:
                    cuts.append({"why": "rows that form no frame (%d)" % len(stray), "lines": [stray[0]["ln"], stray[-1]["ln"]],
                                 "entries": [stray[0]["n"], stray[-1]["n"]]})
                    stray = []
                items.append({"kind": "frame", "bytes": b, "n0": cand[0]["n"], "n1": cand[-1]["n"], "ln": cand[0]["ln"]})
                i += 6
            else:
                stray.append(run[i])
                i += 1
        if stray:
            cuts.append({"why": "rows that form no frame (%d)" % len(stray), "lines": [stray[0]["ln"], stray[-1]["ln"]],
                         "entries": [stray[0]["n"], stray[-1]["n"]]})
        run.clear()

    prev_n = None
    for e in ents:
        if prev_n is not None and e["n"] != prev_n + 1:
            close()
            cuts.append({"why": "entries %d-%d are missing from the dump" % (prev_n + 1, e["n"] - 1), "lines": [e["ln"], e["ln"]],
                         "entries": [prev_n + 1, e["n"] - 1]})
        prev_n = e["n"]
        if e["kind"] == "row":
            run.append(e)
            continue
        close()
        if e["kind"] == "badrow":
            cuts.append({"why": "a row of %d bytes, not 8" % e["size"], "lines": [e["ln"], e["ln"]], "entries": [e["n"], e["n"]]})
            continue
        items.append(e)
    close()
    return items, cuts


def build(lines):
    ents, foreign = read_entries(lines)
    items, cuts = assemble(ents)
    frames = [it for it in items if it["kind"] == "frame"]
    if not frames:
        return None
    left = list({"kind": "cut", **c} for c in cuts)
    used_tcis = {f["bytes"][0] << 8 | f["bytes"][1] for f in frames}
    events = []        # in print order: {"dir", "frame" | None, "req" (for down), ...}
    reqs, unasked, answers = [], [], []
    header = {"type": None, "me": None}
    pending_header = None         # a header group no frame followed yet
    hdr_only = []                 # header groups printed with no request frame
    for idx, it in enumerate(items):
        k = it["kind"]
        if k in ("type", "me"):
            if pending_header is not None and (k == "type" or pending_header.get("me") is not None):
                hdr_only.append(pending_header)
                events.append({"dir": "name_only", "hdr": pending_header})
                pending_header = None
            if pending_header is None:
                pending_header = {"type": None, "me": None, "ln": it["ln"], "n": it["n"]}
            pending_header[k] = it
            continue
        if k == "note":
            nxt = items[idx + 1] if idx + 1 < len(items) else None
            if nxt is not None and nxt["kind"] == "frame" and nxt["n0"] == it["n"] + 1 and direction(nxt["bytes"]) == "up":
                nxt.setdefault("notes", []).append(it["text"])
            else:
                left.append({"kind": "note", "why": "a note whose frame is not printed in the next entry", "lines": [it["ln"]] * 2,
                             "text": it["text"]})
            continue
        b = it["bytes"]
        d = direction(b)
        tci, mt, cls, inst = b[0] << 8 | b[1], b[2] & 0x1F, b[4] << 8 | b[5], b[6] << 8 | b[7]
        if d is None:
            left.append({"kind": "undecided", "why": "message type byte 0x%02x: neither a request, an answer nor an unasked "
                         "message" % b[2], "lines": [it["ln"]] * 2})
            continue
        if d == "down":
            hdr = None
            if pending_header is not None:
                tl, ml = pending_header.get("type"), pending_header.get("me")
                if (tl is None or tl["mt"] == mt) and (ml is None or ml["cls"] == cls):
                    hdr = pending_header
                else:
                    left.append({"kind": "header_mismatch", "why": "the names printed before a request frame are another "
                                 "request's (type %s class %s; the frame: %d / %d)" % (tl and tl["mt"], ml and ml["cls"], mt, cls),
                                 "lines": [pending_header["ln"], it["ln"]]})
                    hdr_only.append(pending_header)
                    events.append({"dir": "name_only", "hdr": pending_header})
                pending_header = None
            r = {"tci": tci, "mt": mt, "class": cls, "inst": inst, "frame": b, "printed": "frame", "ln": it["ln"],
                 "header": hdr, "answer": None, "notes": []}
            reqs.append(r)
            events.append({"dir": "down", "req": r})
            continue
        # an answer or an unasked message
        if pending_header is not None and b[2] & 0x20 and mt == 13:
            # the MIB upload's request is printed by its class name only, its answer right after
            pass
        elif pending_header is not None:
            hdr_only.append(pending_header)
            events.append({"dir": "name_only", "hdr": pending_header})
            pending_header = None
        if not b[2] & 0x20:
            u = {"tci": tci, "mt": mt, "class": cls, "inst": inst, "frame": b, "notes": it.get("notes", []), "ln": it["ln"]}
            if mt == 27:
                t = next((r for r in reversed(reqs) if r["tci"] == tci and r["mt"] == 18), None)
                u["test_request"] = t is not None
            unasked.append(u)
            events.append({"dir": "up", "unasked": u})
            continue
        r = pair(reqs, tci, mt, cls, inst)
        if r is None and mt == 13 and pending_header is not None and pending_header.get("type") is None and \
                pending_header.get("me") is not None and pending_header["me"]["cls"] == cls:
            # reconstruct: G.988 MIB upload = TCI, AR + 13, device 0x0A, class 2 instance 0, no content - every byte known
            body = bytes([tci >> 8, tci & 0xFF, 0x40 | 13, 0x0A, cls >> 8, cls & 0xFF, inst >> 8, inst & 0xFF]) + bytes(32) + \
                b"\x00\x00\x00\x28"
            rb = body + mic(body).to_bytes(4, "big")
            r = {"tci": tci, "mt": 13, "class": cls, "inst": inst, "frame": rb, "printed": "name only", "ln":
                 pending_header["ln"], "header": pending_header, "answer": None, "notes": [],
                 "reconstructed": "the module prints a MIB upload by its class name only: rebuilt from its answer (TCI, "
                                  "class, instance) and G.988 (no content)"}
            reqs.append(r)
            events.append({"dir": "down", "req": r})
            pending_header = None
        elif pending_header is not None:
            hdr_only.append(pending_header)
            events.append({"dir": "name_only", "hdr": pending_header})
            pending_header = None
        a = {"tci": tci, "mt": mt, "class": cls, "inst": inst, "frame": b, "notes": it.get("notes", []), "ln": it["ln"],
             "paired": r is not None}
        answers.append(a)
        if r is None:
            left.append({"kind": "unpaired_answer", "why": "an answer (TCI 0x%04x, %s, class %d inst 0x%04x) no printed request "
                         "matches" % (tci, MT_NAME.get(mt, mt), cls, inst), "lines": [it["ln"]] * 2})
        else:
            r["answer"] = a
        events.append({"dir": "up", "answer": a})
    if pending_header is not None:
        hdr_only.append(pending_header)
        events.append({"dir": "name_only", "hdr": pending_header})
    return reconstruct_upload_next(events, reqs, unasked, used_tcis, left, foreign, ents, frames, cuts)


def pair(reqs, tci, mt, cls, inst):
    """the EARLIEST unanswered request with the answer's TCI, type, class and instance (printed before it)"""
    for r in reqs:
        if r["answer"] is None and (r["tci"], r["mt"], r["class"], r["inst"]) == (tci, mt, cls, inst):
            return r
    return None


def reconstruct_upload_next(events, reqs, unasked, used_tcis, left, foreign, ents, frames, cuts):
    """the MIB upload next requests the module printed by name only (a class-2 name line, no type line, no frame, after a MIB
    upload): reconstructed for the replay; every other name-only request is shown in left_out"""
    out_events, upload, nexts = [], None, []
    uploads = []
    for i, ev in enumerate(events):
        if ev["dir"] == "down" and ev["req"]["mt"] in (13, 15):
            upload = None
            if ev["req"]["mt"] == 13:
                ans = ev["req"]["answer"]
                upload = {"tci": ev["req"]["tci"], "count": (ans["frame"][8] << 8 | ans["frame"][9]) if ans else None,
                          "next_lines": 0, "reconstructed": 0, "records": None,
                          "why": "the module prints no MIB upload next request frame and no answer to it"}
                uploads.append(upload)
        if ev["dir"] == "name_only":
            h = ev["hdr"]
            if h.get("type") is None and h.get("me") is not None and h["me"]["cls"] == 2 and upload is not None:
                upload["next_lines"] += 1
                ev["upload"] = upload
                ev["ordinal"] = upload["next_lines"] - 1
                nexts.append(i)
            else:
                tl, ml = h.get("type"), h.get("me")
                left.append({"kind": "name_only", "why": "a request printed by its names only (type %s, class %s): its content "
                             "is not in the dump" % (tl and (tl["name"] or tl["mt"]), ml and ml["cls"]), "lines": [h["ln"]] * 2})
    # TCIs for the reconstructed upload-next requests: unused by the dump, in order after the TCI printed before them, below the
    # next printed one
    printed_tci = [(i, ev["req"]["tci"] if ev["dir"] == "down" else ev.get("answer", ev.get("unasked", {})).get("tci"))
                   for i, ev in enumerate(events) if ev["dir"] in ("down", "up")]
    for i in nexts:
        ev = events[i]
        before = [t for j, t in printed_tci if j < i and t]
        after = [t for j, t in printed_tci if j > i and t]
        prev = ev["upload"].get("_last_tci") or (before[-1] if before else None)
        nxt = after[0] if after else None
        tci = None
        if prev is not None:
            c = prev
            for _ in range(0x8000):
                c = (c & 0x8000) | ((c + 1) & 0x7FFF)
                if nxt is not None and (c & 0x7FFF) >= (nxt & 0x7FFF):
                    c = None
                    break
                if c & 0x7FFF and c not in used_tcis:
                    break
            tci = c
        if tci is None:
            left.append({"kind": "reconstruct", "why": "a MIB upload next printed by name only: no free TCI between the "
                         "printed ones - not reconstructed", "lines": [ev["hdr"]["ln"]] * 2})
            continue
        used_tcis.add(tci)
        ev["upload"]["_last_tci"] = tci
        ev["upload"]["reconstructed"] += 1
        body = bytes([tci >> 8, tci & 0xFF, 0x40 | 14, 0x0A, 0, 2, 0, 0]) + ev["ordinal"].to_bytes(2, "big") + bytes(30) + \
            b"\x00\x00\x00\x28"
        r = {"tci": tci, "mt": 14, "class": 2, "inst": 0, "frame": body + mic(body).to_bytes(4, "big"), "printed": "name only",
             "ln": ev["hdr"]["ln"], "header": ev["hdr"], "answer": None, "notes": [],
             "reconstructed": "printed by its class name only: the sequence number is its place in the upload (G.988: the "
                              "OLT asks in order - INFERENCE), the TCI one the dump uses nowhere (not the OLT's)"}
        reqs.append(r)
        ev["dir"], ev["req"] = "down", r
    for u in uploads:
        u.pop("_last_tci", None)
    seq = 0
    raw, out_reqs, out_unasked = [], [], []
    for ev in events:
        if ev["dir"] == "down":
            seq += 1
            ev["req"]["seq"] = seq
            raw.append((seq, "down", ev["req"]["frame"]))
        elif ev["dir"] == "up":
            seq += 1
            x = ev.get("answer") or ev.get("unasked")
            x["seq"] = seq
            raw.append((seq, "up", x["frame"]))
    for r in sorted(reqs, key=lambda r: r["seq"]):
        b = r["frame"]
        rec = {"seq": r["seq"], "tci": r["tci"], "type": MT_NAME.get(r["mt"], "type %d" % r["mt"]), "mt": r["mt"],
               "class": r["class"], "inst": r["inst"], "mask": (b[8] << 8 | b[9]) if r["mt"] in MASKED else None,
               "content": b[8:40].hex(), "printed": r["printed"], "line": r["ln"],
               "header": {"type_line": r["header"]["type"]["name"] if r["header"] and r["header"].get("type") else None,
                          "class_line": (r["header"]["me"]["name"] or "unknown entity")
                          if r["header"] and r["header"].get("me") else None}}
        if r.get("reconstructed"):
            rec["reconstructed"] = r["reconstructed"]
        a = r["answer"]
        rec["oem"] = {"answer": a["frame"].hex() if a else None, "result": a["frame"][8] if a else None,
                      "notes": a["notes"] if a else [], "answer_seq": a["seq"] if a else None}
        if a is None:
            rec["oem"]["answer_lost"] = ("the module prints no answer to a MIB upload next" if r["mt"] == 14 else
                                         "no answer frame printed for it (the handler prints none, or its print was cut)")
        out_reqs.append(rec)
    for u in unasked:
        out_unasked.append({"seq": u["seq"], "tci": u["tci"], "type": MT_NAME.get(u["mt"], u["mt"]), "class": u["class"],
                            "inst": u["inst"], "frame": u["frame"].hex(), "notes": u["notes"], "line": u["ln"],
                            **({"test_request": u["test_request"]} if "test_request" in u else {})})
    sync = []
    for r in reqs:
        a = r["answer"]
        if r["mt"] == 9 and r["class"] == 2 and a is not None and a["frame"][8] == 0 and (r["frame"][8] << 8 | r["frame"][9]) \
                & 0x8000:
            sync.append({"seq": r["seq"], "tci": r["tci"], "mib_data_sync": a["frame"][11]})
    rounds, cur = [], None
    for r in sorted(reqs, key=lambda r: r["seq"]):
        if r["mt"] == 15 or cur is None:
            cur = {"from_seq": r["seq"], "reset_tci": r["tci"] if r["mt"] == 15 else None, "tci_first": r["tci"],
                   "tci_last": r["tci"], "requests": 0, "types": {}, "printed": 0}
            rounds.append(cur)
        cur["requests"] += 1
        cur["printed"] += r["printed"] == "frame"
        cur["types"][MT_NAME.get(r["mt"], str(r["mt"]))] = cur["types"].get(MT_NAME.get(r["mt"], str(r["mt"])), 0) + 1
        if not r.get("reconstructed") or r["mt"] == 13:
            cur["tci_last"] = r["tci"]
    def round_of(seq):
        return max((i for i, rd in enumerate(rounds) if rd["from_seq"] <= seq), default=None)
    up_seq = {r["tci"]: r["seq"] for r in reqs if r["mt"] == 13}
    for i, rd in enumerate(rounds):
        rd["upload"] = [{"tci": "0x%04x" % u["tci"], **{k: u[k] for k in ("count", "next_lines", "reconstructed")}}
                        for u in uploads if round_of(up_seq.get(u["tci"], -1)) == i]
        rd["mib_sync"] = [x["mib_data_sync"] for x in sync if round_of(x["seq"]) == i]
    counts = {"entries": len(ents), "frames": len(frames), "requests": len(reqs),
              "requests_printed": sum(r["printed"] == "frame" for r in reqs),
              "reconstructed": sum(bool(r.get("reconstructed")) for r in reqs),
              "answers": sum(1 for ev in events if ev["dir"] == "up" and ev.get("answer")),
              "answers_paired": sum(1 for r in reqs if r["answer"] is not None),
              "requests_unanswered": sum(1 for r in reqs if r["answer"] is None),
              "unasked": len(unasked), "cut": len(cuts), "foreign_lines": sum(not f["banner"] for f in foreign),
              "banner_lines": sum(f["banner"] for f in foreign), "left_out": len(left)}
    doc = {"format": "ptin_gpon_sfu_core log table (buga dump of newentry_logtable)", "counts": counts, "rounds": rounds,
           "foreign_lines": [f for f in foreign if not f["banner"]],
           "session": {"requests": out_reqs, "unasked": out_unasked, "mib_upload": uploads, "mib_sync": sync, "left_out": left}}
    lines_out = ["# ptinlog2rec: %d record(s): %d request(s) (%d reconstructed), %d answer(s), %d unasked; the OEM's answers are "
                 "the `up` records" % (len(raw), len(reqs), counts["reconstructed"], counts["answers"], len(unasked)),
                 "# omci_trace: %d record(s) shown, %d written since the ring was created (it holds the last %d), 0 skipped "
                 "(being written or overwritten); recording OFF" % (len(raw), len(raw), len(raw))]
    for s, d, b in raw:
        lines_out.append("%d 0 %s 48 0x00 %s" % (s, d, b.hex()))
    return doc, lines_out


def relation(a_lines, b_lines):
    """how two dumps relate -> (verdict, facts)"""
    ea, _ = read_entries(a_lines)
    eb, _ = read_entries(b_lines)

    def key(e):
        return (e["n"], e["kind"], e.get("bytes") or e.get("text") or e.get("name") or e.get("cls") or e.get("mt"))
    common = 0
    for x, y in zip(ea, eb):
        if key(x) != key(y):
            break
        common += 1
    da, db = build(a_lines), build(b_lines)
    facts = {"entries": [len(ea), len(eb)], "common_prefix": common}
    for tag, d in (("a", da), ("b", db)):
        if d is None:
            facts[tag] = None
            continue
        rq = [r for r in d[0]["session"]["requests"] if not r.get("reconstructed") or r["mt"] == 13]
        facts[tag] = {"tci": ["0x%04x" % min(r["tci"] for r in rq), "0x%04x" % max(r["tci"] for r in rq)],
                      "mib_resets": ["0x%04x" % r["tci"] for r in rq if r["mt"] == 15],
                      "mib_sync": [s["mib_data_sync"] for s in d[0]["session"]["mib_sync"]],
                      "uploads": [(("0x%04x" % u["tci"]), u["count"], u["next_lines"]) for u in d[0]["session"]["mib_upload"]]}
    if common == len(ea) == len(eb):
        v = "the same dump"
    elif common == min(len(ea), len(eb)):
        v = "one firmware run: %s holds the other's %d entries as its first ones and %d more" % (
            "B" if len(eb) > len(ea) else "A", common, abs(len(eb) - len(ea)))
    elif common:
        v = "dumps of one log table that part after entry %d" % (common - 1)
    else:
        v = "two dumps with no entry in common"
    return v, facts


# ---------------------------------------------------------------------------------------------------------------- selftest
def _frame(tci, mtb, cls, inst, content=b""):
    body = bytes([tci >> 8, tci & 0xFF, mtb, 0x0A, cls >> 8, cls & 0xFF, inst >> 8, inst & 0xFF]) + content.ljust(32, b"\0") + \
        b"\x00\x00\x00\x28"
    return body + mic(body).to_bytes(4, "big")


def _rows(b):
    return ["%s" % " ".join("%02X" % x for x in b[k:k + 8]) for k in range(0, 48, 8)]


def sample():
    """a synthetic dump: (lines, the frames by name)"""
    F = {
        "get_req": _frame(0x0101, 0x49, 256, 0, b"\x80\x00"),
        "get_ans": _frame(0x0101, 0x29, 256, 0, b"\x00\x80\x00PTIN"),
        "reset_req": _frame(0x0102, 0x4F, 2, 0),
        "alarm": _frame(0x0000, 0x10, 11, 0x0101, b"\x00\x08"),
        "reset_ans": _frame(0x0102, 0x2F, 2, 0),
        "upload_ans": _frame(0x0104, 0x2D, 2, 0, b"\x00\x03"),
        "sw_req": _frame(0x0110, 0x49, 7, 0, b"\xf0\x00"),            # its answer is never printed
        "set_req": _frame(0x0111, 0x48, 277, 0x8001, b"\x00\x02"),
        "set_ans": _frame(0x0111, 0x28, 277, 0x8001),
        "cut_ans": _frame(0x0112, 0x28, 277, 0x8002),
        "cut_req": _frame(0x0112, 0x48, 277, 0x8002, b"\x00\x02"),
        "alarm2": _frame(0x0000, 0x10, 11, 0x0101, b"\x00\x00"),
        "alarm3": _frame(0x0000, 0x10, 263, 0x8001, b"\x00\x01"),
        "cut2_req": _frame(0x0116, 0x48, 277, 0x8003, b"\x00\x02"),
        "cut2_ans": _frame(0x0116, 0x28, 277, 0x8003),
        "gap_req": _frame(0x0113, 0x49, 2, 0, b"\x80\x00"),
        "re_req": _frame(0x0114, 0x48, 45, 1, b"\x00\x40"),
        "re_ans": _frame(0x0114, 0x28, 45, 1, b"\x00"),
        "re_ans2": _frame(0x0114, 0x28, 45, 1, b"\x00"),
        "sync_req": _frame(0x0115, 0x49, 2, 0, b"\x80\x00"),
        "sync_ans": _frame(0x0115, 0x29, 2, 0, b"\x00\x80\x00\x07"),
    }
    L, n = ["buga", ""], [0]

    def e(text):
        L.append("#%d %s" % (n[0], text))
        L.append("")
        n[0] += 1

    def fr(name):
        for r in _rows(F[name]):
            e(r)
    e("OMCI_MESSAGE_TYPE_GET (0x09) ")
    e("OMCI_ME_ONT_G (0x0100) ")
    fr("get_req")
    fr("get_ans")
    e("OMCI_MESSAGE_TYPE_MIB_RESET (0x0F) ")
    e("OMCI_ME_ONT_DATA (0x0002) ")
    fr("reset_req")
    e("Send Alarm Eth Uni")
    fr("alarm")                                  # an unasked message printed between a request and its answer
    fr("reset_ans")
    e("OMCI_ME_ONT_DATA (0x0002) ")              # the MIB upload: its class name, then its answer
    fr("upload_ans")
    for _ in range(3):
        e("OMCI_ME_ONT_DATA (0x0002) ")          # three MIB upload next: names only
    e("OMCI_MESSAGE_TYPE_GET (0x09) ")
    fr("sw_req")                                 # no answer printed
    e("OMCI_MESSAGE_TYPE_SET (0x08) ")
    e("OMCI_ME_PRIORITY_QUEUE_G (0x0115) ")
    fr("set_req")
    e("Action not supported:reply_successfuly 1")
    fr("set_ans")
    e("OMCI_MESSAGE_TYPE_SET (0x08) ")
    e("OMCI_ME_PRIORITY_QUEUE_G (0x0115) ")
    fr("cut_req")
    e("Action not supported:reply_successfuly 1")
    rows = _rows(F["cut_ans"])
    for r in rows[:5]:
        e(r)                                     # an answer cut by another context's print
    e("Send Alarm Eth Uni")
    fr("alarm2")
    e(rows[5])
    e("OMCI_MESSAGE_TYPE_SET (0x08) ")
    e("OMCI_ME_PRIORITY_QUEUE_G (0x0115) ")
    fr("cut2_req")
    rows = _rows(F["cut2_ans"])
    e(rows[0])                                   # one row, then another frame printed with no line between, then the rest
    fr("alarm3")
    for r in rows[1:]:
        e(r)
    L.append("[console] a kernel line printed into the transcript")
    e("OMCI_MESSAGE_TYPE_GET (0x09) ")
    e("OMCI_ME_ONT_DATA (0x0002) ")
    rows = _rows(F["gap_req"])
    for r in rows[:3]:
        e(r)
    n[0] += 1                                    # one entry lost from the dump
    for r in rows[4:]:
        e(r)
    e("OMCI_MESSAGE_TYPE_SET (0x08) ")
    e("OMCI_ME_MAC_BRIDGE_SERVICE_PROFILE (0x002D) ")
    fr("re_req")
    e("OMCI_MESSAGE_TYPE_SET (0x08) ")           # the OLT retransmits (same TCI): two requests, two answers
    e("OMCI_ME_MAC_BRIDGE_SERVICE_PROFILE (0x002D) ")
    fr("re_req")
    fr("re_ans")
    fr("re_ans2")
    e("OMCI_MESSAGE_TYPE_GET (0x09) ")
    e("OMCI_ME_ONT_DATA (0x0002) ")
    rows = _rows(F["sync_req"])
    for r in rows[:2]:
        e(r)
    L.append("[console] another line between two rows of one frame")
    for r in rows[2:]:
        e(r)
    e("01 02 03")                                # a row of 3 bytes
    fr("sync_ans")
    L.append(" Bye bye buga!!!!")
    return L, F


def _check(build_fn=None):
    lines, F = sample()
    got = (build_fn or build)(lines)
    if got is None:
        return [("the sample parses at all", False)]
    doc, raw = got
    s = doc["session"]
    rq = s["requests"]
    by = {}
    for r in rq:
        by.setdefault((r["tci"], r["mt"]), []).append(r)
    recs = [l.split() for l in raw if not l.startswith("#")]
    dirs = {(int(x[5][:4], 16), int(x[5][4:6], 16)): x[2] for x in recs}
    up = [r for r in rq if r["mt"] == 13]
    nx = [r for r in rq if r["mt"] == 14]
    cuts = [x for x in s["left_out"] if x["kind"] == "cut"]
    g = (by.get((0x0101, 9)) or [{}])[0]
    rs = (by.get((0x0102, 15)) or [{}])[0]
    sw = (by.get((0x0110, 9)) or [{}])[0]
    st = (by.get((0x0111, 8)) or [{}])[0]
    ct = (by.get((0x0112, 8)) or [{}])[0]
    re2 = by.get((0x0114, 8)) or []
    return [
        ("a Get and its answer paired by TCI; the class from the frame", g.get("oem", {}).get("answer") == F["get_ans"].hex()
         and g.get("class") == 256 and g.get("mask") == 0x8000 and g.get("header", {}).get("class_line") == "ONT_G"),
        ("direction from the message type: an alarm printed between a request and its answer is an unasked up message, the "
         "answer after it pairs with the request", rs.get("oem", {}).get("answer") == F["reset_ans"].hex()
         and any(u["class"] == 11 and u["frame"] == F["alarm"].hex() for u in s["unasked"])
         and dirs.get((0x0000, 0x10)) == "up" and dirs.get((0x0102, 0x4F)) == "down" and dirs.get((0x0102, 0x2F)) == "up"),
        ("a MIB upload printed by name: the request rebuilt from its answer, the count read",
         len(up) == 1 and up[0]["tci"] == 0x0104 and up[0].get("reconstructed") and up[0]["oem"]["result"] == 0
         and s["mib_upload"] and s["mib_upload"][0]["count"] == 3),
        ("three upload-next name lines: three requests, sequence numbers 0-2, TCIs unused by the dump, no answer",
         [int(r["content"][:4], 16) for r in nx] == [0, 1, 2] and all(r["oem"]["answer"] is None for r in nx)
         and len({r["tci"] for r in nx} & {0x0101, 0x0102, 0x0104, 0x0110, 0x0111, 0x0112, 0x0113, 0x0114, 0x0115}) == 0
         and s["mib_upload"][0]["next_lines"] == 3 and s["mib_upload"][0]["records"] is None),
        ("a request whose answer is not printed keeps none - the NEXT request's answer is never taken",
         sw.get("oem", {}).get("answer") is None and st.get("oem", {}).get("answer") == F["set_ans"].hex()),
        ("a note printed in the entry before an answer is that answer's", st.get("oem", {}).get("notes") ==
         ["Action not supported:reply_successfuly 1"]),
        ("an answer cut by another print is not read (counted, shown); the alarm inside it is read; the cut answer's note "
         "is shown, not given to the alarm", ct.get("oem", {}).get("answer") is None
         and any(x["entries"][1] - x["entries"][0] == 4 for x in cuts)
         and any(u["frame"] == F["alarm2"].hex() and u["notes"] == ["Send Alarm Eth Uni"] for u in s["unasked"])
         and any(x["kind"] == "note" for x in s["left_out"])),
        ("a frame printed inside another's rows with no line between: found by its MIC, the rows around it not read",
         any(u["frame"] == F["alarm3"].hex() for u in s["unasked"])
         and (by.get((0x0116, 8)) or [{}])[0].get("oem", {}).get("answer") is None
         and not any(u["frame"] not in (F["alarm"].hex(), F["alarm2"].hex(), F["alarm3"].hex()) for u in s["unasked"])),
        ("a frame with an entry missing from the dump is not read; the gap is shown",
         not by.get((0x0113, 9)) and any("missing" in x["why"] for x in cuts)),
        ("a retransmitted request (the same TCI twice): each pairs with its own answer, in order",
         len(re2) == 2 and all(r["oem"]["answer"] for r in re2) and re2[0]["oem"]["answer_seq"] < re2[1]["oem"]["answer_seq"]),
        ("a console line between the rows of a whole frame does not cut it; it is counted (never shown); a short row is "
         "shown", (by.get((0x0115, 9)) or [{}])[0].get("oem", {}).get("result") == 0 and doc["counts"]["foreign_lines"] == 2
         and doc["counts"]["banner_lines"] == 2 and any("3 bytes" in x["why"] for x in cuts)),
        ("the MIB data sync read from a Get of ONT data's answer", [x["mib_data_sync"] for x in s["mib_sync"]] == [7]),
        ("the recording: every record whole, down / up by the frame, the header corpus_run reads whole",
         all(len(x[5]) == 96 for x in recs) and raw[1].startswith("# omci_trace: %d record" % len(recs))
         and len(recs) == doc["counts"]["requests"] + doc["counts"]["answers"] + doc["counts"]["unasked"]),
    ]


def selftest():
    ok = True
    checks = _check()
    me = sys.modules[__name__]

    def mutant(name, attr, repl):
        saved = getattr(me, attr)
        setattr(me, attr, repl)
        try:
            bad = [n for n, g in _check() if not g]
        except Exception as e:          # noqa: BLE001 - a crash is a caught mutant too
            bad = ["crashed: %s" % e]
        finally:
            setattr(me, attr, saved)
        return ("MUTANT %s: caught (%s)" % (name, "; ".join(b[:50] for b in bad) or "NOT CAUGHT"), bool(bad))

    orig_assemble, orig_read = assemble, read_entries

    def lax_assemble(ents):
        # a cut block accepted: rows joined whatever lies between them, a gap ignored, a short row padded
        rows = [dict(e, kind="row", bytes=e["bytes"]) if e["kind"] == "row" else
                (dict(e, kind="row", bytes=bytes(8)) if e["kind"] == "badrow" else e) for e in ents]
        items, run = [], []
        for e in rows:
            if e["kind"] == "row":
                run.append(e)
                if len(run) == 6:
                    items.append({"kind": "frame", "bytes": b"".join(x["bytes"] for x in run), "n0": run[0]["n"],
                                  "n1": run[-1]["n"], "ln": run[0]["ln"]})
                    run = []
                continue
            if e["kind"] == "note" and run:
                continue
            items.append(e)
        return [it for it in items if it["kind"] != "frame" or len(it["bytes"]) == 48], []

    def gap_blind(lines):
        ents, foreign = orig_read(lines)
        for i, e in enumerate(ents):
            e["n"] = i                    # renumbered: a lost entry no longer shows
        return ents, foreign
    checks.append(mutant("a cut block accepted (rows joined across another print)", "assemble", lax_assemble))
    checks.append(mutant("a numbering gap not seen", "read_entries", gap_blind))

    def by_order(reqs, tci, mt, cls, inst):
        # an answer paired with the last unanswered request, whatever its TCI
        for r in reversed(reqs):
            if r["answer"] is None:
                return r
        return None
    checks.append(mutant("an answer paired to the wrong TCI (the last unanswered request)", "pair", by_order))

    def by_order_first(reqs, tci, mt, cls, inst):
        return next((r for r in reqs if r["answer"] is None), None)
    checks.append(mutant("an answer paired to the wrong TCI (the first unanswered request)", "pair", by_order_first))
    orig_dir = direction

    def dir_by_order(b, _state={"n": 0}):
        # direction taken from order: a frame after a request is an answer, else a request
        _state["n"] += 1
        return "down" if _state["n"] % 2 else "up"
    checks.append(mutant("direction taken from order", "direction", dir_by_order))
    checks.append(mutant("the MIC not checked", "frame_ok", lambda b: len(b) == 48))
    _ = (orig_assemble, orig_dir)
    for n, g in checks:
        print("  %s  %s" % ("PASS" if g else "FAIL", n))
        ok &= g
    print("ptinlog2rec.py selftest %s (%d clauses)" % ("PASSED" if ok else "FAILED", len(checks)))
    return 0 if ok else 1


def _read(path):
    return open(path, encoding="latin-1", newline="").read().split("\n")


def main(argv):
    if argv == ["--selftest"]:
        return selftest()
    if argv and argv[0] in ("-h", "--help"):
        print(__doc__)
        return 0
    if argv and argv[0] == "--relation":
        if len(argv) != 3:
            print("usage: ptinlog2rec.py --relation DUMP_A DUMP_B", file=sys.stderr)
            return 2
        try:
            v, facts = relation(_read(argv[1]), _read(argv[2]))
        except OSError as e:
            print("ptinlog2rec: %s" % e, file=sys.stderr)
            return 2
        print("ptinlog2rec: %s" % v)
        print(json.dumps(facts, indent=1))
        return 0
    bad = [a for a in argv if a.startswith("-")]
    if bad:
        print("ptinlog2rec: unknown option '%s' (usage: ptinlog2rec.py DUMP OUTDIR | --relation A B | --selftest)" % bad[0],
              file=sys.stderr)
        return 2
    if len(argv) != 2:
        print("usage: ptinlog2rec.py DUMP OUTDIR | --relation A B | --selftest", file=sys.stderr)
        return 2
    dump, outdir = argv
    try:
        lines = _read(dump)
    except OSError as e:
        print("ptinlog2rec: %s" % e, file=sys.stderr)
        return 2
    got = build(lines)
    if got is None:
        print("ptinlog2rec: %s holds no OMCI frame of this module's print" % dump, file=sys.stderr)
        return 1
    doc, raw = got
    doc["source"] = os.path.basename(dump)
    os.makedirs(outdir, exist_ok=True)
    with open(os.path.join(outdir, "oem_session.json"), "w") as f:
        json.dump(doc, f, indent=1)
    with open(os.path.join(outdir, "run-omci_trace.txt"), "w") as f:
        f.write("\n".join(raw) + "\n")
    c = doc["counts"]
    print("ptinlog2rec: %d entries, %d frames: %d requests (%d printed, %d reconstructed), %d answers (%d paired), %d unasked; "
          "%d requests without a printed answer; %d cut, %d console lines, %d left out" % (
              c["entries"], c["frames"], c["requests"], c["requests_printed"], c["reconstructed"], c["answers"],
              c["answers_paired"], c["unasked"], c["requests_unanswered"], c["cut"], c["foreign_lines"], c["left_out"]))
    for rd in doc["rounds"]:
        print("  round from #%d: %s TCI 0x%04x..0x%04x, %d requests %s; uploads %s; MIB data sync %s" % (
            rd["from_seq"], "MIB reset 0x%04x," % rd["reset_tci"] if rd["reset_tci"] is not None else "(no reset)",
            rd["tci_first"], rd["tci_last"], rd["requests"], json.dumps(rd["types"], sort_keys=True),
            json.dumps(rd["upload"]), rd["mib_sync"]))
    kinds = {}
    for x in doc["session"]["left_out"]:
        kinds[x["kind"]] = kinds.get(x["kind"], 0) + 1
    for k, n in sorted(kinds.items()):
        ex = [x for x in doc["session"]["left_out"] if x["kind"] == k][:3]
        print("  left out %s: %d (e.g. %s)" % (k, n, "; ".join("line %d: %s" % (x["lines"][0], x["why"]) for x in ex)))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
