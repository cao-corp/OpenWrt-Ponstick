#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
r"""mibdump_persona.py --dump <omcid_mibdump> [--library FILE] [-v]      (`make test-mibdump-persona`)
— W1400: the control that omcid_mibdump builds a MODEL's MIB. Until W1400 the tool loaded no persona library, set no running
profile and read no "persona:<name>" template, so a root naming a model built the module's own MIB: sixteen dumps of eight
models were one dump, and nothing said so. This test makes that blindness fail.

HOW: one unit root per model that has a MIB text (the first device of the shipped library naming it), by name
(gpon.onu.persona), and one root with no persona (the module's MIB) — each laid out by profile_roundtrip.make_root (THE root of a
unit with its library: usr/share/omci-ng/personas.json, persona/*.ini, oem_tables/) with the unit test's module templates
(src/omcid/test/fixtures/mibs) — and omcid_mibdump over each. PASS =
  L  every dump says `library 1 …` (the library loaded) and builds (rc 0);
  P  a model's dump names its device (`persona <device>`) and its own text (`path persona:<device>`); the module's `persona -`;
  D  DISTINCT: no two dumps — the models' and the module's — hold the same MIB (`me` + `upload` lines): two different texts
     that dump identically are the blindness itself;
  O  OEM-ONLY INSTANCES, pinned (OEM_ONLY: an instance its text states and the module's MIB lacks): in the model's dump as an
     `me` line, absent from the module's;
  C  the control of the checks: the same roots with the library REMOVED (what the tool saw before W1400) must FAIL D and O —
     a check that cannot fail measures nothing.
  U  THE OWNER'S CUSTOM PROFILE IS READ (W1334 part O3: the tool's UCI reader refused its section until then, so no custom
     profile ever reached a dump): a root whose gpon.onu.persona names the section `config profile 'u_ctl'` — its base the
     first model with a text, its `list policy` iop_mask=16, its `list cell` 256.4 (the TM option) at a value the model does not
     state — dumps `persona <that model>`, `opts … iop=0x10` (the module's own start says iop=0x0) and, against the model's own
     dump by name, a MIB that differs in ME 256 #0 alone (the cell; the IOP mask changes no instance). Its controls: (U1) the same root with the section of another type (`config profil`: no custom
     profile, the resolver refuses the name) must fail U; (U2) omcid_mibdump rebuilt with its reader refusing a path without an
     option (as it was) must exit 2 with its own words on U's root — never dump the model alone with rc 0.
  W  THE OWNER'S SHOWN INSTANCES (an entity the original ONT does not have, stated by a profile document): the custom profile
     u_sh on the G-010G-R (its class rows 297 and 336 present), its document as the export writes it, its rows document given a
     list row of 297 #0 and of 336 #0 (336's attribute 1 = 00) with both classes in ids_alone, installed and chosen by name — the
     profile's dump uploads 297 #0 and 336 #0 (336 in one record, attribute 1 as its row states), the base's dump neither; W1 its
     control: the same document without the two rows uploads neither.
  K  THE OWNER'S CARD IDENTITY OVER THE MODEL AND THE CLASS IMAGE (W1334 part O3's `policy` card_identity meeting part M4b's
     image): the G-010G-R (its model states card identity 1; its table states circuit-pack defaults, M4b's im_shipped) with the
     unit's identity typed. The card identity is no cell coordinate (PROFILE_FIELDS card_identity: no `cell`), so "never at a
     cell coordinate" does not protect it: the ORDER does — the image is laid before the class's init, the init copies the
     identity onto every card. K: a custom profile's card_identity=all — every circuit pack (ME 6) holds the unit's version,
     vendor id and equipment id as ONU-G / ONU2-G show them; K1: the model alone (its own 1) — the version, never the equipment
     id; K0: card_identity=0 — neither: the owner's 0 stands over the model's 1 (and K's bytes came by no other path).
  B  EVERY MODEL OF THE LIBRARY BUILT BY NAME (W1334 part M12; W1420 ruling L1a: a model is never half built, and a refusal is
     met before the library ships, never first on a unit): every model — its MIB a text, rows (the compiled mib_rows/<id>.json)
     or neither (the module's template under its persona) —, by its first device, in EVERY MODE it states (the daemon's walk:
     its own `modes` or its table document's, else its family's; the OLT record that puts each in force laid as the module KEEPS
     one — profile_roundtrip.olt_for —, the mode an unknown OLT picks with none) and for BOTH PORT TYPES (gpon.onu.uni_type pptp, veip): rc 0, `library 1 …`, `persona
     <device>`, the mode in force read back from the build's persona document, and the pinned OEM-only instance (OEM_ONLY) in
     every build whose shape is the model's own text. A failed build is printed with the daemon's own line (the class, instance,
     error and the attributes its class refused). Its controls, on the SYNTHETIC library (src/presets/test/compiled: models with
     rows, texts and modes): (S) every model WITH ROWS builds by name — the rows path is exercised, the shipped library has none
     today (its texts alone are the compiler's fixtures: their failures are printed, not counted); (S1) its mutant: a scratch
     copy with ONE row whose line its class refuses (ANI-G SF / SD 0 in synth_rows' compiled rows) must add B FAIL for that model
     alone, naming the class, the instance and the attributes; (S2, W1334 part M15 (d)) THE BUILD'S VALIDATOR READ — every build
     prints `tables 1 -` or `tables 0 <why>` (the daemon's omcid_library_check_tables, as `omcid --check-profile` calls it), a
     refusal is a B FAIL with its words: a scratch copy whose table document gives a class the module keeps (46) a layout of
     its own (`replaces`) must read B FAIL naming the class in every build of it.
Exit 0 PASS · 1 a check failed (printed) · 2 BROKEN PROBE (no tool, no library, a dump that did not run, no model with a text,
the mutant of U2 not built, a library whose models B cannot lay, the synthetic library without a rows model).
LIMITS: the device is mibdump's fake; the module templates are the unit test's fixtures (the model's own text is the input that
matters here); a model's dump under a serial is the byte proofs' axis (the identity bytes), not this one. B builds each model by
its FIRST device (a device's own facts beyond its model — a match, a uni_type — are not varied) at the start of a unit (no OLT
session: what an OLT's Set or Create would then refuse is the unit tests'); its instances are mibdump_rows' and
decode_compile_check's axis, not this one.
"""
import argparse
import hashlib
import importlib.util
import json
import os
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
OMNG = os.path.abspath(os.path.join(HERE, "..", "..", ".."))
FIXTURE_MIBS = os.path.join(OMNG, "src", "omcid", "test", "fixtures", "mibs")
# device -> (class, instance) its MIB text states and the module's MIB lacks (DATA: src/presets/persona/*.ini, W1400)
OEM_ONLY = {"g010g_r": (65528, 0), "fgw6": (373, 0)}


