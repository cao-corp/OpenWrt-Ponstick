#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""profile_sweep.py — THE SWEEP of the identity redesign's step 5 (W1334 §5.5, W1372): the layers (owner -> model -> family ->
module) as the resolver now builds them, against the previous step's resolver, BOTH SIDES REAL — each tree's own loader and
resolver (tools/corpus/profile_rt, built from that tree by its profile_roundtrip.build) over a root per case made by that tree's
profile_roundtrip.make_root with that tree's own built library. The proof that step 5 changed the FORM of the rules and not one
of their results (W1374's ruling_measure.py proved the restated RULE as a model; this proves the build).
EACH SIDE IN ITS OWN PROCESS (W1334 part T15): a side is a process of this tool (`--side-worker`, `python3 -I`) that loads ITS
tree's profile_roundtrip and every module that one imports — lib_dist, profile_fields_src, ident_cells, its corpus_run — and
answers the harness's requests (build, the case list, make_root + resolve + the custom profile's reading + the policy in force,
the vocabulary). The harness itself imports no module of either tree. Until T15 both sides ran in ONE interpreter, where a
module name is cached once: the new side's make_root ran on the OLD tree's lib_dist (on the first merge point's head it died —
DOC_DIRS —, on earlier heads it ran mixed without saying). THE PROOF, every run: each side's modules — every module it holds and
every module its round trip's globals reach whose file lies in either tree — are printed with their paths at the head of the
result and checked: a module of the OTHER tree is BROKEN PROBE (rc 2); checked again after the run (a module loaded on the way).

THE CASES (W1374 ruling_measure.py's list, its corpus half the old tree's profile_roundtrip.cases()):
  none / generic        no device (an identity no device names) and `generic`, under every serial maker code a family names,
                        under ALCL and MSTC (no family names them) and under none
  name:<d>              every device of the library by name, under the same serial codes
  identity:<d>          every automatic device by its own identity, under the same serial codes
  switch:…              the owner's fact switch (stated in r683's persona_fact grammar, the cases' notation: each side is
                        handed it in its own form) on every fact of every family, both signs, both scopes, with no device
                        and under that family's devices
  accept:…              the owner's answer rule (strict / promiscuous, alone and with +unknown_class_4) with no device under every
                        serial code and under every device with evidence of its own, by name
  retired:<opt>=<v>@…   (W1334 §5.6 part O3) THE TABLE OF THE NINE RETIRED OPTIONS: every value form each one's registry row took
                        — the twelve quirk words both signs and r683's get_undefined chain, the three answer rules, Dying Gasp
                        0 / 1, the card identity 0 / 1 / all, the IOP mask's number forms, the fact words of both scopes both
                        signs, class / attr / answer rows — under no device (HWTC), `generic` (ZTEG) and a model with a policy of
                        its own by name: the old value, its item(s) in the custom profile, the SAME resolved view
  corpus:<session>      every corpus session's configuration as the corpus gate replays it
THE VIEW compared, case by case: the family layer (its name, and whether the model or the serial gives it), the answer rule (its
value and who states it), Dying Gasp (the same), every fact row (layer, kind, evidence, n, items, in force, why not), the policy
words in force, every CELL (id, its bytes — else its value —, who gives it). EACH SIDE'S DOCUMENT IN ITS OWN FORM (W1334 part
R3b): a persona with cells[] (persona.json since part O5a) is read by row id — the row's in_force, the answer rule and Dying Gasp
their rows `unsupported` / `dying_gasp`; an older tree's (no cells[]: MP2's T0) by presented[], accept / accept_from, dying_gasp
/ dying_gasp_from, its words through the tool's literals (ACCEPT_ITEM, DG_WORD; CELL_FROM: the owner's two layers are one word,
owner, in presented[].from). A row the older side states and the new side's cells[] has no row for (ident_pad) is NOT
COMPARED — counted by id on the result's last line, never a difference. The old side's words read through THE FIXED RENAMES of §5.5 — `device` -> `model`,
`stack` -> `family` (`persona.stack` -> `persona.family`, its `stack` member -> `software`), the two `why` texts that named the
device, r683's twelve quirk words -> the policy's items — and nothing else. They are the TOOL'S OWN LITERALS (W1334 §5.5.2
F3), never read from the tree under test. A case of the old side that sets persona_stack is never generated (the option is gone: §5.5).
EACH SIDE ITS OWN FORM (W1334 §5.6 part O3; W1421 A2, part T19): r683's nine options (persona_quirk, _accept, _fact, _class,
_attr, _answer, _dying_gasp, cp_hw_ver_sync, omci_iop_mask) are handed to EACH side in the form THAT side's OWN registry reads —
read from its option table (src/common/gpon_keys.h through its tree's tools/gpon_keys_src.py, in its own process), never from a
commit: an option whose row it holds (gpon.onu.OPT) as the option; else, where it holds the custom profile's list row
(gpon.@profile.LIST and .base), as a CUSTOM PROFILE (`config profile 'u_sw'`, gpon.onu.persona naming it, its base the case's
persona): `list policy` (unsupported=, dying_gasp=, card_identity=, iop_mask=, and the slots / behaviours the quirk rows set),
`list fact` (±model|family.KIND: device -> model, stack -> family, quirks -> policy), `list class` / `attr` / `answer` (the
same rows); neither = BROKEN PROBE. Each side's forms are printed at the result's head. Until T19 the old side always got the
options and the new side always the profile: on a T0 that had itself retired the options (from part O3 on) every case setting
one compared the old side's model alone with the new side's intent. The translation is the tool's own literals (ACCEPT_ITEM,
DYING_GASP_ITEM, SWITCH_LAYER, SWITCH_KIND) — but the quirk rows: r683's words were RELATIVE (a -WORD the layer lacks did nothing;
several get_undefined words, the layer's and the owner's, resolved by r683's chain 9_masks, 1, 9_bare, 3), so their items are
what the words CHANGE, computed from the OLD side, through THE vocabulary (the new side's tools/profile_fields_src.py
vocabulary()): where the old side reads r683's option, off its own document (the policy in force rebuilt from its words against
the layers' policy); where it reads the custom profile, r683's words applied to its resolver's policy in force for the case
WITHOUT them — slot by slot and behaviour by behaviour. THE POLICY IN FORCE is the resolver's own wherever the side's round trip
reads it (profile_roundtrip.policy_in_force over profile_rt resolve's `policy_in_force`: the slots and behaviours it laid) —
never rebuilt where it can be read (a rebuild adds an applied row's item itself, and a resolver that judged an owner's item and
never laid it passed: control o3-slot-item-ignored); a tree whose round trip has none (before part O3) is rebuilt from its r683
words (old_policy_in_force). A policy fact's items compare as a SET. The view adds Dying Gasp (value, who) and the owner's rows of
the other eight options as the resolver judged them (field, item, state) — read from each side's OWNER member (W1419 P1:
owner.json's, by the side's own round trip's owner_of; a tree from before owner.json: its persona's rows); a row of an r683 option
(uci gpon.onu.…) stated as the custom profile's item, a refused item compared as the item the case wrote at that place (the
document names it by list and place, never quoting it). A SIDE'S CUSTOM PROFILE IS READ, OR THE CASE IS BROKEN (that tree's
profile_roundtrip.profile_read — called in the form its first parameter declares: the resolved line since W1419 P1, its persona
before —: the option names it, not rejected, its base the model in force, a row for every item): a profile nobody read would
resolve the model alone — part O3's reviewer found the host reader refusing the section, so every such case had measured nothing.

    profile_sweep.py --old-tree T0 [--new-tree T1] --work DIR [--only SUBSTR] [--stock2 DIR] [-v]
                                                              T1 = the tree under test (default: the tree this tool lives in)
    profile_sweep.py --old-tree T0 [--new-tree T1] --work DIR --selftest
                                                              FIRST the view's forms (the tool's own tree's
                                                              sweep_fixtures documents, each read as an older
                                                              tree's document and as
                                                              cells[] alone: one view, ident_pad NOT COMPARED —
                                                              fails: rc 1, nothing else run), then the clean
                                                              sweep, then — ONLY when it is 0 — the
                                                              positive controls (a clean sweep that differs: rc 1, "the clean
                                                              sweep differs — the controls are not judged"):
                                                              SHARED-INTERPRETER — both trees' round trips loaded into ONE
                                                              interpreter in the order the tool used until T15: the module
                                                              check must name a module of the other tree (T0 against itself:
                                                              a second COPY of T0 at another path; one path cannot show it:
                                                              NOT CAUGHT, said so) · the new tree's resolver rebuilt from a copy
                                                              of its sources with ONE ruling of §5.5 undone — S1 a family's
                                                              `answers` taken as its answer rule · S2 the pick by name applying
                                                              the family's held statements · S3 the serial not read while a
                                                              model is in force · S4 the cell loop without the family · O3 the
                                                              custom profile's slot item judged and never laid (each needle the
                                                              ruling's line; a line since rewritten also matches in its earlier
                                                              form, EARLIER_FORMS: exactly one form once) · the tool's
                                                              translation with two answer rules swapped and its renames with
                                                              two quirk words swapped, ON THE SIDE UNDER TEST ALONE · THE FORM:
                                                              the old side handed the form its registry retired (r683's options
                                                              where it reads the profile; a T0 that retired none: the new side)
                                                              — the accept / retired cases it differs on are counted, the ones an
                                                              intent leaves unchanged listed: each must make a case differ ·
                                                              profile_rt's UCI reader refusing the section (as
                                                              until part O3): the tool's OWN ERROR on the first case with a
                                                              custom profile. A control reaches only the cases holding its
                                                              subject (S3 a model under another maker's serial; the swaps the
                                                              accept / quirk cases), so `--only` can starve one
