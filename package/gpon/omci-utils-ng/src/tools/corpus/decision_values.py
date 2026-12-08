#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""decision_values.py — W1443 part DVT (TASKS #865): per model, does the OLT READ from our module what the real ONT gives it?
"Upload distance 0" (oem_upload_diff.py) compares RECORDS; an OLT decides on a few VALUES inside them, and an OEM may build its
upload and its Get answers from different code (W1442 HT: the household's upload 257.7 = 8, Get 0). This tool reads those values on
BOTH sides — what the OEM uploads and answers a Get, each with its source; what OUR build uploads and answers a real Get.

    decision_values.py DEVICE [--json OUT] [--jobs N] [--absent-ok] [-v]
    decision_values.py --all  [--json OUT] [--jobs N] [--absent-ok] [-v] [--register FILE] [--write-register]
    decision_values.py --selftest

THE LIST (DV below; extend it by data): ME.attribute, its name, why an OLT cares — REL/r690/DV.md's decision values, the card
entities of GS.md (5.1-.3; 6.1 / .2 / .6 / .8 / .10-.14), 7's flags, 131 / 133 where a model states them, and one row of its own:
`262.in_use`, which shown T-CONTs read IN USE (an Alloc-ID other than 0x00ff / 0xffff) in the upload.
W1446 RM §2 (what OLTs Get across 126 sources) added, each with its makers as its why: 263.13, 11.3, 11.4, 257.11, 287.1 (a TABLE:
never uploaded, a Get answers its size — compared on the Get side alone, probed at #0), and where the model states the class 247.3,
441.2, 350.7, 373.14; and four LIVE rows — 263.10, 263.14, 11.6, 256.8 — never a constant: the OEM side is `live`, and the row reads
DIFFERS only where the model's own rows state a value there (it would freeze a live value), else `live`.
OURS, measured: the upload from the host build's dump (oem_upload_diff.py's build path: one_build, the LAN port as a unit's bring-up
leaves it) at the model's own port type (its service point; the PPTP where it states none) in each mode evaluated; the GET from a
real Get replayed into OUR instrumented omcid under qemu (tools/omcid_exec_diff/omcid_exec_diff.py --hand-file, --ours-argv none,
--uci persona=DEVICE uni_type=…, the compiled scratch library as --library; the VEIP template fixture where the port type is the
VEIP). The feed is generated per model from the list by its own instance ids: every instance of a singleton / card / UNI class
(at most 8), the first, second and last T-CONT, the first upstream, last upstream and first downstream queue, the first and last
scheduler, every T-CONT either side reads in use, and every id the OEM statement names; attributes grouped into Gets of at most
25 bytes. A mode other than the one in force with no OLT is put in force as an OLT does it: a MIB reset, then a Set of OLT-G
1 / 3 with the vendor and version profile_roundtrip.olt_for gives the measure's build of that mode.
THE OEM'S, stated with its source, from TWO homes (never one key in both: refused, naming it): THE TRANSCRIPTION
tools/corpus/olt_reads/<device>.json (olt-reads-1, one per shipped device, written by no front end — every value transcribed from
a record, the record its src) and a front end's OWN member `olt_reads` in the evidence document it writes (EVIDENCE below; today
the ZTE front end's) —
    {"<me>.<attr>[@<id>][/<mode>]": {"upload": HEX | "live" | "per_unit" | "unknown", "get": HEX | "same" | "live" | "per_unit" | "unknown",
                                     "src": "<file / address / record §>", "tag": "DATA" | "INFERENCE", "note": "…"}}
    {"262.in_use[/<mode>]": {"upload": "none" | "0x8000[,0x…]" | "unknown", "src": …}}
  a key without @id holds for every instance of the class, one with @id for that instance (it wins), /mode for that mode only (it
  wins over the plain key); the ZTE documents' first form (part ZL: {"upload", "get", "state"}, an instance dict as a value, the
  source in the document's `olt_reads_src`) is read as is. Where the model's reference is a RECORDING or the OEM's own daemon run
  offline (oem_upload_refs.json kind `recording` / `vendor_tool`) the UPLOAD side is READ from it by this tool (oem_upload_diff.py's
  reference reader), never transcribed: such a document states only `get` (and `upload` "live" / "per_unit" as a kind). Where the
  model's EVIDENCE marks its upload (oem_upload_diff.evidence_marks — W1446 FT3, one source for the upload side) the upload side is
  READ from the marks: fixed → its bytes, own → per_unit, unread → the statement; a statement the marks contradict is a CONFLICT
  (BROKEN), unless it carries "writer": "<the writer the firmware runs before the upload>", which wins. A value no record gives is
  `unknown` — never guessed, never the module's.
THE VERDICT per row (attribute at an instance): `equal` (every side compared agrees) · `DIFFERS` (a side's OEM value is not ours) ·
`unknown` (the OEM's value not stated — a record silent, a recording's byte it could not show — or ours not measured: an
attribute the model does not upload is never asked; the summary counts the two apart) · `live` (identity / live state on the OEM's side: never
stated, never compared) · `n/a` (the model has no such instance) · `BROKEN` (the probe could not measure: a Get not answered — no
reply, a result other than 0 / 9, a result-0 answer missing some of the attributes asked, a result-0 answer with NO attribute where
the OEM is not stated to answer `empty` —, an instance the statement names that the build lacks). The Get form "empty" states an
OEM that answers a Get with result 0 and no attribute (the household's dispatcher: W1440 S4D §2); ours answering so reads `empty`.
Each summary line ends with the attributes an OLT most plausibly decides on (256.4, 257.6 / .7 / .9, 263.2, 262.in_use) still
unknown. A replay whose persona or mode in force is not the one asked (persona.json) is BROKEN for the whole model.
THE REGISTER decision_values.json (beside this tool; written by --write-register, never by hand): {"rows": {"DEVICE[:MODE] DIFFERS":
N, "DEVICE[:MODE] unknown": N, "DEVICE[:MODE] BROKEN": N}} — every non-zero count. A count that GROWS, or a new one, FAILS; one that
fell or reached 0 is reported (write the register to lock the gain in). A BROKEN row count is a DEBT row (a probe that cannot
measure, printed with its cause at every run — the household's queue Gets, W1443 DVT §4): under --all it is judged by the register
like the others; a model that could not be evaluated at all (its build, its replay, its evidence) is BROKEN PROBE whatever the
register says, and --write-register refuses then.
PRIVACY (recordings are private): the output names classes, instances, attributes and configuration constants. 7.1 (the image
version) prints `per_unit`; a 262.1 that is not unassigned prints `per_unit` when it comes from a recording (an Alloc-ID); 131 is
never read from a recording (the OLT's vendor). Our own values are the host build's (its fake ONU-ID among them).
Exit: 0 (DEVICE) no DIFFERS and no BROKEN row · (--all) every model evaluated and the register holds · 1 a DIFFERS row (DEVICE) /
the register does not hold (--all) · 2 BROKEN PROBE (a row under DEVICE; a model's replay or build, an evidence document without `olt_reads`, a private reference absent without
--absent-ok) · 3 usage.
LIMITS: the Get replay runs stock2's omcid too (the harness's phase 1, ~half of its ~30 s); only OUR replies are read. The modes
evaluated are the one in force with no OLT (or the reference's mode) plus every mode an `olt_reads` key names. A per-instance
OEM value is compared only where a statement or a recording gives it: the QoS entities are probed at a few ids, not all. An OEM
statement is a record's transcription: its doubt is the record's (the record is in `src`)."""
import argparse
import collections
import concurrent.futures
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
TREE = os.path.abspath(os.path.join(HERE, "..", "..", ".."))
REGISTER = "decision_values.json"
UNASSIGNED = (0x00ff, 0xffff)
GET_ROOM = 25                     # a baseline Get answer's value bytes
VEIP_TEMPLATE = os.path.join("omci-utils-ng", "src", "omcid", "test", "fixtures", "mibs", "data_1v_8q.ini")
XDIFF = os.path.join("omci-utils-ng", "tools", "omcid_exec_diff", "omcid_exec_diff.py")
XDIFF_BIN = os.path.join("omci-utils-ng", "build", "mips", "omcid_xdiff")
CC = "openwrt-build/openwrt/staging_dir/toolchain-mips_24kc_gcc-15.3.0_musl/bin/mips-openwrt-linux-gcc"

# ---------------------------------------------------------------------------------------------------------------- THE LIST
# (class, attribute, name, why an OLT cares, condition) — condition "stated": only where the model's olt_reads names the class
DV = [
    (256, 4, "traffic management option", "queue- or T-CONT-pointer mode of every GEM port", None),
    (256, 6, "battery backup", "the ONU-G profile", None),
    (257, 4, "security capability", "encryption the OLT may switch on", None),
    (257, 5, "security mode", "encryption the OLT may switch on", None),
    (257, 6, "total priority queues", "how many services it provisions", None),
    (257, 7, "total traffic schedulers", "whether it rewires queues", None),
    (257, 8, "mode (deprecated: GEM)", "the ONU's mode", None),
    (257, 9, "total GEM ports", "how many services it provisions", None),
    (257, 12, "current connectivity mode", "the bridging profile", None),
    (257, 13, "QoS configuration flexibility", "whether it rewires queues", None),
    (263, 1, "SR indication", "the DBA mode it runs the ONU in", None),
    (263, 2, "total T-CONTs", "the DBA mode / T-CONT count", None),
    (263, 3, "GEM block length", "the DBA reporting unit", None),
    (263, 4, "piggyback DBA reporting", "the DBA mode", None),
    (263, 5, "whole-ONT DBA reporting", "the DBA mode", None),
    (262, 1, "Alloc-ID", "which T-CONT gets the service (never a line's number)", None),
    (262, 2, "mode indicator", "T-CONT handling", None),
    (262, 3, "policy", "SP / WRR handling", None),
    (277, 6, "related port", "the queue it names", None),
    (277, 7, "traffic scheduler pointer", "scheduler rewiring", None),
    (277, 8, "weight", "WRR handling", None),
    (278, 1, "T-CONT pointer", "scheduler rewiring", None),
    (278, 2, "traffic scheduler pointer", "scheduler rewiring", None),
    (278, 3, "policy", "SP / WRR handling", None),
    (278, 4, "priority / weight", "SP / WRR handling", None),
    (11, 1, "expected type", "the port profile it applies", None),
    (11, 2, "sensed type", "the port profile it applies", None),
    (11, 5, "administrative state", "the port profile it applies", None),
    (11, 7, "configuration indication", "the port profile it applies", None),
    (11, 8, "max frame size", "the port profile it applies", None),
    (11, 11, "bridged or IP indication", "the port profile it applies", None),
    (329, 1, "administrative state", "the VEIP profile it applies", None),
    (329, 2, "operational state", "the VEIP profile it applies", None),
    (329, 4, "TCP/UDP pointer", "the VEIP profile it applies", None),
    (329, 5, "IANA assigned port", "the VEIP profile it applies", None),
    (5, 1, "expected plug-in type", "the ONT type / capability profile match", None),
    (5, 2, "actual plug-in type", "the ONT type / capability profile match", None),
    (5, 3, "expected port count", "the ONT type / capability profile match", None),
    (6, 1, "type", "the ONT type / capability profile match", None),
    (6, 2, "number of ports", "the ONT type / capability profile match", None),
    (6, 6, "administrative state", "the card's state", None),
    (6, 8, "bridged or IP indication", "the card's profile", None),
    (6, 10, "card configuration", "the card's profile", None),
    (6, 11, "total T-CONT buffers", "the card's capacity", None),
    (6, 12, "total priority queues", "the card's capacity", None),
    (6, 13, "total traffic schedulers", "the card's capacity", None),
    (6, 14, "power shed override", "the card's profile", None),
    (7, 1, "version", "software download decisions (identity: never printed)", None),
    (7, 2, "is committed", "software download decisions", None),
    (7, 3, "is active", "software download decisions", None),
    (7, 4, "is valid", "software download decisions", None),
    # W1446 RM §2 (the coordinator's decision, 2026-12-03): what OLTs Get across 126 sources, each with the makers that read it
    (263, 13, "ONT response time", "read by ZTEG / ALCL / CALX OLTs in nearly every ANI-G Get (W1446 RM §2): LIVE — the module "
     "reads it from its driver (W1446 FT2)", "live"),
    (11, 3, "auto detection configuration", "read by CALX / HWTC OLTs: the port profile (W1446 RM §2)", None),
    (11, 4, "Ethernet loopback configuration", "read by CALX / HWTC OLTs: the port profile (W1446 RM §2)", None),
    (257, 11, "connectivity capability", "read by ALCL OLTs: the bridging profile (W1446 RM §2)", None),
    (287, 1, "OMCI ME type table", "read by ALCL / PTIN OLTs: the class list the OLT may provision (W1446 RM §2)", "table"),
    (247, 3, "ONT type", "read by ZTEG OLTs (W1446 RM §2)", "model"),
    (441, 2, "ME441 attribute 2", "read by ALCL OLTs (W1446 RM §2)", "model"),
    (350, 7, "Huawei capability attribute 7", "read by HWTC OLTs (W1446 RM §2)", "model"),
    (373, 14, "Huawei capability attribute 14", "read by HWTC OLTs (W1446 RM §2)", "model"),
    (263, 10, "optical signal level", "read by ZTEG / ALCL / CALX OLTs (W1446 RM §2): LIVE — ours must answer a live value", "live"),
    (263, 14, "transmit optical level", "read by ZTEG / ALCL / CALX OLTs (W1446 RM §2): LIVE", "live"),
    (11, 6, "operational state", "read by ZTEG / CALX OLTs (W1446 RM §2): LIVE", "live"),
    (256, 8, "operational state", "read by ALCL OLTs (W1446 RM §2): LIVE", "live"),
    (131, 1, "OLT vendor id", "written by the OLT", "stated"),
    (131, 3, "OLT version", "written by the OLT", "stated"),
    (133, 1, "restore power timer reset interval", "power shedding profile", "stated"),
    (133, 2, "data class shedding interval", "power shedding profile", "stated"),
]
NAMES = {(c, a): n for c, a, n, _w, _k in DV}
# a table attribute (287.1): never uploaded; a Get answers the table's size (4 bytes) — asked alone, compared on its Get side only
TABLE = {(287, 1): 4}
PROBE_ALWAYS = {287: {0}}
# the values OLTs read by a GET (W1446 RM §2's additions, not live): they count in fidelity's known / inferred / unknown and feed
# its asks, never its grade (the coordinator's ruling, W1446 FT2) — the rest of the list is what an OLT takes from the upload
GET_READ = {(11, 3), (11, 4), (257, 11), (287, 1), (247, 3), (441, 2), (350, 7), (373, 14)}          # (the OMCI ME is not uploaded by most stacks, and is Got at #0)
LIVE_SRC = ("W1446 RM §2 and the ruling (REL/r692/R692.md): a live value — never a constant; the check is that our model states none "
            "here (a stated value would freeze it)")


def row_states(src_model, c, a, i):
    """does the model's own row state class.attribute at instance i (values / get_values, common or by id)? — a LIVE row's check"""
    for r in ((src_model or {}).get("mib") or {}).get("classes") or []:
        if r.get("class") != c:
            continue
        ids = r.get("ids")
        if isinstance(ids, list) and i not in ids:
            continue
        for k in ("values", "get_values"):
            if str(a) in (r.get(k) or {}):
                return True
        for k in ("values_by_id", "get_values_by_id"):
            if str(a) in ((r.get(k) or {}).get(str(i)) or {}):
                return True
    return False


def dv_attrs(c, ors, src_model):
    """THE LIST's attributes of class c that apply to a model: always; `stated` where its statements name the class; `model`
    where its rows state the class or its statements name it; `table` / `live` always (handled apart)"""
    rows = {r.get("class") for r in ((src_model or {}).get("mib") or {}).get("classes") or []}
    named = any(k[0] == c for k in ors)
    return [a for cc, a, _n, _w, cond in DV if cc == c and (cond in (None, "table", "live") or (cond == "stated" and named)
                                                            or (cond == "model" and (named or c in rows)))]


def row_states_side(src_model, c, a, i, side_):
    """the model's own row states class.attribute at i for that side: upload (`values`) / get (`values` or `get_values`, unless
    `get_own` names it — the Get then answers the module's live read)"""
    for r in ((src_model or {}).get("mib") or {}).get("classes") or []:
        if r.get("class") != c:
            continue
        ids = r.get("ids")
        if isinstance(ids, list) and i not in ids:
            continue
        keys = ("values", "values_by_id") if side_ == "upload" else ("values", "get_values", "values_by_id", "get_values_by_id")
        if side_ == "get" and a in (r.get("get_own") or []):
            return False
        for k in keys:
            d = r.get(k) or {}
            if k.endswith("_by_id"):
                d = d.get(str(i)) or {}
            if str(a) in d:
                return True
    return False


def live_sides(src_model, c, a, i, ou, og, uu, ug):
    """a LIVE row's two sides -> {"sides", "why"}: a side the original's statement fixes (hex) is compared as any; a live side reads
    `live` unless the model's own row states a constant there (it would freeze a live value) — DIFFERS"""
    sides, why = [], []
    for name, oem, ours in (("upload", ou, uu), ("get", og, ug)):
        if oem not in ("live", None):
            sides.append(side(oem, ours if ours != "absent" else "absent"))
        elif row_states_side(src_model, c, a, i, name):
            sides.append("DIFFERS")
            why.append("the model states a constant in the %s where the original answers live" % name)
        else:
            sides.append("live")
    return {"sides": sides, "why": "; ".join(why)}


def is_live(c, a):
    return any(cc == c and aa == a and cond == "live" for cc, aa, _n, _w, cond in DV)
IN_USE = "in_use"
IDENTITY = {(7, 1)}                    # printed per_unit, whatever the side
# the ruling (R692: "identity and live state are never stated"): the software image's version and its committed / active / valid
# flags are the unit's own — the OEM side of these rows is that kind wherever no statement says otherwise (never a byte compared)
RULED = {(7, 1): "per_unit", (7, 2): "live", (7, 3): "live", (7, 4): "live"}
RULED_SRC = "the ruling (REL/r692/R692.md): identity and live state are never stated"
ALL_OF = (256, 257, 263, 5, 6, 11, 329, 7, 131, 133)
CAP = 8

# ---------------------------------------------------------------------------------------------------------------- the OEM's side
# TWO homes, never one key in both: (1) a front end's OWN `olt_reads` inside the evidence document it writes (EVIDENCE: the
# model's evidence document, where it has one — today only the ZTE front end writes the member); (2) THE TRANSCRIPTION, one
# document per shipped model that no front end writes: tools/corpus/olt_reads/<device>.json ({"format": "olt-reads-1", "model",
# "about", "olt_reads": {…}}), every value transcribed from a record with that record as its src. A front end regenerates its
# evidence document whole, so a transcription inside it would be lost (W1443 DVT, the coordinator's ruling).
A4 = os.path.join("port_scoping", "a4_specs")
OLT_READS_DIR = os.path.join("omci-utils-ng", "tools", "corpus", "olt_reads")
EVIDENCE = {
    "ptin_ont7sfu_bl": "W1417_data/ptin_ont7sfu_bl_3FE7SW00000089.evidence.json",
    "g010g_d": "W1365_data/g010g_d_3TN00816JJLJ25.evidence.json",
    "fgw6": "W1376_data/ptin_fgw6_3GN9030300r32.evidence.json",
    "ma5671a_own": "W1364_data/ma5671a_own.evidence.json",
    "ptin_gs0100gh": "W1411_data/ptin_gs0100gh_3FE7SWS4040018.evidence.json",
    "ptin_gs0110gh": "W1411_data/ptin_gs0110gh_3FE7SWS4040018.evidence.json",
    "cwtc_gn630v": "W1371_data/skyworth_GN630V_V1.1.0.7.evidence.json",
    "cwtc_sk_g7220": "W1371_data/skyworth_SK-G7220_V1.0.0.7.evidence.json",
    "g010g_r_aock67": "W1392_data/cig_3FE49717AOCK67.evidence.json",
    "huawei_eg8145v5": "W1370_data/huawei_V500R020C10SPC195B235_5117EG8145V5.evidence.json",
    "huawei_hg8010h": "W1413_data/huawei_V300R013C00SPC106B087_HG8010Hv1.evidence.json",
    "huawei_hg8240h": "W1370_data/huawei_V300R013C10SPC118B181_HG8240Hv1.evidence.json",
    "leox_lxt_010s_h": "W1366_data/leox_LXT-010S-H_V3.3.4L7.evidence.json",
    "mstc_gpt2742gx4x5v6": "W1357_data/mitrastar_100XNT0b23_4.evidence.json",
    "sercomm_fg1000r": "W1366_data/sercomm_FG1000R_V1_03_30_038.evidence.json",
    "technicolor_afm0003tim": "W1366_data/technicolor_AFM0003TIM_V1_7_8_220201.evidence.json",
    "tplink_xz005_g6": "W1366_data/tplink_XZ005-G6_V1.9.0-251121.evidence.json",
    "zte_f601": "W1361_data/zte_f601_V6.0.10P1T12.evidence.json",
    "zte_f6600p": "W1361_data/zte_f6600p_V9.0.10P6N65.evidence.json",
}
READ_KINDS = ("recording", "vendor_tool")    # the reference's bytes ARE the OEM's upload: read, never transcribed


class Broken(Exception):
    pass


def _mod(name, path):
    import importlib.util
    if name in sys.modules:
        return sys.modules[name]
    spec = importlib.util.spec_from_file_location(name, path)
    m = importlib.util.module_from_spec(spec)
    sys.modules[name] = m
    try:
        spec.loader.exec_module(m)
    except BaseException:
        del sys.modules[name]
        raise
    return m


def oud_mod():
    return _mod("oud", os.path.join(HERE, "oem_upload_diff.py"))


# ---------------------------------------------------------------------------------------------------------------- olt_reads
KEY = re.compile(r"^(\d+)\.(\d+|in_use)(?:@(0x[0-9a-f]{4}))?(?:/([A-Za-z0-9_]+))?$")
HEX = re.compile(r"^(?:[0-9a-f]{2})+$")


def parse_olt_reads(doc, where, read_upload=False, required=True):
    """an evidence document -> {(class, attr | "in_use", inst | None, mode | None): {"upload", "get", "src", "tag"}}; Broken on a
    malformed member. The ZTE first form (part ZL: "state", instance dicts, the document's `olt_reads_src`) is read as is.
    read_upload: the model's reference is read for the upload side — a transcribed upload value is refused"""
    if "olt_reads" not in doc:
        if not required:
            return {}
        raise Broken("%s has no `olt_reads` member" % where)
    ors = doc["olt_reads"]
    if not isinstance(ors, dict):
        raise Broken("%s: `olt_reads` is not an object" % where)
    out = {}
    first_src = doc.get("olt_reads_src")
    for k, v in ors.items():
        m = KEY.match(k)
        if not m or not isinstance(v, dict):
            raise Broken("%s: olt_reads key %r: want <me>.<attr>[@0x<id>][/<mode>] with an object" % (where, k))
        c, a, inst, mode = int(m.group(1)), m.group(2), m.group(3), m.group(4)
        a = IN_USE if a == IN_USE else int(a)
        if a == IN_USE and c != 262:
            raise Broken("%s: olt_reads key %r: in_use is a T-CONT (262) row" % (where, k))
        if "state" in v and "src" not in v:                         # the first form (ZTE, part ZL)
            if not first_src:
                raise Broken("%s: olt_reads %r carries a state and the document no olt_reads_src" % (where, k))
            src, tag = "%s (state: %s)" % (first_src, v["state"]), ""
        else:
            src, tag = v.get("src"), v.get("tag", "")
            if not src or not isinstance(src, str):
                raise Broken("%s: olt_reads %r has no src" % (where, k))
            if tag not in ("", "DATA", "INFERENCE"):
                raise Broken("%s: olt_reads %r: tag DATA or INFERENCE" % (where, k))
        up, get = v.get("upload", "unknown"), v.get("get", "unknown" if a != IN_USE else None)
        ups = up if isinstance(up, dict) else {inst: up}
        gets = get if isinstance(get, dict) else {inst: get}
        if set(ups) != set(gets) and isinstance(up, dict) and isinstance(get, dict):
            raise Broken("%s: olt_reads %r: its upload and get name different instances" % (where, k))
        for i in sorted(set(ups) | set(gets), key=lambda x: x or ""):
            u = ups.get(i, ups.get(inst)) if isinstance(up, dict) else up
            g = gets.get(i, gets.get(inst)) if isinstance(get, dict) else get
            if isinstance(up, dict) and inst is not None:
                raise Broken("%s: olt_reads %r: an instance key and an instance dict" % (where, k))
            ii = None if i is None else int(i, 16)
            check_value(where, k, u, g, a, read_upload)
            key = (c, a, ii, mode)
            if key in out:
                raise Broken("%s: olt_reads %r states (%s, %s, %s, %s) twice" % (where, k, c, a, i, mode))
            w = v.get("writer")
            if w is not None and not (isinstance(w, str) and w.strip()):
                raise Broken("%s: olt_reads %r: `writer` names the writer the firmware runs before the upload (a string)" % (where, k))
            out[key] = {"upload": u, "get": g, "src": src, "tag": tag, "note": v.get("note", ""), "writer": w}
    return out


def check_value(where, k, u, g, a, read_upload):
    if a == IN_USE:
        ok = u in ("none", "unknown") or (isinstance(u, str) and re.match(r"^0x[0-9a-f]{4}(,0x[0-9a-f]{4})*$", u))
        if not ok or g is not None:
            raise Broken("%s: olt_reads %r: in_use upload is none, unknown or 0x<id>[,0x<id>…], and no get" % (where, k))
        if read_upload and u != "unknown":
            raise Broken("%s: olt_reads %r: the reference is read for the upload side, never transcribed" % (where, k))
        return
    if not (isinstance(u, str) and (u in ("live", "per_unit", "unknown") or HEX.match(u))):
        raise Broken("%s: olt_reads %r: upload is hex, live, per_unit or unknown (got %r)" % (where, k, u))
    if not (isinstance(g, str) and (g in ("same", "live", "per_unit", "empty", "unknown") or HEX.match(g)
                                    or re.match(r"^result[0-9]$", g))):
        raise Broken("%s: olt_reads %r: get is hex, same, live, per_unit, empty, resultN or unknown (got %r)" % (where, k, g))
    if read_upload and HEX.match(u):
        raise Broken("%s: olt_reads %r: the reference is read for the upload side, never transcribed (upload %s)" % (where, k, u))


def merged(front, trans, where_f, where_t):
    """a front end's own olt_reads + the transcription; one key stated in both is refused, by name"""
    both = sorted(set(front) & set(trans), key=str)
    if both:
        c, a, i, m = both[0]
        raise Broken("%s and %s both state %d.%s%s%s (%d key(s) in both: one home per key)" % (
            where_f, where_t, c, a, "" if i is None else "@0x%04x" % i, "" if m is None else "/" + m, len(both)))
    out = dict(front)
    out.update(trans)
    return out


def stated(ors, c, a, i, mode):
    """the statement of (class, attr) at instance i in mode, most specific first; None"""
    for key in ((c, a, i, mode), (c, a, i, None), (c, a, None, mode), (c, a, None, None)):
        if key in ors:
            return ors[key]
    return None


def stated_modes(ors):
    return sorted({k[3] for k in ors if k[3]})


# ---------------------------------------------------------------------------------------------------------------- values
def values_of(recs, lay):
    """[(class, inst, mask, values | None)] -> {(class, inst): {attr: hex | None (unknown)}}"""
    sys_oad = sys.modules.get("oud_oad")
    out = collections.defaultdict(dict)
    for c, i, mk, v in recs:
        d = out[(c, i)]
        if v is None:
            for n in range(1, 17):
                if mk & (0x8000 >> (n - 1)):
                    d.setdefault(n, None)
            continue
        unk = getattr(v, "unknown", frozenset())
        sp = sys_oad.split_attrs(lay, c, mk, v) if sys_oad else None
        for n, b in sp or []:
            d[n] = None if (b is None or n in unk) else b.hex()
    return out


def in_use_of(vals):
    """the T-CONT ids whose uploaded Alloc-ID is not unassigned (sorted); None where a T-CONT's Alloc-ID is unknown"""
    out = []
    for (c, i), d in sorted(vals.items()):
        if c != 262 or 1 not in d:
            continue
        if d[1] is None:
            return None
        if int(d[1], 16) not in UNASSIGNED:
            out.append(i)
    return out


# ---------------------------------------------------------------------------------------------------------------- the EVIDENCE
# W1446 FT3 (the coordinator's ruling): ONE SOURCE FOR THE UPLOAD SIDE — the model's evidence marks, read by ONE reader
# (oem_upload_diff.evidence_marks: fixed / own / unread per attribute, its docstring names each family's form; the fixed-bytes
# measure is a view of the same reader). Here: which document a model's marks come from (its MIB text where the reference is
# kind text, else its EVIDENCE document), and the upload side from a statement and a mark. A hand statement in olt_reads stays
# for what the evidence cannot give; where both speak and disagree it is a CONFLICT, printed (BROKEN), never resolved silently. A
# statement with `writer` (the writer the firmware runs before the upload, e.g. a getter the upload calls over the text's byte:
# the S201 ANI-G 263.2, the GS01x0GH PPTP 11.7) wins over the evidence's byte, and is counted and printed as such.
MARK_KINDS = ("fixed", "own", "unread")


def evidence_marks(oud, ctx, tree, device, ref, mode, lay):
    """the model's upload marks (oud.evidence_marks) -> {"how", "inst", "cls"}; {"how": None, …} where it has none"""
    if ref.get("kind") == "text":
        return oud.evidence_marks(ctx, None, lay, mode, text=[ref["path"]] + ([ref["code"]] if ref.get("code") else []))
    rel = EVIDENCE.get(device)
    if not rel:
        return {"how": None, "inst": {}, "cls": {}}
    return oud.evidence_marks(ctx, "repo:" + os.path.join(A4, rel), lay, mode)


def mark_of(marks, c, i, a):
    """(kind, hex) of class.attribute at instance i, the instance's mark first; None"""
    m = marks["inst"].get((c, i), {}).get(a) if i is not None else None
    return m or marks["cls"].get(c, {}).get(a)


def upload_side(st, mark):
    """the OEM's upload side from the hand statement and the evidence's mark -> (value, tag, from, conflict | None): value hex |
    per_unit | live | unknown; from `evidence` | `statement`"""
    hand = st["upload"] if st else None
    tag = st["tag"] if st else ""
    if mark is None or mark[0] == "unread":
        return (hand or "unknown"), tag, "statement", None
    if st and st.get("writer") and hand not in (None, "unknown"):
        # (the statement records a WRITER the firmware runs before the upload — a getter the upload calls: the evidence's byte is
        #  what the firmware loads, the statement's what it uploads; printed as such, never silent)
        return hand, tag, "writer", None
    ev = mark[1] if mark[0] == "fixed" else "per_unit"
    if hand in (None, "unknown"):
        return ev, "DATA", "evidence", None
    if hand == ev or (mark[0] == "own" and hand in ("live", "per_unit")):
        return (hand if mark[0] == "own" else ev), "DATA", "evidence", None
    return hand, tag, "statement", "the statement uploads %s, the evidence %s" % (hand, ev if mark[0] == "fixed" else "the unit's own")


def picks(cls, ids, extra):
    """the instances of `cls` the feed probes, from our build's ids (sorted) — THE LIST's rule (module docstring)"""
    ids = sorted(ids)
    if not ids:
        return []
    if cls in ALL_OF:
        out = ids[:CAP]
    elif cls == 262:
        out = [ids[0], ids[1] if len(ids) > 1 else ids[0], ids[-1]]
    elif cls == 277:
        up = [x for x in ids if x & 0x8000]
        dn = [x for x in ids if not x & 0x8000]
        out = ([up[0], up[-1]] if up else []) + (dn[:1])
    elif cls == 278:
        out = [ids[0], ids[-1]]
    else:
        out = ids[:1]
    return sorted(set(out) | (set(extra) & set(ids)))


def gets_of(probe, lay):
    """{(class, inst): [attr]} -> [(class, inst, mask, [(attr, size)])], each Get's values within GET_ROOM bytes"""
    out = []
    for (c, i), attrs in sorted(probe.items()):
        grp, room = [], 0
        for a in sorted(attrs):
            sz = (lay.get(c) or {}).get(a)
            if not sz:
                continue
            if grp and room + sz > GET_ROOM:
                out.append((c, i, sum(0x8000 >> (n - 1) for n, _s in grp), grp))
                grp, room = [], 0
            grp.append((a, sz))
            room += sz
        if grp:
            out.append((c, i, sum(0x8000 >> (n - 1) for n, _s in grp), grp))
    return out


def decode_reply(hexs, grp, mask):
    """a Get answer (hex | None) -> ({attr: hex | "refused"}, why-broken | None)"""
    if not hexs:
        return {}, "no answer"
    b = bytes.fromhex(hexs)
    if len(b) < 11 or b[2] & 0x1f != 9:
        return {}, "not a Get answer"
    res, rmask = b[8], int.from_bytes(b[9:11], "big")
    if res not in (0, 9):
        # (a refusal is a value of its own — `result4` — compared only with an OEM stated to answer so: an unknown class the
        #  original lacks too; anywhere else it stays a Get not answered)
        return {a: "result%d" % res for a, _sz in grp}, None
    if res == 0 and rmask == 0:
        return {a: "empty" for a, _sz in grp}, None     # an EMPTY success: a value of its own (compared where the OEM's is stated)
    out, o = {}, 11
    for a, sz in grp:
        if rmask & (0x8000 >> (a - 1)):
            out[a] = b[o:o + sz].hex()
            o += sz
        elif res == 9:
            out[a] = "refused"
        else:
            return {}, "result 0 without attribute %d" % a
    return out, None


def side(oem, ours):
    """one side's comparison -> equal | DIFFERS | unknown (the OEM's value not stated) | unmeasured (ours could not be measured) |
    live | None (not compared on this side)"""
    if oem is None:
        return None
    if oem in ("live", "per_unit"):
        return "live"
    if oem == "unknown":
        return "unknown"
    if ours is None:
        return "unmeasured"
    return "equal" if oem == ours else "DIFFERS"


def verdict(sides):
    """the row's verdict; `unmeasured` reads unknown (unknown_why tells them apart)"""
    s = [x for x in sides if x]
    for v in ("DIFFERS", "unknown", "unmeasured", "equal", "live"):
        if v in s:
            return "unknown" if v == "unmeasured" else v
    return "unknown"


def unknown_why(sides):
    return "not stated" if "unknown" in sides or not [x for x in sides if x] else "not measured"


def shown(v, c, a, private_src=False):
    """a value as printed: identity per_unit; a recording's assigned Alloc-ID per_unit (privacy)"""
    if v is None:
        return "-"
    if (c, a) in IDENTITY and v not in ("live", "per_unit", "unknown", "same", "-"):
        return "per_unit"
    if private_src and (c, a) == (262, 1) and HEX.match(v or "") and int(v, 16) not in UNASSIGNED:
        return "per_unit"
    return v


# ---------------------------------------------------------------------------------------------------------------- one model
class Run:
    def __init__(self, tree, scratch, jobs, absent_ok):
        self.tree, self.scratch, self.jobs, self.absent_ok = tree, scratch, jobs, absent_ok
        oud = oud_mod()
        self.oud = oud
        try:
            self.ctx = oud.Ctx(tree, os.path.join(scratch, "oud"), jobs)
        except oud.Broken as e:
            raise Broken(str(e))
        big = self.ctx.cr.big_of(tree)
        self.cc = os.path.join(big, CC)
        self.xd = os.path.join(tree, XDIFF)
        self.xbin = os.path.join(tree, XDIFF_BIN)
        if not os.path.isfile(self.xbin):
            raise Broken("no %s (make -C omci-utils-ng omcid-xdiff-bin)" % XDIFF_BIN)
        if not os.path.isfile(self.cc):
            raise Broken("no cross compiler %s" % self.cc)

    def statements(self, device, read):
        """(the merged statements, where): the front end's own olt_reads (its evidence document, if any) + the transcription
        (required: tools/corpus/olt_reads/<device>.json)"""
        front, wf = {}, "-"
        rel = EVIDENCE.get(device)
        if rel:
            wf = os.path.join(A4, rel)
            try:
                doc = json.load(open(os.path.join(self.tree, wf), encoding="utf-8"))
            except (OSError, ValueError) as e:
                raise Broken("%s: its evidence document %s: %s" % (device, wf, e))
            front = parse_olt_reads(doc, wf, read_upload=read, required=False)
        wt = os.path.join(OLT_READS_DIR, device + ".json")
        try:
            doc = json.load(open(os.path.join(self.tree, wt), encoding="utf-8"))
        except (OSError, ValueError) as e:
            raise Broken("%s: its transcription %s: %s" % (device, wt, e))
        if doc.get("format") != "olt-reads-1" or doc.get("model") != device:
            raise Broken("%s: %s is not an olt-reads-1 document of this model" % (device, wt))
        trans = parse_olt_reads(doc, wt, read_upload=read)
        return merged(front, trans, wf, wt), (wt if not front else "%s + %s" % (wf, wt))

    def model(self, device):
        oud, ctx = self.oud, self.ctx
        if device not in ctx.refs:
            raise Broken("%s: no entry in oem_upload_refs.json" % device)
        ref = ctx.refs[device]
        read = ref["kind"] in READ_KINDS
        ors, where = self.statements(device, read)
        try:
            dev, m, builds = oud.plan(ctx, device)
            _d, _m, src_dev, src_model = oud.model_of(ctx, device)
        except oud.Broken as e:
            raise Broken(str(e))
        sp = (src_model.get("service_point") or {}).get("class")
        uni = "veip" if sp == 329 else "pptp"
        own = [b for b in builds if b[1] == uni]
        names = [b[2] for b in own]
        default = None
        if ref.get("modes"):
            default = ref["modes"][0]
        elif names != [None]:
            free = [b[2] for b in own if b[4] is None or b[4][0] is None]
            default = free[0] if free else names[0]
        want = [default] + [x for x in stated_modes(ors) if x != default]
        for x in want:
            if x not in names:
                raise Broken("%s: olt_reads names mode %s, the model's modes are %s" % (device, x, names))
        return {"device": device, "m": m, "src_model": src_model, "uni": uni, "ref": ref, "read": read, "ors": ors,
                "where": where, "builds": {b[2]: b for b in own}, "modes": want, "sp": sp}

    def measure(self, device):
        md = self.model(device)
        return [self.measure_mode(md, mode) for mode in md["modes"]]

    def measure_mode(self, md, mode):
        oud, ctx, device, uni = self.oud, self.ctx, md["device"], md["uni"]
        b = md["builds"][mode]
        label = b[0]
        onu = {"persona": device, "uni_type": uni}
        bn = oud.one_build(ctx, "dv %s %s" % (device, label), onu, b[4])
        if bn["rc"] != 0 or bn["persona"] != device or bn["mode"] != mode:
            raise Broken("%s %s: the build: rc %d, persona %s, mode %s (%s laid): %s" % (
                device, label, bn["rc"], bn["persona"], bn["mode"], mode, bn["err"]))
        lay = ctx.layout(device)
        ours_up = values_of(bn["records"], lay)
        res = {"device": device, "mode": mode, "label": label, "port": uni, "rows": [], "broken": [],
               "private": False, "oem_upload_from": "olt_reads (%s)" % md["where"]}
        oem_up = None
        if md["read"]:
            try:
                ref = oud.reference(ctx, device, md["m"], md["src_model"], b, onu)
            except oud.Absent as e:
                if not self.absent_ok:
                    raise Broken(str(e))
                res["absent"] = str(e)
                return res
            except oud.Broken as e:
                raise Broken(str(e))
            if ref.get("other_mode"):
                res["oem_upload_from"] = "unknown (the reference is of mode %s)" % "/".join(ref["other_mode"])
            else:
                oem_up = values_of(ref["records"], lay)
                res["private"] = bool(ref.get("private"))
                res["oem_upload_from"] = "the reference (%s, %s)" % (md["ref"]["kind"], md["ref"]["path"])
        ors = md["ors"]
        ids = collections.defaultdict(set)
        for c, i in ours_up:
            ids[c].add(i)
        oem_ids = collections.defaultdict(set)
        if oem_up is not None:
            for c, i in oem_up:
                oem_ids[c].add(i)
        # the in-use T-CONTs, both sides (the feed probes them)
        ours_use = in_use_of(ours_up)
        if oem_up is not None:
            oem_use = in_use_of(oem_up)
            oem_use_txt = "unknown" if oem_use is None else (",".join("0x%04x" % x for x in oem_use) or "none")
            use_src = res["oem_upload_from"]
        else:
            st = stated(ors, 262, IN_USE, None, mode)
            oem_use_txt = st["upload"] if st else "unknown"
            use_src = st["src"] if st else "-"
            oem_use = None if oem_use_txt in ("unknown",) else (
                [] if oem_use_txt == "none" else [int(x, 16) for x in oem_use_txt.split(",")])
        # the probes
        classes = sorted({c for c, *_r in DV})
        probe = {}
        named = collections.defaultdict(set)
        for (c, a, i, mm) in ors:
            if i is not None and (mm is None or mm == mode):
                named[c].add(i)
        for c in classes:
            attrs = dv_attrs(c, ors, md["src_model"])
            if not attrs:
                continue
            if c in PROBE_ALWAYS:
                ids[c] |= PROBE_ALWAYS[c]
            extra = set(named[c]) | (set(ours_use or []) | set(oem_use or []) if c == 262 else set())
            for i in sorted(named[c] - ids[c]):
                for a in attrs:
                    res["broken"].append("%d.%d@0x%04x: the statement names an instance the build lacks" % (c, a, i))
            for i in picks(c, ids[c], extra):
                probe[(c, i)] = attrs
        # (a Get asks only what the model uploads at that instance: an attribute its class does not present answers the whole
        #  Get with a parameter error — result 3, the G-010G-D's cardholder — and is compared on the upload side alone)
        glay = {c: dict(v) for c, v in lay.items()}
        for (c, a), sz in TABLE.items():
            glay.setdefault(c, {})[a] = sz
        feed = gets_of({k: [a for a in v if a in ours_up.get(k, {}) or (k[0], a) in TABLE] for k, v in probe.items()}, glay)
        # (W1446 FT3: the upload side READ from the model's evidence where it marks it — evidence_marks; a recording's model reads
        #  its recording, and keeps its evidence for a LIVE row whose upload side is a constant on the original, FT2)
        try:
            marks = evidence_marks(oud, ctx, self.tree, device, md["ref"], mode, lay)
        except (oud.Broken, KeyError, ValueError, IndexError) as e:
            raise Broken("%s: its evidence's upload marks: %s" % (device, e))
        if marks["how"]:
            res["evidence_marks"] = marks["how"]
        got, why = self.replay(md, mode, b, feed)
        for (c, i), attrs in sorted(probe.items()):
            for a in attrs:
                st = stated(ors, c, a, i, mode)
                if oem_up is not None and not (c == 131):
                    if (c, i) in oem_up:
                        ou = oem_up[(c, i)].get(a, "absent") if a in oem_up[(c, i)] else "absent"
                        ou = "unknown" if ou is None else ou
                    else:
                        ou = "n/a"
                    if st and st["upload"] in ("live", "per_unit"):
                        ou = st["upload"]
                    if res["private"] and (c, a) == (262, 1) and HEX.match(ou or "") and int(ou, 16) not in UNASSIGNED:
                        ou = "per_unit"
                    src = res["oem_upload_from"] + ((" · Get: " + st["src"]) if st else "")
                    conflict, frm, etag = None, "reference", None
                else:
                    ou, etag, frm, conflict = upload_side(st, mark_of(marks, c, i, a))
                    src = st["src"] if st else "-"
                    if frm == "evidence":
                        src = "the evidence (%s, %s)" % (marks["how"], EVIDENCE.get(device) or md["ref"]["path"]) + (
                            (" · Get: " + st["src"]) if st else "")
                og = (st["get"] if st else "unknown")
                if og == "same":
                    og = ou if ou not in ("absent", "n/a") else "unknown"
                if (c, a) in RULED and not st:
                    ou, og, src = RULED[(c, a)], RULED[(c, a)], RULED_SRC
                live = is_live(c, a)
                if live:
                    # (W1446 FT2: a LIVE row is checked per side — "ours answers from the unit, not a model constant"; its UPLOAD
                    #  side may be a constant where the original's upload code fixes it and its statement says so: then compared)
                    up_fixed = bool(st and HEX.match(st["upload"] or "")) and oem_up is None
                    em = mark_of(marks, c, i, a)
                    ev_fixed = em[1] if em and em[0] == "fixed" else None
                    if ev_fixed is not None and frm != "writer":   # (a recording's model: the evidence marks the byte a code
                        # constant of the upload; a statement's WRITER wins here as in upload_side — W1446 T6: 11.6 on a MIB text)
                        up_fixed, ou = True, ev_fixed
                    get_fixed = bool(st and HEX.match(st["get"] or ""))
                    if not up_fixed:
                        ou = "live"
                    if not get_fixed:
                        og = "live"
                    src = (src if (up_fixed or get_fixed or frm == "writer") else LIVE_SRC)
                if (c, a) in TABLE:
                    ou = None
                tag = etag if frm == "evidence" else (st["tag"] if st else "")
                uu = ours_up.get((c, i), {}).get(a)
                uu = "absent" if uu is None and a not in ours_up.get((c, i), {}) else uu
                gk = got.get((c, i), {})
                ug = gk.get(a)
                row = {"me": c, "attr": a, "inst": i, "name": NAMES[(c, a)], "oem_upload": ou, "oem_get": og,
                       "ours_upload": uu, "ours_get": ug, "src": src, "tag": tag}
                asked = a in ours_up.get((c, i), {}) or (c, a) in TABLE
                sides = [side(ou, uu if uu != "absent" else "absent"),
                         side(og if og not in (None, "n/a") else "unknown", ug if asked else None)]
                row["sides"] = sides
                if live:
                    lv = live_sides(md["src_model"], c, a, i, ou, og, uu, ug if asked else None)
                    row["sides"] = lv["sides"]
                    row["verdict"] = verdict(lv["sides"])
                    if lv["why"]:
                        row["why"] = lv["why"]
                elif conflict and not live:
                    row["verdict"] = "BROKEN"
                    row["why"] = "CONFLICT: " + conflict
                elif ug and ug.startswith("result") and og != ug:
                    row["verdict"] = "BROKEN"
                    row["why"] = "Get: %s, and the OEM is not stated to answer so" % ug
                elif (c, i) in why and asked:
                    row["verdict"] = "BROKEN"
                    row["why"] = why[(c, i)]
                elif ug == "empty" and og != "empty":
                    # (an empty success compares only with an OEM stated to answer empty — S4D §2: the household's dispatcher;
                    #  anywhere else it is a Get not answered)
                    row["verdict"] = "BROKEN"
                    row["why"] = "Get: result 0 with no attribute, and the OEM is not stated to answer empty"
                elif ou == "n/a":
                    row["verdict"] = "n/a"
                else:
                    row["verdict"] = verdict(sides)
                    if row["verdict"] == "unknown":
                        row["unknown_why"] = unknown_why(sides)
                res["rows"].append(row)
        # stated classes the build has no instance of: n/a
        for (c, a, i, mm) in sorted(ors, key=lambda k: (k[0], str(k[1]), k[2] or -1, k[3] or "")):
            if a == IN_USE or (mm and mm != mode) or ids[c] or i is not None:
                continue
            if any(r["me"] == c and r["attr"] == a for r in res["rows"]):
                continue
            st = ors[(c, a, i, mm)]
            res["rows"].append({"me": c, "attr": a, "inst": None, "name": NAMES.get((c, a), "?"), "oem_upload": st["upload"],
                                "oem_get": st["get"], "ours_upload": None, "ours_get": None, "src": st["src"],
                                "tag": st["tag"], "verdict": "n/a"})
        ours_use_txt = "unknown" if ours_use is None else (",".join("0x%04x" % x for x in ours_use) or "none")
        if oem_use_txt == "unknown":
            uv = "unknown"
        else:
            uv = "equal" if set(oem_use or []) == set(ours_use or []) else "DIFFERS"
        res["rows"].append({"me": 262, "attr": IN_USE, "inst": None, "name": "T-CONTs IN USE at upload",
                            "oem_upload": oem_use_txt, "oem_get": None, "ours_upload": ours_use_txt, "ours_get": None,
                            "src": use_src, "tag": "", "verdict": uv, "unknown_why": "not stated" if uv == "unknown" else None})
        for r in res["rows"]:
            if r["verdict"] == "BROKEN":
                res["broken"].append("%s: %s" % (rowname(r), r.get("why")))
        return res

    def replay(self, md, mode, b, feed):
        """the Gets replayed into OUR omcid -> ({(class, inst): {attr: hex | refused}}, {(class, inst): why BROKEN})"""
        device, uni = md["device"], md["uni"]
        tag = "%s_%s" % (device, mode or "-")
        work = os.path.join(self.scratch, "xw_" + tag)
        hf = os.path.join(self.scratch, "feed_%s.txt" % tag)
        lines, tci, frames = [], 0x7001, {}
        olt = b[4]
        if olt is not None and olt[0] is not None:
            lines.append("0x7000 15 2 0x0000  # MIB reset")
            lines.append("0x6fff 8 131 0x0000 a000%s%s  # OLT-G 1 / 3: mode %s" % (olt[0].encode("ascii").hex(), olt[1].hex(),
                                                                                  mode))
            lines.append("pause 5  # the mode's MIB rebuild (the first Get after it went unanswered without a pause: W1443 DVT)")
        for c, i, mask, grp in feed:
            lines.append("0x%04x 9 %d 0x%04x %04x" % (tci, c, i, mask))
            frames[tci] = (c, i, mask, grp)
            tci += 1
        with open(hf, "w") as f:
            f.write("# decision_values.py: %s mode %s port %s\n" % (device, mode, uni) + "\n".join(lines) + "\n")
        out = os.path.join(self.scratch, "xd_%s.json" % tag)
        av = [sys.executable, "-I", self.xd, "--stock2", self.ctx.s2, "--cc", self.cc, "--hand-file", hf, "--ours", self.xbin,
              "--ours-argv", "none", "--uci", "persona=%s" % device, "--uci", "uni_type=%s" % uni,
              "--library", os.path.join(self.ctx.libdir, "personas.json"), "--json", out, "--work", work]
        if uni == "veip":
            av += ["--mib-file", os.path.join(self.tree, VEIP_TEMPLATE)]
        r = subprocess.run(av, capture_output=True, text=True, cwd=self.tree)
        log = os.path.join(self.scratch, "xd_%s.log" % tag)
        with open(log, "w") as f:
            f.write(r.stdout + r.stderr)
        try:
            if r.returncode not in (0, 1):
                raise Broken("%s mode %s: the Get replay ended rc %d (%s)" % (device, mode, r.returncode,
                                                                              (r.stdout + r.stderr).strip()[-300:]))
            try:
                d = json.load(open(out))
                pj = json.load(open(os.path.join(work, "ours", "var", "run", "omci-ng", "persona.json")))
            except (OSError, ValueError) as e:
                raise Broken("%s mode %s: the Get replay left no result: %s" % (device, mode, e))
            p = pj.get("persona") or {}
            got_mode = (p.get("mode") or {}).get("name") if isinstance(p.get("mode"), dict) else p.get("mode")
            if p.get("name") != device or got_mode != mode:
                raise Broken("%s mode %s: the replay put persona %s, mode %s in force (the VEIP models take theirs only with "
                             "the VEIP template)" % (device, mode, p.get("name"), got_mode))
            got, why = {}, {}
            replies = {int(f["tci"]): f.get("reply_ours") for f in (d.get("xdiff") or {}).get("frames") or []}
            for t, (c, i, mask, grp) in frames.items():
                vals, bad = decode_reply(replies.get(t), grp, mask)
                if bad:
                    why[(c, i)] = "Get mask %04x: %s" % (mask, bad)
                else:
                    got.setdefault((c, i), {}).update(vals)
            return got, why
        finally:
            shutil.rmtree(work, ignore_errors=True)


def rowname(r):
    a = r["attr"]
    return "%d.%s%s" % (r["me"], a, "" if r["inst"] is None else "@0x%04x" % r["inst"])


# ---------------------------------------------------------------------------------------------------------------- the lines
COUNTED = ("DIFFERS", "unknown", "equal", "live", "n/a", "BROKEN")


def counts(res):
    c = collections.Counter(r["verdict"] for r in res["rows"])
    c["BROKEN"] = len(set(res["broken"]))
    return {k: c.get(k, 0) for k in COUNTED}


def key_of(res):
    return res["device"] + (":" + res["mode"] if res["mode"] else "")


def table(res, only=None):
    pv = res.get("private")
    out = ["%s (%s, %s; OEM upload from %s)" % (key_of(res), res["label"], res["port"], res["oem_upload_from"]),
           "  attribute | OEM upload | OEM Get | ours upload | ours Get | verdict | source"]
    for r in res["rows"]:
        if only and r["verdict"] not in only:
            continue
        c, a = r["me"], r["attr"]
        src = r["src"] if len(r["src"]) <= 140 else r["src"][:137] + "..."
        src += (" [%s]" % r["tag"] if r.get("tag") else "")
        out.append("  %s %s | %s | %s | %s | %s | %s%s | %s" % (
            rowname(r), r["name"], shown(r["oem_upload"], c, a, pv), shown(r["oem_get"], c, a, pv),
            shown(r["ours_upload"], c, a), shown(r["ours_get"], c, a), r["verdict"],
            (" (" + r["why"] + ")") if r.get("why") else "", src))
    for b in sorted(set(res["broken"])):
        if not any(b.startswith(rowname(r)) for r in res["rows"] if r["verdict"] == "BROKEN"):
            out.append("  BROKEN %s" % b)
    return out


# the attributes an OLT most plausibly decides on (REL/r690 DV.md): a model's summary names those still unknown
DECIDING = ((256, 4), (257, 6), (257, 7), (257, 9), (263, 2), (262, IN_USE))


def still_unknown(res):
    out = []
    for c, a in DECIDING:
        if any(r["me"] == c and r["attr"] == a and r["verdict"] == "unknown" for r in res["rows"]):
            out.append("%d.%s" % (c, a))
    return out


def summary_line(res):
    if res.get("absent"):
        return "%s: ABSENT — %s" % (key_of(res), res["absent"])
    c = counts(res)
    per = []
    for n, what in ((0, "upload"), (1, "Get")):
        sc = collections.Counter({"unmeasured": "unknown"}.get(x, x) for x in
                                 ((r.get("sides") or [None, None])[n] for r in res["rows"] if r["verdict"] not in ("n/a", "BROKEN")))
        per.append("%s equal %d / DIFFERS %d / unknown %d" % (what, sc["equal"], sc["DIFFERS"], sc["unknown"]))
    why = collections.Counter(r.get("unknown_why") for r in res["rows"] if r["verdict"] == "unknown")
    split = " (the OEM's not stated %d · ours not measured %d)" % (why["not stated"], why["not measured"]) \
        if why["not measured"] else " (the OEM's not stated)" if why["not stated"] else ""
    return "%s: DIFFERS %d · unknown %d%s · equal %d · live %d · n/a %d%s (by side: %s) · an OLT decides on, still unknown: %s" % (
        key_of(res), c["DIFFERS"], c["unknown"], split, c["equal"], c["live"], c["n/a"],
        " · BROKEN %d" % c["BROKEN"] if c["BROKEN"] else "", "; ".join(per), ", ".join(still_unknown(res)) or "none")


def numbers(results):
    out = {}
    for res in results:
        if res.get("absent"):
            continue
        c = counts(res)
        for k in ("DIFFERS", "unknown", "BROKEN"):
            if c[k]:
                out["%s %s" % (key_of(res), k)] = c[k]
    return out


def register_check(reg, got, carried=()):
    """-> [(verdict, key, registered, measured)]; GROWN / NEW fail, LOWER / STALE are reported"""
    out = []
    for k in sorted(set(reg) | set(got)):
        if k.split(" ")[0].split(":")[0] in carried:
            continue
        a, b = reg.get(k), got.get(k, 0)
        if a is None:
            out.append(("NEW", k, None, b))
        elif b > a:
            out.append(("GROWN", k, a, b))
        elif b < a:
            out.append(("LOWER" if b else "STALE", k, a, b))
    return out


def jsonable(res):
    pv = res.get("private")
    rows = []
    for r in res["rows"]:
        c, a = r["me"], r["attr"]
        rows.append(dict(r, oem_upload=shown(r["oem_upload"], c, a, pv), oem_get=shown(r["oem_get"], c, a, pv),
                         ours_upload=shown(r["ours_upload"], c, a), ours_get=shown(r["ours_get"], c, a)))
    return dict({k: v for k, v in res.items() if k != "rows"}, rows=rows, counts=counts(res) if not res.get("absent") else None)


# ---------------------------------------------------------------------------------------------------------------- selftest
def selftest():
    fails = []

    def check(what, got, want):
        ok = got == want
        print("%s %s" % ("ok  " if ok else "FAIL", what))
        if not ok:
            fails.append("%s: %r, expected %r" % (what, got, want))

    def refused(what, doc, read=False):
        try:
            parse_olt_reads(doc, "synthetic", read_upload=read)
            check(what, "accepted", "BROKEN")
        except Broken:
            check(what, "BROKEN", "BROKEN")
    doc = {"olt_reads": {"257.7": {"upload": "08", "get": "00", "src": "s §1", "tag": "DATA"},
                         "262.1@0x8000": {"upload": "per_unit", "get": "same", "src": "s §2"},
                         "262.1": {"upload": "00ff", "get": "same", "src": "s §2"},
                         "262.3/huawei": {"upload": "02", "get": "same", "src": "s §3"},
                         "262.3": {"upload": "01", "get": "same", "src": "s §3"},
                         "262.in_use": {"upload": "0x8000", "src": "s §2"}}}
    o = parse_olt_reads(doc, "synthetic")
    check("a statement at an instance wins over the class's", stated(o, 262, 1, 0x8000, None)["upload"], "per_unit")
    check("the class's statement holds at another instance", stated(o, 262, 1, 0x8001, None)["upload"], "00ff")
    check("a mode's statement wins in that mode, the plain one elsewhere",
          (stated(o, 262, 3, 0x8001, "huawei")["upload"], stated(o, 262, 3, 0x8001, "dasan")["upload"]), ("02", "01"))
    check("the modes an olt_reads names", stated_modes(o), ["huawei"])
    zl = {"olt_reads_src": "ZL §1", "olt_reads": {"5.1": {"upload": {"0x0101": "2f", "0x0180": "f8"},
                                                           "get": {"0x0101": "2f", "0x0180": "f8"}, "state": "K"},
                                                   "257.6": {"upload": "0078", "get": "0078", "state": "K"}}}
    # (W1446 FT3: the upload side from the evidence's mark and the hand statement)
    sd = {"upload": "unknown", "get": "unknown", "src": "s", "tag": "INFERENCE"}
    check("FT3: the evidence's fixed byte fills an unstated upload side, as DATA",
          upload_side(None, ("fixed", "08"))[:3], ("08", "DATA", "evidence"))
    check("FT3: an attribute the evidence did not read keeps the statement", upload_side(dict(sd, upload="07"), ("unread", None))[:3],
          ("07", "INFERENCE", "statement"))
    check("FT3: a statement the evidence confirms reads DATA from the evidence",
          upload_side(dict(sd, upload="08"), ("fixed", "08"))[:3], ("08", "DATA", "evidence"))
    check("FT3: identity / live / run-time marked by the evidence is the unit's own, never unknown",
          upload_side(None, ("own", None))[0], "per_unit")
    check("FT3: a statement the evidence contradicts is a CONFLICT, never resolved silently",
          upload_side(dict(sd, upload="001f"), ("fixed", "0008"))[3] is not None, True)
    check("FT3: a statement that records the writer before the upload wins, as such",
          upload_side(dict(sd, upload="001f", writer="a getter"), ("fixed", "0008"))[2:], ("writer", None))
    oud = oud_mod()
    check("FT3: a text line read as the loader reads it (strings padded, a number by its radix, past the last token unread)",
          ([(c, i, t) for c, i, t in oud.text_lines("# x\n256 0 HWTC 'A b'\\0 010\n[mode huawei]\n2 0 1\n", None)],
           oud.text_value("HWTC", 4), oud.text_value("A\\sb\\0", 4), oud.text_value("010", 1), oud.text_value("0x007f", 2)),
          ([(256, 0, ["HWTC", "A b\\0", "010"])], "48575443", "41206200", "08", "007f"))
    z = parse_olt_reads(zl, "synthetic")
    check("the ZTE first form: an instance dict, the document's src", (stated(z, 5, 1, 0x0180, None)["upload"],
                                                                       "ZL §1" in stated(z, 257, 6, 0, None)["src"]), ("f8", True))
    refused("a document without olt_reads is BROKEN", {})
    refused("a key out of grammar is BROKEN", {"olt_reads": {"257.x": {"upload": "01", "src": "s"}}})
    refused("a statement without src is BROKEN", {"olt_reads": {"257.7": {"upload": "08"}}})
    refused("an odd hex value is BROKEN", {"olt_reads": {"257.7": {"upload": "8", "src": "s"}}})
    refused("a transcribed upload where the reference is read is BROKEN",
            {"olt_reads": {"257.7": {"upload": "08", "get": "same", "src": "s"}}}, read=True)
    refused("in_use on a class other than 262 is BROKEN", {"olt_reads": {"263.in_use": {"upload": "none", "src": "s"}}})
    check("a front end's document without the member states nothing (its own olt_reads is optional)",
          parse_olt_reads({}, "synthetic", required=False), {})
    try:
        merged(parse_olt_reads(zl, "front"), parse_olt_reads({"olt_reads": {"257.6": {"upload": "0078", "src": "t"}}}, "t"),
               "front", "trans")
        check("a key stated by the front end AND the transcription is refused", "accepted", "BROKEN")
    except Broken as e:
        check("a key stated by the front end AND the transcription is refused, by name", ("BROKEN", "257.6" in str(e)),
              ("BROKEN", True))
    check("the two homes merge where their keys differ",
          len(merged(parse_olt_reads(zl, "front"), parse_olt_reads(doc, "t"), "front", "t")), len(z) + len(o))
    # sides and verdicts
    check("equal both sides", verdict([side("08", "08"), side("00", "00")]), "equal")
    check("an upload equal and a Get that differs reads DIFFERS (the household's 257.7)",
          verdict([side("08", "08"), side("00", "08")]), "DIFFERS")
    check("an OEM side not stated reads unknown, never equal", verdict([side("unknown", "01"), side("unknown", "01")]), "unknown")
    check("a live OEM side is not compared", verdict([side("live", "03"), side("live", "00")]), "live")
    check("an OEM that answers a Get EMPTY and ours empty: equal; ours with values: DIFFERS",
          (side("empty", "empty"), side("empty", "0001")), ("equal", "DIFFERS"))
    sd = [side("01", "01"), side("01", None)]
    check("ours not measured reads unknown, apart from the OEM's not stated", (verdict(sd), unknown_why(sd),
                                                                              unknown_why([side("unknown", "01")])),
          ("unknown", "not measured", "not stated"))
    check("an attribute the OEM uploads and we do not reads DIFFERS", verdict([side("05ee", "absent")]), "DIFFERS")
    # the Get answers
    lay = {262: {1: 2, 2: 1, 3: 1}, 257: {n: 2 if n in (6, 9) else 1 for n in range(1, 15)}}
    feed = gets_of({(262, 0x8000): [1, 2, 3], (257, 0): [4, 5, 6, 7, 8, 9, 12, 13]}, lay)
    check("the Gets: one per instance while the values fit 25 bytes", [(c, i, "%04x" % m) for c, i, m, _g in feed],
          [(257, 0, "1f98"), (262, 0x8000, "e000")])
    big = gets_of({(6, 0x101): list(range(1, 15))}, {6: {n: 8 for n in range(1, 15)}})
    check("a Get whose values pass 25 bytes is split", all(sum(s for _a, s in g) <= GET_ROOM for _c, _i, _m, g in big)
          and len(big) == 5, True)
    rep = "7001290a01068000" + "00" + "e000" + "00ff0101" + "00" * 25
    v, bad = decode_reply(rep[:80], [(1, 2), (2, 1), (3, 1)], 0xe000)
    check("a Get answer decoded per attribute", (v, bad), ({1: "00ff", 2: "01", 3: "01"}, None))
    v, bad = decode_reply("7001290a01068008" + "00" + "0000" + "00" * 29, [(1, 2), (2, 1), (3, 1)], 0xe000)
    check("a result-0 answer with NO attribute is the empty success (a value compared only with an OEM stated empty)",
          (v, bad), ({1: "empty", 2: "empty", 3: "empty"}, None))
    v, bad = decode_reply("7001290a01068008" + "00" + "c000" + "00ff01" + "00" * 26, [(1, 2), (2, 1), (3, 1)], 0xe000)
    check("a result-0 answer without one of the attributes asked is BROKEN, never a value", bad is not None, True)
    v, bad = decode_reply("7001290a01068008" + "05" + "0000" + "00" * 29, [(1, 2)], 0x8000)
    check("a result-5 answer is the value result5 (BROKEN unless the OEM is stated to answer so)", (v, bad), ({1: "result5"}, None))
    v, bad = decode_reply(None, [(1, 2)], 0x8000)
    check("no answer is BROKEN", bad, "no answer")
    v, bad = decode_reply("7001290a01068000" + "09" + "c000" + "00ff01" + "00" * 26, [(1, 2), (2, 1), (3, 1)], 0xe000)
    check("a result-9 answer: the attribute it did not give reads refused", v, {1: "00ff", 2: "01", 3: "refused"})
    # the in-use T-CONTs, the probes
    vals = {(262, 0x8000): {1: "0001"}, (262, 0x8001): {1: "00ff"}, (262, 0x8002): {1: "ffff"}}
    check("in use: the T-CONTs whose Alloc-ID is not unassigned", in_use_of(vals), [0x8000])
    check("in use: a T-CONT's unknown Alloc-ID makes it unknown", in_use_of({**vals, (262, 0x8003): {1: None}}), None)
    check("probes: first, second and last T-CONT plus the named",
          picks(262, range(0x8000, 0x8010), {0x8009}), [0x8000, 0x8001, 0x8009, 0x800f])
    check("probes: first and last upstream and first downstream queue",
          picks(277, [0x0000, 0x0001, 0x8000, 0x8001, 0x803f], set()), [0x0000, 0x8000, 0x803f])
    # privacy
    check("a recording's assigned Alloc-ID prints per_unit", shown("0123", 262, 1, True), "per_unit")
    check("an unassigned one prints as it is", shown("00ff", 262, 1, True), "00ff")
    check("7.1 prints per_unit", shown("3130", 7, 1), "per_unit")
    # W1446 RM §2: the conditions and the LIVE check
    sm = {"mib": {"classes": [{"class": 263, "ids": [32769], "values": {"10": "00"}}, {"class": 350, "ids": [0]}]}}
    check("a LIVE row stated by the model's own row is caught (it would freeze a live value); not stated, it is not",
          (row_states(sm, 263, 10, 32769), row_states(sm, 263, 14, 32769), is_live(263, 10), is_live(263, 2)),
          (True, False, True, False))
    check("a `model` attribute applies only where the model's rows state the class",
          (350 in [c for c in (350,) if 7 in dv_attrs(c, {}, sm)], 7 in dv_attrs(350, {}, {"mib": {"classes": []}})),
          (True, False))
    check("287.1 is a table attribute, probed at #0", ((287, 1) in TABLE, PROBE_ALWAYS.get(287)), (True, {0}))
    # the register
    reg = {"a DIFFERS": 2, "a unknown": 5}
    got = {"a DIFFERS": 3, "a unknown": 4, "b DIFFERS": 1}
    bad = register_check(reg, got)
    check("the register: a grown and a new count fail, a lower one is reported",
          sorted((v, k) for v, k, _a, _b in bad), [("GROWN", "a DIFFERS"), ("LOWER", "a unknown"), ("NEW", "b DIFFERS")])
    check("the register: a carried (absent) device is not judged", register_check(reg, {}, carried=("a",)), [])
    print("selftest: %s" % ("PASS" if not fails else "FAIL (%d)" % len(fails)))
    return 0 if not fails else 1


# ---------------------------------------------------------------------------------------------------------------- main
def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0], formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("device", nargs="?")
    ap.add_argument("--all", action="store_true")
    ap.add_argument("--tree", default=TREE)
    ap.add_argument("--json")
    ap.add_argument("--jobs", type=int, default=2)
    ap.add_argument("--register")
    ap.add_argument("--write-register", action="store_true")
    ap.add_argument("--absent-ok", action="store_true")
    ap.add_argument("--scratch")
    ap.add_argument("--selftest", action="store_true")
    ap.add_argument("-v", action="store_true")
    try:
        a = ap.parse_args(argv)
    except SystemExit as e:
        return 3 if e.code else 0
    if a.selftest:
        if a.device or a.all:
            print("decision_values: --selftest alone", file=sys.stderr)
            return 3
        return selftest()
    if bool(a.device) == bool(a.all) or ((a.write_register or a.register) and not a.all) or a.jobs < 1:
        print("decision_values: one DEVICE or --all (--register / --write-register with --all only)", file=sys.stderr)
        return 3
    tree = os.path.abspath(a.tree)
    scratch = a.scratch or tempfile.mkdtemp(prefix="dvt.", dir=os.environ.get("TMPDIR"))
    os.makedirs(scratch, exist_ok=True)
    results, broken = [], []
    try:
        run = Run(tree, scratch, a.jobs, a.absent_ok)
        names = run.oud.shipped(run.ctx)
        have = {f[:-5] for f in os.listdir(os.path.join(tree, OLT_READS_DIR)) if f.endswith(".json")}
        missing, stray = sorted(set(names) - have), sorted((have | set(EVIDENCE)) - set(names))
        if missing or stray:
            raise Broken("%s: no transcription for %s; a transcription or EVIDENCE entry naming no shipped device: %s" % (
                OLT_READS_DIR, ", ".join(missing) or "-", ", ".join(stray) or "-"))
        devices = names if a.all else [a.device]
        if a.device and a.device not in names:
            raise Broken("%s is no shipped device" % a.device)

        def job(d):
            try:
                return run.measure(d), None
            except (Broken, run.oud.Broken) as e:
                return [], "%s: %s" % (d, e)
        with concurrent.futures.ThreadPoolExecutor(a.jobs) as ex:
            for d, (rs, err) in zip(devices, ex.map(job, devices)):
                results += rs
                if err:
                    broken.append(err)
    except Broken as e:
        print("decision_values: BROKEN PROBE — %s" % e)
        return 2
    finally:
        if not a.scratch:
            shutil.rmtree(scratch, ignore_errors=True)
    single = not a.all
    for res in results:
        if res.get("absent"):
            print(summary_line(res))
            continue
        if single or a.v:
            for ln in table(res):
                print(ln)
        else:
            sel = table(res, only=("DIFFERS", "BROKEN"))
            if len(sel) > 2:
                for ln in sel:
                    print(ln)
        print("summary " + summary_line(res))
    for b in broken:
        print("BROKEN PROBE — %s" % b)
    rc = 0
    doc = {"format": 1, "results": [jsonable(r) for r in results], "broken": broken}
    if a.all:
        ranked = sorted((r for r in results if not r.get("absent")),
                        key=lambda r: (-counts(r)["DIFFERS"], -counts(r)["unknown"], key_of(r)))
        print("ranked by DIFFERS then unknown:")
        for r in ranked:
            c = counts(r)
            print("  %-34s DIFFERS %3d · unknown %3d · equal %3d%s · still unknown: %s" % (
                key_of(r), c["DIFFERS"], c["unknown"], c["equal"], " · BROKEN %d" % c["BROKEN"] if c["BROKEN"] else "",
                ", ".join(still_unknown(r)) or "none"))
        regp = a.register or os.path.join(tree, "omci-utils-ng", "tools", "corpus", REGISTER)
        got = numbers(results)
        absent = sorted({r["device"] for r in results if r.get("absent")})
        if a.write_register:
            if absent or broken:
                print("decision_values: --write-register refused: a model is absent or could not be evaluated")
                return 2
            with open(regp + ".tmp", "w", encoding="utf-8") as f:
                json.dump({"format": 1, "about": "W1443 part DVT: the ratchet register of decision_values.py --all (written by "
                           "--write-register, never by hand): per model (and mode) the number of decision-value rows that "
                           "DIFFER from the OEM's, that are unknown, and that are BROKEN (a probe that cannot measure: a "
                           "debt row, its cause printed at every run). A count may not grow; a lower one is locked in by "
                           "writing the register.", "rows": dict(sorted(got.items()))}, f, indent=1)
                f.write("\n")
            os.replace(regp + ".tmp", regp)
            print("register: %d rows written to %s" % (len(got), regp))
        else:
            try:
                reg = json.load(open(regp, encoding="utf-8")).get("rows") or {}
            except (OSError, ValueError) as e:
                print("decision_values: BROKEN PROBE — the register %s: %s" % (regp, e))
                return 2
            bad = register_check(reg, got, set(absent))
            for v, k, was, now in bad:
                print("register %s: %s — registered %s, measured %s" % (v, k, was, now))
            fail = [x for x in bad if x[0] in ("GROWN", "NEW")]
            print("register: %s (%d rows, %d measured non-zero)" % ("HOLDS" if not fail else "FAIL", len(reg), len(got)))
            rc = 1 if fail else 0
    else:
        rc = 1 if any(counts(r)["DIFFERS"] for r in results if not r.get("absent")) else 0
    if a.json:
        with open(a.json, "w", encoding="utf-8") as f:
            json.dump(doc, f, indent=1)
    if broken or (not a.all and any(counts(r)["BROKEN"] for r in results if not r.get("absent"))):
        print("decision_values: BROKEN PROBE (see above)")
        return 2
    absent = sorted({r["device"] for r in results if r.get("absent")})
    if absent and not a.absent_ok:
        return 2
    return rc


if __name__ == "__main__":
    sys.exit(main())