# S2's plant (W1334 part M15 (d)): synth_tables' 46 entry turned into a class of its own (`replaces`, attribute 8 of 8 bytes)
S2_PLANT = (('{"class":46,"name":"SynthBridgeData","actions":256,"attrs"',
             '{"class":46,"name":"SynthBridgeData","actions":256,"replaces":true,"attrs"'),
            ('{"n":8,"size":2,"access":"R"}]', '{"n":8,"size":8,"access":"R"}]'))


class Broken(Exception):
    pass


def load_prt():
    p = os.path.join(OMNG, "tools", "corpus", "profile_roundtrip.py")
    spec = importlib.util.spec_from_file_location("prt_mibdump_persona", p)
    m = importlib.util.module_from_spec(spec)
    sys.modules["prt_mibdump_persona"] = m
    spec.loader.exec_module(m)
    return m


def dump(tool, root):
    r = subprocess.run([tool, "--root", root], capture_output=True, text=True, timeout=120)
    return r.returncode, r.stdout.splitlines(), r.stderr


def mib_of(lines):
    return [l for l in lines if l.startswith(("me ", "upload "))]


def one(lines, kind):
    got = [l[len(kind) + 1:] for l in lines if l.startswith(kind + " ")]
    return got[0] if len(got) == 1 else None


def has_me(lines, ci):
    return any(l.split(" ")[1:3] == [str(ci[0]), str(ci[1])] for l in lines if l.startswith("me "))


