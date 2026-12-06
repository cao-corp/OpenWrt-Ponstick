#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""corpus_gate.py - TASKS #672 (W970 §3, W974): THE CORPUS GATE. Every recorded OLT session with a golden is replayed into a
build's omcid by the corpus runner (corpus_run.py), and each session's end state is classified against its golden - by a rule,
never by hand:

  SAME                 every compared axis equals the golden
  DIFFERS-AS-INTENDED  the session differs ONLY on axes a row of the declarations file (corpus_changes.json) names for THAT
                       session, every differing answer POINT is one a row's entry names (values included), every row naming
                       the session is no wider than what differs, and the frame walk (tools/frame_walk) of the build's end
                       state satisfies the label of every row naming the session
  UNEXPECTED           any other difference (an undeclared session, an axis no row names, a label not met, an answer point no
                       entry names, an instance in the MIB upload the golden never uploaded - the last is never declarable) —
                       or a row WIDER than the difference (an axis that does not differ, an entry or a field covering no point,
                       an upload_extra pair not uploaded) or STALE (naming a session that does not differ): its lines say what
                       the row should say
  BROKEN               the runner could not run the session (no output, NOT RUN, BROKEN PROBE), its golden is incomplete, or the
                       frame walk could not read the build's state
  APART (W1334 T37)    a session whose run says "settings changed, not recorded" (corpus_run settings_in_force: a setting changed
                       before the exchange and the report records only that it changed) keeps its class on its own line, is
                       listed apart and never counted in the four (the verdict line's `settings changed, not recorded N`);
                       its BROKEN or UNEXPECTED still fails the gate (the replay stays a regression check of its input). A
                       change the report records is replayed with its values (the line `settings in force at the exchange's
                       start`); a change inside the exchange is named on a line and not replayed

    corpus_gate.py run      --out DIR [--repo R [--worktree] | --trees T] [--jobs N] [--recipe auto|live|recorded|off]
                            [--reference RUNDIR]… [SESSION…]
                            prepare R's COMMITTED HEAD (git archive: uncommitted edits are NOT in the build, and the prepare says
                            so) — its WORKING TREE with --worktree (a run of it pins no golden) — unless --trees names a prepared
                            tree (T/head), run every session that has a golden, then classify
    corpus_gate.py classify --out DIR [--reference RUNDIR]… [SESSION…]
                                                          classify an existing run directory (corpus_run.py run --image head);
                                                          --reference: runs whose fields give the OLD values of the narrowest
                                                          entries the report and --json suggest (else named by fingerprint)
    corpus_gate.py pin-answers --out DIR [SESSION…]       write the ANSWER goldens from a run, every row with its fields (refused
                                                          unless the run's canon is SAME as every golden it pins, or the run's tree
                                                          is a working tree)
    corpus_gate.py pin-fields --runs RUNDIR [--runs RUNDIR]… [SESSION…]
                                                          give the answer goldens' rows their fields from the runs that REPRODUCE
                                                          them (the row's frame, request, result and sha1 equal; an upload record's
                                                          MIB upload answer too): the row's four values never move
    corpus_gate.py pin-service-maps --out DIR --why TEXT [SESSION…]
                                                          write the SERVICE MAP goldens from a run (refused unless every session it
                                                          pins classifies SAME or DIFFERS-AS-INTENDED on every OTHER axis; `why`
                                                          is stored in each golden)
    corpus_gate.py selftest                               the gate's mutants (no qemu, no run: built from the goldens), ~10 s
    common: --changes FILE (default corpus_changes.json beside this file) · --goldens DIR · --answers DIR · --service-maps DIR ·
            --household-goldens DIR (default ~/ma5671a_scratch_keep/agents/W961/goldens_household; absent = said, not failed;
            its answers/ and service_maps/ hold the household's answer and map goldens) ·
            --json FILE (the per-session verdicts) · --show N (difference lines per session)
    classify / pin-* want the RUN directory (corpus_run's --out: the session *.json files); given `run`'s --out (their parent,
    which holds run/ and trees/) they refuse with a usage error naming the directory they want

THE AXES (each compared whole; a declaration names the ones it may change):
  canon.gem_ports · canon.lan_ports · canon.bridge_ports · canon.tagging_filters · canon.ext_vlans
        corpus_run.canon() recomputed from the build's vlan_hw: the indexes omcid / the driver ALLOCATE are named by content, so a
        changed write ORDER is not a difference
  bridges       the bridge table (PE 0x4c: member slots + flood mask, W962 §6) and the bridge-port bits (PE 0x41 w0/w1/w3, W962
                §5), decoded from the CHIP STATE rows - what vlan_hw does not read and the frame walk needs (W963 §5.3)
  tables_other  every other CHIP STATE table row vlan_hw does not decode (raw words; e.g. 0x0b learning limits, 0x42 p-mapper,
                0x46) - ⚠ raw, so a GEM re-index shows here
  api           the last in-bytes of every other typed driver request (QoS, LAN port, GTC …: corpus_run's `api`)
  tconts        the T-CONTs the fake driver holds
  answers       omcid's answer to every fed frame: (request header, result byte, sha1 of the whole answer without its TCI,
                its VOLATILE attributes zeroed: ONU2-G SysUpTime and every PM class's interval end time, which depend on when
                the run answered - W978; located by omcid's descriptor table, src/omcid/me_desc) — and, W1334 T12, its FIELDS
                (answer_fields: an upload record's or a Get's attributes, a Get's masks, a MIB upload's count, any other
                answer's content), the golden's by fingerprint. A differing answer is broken into POINTS: a result (golden ->
                build), a field of (class, instance) — an upload's records compared as the upload's SET, never frame by frame
                (an instance added or left out shifts the frames) —, an upload's order / split (`shape`), bytes outside every
                field, or `unknown` (the golden row carries no fields: pin-fields)
  upload_missing  (class, instance) pairs the golden's MIB upload carried and the build's does not
  service_map   omcid's own Service Map (TASKS #672: var/run/omci-ng/service_map.json at the session's end, corpus_run's
                `service_map`), without corpus_run.SERVICE_MAP_VOLATILE (compiled_ms, mib_gen, the header pid / updated_s), each service's `traffic` and the service check's `since_s` (the replaying host's monotonic second), services compared by id (their order is not a difference) -
                DESCRIPTION, not programming: a row naming only this axis carries `map` assertions (below) instead of a label
  upload_extra  a (class, instance) the build uploads that the golden never did — a LOCAL instance leaking to the OLT, so
                UNEXPECTED unless a row declares that EXACT pair (W1334 §5.3, W1342): `"upload_extra": "C:I"` — one pair a row,
                its `why` naming the OEM evidence that the instance is the stock ONT's own; a pair no row names stays UNEXPECTED
  NOT AN AXIS - UNCALIBRATED (W1000, W991 G14): a run whose corpus_run `uncalibrated` marks are not empty (a value fed from the
  report's MIB snapshot that equals a recorded recipe write, or - W1126 - a value the report masked that the feed substituted:
  the OLT's own value is not recoverable) gets `UNCALIBRATED …` lines under
  its verdict whatever its class, ` [UNCALIBRATED]` on every difference line under a Service Map member naming a marked ME, the marks
  in its --json row, and a summary line; pin-service-maps stores them beside the map. The class is never changed by it.
  THE SERIAL CONTROL (W1095, not an axis): the runner replays every session with its report's serial maker code (corpus_run.py
  serial_of: a synthetic serial, the code kept); a session with a code whose persona (persona.json's, an older image's inside
  omcid.json) does not name that code (version 2: persona.serial_maker_code — persona.family.… / persona.stack.… before W1334
  step 5's F2; an older tree's version 1: persona.serial.maker_code — corpus_run.persona_record)
  - or a run without the runner's serial record (older than W1095), or no persona at all - is BROKEN; otherwise its lines start
  `persona: serial CODE -> device D, stack S`. The stack's answer changes are ordinary axis differences.

THE DECLARATIONS (corpus_changes.json, DATA - the parts edit it, never this file): {"format": 2, "changes": [ROW…]}; a ROW is
  {"rule": "R6", "sessions": ["<exact session name>", …], "axes": [AXIS…], "label": {frame_walk --expect document} |
   "<repo-relative path of one>", "answers": [ENTRY…] (only with the axis answers), "why": "<the reason, with its source>",
   "map": [{"path": "services[id=bp:0x110a].delivered", "is": "yes"} | {"path": P, "absent": true} | {"path": P, "present": true}, …]}
  `map` (required with the axis service_map): what the build's Service Map must now say. A path is dot-separated members; a
  member may select list elements - `[N]` the Nth, `[key=value]` every element whose key prints as value (at least one must
  exist, and the assertion must hold for each). A row naming ONLY service_map needs no label (no programming moved: the frame
  walk is not run for it); any other row still needs one.
  An ENTRY (W1334 T12 — format 2) is ONE answer change, named as narrowly as the answer allows: {"type": "get" | "set" | "create"
  | "mib_upload_next" | …, "class": C, "inst": I (an upload record's: the ME it CARRIES, never the request's class 2), and
  "result": [GOLDEN, BUILD] (the result bytes) | "fields": {FIELD: {"old": V, "new": V}, …}} — FIELD an attribute number or
  masks / count / content / rest, V the bytes in hex, {"sha1": FINGERPRINT} (a value named, not written — the report suggests it
  where no --reference run gave the old bytes), {"form": "TEXT"} (a private value by its form: only that it differs is checked)
  or null (absent on that side) — or {"type": "mib_upload_next", "shape": true}. An entry covers a point when the type, class,
  instance and the result pair / the field's two values are the point's; every point must be covered, and every entry and every
  field of an entry must cover one in EACH session its row names. (Until format 2 a row allowed answers by request class and
  result byte: a row naming class 2 allowed every record of every ME of the upload — a retired option moved ONU-G attribute 4
  in one tester's upload and the gate stayed silent; that form is refused.)
  REFUSED (exit 3): a household session named (its golden is in --household-goldens, or the name starts `household:`); a session
  with no golden; a pattern instead of a name; an unknown axis; the axis upload_extra without its ONE pair `"upload_extra":
  "C:I"` (or the pair without the axis, a list, a pattern); a row without a label assertion
  (up / down / findings / no_findings) unless its only axis is service_map, or without `why`; `answers` not a list of well-formed
  entries (the format-1 classes / results form among them, an entry twice, a field whose two values are equal); service_map
  without `map`, `map` without service_map, or an assertion that does not parse; a document of another format.
  ⚠ The household's Service Map cannot be declared either (no row may name it): a description change that moves it is re-pinned
  with pin-service-maps (household sessions only, --why) once the gate shows every other axis SAME.
  A row is checked in EACH session it names that ran: naming a session that does not differ is STALE, naming an axis, an
  entry, a field or an upload_extra pair that does not differ there is WIDER than the difference — both make the session
  UNEXPECTED (a row wider than its change is how a later change hid behind it), the line saying what the row should say.
  (Declare BEFORE the change's run, in the change's commit: on the run before the change the row is STALE, as it should be.)

Exit: 0 every session SAME or DIFFERS-AS-INTENDED · 1 an UNEXPECTED session · 2 a BROKEN session (takes precedence over 1) ·
3 usage / the declarations refused. The household goldens must be SAME: no row may name them, so any difference there is
UNEXPECTED. Every qemu run is the caller's to wrap: `port_scoping/scripts/host_guard.sh -- corpus_gate.py run …`.
LIMITS: the runner's (tools_doc corpus_run row: the fake driver is not the GPE, QoS only as raw api, the OLT vendor id from
corpus_labels.json, the scrubbed recordings); the frame walk's (W963 §6: no MAC / IGMP model, the p-mapper's PCP not read); the
answer goldens were pinned from one run (`pinned_from` in each file) whose result bytes were checked against the run that made the
canon goldens (W974), re-pinned with the volatile attributes zeroed (W978: the raw hashes of the re-run equal the old pins); a session subset proves only that subset (printed PARTIAL).
A golden row's fields exist only where a run reproduced it byte for byte (pin-fields; a row no run reproduces gives an
`unknown` point when it differs - undeclarable until one does); a field is sized by omcid's descriptor table, so a class it does
not lay out is one `rest` field from its first unknown attribute; the fields fingerprint values, so a declared value is checked,
never printed from a golden (values longer than 8 bytes are suggested by fingerprint)."""
import argparse, collections, copy, glob, hashlib, importlib.util, json, os, re, shutil, subprocess, sys, tempfile, time

HERE = os.path.dirname(os.path.abspath(__file__))
REPO_DEFAULT = os.path.abspath(os.path.join(HERE, "..", "..", ".."))
FW_DIR = os.path.join(HERE, "..", "frame_walk")
sys.dont_write_bytecode = True
sys.path.insert(0, FW_DIR)
import fw_input  # noqa: E402
import frame_walk  # noqa: E402


def _load_runner():
    spec = importlib.util.spec_from_file_location("corpus_run", os.path.join(HERE, "corpus_run.py"))
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


CR = _load_runner()
RUNNER = os.path.join(HERE, "corpus_run.py")
CANON_AXES = ("canon.gem_ports", "canon.lan_ports", "canon.bridge_ports", "canon.tagging_filters", "canon.ext_vlans")
AXES = CANON_AXES + ("bridges", "tables_other", "api", "tconts", "answers", "upload_missing", "upload_extra", "service_map")
# the axes no programming moves: a row naming only these needs no frame-walk label (the description; the upload's instances)
NO_LABEL_AXES = ("service_map", "upload_extra")
# the CHIP STATE tables another axis covers: vlan_hw's reads (corpus_run ROWS: tagging filter 0x11, 0x19, 0x21, ext-VLAN 0x29-0x2b,
# bridge port 0x41, LAN port 0x43) + the VLAN list 0x12 it follows + the bridge table 0x4c (axis bridges)
COVERED = set(CR.ROWS) | {0x12, 0x4c}
HOUSEHOLD_DEFAULT = os.path.expanduser("~/ma5671a_scratch_keep/agents/W961/goldens_household")
CLASSES = ("SAME", "DIFFERS-AS-INTENDED", "UNEXPECTED", "BROKEN")


class Refused(Exception):
    """the declarations file is not acceptable (exit 3)"""


def jload(path):
    with open(path, encoding="utf-8") as f:
        return json.load(f)


# ------------------------------------------------------------------------------------------------------------ decoding
def table_rows(tables, tid):
    """{row: [8 words]} of one CHIP STATE table (corpus_run's `tables`: "0xTT:ROW" -> hex words, trailing zeros trimmed)"""
    out = {}
    for k, v in (tables or {}).items():
        t, r = k.split(":")
        if int(t, 16) == tid:
            w = [int(x, 16) for x in v.split()]
            out[int(r)] = w + [0] * (8 - len(w))
    return out


def decode_bridges(tables):
    """PE 0x4c (W962 §6, DATA: formatter anon@0x304c8): slot n = data byte (0x17 - n) & 0x7f, 127 = empty; d6[31:16] = flood
    mask. Same void rules as fw_input.parse_bridges (the read-back side)."""
    out = {}
    for row, d in sorted(table_rows(tables, 0x4c).items()):
        b = [(d[i // 4] >> (24 - 8 * (i % 4))) & 0xff for i in range(32)]
        slots = {n: b[0x17 - n] & 0x7f for n in range(16) if b[0x17 - n] & 0x7f != 127}
        mask = (d[6] >> 16) & 0xffff
        if mask == 0 and len(slots) == 16 and all(v == 0 for v in slots.values()):
            continue
        if not slots and not mask:
            continue
        out[row] = {"slots": slots, "flood_mask": mask}
    return out


def decode_bp_bits(tables):
    """PE 0x41 (W962 §5, DATA: formatter @0x2e9bc-0x2eae8): the fields fw_input.BP_BITS names"""
    out = {}
    for row, w in sorted(table_rows(tables, 0x41).items()):
        w0, w1, w3 = w[0], w[1], w[3]
        out[row] = {"tp_type": (w0 >> 8) & 3, "tp_pointer": w0 & 0xff, "egress_filter_mask": (w1 >> 16) & 0x3ff,
                    "port_state": (w3 >> 19) & 3, "bridge_index": (w3 >> 16) & 7, "forwarding_method": (w3 >> 12) & 0xf,
                    "port_lock_enable": (w3 >> 11) & 1, "umc_flood_disable_ipv6": (w3 >> 10) & 1,
                    "local_switching_enable": (w3 >> 8) & 1, "umc_flood_disable": (w3 >> 4) & 1,
                    "uuc_flood_disable": (w3 >> 3) & 1, "learning_enable": w3 & 1}
    return out


def walk_state(res):
    """the frame walk's input (frame_walk-state/1) from a run's end state: vlan_hw + the decoded bridge table and bits"""
    return {"format": fw_input.STATE_FORMAT, "vlan_hw": res["vlan_hw"], "bridges": decode_bridges(res.get("tables")),
            "bp_bits": decode_bp_bits(res.get("tables")), "fids": None, "source": "corpus_gate (corpus_run end state)"}


# ---- VOLATILE ATTRIBUTES (W978): values that depend on WHEN the run answered, not on what it was fed. Their bytes are
# zeroed before an answer is hashed, in the golden's pin and in the build alike, so run timing (`--jobs 4` vs 1) cannot
# move an answer; every other byte of the answer still counts. By G.988 attribute NAME, over omcid's own descriptor table:
#   SysUpTime          ONU2-G (257) a10: 10 ms ticks since omcid started (OMCID-FIX(sysuptime))
#   Interval end time  attribute 1 of every PM history-data class: the 15-min interval counter since Synchronize time
# The layout (attribute sizes) is omcid's descriptor table (src/omcid/me_desc: 7.5.1's + 8.19.3's appended attributes).
VOLATILE_ATTR_NAMES = ("SysUpTime", "Interval end time")
ME_DESC = os.path.join(HERE, "..", "..", "src", "omcid", "me_desc")
_LAYOUT = None


def me_layout():
    """{class: {attr n: (size, volatile)}} from omcid's descriptor tables"""
    global _LAYOUT
    if _LAYOUT is None:
        lay = {}
        for c, v in jload(os.path.join(ME_DESC, "omcid751_me.json"))["classes"].items():
            lay[int(c)] = {a["n"]: (a["size"], a["name"] in VOLATILE_ATTR_NAMES) for a in v["attrs"]}
        for c, rows in (jload(os.path.join(ME_DESC, "omcid819_later.json")).get("append") or {}).items():
            for a in rows:
                lay.setdefault(int(c), {})[a["n"]] = (a["size"], a["name"] in VOLATILE_ATTR_NAMES)
        _LAYOUT = lay
    return _LAYOUT


def _zero_attrs(b, at, cls, mask, end):
    """zero the volatile attributes of class `cls` laid out from byte `at` per `mask` (attribute 1 = bit 15); -> the offset
    after the last attribute, or None when the class or an attribute is unknown (nothing past it can be located)"""
    lay = me_layout().get(cls)
    if lay is None:
        return None
    o = at
    for n in range(1, 17):
        if not mask & (0x8000 >> (n - 1)):
            continue
        if n not in lay:
            return None
        size, vol = lay[n]
        if vol:
            for i in range(o, min(o + size, end)):
                b[i] = 0
        o += size
    return o


def normalise_answer(rep):
    """the answer (hex from the message type, TCI dropped) with its volatile attribute bytes zeroed; -> (hex, upload pairs).
    MIB upload next (baseline: ONE record at content+0; extended: records {class, inst, mask, values} back to back — walked
    while each class is in the descriptor table) and Get (baseline: attributes at content+3; extended: at content+7, after
    the optional / execution masks). Any other answer, or one too short to carry its header, is returned unchanged."""
    up = []
    try:
        b = bytearray.fromhex(rep)
    except ValueError:
        return rep, up
    if len(b) < 6:
        return rep, up
    orig = bytes(b)
    act, ext = b[0] & 0x1f, b[1] == 0x0b
    c0 = 8 if ext else 6
    end = min(len(b), c0 + int.from_bytes(b[6:8], "big")) if ext and len(b) >= 8 else len(b)
    if act == 0x0e and len(b) >= c0 + 4:                       # MIB upload next
        o = c0
        while o + 4 <= end:
            cls, inst = int.from_bytes(b[o:o + 2], "big"), int.from_bytes(b[o + 2:o + 4], "big")
            if o > c0 and cls == 0 and inst == 0:              # an extended message's zero tail
                break
            up.append("%d:%d" % (cls, inst))
            if o + 6 > end:
                break
            nxt = _zero_attrs(b, o + 6, cls, int.from_bytes(b[o + 4:o + 6], "big"), end)
            if not ext or nxt is None:
                break
            o = nxt
    elif act == 0x09 and len(b) >= c0 + 3:                     # Get
        cls = int.from_bytes(b[2:4], "big")
        mask = int.from_bytes(b[c0 + 1:c0 + 3], "big")
        _zero_attrs(b, c0 + (7 if ext else 3), cls, mask, end if ext else min(len(b), c0 + 28))
    if bytes(b) == orig:
        return rep, up                                         # untouched: the very string (its sha1 = the pinned one)
    h = b.hex()
    return (h.upper() if rep.isupper() else h), up


def fp(b):
    """the fingerprint of a field's bytes (sha1[:12]): an answer golden names a value by it, never by the value"""
    return hashlib.sha1(bytes(b)).hexdigest()[:12]


def _attr_walk(b, at, cls, mask, end):
    """{attribute n: its bytes} of class `cls` laid out from byte `at` per `mask`, and the bytes past the last attribute the
    descriptor table sizes (an unknown class or attribute ends the walk: everything from there is the `rest`)"""
    lay = me_layout().get(cls) or {}
    out, o = {}, at
    for n in range(1, 17):
        if not mask & (0x8000 >> (n - 1)):
            continue
        if n not in lay:
            return out, bytes(b[o:end]), o
        out[n] = bytes(b[o:min(o + lay[n][0], end)])
        o += lay[n][0]
    return out, b"", o


def answer_fields(norm, in_count=True):
    """W1334 T12: what an answer SAYS, field by field, from its normalised hex (normalise_answer: volatile bytes zeroed) ->
    [[class, instance, {field: bytes}]], one record per ME the answer speaks of — so a difference is named by the class, the
    instance and the ATTRIBUTE (or the field) it is in, never by the request's class alone (an upload record answers a
    request of class 2, whatever ME it carries). The fields: a MIB upload next's records (`in_count` False — an answer past
    the count its MIB upload announced — gives none: no OLT reads it as a record), each attribute "N" its own field and
    `rest` the bytes past the last attribute the descriptor table sizes; a Get's attributes + `masks` (the optional /
    execution masks); a MIB upload answer's `count`; a Set's `unsupported` / `failed` masks and a Create's `failed` mask (G.988's
    optional-attribute and attribute-execution masks; `rest` = their bytes after); any other answer's `content` (its bytes after
    the result byte)."""
    try:
        b = bytes.fromhex(norm)
    except (TypeError, ValueError):
        return []
    if len(b) < 6:
        return []
    act, ext = b[0] & 0x1f, b[1] == 0x0b
    c0 = 8 if ext else 6
    end = min(len(b), c0 + int.from_bytes(b[6:8], "big")) if ext and len(b) >= 8 else len(b)
    hc, hi = int.from_bytes(b[2:4], "big"), int.from_bytes(b[4:6], "big")
    if act == 0x0e:
        out, o = [], c0
        while in_count and o + 4 <= end:
            cls, inst = int.from_bytes(b[o:o + 2], "big"), int.from_bytes(b[o + 2:o + 4], "big")
            if o > c0 and cls == 0 and inst == 0:
                break
            if o + 6 > end:
                out.append([cls, inst, {}])
                break
            attrs, rest, nxt = _attr_walk(b, o + 6, cls, int.from_bytes(b[o + 4:o + 6], "big"),
                                          end if ext else min(end, c0 + 32))
            f = {str(n): v for n, v in attrs.items()}
            if not ext or rest:
                f["rest"] = rest if rest else bytes(b[nxt:min(end, c0 + 32)])
            out.append([cls, inst, f])
            if not ext or rest:
                break
            o = nxt
        return out
    if act == 0x09 and len(b) >= c0 + 3:
        mask = int.from_bytes(b[c0 + 1:c0 + 3], "big")
        a0, aend = (c0 + 7, end) if ext else (c0 + 3, min(end, c0 + 28))
        attrs, rest, nxt = _attr_walk(b, a0, hc, mask, aend)
        f = {str(n): v for n, v in attrs.items()}
        f["rest"] = rest if rest else bytes(b[nxt:aend])
        f["masks"] = bytes(b[c0 + 3:c0 + 7]) if ext else bytes(b[c0 + 28:c0 + 32])
        return [[hc, hi, f]]
    if act == 0x0d:
        return [[hc, hi, {"count": bytes(b[c0:c0 + 2])}]]
    if act == 0x08:                   # Set: the optional-attribute (unsupported) and attribute-execution (failed) masks
        return [[hc, hi, {"unsupported": bytes(b[c0 + 1:c0 + 3]), "failed": bytes(b[c0 + 3:c0 + 5]), "rest": bytes(b[c0 + 5:end])}]]
    if act == 0x04:                   # Create: the attribute-execution (failed) mask
        return [[hc, hi, {"failed": bytes(b[c0 + 1:c0 + 3]), "rest": bytes(b[c0 + 3:end])}]]
    return [[hc, hi, {"content": bytes(b[c0 + 1:end])}]]


def fields_fp(fields):
    """answer_fields -> the golden's form: every field's bytes as its fingerprint"""
    return [[c, i, {k: fp(v) for k, v in f.items()}] for c, i, f in fields]


def upload_count(rep):
    """the number of upload-next commands a MIB upload answer announces (G.988 A.2.13: its first content bytes), else None"""
    try:
        b = bytes.fromhex(rep)
    except (TypeError, ValueError):
        return None
    c0 = 8 if len(b) > 1 and b[1] == 0x0b else 6
    return int.from_bytes(b[c0:c0 + 2], "big") if len(b) >= c0 + 2 and b[0] & 0x1f == 0x0d else None


def answer_rows(replies, fed=None):
    """[(k, request header, result byte, sha1 of the answer, volatile bytes zeroed, its fields — answer_fields, the bytes)]
    and the MIB upload's (class, instance) pairs. W1324: an upload-next request past the count the build's own MIB upload
    answer announced is one no OLT sends — the recording fed it because the RECORDED module announced more (a persona that
    uploads fewer instances): its answer is in the rows (axis answers) but names no uploaded instance (and no record in its
    fields). W1334 §5.2.1 F1, the other way: an upload-next the RUNNER fed (`synthetic`: the build announced more than the
    recording asked — corpus_run.upload_tail) names its instances in the upload and is no row (no golden has its answer);
    its records go to `fed` [(k of the row it follows, fields)] when a list is given"""
    rows, up = [], set()
    announced, seen = None, 0
    for r in replies or []:
        rep = r.get("reply")
        if rep is None:
            raise ValueError("the run's replies carry no whole answer (a runner older than W974)")
        norm, pairs = normalise_answer(rep) if rep else (rep, [])
        is_next = r["req"][:2] in ("4e", "0e")
        in_count = not is_next or announced is None or seen < announced
        if not r.get("synthetic"):
            rows.append([r["k"], r["req"], r.get("result") or "", hashlib.sha1(norm.encode()).hexdigest()[:12] if rep else "",
                         answer_fields(norm, in_count) if rep else []])
        elif fed is not None and is_next and rep:
            fed.append((r["k"], answer_fields(norm, in_count)))
        if r["req"][:2] in ("4d", "0d"):                    # MIB upload: a new count, a new sequence
            announced, seen = upload_count(rep), 0
        if is_next:                                         # MIB upload next; rep starts at the message type (TCI dropped)
            if in_count:
                up.update(pairs)
            seen += 1
    return rows, sorted(up, key=lambda x: tuple(int(y) for y in x.split(":")))


def axes_of(res):
    """the compared view of one end state (a run's OUT/<session>.json, or a golden)"""
    cn = CR.canon(res["vlan_hw"])
    v = {"canon." + k: cn[k] for k in ("gem_ports", "lan_ports", "bridge_ports", "tagging_filters", "ext_vlans")}
    v["bridges"] = {"bridges": {str(k): {"slots": {str(a): b for a, b in x["slots"].items()}, "flood_mask": x["flood_mask"]}
                                for k, x in decode_bridges(res.get("tables")).items()},
                    "bp_bits": {str(k): x for k, x in decode_bp_bits(res.get("tables")).items()}}
    v["tables_other"] = {k: x for k, x in (res.get("tables") or {}).items() if int(k.split(":")[0], 16) not in COVERED}
    v["api"] = res.get("api")
    v["tconts"] = res.get("tconts")
    v["service_map"] = map_view(res.get("service_map"))
    return v


def map_view(doc):
    """the compared Service Map (axis service_map): corpus_run.service_map_view (the volatile members dropped), services keyed
    by id so their ORDER is not a difference (a list with a missing or repeated id stays a list)"""
    d = CR.service_map_view(doc)
    if not isinstance(d, dict):
        return d
    d = dict(d)
    sv = d.get("services")
    if isinstance(sv, list):
        ids = [x.get("id") if isinstance(x, dict) else None for x in sv]
        if None not in ids and len(set(ids)) == len(ids):
            d["services"] = {i: x for i, x in zip(ids, sv)}
    return d


# ---- the `map` assertions of a service_map declaration
_SEG = re.compile(r"^([A-Za-z_][A-Za-z0-9_]*)((?:\[[^\]]+\])*)$")


def parse_path(path):
    """'services[id=bp:0x110a].delivered' -> [(member, [selector…])…]; a selector is int N or (key, value); raises ValueError"""
    if not isinstance(path, str) or not path:
        raise ValueError("a path must be a non-empty string")
    out = []
    for seg in path.split("."):
        m = _SEG.match(seg)
        if not m:
            raise ValueError("%r: segment %r is not member[selector]…" % (path, seg))
        sels = []
        for sel in re.findall(r"\[([^\]]+)\]", m.group(2)):
            if re.fullmatch(r"\d+", sel):
                sels.append(int(sel))
            elif "=" in sel and sel.split("=", 1)[0]:
                sels.append(tuple(sel.split("=", 1)))
            else:
                raise ValueError("%r: selector [%s] is neither [N] nor [key=value]" % (path, sel))
        out.append((m.group(1), sels))
    return out


def _elems(x):
    return list(x.values()) if isinstance(x, dict) else (x if isinstance(x, list) else None)


_MISSING = object()


def resolve(doc, path):
    """-> the values the path selects in the RAW map document (services as the list omcid writes); a member a value lacks
    resolves to _MISSING for that value; a [key=value] selector matching nothing resolves to [] (the assertion fails)"""
    vals = [doc]
    for member, sels in parse_path(path):
        nxt = []
        for v in vals:
            nxt.append(v.get(member, _MISSING) if isinstance(v, dict) else _MISSING)
        vals = nxt
        for sel in sels:
            nxt = []
            for v in vals:
                el = _elems(v)
                if el is None:
                    nxt.append(_MISSING)
                elif isinstance(sel, int):
                    nxt.append(el[sel] if sel < len(el) else _MISSING)
                else:
                    k, want = sel
                    nxt += [e for e in el if isinstance(e, dict) and k in e and
                            (e[k] if isinstance(e[k], str) else json.dumps(e[k])) == want]
            vals = nxt
    return vals


def check_map(doc, asserts):
    """-> [failure lines] of a row's `map` assertions on a build's Service Map (raw: services as a list)"""
    fails = []
    for a in asserts:
        vals = resolve(doc, a["path"])
        if not vals:
            fails.append("map %s: selects nothing" % a["path"])
            continue
        for v in vals:
            if "is" in a and v != a["is"]:
                fails.append("map %s: %s, not %s" % (a["path"], "absent" if v is _MISSING else json.dumps(v)[:120],
                                                       json.dumps(a["is"])[:120]))
            elif a.get("absent") and v is not _MISSING:
                fails.append("map %s: present (%s), declared absent" % (a["path"], json.dumps(v)[:120]))
            elif a.get("present") and v is _MISSING:
                fails.append("map %s: absent, declared present" % a["path"])
    return fails


def validate_map(asserts, where):
    if not isinstance(asserts, list) or not asserts:
        raise Refused("%s: axis service_map needs \"map\": [{\"path\": …, \"is\": …} …] (what the map must now say)" % where)
    for a in asserts:
        if not isinstance(a, dict) or sum(1 for k in ("is", "absent", "present") if k in a) != 1 or \
                set(a) - {"path", "is", "absent", "present", "note"}:
            raise Refused("%s: map assertion %r: one of is / absent / present beside its path" % (where, a))
        if ("absent" in a and a["absent"] is not True) or ("present" in a and a["present"] is not True):
            raise Refused("%s: map assertion %r: absent / present take true" % (where, a))
        try:
            parse_path(a.get("path"))
        except ValueError as e:
            raise Refused("%s: map assertion: %s" % (where, e))


# ------------------------------------------------------------------------------------------------------------ the corpus
class Corpus:
    def __init__(self, goldens, answers, household, service_maps=None):
        self.goldens_dir, self.answers_dir, self.household_dir = goldens, answers, household
        self.maps_dir = service_maps or os.path.join(HERE, "service_maps")
        self.golden, self.house = {}, set()
        for g in sorted(glob.glob(os.path.join(goldens, "*.json"))):
            self.golden[jload(g)["session"]] = g
        self.household_present = bool(household and os.path.isdir(household) and glob.glob(os.path.join(household, "*.json")))
        if self.household_present:
            for g in sorted(glob.glob(os.path.join(household, "*.json"))):
                s = jload(g)["session"]
                self.golden[s] = g
                self.house.add(s)

    def is_household(self, s):
        return s in self.house or s.startswith("household:")

    def answers_path(self, s):
        d = os.path.join(self.household_dir, "answers") if s in self.house else self.answers_dir
        return os.path.join(d, CR.safe(s) + ".json")

    def map_path(self, s):
        d = os.path.join(self.household_dir, "service_maps") if s in self.house else self.maps_dir
        return os.path.join(d, CR.safe(s) + ".json")

    def household_dirs(self):
        """the capture directories the runner needs (--household), from each household golden's own inputs"""
        return sorted({os.path.dirname(jload(self.golden[s])["inputs"]["recording"]) for s in self.house})


FIELD_NAMES = tuple(str(n) for n in range(1, 17)) + ("masks", "count", "content", "rest", "unsupported", "failed")


def _valid_value(v):
    """a declared value: hex (the bytes), {"sha1": the fingerprint} (a value named, not written), {"form": TEXT} (a private value
    stated by its form: only that it differs is checked), or null (the field is absent on that side)"""
    if v is None:
        return True
    if isinstance(v, str):
        return bool(re.fullmatch(r"(?:[0-9a-f]{2})+", v))
    if isinstance(v, dict) and set(v) == {"sha1"}:
        return isinstance(v["sha1"], str) and bool(re.fullmatch(r"[0-9a-f]{12}", v["sha1"]))
    return isinstance(v, dict) and set(v) == {"form"} and isinstance(v["form"], str) and bool(v["form"].strip())


def validate_entries(an, where):
    """W1334 T12: the axis answers is declared POINT BY POINT — a list of entries, each ONE answer change: {"type": the message
    type (get, set, create, mib_upload_next, …), "class", "inst" (an upload record's: the ME it carries, not the request's
    class 2), and what changed: "result": [golden, build] | "fields": {FIELD: {"old": V, "new": V}} (FIELD an attribute number,
    or masks / count / content / rest) — or {"type": "mib_upload_next", "shape": true} (the upload's records equal, their order /
    split not)}. The class-and-result form (`{"classes": [..], "results": [..]}`) is refused: an upload record answers a
    request of class 2, so a row naming class 2 allowed every record of every ME of the upload."""
    if isinstance(an, dict) and ("classes" in an or "results" in an):
        raise Refused("%s: `answers` by classes and results is retired (a row naming class 2 allowed every upload record): "
                      "list the entries — {\"type\", \"class\", \"inst\", \"result\": [golden, build] | \"fields\": {N: {\"old\", "
                      "\"new\"}}} — as the gate's report suggests them" % where)
    if not isinstance(an, list) or not an:
        raise Refused("%s: axis answers needs \"answers\": [entry…] (one entry per answer change)" % where)
    seen = set()
    for e in an:
        bad = None
        if not isinstance(e, dict) or e.get("type") not in ACT_OF:
            bad = "a type of %s" % ", ".join(sorted(ACT_OF))
        elif e.get("shape") is not None:
            if set(e) != {"type", "shape"} or e["shape"] is not True or e["type"] != "mib_upload_next":
                bad = "a shape entry is exactly {\"type\": \"mib_upload_next\", \"shape\": true}"
        elif set(e) - {"type", "class", "inst", "result", "fields", "note"} or \
                not all(isinstance(e.get(k), int) and not isinstance(e.get(k), bool) and 0 <= e[k] <= 0xffff
                        for k in ("class", "inst")):
            bad = "type, class, inst (numbers) and result or fields (a note beside them)"
        elif ("result" in e) == ("fields" in e):
            bad = "result OR fields"
        elif "result" in e and not (isinstance(e["result"], list) and len(e["result"]) == 2 and
                                    all(isinstance(x, str) and re.fullmatch(r"[0-9a-f]{2}", x) for x in e["result"]) and
                                    e["result"][0] != e["result"][1]):
            bad = "result = [golden, build], two differing result bytes"
        elif "fields" in e and not (isinstance(e["fields"], dict) and e["fields"] and all(
                k in FIELD_NAMES and isinstance(v, dict) and set(v) == {"old", "new"} and _valid_value(v["old"]) and
                _valid_value(v["new"]) and not (v["old"] is None and v["new"] is None) and
                not (isinstance(v["old"], str) and v["old"] == v["new"]) for k, v in e["fields"].items())):
            bad = "fields = {FIELD (an attribute 1-16, masks, count, content, rest): {\"old\": V, \"new\": V}}, V hex | " \
                  "{\"sha1\": FP} | {\"form\": TEXT} | null, the two not equal"
        if bad:
            raise Refused("%s: answers entry %s: %s" % (where, json.dumps(e)[:200], bad))
        k = json.dumps(dict(e, note=None), sort_keys=True)
        if k in seen:
            raise Refused("%s: answers entry %s twice" % (where, json.dumps(e)[:200]))
        seen.add(k)


def load_changes(path, corpus, repo):
    """the declarations, validated; -> {session: [row…]}"""
    try:
        doc = jload(path)
    except (OSError, ValueError) as e:
        raise Refused("%s: %s" % (path, e))
    if doc.get("format") != 2 or not isinstance(doc.get("changes"), list):
        raise Refused("%s: not a corpus_changes document (format 2 — the answers declared entry by entry, W1334 T12 —, a "
                      "`changes` list)" % path)
    by = {}
    for i, row in enumerate(doc["changes"]):
        where = "%s row %d (%s)" % (os.path.basename(path), i, row.get("rule") if isinstance(row, dict) else "?")
        if not isinstance(row, dict) or not isinstance(row.get("rule"), str) or not row["rule"].strip():
            raise Refused("%s: no rule id" % where)
        if not isinstance(row.get("why"), str) or not row["why"].strip():
            raise Refused("%s: no `why` (the reason and its source)" % where)
        ss = row.get("sessions")
        if not isinstance(ss, list) or not ss or not all(isinstance(s, str) for s in ss):
            raise Refused("%s: `sessions` must be a non-empty list of session names" % where)
        for s in ss:
            if corpus.is_household(s):
                raise Refused("%s: names the household session %s - the household line must not change (W970 §3); no "
                              "declaration may name it" % (where, s))
            if re.search(r"[*?\[\]|^$\\]", s):
                raise Refused("%s: %r is a pattern; a declaration names sessions exactly" % (where, s))
            if s not in corpus.golden:
                raise Refused("%s: no golden for session %s" % (where, s))
        ax = row.get("axes")
        if not isinstance(ax, list) or not ax:
            raise Refused("%s: `axes` must list what the change may alter (%s)" % (where, ", ".join(AXES)))
        bad = [a for a in ax if a not in AXES]
        if bad:
            raise Refused("%s: unknown axis %s" % (where, bad))
        if "upload_extra" in ax:
            pe = row.get("upload_extra")
            if not (isinstance(pe, str) and re.fullmatch(r"\d{1,5}:\d{1,5}", pe)):
                raise Refused("%s: axis upload_extra needs its ONE exact pair, \"upload_extra\": \"CLASS:INSTANCE\" (a row "
                              "declares one instance, with the OEM evidence that it is the stock ONT's own in its why)" % where)
        elif "upload_extra" in row:
            raise Refused("%s: `upload_extra` given without the axis upload_extra" % where)
        if "answers" in ax:
            validate_entries(row.get("answers"), where)
        elif row.get("answers"):
            raise Refused("%s: `answers` given without the axis answers" % where)
        if "service_map" in ax:
            validate_map(row.get("map"), where)
        elif "map" in row:
            raise Refused("%s: `map` given without the axis service_map" % where)
        lab = row.get("label")
        if lab is None and set(ax) <= set(NO_LABEL_AXES):
            r2 = dict(row, label=None, _where=where)
            for s in ss:
                by.setdefault(s, []).append(r2)
            continue
        if isinstance(lab, str):
            try:
                lab = jload(os.path.join(repo, lab))
            except (OSError, ValueError) as e:
                raise Refused("%s: label file %s: %s" % (where, lab, e))
        if not isinstance(lab, dict) or not any(lab.get(k) for k in ("up", "down", "findings", "no_findings")):
            raise Refused("%s: no label - a frame-walk --expect document with at least one up / down / findings / "
                          "no_findings assertion (the services that must be delivered)" % where)
        r2 = dict(row, label=lab, _where=where)
        for s in ss:
            by.setdefault(s, []).append(r2)
    return doc["changes"], by


# ------------------------------------------------------------------------------------------------------------ classify
def golden_view(corpus, s, need_map=True):
    """-> (axes view, answer rows, upload set) of the golden, or raises ValueError (an incomplete golden = BROKEN)"""
    g = jload(corpus.golden[s])
    v = axes_of(g)
    if v["canon.ext_vlans"] != g["canon"]["ext_vlans"] or v["canon.gem_ports"] != g["canon"]["gem_ports"]:
        raise ValueError("the golden's stored canon is not canon(its vlan_hw): a golden from another runner")
    ap = corpus.answers_path(s)
    if not os.path.isfile(ap):
        raise ValueError("no answer golden %s (corpus_gate.py pin-answers)" % ap)
    a = jload(ap)
    mp = corpus.map_path(s)
    if not need_map:
        v["service_map"] = None
    elif not os.path.isfile(mp):
        raise ValueError("no service-map golden %s (corpus_gate.py pin-service-maps)" % mp)
    else:
        v["service_map"] = map_view(jload(mp)["service_map"])
    return v, a["answers"], set(a["upload"])


def build_view(out, s, fed=None):
    """-> (result json, axes view, answer rows, upload set) of a run, or raises ValueError with the runner's verdict; the
    upload records the runner fed past the recording go to `fed` when a list is given (answer_rows)"""
    p = os.path.join(out, CR.safe(s) + ".json")
    if not os.path.isfile(p):
        raise ValueError("no end state (%s)" % p)
    r = jload(p)
    if r.get("verdict") != "RUN":
        raise ValueError(str(r.get("verdict")))
    w = jload(os.path.join(out, "work", CR.safe(s), "worker.json"))
    rows, up = answer_rows(w.get("replies"), fed)
    return r, axes_of(r), rows, set(up)


def diff_lines(x, y, show):
    d = CR.field_diff(x, y)
    return [s.replace(": ours ", ": build ").replace(" unit ", " golden ") for s in d[:show]], len(d)


# ---- THE ANSWERS AXIS, POINT BY POINT (W1334 T12). A declaration used to allow a session's answers by the REQUEST's class and
# the result byte: an upload record answers a request of class 2 (ONU data), so a row naming class 2 allowed every record of
# every ME of the upload, values and all — a retired option moved ONU-G attribute 4 in one tester's upload and the gate was
# silent. Now each differing answer is broken into POINTS — the class, the instance, the field (an attribute, or `masks` /
# `count` / `content` / `rest`) and the two values — and a declaration names each point it allows, values included; one that
# names more than differs is refused.
ACTS = {4: "create", 6: "delete", 8: "set", 9: "get", 11: "get_all_alarms", 12: "get_all_alarms_next", 13: "mib_upload",
        14: "mib_upload_next", 15: "mib_reset", 18: "test", 19: "start_download", 20: "download_section",
        21: "end_download", 22: "activate_image", 23: "commit_image", 24: "sync_time", 25: "reboot", 26: "get_next",
        28: "get_current", 29: "set_table"}
ACT_OF = {v: k for k, v in ACTS.items()}
NO_RESULT = (11, 13, 14)          # answers whose first content byte is no result (a count, an upload record's class)
# kind: result (old / new = the result bytes) · value (old = the golden's fingerprint, new = the build's bytes) · upload_value
# (the same, an ME of an upload, compared as the upload's SET of records — never frame by frame: an instance added or left out
# shifts every later frame) · upload_shape (the records equal, their order / split over the frames not) · bytes (the answer
# differs outside every field) · unknown (the golden carries no fields for the answer: pin-fields)
Point = collections.namedtuple("Point", "kind act cls inst field old new k upload")


def _gfields(g):
    """a golden row's fields ({(class, inst): {field: fingerprint}}), or None (an answer golden pinned before W1334 T12)"""
    if len(g) < 5 or g[4] is None:
        return None
    return {(c, i): f for c, i, f in g[4]}


def _bfields(b):
    return {(c, i): f for c, i, f in b[4]}


def answer_points(ba, ga, fed=()):
    """the differences of a session's answers (build rows — answer_rows, with bytes — against the golden's), as Points; the two
    frame lists are the same requests (classify checks it first)"""
    pts = []
    up_b, up_g, up_k, up_gk_missing, up_diff, cur = {}, {}, [], False, [], None

    def flush():
        if cur is None:
            return
        u = cur
        if up_gk_missing:
            if up_diff:
                pts.append(Point("unknown", 14, None, None, None, None, None, up_diff[0], u))
            return
        # (an instance one side alone uploads is the axes upload_extra / upload_missing — it shifts the frames, so the order /
        # split is a point only when both sides upload the same instances)
        same_rec = set(up_b) == set(up_g)
        for key in sorted(set(up_b) & set(up_g)):
            fb, fg = up_b[key], up_g[key]
            for fld in sorted(set(fb) | set(fg)):
                ob, og = fb.get(fld), fg.get(fld)
                if ob is None or og is None or fp(ob) != og:
                    same_rec = False
                    pts.append(Point("upload_value", 14, key[0], key[1], fld, og, ob, None, u))
        if up_diff and same_rec:
            pts.append(Point("upload_shape", 14, None, None, None, None, None, up_diff[0], u))
    fed_at = collections.defaultdict(list)
    for k, f in fed:
        fed_at[k].append(f)
    for b, g in zip(ba, ga):
        act = int(b[1][:2], 16) & 0x1f
        if act == 13:                                  # a MIB upload: the next upload starts here
            flush()
            cur, up_b, up_g, up_gk_missing, up_diff = b[0], {}, {}, False, []
        if act == 14:
            if cur is None:
                cur = b[0]
            for c, i, f in b[4]:
                up_b.setdefault((c, i), {}).update({kk: v for kk, v in f.items() if kk not in up_b.get((c, i), {})})
            for f in fed_at.get(b[0], []):
                for c, i, ff in f:
                    up_b.setdefault((c, i), {}).update({kk: v for kk, v in ff.items() if kk not in up_b.get((c, i), {})})
            gf = _gfields(g)
            if gf is None:
                up_gk_missing = True
            else:
                for (c, i), f in gf.items():
                    up_g.setdefault((c, i), {}).update({kk: v for kk, v in f.items() if kk not in up_g.get((c, i), {})})
            if b[:4] != g[:4]:
                up_diff.append(b[0])
            continue
        if b[:4] == g[:4]:
            continue
        cls, inst = int(b[1][4:8], 16), int(b[1][8:12], 16)
        if act not in NO_RESULT and b[2] != g[2]:
            pts.append(Point("result", act, cls, inst, None, g[2], b[2], b[0], None))
            continue
        gf = _gfields(g)
        if gf is None:
            pts.append(Point("unknown", act, cls, inst, None, None, None, b[0], None))
            continue
        bf, n0 = _bfields(b), len(pts)
        for key in sorted(set(bf) | set(gf)):
            fb, fg = bf.get(key, {}), gf.get(key, {})
            for fld in sorted(set(fb) | set(fg)):
                ob, og = fb.get(fld), fg.get(fld)
                if ob is None or og is None or fp(ob) != og:
                    pts.append(Point("value", act, key[0], key[1], fld, og, ob, b[0], None))
        if len(pts) == n0:
            pts.append(Point("bytes", act, cls, inst, None, None, None, b[0], None))
    flush()
    return pts


def _val_ok(spec, fpv, raw):
    """a declared value against a point's side: hex = these very bytes (the golden's side by its fingerprint), {"sha1": FP} =
    a value named by its fingerprint (a private one), {"form": TEXT} = a value stated by its form alone (it differs, its bytes
    not stated)"""
    if isinstance(spec, str):
        try:
            v = bytes.fromhex(spec)
        except ValueError:
            return False
        return (raw == v) if raw is not None else (fpv == fp(v))
    if isinstance(spec, dict) and set(spec) == {"sha1"}:
        return (fpv if raw is None else fp(raw)) == spec["sha1"]
    return isinstance(spec, dict) and set(spec) == {"form"}


def entry_covers(e, p):
    """does a declared answer entry cover the point (its message type, class, instance and what it says changed)"""
    if ACT_OF.get(e["type"]) != p.act:
        return False
    if p.kind == "upload_shape":
        return e.get("shape") is True
    if e.get("class") != p.cls or e.get("inst") != p.inst:
        return False
    if p.kind == "result":
        return e.get("result") == [p.old, p.new]
    if p.kind in ("value", "upload_value") and p.field in (e.get("fields") or {}):
        v = e["fields"][p.field]            # (null = the field is absent on that side: an attribute one side does not carry)
        return ((v["old"] is None) == (p.old is None) and (v["new"] is None) == (p.new is None) and
                (p.old is None or _val_ok(v["old"], p.old, None)) and (p.new is None or _val_ok(v["new"], None, p.new)))
    return False


def show_val(raw):
    """a value in a report or a suggested entry: its hex up to 8 bytes, else its fingerprint and length (a longer value may be
    text an OLT or a recording carries: it is named, not printed)"""
    return raw.hex() if len(raw) <= 8 else {"sha1": fp(raw)}


def point_text(p):
    if p.kind == "result":
        what = "result %s -> %s" % (p.old, p.new)
    elif p.kind in ("value", "upload_value"):
        what = "field %s: golden %s, build %s" % (p.field, "absent" if p.old is None else "sha1 " + p.old,
                                                  "absent" if p.new is None else json.dumps(show_val(p.new)))
    else:
        what = {"upload_shape": "the records equal, their order / split over the frames not",
                "bytes": "differs outside every field",
                "unknown": "the answer golden carries no fields for it (corpus_gate.py pin-fields)"}[p.kind]
    where = "upload #%s" % p.upload if p.upload is not None else "frame %s" % p.k
    return "%s %s %s%s: %s" % (where, ACTS.get(p.act, p.act), "" if p.cls is None else "ME %d" % p.cls,
                               "" if p.inst is None else ":%d" % p.inst, what)


def suggest(points, ref=None):
    """the narrowest entries that declare these points (the gate's own words for a row): one per (type, class, instance, result)
    or (type, class, instance) with its fields; old values from `ref` {fingerprint: bytes} where a reference run gave them
    (pin-fields --reference), else by fingerprint"""
    out = {}
    for p in points:
        if p.kind == "upload_shape":
            out[("shape", p.act)] = {"type": ACTS[p.act], "shape": True}
        elif p.kind == "result":
            out[("r", p.act, p.cls, p.inst, p.old, p.new)] = {"type": ACTS[p.act], "class": p.cls, "inst": p.inst,
                                                              "result": [p.old, p.new]}
        elif p.kind in ("value", "upload_value"):
            e = out.setdefault(("f", p.act, p.cls, p.inst), {"type": ACTS[p.act], "class": p.cls, "inst": p.inst, "fields": {}})
            old = (ref or {}).get(p.old)
            e["fields"][p.field] = {"old": None if p.old is None else show_val(old) if old is not None else {"sha1": p.old},
                                    "new": None if p.new is None else show_val(p.new)}
    return [out[k] for k in sorted(out, key=str)]


def view_axes_differ(bv, gv):
    """the axes of the end-state VIEW that differ (every axis but answers and the upload's two, which are not in the view)"""
    return [ax for ax in AXES if ax not in ("answers", "upload_missing", "upload_extra") and bv.get(ax) != gv.get(ax)]


def classify(s, build, gold, rows, show=6):
    """-> (class, [detail lines]); build/gold = (axes view, answer rows, upload set) or an Exception"""
    if isinstance(gold, Exception):
        return "BROKEN", ["golden: %s" % gold]
    if isinstance(build, Exception):
        return "BROKEN", ["runner: %s" % build]
    bv, ba, bu, *bf = build
    fed = bf[0] if bf else ()
    gv, ga, gu = gold
    det, diff_axes, pts, comparable = [], [], [], True
    for ax in view_axes_differ(bv, gv):
        diff_axes.append(ax)
        dl, n = diff_lines(bv.get(ax), gv.get(ax), show)
        det += ["%s: %d field(s) differ" % (ax, n)] + ["  " + x for x in dl]
    extra = sorted(bu - gu)
    if extra:
        det.append("upload_extra: the build uploads %d instance(s) the golden never did (a LOCAL instance reaching the OLT): %s"
                   % (len(extra), ", ".join(extra[:8])))
    if gu - bu:
        diff_axes.append("upload_missing")
        det.append("upload_missing: %s" % ", ".join(sorted(gu - bu)[:8]))
    if len(ba) != len(ga) or [x[:2] for x in ba] != [x[:2] for x in ga]:
        det.append("answers: the fed frames differ (%d vs the golden's %d): not a comparable session" % (len(ba), len(ga)))
        comparable = False
    else:
        pts = answer_points(ba, ga, fed)
        if pts:
            diff_axes.append("answers")
            det.append("answers: %d point(s) differ" % len(pts))
            det += ["  " + point_text(p) for p in pts[:show]]
    if not diff_axes and not extra and comparable:
        if rows:      # W1334 T12: a declaration of a session that does not differ is STALE — it would allow the next change
            return "UNEXPECTED", ["STALE: %s name(s) this session, which does not differ" % ", ".join(r["rule"] for r in rows)]
        return "SAME", []
    if not comparable:
        return "UNEXPECTED", det
    if extra:
        # W1334 §5.3 (W1342): an instance the golden never uploaded is UNEXPECTED unless a row names that exact pair
        named = {r["upload_extra"] for r in rows if "upload_extra" in r["axes"]}
        left = [x for x in extra if x not in named]
        if left:
            return "UNEXPECTED", ["upload_extra not declared (no row names the exact pair): %s" % ", ".join(left[:8])] + det
        diff_axes.append("upload_extra")
    if not rows:
        return "UNEXPECTED", ["no declaration names this session"] + det
    allowed = set(a for r in rows for a in r["axes"])
    undeclared = [a for a in diff_axes if a not in allowed]
    if undeclared:
        return "UNEXPECTED", ["differs on %s, which no declaration for this session names (rules %s)"
                              % (", ".join(undeclared), ", ".join(r["rule"] for r in rows))] + det
    entries = [e for r in rows if "answers" in r["axes"] for e in r["answers"]]
    left = [p for p in pts if not any(entry_covers(e, p) for e in entries)]
    if left:
        return "UNEXPECTED", ["answers: %d point(s) no declaration names; the narrowest entries: %s" % (
            len(left), json.dumps(suggest(left))[:700])] + ["  " + point_text(p) for p in left[:show]] + det
    wide = wider(rows, diff_axes, pts, extra)
    if wide:
        return "UNEXPECTED", wide + det
    return "WALK", det


def wider(rows, diff_axes, pts, extra):
    """W1334 T12: each declaration naming the session must be no wider than what differs in it — every axis it names differs,
    every answer entry covers a point and every field of an entry one of that field, its upload_extra pair is uploaded beyond
    the golden. -> the lines naming what a row should say instead ([] = every row exact)"""
    out = []
    for r in rows:
        bad = ["axis %s does not differ" % a for a in r["axes"] if a not in diff_axes and a != "upload_extra"]
        if "upload_extra" in r["axes"] and r["upload_extra"] not in extra:
            bad.append("the build uploads no %s beyond the golden" % r["upload_extra"])
        mine = []
        if "answers" in r["axes"]:
            for e in r["answers"]:
                got = [p for p in pts if entry_covers(e, p)]
                mine += got
                if not got:
                    bad.append("its entry %s covers no difference" % json.dumps(e)[:200])
                for fld in sorted((e.get("fields") or {})):
                    if got and not any(p.field == fld for p in got):
                        bad.append("its entry for %s ME %s:%s names field %s, which does not differ" % (
                            e["type"], e.get("class"), e.get("inst"), fld))
        if bad:
            out.append("WIDER than the difference: %s (%s): %s%s" % (
                r["rule"], r.get("_where", ""), "; ".join(bad),
                "; its answers should say: %s" % json.dumps(suggest(mine, {
                    fp(bytes.fromhex(v["old"])): bytes.fromhex(v["old"]) for e in r["answers"] for v in (e.get("fields") or {}).values()
                    if isinstance(v["old"], str)}))[:600] if "answers" in r["axes"] else ""))
    return out


def walk_rows(res, rows):
    """the frame walk of a build's end state against every declaring row's label, and the build's Service Map against every
    row's `map` assertions -> (class, lines). A row naming only service_map carries no label: the walk runs only for rows
    that have one."""
    fails, ok = [], []
    labelled = [r for r in rows if r.get("label")]
    if labelled:
        try:
            st = fw_input.normalise(walk_state(res))
            fw = frame_walk.run(st, sensitivity=False)
        except Exception as e:                    # the walk could not read the state: a probe failure, not a verdict
            return "BROKEN", ["frame walk: %s" % e]
        if fw.get("broken"):
            return "BROKEN", ["frame walk: BROKEN PROBE: %s" % "; ".join(fw["broken"])]
        for r in labelled:
            fails += ["label of %s: %s" % (r["rule"], f) for f in frame_walk.check_expect(fw, r["label"])]
        ok.append("label of %s: delivered" % ", ".join(r["rule"] for r in labelled))
    for r in rows:
        if r.get("map"):
            fails += ["%s: %s" % (r["rule"], f) for f in check_map(res.get("service_map"), r["map"])]
    mapped = [r["rule"] for r in rows if r.get("map")]
    if mapped:
        ok.append("map of %s: as declared" % ", ".join(mapped))
    if fails:
        return "UNEXPECTED", fails
    return "DIFFERS-AS-INTENDED", ok


def uncal_lines(res):
    """W1000 (W991 G14): the UNCALIBRATED values a run rests on (corpus_run.uncalibrated: fed from the report's MIB snapshot AND
    equal to a recorded recipe write) -> (lines, the field_diff prefixes of the Service Map members naming them). A run without
    the mark (a recording that prints its Create bodies, or no recipe write) gives none."""
    u = (res or {}).get("uncalibrated") or {}
    mk = u.get("marks") or []
    if not mk:
        return [], []
    lines = []
    for kind, text in (("recipe", "fed from the report's MIB snapshot and equal to a recorded recipe write"),
                       ("masked", "masked in the report and fed as zeros / 'X' (W1126)")):
        per = {}
        for x in mk:
            if x.get("kind", "recipe") == kind:
                per.setdefault((x["class"], x["inst"]), set()).add(x["attr"])
        if per:
            lines.append("UNCALIBRATED %s: %s - the OLT's own value is not recoverable" % (
                ", ".join("%d:0x%04x a%s" % (c, i, "/a".join(str(n) for n in sorted(at))) for (c, i), at in sorted(per.items())),
                text))
    if u.get("in_map"):
        lines.append("UNCALIBRATED in the Service Map: %s" % ", ".join(u["in_map"]))
    return lines, [CR.map_path_prefix(p) for p in u.get("in_map") or []]


def tag_uncal(lines, prefixes):
    """a difference line whose path is (under) a Service Map member naming an UNCALIBRATED value gets ` [UNCALIBRATED]`"""
    return [x + " [UNCALIBRATED]" if any(x.lstrip().startswith(p + ".") or x.lstrip().startswith(p + ":") or
                                        x.lstrip().startswith(p + "[") for p in prefixes) else x for x in lines]


def serial_control(res):
    """W1095: the positive control that a session's serial reached omcid — None, or why not (BROKEN). The runner gives every
    session its report's maker code (corpus_run.serial_of); omcid's identity document must then name that code (the run record's
    persona.maker_code: corpus_run.persona_record, through status_check's one reader — persona.json's persona, an older image's
    inside omcid.json —, reads version 2's serial_maker_code — family.… / stack.… before W1334 step 5 —, version 1's
    serial.maker_code). A run without the runner's `serial` record predates W1095; a run whose omcid wrote no persona cannot be
    checked."""
    s = (res.get("run") or {}).get("serial")
    if s is None:
        return "the run carries no serial record (a runner older than W1095)"
    if not s.get("code"):
        return None
    p = res.get("persona")
    if not isinstance(p, dict):
        return "omcid wrote no persona: the maker code %s cannot be shown to have reached omcid" % s["code"]
    if p.get("maker_code") != s["code"]:
        return "omcid read maker code %s, the runner fed %s" % (p.get("maker_code"), s["code"])
    return None


ANSWERS_ABOUT = ("omcid's answer to every fed frame: [frame, request header (type dev class inst), result byte, sha1[:12] of "
                 "the answer without its TCI (its volatile attributes zeroed), and - W1334 T12 - its fields: [[class, instance, "
                 "{field: sha1[:12] of its bytes}]] (corpus_gate.answer_fields; absent on a row no run reproducing it gave)]; "
                 "upload = the MIB upload's class:instance")


def run_rows(run, s):
    """{(k, request header): (row, the sha1 of the MIB upload answer the row's upload follows)} of session s in a run directory
    (corpus_run's --out: work/<session>/worker.json; an upload record's fields depend on the count that answer announced); {}
    when the run has no such session"""
    p = os.path.join(run, "work", CR.safe(s), "worker.json")
    if not os.path.isfile(p):
        return {}
    try:
        rows, _up = answer_rows(jload(p).get("replies"))
    except (OSError, ValueError, KeyError):
        return {}
    out, up = {}, None
    for r in rows:
        if int(r[1][:2], 16) & 0x1f == 13:
            up = r[3]
        out[(r[0], r[1])] = (r, up)
    return out


def harvest(ga, runs, s, want=None):
    """W1334 T12: the golden's fields from the runs that REPRODUCE it — a run's answer whose (frame, request, result, sha1) are
    the golden row's (and, for an upload record, whose upload follows a MIB upload answer equal to the golden's) has the
    golden's very bytes, so its fields are the golden's. -> ({golden row index: fields (fingerprints)}, {fingerprint: bytes} of
    every field the runs carry — a fingerprint names its bytes whichever answer carried them —, the runs that gave a row);
    `want` (pin-fields): the row indices sought — the runs are read until each has its fields"""
    got, ref, used = {}, {}, set()
    gup, gup_of = None, []
    for g in ga:
        if int(g[1][:2], 16) & 0x1f == 13:
            gup = g[3]
        gup_of.append(gup)
    for run in runs:
        rr = run_rows(run, s)
        for r, _u in rr.values():
            for _c, _i, f in r[4]:
                for v in f.values():
                    ref.setdefault(fp(v), v)
        for i, g in enumerate(ga):
            if i in got:
                continue
            hit = rr.get((g[0], g[1]))
            if hit and hit[0][2:4] == list(g[2:4]) and (int(g[1][:2], 16) & 0x1f != 14 or hit[1] == gup_of[i]):
                got[i] = fields_fp(hit[0][4])
                used.add(run)
        if want is not None and want <= set(got):
            break
    return got, ref, sorted(used)


def search_fields(ga, rows, runs, s):
    """W1334 T12, pin-fields --search: a golden row no run reproduces — its bytes recovered as A RUN'S answer to the same
    request with at most two ADJACENT content bytes changed, every candidate hashed as the pin is (normalise_answer, sha1[:12]):
    one that equals the pinned sha1 IS the golden's answer (a 48-bit fingerprint over at most 31 x 65536 candidates: a false
    match ~1e-8). The narrow case it exists for: a result unchanged and a mask moved (a Set's failed-attribute mask). -> {row
    index: fields}"""
    out = {}
    bases = {}
    for run in runs:
        for key, (r, _u) in run_rows(run, s).items():
            bases.setdefault(key, [])
            p = os.path.join(run, "work", CR.safe(s), "worker.json")
            bases[key].append(p)
    reps = {}
    for i in rows:
        g = ga[i]
        if int(g[1][:2], 16) & 0x1f == 14:
            continue                          # an upload record's fields need its upload's count: never guessed
        cands = []
        for p in bases.get((g[0], g[1]), []):
            if (p, g[0]) not in reps:
                for r in jload(p).get("replies") or []:
                    if not r.get("synthetic") and r.get("reply"):
                        reps[(p, r["k"])] = r["reply"]
            rep = reps.get((p, g[0]))
            if rep and rep not in cands:
                cands.append(rep)
        for rep in cands[:3]:                 # (three distinct answers of the runs at most: each costs ~2M hashes)
            up = rep.isupper()
            b = bytearray.fromhex(normalise_answer(rep)[0])
            c0 = 8 if len(b) > 1 and b[1] == 0x0b else 6
            hit = None
            for o in range(c0, min(len(b), c0 + 32) - 1):
                keep = bytes(b[o:o + 2])
                for v in range(65536):
                    b[o:o + 2] = v.to_bytes(2, "big")
                    if hashlib.sha1((b.hex().upper() if up else b.hex()).encode()).hexdigest()[:12] == g[3]:
                        hit = bytes(b)
                        break
                b[o:o + 2] = keep
                if hit:
                    break
            if hit and (int(g[1][:2], 16) & 0x1f in NO_RESULT or "%02x" % hit[c0] == g[2]):
                out[i] = fields_fp(answer_fields(hit.hex()))
                break
    return out


def cmd_pin_fields(a, corpus):
    """add the fields (fingerprints) to every answer-golden row a given run reproduces; the row's own four values never move"""
    if not a.runs:
        print("corpus_gate pin-fields: REFUSED: --runs RUNDIR… (corpus_run --out directories) is required", file=sys.stderr)
        return 3
    hh = [s for s in a.sessions if corpus.is_household(s)]
    if hh:
        print("corpus_gate pin-fields: REFUSED: %s: a household golden lives outside the repository (--household-goldens) and "
              "no declaration may name it — its differences are UNEXPECTED either way; pin-fields writes the repository's answer "
              "goldens only" % ", ".join(hh), file=sys.stderr)
        return 3
    names = [s for s in (a.sessions or sorted(corpus.golden)) if not corpus.is_household(s)]
    tot = [0, 0, 0]
    for s in names:
        p = corpus.answers_path(s)
        if not os.path.isfile(p):
            print("corpus_gate pin-fields: %s: no answer golden" % s)
            continue
        doc = jload(p)
        ga = doc["answers"]
        todo = [i for i, g in enumerate(ga) if len(g) < 5]
        got, _ref, used = harvest(ga, a.runs, s, set(todo))
        got = {i: f for i, f in got.items() if i in todo}
        found = search_fields(ga, [i for i in todo if i not in got], a.runs, s) if a.search else {}
        got.update(found)
        for i, f in got.items():
            ga[i] = ga[i][:4] + [f]
        left = len(todo) - len(got)
        tot = [tot[0] + len(ga), tot[1] + len(got), tot[2] + left]
        print("corpus_gate pin-fields: %-46s %5d rows: %5d had fields, %5d given now (%d found by --search), %5d left without "
              "(%d run(s) gave)" % (s, len(ga), len(ga) - len(todo), len(got), len(found), left, len(used)))
        if got:
            doc["about"] = ANSWERS_ABOUT
            doc["fields_from"] = sorted(set(doc.get("fields_from") or []) | set(used) |
                                        ({"search: a run's answer, two adjacent bytes changed, its sha1 the pin's"} if found
                                         else set()))
            with open(p, "w") as f:
                json.dump(doc, f, indent=0)
                f.write("\n")
    print("corpus_gate pin-fields: %d rows, %d given fields now, %d left without" % tuple(tot))
    return 0


def gate(corpus, out, by, sessions=None, show=6, quiet=False, refs=()):
    """classify every session (or the subset) of a run directory -> [{session, class, lines, household, points, entries}] —
    `points` every answer difference, `entries` the narrowest declaration of them (old values from the reference runs `refs`
    where a field's fingerprint is one of theirs)"""
    names = sessions or sorted(corpus.golden)
    res_rows = []
    for s in names:
        try:
            gold = golden_view(corpus, s)
        except (OSError, ValueError, KeyError) as e:
            gold = e
        res = None
        try:
            fed = []
            res, *bview = build_view(out, s, fed)
            build = tuple(bview) + (fed,)
        except (OSError, ValueError, KeyError) as e:
            build = e
        c, lines = classify(s, build, gold, by.get(s, []), show)
        sc = serial_control(res) if res is not None and not isinstance(build, Exception) else None
        if sc:
            c, lines = "BROKEN", ["serial: %s" % sc] + lines
        elif res is not None and ((res.get("run") or {}).get("serial") or {}).get("code"):
            sr, pe = res["run"]["serial"], res.get("persona") or {}
            lines = ["persona: serial %s -> device %s, stack %s" % (sr["code"], pe.get("name") or "-",
                                                                   pe.get("stack") or "-")] + lines
        if c == "WALK":
            c2, l2 = walk_rows(res, by[s])
            c, lines = c2, l2 + lines
        ul, pre = uncal_lines(res)
        sl, apart = settings_lines(res)
        ul = sl + ul
        ok = not isinstance(build, Exception) and not isinstance(gold, Exception)
        extra = sorted(build[2] - gold[2]) if ok else []
        pts = answer_points(build[1], gold[1], build[3]) if ok and [x[:2] for x in build[1]] == [x[:2] for x in gold[1]] \
            else []
        ref = harvest(gold[1], refs, s)[1] if pts and refs else {}
        differs = (view_axes_differ(build[0], gold[0]) + (["upload_missing"] if gold[2] - build[2] else []) +
                   (["upload_extra"] if extra else []) + (["answers"] if pts else [])) if ok else []
        res_rows.append({"session": s, "class": c, "lines": ul + tag_uncal(lines, pre), "household": corpus.is_household(s),
                         "apart": apart,
                         "declared": [r["rule"] for r in by.get(s, [])], "upload_extra": extra,
                         "uncalibrated": ((res or {}).get("uncalibrated") or {}).get("marks") or [], "differs": differs,
                         "points": [dict(p._asdict(), new=show_val(p.new) if isinstance(p.new, bytes) else p.new,
                                         text=point_text(p))
                                    for p in pts],
                         "entries": suggest(pts, ref)})
    return res_rows


def settings_lines(res):
    """W1334 T37: (lines, apart) of a run's settings record (corpus_run settings_in_force: option NAMES only). A session whose
    settings changed before its exchange and whose report records only THAT they changed is listed apart: the replay ran BUILD's
    settings, which the line did not run, so its class is shown and never counted"""
    st = (res or {}).get("settings") or {}
    out, apart = [], st.get("state") == CR.SETTINGS_APART
    if apart:
        out.append("%s: %s (%s) — replayed on the report's start settings; listed apart, not counted" % (
            CR.SETTINGS_APART, ", ".join(st.get("not_recorded") or []), ", ".join(st.get("kinds") or [])))
    elif st.get("state") == "changed":
        out.append("settings in force at the exchange's start (%.0f s), from the report: %s (BUILD.txt at %.0f s)" % (
            st["exchange_s"], ", ".join(st.get("applied") or []), st["build_s"]))
    if st.get("during"):
        out.append("settings changed during the exchange (not replayed: one configuration per replay): %s" %
                   ", ".join(st["during"]))
    return out, apart


def report(corpus, rows, partial, show_lines=True):
    cnt = {c: 0 for c in CLASSES}
    apart = [r for r in rows if r.get("apart")]
    for r in rows:
        if not r.get("apart"):
            cnt[r["class"]] += 1
        tag = (" [household]" if r["household"] else "") + (" [%s: not counted]" % CR.SETTINGS_APART if r.get("apart") else "")
        print("%-46s %-20s%s%s" % (r["session"], r["class"], tag, (" (declared: %s)" % ", ".join(r["declared"]))
                                   if r["declared"] else ""))
        if show_lines:
            for x in r["lines"][:24]:
                print("      %s" % x)
    # (W1334 T12: a declaration wider than its session's difference — or naming a session that does not differ — makes that
    # session UNEXPECTED, its lines say what the row should say: there is no UNUSED row that passes any more)
    wide = sorted({r["session"] for r in rows if any(x.startswith(("WIDER", "STALE")) for x in r["lines"])})
    if wide:
        print("declarations wider than the difference (or stale): %d session(s): %s" % (len(wide), ", ".join(wide)))
    uc = [r["session"] for r in rows if r.get("uncalibrated")]
    if uc:
        print("uncalibrated: %d session(s) rest on a snapshot value a recorded recipe write may have stored (the lines "
              "UNCALIBRATED above): %s" % (len(uc), ", ".join(uc)))
    if corpus.household_present:
        hh = [r for r in rows if r["household"]]
        print("household goldens: %d checked from %s (%d SAME)" % (len(hh), corpus.household_dir,
                                                                  sum(1 for r in hh if r["class"] == "SAME")))
    else:
        print("household goldens: ABSENT (%s) - the household line was NOT checked" % corpus.household_dir)
    if apart:
        print("%s: %d session(s) listed apart, not counted (their own class): %s" % (
            CR.SETTINGS_APART, len(apart), ", ".join("%s %s" % (r["session"], r["class"]) for r in apart)))
    print("corpus_gate: %s%s%s" % (" · ".join("%s %d" % (c, cnt[c]) for c in CLASSES),
                                   " · %s %d" % (CR.SETTINGS_APART, len(apart)) if apart else "",
                                   " · PARTIAL (a session subset)" if partial else ""))
    # (an apart session's BROKEN or UNEXPECTED still fails the gate: its replay is a regression check of the same input)
    every = [r["class"] for r in rows]
    return 2 if "BROKEN" in every else (1 if "UNEXPECTED" in every else 0)


# ------------------------------------------------------------------------------------------------------------ commands
def cmd_run(a, corpus):
    os.makedirs(a.out, exist_ok=True)
    trees = a.trees
    if not trees:
        trees = os.path.join(a.out, "trees")
        if os.path.isdir(os.path.join(trees, "head")):
            shutil.rmtree(os.path.join(trees, "head"))     # corpus_run prepare keeps an existing tree: never a stale build
        r = CR.spawn_tied([sys.executable, "-I", RUNNER, "prepare", "--trees", trees, "--labels", "head", "--repo", a.repo] +
                          (["--worktree"] if a.worktree else []))
        r.wait()
        if r.returncode != 0:
            print("corpus_gate: BROKEN PROBE: corpus_run prepare rc %d" % r.returncode)
            return 2
    names = a.sessions or sorted(corpus.golden)
    gone = {s for s in names if s in corpus.house and
            not os.path.isdir(os.path.dirname(jload(corpus.golden[s])["inputs"]["recording"]))}
    for s in sorted(gone):                    # not run: classify reports it BROKEN (no end state); the others still run
        print("corpus_gate: %s: its capture directory is gone - BROKEN" % s)
    names = [s for s in names if s not in gone]
    hh = sum((["--household", d] for d in corpus.household_dirs() if os.path.isdir(d)), []) \
        if any(s in corpus.house for s in names) else []
    run_out = os.path.join(a.out, "run")
    if os.path.isdir(run_out):
        shutil.rmtree(run_out)
    t0 = time.time()
    # tied to this process (W991 §0): killing corpus_gate.py ends the runner, its workers and their daemons
    pr = CR.spawn_tied([sys.executable, "-I", RUNNER, "run", "--trees", trees, "--image", "head", "--out", run_out, "--repo",
                        a.repo, "--jobs", str(a.jobs), "--recipe", a.recipe] + hh + names)
    pr.wait()
    print("corpus_gate: corpus_run run rc %d, %.0f s" % (pr.returncode, time.time() - t0))
    a.out = run_out
    return cmd_classify(a, corpus)


def cmd_classify(a, corpus):
    _decl, by = load_changes(a.changes, corpus, a.repo)
    rows = gate(corpus, a.out, by, a.sessions or None, a.show, refs=a.reference)
    if a.json:
        json.dump(rows, open(a.json, "w"), indent=1)
    return report(corpus, rows, bool(a.sessions))


def run_commit(a, sessions=()):
    """the commit a run directory's omcid was built from: its prepared tree's COMMIT (corpus_run prepare, W995: `run --out D`
    keeps the tree at D/trees/head beside the run D/run; W1306: a run of the sessions' OWN image — every pinned session's run
    record names one image, e.g. r682 — reads that tree's COMMIT, under --trees or beside the run), else the repository's HEAD
    now, said as such"""
    imgs = set()
    for s in sessions:
        try:
            imgs.add(jload(os.path.join(a.out, s + ".json")).get("image") or "head")
        except (OSError, ValueError):
            pass
    img = imgs.pop() if len(imgs) == 1 else "head"
    for base in ([a.trees] if a.trees else []) + [os.path.join(os.path.dirname(os.path.abspath(a.out)), "trees")]:
        p = os.path.join(base, img, "COMMIT")
        if os.path.isfile(p):
            return open(p).read().strip() + ("" if img == "head" else " (image %s)" % img)
    head = subprocess.run(["git", "-C", a.repo, "rev-parse", "--short", "HEAD"], capture_output=True, text=True).stdout.strip()
    return "%s (HEAD when pinned: the run's tree records no commit)" % head


def worktree_refusal(commit, what):
    """W1334 T12: a golden is pinned from a COMMIT, never from a working tree (corpus_run prepare --worktree marks it)"""
    if "+worktree" in commit:
        print("corpus_gate %s: REFUSED: the run's tree is a working tree (%s), not a commit: pin from a run of a commit" % (
            what, commit))
        return True
    return False


def cmd_pin(a, corpus):
    commit = run_commit(a, a.sessions or sorted(corpus.golden))
    if worktree_refusal(commit, "pin-answers"):
        return 1
    names = a.sessions or sorted(corpus.golden)
    todo = []
    for s in names:
        try:
            res, bv, rows, up = build_view(a.out, s)
        except (OSError, ValueError, KeyError) as e:
            print("corpus_gate pin-answers: REFUSED: %s: %s" % (s, e))
            return 2
        g = axes_of(jload(corpus.golden[s]))
        if any(bv[k] != g[k] for k in CANON_AXES):
            print("corpus_gate pin-answers: REFUSED: %s: the run's canon differs from the golden (pin only a run that "
                  "reproduces the canon goldens)" % s)
            return 1
        todo.append((s, rows, up))
    for s, rows, up in todo:
        p = corpus.answers_path(s)
        os.makedirs(os.path.dirname(p), exist_ok=True)
        with open(p, "w") as f:
            json.dump({"session": s, "pinned_from": {"commit": commit, "run": os.path.abspath(a.out)},
                       "about": ANSWERS_ABOUT,
                       "answers": [r[:4] + [fields_fp(r[4])] for r in rows], "upload": sorted(up, key=lambda x: tuple(int(y) for y in x.split(":")))}, f, indent=0)
            f.write("\n")
    print("corpus_gate pin-answers: %d answer golden(s) written (commit %s)" % (len(todo), commit))
    return 0


def cmd_pin_maps(a, corpus):
    """the Service Map goldens from a run: every session pinned must classify SAME or DIFFERS-AS-INTENDED on every OTHER axis
    (the map is pinned only from a run the gate accepts); `--why` is stored in each golden"""
    if not (a.why or "").strip():
        print("corpus_gate pin-service-maps: REFUSED: --why TEXT is required (the reason the maps are pinned, stored in each "
              "golden)", file=sys.stderr)
        return 3
    commit = run_commit(a, a.sessions or sorted(corpus.golden))
    if worktree_refusal(commit, "pin-service-maps"):
        return 1
    decl, by = load_changes(a.changes, corpus, a.repo)
    names = a.sessions or sorted(corpus.golden)
    todo = []
    for s in names:
        try:
            fed = []
            res, bv, rows, up = build_view(a.out, s, fed)
            gv, ga, gu = golden_view(corpus, s, need_map=False)
        except (OSError, ValueError, KeyError) as e:
            print("corpus_gate pin-service-maps: REFUSED: %s: %s" % (s, e))
            return 2
        if not isinstance(res.get("service_map"), dict) or "unparseable" in res["service_map"]:
            print("corpus_gate pin-service-maps: REFUSED: %s: the run holds no Service Map (%r)" % (s, res.get("service_map")))
            return 2
        bv = dict(bv, service_map=None)
        gv = dict(gv, service_map=None)
        c, lines = classify(s, (bv, rows, set(up), fed), (gv, ga, gu),
                            [dict(r, axes=[x for x in r["axes"] if x != "service_map"]) for r in by.get(s, [])
                             if r["axes"] != ["service_map"]])
        if c == "WALK":
            c, lines = walk_rows(dict(res, service_map=None), [r for r in by[s] if r.get("label")])
        if c not in ("SAME", "DIFFERS-AS-INTENDED"):
            print("corpus_gate pin-service-maps: REFUSED: %s classifies %s on the other axes:\n  %s" % (s, c, "\n  ".join(lines[:8])))
            return 1
        todo.append((s, res["service_map"], res.get("uncalibrated")))
    for s, m, uc in todo:
        p = corpus.map_path(s)
        os.makedirs(os.path.dirname(p), exist_ok=True)
        with open(p, "w") as f:
            json.dump({"session": s, "pinned_from": {"commit": commit, "run": os.path.abspath(a.out), "why": a.why},
                       "about": "omcid's Service Map (var/run/omci-ng/service_map.json) at the session's end, without "
                                "compiled_ms / mib_gen: the corpus gate's axis service_map",
                       "service_map": m,
                       # W1000: not compared - which values of the map's session rest on a recipe-written snapshot value
                       "uncalibrated": (uc or {}).get("marks") or [], "uncalibrated_in_map": (uc or {}).get("in_map") or []},
                      f, indent=1, sort_keys=True)
            f.write("\n")
    print("corpus_gate pin-service-maps: %d Service Map golden(s) written (commit %s)" % (len(todo), commit))
    return 0


def run_dir_problem(out):
    """classify / pin-* read a RUN directory (the session *.json corpus_run wrote); `run`'s --out is its parent (run/ + trees/).
    -> a usage message naming the directory wanted, or None (W991 §0: given the parent, classify called all 39 BROKEN)"""
    def has_runs(d):
        for f in glob.glob(os.path.join(d, "*.json")):
            try:
                if "verdict" in jload(f):
                    return True
            except (OSError, ValueError):
                pass
        return False
    if not os.path.isdir(out):
        return "--out %s: no such directory" % out
    if not has_runs(out) and os.path.isdir(os.path.join(out, "run")) and has_runs(os.path.join(out, "run")):
        return ("--out %s is the run's parent (corpus_gate.py run --out); this command reads the run directory itself: --out %s"
                % (out, os.path.join(out, "run")))
    return None


# ------------------------------------------------------------------------------------------------------------ selftest
SELF_SESSION = "2026-10-28_r660_meo_jpatriarca"        # calibrates EQUAL to its unit's read-back (W961 §3)
SELF_LABEL = "port_scoping/frame_walk/labels/2026-10-28_r660_meo_jpatriarca__4320.json"   # its read-back tick's label (W963)


def selftest(a, corpus):
    """mutants on views built from the goldens themselves (no run): every one must land in its class; then the CLI's exit
    codes on a synthetic run directory"""
    fails = []

    def expect(name, got, want):
        ok = got == want
        print("selftest %-62s %-20s %s" % (name, got, "ok" if ok else "FAIL (want %s)" % (want,)))
        if not ok:
            fails.append(name)

    if SELF_SESSION not in corpus.golden:
        print("corpus_gate selftest: BROKEN PROBE: no golden for %s" % SELF_SESSION)
        return 2
    g = jload(corpus.golden[SELF_SESSION])
    mp = corpus.map_path(SELF_SESSION)
    if not os.path.isfile(mp):
        print("corpus_gate selftest: BROKEN PROBE: no service-map golden %s" % mp)
        return 2
    g["service_map"] = jload(mp)["service_map"]        # the build view of a run carries it as corpus_run writes it
    # 1. the decoder against the unit's own proc tables (the read-back the golden calibrates EQUAL to)
    rb = g["plan"]["readback"]["file"]                                # absolute in the golden: re-rooted at --repo
    tick = fw_input.load(os.path.join(a.repo, rb[rb.index("port_scoping/tester_logs/"):]))
    dec_b, dec_bits = decode_bridges(g["tables"]), decode_bp_bits(g["tables"])
    expect("decode: bridge table == the unit's gpe_bridge", dec_b == tick["bridges"], True)
    expect("decode: bridge-port bits == the unit's gpe_bridgeport", all(
        tick["bp_bits"].get(k) == {f: v[f] for f in fw_input.BP_BITS} for k, v in dec_bits.items()) and bool(dec_bits), True)
    lab = jload(os.path.join(a.repo, SELF_LABEL))
    fw = frame_walk.run(fw_input.normalise(walk_state(g)), sensitivity=False)
    expect("walk: the golden end state meets its read-back's label", frame_walk.check_expect(fw, lab) == [] and not fw["broken"],
           True)

    def view(res, ans=None, up=None, golden=False):
        rows = copy.deepcopy(ans if ans is not None else ANS)
        if golden:                                   # a golden row names its fields by fingerprint (fields_fp), a build's by bytes
            rows = [r[:4] + [fields_fp(r[4])] for r in rows]
        return axes_of(res), rows, set(up if up is not None else UP)
    # synthetic answers (the real ones need a run): a MIB reset, an upload record (ONU-G a4), 1 Set on class 171, 1 Get on 350
    ANS = [[0, "4f0a00020000", "00", "a" * 12, [[2, 0, {"content": bytes(31)}]]],
           [1, "4e0a00020000", "00", "b" * 12, [[256, 0, {"4": b"\x00"}]]],
           [2, "480a00ab0101", "00", "c" * 12, [[171, 257, {"content": bytes(31)}]]],
           [3, "490a015e0000", "00", "d" * 12, [[350, 0, {"1": b"\x00\x01", "masks": bytes(4), "rest": b""}]]]]
    UP = {"256:0", "171:257"}
    gold = view(g, golden=True)
    row = {"rule": "T1", "sessions": [SELF_SESSION], "axes": ["api"], "label": lab, "why": "selftest"}

    def run1(build, rows, res=None):
        c, _l = classify(SELF_SESSION, build, gold, rows)
        if c == "WALK":
            c, _l = walk_rows(res if res is not None else g, rows)
        return c
    expect("unmutated -> SAME", run1(view(g), []), "SAME")
    # 2. an undeclared difference (one ext-VLAN treatment VID changed)
    m = copy.deepcopy(g)
    rr = next(e for e in m["vlan_hw"]["ext_vlans"] if e.get("rules"))["rules"][0]
    w = rr["raw"].split()
    w[3] = "%08x" % (int(w[3], 16) ^ 0x10)                          # one bit of the treatment word
    rr["raw"] = " ".join(w)
    expect("changed ext-VLAN rule word, undeclared -> UNEXPECTED", run1(view(m), []), "UNEXPECTED")
    # 3. re-indexed tables: ext-VLAN sets and tagging filters renumbered consistently -> canon unchanged
    m = copy.deepcopy(g)
    vh = m["vlan_hw"]
    perm = {e["idx"]: e["idx"] + 40 for e in vh.get("ext_vlans") or []}
    for e in vh.get("ext_vlans") or []:
        e["idx"] = perm[e["idx"]]

    def re_ev(x):
        if isinstance(x, dict) and isinstance(x.get("index"), int) and x["index"] in perm:
            x["index"] = perm[x["index"]]
    for gp in vh.get("gem_ports") or []:
        for d in ("us", "ds"):
            if gp.get(d):
                re_ev(gp[d].get("ext_vlan"))
    for lp in vh.get("lan_ports") or []:
        for k in ("ingress", "egress", "egress2", "mc_ingress", "mc_egress"):
            re_ev(lp.get(k))
    tperm = {f["idx"]: 127 - f["idx"] for f in vh.get("tagging_filters") or []}
    for f in vh.get("tagging_filters") or []:
        f["idx"] = tperm[f["idx"]]
    for bp in vh.get("bridge_ports") or []:
        for k in ("ingress_filter", "egress_filter"):
            if bp.get(k) is not None:
                bp[k] = tperm.get(bp[k], bp[k])
    expect("re-indexed ext-VLAN sets + tagging filters -> SAME", run1(view(m), []) if perm and tperm else "no index", "SAME")
    # 4. a declared change whose label holds -> DIFFERS-AS-INTENDED
    m = copy.deepcopy(g)
    k0 = sorted(m["api"])[0]
    m["api"][k0] = "ffffffff"
    expect("declared api change, label delivered -> DIFFERS-AS-INTENDED", run1(view(m), [row], m), "DIFFERS-AS-INTENDED")
    # 5. the same change, the label not delivered
    bad = dict(row, label={"no_findings": ["DUP_UPSTREAM"]})
    expect("declared change, label NOT delivered -> UNEXPECTED", run1(view(m), [bad], m), "UNEXPECTED")
    bad = dict(row, label={"up": [{"lan": 0, "frame": "vid 12", "reaches": [4000]}]})
    expect("declared change, a service not reached -> UNEXPECTED", run1(view(m), [bad], m), "UNEXPECTED")
    # 6. a declared session differing on an axis its row does not name
    m2 = copy.deepcopy(m)
    m2["tconts"]["0"]["alloc"] = "999"
    expect("declared api, differs on tconts too -> UNEXPECTED", run1(view(m2), [row], m2), "UNEXPECTED")
    # 7. answers: undeclared / a deleted class answered 4 when declared / a result the row does not allow / a frame list change
    a2 = copy.deepcopy(ANS)
    a2[3][2:4] = ["04", "e" * 12]
    expect("answer changed, undeclared -> UNEXPECTED", run1(view(g, a2), []), "UNEXPECTED")
    rowa = dict(row, axes=["answers"], answers=[{"type": "get", "class": 350, "inst": 0, "result": ["00", "04"]}])
    expect("Get 350 answered 04, declared -> DIFFERS-AS-INTENDED", run1(view(g, a2), [rowa]), "DIFFERS-AS-INTENDED")
    a3 = copy.deepcopy(ANS)
    a3[3][2:4] = ["06", "e" * 12]
    expect("Get 350 answered 06 (not declared) -> UNEXPECTED", run1(view(g, a3), [rowa]), "UNEXPECTED")
    a4 = copy.deepcopy(ANS)
    a4[2][2:4] = ["04", "e" * 12]
    expect("Set 171 answer changed under a Get-350 row -> UNEXPECTED", run1(view(g, a4), [rowa]), "UNEXPECTED")
    expect("a frame missing from the answers -> UNEXPECTED", run1(view(g, ANS[:3]), [rowa]), "UNEXPECTED")
    # 8. the upload: a new instance is UNEXPECTED unless a row names that EXACT pair (W1334 §5.3, W1342); an instance missing
    #    (declarable)
    every = dict(row, axes=[x for x in AXES if x != "upload_extra"],
                 answers=[{"type": "get", "class": 350, "inst": 0, "result": ["00", "04"]}])
    expect("a new instance in the upload, every other axis declared -> UNEXPECTED", run1(view(g, None, UP | {"171:61698"}),
                                                                                        [every]), "UNEXPECTED")
    rowx = {"rule": "TX", "sessions": [SELF_SESSION], "axes": ["upload_extra"], "upload_extra": "171:61698", "label": None,
            "why": "selftest: the stock ONT's own instance"}
    expect("a new instance, its exact pair declared -> DIFFERS-AS-INTENDED", run1(view(g, None, UP | {"171:61698"}), [rowx]),
           "DIFFERS-AS-INTENDED")
    expect("two new instances, one pair declared -> UNEXPECTED (the other)", run1(view(g, None, UP | {"171:61698", "171:61699"}),
                                                                               [rowx]), "UNEXPECTED")
    expect("an uploaded instance missing, undeclared -> UNEXPECTED", run1(view(g, None, {"256:0"}), []), "UNEXPECTED")
    rowu = dict(row, axes=["upload_missing"])
    expect("an uploaded instance missing, declared -> DIFFERS-AS-INTENDED", run1(view(g, None, {"256:0"}), [rowu]),
           "DIFFERS-AS-INTENDED")
    # 8b. volatile attributes (W978): an answer differing ONLY in SysUpTime / a PM interval end time is the same answer; a
    #     difference in any other attribute of the same answer still is not; the extended upload's later records are read
    def frame(typ, dev, cls, inst, content, size=32):
        body = bytes(content) + bytes(max(0, size - len(content)))
        hdr = bytes([typ, dev]) + cls.to_bytes(2, "big") + inst.to_bytes(2, "big")
        if dev == 0x0b:
            hdr += len(content).to_bytes(2, "big")
            body = bytes(content)
        return (hdr + body).hex()

    def up_next(a9, up_t, a11):                 # MIB upload next: ONU2-G a9 (2) a10 SysUpTime (4) a11 (2)
        return frame(0x2e, 0x0a, 2, 0, (257).to_bytes(2, "big") + b"\x00\x00" + (0x00e0).to_bytes(2, "big") +
                     a9.to_bytes(2, "big") + up_t.to_bytes(4, "big") + a11.to_bytes(2, "big"))

    def get257(up_t):                           # Get ONU2-G a10
        return frame(0x29, 0x0a, 257, 0, b"\x00" + (0x0040).to_bytes(2, "big") + up_t.to_bytes(4, "big"))

    def get_pm(iet, cnt):                       # Get Ethernet PMHD (24) a1 interval end time (1) + a3 a counter (4)
        return frame(0x29, 0x0a, 24, 1, b"\x00" + (0xa000).to_bytes(2, "big") + bytes([iet]) + cnt.to_bytes(4, "big"))

    def up_ext(up_t):                           # extended upload next: ONU-G (256) a1 + ONU2-G (257) a10, two records
        return frame(0x2e, 0x0b, 2, 0, (256).to_bytes(2, "big") + b"\x00\x00\x80\x00" + b"HWTC" +
                     (257).to_bytes(2, "big") + b"\x00\x00\x00\x40" + up_t.to_bytes(4, "big"))

    def rows_of(reps):
        return answer_rows([{"k": i, "req": ("4e0a00020000" if r[:2] == "2e" else "490a%s" % r[4:12]), "result": "00",
                             "reply": r} for i, r in enumerate(reps)])
    def gr(rows):                               # the golden's form of a run's rows: fields by fingerprint
        return [r[:4] + [fields_fp(r[4])] for r in rows]
    base = [up_next(8, 1000, 3), get257(1000), get_pm(0, 7)]
    va, upa = rows_of(base)
    expect("volatile: the inputs differ raw (SysUpTime / interval end time changed)",
           hashlib.sha1(up_next(8, 2000, 3).encode()).hexdigest() != hashlib.sha1(base[0].encode()).hexdigest(), True)
    vb, upb = rows_of([up_next(8, 2000, 3), get257(77777), get_pm(5, 7)])
    expect("volatile: SysUpTime (upload + Get) and a PM interval end time moved -> SAME",
           (va == vb, classify(SELF_SESSION, (gold[0], vb, set(upb)), (gold[0], gr(va), set(upa)), [])[0]), (True, "SAME"))
    vc, upc = rows_of([up_next(9, 1000, 3), get257(1000), get_pm(0, 7)])
    expect("volatile: ONU2-G a9 changed in the same upload frame -> UNEXPECTED", (va != vc, classify(
        SELF_SESSION, (gold[0], vc, set(upc)), (gold[0], gr(va), set(upa)), [])[0]), (True, "UNEXPECTED"))
    vd, upd = rows_of([up_next(8, 1000, 4), get257(1000), get_pm(0, 7)])
    expect("volatile: ONU2-G a11 (after SysUpTime) changed -> UNEXPECTED", classify(
        SELF_SESSION, (gold[0], vd, set(upd)), (gold[0], gr(va), set(upa)), [])[0], "UNEXPECTED")
    ve, upe = rows_of([up_next(8, 1000, 3), get257(1000), get_pm(0, 8)])
    expect("volatile: a PM counter changed -> UNEXPECTED", classify(
        SELF_SESSION, (gold[0], ve, set(upe)), (gold[0], gr(va), set(upa)), [])[0], "UNEXPECTED")
    # W1324: an upload-next request past the count the build announced (the recording's module announced more) names nothing
    upr = [{"k": 0, "req": "4d0a00020000", "result": "", "reply": frame(0x2d, 0x0a, 2, 0, (1).to_bytes(2, "big"))},
           {"k": 1, "req": "4e0a00020000", "result": "", "reply": up_next(8, 1000, 3)},
           {"k": 2, "req": "4e0a00020000", "result": "", "reply": frame(0x2e, 0x0a, 2, 0, b"")}]
    expect("upload: a request past the announced count adds no instance (no 0:0)", answer_rows(upr)[1], ["257:0"])
    upr[0]["reply"] = frame(0x2d, 0x0a, 2, 0, (2).to_bytes(2, "big"))
    expect("upload: …while one inside the count still does (the zero record is seen)", answer_rows(upr)[1], ["0:0", "257:0"])
    # W1334 §5.2.1 F1: an upload-next the runner fed (synthetic) names its instance and is no row
    syn = [dict(upr[0], reply=frame(0x2d, 0x0a, 2, 0, (2).to_bytes(2, "big"))), upr[1],
           {"k": 1, "req": "4e0a00020000", "result": "", "synthetic": True,
            "reply": frame(0x2e, 0x0a, 2, 0, (256).to_bytes(2, "big") + b"\x00\x00\x80\x00" + b"HWTC")}]
    expect("upload: a fed (synthetic) upload-next names its instance, and is no answer row",
           (answer_rows(syn)[1], len(answer_rows(syn)[0])), (["256:0", "257:0"], 2))
    x1, ux1 = rows_of([up_ext(1)])
    x2, ux2 = rows_of([up_ext(2)])
    expect("volatile: extended upload, both records seen, SysUpTime in the 2nd normalised", (ux1, x1 == x2), (["256:0", "257:0"], True))
    # 8b'. W1334 T12: THE ANSWERS POINT BY POINT. An upload carrying ONU-G (a1 vendor, a4 traffic management option) and
    #      ONU2-G a9; a Set of 171. The positive control is the r660 anime4000 case: a4 0 -> 2 in the ONU-G upload record,
    #      which the old class-and-result rows let through under any row naming class 2 (the request's class).
    def onug(a1, a4):                           # ONU-G (256) a1 vendor id (4) + a4 traffic management option (1)
        return frame(0x2e, 0x0a, 2, 0, (256).to_bytes(2, "big") + b"\x00\x00" + (0x9000).to_bytes(2, "big") + a1 + bytes([a4]))

    def setr(res):
        return frame(0x28, 0x0a, 171, 257, bytes([res]))

    def sess_rows(a1=b"HWTC", a4=0, a9=8, res=0, order=None):
        recs = [onug(a1, a4), up_next(a9, 1000, 3)]
        reps = [{"k": 0, "req": "4d0a00020000", "result": "00", "reply": frame(0x2d, 0x0a, 2, 0, (2).to_bytes(2, "big"))}]
        reps += [{"k": 1 + i, "req": "4e0a00020000", "result": "00", "reply": r} for i, r in enumerate(order or recs)]
        reps += [{"k": 3, "req": "480a00ab0101", "result": "%02x" % res, "reply": setr(res)}]
        fed = []
        rows, up = answer_rows(reps, fed)
        return rows, set(up), fed
    gA, gup, _f = sess_rows()
    G7 = (gold[0], gr(gA), gup)

    def cls7(build, rows):
        return classify(SELF_SESSION, (gold[0],) + build, G7, rows)[0]

    def pts7(build):
        return [(p.kind, p.act, p.cls, p.inst, p.field) for p in answer_points(build[0], G7[1], build[2])]
    bA = sess_rows(a4=2)
    expect("points: ONU-G a4 0 -> 2 in the upload -> ONE point (upload record 256:0, field 4)", pts7(bA),
           [("upload_value", 14, 256, 0, "4")])
    expect("points: the same upload, nothing changed -> SAME", cls7(sess_rows(), []), "SAME")
    expect("points: ONU-G a4 changed, undeclared -> UNEXPECTED", cls7(bA, []), "UNEXPECTED")
    ent = {"type": "mib_upload_next", "class": 256, "inst": 0, "fields": {"4": {"old": "00", "new": "02"}}}
    rA = dict(row, axes=["answers"], answers=[ent])
    expect("points: declared exactly (256:0 field 4: 00 -> 02) -> WALK (the label is checked next)", cls7(bA, [rA]), "WALK")
    expect("points: the old value by its fingerprint -> WALK",
           cls7(bA, [dict(rA, answers=[dict(ent, fields={"4": {"old": {"sha1": fp(b"\x00")}, "new": "02"}})])]), "WALK")
    expect("points: a wrong old value (01) -> UNEXPECTED",
           cls7(bA, [dict(rA, answers=[dict(ent, fields={"4": {"old": "01", "new": "02"}})])]), "UNEXPECTED")
    expect("points: a4 declared, a1 changed too in the same record -> UNEXPECTED (nothing hides behind a declared ME)",
           cls7(sess_rows(a1=b"ALCL", a4=2), [rA]), "UNEXPECTED")
    expect("points: WIDER - the entry names field 1 too, which does not differ -> UNEXPECTED",
           cls7(bA, [dict(rA, answers=[dict(ent, fields=dict(ent["fields"], **{"1": {"old": "48575443", "new": "414c434c"}}))])]),
           "UNEXPECTED")
    wl = classify(SELF_SESSION, (gold[0],) + bA, G7, [dict(rA, answers=[ent, {"type": "set", "class": 171, "inst": 257,
                                                                               "result": ["00", "04"]}])])[1]
    expect("points: WIDER - an entry covering no difference -> UNEXPECTED, the line says what the row should say",
           any(x.startswith("WIDER") and "should say" in x and '"4": {"old": "00", "new": "02"}' in x for x in wl), True)
    expect("points: STALE - a row naming a session that does not differ -> UNEXPECTED", cls7(sess_rows(), [rA]), "UNEXPECTED")
    rS = dict(row, axes=["answers"], answers=[{"type": "set", "class": 171, "inst": 257, "result": ["00", "04"]}])
    expect("points: Set 171 result 00 -> 04, declared -> WALK", cls7(sess_rows(res=4), [rS]), "WALK")
    expect("points: Set 171 result 00 -> 06, declared 04 -> UNEXPECTED", cls7(sess_rows(res=6), [rS]), "UNEXPECTED")
    expect("points: the upload's records reordered (same set) -> one upload_shape point",
           pts7(sess_rows(order=[up_next(8, 1000, 3), onug(b"HWTC", 0)])), [("upload_shape", 14, None, None, None)])
    expect("points: an instance left out of the upload (later frames shift) -> no answer point (the axis upload_missing says it)",
           pts7(sess_rows(order=[up_next(8, 1000, 3), frame(0x2e, 0x0a, 2, 0, b"")])), [])
    nofields = (gold[0], [r[:4] for r in G7[1]], gup)
    expect("points: a golden row without fields, its answer differs -> UNEXPECTED (an `unknown` point: pin-fields)",
           (classify(SELF_SESSION, (gold[0],) + bA, nofields, [rA])[0],
            [p.kind for p in answer_points(bA[0], nofields[1], bA[2])]), ("UNEXPECTED", ["unknown"]))
    for nm, an in (("the retired classes / results form", {"classes": [2], "results": ["00"]}),
                   ("an entry with result AND fields", [dict(ent, result=["00", "01"])]),
                   ("an unknown message type", [dict(ent, type="upload")]),
                   ("an upload record given by the request's class (no instance)", [{"type": "mib_upload_next", "class": 2,
                                                                                     "fields": ent["fields"]}]),
                   ("a field whose old and new are the same", [dict(ent, fields={"4": {"old": "02", "new": "02"}})]),
                   ("a field name that is no field", [dict(ent, fields={"17": {"old": "00", "new": "02"}})]),
                   ("the same entry twice", [ent, ent])):
        try:
            validate_entries(an, "selftest")
            got = "accepted"
        except Refused:
            got = "refused"
        expect("declarations: refused - %s" % nm, got, "refused")
    expect("volatile: an answer with nothing volatile hashes as before (the pinned goldens stay valid)",
           rows_of([base[0][:12] + "00" * 32])[0][0][3] == hashlib.sha1((base[0][:12] + "00" * 32).encode()).hexdigest()[:12], True)
    # 8c. the Service Map axis (W995): order and volatile members are not differences; a moved map is, unless a row declares
    #     it with `map` assertions the build meets
    sm = g["service_map"]
    svcs = sm.get("services") or []
    expect("map: the golden's map has services to mutate", len(svcs) >= 2 and any(x.get("us") for x in svcs), True)

    def mview(mut):
        m = copy.deepcopy(g)
        mut(m["service_map"])
        return m
    m = mview(lambda d: d.__setitem__("services", list(reversed(d["services"]))))
    expect("map: services reordered -> SAME", run1(view(m), [], m), "SAME")
    m = mview(lambda d: d.update(compiled_ms=1, mib_gen=99, pid=4242, updated_s=777))
    expect("map: compiled_ms / mib_gen / the header (pid, updated_s) moved -> SAME", run1(view(m), [], m), "SAME")
    s0 = svcs[0]["id"]
    flip = {"yes": "no", "no": "yes"}.get(svcs[0].get("delivered"), "yes")
    m_flip = mview(lambda d: d["services"][0].__setitem__("delivered", flip))
    expect("map: a service's delivered flipped, undeclared -> UNEXPECTED", run1(view(m_flip), [], m_flip), "UNEXPECTED")
    ki = next(i for i, x in enumerate(svcs) if x.get("us"))
    m = mview(lambda d: d["services"][ki]["us"].pop())
    expect("map: an upstream VID dropped, undeclared -> UNEXPECTED", run1(view(m), [], m), "UNEXPECTED")
    m = mview(lambda d: d.__setitem__("services", d["services"][1:]))
    expect("map: a service gone, undeclared -> UNEXPECTED", run1(view(m), [], m), "UNEXPECTED")
    m = copy.deepcopy(g)
    m["service_map"] = None
    expect("map: the build wrote no map -> UNEXPECTED", run1(view(m), [], m), "UNEXPECTED")
    rowm = {"rule": "TM", "sessions": [SELF_SESSION], "axes": ["service_map"], "label": None, "why": "selftest",
            "map": [{"path": "services[id=%s].delivered" % s0, "is": flip}]}
    expect("map: flip declared, its assertion met -> DIFFERS-AS-INTENDED", run1(view(m_flip), [rowm], m_flip),
           "DIFFERS-AS-INTENDED")
    expect("map: flip declared, the build unchanged -> UNEXPECTED (the row is STALE)", run1(view(g), [rowm], g), "UNEXPECTED")
    rowm_bad = dict(rowm, map=[{"path": "services[id=%s].delivered" % s0, "is": "unknown-x"}])
    expect("map: flip declared with another value -> UNEXPECTED", run1(view(m_flip), [rowm_bad], m_flip), "UNEXPECTED")
    rowm_none = dict(rowm, map=[{"path": "services[id=no:such].delivered", "is": flip}])
    expect("map: an assertion selecting no service -> UNEXPECTED", run1(view(m_flip), [rowm_none], m_flip), "UNEXPECTED")
    m2 = copy.deepcopy(m_flip)
    m2["tconts"]["0"]["alloc"] = "999"
    expect("map: map declared, tconts moved too -> UNEXPECTED", run1(view(m2), [rowm], m2), "UNEXPECTED")
    expect("map: an api change under a map-only row -> UNEXPECTED", run1(view(dict(m_flip, api=dict(
        m_flip["api"], **{sorted(m_flip["api"])[0]: "ffffffff"}))), [rowm], m_flip), "UNEXPECTED")
    # 8d. W1000 (W991 G14): the UNCALIBRATED mark - a snapshot-fed value equal to a recorded recipe write is marked; the same
    #     Create printed by the recording (a W996 trace: TEXT), a snapshot value the recipe did not write, a write outside the
    #     session's window and a pointer fed null are not
    def cframe(src, a3=b"\x0b", a4=b"\x0e\x01", seq=10, what="attr %d x: snapshot"):
        fr = bytes(8) + bytes([0, 1]) + a3 + a4 + bytes(28)          # ME 47 Create: a1 (2) a2 (1)... laid out as offsets below
        return {"act": 4, "cls": 47, "inst": 0x101, "rec_seq": seq, "frame": fr,
                "parts": [{"off": 10, "len": 1, "src": src, "what": what % 3}, {"off": 11, "len": 2, "src": src, "what": what % 4}]}
    runs = [{"start_s": 100, "end_s": 120, "writes": [{"request": "meads 47 257 3 0b"}, {"request": "meads 47 257 4 0e 01"},
                                                      {"request": "rmr (40 bytes)"}]}]
    u = CR.uncalibrated([cframe("SNAP")], [], [], runs, 50, None)
    expect("uncal: snapshot value == the recipe's write -> marked (47:0x101 a3, a4)",
           sorted((x["class"], x["inst"], x["attr"]) for x in u["marks"]), [(47, 0x101, 3), (47, 0x101, 4)])
    expect("uncal: an rmr write is counted as unattributed", u["unattributed"]["rmr"], 1)
    expect("uncal: STALE is snapshot-fed too -> marked", len(CR.uncalibrated([cframe("STALE")], [], [], runs, 50)["marks"]), 2)
    expect("uncal: a W996 recording (Create body TEXT) -> no mark", CR.uncalibrated(
        [cframe("TEXT", what="attr %d x: the recorded Create body")], [], [], runs, 50)["marks"], [])
    expect("uncal: snapshot value != the recipe's write -> no mark", CR.uncalibrated(
        [cframe("SNAP", a3=b"\x01", a4=b"\x01\x01")], [], [], runs, 50)["marks"], [])
    expect("uncal: no recorded recipe write -> no mark", CR.uncalibrated([cframe("SNAP")], [], [], [], 50)["marks"], [])
    expect("uncal: the write's run predates the session's MIB reset -> no mark",
           CR.uncalibrated([cframe("SNAP")], [], [], runs, 150)["marks"], [])
    expect("uncal: the write's run is after the next MIB reset -> no mark",
           CR.uncalibrated([cframe("SNAP")], [], [], runs, 50, 90)["marks"], [])
    expect("uncal: a pointer unset_stale_creates fed null -> only the other attribute",
           [x["attr"] for x in CR.uncalibrated([cframe("STALE")], [{"seq": 10, "unset": ["attr 4 x: snapshot"]}], [], runs,
                                               50)["marks"]], [3])
    mk = u["marks"]
    smap = {"router_point": {"class": 329, "inst": 0x0e01}, "lan": {"bridge": 257, "port": 257, "rule": "R1"},
            "services": [{"id": "bp:0x1102", "bridge": 257, "ani": {"class": 130, "inst": 0x1102, "me47": 0x1102}},
                         {"id": "bp:0x0101", "bridge": 9, "ani": {"class": 11, "inst": 0x0101, "me47": 0x0101}}],
            "conflicts": [{"rule": "R5", "text": "the router point's bridge 0x0101 lacks VID 400"}, {"rule": "R2", "text": "x"}]}
    expect("uncal: in the map - the router point (the TP the marked a4 selects), lan.port, the service of 47:0x101, the conflict",
           CR.uncalibrated_in_map(smap, mk), ["conflicts[0]", "lan.port", "router_point", "services[id=bp:0x0101].ani"])
    expect("uncal: in the map - no marks -> nothing", CR.uncalibrated_in_map(smap, []), [])
    ul, pre = uncal_lines({"uncalibrated": dict(u, in_map=CR.uncalibrated_in_map(smap, mk))})
    expect("uncal: the gate prints the mark", bool(ul) and ul[0].startswith("UNCALIBRATED 47:0x0101 a3/a4"), True)
    expect("uncal: a difference under a marked map member is tagged",
           tag_uncal(["  .services.bp:0x0101.ani.inst: build 1 golden 2", "  .services.bp:0x1102.us: build 1 golden 2",
                      "  .lan.port: build 1 golden 2"], pre),
           ["  .services.bp:0x0101.ani.inst: build 1 golden 2 [UNCALIBRATED]", "  .services.bp:0x1102.us: build 1 golden 2",
            "  .lan.port: build 1 golden 2 [UNCALIBRATED]"])
    expect("uncal: a run without the mark prints nothing", uncal_lines({"uncalibrated": {"marks": []}}), ([], []))
    # W1126 (W1121's side finding): a value the report masked and the encoder substituted (SUBST) is marked `masked`, the OLT-G
    #     vendor id patch_olt_vendor restored is not, a TEXT value is not; the gate prints the kind on its own line
    def mframe(cls, inst, srcs, seq=30, act=4):
        return {"act": act, "cls": cls, "inst": inst, "rec_seq": seq, "frame": bytes(48),
                "parts": [{"off": 8 + k, "len": 1, "src": s_, "what": "attr %d x: recorded [masked: personal, no consent]" % (k + 1)}
                          for k, s_ in enumerate(srcs)]}
    mm_ = CR.masked_marks([mframe(78, 0x101, ["SUBST"] * 5), mframe(84, 1, ["TEXT", "TEXT"]),
                           mframe(131, 0, ["SUBST", "SUBST"], seq=31, act=8)], [{"seq": 31, "vendor": "HWTC"}])
    expect("uncal: masked - a masked ME 78 Create body: five marks of kind masked; TEXT none; the restored OLT-G vendor id none",
           sorted((x["class"], x["attr"], x["kind"]) for x in mm_),
           [(78, 1, "masked"), (78, 2, "masked"), (78, 3, "masked"), (78, 4, "masked"), (78, 5, "masked"), (131, 2, "masked")])
    ulm, _ = uncal_lines({"uncalibrated": {"marks": [dict(x, kind="recipe") for x in mk] + mm_}})
    expect("uncal: masked - the gate prints the recipe line and the masked line apart",
           (len(ulm), ulm[0].startswith("UNCALIBRATED 47:0x0101 a3/a4: fed from"),
            ulm[1].startswith("UNCALIBRATED 78:0x0101 a1/a2/a3/a4/a5, 131:0x0000 a2: masked in the report")), (2, True, True))
    # 9. BROKEN: the runner could not run it / the golden is incomplete
    expect("runner NOT RUN -> BROKEN", classify(SELF_SESSION, ValueError("NOT RUN: x"), gold, [])[0], "BROKEN")
    expect("golden without answers -> BROKEN", classify(SELF_SESSION, view(g), ValueError("no answer golden"), [])[0], "BROKEN")
    m = copy.deepcopy(g)
    m["vlan_hw"]["ext_vlans"][0]["end_seen"] = False                  # a set read without its end bit (frame_walk: BROKEN)
    c, _l = walk_rows(m, [row])
    expect("frame walk cannot read the state -> BROKEN", c, "BROKEN")
    # 9b. W1095: the serial control and the runner's derivation of the maker code (corpus_run.serial_of / serial_fixture)
    sr = {"code": "HWTC", "where": "uci", "factory_code": "HWTC"}
    pr = {"maker_code": "HWTC", "stack": "huawei"}
    expect("serial: omcid read the fed code -> no finding", serial_control({"run": {"serial": sr}, "persona": pr}), None)
    expect("serial: a run before W1095 (no record) -> BROKEN", bool(serial_control({"run": {}, "persona": pr})), True)
    expect("serial: omcid read no code (mutant no-serial) -> BROKEN",
           bool(serial_control({"run": {"serial": sr}, "persona": dict(pr, maker_code=None)})), True)
    expect("serial: omcid read another code -> BROKEN",
           bool(serial_control({"run": {"serial": sr}, "persona": dict(pr, maker_code="PTIN")})), True)
    expect("serial: no persona written -> BROKEN", bool(serial_control({"run": {"serial": sr}, "persona": None})), True)
    expect("serial: a session without a code needs no persona",
           serial_control({"run": {"serial": dict(sr, code=None)}, "persona": None}), None)
    for name, txt, want in (
            ("uci nSerial, gSerial other maker -> uci", "gSerial=HWTC<tester>\nnSerial=ALCL<tester>\n"
             "gpon.onu.nSerial='ALCL<tester>'\n", ("ALCL", "uci", "HWTC")),
            ("env nSerial only -> env", "gSerial=HWTC********\nnSerial=PTIN********\n", ("PTIN", "env", "HWTC")),
            ("same code as gSerial -> uci", "gSerial=HWTC<tester>\ngpon.onu.nSerial='HWTC<tester>'\n", ("HWTC", "uci", "HWTC")),
            ("gSerial only -> gserial", "gSerial=HWTC<tester>\n", ("HWTC", "gserial", "HWTC")),
            ("gSerial masked whole -> no code", "gSerial=<vendor-sn>\n", (None, None, None)),
            ("no serial -> no code", "", (None, None, None))):
        r = CR.serial_of(txt)
        expect("serial_of: " + name, (r["code"], r["where"], r["factory_code"]), want)
    u, e = CR.serial_fixture(CR.serial_of("gSerial=HWTC<tester>\ngpon.onu.nSerial='HWTC<tester>'\n"))
    expect("serial_fixture: uci nSerial -> it + a different gSerial",
           (u, e), ({"nSerial": "HWTC" + CR.SERIAL_HEX_IN_USE}, {"gSerial": "HWTC" + CR.SERIAL_HEX_FACTORY}))
    u, e = CR.serial_fixture(CR.serial_of("gSerial=HWTC<tester>\n"))
    expect("serial_fixture: gSerial only -> gSerial = the serial in use", (u, e), ({}, {"gSerial": "HWTC" + CR.SERIAL_HEX_IN_USE}))
    try:
        CR.serial_fixture(CR.serial_of("nSerial=PTIN\n"), ["... PTIN%s ..." % CR.SERIAL_HEX_IN_USE.lower()])
        got = "accepted"
    except CR.Broken:
        got = "refused"
    expect("serial_fixture: a synthetic value found in the session's own files -> refused", got, "refused")
    # 10. W1334 T37: the settings in force when the exchange began — three synthetic reports, each case with its mutant
    settings_selftest(corpus, expect)
    # 11. the declarations: refusals, then the CLI's exit codes on a synthetic run directory
    rc = cli_selftest(a, corpus, g, expect)
    # 12. a killed gate leaves no runner (W991 §0): a spawn_tied chain dies with its top; plain Popen (the control) does not
    expect("kill: SIGKILL of the top of a spawn_tied chain ends its grandchild", kill_chain(True), True)
    expect("kill: control - the same chain on plain Popen leaves it running", kill_chain(False), False)
    print("corpus_gate selftest: %s (%d check(s) failed)" % ("PASS" if not fails and rc == 0 else "FAIL", len(fails)))
    return 0 if not fails and rc == 0 else 1


def settings_selftest(corpus, expect):
    """W1334 T37: corpus_run's settings_in_force on three synthetic reports (no qemu), and the gate's apart listing — each
    case with a mutant: the runner reading the start's settings again, or a boot line read as a change"""
    import contextlib, io
    with tempfile.TemporaryDirectory() as tmp:
        def info(case, mutant=""):
            CR.SETTINGS_MUTANT = mutant
            try:
                return CR.session_info(CR.settings_fixture(os.path.join(tmp, mutant or "base"), case), case)
            finally:
                CR.SETTINGS_MUTANT = ""
        def apart_counted(st):
            """the gate's verdict line for one SAME session with this settings record: (apart listed, SAME counted)"""
            rows = [{"session": "fact", "class": "SAME", "household": False, "declared": [], "lines": [],
                     "apart": settings_lines({"settings": st})[1]}]
            buf = io.StringIO()
            with contextlib.redirect_stdout(buf):
                report(corpus, rows, False, show_lines=False)
            line = next(l for l in buf.getvalue().splitlines() if l.startswith("corpus_gate:"))
            return ("%s 1" % CR.SETTINGS_APART) in line, "SAME 1" in line

        cases = (("recorded", "settings-at-build", "a change recorded before the exchange -> the replay runs its values",
                  lambda i: (i["uci"].get("vendor_id"), i["uci"].get("equipment_id"), i["serial"]["code"],
                             i["settings"]["state"]), ("ZTEG", "F601", "ZTEG", "changed")),
                 ("fact", "settings-at-build", "a change recorded only as a fact -> listed apart, not counted",
                  lambda i: (i["settings"]["state"], i["uci"].get("vendor_id"), apart_counted(i["settings"])),
                  (CR.SETTINGS_APART, "ALCL", (True, False))),
                 ("unchanged", "settings-boot-lines", "no change after BUILD -> BUILD's settings, as before",
                  lambda i: (i["settings"]["state"], i["uci"].get("vendor_id"), i["serial"]["code"],
                             apart_counted(i["settings"])), ("unchanged", "ALCL", "ALCL", (False, True))))
        for case, mutant, name, probe, want in cases:
            expect("settings: " + name, probe(info(case)), want)
            expect("settings: mutant %s caught (%s)" % (mutant, case), probe(info(case, mutant)) != want, True)


def kill_chain(tied):
    """top (python) -> middle (python, started like corpus_run by the gate) -> a `sleep` (started like a worker); SIGKILL the
    top; -> True when the sleep is gone within 5 s (the sleep is killed here either way)"""
    import signal
    mid = ("import subprocess, sys, time\nsys.path.insert(0, %r)\nimport importlib.util as u\n"
           "s = u.spec_from_file_location('cr', %r); m = u.module_from_spec(s); s.loader.exec_module(m)\n"
           "p = (m.spawn_tied if %r else subprocess.Popen)(['sleep', '60'])\nprint(p.pid, flush=True)\np.wait()\n"
           % (HERE, RUNNER, tied))
    top = ("import subprocess, sys, time\nimport importlib.util as u\n"
           "s = u.spec_from_file_location('cr', %r); m = u.module_from_spec(s); s.loader.exec_module(m)\n"
           "p = (m.spawn_tied if %r else subprocess.Popen)([sys.executable, '-c', %r], stdout=sys.stdout)\np.wait()\n"
           % (RUNNER, tied, mid))
    pr = subprocess.Popen([sys.executable, "-c", top], stdout=subprocess.PIPE, text=True)
    pid = int(pr.stdout.readline().split()[0])
    pr.kill()
    pr.wait()
    gone = False
    for _ in range(50):
        try:
            os.kill(pid, 0)
            with open("/proc/%d/stat" % pid) as f:
                if f.read().split(")")[-1].split()[0] == "Z":
                    gone = True
                    break
        except (ProcessLookupError, FileNotFoundError):
            gone = True
            break
        time.sleep(0.1)
    if not gone:
        try:
            os.kill(pid, signal.SIGKILL)
        except ProcessLookupError:
            pass
    return gone


def quiet_main(argv):
    """main() with stdout / stderr discarded -> its exit code"""
    so, se = sys.stdout, sys.stderr
    sys.stdout = sys.stderr = open(os.devnull, "w")
    try:
        return main(argv)
    except SystemExit as e:
        return e.code
    finally:
        sys.stdout.close()
        sys.stdout, sys.stderr = so, se


def cli_selftest(a, corpus, g, expect):
    """a synthetic corpus (2 tester goldens + 1 fake household golden, synthetic answers) through main(): exit codes"""
    tmp = tempfile.mkdtemp(prefix="corpus_gate_st.")
    try:
        gd, hd, ad, md, out = (os.path.join(tmp, x) for x in ("goldens", "household", "answers", "maps", "run"))
        for d in (gd, hd, ad, md, os.path.join(hd, "answers"), os.path.join(hd, "service_maps"), out):
            os.makedirs(d)
        names = [SELF_SESSION, "2026-10-23_r660_wacke_veip"]
        sess = {n: jload(corpus.golden[n]) for n in names if n in corpus.golden}
        h = copy.deepcopy(sess[SELF_SESSION])
        h["session"] = "household:selftest"
        sess["household:selftest"] = h
        reps = [{"k": 0, "req": "4e0a00020000", "result": "00", "reply": "2e0a0002000000000100000000"},
                {"k": 1, "req": "480a00ab0101", "result": "00", "reply": "280a00ab010100"}]
        for n, x in sess.items():
            hh = n.startswith("household:")
            json.dump(x, open(os.path.join(hd if hh else gd, CR.safe(n) + ".json"), "w"))
            rows, up = answer_rows(reps)
            json.dump({"session": n, "answers": [r[:4] + [fields_fp(r[4])] for r in rows], "upload": up},
                      open(os.path.join(os.path.join(hd, "answers") if hh else ad, CR.safe(n) + ".json"), "w"))
            x["service_map"] = copy.deepcopy(g["service_map"])
            json.dump({"session": n, "service_map": x["service_map"]},
                      open(os.path.join(os.path.join(hd, "service_maps") if hh else md, CR.safe(n) + ".json"), "w"))
            os.makedirs(os.path.join(out, "work", CR.safe(n)))
            # (W1095: the runner's serial record; HWTC + omcid's matching persona, the control's passing case)
            x["run"] = dict(x.get("run") or {}, serial={"code": "HWTC", "where": "uci", "factory_code": "HWTC", "own": False,
                                                       "placed": ["env:gSerial", "uci:nSerial"]})
            x["persona"] = {"v": 2, "name": None, "unsupported": "default", "by": "none", "stack": "huawei", "stack_by": "serial",
                            "maker_code": "HWTC"}
            json.dump(dict(x, verdict="RUN"), open(os.path.join(out, CR.safe(n) + ".json"), "w"))
            json.dump({"replies": reps}, open(os.path.join(out, "work", CR.safe(n), "worker.json"), "w"))
        ch = os.path.join(tmp, "changes.json")
        base = ["classify", "--out", out, "--goldens", gd, "--answers", ad, "--household-goldens", hd, "--changes", ch,
                "--repo", a.repo, "--service-maps", md]

        def rc_of(changes, mutate=None):
            json.dump({"format": 2, "changes": changes}, open(ch, "w"))
            if mutate:
                mutate()
            return quiet_main(base)
        lab = {"up": [{"lan": 0, "frame": "vid 12", "reaches": [319]}]}
        ok_row = {"rule": "T", "sessions": [SELF_SESSION], "axes": ["api"], "label": lab, "why": "selftest"}
        expect("cli: clean synthetic run -> rc 0", rc_of([]), 0)
        expect("cli: a declaration naming the household -> rc 3 (refused)",
               rc_of([dict(ok_row, sessions=["household:selftest"])]), 3)
        expect("cli: a declaration naming household:<absent> -> rc 3", rc_of([dict(ok_row, sessions=["household:other"])]), 3)
        expect("cli: a declaration with a pattern -> rc 3", rc_of([dict(ok_row, sessions=["2026-10-28_r660_meo.*"])]), 3)
        expect("cli: a declaration without a label -> rc 3", rc_of([dict(ok_row, label={})]), 3)
        expect("cli: a declaration for an unknown session -> rc 3", rc_of([dict(ok_row, sessions=["no_such_session"])]), 3)
        expect("cli: axis upload_extra without its pair -> rc 3", rc_of([dict(ok_row, axes=["upload_extra"])]), 3)
        expect("cli: upload_extra as a list (more than one pair a row) -> rc 3",
               rc_of([dict(ok_row, axes=["upload_extra"], upload_extra=["171:1", "171:2"])]), 3)
        expect("cli: an upload_extra pair without the axis -> rc 3", rc_of([dict(ok_row, upload_extra="171:1")]), 3)
        expect("cli: an upload_extra row with its pair, no label (no programming moves) -> accepted (rc 1: STALE, the "
               "session does not differ)", rc_of([{"rule": "TX", "sessions": [SELF_SESSION], "axes": ["upload_extra"],
                                                 "upload_extra": "171:1", "why": "selftest"}]), 1)
        expect("cli: a declaration of a session that does not differ (STALE) -> rc 1", rc_of([ok_row]), 1)
        expect("cli: the retired answers form (classes / results) -> rc 3", rc_of([dict(
            ok_row, axes=["answers"], answers={"classes": [2], "results": ["00"]})]), 3)
        expect("cli: a corpus_changes document of format 1 -> rc 3",
               rc_of([], lambda: json.dump({"format": 1, "changes": []}, open(ch, "w"))), 3)

        def no_serial():          # W1095: the runner fed HWTC, omcid read none (the --mutant no-serial run's persona)
            p = os.path.join(out, CR.safe(SELF_SESSION) + ".json")
            x = jload(p)
            x["persona"]["maker_code"], x["persona"]["stack"] = None, None
            json.dump(x, open(p, "w"))
        expect("cli: omcid never read the session's maker code -> rc 2 (BROKEN)", rc_of([], no_serial), 2)
        p0 = os.path.join(out, CR.safe(SELF_SESSION) + ".json")
        x0 = jload(p0)
        x0["persona"]["maker_code"], x0["persona"]["stack"] = "HWTC", "huawei"
        json.dump(x0, open(p0, "w"))
        expect("cli: the serial restored -> rc 0", rc_of([]), 0)

        def hh_diff():
            p = os.path.join(out, "household_selftest.json")
            x = jload(p)
            x["api"][sorted(x["api"])[0]] = "ffffffff"
            json.dump(x, open(p, "w"))
        expect("cli: the household differs -> rc 1", rc_of([], hh_diff), 1)

        def broken():
            p = os.path.join(out, CR.safe(names[1]) + ".json")
            x = jload(p)
            x["verdict"] = "BROKEN PROBE: selftest"
            json.dump(x, open(p, "w"))
        expect("cli: a session the runner could not run -> rc 2", rc_of([], broken), 2)
        def unbreak():                            # every end state back to its golden (the mutants above persist)
            for n, x in sess.items():
                json.dump(dict(x, verdict="RUN"), open(os.path.join(out, CR.safe(n) + ".json"), "w"))
        expect("cli: every end state restored -> rc 0", rc_of([], unbreak), 0)
        s0 = g["service_map"]["services"][0]["id"]
        mrow = {"rule": "TM", "sessions": [SELF_SESSION], "axes": ["service_map"], "why": "selftest",
                "map": [{"path": "services[id=%s].delivered" % s0, "is": "yes"}]}
        expect("cli: a map-only declaration without a label -> accepted (rc 1: STALE, the map does not move)",
               rc_of([mrow]), 1)
        expect("cli: axis service_map without `map` -> rc 3", rc_of([{k: v for k, v in mrow.items() if k != "map"}]), 3)
        expect("cli: `map` without the axis service_map -> rc 3", rc_of([dict(ok_row, map=mrow["map"])]), 3)
        expect("cli: a map assertion that does not parse -> rc 3", rc_of([dict(mrow, map=[{"path": "services[]", "is": 1}])]), 3)
        expect("cli: a map assertion with two predicates -> rc 3",
               rc_of([dict(mrow, map=[{"path": "local", "is": 1, "absent": True}])]), 3)
        expect("cli: a map row with another axis and no label -> rc 3", rc_of([dict(mrow, axes=["service_map", "api"])]), 3)

        def hh_map():
            p = os.path.join(out, "household_selftest.json")
            x = jload(p)
            x["service_map"]["services"][0]["delivered"] = "moved"
            json.dump(x, open(p, "w"))
        expect("cli: the household's Service Map moved -> rc 1", rc_of([], hh_map), 1)

        expect("cli: restored -> rc 0", rc_of([], unbreak), 0)
        # W1000: a marked run keeps its class (the mark is not an axis) and the verdicts carry it; a clean run carries none
        def marked():
            p = os.path.join(out, CR.safe(SELF_SESSION) + ".json")
            x = jload(p)
            x["uncalibrated"] = {"marks": [{"class": 47, "inst": 257, "attr": 4, "seq": 1, "fed": "0e01", "recipe_wrote": "0e01",
                                            "run_start": 1}], "in_map": ["lan.port"]}
            json.dump(x, open(p, "w"))
        jv = os.path.join(tmp, "verdicts.json")
        base += ["--json", jv]
        expect("cli: an UNCALIBRATED session, otherwise SAME -> rc 0", rc_of([], marked), 0)
        vr = {r["session"]: r for r in jload(jv)}
        expect("cli: ... its verdict row carries the mark and the line, the class stays SAME",
               (vr[SELF_SESSION]["class"], len(vr[SELF_SESSION]["uncalibrated"]),
                vr[SELF_SESSION]["lines"][0].startswith("UNCALIBRATED 47:0x0101 a4")), ("SAME", 1, True))
        expect("cli: ... and a clean session carries none", vr[names[1]]["uncalibrated"], [])
        del base[-2:]
        expect("cli: restored -> rc 0", rc_of([], unbreak), 0)

        def no_map_golden():
            os.rename(os.path.join(md, CR.safe(SELF_SESSION) + ".json"), os.path.join(tmp, "moved_map.json"))
        expect("cli: a session without a service-map golden -> rc 2", rc_of([], no_map_golden), 2)
        os.rename(os.path.join(tmp, "moved_map.json"), os.path.join(md, CR.safe(SELF_SESSION) + ".json"))
        # the run's parent given where the run directory is wanted: a usage error naming it (W991 §0), never 3x BROKEN
        par = os.path.join(tmp, "par")
        os.makedirs(os.path.join(par, "trees"))
        shutil.copytree(out, os.path.join(par, "run"))
        pbase = [x if x != out else par for x in base]
        expect("cli: classify --out <the run's parent> -> rc 3 (usage)", quiet_main(pbase), 3)
        msg = run_dir_problem(par) or ""
        expect("cli: ... and the message names the run directory", os.path.join(par, "run") in msg, True)
        # W1334 T12: pin-fields gives a golden row its fields only from a run that REPRODUCES it (frame, request, result, sha1)
        n1 = names[1]
        ap1 = os.path.join(ad, CR.safe(n1) + ".json")
        doc1 = jload(ap1)
        doc1["answers"] = [r[:4] for r in doc1["answers"]]
        json.dump(doc1, open(ap1, "w"))
        r_other = os.path.join(tmp, "run_other")
        os.makedirs(os.path.join(r_other, "work", CR.safe(n1)))
        json.dump({"replies": [reps[0], dict(reps[1], reply="280a00ab010103")]},
                  open(os.path.join(r_other, "work", CR.safe(n1), "worker.json"), "w"))
        pf = ["pin-fields", "--goldens", gd, "--answers", ad, "--household-goldens", hd, "--service-maps", md, "--repo", a.repo]
        expect("cli: pin-fields from a run that reproduces only frame 0 -> rc 0, frame 0 given its fields, frame 1 not",
               (quiet_main(pf + ["--runs", r_other, n1]), [len(r) for r in jload(ap1)["answers"]]), (0, [5, 4]))
        expect("cli: pin-fields from the run that reproduces both -> frame 1 too, frame 0 unchanged",
               (quiet_main(pf + ["--runs", out, n1]), [len(r) for r in jload(ap1)["answers"]],
                jload(ap1)["answers"][1][4] == fields_fp(answer_rows([reps[1]])[0][0][4])), (0, [5, 5], True))
        # --search: a row no run reproduces, recovered as a run's answer with two adjacent bytes changed (a Set's failed mask)
        gold_set = "280a00ab0101" + "00" + "0000" + "2000" + "00" * 27
        doc1 = jload(ap1)
        doc1["answers"][1] = [1, "480a00ab0101", "00", hashlib.sha1(gold_set.encode()).hexdigest()[:12]]
        json.dump(doc1, open(ap1, "w"))
        r_set = os.path.join(tmp, "run_set")
        os.makedirs(os.path.join(r_set, "work", CR.safe(n1)))
        json.dump({"replies": [reps[0], dict(reps[1], reply="280a00ab0101" + "00" * 32)]},
                  open(os.path.join(r_set, "work", CR.safe(n1), "worker.json"), "w"))
        expect("cli: pin-fields without --search: the row no run reproduces stays without fields",
               (quiet_main(pf + ["--runs", r_set, n1]), len(jload(ap1)["answers"][1])), (0, 4))
        expect("cli: pin-fields --search: recovered (the failed mask 2000), proven by the pinned sha1",
               (quiet_main(pf + ["--runs", r_set, "--search", n1]),
                {c: f.get("failed") for c, _i, f in [jload(ap1)["answers"][1][4][0]]}), (0, {171: fp(b"\x20\x00")}))
        expect("cli: pin-fields naming a household session -> rc 3 (its goldens live outside the repository)",
               quiet_main(pf + ["--runs", out, "household:selftest"]), 3)
        expect("cli: pin-fields given a run's parent (no work/) -> rc 3", quiet_main(pf + ["--runs", tmp, n1]), 3)
        expect("cli: pin-service-maps without --why -> rc 3", quiet_main(["pin-service-maps"] + base[1:]), 3)
        expect("cli: classify without --out -> rc 3", quiet_main(["classify"]), 3)
        expect("cli: an unknown subcommand -> rc 3", quiet_main(["frobnicate"]), 3)
        return 0
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


# ------------------------------------------------------------------------------------------------------------ main
def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0], formatter_class=argparse.RawDescriptionHelpFormatter,
                                 epilog=__doc__.split("\n\n", 1)[1])
    ap.add_argument("cmd", choices=("run", "classify", "pin-answers", "pin-fields", "pin-service-maps", "selftest"))
    ap.add_argument("--runs", action="append", default=[], metavar="RUNDIR",
                    help="pin-fields: a run directory (corpus_run --out) whose answers may reproduce the goldens (repeatable)")
    ap.add_argument("--search", action="store_true", help="pin-fields: a row no run reproduces - recover it as a run's answer "
                    "with at most two adjacent bytes changed, proven by the pinned sha1 (a mask moved, the result not)")
    ap.add_argument("--reference", action="append", default=[], metavar="RUNDIR",
                    help="run / classify: run directories whose fields give the golden's OLD values to the narrowest "
                    "entries the report and --json suggest (repeatable; a value is known by its fingerprint, whichever run "
                    "carried it)")
    ap.add_argument("sessions", nargs="*")
    ap.add_argument("--repo", default=REPO_DEFAULT)
    ap.add_argument("--out", default=None)
    ap.add_argument("--trees", default=None)
    ap.add_argument("--worktree", action="store_true", help="run: prepare the WORKING TREE of --repo, not its committed HEAD "
                    "(corpus_run prepare --worktree; a run of it pins no golden)")
    ap.add_argument("--jobs", type=int, default=2)
    ap.add_argument("--recipe", choices=("auto", "live", "recorded", "off"), default="auto",
                    help="passed to corpus_run run (auto = the mode the goldens were made with; Part 1 runs `off`, W970 Part 1 (c))")
    ap.add_argument("--changes", default=os.path.join(HERE, "corpus_changes.json"))
    ap.add_argument("--goldens", default=os.path.join(HERE, "goldens"))
    ap.add_argument("--answers", default=os.path.join(HERE, "answers"))
    ap.add_argument("--service-maps", default=os.path.join(HERE, "service_maps"))
    ap.add_argument("--why", default="", help="pin-service-maps: the reason the maps are pinned (stored in each golden)")
    ap.add_argument("--household-goldens", default=HOUSEHOLD_DEFAULT)
    ap.add_argument("--json", default="")
    ap.add_argument("--show", type=int, default=6)

    def usage_error(msg):
        ap.print_usage(sys.stderr)
        print("corpus_gate: %s" % msg, file=sys.stderr)
        sys.exit(3)
    ap.error = usage_error
    a = ap.parse_intermixed_args(argv)
    for k in ("out", "trees", "goldens", "answers", "service_maps", "household_goldens", "changes"):
        if getattr(a, k):
            setattr(a, k, os.path.abspath(getattr(a, k)))
    a.runs, a.reference = [os.path.abspath(x) for x in a.runs], [os.path.abspath(x) for x in a.reference]
    if a.worktree and (a.cmd != "run" or a.trees):
        ap.error("--worktree is run's, when it prepares the tree itself (no --trees)")
    if (a.runs or a.search) and a.cmd != "pin-fields":
        ap.error("--runs is pin-fields' (the runs it takes the goldens' fields from)")
    if a.reference and a.cmd not in ("run", "classify"):
        ap.error("--reference is run's and classify's")
    for d in a.runs + a.reference:          # a run directory holds work/<session>/worker.json (never `run`'s parent)
        if not os.path.isdir(os.path.join(d, "work")):
            ap.error("%s holds no work/ directory: not a corpus_run --out run directory%s" % (
                d, " (its run/ is)" if os.path.isdir(os.path.join(d, "run", "work")) else ""))
    corpus = Corpus(a.goldens, a.answers, a.household_goldens, a.service_maps)
    if not corpus.golden:
        print("corpus_gate: BROKEN PROBE: no golden in %s" % a.goldens)
        return 2
    unknown = [s for s in a.sessions if s not in corpus.golden]
    if unknown:
        ap.error("no golden for session(s) %s" % ", ".join(unknown))
    try:
        if a.cmd == "selftest":
            return selftest(a, corpus)
        if a.cmd == "pin-fields":
            if a.out:
                ap.error("pin-fields takes --runs, not --out")
            return cmd_pin_fields(a, corpus)
        if not a.out:
            ap.error("--out DIR is required for %s" % a.cmd)
        if a.cmd in ("classify", "pin-answers", "pin-service-maps"):
            prob = run_dir_problem(a.out)
            if prob:
                ap.error(prob)
        if a.cmd == "pin-answers":
            return cmd_pin(a, corpus)
        if a.cmd == "pin-service-maps":
            return cmd_pin_maps(a, corpus)
        if a.cmd == "run":
            load_changes(a.changes, corpus, a.repo)           # refuse a bad declarations file before a 30-minute run
            return cmd_run(a, corpus)
        return cmd_classify(a, corpus)
    except Refused as e:
        print("corpus_gate: REFUSED: %s" % e, file=sys.stderr)
        return 3


if __name__ == "__main__":
    sys.exit(main())
