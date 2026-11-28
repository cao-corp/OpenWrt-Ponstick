#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""omcc_values.py — every OMCC version something offers the user, for `make test-omcid-omcc` (TASKS #666, W945 Q1).

    omcc_values.py --library build/personas.json --keys <`config_onu keys` output> [--luci <luci-app-gpon gpon.js>]

Prints one comma-separated line of decimal values (sorted, unique): every `omcc` the persona library presents (a device's, a
stack's — the version the profile in force shows the OLT where the owner sets none: W1189 R3), and every version THE option
registry accepts for gpon.onu.omcc_version — column 7 of `config_onu keys` (gk_form_spec's `omcc:V,V,…`, which is the predicate
co_omcc_known itself, enumerated). Since W1026 that registry is the assistant's validator (fixes.uc key_check hands the value to
`config_onu key_check`) and since W1025 it is LuCI's too (gpon.js keyCheck reads the same column through rpcd key_forms): one
list. omcid's unit test (t_fw_omcc_80) then builds the MIB at each value over every shipped template and reads ONU2-G
attribute 2 back: a value offered anywhere that omcid cannot run (stock2's 128 / 129 before OMCID-FIX(omcc 80 and 81)) or does
not report as itself (an unknown one becomes 0x82) fails there.
The texts that SAY the versions to the user must say that list: column 8 (gk_format_text, the key table / reference) and, with
--luci, LuCI's refusal text (keyRefusal `case 'omcc'`). A text naming a version the predicate refuses, or missing one it
accepts, is rc 1 (W1029: the old probe read fixes.uc's refusal text as the validator, and that text is gone with VALIDATE).
rc 0 · 1 a text and the predicate disagree · 2 BROKEN PROBE: a named file is missing, or a source yields no value (its shape
changed: the probe would read 0).
Limitation: the library's values are read as data, not checked against the registry — a device or a stack may PRESENT a
version the option refuses (Huawei's 133, the FGW6's 134: omcid runs 160 under it); omcid_test runs every one of them anyway.
"""
import argparse, json, os, re, sys

KEY = "gpon.onu.omcc_version"


def broken(msg):
    print("BROKEN PROBE: omcc_values.py: %s" % msg, file=sys.stderr)
    sys.exit(2)


def ranges(text):
    out = set()
    for a, b in re.findall(r"(\d{3})(?:-(\d{3}))?", text):
        lo, hi = int(a), int(b or a)
        out.update(range(lo, hi + 1))
    return out


def registry(path):
    """(the predicate's set from the FORM column, the set the WORDS column names) for gpon.onu.omcc_version"""
    if not os.path.isfile(path):
        broken("%s missing" % path)
    lines = open(path, encoding="utf-8").read().split("\n")
    if not lines or lines[0].strip() != "omng-keys 5":
        broken("%s is no `config_onu keys` table (header %r, want 'omng-keys 5')" % (path, lines[0][:40] if lines else ""))
    rows = [l.split("\t") for l in lines[1:] if l.split("\t")[0] == KEY]
    if len(rows) != 1 or len(rows[0]) < 8:
        broken("%d %s row(s) with a form and words column in %s" % (len(rows), KEY, path))
    form, words = rows[0][6], rows[0][7]
    if not form.startswith("omcc:") or not re.fullmatch(r"\d+(,\d+)*", form[5:]):
        broken("%s's form is %r, not omcc:V,V,…" % (KEY, form[:80]))
    pred = {int(x) for x in form[5:].split(",")}
    named = ranges(words)
    if not named:
        broken("%s's words column names no version: %r" % (KEY, words[:80]))
    return pred, named


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--library", required=True, help="the built persona library (build/personas.json)")
    ap.add_argument("--keys", required=True, help="the output of `config_onu keys` (omng-keys 5)")
    ap.add_argument("--luci")
    a = ap.parse_args()
    if not os.path.isfile(a.library):
        broken("%s missing" % a.library)
    pre = set()
    lib = json.load(open(a.library))
    for p in lib.get("models", []) + lib.get("families", []):   # (library format 4: a model's or a family's cell 257.2)
        v = ((p.get("cells") or {}).get("257.2") or {}).get("v")
        if isinstance(v, int) and not isinstance(v, bool):
            pre.add(v)
    if not pre:
        broken("no `omcc` in %s" % a.library)
    pred, named = registry(a.keys)
    texts = [("the registry's words (config_onu keys column 8)", named)]
    if a.luci:
        if not os.path.isfile(a.luci):
            broken("%s missing" % a.luci)
        m = re.search(r"case 'omcc':\s*return _\('([^']*)'\)", open(a.luci, encoding="utf-8").read())
        if not m or not ranges(m.group(1)):
            broken("no omcc refusal text (keyRefusal case 'omcc') in %s" % a.luci)
        texts.append(("LuCI's refusal text (%s)" % os.path.basename(a.luci), ranges(m.group(1))))
    bad = 0
    for what, s in texts:
        if s != pred:
            bad = 1
            print("omcc_values.py: %s and the registry's predicate disagree: named but refused %s, accepted but not named %s"
                  % (what, sorted(s - pred) or "none", sorted(pred - s) or "none"), file=sys.stderr)
    print(",".join(str(v) for v in sorted(pre | pred)))
    return bad


if __name__ == "__main__":
    sys.exit(main())