def judge(dumps, with_library):
    """dumps: [(name, model | None, rc, lines, err)] -> [failure text]"""
    fails = []
    mod = next((d for d in dumps if d[1] is None), None)
    for name, model, rc, lines, err in dumps:
        if rc != 0:
            fails.append("L %s: rc %d %s" % (name, rc, (err or " ".join(lines[-2:]))[-200:]))
            continue
        lib = one(lines, "library") or ""
        if with_library and not lib.startswith("1 "):
            fails.append("L %s: the library did not load: library %s" % (name, lib))
        want = name if model else "-"
        if one(lines, "persona") != want:
            fails.append("P %s: persona %s, want %s" % (name, one(lines, "persona"), want))
        if model and one(lines, "path") != "persona:" + name:
            fails.append("P %s: path %s, want persona:%s" % (name, one(lines, "path"), name))
    seen = {}
    for name, model, rc, lines, err in dumps:
        if rc != 0:
            continue
        h = hashlib.sha256("\n".join(mib_of(lines)).encode()).hexdigest()
        if h in seen:
            fails.append("D %s and %s dump the same MIB (%d me / upload lines)" % (seen[h], name, len(mib_of(lines))))
        else:
            seen[h] = name
    for name, model, rc, lines, err in dumps:
        if name in OEM_ONLY and rc == 0:
            ci = OEM_ONLY[name]
            if not has_me(lines, ci):
                fails.append("O %s: no `me %d %d` in its dump (its text states it)" % (name, ci[0], ci[1]))
            if mod and mod[2] == 0 and has_me(mod[3], ci):
                fails.append("O module: `me %d %d` in the module's MIB too (no longer OEM-only: re-pin OEM_ONLY)" % ci)
    return fails


PORTS = ("pptp", "veip")   # gpon.onu.uni_type: the module's two templates (omcid_config.c Phase 1)
SYNTH = os.path.join(OMNG, "src", "presets", "test", "compiled")           # the synthetic library (models with rows)
SYNTH_TEXTS = os.path.join(OMNG, "src", "presets", "test", "lib_rows", "persona")
# S1: a row its class refuses, planted in a scratch copy of the synthetic library — ANI-G with SF / SD 0 (limits 3..8, 4..10)
S1_MODEL, S1_CLASS, S1_INST = "synth_rows", 263, 32770
S1_LINE = "263 32770 1 8 48 0 0 0 0 0 0 0 0xff 0xff 0 0 0x81 0x81"
S1_WORDS = "Managed Entity 263@32770 creation error -7: its class refuses attribute(s) 6, 7"


def lib_models(library):
    """the library's models, each by its FIRST device, with the modes it states -> [(device, model id, kind, [modes])]: kind
    "rows" (mib_rows/<id>.json beside the library; a text beside them or not), "text" (`mib` alone) or "module" (neither: the
    module's template); the modes are
    the daemon's walk (omcid_olt.c omcid_olt_walk): the model's own `modes` — its own, else its table document's (oem_tables/
    beside the library, by the model's `oem_tables` id: merged at the attach) — when it states two or more, else its family's"""
    lib = json.load(open(library, encoding="utf-8"))
    d = os.path.dirname(os.path.abspath(library))
    tables = {}
    for f in sorted(os.listdir(os.path.join(d, "oem_tables"))) if os.path.isdir(os.path.join(d, "oem_tables")) else []:
        t = json.load(open(os.path.join(d, "oem_tables", f), encoding="utf-8"))
        tables[t.get("id")] = t
    first = {}
    for dv in lib.get("devices", []):
        first.setdefault(dv.get("model"), dv["name"])
    out = []
    for m in lib.get("models", []):
        if m["id"] not in first:
            continue   # (a model no device names is never in force)
        mib = m.get("mib")
        kind = "rows" if os.path.isfile(os.path.join(d, "mib_rows", m["id"] + ".json")) else \
            "text" if (mib if isinstance(mib, str) else (mib or {}).get("file")) else "module"
        tid = (m.get("oem_tables") or {}).get("id")
        if tid and tid not in tables:
            raise Broken("model %s names the table document %s, which is not beside %s" % (m["id"], tid, library))
        modes = m.get("modes") or (tables.get(tid) or {}).get("modes") or []
        if len(modes) < 2:
            modes = next((f.get("modes") or [] for f in lib.get("families", []) if f.get("name") == m.get("family")), [])
        out.append((first[m["id"]], m["id"], kind, modes))
    return lib, out


