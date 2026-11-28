#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""drops_strip_check.py — the drop record's document through the stripper, in both consent modes (TASKS #701, W1097).

    drops_strip_check.py --doc drops.json --checker src/common/status_check.py [--c build/host/omng_strip --schema S]

drops.json is ngd_drop_test's replay of the 2026-11-03 drop (NGD_DROP_TEST_DOC). What it proves:
  · the document is schema-valid (tool `drops`) with the planted canaries absent (status_check.validate_text);
  · without consent the stripper keeps the record WHOLE — every field is diagnostic by design (no serial, ident or credential
    is ever copied into a record), so a report without consent carries the same evidence as one with it;
  · with consent the same;
  · the decisive facts survive both modes: the Deactivate_ONU-ID, an upstream PLOAM, target=self / target=other with the maker
    code, the OMCI MIB resets, the wall-clock time;
  · no form of the planted serial digits / password / PON-ID text is in either output (the test planted them in the replay);
  · --c: OUR C stripper (the one the logger links, libomng_strip.a's program) prints the same structures.
Writes drops.canaries beside the document (test-status-json's --all reads it). rc 0 pass · 1 a failure · 2 broken probe."""
import argparse, importlib.util, json, os, subprocess, sys

CANARIES = ["qZ7xPw4kR2", "PONID12"]
DIGITS = ["6f97629b", "6F97629B", "c4512a77", "C4512A77", "111,151,98,155"]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--doc", required=True)
    ap.add_argument("--checker", required=True)
    ap.add_argument("--c")
    ap.add_argument("--schema")
    a = ap.parse_args()
    if not os.path.isfile(a.doc):
        print("drops_strip_check: BROKEN PROBE: %s missing (ngd_drop_test did not write it)" % a.doc)
        return 2
    spec = importlib.util.spec_from_file_location("status_check", a.checker)
    sc = importlib.util.module_from_spec(spec)
    sys.path.insert(0, os.path.dirname(os.path.abspath(a.checker)))
    spec.loader.exec_module(sc)
    text = open(a.doc, encoding="latin1").read()
    doc = json.loads(text)
    fails = []

    def check(name, cond, detail=""):
        print("%s %s%s" % ("ok  " if cond else "FAIL", name, (" -- " + str(detail)[:300]) if detail and not cond else ""))
        if not cond:
            fails.append(name)

    recs = (doc.get("drops") or {}).get("records") or []
    if not recs:
        print("drops_strip_check: BROKEN PROBE: the document holds no record")
        return 2
    errs = sc.validate_text(text, "drops", CANARIES)
    check("drops.schema_valid_no_canary", not errs, "; ".join(errs[:3]))
    outs = {}
    for keep in (False, True):
        o = sc.strip_personal(json.loads(text), "drops", keep)
        mode = "consent" if keep else "no_consent"
        outs[mode] = o
        check("drops.%s_keeps_the_record_whole" % mode, o == doc,
              "a field was dropped: %s" % sorted(set(json.dumps(doc)) ^ set(json.dumps(o)))[:5])
        t = json.dumps(o)
        r = (o.get("drops") or {}).get("records") or [{}]
        names = [e.get("name") for e in r[0].get("ploam", [])]
        check("drops.%s_keeps_the_evidence" % mode,
              "Deactivate_ONU-ID" in names and any(e.get("dir") == "us" for e in r[0].get("ploam", [])) and
              '"info": "assign=7 target=self", "maker": "HWTC"' in t and '"info": "target=other neighbour=A", "maker": "ZTEG"' in t
              and "assign=14" not in t
              and '"action_name": "MIB reset"' in t and r[0].get("wall"), names[:6])
        check("drops.%s_no_serial_password_or_ponid" % mode, not any(x in t for x in CANARIES + DIGITS),
              [x for x in CANARIES + DIGITS if x in t])
    if a.c:
        if not (os.access(a.c, os.X_OK) and a.schema and os.path.isfile(a.schema)):
            print("drops_strip_check: BROKEN PROBE: --c %s / --schema %s not usable" % (a.c, a.schema))
            return 2
        for keep in (False, True):
            p = subprocess.run([a.c] + (["--keep-personal"] if keep else []) + [a.schema, "drops", a.doc], capture_output=True)
            mode = "consent" if keep else "no_consent"
            try:
                got = json.loads(p.stdout)
            except ValueError:
                got = None
            check("drops.c_stripper_%s_equal" % mode, p.returncode == 0 and got == outs[mode], (p.returncode, p.stderr[:200]))
    with open(os.path.join(os.path.dirname(os.path.abspath(a.doc)), "drops.canaries"), "w") as f:
        f.write("\n".join(CANARIES) + "\n")
    print("drops_strip_check: %d failed" % len(fails))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
