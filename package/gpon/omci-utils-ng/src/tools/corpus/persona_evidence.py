#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""persona_evidence.py - TASKS #694 (W1091): a persona of the library against the FIRMWARE it cites, where no recording of the OEM
ONT exists (a recording: oem_answer_diff.py). Each fact is re-derived from the evidence files and compared with what the library
holds; every difference is named. Read-only; nothing of any image is ever executed. The library: src/presets/'s source (models,
devices, engines, labels) compiled by lib_dist.merge() (W1189 §1.2), or --lib FILE (a merged library file).

    persona_evidence.py huawei   --fwa DIR --medesc MEDESC.json --mib DATA_1G_8Q.ini --xtab PRIVATE_XTAB.json [--hwme W1081_EX]
                                 [--lib FILE]
    persona_evidence.py selftest                        the comparison's mutants on a copy of the library (no evidence needed)

THE FACTS COMPARED
  huawei   known_classes = the union of the registered classes of every Huawei image with an OMCI core (the firmware wave's
           FWA_2026-11-03/huawei_*.json me_classes, images with fewer than 20 classes skipped: no core in the image) ·
           the refusal rows of 350 / 373 / 370 / 376 / 65427 = every action outside the message types ALL 16 HGU stacks register
           (W1085 private_xtab.json), result 2 · each private class's layout = Huawei's MA5671A omcid record (W1081 medesc.json:
           size, access R / RW, table) and its defaults = the MA5671A template line (etc/mibs/data_1g_8q.ini) · each `access` of
           a class omcid models (TASKS #735: ME 278; W1164: ME 256 attribute 4) = the access every HGU image's RegMe array gives
           that attribute (the FWA json's me_281_292_334, and with --hwme every class W1081's reader recovered, ex/<image>/
           hwme.json; attrs[0] = the ME id) - an image without the class's array is not evidence either way
  (g010g_r: W1297 retired this branch — the G-010G-R's class set, layouts, attribute sets, defaults, PM classes and
           OLT-release variants are GENERATED from its libmib tables now: src/presets/gen_oem_classes.py over
           src/presets/oem_tables/cig_3FE49717AOCK38.json, that document checked against the image byte for byte by
           port_scoping/scripts/cig_mib_tables.py --check-oem-tables; a second derivation by other rules would be two
           ways of one fact)
Exit: 0 every fact equals its evidence · 1 a difference (each printed) · 2 BROKEN PROBE (an evidence file absent or unreadable,
the persona not in the library, nothing compared) · 3 usage.
LIMITS: it checks the library against the evidence files W1081 / W1085 / W1086 / W1061 wrote (git-ignored, outside the repository),
never against the images themselves; the stack's quirks, its ext_lengths (W1163, W1164), the absent attributes of a modelled class
and a class's value rules (`refuse`, W1164: read from the disassembly of OMCI_ME_OntSet, no evidence file carries them) are not
re-derived; without --hwme an `access` outside the FWA json's four classes reads "no image's array gives its access"; that the loader reads the library as written is make test-omcid-persona's, and that omcid
answers by it is test-omcid-mode's (t_mode_probe: Huawei 350 / 373, the G-010G-R's 441 / 65296 / 336)."""
import argparse, copy, glob, json, os, re, sys

HERE = os.path.dirname(os.path.abspath(__file__))
NG = os.path.abspath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, os.path.join(NG, "src", "presets"))
import lib_dist  # noqa: E402  (W1189 §1.2: the library's source compiled, with its provenance)
# W1189 §1.3: the library's ONE action vocabulary (omcid_asked.c omcid_asked_action_name: get_current_data)
ALL = ["create", "delete", "set", "get", "get_next", "get_current_data", "test", "set_table"]
MT_WORD = {"C": "create", "D": "delete", "S": "set", "G": "get", "GN": "get_next", "GCD": "get_current_data", "T": "test",
           "ST": "set_table"}


class Broken(Exception):
    pass


def load(path, what):
    try:
        return json.load(open(path))
    except (OSError, ValueError) as e:
        raise Broken("%s %s: %s" % (what, path, e))


def library(path):
    """the library: a merged file, or (None) the source compiled with its provenance"""
    if path:
        return load(path, "library")
    try:
        return lib_dist.merge()
    except lib_dist.Refused as e:
        raise Broken("the library's source does not compile: %s" % e)


def persona(lib, name):
    for p in lib_dist.views(lib) + lib.get("families", []):   # (library format 4: a device = its entry + its model)
        if p.get("name") == name:
            return p
    raise Broken("the library has no persona %s" % name)


def tokens(line):
    s = line.split(None, 2)[2] if len(line.split(None, 2)) > 2 else ""
    return re.findall(r'"[^"]*"|\S+', s)


def tok_bytes(t, size):
    if t.startswith('"'):
        b = t[1:-1].encode("latin-1")
    elif t.startswith("\\"):
        b = bytes(int(m.group(1), 16) if m.group(1) else 0 for m in re.finditer(r"\\x([0-9a-fA-F]{2})|\\0", t))
    elif re.match(r"^(0x[0-9a-fA-F]+|[0-9]+)$", t):
        return int(t, 0).to_bytes(size, "big")
    else:
        b = t.encode("latin-1")   # (an unquoted text token: ONU-G's "HWTC")
    return (b + bytes(size))[:size]


def facts_huawei(a):
    union, n, accs = set(), 0, {}
    for f in sorted(os.listdir(a.fwa)):
        if f.startswith("huawei_") and f.endswith(".json") and not f.endswith(".mib.json"):
            img = load(os.path.join(a.fwa, f), "FWA image")
            for cid, e in (img.get("me_281_292_334") or {}).items():
                at = (e or {}).get("attrs") or []
                if at and "n" not in at[0] and "fmt" not in at[0]:   # an HGU RegMe array (Huawei's MA5671A medesc has n / fmt)
                    for k, x in enumerate(at[1:], 1):
                        accs.setdefault(int(cid), {}).setdefault(k, set()).add(x.get("access"))
            mc = img.get("me_classes")
            v = mc.get("v") if isinstance(mc, dict) else mc
            if v and len(v) >= 20:
                union |= set(v)
                n += 1
    if not n:
        raise Broken("no Huawei image with an OMCI core under %s" % a.fwa)
    if getattr(a, "hwme", None):
        # W1164: every class's RegMe attribute array W1081's reader recovered (ex/<image>/hwme.json; its norm.py layout: the access
        # byte at +2 of each 8-byte entry, 1 R / 3 RW / 5 R,SBC / 7 RW,SBC; attrs[0] = the ME id) - the ONT-G's attribute 4
        files = sorted(glob.glob(os.path.join(a.hwme, "huawei_*", "hwme.json")))
        if not files:
            raise Broken("no W1081 hwme.json under %s" % a.hwme)
        acc_word = {1: "R", 2: "W", 3: "RW", 5: "R,SBC", 6: "W,SBC", 7: "RW,SBC"}
        for f in files:
            for r in load(f, "W1081 hwme"):
                if r.get("callee") != "OMCI_MIB_RegMe" or not isinstance(r.get("r0"), int) or not r.get("attrs"):
                    continue
                for k, x in enumerate(r["attrs"][1:], 1):
                    w = (x or {}).get("+0/4")
                    raw = (w >> 16) & 0xff if w is not None else (x or {}).get("+2/1")
                    if raw in acc_word:
                        accs.setdefault(r["r0"], {}).setdefault(k, set()).add(acc_word[raw])
    xt = load(a.xtab, "W1085 private_xtab")
    builds = xt["builds"]
    refs = {}
    for cid in (350, 373, 370, 376, 65427):
        e = xt["classes"][str(cid)]
        if sorted(e["present_in"]) != sorted(builds):
            raise Broken("class %d is not in all %d HGU stacks: no maker consensus to compare" % (cid, len(builds)))
        mts = set()
        for b, codes in e["present_in"].items():
            mts |= set(codes)
        names = {9: "get", 8: "set", 4: "create", 6: "delete", 26: "get_next", 28: "get_current_data", 18: "test", 29: "set_table"}
        have = {names[c] for c in mts if c in names}
        refs[cid] = [x for x in ALL if x not in have]
    med = load(a.medesc, "MA5671A medesc")["classes"]
    lines = {}
    for l in open(a.mib, encoding="latin-1"):
        t = l.split()
        if len(t) >= 2 and t[0].isdigit():
            lines.setdefault(int(t[0]), []).append(l.rstrip("\n"))
    lay = {}
    for cid, r in med.items():
        cid = int(cid)
        attrs = [(x["n"], x["size"], "RW" if x["prop"][1] == "W" else "R", x["fmt"] == "TBL") for x in r["attrs"]]
        defs = {}
        if len(lines.get(cid, [])) == 1:
            for (nn, size, acc, tbl), t in zip(attrs, tokens(lines[cid][0])):
                if not tbl:
                    b = tok_bytes(t, size)
                    if any(b):
                        defs[nn] = b.hex()
        lay[cid] = (attrs, defs)
    return {"known": union, "refusals": refs, "layouts": lay, "n": n, "access": accs}


def compare(p, ev):
    out = []
    kn = set((p.get("known_classes") or {}).get("v", []))
    for c in sorted(ev["known"] - kn):
        out.append("known_classes: class %d is in the evidence, not in the library" % c)
    for c in sorted(kn - ev["known"]):
        out.append("known_classes: class %d is in the library, not in the evidence" % c)
    rows = {r["class"]: r for r in p.get("refusals", [])}
    for cid, acts in sorted(ev["refusals"].items()):
        r = rows.get(cid)
        if not r:
            out.append("refusals: class %d has no row (the evidence refuses %s)" % (cid, "/".join(acts)))
            continue
        if sorted(r["actions"]) != sorted(acts) or r.get("result") != 2:
            out.append("refusals: class %d refuses %s result %s; the evidence %s result 2" % (cid, "/".join(sorted(r["actions"])),
                       r.get("result"), "/".join(sorted(acts))))
    libc = {c["class"]: c for c in p.get("classes", []) if "attrs" in c}
    for c in p.get("classes", []):
        for x in c.get("access", []):
            seen = (ev.get("access") or {}).get(c["class"], {}).get(x["n"])
            if not seen:
                out.append("classes: class %d attribute %d: no image's array gives its access" % (c["class"], x["n"]))
            elif seen != {x["access"]}:
                out.append("classes: class %d attribute %d access %s; the images %s" % (c["class"], x["n"], x["access"],
                                                                                       "/".join(sorted(map(str, seen)))))
    for cid, c in sorted(libc.items()):
        if cid not in ev["layouts"]:
            out.append("classes: class %d has no layout in the evidence" % cid)
            continue
        attrs, defs = ev["layouts"][cid]
        mine = [(x["n"], x["size"], x["access"], bool(x.get("table"))) for x in c.get("attrs", [])]
        if mine != attrs:
            out.append("classes: class %d's layout %s differs from the evidence's %s" % (cid, mine, attrs))
        md = {d["n"]: d["hex"] for d in c.get("defaults", [])}
        if md != defs:
            out.append("classes: class %d's defaults %s differ from the evidence's %s" % (cid, md, defs))
    return out


def run(name, a):
    lib = library(a.lib) if not isinstance(a.lib, dict) else a.lib
    p = persona(lib, name)
    ev = facts_huawei(a)
    diffs = compare(p, ev)
    for d in diffs:
        print("persona_evidence: %s: %s" % (name, d))
    print("persona_evidence: %s: %d fact difference(s) over %d known classes, %d refusal rows, %d layouts (%d evidence files / "
          "tables)" % (name, len(diffs), len(ev["known"]), len(ev["refusals"]), len(p.get("classes", [])), ev["n"]))
    return 1 if diffs else 0


def selftest():
    """each mutant of a persona must give a difference against evidence built FROM the unmutated persona"""
    lib = library(None)
    bad = 0
    name = "huawei"
    p = persona(lib, name)
    ev = {"known": set(p["known_classes"]["v"]), "n": 1,
          "refusals": {r["class"]: r["actions"] for r in p.get("refusals", []) if r.get("result") == 2},
          "layouts": {c["class"]: ([(x["n"], x["size"], x["access"], bool(x.get("table"))) for x in c["attrs"]],
                                   {d["n"]: d["hex"] for d in c.get("defaults", [])}) for c in p.get("classes", [])
                      if "attrs" in c},
          "access": {c["class"]: {x["n"]: {x["access"]} for x in c["access"]} for c in p.get("classes", [])
                     if "access" in c}}
    if compare(p, ev):
        print("selftest %s: the unmutated persona differs from itself: BROKEN" % name)
        return 2
    # the first class of the persona's own layout (an entry of a modelled class - `absent` / `access` alone - has none)
    ci = next(i for i, c in enumerate(p.get("classes", [])) if c.get("attrs"))
    muts = [("a known class dropped", lambda q: q["known_classes"]["v"].pop()),
            ("a class added", lambda q: q["known_classes"]["v"].append(65000)),
            ("an attribute resized", lambda q: q["classes"][ci]["attrs"][0].__setitem__("size", 99)),
            ("a default changed", lambda q: q["classes"][ci].setdefault("defaults", [{"n": 1, "hex": "00"}])[0].__setitem__(
                "hex", "ee" * q["classes"][ci]["attrs"][q["classes"][ci]["defaults"][0]["n"] - 1]["size"]))]
    if p.get("refusals"):
        muts.append(("a refusal action dropped", lambda q: q["refusals"][0]["actions"].pop()))
    if any("access" in c for c in p.get("classes", [])):
        muts.append(("an attribute's access flipped", lambda q: [x.__setitem__("access", "R") for c in q["classes"]
                                                                  for x in c.get("access", [])]))
    for why, m in muts:
        q = copy.deepcopy(p)
        m(q)
        caught = bool(compare(q, ev))
        print("selftest %s: %-28s %s" % (name, why, "caught" if caught else "NOT CAUGHT"))
        bad += 0 if caught else 1
    print("persona_evidence selftest: %s" % ("PASS" if not bad else "FAIL (%d)" % bad))
    return 1 if bad else 0


def main():
    if len(sys.argv) > 1 and sys.argv[1] in ("-h", "--help"):
        print(__doc__)
        return 0
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("persona", choices=["huawei", "selftest"])
    for k in ("fwa", "medesc", "mib", "xtab", "hwme"):
        ap.add_argument("--" + k)
    ap.add_argument("--lib", default=None, help="a merged library file (default: the source compiled, lib_dist.merge())")
    try:
        a = ap.parse_args()
    except SystemExit as e:
        return 3 if e.code else 0
    if a.persona == "selftest":
        return selftest()
    need = ("fwa", "medesc", "mib", "xtab")
    miss = [k for k in need if not getattr(a, k)]
    if miss:
        print("persona_evidence: %s needs --%s" % (a.persona, " --".join(miss)), file=sys.stderr)
        return 3
    try:
        return run(a.persona, a)
    except (Broken, KeyError, ValueError, OverflowError, OSError) as e:
        print("persona_evidence: BROKEN PROBE: %s" % e)
        return 2


if __name__ == "__main__":
    sys.exit(main())