def by_name(tool, prt, library, s2, work, texts=None, verbose=False):
    """B: every model built by name in every mode it states x both port types -> (failures, builds, {kind: models})"""
    lib, models = lib_models(library)
    tables = os.path.join(os.path.dirname(os.path.abspath(library)), "oem_tables")
    fails, builds, kinds = [], 0, {}
    for dev, mid, kind, modes in models:
        kinds.setdefault(kind, []).append(mid)
        names = [x["name"] for x in modes] if len(modes) > 1 else [None]
        for uni in PORTS:
            for k, name in enumerate(names):
                label = "%s (%s%s)" % (dev, uni, "" if name is None else ", mode " + name)
                olt = None
                if name is not None:
                    olt = prt.olt_for(modes, k)
                    if olt is None:
                        fails.append("B %s: no OLT puts the mode in force (an earlier mode's `when` covers every OLT that "
                                     "meets its own)" % label)
                        continue
                root = os.path.join(work, "b_%s_%s_%s" % (dev, uni, name or "-"))
                prt.make_root(root, lib, {"persona": dev, "uni_type": uni}, {}, s2, tables=tables, olt=olt)
                for f in sorted(os.listdir(texts)) if texts else []:
                    shutil.copyfile(os.path.join(texts, f), os.path.join(root, "usr", "share", "omci-ng", "persona", f))
                pj = os.path.join(root, "persona.json")
                r = subprocess.run([tool, "--root", root, "--persona", pj], capture_output=True, timeout=120, encoding="utf-8",
                                   errors="surrogateescape")   # (a template may hold a byte that is no UTF-8)
                lines = r.stdout.splitlines()
                if not lines:
                    raise Broken("%s printed nothing for %s (rc %d): %s" % (tool, label, r.returncode, r.stderr[-300:]))
                builds += 1
                lib_l, per = one(lines, "library") or "", one(lines, "persona")
                tab = one(lines, "tables")
                if tab is None:   # (W1334 part M15 (d): the tool prints the build's validator after `library`)
                    raise Broken("%s printed no `tables` line for %s (an omcid_mibdump without the build's validator)" % (
                        tool, label))
                f = []
                if r.returncode != 0:
                    f.append("rc %d — the daemon: %s" % (r.returncode, one(lines, "error") or r.stderr.strip()[-200:]))
                if not lib_l.startswith("1 "):
                    f.append("the library did not load: library %s" % lib_l)
                if per != dev:
                    f.append("persona %s, want %s" % (per, dev))
                if lib_l.startswith("1 ") and not tab.startswith("1 "):
                    f.append("the build's validator refuses the library (omcid --check-profile would): %s" % tab[2:])
                if r.returncode == 0:
                    try:
                        mode = ((json.load(open(pj, encoding="utf-8")).get("persona") or {}).get("mode") or {}).get("name")
                    except (OSError, ValueError) as e:
                        raise Broken("%s: the build wrote no persona document (%s)" % (label, e))
                    if mode != name:
                        f.append("the mode in force is %s, the OLT laid is mode %s's" % (mode, name))
                    if dev in OEM_ONLY and one(lines, "path") == "persona:" + dev and not has_me(lines, OEM_ONLY[dev]):
                        f.append("no `me %d %d` (its text states it)" % OEM_ONLY[dev])
                fails += ["B %s [%s]: %s" % (label, kind, x) for x in f]
                if verbose:
                    print("  B %-6s %-44s %s rc %d %d me%s" % ("PASS" if not f else "FAIL", label, kind, r.returncode,
                                                                sum(1 for x in lines if x.startswith("me ")),
                                                                "".join("\n         " + x for x in f)))
    return fails, builds, kinds