T0 / T1 are built trees (`make -s library` in each; T0 a `git archive` copy is enough). stock2's rootfs: as T1's
profile_roundtrip.stock2_dir finds it — or --stock2 DIR. THE CORPUS CASES are T0's: its profile_roundtrip.cases() with ITS OWN
corpus_run (the sessions under T0's port_scoping/tester_logs: link them into an archive copy); both sides get the same
configurations (until T15 T0's cases() read them through T1's corpus_run).
rc 0 no case differs (selftest: the clean sweep 0 and every control caught) · 1 a case differs (selftest: the clean sweep differs
and no control is judged, or a control not caught — its last line says which) · 2 BROKEN PROBE (a tree does not build, a library is not built, a
resolve fails, a side's own code fails, a side holds a module of the other tree, a side's registry reads an option in neither
form, a custom profile not read, a mutant's needle not once, no case ran) · 3 usage (an unknown option is named).
LIMITS: it compares what the two resolvers RESOLVE — the persona document of each case — not the wire (the corpus gate's) and
not a request's answer; a cell the new side's cells[] has no row for is not compared (ident_pad: the padding in force has no
cells[] row — said on the result's NOT COMPARED line); R1's match by identity is each side's own. The sweep's cases are the rule's axes, not every
configuration: an owner's row other than the fact switch and the answer rule is the round trip's (profile_roundtrip.py). The
form is chosen per OPTION from the registry's rows: it does not see a side whose table holds a row its reader ignores (the
registry and the reader disagreeing is gpon_keys_check's); where both sides read the custom profile the translation of r683's
values is the tool's own, handed to both alike — a wrong literal there moves no comparison (the swap controls show only that the
side under test's items reach the view). A quirk word that changes nothing on its case gives no item and no difference. The
module proof is by FILE PATH: two trees at one path, or a tree's code reading the other's files by an absolute path without
importing them, are not seen; the harness's own file (the side process's __main__) is exempt — it imports nothing of a tree,
which the harness's own check of its process proves."""
import argparse
import collections
import importlib.util
import inspect
import json
import os
import re
import subprocess
import sys
import types

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.path.abspath(os.path.join(HERE, "..", ".."))
# (no module of either tree is imported here: the NEW side's vocabulary comes from its own process — VOCAB, read once)
SIDE_WORKER = "--side-worker"   # (internal) argv of one side's process: --side-worker TREE TAG TREES…
SHARED_FORM = "--shared-form"   # (internal, the selftest's control) both trees in one interpreter: --shared-form OLD NEW
SELF = os.path.realpath(__file__)
SERIALS = (None, "HWTC", "ZTEG", "FHTT", "PTIN", "ALCL", "MSTC")
SN = "C0DE0001"
# THE OLD SIDE's fact words (r683's persona_fact grammar of the frozen tree the old side runs — W1334 §5.5 "The fact kinds": an
# instrument's fixed map is its own; it leaves with that side). The new side's kinds are profile_fields.h PROFILE_FACTS'.
OLD_FACT_WORDS = ("known_classes", "success_classes", "absent_classes", "refusals", "fixed_answers", "classes", "quirks",
                  "ext_lengths", "omcc")
# r683's nine options (part O3 retired them): each side is handed them in the form its registry reads (forms_of) — the tool's literals
RETIRED = ("persona_quirk", "persona_accept", "persona_fact", "persona_class", "persona_attr", "persona_answer",
           "persona_dying_gasp", "cp_hw_ver_sync", "omci_iop_mask")
PROFILE = "u_sw"
ACCEPT_ITEM = {"default": "default", "strict": "refuse", "promiscuous": "success"}
DYING_GASP_ITEM = {"0": "off", "1": "on"}
SWITCH_LAYER = {"device": "model", "stack": "family"}
SWITCH_KIND = {"quirks": "policy"}   # (r683's `omcc` is the cell row of the same id)
ROW_LISTS = (("persona_class", "class"), ("persona_attr", "attr"), ("persona_answer", "answer"))
# each retired option's list in the custom profile (its registry row gpon.@profile.LIST: the side reads that form, forms_of)
PROFILE_LIST = dict([(k, "policy") for k in ("persona_quirk", "persona_accept", "persona_dying_gasp", "cp_hw_ver_sync",
                                            "omci_iop_mask")] + [("persona_fact", "fact")] + list(ROW_LISTS))
# the owner's rows compared beside the policy in force (field, item, state): every retired option's but the quirk rows'
ROW_FIELDS = ("class_set", "class_facts", "fixed_answers", "fact_switches", "accept", "dying_gasp", "card_identity", "iop_mask")
# THE FIXED RENAMES (W1334 §5.5): the old document's words as the new one says them
LAYER = {"device": "model", "stack": "family", "owner": "owner", "module": "module", "model": "model", "family": "family"}
WHY = {"the device answers by its own rule": "the profile answers by its own rule",
       "the device states its own": "the model states its own"}
# ... and the twelve quirk words as the policy's items — the tool's OWN literals, written from §5.5's table (W1334 §5.5.2 F3:
# an instrument that takes its expected map from the code it checks measures nothing on that axis; the selftest swaps two)
ITEM_OF = {"ext_vlan_tpid_8100": "ext_vlan_tpid_8100", "table_get_with_others": "table_with_others=all",
           "cp_vendor_from_mib": "cp_vendor_from_mib", "cp_type_any": "cp_type_any", "dyn_pwr_later": "dyn_pwr_later",
           "ani_g_test_any_select": "ani_g_test_any_select", "unknown_class_4": "unknown_class=4",
           "absent_instance_5": "absent_instance=5", "get_undefined_attr_1": "get_undefined=1",
           "get_undefined_attr_3": "get_undefined=3", "get_undefined_attr_9_bare": "get_undefined=9_bare",
           "get_undefined_attr_9_masks": "get_undefined=9_masks"}
# r683's chain over SEVERAL get_undefined words set (the layer's and the owner's): the slot runs the first of these (W1334 §5.5's
# table, omcid_me_base.c:159-176 at r683) — the old side's policy in force, the tool's own literal
OLD_GET_UNDEFINED_CHAIN = ("get_undefined=9_masks", "get_undefined=1", "get_undefined=9_bare", "get_undefined=3")
# the selftest's control of the renames: two of them swapped, the sweep must then differ
RENAME_SWAP = ("unknown_class_4", "absent_instance_5")


class Broken(Exception):
    pass


def load_rt(tree, tag):
    p = os.path.join(tree, "omci-utils-ng", "tools", "corpus", "profile_roundtrip.py")
    if not os.path.isfile(p):
        raise Broken("%s has no tools/corpus/profile_roundtrip.py" % tree)
    spec = importlib.util.spec_from_file_location("prt_%s" % tag, p)
    m = importlib.util.module_from_spec(spec)
    sys.modules["prt_%s" % tag] = m
    spec.loader.exec_module(m)
    return m


def library_of(tree):
    p = os.path.join(tree, "omci-utils-ng", "build", "personas.json")
    if not os.path.isfile(p):
        raise Broken("%s is not built (make -s library in %s/omci-utils-ng)" % (p, tree))
    return json.load(open(p, encoding="utf-8"))


def families_of(lib):
    """the family entries of a library (format 3: `stacks`; format 4: `families`)"""
    return lib.get("families") if "families" in lib else lib.get("stacks") or []


def family_codes(f):
    return f.get("maker_codes") or f.get("prefixes") or []


def statements(f):
    """the fact kinds a family entry states (a fact {v, evidence}, or rows)"""
    out = set()
    for k in ("quirks", "policy", "known_classes", "success_classes", "absent_classes", "ext_lengths"):
        if isinstance(f.get(k), dict) and (f[k].get("v") or f[k].get("v") == []):
            out.add("quirks" if k == "policy" else k)
    for k in ("refusals", "fixed_answers", "classes"):
        if f.get(k):
            out.add(k)
    if f.get("omcc") or (f.get("cells") or {}).get("257.2"):   # (the OLD library's form: its case list is the old side's)
        out.add("omcc")
    return out


def model_family(lib, d):
    """the family a library device names (format 3: `stack`; format 4: its model's `family`)"""
    if "models" in lib:
        m = next((x for x in lib["models"] if x.get("id") == d.get("model")), {})
        return m.get("family")
    return d.get("stack")


def automatic(d):
    return d.get("evidence") in ("model", "maker") and d.get("match")


def sweep_cases(lib):
    """-> [(name, onu options, env)] — ruling_measure.py's list, over the OLD library (the cases are inputs: both sides get the
    same configuration)"""
    out = []

    def sn(m):
        return {"nSerial": m + SN} if m else {}

    devs = lib["devices"]
    fams = families_of(lib)
    for m in SERIALS:
        out.append(("none/%s" % m, dict(sn(m), vendor_id="XXXX", equipment_id="NO-SUCH-BOX")))
        out.append(("generic/%s" % m, dict(sn(m), persona="generic")))
    for d in devs:
        for m in SERIALS:
            out.append(("name:%s/%s" % (d["name"], m), dict(sn(m), persona=d["name"])))
            if automatic(d):
                mm = d["match"][0]
                out.append(("identity:%s/%s" % (d["name"], m),
                            dict(sn(m), vendor_id=mm["vendor_id"], equipment_id=mm["equipment_id_prefix"])))
    for f in fams:
        kinds = statements(f)
        hosts = []
        if family_codes(f):
            hosts.append(("none", dict(sn(family_codes(f)[0]), vendor_id="XXXX", equipment_id="NO-SUCH-BOX"), False))
        for d in devs:
            if model_family(lib, d) == f["name"] and (d.get("evidence") != "provisional" or d.get("mib") or len(hosts) < 3):
                hosts.append(("name:" + d["name"], {"persona": d["name"]}, True))
                if automatic(d):
                    mm = d["match"][0]
                    hosts.append(("identity:" + d["name"], {"vendor_id": mm["vendor_id"],
                                                            "equipment_id": mm["equipment_id_prefix"]}, True))
        for k in sorted(kinds & set(OLD_FACT_WORDS)):
            for sign in "+-":
                for scope in ("stack", "device"):
                    for hn, onu, has_dev in hosts:
                        if scope == "device" and not has_dev:
                            continue
                        out.append(("switch:%s%s.%s@%s(%s)" % (sign, scope, k, hn, f["name"]),
                                    dict(onu, persona_fact="%s%s.%s" % (sign, scope, k))))
    for acc in ("strict", "promiscuous"):
        for q in (None, "+unknown_class_4"):
            extra = dict(persona_accept=acc, **({"persona_quirk": q} if q else {}))
            for m in SERIALS:
                out.append(("accept:%s%s@none/%s" % (acc, q or "", m),
                            dict(sn(m), vendor_id="XXXX", equipment_id="NO-SUCH-BOX", **extra)))
            for d in devs:
                if d.get("evidence") != "provisional" or d.get("mib"):
                    out.append(("accept:%s%s@name:%s/HWTC" % (acc, q or "", d["name"]),
                                dict(sn("HWTC"), persona=d["name"], **extra)))
    return [(n, o, {}) for n, o in out] + retired_cases(lib)


# THE TABLE OF THE NINE RETIRED OPTIONS (W1334 §5.6 part O3; their registry rows at r683: prow:quirk:16, enum
# default|strict|promiscuous, enum 0|1, enum 0|1|all, num 0..4294967295 (gk_num: decimal, or hex after 0x), prow:fact:16,
# prow:class / attr / answer:32) — every form a value took, the rows one item each
QUIRK_WORDS = ("ext_vlan_tpid_8100", "table_get_with_others", "cp_vendor_from_mib", "cp_type_any", "dyn_pwr_later",
               "ani_g_test_any_select", "unknown_class_4", "absent_instance_5", "get_undefined_attr_1",
               "get_undefined_attr_9_bare", "get_undefined_attr_9_masks", "get_undefined_attr_3")
RETIRED_VALUES = (
    [("persona_quirk", s + w) for w in QUIRK_WORDS for s in "+-"] +
    [("persona_quirk", "+get_undefined_attr_3 +get_undefined_attr_1"), ("persona_quirk", "+get_undefined_attr_1 -get_undefined_attr_1"),
     ("persona_quirk", "+unknown_class_4 +cp_type_any -ext_vlan_tpid_8100 +table_get_with_others")] +
    [("persona_accept", v) for v in ("default", "strict", "promiscuous")] +
    [("persona_dying_gasp", v) for v in ("0", "1")] +
    [("cp_hw_ver_sync", v) for v in ("0", "1", "all")] +
    [("omci_iop_mask", v) for v in ("0", "16", "0x20", "010", "4294967295", "0xffffffff")] +
    [("persona_fact", "%s%s.%s" % (s, sc, w)) for w in OLD_FACT_WORDS for sc in ("device", "stack") for s in "+-"] +
    [("persona_class", v) for v in ("336=absent", "256=present")] +
    [("persona_attr", v) for v in ("278.3=rw", "256.1=r", "278.4=absent")] +
    [("persona_answer", v) for v in ("65300.set.3=0", "310.get=6", "281.set/0x0080=0", "256.get.0=0")])


def retired_cases(lib):
    """the retired options' table: each value under no device (the HWTC family by the serial), `generic` (ZTEG) and the first
    device whose model states a policy of its own, by name (its family's serial)"""
    hosts = [("none/HWTC", {"nSerial": "HWTC" + SN, "vendor_id": "XXXX", "equipment_id": "NO-SUCH-BOX"}),
             ("generic/ZTEG", {"nSerial": "ZTEG" + SN, "persona": "generic"})]
    models = {m.get("id"): m for m in lib.get("models") or []}
    for d in lib["devices"]:
        m = models.get(d.get("model")) or d
        if d.get("evidence") == "model" and isinstance(m.get("policy"), dict):
            fam = next((f for f in families_of(lib) if f.get("name") == model_family(lib, d)), {})
            sn = {"nSerial": family_codes(fam)[0] + SN} if family_codes(fam) else {}
            hosts.append(("name:" + d["name"], dict(sn, persona=d["name"])))
            break
    return [("retired:%s=%s@%s" % (k, v, hn), dict(onu, **{k: v}), {}) for k, v in RETIRED_VALUES for hn, onu in hosts]


VOCAB = {}   # the new side's vocabulary, read once from ITS process (Side "vocabulary": its tree's profile_fields_src)


def vocab():
    """THE policy vocabulary (the new side's), through its one host reader — in the new side's own process"""
    if not VOCAB:
        raise Broken("the new side's policy vocabulary was not read")
    return VOCAB


def policy_delta(layer, now):
    """the custom profile's policy items that turn the policy `layer` into `now` (both sets of items): slot by slot (a slot's
    word, its first word the module's own) and behaviour by behaviour, through THE vocabulary"""
    v = vocab()
    out = []
    for name, words in v["slots"]:
        a = next((i.split("=", 1)[1] for i in layer if i.startswith(name + "=")), words[0])
        b = next((i.split("=", 1)[1] for i in now if i.startswith(name + "=")), words[0])
        if a != b:
            out.append("%s=%s" % (name, b))
    for name in v["behaviours"]:
        if (name in layer) != (name in now):
            out.append("%s=%s" % (name, "on" if name in now else "off"))
    return out


def apply_words(q, words, item_of):
    """r683's relative quirk words over the policy items `q`: +WORD lays its item, -WORD takes it away (a -WORD the policy
    lacks does nothing), and several get_undefined values held run the first of r683's chain (W1334 §5.5's table) — a set"""
    q = set(q)
    for w in words:
        if w[:1] in "+-" and len(w) > 1:
            (q.add if w[0] == "+" else q.discard)(item_of.get(w[1:], w[1:]))
    gu = [i for i in q if i.startswith("get_undefined=")]
    if len(gu) > 1:
        first = next(w for w in OLD_GET_UNDEFINED_CHAIN if w in gu)
        q = (q - set(gu)) | {first}
    return q


def quirk_items(old_doc, item_of):
    """the items saying what the old side's persona_quirk ROWS changed, read off the old side's own document where it read
    them as r683's option: the policy in force (rebuilt from its words) against the layers' (the applied facts' items)"""
    p = (old_doc or {}).get("persona") or {}
    layer = set()
    for f in p.get("facts") or []:
        if f.get("applied") and f.get("kind") in ("quirks", "policy"):
            layer.update(items_of(f, item_of) or [])
    return policy_delta(layer, set(old_policy_in_force(p, (old_doc or {}).get("owner") or {}, item_of)))


def quirk_items_rel(base_pol, words, item_of):
    """the same items where the old side reads the custom profile, not r683's option: r683's words applied to the policy in
    force of the case WITHOUT them (base_pol, the old side's resolver's own) — what those words would have changed there"""
    return policy_delta(set(base_pol), apply_words(base_pol, words, item_of))


def old_switch(w):
    """r683's fact switch ±device|stack.WORD -> the custom profile's ±model|family.KIND (a text that is none: as it is)"""
    m = re.match(r"^([+-])(device|stack)\.(\w+)$", w or "")
    return "%s%s.%s" % (m.group(1), SWITCH_LAYER[m.group(2)], SWITCH_KIND.get(m.group(3), m.group(3))) if m else w


def forms_of(keys, tag):
    """{retired option: 'option' | 'profile'} — THE FORM a side's own registry reads the owner's intent in (W1421 A2): the
    option where its table holds the option's row (gpon.onu.OPT), the custom profile's list where it holds that list's row
    (gpon.@profile.LIST) and not the option; neither = BROKEN. Read from the side's registry (registry_keys), never from a commit"""
    keys = set(keys)
    out, none = {}, []
    for opt in RETIRED:
        if "gpon.onu." + opt in keys:
            out[opt] = "option"
        elif "gpon.@profile." + PROFILE_LIST[opt] in keys and "gpon.@profile.base" in keys:
            out[opt] = "profile"
        else:
            none.append("%s (neither gpon.onu.%s nor gpon.@profile.%s)" % (opt, opt, PROFILE_LIST[opt]))
    if none:
        raise Broken("side %s: its registry reads the owner's intent in neither form for %s" % (tag, "; ".join(none)))
    return out


def profile_of(onu, forms, qitems, lit):
    """a side's configuration of a case: the retired options its registry reads in the custom profile's form (forms) -> (onu
    without them + persona = the custom profile, its section); the rest stay options. (onu, None) when none moves. qitems =
    the quirk rows' items (run); lit = the side's literals (accept: the answer rules' items)"""
    move = [k for k in RETIRED if onu.get(k) not in (None, "") and forms[k] == "profile"]
    if not move:
        return onu, None
    o = {k: v for k, v in onu.items() if k not in move}
    sec, pol = {}, []
    if o.get("persona") not in (None, "", "auto"):
        sec["base"] = o["persona"]
    o["persona"] = PROFILE
    if "persona_quirk" in move:
        if qitems is None:
            raise Broken("the quirk rows' items were not computed for a side that reads them in the custom profile")
        pol += qitems
    if "persona_accept" in move:
        pol.append("unsupported=" + lit["accept"].get(onu["persona_accept"], onu["persona_accept"]))
    if "persona_dying_gasp" in move:
        pol.append("dying_gasp=" + DYING_GASP_ITEM.get(onu["persona_dying_gasp"], onu["persona_dying_gasp"]))
    if "cp_hw_ver_sync" in move:
        pol.append("card_identity=" + onu["cp_hw_ver_sync"])
    if "omci_iop_mask" in move:
        pol.append("iop_mask=" + onu["omci_iop_mask"])
    if pol:
        sec["policy"] = pol
    if "persona_fact" in move:
        sec["fact"] = [old_switch(w) for w in onu["persona_fact"].split()]
    for opt, lst in ROW_LISTS:
        if opt in move:
            sec[lst] = onu[opt].split()
    return o, {PROFILE: ("profile", sec)}


def items_of(f, item_of):
    """a fact's items — r683's quirk words (a fact of kind `quirks`: a document of r683's form) as the policy's items by the
    fixed word map (W1334 §5.5: unknown_class_4 -> unknown_class=4, …; a behaviour keeps its name)"""
    its = f.get("items")
    if f.get("kind") == "quirks" and isinstance(its, list):
        return sorted(item_of.get(w, w) for w in its)
    if f.get("kind") == "policy" and isinstance(its, list):
        return sorted(its)   # (a SET: the vocabulary's order since part O3, r683's word table's before)
    return its


def old_policy_in_force(p, ow, item_of):
    """a side's policy items in force REBUILT, where its round trip reads no policy in force (a tree before part O3 prints no
    such member): the applied facts' items, then the owner's applied r683 rows (+/- words, by the one table; ow = the side's
    owner member). A side whose resolver prints it is read as the resolver laid it (Side.resolve)"""
    q = set()
    for f in p.get("facts") or []:
        if f.get("applied") and f.get("kind") in ("quirks", "policy"):
            q.update(items_of(f, item_of) or [])
    words = [c["value"] for c in ow.get("changes") or []
             if c.get("field") in ("quirks", "policy") and c.get("state") == "applied" and isinstance(c.get("value"), str)]
    return sorted(apply_words(q, words, item_of))


def old_row(field, value, lit):
    """an owner's row of r683's option form as the custom profile states it (the tool's own literals)"""
    if field == "accept":
        return "unsupported=" + lit["accept"].get(value, value)
    if field == "dying_gasp":
        return "dying_gasp=" + DYING_GASP_ITEM.get(value, value)
    if field in ("card_identity", "iop_mask"):
        return "%s=%s" % (field, value)
    if field == "fact_switches":
        return old_switch(value)
    return value


def rows_of(ow, lit):
    """the owner's rows of the eight options but the quirk rows, as each side's resolver judged them: (field, item, state) — ow =
    the side's owner member (the item of a refused row: the case's own text, Side.resolve). A row of an r683 OPTION (its uci
    gpon.onu.…) is stated as the custom profile's item; a row of the custom profile is its item already"""
    out = []
    for c in ow.get("changes") or []:
        if c.get("field") in ROW_FIELDS:
            opt = (c.get("uci") or "").startswith("gpon.onu.")
            out.append((c["field"], old_row(c["field"], c.get("value"), lit) if opt else c.get("value"), c.get("state")))
    return sorted(out, key=json.dumps)


# THE CELLS, each side in its own form (W1334 part R3b): a document with `cells[]` (persona.json since part O5a) is read by row
# id — the row's in_force value, hex and layer, the answer rule its row `unsupported`, Dying Gasp its row `dying_gasp`; an older
# tree's document (no cells[]: MP2's T0 among them) by the members it wrote then — presented[] (id, value, hex, from), `accept` /
# `accept_from`, `dying_gasp` / `dying_gasp_from` — through the tool's own literals into the cells' words. CELL_FROM: the owner's
# two layers (the unit's own value, the custom profile's) are one word, `owner`, in presented[].from (omcid_profile.c's layer
# words). DG_WORD: Dying Gasp's boolean as the cell's word. A row is compared by its BYTES where it has them (hex: what the OLT
# reads), else by its value — a cells[] row's text value shows the padding (`\\0`) a presented[] row's leaves out, the hex
# being the same. A row the other side's document states and a cells[] document has no row for is NOT COMPARED, and counted
# by id (NOT_COMPARED, printed with the result) — never a difference, never silent
CELL_FROM = {"unit": "owner", "profile": "owner"}
DG_WORD = {True: "on", False: "off"}
NOT_COMPARED = collections.Counter()


def layer(w):
    w = CELL_FROM.get(w, w)
    return LAYER.get(w, w)


def cell_row(cid, value, hexs, frm):
    """one compared row: (id, its bytes "hex:…" — else its value —, its layer)"""
    return (cid, "hex:" + hexs if hexs is not None else value, layer(frm))


def cells_view(p):
    """-> (form, [(id, bytes | value, layer)], unsupported (value, layer), dying_gasp (value, layer)) of one side's persona"""
    if isinstance(p.get("cells"), list):
        rows, vals = {}, {}
        for r in p["cells"]:
            if isinstance(r, dict):
                f = r.get("in_force") or {}
                rows[r.get("id")] = cell_row(r.get("id"), f.get("value"), f.get("hex"), f.get("from"))
                vals[r.get("id")] = (f.get("value"), layer(f.get("from")))
        return ("cells", list(rows.values()), vals.get("unsupported", (None, None)), vals.get("dying_gasp", (None, None)))
    rows = [cell_row(r.get("id"), r.get("value"), r.get("hex"), r.get("from")) for r in p.get("presented") or []]
    acc = p.get("accept")
    return ("presented", rows, (ACCEPT_ITEM.get(acc, acc) if acc is not None else None, layer(p.get("accept_from"))),
            (DG_WORD.get(p.get("dying_gasp"), p.get("dying_gasp")), layer(p.get("dying_gasp_from"))))


def view(doc, old, policy, lit):
    """the compared view of a resolved document (the old side's words through the fixed renames). `policy` = the policy in
    force as the side's resolver laid it (its round trip's policy_in_force, in its own process), None where that side's
    round trip reads none — then rebuilt from its r683 words; lit = the side's literals"""
    p = doc.get("persona") or {}
    ow = doc.get("owner") or {}   # (W1419 P1: the side's owner member — Side.resolve puts it here, read by the side's own reader)
    fam = (p.get("stack") if old and "stack" in p else p.get("family")) or {}   # (an old tree of step 5 on says `family` too)
    by = fam.get("by")
    family = (fam.get("name"), LAYER.get(by, by) if fam.get("name") else None)
    facts = []
    for f in p.get("facts") or []:
        facts.append((LAYER.get(f.get("scope"), f.get("scope")), "policy" if f.get("kind") == "quirks" else f.get("kind"),
                      f.get("evidence"), f.get("n"), json.dumps(items_of(f, lit["item_of"]), sort_keys=True),
                      bool(f.get("applied")), WHY.get(f.get("why"), f.get("why"))))
    form, cells, uns, dg = cells_view(p)
    return {"family": family, "unsupported": uns, "dying_gasp": dg,
            "facts": sorted(facts, key=lambda x: json.dumps(x)),
            "policy": old_policy_in_force(p, ow, lit["item_of"]) if policy is None else policy, "cells": cells,
            "form": form, "rows": rows_of(ow, lit)}


def compare(a, b):
    d = []
    for k in ("family", "unsupported", "dying_gasp", "policy", "rows"):
        if a[k] != b[k]:
            d.append("%s: old %s / new %s" % (k, a[k], b[k]))
    for x in [f for f in a["facts"] if f not in b["facts"]]:
        d.append("fact only old: %s" % (x,))
    for x in [f for f in b["facts"] if f not in a["facts"]]:
        d.append("fact only new: %s" % (x,))
    ca, cb = {c[0]: c for c in a["cells"]}, {c[0]: c for c in b["cells"]}
    for k in sorted(set(ca) | set(cb)):
        if k not in ca:   # (a row only the new side has is a new cell: the document gate's)
            continue
        if k not in cb and b["form"] == "cells" and a["form"] != "cells":
            NOT_COMPARED[k] += 1   # (the new side's cells[] has no row for it: R3a.4's ident_pad)
            continue
        if ca.get(k) != cb.get(k):
            d.append("cell %s: old %s / new %s" % (k, ca.get(k), cb.get(k)))
    return d


PROFILES_READ = collections.Counter()   # per side: the resolves whose custom profile its document showed read (profile_read)


# ------------------------------------------------------------------------------------------------ one side = one process (T15)
def tree_of(path, trees):
    """the tree of `trees` (real paths) a file lies in — the longest that holds it (one tree may sit inside another) — or None"""
    best = None
    for t in trees:
        if (path == t or path.startswith(t + os.sep)) and (best is None or len(t) > len(best)):
            best = t
    return best


def held_modules(objs, trees, loaded):
    """{module name: real path} of a side — every module reachable from `objs` (its round trip, its corpus_run) through
    globals that are modules, or functions / classes of a module, walked through the modules of either tree; with `loaded`
    every module of the process's sys.modules too — of those, the ones whose file lies in one of `trees`. This tool's own file
    (a side process's __main__: the harness, which imports nothing of a tree) is not counted"""
    out, seen, stack = {}, set(), list(objs)
    if loaded:
        stack += list(sys.modules.values())
    while stack:
        m = stack.pop()
        f = getattr(m, "__file__", None)
        if not isinstance(m, types.ModuleType) or id(m) in seen or not f:
            continue
        seen.add(id(m))
        f = os.path.realpath(f)
        if f == SELF or not tree_of(f, trees):
            continue
        out[m.__name__] = f
        for v in list(vars(m).values()):
            if isinstance(v, types.ModuleType):
                stack.append(v)
            elif callable(v) and isinstance(getattr(v, "__module__", None), str) and v.__module__ in sys.modules:
                stack.append(sys.modules[v.__module__])
    return out


def check_held(tag, tree, mods, trees):
    """every module a side holds from one of the trees must be ITS tree's: one of the other tree = the side ran mixed"""
    bad = ["%s (%s)" % (n, f) for n, f in sorted(mods.items()) if tree_of(f, trees) != tree]
    if bad:
        raise Broken("side %s (%s) holds %d module(s) of the other tree: %s" % (tag, tree, len(bad), "; ".join(bad[:4])))


def own_corpus_run(tree):
    """the side's OWN corpus_run (as its profile_roundtrip._load would load it: not in sys.modules)"""
    p = os.path.join(tree, "omci-utils-ng", "tools", "corpus", "corpus_run.py")
    spec = importlib.util.spec_from_file_location("corpus_run_rt", p)
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


def side_op(st, tree, tag, trees, req):
    """one request of the harness, served in the side's own process with its own tree's modules"""
    op = req["op"]
    if op == "hello":
        st["prt"] = load_rt(tree, tag)
        st["lib"] = library_of(tree)
        st["tables"] = os.path.join(tree, "omci-utils-ng", "build", "oem_tables")
        return sys.executable
    prt = st["prt"]
    if op == "modules":
        return held_modules([prt] + [st[k] for k in ("cr",) if k in st], trees, True)
    if op == "build":
        return prt.build(req["out"], top=os.path.join(tree, "omci-utils-ng"), src_override=req.get("src_override"))
    if op == "stock2":
        st["cr"], s2 = prt.stock2_dir()
        return s2
    if op == "run":
        return list(prt.run(req["bin"], req["args"], req["what"]))
    if op == "cases":
        if "cr" not in st:
            st["cr"] = own_corpus_run(tree)
        return [list(c) for c in prt.cases(st["lib"], req["s2"], st["cr"], None, set(req["kinds"]))]
    if op == "vocabulary":
        pfs = getattr(prt, "profile_fields_src", None)
        if pfs is None:
            raise Broken("%s's round trip imports no profile_fields_src (the vocabulary's host reader)" % tree)
        return pfs.vocabulary()
    if op == "registry":
        return registry_keys(tree)
    if op == "resolve":
        extra = req.get("extra")
        prt.make_root(req["root"], st["lib"], req["onu"], req["env"], req["s2"], extra_sections=extra, tables=st["tables"])
        doc = prt.resolve(req["bin"], req["root"])
        miss = {}
        if extra:
            # the side's OWN reader of a custom profile, in the form it takes: a resolved line (since W1419 P1, its rows in
            # owner.json) or that line's persona (before it) — its first parameter says which; any other is not guessed
            form = reader_form(prt.profile_read)
            miss = {sec: prt.profile_read(doc if form == "line" else doc.get("persona") or {}, sec, opts)
                    for sec, (_t, opts) in extra.items()}
        # THE OWNER'S SETTINGS AS READ (W1419 P1): the side's own reader of them (its round trip's owner_of, through its
        # status_check's ONE helper); a tree from before owner.json has none — its rows are its persona's (that tree's form)
        if hasattr(prt, "owner_of"):
            owner = prt.owner_of(doc)
        else:
            p = doc.get("persona") or {}
            owner = {"changes": p.get("changes") or [], "changes_n": p.get("changes_n")}
        # THE POLICY IN FORCE: the resolver's own where the side's round trip reads it (policy_in_force: profile_rt prints the
        # member since part O3), else None — the harness then rebuilds it from that side's r683 words (old_policy_in_force)
        pol = prt.policy_in_force(doc) if hasattr(prt, "policy_in_force") else None
        return {"doc": doc, "miss": miss, "owner": owner, "policy": pol}
    raise Broken("unknown request %r" % op)


def reader_form(fn):
    """'line' or 'persona': what a side's profile_read takes, by its first parameter (the reader declares it) — else Broken"""
    first = next(iter(inspect.signature(fn).parameters), None)
    if first not in ("line", "persona"):
        raise Broken("its profile_read takes %r first — neither a resolved line nor its persona" % first)
    return first


def registry_keys(tree):
    """THE SIDE'S OWN REGISTRY: every key of its tree's option table (src/common/gpon_keys.h GPON_KEYS[]) through its tree's
    one reader of that table (tools/gpon_keys_src.py), loaded in the side's own process — sorted"""
    gks = sys.modules.get("gpon_keys_src")
    if gks is None:
        p = os.path.join(tree, "omci-utils-ng", "tools", "gpon_keys_src.py")
        if not os.path.isfile(p):
            raise Broken("%s has no tools/gpon_keys_src.py (the reader of its option table)" % tree)
        spec = importlib.util.spec_from_file_location("gpon_keys_src", p)
        gks = importlib.util.module_from_spec(spec)
        sys.modules["gpon_keys_src"] = gks
        spec.loader.exec_module(gks)
    try:
        return sorted(r["key"] for r in gks.read(os.path.join(tree, "omci-utils-ng", "src", "common", "gpon_keys.h")))
    except gks.Broken as e:
        raise Broken("%s's option table: %s" % (tree, e))


def side_worker(tree, tag, trees):
    """THE SIDE'S PROCESS: requests as JSON lines on stdin, answers on the stdout it was started with — every other print of
    the side's code (and its children's) goes to stderr. An answer is {ok}, {broken: the side's Broken} or {error: any other
    exception of the side's code}"""
    proto = os.fdopen(os.dup(1), "w")
    os.dup2(2, 1)
    sys.stdout = sys.stderr
    trees = [os.path.realpath(t) for t in trees]
    st = {}
    for line in sys.stdin:
        req = json.loads(line)
        try:
            ans = {"ok": side_op(st, tree, tag, trees, req)}
        except Exception as e:   # noqa: BLE001 (a side's code failing is the harness's BROKEN PROBE, never a traceback here)
            pb = getattr(st.get("prt"), "Broken", None)
            ans = {"broken": str(e)} if isinstance(e, Broken) or (pb and isinstance(e, pb)) else \
                {"error": "%s: %s" % (type(e).__name__, e)}
        proto.write(json.dumps(ans) + "\n")
        proto.flush()
    return 0


def shared_form(old_tree, new_tree, trees):
    """THE SELFTEST'S CONTROL — the form this tool had until T15: both trees' round trips in ONE interpreter, in its order (the
    tool's module-level import of the new tree's profile_fields_src, then the old round trip, then the new one). Prints on the
    stdout it was started with {old: modules, new: modules}, each side's modules as its round trip's globals reach them"""
    proto = os.fdopen(os.dup(1), "w")
    os.dup2(2, 1)
    sys.stdout = sys.stderr
    trees = [os.path.realpath(t) for t in trees]
    tools = os.path.join(new_tree, "omci-utils-ng", "tools")
    if os.path.isfile(os.path.join(tools, "profile_fields_src.py")):
        sys.path.insert(0, tools)
        importlib.import_module("profile_fields_src")
    out = {}
    for tree, tag in ((old_tree, "old"), (new_tree, "new")):
        out[tag] = held_modules([load_rt(tree, "shared_" + tag)], trees, False)
    proto.write(json.dumps(out) + "\n")
    proto.flush()
    return 0


class Side:
    """one tree's side: its own process (side_worker), its own built profile_rt"""

    def __init__(self, tree, tag, work, trees, binary=None, src_override=None):
        self.tree, self.tag, self.trees = os.path.realpath(tree), tag, trees
        self.proc = subprocess.Popen([sys.executable, "-I", "-B", SELF, SIDE_WORKER, self.tree, tag] +
                                     list(trees), stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
        self.call("hello")
        self.lib = library_of(self.tree)   # (the harness's copy: the case list; the side reads its own)
        # THE FORM this side is handed the owner's intent in: read from ITS registry (W1421 A2), never from a commit
        self.reg = forms_of(self.call("registry"), tag)
        self.forms = self.reg   # (what it is HANDED: its registry's form — a selftest control hands it the retired one)
        self.lit = {"accept": ACCEPT_ITEM, "item_of": ITEM_OF}   # its literals (a selftest control swaps two, one side only)
        self.root = os.path.join(work, "root_" + tag)
        if binary:
            self.bin = binary
        else:
            self.bin = os.path.join(work, "profile_rt_" + tag)
            self.call("build", out=self.bin, src_override=src_override)

    def call(self, op, **kw):
        try:
            self.proc.stdin.write(json.dumps(dict(kw, op=op)) + "\n")
            self.proc.stdin.flush()
            line = self.proc.stdout.readline()
        except OSError as e:
            line, why = "", str(e)
        else:
            why = "no answer"
        if not line:
            raise Broken("%s: its process ended (%s, rc %s)" % (self.tag, why, self.proc.poll()))
        r = json.loads(line)
        if "broken" in r:
            raise Broken("%s: %s" % (self.tag, r["broken"]))
        if "error" in r:
            raise Broken("%s: its own code failed — %s" % (self.tag, r["error"]))
        return r["ok"]

    def modules(self):
        """{name: path} of the side's process, checked: a module of the other tree = BROKEN"""
        mods = self.call("modules")
        check_held(self.tag, self.tree, mods, self.trees)
        return mods

    def close(self):
        if self.proc.poll() is None:
            self.proc.stdin.close()
            try:
                self.proc.wait(timeout=30)
            except subprocess.TimeoutExpired:
                self.proc.kill()
                self.proc.wait()

    def resolve(self, onu, env, s2, qitems=None, forms=None):
        """-> (the resolved document, the policy in force as its resolver laid it | None); qitems = the quirk rows' items
        where this side reads them in the custom profile (run); forms = the form handed (default: self.forms)"""
        onu, extra = profile_of(onu, forms or self.forms, qitems, self.lit)
        r = self.call("resolve", bin=self.bin, root=self.root, onu=onu, env=env, s2=s2, extra=extra)
        for sec, miss in r["miss"].items():   # (part O3: the custom profile READ, never the model alone)
            if miss:
                raise Broken("%s: %s" % (self.tag, "; ".join(miss[:3])))
            PROFILES_READ[self.tag] += 1
        doc = dict(r["doc"], owner=r["owner"])
        # a refused item's row holds no text (W1419 P1: never quoted) — the view compares the item the case WROTE there, by its
        # list and place (uci + n), so a refusal compares as one, whatever the tree quotes
        for sec, (_t, opts) in (extra or {}).items():
            for c in (doc["owner"] or {}).get("changes") or []:
                m = re.fullmatch(r"gpon\.%s\.([a-z_]+)" % re.escape(sec), c.get("uci") or "")
                its = (opts.get(m.group(1)) if m else None) or []
                its = its if isinstance(its, list) else str(its).split()
                if c.get("value") is None and isinstance(c.get("n"), int) and c["n"] < len(its):
                    c["value"] = its[c["n"]]
        return doc, r["policy"]


def forms_line(s):
    """one line: the form a side is handed each retired option in"""
    by = collections.defaultdict(list)
    for k in RETIRED:
        by[s.forms[k]].append(k)
    return "profile_sweep: side %s's registry reads the owner's intent as %s" % (s.tag, " · ".join(
        "%s: %s" % ("the option" if f == "option" else "the custom profile's item", ", ".join(v)) for f, v in sorted(by.items())))


def resolve_case(old, new, onu, env, s2):
    """ONE CASE, each side handed the owner's intent in the form its own registry reads (forms_of). The quirk rows' items (a
    side reading persona_quirk in the custom profile) come from the OLD side: off its own document where it reads r683's
    option, else r683's words applied to its resolver's policy in force for the case without them — each side's items by
    its own literals. -> (old document, old policy, new document, new policy)"""
    words = (onu.get("persona_quirk") or "").split()
    q, done = {}, None
    # (the REFERENCE follows the old side's registry, never what it is handed: a control handing it the retired form leaves the
    # items the side under test is given as they are)
    if words and old.reg["persona_quirk"] == "option":
        ref, rpol = old.resolve(onu, env, s2, forms=old.reg)
        q = {s.tag: quirk_items(ref, s.lit["item_of"]) for s in (old, new)}
        done = (ref, rpol) if old.forms is old.reg else None   # (handed its own form: the reference IS its result)
    elif words:
        base, bpol = old.resolve({k: v for k, v in onu.items() if k != "persona_quirk"}, env, s2, forms=old.reg)
        if bpol is None:   # (its round trip reads no policy in force: rebuilt from its document)
            bpol = old_policy_in_force(base.get("persona") or {}, base.get("owner") or {}, old.lit["item_of"])
        q = {s.tag: quirk_items_rel(bpol, words, s.lit["item_of"]) for s in (old, new)}
    a, apol = done or old.resolve(onu, env, s2, q.get(old.tag))
    b, bpol2 = new.resolve(onu, env, s2, q.get(new.tag))
    return a, apol, b, bpol2


def show_held(sides, trees):
    """the result's head: the harness's own process and each side's modules of either tree, by path — checked: the harness
    holds none, a side none of the other tree (BROKEN)"""
    mine = held_modules([], trees, True)
    if mine:
        raise Broken("the harness's own process holds module(s) of a tree: %s" % "; ".join(
            "%s (%s)" % kv for kv in sorted(mine.items())[:4]))
    print("profile_sweep: the harness's own process holds no module of either tree")
    held = {}
    for s in sides:
        mods = held[s.tag] = s.modules()
        print("profile_sweep: side %s (%s) holds %d module(s) of the trees, each its own: %s" % (
            s.tag, s.tree, len(mods), " · ".join("%s=%s" % (n, os.path.relpath(f, s.tree)) for n, f in sorted(mods.items()))))
    return held


def run(old, new, cases, s2, verbose=False):
    """-> (cases run, [(name, differences)])"""
    moved = []
    for name, onu, env in cases:
        a, apol, b, bpol = resolve_case(old, new, onu, env, s2)
        d = compare(view(a, True, apol, old.lit), view(b, False, bpol, new.lit))
        if d:
            moved.append((name, d))
            if verbose:
                print("  DIFFERS %s" % name)
                for l in d[:12]:
                    print("      " + l)
    return len(cases), moved


# THE POSITIVE CONTROLS: one ruling of §5.5 undone in a copy of the NEW tree's sources (each needle a marked line)
MUTANTS = (
    ("s1-family-answers-rule", "src/omcid/omcid_profile.c",
     "\town = omcid_prof_own_rule(p);\n",
     "\tif (p->unsupported_from == OMCID_BY_MODULE && p->family && p->family->answers_ev >= 0 &&\n"
     "\t    p->family->answers_ev != OMCID_PEV_PROVISIONAL) {\n"
     "\t\tp->unsupported = p->family->answers == OMCID_ANS_STRICT ? OMCID_UNSUP_REFUSE : OMCID_UNSUP_SUCCESS;\n"
     "\t\tp->unsupported_from = OMCID_BY_FAMILY;\n\t}\n"
     "\town = omcid_prof_own_rule(p);\n"),
    ("s2-pick-consents-family", "src/omcid/omcid_profile.c",
     "\t\tp->layer[p->nlayer++] = (struct omcid_layer){ p->family, false };",
     "\t\tp->layer[p->nlayer++] = (struct omcid_layer){ p->family, p->base_by == OMCID_BASE_OWNER };"),
    ("s3-serial-unread-under-model", "src/omcid/omcid_profile.c",
     "\tif (!s && (s = omcid_persona_family_of(c->serial_prefix)) != NULL)   /* profile-mutant:family_serial */",
     "\tif (!s && !d && (s = omcid_persona_family_of(c->serial_prefix)) != NULL)"),
    # (part O3: a custom profile's slot item not laid — the retired options' quirk rows and the accept cases' +unknown_class_4)
    ("o3-slot-item-ignored", "src/omcid/omcid_profile.c",
     "\t\t\tp->policy.slot[r] = s->pick[r];",
     "\t\t\t(void)0;"),
    ("s4-cell-loop-skips-family", "src/omcid/omcid_config.c",
     "\t\t\t\tbool fam = omcid_prof_layer(pr, l)->kind == OMCID_PK_FAMILY;\n\t\t\t\tif (!f->cell) {",
     "\t\t\t\tbool fam = omcid_prof_layer(pr, l)->kind == OMCID_PK_FAMILY;\n\t\t\t\tif (fam)\n\t\t\t\t\tcontinue;\n"
     "\t\t\t\tif (!f->cell) {"),
    # (part O3, the third coder: profile_rt.c's UCI reader refusing a path without an option — the custom profile's section — as
    # it did until part O3: caught only as the tool's own error, MUTANT_BROKEN)
    ("o3-reader-refuses-section", "tools/corpus/profile_rt.c",
     "\tif (!dot1 || (size_t)(dot1 - path) >= sizeof pk)\n\t\treturn -1;\n",
     "\tif (!dot1 || !*dot2 || (size_t)(dot1 - path) >= sizeof pk)   /* MUTANT: no pkg.sec */\n\t\treturn -1;\n"),
)
# THE SAME RULING'S LINE IN AN EARLIER FORM of the new tree's sources — the needle a tree from part O3 on holds where the line has
# since been rewritten (a T0 swept against itself is that tree): exactly ONE form of a mutant's line must be in the file, once
EARLIER_FORMS = {
    # (part O5a (3) rewrote the cell loop: the form of part O3's to O5a (2)'s trees, the first merge point's head among them)
    "s4-cell-loop-skips-family": [("\t\t\t\tg = f;\n\t\t\t\tif (!layer_states(pr, l, i, &x))",
                                   "\t\t\t\tg = f;\n\t\t\t\tif (fam)\n\t\t\t\t\tcontinue;\n\t\t\t\tif (!layer_states(pr, l, i, &x))")],
}
# a mutant caught as the tool's OWN ERROR (BROKEN with these words — profile_rt.c resolve_seen), never as a quiet model-only view
MUTANT_BROKEN = {"o3-reader-refuses-section": "cannot read its section"}


def mutant_override(tree, work, rel, needle, repl, earlier=()):
    """a copy of `rel` with the ruling undone: the ONE form of its line (needle, else one of its earlier forms) that the file
    holds exactly once — none, or more than one, is BROKEN (the control would measure nothing)"""
    top = os.path.join(tree, "omci-utils-ng")
    text = open(os.path.join(top, rel), encoding="utf-8").read()
    forms = [(n, r) for n, r in [(needle, repl)] + list(earlier) if text.count(n)]
    if len(forms) != 1 or text.count(forms[0][0]) != 1:
        raise Broken("the mutant's needle is not once in %s (%s): the control would measure nothing" % (
            rel, ", ".join(str(text.count(n)) for n, _r in [(needle, repl)] + list(earlier))))
    needle, repl = forms[0]
    out = os.path.join(work, "mut_" + os.path.basename(rel))
    with open(out, "w", encoding="utf-8") as f:
        f.write(text.replace(needle, repl))
    return {rel: out}


def shared_control(old_tree, new_tree, trees):
    """THE SHARED-INTERPRETER CONTROL: the tool's form before T15 (shared_form, its own process) must make the module check
    fail — a side holding a module of the other tree. -> (caught, what it says)"""
    r = subprocess.run([sys.executable, "-I", "-B", SELF, SHARED_FORM, old_tree, new_tree] + list(trees),
                       stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    try:
        held = json.loads(r.stdout.splitlines()[-1])
    except (ValueError, IndexError):
        raise Broken("the shared-interpreter control did not run (rc %d): %s" % (r.returncode, r.stderr.strip()[-300:]))
    for tag, tree in (("old", old_tree), ("new", new_tree)):
        try:
            check_held(tag, tree, held.get(tag) or {}, trees)
        except Broken as e:
            return True, str(e)
    return False, "each side's round trip reached only its own tree's modules: the two round trips share no module name " \
        "(this T0 cannot show it)"


class Usage(argparse.ArgumentParser):
    """argparse with this tool's usage code: 3 (argparse's own 2 is this tool's BROKEN PROBE)"""

    def error(self, message):
        self.print_usage(sys.stderr)
        print("%s: %s" % (self.prog, message), file=sys.stderr)
        sys.exit(3)


def main(argv=None):
    argv = sys.argv[1:] if argv is None else list(argv)
    if argv[:1] == [SIDE_WORKER] and len(argv) >= 3:
        return side_worker(argv[1], argv[2], argv[3:])
    if argv[:1] == [SHARED_FORM] and len(argv) >= 3:
        return shared_form(argv[1], argv[2], argv[3:])
    ap = Usage(description=__doc__.split("\n")[0])
    ap.add_argument("--old-tree")
    ap.add_argument("--new-tree", help="the tree under test (default: the tree this tool lives in)")
    ap.add_argument("--work")
    ap.add_argument("--only")
    ap.add_argument("--stock2")
    ap.add_argument("--selftest", action="store_true")
    ap.add_argument("-v", action="store_true")
    a = ap.parse_args(argv)
    if not a.old_tree or not a.work:   # (checked here, not by argparse: an unknown option is named first)
        ap.error("--old-tree and --work are required")
    os.makedirs(a.work, exist_ok=True)
    old_tree = os.path.realpath(a.old_tree)
    new_tree = os.path.realpath(a.new_tree or os.path.dirname(TOP))
    trees = (old_tree, new_tree)
    sides = []
    try:
        return sweep(a, old_tree, new_tree, trees, sides)
    except Broken as e:
        print("profile_sweep: BROKEN PROBE — %s" % e)
        return 2
    finally:
        for s in sides:
            s.close()


def view_cases(tree):
    """THE VIEW'S FORMS (W1334 part R3b) — the harness's own reading, on ITS tree's frozen copies of the four persona.json fixture
    documents as the renderer wrote them before part O9, when the older members and cells[] stood side by side
    (tools/corpus/sweep_fixtures: data, no module imported; never a side's tree — an old T0 holds other fixtures or none; part
    O9 took shape, accept and dying_gasp out of the renderer, so the live fixtures no longer hold both forms):
    each document read twice — as an older tree wrote it (presented[], accept, dying_gasp and their layers; no cells[]) and as
    the document stands once those members leave (cells[] alone) — must give ONE view: the answer rule, Dying Gasp and every
    row both forms state; ident_pad (no cells[] row) NOT COMPARED, never a difference. -> [(name, ok)]"""
    out = []
    pol = {"item_of": ITEM_OF, "accept": ACCEPT_ITEM}
    for n in ("custom", "model", "no_model", "fullest"):
        f = os.path.join(tree, "omci-utils-ng", "tools", "corpus", "sweep_fixtures", "persona.%s.json" % n)
        try:
            p = json.load(open(f))["persona"]
        except (OSError, ValueError, KeyError) as e:
            return out + [("BROKEN PROBE: %s cannot be read (%s)" % (f, e), False)]
        older = {k: v for k, v in p.items() if k != "cells"}
        now = {k: v for k, v in p.items() if k not in ("presented", "accept", "accept_from", "dying_gasp", "dying_gasp_from")}
        va, vb = view({"persona": older}, True, [], pol), view({"persona": now}, False, [], pol)
        NOT_COMPARED.clear()
        d = compare(va, vb)
        out.append(("%s: an older document (presented[]) and the cells[] alone give one view (%s)" % (n, "; ".join(d[:2])),
                    not d and vb["unsupported"][0] is not None and vb["dying_gasp"][0] is not None and
                    len(vb["cells"]) >= len(va["cells"]) - 1 and dict(NOT_COMPARED) == {"ident_pad": 1}))
    NOT_COMPARED.clear()
    return out


def sweep(a, old_tree, new_tree, trees, sides):
    if a.selftest:
        bad = 0
        for name, ok in view_cases(os.path.dirname(TOP)):
            print("profile_sweep selftest: %-4s %s" % ("ok" if ok else "FAIL", name))
            bad += not ok
        if bad:
            print("profile_sweep selftest: the view's forms FAIL (%d) — the controls are not judged" % bad)
            return 1
    old = Side(old_tree, "old", a.work, trees)
    sides.append(old)
    new = Side(new_tree, "new", a.work, trees)
    sides.append(new)
    # stock2: the new tree finds it through its checkout (an archive copy cannot), or --stock2
    s2 = a.stock2 or new.call("stock2")
    _rc, out, _e = old.call("run", bin=old.bin, args=["fact-words"], what="fact-words")
    corpus = [tuple(c) for c in old.call("cases", s2=s2, kinds=sorted(set(out.split()))) if c[0].startswith("corpus:")]
    VOCAB.clear()
    VOCAB.update(new.call("vocabulary"))
    head = show_held(sides, trees)   # THE PROOF (T15): printed and checked before any case
    for s in sides:
        print(forms_line(s))   # THE FORM each side is handed (W1421 A2): read from its registry
    cases = sweep_cases(old.lib) + [(n, o, e) for n, o, e in corpus if "persona_stack" not in o]
    if a.only:
        cases = [c for c in cases if a.only in c[0]]
    if not cases:
        raise Broken("no case")
    nsweep = sum(1 for c in cases if not c[0].startswith("corpus:"))
    PROFILES_READ.clear()
    NOT_COMPARED.clear()
    n, moved = run(old, new, cases, s2, a.v)   # the clean sweep (FIRST: a control is judged against it)
    nread = dict(PROFILES_READ)
    ncomp = dict(NOT_COMPARED)
    after = {s.tag: s.modules() for s in sides}   # (checked again: a module loaded on the way)
    print("profile_sweep: after the sweep, each side's modules %s" % (
        "as at the head" if after == head else "now: %s" % "; ".join(
            "%s +%s" % (t, ",".join(sorted(set(after[t]) - set(head[t])))) for t in after if after[t] != head[t])))
    bad = 0
    # THE SELFTEST JUDGES ONLY FROM A CLEAN 0 (W1421 B6, part T19): a control is caught by a case it makes differ; on a clean
    # sweep that differs, a case the control changes may differ there already, or stop differing — no verdict can be given
    judged = a.selftest and not moved
    if judged:
        caught, what = shared_control(old_tree, new_tree, trees)   # (T15) the form before T15 must fail the module check
        print("  MUTANT %-32s %s (%s)" % ("shared-interpreter", "caught" if caught else "NOT CAUGHT", what[:300]))
        bad += 0 if caught else 1

        def judge(mname, nm, mv):
            """a control is CAUGHT when a case differs under it (the clean sweep is 0: judged)"""
            print("  MUTANT %-32s %s (%d of %d cases differ%s)" % (
                mname, "caught" if mv else "NOT CAUGHT", len(mv), nm, ", the first: " + mv[0][0] if mv else ""))
            return 0 if mv else 1
        for mname, rel, needle, repl in MUTANTS:
            mut = None
            try:
                ov = mutant_override(new_tree, a.work, rel, needle, repl, EARLIER_FORMS.get(mname, ()))
                mut = Side(new_tree, "mut_" + mname.split("-")[0], a.work, trees, src_override=ov)
                mut.modules()
                nm, mv = run(old, mut, cases, s2)
            except Broken as e:
                if mname in MUTANT_BROKEN and MUTANT_BROKEN[mname] in str(e):
                    print("  MUTANT %-32s caught (the tool's own error: %s)" % (mname, str(e)[:160]))
                    continue
                raise Broken("mutant %s: %s" % (mname, e))
            finally:
                if mut:
                    mut.close()
            if mname in MUTANT_BROKEN:   # (its catch is the tool's error alone: a run that finished did not catch it)
                bad += 1
                print("  MUTANT %-32s NOT CAUGHT (the run finished: %d of %d cases differ)" % (mname, len(mv), nm))
                continue
            bad += judge(mname, nm, mv)
        # the tool's own literals with two entries swapped ON THE SIDE UNDER TEST ALONE (its translation of the owner's intent
        # and its reading of r683's words; the old side keeps the right ones): the cases that hold the entries must differ —
        # on any pair, the old side handed either form (W1334 T19: swapped on both sides, a pair of one form saw nothing)
        for cname, key, x, y in (("translation-swapped", "accept", "strict", "promiscuous"),   # (part O3) two answer rules
                                 ("renames-swapped", "item_of") + RENAME_SWAP):                # §5.5's renames, two quirk words
            sw = dict(new.lit[key])
            sw[x], sw[y] = sw[y], sw[x]
            keep = new.lit
            new.lit = dict(keep, **{key: sw})
            try:
                nm, mv = run(old, new, cases, s2)
            finally:
                new.lit = keep
            bad += judge(cname, nm, mv)
        # THE FORM (W1421 A2): the old side handed the form its registry RETIRED — r683's options where it reads the custom
        # profile (a T0 that retired none: the new side, where that one did). Every accept / retired case the owner's intent
        # changes must differ
        target = next((s for s in (old, new) if "profile" in s.forms.values()), None)
        if target is None:
            bad += 1
            print("  MUTANT %-32s NOT CAUGHT (neither side's registry retired an option: no retired form to hand it)" % (
                "handed-the-retired-form"))
        else:
            keep = target.forms
            target.forms = {k: "option" for k in RETIRED}
            try:
                nm, mv = run(old, new, cases, s2)
            finally:
                target.forms = keep
            ar = [c[0] for c in cases if c[0].split(":")[0] in ("accept", "retired")]
            hit = {c for c, _d in mv if c in set(ar)}
            print("  MUTANT %-32s (the %s side handed r683's options: %d of %d accept / retired cases differ)" % (
                "handed-the-retired-form", target.tag, len(hit), len(ar)))
            for c in [c for c in ar if c not in hit]:   # (an intent that changes nothing on that case: no difference to make)
                print("      equal under it: %s" % c)
            bad += judge("handed-the-retired-form", nm, mv)
    by = collections.Counter(m[0].split(":")[0].split("/")[0] for m in moved)
    for name, d in moved[:40]:
        if not a.v:
            print("  DIFFERS %s: %s" % (name, "; ".join(d[:3])))
    print("profile_sweep: %d case(s) — %d sweep, %d corpus session(s); %d differ%s; custom profiles read: old %d, new %d "
          "(each one read)" % (n, nsweep, n - nsweep, len(moved),
                               (" (%s)" % ", ".join("%s %d" % kv for kv in sorted(by.items()))) if moved else "",
                               nread.get("old", 0), nread.get("new", 0)))
    if ncomp:
        print("profile_sweep: NOT COMPARED — a row the old side's presented[] states and the new side's cells[] has none for "
              "(counted, never a difference): %s" % ", ".join("%s in %d case(s)" % kv for kv in sorted(ncomp.items())))
    if a.selftest and not judged:
        print("profile_sweep selftest: the clean sweep differs — the controls are not judged (%d case(s) differ, listed above)"
              % len(moved))
        return 1
    if a.selftest:
        print("profile_sweep selftest: the clean sweep 0 differ; the controls %s" % (
            "OK (every one caught)" if not bad else "FAIL (%d not caught)" % bad))
        return 1 if bad else 0
    return 1 if moved else 0


if __name__ == "__main__":
    sys.exit(main())
