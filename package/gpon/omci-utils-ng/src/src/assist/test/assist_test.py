#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""assist_test.py — tests of the Connection Assistant (P3, TASKS #486): diagnose.uc, fixes.uc and the omci_assist CLI,
run by the TARGET's ucode under qemu (qemu-mips-static -cpu 34Kf -L <rootfs>, as port_scoping/scripts/luci_rules_check.py
runs luci.gpon).

  refusals    (W_sn_same) every refusal carries its reason, read from the SOURCES: each object literal whose `ok` is not the
              literal true has a non-empty `error`, each refuse() call passes a reason; its control is a snippet with known
              answers. The run-time half: every result jcli sees in group fixes with ok other than true must carry a non-empty
              string `error` (refusal_runtime_check). Group fixes also pins W_sn_same's `unchanged`: a value equal to the stored
              one is a success, nothing written, recorded or counted.
  scenarios   one sandbox document set per stage code and finding (FIXTURES below: every document is the base set with
              the scenario's edits — omcid's Service Map among them since TASKS #672), diagnosed in ONE ucode process
              (diag_driver.uc). Each scenario asserts its stage states/codes and its finding ids, then the whole assist.json
              against test/golden/<name>.json.
  text        every English sentence of every scenario (stage text, finding text/detail, evidence text) against the
              wording standard: <= 20 words per sentence, no hex, no ME numbers, no GPON jargon.
  cli         the text report and --json of `omci_assist` on one scenario; `explain`; --service-map; usage errors (rc 2).
  robust      every field of every input replaced by junk of another type (the live documents, the Service Map and the GEM
              map too): never an exception.
  fixes       apply/undo round trips in a sandbox root (the image's ubusd with fake_bus_srv.uc's procd / omci_ngd objects, an
              omcid stand-in named by omcid.json, a recorder for logger / config_onu, whose key_check runs OUR omng's — the option
              validator, W1026): UCI round trip, the asks (identity,
              serial, password, LOID), the tier-2 attempt counter (warn at 2, refuse at 3 within 24 h, --i-understand, old
              and future attempts), value validation, changed-since, credentials never printed.
  trace       omci_trace --assist (trace_norm in C) against diagnose.uc's trace_norm on every tester recording (trace_equiv).
  replay      r582's three recorded runs, tick by tick: the registered stage's verdict pinned (W722).
  w1071       real corpus runs of OUR omcid (fixtures/w1071_<name>.json, written by fixtures/w1071_extract.py from a corpus run);
              W1180: the unit's own documents of anime4000's r679 ISP line (fixtures/w1180_anime4000_isp.json, written by
              fixtures/w1180_extract.py from the scrubbed report).
  auto        (W1462 AO) the module's own repair (fixes.uc auto, CODES.md §9) in the journal box: its decision table (fires; the
              owner's setting; another maker; holding; spent / another line state; kept, the identity changed, failed at 128 too,
              superseded), its journal record = a clicked trial's, the owner's Undo, and the line filed as
              2026-12-06_r696_ds8_omcc160_b replayed tick by tick (fixtures/ds8_160): it fires ONCE (or never, with the owner's 160)
  journal     (W1334 part R2a) the IDENTITY fixes — their option flagged `olt` in the option table — through THIS tree's journal
              (src/agent/agent.uc try, its revert timer), in the agent test's own box (agent_test.Sbx): each applied as one
              trial with no assistant record and read back applied / trial; KEPT when the line holds, UNDONE when it does not;
              the owner's undo = the journal's revert; experiment-open, keys-unreadable; and the gate: a fix that writes an
              identity option says it is a trial, no other fix does (every golden).

usage: assist_test.py [--rootfs DIR] [--lib DIR] [--omng MIPS_OMNG] [--only GROUP,…] [--update-golden] [-v]   (journal: the
       agent test's box — unshare, the image root)
       [--stop-at-first [--first-check TEXT]]   a mutant's run (mutate_assist.py, TASKS #834 part BL7): the first failing check
       ends it (`assist_test: first failing check: …`, rc 1); groups scenarios and replay judge each document as diag_driver.uc
       prints it and group journal each check as its box makes it, the scenario / tick / case TEXT names (the check that caught
       the same mutant last) first — an order only. ASSIST_TEST_LIBRARY=FILE: the persona library as lib_dist computes it, once
       for every child of a mutation run (its JSON)
rc 0 PASS · 1 a check failed · 2 BROKEN PROBE (no target ucode / qemu, a group that ran no check)
"""
import argparse
import atexit
import copy
import glob
import json
import os
import re
import shlex
import shutil
import signal
import stat
import subprocess
import sys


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
from image_box import wait_ubusd  # noqa: E402  (THE ubusd readiness: it answers — W1286, TASKS #777 R7)
import test_slots  # noqa: E402  (group journal: its boxes in the machine-wide case pool)
import tempfile
import time
from collections import Counter

HERE = os.path.dirname(os.path.abspath(__file__))
ASSIST = os.path.dirname(HERE)
KBJ = json.load(open(os.path.join(ASSIST, "..", "kb", "kb.json"), encoding="utf-8"))   # W695: g988_names, vendor_specific
NG = os.path.dirname(os.path.dirname(ASSIST))
TOP = os.path.dirname(NG)


def _big(top):
    """the checkout holding openwrt-build/ (untracked): this one, or — in a git worktree, which has none — the main checkout
    (git's common dir's parent), as the Makefile's BIG"""
    if os.path.isdir(os.path.join(top, "openwrt-build", "openwrt")):
        return top
    try:
        cd = subprocess.run(["git", "-C", top, "rev-parse", "--path-format=absolute", "--git-common-dir"],
                            capture_output=True, text=True, timeout=10).stdout.strip()
    except (OSError, subprocess.SubprocessError):
        return top
    return os.path.dirname(cd) if cd else top


BIG = _big(TOP)
ROOTFS = os.path.join(BIG, "openwrt-build/openwrt/build_dir/target-mips_24kc_musl/root-lantiq")
GOLDEN = os.path.join(HERE, "golden")
QEMU = shutil.which("qemu-mips-static")
sys.path.insert(0, os.path.join(NG, "tools"))
import test_slots                # noqa: E402  (#512: the machine-wide case pool)
import mutlib                    # noqa: E402  (--stop-at-first: mutlib.Decided, the early stop of a mutant's run)
sys.path.insert(0, os.path.join(NG, "src/presets"))
import lib_dist                  # noqa: E402  (W1189: the persona library as installed — build/personas.json = dist(merge()))
import ucode_bc                  # noqa: E402  (W657: OMNG_UCODE_BYTECODE=1 runs the programs as bytecode)

NOW = 10000                      # the sandbox's /proc/uptime (CLOCK_MONOTONIC s)
WALL = 1790001681                # the wall clock the diagnosis is pinned to (OMCI_ASSIST_WALL_S; the guard log's clock)
PID_MON, PID_NGD, PID_SFP, PID_OMCID = 101, 202, 303, 404

# W1189 (TASKS #734): the persona library as the package installs it (src/presets: its models, devices, engines and labels
# compiled by lib_dist.py, the provenance dropped — build/personas.json), its labels (what persona.json persona.label carries) and the device list omcid writes
# at each library load (/var/run/omci-ng/library.json, W1189 §1.5) — modelled here from the library, field for field
# TASKS #834 part BL7: a mutation driver (mutate_assist.py) computes it ONCE per run and hands every child the result —
# ASSIST_TEST_LIBRARY = that JSON (lib_dist's own output from this tree, round-trip equal: 1.28 s of each child's start)
LIBRARY = json.load(open(os.environ["ASSIST_TEST_LIBRARY"])) if os.environ.get("ASSIST_TEST_LIBRARY") else \
    lib_dist.dist(lib_dist.merge())
DEVICES = lib_dist.views(LIBRARY)   # (library format 4: a device = its entry + its model)
PERSONA_LABELS = {d["name"]: d["label"] for d in DEVICES}
LIBRARY_REL = "var/run/omci-ng/library.json"
LABEL_KEYS = ("vendor_id", "equipment_id", "ont_version", "sw_version", "sw_version2")


def library_json():
    devs = []
    for d in DEVICES:
        cl = d.get("cells") or {}   # (library.json's label_values: the picker's view of the model's identity texts)
        lv = {"vendor_id": (cl.get("256.1") or {}).get("text"), "equipment_id": (cl.get("257.1") or {}).get("text"),
              "ont_version": (cl.get("256.2") or {}).get("text")}
        devs.append({"name": d["name"], "label": d.get("label"), "oem": d.get("oem"), "evidence": d.get("evidence"),
                     "lines": len(d.get("lines") or []), "operators": d.get("operators") or [], "stack": d.get("family"),
                     "template": "mib" in d, "auto": bool(d.get("match")) and d.get("evidence") in ("model", "maker"),
                     "local": False, "label_values": {k: lv.get(k) for k in LABEL_KEYS},
                     "router_advice": bool(d.get("router_advice"))})
    return {"devices": devs, "stacks": [{"name": x["name"], "label": x.get("label"), "maker": x.get("maker"),
                                         "stack": x.get("software"), "prefixes": x.get("maker_codes") or []}
                                        for x in LIBRARY["families"]],
            "quirks": [], "facts": [], "actions": []}


def cell(cid, value=None, frm="module", hexv=None, cls="diagnostic"):
    """one persona.json persona.cells[] row in the renderer's ruled form (omcid_profile.c cells_render, STATUS_SCHEMA §24.1: `id`,
    every half its own `class`, no row-level class): the assistant reads the resolved half `in_force` {value, hex, from} alone
    (W1334 §5.6, part R2a) — the model and owner halves are written as the module's own value with no owner value"""
    return {"id": cid, "model": {"class": cls, "value": None, "hex": None, "state": "value", "source": "module", "words": None,
                                 "inferred": None},
            "owner": None, "in_force": {"class": cls, "value": value, "hex": hexv, "from": frm}, "same": None, "runs": None}


def set_cell(p, cid, **kw):
    """persona p's row `cid` given these `in_force` members (value · hex · from — `frm` for `from`), the row added when p has none"""
    if "frm" in kw:
        kw["from"] = kw.pop("frm")
    for r in p["cells"]:
        if r["id"] == cid:
            r["in_force"].update(kw)
            return r
    r = cell(cid)
    r["in_force"].update(kw)
    p["cells"].append(r)
    return r


def pv2(name=None, unsupported="default", template_from="module", facts=(), cells=(), stack=None, **rec):
    """persona.json `persona` (STATUS_SCHEMA §24.1, W1189 §1.5) in its ruled form: the base (name, its library label), facts[]
    (each {scope, kind, n, items, evidence, applied, why}), the family and the record (accepted_unapplied, accepted[], refused[],
    not_delivered[], router_advice[] …: **rec), and cells[] — the given rows, the answer rule's row `unsupported` (default ·
    refuse · success) and the MIB template's row `shape.template` (its `from`: unit · model · module). No carrier the assistant
    no longer reads (presented[], the shape's value members, accept, the Dying Gasp members): a reader of one is caught here"""
    p = {"v": 2, "name": name, "label": PERSONA_LABELS.get(name) if name else None, "oem": None,
         "base": {"by": "identity" if name else "none"}, "facts": list(facts),
         "family": stack or {"name": None, "maker": None}, "cells": [dict(c) for c in cells],
         "not_delivered": [], "accepted_unapplied": 0, "accepted": []}
    if not any(c["id"] == "unsupported" for c in p["cells"]):
        set_cell(p, "unsupported", value=unsupported, frm="model" if name and unsupported != "default" else "module")
    if not any(c["id"] == "shape.template" for c in p["cells"]):
        set_cell(p, "shape.template", frm=template_from)
    p.update(rec)
    return p


def fact(kind, items=None, n=None, scope="model", applied=True, why=None, evidence="model"):
    """a persona.facts[] entry in omcid's shape (omcid_profile.c fact_render): refusals / fixed_answers carry their rows under
    `rows` with `items` null — the shape the assistant must read (W1208 found diagnose.uc reading `items`, which this builder
    then wrote too, so the fixtures hid the defect); every other kind its values under `items`, `rows` null"""
    rowed = kind in ("refusals", "fixed_answers")
    return {"scope": scope, "kind": kind, "n": n if n is not None else (len(items) if isinstance(items, list) else None),
            "items": None if rowed else items, "rows": items if rowed else None, "evidence": evidence, "applied": applied,
            "why": why}

# ================================================================================================ the base document set
def persona_env(persona, pid=PID_OMCID, updated=NOW - 5):
    """omcid's persona.json (W1408, STATUS_SCHEMA §24.1): the common envelope, tool omcid, its member `persona`"""
    return {"schema": "omci-ng/1", "tool": "omcid", "version": "omci-utils-ng omcid 1", "pid": pid, "persona": persona,
            "uptime_s": 9000, "updated_s": updated}


def env(tool, pid, section, updated=NOW - 5):
    return {"schema": "omci-ng/1", "tool": tool, "version": "omci-utils-ng %s 1.2" % tool, "pid": pid, tool: section,
            "uptime_s": 9000, "updated_s": updated}



def router_point(cls, inst, bridge, port, services, present=True):
    """TASKS #696 (W1089): a Service Map router_point as omcid's compile writes it (omcid_place.c plan_describe) for a plan of ONE
    UNI-side bridge port of the OLT's on the module's own point (source plan); services = its bridge's unicast services"""
    return {"class": cls, "inst": inst, "source": "plan" if services else "module", "held": False,
            "why": ("the OLT's services (%d) are on bridge 0x%04x, whose port 0x%04x is on this point" % (services, bridge, port))
            if services else "no service of the OLT's is on a bridge with an Ethernet UNI or VEIP yet: the module's own point",
            "plan": [{"port": port, "bridge": bridge, "class": cls, "inst": inst, "present": present, "services": services}]}


def gem_port(gid, ctp, tcont=None, pbits=(), direction="both"):
    """one services[].gem_ports[] entry in the producer's shape (omcid_svc.c gem_json, STATUS_SCHEMA §39; W986: the synthetic maps
    had none): tcont = (inst, alloc_id) or None (a downstream-only GEM: multicast / broadcast); no queue, no descriptor named"""
    return {"id": gid, "ctp": ctp, "direction": direction,
            "tcont": {"inst": tcont[0], "alloc_id": tcont[1]} if tcont else None, "pbits": list(pbits),
            "queue": None, "rate_up": None, "rate_down": None}

def mc_igmp(sub=1, prof=(309, 1), version=2, us=0, ds=0, groups=1):
    """a multicast service's `igmp` member in the producer's shape (omcid_svc.c igmp_json, STATUS_SCHEMA §39; W995)"""
    return {"subscriber": sub, "profile": {"class": prof[0], "inst": prof[1]} if prof else None,
            "version": version if prof else None, "us_ctrl": us if prof else None, "ds_ctrl": ds if prof else None,
            "groups": groups}


def base():
    monitor = {"tick": 1, "ploam": {"state": 5, "previous": 4},
               "optic": {"los": False, "rx_power_raw": 1981, "tx_enable": True, "tx_bias_raw": 2119, "tx_mod_raw": 5822},
               "checks": {"sigstatus": True, "txstatus": False, "cop_reboot": False},
               "los": {"edges": 0, "edges_window": 0, "restore": "off", "window_s": 600}, "tx_reenables": 0,
               "tx_guard": "off", "kmsg": {"fsm_o5": 1, "ploam_lost": 0, "fifo_overflow": 0}, "cop_errorcode": 0,
               "olt_vendor": "48575443", "reboot": {"trynum": 0, "waitnum": 0, "env_reboottry": "0", "env_rebootcause": "3"},
               "lct_restarts": 0, "lct_port_off": False, "env_writes": 0, "env_failures": 0, "last_env_write": "",
               "spawns": 3, "last_action": ""}
    sfp = {"status_period_s": 5, "eeprom_addr": [80, 81], "processing": True, "ploam_state": 5,
           "a2_110": {"raw": 0, "data_not_ready": False, "rx_los": False, "tx_fault": False, "tx_disable_state": False},
           "ddm": {"raw": [11136, 32999, 5000, 150, 151], "temp_c": 43.5, "vcc_v": 3.2999, "bias_ma": 10.0,
                   "tx_mw": 0.015, "rx_mw": 0.0151}, "alarm_flags": 0, "warning_flags": 0}
    t5 = (NOW - 1000) * 1000
    events = {
        "onu": {"subscribed": True, "error": None, "events": 80},
        "optic": {"subscribed": True, "error": None, "state": 9, "state_name": "run"},
        "ploam_state": {"current": 5, "previous": 4, "since_ms": t5},
        "gtc": {"mono_ms": t5, "onu_id": 3, "ds_fec": True, "us_fec": False},
        "timeline": [
            {"mono_ms": t5, "state": 5, "previous": 4, "elapsed_ms": 500, "source": "event"},
            {"mono_ms": t5 - 500, "state": 4, "previous": 3, "elapsed_ms": 400, "source": "event"},
            {"mono_ms": t5 - 1000, "state": 3, "previous": 2, "elapsed_ms": 300, "source": "event"},
            {"mono_ms": t5 - 2000, "state": 2, "previous": 1, "elapsed_ms": 200, "source": "event"},
            {"mono_ms": 100000, "state": 1, "previous": 0, "elapsed_ms": 5, "source": "initial"}],
        "ploam": [
            pl(t5 + 100, "ds", 10, "Assign_Alloc-ID", 3, "alloc=1024 type=1"),
            pl(t5 - 400, "ds", 4, "Ranging_Time", 3, "path=0 eqd=1234"),
            pl(t5 - 700, "us", 2, "Password", None, "", secret=True, count=3),
            pl(t5 - 800, "ds", 9, "Request_Password", 3, ""),
            pl(t5 - 900, "ds", 3, "Assign_ONU-ID", 255, "assign=3 target=self"),
            pl(t5 - 1200, "us", 1, "Serial_Number_ONU", 255, "gem=1 power=0"),
            pl(t5 - 1900, "ds", 1, "Upstream_Overhead", 255, "guard=32 t1=0 t2=0 flags=0x20 preeq=0")],
        "alarms": [], "link": [], "optic_states": [],
        "lost": {"timeline": 0, "ploam": 0, "alarms": 0, "link": 0, "optic_states": 0}}
    me = {k: {"create": 0, "delete": 0, "set": 0, "err": 0} for k in ("2", "7", "47", "84", "130", "131", "171", "256",
                                                                      "257", "262", "266", "268", "other")}
    for k in ("47", "266", "268", "171"):
        me[k]["create"] = 2
    ngd = {"state": {"last_pid": 999, "instances": 1, "resets": 1, "olts": 1, "last_reset_s": NOW - 990},
           "olt": {"known": True, "hex": "48575443", "ascii": "HWTC", "vendor_id": "HWTC", "equipment_id": "MA5800-X7",
                   "olt_version": "V100R019"},
           "trace": {"present": True, "records": 14, "enabled": True},
           "ubus": {"connected": True, "subscribed": True, "connects": 1, "lost": 0, "timeouts": 0, "objects": 1, "removed": 0,
                    "bad": 0, "events": {"mib_reset": 1, "olt_identity": 1}}}
    # TASKS #632 N2.7: OUR omcid's OMCI counters (omci_stats.json, STATUS_SCHEMA §27) — the assistant's one source of them
    omci_stats = {"page": {"created_s": 50, "attaches": 2},
                  "down": {"messages": 400, "last_s": NOW - 5, "ar": 400, "ak": 0, "neither": 0, "extended": 0,
                           "errors": 0, "actions": [0] * 32, "results": [0] * 16},
                  "up": {"messages": 390, "last_s": NOW - 5, "ar": 0, "ak": 380, "neither": 10, "extended": 0,
                         "errors": 0, "actions": [0] * 32, "results": [0] * 16},
                  "short": 0, "other_dev": 0, "send_fail": 0,
                  "mib": {"resets": 1, "last_reset_s": NOW - 990, "uploads": 1, "last_upload_s": NOW - 985},
                  "me": me, "last_errors": []}
    # TASKS #672 (W970 §2.2): OUR omcid's Service Map — the service stage's ONE source (STATUS_SCHEMA §39): the base line's
    # internet service on GEM 1101, untagged at the router, delivered; and the multicast GEM 4094 the OLT adds (never the stage)
    service_map = {"tool": "service_map", "v": 1, "pid": 1234, "mib_gen": 3, "compiled_ms": (NOW - 900) * 1000,
                   "router_point": router_point(11, 257, 1, 1, 1), "lan": {"bridge": 1, "port": 1, "rule": "R1"},
                   # W1457 UC: what omcid writes for this line once its OLT-G named Huawei (the ngd document's olt) with the
                   # module's own identity at its default OMCC 160 and no descriptor (omcid_me_qos.c omcid_td_unit_text)
                   "td_unit": {"unit": "bytes", "by": "line", "why": "huawei_omcc",
                               "text": "the OLT names itself Huawei, OMCC 0xa0: a Huawei OLT sends bytes per second there",
                               "olt_vendor": "HWTC", "onu_vendor": "SPGA", "omcc": 160, "largest": 0},
                   "services": [
                       {"id": "bp:0x0002", "bridge": 1, "ani": {"me47": 2, "port_num": 2, "class": 130, "inst": 2},
                        "gems": [1101], "gem_ports": [gem_port(1101, 1101, (32768, 1024), range(8))], "mc": False,
                        "us": [{"router_vid": "untagged", "olt_vid": None, "pcp": None}],
                        "ds": [{"olt_vid": None, "router_vid": "untagged"}], "role": "unicast", "delivered": "yes",
                        "why": "the router's untagged frames reach it both ways", "rules": ["R1"], "absent_uni": False,
                        "igmp": None},
                       {"id": "bp:0x0003", "bridge": 1, "ani": {"me47": 3, "port_num": 3, "class": 281, "inst": 1},
                        "gems": [4094], "gem_ports": [gem_port(4094, 4094, direction="down")], "mc": True,
                        "us": [{"router_vid": "any", "olt_vid": "any", "pcp": None}],
                        "ds": [{"olt_vid": 200, "router_vid": 200}], "role": "multicast",
                        "delivered": "yes", "why": "IGMPv2 (ME 309 0x0001); downstream: tags as sent", "rules": [],
                        "absent_uni": False, "igmp": mc_igmp(),
                        # TASKS #727 (W1136): the base line's TV works — 52000 frames counted passing to the router (no mc.tv)
                        "traffic": {"state": "seen", "reason": None, "forwarded": 52000, "arrived": 52000, "sent": None, "since_s": NOW - 890,
                                    "checked_s": NOW - 5, "channels": 1}}],
                   "tconts": [],
                   "local": {"untag": None, "tvlan": [], "mgmt_vid": None, "mgmt_delivered": None, "mgmt_placed": None, "mgmt_why": None, "mgmt_reason": None,
                             "refused": []},
                   "overlay": [], "conflicts": [], "unknown": [], "updated_s": NOW - 900}
    omcid = {"version": 1, "config": "uci", "mib": {"template": "data_1g_8q_us1280_ds512.ini", "loaded": True}}
    trace = [
        {"seq": 1, "clock_s": NOW - 990, "dir": "down", "tid": 1, "type": "mib_reset", "class": 2, "inst": 0},
        {"seq": 2, "clock_s": NOW - 990, "dir": "up", "tid": 1, "type": 15, "class": 2, "inst": 0, "result": 0},
        {"seq": 3, "clock_s": NOW - 988, "direction": "down", "tid": 2, "type": "MIB upload", "class": 2, "inst": 0},
        {"seq": 4, "clock_s": NOW - 988, "direction": "up", "tid": 2, "type": 13, "class": 2, "inst": 0},
        {"seq": 5, "clock_s": NOW - 987, "dir": "down", "tid": 3, "type": 14, "class": 2, "inst": 0},
        {"seq": 6, "clock_s": NOW - 986, "dir": "down", "tid": 4, "type": "set", "class": 131, "inst": 0},
        {"seq": 7, "clock_s": NOW - 985, "dir": "down", "tid": 5, "type": "get", "class": 256, "inst": 0},
        {"seq": 8, "clock_s": NOW - 985, "dir": "up", "tid": 5, "type": "get", "class": 256, "inst": 0, "result": 0},
        {"seq": 9, "clock_s": NOW - 984, "dir": "down", "tid": 6, "type": "create", "class": 268, "inst": 1101},
        {"seq": 10, "clock_s": NOW - 984, "dir": "up", "tid": 6, "type": "create", "class": 268, "inst": 1101, "result": 0},
        {"seq": 11, "clock_s": NOW - 983, "dir": "down", "tid": 7, "type": "create", "class": 47, "inst": 1,
         "attrs": {"3": {"value": 1, "raw": "01"}, "4": {"value": 257, "raw": "0101"}}},
        {"seq": 12, "clock_s": NOW - 983, "dir": "up", "tid": 7, "type": "create", "class": 47, "inst": 1, "result": 0},
        {"seq": 13, "clock_s": NOW - 982, "dir": "down", "tid": 8, "type": "create", "class": 171, "inst": 257,
         "attrs": [{"n": 1, "value": 2}]},
        {"seq": 14, "clock_s": NOW - 982, "dir": "up", "tid": 8, "type": "create", "class": 171, "inst": 257, "result": 0}]
    return {
        "monitor": env("monitor", PID_MON, monitor), "sfp": env("sfp_i2c", PID_SFP, sfp),
        "events": env("ngd_events", PID_NGD, events), "ngd": env("omci_ngd", PID_NGD, ngd),
        # TASKS #672: the Service Map (a BARE document) and omcid.json, whose live pid says the map is the running omcid's
        "service_map": producer_shaped(service_map), "omcid": env("omcid", PID_OMCID, omcid),
        # W1408: omcid's identity document persona.json (its envelope's tool omcid, the member `persona`) — none in the base
        # set (persona null: no file written), a scenario's b["persona"]["persona"]
        "persona": persona_env(None),
        # TASKS #622: omcid's olt_requests.json (absent in the base set: an omcid before #622, or none written yet)
        "oltreq": None,
        # TASKS #632 N2.7: omcid's omci_stats.json, the OMCI counters
        "omci_stats": env("omci_stats", PID_OMCID, omci_stats),
        "gpon": {"vendor_id": "SPGA", "equipment_id": "SPGMAC", "ont_version": "CC4.A",
                 "ploam_password": "base-secret-pw"},
        "trace": {"version": 1, "records": trace}, "guard_log": None, "state": None,
        "proc": [PID_MON, PID_NGD, PID_SFP, PID_OMCID],
        # TASKS #503: omci_ngd's live sampler (absent = no sampler), its inventory, and the chip's GEM map rpcd passes
        # (opts.gem_map; diag_driver.uc reads it from <root>/gem_map.json)
        "live": None, "live_inv": None, "gem_map": None,
        # TASKS #583: the run options rpcd adds (diag_driver.uc reads <root>/run_opts.json): omcid_answering false = its back-off
        "run_opts": None}


def pl(t, d, i, name, onu, info, secret=False, count=1):
    return {"mono_ms": t, "last_ms": t + (count - 1) * 100, "count": count, "dir": d, "id": i, "name": name,
            "onu_id": onu, "secret": secret, "info": info, "ident": None}


def S(b, *path):
    """the section of document b[path[0]]"""
    d = b[path[0]]
    return d[d["tool"]] if isinstance(d, dict) and "tool" in d else d


# ================================================================================================ the scenarios
def sc_no_light(b):
    S(b, "monitor")["optic"]["los"] = True
    S(b, "monitor")["ploam"]["state"] = 1
    S(b, "events")["ploam_state"] = {"current": 1, "previous": 0, "since_ms": 100000}
    S(b, "sfp")["ddm"]["raw"][4] = 1


def sc_low_light(b):
    S(b, "sfp")["ddm"]["raw"][4] = 15            # 0.0015 mW = -28.2 dBm
    S(b, "monitor")["optic"]["rx_power_raw"] = 197


def sc_high_light(b):
    S(b, "sfp")["ddm"]["raw"] = [1, 1, 1, 1, 1]  # the floor: no DDM reading -> the monitor's raw word is used
    S(b, "monitor")["optic"]["rx_power_raw"] = 30000   # 0.229 mW = -6.4 dBm


def sc_raw_zero(b):
    """the monitor reads 0 at O5 (as the r533 fibre run did) and no DDM: the power is unknown, never 'dark'"""
    b["sfp"] = None
    S(b, "monitor")["optic"]["rx_power_raw"] = 0


def not_o5(b, state, since_s, prev=None):
    S(b, "monitor")["ploam"]["state"] = state
    ev = S(b, "events")
    ev["ploam_state"] = {"current": state, "previous": prev if prev is not None else state - 1,
                         "since_ms": (NOW - since_s) * 1000}
    ev["timeline"] = [{"mono_ms": (NOW - since_s) * 1000, "state": state, "previous": state - 1, "elapsed_ms": 1,
                       "source": "event"}]
    b["service_map"] = None
    b["trace"] = None


def sc_never_registered(b):
    not_o5(b, 2, 300)
    S(b, "events")["ploam"] = [pl((NOW - 400) * 1000, "ds", 1, "Upstream_Overhead", 255, "guard=32")]


def sc_reg_in_progress(b):
    not_o5(b, 2, 10)
    S(b, "events")["ploam"] = []


def sc_serial_unknown(b):
    not_o5(b, 3, 400)
    S(b, "events")["ploam"] = [
        pl((NOW - 5) * 1000, "us", 1, "Serial_Number_ONU", 255, "gem=1 power=0", count=40),
        pl((NOW - 390) * 1000, "ds", 1, "Upstream_Overhead", 255, "guard=32"),
        pl((NOW - 395) * 1000, "ds", 3, "Assign_ONU-ID", 255, "target=other neighbour=A")]
    S(b, "events")["gtc"]["onu_id"] = 255


def sc_serial_unknown_power_on(b):
    """TASKS #605 (W872): serial_unknown with the discovery power stepping already on"""
    sc_serial_unknown(b)
    b["gpon"]["sn_power_cycling"] = "1"


def check_power_offer(d):
    """TASKS #605 (W872): reg.power_stepping's offer — exactly the one switch, tier 2, live, no attempt counted, risk launch_power"""
    f = fid(d, "reg.power_stepping")
    x = f["fix"]
    want = {"tier": 2, "kind": "uci", "label_code": "fix.sn_power_cycling", "uci": [["gpon", "onu", "sn_power_cycling", "1"]],
            "effect": "live", "counts_attempts": False, "risk": "launch_power"}
    bad = ["%s %r (want %r)" % (k, x.get(k), v) for k, v in want.items() if x.get(k) != v]
    if f["facts"].get("on") is not False:
        bad.append("facts.on %r" % f["facts"].get("on"))
    if x.get("tier_label") != "Visible to the OLT \u2014 the module's launch power changes":
        bad.append("tier_label %r" % x.get("tier_label"))
    return "; ".join(bad) or None


def sc_wrong_password(b):
    not_o5(b, 2, 100)
    t = (NOW - 100) * 1000
    S(b, "events")["ploam"] = [
        pl(t - 50, "ds", 5, "Deactivate_ONU-ID", 3, ""),
        pl(t - 1000, "us", 2, "Password", None, "", secret=True, count=3),
        pl(t - 1500, "ds", 9, "Request_Password", 3, ""),
        pl(t - 3000, "ds", 3, "Assign_ONU-ID", 255, "assign=3 target=self"),
        pl(t - 4000, "us", 1, "Serial_Number_ONU", 255, "gem=1 power=0")]
    S(b, "events")["timeline"] = [
        {"mono_ms": t, "state": 2, "previous": 4, "elapsed_ms": 1, "source": "event"},
        {"mono_ms": t - 2000, "state": 4, "previous": 3, "elapsed_ms": 1, "source": "event"}]


def oltreq_loid(status, n=1):
    """TASKS #656: omcid's olt_requests.json carrying only the OLT's LOID verdict (logical_id_check, STATUS_SCHEMA §25)"""
    return env("olt_requests", PID_NGD, {
        "counts": {"requests": 0, "remote_debug_sets": 0, "remote_debug_commands": 0, "sw_download_starts": 0,
                   "sw_download_ends": 0, "sw_activates": 0, "sw_commits": 0, "sw_kept": 0, "sw_failed": 0},
        "remote_debug": {"executed": False, "last": None}, "recent": [], "sw_download": None, "pretend": None,
        "remote_control": {"watching": True, "dropped": 0, "items": []},
        "logical_id_check": {"status": status, "meaning": None, "n": n, "first_s": NOW - 300, "last_s": NOW - 100}})


def sc_loid_unknown(b):
    """TASKS #656, the CTC tester of 2026-10-24: the OLT asks the PLOAM password, deregisters 80 ms after our answer, and its
    own LOID verdict says 2 (LOID unknown) — the Registered station must name the LOID, never the PLOAM password"""
    sc_wrong_password(b)
    b["oltreq"] = oltreq_loid(2)


def sc_loid_password(b):
    sc_wrong_password(b)
    b["oltreq"] = oltreq_loid(3)


def sc_loid_clash(b):
    sc_wrong_password(b)
    b["oltreq"] = oltreq_loid(4)


def sc_loid_accepted(b):
    """negative control: the OLT accepted the LOID (1) — no finding, the line is fine"""
    b["oltreq"] = oltreq_loid(1)


def loid_ok(status, ask):
    def chk(d):
        if fid(d, "id.password") is not None:
            return "id.password raised beside the OLT's LOID verdict"
        f = fid(d, "id.loid")
        if f is None or f["severity"] != "err" or f["facts"].get("status") != status:
            return "id.loid %r" % f
        fx = f["fix"]
        if (fx.get("kind") == "ask") != (ask is not None) or (ask is not None and fx.get("ask") != ask):
            return "fix %r" % fx
        if not f["evidence"] or f["evidence"][0]["code"] != "ev.loid_verdict":
            return "evidence %r" % f["evidence"]
        reg = d["stages"][1]
        if reg["code"] != "reg.loid" or reg["facts"].get("loid_status") != status:
            return "registered stage %r" % reg
        # W992: the stage's sentence follows the verdict (3 names the password, 4 asks nothing to be entered)
        want = {2: "Enter the LOID supplied", 3: "Enter the LOID password supplied", 4: "another device already uses it"}[status]
        if want not in reg["text"] or (status == 4 and "Enter" in reg["text"]):
            return "registered stage text %r" % reg["text"]
        return None
    return chk


def sc_wrong_password_kept(b):
    """TASKS #538 b: the refusal's Deactivate and the Password were pushed out of omci_ngd's ring by what followed; the
    daemon kept them (ploam_kept) — the diagnosis must still find them"""
    sc_wrong_password(b)
    ev = S(b, "events")
    t = (NOW - 100) * 1000
    ev["ploam_kept"] = ev["ploam"]
    ev["ploam"] = [pl(t + 1000 + k, "ds", 1, "Upstream_Overhead", 255, "guard=32 t%d" % k) for k in range(3)]


def sc_password_accepted(b):
    """negative control: the Deactivate comes 20 s after the password, but the unit reached O5 in between -> the password
    was accepted; the Deactivate had another reason"""
    not_o5(b, 2, 100)
    t = (NOW - 100) * 1000
    S(b, "events")["ploam"] = [
        pl(t - 50, "ds", 5, "Deactivate_ONU-ID", 3, ""),
        pl(t - 20000, "us", 2, "Password", None, "", secret=True, count=3),
        pl(t - 21000, "ds", 3, "Assign_ONU-ID", 255, "assign=3 target=self"),
        pl(t - 22000, "us", 1, "Serial_Number_ONU", 255, "gem=1 power=0")]
    S(b, "events")["timeline"] = [
        {"mono_ms": t, "state": 2, "previous": 5, "elapsed_ms": 1, "source": "event"},
        {"mono_ms": t - 15000, "state": 5, "previous": 4, "elapsed_ms": 1, "source": "event"}]


def sc_password_long_ago(b):
    """negative control: the Deactivate comes 5 minutes after the password (no O5 recorded between: the timeline ring
    lost it) -> outside the 30 s window, not a password refusal"""
    not_o5(b, 2, 100)
    t = (NOW - 100) * 1000
    S(b, "events")["ploam"] = [
        pl(t - 50, "ds", 5, "Deactivate_ONU-ID", 3, ""),
        pl(t - 300000, "us", 2, "Password", None, "", secret=True, count=3),
        pl(t - 301000, "ds", 3, "Assign_ONU-ID", 255, "assign=3 target=self"),
        pl(t - 302000, "us", 1, "Serial_Number_ONU", 255, "gem=1 power=0")]
    S(b, "events")["timeline"] = [{"mono_ms": t, "state": 2, "previous": 5, "elapsed_ms": 1, "source": "event"}]


def sc_password_other_onu(b):
    """negative control: the Deactivate right after our password is addressed to another ONU-ID"""
    sc_wrong_password(b)
    S(b, "events")["ploam"][0]["onu_id"] = 9


def sc_disabled(b):
    not_o5(b, 7, 200)
    S(b, "events")["ploam"] = [pl((NOW - 200) * 1000, "ds", 6, "Disable_Serial_Number", 255, "ctrl=disable_one target=self")]


def sc_flap(b):
    ev = S(b, "events")
    ev["ploam_state"]["since_ms"] = (NOW - 30) * 1000
    tl = []
    for k in range(3):      # three leaves of O5 in the last 10 minutes, back at O5 now
        t = (NOW - 30 - k * 120) * 1000
        tl += [{"mono_ms": t, "state": 5, "previous": 4, "elapsed_ms": 1, "source": "event"},
               {"mono_ms": t - 40000, "state": 2, "previous": 5, "elapsed_ms": 1, "source": "event"}]
    ev["timeline"] = tl


def sc_omci_silent(b):
    ev = S(b, "events")
    ev["ploam_state"]["since_ms"] = (NOW - 200) * 1000
    om = S(b, "omci_stats")
    om["down"]["messages"] = 0
    om["down"]["last_s"] = 0
    om["mib"]["uploads"] = 0
    S(b, "ngd")["olt"] = {"known": False, "hex": "", "ascii": "", "vendor_id": None, "equipment_id": None, "olt_version": None}
    b["service_map"] = None
    b["trace"] = None


def stalled_common(b):
    S(b, "events")["ploam_state"]["since_ms"] = (NOW - 600) * 1000
    om = S(b, "omci_stats")
    om["down"]["last_s"] = NOW - 300
    for k in om["me"]:
        om["me"][k]["create"] = 0
    b["service_map"]["services"] = []
    recs = b["trace"]["records"][:8]
    recs += [{"seq": 9, "dir": "down", "type": "get", "class": 257, "inst": 0},
             {"seq": 10, "dir": "up", "type": "get", "class": 257, "inst": 0, "result": 0},
             {"seq": 11, "dir": "down", "type": "get", "class": 7, "inst": 0},
             {"seq": 12, "dir": "down", "type": "get", "class": 7, "inst": 1},
             {"seq": 13, "dir": "up", "type": "get", "class": 7, "inst": 1, "result": 0}]
    b["trace"]["records"] = recs


def sc_stalled_trace(b):
    stalled_common(b)


def sc_stalled_no_trace(b):
    stalled_common(b)
    b["trace"] = None


def sc_ip_hosts(b):
    """#599 MT1 (W774, ISPC12 Z12-06): a ZTE OLT reads several IP hosts (ME 134 instances 1+) the stick's omcid does not have
    (it uploads instance 0 only) -> me.ip_hosts (info); the stick bridges, so the router holds the WAN connections."""
    S(b, "omci_stats")["last_errors"] = [
        {"direction": "up", "class": 134, "instance": 1, "action": 9, "result": 5, "clock_s": NOW - 20},
        {"direction": "up", "class": 134, "instance": 2, "action": 9, "result": 5, "clock_s": NOW - 22}]
    S(b, "ngd")["olt"].update({"hex": "5a544547", "ascii": "ZTEG", "vendor_id": "ZTEG", "equipment_id": "C320"})


def ip_hosts_ok(d, offer=3, current=1, answers=2, max_instance=2, evidence=("ev.ip_hosts",)):
    """W866 (TASKS #633 MT1): the finding offers gpon.onu.ip_hosts = the highest refused instance + 1 (at most 10), tier 2
    (the OLT sees a new MIB: re-registers), one click; no offer when the setting holds as many"""
    f = fid(d, "me.ip_hosts")
    if not f:
        return "no finding"
    if f["severity"] != "info" or f["stage"] != "omci" or f["facts"].get("answers") != answers or \
            f["facts"].get("max_instance") != max_instance or f["facts"].get("current") != current or f["facts"].get("offer") != offer:
        return "finding %r %r" % (f["severity"], f["facts"])
    if [e["code"] for e in f["evidence"]] != list(evidence):
        return "evidence %r" % [e["code"] for e in f["evidence"]]
    fx = f["fix"]
    if offer is None:
        if fx["label_code"] != "fix.none":
            return "an offer although the setting holds %r: %r" % (current, fx)
    elif fx.get("label_code") != "fix.set_ip_hosts" or fx.get("kind") != "uci" or fx.get("tier") != 2 or \
            fx.get("uci") != [["gpon", "onu", "ip_hosts", str(offer)]] or fx.get("effect") != "reregister" or \
            fx.get("observe_first") is not False:
        return "fix %r" % (fx,)
    # the ZTE ME 134 refusals must NOT also appear under omci.other_refused (claimed by me.ip_hosts)
    other = fid(d, "omci.other_refused")
    if other and any(c["class"] == 134 for c in other["facts"]["classes"]):
        return "ME 134 double-counted in omci.other_refused"
    return None


def sc_ip_hosts_have(b):
    """W866: the same refusals while gpon.onu.ip_hosts already offers 3 (an older recording, or omcid not restarted yet) ->
    the finding, no offer"""
    sc_ip_hosts(b)
    b["gpon"]["ip_hosts"] = "3"


def sc_ip_hosts_cap(b):
    """W866: a refusal on instance 12, the setting a text omcid ignores -> current 1, the offer capped at 10 (ZTE's own count)"""
    sc_ip_hosts(b)
    S(b, "omci_stats")["last_errors"][1]["instance"] = 12
    b["gpon"]["ip_hosts"] = "many"


def sc_ip_hosts_not_zte(b):
    """#599 MT1 negative control: the SAME ME 134 refusals from a non-ZTE (Huawei) OLT -> me.ip_hosts must NOT fire (only ZTE
    provisions multiple IP hosts this way)."""
    S(b, "omci_stats")["last_errors"] = [
        {"direction": "up", "class": 134, "instance": 1, "action": 9, "result": 5, "clock_s": NOW - 20},
        {"direction": "up", "class": 134, "instance": 2, "action": 9, "result": 5, "clock_s": NOW - 22}]


def sc_veip_pointer(b):
    """W679 §1: the provider's extended VLAN ME of association type 10 names VEIP 0x0e01; the stick's VEIP is 0x0101 ->
    refused -> me.unknown_instance_slot14 with ev.veip_pointer"""
    b["service_map"]["router_point"] = router_point(329, 257, 1, 1, 1)
    recs = b["trace"]["records"]
    recs[12]["attrs"] = {"1": 10, "7": 0x0e01}
    recs[13]["result"] = 3
    b["gpon"]["uni_type"] = "veip"


def veip_pointer_ok(d):
    f = fid(d, "me.unknown_instance_slot14")
    if not f or [e["code"] for e in f["evidence"]] != ["ev.veip_pointer"] or f["evidence"][0]["facts"] != {"slot": 14, "refused": 1} or \
            f["fix"].get("uci") != [["gpon", "onu", "pon_slot", "14"]]:
        return "finding %r" % (f and (f["evidence"], f["fix"].get("uci")),)
    return None


def sc_mgmt_vlan_local(b):
    """W784 (the user, 2026-10-12; was sc_mgmt_vlan_not_served): the user set a management VLAN, so the stick terminates it
       locally and tries DHCP on it (the OEM gateway's job) -> info, the management VLAN stays on the stick (not a warning)"""
    b["gpon"]["mgmt_vlan"] = "4015"


def sc_unknown_me(b):
    S(b, "omci_stats")["last_errors"] = [
        {"direction": "up", "class": 65530, "instance": 0, "action": 8, "result": 4, "clock_s": NOW - 20},
        {"direction": "up", "class": 65530, "instance": 0, "action": 9, "result": 4, "clock_s": NOW - 22},
        {"direction": "up", "class": 350, "instance": 0, "action": 9, "result": 4, "clock_s": NOW - 24},   # one Get: not raised
        {"direction": "up", "class": 7, "instance": 0, "action": 8, "result": 4, "clock_s": NOW - 26},    # ME 7: never mocked
        {"direction": "up", "class": 7, "instance": 1, "action": 8, "result": 4, "clock_s": NOW - 26},
        {"direction": "up", "class": 257, "instance": 0, "action": 9, "result": 6, "clock_s": NOW - 28},  # busy: ignored
        {"direction": "down", "class": 400, "instance": 0, "action": 8, "result": 4, "clock_s": NOW - 29}]  # not ours




def sc_unknown_me_351(b):
    """E5 (the coordinator's layout provenance): Huawei's ME 351 has only third-party layouts (Sercomm's, T&W's: W681) —
    each alternative says which firmware it comes from"""
    S(b, "omci_stats")["last_errors"] = [
        {"direction": "up", "class": 351, "instance": 1, "action": 4, "result": 4, "clock_s": NOW - 20}]


def layout_ok(d):
    return unk_ok(351, "Huawei", "It requested item 351.")(d)

def sc_unknown_me_292(b):
    """W695 (r605 #461/#462, the household's Huawei OLT): one Create of G.988 ME 292 refused "unknown ME" -> the finding says
    WHAT was asked (facts.g988_name, the detail's sentence). TASKS #592 (W768): ME 292 is a performance-monitoring item and the provider set
    the service up on this port -> harmless: the stage is green, the finding information (TASKS #672: nothing offered)"""
    S(b, "omci_stats")["last_errors"] = [
        {"direction": "up", "class": 292, "instance": 0x0101, "action": 4, "result": 4, "clock_s": NOW - 20}]


def me292_ok(d):
    """#592 (W768): ME 292 is a performance-monitoring item and the service is set up on this port: harmless -> info"""
    e = unk_ok(292, None, 'It requested item 292 (its standard name: "Dot1X performance monitoring history data").')(d)
    if e:
        return e
    f = fid(d, "me.unknown_class_292")
    if f["facts"].get("harmless") is not True or "The service does not depend on it." not in f["detail"]:
        return "#592: harmless %r detail %r" % (f["facts"].get("harmless"), f["detail"])
    return None

def sc_unknown_me_340(b):
    """#599 (W774 VM-340): an OLT creates the BBF TR-069 management server (G.988 ME 340) and the stick's omcid has no class
    340 -> refused "unknown ME"; the finding names the class. Not a performance-monitoring item, but outside the services
    (TASKS #672, W955 F3): with the service set up the stage stays green and the finding is information"""
    S(b, "omci_stats")["last_errors"] = [
        {"direction": "up", "class": 340, "instance": 0, "action": 4, "result": 4, "clock_s": NOW - 20},
        {"direction": "up", "class": 340, "instance": 0, "action": 8, "result": 4, "clock_s": NOW - 22}]


def me340_ok(d):
    """ME 340 (BBF TR-069 management server) is a G.988 class OUTSIDE the services: once they are set up it is information
    (TASKS #672, W955 F3) — named, nothing offered"""
    return unk_ok(340, None, 'It requested item 340 (its standard name: "BBF TR-069 management server").')(d)

def sc_unknown_me_zte_65296(b):
    """E4 (ISPC12): a ZTE OLT refuses ME 65296 — its OWN class (a PPPoE test), not Nokia's ONT generic V2: the owner is ZTE and
    nothing is offered (TASKS #672)"""
    sc_unknown_me_alu(b)
    S(b, "ngd")["olt"].update({"hex": "5a544547", "ascii": "ZTEG", "vendor_id": "ZTEG", "equipment_id": "C320"})


# TASKS #642 (W873): classes BELOW 65280 that mean different MEs to different makers (kb.json olt_keyed_classes: 250, 251, 253,
# 254 — ZTE's in ISPC12, Ericsson's / HPNA's in CIG's libmib) are keyed to the OLT's maker like 65280 up: the owner is the OLT's
# maker's or unknown
def _errs_250(b, cls=250):
    S(b, "omci_stats")["last_errors"] = [
        {"direction": "up", "class": cls, "instance": 1, "action": 4, "result": 4, "clock_s": NOW - 20},
        {"direction": "up", "class": cls, "instance": 1, "action": 8, "result": 4, "clock_s": NOW - 22}]


def sc_unknown_me_250_zte(b):
    """W873: a ZTE OLT creates ME 250 (its extended IP host config) -> the owner is ZTE"""
    _errs_250(b)
    S(b, "ngd")["olt"].update({"hex": "5a544547", "ascii": "ZTEG", "vendor_id": "ZTEG", "equipment_id": "C320"})


def sc_unknown_me_250_ericsson(b):
    """W873: an Ericsson OLT (ENTR) asks for ME 250 — Ericsson's optical module monitor in CIG's libmib, not ZTE's PPPoE
    settings: the owner is Ericsson"""
    _errs_250(b)
    S(b, "ngd")["olt"].update({"hex": "454e5452", "ascii": "ENTR", "vendor_id": "ENTR", "equipment_id": "EA1100"})


def sc_unknown_me_250_unknown(b):
    """W873: ME 250 with the OLT unknown — three makers' MEs share the number: no owner named, no layout offered, said why"""
    _errs_250(b)
    S(b, "ngd")["olt"] = {"known": False, "hex": "", "ascii": "", "vendor_id": None, "equipment_id": None, "olt_version": None}


def sc_unknown_me_253_huawei(b):
    """W873: the scenarios' Huawei OLT asks for ME 253 — ZTE's extended Ethernet port before W873 (owner ZTE, zte-253 offered
    with no guard), HPNA's COAX PM in CIG's libmib: now no owner and no layout"""
    _errs_250(b, 253)


def unk_ok(cls, owner, detail, severity="info"):
    """TASKS #672 (W970 §1.2): me.unknown_class NAMES the item (owner, G.988 name) and offers nothing — omcid answers it as G.988
    says; the emulations are deleted. An item outside the services once they are set up is information (W955 F3)"""
    def chk(d):
        f = fid(d, "me.unknown_class_%d" % cls)
        if not f:
            return "no finding"
        if f["fix"]["kind"] != "none" or "fixes" in f or f["severity"] != severity or f["facts"].get("owner") != owner:
            return "fix %r severity %r facts %r" % (f["fix"].get("label_code"), f["severity"], f["facts"])
        if detail not in f["detail"]:
            return "detail %r (want %r)" % (f["detail"], detail)
        return None
    return chk


def zte_65296_ok(d):
    return unk_ok(65296, "ZTE", "It requested item 65296. It is a ZTE-specific item.")(d)

def sc_unknown_me_alu(b):
    """E1 (AF2): a Nokia OLT creates ME 65296, which omcid skips from the alu_* MIB files -> the shipped Nokia layout, one
    alternative only (no fixes[])"""
    S(b, "omci_stats")["last_errors"] = [
        {"direction": "up", "class": 65296, "instance": 0, "action": 8, "result": 4, "clock_s": NOW - 20},
        {"direction": "up", "class": 65296, "instance": 0, "action": 9, "result": 4, "clock_s": NOW - 22}]
    S(b, "ngd")["olt"].update({"hex": "414c434c", "ascii": "ALCL", "vendor_id": "ALCL", "equipment_id": "ISAM"})


def sc_unknown_instance(b):
    S(b, "omci_stats")["last_errors"] = [
        {"direction": "up", "class": 11, "instance": 0x0201, "action": 8, "result": 5, "clock_s": NOW - 20},
        {"direction": "up", "class": 11, "instance": 257, "action": 8, "result": 5, "clock_s": NOW - 21},   # ours: not raised
        {"direction": "up", "class": 84, "instance": 0x0301, "action": 8, "result": 5, "clock_s": NOW - 22},  # not a UNI
        {"direction": "up", "class": 11, "instance": 2, "action": 9, "result": 5, "clock_s": NOW - 23}]  # not a slot: not raised


def sc_fw_blocked(b):
    b["guard_log"] = "1790000000 mtd write /tmp/image1.img image1\n1790000001 fw_setenv committed_image\n"


def sc_fw_blocked_before_o5(b):
    """the r585 bench (BENCH_r585.md): no light, no OLT seen yet, an OLT download blocked at its Start and the store/commit
    commands after it; the ring holds 5 messages. One evidence line per kind with its count and age; the recording's
    held count is reported although the records are not read; recipe.json (no run yet) is not a missing input"""
    sc_no_light(b)
    S(b, "ngd")["olt"] = {"known": False}
    b["service_map"] = None
    b["trace"] = {"version": 1, "tool": "omci-utils-ng omci_trace 1.0", "ring": {"written": 5, "slots": 1023, "created_s": 30,
                  "enabled": True}, "skipped": 0, "records": [{"seq": 5, "clock_s": NOW - 1700, "dir": "up", "type": 23,
                                                             "class": 7, "inst": 0, "result": 3}]}
    b["guard_log"] = ("1789999980 fw_setenv image0_is_valid\n1789999990 fw_setenv image0_is_valid\n"
                      "1790000000 mtd write /tmp/image0.img /dev/mtd2\n1790000001 fw_setenv committed_image\n"
                      "1790000002 fw_setenv goi_config\n")


def guard_before_o5_ok(d):
    f = fid(d, "fw.push_blocked")
    ev = [(e["facts"]["kind"], e["facts"]["count"], e["text"]) for e in f["evidence"]]
    want = [("image_valid", 2, "Changing whether the backup copy may start — 2 times, last 28 minutes ago."),
            ("image_write", 1, "Writing new software to the backup copy — 28 minutes ago."),
            ("image_commit", 1, "Making the new software the one that starts — 28 minutes ago."),
            ("calibration", 1, "Replacing the module's saved optical calibration — 28 minutes ago.")]
    if ev != want:
        return "guard evidence %r" % ev
    if d["recording"] != {"available": True, "held": 5, "records": None, "reason": "not-registered"}:
        return "recording %r" % d["recording"]
    if d["inputs"]["missing"] != ["service_map"]:
        return "inputs.missing %r" % d["inputs"]["missing"]
    return None


def sc_persona(b):
    """TASKS #687 (W1064): omcid answers the OLT as the FGW6 (persona.json persona, STATUS_SCHEMA §24.1: its own template is the
    MIB in force, the row shape.template from model; its answer rule success): one information finding"""
    b["persona"]["persona"] = pv2("fgw6", "success", "model",
                                   not_delivered=[{"class": 82, "name": "PPTP video UNI"}, {"class": 90, "name": None}],
                                   accepted_unapplied=7)


def sc_persona_not_applied(b):
    """the persona's negative control: omcid.json names no device (no match) and the default policy accepted nothing -> no
    finding (TASKS #689: no persona = the answer rule "default")"""
    b["persona"]["persona"] = pv2(None, template_from="unit")


def sc_persona_named_template(b):
    """W1189 (R4): the FGW6 stays the base, but the owner named a MIB template (the row shape.template from unit): the OLT sees
    that template's equipment, not the device's -> no omcid.persona (its "the OLT sees that device's equipment" would be untrue)"""
    sc_persona(b)
    set_cell(b["persona"]["persona"], "shape.template", value="data_1g_8q.ini", frm="unit")


def strict_persona(b, refused):
    """W1079: persona.json persona of the STRICT answer persona (ma5671a_own, chosen by name — W1189 R1: its own MIB, the module's
    automatic template) holding these resource refusals (STATUS_SCHEMA §24 persona.refused[])"""
    b["persona"]["persona"] = pv2("ma5671a_own", "refuse", "module", refused_total=sum(r["count"] for r in refused),
                                   refused=refused)
    S(b, "omci_stats")["mib"] = {"resets": 1, "last_reset_s": NOW - 990, "uploads": 1, "last_upload_s": NOW - 980}


def sc_answer_persona(b):
    """W1079: the STRICT Huawei MA5671A answer persona (chosen by name) — the module's own MIB, stock2's answers, nothing stored,
    nothing refused for want of room -> no finding (omcid.persona speaks for a template persona only)"""
    strict_persona(b, [])


REFUSED_84 = {"class": 84, "name": "VLAN tagging filter data", "instance": 0x0101, "action": "set", "result": 3,
              "cause": "driver", "count": 2}


def sc_refused(b):
    """W1079 (Q2): the OLT's Set of a VLAN filter the hardware had no room for (the driver refused it: persona.refused[], cause
    driver) — refused to the OLT with the class's own code; the owner gets one warning naming the item"""
    strict_persona(b, [dict(REFUSED_84, last_s=NOW - 900)])


def refused_ok(d):
    f = fid(d, "omcid.refused")
    want = {"refused": 1, "items": [{"class": 84, "name": "VLAN tagging filter data", "instance": 257, "action": "set",
                                     "cause": "driver", "count": 2}]}
    if f["severity"] != "warn" or f["facts"] != want:
        return "refused finding %r %r" % (f["severity"], f["facts"])
    if ("1 request from the OLT" not in f["text"] or "VLAN tagging filter data (item 84, instance 0x0101)" not in f["detail"] or
            "had no room" not in f["detail"] or "is not delivered" not in f["detail"]):
        return "refused texts %r / %r" % (f["text"], f["detail"])
    if any(x["id"] == "omcid.persona" for x in d["findings"]):
        return "omcid.persona raised for an answer persona"
    return None


def sc_refused_stale(b):
    """negative control: the same refusal from a set-up the OLT has since restarted (last_s before omcid's newest MIB reset)
    -> no warning"""
    strict_persona(b, [dict(REFUSED_84, last_s=NOW - 2000)])


def sc_accepted_probes(b):
    """W1079: the default policy answered two probes as present (a Get of ME 441 twice — nobody created it) and nothing else:
    the information finding says the OLT asked ABOUT items, not for settings"""
    b["persona"]["persona"] = pv2(accepted_unapplied=2,
                                   accepted=[{"class": 441, "instance": 0, "action": "get", "result": 4, "count": 2}])


def accepted_probes_ok(d):
    f = fid(d, "omcid.accepted")
    if f["facts"].get("asked") != 2 or f["facts"]["accepted"] != 2:
        return "accepted facts %r" % f["facts"]
    # TASKS #716 (W1119 B2): by design, never "items it does not have"; a quiet line (Q24)
    if f["text"] != "The module answered 2 of the OLT's questions as present." or not f.get("quiet") or \
            "answered 2 questions about items nobody set up as present" not in f["detail"] or "Items: 441." not in f["detail"] or \
            "does not have" in f["text"] + f["detail"]:
        return "accepted texts %r / %r" % (f["text"], f["detail"])
    return None


def sc_accepted(b):
    """TASKS #689 (W1066): no persona — omcid's default policy answered 4 requests done and stored them (persona.json persona,
    accept "default"): one information finding naming how many and which items"""
    b["persona"]["persona"] = pv2(accepted_unapplied=4,
                                   accepted=[{"class": 292, "instance": 257, "action": "create", "result": 4, "count": 1},
                                             {"class": 11, "instance": 2, "action": "set", "result": 5, "count": 2},
                                             {"class": 11, "instance": 3, "action": "set", "result": 5, "count": 1}])


def accepted_ok(d):
    f = fid(d, "omcid.accepted")
    want = {"accepted": 4, "unlisted": 0, "classes": [11, 292],
            "names": [{"class": 11, "name": "Physical path termination point Ethernet UNI"},
                      {"class": 292, "name": "Dot1X performance monitoring history data"}],
            "requests": [{"class": 292, "instance": 257, "action": "create", "count": 1},
                         {"class": 11, "instance": 2, "action": "set", "count": 2},
                         {"class": 11, "instance": 3, "action": "set", "count": 1}]}
    if f["severity"] != "info" or f["facts"] != want:
        return "accepted finding %r %r" % (f["severity"], f["facts"])
    # TASKS #716 (W1119 B2): never "cannot carry out" / "do not reach the traffic" (a stored ME 171 is realised at the router
    # port, omcid_place.c R5); a quiet line (Q24), never a card of "What we found"
    if "keeps 4 settings" not in f["text"] or "Items: 11, 292." not in f["detail"] or not f.get("quiet") or \
            any(w in f["text"] + f["detail"] for w in ("does not have", "cannot carry out", "reach the traffic")):
        return "accepted texts %r / %r" % (f["text"], f["detail"])
    if any(x["id"] == "omcid.persona" for x in d["findings"]):
        return "omcid.persona raised without a persona"
    return None


def persona_ok(d):
    f = fid(d, "omcid.persona")
    want = {"name": "fgw6", "label": "MEO FGW6 (Altice Labs GR141IG)", "unsupported": "success", "accepted": 7,
            "not_delivered": [{"class": 82, "name": "PPTP video UNI"}, {"class": 90, "name": None}]}
    if f["severity"] != "info" or f["facts"] != want:
        return "persona finding %r %r" % (f["severity"], f["facts"])
    # TASKS #716 (W1119 B4): the physical limit by item number (no jargon), the answered requests kept as sent; quiet (Q24)
    if "7 requests" not in f["detail"] or "MEO FGW6" not in f["text"] or "no hardware for (items 82, 90)" not in f["detail"] or \
            not f.get("quiet") or "does not have" in f["detail"] or "without being carried out" in f["detail"]:
        return "persona texts %r / %r" % (f["text"], f["detail"])
    return None


# ---- THE ROUTER PLAN (W1189, W1272; one finding since TASKS #777 R1, W1279): what the ROUTER must do, from every source — the
# device in force (persona.json persona router_advice[], evidence model / maker / provisional) and the OLT's provisioning of THIS
# line (the Service Map's delivered multicast services: router VLAN, ME 309 attribute 1; evidence olt) — merged by kind on ONE
# precedence (olt > model > maker > provisional), a replaced row kept in the remaining row's `replaces[]`. Shown as advice the
# module cannot check, never applied, never "ask the operator". The device rows are the SHIPPED library's fgw6 entry (MEO's
# line: VLAN 12 tagged, DHCP, the vendor class meods00 not required, IGMP v2, and the gateway's MAC — provisional, one line)
FGW6_ADVICE = next(d for d in DEVICES if d["name"] == "fgw6")["router_advice"]
ADVICE_META = ("kind", "required", "evidence", "lines")


def plan_of(d):
    """the router plan's finding, checked for what every plan shares (info, service stage, no fix, never applied, the closing
    sentence, no ask) — (finding, None) or (None, why)"""
    f = fid(d, "router.advice")
    if not f:
        return None, "no router.advice"
    if f["severity"] != "info" or f["stage"] != "service" or f["fix"]["kind"] != "none" or f.get("applied"):
        return None, "finding %r" % ((f["severity"], f["stage"], f["fix"]["kind"]),)
    if not f["detail"].endswith("The module cannot check the router.") or \
            re.search(r"\b(ask|contact|call|request)\b", f["text"] + " " + f["detail"], re.I):
        return None, "texts %r / %r" % (f["text"], f["detail"])
    if set(f["facts"]) != {"device", "label", "advice", "unknown"}:
        return None, "facts members %r" % sorted(f["facts"])
    return f, None


def sc_router_advice(b):
    b["persona"]["persona"] = pv2("fgw6", "success", "model", router_advice=FGW6_ADVICE)


def router_advice_ok(d):
    f, e = plan_of(d)
    if e:
        return e
    adv = f["facts"]["advice"]
    # the device's rows in the entry's order — its igmp_version row replaced by the line's own (the base line's multicast
    # profile states IGMP v2): one igmp_version row, from the OLT, the device's v2 recorded in `replaces`
    dev = [(a["kind"], a["required"], a["evidence"]) for a in FGW6_ADVICE if a["kind"] != "igmp_version"]
    if [(x["kind"], x["required"], x["evidence"]) for x in adv if x["evidence"] != "olt"] != dev or \
            f["facts"]["device"] != "fgw6" or f["facts"]["unknown"] != 0:
        return "facts %r" % f["facts"]
    ver = [x for x in adv if x["kind"] == "igmp_version"]
    if [(x["evidence"], x["v"], x.get("replaces")) for x in ver] != [("olt", 2, [{"evidence": "model", "v": 2}])]:
        return "igmp_version rows %r" % ver
    t = f["detail"]
    if t.count("(IGMP version") != 1:
        return "the IGMP version said other than once: %r" % t
    for want in ("must use VLAN 12.", "must use DHCP.", 'DHCP vendor class "meods00". It may not be needed.',
                 "MAC address of the operator's own gateway. This is not yet confirmed.", "(IGMP proxy)"):
        if want not in t:
            return "detail lacks %r: %r" % (want, t)
    return None


# W1303 (W1310): the device chosen could not be used — its OEM table document did not load (persona.json persona.base.table)
def sc_persona_unusable(b):
    b["persona"]["persona"] = pv2(None, base={"by": "none", "table": {
        "device": "Nokia G-010G-D", "error": "the Nokia G-010G-D tables (/usr/share/omci-ng/oem_tables/x.json) are absent"}})


def persona_unusable_ok(d):
    f = fid(d, "id.persona_unusable")
    if f["severity"] != "warn" or f["fix"]["kind"] != "none" or f["facts"]["device"] != "Nokia G-010G-D" or \
            "are absent" not in (f["facts"]["error"] or ""):
        return "finding %r" % f
    if f["text"] != "The module cannot answer as a Nokia G-010G-D.":
        return "text %r" % f["text"]
    return None


def sc_router_advice_unknown(b):
    """a kind this assistant does not know (a later library) is counted, never guessed at; the known rows still said"""
    sc_router_advice(b)
    b["persona"]["persona"]["router_advice"] = [{"kind": "ipv6_mode", "required": True, "evidence": "model", "lines": 1}] + \
        FGW6_ADVICE[:1]


def router_advice_unknown_ok(d):
    f, e = plan_of(d)
    if e:
        return e
    if f["facts"]["unknown"] != 1 or [x["kind"] for x in f["facts"]["advice"] if x["evidence"] != "olt"] != ["wan_vlan"]:
        return "finding %r" % f["facts"]
    return None


def sc_router_advice_only_unknown(b):
    """negative control: only unknown kinds, on a line without TV -> no finding (nothing it can say)"""
    sc_router_advice(b)
    sc_router_tv_none(b)
    b["persona"]["persona"]["router_advice"] = [{"kind": "ipv6_mode", "required": True, "evidence": "model", "lines": 1}]


def sc_router_advice_no_olt_version(b):
    """W1272: the line's TV service has no multicast profile (no ME 310 — the router's joins unrestricted), so the line states no
    version: the device's igmp_version row stays, replacing nothing and replaced by nothing"""
    sc_router_advice(b)
    tv_svc(b)["igmp"] = mc_igmp(None, None, groups=0)


def router_advice_no_olt_version_ok(d):
    f, e = plan_of(d)
    if e:
        return e
    ver = [x for x in f["facts"]["advice"] if x["kind"] in ("igmp_version", "mld_version")]
    if [(x["kind"], x["evidence"], x["v"], "replaces" in x) for x in ver] != [("igmp_version", "model", 2, False)] or \
            "(IGMP version 2)." not in f["detail"] or "(IGMP proxy)" not in f["detail"]:
        return "plan %r" % ((f["facts"], f["detail"]),)
    return None


def sc_router_plan_olt_over_model(b):
    """TASKS #777 R1: the device in force says IGMP v3, the OLT's multicast profile on this line says v2 — ONE row, v2 from the
    OLT, the device's v3 kept as what it replaced (the old two findings said v2 in one and hid v3 by name in the other)"""
    sc_router_advice(b)
    b["persona"]["persona"]["router_advice"] = [dict(a, v=3) if a["kind"] == "igmp_version" else a for a in FGW6_ADVICE]


def router_plan_olt_over_model_ok(d):
    f, e = plan_of(d)
    if e:
        return e
    ver = [x for x in f["facts"]["advice"] if x["kind"] == "igmp_version"]
    if [(x["evidence"], x["v"], x["required"], x.get("replaces"), x.get("services")) for x in ver] != \
            [("olt", 2, True, [{"evidence": "model", "v": 3}], ["bp:0x0003"])]:
        return "igmp_version rows %r" % ver
    if "(IGMP version 2)." not in f["detail"] or "(IGMP version 3)" in f["detail"]:
        return "detail %r" % f["detail"]
    return None


def sc_router_plan_mld_beside_igmp(b):
    """an OLT profile that states only an MLD version (IPv6 TV) replaces no IGMP row: the device's IGMP v2 stays beside the
    line's MLD v2 (W1277 §1: the old suppression keyed both versions to one name)"""
    sc_router_advice(b)
    tv_svc(b)["igmp"] = mc_igmp(version=17)


def router_plan_mld_beside_igmp_ok(d):
    f, e = plan_of(d)
    if e:
        return e
    got = [(x["kind"], x["evidence"], x["v"], "replaces" in x) for x in f["facts"]["advice"]
           if x["kind"] in ("igmp_version", "mld_version")]
    if got != [("igmp_version", "model", 2, False), ("mld_version", "olt", 2, False)]:
        return "version rows %r" % got
    return None


def sc_router_plan_model_over_provisional(b):
    """the precedence holds inside the device's own rows too (model > maker > provisional): a model row and a provisional row of
    one kind give ONE row, the model's, the provisional one recorded; the maker row of another kind stays (nothing outranks it)"""
    sc_router_advice(b)
    b["persona"]["persona"]["router_advice"] = [
        {"kind": "wan_vlan", "vid": 10, "tagged": True, "required": True, "evidence": "provisional", "lines": 1},
        {"kind": "wan_vlan", "vid": 12, "tagged": True, "required": True, "evidence": "model", "lines": 1},
        {"kind": "wan_proto", "proto": "pppoe", "required": True, "evidence": "maker", "lines": 0}]
    sc_router_tv_none(b)


def router_plan_model_over_provisional_ok(d):
    f, e = plan_of(d)
    if e:
        return e
    got = [(x["kind"], x["evidence"], x.get("vid"), x.get("replaces")) for x in f["facts"]["advice"]]
    if got != [("wan_vlan", "model", 12, [{"evidence": "provisional", "vid": 10, "tagged": True}]),
               ("wan_proto", "maker", None, None)]:
        return "rows %r" % got
    if "VLAN 10" in f["detail"] or "not yet confirmed" in f["detail"]:
        return "the replaced row is said: %r" % f["detail"]
    return None


# ---- W1272 (TASKS #772, W1260 §6): the line's own rows — what the ROUTER must do for TV, from the OLT's provisioning (the
# Service Map's delivered multicast services) — never from a device entry; on a line without TV, nothing about TV. Every other
# scenario whose line carries the base map's TV service expects router.advice too: TV_LINE_SCENARIOS below
def tv_svc(b):
    return [x for x in b["service_map"]["services"] if x.get("mc")][0]


def router_tv_ok(items, words):
    """items = [(kind, {member: value})] in order — the plan's rows from the OLT (no device in force here: every row is the
    line's), every member but kind / required / evidence / lines, exactly"""
    def ok(d):
        f, e = plan_of(d)
        if e:
            return e
        if any(x.get("evidence") != "olt" for x in f["facts"]["advice"]) or f["facts"]["device"] is not None:
            return "a row not from the OLT: %r" % f["facts"]
        got = [(x["kind"], {k: v for k, v in x.items() if k not in ADVICE_META}) for x in f["facts"]["advice"]]
        if got != items:
            return "advice %r (want %r)" % (got, items)
        req = {x["kind"]: x["required"] for x in f["facts"]["advice"]}
        if req.get("igmp_snooping") is not False or not all(v for k, v in req.items() if k != "igmp_snooping"):
            return "required %r" % req
        for w in words:
            if w not in f["detail"]:
                return "detail lacks %r: %r" % (w, f["detail"])
        return None
    return ok


def sc_router_tv_vlan(b):
    """the base line: TV on the OLT's VLAN 200, passed to the router as it is, IGMP v2 (ME 309 0x0001)"""


def sc_router_tv_internet(b):
    """MEO's shape (W1260 §6): the internet on VLAN 12 tagged, and the TV reaching the router on the same VLAN 12, IGMP v3 —
    the proxy's upstream is the internet connection"""
    inet = b["service_map"]["services"][0]
    inet.update(us=[{"router_vid": 12, "olt_vid": 12, "pcp": None}], ds=[{"olt_vid": 12, "router_vid": 12}],
                purpose="internet", purpose_src="only_service", router={"vid": 12, "pcp": None})
    tv = tv_svc(b)
    tv.update(ds=[{"olt_vid": 12, "router_vid": 12}], router={"vid": 12, "pcp": None})
    tv["igmp"] = mc_igmp(version=3)


def sc_router_tv_untagged_noprofile(b):
    """the TV reaches the router untagged and no ME 310 names a profile: no version is stated, the proxy's upstream is untagged"""
    tv = tv_svc(b)
    tv.update(ds=[{"olt_vid": 200, "router_vid": "untagged"}])
    tv["igmp"] = mc_igmp(None, None, groups=0)


def sc_router_tv_mld(b):
    """an MLD v2 profile (ME 309 attribute 1 = 17): IPv6 TV — the firewall row is MLD / ff00::/8, the version MLD 2"""
    tv_svc(b)["igmp"] = mc_igmp(version=17)


def sc_router_tv_any(b):
    """every VID crosses (the map's "any"): the proxy names no single VLAN"""
    tv_svc(b).update(ds=[{"olt_vid": "any", "router_vid": "any"}])


def sc_router_tv_two(b):
    """two TV services on VLANs 200 and 300, both IGMP v2: one proxy row per VLAN, one version row naming both"""
    x = json.loads(json.dumps(tv_svc(b)))
    x.update(id="bp:0x0004", gems=[4093], gem_ports=[gem_port(4093, 4093, direction="down")],
             ds=[{"olt_vid": 300, "router_vid": 300}])
    b["service_map"]["services"].append(x)


def sc_router_tv_none(b):
    """negative control: a line without TV (the multicast service gone) -> nothing about TV"""
    b["service_map"]["services"] = [x for x in b["service_map"]["services"] if not x.get("mc")]


def sc_router_tv_not_delivered(b):
    """negative control: the TV service does not reach the router (a subscriber bound to no LAN) -> nothing about TV"""
    tv_svc(b).update(delivered="no", why="its subscriber is bound to no LAN port")


def sc_router_tv_absent_uni(b):
    """negative control: a TV service of a UNI the module lacks -> nothing about TV"""
    tv_svc(b).update(delivered="no", absent_uni=True, why="it serves UNI 0x0101, which this module does not have")


def no_router_tv(d):
    return None if fid(d, "router.advice") is None and "TV proxy" not in json.dumps(d) else "TV advice on a line without TV"


# ---- W1071 (TASKS #689, W1066): omcid's default policy answers a request the module cannot carry out as DONE and stores it, so
# the recording and the counters no longer show the refusal the self-repair findings read; the assistant reads omcid's own record
# of each (persona.json persona.accepted[], STATUS_SCHEMA §24) as the set-up's refusal instead. These cases are REAL corpus runs of
# OUR omcid on recorded OLT sessions (fixtures/w1071_*.json, fixtures/w1071_extract.py: the record, the Service Map, the newest
# 300 recorded messages); each one failed on the assistant before W1071, which read the answers alone
W1071_OLT = {"anime4000": {"known": True, "hex": "414c434c", "ascii": "ALCL", "vendor_id": "ALCL", "equipment_id": None,
                           "olt_version": None},
             "wacke": {"known": True, "hex": "5a544547", "ascii": "ZTEG", "vendor_id": "ZTEG", "equipment_id": None,
                       "olt_version": None}}


W1071_FIXTURES = {"anime4000_pptp": "fixtures/w1071_anime4000_pptp.json", "anime4000_veip": "fixtures/w1071_anime4000_veip.json",
                  "wacke_veip": "fixtures/w1071_wacke_veip.json",
                  # W1180 (TASKS #754): the unit's OWN documents of anime4000's r679 ISP line (fixtures/w1180_extract.py)
                  "anime4000_isp": "fixtures/w1180_anime4000_isp.json"}     # named whole: a built name is no reference (dead_check 2ks)


def w1071(b, name):
    """the base set with the corpus run's documents: omcid's newest MIB reset is the base one (NOW - 990), every time in the
    fixture is relative to it (W1180: a service's `traffic` times too)"""
    fx = json.load(open(os.path.join(HERE, W1071_FIXTURES[name])))
    t0 = NOW - 990
    S(b, "ngd")["olt"] = dict(W1071_OLT[name.split("_")[0]])
    b["service_map"] = dict(fx["service_map"], pid=1234, mib_gen=1, compiled_ms=(NOW - 900) * 1000, updated_s=NOW - 900)
    b["service_map"]["services"] = [dict(s, traffic=dict(s["traffic"], **{k: t0 + s["traffic"][k] for k in ("since_s", "checked_s")
                                                                          if isinstance(s["traffic"].get(k), int)}))
                                    if isinstance(s.get("traffic"), dict) else s for s in fx["service_map"]["services"]]
    # (the map's local-VLAN conflicts are not this signature's: the uni_type=pptp run has one — svc.conflict, whose detail is
    # omcid's own technical text, a separate question in W1071's report)
    b["service_map"]["conflicts"] = []
    om = S(b, "omci_stats")
    om["mib"] = {"resets": fx["mib"]["resets"], "last_reset_s": t0, "uploads": fx["mib"]["uploads"],
                 "last_upload_s": t0 + fx["mib"]["last_upload_s"]}
    om["last_errors"] = [dict(e, clock_s=t0 + e["clock_s"]) for e in fx["last_errors"]]
    b["trace"]["records"] = [dict(r, clock_s=t0 + r["clock_s"]) for r in fx["trace"]]
    b["persona"]["persona"] = dict(fx["persona"], accepted=[dict(a, last_s=t0 + a["last_s"]) for a in fx["persona"]["accepted"]])
    b["gpon"].update(fx["gpon"])


def sc_w1071_anime4000_pptp(b):
    """anime4000's Nokia (ALCL) OLT, 2026-10-16, replayed into OUR omcid with uni_type=pptp: it Creates the extended VLAN ME
    0x0e01 of association type 10 (its VEIP) — the module has no VEIP, the class refuses it (3), the default policy answers it
    done and stores it; it Sets VEIP 0x0e01 (5, stored). -> me.uni_type_veip (its fix) and me.unknown_instance_slot14, each from
    omcid's record; the omci stage warns as it did when omcid refused them"""
    w1071(b, "anime4000_pptp")


def sc_w1071_anime4000_pptp_stale(b):
    """negative control: the same record, every entry's newest request BEFORE omcid's newest MIB reset (a set-up the OLT has
    since restarted: the record outlives MIB resets) -> neither finding; the owner's record (omcid.accepted) still says it"""
    w1071(b, "anime4000_pptp")
    for a in b["persona"]["persona"]["accepted"]:
        a["last_s"] = NOW - 2000


def sc_w1071_anime4000_pptp_unlisted(b):
    """negative control (the record's cap): the same answers, the record lists none of them (accepted_unapplied counts them) —
    an answer 0 the record does not name cannot be told from a request carried out -> no finding; omcid.accepted says how many
    are no longer listed"""
    w1071(b, "anime4000_pptp")
    b["persona"]["persona"]["accepted"] = []


def sc_w1071_anime4000_pptp_persona(b):
    """negative control: the same record under a persona (accept promiscuous: the OEM's answers, omcid.persona's) -> not read
    as refusals"""
    w1071(b, "anime4000_pptp")
    b["persona"]["persona"].update(name="fgw6", label="MEO FGW6 (Altice Labs GR141IG)", oem="x")
    set_cell(b["persona"]["persona"], "unsupported", value="success", frm="model")
    set_cell(b["persona"]["persona"], "shape.template", value="fgw6.ini", frm="model")


def sc_w1071_anime4000_veip(b):
    """anime4000's line as it runs (uni_type=veip, VEIP 0x0e01): the OLT also provisions its ONT model's PPTP 0x0101-0x0104 —
    its Set of PPTP 0x0101 (5) is stored -> me.unknown_instance_slot1 from omcid's record, as when omcid refused it (the 10-13
    report's engine plan named the same slot); its ME 171 0x0e01 Create was CARRIED OUT (0, not in the record) -> no
    me.uni_type (negative control)"""
    w1071(b, "anime4000_veip")


def sc_w1071_wacke_veip(b):
    """Wacke's ZTE OLT on r660 in VEIP mode: it Sets PPTP 0x0001-0x0004 (5 each, stored). Those name no slot (0xNN01, NN 1-254)
    — me.unknown_instance was never raised for them (r599_wacke_veip) and is not now (negative control); omcid.accepted names
    them"""
    w1071(b, "wacke_veip")


# ---- W1180 (TASKS #754): an OLT that provisions BOTH UNI kinds — the services the module cannot place are a LOSS only when they
# carry a VLAN no delivered service carries, or when frames travel on their GEM ports; otherwise information
# (svc.absent_uni_duplicate). The unit's OWN documents of anime4000's r679 ISP line (fixtures/w1180_anime4000_isp.json,
# fixtures/w1180_extract.py): the VEIP set bp:0xe102 / 0xe103 / 0xe104 (VLANs 500 / 400 / 209) delivered; the Ethernet-UNI-1 set
# bp:0x1102 (500, GEM 263) / 0x1103 (209, GEM 284) placed nowhere; GEMs 263 / 284 carried 0 frames both ways (gpegtcg, tick 600)
W1180_DUP = ["bp:0x1102", "bp:0x1103"]


def w1180_svc(b, sid):
    return [s for s in b["service_map"]["services"] if s["id"] == sid][0]


def sc_w1180_anime4000_isp(b):
    """anime4000's ISP line as the unit ran it (r679, VEIP layout): the OLT also built its Ethernet-UNI-1 set, whose ME 171
    Creates (association type 2, PPTP 0x0101-0x0104) omcid's default policy stored, and its Set of PPTP 0x0101 (5, stored) —
    the two unicast services of that set carry VLANs 500 and 209, which the delivered VEIP set carries both ways, and no frame
    on their GEM ports -> svc.absent_uni_duplicate (info), NOT me.uni_type_pptp nor me.unknown_instance_slot1 (on r679 both
    warned, their fixes pointing at the UNI type and the slot — which his tracker settled is not a fix, H5)"""
    w1071(b, "anime4000_isp")


def w1180_dup_ok(dup, vids, carried_by):
    def ok(d):
        f = fid(d, "svc.absent_uni_duplicate")
        want = {"duplicates": dup, "vids": vids, "carried_by": carried_by, "since_s": NOW - 990 + 3}
        if f is None or f["severity"] != "info" or f["stage"] != "service" or f["facts"] != want or f["fix"]["kind"] != "none":
            return "svc.absent_uni_duplicate %r (want facts %r)" % (f and (f["severity"], f["facts"]), want)
        return None
    return ok


def sc_w1180_anime4000_isp_oldmap(b):
    """the same documents with the Service Map EXACTLY as r679's omcid wrote it (no `traffic` on the services it placed nowhere:
    an omcid before W1180) — whether the OLT uses them is not measured -> the r679 warnings as the unit raised them:
    me.uni_type_pptp (failed 4 = the four stored ME 171 Creates) and me.unknown_instance_slot1, each with `lost` bp:0x1102 /
    bp:0x1103; no svc.absent_uni_duplicate (a real loss is never hidden)"""
    w1071(b, "anime4000_isp")
    for sid in W1180_DUP:
        w1180_svc(b, sid)["traffic"] = None


def w1180_lost_ok(lost):
    def ok(d):
        f = fid(d, "me.uni_type_pptp")
        if f["facts"] != {"wants": "pptp", "has": "veip", "failed": 4, "stored": 4, "lost": lost} or \
                [e["code"] for e in f["evidence"]] != ["ev.uni_pointer", "ev.services_lost"] or \
                f["fix"].get("uci") != [["gpon", "onu", "uni_type", "pptp"]]:
            return "me.uni_type_pptp %r %r" % (f["facts"], [e["code"] for e in f["evidence"]])
        g = fid(d, "me.unknown_instance_slot1")
        if g["facts"].get("lost") != lost or g["severity"] != "warn":
            return "me.unknown_instance_slot1 %r" % g["facts"]
        return None
    return ok


def sc_w1180_anime4000_isp_frames(b):
    """mutant: one frame came on GEM 263 (bp:0x1102's) since the set-up — the OLT uses that service -> it is a loss again:
    me.uni_type_pptp / me.unknown_instance_slot1 with lost bp:0x1102; bp:0x1103 still a duplicate"""
    w1071(b, "anime4000_isp")
    w1180_svc(b, "bp:0x1102")["traffic"].update(state="seen", arrived=1)


def sc_w1180_anime4000_isp_sent(b):
    """mutant: one frame LEFT on GEM 263 toward the OLT -> the same loss"""
    w1071(b, "anime4000_isp")
    w1180_svc(b, "bp:0x1102")["traffic"].update(state="seen", sent=1)


def sc_w1180_anime4000_isp_unknown(b):
    """mutant: the GEM-port read failed (state unknown, read_failed) — not measured -> the loss, never information"""
    w1071(b, "anime4000_isp")
    w1180_svc(b, "bp:0x1102")["traffic"].update(state="unknown", reason="read_failed", arrived=None, sent=None)


def sc_w1180_anime4000_isp_vlan(b):
    """mutant: bp:0x1103 carries VLAN 300, which no delivered service carries -> a loss: lost bp:0x1103; bp:0x1102 (500) still a
    duplicate"""
    w1071(b, "anime4000_isp")
    w1180_svc(b, "bp:0x1103")["plan"]["vids"] = [300]


def sc_w1180_anime4000_isp_upstream(b):
    """mutant: the delivered VEIP service of VLAN 209 (bp:0xe104) carries it downstream only — bp:0x1103's GEM port is two-way,
    so its upstream is carried by nothing -> a loss: lost bp:0x1103"""
    w1071(b, "anime4000_isp")
    w1180_svc(b, "bp:0xe104")["us"] = []


def sc_w1180_anime4000_isp_carrier_no(b):
    """mutant: the VEIP service of VLAN 209 (bp:0xe104) is not delivered — a VLAN set up but not reaching the router covers
    nothing -> a loss: lost bp:0x1103"""
    w1071(b, "anime4000_isp")
    w1180_svc(b, "bp:0xe104")["delivered"] = "no"


def sc_w1180_anime4000_isp_anyfilter(b):
    """mutant: bp:0x1102's ANI port admits every VID (plan.any) — its VLANs are not known -> a loss: lost bp:0x1102"""
    w1071(b, "anime4000_isp")
    w1180_svc(b, "bp:0x1102")["plan"].update(any=True, vids=[])


# ---- W1334 part K2 (omcid_place.h R5, THE ROUTER'S BRIDGE): once the VEIP's bridge is the router's (anime4000's 11-06 / 11-08
# lines with the identity only), UNI-1's services on the module's own PPTP are of a SECOND bridge — absent_uni false, reason
# same_vlan (the router gets their VLANs from the VEIP's services) or other_bridge (a VLAN the router's bridge lacks). The W1180
# documents with that map: the same three tests make same_vlan ones information (svc.same_vlan), a frame on their GEM ports or
# an other_bridge one a loss the stage counts
K2_WHY = {"same_vlan": "the router already gets VLAN %d from another service (bridge port 0x%04x). The OLT set it up for two ports "
                        "of its own device",
          "other_bridge": "the OLT set it up for another port of its own device. The module's one router port carries other "
                          "services, so it does not reach the router"}   # omcid_place.c svc_other_bridge's words


def k2_second_bridge(b, reasons):
    w1071(b, "anime4000_isp")
    for sid, (v, tw) in zip(W1180_DUP, ((500, 0xe102), (209, 0xe104))):
        x = w1180_svc(b, sid)
        r = reasons.get(sid, "same_vlan")
        x.update(absent_uni=False, reason=r, why=K2_WHY[r] % (v, tw) if r == "same_vlan" else K2_WHY[r])


def k2_same_ok(dup, vids, carried_by):
    def ok(d):
        f = fid(d, "svc.same_vlan")
        want = {"duplicates": dup, "vids": vids, "carried_by": carried_by, "since_s": NOW - 990 + 3}
        if f is None or f["severity"] != "info" or f["stage"] != "service" or f["facts"] != want or f["fix"]["kind"] != "none":
            return "svc.same_vlan %r (want facts %r)" % (f and (f["severity"], f["facts"]), want)
        return None
    return ok


def sc_k2_same_vlan(b):
    """UNI-1's 500 and 209 on a second bridge, same_vlan, no frame on their GEM ports -> svc.same_vlan (info), the stage ok (not
    the stage's verdict), no svc.absent_uni_duplicate (their point is the module's)"""
    k2_second_bridge(b, {})


def sc_k2_same_vlan_frames(b):
    """mutant: a frame came on GEM 263 (bp:0x1102) — the OLT uses that service: a loss the stage counts (svc.partial,
    svc.not_delivered_bp:0x1102); bp:0x1103 still information"""
    k2_second_bridge(b, {})
    w1180_svc(b, "bp:0x1102")["traffic"].update(state="seen", arrived=1)


def sc_k2_other_bridge(b):
    """bp:0x1103 carries VLAN 300, which the router's bridge does not carry (reason other_bridge) -> a loss the stage counts;
    bp:0x1102 still information"""
    k2_second_bridge(b, {"bp:0x1103": "other_bridge"})
    w1180_svc(b, "bp:0x1103")["plan"]["vids"] = [300]


# ---- TASKS #878 item 1 (W1460 part H1): THE 802.1p MAPPER'S P-BIT GAP. omcid's map says the base line's service (here VLAN 10,
# tagged at the router, on mapper 2) is not delivered with reason pbit_gap: its upload reaches the mapper with p-bit 0, whose slot
# names no GEM port (omcid_place.c svc_pbit_gap; its words and pbit_gap member as omcid_svc.c gap_json writes them). The finding
# svc.pbit_gap_10 offers ONE fix, the owner's tvlan re-marking on the journal's trial; never svc.not_delivered_one
PBIT_GAP_WHY = ("upstream frames reach mapper 0x0002 with p-bit 0, which has no GEM port (p-bits 2,3,4,5,6,7 have one): the OLT "
                "never receives them")


def pbit_gap_line(b, router_vid=10, slots=(2, 3, 4, 5, 6, 7), to_pbit=2, router_own=True, tvlan=None):
    s = b["service_map"]["services"][0]
    s.update(us=[{"router_vid": 10, "olt_vid": 10, "pcp": None}], ds=[{"olt_vid": 10, "router_vid": 10}], delivered="no",
             why=PBIT_GAP_WHY, decision="not_delivered", reason="pbit_gap", router=None,
             delivery={"choice": "none", "by": "engine", "olt_vid": 10, "outer": None},
             pbit_gap={"pbit": 0, "slots": list(slots), "to_pbit": to_pbit, "router_vid": router_vid, "router_own": router_own,
                       "unmarked": router_vid == "untagged"})
    s["gem_ports"] = [gem_port(1101, 1101, (32768, 1024), slots)]
    s["plan"] = {"point": None, "any": False, "vids": [10], "olt": []}
    producer_shaped(b["service_map"])   # (the new GEM port's members omcid writes)
    if tvlan is not None:
        b["gpon"]["tvlan"] = tvlan


def sc_pbit_gap(b):
    """the gap on VLAN 10, the router's own priority 0, slots 2-7 -> svc.pbit_gap_10, fix tvlan 10:10@2 (no pair before)"""
    pbit_gap_line(b)


def sc_pbit_gap_pairs(b):
    """the owner's pairs kept, his earlier pair for VLAN 10 (10:10@1, the gap again) replaced -> tvlan 20:21,x:46,10:10@2"""
    pbit_gap_line(b, router_own=False, tvlan="20:21, 10:10@1 ,x:46")


def sc_pbit_gap_untagged(b):
    """the router sends the service untagged (the module's untagged rule has no priority of the owner's) -> the finding, no fix"""
    pbit_gap_line(b, router_vid="untagged", router_own=False)


def sc_pbit_gap_no_slot(b):
    """no priority has a channel at all -> the finding, no fix (only the operator can add one)"""
    pbit_gap_line(b, slots=(), to_pbit=None)


def pbit_gap_ok(value, detail_has=()):
    """svc.pbit_gap_10: its facts from the map, and its fix — the tvlan `value` on the journal's trial (tier 1, olt_sees), or none
    (value None); its detail holds each of `detail_has`; and no svc.not_delivered_one for the service"""
    def ok(d):
        f = fid(d, "svc.pbit_gap_10")
        if f is None or f["severity"] != "warn" or f["stage"] != "service" or f["code"] != "svc.pbit_gap":
            return "svc.pbit_gap_10 missing or wrong (%r)" % (f and (f["severity"], f["stage"], f["code"]))
        x = f["facts"]
        if x.get("id") != "bp:0x0002" or x.get("vid") != 10 or x.get("pbit") != 0 or not isinstance(x.get("slots"), list):
            return "svc.pbit_gap_10 facts %r" % x
        fx = f["fix"]
        if value is None:
            if fx["kind"] != "none" or fx.get("risk") is not None:
                return "svc.pbit_gap_10: a fix where none fits (%r)" % fx
        elif (fx["kind"] != "uci" or fx.get("uci") != [["gpon", "onu", "tvlan", value]] or fx.get("trial") is not True or
              fx.get("tier") != 1 or fx.get("risk") != "olt_sees" or fx.get("label_code") != "fix.remark_priority" or
              fx.get("effect") != "live" or TRIAL_TEXT not in f["detail"]):
            return "svc.pbit_gap_10 fix %r (want tvlan %r on trial)" % (fx, value)
        for t in detail_has:
            if t not in f["detail"]:
                return "svc.pbit_gap_10 detail lacks %r: %r" % (t, f["detail"])
        if fid(d, "svc.not_delivered_bp:0x0002"):
            return "svc.not_delivered_bp:0x0002 beside svc.pbit_gap_10"
        return None
    return ok


def default_record(b, accepted):
    """persona.json persona of the default policy holding these stored requests (STATUS_SCHEMA §24)"""
    b["persona"]["persona"] = pv2(accepted_unapplied=sum(a["count"] for a in accepted), accepted=accepted)


def sc_veip_pointer_stored(b):
    """W1071 -> W1101 (TASKS #699, Q24): veip_pointer's Create (ME 171, association type 10, pointer VEIP 0x0e01 the stick lacks)
    answered DONE (0) — omcid's default policy stored it, its record says so (result 3) — while the OLT's service is delivered
    (the base map): a stored request that costs no service is information -> no me.unknown_instance, the omci stage ok (the
    module answered it: no "refused" count), omcid.accepted names it (W1100 W1 / W3). (no corpus session carries this shape under
    the default policy: anime4000's 10-11 VEIP pointer is a snapshot value, W1071)"""
    sc_veip_pointer(b)
    b["trace"]["records"][13]["result"] = 0
    default_record(b, [{"class": 171, "instance": 257, "action": "create", "result": 3, "count": 1, "last_s": NOW - 982}])


def veip_pointer_stored_ok(d):
    o = d["stages"][2]["facts"]
    if o.get("stored_writes") != 1 or o.get("errors") != 0 or "refused_shown" in o:
        return "omci stage facts %r" % o
    return None


def lost_service(b, cls, inst, sid="bp:0x1102"):
    """a service of the OLT's that does not reach the router because the point the OLT bound it to (W1090 plan.point) is one the
    module lacks (absent_uni) — what a stored request on that point costs (W1101 stored_cost)"""
    svc_extra(b, id=sid, absent_uni=True, why="it serves 0x%04x, which this module does not have" % inst, stored=False,
              plan={"point": {"class": cls, "inst": inst, "present": False}, "any": False, "vids": [], "olt": []},
              decision="not_delivered", reason="needs_uni", purpose="internet", purpose_src=None, router=None)


def sc_veip_pointer_stored_lost(b):
    """W1101: the same stored Create, and the Service Map shows the cost — the OLT's service on VEIP 0x0e01 (slot 14) does not
    reach the router -> me.unknown_instance_slot14 (warn) with its fix, `lost` and ev.services_lost; the omci stage still ok"""
    sc_veip_pointer_stored(b)
    lost_service(b, 329, 0x0e01)


def veip_pointer_stored_lost_ok(d):
    f = fid(d, "me.unknown_instance_slot14")
    ev = [(e["code"], e["facts"]) for e in f["evidence"]]
    if ev != [("ev.veip_pointer_stored", {"slot": 14, "stored": 1}), ("ev.services_lost", {"lost": ["bp:0x1102"]})] or \
            f["facts"].get("stored") != 1 or f["facts"].get("lost") != ["bp:0x1102"] or f["severity"] != "warn" or \
            f["fix"].get("uci") != [["gpon", "onu", "pon_slot", "14"]]:
        return "finding %r" % ((f["facts"], f["evidence"], f["fix"].get("uci")),)
    return veip_pointer_stored_ok(d)


def sc_veip_pointer_stored_other_slot(b):
    """negative control: a lost service, but on a point of ANOTHER slot (VEIP 0x0f01) — numbering the port as slot 14 would not
    deliver it -> no me.unknown_instance_slot14"""
    sc_veip_pointer_stored(b)
    lost_service(b, 329, 0x0f01)


def sc_veip_pointer_stored_ignored(b):
    """W1232, W1334 §5.6 R4: the lost service on slot 14 under the device's own template (persona.json persona: the row shape.template from model,
    its pon_slot / ip_hosts null: no slot set) -> the owner's slot transforms that template too: the finding with its fix,
    current null (the template's slot) — until R4 the model was named as what decides, with no setting change. (Its port type
    unpublished, as an older omcid writes it: the router point's kind stands for it, so the slot is this scenario's one question)"""
    sc_veip_pointer_stored_lost(b)
    shape_rows(b["persona"]["persona"], "model", template="fgw6.ini", uni_type=None, veip_layout=None, pon_slot=None,
               ip_hosts=None)


def sc_veip_pointer_stored_module_mib(b):
    """W1232: a module template the base names (the row shape.template from model, its ip_hosts an int — omcid_config.c: the slot and IP-host
    transforms apply, only the port type is the template's) -> gpon.onu.pon_slot is read: the finding with its fix; the slot in
    force is the shape's (3: the base's own pon_slot, no option set), never the raw option's"""
    sc_veip_pointer_stored_lost(b)
    b["gpon"].pop("pon_slot", None)
    shape_rows(b["persona"]["persona"], "model", template="data_1v_8q.ini", uni_type=None, veip_layout=None, pon_slot=3,
               ip_hosts=1)


def no_change_ok(fid_, by, current_key=None, current=None):
    """W1232 (W1228 §4 C2): a finding whose option the shape in force does not read — kept, NO setting change, the decider in
    facts.decided_by and its sentence in the detail (W1334 §5.6 R4: only the port type, under a template named in the settings)"""
    words = {"template": "The template chosen in the settings decides this; choose another template to change it."}

    def ok(d):
        f = fid(d, fid_)
        if f is None:
            return "no %s" % fid_
        fx = f["fix"]
        if fx.get("kind") != "none" or fx.get("label_code") != "fix.none" or "uci" in fx:
            return "%s offers a change %r" % (fid_, fx)
        if f["facts"].get("decided_by") != by or not f["detail"].endswith(words[by]):
            return "%s decided_by %r detail %r" % (fid_, f["facts"].get("decided_by"), f["detail"])
        if current_key and f["facts"].get(current_key) != current:
            return "%s %s %r (want %r)" % (fid_, current_key, f["facts"].get(current_key), current)
        return None
    return ok


def read_ok(fid_, key=None, want=None, uci=None):
    """W1334 §5.6 R4: a finding whose option the shape in force READS — no decider, no decider's sentence; `key` its fact `want`;
    `uci` its fix's writes (None = not compared)"""
    def ok(d):
        f = fid(d, fid_)
        if f is None:
            return "no %s" % fid_
        if "decided_by" in f["facts"] or "decides this" in f["detail"]:
            return "%s names a decider: %r / %r" % (fid_, f["facts"].get("decided_by"), f["detail"])
        if key and f["facts"].get(key) != want:
            return "%s %s %r (want %r)" % (fid_, key, f["facts"].get(key), want)
        if uci is not None and f["fix"].get("uci") != uci:
            return "%s fix %r (want %r)" % (fid_, f["fix"].get("uci"), uci)
        return None
    return ok


def shape_rows(p, frm, **vals):
    """persona p's shape rows (STATUS_SCHEMA §24.1 persona.cells[]: shape.template … shape.ip_hosts) in force with these values,
    each from `frm` (unit · model · module) — a number as the renderer writes it, its decimal text (omcid_profile.c cell_shape)"""
    for k, v in vals.items():
        set_cell(p, "shape." + k, value=str(v) if isinstance(v, int) else v, frm=frm)


def pv_shape(b, frm="module", **shape):
    """persona.json persona with this resolved shape (its rows, STATUS_SCHEMA §24.1); the rest as the default policy writes it"""
    sh = {"template": None, "uni_type": None, "veip_layout": None, "pon_slot": None, "ip_hosts": 1}
    sh.update(shape)
    b["persona"]["persona"] = pv2(None, template_from=frm)
    shape_rows(b["persona"]["persona"], frm, **sh)


def sc_uni_type_shape_pptp(b):
    """W1232 (W1231 C2): a VEIP model with NO gpon.onu.uni_type option — the base gives veip, omcid's resolved shape says so
    (the row shape.uni_type veip, the automatic VEIP template) — and the OLT's bridge port to a PPTP is refused -> judged by the
    shape in force: me.uni_type_pptp, has veip, its fix (the option is read). Reading the raw option took this module for a
    PPTP one and stayed silent"""
    b["trace"]["records"][11]["result"] = 3          # the base trace's bridge port at PPTP 0x0101 (TP type 1), refused
    b["gpon"].pop("uni_type", None)
    pv_shape(b, template="data_1v_8q.ini", uni_type="veip", veip_layout="stock")


def uni_type_shape_pptp_ok(d):
    f = fid(d, "me.uni_type_pptp")
    if f is None or f["facts"].get("has") != "veip" or f["fix"].get("uci") != [["gpon", "onu", "uni_type", "pptp"]] or \
            "decided_by" in f["facts"]:
        return "me.uni_type_pptp %r" % (f and (f["facts"], f["fix"]),)
    return None


def sc_uni_type_shape_veip(b):
    """negative control: the OLT points at a VEIP and the shape in force IS a VEIP (no option set) -> no me.uni_type"""
    sc_uni_type(b)
    b["gpon"].pop("uni_type", None)
    pv_shape(b, template="data_1v_8q.ini", uni_type="veip", veip_layout="stock")


def sc_uni_type_model(b):
    """W1232, W1334 §5.6 R4: the OLT's VEIP pointer refused under the device's own template (the row shape.template from model, its port type its
    router point's: pptp, as omcid writes it) — the owner's port type wins over that template too: the finding with its fix (has
    pptp, uni_type veip, tier 2), no decider. Until R4 the model's layout decided it, with no setting change"""
    sc_uni_type(b)
    pv_shape(b, "model", **{"template": "fgw6.ini", "uni_type": "pptp", "ip_hosts": None})


def sc_uni_type_template(b):
    """W1232: the same under a MIB template named in the settings (the row shape.template from unit) -> decided_by template"""
    sc_uni_type(b)
    pv_shape(b, "unit", **{"template": "data_1g_8q.ini"})


def sc_veip_pointer_model(b):
    """W1232, W1334 §5.6 R4: the refused VEIP pointer of slot 14 under the device's own template -> me.unknown_instance_slot14
    with its fix (the owner's slot transforms that template too), current null (the template's slot). (Its port type unpublished:
    the router point's kind stands for it — the slot is the one question)"""
    sc_veip_pointer(b)
    pv_shape(b, "model", **{"template": "fgw6.ini", "ip_hosts": None})


def sc_ip_hosts_model(b):
    """W1232, W1334 §5.6 R4: the ZTE IP-host refusals under the device's own template (its IP hosts are the template's while none
    are added: shape.ip_hosts null) -> me.ip_hosts, current null, no offer (the template's count is not known), no decider"""
    sc_ip_hosts(b)
    pv_shape(b, "model", **{"template": "zte.ini", "uni_type": "pptp", "ip_hosts": None})


def sc_ip_hosts_shape(b):
    """W1232: the IP hosts in force come from omcid's shape (3, the base's own count — no option set) -> current 3, no offer"""
    sc_ip_hosts(b)
    pv_shape(b, ip_hosts=3)


# W1334 §5.6 (part R2a): the four persona.json documents omcid's RENDERER itself writes (tests/persona_cells, part O5a (4): its unit
# test t_persona_cells_fixtures fails when a committed file is not its output) — the rows in their own text forms, never this
# file's builder: what proves the assistant reads the form omcid writes
PERSONA_FIXTURES = os.path.join(NG, "tests", "persona_cells")


def renderer_persona(name):
    return json.load(open(os.path.join(PERSONA_FIXTURES, "persona.%s.json" % name)))["persona"]


# the identity fix's members, every one (W1334 §5.6: one asked value, the model — no member names another value to take)
IDENT_FIX_KEYS = {"tier", "kind", "label_code", "label", "ask", "effect", "observe_first", "risk", "tier_label"}   # (the last two:
# finding()'s, from the tier)


def sc_ip_hosts_rows_model(b):
    """part R2a: the ZTE IP-host refusals under the renderer's own model document (persona.model.json: the row shape.ip_hosts
    "2" — the decimal text omcid writes —, the model's own template, the answer rule refuse) -> me.ip_hosts current 2, offer 3;
    omcid.persona names the model, its answer rule the row's `refuse`"""
    sc_ip_hosts(b)
    b["persona"]["persona"] = renderer_persona("model")


def sc_veip_pointer_stored_named(b):
    """W1189 (R4): a template the owner named takes the owner's pon_slot transform (the row shape.template from unit) -> the
    finding stays"""
    sc_veip_pointer_stored_lost(b)
    set_cell(b["persona"]["persona"], "shape.template", frm="unit")


def sc_veip_pointer_stored_oldmap(b):
    """W1101: a Service Map without `plan` (before W1090) cannot say which point a lost service is on: an absent_uni service not
    delivered counts (W1071's verdict) -> me.unknown_instance_slot14"""
    sc_veip_pointer_stored(b)
    svc_extra(b, absent_uni=True, why="it serves VEIP 0x0e01, which this module does not have")


def sc_ip_hosts_stored(b):
    """W1071 -> W1101: ip_hosts with its instance-2 request a Set omcid's default policy answered done and stored (the record:
    result 5) and instance 1 still a refused Get (a probe) -> the finding from the refused Get alone (answers 1, highest
    instance 1, offer 2): the stored Set costs no service (the fix's IP hosts have no interface), so it is omcid.accepted's
    information and never moves the omci stage"""
    sc_ip_hosts(b)
    S(b, "omci_stats")["last_errors"] = S(b, "omci_stats")["last_errors"][:1]
    default_record(b, [{"class": 134, "instance": 2, "action": "set", "result": 5, "count": 1, "last_s": NOW - 22}])


def ip_hosts_stored_ok(d):
    f = fid(d, "me.ip_hosts")
    ev = [(e["code"], e["facts"]) for e in f["evidence"]]
    if ev != [("ev.ip_hosts", {"answers": 1, "max_instance": 1})] or "stored" in f["facts"] or f["facts"].get("offer") != 2:
        return "evidence %r facts %r" % (ev, f["facts"])
    return None


W1071_LOST_VEIP = ["bp:0xe102", "bp:0xe103", "bp:0xe104"]   # the map's unicast services on VEIP 0x0e01, not delivered


def w1071_uni_ok(d):
    # W1101: the stored requests still raise both findings — the map shows what they cost (no `plan` in these maps: every
    # absent_uni unicast service not delivered counts) — but never the omci stage (OK5: the module answered them)
    f = fid(d, "me.uni_type_veip")
    if f["facts"] != {"wants": "veip", "has": "pptp", "failed": 1, "stored": 1, "lost": W1071_LOST_VEIP} or \
            f["fix"].get("uci") != [["gpon", "onu", "uni_type", "veip"]]:
        return "me.uni_type_veip %r %r" % (f["facts"], f["fix"].get("uci"))
    ev = [(e["code"], e["facts"]) for e in f["evidence"]]
    # (accepted 1: its bridge port to the VEIP, ME 47 0x0e01, the placement carried out — answered 0, not in the record)
    if ev != [("ev.uni_pointer", {"wants": "veip", "has": "pptp", "failed": 1, "stored": 1, "accepted": 1}),
              ("ev.services_lost", {"lost": W1071_LOST_VEIP})]:
        return "me.uni_type_veip evidence %r" % ev
    g = fid(d, "me.unknown_instance_slot14")
    if g["facts"].get("stored") != 1 or g["facts"].get("answers") != 1 or g["facts"].get("lost") != W1071_LOST_VEIP or \
            [e["code"] for e in g["evidence"]] != ["ev.unknown_instance_stored", "ev.services_lost"]:
        return "me.unknown_instance_slot14 %r %r" % (g["facts"], [e["code"] for e in g["evidence"]])
    o = d["stages"][2]["facts"]
    if o.get("stored_writes") != 43 or o.get("errors") != 0:   # every request of the record (43 = accepted_unapplied), none an error
        return "omci stage stored_writes %r errors %r" % (o.get("stored_writes"), o.get("errors"))
    if any(r.get("result") == 0 for r in d["refusals"]):
        return "a stored request among the answers the OLT received: %r" % d["refusals"]
    return None


def w1071_unlisted_ok(d):
    f = fid(d, "omcid.accepted")
    if f["facts"].get("unlisted") != f["facts"].get("accepted") or not f["facts"].get("accepted"):
        return "omcid.accepted %r" % f["facts"]
    return None


def w1071_veip_ok(d):
    g = fid(d, "me.unknown_instance_slot1")
    if g["facts"] != {"slot": 1, "current": None, "answers": 1, "stored": 1, "lost": ["bp:0x1102", "bp:0x1103"]} or \
            [e["code"] for e in g["evidence"]] != ["ev.unknown_instance_stored", "ev.services_lost"] or \
            g["fix"].get("uci") != [["gpon", "onu", "pon_slot", "1"]]:
        return "me.unknown_instance_slot1 %r %r" % (g["facts"], [e["code"] for e in g["evidence"]])
    return None


def sc_guard_off(b):
    b["gpon"]["olt_fw_guard"] = "0"


def oltreq_doc(rdebug_sets, last_up_s, first_up_s, command="display current-config"):
    """TASKS #622: omcid's olt_requests.json with ME 158 Sets (the shape of STATUS_SCHEMA §25, the fields the assistant reads)"""
    ent = lambda seq, up: {"seq": seq, "kind": "remote_debug", "class": 158, "instance": 0, "action": 8, "what": "set",
                           "result": 0, "format": None, "command": command, "note": None, "up_s": up, "wall_s": None}
    return env("olt_requests", PID_NGD, {
        "counts": {"requests": rdebug_sets, "remote_debug_sets": rdebug_sets, "remote_debug_commands": rdebug_sets,
                   "sw_download_starts": 0, "sw_download_ends": 0, "sw_activates": 0, "sw_commits": 0, "sw_kept": 0,
                   "sw_failed": 0},
        "remote_debug": {"executed": False, "last": ent(rdebug_sets, last_up_s)},
        "recent": [ent(1, first_up_s), ent(rdebug_sets, last_up_s)],
        "sw_download": None, "pretend": None})


def sc_remote_control(b):
    """TASKS #600: the OLT addressed remote-control MEs — ME 65437 in omcid's olt_requests.json remote_control (TASKS #632
    N2.3), ME 158 (TASKS #622) in the same document. A WARN finding olt.remote_control with one evidence line per attempt; the
    stick runs nothing; the ME 158 command never reaches the finding. OK5 otherwise."""
    b["oltreq"] = oltreq_doc(3, NOW - 60, NOW - 300)
    S(b, "oltreq")["remote_control"] = {"watching": True, "dropped": 0, "items": [
        {"class": 65437, "instance": 0, "action": 4, "n": 1, "first_s": NOW - 120, "last_s": NOW - 120, "olt": "ALCL"}]}


def remote_control_ok(d):
    f = fid(d, "olt.remote_control")
    if f["severity"] != "warn":
        return "severity %r" % f["severity"]
    if f["facts"].get("classes") != ["65437", "158"] or f["facts"].get("watching") is not True:
        return "facts %r" % f["facts"]
    e158 = [e for e in f["evidence"] if e.get("facts", {}).get("class") == 158]
    if len(e158) != 1 or e158[0]["facts"].get("count") != 3 or e158[0]["facts"].get("first_s") != NOW - 300 or \
            e158[0]["facts"].get("last_s") != NOW - 60 or "(3 times)" not in e158[0].get("text", ""):
        return "the ME 158 evidence (omcid's record) %r" % e158
    if "display current-config" in json.dumps(f):
        return "the ME 158 command leaked into the finding"
    kinds = [e["code"] for e in f["evidence"]]
    if kinds != ["ev.remote_control", "ev.remote_control"]:
        return "evidence %r" % kinds
    if f["fix"]["kind"] != "none":
        return "fix %r" % f["fix"]
    # the daemon posts only the message header, so no attribute VALUE can appear in the finding: no facts key carries one
    # (class/instance/action/n/first_s/last_s/ago_s/olt/count/classes/watching only — never command/value/reply/hex/text)
    banned = {"command", "value", "reply", "hex", "text", "data"}
    for facts in [f["facts"]] + [e.get("facts", {}) for e in f["evidence"]]:
        leaked = banned & set(facts)
        if leaked:
            return "a value field leaked into the finding: %s" % sorted(leaked)
    return None


def sc_omcid_not_answering(b):
    """TASKS #583 (W740): rpcd's back-off after omcid did not answer it (opts.omcid_answering false)"""
    b["run_opts"] = {"omcid_answering": False}


def sc_uni_type(b):
    recs = b["trace"]["records"]
    recs[10]["attrs"] = {"3": 11, "4": 257}                   # the bridge port points at a VEIP
    recs[11]["result"] = 3                                    # parameter error
    b["gpon"]["uni_type"] = "pptp"


def sc_uni_type_accepted(b):
    """negative control: the VEIP pointer was accepted and the VLAN rules are on -> the recipes re-point it (K10)"""
    b["trace"]["records"][10]["attrs"] = {"3": 11}


def sc_uni_type_routed(b):
    """TASKS #696: the same refused VEIP pointer, but omcid's Service Map says it routed the OLT's services on that VEIP (absent
    here) to the module's own port and no unicast service is left on a UNI it lacks -> a request that costs no service: no
    me.uni_type (decision Q24)"""
    sc_uni_type(b)
    b["service_map"]["router_point"] = {"class": 11, "inst": 257, "source": "routed", "held": False,
                                        "why": "the OLT put its services (1) on VEIP 0x0101, which this module does not have",
                                        "plan": [{"port": 2, "bridge": 1, "class": 329, "inst": 257, "present": False,
                                                  "services": 1}]}
    b["service_map"]["lan"] = {"bridge": 1, "port": 61440, "rule": "R5"}


def sc_uni_type_stored(b):
    """W1101 (TASKS #699, W1100 W4): the bridge port's Create pointing at a VEIP answered DONE and stored by omcid's default policy
    while the OLT's service is delivered (the base map) -> no me.uni_type, the omci stage ok: a stored request that costs no
    service is no warning (Q24)"""
    sc_uni_type(b)
    b["trace"]["records"][11]["result"] = 0
    default_record(b, [{"class": 47, "instance": 1, "action": "create", "result": 3, "count": 1, "last_s": NOW - 983}])


def sc_uni_type_stored_lost(b):
    """W1101: the same stored Create, and the map shows the cost — the OLT's service on its VEIP 0x0101 does not reach the
    router -> me.uni_type_veip (warn) with its fix, `lost` and ev.services_lost"""
    sc_uni_type_stored(b)
    lost_service(b, 329, 0x0101)


def uni_type_stored_lost_ok(d):
    f = fid(d, "me.uni_type_veip")
    ev = [e["code"] for e in f["evidence"]]
    if f["facts"] != {"wants": "veip", "has": "pptp", "failed": 1, "stored": 1, "lost": ["bp:0x1102"]} or \
            ev != ["ev.uni_pointer", "ev.services_lost"] or f["fix"].get("uci") != [["gpon", "onu", "uni_type", "veip"]]:
        return "me.uni_type_veip %r %r" % (f["facts"], ev)
    return None


def sc_uni_type_stored_pptp_lost(b):
    """negative control: a lost service, but on a PPTP the module lacks (11/0x0102) — presenting a VEIP would not deliver it ->
    no me.uni_type_veip"""
    sc_uni_type_stored(b)
    lost_service(b, 11, 0x0102)


def sc_uni_type_routed_absent(b):
    """negative control: routed, but a second unicast service, of a UNI the module lacks, is not delivered -> me.uni_type"""
    sc_uni_type_routed(b)
    b["service_map"]["services"].append(dict(b["service_map"]["services"][0], id="bp:0x1102", bridge=2, absent_uni=True,
                                             delivered="no", why="it serves UNI 0x0102, which this module does not have"))


def sc_uni_type_routed_dup(b):
    """W1180 (TASKS #754): routed, and the second unicast service of a UNI the module lacks only DUPLICATES the delivered one (its
    VLAN 100 carried both ways by bp:0x0002, no frame on its GEM port) -> not "left": no me.uni_type, svc.absent_uni_duplicate"""
    sc_uni_type_routed_absent(b)
    sv = b["service_map"]["services"]
    sv[0]["us"] = [{"router_vid": 100, "olt_vid": 100, "pcp": None}]
    sv[0]["ds"] = [{"olt_vid": 100, "router_vid": 100}]
    sv[-1].update(plan={"point": {"class": 11, "inst": 0x0102, "present": False}, "any": False, "vids": [100], "olt": []},
                  traffic={"state": "not_seen", "reason": None, "forwarded": None, "arrived": 0, "sent": 0,
                           "since_s": NOW - 899, "checked_s": NOW - 5, "channels": None})


def sc_svc_none(b):
    b["service_map"]["services"] = [b["service_map"]["services"][1]]      # the multicast one only


# ---- W995 (TASKS #672, W991 G2 / G3 / G8): what the service stage judges, and the management VLAN's finding
def svc_extra(b, **kw):
    """one more service on the base map's bridge (GEM 1102), the base unicast one left delivered"""
    x = {"id": "bp:0x1102", "bridge": 1, "ani": {"me47": 4354, "port_num": 4, "class": 266, "inst": 1102}, "gems": [1102],
         "gem_ports": [gem_port(1102, 1102, direction="down")], "mc": False, "us": [], "ds": [], "role": "unicast",
         "delivered": "no", "why": "It does not reach the port the router is connected to.", "rules": [], "absent_uni": False,
         "igmp": None, "traffic": None, "stacked": []}   # (stacked: W1451 QQ2, no two-tag form)
    x.update(kw)
    b["service_map"]["services"].append(x)


def sc_svc_absent_uni(b):
    """anime4000's ALCL shape (W991 G3): the OLT built a bridge for UNI 0x0101, which this module (a VEIP layout) does not have —
    its service is `no` with absent_uni: no finding, the stage stays ok"""
    svc_extra(b, absent_uni=True, why="it serves UNI 0x0101, which this module does not have")


def sc_svc_absent_uni_control(b):
    """negative control: the same undelivered service WITHOUT absent_uni -> svc.partial and its finding"""
    svc_extra(b)


def sc_svc_rf_video(b):
    """W1090 (TASKS #700): MEO's RF video output the OLT set up (video:0x0301, role rf, needs_rf, absent_uni): a service the
    module cannot deliver, listed for the page — no finding, the stage stays ok, the unicast count unchanged"""
    svc_extra(b, id="video:0x0301", bridge=None, ani=None, gems=[], gem_ports=[], role="rf", absent_uni=True,
              why="the OLT set up an RF video output (TV on the fibre's separate video wavelength); the module has none",
              stored=False, plan={"point": {"class": 82, "inst": 0x0301, "present": False}, "any": False, "vids": [], "olt": []},
              decision="not_delivered", reason="needs_rf", purpose="tv", purpose_src="rf_video", router=None,
              delivery={"choice": "none", "by": "engine", "olt_vid": None, "outer": None}, ip_host=None,   # (W1123: as omcid writes a video: entry)
              pbit_gap=None)   # (W1460 H1: on every service)


# ---- TASKS #727 (W1136): the TV service's evidence (the map's services[].traffic) — `delivered` yes is structural only
def tv_traffic(b, **kw):
    """the base map's multicast service (bp:0x0003) with its traffic member changed"""
    s = [x for x in b["service_map"]["services"] if x.get("mc")][0]
    s["traffic"] = dict({"state": "not_seen", "reason": None, "forwarded": 0, "arrived": 0, "sent": None, "since_s": NOW - 890,
                         "checked_s": NOW - 5, "channels": 0}, **kw)


def sc_tv_not_seen(b):
    """sudo's r677 line (tester_logs/2026-11-06_r677_sudo_nokia, tick 6408): 28.8 M multicast frames arrived, the bridge port
    passed one, the module holds no channel -> info mc.tv (set up, no TV yet), the service stage stays ok"""
    tv_traffic(b, forwarded=1, arrived=28798643)


def sc_tv_blocked(b):
    """frames arrive and the module holds two channels for the router, yet none passes -> warn mc.tv; never the stage's verdict"""
    tv_traffic(b, forwarded=0, arrived=50000, channels=2)


def sc_tv_trickle(b):
    """TASKS #891 (notjones' PTIN line on r702): frames arrive, the module holds one channel for the router and has passed 438
    frames of it -> info mc.tv (little TV so far), never the warn of none passing; the service stage stays ok"""
    tv_traffic(b, forwarded=438, arrived=34500000, channels=1)


def sc_tv_waiting(b):
    """nothing has arrived or passed yet (the router has not asked for a channel) -> info mc.tv"""
    tv_traffic(b)


def sc_tv_read_failed(b):
    """the counters could not be read -> info mc.tv: set up, cannot tell"""
    tv_traffic(b, state="unknown", reason="read_failed", forwarded=None, arrived=None, since_s=None, checked_s=None)


def sc_tv_not_read(b):
    """negative control: not read yet (the first 10 s after a compile) -> no finding"""
    tv_traffic(b, state="unknown", reason="not_read", forwarded=None, arrived=None, since_s=None, checked_s=None)


def sc_tv_old_map(b):
    """negative control: a map written before TASKS #727 (no traffic member) -> no finding (never judged from the structure)"""
    del [x for x in b["service_map"]["services"] if x.get("mc")][0]["traffic"]


def tv_finding_ok(sev, state, words):
    def ok(d):
        f = fid(d, "mc.tv_bp:0x0003")
        if not f:
            return "no mc.tv finding"
        if f["severity"] != sev or f["facts"]["state"] != state or words not in f["text"] + " " + f["detail"]:
            return "mc.tv %s / %s / %r" % (f["severity"], f["facts"]["state"], f["text"] + " " + f["detail"])
        return None
    return ok


def sc_svc_broadcast_no(b):
    """a downstream broadcast GEM port whose filter admits none of the router point's VLANs (W991 G2): no upstream, never a
    service of its own -> no finding, the stage stays ok"""
    svc_extra(b, role="broadcast", why="downstream only (a broadcast GEM port): its filter admits none of the router point's VLANs")


def sc_mgmt_not_delivered(b):
    """mgmt_vlan 4015 placed, but no ANI port of the router point's bridge carries it (W991 G8: omcid writes false)"""
    b["service_map"]["local"].update(mgmt_vid=4015, mgmt_delivered=False)


def sc_mgmt_delivered(b):
    """negative control: placed and carried (true) -> no finding"""
    b["service_map"]["local"].update(mgmt_vid=4015, mgmt_delivered=True)


def sc_mgmt_not_placed(b):
    """negative control: not placed (null; the conflict says why) -> no mgmt finding"""
    b["service_map"]["local"].update(mgmt_vid=4015, mgmt_delivered=None)


# TASKS #787 (W1294 P1): a conflict is worded by WHO set the intent — the map's conflicts[].source (omcid's, from the rule)
CONFLICT_OLT = {"rule": "R6", "source": "olt", "text": "row 80005000… names port 3 (ME 47 0x1103) but is not a single-tag VID "
                "translation on a mapper: reported, not realised"}      # kytech / Tersine's Türk Telekom rows (W1294)
CONFLICT_OWNER = {"rule": "R7", "source": "owner", "text": "uvlan / tvlan not placed: LAN 0's VLAN operation slot is held by ME 78 0x0101"}
CONFLICT_MODULE = {"rule": "R8", "source": "module", "text": "VLAN 30 ends at the module's IP host (bridge port 0x0005): the router's "
                   "bridge port 0x0004's filter cannot admit it"}      # R8's IP-host arm (omcid t_place_host, thaad's line)


def sc_conflict_olt(b):
    """an OLT row the compiler could not place (R6), every service delivered -> information naming the OLT, the stage stays ok"""
    b["service_map"]["conflicts"] = [dict(CONFLICT_OLT)]


def sc_conflict_owner(b):
    """the owner's uvlan / tvlan not placed (R7) -> a warning naming the module's own setting"""
    b["service_map"]["conflicts"] = [dict(CONFLICT_OWNER)]


def sc_conflict_module(b):
    """the module's own pass of an OLT VLAN to the router (R8) not placed -> information naming the module, the stage stays ok"""
    b["service_map"]["conflicts"] = [dict(CONFLICT_MODULE)]


def sc_conflict_unsourced(b):
    """a conflict without a source -> a warning that names nobody"""
    b["service_map"]["conflicts"] = [{"rule": "R6", "text": "x"}]


def conflict_ok(severity, source, words):
    def chk(d):
        f = fid(d, "svc.conflict_0")
        if not f:
            return "no svc.conflict_0"
        got = (f["severity"], f["facts"].get("source"))
        if got != (severity, source) or words not in f["text"] + " " + f["detail"]:
            return "svc.conflict_0 %r %r / %r" % (got, f["text"], f["detail"])
        eng = f["facts"].get("text") or ""
        if "0x" in f["detail"] or "ME " in f["detail"] or (len(eng) > 3 and eng in f["detail"]):
            return "the engine's text reached the detail: %r" % f["detail"]
        return None
    return chk


def sc_untag_olt(b):
    """negative control: the OLT's own rule reaches a service -> no finding"""
    b["service_map"]["untagged"] = {"source": "olt", "olt_vid": 2001, "pcp": None, "why": "x"}


def sc_vlans_passed(b):
    """R8: the service's VLAN passes to the router as it is -> info naming it"""
    s = b["service_map"]["services"][0]
    s["rules"] = ["R8"]
    s["us"] = [{"router_vid": 47, "olt_vid": 47, "pcp": None}]


def sc_monitor_dead(b):
    b["proc"] = [PID_NGD, PID_OMCID]
    b["sfp"] = None


def sc_bare(b):
    for k in ("monitor", "sfp", "events", "ngd", "omci_stats", "service_map", "omcid", "trace"):
        b[k] = None
    b["gpon"] = None
    b["proc"] = []


def sc_trace_p1_format(b):
    """the recording in P1's REAL output format (a copy of omci_trace --json over worker A's synthetic version-2 ring, the golden W1352 retired):
    a Create of ME 268 answered 7 (instance exists) and a single Get of ME 999 answered 4 (once: not raised)"""
    b["trace"] = json.load(open(os.path.join(HERE, "fixtures/trace_p1_golden.json")))


def sc_trace_off(b):
    """recording switched off: omci_trace prints its header with ring.enabled false and no records"""
    b["trace"] = {"version": 1, "tool": "omci-utils-ng omci_trace 1.0", "ring": {"written": 0, "slots": 1023, "created_s": 1,
                  "enabled": False}, "skipped": 0, "records": []}


def sc_dedup(b):
    """the same failed Get in the counters AND the recording is ONE answer: not 'repeated'"""
    b["trace"]["records"].append({"seq": 20, "clock_s": NOW - 20, "dir": "down", "type": 9, "class": 65530, "inst": 0})
    b["trace"]["records"].append({"seq": 21, "clock_s": NOW - 20, "dir": "up", "type": 9, "class": 65530, "inst": 0, "result": 4})
    S(b, "omci_stats")["last_errors"] = [
        {"direction": "up", "class": 65530, "instance": 0, "action": 9, "result": 4, "clock_s": NOW - 20}]


def sc_reg_lost(b):
    not_o5(b, 6, 5)


def sc_reg_ranging(b):
    not_o5(b, 4, 300)


def sc_ranging_loop(b):
    """#599 FD5 (W774, the r582 tester log): the stick keeps reaching O4 (ranging) and falling back to O2 — a ranging loop,
    with no Deactivate from the provider. The stage names it reg.disabled (W722 treats ranging-reached as "knew us"); FD5 adds
    the ranging-timer (gpon.ploam.ploam_timeout_1) option as information, never applied by itself."""
    not_o5(b, 4, 70, prev=2)
    t = NOW * 1000
    S(b, "events")["ploam"] = [
        pl(t - 65000, "us", 1, "Serial_Number_ONU", 255, "gem=1 power=0", count=12),
        pl(t - 66000, "ds", 1, "Upstream_Overhead", 255, "guard=32")]
    S(b, "events")["timeline"] = [
        {"mono_ms": t - 2000,  "state": 4, "previous": 2, "elapsed_ms": 1, "source": "event"},
        {"mono_ms": t - 6000,  "state": 2, "previous": 4, "elapsed_ms": 1, "source": "event"},   # O4->O2 loop 1
        {"mono_ms": t - 12000, "state": 3, "previous": 2, "elapsed_ms": 1, "source": "event"},
        {"mono_ms": t - 18000, "state": 2, "previous": 3, "elapsed_ms": 1, "source": "event"},   # O3->O2 (TO1) 1
        {"mono_ms": t - 24000, "state": 4, "previous": 2, "elapsed_ms": 1, "source": "event"},
        {"mono_ms": t - 30000, "state": 2, "previous": 4, "elapsed_ms": 1, "source": "event"},   # O4->O2 loop 2
        {"mono_ms": t - 36000, "state": 3, "previous": 2, "elapsed_ms": 1, "source": "event"},
        {"mono_ms": t - 42000, "state": 2, "previous": 3, "elapsed_ms": 1, "source": "event"},   # O3->O2 (TO1) 2
        {"mono_ms": t - 48000, "state": 4, "previous": 2, "elapsed_ms": 1, "source": "event"},
        {"mono_ms": t - 54000, "state": 2, "previous": 4, "elapsed_ms": 1, "source": "event"},   # O4->O2 loop 3
        {"mono_ms": t - 60000, "state": 3, "previous": 2, "elapsed_ms": 1, "source": "event"},
        {"mono_ms": t - 66000, "state": 2, "previous": 3, "elapsed_ms": 1, "source": "event"},   # O3->O2 (TO1) 3
        {"mono_ms": t - 72000, "state": 1, "previous": 0, "elapsed_ms": 1, "source": "initial"}]


def ranging_loop_ok(d):
    f = fid(d, "reg.ranging_loop")
    if not f:
        return "no finding"
    x, fx = f["facts"], f["fix"]
    if f["severity"] != "info" or f["stage"] != "registered":
        return "sev/stage %r/%r" % (f["severity"], f["stage"])
    if x.get("loops") != 3 or x.get("cycles") != 3 or x.get("ploam_timeout_1_ms") != 11000 or x.get("raise_ms") != 22000 or x.get("cycling_s") != 66:
        return "facts %r" % x
    # information only, no apply button: the ranging-timer values are facts for the Expert UI
    if fx["label_code"] != "fix.none" or fx.get("kind") != "none":
        return "fix %r" % {k: fx.get(k) for k in ("label_code", "kind")}
    if [e["code"] for e in f["evidence"]] != ["ev.ranging_loop"]:
        return "evidence %r" % [e["code"] for e in f["evidence"]]
    return None


def sc_ranging_loop_disabled(b):
    """#599 FD5 negative control: the SAME ranging loop, but the provider sent a Deactivate_ONU-ID in the cycle — the stick was
    switched off, so reg.ranging_loop must NOT fire (a longer ranging timer would not help), and reg.disabled stands alone."""
    sc_ranging_loop(b)
    t = NOW * 1000
    ev = S(b, "events")
    ev["ploam"] = [pl(t - 3000, "ds", 5, "Deactivate_ONU-ID", 255, "target=self")] + ev["ploam"]


def sc_header_clip(b):
    """#599 W773 §4.8: the provider's Upstream_Overhead + Extended_Burst_Length ask for a 1056-bit upload burst preamble (over
    the chip's 1024-bit cap); the stick clips it silently -> us.header_clip (info)."""
    t = NOW * 1000
    S(b, "events")["ploam"] = [
        pl(t - 1000, "ds", 1, "Upstream_Overhead", 255, "guard=32 t1=0 t2=0"),
        pl(t - 1100, "ds", 1, "Extended_Burst_Length", 255, "t3_preranged=125 t3_ranged=125")]


def header_clip_ok(d):
    f = fid(d, "us.header_clip")
    if not f:
        return "no finding"
    if f["severity"] != "info" or f["stage"] != "registered" or f["facts"].get("bits") != 1056 or f["facts"].get("t3") != 125 or \
            f["facts"].get("guard") != 32:
        return "finding %r / %r" % (f["severity"], f["facts"])
    if f["fix"]["label_code"] != "fix.none" or [e["code"] for e in f["evidence"]] != ["ev.header_clip"]:
        return "fix/evidence %r" % (f["fix"].get("label_code"), [e["code"] for e in f["evidence"]])
    return None


def sc_header_ok(b):
    """#599 W773 §4.8 negative control: guard 32 + 8*t3(120) + 24 = 1016, one below the 1024-bit cap -> no finding (the 2nd
    tester's real OLT sits here)."""
    t = NOW * 1000
    S(b, "events")["ploam"] = [
        pl(t - 1000, "ds", 1, "Upstream_Overhead", 255, "guard=32 t1=0 t2=0"),
        pl(t - 1100, "ds", 1, "Extended_Burst_Length", 255, "t3_ranged=120")]


def sc_alloc_reorder(b):
    """#599 W773 §5: two rangings, the Alloc-IDs re-sent in a DIFFERENT order (240,80 -> 80,240) -> ploam.alloc_reorder (info)."""
    t = NOW * 1000
    S(b, "events")["ploam"] = [
        pl(t - 9000, "ds", 10, "Assign_Alloc-ID", 1, "alloc=240 type=1"),
        pl(t - 8900, "ds", 10, "Assign_Alloc-ID", 1, "alloc=80 type=1"),
        pl(t - 8000, "ds", 5, "Deactivate_ONU-ID", 1, "target=self"),
        pl(t - 7000, "ds", 10, "Assign_Alloc-ID", 1, "alloc=80 type=1"),
        pl(t - 6900, "ds", 10, "Assign_Alloc-ID", 1, "alloc=240 type=1")]


def alloc_reorder_ok(d):
    f = fid(d, "ploam.alloc_reorder")
    if not f:
        return "no finding"
    if f["severity"] != "info" or f["stage"] != "registered" or f["facts"].get("count") != 2:
        return "finding %r/%r" % (f["severity"], f["facts"])
    if f["fix"]["label_code"] != "fix.none" or [e["code"] for e in f["evidence"]] != ["ev.alloc_reorder"]:
        return "fix/evidence %r" % (f["fix"].get("label_code"), [e["code"] for e in f["evidence"]])
    return None


def sc_alloc_same_order(b):
    """#599 W773 §5 negative control: the SAME order re-sent (240,80 -> 240,80) -> no finding (every recorded re-ranging did
    this: W773 §6)."""
    t = NOW * 1000
    S(b, "events")["ploam"] = [
        pl(t - 9000, "ds", 10, "Assign_Alloc-ID", 1, "alloc=240 type=1"),
        pl(t - 8900, "ds", 10, "Assign_Alloc-ID", 1, "alloc=80 type=1"),
        pl(t - 8000, "ds", 5, "Deactivate_ONU-ID", 1, "target=self"),
        pl(t - 7000, "ds", 10, "Assign_Alloc-ID", 1, "alloc=240 type=1"),
        pl(t - 6900, "ds", 10, "Assign_Alloc-ID", 1, "alloc=80 type=1")]


def sc_omci_in_progress(b):
    sc_omci_silent(b)
    S(b, "events")["ploam_state"]["since_ms"] = (NOW - 20) * 1000


def sc_olt_unnamed(b):
    """the second tester's OLT (r582, r596): it never names itself (ME 131 OLT-G never set), yet it sets the stick up and the
    service works — whether the OLT is known must not hold the omci stage at "in progress" (his page read "Connecting to your
    provider…" for a whole working session)"""
    S(b, "ngd")["olt"] = {"known": False, "hex": "", "ascii": "", "vendor_id": None, "equipment_id": None, "olt_version": None}


def sc_identity_refused(b):
    """his OLT's three failed answers, every boot (ngd.json last_errors, r582 B/C and r596): ONU-G Set -> 9 (attribute failed),
    two ONU-G Gets -> 1; the provider set the service up anyway -> a fact (identity_refused), not a warning"""
    sc_olt_unnamed(b)
    S(b, "omci_stats")["last_errors"] = [
        {"direction": "up", "class": 256, "instance": 0, "action": 8, "result": 9, "clock_s": NOW - 985},
        {"direction": "up", "class": 256, "instance": 0, "action": 9, "result": 1, "clock_s": NOW - 985},
        {"direction": "up", "class": 256, "instance": 0, "action": 9, "result": 1, "clock_s": NOW - 985}]


def sc_identity_unknown_me(b):
    """an identity Set answered "unknown item" (4) keeps the warning: me.unknown_class has a fix for it"""
    S(b, "omci_stats")["last_errors"] = [
        {"direction": "up", "class": 256, "instance": 0, "action": 8, "result": 4, "clock_s": NOW - 985}]


def sc_service_refused(b):
    """a refused write on a class that carries the service (an ext VLAN Set -> 3) stays a warning even with services made"""
    S(b, "omci_stats")["last_errors"] = [
        {"direction": "up", "class": 171, "instance": 1, "action": 8, "result": 3, "clock_s": NOW - 980}]


# ---- TASKS #592 (W768): the live unit on MEO (Huawei OLT), r639 — luci.gpon assist_get at uptime ~440 s read the omci stage
# `omci.errors` (15 errors, 12 on writes: ME 292 Dot1X PM refused "unknown ME", ME 334 Ethernet frame extended PM refused 1,
# every one of the OLT's FOUR set-up cycles; Huawei's ME 350 / 373 read before the first MIB reset) and turned green by itself
# once the OLT's 15-minute PM polls (r605: ME 341 Get + Get current data on two instances, refused 1) had pushed the set-up
# out of lib_hook's 16-slot ring and of the newest 300 recorded messages. The set-up's refusals now come from omci_ngd's tally
# (ngd.json omci.refused) and the PM ones are harmless: the SAME verdict at the end of the set-up and an hour of polls later.
MEO_PROBES = [(373, 0, 9, 4), (350, 0, 9, 4), (350, 0, 9, 4)]               # before the first MIB reset (r639 #11-#18)
MEO_SETUP = [(292, 0x101, 4, 4), (334, 3, 4, 1), (334, 4, 4, 1)]            # every cycle's refused Creates (r639 #468-#492)
MEO_POLL = [(341, 1, 9, 1), (341, 1, 28, 1), (341, 2, 9, 1), (341, 2, 28, 1)]   # one 15-min PM poll's refusals (r605 #745-#755)
MEO_T0 = NOW - 995                                                          # the bring-up (base(): the MIB reset at NOW - 990)


def meo_err(cls, inst, act, res, clk):
    return {"direction": "up", "class": cls, "instance": inst, "action": act, "result": res, "clock_s": clk}


def meo(b, rolled=False, tally=True, extra=(), partial=None):
    """the MEO line. rolled: an hour of PM polls later (4 polls: the ring and the recording hold only those). tally: an
    omci_ngd with ngd.json omci.refused (False = r639's own, without it). extra: more refused writes of the current set-up
    (class, inst, action, result). partial: the tally's own `partial`, with only its reads (the recording completes it)"""
    om = S(b, "omci_stats")
    cyc = [MEO_T0 + 2, MEO_T0 + 6, MEO_T0 + 8, MEO_T0 + 10]                # the four set-up cycles (the last = base's reset+)
    ring = [meo_err(c, i, a, r, MEO_T0) for (c, i, a, r) in MEO_PROBES]
    for k in cyc:
        ring += [meo_err(c, i, a, r, k) for (c, i, a, r) in MEO_SETUP + list(extra)]
    polls = [NOW - 900 * (4 - k) + 5 for k in range(4)]
    if rolled:
        ring += [meo_err(c, i, a, r, k) for k in polls for (c, i, a, r) in MEO_POLL]
    om["last_errors"] = list(reversed(ring))[:16]                         # newest first, the ring's 16
    om["up"]["errors"] = len(ring)
    if tally:
        items = {}
        for (c, i, a, r) in MEO_PROBES:
            x = items.setdefault((c, i, a, r), {"class": c, "instance": i, "action": a, "result": r, "n": 0,
                                                "first_s": MEO_T0, "last_s": MEO_T0})
            x["n"] += 1
        if partial is None:
            for (c, i, a, r) in MEO_SETUP + list(extra):                   # the current cycle's writes only
                items[(c, i, a, r)] = {"class": c, "instance": i, "action": a, "result": r, "n": 1, "first_s": cyc[-1],
                                       "last_s": cyc[-1]}
        if rolled:
            for (c, i, a, r) in MEO_POLL:
                items[(c, i, a, r)] = {"class": c, "instance": i, "action": a, "result": r, "n": 4, "first_s": polls[0],
                                       "last_s": polls[-1]}
        om["refused"] = {"partial": bool(partial), "lost": 0, "dropped": 0, "cycle_s": NOW - 990,
                         "items": list(items.values())}
    tr = b["trace"]["records"]
    if rolled:                                                             # the newest 300 records: the polls only
        tr[:] = []
        seq = 5000
        for k in polls:
            for (c, i, a, r) in MEO_POLL:
                tr.append({"seq": seq, "clock_s": k, "dir": "down", "type": a, "class": c, "inst": i})
                tr.append({"seq": seq + 1, "clock_s": k, "dir": "up", "type": a, "class": c, "inst": i, "result": r})
                seq += 2
    else:                                                                  # the last cycle's refusals, after base's reset
        seq = 30
        for (c, i, a, r) in MEO_SETUP + list(extra):
            tr.append({"seq": seq, "clock_s": NOW - 981, "dir": "down", "type": a, "class": c, "inst": i})
            tr.append({"seq": seq + 1, "clock_s": NOW - 981, "dir": "up", "type": a, "class": c, "inst": i, "result": r})
            seq += 2
    S(b, "omci_stats")["down"]["last_s"] = polls[-1] if rolled else NOW - 980


def sc_meo_440(b):
    meo(b)


def sc_meo_rolled(b):
    meo(b, rolled=True)


def sc_meo_r639(b):
    """the r639 daemon itself (no tally): the ring + the recording at 440 s — green too now (the PM refusals are harmless)"""
    meo(b, tally=False)


MEO_SVC = [(171, 0x101, 8, 3)]          # a refused Set of the extended VLAN ME that CARRIES the service: never harmless


def sc_meo_svc_440(b):
    meo(b, extra=MEO_SVC)


def sc_meo_svc_rolled(b):
    meo(b, rolled=True, extra=MEO_SVC)


def sc_meo_partial(b):
    """an omci_ngd restarted after the set-up (partial: it saw only the probes); the recording holds the current cycle's
    refused writes after its last MIB reset -> they count (the service one makes it warn)"""
    meo(b, extra=MEO_SVC, partial=True)


def sc_meo_partial_old(b):
    """the same, but the recording's refused service write comes BEFORE its last MIB reset: the ended cycle's, not counted"""
    meo(b, partial=True)
    tr = b["trace"]["records"]
    tr.insert(0, {"seq": 0, "clock_s": NOW - 991, "dir": "up", "type": 8, "class": 171, "inst": 0x101, "result": 3})


def meo_ok(rolled, svc=False):
    def f(d):
        om = d["stages"][2]["facts"]
        u292 = fid(d, "me.unknown_class_292")
        if not u292 or u292["severity"] != "info" or u292["facts"].get("harmless") is not True or u292["fix"]["kind"] != "none":
            return "me.unknown_class_292 %r" % (u292 and {k: u292.get(k) for k in ("severity", "fix")})
        if u292["facts"]["answers"] != 1:
            return "me.unknown_class_292 answers %r (the current set-up's ONE refused Create, not the four cycles')" % \
                u292["facts"]["answers"]
        u350 = fid(d, "me.unknown_class_350")
        # TASKS #672 (W955 F3): a vendor item outside the services, the services set up: information, nothing offered
        if not u350 or u350["severity"] != "info" or u350["facts"]["answers"] != 2 or u350["fix"]["kind"] != "none":
            return "me.unknown_class_350 %r" % (u350 and u350["facts"])
        o = fid(d, "omci.other_refused")
        want = [{"class": 334, "kind": "pm", "reads": 0, "writes": 2}]
        if svc:
            want = [{"class": 171, "kind": "other", "reads": 0, "writes": 1}] + want
        if rolled:
            want.append({"class": 341, "kind": "pm", "reads": 16, "writes": 0})
        # Huawei's ME 373 read: outside the services (TASKS #672, W955 F3) — named on the card, harmless once they are set up
        want.append({"class": 373, "kind": "other", "reads": 1, "writes": 0})
        if not o or o["severity"] != "info" or o["facts"]["classes"] != want:
            return "omci.other_refused %r (want %r)" % (o and o["facts"]["classes"], want)
        # TASKS #716: quiet only when every refusal it gathers is harmless — else it is the card the amber stage points at
        if bool(o.get("quiet")) != (o["facts"].get("harmless") is True):
            return "omci.other_refused quiet %r but harmless %r" % (o.get("quiet"), o["facts"].get("harmless"))
        we = 3 + (1 if svc else 0)
        if om.get("write_errors") != we or om.get("errors") != we + 3 + (16 if rolled else 0):
            return "omci facts errors %r write_errors %r" % (om.get("errors"), om.get("write_errors"))
        if svc and om.get("refused_shown") != we + 3 + (16 if rolled else 0):
            return "refused_shown %r: every refusal a card names (the PM ones included)" % om.get("refused_shown")
        if not svc and om.get("harmless_refused") != [292, 334]:
            return "harmless_refused %r" % om.get("harmless_refused")
        rf = d["refusals"]
        if rolled and any(e["class"] != 341 for e in rf):
            return "refusals: the newest single answers (the polls) %r" % [e["class"] for e in rf]
        if any(e["class"] in (292, 334, 341) and (e["meaning"] != "pm" or e["harmless"] is not True) for e in rf):
            return "refusals: a PM item not read as pm / harmless"
        return None
    return f


def meo_partial_ok(d):
    om = d["stages"][2]["facts"]
    if om.get("error_classes") != [171, 292, 334] or om.get("write_errors") != 4:
        return "the recording completes a partial tally (its current cycle): %r" % om
    return None


def meo_partial_old_ok(d):
    om = d["stages"][2]["facts"]
    if 171 in (om.get("error_classes") or []):
        return "a refused write before the recording's last MIB reset counted: %r" % om
    return None


# ---- r599 (2026-10-01): the second tester's documents in both port modes and Wacke Cao's ZTE line in VEIP mode, as their
# reports carried them (fixtures/r599_*.json, written by fixtures/r599_extract.py from port_scoping/tester_logs/, scrubbed)
def producer_shaped(m):
    """the members every Service Map carries since W1090 (TASKS #692 / #700: untagged, service_check, per service stored / plan /
    decision / reason / purpose / purpose_src / router) and W1123 (TASKS #717: per service delivery / ip_host) — filled with what
    omcid writes for a line with no HGU choice to make and no VLAN the OLT ends at the module's IP host, where a scenario's map
    does not set them (the shape check below); router_point's are router_point()'s (TASKS #696)"""
    m.setdefault("untagged", None)
    m.setdefault("service_check", None)
    m.setdefault("not_run", [])        # W1440 S4c: "configured, not run as asked" — always present, empty with no binding
    m.setdefault("not_run_more", 0)
    m.setdefault("double_tagged", None)   # W1451 QQ2: what the OLT's default row does with the router's double-tagged frames
    # W1457 UC: the unit the OLT's limits are read in — null where the scenario's map sets none: what omcid writes until an OLT-G
    # Set or a descriptor decided it (a map_of_model scenario's OLT is unnamed and sends no descriptor; base() sets its own)
    m.setdefault("td_unit", None)
    for t in ((m.get("local") or {}).get("tvlan") or []):
        if isinstance(t, dict):
            t.setdefault("router_outer", None)   # TASKS #822: S of an `S.V:V` pair
            t.setdefault("olt_outer", None)      # TASKS #822 option 1: S of an `R:S.R` pair
    for s in m.get("services") or []:
        for g in s.get("gem_ports") or []:
            for k in ("tcont", "queue"):
                if isinstance(g.get(k), dict):
                    g[k].setdefault("olt_inst", None)   # (the OLT's id of a bound T-CONT / queue; null with no binding)
            for k in ("rate_up", "rate_down"):
                if isinstance(g.get(k), dict):   # W1457 UC: the limit as programmed, kbit/s (read as bytes/s: the map's unit)
                    g[k].setdefault("pir_kbps", (g[k].get("pir") or 0) * 8 // 1000)
    for s in m.get("services") or []:
        yes = s.get("delivered") == "yes"
        s.setdefault("stored", False)
        s.setdefault("plan", {"point": None, "any": False, "vids": [], "olt": []})
        s.setdefault("decision", "passed" if yes else "not_delivered")
        s.setdefault("reason", None if yes else "unknown")
        s.setdefault("purpose", "tv" if s.get("mc") else "unknown")
        s.setdefault("purpose_src", "multicast" if s.get("mc") else None)
        s.setdefault("router", None)
        r = (s.get("router") or {}).get("vid")
        s.setdefault("delivery", {"choice": ("none" if not yes else "untagged" if r == "untagged" else "any" if r == "any" else
                                             "tagged" if isinstance(r, int) else None) if s.get("delivered") != "unknown" else None,
                                  "by": "engine", "olt_vid": None})
        if isinstance(s.get("delivery"), dict):
            s["delivery"].setdefault("outer", None)   # TASKS #822: the owner's outer VLAN (none in these scenarios)
        s.setdefault("ip_host", None)
        s.setdefault("pbit_gap", None)   # W1460 H1: the 802.1p mapper's p-bit gap (null: none)
        s.setdefault("stacked", [])   # W1451 QQ2: the service's two-tag forms (none in these scenarios)
        # TASKS #727 (W1136): a multicast service's frames toward the router — where a scenario's map does not say, what omcid
        # writes before its first count (not_read: no mc.tv finding, and never a count a recorded line did not have)
        s.setdefault("traffic", None if not s.get("mc") else
                     {"state": "unknown", "reason": "no_bridge_port" if s.get("bridge") is None else "not_read", "forwarded": None,
                      "arrived": None, "sent": None, "since_s": None, "checked_s": None, "channels": None if s.get("bridge") is None else 0})
    return m


def map_of_model(model, veip):
    """TASKS #672: the Service Map a fixture's (deleted) service model implies — the router point, the LAN bridge port and one
    service per GEM path with its ANI bridge port, delivered when the model had it reach this stick's UNI"""
    uk = "veip" if veip else "pptp"
    uni = next(u for u in model["uni"] if u["kind"] == uk)
    sv = []
    for x in model["services"]:
        ports = x.get("ports") or {}
        sv.append({"id": "bp:%d" % ports.get("ani", 0), "bridge": 1,
                   "ani": {"me47": ports["ani"], "port_num": None, "class": None, "inst": None} if "ani" in ports else None,
                   "gems": [x["gem_port"]],
                   "gem_ports": [gem_port(x["gem_port"], (x.get("iw") or {}).get("ctp", x["gem_port"]),
                                          (x["tcont"], x["tcont_alloc"]) if x.get("tcont") is not None and
                                          x.get("tcont_alloc") is not None else None, x.get("pbits") or (),
                                          x.get("direction") or "both")],
                   "mc": x["kind"] != "unicast", "us": [], "ds": [],
                   "role": "unicast" if x["kind"] == "unicast" else "multicast",
                   "delivered": "yes" if x.get("uni_exists") else "no", "why": "", "rules": [], "absent_uni": False,
                   "igmp": None if x["kind"] == "unicast" else mc_igmp(None, None, groups=0)})
    lan = next((x.get("ports", {}).get("uni") for x in model["services"] if x.get("ports")), None)
    rp = router_point(uni["class"], uni["inst"], 1, lan if lan is not None else 0, sum(1 for x in sv if x["role"] == "unicast"))
    return producer_shaped({"tool": "service_map", "v": 1, "pid": 1234, "mib_gen": 1, "compiled_ms": 1, "router_point": rp,
            "lan": {"bridge": 1, "port": lan, "rule": "R1"}, "services": sv, "tconts": [],
            "local": {"untag": None, "tvlan": [], "mgmt_vid": None, "mgmt_delivered": None, "mgmt_placed": None, "mgmt_why": None, "mgmt_reason": None,
                      "refused": []}, "overlay": [], "conflicts": [], "unknown": [], "updated_s": 1})


def r599(b, name, veip):
    fx = json.load(open(os.path.join(HERE, "fixtures", name + ".json")))
    sc_olt_unnamed(b)
    if fx["model"]:
        b["service_map"] = map_of_model(fx["model"], veip)
    else:
        # no model.json in Wacke Cao's report: the base map with its one service on a VEIP (his ME 47 creates are in the
        # recording, so the bridge ports come from there)
        b["service_map"]["router_point"] = router_point(329, 1, 1, 1, 1)
    om = S(b, "omci_stats")
    om["me"] = fx["ngd_omci"]["me"]
    om["last_errors"] = [dict(e, clock_s=NOW - 990 + e["clock_s"]) for e in fx["ngd_omci"]["last_errors"]]
    b["trace"]["records"] = [dict(r, clock_s=NOW - 990 + r["clock_s"]) for r in fx["trace"]]
    if veip:
        b["gpon"]["lan_mode"] = "veip"


def sc_r599_daniil_pptp(b):
    """the second tester, PPTP mode (r599): IPoE on VLAN 2007, ONU-G Set -> 9 and two Gets -> 1 every boot, a multicast GEM
    port (4095) with no channel profile and a downstream broadcast GEM port (4094) on the same bridge — he has no TV"""
    r599(b, "r599_daniil_pptp", False)


def sc_r599_daniil_veip(b):
    """the same line in VEIP mode: the OLT makes bridge port 0x5901 for the UNI side, then Creates a VLAN filter on 0x0101 —
    no bridge port has that number, omcid answers 3 — and the service runs on 0x5901 regardless"""
    r599(b, "r599_daniil_veip", True)


def sc_r599_wacke_veip(b):
    """Wacke Cao's ZTE OLT in VEIP mode (r599): Test on its own ME 247 instance 1 and Set/Get on PPTP 1-4 (the stick has a
    VEIP, no PPTP) -> 5 (unknown instance); the service works. W771: the model's OLT is ZTE's — his OLT-G Set named ZTEG (DATA:
    the report's syslog, `omci_ngd: started vlan_injector --type 5a544547`), so each 247 Test refusal carries #597 Z12-05's
    sentence (the base model's Huawei OLT had been left in place)"""
    r599(b, "r599_wacke_veip", True)
    S(b, "ngd")["olt"] = {"known": True, "hex": "5a544547", "ascii": "ZTEG", "vendor_id": "ZTEG", "equipment_id": None,
                          "olt_version": None}


def sc_r599_filter_on_service_port(b):
    """negative control: the same VLAN filter refusal, but on the bridge port the service uses (0x5901 = 22785) — that one
    mattered, so it stays a warning and reads other"""
    sc_r599_daniil_veip(b)
    for e in S(b, "omci_stats")["last_errors"]:
        if e["class"] == 84:
            e["instance"] = 22785
    for r in b["trace"]["records"]:
        if r["class"] == 84 and r["inst"] == 257:
            r["inst"] = 22785


def sc_r599_filter_on_recorded_port(b):
    """negative control: the filter refusal names bridge port 6145 (0x1801), which the model no longer lists for any service
    but the recording shows the provider creating — a port that exists, so the refusal is not explained away"""
    sc_r599_daniil_veip(b)
    for s in b["service_map"]["services"]:
        if s["gems"] == [540]:
            s["ani"] = None
    for e in S(b, "omci_stats")["last_errors"]:
        if e["class"] == 84:
            e["instance"] = 6145
    for r in b["trace"]["records"]:
        if r["class"] == 84 and r["inst"] == 257:
            r["inst"] = 6145


def sc_r599_probe_no_service(b):
    """negative control: the vendor and port probes of Wacke Cao's OLT, but the provider has set up no service on this
    stick's port yet — nothing proves they did not matter"""
    sc_r599_wacke_veip(b)
    b["service_map"]["services"][0].update(delivered="no", why="It does not reach the port the router is connected to.")


# ---- E5 (W685) FD13: the identity the provider READ vs the settings
def hexs(text, size):
    b = text.encode()
    return (b + b"\0" * (size - len(b))).hex()


def ident_read(seq, t, cls, inst, attrs, upload=False):
    """an omci_trace --json record of the stick's answer carrying identity attributes {index: (text, size)}"""
    r = {"seq": seq, "clock_s": t, "dir": "up", "type": 14 if upload else 9, "class": 2 if upload else cls,
         "inst": 0 if upload else inst, "result": None if upload else 0,
         "attrs": [{"index": i, "name": "x", "raw": hexs(v, n), "secret": False, "value": v} for i, (v, n) in attrs.items()]}
    if upload:
        r["uploaded"] = {"class": cls, "class_name": None, "inst": inst}
    return r


LABEL_ROWS = ("vendor_id", "equipment_id", "ont_version", "sw_version_0", "sw_version_1")


def label_cells(values, frm="unit"):
    """persona.json persona.cells[] rows of the label cells (STATUS_SCHEMA §24.1): {id: value} — the value in force as text and
    its bytes (`hex`: plain text here, no padding), `from` frm; a value None = the module's own source at run time (`from`
    module, value and hex null)"""
    return [cell(i, values.get(i), frm if values.get(i) is not None else "module",
                 values[i].encode().hex() if values.get(i) is not None else None,
                 "diagnostic" if i == "vendor_id" else "personal") for i in LABEL_ROWS]


def sc_fd13(b):
    """the provider read a hardware version and a software version other than the module presents (FD13; persona.json
    persona.cells[], the label rows' in_force): ONU-G vendor id and ONU2-G equipment id as presented, ONU-G version CC4.B
    against CC4.A, ME 7 instance 0 V0 against omcid_version V1, instance 1 by MIB upload next V3 against omcid_version2 V2; the settings changed 5000 s ago
    (before every read)"""
    b["gpon"].update({"omcid_version": "V1", "omcid_version2": "V2"})
    b["persona"]["persona"] = pv2(cells=label_cells({"vendor_id": "SPGA", "equipment_id": "SPGMAC", "ont_version": "CC4.A",
                                                        "sw_version_0": "V1", "sw_version_1": "V2"}))
    b["gpon_mtime_ago"] = 5000
    b["trace"]["records"] += [
        ident_read(20, NOW - 900, 256, 0, {1: ("SPGA", 4), 2: ("CC4.B", 14)}),
        ident_read(21, NOW - 899, 257, 0, {1: ("SPGMAC", 20)}),
        ident_read(22, NOW - 898, 7, 0, {1: ("V0", 14)}),
        ident_read(23, NOW - 897, 7, 1, {1: ("V3", 14)}, upload=True)]


def sc_fd13_match(b):
    """negative control: every read equals its setting (the version padded with spaces: ident_pad)"""
    sc_fd13(b)
    b["trace"]["records"] = [r for r in b["trace"]["records"] if r["seq"] < 20] + [
        ident_read(20, NOW - 900, 256, 0, {1: ("SPGA", 4), 2: ("CC4.A         ", 14)}),
        ident_read(22, NOW - 898, 7, 0, {1: ("V1", 14)}), ident_read(23, NOW - 897, 7, 1, {1: ("V2", 14)}, upload=True)]


def sc_fd13_newer_read(b):
    """the newest read of the version is right (an older wrong one does not count)"""
    sc_fd13(b)
    b["trace"]["records"] += [ident_read(30, NOW - 800, 256, 0, {2: ("CC4.A", 14)}), ident_read(31, NOW - 799, 7, 0, {1: ("V1", 14)}),
                              ident_read(32, NOW - 798, 7, 1, {1: ("V2", 14)})]


def sc_fd13_device(b):
    """W1189 (R3): the identity options are empty and the device in force gives the version (its row from model): the OLT
    reading another one is the same defect — named, `from` model (the row's in_force.from, as omcid writes it)"""
    sc_fd13(b)
    set_cell(b["persona"]["persona"], "ont_version", frm="model")
    del b["gpon"]["ont_version"]


def sc_fd13_no_omcid(b):
    """negative control: no omcid document (it does not run) — what the module presents is not known -> nothing compared"""
    sc_fd13(b)
    b["persona"]["persona"] = None                # (no persona.json: omcid wrote no persona)


def sc_fd13_changed_since(b):
    """negative control: the settings changed AFTER the reads (a change waits for the provider's next read)"""
    sc_fd13(b)
    b["gpon_mtime_ago"] = 10


def sc_fd13_no_custom(b):
    """negative control: no software version configured — omcid presents the boot loader's (the rows' value and hex null, from
    module): nothing to compare it with; only the software versions differ"""
    sc_fd13_match(b)
    for i in ("sw_version_0", "sw_version_1"):
        set_cell(b["persona"]["persona"], i, value=None, hex=None, frm="module")
    b["trace"]["records"] = [r for r in b["trace"]["records"] if r["seq"] != 22] + [ident_read(22, NOW - 898, 7, 0, {1: ("V9", 14)})]


def fd13_ok(want, frm=None):
    def chk(d):
        f = fid(d, "id.not_applied")
        got = [(x["id"], x["sent"], x["setting"]) for x in f["facts"]["fields"]] if f else []
        if got != want:
            return "fields %r, want %r" % (got, want)
        if frm and f and [x["from"] for x in f["facts"]["fields"]] != frm:
            return "from %r, want %r" % ([x["from"] for x in f["facts"]["fields"]], frm)
        if f and (f["fix"]["kind"] != "none" or f["severity"] != "warn" or len(f["evidence"]) != len(want)):
            return "finding %r" % f
        return None
    return chk


def refusals_are(want):
    """the document's refusals, newest first: [(class, instance, action, result, meaning)], and harmless == (meaning != other)"""
    def chk(d):
        got = [(e["class"], e["instance"], e["action"], e["result"], e["meaning"]) for e in d["refusals"]]
        if got != want:
            return "refusals %r" % got
        bad = [e for e in d["refusals"] if e["harmless"] != (e["meaning"] != "other") or not e["text"]]
        return "harmless/text %r" % bad if bad else None
    return chk


def omci_facts(**want):
    def chk(d):
        f = d["stages"][2]["facts"]
        bad = {k: f.get(k) for k, v in want.items() if f.get(k) != v}
        return "omci facts %r" % bad if bad else None
    return chk


def all_of(*fns):
    def chk(d):
        for fn in fns:
            r = fn(d)
            if r:
                return r
        return None
    return chk


IDENT3 = [(256, 0, 8, 9, "identity"), (256, 0, 9, 1, "identity"), (256, 0, 9, 1, "identity")]
WACKE = [(247, 1, 18, 5, "vendor_probe"), (247, 1, 18, 5, "vendor_probe"), (11, 4, 9, 5, "uni_probe"), (11, 3, 9, 5, "uni_probe"),
         (11, 2, 9, 5, "uni_probe"), (11, 1, 9, 5, "uni_probe"), (247, 1, 18, 5, "vendor_probe"), (247, 0, 9, 5, "vendor_probe"),
         (11, 4, 8, 5, "uni_probe"), (11, 3, 8, 5, "uni_probe"), (11, 2, 8, 5, "uni_probe"), (11, 1, 8, 5, "uni_probe")]


def sc_omci_nothing_made(b):
    """MIB uploaded, the provider still talking, nothing created yet (no recording): still setting up, not ok"""
    for k in S(b, "omci_stats")["me"]:
        S(b, "omci_stats")["me"][k]["create"] = 0
    b["trace"] = None


# ---- TASKS #632 N2.7: the OMCI counters are OUR omcid's omci_stats.json (W1224: ngd.json's copy of an omci_ngd before N2.7 is
# no longer read, and its neutral `omci` is gone). N27_PID: an omcid that is not running.
N27_PID = 4343


def sc_n27_no_stats(b):
    """no omci_stats.json (omcid never ran): the counters are unknown"""
    b["omci_stats"] = None


def sc_n27_stats_dead(b):
    """omci_stats.json of an omcid that is gone: the counters are unknown, the input not running"""
    b["omci_stats"]["pid"] = N27_PID


def n27_why(missing, not_running):
    def f(d):
        fa = d["stages"][2]["facts"]
        if fa.get("missing") != missing or fa.get("not_running") != not_running or fa.get("programs") != ["omcid"]:
            return "facts %r" % fa
        return None
    return f


# ---- TASKS #503: the traffic stage from omci_ngd's live counters (STATUS_SCHEMA §12.1: its `live` method, the newest 16 samples;
#      uni.rx = from the router, uni.tx = to it; gem.<i>.rx = from the fibre). The sandbox clock is NOW; FAST = 1 s samples.
LIVE_UNI = ("uni.rx_kbps", "uni.tx_kbps", "uni.rx_pps", "uni.tx_pps")


def live_doc(vals=None, n=16, end_ms=NOW * 1000 - 400, period=1000, updated=NOW - 1, pid=PID_NGD, t=None):
    """a FAST live document: every id of the contract the stage reads, uni.* = the management session the bench measured
    (7 frames/s, 12/15 kbit/s each way, 2026-09-30), gem.* null (no index in use); vals = {id: value | [values] | None}"""
    t = t or [end_ms - (n - 1 - i) * period for i in range(n)]
    n = len(t)
    m = {"uni.rx_kbps": 12, "uni.tx_kbps": 15, "uni.rx_pps": 7, "uni.tx_pps": 7}
    for i in range(8):
        m["gem.%d.rx_kbps" % i] = None
        m["gem.%d.tx_kbps" % i] = None
    m.update(vals or {})
    cols = {k: (list(v) if isinstance(v, list) else [v] * n) for k, v in m.items()}
    cols["cpu.util_pm"] = [10] * n
    return {"schema": "omci-ng/1", "tool": "live", "version": "omci-utils-ng omci_ngd 1.2", "pid": pid,
            "live": {"seq": 400, "ring": "fast", "tier": "fast", "period_ms": period, "inv_seq": 1,
                     "cost": {"max_us": 9000, "mean_us": 6800, "ticks": 400}, "t": t, "m": cols},
            "uptime_s": 9000, "updated_s": updated}


def live_inv(gem_in_use, pid=PID_NGD):
    return env("live_inv", pid, {"inv_seq": 1, "kernel": "6.12.94", "start_uptime_s": 53, "gem_in_use": gem_in_use})


# the chip's GEM ports (rpcd's cached `omng qos_hw` answer): the OMCI channel at index 0, the internet service's 1101 at 1
GEM_MAP = [{"id": 1024, "idx": 0, "is_omci": 1, "is_mc": 0}, {"id": 1101, "idx": 1, "is_omci": 0, "is_mc": 0}]


def sc_live_port_ok(b):
    """no GEM map: the port totals (which include this page's own traffic) -> ok, source port"""
    b["live"] = live_doc()


def sc_live_port_none(b):
    """the port counted nothing either way over 15 s -> none"""
    b["live"] = live_doc({k: 0 for k in LIVE_UNI})


def sc_live_stale(b):
    """the tail was last written 30 s ago (no page watched since): never read as 'no traffic'"""
    b["live"] = live_doc({k: 0 for k in LIVE_UNI}, end_ms=(NOW - 30) * 1000, updated=NOW - 30)


def sc_live_dead(b):
    """a fresh-looking tail whose omci_ngd is gone"""
    b["live"] = live_doc(pid=4711)


def sc_live_few(b):
    """FAST has just started: two zero samples 1 s apart are not enough for 'none'"""
    b["live"] = live_doc({k: 0 for k in LIVE_UNI}, n=2)


def sc_live_no_counters(b):
    """fresh, but the port counters did not read (null)"""
    b["live"] = live_doc({k: None for k in LIVE_UNI})


def sc_refusal_own_uni(b):
    """CODES.md §7 `uni_probe` spares the module's OWN port: a refused read (result 5) of the Service Map's router point is not
    a routine probe of a port the module lacks — it reads `other`"""
    b["service_map"]["router_point"] = router_point(11, 2, 1, 1, 1)
    S(b, "omci_stats")["last_errors"] = [
        {"direction": "up", "class": 11, "instance": 2, "action": 9, "result": 5, "clock_s": NOW - 20},
        {"direction": "up", "class": 11, "instance": 3, "action": 9, "result": 5, "clock_s": NOW - 22}]


def sc_observed_outranks(b):
    """TASKS #660 (W934) with the Service Map: a service-stage warning (me.uni_type_veip's refused answers: svc.settings) while
    two-way traffic is OBSERVED on the service — the stage reads svc.ok (outranked), the finding keeps its severity and gets
    the traffic as evidence"""
    sc_uni_type(b)
    sc_live_service_ok(b)


def observed_ok(d):
    s = d["stages"][3]
    f = fid(d, "me.uni_type_veip")
    if s["facts"].get("outranked") != "svc.settings" or (s["facts"].get("observed") or {}).get("down_kbps") != 800:
        return "service facts %r" % {k: s["facts"].get(k) for k in ("outranked", "observed")}
    if not f or f["severity"] != "warn" or "ev.service_traffic" not in [e["code"] for e in f["evidence"]]:
        return "me.uni_type_veip %r" % ((f and (f["severity"], [e["code"] for e in f["evidence"]])),)
    return None


def sc_live_service_ok(b):
    """the GEM map resolves the service: its own rates (800 kbit/s down, 120 up), not the port's"""
    b["live"] = live_doc({"gem.1.rx_kbps": 800, "gem.1.tx_kbps": 120, "gem.0.rx_kbps": 3, "gem.0.tx_kbps": 3})
    b["live_inv"] = live_inv([0, 1])
    b["gem_map"] = GEM_MAP


def sc_live_service_idle(b):
    """the service's index never counted a frame (not in gem_in_use, so the sampler read it as null) while the port carries
    this page's traffic: the service passes nothing -> none (the port's traffic is not taken for it)"""
    b["live"] = live_doc({"gem.0.rx_kbps": 3, "gem.0.tx_kbps": 3})
    b["live_inv"] = live_inv([0])
    b["gem_map"] = GEM_MAP


def sc_live_service_up_only(b):
    """the router sends on the service, nothing comes back"""
    b["live"] = live_doc({"gem.1.rx_kbps": 0, "gem.1.tx_kbps": 50})
    b["live_inv"] = live_inv([1])
    b["gem_map"] = GEM_MAP


def sc_live_service_down_only(b):
    b["live"] = live_doc({"gem.1.rx_kbps": 400, "gem.1.tx_kbps": 0})
    b["live_inv"] = live_inv([1])
    b["gem_map"] = GEM_MAP


def sc_live_unmapped(b):
    """the GEM map names other ports only (and 1101 as the OMCI channel): the service cannot be followed -> the port"""
    b["live"] = live_doc({"gem.1.rx_kbps": 0, "gem.1.tx_kbps": 0})
    b["live_inv"] = live_inv([1])
    b["gem_map"] = [{"id": 1101, "idx": 1, "is_omci": 1}, {"id": 2000, "idx": 2, "is_omci": 0}]


def sc_live_high_index(b):
    """the service's index (20) has no gem.<i> id in the sampler (0-15, NGD_LIVE_GEMS since TASKS #672 F8): the port"""
    b["live"] = live_doc()
    b["live_inv"] = live_inv([1])
    b["gem_map"] = [{"id": 1101, "idx": 20, "is_omci": 0}]


def sc_live_window(b):
    """four samples a minute apart (a tier change) carried traffic; the twelve FAST ones since are silent: only the last 20 s
    count -> none"""
    end = NOW * 1000 - 400
    t = [end - 11000 - (4 - i) * 60000 for i in range(4)] + [end - (11 - i) * 1000 for i in range(12)]
    b["live"] = live_doc({"uni.rx_pps": [9] * 4 + [0] * 12, "uni.tx_pps": [9] * 4 + [0] * 12, "uni.rx_kbps": [20] * 4 + [0] * 12,
                          "uni.tx_kbps": [20] * 4 + [0] * 12}, t=t)


def sc_live_idle_no_port(b):
    """the service's index is not in use, but the port counters did not read either (a device handle down?): nothing is
    inferred -> no-counters"""
    b["live"] = live_doc({k: None for k in LIVE_UNI})
    b["live_inv"] = live_inv([])
    b["gem_map"] = GEM_MAP


def sc_live_port_trickle(b):
    """under half a frame per second each way (rounded to 0), but the bit rates read 1 kbit/s: traffic moved -> ok"""
    b["live"] = live_doc({"uni.rx_pps": 0, "uni.tx_pps": 0, "uni.rx_kbps": 1, "uni.tx_kbps": 1})


def sc_live_ambiguous(b):
    """the GEM map lists 1101 at two indices: ambiguous, not followed -> the port"""
    b["live"] = live_doc({"gem.1.rx_kbps": 0, "gem.1.tx_kbps": 0})
    b["live_inv"] = live_inv([1])
    b["gem_map"] = [{"id": 1101, "idx": 1, "is_omci": 0}, {"id": 1101, "idx": 2, "is_omci": 0}]


def tr_facts(want):
    """the traffic stage's facts contain <want> (a subset check)"""
    def check(d):
        f = d["stages"][4]["facts"]
        bad = {k: f.get(k) for k, v in want.items() if f.get(k) != v}
        return None if not bad else "traffic facts %r (want %r)" % (bad, want)
    return check


def st(*pairs):
    return dict(zip(("light", "registered", "omci", "service", "traffic"), pairs))


OK5 = st(("ok", "light.ok"), ("ok", "reg.ok"), ("ok", "omci.ok"), ("ok", "svc.ok"), ("unknown", "traffic.unknown"))
WAIT3 = (("wait", "omci.wait_reg"), ("wait", "svc.wait_omci"), ("wait", "traffic.wait_service"))


def fid(doc, i):
    return next((f for f in doc["findings"] if f["id"] == i), None)


# name -> (edit, expected stages {id: (state, code)}, expected finding ids, extra check -> error text or None)
SCENARIOS = {
    "all_good": (None, OK5, set(), lambda d: None if d["stages"][0]["facts"]["rx_dbm"] == -18.2 else "rx_dbm %r" % d["stages"][0]["facts"]["rx_dbm"]),
    "no_light": (sc_no_light, st(("err", "light.none"), ("wait", "reg.wait_light"), *WAIT3), set(), None),
    "low_light": (sc_low_light, dict(OK5, light=("warn", "light.low")), set(),
                  lambda d: None if d["stages"][0]["facts"]["rx_dbm"] == -28.2 else "rx_dbm %r" % d["stages"][0]["facts"]["rx_dbm"]),
    "high_light": (sc_high_light, dict(OK5, light=("warn", "light.high")), set(),
                   lambda d: None if d["stages"][0]["facts"]["rx_source"] == "monitor" else "source"),
    "raw_zero": (sc_raw_zero, OK5, set(), lambda d: None if d["stages"][0]["facts"]["rx_dbm"] is None else "rx_dbm not null"),
    "never_registered": (sc_never_registered, st(("ok", "light.ok"), ("err", "reg.o1o2"), *WAIT3), set(), None),
    "reg_in_progress": (sc_reg_in_progress, st(("ok", "light.ok"), ("wait", "reg.in_progress"), *WAIT3), set(), None),
    "serial_unknown": (sc_serial_unknown, st(("ok", "light.ok"), ("err", "reg.no_id"), *WAIT3), {"id.serial", "reg.power_stepping"},
                       lambda d: None if fid(d, "id.serial")["fix"]["tier"] == 2 and fid(d, "id.serial")["fix"]["ask"] == ["nSerial"] else "fix"),
    # TASKS #605 (W872): the O3 stall's second cause — the provider never hears the stick at its launch power. OFFERED (tier 2,
    # one uci pair, live, no attempt counted, risk launch_power); the switch already on: the finding stays, no offer
    "serial_unknown_power_offer": (sc_serial_unknown, st(("ok", "light.ok"), ("err", "reg.no_id"), *WAIT3),
                                   {"id.serial", "reg.power_stepping"}, check_power_offer),
    "serial_unknown_power_on": (sc_serial_unknown_power_on, st(("ok", "light.ok"), ("err", "reg.no_id"), *WAIT3),
                                {"id.serial", "reg.power_stepping"},
                                lambda d: None if fid(d, "reg.power_stepping")["fix"]["kind"] == "none" and
                                fid(d, "reg.power_stepping")["facts"]["on"] is True else "an offer while the switch is on"),
    "wrong_password": (sc_wrong_password, st(("ok", "light.ok"), ("err", "reg.password"), *WAIT3), {"id.password"}, None),
    "loid_unknown": (sc_loid_unknown, st(("ok", "light.ok"), ("err", "reg.loid"), *WAIT3), {"id.loid"},
                     loid_ok(2, ["omci_loid", "omci_lpwd"])),
    "loid_password": (sc_loid_password, st(("ok", "light.ok"), ("err", "reg.loid"), *WAIT3), {"id.loid"}, loid_ok(3, ["omci_lpwd"])),
    "loid_clash": (sc_loid_clash, st(("ok", "light.ok"), ("err", "reg.loid"), *WAIT3), {"id.loid"}, loid_ok(4, None)),
    "loid_accepted": (sc_loid_accepted, OK5, set(), None),
    "wrong_password_kept": (sc_wrong_password_kept, st(("ok", "light.ok"), ("err", "reg.password"), *WAIT3), {"id.password"}, None),
    "password_accepted": (sc_password_accepted, st(("ok", "light.ok"), ("err", "reg.o1o2"), *WAIT3), set(), None),
    "password_long_ago": (sc_password_long_ago, st(("ok", "light.ok"), ("err", "reg.o1o2"), *WAIT3), set(), None),
    "password_other_onu": (sc_password_other_onu, st(("ok", "light.ok"), ("err", "reg.o1o2"), *WAIT3), set(), None),
    "disabled": (sc_disabled, st(("ok", "light.ok"), ("err", "reg.disabled"), *WAIT3), set(), None),
    "flap": (sc_flap, dict(OK5, registered=("warn", "reg.flap")), set(), None),
    "omci_silent": (sc_omci_silent, st(("ok", "light.ok"), ("ok", "reg.ok"), ("err", "omci.silent"),
                                       ("wait", "svc.wait_omci"), ("wait", "traffic.wait_service")), set(), None),
    "stalled_trace": (sc_stalled_trace, st(("ok", "light.ok"), ("ok", "reg.ok"), ("err", "omci.stalled"),
                                           ("wait", "svc.wait_omci"), ("wait", "traffic.wait_service")),
                      {"id.olt_checks_identity"},
                      lambda d: None if fid(d, "id.olt_checks_identity")["facts"]["identity_reads"] == [7, 256, 257] and
                      fid(d, "id.olt_checks_identity")["fix"]["ask"] == ["persona"] and
                      set(fid(d, "id.olt_checks_identity")["fix"]) == IDENT_FIX_KEYS else
                      "identity_reads %r / ask %r" % (fid(d, "id.olt_checks_identity")["facts"]["identity_reads"],
                                                     fid(d, "id.olt_checks_identity")["fix"].get("ask"))),
    "stalled_no_trace": (sc_stalled_no_trace, st(("ok", "light.ok"), ("ok", "reg.ok"), ("err", "omci.stalled"),
                                                 ("wait", "svc.wait_omci"), ("wait", "traffic.wait_service")),
                         {"id.olt_checks_identity"},
                         lambda d: None if fid(d, "id.olt_checks_identity")["facts"]["recording"] is False else "recording"),
    # #599 MT1 (W774): a ZTE OLT reading ME 134 instances 1+ (extra IP hosts) the stick does not have -> me.ip_hosts (info)
    "ip_hosts": (sc_ip_hosts, OK5, {"me.ip_hosts"}, ip_hosts_ok),
    # W866 (TASKS #633 MT1): the offer — none while the setting holds as many; capped at 10
    "ip_hosts_have": (sc_ip_hosts_have, OK5, {"me.ip_hosts"}, lambda d: ip_hosts_ok(d, offer=None, current=3)),
    "ip_hosts_cap": (sc_ip_hosts_cap, OK5, {"me.ip_hosts"}, lambda d: ip_hosts_ok(d, offer=10, max_instance=12)),
    "ip_hosts_not_zte": (sc_ip_hosts_not_zte, OK5, set(),
                         lambda d: "me.ip_hosts should fire only on a ZTE OLT" if fid(d, "me.ip_hosts") else None),
    # #599 W773 §4.8: the upstream burst-preamble budget over 1024 bits -> us.header_clip (info); 1016 bits does not fire
    "header_clip": (sc_header_clip, OK5, {"us.header_clip"}, header_clip_ok),
    "header_ok": (sc_header_ok, OK5, set(),
                  lambda d: "us.header_clip should not fire at 1016 bits" if fid(d, "us.header_clip") else None),
    # #599 W773 §5: a re-ranging whose Assign_Alloc-ID order changed -> ploam.alloc_reorder (info); the same order does not fire
    "alloc_reorder": (sc_alloc_reorder, OK5, {"ploam.alloc_reorder"}, alloc_reorder_ok),
    "alloc_same_order": (sc_alloc_same_order, OK5, set(),
                         lambda d: "ploam.alloc_reorder should not fire when the order is unchanged" if fid(d, "ploam.alloc_reorder") else None),
    "veip_pointer": (sc_veip_pointer, dict(OK5, omci=("warn", "omci.errors")), {"me.unknown_instance_slot14", "omci.other_refused"}, veip_pointer_ok),
    "mgmt_vlan_local": (sc_mgmt_vlan_local, OK5, {"mgmt.vlan_local"},
                        lambda d: None if fid(d, "mgmt.vlan_local")["severity"] == "info" and
                        fid(d, "mgmt.vlan_local")["facts"] == {"mgmt_vlan": 4015} else "facts"),
    "unknown_me": (sc_unknown_me, dict(OK5, omci=("warn", "omci.errors")), {"me.unknown_class_65530", "omci.other_refused"},
                   unk_ok(65530, "vendor-specific", "It requested item 65530.")),
    "unknown_me_zte_65296": (sc_unknown_me_zte_65296, OK5, {"me.unknown_class_65296"},
                             zte_65296_ok),
    # TASKS #642 (W873): the classes below 65280 that collide are keyed to the OLT's maker
    "unknown_me_250_zte": (sc_unknown_me_250_zte, OK5, {"me.unknown_class_250"},
                           unk_ok(250, "ZTE", "It is a ZTE-specific item.")),
    "unknown_me_250_ericsson": (sc_unknown_me_250_ericsson, OK5, {"me.unknown_class_250"},
                                unk_ok(250, "Ericsson", "It is an Ericsson-specific item.")),
    "unknown_me_250_unknown": (sc_unknown_me_250_unknown, OK5, {"me.unknown_class_250"},
                               unk_ok(250, "vendor-specific", "It requested item 250.")),
    "unknown_me_253_huawei": (sc_unknown_me_253_huawei, OK5, {"me.unknown_class_253"},
                              unk_ok(253, "vendor-specific", "It requested item 253.")),
    "unknown_instance": (sc_unknown_instance, dict(OK5, omci=("warn", "omci.errors")), {"me.unknown_instance_slot2", "omci.other_refused"},
                         lambda d: (None if fid(d, "me.unknown_instance_slot2")["fix"]["uci"] == [["gpon", "onu", "pon_slot", "2"]] else "fix")
                         # a slot the stick could take, its own port, a filter Set: none is a harmless probe (CODES.md §7)
                         or refusals_are([(11, 0x0201, 8, 5, "other"), (11, 257, 8, 5, "other"), (84, 0x0301, 8, 5, "other"), (11, 2, 9, 5, "uni_probe")])(d)),
    "fw_blocked": (sc_fw_blocked, OK5, {"fw.push_blocked"},
                   lambda d: None if len(d["guard"]["blocked"]) == 2 and d["guard"]["enabled"] else "guard"),
    "guard_off": (sc_guard_off, OK5, {"fw.guard_off"}, lambda d: None if d["guard"]["enabled"] is False else "guard"),
    "persona": (sc_persona, OK5, {"omcid.persona"}, persona_ok),          # TASKS #687 (W1064)
    "persona_not_applied": (sc_persona_not_applied, OK5, set(), None),
    "persona_named_template": (sc_persona_named_template, OK5, set(), None),
    "router_advice": (sc_router_advice, OK5, {"omcid.persona", "router.advice"}, router_advice_ok),
    "persona_unusable": (sc_persona_unusable, OK5, {"id.persona_unusable", "router.advice"}, persona_unusable_ok),
    "router_advice_unknown": (sc_router_advice_unknown, OK5, {"omcid.persona", "router.advice"}, router_advice_unknown_ok),
    "router_advice_only_unknown": (sc_router_advice_only_unknown, OK5, {"omcid.persona"}, None),
    "router_advice_no_olt_version": (sc_router_advice_no_olt_version, OK5, {"omcid.persona", "router.advice"},
                                     router_advice_no_olt_version_ok),
    # TASKS #777 R1 (W1279): ONE plan, merged by kind on one precedence over `evidence`
    "router_plan_olt_over_model": (sc_router_plan_olt_over_model, OK5, {"omcid.persona", "router.advice"},
                                   router_plan_olt_over_model_ok),
    "router_plan_mld_beside_igmp": (sc_router_plan_mld_beside_igmp, OK5, {"omcid.persona", "router.advice"},
                                    router_plan_mld_beside_igmp_ok),
    "router_plan_model_over_provisional": (sc_router_plan_model_over_provisional, OK5, {"omcid.persona", "router.advice"},
                                           router_plan_model_over_provisional_ok),
    # W1272 (TASKS #772): the line's TV rows, from the Service Map; none on a line without a delivered TV service
    "router_tv_vlan": (sc_router_tv_vlan, OK5, {"router.advice"}, router_tv_ok(
        [("igmp_proxy", {"vid": 200, "tagged": True, "internet": False, "services": ["bp:0x0003"]}),
         ("tv_firewall", {"proto": "igmp", "net": "224.0.0.0/4"}),
         ("igmp_version", {"v": 2, "services": ["bp:0x0003"]}), ("igmp_snooping", {})],
        ["(IGMP proxy)", "VLAN 200 of the router's connection to the module", "UDP to 224.0.0.0/4", "(IGMP version 2)",
         "(IGMP snooping)"])),
    "router_tv_internet": (sc_router_tv_internet, OK5, {"router.advice"}, router_tv_ok(
        [("igmp_proxy", {"vid": 12, "tagged": True, "internet": True, "services": ["bp:0x0003"]}),
         ("tv_firewall", {"proto": "igmp", "net": "224.0.0.0/4"}),
         ("igmp_version", {"v": 3, "services": ["bp:0x0003"]}), ("igmp_snooping", {})],
        ["upstream side is the router's internet connection", "(IGMP version 3)"])),
    "router_tv_untagged_noprofile": (sc_router_tv_untagged_noprofile, OK5, {"router.advice"}, router_tv_ok(
        [("igmp_proxy", {"vid": None, "tagged": False, "internet": False, "services": ["bp:0x0003"]}),
         ("tv_firewall", {"proto": "igmp", "net": "224.0.0.0/4"}), ("igmp_snooping", {})],
        ["without a VLAN tag"])),
    "router_tv_mld": (sc_router_tv_mld, OK5, {"router.advice"}, router_tv_ok(
        [("igmp_proxy", {"vid": 200, "tagged": True, "internet": False, "services": ["bp:0x0003"]}),
         ("tv_firewall", {"proto": "mld", "net": "ff00::/8"}),
         ("mld_version", {"v": 2, "services": ["bp:0x0003"]}), ("igmp_snooping", {})],
        ["(MLD, and UDP to ff00::/8)", "(MLD version 2)"])),
    "router_tv_any": (sc_router_tv_any, OK5, {"router.advice"}, router_tv_ok(
        [("igmp_proxy", {"vid": None, "tagged": None, "internet": False, "services": ["bp:0x0003"]}),
         ("tv_firewall", {"proto": "igmp", "net": "224.0.0.0/4"}),
         ("igmp_version", {"v": 2, "services": ["bp:0x0003"]}), ("igmp_snooping", {})],
        ["on the VLANs the TV arrives on"])),
    "router_tv_two": (sc_router_tv_two, OK5, {"router.advice"}, router_tv_ok(
        [("igmp_proxy", {"vid": 200, "tagged": True, "internet": False, "services": ["bp:0x0003"]}),
         ("igmp_proxy", {"vid": 300, "tagged": True, "internet": False, "services": ["bp:0x0004"]}),
         ("tv_firewall", {"proto": "igmp", "net": "224.0.0.0/4"}),
         ("igmp_version", {"v": 2, "services": ["bp:0x0003", "bp:0x0004"]}), ("igmp_snooping", {})],
        ["VLAN 200 of", "VLAN 300 of"])),
    "router_tv_none": (sc_router_tv_none, OK5, set(), no_router_tv),
    "router_tv_not_delivered": (sc_router_tv_not_delivered, OK5, set(), no_router_tv),
    "router_tv_absent_uni": (sc_router_tv_absent_uni, OK5, set(), no_router_tv),
    "accepted": (sc_accepted, OK5, {"omcid.accepted"}, accepted_ok),               # TASKS #689 (W1066)
    "answer_persona": (sc_answer_persona, OK5, set(), None),                     # W1079
    "accepted_probes": (sc_accepted_probes, OK5, {"omcid.accepted"}, accepted_probes_ok),
    "refused": (sc_refused, OK5, {"omcid.refused"}, refused_ok),                 # W1079 (Q2)
    "refused_stale": (sc_refused_stale, OK5, set(), None),
    # W1071: the default policy's stored requests feed the self-repair findings (fixtures/w1071_*.json); W1101 (TASKS #699, Q24):
    # only where the Service Map shows what they cost, and never the omci stage (the module answered them: OK5's omci.ok)
    "w1071_anime4000_pptp": (sc_w1071_anime4000_pptp, dict(OK5, service=("warn", "svc.settings")),
                             {"me.uni_type_veip", "me.unknown_instance_slot14", "omcid.accepted"}, w1071_uni_ok),
    "w1071_anime4000_pptp_stale": (sc_w1071_anime4000_pptp_stale, OK5, {"omcid.accepted"}, None),
    "w1071_anime4000_pptp_unlisted": (sc_w1071_anime4000_pptp_unlisted, OK5, {"omcid.accepted"}, w1071_unlisted_ok),
    "w1071_anime4000_pptp_persona": (sc_w1071_anime4000_pptp_persona, OK5, {"omcid.persona"}, None),
    "w1071_anime4000_veip": (sc_w1071_anime4000_veip, OK5, {"me.unknown_instance_slot1", "omcid.accepted"}, w1071_veip_ok),
    "w1071_wacke_veip": (sc_w1071_wacke_veip, OK5, {"omcid.accepted"}, None),
    # W1180 (TASKS #754): a service placed nowhere is a loss only with a VLAN no delivered service carries, or frames on its own
    # GEM ports (fixtures/w1180_anime4000_isp.json: the unit's own documents of anime4000's r679 ISP line)
    "w1180_anime4000_isp": (sc_w1180_anime4000_isp, OK5, {"svc.absent_uni_duplicate", "omcid.accepted"},
                            w1180_dup_ok(W1180_DUP, [209, 500], ["bp:0xe102", "bp:0xe104"])),
    "w1180_anime4000_isp_oldmap": (sc_w1180_anime4000_isp_oldmap, dict(OK5, service=("warn", "svc.settings")),
                                   {"me.uni_type_pptp", "me.unknown_instance_slot1", "omcid.accepted"}, w1180_lost_ok(W1180_DUP)),
    "w1180_anime4000_isp_frames": (sc_w1180_anime4000_isp_frames, dict(OK5, service=("warn", "svc.settings")),
                                   {"me.uni_type_pptp", "me.unknown_instance_slot1", "svc.absent_uni_duplicate", "omcid.accepted"},
                                   lambda d: w1180_lost_ok(["bp:0x1102"])(d) or
                                   w1180_dup_ok(["bp:0x1103"], [209], ["bp:0xe104"])(d)),
    "w1180_anime4000_isp_sent": (sc_w1180_anime4000_isp_sent, dict(OK5, service=("warn", "svc.settings")),
                                 {"me.uni_type_pptp", "me.unknown_instance_slot1", "svc.absent_uni_duplicate", "omcid.accepted"},
                                 w1180_lost_ok(["bp:0x1102"])),
    "w1180_anime4000_isp_unknown": (sc_w1180_anime4000_isp_unknown, dict(OK5, service=("warn", "svc.settings")),
                                    {"me.uni_type_pptp", "me.unknown_instance_slot1", "svc.absent_uni_duplicate", "omcid.accepted"},
                                    w1180_lost_ok(["bp:0x1102"])),
    "w1180_anime4000_isp_vlan": (sc_w1180_anime4000_isp_vlan, dict(OK5, service=("warn", "svc.settings")),
                                 {"me.uni_type_pptp", "me.unknown_instance_slot1", "svc.absent_uni_duplicate", "omcid.accepted"},
                                 lambda d: w1180_lost_ok(["bp:0x1103"])(d) or
                                 w1180_dup_ok(["bp:0x1102"], [500], ["bp:0xe102"])(d)),
    "w1180_anime4000_isp_upstream": (sc_w1180_anime4000_isp_upstream, dict(OK5, service=("warn", "svc.settings")),
                                     {"me.uni_type_pptp", "me.unknown_instance_slot1", "svc.absent_uni_duplicate", "omcid.accepted"},
                                     w1180_lost_ok(["bp:0x1103"])),
    "w1180_anime4000_isp_carrier_no": (sc_w1180_anime4000_isp_carrier_no, dict(OK5, service=("warn", "svc.partial")),
                                       {"me.uni_type_pptp", "me.unknown_instance_slot1", "svc.absent_uni_duplicate",
                                        "svc.not_delivered_bp:0xe104", "omcid.accepted"},
                                       w1180_lost_ok(["bp:0x1103"])),
    "w1180_anime4000_isp_anyfilter": (sc_w1180_anime4000_isp_anyfilter, dict(OK5, service=("warn", "svc.settings")),
                                      {"me.uni_type_pptp", "me.unknown_instance_slot1", "svc.absent_uni_duplicate", "omcid.accepted"},
                                      w1180_lost_ok(["bp:0x1102"])),
    # W1334 part K2: a second bridge's services (same_vlan / other_bridge) on the module's own point
    "k2_same_vlan": (sc_k2_same_vlan, OK5, {"svc.same_vlan", "omcid.accepted"},
                     k2_same_ok(W1180_DUP, [209, 500], ["bp:0xe102", "bp:0xe104"])),
    "k2_same_vlan_frames": (sc_k2_same_vlan_frames, dict(OK5, service=("warn", "svc.partial")),
                            {"svc.same_vlan", "svc.not_delivered_bp:0x1102", "omcid.accepted"},
                            k2_same_ok(["bp:0x1103"], [209], ["bp:0xe104"])),
    "k2_other_bridge": (sc_k2_other_bridge, dict(OK5, service=("warn", "svc.partial")),
                        {"svc.same_vlan", "svc.not_delivered_bp:0x1103", "omcid.accepted"},
                        k2_same_ok(["bp:0x1102"], [500], ["bp:0xe102"])),
    "veip_pointer_stored": (sc_veip_pointer_stored, OK5, {"omcid.accepted"}, veip_pointer_stored_ok),
    "veip_pointer_stored_lost": (sc_veip_pointer_stored_lost, OK5, {"me.unknown_instance_slot14", "omcid.accepted"},
                                 veip_pointer_stored_lost_ok),
    "veip_pointer_stored_other_slot": (sc_veip_pointer_stored_other_slot, OK5, {"omcid.accepted"}, veip_pointer_stored_ok),
    # W1232 (W1228 §4 C2), W1334 §5.6 R4: the owner's slot is read under every shape — the device's own template too
    "veip_pointer_stored_ignored": (sc_veip_pointer_stored_ignored, OK5, {"me.unknown_instance_slot14", "omcid.accepted"},
                                    lambda d: veip_pointer_stored_lost_ok(d) or read_ok("me.unknown_instance_slot14", "current", None)(d)),
    "veip_pointer_stored_module_mib": (sc_veip_pointer_stored_module_mib, OK5, {"me.unknown_instance_slot14", "omcid.accepted"},
                                       lambda d: veip_pointer_stored_lost_ok(d) or
                                       (None if fid(d, "me.unknown_instance_slot14")["facts"].get("current") == 3 else
                                        "current %r (want the shape's 3)" % fid(d, "me.unknown_instance_slot14")["facts"].get("current"))),
    "veip_pointer_model": (sc_veip_pointer_model, dict(OK5, omci=("warn", "omci.errors")),
                           {"me.unknown_instance_slot14", "omci.other_refused"},
                           read_ok("me.unknown_instance_slot14", "current", None, [["gpon", "onu", "pon_slot", "14"]])),
    "ip_hosts_model": (sc_ip_hosts_model, OK5, {"me.ip_hosts"},
                       lambda d: read_ok("me.ip_hosts")(d) or ip_hosts_ok(d, offer=None, current=None)),
    "ip_hosts_shape": (sc_ip_hosts_shape, OK5, {"me.ip_hosts"}, lambda d: ip_hosts_ok(d, offer=None, current=3)),
    "ip_hosts_rows_model": (sc_ip_hosts_rows_model, OK5, {"me.ip_hosts", "omcid.persona"},
                            lambda d: ip_hosts_ok(d, offer=3, current=2) or
                            (None if fid(d, "omcid.persona")["facts"].get("unsupported") == "refuse" else
                             "omcid.persona %r" % fid(d, "omcid.persona")["facts"])),
    "veip_pointer_stored_named": (sc_veip_pointer_stored_named, OK5, {"me.unknown_instance_slot14", "omcid.accepted"},
                                  veip_pointer_stored_lost_ok),
    "veip_pointer_stored_oldmap": (sc_veip_pointer_stored_oldmap, OK5, {"me.unknown_instance_slot14", "omcid.accepted"},
                                   veip_pointer_stored_ok),
    "ip_hosts_stored": (sc_ip_hosts_stored, OK5, {"me.ip_hosts", "omcid.accepted"}, ip_hosts_stored_ok),
    "remote_control": (sc_remote_control, OK5, {"olt.remote_control"}, remote_control_ok),
    "omcid_not_answering": (sc_omcid_not_answering, OK5, {"omcid.not_answering"}, None),
    "fw_blocked_before_o5": (sc_fw_blocked_before_o5, st(("err", "light.none"), ("wait", "reg.wait_light"), *WAIT3),
                             {"fw.push_blocked"}, guard_before_o5_ok),
    "uni_type": (sc_uni_type, dict(OK5, omci=("warn", "omci.errors"), service=("warn", "svc.settings")), {"me.uni_type_veip", "omci.other_refused"},
                 lambda d: None if fid(d, "me.uni_type_veip")["fix"]["tier"] == 2 else "tier"),
    "uni_type_accepted": (sc_uni_type_accepted, OK5, set(), None),
    # W1232 (W1231 C2): the port type in force is omcid's resolved shape's
    "uni_type_shape_pptp": (sc_uni_type_shape_pptp, dict(OK5, omci=("warn", "omci.errors"), service=("warn", "svc.settings")),
                            {"me.uni_type_pptp", "omci.other_refused"}, uni_type_shape_pptp_ok),
    "uni_type_shape_veip": (sc_uni_type_shape_veip, dict(OK5, omci=("warn", "omci.errors")), {"omci.other_refused"}, None),
    "uni_type_model": (sc_uni_type_model, dict(OK5, omci=("warn", "omci.errors"), service=("warn", "svc.settings")),
                       {"me.uni_type_veip", "omci.other_refused"},
                       read_ok("me.uni_type_veip", "has", "pptp", [["gpon", "onu", "uni_type", "veip"]])),
    "uni_type_template": (sc_uni_type_template, dict(OK5, omci=("warn", "omci.errors"), service=("warn", "svc.settings")),
                          {"me.uni_type_veip", "omci.other_refused"}, no_change_ok("me.uni_type_veip", "template")),
    "uni_type_routed": (sc_uni_type_routed, dict(OK5, omci=("warn", "omci.errors")), {"omci.other_refused"}, None),
    # W1101 (TASKS #699): a stored request warns only where it costs a service the fix would deliver
    "uni_type_stored": (sc_uni_type_stored, OK5, {"omcid.accepted"}, None),
    "uni_type_stored_lost": (sc_uni_type_stored_lost, dict(OK5, service=("warn", "svc.settings")),
                             {"me.uni_type_veip", "omcid.accepted"}, uni_type_stored_lost_ok),
    "uni_type_stored_pptp_lost": (sc_uni_type_stored_pptp_lost, OK5, {"omcid.accepted"}, None),
    "uni_type_routed_absent": (sc_uni_type_routed_absent, dict(OK5, omci=("warn", "omci.errors"), service=("warn", "svc.settings")),
                               {"me.uni_type_veip", "omci.other_refused"}, None),
    "uni_type_routed_dup": (sc_uni_type_routed_dup, dict(OK5, omci=("warn", "omci.errors")),
                            {"omci.other_refused", "svc.absent_uni_duplicate"}, None),
    "svc_none": (sc_svc_none, dict(OK5, service=("err", "svc.none"), traffic=("wait", "traffic.wait_service")), set(), None),
    # W995: a broadcast or absent_uni service never sets the stage; mgmt_delivered false (a boolean) raises its finding
    "svc_absent_uni": (sc_svc_absent_uni, OK5, set(),
                       lambda d: None if d["stages"][3]["facts"]["unicast"] == 1 else "unicast %r" % d["stages"][3]["facts"]["unicast"]),
    "svc_absent_uni_control": (sc_svc_absent_uni_control, dict(OK5, service=("warn", "svc.partial")),
                               {"svc.not_delivered_bp:0x1102"}, None),
    "svc_broadcast_no": (sc_svc_broadcast_no, OK5, set(), None),
    # TASKS #727 (W1136): TV said "delivered" only on evidence — the mc.tv finding, never the service stage's verdict
    "tv_not_seen": (sc_tv_not_seen, OK5, {"mc.tv_bp:0x0003"}, tv_finding_ok("info", "not_seen", "possibly other subscribers")),
    "tv_blocked": (sc_tv_blocked, OK5, {"mc.tv_bp:0x0003"}, tv_finding_ok("warn", "not_seen", "holds 2 channels")),
    "tv_trickle": (sc_tv_trickle, OK5, {"mc.tv_bp:0x0003"},
                   tv_finding_ok("info", "not_seen", "Little TV traffic has reached it so far. The module holds 1 channel for "
                                 "the router. Frames passed to it so far: 438, too few for a programme being watched.")),
    "tv_waiting": (sc_tv_waiting, OK5, {"mc.tv_bp:0x0003"}, tv_finding_ok("info", "not_seen", "once the router asks")),
    "tv_read_failed": (sc_tv_read_failed, OK5, {"mc.tv_bp:0x0003"}, tv_finding_ok("info", "unknown", "cannot count")),
    "tv_not_read": (sc_tv_not_read, OK5, set(), None),
    "tv_old_map": (sc_tv_old_map, OK5, set(), None),
    "svc_rf_video": (sc_svc_rf_video, OK5, set(),
                     lambda d: None if d["stages"][3]["facts"]["unicast"] == 1 else "unicast %r" % d["stages"][3]["facts"]["unicast"]),
    "mgmt_not_delivered": (sc_mgmt_not_delivered, dict(OK5, service=("warn", "svc.settings")), {"mgmt.not_delivered"}, None),
    "mgmt_delivered": (sc_mgmt_delivered, OK5, set(), None),
    "mgmt_not_placed": (sc_mgmt_not_placed, OK5, set(), None),
    "conflict_olt": (sc_conflict_olt, OK5, {"svc.conflict_0"}, conflict_ok("info", "olt", "the OLT's own rule")),
    "conflict_module": (sc_conflict_module, OK5, {"svc.conflict_0"}, conflict_ok("info", "module", "adds such rules itself")),
    "conflict_owner": (sc_conflict_owner, dict(OK5, service=("warn", "svc.settings")), {"svc.conflict_0"},
                       conflict_ok("warn", "owner", "made on this module")),
    "conflict_unsourced": (sc_conflict_unsourced, dict(OK5, service=("warn", "svc.settings")), {"svc.conflict_0"},
                           conflict_ok("warn", None, "does not say who set it")),
    "untag_olt": (sc_untag_olt, OK5, set(), None),
    "vlans_passed": (sc_vlans_passed, OK5, {"svc.vlans_passed"}, None),
    "monitor_dead": (sc_monitor_dead, dict(OK5, light=("unknown", "light.unknown")), set(),
                     lambda d: None if d["stages"][0]["facts"]["not_running"] == ["monitor"] and d["inputs"]["not_running"] == ["monitor"] else "not_running"),
    "bare": (sc_bare, st(("unknown", "light.unknown"), ("unknown", "reg.unknown"), *WAIT3), set(),
             lambda d: None if d["recording"]["available"] is False else "recording"),
    "trace_p1_format": (sc_trace_p1_format, dict(OK5, omci=("warn", "omci.errors")), {"omci.other_refused"},
                        lambda d: None if d["recording"]["records"] == 28 and d["recording"]["held"] == 29 else
                        "records %r held %r" % (d["recording"]["records"], d["recording"]["held"])),
    "dedup": (sc_dedup, OK5, {"omci.other_refused"}, None),
    "trace_off": (sc_trace_off, OK5, set(),
                  lambda d: None if d["recording"] == {"available": False, "held": 0, "records": None, "reason": "off"} else "recording %r" % d["recording"]),
    "reg_lost": (sc_reg_lost, st(("ok", "light.ok"), ("warn", "reg.lost"), *WAIT3), set(), None),
    "reg_ranging": (sc_reg_ranging, st(("ok", "light.ok"), ("err", "reg.ranging"), *WAIT3), set(), None),
    # #599 FD5 (W774): a repeated O4->O2 ranging loop -> reg.ranging_loop (info) with the ranging-timer option, alongside reg.disabled
    "ranging_loop": (sc_ranging_loop, st(("ok", "light.ok"), ("err", "reg.disabled"), *WAIT3), {"reg.ranging_loop"}, ranging_loop_ok),
    "ranging_loop_disabled": (sc_ranging_loop_disabled, st(("ok", "light.ok"), ("err", "reg.disabled"), *WAIT3), set(),
                             lambda d: "reg.ranging_loop should be suppressed when the provider sent a Deactivate" if fid(d, "reg.ranging_loop") else None),
    "omci_in_progress": (sc_omci_in_progress, st(("ok", "light.ok"), ("ok", "reg.ok"), ("wait", "omci.in_progress"),
                                                 ("wait", "svc.wait_omci"), ("wait", "traffic.wait_service")), set(), None),
    # TASKS #632 N2.7: the counters from omcid's omci_stats.json alone
    "n27_no_stats": (sc_n27_no_stats, dict(OK5, omci=("unknown", "omci.unknown")), set(), n27_why(["omci_stats"], [])),
    "n27_stats_dead": (sc_n27_stats_dead, dict(OK5, omci=("unknown", "omci.unknown")), set(), n27_why([], ["omci_stats"])),
    "olt_unnamed": (sc_olt_unnamed, OK5, set(), lambda d: None if d["stages"][2]["facts"]["olt_known"] is False else "olt_known"),
    "identity_refused": (sc_identity_refused, OK5, set(),
                         lambda d: None if d["stages"][2]["facts"]["identity_refused"] == [256] and d["stages"][2]["facts"]["write_errors"] == 1
                         else "facts %r" % d["stages"][2]["facts"]),
    "identity_unknown_me": (sc_identity_unknown_me, dict(OK5, omci=("warn", "omci.errors")), {"me.unknown_class_256"}, None),
    "service_refused": (sc_service_refused, dict(OK5, omci=("warn", "omci.errors")), {"omci.other_refused"},
                        lambda d: None if d["stages"][2]["facts"]["identity_refused"] == [] else "identity_refused"),
    # r599: the TV channel without settings is information; the broadcast GEM port is not a service; every refusal explained
    "r599_daniil_pptp": (sc_r599_daniil_pptp, OK5, set(),
                         all_of(refusals_are(IDENT3), omci_facts(identity_refused=[256], harmless_refused=[256]))),
    "r599_daniil_veip": (sc_r599_daniil_veip, OK5, set(),
                         all_of(refusals_are([(84, 257, 4, 3, "no_port")] + IDENT3),
                                omci_facts(identity_refused=[256], harmless_refused=[84, 256], write_errors=2))),
    "r599_wacke_veip": (sc_r599_wacke_veip, OK5, set(),
                        all_of(refusals_are(WACKE), omci_facts(identity_refused=[], harmless_refused=[11]))),
    "r599_filter_on_service_port": (sc_r599_filter_on_service_port, dict(OK5, omci=("warn", "omci.errors")), {"omci.other_refused"},
                                    all_of(refusals_are([(84, 22785, 4, 3, "other")] + IDENT3), omci_facts(harmless_refused=[]))),
    "r599_filter_on_recorded_port": (sc_r599_filter_on_recorded_port, dict(OK5, omci=("warn", "omci.errors")), {"omci.other_refused"},
                                     refusals_are([(84, 6145, 4, 3, "other")] + IDENT3)),
    # TASKS #672: the Service Map says the one service does not reach the router (delivered no) — the stage names it, its finding
    # says why; the vendor / port probes are then not explained away (nothing proves they did not matter), reads stay reads
    "r599_probe_no_service": (sc_r599_probe_no_service, dict(OK5, omci=("warn", "omci.errors"), service=("err", "svc.not_delivered"),
                                                             traffic=("wait", "traffic.wait_service")),
                              {"svc.not_delivered_bp:0x0002", "omci.other_refused"},
                              refusals_are([w[:4] + ("other",) for w in WACKE])),
    "omci_nothing_made": (sc_omci_nothing_made, st(("ok", "light.ok"), ("ok", "reg.ok"), ("wait", "omci.in_progress"),
                                                   ("wait", "svc.wait_omci"), ("wait", "traffic.wait_service")), set(), None),
    # TASKS #503: the live counters
    "live_port_ok": (sc_live_port_ok, dict(OK5, traffic=("ok", "traffic.ok")), set(),
                     lambda d: tr_facts({"source": "port", "down_kbps": 15, "up_kbps": 12, "down_pps": 7, "up_pps": 7,
                                         "includes_page": True, "samples": 16, "window_s": 15})(d) or
                     (None if "own traffic" in d["stages"][4]["text"] else "a port ok must say it counts the page's own traffic")),
    "live_port_none": (sc_live_port_none, dict(OK5, traffic=("err", "traffic.none")), set(),
                       tr_facts({"source": "port", "down_kbps": 0, "up_kbps": 0, "samples": 16})),
    "live_stale": (sc_live_stale, OK5, set(), tr_facts({"reason": "not-watched", "age_s": 30})),
    "live_dead": (sc_live_dead, OK5, set(), tr_facts({"reason": "no-sampler", "programs": ["omci_ngd"]})),
    "live_few": (sc_live_few, OK5, set(), tr_facts({"reason": "few-samples", "samples": 2, "window_s": 1})),
    "live_no_counters": (sc_live_no_counters, OK5, set(), tr_facts({"reason": "no-counters", "samples": 0})),
    "refusal_own_uni": (sc_refusal_own_uni, OK5, set(),
                        refusals_are([(11, 2, 9, 5, "other"), (11, 3, 9, 5, "uni_probe")])),
    "observed_outranks": (sc_observed_outranks, dict(OK5, omci=("warn", "omci.errors"), traffic=("ok", "traffic.ok")),
                          {"me.uni_type_veip", "omci.other_refused"}, observed_ok),
    "live_service_ok": (sc_live_service_ok, dict(OK5, traffic=("ok", "traffic.ok")), set(),
                        tr_facts({"source": "service", "down_kbps": 800, "up_kbps": 120, "services": [
                            {"id": "bp:0x0002", "gem_ports": [1101], "gem_indices": [1], "unfollowed": [], "idle": False,
                             "down_kbps": 800, "up_kbps": 120}]})),
    "live_service_idle": (sc_live_service_idle, dict(OK5, traffic=("err", "traffic.none")), set(),
                          tr_facts({"source": "service", "down_kbps": 0, "up_kbps": 0, "services": [
                              {"id": "bp:0x0002", "gem_ports": [1101], "gem_indices": [1], "unfollowed": [], "idle": True,
                               "down_kbps": 0, "up_kbps": 0}]})),
    "live_service_up_only": (sc_live_service_up_only, dict(OK5, traffic=("warn", "traffic.up_only")), set(),
                             tr_facts({"source": "service", "down_kbps": 0, "up_kbps": 50})),
    "live_service_down_only": (sc_live_service_down_only, dict(OK5, traffic=("warn", "traffic.down_only")), set(),
                               tr_facts({"source": "service", "down_kbps": 400, "up_kbps": 0})),
    "live_unmapped": (sc_live_unmapped, dict(OK5, traffic=("ok", "traffic.ok")), set(), tr_facts({"source": "port"})),
    "live_high_index": (sc_live_high_index, dict(OK5, traffic=("ok", "traffic.ok")), set(), tr_facts({"source": "port"})),
    "live_window": (sc_live_window, dict(OK5, traffic=("err", "traffic.none")), set(), tr_facts({"samples": 12, "window_s": 11})),
    "live_idle_no_port": (sc_live_idle_no_port, OK5, set(), tr_facts({"reason": "no-counters", "source": "port"})),
    "live_port_trickle": (sc_live_port_trickle, dict(OK5, traffic=("ok", "traffic.ok")), set(), tr_facts({"down_pps": 0, "down_kbps": 1})),
    "live_ambiguous": (sc_live_ambiguous, dict(OK5, traffic=("ok", "traffic.ok")), set(), tr_facts({"source": "port"})),
    "unknown_me_351": (sc_unknown_me_351, OK5, {"me.unknown_class_351"}, layout_ok),
    # W695: G.988 ME 292 (r605's household Huawei OLT) -> the class's G.988 name
    # #592 (W768): ME 292 is a performance-monitoring item and the service is set up on this port: harmless -> green, info
    "unknown_me_292": (sc_unknown_me_292, OK5, {"me.unknown_class_292"}, me292_ok),
    # #599 (W774 VM-340): G.988 ME 340 (BBF TR-069 management server) refused -> named; outside the services: information
    "unknown_me_340": (sc_unknown_me_340, OK5, {"me.unknown_class_340"}, me340_ok),
    # TASKS #592 (W768): the MEO line at the end of its set-up and an hour of PM polls later — the SAME verdict (the pairs are
    # also compared as wholes after the loop: MEO_SAME)
    "meo_440": (sc_meo_440, OK5, {"me.unknown_class_292", "me.unknown_class_350", "omci.other_refused"}, meo_ok(False)),
    "meo_rolled": (sc_meo_rolled, OK5, {"me.unknown_class_292", "me.unknown_class_350", "omci.other_refused"}, meo_ok(True)),
    "meo_r639": (sc_meo_r639, OK5, {"me.unknown_class_292", "me.unknown_class_350", "omci.other_refused"}, None),
    "meo_svc_440": (sc_meo_svc_440, dict(OK5, omci=("warn", "omci.errors")),
                    {"me.unknown_class_292", "me.unknown_class_350", "omci.other_refused"}, meo_ok(False, svc=True)),
    "meo_svc_rolled": (sc_meo_svc_rolled, dict(OK5, omci=("warn", "omci.errors")),
                       {"me.unknown_class_292", "me.unknown_class_350", "omci.other_refused"}, meo_ok(True, svc=True)),
    "meo_partial": (sc_meo_partial, dict(OK5, omci=("warn", "omci.errors")),
                    {"me.unknown_class_292", "me.unknown_class_350", "omci.other_refused"}, meo_partial_ok),
    "meo_partial_old": (sc_meo_partial_old, OK5, {"me.unknown_class_292", "me.unknown_class_350", "omci.other_refused"},
                        meo_partial_old_ok),
    # E5 (W685) FD13: the identity the provider read vs the settings
    "fd13": (sc_fd13, dict(OK5, omci=("ok", "omci.ok")), {"id.not_applied"},
             fd13_ok([("ont_version", "CC4.B", "CC4.A"), ("sw_version_0", "V0", "V1"), ("sw_version_1", "V3", "V2")],
                     ["unit", "unit", "unit"])),
    "fd13_match": (sc_fd13_match, OK5, set(), fd13_ok([])),
    "fd13_newer_read": (sc_fd13_newer_read, OK5, set(), fd13_ok([])),
    "fd13_changed_since": (sc_fd13_changed_since, OK5, set(), fd13_ok([])),
    "fd13_no_custom": (sc_fd13_no_custom, OK5, set(), fd13_ok([])),
    "fd13_device": (sc_fd13_device, dict(OK5, omci=("ok", "omci.ok")), {"id.not_applied"},
                    fd13_ok([("ont_version", "CC4.B", "CC4.A"), ("sw_version_0", "V0", "V1"), ("sw_version_1", "V3", "V2")],
                            ["model", "unit", "unit"])),
    "fd13_no_omcid": (sc_fd13_no_omcid, OK5, set(), fd13_ok([])),
}




SCENARIOS.update({
})




SERIAL_A, SERIAL_B, SERIAL_C = "SPGA00000001", "HWTC1234567Z", "ALCL0000ABCD"     # synthetic, no unit's
SERIAL_OK = "HWTC12345678"         # W922: a serial the module can register (it becomes the setting: config_onu host_identity)


def sc_host_serial(b):
    """FD3: the router wrote SERIAL_B — not 4 characters + 8 hex digits, so config_onu refused it (W922) — into the EEPROM
    (sfp_i2c.json identity.gpon_sn); the settings and the PLOAM serial the stick sent are SERIAL_A"""
    S(b, "sfp")["identity"] = {"vendor": "HUAWEI", "part_number": "MA5671A", "gpon_sn": SERIAL_B, "auth_mode": 2}
    b["gpon"]["nSerial"] = "53504741" + SERIAL_A[4:]          # the 16-hex form config_onu also accepts
    for e in S(b, "events")["ploam"]:
        if e["name"] == "Serial_Number_ONU":
            e["ident"] = SERIAL_A


def sc_host_serial_luci(b):
    """the settings were changed to SERIAL_B in LuCI (the EEPROM holds it) and the stick has not restarted: the settings' own"""
    sc_host_serial(b)
    b["gpon"]["nSerial"] = SERIAL_B


def sc_host_serial_used(b):
    """the EEPROM holds the serial the stick sent: nothing to say"""
    sc_host_serial(b)
    S(b, "sfp")["identity"]["gpon_sn"] = SERIAL_A


def sc_host_serial_usable(b):
    """W922: the router wrote a serial the module CAN register: config_onu takes it into the settings — nothing to say"""
    sc_host_serial(b)
    S(b, "sfp")["identity"]["gpon_sn"] = SERIAL_OK


def sc_host_serial_no_sent(b):
    """the PLOAM ring no longer holds the stick's Serial_Number_ONU (a long session): not decided"""
    sc_host_serial(b)
    S(b, "events")["ploam"] = [e for e in S(b, "events")["ploam"] if e["name"] != "Serial_Number_ONU"]


def sc_host_serial_sent(b):
    """the stick SENT the router's serial (the EEPROM's), the settings hold another: the router's is in use — nothing to say"""
    sc_host_serial(b)
    for e in S(b, "events")["ploam"]:
        if e["name"] == "Serial_Number_ONU":
            e["ident"] = SERIAL_B


def host_serial_ok(d):
    f = fid(d, "id.host_serial")
    if not f or f["severity"] != "info" or f["stage"] != "registered" or f["fix"]["kind"] != "none":
        return "finding %r" % f
    blob = json.dumps(d)
    for sn in (SERIAL_A, SERIAL_B, "53504741"):
        if sn in blob:
            return "a serial in the document (D12): %s" % sn
    return None if f["facts"] == {"setting_used": True} else "facts %r" % f["facts"]





def oem_persona(b, name, known=None, refusals=(), stack=None, facts=()):
    """W1101: persona.json persona of a DEVICE with no rule of its own (accept default, its own MIB) and its answer facts in force
    — W1189: version 2's facts[] (STATUS_SCHEMA §24.1): a `known_classes` fact (n = the class set's size; its items are not
    listed), a `refusals` fact whose items are the stock ONT's rows; `stack` = the stack's facts in force (scope stack). The
    label is the library's (W1135: the texts name the device)"""
    fx = list(facts)
    if known is not None:
        fx.append(fact("known_classes", n=known))
    if refusals:
        fx.append(fact("refusals", items=list(refusals)))
    st = {"name": None, "maker": None}
    if stack:
        st = {"name": stack["name"], "maker": stack["maker"]}
        if stack.get("known_classes") is not None:
            fx.append(fact("known_classes", n=stack["known_classes"], scope="stack"))
    b["persona"]["persona"] = pv2(name, stack=st, facts=fx)


# the F601's documented refusal (the library's zte_f601: ISPC12 Z12-05 — its result code not decoded, so omcid's own answer)
F601_ROWS = [{"class": 247, "actions": ["test"], "result": None}]


def sc_zte_247_test(b):
    """Z12-05: a ZTE OLT tests ME 247 instance 1 (action 18, result 5) every 5 minutes; the service is set up. W1101: the identity
    selects the ZTE F601 device, whose refusal row names that Test — the stock ONT refuses it too (maker_too)"""
    S(b, "ngd")["olt"].update({"hex": "5a544547", "ascii": "ZTEG", "vendor_id": "ZTEG", "equipment_id": "C320"})
    S(b, "omci_stats")["last_errors"] = [
        {"direction": "up", "class": 247, "instance": 1, "action": 18, "result": 5, "clock_s": NOW - 20},
        {"direction": "up", "class": 247, "instance": 1, "action": 9, "result": 5, "clock_s": NOW - 22}]
    oem_persona(b, "zte_f601", refusals=F601_ROWS)


def zte_247_ok(d):
    rf = [(e["class"], e["action"], e["meaning"], e.get("maker_too")) for e in d["refusals"]]
    if rf != [(247, 18, "vendor_probe", True), (247, 9, "vendor_probe", None)]:
        return "refusals %r" % rf
    t = d["refusals"][0]["text"]
    return None if t.endswith(" ZTE's own devices do not run this test either.") else "text %r" % t


def sc_zte_247_other_olt(b):
    """W1101: the same Test and the F601's row from a Huawei OLT: the maker sentence stays — the stock ONT in force decides, never
    the OLT's maker (W1079 had keyed it on the OLT-G vendor)"""
    sc_zte_247_test(b)
    S(b, "ngd")["olt"].update({"hex": "48575443", "ascii": "HWTC", "vendor_id": "HWTC"})


def sc_zte_247_no_row(b):
    """negative control: the ZTE OLT's Test with no stock-ONT row in force (no device persona) -> no maker sentence"""
    sc_zte_247_test(b)
    b["persona"]["persona"] = None                # (no persona.json: omcid wrote no persona)


# the G-010G-R's class set (the library's g010g_r known_classes, 169 classes; ME 441 not among them)
G010GR_CLASSES = 169


def sc_onu3g_alcl(b):
    """TASKS #664 (W936): a Nokia (ALCL) OLT reads ONU3-G (ME 441) attribute 2 after every software-image audit; we answer
    "unknown ME" exactly as the operator's own ONT does (CIG MecMgr) — harmless, information only, nothing offered. W1101: keyed
    on the stock ONT in force — the identity selects the Nokia G-010G-R, whose class set has no 441 (a probe answered 4 under the
    default policy is then the class set's: omcid_accept.c fake_probe)"""
    S(b, "ngd")["olt"].update({"hex": "414c434c", "ascii": "ALCL", "vendor_id": "ALCL", "equipment_id": "", "olt_version": ""})
    S(b, "omci_stats")["last_errors"] = [
        {"direction": "up", "class": 441, "instance": 0, "action": 9, "result": 4, "clock_s": NOW - 20},
        {"direction": "up", "class": 441, "instance": 0, "action": 9, "result": 4, "clock_s": NOW - 231}]
    oem_persona(b, "g010g_r", known=G010GR_CLASSES)


def sc_onu3g_no_classes(b):
    """negative control: the same answers with no class set in force (no device, no stack: the default policy alone, which would
    answer the probe as present — so a 4 is not the stock ONT's) -> not maker_refuses, me.unknown_class_441 by its meaning"""
    sc_onu3g_alcl(b)
    oem_persona(b, None)


def sc_onu3g_strict(b):
    """negative control: the strict persona chosen by name (ma5671a_own, a class set stated): its own firmware's answer, never
    the OEM's -> not maker_refuses; me.unknown_class_441 says `why` own"""
    sc_onu3g_alcl(b)
    oem_persona(b, "ma5671a_own", known=G010GR_CLASSES)
    set_cell(b["persona"]["persona"], "unsupported", value="refuse", frm="model")


def onu3g_not_oem_ok(why):
    def ok(d):
        rf = [(e["meaning"], e.get("maker_too")) for e in d["refusals"]]
        f = fid(d, "me.unknown_class_441")
        if any(m == "maker_refuses" or t for m, t in rf) or not f or f["facts"].get("maker_refuses") or f["facts"].get("why") != why:
            return "refusals %r finding %r" % (rf, f and f["facts"])
        return None
    return ok


def onu3g_ok_who(who):
    """W1135 (TASKS #726 A2): the texts name the device the module answers as — never "the operator's own device" (that assumed
    the typed identity is the operator's box)"""
    def ok(d):
        rf = [(e["class"], e["meaning"], e.get("harmless"), e.get("maker_too")) for e in d["refusals"]]
        if rf != [(441, "maker_refuses", True, True)] * 2:
            return "refusals %r" % rf
        f = fid(d, "me.unknown_class_441")
        if not f or f["severity"] != "info" or f["fix"]["kind"] != "none" or not f["facts"].get("maker_refuses") or \
                f["facts"].get("why") != "oem":
            return "finding %r" % (f and (f["severity"], f["fix"]["kind"], f["facts"].get("maker_refuses"), f["facts"].get("why")))
        said = "The device this module answers as does not have it either, so this has no effect. That device is %s." % who
        if f["text"] != "The OLT requests an item that %s does not have either." % who or said not in f["detail"] or \
                any(said not in e["text"] for e in d["refusals"]) or "operator's own device" in json.dumps(d):
            return "texts %r / %r / %r" % (f["text"], f["detail"], [e["text"] for e in d["refusals"]])
        return None
    return ok


onu3g_ok = onu3g_ok_who("a Nokia G-010G-R (CIG G-97C)")


def sc_onu3g_not_applied(b):
    """negative control (W1189 R6): the G-010G-R's class set held but NOT in force (facts[] applied false: provisional) -> not
    the stock ONT's answer"""
    sc_onu3g_alcl(b)
    oem_persona(b, "g010g_r", facts=[fact("known_classes", n=G010GR_CLASSES, applied=False, why="provisional",
                                         evidence="provisional")])


def sc_zte_247_fixed(b):
    """W1189: the same Test answered by a FIXED ANSWER fact of the stock ONT in force (ME 247 Test, instance 1, result 5 — a
    `fixed_answers` row): the stock ONT refuses it too (maker_too), as with a refusal row"""
    sc_zte_247_test(b)
    oem_persona(b, "zte_f601", facts=[fact("fixed_answers", items=[{"class": 247, "action": "test", "instance": 1, "result": 5}])])


def sc_zte_247_fixed_other_inst(b):
    """negative control: the fixed answer names instance 2 -> not the stock ONT's answer to instance 1"""
    sc_zte_247_test(b)
    oem_persona(b, "zte_f601", facts=[fact("fixed_answers", items=[{"class": 247, "action": "test", "instance": 2, "result": 5}])])


def sc_onu3g_stack(b):
    """W1135: no device persona, the serial's maker's STACK in force with its class set (W1091) — the texts name that maker's ONT"""
    sc_onu3g_alcl(b)
    oem_persona(b, None, stack={"name": "cig", "maker": "Nokia / Alcatel-Lucent", "known_classes": G010GR_CLASSES})


SCENARIOS.update({
    "onu3g_alcl": (sc_onu3g_alcl, OK5, {"me.unknown_class_441"}, onu3g_ok),
    "onu3g_stack": (sc_onu3g_stack, OK5, {"me.unknown_class_441"}, onu3g_ok_who("a Nokia / Alcatel-Lucent device")),
    "onu3g_no_classes": (sc_onu3g_no_classes, OK5, {"me.unknown_class_441"}, onu3g_not_oem_ok("other")),
    "onu3g_strict": (sc_onu3g_strict, OK5, {"me.unknown_class_441"}, onu3g_not_oem_ok("own")),
    "onu3g_not_applied": (sc_onu3g_not_applied, OK5, {"me.unknown_class_441"}, onu3g_not_oem_ok("other")),
    "zte_247_fixed": (sc_zte_247_fixed, OK5, set(), zte_247_ok),
    "zte_247_fixed_other_inst": (sc_zte_247_fixed_other_inst, OK5, set(),
                                 lambda d: None if [e.get("maker_too") for e in d["refusals"]] == [None, None] else "maker_too"),
    "host_serial": (sc_host_serial, OK5, {"id.host_serial"}, host_serial_ok),
    "host_serial_luci": (sc_host_serial_luci, OK5, set(), None),
    "host_serial_used": (sc_host_serial_used, OK5, set(), None),
    "host_serial_usable": (sc_host_serial_usable, OK5, set(), None),
    "host_serial_no_sent": (sc_host_serial_no_sent, OK5, set(), None),
    "host_serial_sent": (sc_host_serial_sent, OK5, set(), None),
    "zte_247_test": (sc_zte_247_test, OK5, set(), zte_247_ok),
    "zte_247_other_olt": (sc_zte_247_other_olt, OK5, set(), zte_247_ok),
    "zte_247_no_row": (sc_zte_247_no_row, OK5, set(),
                       lambda d: None if [e.get("maker_too") for e in d["refusals"]] == [None, None] else "maker_too"),
})


SUDO_GEM_MAP = [{"id": 64, "idx": 255, "is_omci": 1, "is_mc": 0}, {"id": 268, "idx": 1, "is_omci": 0, "is_mc": 0},
                {"id": 269, "idx": 2, "is_omci": 0, "is_mc": 0}, {"id": 270, "idx": 3, "is_omci": 0, "is_mc": 0},
                {"id": 271, "idx": 4, "is_omci": 0, "is_mc": 0}, {"id": 2046, "idx": 5, "is_omci": 0, "is_mc": 0},
                {"id": 2047, "idx": 0, "is_omci": 0, "is_mc": 1}]


def sc_r660_sudo(b, down, up):
    """sudo's line (CIG / Nokia-family OLT, r660): the Service Map his provisioning compiles to — one internet service behind
    the 802.1p mapper 0x1102 (GEMs 268-271 + the broadcast GEM 2046) and the multicast GEM 2047 (TASKS #672: omcid's decode;
    the deleted model's service_groups until then) — with his GEM map and the rates his counters / screenshot give"""
    S(b, "ngd")["olt"] = {"known": True, "hex": "414c434c", "ascii": "ALCL", "vendor_id": "ALCL", "equipment_id": None,
                          "olt_version": None}
    S(b, "monitor")["olt_vendor"] = "414c434c"
    m = b["service_map"]
    m["services"] = [
        {"id": "bp:0x1102", "bridge": 1, "ani": {"me47": 4354, "port_num": 2, "class": 130, "inst": 4354},
         "gems": [268, 269, 270, 271, 2046],
         "gem_ports": [gem_port(g, g, (32768 + k, 1024 + k), (2 * (3 - k), 2 * (3 - k) + 1)) for k, g in enumerate((268, 269, 270, 271))]
                      + [gem_port(2046, 2046, direction="down")],
         "mc": False, "us": [{"router_vid": "untagged", "olt_vid": 100, "pcp": None}],
         "ds": [{"olt_vid": 100, "router_vid": "untagged"}], "role": "unicast", "delivered": "yes", "why": "", "rules": [],
         "absent_uni": False, "igmp": None},
        {"id": "bp:0x1103", "bridge": 1, "ani": {"me47": 4355, "port_num": 3, "class": 281, "inst": 1}, "gems": [2047],
         "gem_ports": [gem_port(2047, 2047, direction="down")],
         "mc": True, "us": [], "ds": [], "role": "multicast", "delivered": "unknown", "why": "", "rules": [],
         "absent_uni": False, "igmp": mc_igmp(0x1101, (309, 1), 3, 0, 1, 446)}]
    producer_shaped(m)
    b["gem_map"] = SUDO_GEM_MAP
    b["live"] = live_doc({"gem.1.rx_kbps": down, "gem.1.tx_kbps": up, "gem.2.rx_kbps": 0, "gem.2.tx_kbps": 0,
                          "gem.0.rx_kbps": 0, "gem.0.tx_kbps": 0, "gem.5.rx_kbps": 0, "gem.5.tx_kbps": 0})
    b["live_inv"] = live_inv([0, 1, 2, 5])


def sc_r660_sudo_a(b):
    """collection 1 (tick 24) at the rates his own counters give for it: run-change tick 24 (uptime 173.77 s) gpe_gem_port_cnt,
    GEM port 268 TX 917819 B / RX 2520645 B since the provisioning at 38 s (run-omci_trace #459) = 54 kbit/s up, 149 down"""
    sc_r660_sudo(b, 149, 54)


def sc_r660_sudo_b(b):
    """collection 2 (tick 12036) at the rates of his screenshot (TASKS #660: 728 kbit/s down, 24 up through his router)"""
    sc_r660_sudo(b, 728, 24)


def sudo_ok(d):
    """the one internet service of the Service Map (its five GEM ports) in service; the multicast one does not count"""
    f = d["stages"][3]["facts"]
    sv = [(x["id"], x["gems"], x["delivered"]) for x in f.get("services", [])]
    if sv != [("bp:0x1102", [268, 269, 270, 271, 2046], "yes")] or f.get("multicast") != 1:
        return "services %r multicast %r" % (sv, f.get("multicast"))
    return None




SCENARIOS.update({
    "r660_sudo_a": (sc_r660_sudo_a, dict(OK5, traffic=("ok", "traffic.ok")), set(),
                    lambda d: sudo_ok(d) or tr_facts({"source": "service", "down_kbps": 149, "up_kbps": 54})(d)),
    "r660_sudo_b": (sc_r660_sudo_b, dict(OK5, traffic=("ok", "traffic.ok")), set(),
                    lambda d: sudo_ok(d) or tr_facts({"source": "service", "down_kbps": 728, "up_kbps": 24})(d)),
})


SCENARIOS.update({
})


# ---- W943 (user, 2026-10-27, after Micallan's Huawei OLT): omci.reset_loop — the OLT restarts the set-up (MIB reset) again and
# again, the PLOAM state returning to O5 each time, and before every restart it sent one request whose answer it rejected. The
# REAL recordings (fixtures/w943_loops.json, written by fixtures/w943_extract.py from scrubbed sources: structure only, no value):
# Micallan's line (Get ME 350 attribute 7 answered "unknown ME", or with 350 in "Mock ME classes" answered 0 with no value and
# the SAME TCI re-sent 3x) and fs_r647's (the same OLT model, resets in bursts), and the counters of Micallan's report at a tick
# outside O5. The PLOAM timeline of the recording cases is SYNTHETIC (a recording holds no PLOAM): a session starting at each
# recorded reset and every 12 s before them for two minutes (Micallan's line: 177 restarts in 37 min, O5 -> O2 every ~6 s).
W943_FX = None


def w943_fx():
    global W943_FX
    if W943_FX is None:
        W943_FX = json.load(open(os.path.join(HERE, "fixtures", "w943_loops.json")))
    return W943_FX


def w943_trace(case, keep_from=None):
    """the case's records as omci_trace --json prints them, the newest one second before NOW; keep_from: only the records
    from that index on -> (records, the clock shift)"""
    recs = w943_fx()[case]["records"][keep_from or 0:]
    shift = NOW - 1 - recs[-1][1]
    out = []
    for seq, t, d, tci, ty, cls, inst, res, mask in recs:
        r = {"seq": seq, "clock_s": t + shift, "dir": "up" if d else "down", "tci": tci, "type": ty, "class": cls, "inst": inst}
        if res is not None:
            r["result"] = res
        if mask is not None:
            r["mask"] = mask
        out.append(r)
    return out, shift


def w943_sessions(b, resets_s, back_s=120):
    """the synthetic PLOAM timeline: an O5 session starting at each reset (s), and every 12 s before the first for back_s;
    each session left for O2 5 s after it began, except the newest (O5 now)"""
    starts = sorted(set(resets_s) | set(range(min(resets_s) - back_s, min(resets_s), 12)))
    tl = []
    for i, s in enumerate(starts):
        tl.append({"mono_ms": s * 1000 - 500, "state": 5, "previous": 4, "elapsed_ms": 1, "source": "event"})
        if i < len(starts) - 1:
            tl.append({"mono_ms": s * 1000 + 5000, "state": 2, "previous": 5, "elapsed_ms": 1, "source": "event"})
    ev = S(b, "events")
    ev["timeline"] = sorted(tl, key=lambda x: -x["mono_ms"])
    ev["ploam_state"] = {"current": 5, "previous": 4, "since_ms": starts[-1] * 1000 - 500}
    S(b, "monitor")["ploam"] = {"state": 5, "previous": 4}
    return len(starts)


def w943_counters(b, recs, sessions, trigger_errors=True):
    """omcid's counters (omci_stats.json, N2.7) as the recording implies them: one reset per session, the newest at the newest
    recorded reset, last_errors = the recording's refused answers newest first (at most 16)"""
    resets = [r["clock_s"] for r in recs if r["dir"] == "down" and r["type"] == 15]
    om = S(b, "omci_stats")
    om["mib"] = {"resets": sessions, "last_reset_s": resets[-1], "uploads": sessions, "last_upload_s": resets[-1]}
    errs = [{"direction": "up", "class": r["class"], "instance": r["inst"], "action": r["type"], "result": r["result"],
             "clock_s": r["clock_s"]} for r in recs if r["dir"] == "up" and r.get("result") not in (None, 0, 6)]
    om["last_errors"] = list(reversed(errs))[:16] if trigger_errors else []


def sc_loop_micallan(b):
    """Micallan's line (W942 rec0): before each of 3 recorded restarts the OLT read ME 350 attribute 7 twice and got "unknown
    ME"; the counters agree -> omci.reset_loop names Get 350 (attribute 7) and offers nothing (TASKS #672: the layouts are
    deleted); me.unknown_class_350 is not raised beside it"""
    recs, _ = w943_trace("micallan_r4")
    b["trace"]["records"] = recs
    n = w943_sessions(b, [r["clock_s"] for r in recs if r["dir"] == "down" and r["type"] == 15])
    w943_counters(b, recs, n)


def sc_loop_fs_rec_only(b):
    """fs_r647's recording, omcid's counters naming no loop (one reset, no refusal): the recording alone carries it — 3
    restarts in its newest 1500 records, Get 350 refused before two of them (the third: the OLT re-sending "get all alarms" and
    the resets with nothing answered — the MIB machinery, never a trigger)"""
    sc_loop_fs(b)
    om = b["omci_stats"]["omci_stats"]
    om["mib"] = {"resets": 1, "last_reset_s": NOW - 900, "uploads": 1, "last_upload_s": NOW - 899}
    om["last_errors"] = []


def sc_loop_repeated(b):
    """W943's `repeated` answer (the shape of W942 rec2: Micallan's OLT re-sent the SAME TCI 3x, then restarted, when its read
    was answered with success and no attribute): before each of 3 restarts the OLT reads ME 350 attribute 7 three times with
    one TCI, our answers succeed (result 0), then it resets the MIB -> the trigger is the REPEATED read, named from the TCI.
    Synthetic: that recording repeats it before only one restart (mock-era behaviour; the mock setting is deleted, TASKS #672)"""
    recs, seq, t = [], 1, NOW - 200
    for k in range(3):
        tci = 0x200 + k
        for _ in range(3):
            recs.append({"seq": seq, "clock_s": t, "dir": "down", "tci": tci, "type": 9, "class": 350, "inst": 0, "mask": 0x0200})
            recs.append({"seq": seq + 1, "clock_s": t, "dir": "up", "tci": tci, "type": 9, "class": 350, "inst": 0, "result": 0})
            seq += 2
            t += 2
        recs.append({"seq": seq, "clock_s": t + 1, "dir": "down", "tci": 0x300 + k, "type": 15, "class": 2, "inst": 0})
        seq += 1
        t += 40
    b["trace"]["records"] = recs
    n = w943_sessions(b, [r["clock_s"] for r in recs if r["dir"] == "down" and r["type"] == 15])
    w943_counters(b, recs, n)


def sc_loop_fs(b):
    """fs_r647 (2026-10-12): the same OLT model, its restarts in bursts of 3-6 back-to-back resets -> one restart each"""
    recs, _ = w943_trace("fs_r647")
    b["trace"]["records"] = recs
    resets = [r["clock_s"] for r in recs if r["dir"] == "down" and r["type"] == 15]
    n = w943_sessions(b, resets)
    w943_counters(b, recs, n)


def sc_loop_counters(b):
    """Micallan's report (2026-10-27) at a tick in O3: the recording is not read outside O5 — omcid's counters (177 resets, the
    refused tally: 350 Get "unknown ME" x342) and the O5 timeline carry the loop and its trigger"""
    c = w943_fx()["micallan_counters"]
    shift = NOW - c["uptime_s"]
    ev = S(b, "events")
    ev["timeline"] = sorted([dict(t, mono_ms=t["mono_ms"] + shift * 1000, elapsed_ms=1) for t in c["events"]["timeline"]],
                            key=lambda x: -x["mono_ms"])
    ps = c["events"]["ploam_state"]
    ev["ploam_state"] = dict(ps, since_ms=ps["since_ms"] + shift * 1000)
    S(b, "monitor")["ploam"] = {"state": ps["current"], "previous": ps["previous"]}
    om = S(b, "omci_stats")
    k = c["counters"]
    om["mib"] = dict(k["mib"], last_reset_s=k["mib"]["last_reset_s"] + shift, last_upload_s=k["mib"]["last_upload_s"] + shift)
    om["last_errors"] = [dict(e, clock_s=e["clock_s"] + shift) for e in k["last_errors"]]
    om["refused"] = dict(k["refused"], cycle_s=k["refused"]["cycle_s"] + shift,
                         items=[dict(x, first_s=x["first_s"] + shift, last_s=x["last_s"] + shift) for x in k["refused"]["items"]])
    b["service_map"] = None              # outside O5 (the previous map, or none)


def sc_loop_single(b):
    """control: one restart only (the recording from Micallan's newest reset on, the base timeline and counters): no loop ->
    no omci.reset_loop; the refused 350 reads are the ordinary me.unknown_class card"""
    recs, _ = w943_trace("micallan_r4")
    last = max(i for i, r in enumerate(recs) if r["dir"] == "down" and r["type"] == 15)
    b["trace"]["records"] = recs[last - 12:]


def sc_loop_no_trigger(b):
    """control: the O5 returns and resets of a loop with no refused or repeated request before the restarts (a fibre that drops):
    reg.flap, no omci.reset_loop"""
    sc_loop_counters(b)
    om = b["omci_stats"]["omci_stats"]
    om["last_errors"] = []
    om["refused"]["items"] = []


def sc_loop_one_refusal(b):
    """control: the loop's restarts with the counters naming ONE refusal of 350 before the newest reset (no recording outside
    O5, no tally): a single refusal names nothing — reg.flap, no omci.reset_loop"""
    sc_loop_counters(b)
    om = b["omci_stats"]["omci_stats"]
    om["last_errors"] = om["last_errors"][:1]
    om["refused"]["items"] = []



def sc_loop_corpus(case):
    """TASKS #697 (W1096): a corpus session's recording (fixtures w943_loops.json micallan_1026 / micallan_1027: from just after
    its first MIB reset to its last — 3 restarts each), the synthetic PLOAM timeline and the counters it implies. Before every
    restart the OLT read 373 attribute 14 and 350 attribute 7 (answered "unknown item") inside its ordinary identity reads, which
    END with the OMCC version — the read that opens every set-up: the card names 350 and 373, never ONU2-G"""
    def sc(b):
        recs, _ = w943_trace(case)
        b["trace"]["records"] = recs
        n = w943_sessions(b, [r["clock_s"] for r in recs if r["dir"] == "down" and r["type"] == 15])
        w943_counters(b, recs, n)
    return sc


# today's omcid answers the Huawei OLT's 373 / 350 reads (W1095: the persona library's huawei stack, the stock ONT's values; W1096
# re-rendered W1095's replay ring of Micallan 10-27's loop window: the reads answered 0, the cycle's only refusals Set 278
# attribute 3 -> 9 x8, provisioning that went on past them)
TODAY_ANSWERED = {(9, 350), (9, 373)}


def sc_loop_micallan_today(b):
    """TASKS #697 (W1096): Micallan's recording (W942 rec0) with the 373 / 350 reads answered as today's omcid answers them
    (result 0, TODAY_ANSWERED). The loop goes on (that is the fibre question); the cycle still holds Set 278 attribute 3 refused
    (9) 10 s before each restart, followed by more Sets — the newest-refusal rule named exactly that write. The re-aimed rule names
    the Huawei-specific read of the run-up (350, answered) with 373 in its check, and not 278"""
    recs, _ = w943_trace("micallan_r4")
    for r in recs:
        if r["dir"] == "up" and (r["type"], r["class"]) in TODAY_ANSWERED and r.get("result"):
            r["result"] = 0
    b["trace"]["records"] = recs
    n = w943_sessions(b, [r["clock_s"] for r in recs if r["dir"] == "down" and r["type"] == 15])
    w943_counters(b, recs, n)


def sc_loop_ordinary_start(b):
    """control (TASKS #697, W1096): the same restarts with only the OLT's ordinary set-up reads before them (the household's
    Huawei OLT and every ZTE / Chinese line read the identity and the OMCC version before the first reset — W1096 §1): the
    Huawei-specific reads removed, the 278 refusals kept. Nothing in the run-up was rejected or is maker-specific, and the OLT
    provisioned on past the refused write -> no trigger: reg.flap, no omci.reset_loop"""
    recs, _ = w943_trace("micallan_r4")
    b["trace"]["records"] = [r for r in recs if r["class"] not in (350, 373)]
    n = w943_sessions(b, [r["clock_s"] for r in recs if r["dir"] == "down" and r["type"] == 15])
    w943_counters(b, b["trace"]["records"], n)


def sc_loop_write(b):
    """TASKS #697 (W1096): the OLT stops provisioning at a write the module refuses and restarts — synthetic: in each of 3 cycles
    a Set answered, a Create of item 351 answered "unknown item" (the cycle's LAST write), the ordinary identity reads, the
    reset 2 s later -> the trigger is the refused write (basis `write`), named with nothing in the check"""
    recs, seq, t = [], 1, NOW - 200
    for k in range(3):
        for ty, cls, inst, res in ((8, 47, 1, 0), (4, 351, 0x0101, 4), (9, 256, 0, 0)):
            tci = 0x400 + seq
            recs.append({"seq": seq, "clock_s": t, "dir": "down", "tci": tci, "type": ty, "class": cls, "inst": inst})
            if ty == 9:
                recs[-1]["mask"] = 0x8000
            recs.append({"seq": seq + 1, "clock_s": t, "dir": "up", "tci": tci, "type": ty, "class": cls, "inst": inst, "result": res})
            seq += 2
            t += 1
        recs.append({"seq": seq, "clock_s": t + 1, "dir": "down", "tci": 0x300 + k, "type": 15, "class": 2, "inst": 0})
        seq += 1
        t += 40
    b["trace"]["records"] = recs
    n = w943_sessions(b, [r["clock_s"] for r in recs if r["dir"] == "down" and r["type"] == 15])
    w943_counters(b, recs, n)


def loop_write_ok(d):
    f = fid(d, "omci.reset_loop")
    if not f:
        return "no omci.reset_loop"
    x = f["facts"]
    want = {"class": 351, "action": "create", "answer": "unknown_me", "basis": "write", "check": []}
    bad = {k: (x.get(k), v) for k, v in want.items() if x.get(k) != v}
    return ("facts %r" % bad) if bad else None


def w1096_check(classes, answer):
    """TASKS #697: the card's check names these classes in the OLT's order, each with this answer, and no ONU2-G / ONU-G read"""
    def check(d):
        f = fid(d, "omci.reset_loop")
        if not f:
            return "no omci.reset_loop"
        got = [(c["class"], c["answer"]) for c in f["facts"].get("check", [])]
        want = [(c, answer) for c in classes]
        if got != want:
            return "check %r (want %r)" % (got, want)
        if f["facts"]["class"] in (256, 257, 278):
            return "the trigger is the ordinary start / a provisioning write: %r" % f["facts"]["class"]
        return None
    return check


def all_of(*checks):
    def check(d):
        for c in checks:
            e = c(d)
            if e:
                return e
        return None
    return check


def w943_ok(cls=350, answer="unknown_me", source=None, attrs=(7,), sends=None, **_ignored):
    """W943: omci.reset_loop names the trigger (class, action, answer, attributes) and its evidence; TASKS #672: no fix (the
    emulations are deleted — a proven need becomes an OMCID-FIX), and me.unknown_class of the class is not raised beside it"""
    def check(d):
        f = fid(d, "omci.reset_loop")
        if not f:
            return "no omci.reset_loop"
        x = f["facts"]
        want = {"class": cls, "action": "get", "answer": answer, "attributes": list(attrs)}
        if source:
            want["source"] = source
        if sends is not None:
            want["sends"] = sends
        bad = {k: (x.get(k), v) for k, v in want.items() if x.get(k) != v}
        if bad:
            return "facts %r" % bad
        if x["resets"] < 3 or f["severity"] != "warn" or f["stage"] != "omci":
            return "resets / severity %r %r %r" % (x["resets"], f["severity"], f["stage"])
        if f["fix"]["kind"] != "none" or "fixes" in f:
            return "a fix offered: %r" % f["fix"]
        if fid(d, "me.unknown_class_%d" % cls):
            return "me.unknown_class_%d raised beside the loop finding" % cls
        if ("item %d" % cls) not in f["detail"] or (attrs and ("attribute %d" % attrs[0]) not in f["detail"]):
            return "the detail does not name the item / attribute: %r" % f["detail"]
        return None
    return check

def loop_none(d):
    if fid(d, "omci.reset_loop"):
        return "omci.reset_loop on a line without a loop with a trigger: %r" % fid(d, "omci.reset_loop")["facts"]
    return None


def loop_single_ok(d):
    e = loop_none(d)
    if e:
        return e
    f = fid(d, "me.unknown_class_350")
    return None if f and f["fix"]["kind"] == "none" else "the single restart's me.unknown_class_350 %r" % ((f and f["fix"]),)



LOOP_REG5 = {"registered": ("warn", "reg.reset_loop")}
LOOP_REG3 = {"registered": ("err", "reg.reset_loop"), "omci": ("wait", "omci.wait_reg")}
SCENARIOS.update({
    # (the line's other refusals keep their own cards: 373 / 351 "unknown ME", 278 attribute 3 refused — W942 §1)
    # (TASKS #697: 373 is named by the loop card's check now — one card per class)
    "loop_micallan": (sc_loop_micallan, LOOP_REG5, {"omci.reset_loop", "me.unknown_class_351", "omci.other_refused"},
                      all_of(w943_ok(), w1096_check((373, 350), "unknown_me"))),
    "loop_micallan_1026": (sc_loop_corpus("micallan_1026"), LOOP_REG5, {"omci.reset_loop"},
                           all_of(w943_ok(), w1096_check((373, 350), "unknown_me"))),
    "loop_micallan_1027": (sc_loop_corpus("micallan_1027"), LOOP_REG5, {"omci.reset_loop"},
                           all_of(w943_ok(), w1096_check((373, 350), "unknown_me"))),
    "loop_micallan_today": (sc_loop_micallan_today, LOOP_REG5, {"omci.reset_loop", "me.unknown_class_351", "omci.other_refused"},
                            all_of(w943_ok(answer="answered"), w1096_check((373, 350), "answered"))),
    "loop_write": (sc_loop_write, LOOP_REG5, {"omci.reset_loop"}, loop_write_ok),
    "loop_ordinary_start": (sc_loop_ordinary_start, {"registered": ("warn", "reg.flap")}, {"me.unknown_class_351", "omci.other_refused"},
                            loop_none),
    "loop_fs_rec_only": (sc_loop_fs_rec_only, LOOP_REG5, {"omci.reset_loop"}, w943_ok(source="recording")),
    "loop_repeated": (sc_loop_repeated, LOOP_REG5, {"omci.reset_loop"}, w943_ok(answer="repeated", sends=3)),
    "loop_fs": (sc_loop_fs, LOOP_REG5, {"omci.reset_loop"}, w943_ok()),
    "loop_counters": (sc_loop_counters, LOOP_REG3, {"omci.reset_loop"}, w943_ok(source="counters", attrs=())),
    "loop_single": (sc_loop_single, {"registered": ("ok", "reg.ok")}, {"me.unknown_class_350", "me.unknown_class_351",
                                                                        "omci.other_refused"}, loop_single_ok),
    "loop_no_trigger": (sc_loop_no_trigger, {"registered": ("err", "reg.flap")}, set(), loop_none),
    "loop_one_refusal": (sc_loop_one_refusal, {"registered": ("err", "reg.flap")}, set(), loop_none),
})
# the scenarios whose counters show the loop at O5: the recording is read deeper (TRACE_LAST_LOOP)
W943_DEEP = {"loop_micallan", "loop_repeated", "loop_fs", "loop_micallan_1026", "loop_micallan_1027", "loop_micallan_today",
             "loop_ordinary_start", "loop_write"}

# ---- TASKS #697 (W1096): the deactivation loop (deact_loop; assist.json `loops`, beside the reset loop): the OLT's
# Deactivate_ONU-ID for us after O5 sessions of the last 10 minutes, the password verdict excluded, and the configuration
# requests the module refused in the window. Synthetic: three O5 sessions each ended by the OLT's Deactivate_ONU-ID (no Password
# before it), the module's refused configuration in omcid's counters — the shape HSGQ's OLTs make (W1087)
def sc_deact_loop(b):
    """the HSGQ shape: 3 O5 sessions in the last 10 minutes, each ended by the OLT's Deactivate_ONU-ID for us 20 s in, the
    module's Set of item 84 refused (attribute failed) and a Create of item 245 refused (unknown item) in omcid's counters"""
    ev = S(b, "events")
    tl, ring = [], []
    for k, t0 in enumerate((NOW - 400, NOW - 250, NOW - 100)):
        tl.append({"mono_ms": t0 * 1000, "state": 5, "previous": 4, "elapsed_ms": 1, "source": "event"})
        tl.append({"mono_ms": (t0 + 20) * 1000, "state": 2, "previous": 5, "elapsed_ms": 1, "source": "event"})
        ring.append({"dir": "ds", "name": "Deactivate_ONU-ID", "onu_id": 255, "mono_ms": (t0 + 20) * 1000 - 50, "info": ""})
    tl.append({"mono_ms": (NOW - 30) * 1000, "state": 5, "previous": 4, "elapsed_ms": 1, "source": "event"})
    ev["timeline"] = sorted(tl, key=lambda x: -x["mono_ms"])
    ev["ploam"] = sorted(ring, key=lambda x: -x["mono_ms"]) + ev.get("ploam", [])
    ev["ploam_state"] = {"current": 5, "previous": 4, "since_ms": (NOW - 30) * 1000}
    S(b, "monitor")["ploam"] = {"state": 5, "previous": 4}
    om = S(b, "omci_stats")
    om["last_errors"] = [{"direction": "up", "class": 84, "instance": 1, "action": 8, "result": 9, "clock_s": NOW - 40},
                         {"direction": "up", "class": 245, "instance": 0, "action": 4, "result": 4, "clock_s": NOW - 60}]


def sc_deact_password_verdict(b):
    """control: each Deactivate comes 2 s after the module's PLOAM Password — the OLT's verdict on the password (reg.password's
    signature), not a refused configuration: no deactivation loop"""
    sc_deact_loop(b)
    ev = S(b, "events")
    pw = [{"dir": "us", "name": "Password", "mono_ms": x["mono_ms"] - 2000, "count": 1} for x in ev["ploam"]
          if x.get("name") == "Deactivate_ONU-ID"]
    ev["ploam"] = sorted(ev["ploam"] + pw, key=lambda x: -x["mono_ms"])


def sc_deact_one(b):
    """one deactivation in the window: counted (1)"""
    sc_deact_loop(b)
    ev = S(b, "events")
    d = [x for x in ev["ploam"] if x.get("name") == "Deactivate_ONU-ID"]
    ev["ploam"] = [x for x in ev["ploam"] if x.get("name") != "Deactivate_ONU-ID"] + d[:1]


def sc_deact_no_refusal(b):
    """the deactivations with NO refused configuration request in the window: refused_writes 0"""
    sc_deact_loop(b)
    b["omci_stats"]["omci_stats"]["last_errors"] = []


# ---- W1461 LR1 (the design §4 a; DATA: the line filed as 2026-12-06_r696_sa_huawei_b — OMCC 160, every O5 session ended by the
# OLT's Deactivate_ONU-ID a few seconds in, the MIB uploaded in the first — and _c, the same line at OMCC 128 holding O5): the
# deactivation loop on a Huawei OLT with a module presenting itself as a Huawei ONT at another OMCC version than 0x80 ->
# reg.deact_omcc, whose fix is gpon.onu.omcc_version 128 on trial. Controls: the same loop at 128, and presented as another maker
def sc_deact_omcc(b):
    """deact_loop's three O5 sessions ended by Deactivate_ONU-ID; omcid runs OMCC 160 (the owner's), presents vendor id HWTC, the
    OLT (base: ngd.json olt) is HWTC, the MIB uploaded in the first session"""
    sc_deact_loop(b)
    om = b["omcid"]["omcid"]
    om["omcc_version"] = {"value": 160, "source": "uci", "rejected": None}
    om["identity"] = {"vendor_id": "HWTC", "ont_version": None, "equipment_id": None, "applied": True, "me6": "kept"}
    om["mib_state"] = {"gen": 1, "data_sync": 0, "me_count": 200, "resets": {"olt": 1, "cli": 0, "reregister": 0},
                       "last_reset": {"mono_ms": (NOW - 399) * 1000, "by": "olt"},
                       "upload": {"active": False, "last_mono_ms": (NOW - 399) * 1000 + 500}}


def sc_deact_omcc_128(b):
    """control: the same loop at OMCC 128 — the version the finding proposes: none"""
    sc_deact_omcc(b)
    b["omcid"]["omcid"]["omcc_version"] = {"value": 128, "source": "uci", "rejected": None}


def sc_deact_omcc_other_maker(b):
    """control: the same loop, the module presenting another maker's vendor id: none"""
    sc_deact_omcc(b)
    b["omcid"]["omcid"]["identity"]["vendor_id"] = "SPGA"


# W1462 AO4: the finding reads the version the module PRESENTS (omcid.json omcc_version.presented: ONU2-G attribute 2 now), not the
# option's value — two lines with the option unset (omcid runs 160 by default) and a Huawei model's cell in force:
def sc_deact_omcc_presented(present, frm):
    def sc(b):
        sc_deact_omcc(b)
        om = b["omcid"]["omcid"]
        om["omcc_version"] = {"value": 160, "source": "default", "rejected": None, "learned": None,
                              "presented": present, "presented_from": frm}
        b["persona"]["persona"] = {"name": "hwtc_eg8010hv6", "cells": [
            {"id": "omcc", "in_force": {"value": str(present), "from": frm}},
            {"id": "vendor_id", "in_force": {"value": "HWTC", "from": "model"}}]}
    return sc


def deact_omcc_presented_ok(d):
    """(a) the family's 133 in force, the option unset: the finding fires and says the module reports 133 (never 160)"""
    f = [x for x in d["findings"] if x["code"] == "reg.deact_omcc"]
    if len(f) != 1:
        return "reg.deact_omcc %d times" % len(f)
    if f[0]["facts"].get("omcc") != 133 or "reports 133" not in f[0]["detail"] or "160" in f[0]["detail"]:
        return "facts %r / detail %r" % (f[0]["facts"], f[0]["detail"])
    return None


def sc_deact_omcc_auto(b):
    """W1462 AO / AO2: the same line REPAIRED by the module itself — its kept 128 in its own options, omcid running it from its
    learned layer (source line), the line in O5 and holding: no finding; the change listed as the module's, with the version it
    replaced — from omcid's report alone (no assistant.state)"""
    om = b["omcid"]["omcid"]
    # (W1462 AO2: omcid's own report of it — the learned layer of its ONE resolver; the page needs no assistant.state to know)
    om["omcc_version"] = {"value": 128, "source": "line", "rejected": None, "learned": {
        "value": "128", "for": "hwtc_eg8010hv6", "was": "160", "state": "in_force",
        "why": "learned on this line: the OLT kept switching the module off at version 160"}}
    om["identity"] = {"vendor_id": "HWTC", "ont_version": None, "equipment_id": None, "applied": True, "me6": "kept"}
    b["persona"]["persona"] = {"name": "hwtc_eg8010hv6", "cells": [{"id": "omcc", "in_force": {"value": 128, "from": "line"}},
                                                                  {"id": "vendor_id", "in_force": {"value": "HWTC", "from": "model"}}]}
    b["gpon"]["omcc_learned"] = "128"
    b["gpon"]["omcc_learned_for"] = "hwtc_eg8010hv6"
    b["gpon"]["omcc_learned_was"] = "160"


def deact_omcc_auto_ok(d):
    af = [x for x in d.get("applied_fixes") or [] if x.get("id") == "auto.deact_omcc"]
    if not af or af[0].get("mode") != "auto" or af[0].get("was") != 160 or af[0].get("to") != "128":
        return "applied_fixes %r" % d.get("applied_fixes")
    return None   # (the report's last_resort line needs the option table: group auto checks it)


def deact_omcc_ok(d):
    f = [x for x in d["findings"] if x["code"] == "reg.deact_omcc"]
    if len(f) != 1:
        return "reg.deact_omcc %d times" % len(f)
    f = f[0]
    want = {"deactivations": 3, "omcc": 160, "want": 128, "olt_vendor": "HWTC", "presented_vendor": "HWTC"}
    if f["facts"] != want or f["stage"] != "registered":
        return "facts %r / stage %r" % (f["facts"], f["stage"])
    fx = f["fix"]
    if fx.get("uci") != [["gpon", "onu", "omcc_version", "128"]] or fx.get("tier") != 2 or fx.get("label_code") != "fix.set_omcc" \
            or fx.get("effect") != "reregister" or TRIAL_TEXT not in f["detail"]:
        return "fix %r" % fx
    return None

def loops_ok(want):
    """assist.json `loops`: want None = no section (the line shows no loop), else the section's exact members"""
    def check(d):
        sec = d.get("loops")
        if want is None:
            return None if sec is None else "a loops section on a line without a loop: %r" % sec
        return None if sec == want else "loops %r (want %r)" % (sec, want)
    return check


# (a deactivation loop leaves O5 three times in 10 minutes: the registered stage says reg.flap)
DEACT_REG = {"registered": ("warn", "reg.flap")}
SCENARIOS.update({
    # (W1462 AO part B: a deactivation loop reg.deact_omcc does not explain is said as what it is: reg.deact_loop)
    "deact_loop": (sc_deact_loop, DEACT_REG, {"me.unknown_class_245", "omci.other_refused", "reg.deact_loop"},
                   loops_ok({"reset_loop": False, "deactivations": 3, "refused_writes": 2})),
    "deact_password_verdict": (sc_deact_password_verdict, DEACT_REG, {"me.unknown_class_245", "omci.other_refused"},
                               loops_ok(None)),
    "deact_one": (sc_deact_one, DEACT_REG, {"me.unknown_class_245", "omci.other_refused"},
                  loops_ok({"reset_loop": False, "deactivations": 1, "refused_writes": 2})),
    "deact_no_refusal": (sc_deact_no_refusal, DEACT_REG, {"reg.deact_loop"},
                         loops_ok({"reset_loop": False, "deactivations": 3, "refused_writes": 0})),
    "deact_omcc": (sc_deact_omcc, DEACT_REG, {"me.unknown_class_245", "omci.other_refused", "reg.deact_omcc"}, deact_omcc_ok),
    # W1462 AO: repaired by the module itself (the page's canned scenario assist_deact_omcc_auto)
    "deact_omcc_auto": (sc_deact_omcc_auto, {"registered": ("ok", "reg.ok")}, {"router.advice"}, deact_omcc_auto_ok),
    # W1462 AO4: (a) the family's 133 presented, the option unset — the finding fires, naming 133; (b) a model presenting 128
    # already — a loop of another cause: no reg.deact_omcc (the generic reg.deact_loop says it), so the repair does not run
    "deact_omcc_presented_133": (sc_deact_omcc_presented(133, "family"), DEACT_REG,
                                 {"me.unknown_class_245", "omci.other_refused", "reg.deact_omcc", "router.advice"}, deact_omcc_presented_ok),
    "deact_omcc_presented_128": (sc_deact_omcc_presented(128, "model"), DEACT_REG,
                                 {"me.unknown_class_245", "omci.other_refused", "reg.deact_loop", "router.advice"}, loops_ok(
        {"reset_loop": False, "deactivations": 3, "refused_writes": 2})),
    "deact_omcc_128": (sc_deact_omcc_128, DEACT_REG, {"me.unknown_class_245", "omci.other_refused", "reg.deact_loop"}, loops_ok(
        {"reset_loop": False, "deactivations": 3, "refused_writes": 2})),
    "deact_omcc_other_maker": (sc_deact_omcc_other_maker, DEACT_REG, {"me.unknown_class_245", "omci.other_refused", "reg.deact_loop"}, loops_ok(
        {"reset_loop": False, "deactivations": 3, "refused_writes": 2})),
})

# TASKS #878 item 1 (W1460 part H1): the mapper's p-bit gap — the one unicast service not delivered (svc.not_delivered), its
# finding svc.pbit_gap_10 with the owner's re-marking, or none where it cannot be stated
PBIT_GAP_ST = dict(OK5, service=("err", "svc.not_delivered"), traffic=("wait", "traffic.wait_service"))
SCENARIOS.update({
    "pbit_gap": (sc_pbit_gap, PBIT_GAP_ST, {"svc.pbit_gap_10"},
                 pbit_gap_ok("10:10@2", ("The router marks its upload on VLAN 10 with priority 0",
                                         "The module can send it with priority 2"))),
    "pbit_gap_pairs": (sc_pbit_gap_pairs, PBIT_GAP_ST, {"svc.pbit_gap_10"},
                       pbit_gap_ok("20:21,x:46,10:10@2", ("The operator's own rule marks the upload on VLAN 10 with priority 0",))),
    "pbit_gap_untagged": (sc_pbit_gap_untagged, PBIT_GAP_ST, {"svc.pbit_gap_10"},
                          pbit_gap_ok(None, ("The router sends this service untagged",
                                             "A router that sends it on VLAN 10 with priority 2 uses a channel."))),
    "pbit_gap_no_slot": (sc_pbit_gap_no_slot, PBIT_GAP_ST, {"svc.pbit_gap_10"},
                         pbit_gap_ok(None, ("only the operator can add one",))),
})


# ---- TASKS #660 (W934) item 5: no text of the assistant tells the user to ask, contact or request anything of the operator
# (user 2026-10-26: these modules replace the operator's ONT, usually against its liking). An ask verb, then the operator in
# the same sentence; positive control: every text #660 replaced must be caught, the legitimate operator sentences must not.
ASK_OPERATOR = re.compile(r"\b(ask|asks|asking|contact|contacting|call|calling|phone|e-?mail|request|requesting|tell|complain)\b"
                          r"[^.!?]*\b(operator|provider|ISP)\b"
                          # W1290: "report it to the operator" — the bare verb REPORT with "to the operator" ("Report a problem … --isp" and "X reports to the operator" ask nothing)
                          r"|\breport\b[^.!?]*\bto (?:the |your )?(?:operator|provider|ISP)\b", re.I)
ASK_OPERATOR_OLD = [
    "The light from the fibre is stronger than the module is made for. Ask the operator to check the line.",
    "The OLT has switched this module off. Check its serial number, or contact the operator.",
    "The module is registered, but the OLT sends it no configuration. Ask the operator to check the line.",
    "The operator has not set up an internet service on this module yet. Wait a few minutes, then contact the operator.",
    "This typically means the operator has not finished provisioning the line. Wait a few minutes, then contact the operator.",
    "The module cannot split them. Ask the operator to give each service its own path.",
    "If something does not work, ask the operator to check its VLAN settings.",
    "Disconnect the operator's own device, or ask the operator to release the LOID.",
    "If the upload stops working after a reconnection, report it to the operator."]
ASK_OPERATOR_FINE = [
    "The operator has not set up an internet service on this module yet. The line may still be awaiting activation.",
    "Disconnect the operator's own device: the OLT accepts one device per LOID.",
    "Enter the serial number of the operator's device", "Map my router's VLANs to the operator's"]


def operator_problems(doc):
    """every text of an assist.json the user reads — stages, findings (text, detail, evidence, the fix labels), refusals —
    that asks something of the operator"""
    texts = [("stage %s" % s["code"], s.get("text")) for s in doc.get("stages", [])]
    for f in doc.get("findings", []):
        texts += [("finding %s text" % f["id"], f.get("text")), ("finding %s detail" % f["id"], f.get("detail"))]
        texts += [("evidence %s" % e["code"], e.get("text")) for e in f.get("evidence", [])]
        texts += [("finding %s fix label" % f["id"], x.get("label")) for x in [f.get("fix") or {}] + (f.get("fixes") or [])]
    texts += [("refusal %s" % e.get("meaning"), e.get("text")) for e in doc.get("refusals", [])]
    return ["%s asks the operator: %s" % (w, t) for w, t in texts if isinstance(t, str) and ASK_OPERATOR.search(t)]


UC_STRING = re.compile(r"'((?:[^'\\\n]|\\.)*)'")
CODES_PIECE = re.compile(r"[|·—()]")


def operator_source_problems():
    """the same rule over the sources the texts come from: every string literal of the assistant's ucode and every table cell
    piece of CODES.md (the page's contract) — a text no scenario reaches is caught too"""
    bad = []
    for name in sorted(os.listdir(ASSIST)):
        if not (name.endswith(".uc") or name == "CODES.md"):
            continue
        for i, l in enumerate(open(os.path.join(ASSIST, name), encoding="utf-8"), 1):
            pieces = UC_STRING.findall(l) if name.endswith(".uc") else CODES_PIECE.split(l)
            for t in pieces:
                if ASK_OPERATOR.search(t):
                    bad.append("%s:%d asks the operator: %s" % (name, i, t.strip()[:160]))
    return bad


def fd4_check(C, lib):
    """#597 FD4: diagnose.uc's OMCID_VENDOR_CLASSES (the copy under test: --lib) == the classes stock2's omcid defines
    (src/mib/me751.json) inside kb.json's vendor-specific ranges — the table is omcid's, not hand-kept"""
    p = os.path.join(lib, "diagnose.uc")
    if open(p, "rb").read(4) == b"\x1bucb":                 # OMNG_UCODE_BYTECODE=1: the lib is bytecode, read the source
        p = os.path.join(ASSIST, "diagnose.uc")
    src = open(p, encoding="utf-8").read()
    m = re.search(r"const OMCID_VENDOR_CLASSES = \{(.*?)\};", src, re.S)
    got = sorted(int(x) for x in re.findall(r"'(\d+)': true", m.group(1))) if m else None
    me751 = json.load(open(os.path.join(NG, "src/mib/me751.json"), encoding="utf-8"))["classes"]
    want = sorted(int(c) for c in me751 if any(lo <= int(c) <= hi for lo, hi in KBJ["vendor_specific"]))
    C.check(got == want and len(want) >= 10, "fd4: OMCID_VENDOR_CLASSES == me751.json in the vendor ranges (%r vs %r)" % (got, want))


# ================================================================================================ sandbox roots
FAKE_TRACE = """#!/bin/sh
# fake omci_trace: prints the recorded JSON, or rc 2 (no ring) like the real one; logs its argv
echo "$*" > "%(root)s/trace.argv"
[ -f "%(root)s/trace.json" ] || exit 2
cat "%(root)s/trace.json"
"""


def gpon_text(opts):
    s = "config gpon 'onu'\n"
    for k, v in opts.items():
        s += "\toption %s '%s'\n" % (k, v)
    return s


def write_root(root, b):
    run = os.path.join(root, "var/run/omci-ng")
    os.makedirs(run, exist_ok=True)
    os.makedirs(os.path.join(root, "proc"), exist_ok=True)
    open(os.path.join(root, "proc/uptime"), "w").write("%d.42 20000.00\n" % NOW)
    for pid in b["proc"]:
        os.makedirs(os.path.join(root, "proc", str(pid)), exist_ok=True)
        open(os.path.join(root, "proc", str(pid), "cmdline"), "w").write(
            "/usr/sbin/omci_ngd\0" if pid == PID_NGD else "/usr/sbin/x\0")
    for k, f in (("monitor", "monitor.json"), ("sfp", "sfp_i2c.json"), ("events", "events.json"), ("ngd", "ngd.json"),
                 ("service_map", "service_map.json"), ("omcid", "omcid.json"),
                 ("oltreq", "olt_requests.json"), ("omci_stats", "omci_stats.json")):
        if b[k] is not None:
            json.dump(b[k], open(os.path.join(run, f), "w"))
    if b["persona"]["persona"] is not None:          # W1408: the identity's document beside omcid.json
        json.dump(b["persona"], open(os.path.join(run, "persona.json"), "w"))
    if b["guard_log"] is not None:
        open(os.path.join(run, "fw_guard.log"), "w").write(b["guard_log"])
    bindir = os.path.join(root, "usr/sbin")
    os.makedirs(bindir, exist_ok=True)
    if b["trace"] is not None:
        json.dump(b["trace"], open(os.path.join(root, "trace.json"), "w"))
        open(os.path.join(run, "omci.log"), "w").write("OMLG")       # omcid's log (TASKS #632 N2.6): its presence only
    p = os.path.join(bindir, "omci_trace")
    open(p, "w").write(FAKE_TRACE % {"root": root})
    os.chmod(p, 0o755)
    if b["gpon"] is not None:
        os.makedirs(os.path.join(root, "etc/config"), exist_ok=True)
        open(os.path.join(root, "etc/config/gpon"), "w").write(gpon_text(b["gpon"]))
        if b.get("gpon_mtime_ago"):              # E5 (FD13): the settings changed that long before now
            t = time.time() - b["gpon_mtime_ago"]
            os.utime(os.path.join(root, "etc/config/gpon"), (t, t))
    if b.get("live_inv") is not None:
        json.dump(b["live_inv"], open(os.path.join(run, "live_inv.json"), "w"))
    # #658 W910: omci_ngd's live documents come from its ubus object only (the tail files are no longer written): fake_bus.uc's
    # `omci_ngd live` serves them (diag_driver.uc hands each root's connection in; a sandbox publishes them on its ubusd)
    if b.get("live") is not None:
        live_doc_write(root, "live", b["live"])
    if b.get("gem_map") is not None:
        json.dump(b["gem_map"], open(os.path.join(root, "gem_map.json"), "w"))
    if b.get("run_opts") is not None:
        json.dump(b["run_opts"], open(os.path.join(root, "run_opts.json"), "w"))
    if b.get("assistant_state") is not None:       # W1462 AO: the assistant's records (the module's own repair among them)
        os.makedirs(os.path.join(root, "etc/omci-ng"), exist_ok=True)
        json.dump(b["assistant_state"], open(os.path.join(root, "etc/omci-ng/assistant.state"), "w"))


def build(name):
    b = base()
    edit = SCENARIOS[name][0]
    if edit:
        edit(b)
    return b


# ================================================================================================ the r582 ring replay
# TASKS #496 (a), W722: the registration classifier (diagnose.uc stage_registered / password_refused) on the REAL PLOAM rings of
# the second tester's r582 fibre runs (port_scoping/tester_logs/2026-09-27_r582_tester2_ipoe/, copied VERBATIM into
# fixtures/r582/: omci_ngd's PLOAM ring and O-state timeline merged over every slow tick, the logger's tick series; scrubbed at
# source — the Password is "<redacted at source>", Serial_Number_ONU carries no serial, D12). A = the OLT refused the ONU after
# its Password (ANALYSIS.md §1), then held it in O2<->O3 cycles for 6 minutes; B and C = accepted (O5). Every logger tick up to
# the end of the recorded ring is one snapshot, diagnosed twice:
#   merged  every entry recorded up to the tick (an upper bound of what omci_ngd's ploam + ploam_kept hold);
#   ring    only the newest NGD_EV_PL_N = 48 PLOAM entries and NGD_EV_TL_N = 32 timeline entries (r582's omci_ngd: no kept ring).
R582 = os.path.join(HERE, "fixtures", "r582")
R582_PL_N, R582_TL_N = 48, 32


def r582_tsv(name):
    rows = [l.rstrip("\n").split("\t") for l in open(os.path.join(R582, name), encoding="utf-8") if l.strip()]
    return [dict(zip(rows[0], r)) for r in rows[1:]]


def r582_run(run):
    pl = [dict(mono_ms=int(r["mono_ms"]), last_ms=int(r["last_ms"]), count=int(r["count"]), dir=r["dir"], id=int(r["id"]),
               name=r["name"], onu_id=None if r["onu_id"] == "None" else int(r["onu_id"]), info=r.get("info", ""), k=k)
          for k, r in enumerate(r582_tsv("ploam_%s.tsv" % run))]
    tl = [dict(mono_ms=int(r["mono_ms"]), previous=int(r["previous"]), state=int(r["state"]), source=r["source"])
          for r in r582_tsv("timeline_%s.tsv" % run)]
    ticks = [dict(t_ms=int(round(float(r["uptime_s"]) * 1000)), onu_id=int(r["onu_id"])) for r in r582_tsv("series_%s.tsv" % run)]
    end = max(max(e["mono_ms"] for e in pl), tl[-1]["mono_ms"])
    return pl, tl, [t for t in ticks if t["t_ms"] <= end]


def r582_doc(pl, tl, tick, view):
    t_ms = tick["t_ms"]
    shift = NOW * 1000 - t_ms                       # the tick is the sandbox's "now"
    ring = sorted((e for e in pl if e["mono_ms"] <= t_ms), key=lambda e: (e["mono_ms"], e["k"]), reverse=True)
    tline = [t for t in tl if t["mono_ms"] <= t_ms][::-1]
    if view == "ring":
        ring, tline = ring[:R582_PL_N], tline[:R582_TL_N]
    b = base()
    cur = tline[0]
    ev = S(b, "events")
    ev["ploam"] = [{"mono_ms": e["mono_ms"] + shift, "last_ms": e["last_ms"] + shift, "count": e["count"], "dir": e["dir"],
                    "id": e["id"], "name": e["name"], "onu_id": e["onu_id"], "secret": e["name"] == "Password",
                    "info": "" if e["name"] == "Password" else e["info"], "ident": None} for e in ring]
    ev["timeline"] = [{"mono_ms": t["mono_ms"] + shift, "state": t["state"], "previous": t["previous"], "elapsed_ms": 0,
                       "source": t["source"]} for t in tline]
    ev["ploam_state"] = {"current": cur["state"], "previous": cur["previous"], "since_ms": cur["mono_ms"] + shift}
    ev["gtc"]["onu_id"] = tick["onu_id"]
    S(b, "monitor")["ploam"] = {"state": cur["state"], "previous": cur["previous"]}
    if cur["state"] != 5:
        b["service_map"] = None
        b["trace"] = None
    return b


def r582_expected(pl, tl, tick, view):
    """the verdict a snapshot must get, restated from the rules (CODES.md §1 registered; W722 §2) over the same view the
    document carries — NOT read back from diagnose.uc: O5 -> reg.ok; our Password then, within 30 s, a Deactivate_ONU-ID /
    Disable_Serial_Number (no O5 between) -> reg.password; an O2/O3(/O4) cycle of >= 2 TO1 returns lasting >= 60 s -> reg.disabled
    when the provider gave us an ONU-ID inside it (or ranging was reached), else reg.no_id; less than 60 s in the state ->
    reg.in_progress"""
    t_ms = tick["t_ms"]
    ring = sorted((e for e in pl if e["mono_ms"] <= t_ms), key=lambda e: (e["mono_ms"], e["k"]), reverse=True)
    tline = [t for t in tl if t["mono_ms"] <= t_ms][::-1]
    if view == "ring":
        ring, tline = ring[:R582_PL_N], tline[:R582_TL_N]
    now_ms = t_ms + 420                              # write_root's /proc/uptime is NOW.42: the diagnosis runs 420 ms after the tick
    st = tline[0]["state"]
    if st == 5:
        return "reg.ok"
    stops = [e for e in ring if e["dir"] == "ds" and e["name"] in ("Deactivate_ONU-ID", "Disable_Serial_Number")]
    for s_ in stops:
        for p in (e for e in ring if e["dir"] == "us" and e["name"] == "Password"):
            if p["mono_ms"] <= s_["mono_ms"] and s_["mono_ms"] - p["last_ms"] <= 30000 and \
               not any(t["state"] == 5 and p["mono_ms"] <= t["mono_ms"] <= s_["mono_ms"] for t in tline):
                return "reg.password"
    run = []
    for t in tline:
        if t["source"] != "event" or t["state"] not in (2, 3, 4):
            break
        run.append(t)
    if run and sum(1 for t in run if t["previous"] == 3 and t["state"] == 2) >= 2 and now_ms - run[-1]["mono_ms"] >= 60000:
        frm = run[-1]["mono_ms"]
        if any(t["state"] == 4 for t in run) or any(e["dir"] == "ds" and e["name"] == "Assign_ONU-ID" and "target=self" in e["info"]
                                                     and e["mono_ms"] >= frm - 30000 for e in ring):
            return "reg.disabled"
        if any(e["dir"] == "us" and e["name"] == "Serial_Number_ONU" for e in ring):
            return "reg.no_id"
    if now_ms - tline[0]["mono_ms"] < 60000:
        return "reg.in_progress"
    return None


def test_replay(R, C, a, work):
    roots, meta = {}, {}
    for run in ("A", "B", "C"):
        pl, tl, ticks = r582_run(run)
        C.check(len(ticks) > 0 and len(pl) > 0, "r582 %s: fixture read (%d entries, %d ticks)" % (run, len(pl), len(ticks)))
        for view in ("merged", "ring"):
            for tick in ticks:
                r = os.path.join(work, "r582", "%s_%s_%d" % (run, view, tick["t_ms"]))
                shutil.rmtree(r, ignore_errors=True)
                write_root(r, r582_doc(pl, tl, tick, view))
                roots[r] = (run, view, tick["t_ms"])
                meta[roots[r]] = (pl, tl, tick, view)
    got = {}
    seen = Counter()

    def tick(key, d):
        reg = next(s for s in d["stages"] if s["id"] == "registered")
        got[key] = (reg["state"], reg["code"])
        run, view, t_ms = key
        want = r582_expected(*meta[key])
        seen[(run, view, got[key][1])] += 1
        if a.verbose:
            print("r582 %s %-6s %7.1f s  %s (want %s)" % (run, view, t_ms / 1000.0, got[key], want))
        C.check(want is not None and got[key][1] == want,
                "replay r582 %s %s at %.1f s: %s (want %s)" % (run, view, t_ms / 1000.0, got[key][1], want))
    if C.stop:
        # TASKS #834 part BL7: a mutant's run — one driver over every root (the pool runs a mutant's drivers one by one anyway),
        # each tick judged as it is printed, the tick that caught this mutant last (--first-check) diagnosed first
        hint = getattr(a, "first_check", "") or ""
        order = sorted(roots, key=lambda r: not hint.startswith("replay r582 %s %s at %.1f s:" % (roots[r][0], roots[r][1],
                                                                                                 roots[r][2] / 1000.0)))
        with R.stream(os.path.join(HERE, "diag_driver.uc"), order, timeout=900) as st:
            for line in st:
                if line.strip():
                    for k, d in json.loads(line).items():
                        tick(roots[k], d)
        if st.rc != 0:
            C.check(False, "replay: diag_driver rc %d: %s" % (st.rc, st.err.strip()[-2000:]))
            return
    else:
        parts = [list(roots)[i::4] for i in range(4)]
        runs = test_slots.pmap(lambda part: R.run(os.path.join(HERE, "diag_driver.uc"), part, timeout=900), parts)
        docs = {}
        for rc, out, err in runs:
            if rc != 0:
                C.check(False, "replay: diag_driver rc %d: %s" % (rc, err.strip()[-2000:]))
                return
            docs.update(diag_docs(out))
        for k in sorted(docs, key=lambda k: roots[k]):        # (the ticks in key order, as before)
            tick(roots[k], docs[k])
    # the pinned shape of the replay (W722 §2): A is the refusal in BOTH views — reg.password wherever it is in view, and
    # never "in progress" once the cycle has run a minute; B and C are accepted at every tick
    C.check(seen[("A", "merged", "reg.password")] == len([k for k in got if k[:2] == ("A", "merged")]),
            "replay r582 A merged: reg.password at every tick (%r)" % sorted((k, v) for k, v in seen.items() if k[:2] == ("A", "merged")))
    tl_a = r582_run("A")[1]
    cyc0 = next(t["mono_ms"] for t in tl_a if t["previous"] == 5)       # the refusal's O5 -> O2: the cycle begins (92.477 s)
    late = [k for k in got if k[:2] == ("A", "ring") and got[k][1] == "reg.in_progress" and k[2] + 420 - cyc0 >= 60000]
    C.check(seen[("A", "ring", "reg.password")] > 0 and seen[("A", "ring", "reg.disabled")] > 0 and not late,
            "replay r582 A ring: the refusal while in the ring, the cycle after; 'in progress' only in its first minute "
            "(late %r; %r)" % (late, sorted((k, v) for k, v in seen.items() if k[:2] == ("A", "ring"))))
    for run in ("B", "C"):
        for view in ("merged", "ring"):
            n = len([k for k in got if k[:2] == (run, view)])
            C.check(n > 0 and seen[(run, view, "reg.ok")] == n, "replay r582 %s %s: reg.ok at all %d ticks" % (run, view, n))


# ================================================================================================ running the target ucode
class Runner:
    def __init__(self, a):
        self.a = a
        self.ucode = os.path.join(a.rootfs, "usr/bin/ucode")

    def ok(self):
        return QEMU and os.access(self.ucode, os.X_OK)

    def _argv(self, script, args, extra_env):
        # (OMNG_AGENT_LIB: no journal in these sandboxes — the image's own agent.uc would be found through qemu's -L root; an
        # identity fix then answers no-trials, and group journal runs THIS tree's journal in the agent test's box)
        e = dict(os.environ, QEMU_CPU="34Kf", OMCI_ASSIST_LIB=self.a.lib, OMCI_ASSIST_WALL_S=str(WALL),
                 OMNG_AGENT_LIB="/nonexistent/journal")
        e.pop("OMCI_ASSIST_ROOT", None)
        e.update(extra_env or {})
        return [QEMU, "-cpu", "34Kf", "-L", self.a.rootfs] + qemu_target.args(self.a.rootfs) + [self.ucode, "-L",
                os.path.join(self.a.rootfs, "usr/lib/ucode"), script] + list(args), e

    def run(self, script, args, extra_env=None, timeout=120, stdin=None):
        cmd, e = self._argv(script, args, extra_env)
        p = subprocess.run(cmd, capture_output=True, text=True, timeout=timeout, env=e, input=stdin)
        return p.returncode, p.stdout, p.stderr

    def stream(self, script, args, timeout=120):
        """TASKS #834 part BL7: the program's stdout line by line AS IT PRINTS (diag_driver.uc: one root a line) — a Stream, used
        as `with R.stream(...) as st: for line in st: ...`; past `timeout` s the program is killed and TimeoutExpired raised, as
        run() would; leaving the block early (a check deciding the run, Decided) kills it. After the block: st.rc, st.err."""
        cmd, e = self._argv(script, args, None)
        return Stream(cmd, e, timeout)

    def cli(self, *args, root=None, env=None):
        return self.run(os.path.join(self.a.lib, "omci_assist.uc"), list(args) + (["--root", root] if root else []), extra_env=env)


class Stream:
    def __init__(self, cmd, env, timeout):
        import threading
        self.cmd, self.timeout, self.rc, self.err, self.cut = cmd, timeout, None, "", False
        self.p = subprocess.Popen(cmd, env=env, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
        self._errs = []
        self._et = threading.Thread(target=lambda: self._errs.append(self.p.stderr.read()))
        self._et.start()

        def cut():
            self.cut = True
            self.p.kill()
        self._timer = threading.Timer(timeout, cut)
        self._timer.start()

    def __enter__(self):
        return self

    def __iter__(self):
        for line in self.p.stdout:
            yield line
        if self.cut:
            raise subprocess.TimeoutExpired(self.cmd, self.timeout)

    def __exit__(self, *exc):
        self._timer.cancel()
        if self.p.poll() is None and exc[0] is not None:
            self.p.kill()                        # the run was decided (or failed) before the program ended
        self.rc = self.p.wait()
        self._et.join()
        self.p.stdout.close()
        self.err = "".join(self._errs)
        if self.cut and exc[0] is None:
            raise subprocess.TimeoutExpired(self.cmd, self.timeout)
        return False


def diag_docs(out):
    """diag_driver.uc's output -> {root: assist.json}: one JSON object a line"""
    docs = {}
    for line in out.splitlines():
        if line.strip():
            docs.update(json.loads(line))
    return docs


class Checks:
    def __init__(self, verbose, stop=False):
        self.n = 0
        self.failed = []
        self.v = verbose
        self.stop = stop             # --stop-at-first (TASKS #834 part BL7): the first failing check decides the run

    def check(self, cond, what):
        self.n += 1
        if not cond:
            self.failed.append(what)
            print("FAIL " + what)
            if self.stop:
                raise mutlib.Decided(what)
        elif self.v:
            print("ok   " + what)
        return cond


# ================================================================================================ scenario tests
WORD_RE = re.compile(r"[A-Za-z0-9'’]+")
# W877 (TASKS #650): "the OLT" is the style guide's term for the operator's equipment (port_scoping/LUCI_STYLE_GUIDE.md, user
# 2026-10-22) — the pages say it too — so it is no longer jargon here; the other acronyms still are
JARGON = re.compile(r"\b(OMCI|PLOAM|GEM|ONU|ONT|MIB|T-CONT|UNI|VEIP|PPTP|ME|SLID|IGMP|multicast|PVID)\b|0x[0-9a-fA-F]|\b[0-9a-f]{8}\b")


def sentences(text):
    return [s for s in re.split(r"(?<=[.!?])\s+", text.strip()) if s]


def texts_of(doc):
    out = []
    for s in doc["stages"]:
        out.append(("stage %s" % s["code"], s["text"]))
    for f in doc["findings"]:
        out.append(("finding %s text" % f["id"], f["text"]))
        out.append(("finding %s detail" % f["id"], f["detail"]))
        for e in f["evidence"]:
            out.append(("evidence %s" % e["code"], e["text"]))
    for e in doc.get("refusals", []):
        out.append(("refusal %s" % e["meaning"], e["text"]))
    return out


def text_problems(doc):
    bad = []
    for where, t in texts_of(doc):
        if not isinstance(t, str) or not t:
            bad.append("%s: empty" % where)
            continue
        # a glossed word is allowed in the SAME sentence as its gloss: "(also called PLOAM password …)", "a TV (multicast)"
        for s in sentences(t):
            n = len(WORD_RE.findall(s))
            if n > 20:
                bad.append("%s: %d words: %s" % (where, n, s))
            m = JARGON.search(re.sub(r"\([^)]*\)", "", s))
            if m:
                bad.append("%s: jargon %r: %s" % (where, m.group(0), s))
    return bad


def normalise(doc):
    return json.loads(json.dumps(doc, sort_keys=True))


MEO_SAME = [("meo_440", "meo_rolled"), ("meo_svc_440", "meo_svc_rolled")]
ME751 = os.path.join(NG, "src/mib/me751.json")


def pm_check(R, C):
    me = json.load(open(ME751))["classes"]
    want = {int(c): bool(v["attrs"]) and v["attrs"][0][0] == "Interval end time" for c, v in me.items()}
    # + the standard classes omcid lacks (kb.json names only) and two vendor classes: never cross-checked, listed so the
    # answers below show where the rule reaches (292 = MEO's Dot1X PM, 311 = a monitor that is NOT PM history data)
    extra = {292: True, 293: True, 311: False, 273: False, 350: False, 65530: False}
    cls = sorted(set(want) | set(extra))
    lst = [{"direction": "up", "class": c, "instance": 1, "action": 4, "result": 1, "clock_s": 1} for c in cls]
    rc, out, err = R.run(os.path.join(HERE, "pm_driver.uc"), [], stdin=json.dumps({"list": lst, "service_map": base()["service_map"]}))
    try:
        got = {e["class"]: e["meaning"] == "pm" for e in json.loads(out)}
    except ValueError:
        C.check(False, "#592 pm rule: pm_driver rc %d %s" % (rc, err[-500:]))
        return
    n_pm = sum(1 for c in want if want[c])
    C.check(n_pm >= 10, "#592 pm rule: me751.json holds PM history classes (%d) — the probe sees the table" % n_pm)
    bad = [c for c in want if got.get(c) != want[c]]
    C.check(not bad, "#592 pm rule = omcid's table (attribute 1 \"Interval end time\"): differs on %s" % bad)
    bad = [c for c in extra if got.get(c) != extra[c]]
    C.check(not bad, "#592 pm rule on classes omcid lacks / vendor classes: differs on %s" % bad)
    # not served (no service on this stick's port): a PM refusal is not harmless
    m = base()["service_map"]
    m["services"] = []
    rc, out, err = R.run(os.path.join(HERE, "pm_driver.uc"), [], stdin=json.dumps({"list": lst[:1] + [
        {"direction": "up", "class": 334, "instance": 3, "action": 4, "result": 1, "clock_s": 1}], "service_map": m}))
    C.check(rc == 0 and all(e["meaning"] == "other" for e in json.loads(out)),
            "#592 pm rule: without a service on this stick's port a PM refusal is not harmless")


def verdict_of(d):
    return ([(s["id"], s["state"], s["code"]) for s in d["stages"]],
            sorted((f["id"], f["severity"]) for f in d["findings"]))


# W1272 (TASKS #772, "done when: on every TV corpus line and on none without TV"; one plan since TASKS #777 R1, W1279): every
# Service Map the testers' reports carry (port_scoping/tester_logs/*/service_map*.json, scrubbed; the --corpus directory) put
# into the base line in place of its own map (no device in force: every row is the line's) — router.advice must carry the TV
# rows (evidence olt) exactly where the map delivers a multicast service, with the proxy VLANs, the internet flag and the
# versions the map states, and must not be raised at all on a line without one. The expectation is read here from the map with §39's members (an independent reading), never from
# the finding. Both kinds of line must occur, or the sweep measured nothing
def corpus_tv_expect(m):
    tv = [s for s in m.get("services") or [] if isinstance(s, dict) and (s.get("mc") or s.get("role") == "multicast")
          and s.get("delivered") == "yes" and s.get("absent_uni") is not True]
    if not tv:
        return None

    def rvid(s):
        r = (s.get("router") or {}).get("vid")
        if r is not None:
            return r
        for e in (s.get("ds") or []) + (s.get("us") or []):
            if isinstance(e, dict) and e.get("router_vid") is not None:
                return e["router_vid"]
        return None
    inet = set()
    for s in m.get("services") or []:
        if isinstance(s, dict) and not s.get("mc") and s.get("role") not in ("multicast", "broadcast") and \
                s.get("absent_uni") is not True and s.get("delivered") == "yes" and s.get("purpose") == "internet":
            inet.add(str(rvid(s)))
            for e in (s.get("us") or []) + (s.get("ds") or []):
                if isinstance(e, dict) and e.get("router_vid") not in (None, "any"):
                    inet.add(str(e["router_vid"]))
    proxies, versions = set(), set()
    for s in tv:
        r = rvid(s)
        if isinstance(r, int) and not isinstance(r, bool):
            proxies.add((r, True, str(r) in inet))
        elif r == "untagged":
            proxies.add((None, False, "untagged" in inet))
        else:
            proxies.add((None, None, False))
        v = (s.get("igmp") or {}).get("version")
        if isinstance(v, int) and 1 <= v <= 3:
            versions.add(("igmp_version", v))
        elif v in (16, 17):
            versions.add(("mld_version", v - 15))
    return {"proxies": proxies, "versions": versions}


def corpus_tv_check(R, C, a, work):
    maps = sorted(glob.glob(os.path.join(a.corpus, "*", "service_map*.json")))
    roots, want = {}, {}
    for f in maps:
        try:
            m = json.load(open(f))
        except ValueError:
            continue
        if not isinstance(m, dict) or m.get("tool") != "service_map" or not isinstance(m.get("services"), list):
            continue
        name = os.path.basename(os.path.dirname(f))
        b = base()
        b["service_map"] = m
        r = os.path.join(work, "corpus_tv", name)
        shutil.rmtree(r, ignore_errors=True)
        write_root(r, b)
        roots[r] = name
        want[name] = corpus_tv_expect(m)
    tv_n = sum(1 for v in want.values() if v)
    C.check(tv_n > 0 and len(want) - tv_n > 0, "corpus TV lines: both kinds of line in the corpus (%d with TV, %d without, %d maps)"
            % (tv_n, len(want) - tv_n, len(maps)))
    if not roots:
        return
    rc, out, err = R.run(os.path.join(HERE, "diag_driver.uc"), list(roots))
    if rc != 0:
        C.check(False, "corpus TV lines: diag_driver rc %d: %s" % (rc, err.strip()[-2000:]))
        return
    for k, d in diag_docs(out).items():
        name = roots[k]
        w = want[name]
        C.check(not d.get("error") and d["stages"][2]["state"] in ("ok", "warn"),
                "corpus TV lines %s: the base line's configuration is in (%r)" % (name, d.get("error") or d["stages"][2]["code"]))
        f = fid(d, "router.advice")
        if w is None:
            C.check(f is None, "corpus TV lines %s: no TV delivered, yet router.advice %r" % (name, f and f["facts"]))
            continue
        if not C.check(f is not None, "corpus TV lines %s: TV delivered, no router.advice" % name):
            continue
        adv = f["facts"]["advice"]
        C.check(all(x.get("evidence") == "olt" for x in adv) and f["facts"]["device"] is None,
                "corpus TV lines %s: a row not from the OLT's provisioning: %r" % (name, f["facts"]))
        got_p = {(x["vid"], x["tagged"], x["internet"]) for x in adv if x["kind"] == "igmp_proxy"}
        got_v = {(x["kind"], x["v"]) for x in adv if x["kind"] in ("igmp_version", "mld_version")}
        C.check(got_p == w["proxies"] and got_v == w["versions"] and
                [x["kind"] for x in adv if x["kind"] in ("tv_firewall", "igmp_snooping")][-1:] == ["igmp_snooping"] and
                any(x["kind"] == "tv_firewall" for x in adv),
                "corpus TV lines %s: proxies %r versions %r (want %r %r)" % (name, got_p, got_v, w["proxies"], w["versions"]))
        for p in text_problems({"stages": [], "findings": [f]}):
            C.check(False, "corpus TV lines %s: wording: %s" % (name, p))


# W1272 (TASKS #772): the scenarios whose line carries a delivered TV service (the base map's bp:0x0003, or a recorded line's own
# multicast service) — each expects router.advice (the line's TV rows) beside its own findings, written here once instead of in every row above. Listed
# by name, never derived from the map (the code's own rule would then test itself): a new scenario on such a line fails until
# it is added, and a listed name that is no scenario fails the stale check in test_scenarios
TV_LINE_SCENARIOS = {
    "conflict_olt", "conflict_module", "conflict_owner", "conflict_unsourced",   # TASKS #787
    "accepted", "accepted_probes", "all_good", "alloc_reorder", "alloc_same_order", "answer_persona", "deact_loop",
    "deact_no_refusal", "deact_omcc", "deact_omcc_128", "deact_omcc_other_maker", "deact_one", "deact_password_verdict", "dedup", "fd13",
    "fd13_changed_since", "fd13_device", "fd13_match", "fd13_newer_read", "fd13_no_custom", "fd13_no_omcid", "flap",
    "fw_blocked", "guard_off", "header_clip", "header_ok", "high_light", "host_serial", "host_serial_luci",
    "host_serial_no_sent", "host_serial_sent", "host_serial_usable", "host_serial_used", "identity_refused",
    "identity_unknown_me", "ip_hosts", "ip_hosts_cap", "ip_hosts_have", "ip_hosts_model", "ip_hosts_not_zte",
    "ip_hosts_rows_model", "ip_hosts_shape", "ip_hosts_stored", "live_ambiguous", "live_dead", "live_few", "live_high_index", "live_idle_no_port",
    "live_no_counters", "live_port_none", "live_port_ok", "live_port_trickle", "live_service_down_only",
    "live_service_idle", "live_service_ok", "live_service_up_only", "live_stale", "live_unmapped", "live_window",
    "loid_accepted", "loop_micallan", "loop_micallan_today", "loop_ordinary_start", "loop_single", "low_light", "meo_440",
    "meo_partial", "meo_partial_old", "meo_r639", "meo_rolled", "meo_svc_440", "meo_svc_rolled", "mgmt_delivered",
    "mgmt_not_delivered", "mgmt_not_placed", "mgmt_vlan_local", "monitor_dead", "observed_outranks", "olt_unnamed",
    "omcid_not_answering", "onu3g_alcl", "onu3g_no_classes", "onu3g_not_applied", "onu3g_stack", "onu3g_strict", "persona",
    "persona_named_template", "persona_not_applied", "r599_daniil_pptp", "r599_daniil_veip", "r599_filter_on_recorded_port",
    "r599_filter_on_service_port", "r599_probe_no_service", "r599_wacke_veip", "raw_zero", "refusal_own_uni", "refused",
    "refused_stale", "remote_control", "service_refused", "svc_absent_uni", "svc_absent_uni_control", "svc_broadcast_no", "svc_none",
    "svc_rf_video", "trace_off", "trace_p1_format", "tv_blocked", "tv_not_read", "tv_not_seen", "tv_old_map", "tv_trickle",
    "tv_read_failed", "tv_waiting", "uni_type", "uni_type_accepted", "uni_type_model", "uni_type_routed",
    "uni_type_routed_absent", "uni_type_routed_dup", "uni_type_shape_pptp", "uni_type_shape_veip", "uni_type_stored",
    "uni_type_stored_lost", "uni_type_stored_pptp_lost", "uni_type_template", "unknown_instance", "unknown_me",
    "unknown_me_250_ericsson", "unknown_me_250_unknown", "unknown_me_250_zte", "unknown_me_253_huawei", "unknown_me_292",
    "unknown_me_340", "unknown_me_351", "unknown_me_zte_65296", "untag_olt", "veip_pointer", "veip_pointer_model",
    "veip_pointer_stored", "veip_pointer_stored_ignored", "veip_pointer_stored_lost", "veip_pointer_stored_module_mib",
    "veip_pointer_stored_named", "veip_pointer_stored_oldmap", "veip_pointer_stored_other_slot",
    "vlans_passed", "zte_247_fixed", "zte_247_fixed_other_inst", "zte_247_no_row",
    "zte_247_other_olt", "zte_247_test",
    "pbit_gap", "pbit_gap_pairs", "pbit_gap_untagged", "pbit_gap_no_slot",   # W1460 H1
}


def judge_scenario(C, a, work, name, d, codes):
    """one scenario's checks on its document d (codes = CODES.md's text)"""
    _edit, stages, fids, extra = SCENARIOS[name]
    if name in TV_LINE_SCENARIOS:
        fids = fids | {"router.advice"}
    # (W681: the safety net's message, so a diagnose.uc exception is named here, not only as five *.internal stages)
    C.check(not d.get("error"), "%s: diagnose.uc raised: %s" % (name, d.get("error")))
    got = {s["id"]: (s["state"], s["code"]) for s in d["stages"]}
    for sid, want in stages.items():
        C.check(got.get(sid) == tuple(want), "%s: stage %s = %r (want %r)" % (name, sid, got.get(sid), tuple(want)))
    ids = {f["id"] for f in d["findings"]}
    C.check(ids == fids, "%s: findings %s (want %s)" % (name, sorted(ids), sorted(fids)))
    if extra:
        try:
            e = extra(d)
        except (KeyError, TypeError, IndexError) as ex:      # a check reading a field the document lacks: a failure, said
            e = "the check raised %r" % ex
        C.check(e is None, "%s: %s" % (name, e))
    for p in text_problems(d):
        C.check(False, "%s: wording: %s" % (name, p))
    for p in operator_problems(d):                  # TASKS #660 (W934)
        C.check(False, "%s: %s" % (name, p))
    C.check(json.dumps(d).find("base-secret-pw") < 0, "%s: no credential in assist.json" % name)
    argv = os.path.join(work, "sc", name, "trace.argv")
    o5 = d["stages"][1]["facts"].get("state") in (5, None)
    ring = os.path.exists(os.path.join(work, "sc", name, "var/run/omci-ng/omci.log"))
    targv = open(argv).read().split() if os.path.exists(argv) else None
    # (W714 P1: --assist at O5 — the fake prints its --json fixture whatever it is asked, which read_trace then normalises
    # itself: the reference path; the C --assist path is group `trace`'s)
    # (W943: --last 1500 at O5 while omcid's counters show a MIB-reset loop — W943_DEEP)
    last = "1500" if name in W943_DEEP else "300"
    C.check((targv == ["--assist", "--last", last]) if o5 else (targv == ["--json", "--last", "1"]) if ring else targv is None,
            "%s: omci_trace is run with --assist --last %s at O5; before it only for the ring's header (--json --last 1), "
            "and only when a ring exists" % (name, last))
    # W695: me.unknown_class names WHAT was asked — facts.g988_name, kb.json's name of a STANDARD class, null for a vendor
    # range (the key always present: the page reads it)
    for f in d["findings"]:
        if f["code"] != "me.unknown_class":
            continue
        c, g = f["facts"].get("class"), f["facts"].get("g988_name", "absent")
        want = None if any(lo <= c <= hi for lo, hi in KBJ["vendor_specific"]) else KBJ["g988_names"].get(str(c))
        C.check(g == want, "%s: finding %s facts.g988_name %r (want %r: kb.json g988_names, standard classes only)" %
                (name, f["id"], g, want))
    # every finding: a stable code, facts, a fix with a tier label
    for f in d["findings"]:
        C.check(isinstance(f.get("code"), str) and isinstance(f.get("facts"), dict) and
                (f["fix"]["kind"] == "none") == (f["fix"].get("tier_label") is None),
                "%s: finding %s complete" % (name, f["id"]))
    # every code the page may receive is documented in CODES.md (worker C translates from that file)
    seen = [x["code"] for x in d["stages"]] + [f["code"] for f in d["findings"]] + \
        [e["code"] for f in d["findings"] for e in f["evidence"]] + [f["fix"]["label_code"] for f in d["findings"]] + \
        [f["fix"]["risk"] for f in d["findings"] if f["fix"]["risk"]]
    for c in seen:
        C.check("`%s`" % c in codes, "%s: code %s is documented in CODES.md" % (name, c))
    # W692: a MEASURED traffic verdict (ok / err / warn) says the seconds it covers — facts.window_s, int or null (frame
    # counters without a span): the guard counts a broken verdict only over >= 120 s (CODES.md §1 traffic)
    tst = [x for x in d["stages"] if x["id"] == "traffic"][0]
    if tst["state"] in ("ok", "err", "warn"):
        ws = tst["facts"].get("window_s", "absent")
        C.check(ws is None or (isinstance(ws, int) and not isinstance(ws, bool) and ws >= 0),
                "%s: the traffic verdict %s carries window_s (%r)" % (name, tst["code"], ws))
    # TASKS #672 (D11): the engine's automatic tier is retired — no finding carries a plan, the document no engine object
    C.check(all("auto" not in f for f in d["findings"]) and "engine" not in d and "profile" not in d and "memory" not in d,
            "%s: no engine plan, engine, profile or memory object (TASKS #672)" % name)
    g = os.path.join(GOLDEN, name + ".json")
    if a.update_golden:
        os.makedirs(GOLDEN, exist_ok=True)
        open(g, "w").write(json.dumps(normalise(d), indent=1, sort_keys=True) + "\n")
    elif C.check(os.path.exists(g), "%s: golden file exists" % name):
        C.check(normalise(d) == json.load(open(g)), "%s: equals golden %s" % (name, os.path.relpath(g, NG)))


def test_scenarios(R, C, a, work):
    # positive control of the wording check: a 25-word sentence and three kinds of jargon must each be reported
    probe = {"stages": [{"code": "x", "text": " ".join(["word"] * 25) + "."}],
             "findings": [{"id": "p", "text": "The OMCI answer.", "detail": "Class 0x1f failed.", "evidence": [{"code": "e", "text": "ME 256 was read."}]}]}
    C.check(len(text_problems(probe)) == 4, "wording check: positive control finds all 4 problems (%d)" % len(text_problems(probe)))
    # TASKS #660 (W934): the operator-ask check bites on every text #660 replaced, and spares the legitimate operator sentences
    for t in ASK_OPERATOR_OLD:
        C.check(len(operator_problems({"findings": [{"id": "p", "text": "x", "detail": t, "evidence": [], "fix": {}}]})) == 1,
                "operator-ask check: positive control catches %r" % t)
    for t in ASK_OPERATOR_FINE:
        C.check(not operator_problems({"stages": [{"code": "x", "text": t}]}), "operator-ask check: spares %r" % t)
    for p in operator_source_problems():
        C.check(False, "operator-ask check (sources): %s" % p)
    # W986: every synthetic Service Map the scenarios feed the assistant has the PRODUCER's shape — the v1 schema's service_map
    # section (STATUS_SCHEMA §39: services[].gem_ports[], tconts[], role unicast / multicast / broadcast / rf), as omcid writes it
    # (tests/fixtures/service_map/meo.json passes the same check)
    sys.path.insert(0, os.path.join(NG, "src", "common"))
    import status_check
    maps = [("base", base()["service_map"]),
            ("producer meo.json", json.load(open(os.path.join(NG, "tests", "fixtures", "service_map", "meo.json"))))]
    for fx in sorted(glob.glob(os.path.join(HERE, "fixtures", "r599_*.json"))):
        mdl = json.load(open(fx)).get("model")
        if mdl:
            maps.append(("map_of_model %s" % os.path.basename(fx), map_of_model(mdl, "veip" in os.path.basename(fx))))
    b = base()
    sc_r660_sudo(b, 800, 120)
    maps.append(("sc_r660_sudo", b["service_map"]))
    b = base()
    sc_svc_rf_video(b)                              # W1090 (TASKS #700): a video: entry (no bridge, no ANI side)
    maps.append(("sc_svc_rf_video", b["service_map"]))
    b = base()
    sc_pbit_gap(b)                                  # W1460 H1: a service's pbit_gap member (only on such a service)
    maps.append(("sc_pbit_gap", b["service_map"]))
    for name, m in maps:
        m = {k: v for k, v in m.items() if not k.startswith("_")}
        errs = status_check.validate_doc(m, "service_map", ["CANARY-ASSIST-W986"])
        C.check(not errs, "service map shape: %s is the producer's (schema service_map): %s" % (name, errs[:3]))
        roles = set(x.get("role") for x in m.get("services", []))
        C.check(roles <= {"unicast", "multicast", "broadcast", "rf"}, "service map shape: %s roles %r are §39's" % (name, sorted(roles)))
    fd4_check(C, a.lib)                             # W771 (#597 FD4)
    stale = sorted(TV_LINE_SCENARIOS - set(SCENARIOS))
    C.check(not stale, "TV_LINE_SCENARIOS names no scenario: %s" % stale)
    both = sorted(n for n in TV_LINE_SCENARIOS & set(SCENARIOS) if "router.advice" in SCENARIOS[n][2])
    C.check(not both, "TV_LINE_SCENARIOS repeats a row that lists router.advice itself: %s" % both)
    # TASKS #834 part BL7: every scenario is judged AS diag_driver prints its document (one line a root), so a run stopped at
    # its first failing check (--stop-at-first) waits for one document, not for all of them; --first-check names the check that
    # decided the last run of the same mutant, and its scenario is diagnosed (and judged) first — an order, never a verdict
    order = list(SCENARIOS)
    first = (getattr(a, "first_check", "") or "").split(":")[0]
    if first in SCENARIOS:
        order.remove(first)
        order.insert(0, first)
    roots = {}
    for name in order:
        r = os.path.join(work, "sc", name)
        shutil.rmtree(r, ignore_errors=True)
        write_root(r, build(name))
        roots[r] = name
    codes = open(os.path.join(ASSIST, "CODES.md")).read()
    docs = {}
    with R.stream(os.path.join(HERE, "diag_driver.uc"), list(roots)) as st:
        for line in st:
            if not line.strip():
                continue
            try:
                (k, d), = json.loads(line).items()
            except ValueError as ex:
                C.check(False, "diag_driver printed a line that is not one root's document (%r): %.200s" % (ex, line))
                continue
            name = roots.get(k)
            if not C.check(name is not None and name not in docs, "diag_driver printed a root it was not given, or twice: %r" % k):
                continue
            docs[name] = d
            try:
                judge_scenario(C, a, work, name, d, codes)
            except (KeyError, TypeError, IndexError, AttributeError, ValueError) as ex:   # a document the checks cannot read
                C.check(False, "%s: the document could not be judged (%r)" % (name, ex))
    if st.rc != 0:
        C.check(False, "diag_driver rc %d: %s" % (st.rc, st.err.strip()[-2000:]))
        return docs
    C.check(len(docs) == len(roots), "diag_driver diagnosed every scenario (%d of %d)" % (len(docs), len(roots)))
    corpus_tv_check(R, C, a, work)                     # W1272: the TV rows on every recorded TV line, on none without
    # TASKS #592 (W768): the `pm` meaning (a G.988 performance-monitoring class, by its G.988 name in kb.json) against
    # omcid's OWN table: on every class src/mib/me751.json defines, `pm` <=> attribute 1 is "Interval end time" (G.988's
    # first attribute of every PM history data ME) — the name rule is not a hand-picked list, and it may not drift
    pm_check(R, C)
    # TASKS #592 (W768): the verdict is the SET-UP's — the same stages (state + code) and the same findings (id, severity,
    # engine plan) at the end of the set-up and after the OLT's polls have rolled the ring and the recording
    for a_, b_ in MEO_SAME:
        if a_ in docs and b_ in docs:
            va, vb = verdict_of(docs[a_]), verdict_of(docs[b_])
            C.check(va == vb, "#592 same verdict %s / %s: %r != %r" % (a_, b_, va, vb))
    kb_once_check(R, C, a, work)
    return docs


def kb_once_check(R, C, a, work):
    """#658 F2 (W910): ONE knowledge base per process — diagnose.uc loads kb.uc only when a question needs it and never when
    the caller handed its own in (use_kb, rpcd's luci.gpon); counted through a kb.uc wrapper in a copy of the files"""
    lib = os.path.join(work, "kb_once_lib")
    shutil.rmtree(lib, ignore_errors=True)
    os.makedirs(lib)
    kb = a.lib if os.path.exists(os.path.join(a.lib, "kb.uc")) else os.path.join(NG, "src/kb")
    for f in os.listdir(a.lib):
        if f.endswith(".uc") and f != "kb.uc":
            shutil.copy(os.path.join(a.lib, f), os.path.join(lib, f))
    shutil.copy(os.path.join(kb, "kb.uc"), os.path.join(lib, "kb_real.uc"))
    shutil.copy(os.path.join(kb, "kb.json"), os.path.join(lib, "kb.json"))
    open(os.path.join(lib, "kb.uc"), "w").write(
        "global.KB_LOADS = (global.KB_LOADS ?? 0) + 1;\nreturn loadfile(sourcepath(0, true) + '/kb_real.uc')();\n")
    # (unknown_me: a vendor class — the diagnosis asks the knowledge base for its owner; all_good: since TASKS #672 the OLT's
    # maker is named from the knowledge base too (olt_of reads omci_ngd's identity only), so it loads once there as well)
    for name, mode, counts in (("unknown_me", "lazy", [0, 1, 1]), ("unknown_me", "handed", [1, 1, 1]),
                               ("all_good", "lazy", [0, 1, 1])):
        rc, out, err = R.run(os.path.join(HERE, "kb_once_driver.uc"), [os.path.join(work, "sc", name), mode],
                             extra_env={"OMCI_ASSIST_LIB": lib})
        try:
            d = json.loads(out)
        except ValueError:
            d = {"_raw": out[-300:], "_err": err[-600:]}
        got = [d.get("after_load"), d.get("after_run"), d.get("after_run2")]
        C.check(rc == 0 and got == counts and d.get("olt_vendor_name") == "Huawei" and d.get("error") is None,
                "kb once (%s, %s): kb.uc loads after loading / one run / two runs = %r (want %r), the OLT named %r (rc %d %s)" % (
                    name, mode, got, counts, d.get("olt_vendor_name"), rc, d.get("_err", "")))


def test_cli(R, C, a, work):
    r = os.path.join(work, "sc", "guard_off")
    rc, out, err = R.cli(root=r)
    C.check(rc == 0 and "[ ok ] Light" in out and "Switch the protection back on" in out and
            "omci_assist apply fw.guard_off" in out, "cli: text report (rc %d)" % rc)
    rc, out, err = R.cli("--json", root=r)
    try:
        d = json.loads(out)
        C.check(rc == 0 and [s["id"] for s in d["stages"]] == ["light", "registered", "omci", "service", "traffic"],
                "cli: --json is assist.json")
    except ValueError:
        C.check(False, "cli: --json parses")
    rc, out, err = R.cli("explain", "fw.guard_off", root=r)
    C.check(rc == 0 and "set gpon.onu.olt_fw_guard = 1" in out and "Safe (only this module)" in out, "cli: explain")
    rc, out, err = R.cli("explain", "no.such", root=r)
    C.check(rc == 1, "cli: explain of an unknown id rc 1 (got %d)" % rc)
    # TASKS #672: the Service Map is read from the file omcid writes (--service-map names another); the deleted model's
    # refresh (--no-refresh) is a usage error now
    rc, out, err = R.cli("--json", "--service-map", "/nonexistent/service_map.json", root=r)
    try:
        d = json.loads(out)
        C.check(rc == 0 and d["stages"][3]["code"] == "svc.unknown" and "service_map" in d["inputs"]["missing"],
                "cli: --service-map names the map; absent -> svc.unknown, the input listed missing (rc %d)" % rc)
    except (ValueError, KeyError, IndexError):
        C.check(False, "cli: --service-map: --json parses (rc %d %s)" % (rc, err[-300:]))
    rc, out, err = R.cli("--no-refresh", root=r)
    C.check(rc == 2 and "usage:" in err, "cli: --no-refresh (the deleted model's) is a usage error (rc %d)" % rc)
    # the r585 bench's report: what was blocked and when, the ring's messages although not read, no "recipe" before an OLT
    rc, out, err = R.cli(root=os.path.join(work, "sc", "fw_blocked_before_o5"))
    C.check(rc == 0 and "Recording: 5 message(s) held; not read (the module is not registered yet" in out and
            "Replacing the module's saved optical calibration — 28 minutes ago." in out and "recipe" not in out,
            "cli: before O5 the recording line counts the ring, the blocked writes say what and when (rc %d)" % rc)
    # TASKS #716 (Q24): a quiet finding is no numbered finding — it follows them under "For experts"
    rc, out, err = R.cli(root=os.path.join(work, "sc", "accepted"))
    C.check(rc == 0 and "\nFor experts:\n  - The module keeps 4 settings of the OLT as sent." in out and
            "] The module keeps" not in out,
            "cli: a quiet finding is listed For experts, not numbered (rc %d)" % rc)
    # r599: the refused answers, each with what it meant
    rc, out, err = R.cli(root=os.path.join(work, "sc", "r599_daniil_veip"))
    C.check(rc == 0 and "Refused answers: 4 (4 harmless), newest first" in out and
            "ME 84 #257 action 4 -> result 3: harmless — The module refused a filter for a port its services do not use" in out,
            "cli: the refused answers with their meaning (rc %d)" % rc)
    for bad in (["frobnicate"], ["apply"], ["--set"], ["apply", "x", "--set", "novalue"]):
        rc, out, err = R.cli(*bad, root=r)
        C.check(rc == 2 and "usage:" in err, "cli: usage error %r rc 2 (got %d)" % (bad, rc))


# ================================================================================================ robustness
def test_robust(R, C, a, work):
    """every leaf and list element (the first 3 of each list) of every input document replaced by junk of another type,
    and every whole document replaced by junk: the diagnosis must still return a document with 5 stages and NO `error`
    (the safety net of run() must never be what saved it). Deterministic (seeded); one ucode process."""
    import random
    rnd = random.Random(486)
    junk = [None, 0, -1, "x", [], {}, [None, 1, "s"], {"a": None}, 1.5, True]
    b0 = build("all_good")
    sc_live_service_ok(b0)                 # #503: the live documents and the GEM map carry structure to junk too
    keys = ("monitor", "sfp", "events", "ngd", "omci_stats", "service_map", "omcid", "trace", "live", "live_inv", "gem_map")

    def paths(o, p=()):
        if p:
            yield p
        if isinstance(o, dict):
            for k, v in o.items():
                yield from paths(v, p + (k,))
        elif isinstance(o, list):
            for i, v in enumerate(o[:3]):
                yield from paths(v, p + (i,))

    roots = {}
    n = 0
    # #592 (W768): a second base, the MEO line with omci_ngd's refusal tally partial (so the recording's completion runs too) —
    # its own seed, so the first base's junk stays exactly what it was (a shared seed moved every later key's samples)
    b1 = build("meo_partial")
    S(b1, "omci_stats")["refused"]["lost"] = 1
    rnd1 = random.Random(592)
    for k, bb, rr in [(k, b0, rnd) for k in keys] + [(k, b1, rnd1) for k in ("omci_stats", "trace")]:
        ps = list(paths(bb[k]))
        cases = [(p, j) for p in ps for j in rr.sample(junk, 2)] + [((), j) for j in junk]
        for p, j in cases:
            n += 1
            b = copy.deepcopy(bb)
            if p:
                o = b[k]
                for x in p[:-1]:
                    o = o[x]
                o[p[-1]] = j
            else:
                b[k] = j if j is not None else None
            r = os.path.join(work, "robust", "r%04d" % n)
            shutil.rmtree(r, ignore_errors=True)
            write_root(r, b)
            roots[r] = "%s %r = %r" % (k, p, j)
    # #512: the junk roots are independent — split over test_slots.width() driver processes (one when nested in a mutant run)
    runs = test_slots.pmap(lambda part: R.run(os.path.join(HERE, "diag_driver.uc"), part, timeout=900),
                           test_slots.chunks(list(roots), test_slots.width()), label="robust")
    bad_run = [x for x in runs if x[0] != 0]
    rc, err = (bad_run[0][0], bad_run[0][2]) if bad_run else (0, "")
    if not C.check(rc == 0, "robust: the driver ran over %d junk inputs (rc %d %s)" % (len(roots), rc, err.strip()[-500:])):
        return
    docs = {}
    for x in runs:
        docs.update(diag_docs(x[1]))
    bad = [roots[r] + ": " + str(d.get("error")) for r, d in docs.items() if "error" in d or len(d.get("stages", [])) != 5]
    C.check(len(docs) == len(roots), "robust: a document per junk input (%d/%d)" % (len(docs), len(roots)))
    C.check(not bad, "robust: no exception on %d junk inputs%s" % (len(roots), (": " + "; ".join(bad[:5])) if bad else ""))


# ================================================================================================ fix tests (sandbox)
# the sandbox's omcid stand-in (TASKS #672: the rules loader it ran is deleted): a process that lives as long as the harness, its
# pid named by omcid.json, so the Service Map reads as the running omcid's
FAKE_OMCID = r'''
import os, sys, time
open(os.path.join(sys.argv[1], "ngd.ready"), "w").write("1")
parent = os.getppid()
while os.getppid() == parent:          # the harness died (killed, timed out): leave with it — never an orphan (2026-09-30)
    time.sleep(0.2)
'''

RECORDER = """#!/bin/sh
echo "$0 $*" >> "%s/calls.log"
"""
# W1026: the sandbox's config_onu records its calls and hands `key_check` — THE option validator (gpon_keys.c gk_check), which
# fixes.uc's asks call — to OUR omng (as agent_test.py's fake config_onu does): the assistant is judged by the module's rules,
# never by a stand-in's
# W1189: gpon.onu.persona's names are the INSTALLED library's, which key_check learns from omcid (`omcid --persona-devices`, an
# exec qemu-user cannot redirect into the sandbox: the host's /usr/sbin/omcid). A sandbox with a library.json (library_names.sed,
# written beside it) hands the validator `auto` for a name that list holds — the one input the sandbox cannot provide; any other
# name reaches the validator as typed (and is refused: it knows no library here)
CONFIG_ONU = RECORDER + """if [ "$1" = keys ]; then
	exec "%s" -cpu 34Kf "%s" config_onu keys
fi
if [ "$1" = key_facts ]; then
	shift
	exec "%s" -cpu 34Kf "%s" config_onu key_facts "$@"
fi
if [ "$1" = key_check ]; then
	if [ -f "%s/library_names.sed" ]; then
		sed -f "%s/library_names.sed" | "%s" -cpu 34Kf "%s" config_onu key_check
		exit $?
	fi
	exec "%s" -cpu 34Kf "%s" config_onu key_check
fi
exit 0
"""
# #658 W910 (F10): the assistant reaches omcid, procd and omci_ngd over ubus — the IMAGE's ubusd per sandbox (in a user namespace:
# every peer reads as root, as on the unit) and fake_bus_srv.uc publishing fake_bus.uc's objects; the socket lives under a SHORT
# temporary root (a unix socket path is at most 107 bytes: the work dirs of the mutant runs are longer)
SANDBOX_BASES = []


def _sandbox_cleanup():
    for b in SANDBOX_BASES:
        shutil.rmtree(b, ignore_errors=True)


atexit.register(_sandbox_cleanup)


class Sandbox:
    def library(self):
        """W1189: omcid's device list (library.json) in the sandbox, and its names for the validator (CONFIG_ONU)"""
        lj = library_json()
        p = os.path.join(self.root, LIBRARY_REL)
        os.makedirs(os.path.dirname(p), exist_ok=True)
        json.dump(lj, open(p, "w"))
        open(os.path.join(self.root, "library_names.sed"), "w").write(
            "".join("s/^gpon\\.onu\\.persona=%s$/gpon.onu.persona=auto/\n" % d["name"] for d in lj["devices"]))
        return lj

    def journal(self, a):
        """THE NAMED EXCEPTION of this file's no-journal rule (Runner: OMNG_AGENT_LIB=/nonexistent/journal — every group here
        tests the assistant on a firmware without the journal, and group journal runs it in the agent test's own box): the
        LuCI page renders (luci_local_render.py, the REAL Connection scenarios) apply an identity fix THROUGH THE PAGE, page →
        rpcd → fixes.uc → journal, as on the unit, where the journal is installed. It gives this sandbox THIS tree's journal
        (src/agent/agent.uc) rooted at the sandbox (OMNG_AGENT_ROOT, which fixes.uc passes): the image's ucode and the given omng
        under qemu as host wrappers (fixes.uc and agent.uc start their children through the host's sh), the API switched off as
        shipped, a recorder for the service the journal starts (its revert timer never runs here), a flash unique ID for the
        journal's fingerprint. -> the environment fixes.uc's process needs (OMNG_AGENT_LIB, OMNG_AGENT_UCODE, OMNG_AGENT_SELF)"""
        r = self.root
        lib = os.path.join(r, "agentlib")
        os.makedirs(lib, exist_ok=True)
        shutil.copy(os.path.join(NG, "src/agent/agent.uc"), os.path.join(lib, "agent.uc"))
        # W1334 part R5: THIS tree's journal reads the option table (and procd) through THIS tree's omng (`config_onu key_facts`,
        # `service_state`): the two ship together, so the journal's omng and the sandbox's config_onu are this tree's build — an
        # image built before them has no such verb, and the journal refuses a try whose facts it cannot read (fail closed)
        om = os.path.join(NG, "build/mips/omng")
        if not os.access(om, os.X_OK):
            raise RuntimeError("BROKEN PROBE: Sandbox.journal needs this tree's MIPS omng (%s): make -C omci-utils-ng build/mips/omng" % om)
        open(os.path.join(r, "usr/sbin/config_onu"), "w").write(CONFIG_ONU % (r, QEMU, om, QEMU, om, r, r, QEMU, om, QEMU, om))
        q = "%s -cpu 34Kf -L %s %s" % (QEMU, a.rootfs, " ".join(qemu_target.args(a.rootfs)))
        files = (("agentlib/ucode", "#!/bin/sh\nexec %s %s/usr/bin/ucode -L %s/usr/lib/ucode \"$@\"\n" % (q, a.rootfs, a.rootfs), 0o755),
                 ("agentlib/omng", "#!/bin/sh\nexec %s %s \"$@\"\n" % (q, om), 0o755),
                 ("etc/init.d/omci_agent", "#!/bin/sh\necho \"init $*\" >> %s/calls.log\n" % r, 0o755),
                 ("etc/config/omci_agent", "config agent 'main'\n\toption enabled '0'\n", 0o644),
                 ("sys/kernel/debug/spi-falcon/flash_health/unique_id", "0123456789abcdef0123456789abcdef\n", 0o644))
        for rel, text, mode in files:
            p = os.path.join(r, rel)
            os.makedirs(os.path.dirname(p), exist_ok=True)
            open(p, "w").write(text)
            os.chmod(p, mode)
        return {"OMNG_AGENT_LIB": lib, "OMNG_AGENT_UCODE": os.path.join(lib, "ucode"), "OMNG_AGENT_SELF": os.path.join(lib, "omng")}

    def __init__(self, work, a, scenario):
        base = tempfile.mkdtemp(prefix="as.", dir="/tmp")
        SANDBOX_BASES.append(base)
        self.root = os.path.join(base, scenario)
        b = build(scenario)
        write_root(self.root, b)
        r = self.root
        for d in ("bin", "usr/bin", "tmp"):
            os.makedirs(os.path.join(r, d), exist_ok=True)
        for rec, text in (("usr/bin/logger", RECORDER % r),
                          ("usr/sbin/config_onu", CONFIG_ONU % (r, QEMU, a.omng, QEMU, a.omng, r, r, QEMU, a.omng, QEMU, a.omng))):
            p = os.path.join(r, rec)
            open(p, "w").write(text)
            os.chmod(p, 0o755)
        self.ngd = subprocess.Popen([sys.executable, "-c", FAKE_OMCID, r])
        for _ in range(200):
            if os.path.exists(os.path.join(r, "ngd.ready")):
                break
            time.sleep(0.05)
        self.bus_start(a)
        # the fake is OUR omcid: its cmdline, and omcid.json naming its pid (the OLT not known yet: olt())
        os.makedirs(os.path.join(r, "proc", str(self.ngd.pid)), exist_ok=True)
        open(os.path.join(r, "proc", str(self.ngd.pid), "cmdline"), "w").write("/usr/sbin/omcid\0")
        if b.get("omcid") is not None:
            self.olt(None)

    def bus_start(self, a):
        """the image's ubusd at <root>/var/run/ubus/ubus.sock and fake_bus_srv.uc's omcid / service / omci_ngd objects on it"""
        r = self.root
        os.makedirs(os.path.join(r, "var/run/ubus"), exist_ok=True)
        os.makedirs(os.path.join(r, "fake_bus"), exist_ok=True)
        self.sock = os.path.join(r, "var/run/ubus/ubus.sock")
        env = dict(os.environ, QEMU_CPU="34Kf")
        self.ubusd = subprocess.Popen(["unshare", "-r", QEMU, "-L", a.rootfs] + qemu_target.args(a.rootfs) + [os.path.join(a.rootfs, "sbin/ubusd"), "-s", self.sock],
                                      env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        if not wait_ubusd(self.sock, proc=self.ubusd, timeout=15):
            raise RuntimeError("BROKEN PROBE: the sandbox's ubusd does not answer (exit %s)" % self.ubusd.poll())
        self.srv = subprocess.Popen([QEMU, "-L", a.rootfs] + qemu_target.args(a.rootfs) + [os.path.join(a.rootfs, "usr/bin/ucode"), "-L",
                                     os.path.join(a.rootfs, "usr/lib/ucode"), os.path.join(HERE, "fake_bus_srv.uc"), r, self.sock],
                                    env=env, stdout=subprocess.DEVNULL, stderr=open(os.path.join(r, "fake_bus/srv.err"), "w"))
        for _ in range(600):
            if os.path.exists(os.path.join(r, "fake_bus/ready")) or self.srv.poll() is not None:
                break
            time.sleep(0.05)
        if not os.path.exists(os.path.join(r, "fake_bus/ready")):
            raise RuntimeError("BROKEN PROBE: the sandbox's ubus objects did not start: %s" %
                               open(os.path.join(r, "fake_bus/srv.err")).read()[-500:])

    def olt(self, vendor_hex):
        """omcid.json naming the stand-in's pid (the Service Map is stale when omcid.json's pid is dead; its `olt` is not read
        since TASKS #672 — the OLT is omci_ngd's)"""
        os.makedirs(os.path.join(self.root, "var/run/omci-ng"), exist_ok=True)
        # the scenario's own omcid section (write_root's document) is kept: only the pid and `olt` are the stand-in's
        # (TASKS #687: the persona scenario's persona.json `persona` reached the CLI tests but not the page renders)
        p = os.path.join(self.root, "var/run/omci-ng/omcid.json")
        try:
            sec = json.load(open(p)).get("omcid") or {}
        except (OSError, ValueError):
            sec = {}
        sec["olt"] = {"known": vendor_hex is not None, "vendor_id": vendor_hex, "equipment_id": None,
                      "version": None, "set_mono_ms": 1 if vendor_hex else None}
        json.dump({"schema": "omci-ng/1", "tool": "omcid", "pid": self.ngd.pid, "omcid": sec}, open(p, "w"))
        pp = os.path.join(self.root, "var/run/omci-ng/persona.json")   # W1408: the scenario's identity document, the same pid
        try:
            pd = json.load(open(pp))
        except (OSError, ValueError):
            pd = None
        if isinstance(pd, dict):
            pd["pid"] = self.ngd.pid
            json.dump(pd, open(pp, "w"))

    def close(self):
        for p in (self.srv, self.ubusd, self.ngd):
            p.kill()
            p.wait()

    def calls(self):
        p = os.path.join(self.root, "calls.log")
        return open(p).read() if os.path.exists(p) else ""

    def gpon(self):
        """/etc/config/gpon as {option: value} (what undo must restore exactly)"""
        out = {}
        for l in open(os.path.join(self.root, "etc/config/gpon")).read().splitlines():
            m = re.match(r"\s*option\s+(\S+)\s+'(.*)'$", l)
            if m:
                out[m.group(1)] = m.group(2)
        return out

    def state(self):
        p = os.path.join(self.root, "etc/omci-ng/assistant.state")
        return json.load(open(p)) if os.path.exists(p) else None

    def line(self, ploam, los):
        """the monitor's document says PLOAM state `ploam`, LOS `los` (the attempt rule reads it: fixes.uc line_state)"""
        p = os.path.join(self.root, "var/run/omci-ng/monitor.json")
        d = json.load(open(p))
        d["monitor"]["ploam"]["state"] = ploam
        d["monitor"].setdefault("optic", {})["los"] = los
        json.dump(d, open(p, "w"))

    def attempts(self, times, outcome=None):
        """the ledger's attempts at these wall-clock times (outcome: stored on each — accepted / refused —, else none: judged)"""
        self.ledger([dict({"time_s": t, "id": "x", "what": "apply"}, **({"outcome": outcome} if outcome else {})) for t in times])

    def ledger(self, records):
        st = self.state() or {"version": 1, "fixes": {}, "attempts": []}
        st["attempts"] = records
        os.makedirs(os.path.join(self.root, "etc/omci-ng"), exist_ok=True)
        json.dump(st, open(os.path.join(self.root, "etc/omci-ng/assistant.state"), "w"))

    def uptime(self, s):
        """the sandbox's monotonic clock (/proc/uptime, s): the attempt rule's ages and the line record's now"""
        open(os.path.join(self.root, "proc/uptime"), "w").write("%d.00 20000.00\n" % s)

    def timeline(self, entries):
        """omci_ngd's PLOAM timeline (events.json, newest first as omci_ngd writes it): [(t_s, state, previous), ...]"""
        p = os.path.join(self.root, "var/run/omci-ng/events.json")
        d = json.load(open(p))
        d["ngd_events"]["timeline"] = [{"mono_ms": int(t * 1000), "state": st, "previous": pv, "source": "event"}
                                       for t, st, pv in sorted(entries, key=lambda x: -x[0])]
        json.dump(d, open(p, "w"))

    def ploam(self, entries):
        """omci_ngd's PLOAM ring (events.json `ploam`, newest first): [(t_s, dir, name, onu_id), ...] (a Password: dir us)"""
        p = os.path.join(self.root, "var/run/omci-ng/events.json")
        d = json.load(open(p))
        if not hasattr(self, "ploam_base"):          # (the scenario's own ring stays: the diagnosis reads it)
            self.ploam_base = d["ngd_events"].get("ploam") or []
        d["ngd_events"]["ploam"] = sorted([pl(int(t * 1000), dr, 0, name, onu, "") for t, dr, name, onu in entries] + self.ploam_base,
                                          key=lambda e: -e["mono_ms"])
        json.dump(d, open(p, "w"))

    def loid_verdict(self, status, last_s):
        """omcid's olt_requests.json with the OLT's LOID verdict (logical_id_check, TASKS #656)"""
        json.dump(env("olt_requests", PID_OMCID, {"logical_id_check": {"status": status, "n": 1, "first_s": last_s, "last_s": last_s}}),
                  open(os.path.join(self.root, "var/run/omci-ng/olt_requests.json"), "w"))

    def omci_last(self, last_s):
        """omcid's omci_stats.json with its last downstream OMCI message at last_s (CLOCK_MONOTONIC s)"""
        json.dump(env("omci_stats", PID_OMCID, {"page": {}, "down": {"messages": 10, "last_s": last_s},
                                                  "up": {"messages": 10, "last_s": last_s}}),
                  open(os.path.join(self.root, "var/run/omci-ng/omci_stats.json"), "w"))


RESULT_CODES = set()
# W_sn_same (2026-10-15): EVERY refusal the assistant hands back carries a non-empty English `error` (CODES.md §6) — the page
# has nothing else to show ("The change was not made: unknown error"). Every result the tests see is noted here; each group
# that changes things ends with refusal_runtime_check (the run-time half of group `refusals`, which reads the sources)
REFUSALS_SEEN = []           # (what, code) of every result with ok other than true
REFUSAL_VIOLATIONS = []      # (what, result) of those without a non-empty string error


def note_result(what, r):
    if not isinstance(r, dict) or "ok" not in r or r.get("ok") is True:
        return
    REFUSALS_SEEN.append((what, r.get("code")))
    e = r.get("error")
    if not (isinstance(e, str) and e.strip()):
        REFUSAL_VIOLATIONS.append((what, r))


def refusal_mark():
    return (len(REFUSALS_SEEN), len(REFUSAL_VIOLATIONS))


def refusal_runtime_check(C, label, since):
    """the refusals noted since <since> (a group's own) all carry an error; at least one was seen (else vacuous)"""
    seen, bad = REFUSALS_SEEN[since[0]:], REFUSAL_VIOLATIONS[since[1]:]
    C.check(len(seen) > 0, "%s refusals: the group saw refusals to check (%d)" % (label, len(seen)))
    C.check(not bad, "%s refusals: every refusal carries a non-empty error (%d of %d without: %s)" % (
        label, len(bad), len(seen), "; ".join("%s -> %s" % (w, json.dumps(r)[:200]) for w, r in bad[:4])))


def jcli(R, sb, *args):
    rc, out, err = R.cli(*(list(args) + ["--json"]), root=sb.root, env=getattr(sb, "env", None))
    try:
        r = json.loads(out)
    except ValueError:
        return rc, {"_raw": out, "_err": err}, err
    if isinstance(r, dict) and r.get("code"):
        RESULT_CODES.add(r["code"])
    note_result(" ".join(args), r)
    return rc, r, err


def test_fixes(R, C, a, work):
    mark = refusal_mark()
    # ---- UCI round trip: fw.guard_off (tier 0: gpon.onu.olt_fw_guard back to 1). TASKS #672: every fix is a setting change
    sb = Sandbox(work, a, "guard_off")
    try:
        before = sb.gpon()
        rc, r, err = jcli(R, sb, "apply", "fw.guard_off")
        C.check(rc == 0 and r.get("code") == "applied", "uci: apply rc %d %r" % (rc, r))
        C.check(sb.gpon().get("olt_fw_guard") == "1", "uci: olt_fw_guard written")
        C.check('call service event {"type":"config.change","data":{"package":"gpon"}}' in sb.calls(),
                "uci: config.change announced like rpcd's uci apply")
        st_ = sb.state()
        C.check(st_ and st_["fixes"]["fw.guard_off"]["uci"] == [["gpon", "onu", "olt_fw_guard", "0", "1"]],
                "uci: previous value recorded")
        sp = os.path.join(sb.root, "etc/omci-ng/assistant.state")
        C.check(os.path.exists(sp) and stat.S_IMODE(os.stat(sp).st_mode) == 0o600, "uci: state 0600")
        rc, d, err = R.cli("--json", root=sb.root)
        d = json.loads(d) if rc == 0 else {}
        C.check([x["id"] for x in d.get("applied_fixes", [])] == ["fw.guard_off"] and not fid(d, "fw.guard_off"),
                "uci: the finding is gone, the fix is listed as applied")
        rc, r, err = jcli(R, sb, "apply", "fw.guard_off")
        C.check(rc == 1 and r.get("code") in ("already-applied", "unknown-id"), "uci: second apply refused (%r)" % r.get("code"))
        # the user changes the option by hand: undo refuses, --force restores
        g = open(os.path.join(sb.root, "etc/config/gpon")).read().replace("option olt_fw_guard '1'", "option olt_fw_guard '2'")
        open(os.path.join(sb.root, "etc/config/gpon"), "w").write(g)
        rc, r, err = jcli(R, sb, "undo", "fw.guard_off")
        C.check(rc == 1 and r.get("code") == "changed-since", "uci: undo after a hand change refused (%r)" % r.get("code"))
        rc, r, err = jcli(R, sb, "undo", "fw.guard_off", "--force")
        C.check(rc == 0 and r.get("code") == "undone", "uci: undo --force")
        C.check(sb.gpon() == before, "uci: undo restores every option exactly (%r)" % sb.gpon())
        C.check(sb.state()["fixes"] == {}, "uci: record removed")
        rc, r, err = jcli(R, sb, "undo", "fw.guard_off")
        C.check(rc == 1 and r.get("code") == "not-applied", "uci: undo of nothing refused")
        rc, r, err = jcli(R, sb, "apply", "no.such.finding")
        C.check(rc == 1 and r.get("code") == "unknown-id", "apply: unknown id refused")
        rc, r, err = jcli(R, sb, "apply", "../../etc/passwd")
        C.check(rc == 1 and r.get("code") == "bad-id", "apply: a path is not an id")
        # TASKS #672: a state file holding a record of an assistant RULES file (the deleted rules language) is history
        st = sb.state() or {"version": 1, "fixes": {}, "attempts": []}
        st["fixes"]["me.unknown_class_350"] = {"code": "me.unknown_class", "kind": "rules", "tier": 1, "time_s": 1,
                                               "rules_file": "60-assistant-me.unknown_class_350.rules"}
        json.dump(st, open(sp, "w"))
        rc, d, err = R.cli("--json", root=sb.root)
        d = json.loads(d) if rc == 0 else {}
        C.check(rc == 0 and d.get("applied_fixes") == [], "state: a record of an assistant rules file is not counted (%r)" %
                d.get("applied_fixes"))
    finally:
        sb.close()
    # ---- tier 2: the attempt counter, values, credentials
    sb = Sandbox(work, a, "serial_unknown")
    try:
        before = sb.gpon()
        rc, r, err = jcli(R, sb, "apply", "id.serial")
        C.check(rc == 1 and r.get("code") == "needs-values", "ask: no value refused")
        rc, r, err = jcli(R, sb, "apply", "id.serial", "--set", "nSerial=HWTC12")
        C.check(rc == 1 and r.get("code") == "bad-value" and sb.gpon() == before and sb.state() is None, "ask: bad value refused, nothing written")
        C.check(r.get("option") == "nSerial" and str(r.get("error", "")).startswith("gpon.onu.nSerial: "),
                "ask: the refusal is the option validator's own (config_onu key_check) (%r)" % r)
        # W1026: an option validator that cannot run refuses the ask — never waves the value through
        cop = os.path.join(sb.root, "usr/sbin/config_onu")
        keep = open(cop).read()
        open(cop, "w").write("#!/bin/sh\nexit 3\n")
        rc, r, err = jcli(R, sb, "apply", "id.serial", "--set", "nSerial=HWTC1234ABCD")
        open(cop, "w").write(keep)
        C.check(rc == 1 and r.get("code") == "internal" and "option validator" in str(r.get("error")) and sb.gpon() == before and
                sb.state() is None, "ask: the option validator not running refuses, nothing written (%r)" % r)
        rc, r, err = jcli(R, sb, "apply", "id.serial", "--set", "nSerial=HWTC1234ABCD")
        C.check(rc == 0 and r.get("code") == "applied" and not r.get("warning") and r.get("attempts_24h") == 1,
                "tier2: 1st attempt, no warning (%r)" % r)
        C.check(sb.gpon().get("nSerial") == "HWTC1234ABCD", "tier2: value written")
        rc, r, err = jcli(R, sb, "undo", "id.serial")
        st = sb.state() or {}
        C.check(rc == 0 and not r.get("warning") and sb.gpon() == before and [x["what"] for x in st.get("attempts", [])] == ["apply", "undo"],
                "tier2: the owner's undo is counted, never held back by the cool-down, restored (%r)" % r)
        rc, r, err = jcli(R, sb, "apply", "id.serial", "--set", "nSerial=HWTC1234ABCD")
        C.check(rc == 1 and r.get("code") == "attempt-limit" and r.get("limit") == "cooldown" and r.get("retry_in_s") == 600 and
                "wait 600 s" in str(r.get("error")) and sb.gpon() == before,
                "tier2: the next fix waits for the previous re-registration's outcome — the cool-down (%r)" % r)
        rc, r, err = jcli(R, sb, "apply", "id.serial", "--set", "nSerial=HWTC1234ABCD", "--i-understand")
        C.check(rc == 0 and "acknowledged" in str(r.get("warning")), "tier2: --i-understand goes ahead with a warning (%r)" % r.get("warning"))
        jcli(R, sb, "undo", "id.serial")
        now = int(time.time())
        sb.attempts([now - 2 * 86400, now - 90000], "refused")   # older than 24 h: not counted
        rc, r, err = jcli(R, sb, "apply", "id.serial", "--set", "nSerial=HWTC1234ABCD")
        C.check(rc == 0 and not r.get("warning"), "tier2: attempts older than 24 h do not count")
        jcli(R, sb, "undo", "id.serial", "--force")
        sb.attempts([now + 5 * 86400, now - 100], "refused")     # a future time (clock jumped back) counts
        rc, r, err = jcli(R, sb, "apply", "id.serial", "--set", "nSerial=HWTC1234ABCD")
        C.check(rc == 1 and r.get("code") == "attempt-limit" and r.get("limit") == "refused",
                "tier2: an attempt dated in the future counts (%r)" % r)
    finally:
        sb.close()
    # W1024 (W1022 41): THE attempt rule (fixes.uc line_state / olt_sees / attempt_apply / attempt_undo, the agent API's too) —
    # a re-registration the OLT cannot see (O1: nothing goes upstream) is not counted; an apply made in O1 is counted at its undo
    # when the line came back. (The diagnosis reads the PLOAM state from omci_ngd's events first, the rule the monitor's: the
    # scenario keeps its finding while the monitor says O1.)
    sb = Sandbox(work, a, "serial_unknown")
    try:
        sb.line(1, False)
        rc, r, err = jcli(R, sb, "apply", "id.serial", "--set", "nSerial=HWTC1234ABCD")
        st = sb.state() or {}
        C.check(rc == 0 and r.get("code") == "applied" and r.get("attempts_24h") == 0 and st.get("attempts") == [] and
                st.get("fixes", {}).get("id.serial", {}).get("apply_uncounted") is True,
                "attempt rule: a tier-2 apply in O1 is not counted, its record marked (%r, %r)" % (r, st))
        sb.line(3, False)
        rc, r, err = jcli(R, sb, "undo", "id.serial")
        st = sb.state() or {}
        C.check(rc == 0 and [x["what"] for x in st.get("attempts", [])] == ["apply", "undo"],
                "attempt rule: its undo with the line back counts the deferred apply and the undo (%r)" % st.get("attempts"))
        sb.attempts([])
        rc, r, err = jcli(R, sb, "apply", "id.serial", "--set", "nSerial=HWTC1234ABCD")
        sb.line(1, True)
        rc, r, err = jcli(R, sb, "undo", "id.serial")
        st = sb.state() or {}
        C.check(rc == 0 and [x["what"] for x in st.get("attempts", [])] == ["apply"] and not r.get("warning"),
                "attempt rule: applied in O3 (counted), undone in O1 (not counted, no warning) (%r)" % st.get("attempts"))
    finally:
        sb.close()
    # TASKS #679 (W1050): THE attempt rule's verdicts — fixes.uc attempt_outcome / attempt_gate, the agent API's too. Accepted
    # (O5 held 60 s with the OLT's OMCI in it): 4 free, the 5th needs i_understand; refused (a fall to O2 / O7 before that): the
    # one that could be the 2nd warns, the 3rd needs it; pending counts as accepted, unknown (no verdict after 10 min) as refused;
    # the cool-down holds an automated attempt until the previous one's outcome is accepted or 10 min passed. The list reaches
    # omci_assist --json (the logger's assist.json)
    sb = Sandbox(work, a, "serial_unknown")
    try:
        now = int(time.time())
        T = NOW * 1000

        def rec(age_s, outcome=None, rid="x", what="apply", boot=""):
            r = {"time_s": now - age_s, "id": rid, "what": what, "up_ms": T - age_s * 1000, "boot": boot}
            if outcome:
                r["outcome"] = outcome
            return r

        def go(*extra):
            # the identity fix the diagnosis offers now (a rejection in the PLOAM ring moves it from id.serial to id.password /
            # id.loid): every one is a tier-2 attempt under the same rule
            for fid_, val in (("id.serial", "nSerial=HWTC1234ABCD"), ("id.password", "ploam_password=SYNTPW1"),
                              ("id.loid", "omci_lpwd=Pw123")):
                rc_, r_, e_ = jcli(R, sb, "apply", fid_, "--set", val, *extra)
                if r_.get("code") != "unknown-id":
                    break
            if rc_ == 0:
                jcli(R, sb, "undo", fid_, "--force")
            return rc_, r_
        sb.ledger([rec(5000 + i, "accepted") for i in range(3)])
        rc, r = go()
        C.check(rc == 0 and r.get("code") == "applied" and not r.get("warning"), "rule: 3 accepted in 24 h -> the 4th is free (%r)" % r)
        sb.ledger([rec(5000 + i, "accepted") for i in range(4)])
        rc, r = go()
        C.check(rc == 1 and r.get("code") == "attempt-limit" and r.get("limit") == "accepted" and "--i-understand" in str(r.get("error")),
                "rule: 4 accepted -> the 5th needs the acknowledgement (%r)" % r)
        sb.ledger([rec(5000 + i, "accepted") for i in range(4)])
        rc, r = go("--i-understand")
        C.check(rc == 0 and "acknowledged" in str(r.get("warning")), "rule: the 5th with --i-understand goes ahead, warned (%r)" % r)
        sb.ledger([rec(5000, "refused")])
        rc, r = go()
        C.check(rc == 0 and "refused 1 re-registration" in str(r.get("warning")), "rule: 1 refused -> applied with the warning (%r)" % r)
        sb.ledger([rec(5001, "refused"), rec(5000, "refused")])
        rc, r = go()
        C.check(rc == 1 and r.get("limit") == "refused" and "refused 2 re-registrations" in str(r.get("error")),
                "rule: 2 refused -> the 3rd needs the acknowledgement (%r)" % r)
        sb.ledger([rec(5001, "refused"), rec(5000, "accepted"), rec(4999, "accepted"), rec(4998, "accepted")])
        rc, r = go()
        C.check(rc == 0, "rule: accepted and refused are counted apart (1 refused + 3 accepted = free) (%r)" % r)
        sb.ledger([dict(rec(700), boot=None), dict(rec(650), boot=None)])
        rc, r = go()
        C.check(rc == 0 and not r.get("warning"), "rule: 2 attempts with no verdict after 10 min are unknown — not refused (%r)" % r)
        sb.ledger([dict(rec(700 + i), boot=None) for i in range(4)])
        rc, r = go()
        C.check(rc == 1 and r.get("limit") == "accepted", "rule: unknown ones count with the accepted (4 -> the 5th needs it) (%r)" % r)
        # the verdict from the line's record: the module's own leave, O2..O4, an O5 held 60 s with the OLT's OMCI in it
        A = NOW - 300
        sb.ledger([rec(300)])
        sb.timeline([(A + 0.5, 2, 3), (A + 1, 1, 5), (A + 3, 2, 1), (A + 10, 3, 2), (A + 10.1, 4, 3), (A + 10.4, 5, 4)])
        sb.ploam([(A + 0.4, "us", "Password", 7), (A + 0.5, "ds", "Deactivate_ONU-ID", 7)])   # (the old session's, before the leave)
        sb.omci_last(NOW - 5)
        rc, r = go()
        st = sb.state() or {}
        C.check(rc == 0 and st.get("attempts", [{}])[0].get("outcome") == "accepted",
                "rule: O5 held with OMCI after the module's own leave = accepted, stored (a rejection before the leave is the old session's) (%r %r)" %
                (r, st.get("attempts")))
        # CTC-shaped (DATA: 2026-10-24_daniil_friend_cn — Request_Password, our Password, Deactivate_ONU-ID 80 ms later): refused
        sb.ledger([rec(300)])
        sb.timeline([(A + 1, 1, 5), (A + 3, 2, 1), (A + 10, 3, 2), (A + 10.1, 4, 3), (A + 10.4, 5, 4), (A + 12, 2, 5)])
        sb.ploam([(A + 11.0, "ds", "Request_Password", 7), (A + 11.01, "us", "Password", 7), (A + 11.09, "ds", "Deactivate_ONU-ID", 7)])
        sb.omci_last(A + 11)                                     # (the OLT's OMCI inside that short O5: not held, so not accepted)
        rc, r = go()
        st = sb.state() or {}
        C.check(rc == 1 and r.get("limit") == "cooldown" and r.get("retry_in_s") == 300 and
                "outcome" not in st.get("attempts", [{}])[0],
                "rule: CTC-shaped, 300 s in — a rejection decides nothing before the window ends (pending; the cool-down) (%r %r)" %
                (r, st.get("attempts")))
        # the same fall with NO Password exchange before the Deactivate: not a rejection of the credential — pending
        sb.ledger([rec(300)])
        sb.ploam([(A + 11.09, "ds", "Deactivate_ONU-ID", 7)])
        rc, r = go()
        C.check(rc == 1 and r.get("limit") == "cooldown" and "outcome" not in (sb.state() or {}).get("attempts", [{}])[0],
                "rule: a Deactivate with no Password before it = not a rejection (pending, the cool-down) (%r)" % r)
        B = NOW - 700
        sb.ledger([rec(700)])
        sb.timeline([(B + 1, 1, 5), (B + 3, 2, 1), (B + 10, 3, 2), (B + 10.1, 4, 3), (B + 10.4, 5, 4), (B + 12, 2, 5)])
        sb.ploam([(B + 11.0, "us", "Password", 7), (B + 11.1, "ds", "Deactivate_ONU-ID", 7)])
        rc, r = go()
        C.check(rc == 0 and "refused 1" in str(r.get("warning")), "rule: 10 min after a refused one: applied, warned (%r)" % r)
        # Nokia-shaped (DATA: ISSUE_MEO_NOKIA_REJOIN.md F1 — a CORRECT password rejected in 3 discovery windows of 120.8 s, each
        # Request_Password -> Password -> Deactivate_ONU-ID 1.4 s later), then admitted: O5 held with OMCI = accepted
        def windows(base, n_rej, admit):
            tl, pr = [(base + 1, 1, 5), (base + 3, 2, 1)], []
            for k in range(n_rej):
                w = base + 121 * (k + 1)
                tl += [(w, 3, 2), (w + 0.1, 4, 3), (w + 0.3, 5, 4), (w + 1.7, 2, 5)]
                pr += [(w + 0.5, "ds", "Request_Password", 7), (w + 0.51, "us", "Password", 7), (w + 1.6, "ds", "Deactivate_ONU-ID", 7)]
            if admit:
                w = base + 121 * (n_rej + 1)
                tl += [(w, 3, 2), (w + 0.1, 4, 3), (w + 0.3, 5, 4)]
            sb.timeline(tl)
            sb.ploam(pr)
        N = NOW - 560
        sb.ledger([rec(560)])
        windows(N, 3, True)
        sb.omci_last(NOW - 5)
        rc, r = go()
        C.check(rc == 0 and (sb.state() or {}).get("attempts", [{}])[0].get("outcome") == "accepted" and not r.get("warning"),
                "rule: Nokia-shaped, correct — 3 rejected windows, then O5 held with OMCI = accepted, no warning (%r %r)" %
                (r, (sb.state() or {}).get("attempts")))
        # the same OLT with a WRONG password: rejected in every window, never admitted — refused once the window ended
        W = NOW - 700
        sb.ledger([rec(700)])
        windows(W, 4, False)
        rc, r = go()
        C.check(rc == 0 and (sb.state() or {}).get("attempts", [{}])[0].get("outcome") == "refused" and "refused 1" in str(r.get("warning")),
                "rule: Nokia-shaped, wrong — rejected in 4 windows, never admitted = refused at the window's end (%r %r)" %
                (r, (sb.state() or {}).get("attempts")))
        # the window ended with no acceptance and NO real rejection = unknown (no warning): the ranging timer's falls, a Deactivate
        # with no Password before it, and a rejection before the module's own leave (the old session's)
        sb.ledger([rec(700)])
        sb.timeline([(B + 0.6, 2, 5), (B + 1, 1, 2), (B + 3, 2, 1), (B + 121, 3, 2), (B + 132, 2, 3), (B + 242, 3, 2), (B + 253, 2, 3)])
        sb.ploam([(B + 0.5, "us", "Password", 7), (B + 0.55, "ds", "Deactivate_ONU-ID", 7), (B + 131, "ds", "Deactivate_ONU-ID", 7)])
        sb.omci_last(B - 5)
        rc, r = go()
        C.check(rc == 0 and not r.get("warning") and "outcome" not in (sb.state() or {}).get("attempts", [{}])[0],
                "rule: window ended, not admitted, no real rejection after the leave = unknown, not refused (%r %r)" %
                (r, (sb.state() or {}).get("attempts")))
        # a refused verdict already stored (the agent's timer) holds the next automated attempt for the rest of its 10 min
        sb.ledger([rec(300, "refused")])
        rc, r = go()
        C.check(rc == 1 and r.get("limit") == "cooldown" and r.get("retry_in_s") == 300,
                "rule: a stored refusal 300 s old: the next automated attempt still waits 300 s (%r)" % r)
        # the OLT's LOID verdict (2 / 3 / 4) and O7 are rejections
        sb.ledger([rec(700)])
        sb.timeline([(B + 1, 1, 5), (B + 3, 2, 1), (B + 10, 3, 2), (B + 10.1, 4, 3), (B + 10.4, 5, 4)])
        sb.ploam([])
        sb.loid_verdict(3, B + 20)
        sb.omci_last(B + 5)                                      # (no OMCI in the O5: not accepted)
        rc, r = go()
        C.check(rc == 0 and (sb.state() or {}).get("attempts", [{}])[0].get("outcome") == "refused",
                "rule: the OLT's LOID verdict 3 after the attempt = refused (%r)" % (sb.state() or {}).get("attempts"))
        os.unlink(os.path.join(sb.root, "var/run/omci-ng/olt_requests.json"))
        sb.ledger([rec(700)])
        sb.timeline([(B + 1, 1, 5), (B + 3, 2, 1), (B + 10, 3, 2), (B + 11, 7, 3)])
        rc, r = go()
        C.check(rc == 0 and (sb.state() or {}).get("attempts", [{}])[0].get("outcome") == "refused",
                "rule: O7 after the attempt = refused (%r)" % (sb.state() or {}).get("attempts"))
        sb.ledger([rec(300)])
        sb.timeline([(A + 1, 1, 5), (A + 3, 2, 1), (A + 10, 3, 2), (A + 10.1, 4, 3), (A + 10.4, 5, 4)])
        sb.omci_last(A - 1)
        rc, r = go()
        C.check(rc == 1 and r.get("limit") == "cooldown" and r.get("retry_in_s") == 300,
                "rule: O5 held without the OLT's OMCI = no verdict yet -> the cool-down, 300 s left (%r)" % r)
        sb.uptime(NOW + 301)
        sb.ledger([rec(300)])
        rc, r = go()
        C.check(rc == 0 and not r.get("warning"), "rule: no verdict after 10 min = unknown (its own state, no refused warning); the "
                "cool-down is over (%r)" % r)
        sb.uptime(NOW)
        sb.timeline([(A + 1, 1, 5), (A + 3, 2, 1), (A + 10, 3, 2), (A + 10.1, 4, 3), (A + 10.4, 5, 4)])
        sb.omci_last(NOW - 5)
        sb.ledger([rec(300, rid="agent:E7"), rec(100, rid="agent:E7", what="undo")])
        rc, d, err = R.cli("--json", root=sb.root)
        at = (json.loads(d) if rc == 0 else {}).get("attempts")
        C.check(isinstance(at, list) and [(x.get("by"), x.get("what"), x.get("outcome")) for x in at] ==
                [("agent", "apply", "accepted"), ("agent", "undo", "pending")] and at[0].get("age_s") == 300,
                "rule: omci_assist --json lists every attempt with its outcome, oldest first (the logger's assist.json) (%r)" % at)
        # the logger packs it through the stripper (tool assist): the list is diagnostic, kept without consent, and valid
        sys.path.insert(0, os.path.join(NG, "src/common"))
        import status_check as sc
        doc = json.loads(d) if rc == 0 else {}
        bad_ = [e for e in sc.validate_doc(doc, "assist") if "attempts" in e]
        C.check(sc.strip_personal(doc, "assist", False).get("attempts") == at and not bad_,
                "rule: the attempt list survives the no-consent strip whole and fits the schema (%r)" % bad_)
    finally:
        sb.close()
    # TASKS #605 (W872): reg.power_stepping — one click sets gpon.onu.sn_power_cycling (live: config_onu's knob, on the
    # config.change event the apply announces), counts NO attempt (no identity reaches the provider), undo removes the option;
    # with the switch on the finding offers nothing, so a second apply is refused
    sb = Sandbox(work, a, "serial_unknown")
    try:
        before = sb.gpon()
        rc, r, err = jcli(R, sb, "apply", "reg.power_stepping")
        C.check(rc == 0 and r.get("code") == "applied" and r.get("attempts_24h") == 0 and not r.get("warning") and
                r.get("effect") == "live" and sb.gpon().get("sn_power_cycling") == "1",
                "power stepping: applied, the switch on, no attempt counted (%r)" % r)
        C.check("config.change" in sb.calls(), "power stepping: the change is announced (config_onu applies it live)")
        rc, r, err = jcli(R, sb, "apply", "reg.power_stepping")
        C.check(rc == 1, "power stepping: nothing to apply while the switch is on (rc %d %r)" % (rc, r.get("code")))
        rc, r, err = jcli(R, sb, "undo", "reg.power_stepping")
        C.check(rc == 0 and r.get("code") == "undone" and sb.gpon() == before and not r.get("warning") and
                (sb.state() or {}).get("attempts") == [],
                "power stepping: undo restores the settings, no attempt recorded (%r, attempts %r)" % (r, (sb.state() or {}).get("attempts")))
    finally:
        sb.close()
    # TASKS #656: id.loid from the OLT's own verdict — status 2 asks the LOID (its password optional), the values reach UCI,
    # neither is ever printed; status 3 asks only the password
    sb = Sandbox(work, a, "loid_unknown")
    try:
        rc, out, err = R.cli("apply", "id.loid", "--set", "omci_loid=CTC-LOID-77", root=sb.root)
        C.check(rc == 0 and sb.gpon().get("omci_loid") == "CTC-LOID-77" and "omci_lpwd" not in sb.gpon() and
                "CTC-LOID-77" not in out + err, "loid: the LOID alone is written (password optional), never printed")
        jcli(R, sb, "undo", "id.loid", "--force")
    finally:
        sb.close()
    sb = Sandbox(work, a, "loid_password")
    try:
        rc, r, err = jcli(R, sb, "apply", "id.loid", "--set", "omci_loid=X")
        C.check(rc == 1 and r.get("code") == "needs-values", "loid 3: the password is the asked value (%r)" % r.get("code"))
        rc, r, err = jcli(R, sb, "apply", "id.loid", "--set", "omci_lpwd=Pw123")
        C.check(rc == 0 and sb.gpon().get("omci_lpwd") == "Pw123" and "Pw123" not in json.dumps(r),
                "loid 3: the LOID password written, never in the reply")
    finally:
        sb.close()
    test_same_value(R, C, a, work)
    sb = Sandbox(work, a, "wrong_password")
    try:
        rc, out, err = R.cli("apply", "id.password", "--set", "ploam_password=S3cr3tPw", root=sb.root)
        C.check(rc == 0 and "S3cr3tPw" not in out + err and "(hidden)" in out, "cred: text output hides the password")
        rc, r, err = jcli(R, sb, "undo", "id.password")
        C.check(rc == 0 and "S3cr3tPw" not in json.dumps(r) and "base-secret-pw" not in json.dumps(r), "cred: json output hides both values")
        C.check("S3cr3tPw" not in sb.calls() and "base-secret-pw" not in sb.calls(), "cred: nothing logged")
        C.check(sb.gpon().get("ploam_password") == "base-secret-pw", "cred: undo restored the previous password")
        rc, d, err = R.cli("--json", root=sb.root)
        C.check("base-secret-pw" not in d, "cred: assist.json carries no password")
        # the PLOAM password's notations (gpon.onu.ploam_password_fmt, config_onu co_pure.h): the ask takes TEXT — spaces and
        # symbols included, at most 10 printable characters — and stores it in the notation the unit already uses (each apply /
        # undo here is a tier-2 attempt: the counter is cleared before each, the budget has its own test above)
        sb.attempts([])
        rc, r, err = jcli(R, sb, "apply", "id.password", "--set", "ploam_password=SYNT 1$`'x")
        C.check(rc == 0 and r.get("code") == "applied" and sb.gpon().get("ploam_password") == "SYNT 1$`'\\''x",
                "cred: a text password with a space and shell characters is written as typed (%r %r)" % (r.get("code"), sb.gpon()))
        sb.attempts([])
        jcli(R, sb, "undo", "id.password", "--force")
        for bad in ("SYNTPW01234", "tab\there", "caf\u00e9"):
            rc, r, err = jcli(R, sb, "apply", "id.password", "--set", "ploam_password=" + bad)
            C.check(rc == 1 and r.get("code") == "bad-value" and sb.gpon().get("ploam_password") == "base-secret-pw",
                    "cred: %r refused (more than 10 / not printable ASCII) (%r)" % (bad, r.get("code")))
        g = sb.gpon()
        g.update(ploam_password="3132003400000000ff01", ploam_password_fmt="hex")
        open(os.path.join(sb.root, "etc/config/gpon"), "w").write(gpon_text(g))
        sb.attempts([])
        rc, r, err = jcli(R, sb, "apply", "id.password", "--set", "ploam_password=SYNTPW")
        C.check(rc == 0 and sb.gpon().get("ploam_password") == "53594e54505700000000" and sb.gpon().get("ploam_password_fmt") == "hex",
                "cred: on a hex-notation unit the text is stored as its 10 bytes in hex, the notation untouched (%r)" % sb.gpon())
        sb.attempts([])
        rc, r, err = jcli(R, sb, "undo", "id.password")
        C.check(rc == 0 and sb.gpon().get("ploam_password") == "3132003400000000ff01" and sb.gpon().get("ploam_password_fmt") == "hex",
                "cred: undo puts the hex value back exactly (%r)" % sb.gpon())
    finally:
        sb.close()
    # ---- the identity fix (W1334 §5.6 "The Connection assistant's identity step"): ONE asked value, the model (`persona`: a device
    #      of the library, the page's one picker), judged by the validator; R2a commit 2: an identity value goes to the journal —
    #      with none installed (this sandbox) the fix answers no-trials and writes NOTHING, no record either (group journal: the
    #      real journal)
    sb = Sandbox(work, a, "stalled_trace")
    try:
        before = sb.gpon()
        rc, d, err = R.cli("--json", root=sb.root)
        f = fid(json.loads(d), "id.olt_checks_identity") if rc == 0 else None
        C.check(f is not None and f["fix"].get("ask") == ["persona"] and f["fix"].get("label_code") == "fix.choose_model" and
                set(f["fix"]) == IDENT_FIX_KEYS and f["facts"].get("devices") is None,
                "model: the identity fix asks for the model alone; no library list yet -> devices null (%r)" %
                ((f and (f["fix"], f["facts"])),))
        lj = sb.library()
        rc, d, err = R.cli("--json", root=sb.root)
        f = fid(json.loads(d), "id.olt_checks_identity") if rc == 0 else None
        C.check(f is not None and f["facts"].get("devices") == len(lj["devices"]),
                "model: the finding counts the library's devices (%r)" % (f and f["facts"]))
        rc, r, err = jcli(R, sb, "apply", "id.olt_checks_identity", "--i-understand")
        C.check(rc == 1 and r.get("code") == "needs-values" and sb.gpon() == before,
                "model: no model given -> needs-values, nothing written (%r)" % r)
        rc, r, err = jcli(R, sb, "apply", "id.olt_checks_identity", "--set", "persona=no_such_device", "--i-understand")
        C.check(rc == 1 and r.get("code") == "bad-value" and r.get("option") == "persona" and sb.gpon() == before,
                "model: a name the library does not hold is refused by the validator, before the journal (%r)" % r)
        rc, r, err = jcli(R, sb, "apply", "id.olt_checks_identity", "--set", "persona=g010g_r", "--set", "vendor_id=DLNK",
                          "--i-understand")
        C.check(rc == 1 and r.get("code") == "no-trials" and sb.gpon() == before and not (sb.state() or {}).get("fixes"),
                "model: an identity value with no journal installed -> no-trials, nothing written, no record (%r %r)" %
                (r, sb.state()))
        # the same apply with the journal the page renders give this sandbox (Sandbox.journal, the named exception): on trial
        sb.env = sb.journal(a)
        rc, r, err = jcli(R, sb, "apply", "id.olt_checks_identity", "--set", "persona=g010g_r", "--i-understand")
        oj = os.path.join(sb.root, "etc/omci-ng/agent/open.json")
        e = json.load(open(oj)) if os.path.exists(oj) else {}
        C.check(rc == 0 and r.get("code") == "applied" and r.get("mode") == "trial" and r.get("experiment") == "E1" and
                not r.get("warning") and sb.gpon().get("persona") == "g010g_r" and e.get("state") == "trial" and
                [c.get("target") for c in e.get("changes") or []] == ["uci:gpon.onu.persona"] and
                [c.get("effect") for c in e.get("changes") or []] == ["reregister"] and not err.strip(),
                "model: with the sandbox's journal (Sandbox.journal, agent access off) the same apply is the journal's trial E1, no "
                "warning, the change's effect the option table's (re-registers), nothing on stderr (%r %r %r)" %
                (r, {k: e.get(k) for k in ("state", "changes")}, err[-300:]))
    finally:
        sb.close()
    # ---- a damaged state file: junk records are ignored, never an exception; a record of the remedy trials (the remedy table
    # left the image, TASKS #798) is dropped at the next save
    sb = Sandbox(work, a, "guard_off")
    try:
        os.makedirs(os.path.join(sb.root, "etc/omci-ng"), exist_ok=True)
        json.dump({"version": 1, "fixes": {"fw.guard_off": "junk", "x": {"kind": "uci"}}, "attempts": [None, 5, {"time_s": "x"}],
                   "remedies": {"refusal-deactivation": {"time_s": 1, "experiment": "E3"}}},
                  open(os.path.join(sb.root, "etc/omci-ng/assistant.state"), "w"))
        rc, r, err = jcli(R, sb, "apply", "fw.guard_off")
        C.check(rc == 0 and r.get("code") == "applied" and sb.gpon().get("olt_fw_guard") == "1",
                "state: a damaged state file does not block a fix (%r)" % r)
        C.check("remedies" not in (sb.state() or {}), "state: the remedy trials' record is dropped (%r)" % sb.state())
        rc, r, err = jcli(R, sb, "undo", "fw.guard_off")
        C.check(rc == 0 and sb.gpon().get("olt_fw_guard") == "0", "state: undo after a damaged state file restores")
    finally:
        sb.close()
    # ---- a finding without a fix
    sb = Sandbox(work, a, "fw_blocked")
    try:
        rc, r, err = jcli(R, sb, "apply", "fw.push_blocked")
        C.check(rc == 1 and r.get("code") == "no-fix", "no-fix: an info finding cannot be applied")
    finally:
        sb.close()
    codes = open(os.path.join(ASSIST, "CODES.md")).read()
    for c in sorted(RESULT_CODES):
        C.check("`%s`" % c in codes, "fix result code %s is documented in CODES.md" % c)
    refusal_runtime_check(C, "fixes", mark)




SAME_SN = "HWTC1234ABCD"


# ================================================================================================ refusals (static, W_sn_same)
# A tester saw "The change was not made: unknown error": the page shows a refusal's `error`, and has nothing else to say
# without one (CODES.md §6). The class, not the instance: EVERY object literal in the assistant's sources whose `ok` is not the
# literal `true` must carry an `error` key, and every refuse() call must pass a reason that is not empty. Read from the SOURCES
# (a.src_lib: a mutant's copy under mutate_assist.py), so a path no test reaches is held too; the run-time half is
# refusal_runtime_check. Each LEDGER row is a literal that is a RECORD, not a reply, with its reason; a row that matches nothing
# fails (a stale row would excuse the next literal written in that function).
REFUSAL_SOURCES = ("diagnose.uc", "fixes.uc", "omci_assist.uc")
REFUSAL_LEDGER = {}
UC_REGEX_PREV = set("(,=:[!&|?{};+-*%<>~^")
UC_REGEX_WORDS = ("return", "typeof", "case", "in", "of", "delete", "void", "throw")


def uc_mask(text):
    """<text> with every comment, string body and regex body blanked (same length; quotes, slashes and newlines kept) —
    a brace inside a regex quantifier ({1,44}) or a string is then no brace"""
    out, n, i, prev, word = list(text), len(text), 0, "", ""
    while i < n:
        c = text[i]
        if text.startswith("//", i):
            j = text.find("\n", i)
            j = n if j < 0 else j
            for k in range(i, j):
                out[k] = " "
            i = j
            continue
        if text.startswith("/*", i):
            j = text.find("*/", i + 2)
            j = n if j < 0 else j + 2
            for k in range(i, j):
                if out[k] != "\n":
                    out[k] = " "
            i = j
            continue
        if c in "'\"`":
            j = i + 1
            while j < n and text[j] != c:
                j += 2 if text[j] == "\\" else 1
            for k in range(i + 1, min(j, n)):
                if text[k] != "\n":
                    out[k] = " "
            i, prev, word = j + 1, "x", ""
            continue
        if c == "/" and (prev == "" or prev in UC_REGEX_PREV or word in UC_REGEX_WORDS):
            j, cls = i + 1, False
            while j < n and text[j] != "\n":
                if text[j] == "\\":
                    j += 2
                    continue
                if text[j] == "[":
                    cls = True
                elif text[j] == "]":
                    cls = False
                elif text[j] == "/" and not cls:
                    break
                j += 1
            for k in range(i + 1, min(j, n)):
                out[k] = " "
            i = j + 1
            while i < n and text[i].isalpha():
                i += 1
            prev, word = "x", ""
            continue
        if c.isalnum() or c in "_$":
            j = i
            while j < n and (text[j].isalnum() or text[j] in "_$"):
                j += 1
            prev, word, i = "x", text[i:j], j
            continue
        if not c.isspace():
            prev, word = c, ""
        i += 1
    return "".join(out)


def uc_entries(masked, s, e):
    """the depth-0 comma-separated pieces of masked[s+1:e] as (start, end); None when a ';' is at depth 0 (a block)"""
    depth, start, out = 0, s + 1, []
    for i in range(s + 1, e):
        c = masked[i]
        if c in "([{":
            depth += 1
        elif c in ")]}":
            depth -= 1
        elif depth == 0 and c == ";":
            return None
        elif depth == 0 and c == ",":
            out.append((start, i))
            start = i + 1
    out.append((start, e))
    return out


def uc_fn_at(masked, pos):
    m = None
    for m in re.finditer(r"\bfunction\s+([A-Za-z_$][\w$]*)\s*\(", masked[:pos]):
        pass
    return m.group(1) if m else "(top level)"


def refusal_sweep(name, text):
    """-> (problems, literals checked, refuse() calls checked, ledger keys used)"""
    masked = uc_mask(text)
    problems, n_lit, n_ref, used = [], 0, 0, set()
    line = lambda pos: text.count("\n", 0, pos) + 1
    stack = []
    for i, c in enumerate(masked):
        if c == "{":
            stack.append(i)
        elif c == "}" and stack:
            s = stack.pop()
            ents = uc_entries(masked, s, i)
            if ents is None:
                continue
            keys = {}
            for a_, b_ in ents:
                seg = masked[a_:b_].strip()
                m = re.match(r"([A-Za-z_$][\w$]*)\s*:(?!:)", seg)
                if m:
                    keys[m.group(1)] = text[a_:b_].strip()[m.end():].strip()
                elif re.fullmatch(r"[A-Za-z_$][\w$]*", seg):
                    keys[seg] = seg                      # shorthand { ok }
            # (a table keyed by the stage state names — { ok: 'ok', warn: … } — is no result: its ok is a string or number)
            if "ok" not in keys or re.fullmatch(r"""'[^']*'|"[^"]*"|-?[0-9]+""", keys["ok"]):
                continue
            n_lit += 1
            if keys["ok"] == "true" or ("error" in keys and keys["error"] not in ("''", '""', "``", "null", "undefined")):
                continue
            fn = uc_fn_at(masked, s)
            if (name, fn) in REFUSAL_LEDGER:
                used.add((name, fn))
                continue
            problems.append("%s:%d (function %s): an object with ok = %s and no (or an empty) error: %s" % (
                name, line(s), fn, keys["ok"][:40], " ".join(text[s:i + 1].split())[:120]))
    # refuse(…): the reason is the parameter named `error` of the refuse() this file defines (F.refuse = fixes.uc's)
    defs = {}
    for fname, src in REFUSAL_DEFS.items():
        m = re.search(r"\bfunction\s+refuse\s*\(([^)]*)\)", src)
        if m:
            defs[fname] = [x.strip() for x in m.group(1).split(",")]
    own = re.search(r"\bfunction\s+refuse\s*\(([^)]*)\)", masked)
    for m in re.finditer(r"(?<![\w$.])(F\.)?refuse\s*\(", masked):
        if masked[max(0, m.start() - 9):m.start()].strip().endswith("function"):
            continue
        params = defs.get("fixes.uc") if m.group(1) else ([x.strip() for x in own.group(1).split(",")] if own else None)
        if not params or "error" not in params:
            problems.append("%s:%d: refuse() without a definition naming an `error` parameter" % (name, line(m.start())))
            continue
        k = params.index("error")
        depth, start, args, j = 0, m.end(), [], m.end()
        while j < len(masked):
            c = masked[j]
            if c in "([{":
                depth += 1
            elif c in ")]}":
                if depth == 0:
                    break
                depth -= 1
            elif c == "," and depth == 0:
                args.append(text[start:j].strip())
                start = j + 1
            j += 1
        args.append(text[start:j].strip())
        n_ref += 1
        if len(args) <= k or args[k] in ("", "''", '""', "``", "null", "undefined"):
            problems.append("%s:%d (function %s): refuse() with no reason: refuse(%s)" % (
                name, line(m.start()), uc_fn_at(masked, m.start()), ", ".join(args)[:120]))
    return problems, n_lit, n_ref, used


REFUSAL_DEFS = {}


def test_refusals(R, C, a, work):
    lib = getattr(a, "src_lib", a.lib)
    # the instrument on known answers first (a 0 from a probe that did not run would read as "clean")
    REFUSAL_DEFS.clear()
    REFUSAL_DEFS["fixes.uc"] = "function refuse(id, code, error, extra) {}"
    bad = ("function f(x) {\n\tif (match(x, /^[a-z]{1,4}$/)) return { ok: false, code: 'a' };\n"
           "\treturn refuse(x, 'b', '');\n}\nfunction refuse(id, code, error, extra) { return { ok: false, id: id, code: code, error: error }; }\n"
           "function g() { const s = '{ ok: false }'; return { ok: true, n: 1 }; }\n"
           "function h(r) { return { ok: r.ok, code: 'c' }; }\nfunction i(P) { return F.refuse(P, 'd'); }\n"
           "function j() { return { ok: false, code: 'e', error: '' }; }\n")
    pr, nl, nr, _ = refusal_sweep("control.uc", bad)
    C.check(len(pr) == 5 and nl == 5 and nr == 2 and sum("refuse()" in x for x in pr) == 2,
            "refusals control: the sweep flags a literal ok:false without error (behind a {1,4} regex), a dynamic ok without error, "
            "an empty error, an empty reason and a missing one — and not a string or an ok:true (%d literals, %d calls: %r)" % (
                nl, nr, pr))
    for f in REFUSAL_SOURCES:
        REFUSAL_DEFS[f] = open(os.path.join(lib, f), encoding="utf-8").read()
    total_lit, total_ref, used, problems = 0, 0, set(), []
    for f in REFUSAL_SOURCES:
        pr, nl, nr, u = refusal_sweep(f, REFUSAL_DEFS[f])
        problems += pr
        total_lit += nl
        total_ref += nr
        used |= u
    # (a floor under what the sources hold — 7 objects with ok and 22 refuse() calls after TASKS #672 removed the rules, engine,
    # profile and memory paths — so a sweep that read nothing cannot pass)
    C.check(total_lit >= 5 and total_ref >= 15, "refusals: the sweep read the sources (%d objects with ok, %d refuse() calls)" % (
        total_lit, total_ref))
    C.check(not problems, "refusals: every refusal in src/assist carries an error (%d without):\n  %s" % (
        len(problems), "\n  ".join(problems)))
    stale = sorted(set(REFUSAL_LEDGER) - used)
    C.check(not stale, "refusals: every LEDGER row still excuses a record (stale: %r)" % stale)


def test_same_value(R, C, a, work):
    """W_sn_same (2026-10-15, a tester: "changing the GPON SN to the SAME SN"): a value equal to the one the unit holds is no
    change — a success (`unchanged`): nothing written, recorded, announced or counted as an attempt. The ask fix through the
    CLI (luci.gpon's in-process path calls the same fixes.uc apply)"""
    sb = Sandbox(work, a, "serial_unknown")
    gp = os.path.join(sb.root, "etc/config/gpon")
    try:
        g = sb.gpon()
        g["nSerial"] = SAME_SN
        open(gp, "w").write(gpon_text(g))
        before = open(gp, "rb").read()
        for i in (1, 2, 3):                  # three times: never the attempt limit (nothing reaches the provider)
            rc, r, err = jcli(R, sb, "apply", "id.serial", "--set", "nSerial=" + SAME_SN)
            C.check(rc == 0 and r.get("ok") is True and r.get("code") == "unchanged" and r.get("changes") == [] and
                    r.get("effect") is None and r.get("attempts_24h") == 0 and not r.get("warning"),
                    "same value %d: the serial the unit holds = unchanged, a success, no attempt (%r)" % (i, r))
        C.check(open(gp, "rb").read() == before and sb.state() is None and "config.change" not in sb.calls(),
                "same value: /etc/config/gpon byte-identical, no record, no config.change (%r)" % sb.calls()[-200:])
        rc, r, err = jcli(R, sb, "undo", "id.serial")
        C.check(rc == 1 and r.get("code") == "not-applied", "same value: nothing to undo (%r)" % r.get("code"))
        rc, out, err = R.cli("apply", "id.serial", "--set", "nSerial=" + SAME_SN, root=sb.root)
        C.check(rc == 0 and "unchanged" in out, "same value: the text output names it (%r)" % out[-200:])
        # another serial is a change (tier 2, one attempt); the same value while it is applied: already-applied, with a reason
        rc, r, err = jcli(R, sb, "apply", "id.serial", "--set", "nSerial=HWTC1234ABCE")
        C.check(rc == 0 and r.get("code") == "applied" and r.get("attempts_24h") == 1 and sb.gpon().get("nSerial") == "HWTC1234ABCE",
                "same value: another serial is still a change (%r)" % r.get("code"))
        rc, r, err = jcli(R, sb, "apply", "id.serial", "--set", "nSerial=HWTC1234ABCE")
        C.check(rc == 0 and r.get("code") == "unchanged" and r.get("attempts_24h") == 1 and (sb.state() or {}).get("fixes", {}).get("id.serial"),
                "same value while applied: unchanged, the fix stays applied, no attempt (%r)" % r)
        rc, r, err = jcli(R, sb, "apply", "id.serial", "--set", "nSerial=HWTC1234ABCF")
        C.check(rc == 1 and r.get("code") == "already-applied" and (r.get("error") or "").strip() and
                sb.gpon().get("nSerial") == "HWTC1234ABCE", "another value while applied: already-applied, with its reason (%r)" % r)
    finally:
        sb.close()
    # the PLOAM password: compared in the unit's notation (text, and hex: the same 10 bytes)
    sb = Sandbox(work, a, "wrong_password")
    gp = os.path.join(sb.root, "etc/config/gpon")
    try:
        for fmt, stored, typed in ((None, "S3cr3tPw", "S3cr3tPw"), ("hex", "53594e54505700000000", "SYNTPW")):
            g = sb.gpon()
            g["ploam_password"] = stored
            if fmt:
                g["ploam_password_fmt"] = fmt
            open(gp, "w").write(gpon_text(g))
            before = open(gp, "rb").read()
            rc, r, err = jcli(R, sb, "apply", "id.password", "--set", "ploam_password=" + typed)
            C.check(rc == 0 and r.get("code") == "unchanged" and open(gp, "rb").read() == before and sb.state() is None and
                    typed not in json.dumps(r) and stored not in json.dumps(r),
                    "same value: the PLOAM password the unit holds (%s notation) = unchanged, never echoed (%r)" % (fmt or "text", r))
    finally:
        sb.close()






def live_doc_write(root, kind, d):
    """omci_ngd's newest FAST (kind live) or SLOW (live_slow) document as its `live` method hands it out (fake_bus.uc)"""
    os.makedirs(os.path.join(root, "fake_bus"), exist_ok=True)
    json.dump(d, open(os.path.join(root, "fake_bus", kind + ".json"), "w"))






def test_trace(R, C, a, work):
    """W714 P1 (r626): the assistant reads `omci_trace --assist` — trace_norm's rule in C; trace_equiv.py holds it to trace_norm
    (this file's diagnose.uc, the REFERENCE) on rings of every tester recording, the golden / wrapped / off sessions, a 330-record
    ring and every scenario's recording here"""
    import trace_equiv                           # noqa: E402
    for need in (a.trace_cli, a.mkring):
        if not os.access(need, os.X_OK):
            C.check(False, "trace: %s is not built" % need)
            return
    ns = argparse.Namespace(rootfs=a.rootfs, lib=a.lib, trace=os.path.abspath(a.trace_cli), mkring=os.path.abspath(a.mkring),
                            corpus=a.corpus, work=os.path.join(work, "trace_equiv"))
    rc = trace_equiv.main_run(ns, C.check, a.verbose)
    C.check(rc == 0, "trace: trace_equiv ran (rc %d)" % rc)













# ================================================================================================ journal (W1334 part R2a, commit 2)
# THE RULING: a program writes an IDENTITY value one way — the journal's trial (src/agent/agent.uc try, its revert timer
# ag_timer.c: kept if the line stays up, else undone) — and the assistant keeps no undo record of it. Each identity fix (the
# option table flags its option `olt`) runs here against THIS tree's journal, in the agent test's own box and test doubles
# (src/agent/test/agent_test.py Sbx: the image's ucode / uci, our omng, a fake /proc clock, a fake monitor document for the
# line, the real `omng agent timer`): applied as one trial (open.json: the change, the note naming the finding, --keep-if-held;
# no assistant.state record), read back as applied (mode trial, its applied_fixes row), KEPT when the line holds (O5
# throughout: --keep-if-held keeps it at the deadline), UNDONE when it does not (O5 left for longer than the timer's grace), and
# the assistant's undo = the journal's revert. The fixes come from the goldens (held equal to the code by group scenarios).
# A gate beside them: every finding whose fix writes an olt-flagged option says it is a trial (TRIAL_TEXT), no other does.
TRIAL_TEXT = "The change is a trial: it stays if the line stays up, otherwise it is undone."
JOURNAL_FIXES = (   # (golden, the finding id's start, the option, an ask's values)
    ("unknown_instance", "me.unknown_instance_slot", "gpon.onu.pon_slot", None),
    ("ip_hosts", "me.ip_hosts", "gpon.onu.ip_hosts", None),
    ("uni_type", "me.uni_type_", "gpon.onu.uni_type", None),
    # (a label value beside the model: never read — the trial holds the one change)
    ("stalled_trace", "id.olt_checks_identity", "gpon.onu.persona", {"persona": "generic", "vendor_id": "DLNK"}),
)
JOURNAL_UC = r"""'use strict';
const fs = require('fs');
const F = loadfile('/w/assist/fixes.uc')();
const c = json(fs.readfile('/w/jcase.json'));
let r = null;
if (c.verb == 'apply')
	r = F.apply(c.id, { root: '/w', doc: c.doc, values: c.values, i_understand: true });
else if (c.verb == 'undo')
	r = F.undo(c.id, { root: '/w' });
else if (c.verb == 'explain')
	r = F.explain(c.id, c.doc);
else if (c.verb == 'rescue_get')
	r = F.rescue_get({ root: '/w', doc: c.doc });
else if (c.verb == 'rescue_try')
	r = F.rescue_try(c.key, c.value, { root: '/w', doc: c.doc, i_understand: true });
else if (c.verb == 'rescue_undo')
	r = F.rescue_undo(c.key, { root: '/w' });
else if (c.verb == 'auto')
	r = F.auto({ root: '/w', no_trace: true });
else if (c.verb == 'rescue_view')
	r = F.rescue_get({ root: '/w', no_trace: true });
else {
	const d = F.D.run({ root: '/w', no_trace: true });
	r = { applied_fixes: d.applied_fixes, error: d.error, last_resort: d.last_resort, codes: map(d.findings, (f) => f.code) };
}
print(sprintf('%J\n', r));
"""


def key_flags(R, a):
    """the option table as the unit prints it (`config_onu keys`, column 6 the flags) -> {option: set(flags)} | None"""
    p = subprocess.run([QEMU, "-cpu", "34Kf", a.omng, "config_onu", "keys"], capture_output=True, text=True, timeout=60)
    lines = p.stdout.splitlines()
    if p.returncode != 0 or not lines or not re.match(r"^omng-keys \d+$", lines[0]):
        return None
    out = {}
    for l in lines[1:]:
        c = l.split("\t")
        if len(c) > 5:
            out.setdefault(c[0], set()).update(c[5].split(","))
    return out


def fix_options(f):
    fx = f.get("fix") or {}
    if fx.get("kind") == "uci":
        return [".".join(u[:3]) for u in fx.get("uci") or []]
    if fx.get("kind") == "ask":
        return ["gpon.onu." + k for k in fx.get("ask") or []]
    return []


def journal_box(a, work, enabled=True, binds=()):
    sys.path.insert(0, os.path.join(NG, "src/agent/test"))
    import agent_test
    kb = a.src_lib if os.path.exists(os.path.join(a.src_lib, "kb.uc")) else os.path.join(NG, "src/kb")
    files = [os.path.join(a.lib, f) for f in ("diagnose.uc", "fixes.uc", "mem_admit.uc")] + \
            [os.path.join(a.lib if os.path.exists(os.path.join(a.lib, f)) else kb, f) for f in ("kb.uc", "kb.json")]
    ns = argparse.Namespace(rootfs=a.rootfs, omng=a.omng, work=work, agent_uc=os.path.join(NG, "src/agent/agent.uc"),
                            assist_files=files, guide=None)
    s = agent_test.Sbx(ns, enabled=enabled, binds=binds)
    # the box's config_onu stand-in answers the option table (the identity test of fixes.uc) through OUR omng
    s.put("usr/sbin/config_onu", agent_test.FAKE_CONFIG_ONU.replace("key_check)\n", "keys)\n\texec /usr/sbin/omng config_onu keys;;\nkey_check)\n", 1), 0o755)
    s.put("usr/share/omci-ng/jcase.uc", JOURNAL_UC)
    s.put("proc/101/comm", "monitor\n")
    return s, agent_test


def line(s, state, previous):
    s.put("var/run/omci-ng/monitor.json", json.dumps({"schema": "omci-ng/1", "tool": "monitor", "pid": 101,
          "monitor": {"ploam": {"state": state, "previous": previous}}, "uptime_s": 1, "updated_s": 1}))


def jcase(s, case, env=None):
    s.put("jcase.json", json.dumps(case))
    r = s.sh("ucode /w/usr/share/omci-ng/jcase.uc", env=env, timeout=300)
    try:
        return json.loads(r.stdout)
    except ValueError:
        return {"_raw": (r.stdout + r.stderr)[-400:]}


def journal_case_name(start, path, enabled):
    return "journal %s %s (agent access %s)" % (start, path, "on" if enabled else "off")


def journal_one(a, work, golden, start, opt, values, path, enabled=True, check=None):
    """one box: the fix of `golden` applied, then `path` — kept (the line holds) · undone (it does not) · undo (the owner's);
    enabled = agent access on or off (W1334 part R4: the module's own trial is the same either way). check = C.check: each check
    made AS IT IS MADE (--stop-at-first: the first failure ends the case, TASKS #834 part BL7); else they are returned"""
    out = []
    ck = lambda cond, what: (check or (lambda c, w: out.append((bool(c), w))))(
        cond, "%s: %s" % (journal_case_name(start, path, enabled), what))
    doc = json.load(open(os.path.join(GOLDEN, golden + ".json")))
    f = [x for x in doc["findings"] if x["id"].startswith(start)][0]
    want = values["persona"] if values else f["fix"]["uci"][0][3]
    s, at = journal_box(a, work, enabled)
    try:
        line(s, 5, 4)
        if path == "undo":
            # (the original stand-in, which prints no option table: whether the value is an identity one cannot be told)
            s.put("usr/sbin/config_onu", at.FAKE_CONFIG_ONU, 0o755)
            r = jcase(s, {"verb": "apply", "id": f["id"], "doc": doc, "values": values})
            ck(r.get("code") == "keys-unreadable" and s.uci(opt) is None and not s.exists("etc/omci-ng/agent/open.json"),
               "the option table unreadable -> keys-unreadable, nothing written (%r)" % r)
            s.put("usr/sbin/config_onu", at.FAKE_CONFIG_ONU.replace("key_check)\n", "keys)\n\texec /usr/sbin/omng config_onu keys;;\nkey_check)\n", 1), 0o755)
        r = jcase(s, {"verb": "apply", "id": f["id"], "doc": doc, "values": values})
        ck(r.get("ok") is True and r.get("code") == "applied" and r.get("mode") == "trial" and r.get("experiment") == "E1" and
           isinstance(r.get("revert_in_s"), int) and [c.get("option") for c in r.get("changes") or []] == [opt],
           "applied as the journal's trial E1 (%r)" % r)
        e = s.jget("etc/omci-ng/agent/open.json") or {}
        ck(e.get("state") == "trial" and e.get("keep_if_held") is True and
           e.get("note") == "Connection assistant: %s (%s)" % (f["id"], f["code"]) and
           [c.get("target") for c in e.get("changes") or []] == ["uci:" + opt],
           "the journal holds the one change, --keep-if-held and the note naming the finding (%r)" % {k: e.get(k) for k in ("state", "note", "keep_if_held", "changes")})
        st = s.jget("etc/omci-ng/assistant.state") or {}
        ck(s.uci(opt) == want and not (st.get("fixes") or {}),
           "the unit's own option holds the value, and the assistant keeps no undo record (%r %r)" % (s.uci(opt), st.get("fixes")))
        # W1334 part R4: the journal planned it from the option table, agent access on or off — the change re-registers
        # (omcid's), so the attempt rule counted it
        c0 = (e.get("changes") or [{}])[0]
        ck(c0.get("effect") == "reregister" and c0.get("owner") == "omcid" and e.get("via") == "module" and
           [x.get("what") for x in st.get("attempts") or []] == ["apply"],
           "the journal read the option's facts (re-registers, omcid's) and counted the attempt; via module (%r %r)" %
           ({k: c0.get(k) for k in ("effect", "owner")}, st.get("attempts")))
        v = jcase(s, {"verb": "view"})
        row = [x for x in v.get("applied_fixes") or [] if x.get("id") == f["id"]]
        ck(row and row[0].get("mode") == "trial" and row[0].get("code") == f["code"],
           "the diagnosis reads it as applied, mode trial (%r)" % v)
        r2 = jcase(s, {"verb": "apply", "id": f["id"], "doc": doc, "values": values})
        ck(r2.get("code") == "already-applied", "applied again while on trial -> already-applied (%r)" % r2)
        if path == "undo":
            other = [g for g in JOURNAL_FIXES if g[1] != start][0]
            od = json.load(open(os.path.join(GOLDEN, other[0] + ".json")))
            of = [x for x in od["findings"] if x["id"].startswith(other[1])][0]
            r3 = jcase(s, {"verb": "apply", "id": of["id"], "doc": od, "values": other[3]})
            ck(r3.get("code") == "experiment-open" and r3.get("error") and s.uci(other[2]) is None,
               "another identity fix while a trial is open -> experiment-open, nothing written (%r)" % r3)
            r = jcase(s, {"verb": "undo", "id": f["id"]})
            ck(r.get("ok") is True and r.get("code") == "undone" and r.get("experiment") == "E1" and s.uci(opt) is None and
               not s.exists("etc/omci-ng/agent/open.json"), "the owner's undo is the journal's revert: the old value back (%r)" % r)
            v = jcase(s, {"verb": "view"})
            ck(not [x for x in v.get("applied_fixes") or [] if x.get("id") == f["id"]], "after the undo: no longer applied (%r)" % v)
            return out
        s.box.spawn("/usr/sbin/omng agent timer", env=s.env())
        ck(s.box.wait_for("w/var/run/omci-ng/agent.timer.pid", timeout=30), "the revert timer started")
        ck(s.observed(1), "the timer observed O5 at the apply")
        if path == "kept":
            s.uptime(3070)                  # O5 throughout, past the settle window
            ck(s.observed(1), "the timer observed the line settled")
            s.uptime(3301)                  # past the trial's deadline (the journal's default 300 s)
            ok = at.timer_until(s, lambda: not s.exists("etc/omci-ng/agent/open.json") and at.timer_ended(s))
            ck(ok and s.uci(opt) == want and s.exists("etc/omci-ng/agent/old/E1.json"),
               "KEPT: the line held, --keep-if-held kept the value at the deadline (%r)" % s.uci(opt))
        else:
            line(s, 2, 5)                   # the line left O5 ...
            ck(s.observed(1), "the timer observed the line leave O5")
            s.uptime(3062)                  # ... and is not back within the timer's grace
            ok = at.timer_until(s, lambda: s.uci(opt) is None and not s.exists("etc/omci-ng/agent/open.json") and at.timer_ended(s))
            ck(ok, "UNDONE: the line did not hold, the timer reverted the value (%r)" % s.uci(opt))
        v = jcase(s, {"verb": "view"})
        ck(not [x for x in v.get("applied_fixes") or [] if x.get("id") == f["id"]], "closed: no longer applied (%r)" % v)
    finally:
        s.close()
    return out


def journal_pbit_gap(a, work, check):
    """TASKS #878 item 1 (W1460 part H1): svc.pbit_gap's re-marking (golden pbit_gap_pairs: tvlan 20:21,x:46,10:10@2 over the
    owner's 20:21, 10:10@1 ,x:46) — its dry run (fixes.uc explain: the one change named, nothing written), its apply as the
    journal's trial though gpon.onu.tvlan is no identity option (fix.trial), not counted as an attempt (it re-registers nothing),
    read back as applied (mode trial), and the owner's undo = the journal's revert (his pairs back exactly)"""
    name = "journal pbit_gap"
    ck = lambda cond, what: check(cond, "%s: %s" % (name, what))
    doc = json.load(open(os.path.join(GOLDEN, "pbit_gap_pairs.json")))
    f = fid(doc, "svc.pbit_gap_10")
    if not ck(f is not None and (f.get("fix") or {}).get("trial") is True, "the golden carries the finding and its trial fix"):
        return
    before = "20:21, 10:10@1 ,x:46"
    want = "20:21,x:46,10:10@2"
    s, at = journal_box(a, work, True)
    try:
        line(s, 5, 4)
        s.sh("uci -c /w/etc/config -t /w/tmp/.uci set %s && uci -c /w/etc/config -t /w/tmp/.uci commit gpon" %
             shlex.quote("gpon.onu.tvlan=" + before))
        ck(s.uci("gpon.onu.tvlan") == before, "the owner's pairs are in the box (%r)" % s.uci("gpon.onu.tvlan"))
        x = jcase(s, {"verb": "explain", "id": f["id"], "doc": doc})
        ck(x.get("changes") == ["set gpon.onu.tvlan = %s" % want] and s.uci("gpon.onu.tvlan") == before and
           not s.exists("etc/omci-ng/agent/open.json"), "dry run: explain names the one change and writes nothing (%r)" % x.get("changes"))
        r = jcase(s, {"verb": "apply", "id": f["id"], "doc": doc})
        ck(r.get("ok") is True and r.get("code") == "applied" and r.get("mode") == "trial" and r.get("experiment") == "E1" and
           [c.get("option") for c in r.get("changes") or []] == ["gpon.onu.tvlan"], "applied as the journal's trial E1 (%r)" % r)
        e = s.jget("etc/omci-ng/agent/open.json") or {}
        st = s.jget("etc/omci-ng/assistant.state") or {}
        ck(e.get("state") == "trial" and e.get("keep_if_held") is True and e.get("via") == "module" and
           e.get("note") == "Connection assistant: %s (%s)" % (f["id"], f["code"]) and
           [c.get("target") for c in e.get("changes") or []] == ["uci:gpon.onu.tvlan"],
           "the journal holds the one change, --keep-if-held, the note naming the finding (%r)" %
           {k: e.get(k) for k in ("state", "note", "keep_if_held", "changes", "via")})
        ck(s.uci("gpon.onu.tvlan") == want and not (st.get("fixes") or {}) and not (st.get("attempts") or []),
           "the option holds the re-marking; no undo record, no attempt counted (%r %r %r)" %
           (s.uci("gpon.onu.tvlan"), st.get("fixes"), st.get("attempts")))
        v = jcase(s, {"verb": "view"})
        row = [x for x in v.get("applied_fixes") or [] if x.get("id") == f["id"]]
        ck(row and row[0].get("mode") == "trial" and row[0].get("code") == f["code"], "read as applied, mode trial (%r)" % v)
        r = jcase(s, {"verb": "undo", "id": f["id"]})
        ck(r.get("ok") is True and r.get("code") == "undone" and r.get("experiment") == "E1" and
           s.uci("gpon.onu.tvlan") == before and not s.exists("etc/omci-ng/agent/open.json"),
           "the owner's undo is the journal's revert: his pairs back exactly (%r %r)" % (r, s.uci("gpon.onu.tvlan")))
    finally:
        s.close()


def test_journal(R, C, a, work):
    os.makedirs(work, exist_ok=True)
    journal_pbit_gap(a, tempfile.mkdtemp(prefix="j.", dir=work), C.check)   # W1460 H1
    flags = key_flags(R, a)
    C.check(flags is not None and "olt" in flags.get("gpon.onu.pon_slot", set()) and "olt" not in flags.get("gpon.onu.uvlan", set()),
            "journal: the option table reads (gpon.onu.pon_slot olt, gpon.onu.uvlan not) — the gate below is no broken probe")
    if flags is None:
        return
    # the gate: a fix that writes an olt-flagged option says it is a trial, no other does (every golden)
    n = 0
    for g in sorted(glob.glob(os.path.join(GOLDEN, "*.json"))):
        for f in json.load(open(g)).get("findings") or []:
            opts = fix_options(f)
            if not opts:
                continue
            n += 1
            # (W1460 H1: or a fix that says it goes on trial — fix.trial, svc.pbit_gap's tvlan re-marking)
            ident = any("olt" in flags.get(o, set()) for o in opts) or (f.get("fix") or {}).get("trial") is True
            C.check(ident == (TRIAL_TEXT in (f.get("detail") or "")),
                    "journal: %s %s: an identity fix says it is a trial, no other fix does (%s)" % (os.path.basename(g), f["id"], opts))
    C.check(n > 0, "journal: the trial-text gate read fixes (%d)" % n)
    C.check(set(o for g in JOURNAL_FIXES for o in [g[2]]) <= set(k for k, v in flags.items() if "olt" in v),
            "journal: every fix this group runs writes an identity option")
    # W1334 part R4: every case with agent access on AND off (off = the product's default: the switch gates the API's callers,
    # never the module's own trial)
    cases = [(g, path, en) for en in (True, False) for g in JOURNAL_FIXES for path in ("kept", "undone")] + \
            [(JOURNAL_FIXES[0], "undo", en) for en in (True, False)]
    if C.stop:
        # TASKS #834 part BL7: a mutant's run (inside its slot, where the pool runs the cases one by one anyway) — each check as
        # it is made, the case that caught this mutant last (--first-check) first
        hint = getattr(a, "first_check", "") or ""
        cases.sort(key=lambda c: not hint.startswith(journal_case_name(c[0][1], c[1], c[2]) + ":"))
        for c in cases:
            journal_one(a, tempfile.mkdtemp(prefix="j.", dir=work), c[0][0], c[0][1], c[0][2], c[0][3], c[1], c[2], check=C.check)
        return
    res = test_slots.pmap(lambda c: journal_one(a, tempfile.mkdtemp(prefix="j.", dir=work), c[0][0], c[0][1], c[0][2], c[0][3], c[1],
                                                c[2]), cases, rss_mb=200, label="assist journal")
    for r in res:
        for ok, what in r:
            C.check(ok, what)


# ---------------------------------------------------------------------------------------------------------------- rescue
# W1461 LR1: THE LAST-RESORT SETTINGS (CODES.md §8) through THIS tree's journal (the identity path) and the assistant's records:
# a try of the list IS the fix (the design §7: "rescue_try reaches exactly the code a fix reaches") —
#   identity   me.unknown_instance's fix and the list's try of gpon.onu.pon_slot with the finding's value leave the SAME journal
#              record (state, note naming the finding, keep_if_held, via, the one change and its facts) and the same attempt;
#              the list names the finding as the suggestion; the list's undo is the journal's revert
#   record     reg.power_stepping's fix and the list's try of gpon.onu.sn_power_cycling=1 leave the SAME assistant.state record
#   own        a setting no finding proposes (gpon.onu.lan_watchdog=1): a fix of its own (rescue.lan_watchdog, code
#              rescue.setting, the value recorded before the write), listed as set by the module, in the report's
#              last_resort and applied_fixes (key, from, to); its undo restores the option absent
#   refusals   a value the option validator refuses, a key that is no last-resort setting, an undo of a setting never changed here
RESCUE_STRIP = ("time_s", "up_s", "outcome_s")


def rescue_one(a, work, case):
    out = []
    ck = lambda cond, what: out.append((bool(cond), "rescue %s: %s" % (case, what)))
    if case == "identity":
        doc = json.load(open(os.path.join(GOLDEN, "unknown_instance.json")))
        f = [x for x in doc["findings"] if x["id"].startswith("me.unknown_instance_slot")][0]
        opt, val = "gpon.onu.pon_slot", f["fix"]["uci"][0][3]
        rec = []
        for verb in ("apply", "rescue_try"):
            s, _at = journal_box(a, tempfile.mkdtemp(prefix="r.", dir=work))
            try:
                line(s, 5, 4)
                if verb == "rescue_try":
                    g = jcase(s, {"verb": "rescue_get", "doc": doc})
                    row = [x for x in g.get("settings") or [] if x.get("key") == opt]
                    ck(row and row[0].get("suggested") == {"finding": f["code"], "id": f["id"], "value": val} and
                       row[0].get("restarts_line") is True and row[0].get("helps") and row[0].get("detail") and row[0].get("title"),
                       "the list names the finding's fix as the suggestion for %s (%r)" % (opt, row))
                    ck(g.get("stuck") in ("light", "registered", "olt", "service", "traffic", None) and
                       not [x for x in g.get("settings") or [] if x.get("key") == "gpon.onu.tvlan"],
                       "stuck is a ladder word; a suggested-only row (tvlan) is not listed while no finding proposes it (%r)" % g.get("stuck"))
                    r = jcase(s, {"verb": "rescue_try", "key": opt, "value": val, "doc": doc})
                else:
                    r = jcase(s, {"verb": "apply", "id": f["id"], "doc": doc})
                e = s.jget("etc/omci-ng/agent/open.json") or {}
                st = s.jget("etc/omci-ng/assistant.state") or {}
                rec.append((r, {k: e.get(k) for k in ("state", "note", "keep_if_held", "via")},
                            [{k: c.get(k) for k in ("target", "to", "effect", "owner")} for c in e.get("changes") or []],
                            [{k: v for k, v in x.items() if k not in RESCUE_STRIP} for x in st.get("attempts") or []],
                            st.get("fixes") or {}, s.uci(opt)))
                if verb == "rescue_try":
                    v = jcase(s, {"verb": "view"})
                    af = [x for x in v.get("applied_fixes") or [] if x.get("id") == f["id"]]
                    ck(af and af[0].get("key") == opt and "from" not in af[0],
                       "applied_fixes names the trial's key, no value (the journal's own record keeps them) (%r)" % af)
                    u = jcase(s, {"verb": "rescue_undo", "key": opt})
                    ck(u.get("ok") is True and u.get("code") == "undone" and s.uci(opt) is None,
                       "the list's undo is the journal's revert: the option absent again (%r)" % u)
            finally:
                s.close() if hasattr(s, "close") else None
        (ra, ea, ca, aa, fa, ua), (rb, eb, cb, ab, fb, ub) = rec
        ck(ra.get("code") == "applied" and rb.get("code") == "applied" and ra.get("mode") == rb.get("mode") == "trial" and
           ra.get("id") == rb.get("id") == f["id"], "both applied as the same fix on trial (%r / %r)" % (ra, rb))
        ck(ea == eb and ca == cb and aa == ab and fa == fb == {} and ua == ub == val,
           "the same journal record, the same attempt, no assistant record (%r / %r)" % ((ea, ca, aa), (eb, cb, ab)))
        return out
    s, _at = journal_box(a, tempfile.mkdtemp(prefix="r.", dir=work))
    try:
        line(s, 5, 4)
        if case == "record":
            doc = json.load(open(os.path.join(GOLDEN, "serial_unknown_power_offer.json")))
            f = [x for x in doc["findings"] if x["code"] == "reg.power_stepping"][0]
            r1 = jcase(s, {"verb": "apply", "id": f["id"], "doc": doc})
            st1 = s.jget("etc/omci-ng/assistant.state") or {}
            u1 = s.uci("gpon.onu.sn_power_cycling")
            jcase(s, {"verb": "undo", "id": f["id"]})
            r2 = jcase(s, {"verb": "rescue_try", "key": "gpon.onu.sn_power_cycling", "value": "1", "doc": doc})
            st2 = s.jget("etc/omci-ng/assistant.state") or {}
            strip = lambda st: {k: {m: v for m, v in x.items() if m not in RESCUE_STRIP} for k, x in (st.get("fixes") or {}).items()}
            ck(r1.get("code") == r2.get("code") == "applied" and r1.get("id") == r2.get("id") == f["id"] and u1 == "1" and
               s.uci("gpon.onu.sn_power_cycling") == "1", "both applied as the finding's fix (%r / %r)" % (r1, r2))
            ck(strip(st1) == strip(st2) and f["id"] in strip(st2),
               "the same assistant.state record (%r / %r)" % (strip(st1), strip(st2)))
        elif case == "own":
            r = jcase(s, {"verb": "rescue_try", "key": "gpon.onu.lan_watchdog", "value": "1", "doc": {"findings": [], "stages": []}})
            st = s.jget("etc/omci-ng/assistant.state") or {}
            rr = (st.get("fixes") or {}).get("rescue.lan_watchdog") or {}
            ck(r.get("ok") is True and r.get("id") == "rescue.lan_watchdog" and s.uci("gpon.onu.lan_watchdog") == "1" and
               rr.get("code") == "rescue.setting" and rr.get("kind") == "uci" and rr.get("uci") == [["gpon", "onu", "lan_watchdog", None, "1"]],
               "a fix of its own, the previous value (absent) recorded (%r %r)" % (r, rr))
            g = jcase(s, {"verb": "rescue_get", "doc": {"findings": [], "stages": []}})
            row = [x for x in g.get("settings") or [] if x.get("key") == "gpon.onu.lan_watchdog"]
            ck(row and row[0]["state"] == {"value": "1", "default": "0", "set": True, "by": "module"} and
               row[0]["control"] == {"type": "flag"} and row[0]["restarts_line"] is False,
               "listed as set by the module (%r)" % row)
            v = jcase(s, {"verb": "view"})
            af = [x for x in v.get("applied_fixes") or [] if x.get("id") == "rescue.lan_watchdog"]
            lr = v.get("last_resort") or {}
            ck(af and af[0].get("key") == "gpon.onu.lan_watchdog" and af[0].get("from") is None and af[0].get("to") == "1" and
               {"key": "gpon.onu.lan_watchdog", "by": "module"} in (lr.get("settings") or []) and
               "gpon.onu.lan_watchdog (module)" in (lr.get("line") or ""),
               "the report: applied_fixes key / from / to, last_resort names it (%r %r)" % (af, lr))
            r2 = jcase(s, {"verb": "rescue_try", "key": "gpon.onu.lan_watchdog", "value": "1", "doc": {"findings": [], "stages": []}})
            ck(r2.get("ok") is True and r2.get("code") == "unchanged",
               "the value the unit already stores -> unchanged, nothing written (%r)" % r2)
            u = jcase(s, {"verb": "rescue_undo", "key": "gpon.onu.lan_watchdog"})
            ck(u.get("ok") is True and u.get("code") == "undone" and s.uci("gpon.onu.lan_watchdog") is None and
               not ((s.jget("etc/omci-ng/assistant.state") or {}).get("fixes") or {}),
               "its undo restores the option absent and drops the record (%r)" % u)
        else:
            nodoc = {"findings": [], "stages": []}
            r1 = jcase(s, {"verb": "rescue_try", "key": "gpon.onu.pon_slot", "value": "300", "doc": nodoc})
            r2 = jcase(s, {"verb": "rescue_try", "key": "gpon.onu.asc", "value": "1", "doc": nodoc})
            r3 = jcase(s, {"verb": "rescue_undo", "key": "gpon.onu.start_offset"})
            r4 = jcase(s, {"verb": "rescue_try", "key": "gpon.onu.tvlan", "value": "1:1", "doc": nodoc})
            ck(r1.get("code") == "bad-value" and r1.get("error") and s.uci("gpon.onu.pon_slot") is None,
               "a value the validator refuses -> bad-value, nothing written (%r)" % r1)
            ck(r2.get("code") == "unknown-setting" and r2.get("error") and r4.get("code") == "unknown-setting",
               "no last-resort setting (asc), or a suggested-only one no finding proposes (tvlan) -> unknown-setting (%r %r)" % (r2, r4))
            ck(r3.get("code") == "not-applied" and r3.get("error"), "an undo of a setting never changed here -> not-applied (%r)" % r3)
    finally:
        s.close() if hasattr(s, "close") else None
    return out


# ------------------------------------------------------------------------------------------------------- rescue: the IOP bits
# W1461 LR2: a compatibility bit tried from the list (fixes.uc iop_write / iop_undo) RUN END TO END — the real `omng profile doc`
# and `omng profile import` (the credential scan, the staging, the trial), the real journal (this tree's agent.uc through `omng
# agent`, which installs the file through the real `omng profile import --install-only` and sets gpon.onu.persona), the real
# revert. Stand-ins only for what the sandbox has no copy of: omcid (IOP_OMCID: the library's names, the loader `--check-profile`
# taking every file unless /w/loader.refuse exists, `--profile-export --persona NAME` answering /w/export/NAME.json — omcid's
# resolve of that model), fw_printenv (the agent sandbox's), and the env (OMNG_PROFILE_ROOT is named by fixes.uc itself;
# OMNG_PROFILE_AGENT hands `omng profile`'s journal call to this tree's journal, as agent_test.py does). Each case its own box:
#   iop_model    a line with no custom profile (a library model in force): the bit set in a NEW custom profile on that model,
#                everything else of the model kept, only gpon.onu.persona changed; the list says set by the module; the undo
#                = the journal's revert: every option as before, the profile's file gone
#   iop_custom   a line whose model is the owner's custom profile with other statements (another bit among them): the new
#                profile carries every one of them unchanged and the two bits; the owner's own file byte for byte; the undo as above
#   iop_off      a try of '' turns a bit the model in force carries off (the new profile without it, the rest kept); an undo
#                then is refused (the bit is not one this list switched on)
#   iop_refused  the import refused (the loader): the refusal passed on, NOTHING written — the options, the installed profiles,
#                no trial, no staged or temporary file left
IOP_OMCID = r'''#!/bin/sh
echo "omcid $*" >> /w/calls.log
case "$1" in
--library-names)
	for d in huawei_eg8145v5 fgw6; do echo "d $d"; done
	for f in /w/etc/omci-ng/models/x_*.json; do [ -f "$f" ] && { n=${f##*/}; echo "d ${n%.json}"; }; done
	exit 0;;
--check-profile)
	[ -f /w/loader.refuse ] && { echo '{"ok":false,"error":"device x: a statement this loader does not take","name":null,"devices":0,"stacks":0,"local":[]}'; exit 1; }
	[ "$3" = --resolve ] && { echo '{"ok":true,"error":null,"name":"x","devices":1,"stacks":0,"local":[],"persona":{"v":2,"cells":[]},"owner":{"changes":[],"changes_n":0}}'; exit 0; }
	echo '{"ok":true,"error":null,"name":"x","devices":1,"stacks":0,"local":[]}'; exit 0;;
--profile-export)
	[ "$2" = --persona ] && [ -f "/w/export/$3.json" ] && { cat "/w/export/$3.json"; exit 0; }
	exit 1;;
esac
exit 2
'''
IOP_NODOC = {"findings": [], "stages": []}


def iop_answers():
    """omcid's export answers (as profile_test.py answer_of makes them) for a library model with no template of its own
    (huawei_eg8145v5: its entry and its model from build/personas.json) and for the owner's custom profile x_mine: a model
    stating more than cells (fhtt_hg6240a's classes and port type), another bit (0x01) and its own label"""
    lib = json.load(open(os.path.join(NG, "build/personas.json")))
    mods = {m["id"]: m for m in lib["models"]}
    ent = [d for d in lib["devices"] if d["name"] == "huawei_eg8145v5"][0]
    keep = ("name", "label", "model")
    lm = dict(mods[ent["model"]])
    lib_ans = {"device": {k: ent[k] for k in keep if k in ent}, "model": lm,
               "based_on": {"name": ent["name"], "key": None, "label": ent.get("label")}, "changes": []}
    om = dict(mods["fhtt_hg6240a"], id="x_mine", iop_mask=1)
    own_ans = {"device": {"name": "x_mine", "label": "My ONT", "model": "x_mine"}, "model": om,
               "based_on": {"name": "x_mine", "key": None, "label": "My ONT"}, "changes": []}
    return lib_ans, own_ans


def iop_box(a, work):
    fake = os.path.join(work, "iop_omcid.sh")
    with open(fake, "w") as f:
        f.write(IOP_OMCID)
    os.chmod(fake, 0o755)
    s, at = journal_box(a, work, binds=[(fake, "/usr/sbin/omcid")])
    s.put("usr/sbin/omcid", IOP_OMCID, 0o755)
    s.put("usr/sbin/omng", "#!/bin/sh\nexec /usr/sbin/omng \"$@\"\n", 0o755)          # (fixes.uc runs ROOT/usr/sbin/omng)
    s.put("usr/sbin/agent_tree", "#!/bin/sh\nexec /usr/sbin/omng agent \"$@\"\n", 0o755)
    # the unit's sources the credential scan reads (`omng profile` refuses a scan with a source it cannot read)
    s.put("var/run/omci-ng/sfp_i2c.json", json.dumps({"tool": "sfp_i2c", "sfp_i2c": {"identity": {"vendor_sn": "A0SERIAL0001",
                                                                                                 "gpon_sn": "HWTC12345678"}}}))
    s.put("sys/class/net/lct0/address", "02:11:22:33:44:55\n")
    s.put("etc/openwrt_release", "DISTRIB_ID='OpenWrt'\nDISTRIB_REVISION='r701-test'\n")
    s.put("proc/net/fib_trie", "")
    s.put("proc/net/if_inet6", "")
    lib_ans, own_ans = iop_answers()
    s.put("export/huawei_eg8145v5.json", json.dumps(lib_ans))
    s.put("export/x_mine.json", json.dumps(own_ans))
    line(s, 5, 4)
    return s, at


def iop_persona(s, name, mask=None):
    s.put("var/run/omci-ng/persona.json", json.dumps({"schema": "omci-ng/1", "tool": "omcid", "pid": 555, "updated_s": 1,
                                                       "persona": {"name": name}}))
    if mask is not None:
        s.put("var/run/omci-ng/omcid.json", json.dumps({"schema": "omci-ng/1", "tool": "omcid", "pid": 555, "updated_s": 1,
                                                         "omcid": {"iop_mask": {"value": mask, "source": "profile"}}}))


def iop_files(s):
    d = os.path.join(s.w, "etc/omci-ng/models")
    return {n: open(os.path.join(d, n), "rb").read() for n in sorted(os.listdir(d))} if os.path.isdir(d) else {}


def iop_leftovers(s):
    t = os.path.join(s.w, "tmp")
    return sorted(n for n in os.listdir(t) if n.startswith(("omci_rescue.", "omng_profile."))) if os.path.isdir(t) else []


def iop_doc(s, name, env):
    r = s.sh("OMNG_PROFILE_ROOT=/w /usr/sbin/omng profile doc %s --json" % shlex.quote(name), env=env)
    try:
        return json.loads(json.loads(r.stdout)["text"])
    except (ValueError, KeyError, TypeError):
        return None


def iop_same_but(a, b, drop):
    """the model statements of two profile documents equal but for the members in drop (JSON values: byte for byte as data)"""
    return {k: v for k, v in a.items() if k not in drop} == {k: v for k, v in b.items() if k not in drop}


def rescue_iop_case(a, work, case):
    sys.path.insert(0, os.path.join(NG, "src/agent/test"))
    import agent_test
    out = []
    ck = lambda cond, what: out.append((bool(cond), "rescue %s: %s" % (case, what)))
    env = {"OMNG_PROFILE_AGENT": "/w/usr/sbin/agent_tree"}
    s, _at = iop_box(a, work)
    try:
        if case in ("iop_custom", "iop_off"):
            # the owner's custom profile, installed as the editor installs it (the real applet), and in force
            s.put("tmp/x_mine.json", json.dumps(dict(iop_doc_text(s, "x_mine", env))))
            r = s.sh("OMNG_PROFILE_ROOT=/w /usr/sbin/omng profile import /w/tmp/x_mine.json --install-only --json", env=env)
            s.sh("rm -f /w/tmp/x_mine.json")
            s.sh("uci -c /w/etc/config -t /w/tmp/.uci set gpon.onu.persona=x_mine && uci -c /w/etc/config -t /w/tmp/.uci commit gpon")
            ck("x_mine.json" in iop_files(s) and s.uci("gpon.onu.persona") == "x_mine",
               "set-up: the owner's custom profile x_mine installed and in force (%r)" % r.stdout[-300:])
        model = "x_mine" if case in ("iop_custom", "iop_off") else "huawei_eg8145v5"
        iop_persona(s, model, 1 if case == "iop_off" else None)
        before_uci, before_files = agent_test.uci_state(s), iop_files(s)
        base = iop_doc(s, model, env)
        ck(isinstance(base, dict) and isinstance(base.get("model"), dict),
           "set-up: omng profile doc %s answers the model in force as a document (%r)" % (model, base and list(base)))
        if case == "iop_refused":
            s.put("loader.refuse", "")
            r = jcase(s, {"verb": "rescue_try", "key": "iop:0x10", "value": "1", "doc": IOP_NODOC}, env=env)
            e = s.jget("etc/omci-ng/agent/open.json") or {}
            ck(r.get("ok") is False and r.get("code") == "refused" and "loader does not take" in (r.get("error") or "") and
               r.get("id") == "rescue.iop_0x10",
               "the loader's refusal passed on, its code and words (%r)" % r)
            ck(agent_test.uci_state(s) == before_uci and iop_files(s) == before_files and e.get("state") not in ("trial", "applying")
               and not iop_leftovers(s),
               "nothing half-written: every option, every installed profile as before, no trial, no staged or temporary file (%r %r)"
               % (iop_leftovers(s), e.get("state")))
            return out
        bit, val = (0x01, "") if case == "iop_off" else (0x10, "1")
        key = "iop:0x%02x" % bit
        m0 = base["model"].get("iop_mask", 0) if isinstance(base, dict) else 0
        m1 = (m0 & ~bit) if case == "iop_off" else (m0 | bit)
        want = "x_%s_c%x" % (model.replace("x_", "", 1), m1)
        r = jcase(s, {"verb": "rescue_try", "key": key, "value": val, "doc": IOP_NODOC}, env=env)
        e = s.jget("etc/omci-ng/agent/open.json") or {}
        files = iop_files(s)
        new = json.loads(files[want + ".json"]) if want + ".json" in files else None
        ck(r.get("ok") is True and r.get("code") == "applied" and r.get("mode") == "trial" and r.get("profile") == want and
           r.get("experiment") == e.get("id") and r.get("changes") == [{"option": "gpon.onu.persona", "from": model, "to": want}],
           "applied as the import's trial of the custom profile %s (%r)" % (want, r))
        ck(e.get("state") == "trial" and e.get("note") == "import " + want and s.uci("gpon.onu.persona") == want,
           "the journal's open trial names the import; gpon.onu.persona is the new profile (%r %r)" % (e.get("note"), s.uci("gpon.onu.persona")))
        others = lambda st: [x for x in st if not x.startswith("gpon.onu.persona=")]
        ck(others(agent_test.uci_state(s)) == others(before_uci),
           "every other option as it was (%r)" % sorted(set(agent_test.uci_state(s)) ^ set(before_uci)))
        ck(isinstance(new, dict) and (new.get("model") or {}).get("iop_mask", 0) == m1 and
           iop_same_but(new.get("model") or {}, base["model"], ("iop_mask", "id")),
           "the new profile: the model's every statement kept, the mask %#x (%r)" % (m1, new and new.get("model", {}).get("iop_mask")))
        ck({n: b for n, b in files.items() if n != want + ".json"} == before_files,
           "the profiles installed before are byte for byte as they were (%r)" % sorted(files))
        if case == "iop_off":
            u = jcase(s, {"verb": "rescue_undo", "key": key}, env=env)
            ck(u.get("ok") is False and u.get("code") == "not-applied" and s.uci("gpon.onu.persona") == want,
               "an undo of a bit this list did not switch on is refused, the trial left as it is (%r)" % u)
            return out
        g = jcase(s, {"verb": "rescue_get", "doc": IOP_NODOC}, env=env)
        row = [x for x in g.get("settings") or [] if x.get("key") == key]
        ck(row and row[0]["state"] == {"value": True, "default": False, "set": True, "by": "module"} and
           not [x for x in g.get("settings") or [] if x.get("key") == "iop:0x20"],
           "the list: the bit on, set by the module while its trial is open; the undecoded bit 0x20 is no row (%r)" % row)
        u = jcase(s, {"verb": "rescue_undo", "key": key}, env=env)
        e2 = s.jget("etc/omci-ng/agent/open.json") or {}
        ck(u.get("ok") is True and u.get("code") == "undone" and u.get("profile") == want and e2.get("state") not in ("trial", "applying"),
           "the undo is the journal's revert of that trial (%r)" % u)
        ck(agent_test.uci_state(s) == before_uci and iop_files(s) == before_files and not iop_leftovers(s),
           "the state before, exactly: every option, the profiles installed (the new one gone), no file left (%r %r)"
           % (sorted(set(agent_test.uci_state(s)) ^ set(before_uci)), sorted(iop_files(s))))
    finally:
        s.close() if hasattr(s, "close") else None
    return out


def iop_doc_text(s, name, env):
    """the owner's profile document as the editor saves it: omng profile doc's text (an export document)"""
    return iop_doc(s, name, env) or {}


def test_rescue(R, C, a, work):
    cases = ("identity", "record", "own", "refusals", "iop_model", "iop_custom", "iop_off", "iop_refused")
    res = test_slots.pmap(lambda c: (rescue_iop_case if c.startswith("iop_") else rescue_one)(
        a, tempfile.mkdtemp(prefix="rs.", dir=work), c), cases, rss_mb=200,
                          label="assist rescue")
    for r in res:
        for ok, what in r:
            C.check(ok, what)


# ------------------------------------------------------------------------------------------------- auto: the module's own repair
# W1462 AO (part A) + AO2 (CODES.md §9): fixes.uc auto() in the journal box — THIS tree's journal, the real attempt rule — on documents
# written as a unit's (write_root: sc_deact_omcc's line — a Huawei OLT deactivating a module presented as a Huawei ONT after each
# registration — with the identity document of the model hwtc_eg8010hv6; where the learned version is in force, omcid's own report
# of it: omcc_version source `line` + `learned`, the identity row from `line`). The module's choice lives in ITS OWN options
# (gpon.onu.omcc_learned, _for, _was), never in the owner's gpon.onu.omcc_version. The decision table:
#   fire        no owner setting (the model presents 133, omcid runs 160 by default): the journal's trial of the LEARNED options
#               (the owner's option untouched), the same shape of journal record and attempt as a clicked fix (the case `click`),
#               the record; a second run nothing (applied); the view once omcid runs it (applied_fixes `auto`, the list's row
#               `auto` with what it replaced, the report's last_resort line); the owner's Undo = the journal's revert, the record
#               `undone`; then never again for that line
#   owner       the owner's own 160 (his setting): nothing, the finding still offers the try
#   maker       another maker's identity: no finding, nothing
#   holding     the line in O5 for 2 minutes: nothing
#   spent       an earlier try for the same line state that did not hold: nothing · newstate the same record, another model: tried
#   kept        the module's kept 128, the line fine: nothing; the list says `auto` · identity the model changed since: removed
#               (dropped) · failed the OLT keeps switching it off at 128 too: removed (failed) · ownerover the owner's own value
#               while a learned one is stored: nothing (omcid already runs his: its resolver test, omcid_test_resolve.c)
AUTO_STRIP = ("time_s", "up_ms", "outcome_s", "boot")
LEARNED = ("gpon.onu.omcc_learned", "gpon.onu.omcc_learned_for", "gpon.onu.omcc_learned_was")


def auto_docs(s, scen=None, src="default", persona="hwtc_eg8010hv6", present=133, omcc=None, holding=False, learned=None):
    """learned: omcid's report of a stored learned version — None (none stored) or its state (in_force · another_model · owner)"""
    b = base()
    if scen:
        scen(b)
    om = b["omcid"]["omcid"]
    om.setdefault("omcc_version", {"value": 160, "source": src, "rejected": None})
    om["omcc_version"]["source"] = src
    if omcc is not None:
        om["omcc_version"]["value"] = omcc
    om["omcc_version"]["learned"] = None if learned is None else {
        "value": "128", "for": "hwtc_eg8010hv6", "was": "160", "state": learned,
        "why": "learned on this line: the OLT kept switching the module off at version 160"}
    om.setdefault("identity", {"vendor_id": "HWTC", "ont_version": None, "equipment_id": None, "applied": True, "me6": "kept"})
    frm = {"uci": "unit", "line": "line"}.get(src, "model")
    b["persona"]["persona"] = {"name": persona, "cells": [
        {"id": "omcc", "in_force": {"value": om["omcc_version"]["value"] if src in ("uci", "line") else present, "from": frm}},
        {"id": "vendor_id", "in_force": {"value": om["identity"]["vendor_id"], "from": "model"}}]}
    if holding:
        S(b, "events")["ploam_state"] = {"current": 5, "previous": 4, "since_ms": (NOW - 120) * 1000}
    b["gpon"] = None
    b["trace"] = None
    write_root(s.w, b)
    return b


def auto_uci(s, value, key="gpon.onu.omcc_version"):
    cmd = "uci -c /w/etc/config -t /w/tmp/.uci %s && uci -c /w/etc/config -t /w/tmp/.uci commit gpon"
    s.sh(cmd % (("set %s=%s" % (key, shlex.quote(value))) if value is not None else "-q delete %s" % key))


def auto_learned_put(s, persona="hwtc_eg8010hv6"):
    for k, v in zip(LEARNED, ("128", persona, "160")):
        auto_uci(s, v, k)


def auto_learned(s):
    return tuple(s.uci(k) for k in LEARNED)


def auto_rec_put(s, rec):
    st = s.jget("etc/omci-ng/assistant.state") or {"version": 1, "fixes": {}, "attempts": []}
    st.setdefault("auto", {})["reg.deact_omcc"] = rec
    s.put("etc/omci-ng/assistant.state", json.dumps(st))


def auto_rec_get(s):
    return ((s.jget("etc/omci-ng/assistant.state") or {}).get("auto") or {}).get("reg.deact_omcc")


def auto_journal(s):
    e = s.jget("etc/omci-ng/agent/open.json") or {}
    st = s.jget("etc/omci-ng/assistant.state") or {}
    return ({k: e.get(k) for k in ("state", "keep_if_held", "via")}, e.get("note"),
            [{k: c.get(k) for k in ("target", "to", "effect", "owner")} for c in e.get("changes") or []],
            [{k: v for k, v in x.items() if k not in RESCUE_STRIP and k != "id"} for x in st.get("attempts") or []])


KEPT = {"key": "gpon.onu.omcc_learned", "to": "128", "was": 160, "olt": "HWTC", "vendor": "HWTC",
        "persona": "hwtc_eg8010hv6", "boot": "x", "up_ms": 0, "time_s": 1, "experiment": "E9", "outcome": "kept",
        "why": "the OLT kept switching the module off at version 160", "tried_boot": "x"}


def auto_case(a, work, case):
    out = []
    ck = lambda cond, what: out.append((bool(cond), "auto %s: %s" % (case, what)))
    s, at = journal_box(a, work)
    try:
        boot = at.BOOT1
        if case in ("fire", "click"):
            auto_docs(s, sc_deact_omcc)
            auto_uci(s, None)
            if case == "click":
                doc = jcase(s, {"verb": "view"})
                ck("reg.deact_omcc" in (doc.get("codes") or []), "the finding is on the line (%r)" % doc.get("codes"))
                d = json.load(open(os.path.join(GOLDEN, "deact_omcc.json")))
                r = jcase(s, {"verb": "apply", "id": "reg.deact_omcc", "doc": d})
                ck(r.get("code") == "applied" and r.get("mode") == "trial" and s.uci("gpon.onu.omcc_version") == "128" and
                   auto_learned(s) == (None, None, None),
                   "the OWNER's click: his option 128 on trial, the module's own options untouched (%r)" % r)
                out.append(("journal", auto_journal(s)))
                return out
            r = jcase(s, {"verb": "auto"})
            rec = auto_rec_get(s) or {}
            ck(r.get("ok") is True and r.get("code") == "tried" and (r.get("apply") or {}).get("mode") == "trial" and
               auto_learned(s) == ("128", "hwtc_eg8010hv6", "160") and s.uci("gpon.onu.omcc_version") is None,
               "tried: the journal's trial of the LEARNED options (128, the model, 160); the owner's option untouched (%r)" % r)
            ck({k: rec.get(k) for k in ("key", "to", "was", "olt", "vendor", "persona", "outcome", "tried_boot")} ==
               {"key": "gpon.onu.omcc_learned", "to": "128", "was": 160, "olt": "HWTC", "vendor": "HWTC",
                "persona": "hwtc_eg8010hv6", "outcome": "trial", "tried_boot": boot} and rec.get("experiment") == "E1" and
               "160" in (rec.get("why") or ""), "the record: by the module, for this line, its experiment (%r)" % rec)
            out.append(("journal", auto_journal(s)))
            r2 = jcase(s, {"verb": "auto"})
            ck(r2.get("code") == "nothing" and "applied" in (r2.get("why") or ""), "a second run: nothing, applied (%r)" % r2)
            # omcid has resolved it (its report: source line, learned in force)
            auto_docs(s, sc_deact_omcc_128, src="line", omcc=128, learned="in_force")
            v = jcase(s, {"verb": "view"})
            af = [x for x in v.get("applied_fixes") or [] if x.get("id") == "auto.deact_omcc"]
            lr = v.get("last_resort") or {}
            ck(len(af) == 1 and af[0].get("mode") == "auto" and af[0].get("by") == "module" and af[0].get("was") == 160 and
               af[0].get("to") == "128" and af[0].get("key") == "gpon.onu.omcc_learned" and
               "gpon.onu.omcc_version (auto)" in (lr.get("line") or ""),
               "the view, from omcid's report alone: ONE applied_fixes entry auto (what it replaced), last_resort auto (%r %r)" % (af, lr))
            g = jcase(s, {"verb": "rescue_view"})
            row = [x for x in g.get("settings") or [] if x.get("key") == "gpon.onu.omcc_version"]
            ck(row and (row[0].get("state") or {}).get("by") == "auto" and (row[0].get("state") or {}).get("set") is False and
               ((row[0].get("state") or {}).get("chosen") or {}).get("was") == 160,
               "the list's row: chosen by the module, at version 160 before, the owner's option not set (%r)" % row)
            u = jcase(s, {"verb": "rescue_undo", "key": "gpon.onu.omcc_version"})
            rec = auto_rec_get(s) or {}
            ck(u.get("ok") is True and u.get("code") == "undone" and auto_learned(s) == (None, None, None) and
               s.uci("gpon.onu.omcc_version") is None and rec.get("outcome") == "undone" and
               not s.exists("etc/omci-ng/agent/open.json"),
               "the owner's Undo: the journal's revert, the learned options gone, the record undone (%r %r)" % (u, rec.get("outcome")))
            auto_docs(s, sc_deact_omcc)
            r3 = jcase(s, {"verb": "auto"})
            ck(r3.get("code") == "nothing" and "before" in (r3.get("why") or "") and auto_learned(s) == (None, None, None),
               "after the owner's Undo: never again for this line (%r)" % r3)
        elif case == "owner":
            auto_docs(s, sc_deact_omcc, src="uci")
            auto_uci(s, "160")
            r = jcase(s, {"verb": "auto"})
            v = jcase(s, {"verb": "view"})
            ck(r.get("code") == "nothing" and "owner" in (r.get("why") or "") and s.uci("gpon.onu.omcc_version") == "160" and
               "reg.deact_omcc" in (v.get("codes") or []) and auto_rec_get(s) is None and auto_learned(s) == (None, None, None),
               "the owner's own 160: nothing, no record, the finding still offers it (%r)" % r)
        elif case == "maker":
            auto_docs(s, sc_deact_omcc_other_maker)
            auto_uci(s, None)
            r = jcase(s, {"verb": "auto"})
            ck(r.get("code") == "nothing" and auto_learned(s) == (None, None, None), "another maker: nothing (%r)" % r)
        elif case == "holding":
            auto_docs(s, sc_deact_omcc, holding=True)
            auto_uci(s, None)
            r = jcase(s, {"verb": "auto"})
            ck(r.get("code") == "nothing" and "holding" in (r.get("why") or ""), "O5 for 2 minutes: nothing (%r)" % r)
        elif case in ("spent", "newstate"):
            auto_docs(s, sc_deact_omcc)
            auto_uci(s, None)
            auto_rec_put(s, dict(KEPT, outcome="reverted", persona="hwtc_eg8010hv6" if case == "spent" else "hwtc_hg8010h",
                                 boot="y", tried_boot="y"))
            r = jcase(s, {"verb": "auto"})
            if case == "spent":
                ck(r.get("code") == "nothing" and "before" in (r.get("why") or "") and auto_learned(s) == (None, None, None),
                   "a try for this line state that did not hold: nothing (%r)" % r)
            else:
                ck(r.get("code") == "tried" and auto_learned(s)[0] == "128", "the same record for another model: tried (%r)" % r)
        elif case in ("kept", "identity", "failed", "ownerover"):
            auto_uci(s, None)
            auto_learned_put(s)
            if case == "kept":
                auto_docs(s, None, src="line", omcc=128, learned="in_force")
            elif case == "identity":
                auto_docs(s, None, persona="hwtc_hg8245h", learned="another_model")
            elif case == "failed":
                auto_docs(s, sc_deact_omcc_128, src="line", omcc=128, learned="in_force")
            else:
                auto_uci(s, "162")
                auto_docs(s, None, src="uci", omcc=162, learned="owner")
            auto_rec_put(s, dict(KEPT, boot=boot, tried_boot=boot))
            r = jcase(s, {"verb": "auto"})
            rec = auto_rec_get(s) or {}
            if case == "kept":
                g = jcase(s, {"verb": "rescue_view"})
                row = [x for x in g.get("settings") or [] if x.get("key") == "gpon.onu.omcc_version"]
                ck(r.get("code") == "nothing" and rec.get("outcome") == "kept" and auto_learned(s)[0] == "128" and
                   row and row[0]["state"].get("by") == "auto",
                   "the module's kept 128, the line fine: nothing, still the module's (%r %r)" % (r, row))
            elif case == "ownerover":
                ck(r.get("code") == "nothing" and rec.get("outcome") == "kept" and s.uci("gpon.onu.omcc_version") == "162" and
                   auto_learned(s)[0] == "128",
                   "the owner's own value over a stored learned one: nothing, both kept (omcid runs his) (%r %r)" % (r, rec))
            else:
                want = "dropped" if case == "identity" else "failed"
                ck(r.get("ok") is True and r.get("code") == "expired" and rec.get("outcome") == want and
                   auto_learned(s) == (None, None, None) and not s.exists("etc/omci-ng/agent/open.json"),
                   "removed (%s): the learned options gone, a permanent change through the journal (%r %r)" % (want, r, rec))
    finally:
        s.close()
    return out


def ds8_doc(pl, tl, mib, tick, owner):
    """W1462 AO: one logger tick of the line filed as 2026-12-06_r696_ds8_omcc160_b (fixtures/ds8_160: its PLOAM ring and O-state
    timeline merged over the run, its ticks, the MIB resets / uploads its OMCI recording keeps — a LOWER bound: the recording lost
    #18933-#24856), as the unit's documents at that tick: the r582 replay's shape, plus omcid's OMCC (the owner's 160, or the
    model's 133 presented and 160 run by default), the Huawei identity and the MIB state"""
    b = r582_doc(pl, tl, tick, "merged")
    t_ms, shift = tick["t_ms"], NOW * 1000 - tick["t_ms"]
    om = b["omcid"]["omcid"]
    om["omcc_version"] = {"value": 160, "source": "uci" if owner else "default", "rejected": None}
    om["identity"] = {"vendor_id": "HWTC", "ont_version": None, "equipment_id": None, "applied": True, "me6": "kept"}
    ups = [m["t_s"] * 1000 for m in mib if m["kind"] == "upload" and m["t_s"] * 1000 <= t_ms]
    rs = [m["t_s"] * 1000 for m in mib if m["kind"] == "reset" and m["t_s"] * 1000 <= t_ms]
    om["mib_state"] = {"gen": 1, "data_sync": 0, "me_count": 200, "resets": {"olt": len(rs), "cli": 0, "reregister": 0},
                       "last_reset": {"mono_ms": (rs[-1] + shift) if rs else 0, "by": "olt"},
                       "upload": {"active": False, "last_mono_ms": (ups[-1] + shift) if ups else 0}}
    b["persona"]["persona"] = {"name": "hwtc_eg8010hv6", "cells": [
        {"id": "omcc", "in_force": {"value": 160 if owner else 133, "from": "unit" if owner else "model"}},
        {"id": "vendor_id", "in_force": {"value": "HWTC", "from": "model"}}]}
    b["gpon"] = None
    b["trace"] = None
    return b


def auto_replay(a, work, owner):
    """the filed 160 session, tick by tick, auto() at EVERY tick (a superset of the monitor's wakes) in ONE box"""
    out = []
    name = "auto replay ds8 160 (%s)" % ("the owner's 160, as recorded" if owner else "no owner setting: the model's 133")
    pl = [dict(mono_ms=int(r["mono_ms"]), last_ms=int(r["last_ms"]), count=int(r["count"]), dir=r["dir"], id=int(r["id"]),
               name=r["name"], onu_id=None if r["onu_id"] in ("None", "") else int(r["onu_id"]), info=r.get("info", ""), k=k)
          for k, r in enumerate(ds8_tsv("ploam.tsv"))]
    tl = [dict(mono_ms=int(r["mono_ms"]), previous=int(r["previous"]), state=int(r["state"]), source=r["source"])
          for r in ds8_tsv("timeline.tsv")]
    ticks = [dict(t_ms=int(round(float(r["uptime_s"]) * 1000)), onu_id=int(r["onu_id"]), tick=r["tick"]) for r in ds8_tsv("series.tsv")]
    mib = [dict(kind=r["kind"], t_s=int(r["t_s"])) for r in ds8_tsv("mib.tsv")]
    s, at = journal_box(a, work)
    seen = []
    try:
        auto_uci(s, "160" if owner else None)
        for tk in ticks:
            write_root(s.w, ds8_doc(pl, tl, mib, tk, owner))
            v = jcase(s, {"verb": "view"})
            r = jcase(s, {"verb": "auto"})
            seen.append((tk["tick"], tk["t_ms"] / 1000.0, "reg.deact_omcc" in (v.get("codes") or []), r.get("code"), r.get("why")))
        opt_after = s.uci("gpon.onu.omcc_version")
        learned_after = auto_learned(s)
    finally:
        s.close()
    tried = [x for x in seen if x[3] == "tried"]
    fnd = [x for x in seen if x[2]]
    if a.verbose:
        for x in seen:
            print("%s %s %7.2f s finding %s auto %s (%s)" % (name, x[0], x[1], x[2], x[3], x[4]))
    if owner:
        out.append((not tried and len(fnd) > 0 and opt_after == "160" and learned_after == (None, None, None),
                    "%s: the finding offers 128 at %d tick(s), the module repairs nothing, the owner's 160 kept (%r)" %
                    (name, len(fnd), [(x[0], x[3]) for x in seen])))
    else:
        out.append((len(tried) == 1 and len(fnd) > 0 and tried[0][0] == fnd[0][0] and opt_after is None and
                    learned_after == ("128", "hwtc_eg8010hv6", "160"),
                    "%s: the repair fires ONCE, at the first tick the finding holds — tick %s at %.2f s; the learned options "
                    "written, the owner's option untouched (%r %r %r)" %
                    (name, tried[0][0] if tried else "-", tried[0][1] if tried else -1, [(x[0], x[2], x[3]) for x in seen],
                     opt_after, learned_after)))
    out.append(("seen", seen))
    return out


def ds8_tsv(name):
    rows = [l.rstrip("\n").split("\t") for l in open(os.path.join(HERE, "fixtures", "ds8_160", name), encoding="utf-8") if l.strip()]
    return [dict(zip(rows[0], r)) for r in rows[1:]]


def test_auto(R, C, a, work):
    cases = ("fire", "click", "owner", "maker", "holding", "spent", "newstate", "kept", "identity", "failed", "ownerover")
    jobs = [("case", c) for c in cases] + [("replay", False), ("replay", True)]
    res = test_slots.pmap(lambda j: auto_case(a, tempfile.mkdtemp(prefix="au.", dir=work), j[1]) if j[0] == "case" else
                          auto_replay(a, tempfile.mkdtemp(prefix="au.", dir=work), j[1]), jobs, rss_mb=200, label="assist auto")
    jr = {}
    for (kind, c), r in zip(jobs, res):
        for ok, what in r:
            if ok == "journal":
                jr[c] = what
            elif ok == "seen":
                pass
            else:
                C.check(ok, what)
    # the module's own try and the owner's click: the same journal path (state, keep_if_held, via module, the attempt counted the
    # same way) — each its own note and its own target: the module's learned options, the owner's option (W1462 AO2)
    f, c = jr.get("fire"), jr.get("click")
    C.check(f is not None and c is not None and f[0] == c[0] and f[0].get("keep_if_held") is True and f[0].get("via") == "module" and
            f[3] == c[3] and f[1] == "Connection assistant: auto.deact_omcc (reg.deact_omcc)" and
            c[1] == "Connection assistant: reg.deact_omcc (reg.deact_omcc)" and
            [x["target"] for x in f[2]] == ["uci:" + k for k in LEARNED] and [x["target"] for x in c[2]] == ["uci:gpon.onu.omcc_version"] and
            f[2][0].get("effect") == c[2][0].get("effect") == "reregister",
            "auto: the module's try = the click's journal path and attempt, on its own options (%r / %r)" % (f, c))


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--rootfs", default=ROOTFS)
    ap.add_argument("--lib", default=ASSIST, help="the directory holding diagnose.uc / fixes.uc / omci_assist.uc")
    ap.add_argument("--work", default=None)
    ap.add_argument("--only", default="", help="groups: refusals,scenarios,cli,robust,fixes,trace,replay,journal,rescue,auto")
    ap.add_argument("--trace-cli", default=os.path.join(NG, "build/mips/omci_trace"), help="group trace: the MIPS omci_trace")
    ap.add_argument("--mkring", default=os.path.join(NG, "build/mips/trace_mkring"), help="group trace: the MIPS trace_mkring")
    ap.add_argument("--corpus", default=os.path.join(TOP, "port_scoping/tester_logs"), help="group trace: the tester recordings")
    ap.add_argument("--omng", default=os.path.join(NG, "build/mips/omng"),
                    help="group fixes: the MIPS omng — the sandbox's config_onu hands key_check (the option validator) to it")
    ap.add_argument("--update-golden", action="store_true")
    ap.add_argument("--stop-at-first", action="store_true",
                    help="a mutant's run (mutate_assist.py): stop at the first failing check, named on the line "
                         "'assist_test: first failing check: …' (rc 1); a run with no failing check runs every check")
    ap.add_argument("--first-check", default="",
                    help="with --stop-at-first: the check that decided the last run of the same mutant — its scenario is "
                         "diagnosed and judged first (an order only)")
    ap.add_argument("-v", "--verbose", action="store_true")
    a = ap.parse_args()
    a.lib = os.path.abspath(a.lib)
    a.omng = os.path.abspath(a.omng)
    a.src_lib = a.lib                # group refusals reads the SOURCES (ucode_bc below replaces a.lib with bytecode)
    # E4: the knowledge base beside diagnose.uc (installed: /usr/share/omci-ng/assist/kb.uc + kb.json), else src/kb
    kb = a.lib if os.path.exists(os.path.join(a.lib, 'kb.uc')) else os.path.join(NG, 'src/kb')
    if ucode_bc.enabled():           # W657: diagnose.uc / fixes.uc / omci_assist as the image ships them
        a.lib = ucode_bc.compile_flat({os.path.join(a.lib, 'diagnose.uc'): 'usr/share/omci-ng/assist/diagnose.uc',
                                       os.path.join(a.lib, 'fixes.uc'): 'usr/share/omci-ng/assist/fixes.uc',
                                       os.path.join(a.lib, 'mem_admit.uc'): 'usr/share/omci-ng/assist/mem_admit.uc',
                                       os.path.join(a.lib, 'omci_assist.uc'): 'usr/bin/omci_assist',
                                       os.path.join(kb, 'kb.uc'): 'usr/share/omci-ng/assist/kb.uc'},
                                      a.rootfs, 'assist_test lib')
        shutil.copy(os.path.join(kb, 'kb.json'), os.path.join(a.lib, 'kb.json'))
    R = Runner(a)
    if not R.ok():
        print("BROKEN PROBE: no target ucode at %s or no qemu-mips-static" % R.ucode)
        return 2
    only = set(x for x in a.only.split(",") if x) or {"refusals", "scenarios", "cli", "robust", "fixes", "trace", "replay", "journal",
                                                    "rescue", "auto"}
    if ("fixes" in only or "journal" in only or "rescue" in only or "auto" in only) and not os.access(a.omng, os.X_OK):
        print("BROKEN PROBE: group fixes needs the MIPS omng (the option validator) at %s" % a.omng)
        return 2
    work = a.work or tempfile.mkdtemp(prefix="assist_test.")
    C = Checks(a.verbose, stop=a.stop_at_first)
    per = {}
    try:
        for g, fn in (("refusals", test_refusals), ("scenarios", test_scenarios), ("cli", test_cli), ("robust", test_robust),
                      ("fixes", test_fixes), ("trace", test_trace), ("replay", test_replay), ("journal", test_journal),
                      ("rescue", test_rescue), ("auto", test_auto)):
            if g not in only:
                continue
            if g == "cli" and "scenarios" not in only:
                test_scenarios(R, Checks(False), a, work)     # the CLI group reads a scenario root
            n0 = C.n
            fn(R, C, a, work)
            per[g] = C.n - n0
    except mutlib.Decided as e:          # --stop-at-first: the groups' finally blocks have run (sandboxes closed)
        if not a.work:
            shutil.rmtree(work, ignore_errors=True)
        print("assist_test: first failing check: %s" % e.check)
        print("RESULT stopped at the first failing check, after %d checks" % C.n)
        return 1
    if not a.work:
        shutil.rmtree(work, ignore_errors=True)
    empty = [g for g, n in per.items() if n == 0]
    print("RESULT %d checks, %d failed%s" % (C.n, len(C.failed), "".join(" [%s %d]" % kv for kv in per.items())))
    if empty:
        print("BROKEN PROBE: group(s) ran no check: %s" % ", ".join(empty))
        return 2
    return 1 if C.failed else 0


if __name__ == "__main__":
    sys.exit(main())