def synth_controls(tool, prt, s2, work, verbose):
    """S and S1 -> [failure text]; BROKEN when the synthetic library holds no rows model (S would not exercise rows). S counts
    the models WITH ROWS: the synthetic texts alone are the compiler's fixtures, never written to be built by the daemon (DATA,
    2026-11-19: synth_text and synth_text_cfg's PPTP line 11 0x0101 is refused by its init, -1, in every pptp build) — their
    failures are printed, not counted, and S1 counts only what its plant adds"""
    fails, n, kinds = by_name(tool, prt, os.path.join(SYNTH, "personas.json"), s2, os.path.join(work, "s"), SYNTH_TEXTS, verbose)
    if not kinds.get("rows") or S1_MODEL not in kinds["rows"]:
        raise Broken("the synthetic library %s has no rows model %s: S would not build rows by name" % (SYNTH, S1_MODEL))
    out = ["S the synthetic library: %s" % x for x in fails if "[rows]" in x]
    for x in fails:
        if "[rows]" not in x:
            print("  (S, not counted: a synthetic text the daemon never builds) %s" % x)
    mut = os.path.join(work, "s1_lib")
    shutil.copytree(SYNTH, mut)
    rp = os.path.join(mut, "mib_rows", S1_MODEL + ".json")
    doc = json.load(open(rp, encoding="utf-8"))
    txt = doc["texts"]["model"]
    at = txt.index("\n", txt.index("[common]")) + 1 if "[common]" in txt else 0
    doc["texts"]["model"] = txt[:at] + S1_LINE + "\n" + txt[at:]
    doc["instances"]["rows"].append({"class": S1_CLASS, "evidence": "model", "ids": [S1_INST], "named": [6, 7]})
    with open(rp, "w", encoding="utf-8") as f:
        json.dump(doc, f)
    mf, _n, _k = by_name(tool, prt, os.path.join(mut, "personas.json"), s2, os.path.join(work, "s1"), SYNTH_TEXTS)
    added = [x for x in mf if x not in fails]
    hit = [x for x in added if x.startswith("B %s " % S1_MODEL) and S1_WORDS in x]
    if not hit or hit != added:
        out.append("S1 a row its class refuses (%s %d #%d) did not read B FAIL naming the attributes, and that alone: %s" % (
            S1_MODEL, S1_CLASS, S1_INST, added[:3]))
    # (S2, W1334 part M15 (d)) THE BUILD'S VALIDATOR READ: a scratch copy whose table document gives a class the module keeps (46,
    # the bridge's companion) a layout of its own (`replaces`, attribute 8 of 8 bytes) — the daemon keeps its class and its
    # validator refuses the library (omcid_library_check_tables): every build of it must read B FAIL with the validator's
    # words, naming the class
    mut2 = os.path.join(work, "s2_lib")
    shutil.copytree(SYNTH, mut2)
    tdir = os.path.join(mut2, "oem_tables")
    planted = False
    for fn in sorted(os.listdir(tdir)):
        path = os.path.join(tdir, fn)
        txt = open(path, encoding="utf-8").read()
        if all(txt.count(a) == 1 for a, _b in S2_PLANT):
            for a, b in S2_PLANT:
                txt = txt.replace(a, b)
            open(path, "w", encoding="utf-8").write(txt)
            planted = True
    if not planted:
        raise Broken("S2: no synthetic table document holds the plant's text once (%r)" % (S2_PLANT[0][0],))
    mf2, _n, _k = by_name(tool, prt, os.path.join(mut2, "personas.json"), s2, os.path.join(work, "s2"), SYNTH_TEXTS)
    added = [x for x in mf2 if x not in fails]
    hit = [x for x in added if "the build's validator refuses the library" in x and "class 46" in x]
    if not hit or len(hit) != len(added):
        out.append("S2 a kept class given a layout of its own (46 replaces) did not read B FAIL with the validator's words in "
                   "every build: %s" % (added[:3] or "(no failure)"))
    print("  S2 the validator's refusal read: %d of %d build(s) of the planted library B FAIL naming class 46" % (
        len(hit), _n))
    return out, n


def run(tool, library, work, verbose):
    prt = load_prt()
    lib = json.load(open(library, encoding="utf-8"))
    texts = {m["id"]: m.get("mib") for m in lib.get("models", [])}
    picks, done = [], set()
    for d in lib.get("devices", []):
        mib = texts.get(d.get("model"))
        if (mib if isinstance(mib, str) else (mib or {}).get("file")) and d["model"] not in done:
            done.add(d["model"])
            picks.append((d["name"], d["model"]))
    if not picks:
        raise Broken("no model of %s has a MIB text" % library)
    missing = [n for n in OEM_ONLY if n not in dict(picks)]
    if missing:
        raise Broken("OEM_ONLY names a device that is not the first of a model with a text: %s" % missing)
    s2 = os.path.join(work, "s2")
    os.makedirs(os.path.join(s2, "etc"))
    os.symlink(FIXTURE_MIBS, os.path.join(s2, "etc", "mibs"))
    tables = os.path.join(os.path.dirname(os.path.abspath(library)), "oem_tables")
    out = {}
    for with_library in (True, False):
        dumps = []
        for name, model in [("-", None)] + picks:
            root = os.path.join(work, "r_%s_%d" % (name, with_library))
            prt.make_root(root, lib, {"persona": name} if model else {}, {}, s2, tables=tables)
            if not with_library:
                shutil.rmtree(os.path.join(root, "usr", "share", "omci-ng"))
            rc, lines, err = dump(tool, root)
            if not lines:
                raise Broken("%s printed nothing for %s (rc %d): %s" % (tool, name, rc, err[-300:]))
            dumps.append((name, model, rc, lines, err))
            if verbose:
                print("  %-22s rc %d %s | %s | %d me" % (name, rc, one(lines, "library"), one(lines, "persona"),
                                                        len([l for l in lines if l.startswith("me ")])))
        out[with_library] = judge(dumps, with_library)
    fails = out[True]
    ctl = out[False]
    if not any(f.startswith("D ") for f in ctl) or not any(f.startswith("O ") for f in ctl):
        fails.append("C the checks did not fail on the roots without the library (D %d, O %d): they measure nothing" % (
            sum(f.startswith("D ") for f in ctl), sum(f.startswith("O ") for f in ctl)))
    fails += custom_profile(tool, prt, lib, s2, tables, work, picks[0][0])
    fails += card_identity(tool, prt, lib, s2, tables, work)
    fails += shown_owner(tool, prt, lib, s2, tables, work)
    bf, nb, kinds = by_name(tool, prt, library, s2, os.path.join(work, "b"), verbose=verbose)
    sf, ns = synth_controls(tool, prt, s2, work, verbose)
    fails += bf + sf
    b = "B %d build(s) by name of %d model(s) (%s), every mode x %s; S %d on the synthetic library, S1 its mutant, S2 the validator read" % (
        nb, sum(map(len, kinds.values())), ", ".join("%d %s" % (len(v), k) for k, v in sorted(kinds.items())), " / ".join(PORTS),
        ns)
    return fails, len(picks), len(ctl), b


PROFILE = "u_ctl"
# U2's mutant: the reader as it was until part O3 (no `pkg.sec`)
READER_NEEDLE = "\tif (!dot1 || (size_t)(dot1 - path) >= sizeof pk)\n\t\treturn -1;\n"
READER_MUTANT = "\tif (!dot1 || !*dot2 || (size_t)(dot1 - path) >= sizeof pk)   /* MUTANT: no pkg.sec */\n\t\treturn -1;\n"
READER_WORDS = "cannot read its section"


def build_mutant(prt, work):
    """omcid_mibdump from a copy of mibdump.c with READER_MUTANT, by the make recipe's own variables (src/omcid/tool.mk
    $(BH)/omcid_mibdump) -> the binary"""
    src = open(os.path.join(HERE, "mibdump.c"), encoding="utf-8").read()
    if src.count(READER_NEEDLE) != 1:
        raise Broken("U2's needle is found %d time(s) in mibdump.c (re-aim it)" % src.count(READER_NEEDLE))
    c = os.path.join(work, "mibdump_reader_mutant.c")
    with open(c, "w", encoding="utf-8") as f:
        f.write(src.replace(READER_NEEDLE, READER_MUTANT))
    out = os.path.join(work, "omcid_mibdump_reader_mutant")
    v = {k: prt.make_var(k, OMNG) for k in ("HOSTCC", "HOST_TEST_FL", "OMCID_INC", "OMCID_PURE_SRC", "OMCID_DET_SRC",
                                            "PURE_SRC")}
    cmd = (v["HOSTCC"] or ["gcc"]) + v["HOST_TEST_FL"] + v["OMCID_INC"] + ["-I", HERE, "-Wl,--wrap=mib_me_create_ex", "-o", out,
                                                                           c] + v["OMCID_PURE_SRC"] + v["OMCID_DET_SRC"] + v["PURE_SRC"]
    r = subprocess.run(cmd, cwd=OMNG, capture_output=True, text=True)
    if r.returncode:
        raise Broken("U2's mutant did not build: %s" % r.stderr.strip()[-600:])
    return out


def custom_profile(tool, prt, lib, s2, tables, work, model):
    """U and its controls -> [failure text]"""
    fails = []
    mdl = next((m for m in lib.get("models", []) for d in lib.get("devices", []) if d.get("name") == model and
                m.get("id") == d.get("model")), {})
    tm = "0" if str(((mdl.get("cells") or {}).get("256.4") or {}).get("v")) != "0" else "2"   # (a value the model does not state)
    plain = os.path.join(work, "r_custom_plain")
    prt.make_root(plain, lib, {"persona": model}, {}, s2, tables=tables)
    rc0, l0, e0 = dump(tool, plain)
    root = os.path.join(work, "r_custom")
    prt.make_root(root, lib, {"persona": PROFILE}, {}, s2, tables=tables,
                  extra_sections={PROFILE: ("profile", {"base": model, "policy": ["iop_mask=16"], "cell": ["256.4=" + tm]})})
    rc, lines, err = dump(tool, root)
    opts = one(lines, "opts") or ""
    me0 = {tuple(l.split(" ")[1:3]): l for l in l0 if l.startswith("me ")}
    me1 = {tuple(l.split(" ")[1:3]): l for l in lines if l.startswith("me ")}
    moved = sorted(k for k in set(me0) | set(me1) if me0.get(k) != me1.get(k))
    if rc0 != 0 or rc != 0 or one(lines, "persona") != model or " iop=0x10 " not in " %s " % opts or moved != [("256", "0")]:
        fails.append("U the custom profile %s was not read: rc %d / %d, persona %s (want %s), opts %s, ME instances moved %s "
                     "(want ME 256 #0 alone) %s" % (PROFILE, rc0, rc, one(lines, "persona"), model, opts, moved[:6], err[-200:]))
    # U1: the section of another type — U must fail there (a check that cannot fail measures nothing)
    g = os.path.join(root, "etc", "config", "gpon")
    ctl = os.path.join(work, "r_custom_u1")
    shutil.copytree(root, ctl, symlinks=True)
    g1 = os.path.join(ctl, "etc", "config", "gpon")
    with open(g1, "w") as f:
        f.write(open(g).read().replace("config profile '%s'" % PROFILE, "config profil '%s'" % PROFILE))
    rc1, l1, e1 = dump(tool, ctl)
    if rc1 == 0 and one(l1, "persona") == model and " iop=0x10 " in " %s " % (one(l1, "opts") or ""):
        fails.append("U1 the root without a custom profile section still dumps persona %s and iop=0x10: U measures nothing" % model)
    # U2: the reader refusing the section — the tool's own error, never the model alone
    mut = build_mutant(prt, work)
    rc2, l2, e2 = dump(mut, root)
    if rc2 != 2 or READER_WORDS not in e2:
        fails.append("U2 omcid_mibdump with its reader refusing the section: rc %d (want 2), its words %s: %s" % (
            rc2, "absent" if READER_WORDS not in e2 else "present", (e2 or " ".join(l2[-2:]))[-200:]))
    return fails


# K: the model whose own card identity is 1 and whose table states circuit-pack defaults; the unit's identity typed (synthetic)
K_MODEL = "g010g_r"
K_IDENT = {"ont_version": "KV-0042", "vendor_id": "KVND", "equipment_id": "KQ-EQUIP-7"}


def card_identity(tool, prt, lib, s2, tables, work):
    """K / K1 / K0 -> [failure text]; BROKEN when a dump holds no circuit pack (the case would measure nothing)"""
    fails, got = [], {}
    for tag, pol in (("K", "card_identity=all"), ("K1", None), ("K0", "card_identity=0")):
        root = os.path.join(work, "r_card_" + tag)
        onu = dict(K_IDENT, persona="u_ci" if pol else K_MODEL)
        extra = {"u_ci": ("profile", {"base": K_MODEL, "policy": [pol]})} if pol else None
        prt.make_root(root, lib, onu, {}, s2, tables=tables, extra_sections=extra)
        rc, lines, err = dump(tool, root)
        me = {}
        for l in lines:
            x = l.split(" ")
            if x[0] == "me" and len(x) > 4 and x[1] in ("6", "256", "257"):
                me[(int(x[1]), int(x[2]))] = bytes.fromhex(x[4])
        cards = sorted(k for k in me if k[0] == 6)
        if rc != 0 or one(lines, "persona") != K_MODEL or not cards or (256, 0) not in me or (257, 0) not in me:
            raise Broken("K %s: rc %d, persona %s, %d circuit pack(s), ONU-G %s, ONU2-G %s: %s" % (
                tag, rc, one(lines, "persona"), len(cards), (256, 0) in me, (257, 0) in me, (err or "")[-200:]))
        ver, ven, eq = me[(256, 0)][4:18], me[(256, 0)][0:4], me[(257, 0)][0:20]
        got[tag] = [(me[c][10:24] == ver, me[c][24:28] == ven, me[c][31:51] == eq) for c in cards]
    if any(g != (True, True, True) for g in got["K"]):
        fails.append("K the owner's card_identity=all: not every circuit pack holds the unit's version / vendor id / equipment id "
                     "%s" % got["K"])
    if any(not g[0] or g[2] for g in got["K1"]):
        fails.append("K1 the model's own card identity (1): every circuit pack the version and never the equipment id %s" % got["K1"])
    if any(g[0] or g[2] for g in got["K0"]):
        fails.append("K0 the owner's card_identity=0 over the model's 1: no circuit pack holds the unit's version or equipment id "
                     "%s" % got["K0"])
    return fails


# W: the owner's shown instances — the custom profile u_sh on the G-010G-R (its class rows 297 / 336 present), its document as the
# export writes it, its rows document given a list row of 297 #0 and of 336 #0 (336's attribute 1 = 00) with both classes in
# ids_alone — what the custom-profile editor writes to add an entity the original does not have
W_BASE = "g010g_r"
W_ROWS = [{"class": 297, "evidence": "provisional", "ids": [0]},
          {"class": 336, "evidence": "provisional", "ids": [0], "id_common": {"1": "00"}}]
W_RECS = ("01290000", "01500000")   # (an upload record's class and instance: 297 #0, 336 #0)


def w_records(lines):
    """the upload records of 297 #0 and 336 #0 in a dump: {head: [record hex...]}"""
    out = {h: [] for h in W_RECS}
    for l in lines:
        x = l.split(" ")
        if x[0] == "upload" and len(x) > 2 and x[2][:8] in out:
            out[x[2][:8]].append(x[2])
    return out


def shown_owner(tool, prt, lib, s2, tables, work):
    """W and its control -> [failure text]; BROKEN when the owner's document cannot be made"""
    fails = []
    ra = os.path.join(work, "r_shown_a")
    prt.make_root(ra, lib, {"persona": "u_sh"}, {}, s2, tables=tables,
                  extra_sections={"u_sh": ("profile", {"base": W_BASE, "class": ["297=present", "336=present"]})})
    exp = os.path.join(work, "shown_export.json")
    r = subprocess.run([tool, "--root", ra, "--export", exp], capture_output=True, text=True, timeout=120)
    try:
        d = json.load(open(exp, encoding="utf-8"))
        name, model = d["device"]["name"], d["model"]
        rows = json.loads(model["mib_rows_text"])
    except (OSError, ValueError, KeyError) as e:
        raise Broken("W: the export of the custom profile u_sh on %s (rc %d): %s %s" % (W_BASE, r.returncode, e, r.stderr[-200:]))
    got = {}
    for tag, edit in (("W", True), ("W1", False)):
        m = dict(model)
        if edit:
            ins = dict(rows["instances"])
            ins["rows"] = W_ROWS + ins["rows"]
            ins["ids_alone"] = sorted(set(ins.get("ids_alone") or []) | {297, 336})
            m["mib_rows_text"] = json.dumps(dict(rows, instances=ins), separators=(",", ":"))
            m["rows_in_force"] = sorted(set(m.get("rows_in_force") or []) | {"provisional"}, key=["model", "provisional"].index)
        rb = os.path.join(work, "r_shown_" + tag)
        prt.make_root(rb, lib, {"persona": name}, {}, s2, tables=tables)
        with open(os.path.join(rb, "etc", "omci-ng", "models", name + ".json"), "w", encoding="utf-8") as f:
            json.dump({"format": 4, "device": d["device"], "model": m}, f)
        rc, lines, err = dump(tool, rb)
        if rc != 0 or one(lines, "persona") != name:
            raise Broken("W %s: rc %d, persona %s (want %s): %s" % (tag, rc, one(lines, "persona"), name, (err or "")[-200:]))
        got[tag] = w_records(lines)
    rbase = os.path.join(work, "r_shown_base")
    prt.make_root(rbase, lib, {"persona": W_BASE}, {}, s2, tables=tables)
    rc, lines, err = dump(tool, rbase)
    got["base"] = w_records(lines) if rc == 0 else None
    w = got["W"]
    if not w["01290000"] or len(w["01500000"]) != 1 or w["01500000"][0][12:14] != "00":
        fails.append("W the owner's shown 297 #0 / 336 #0 are not in the profile's upload as their rows state: %s" % w)
    if got["base"] is None or any(got["base"].values()):
        fails.append("W the base %s alone uploads 297 #0 / 336 #0 (or did not dump): %s" % (W_BASE, got["base"]))
    if any(got["W1"].values()):
        fails.append("W1 the owner's document without the two rows uploads 297 #0 / 336 #0: W measures nothing %s" % got["W1"])
    return fails


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--dump", required=True)
    ap.add_argument("--library", default=os.path.join(OMNG, "build", "personas.json"))
    ap.add_argument("-v", action="store_true")
    a = ap.parse_args()
    try:
        if not os.path.isfile(a.dump):
            raise Broken("no %s (make -C omci-utils-ng build/host/omcid_mibdump)" % a.dump)
        if not os.path.isfile(a.library):
            raise Broken("no library %s (make -C omci-utils-ng build/personas.json)" % a.library)
        with tempfile.TemporaryDirectory(prefix="mibdump_persona.") as w:
            fails, n, nctl, b = run(a.dump, a.library, w, a.v)
    except Broken as e:
        print("mibdump_persona: BROKEN PROBE: %s" % e)
        return 2
    for f in fails:
        print("  FAIL " + f)
    print("mibdump_persona: %s — %d model(s) with a text + the module; L P D O on each; the control without the library "
          "failed %d check(s); U the custom profile read, U1 / U2 its controls; K the owner's card identity; W the owner's shown "
          "instances, W1 its control; %s" % (
              "FAIL" if fails else "PASS", n, nctl, b))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
