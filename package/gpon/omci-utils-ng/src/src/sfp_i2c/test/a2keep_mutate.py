#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""a2keep_mutate.py — W862: do config_onu's cred_test rows `w862_*` BITE?

The rules (sfp_img.c sfp_img_unchanged / sfp_img_keep_stored_volatile, sfp_i2c.c sfp_same_image, sfp_env.c env_update and the
write sequence it runs, omng_env.c omng_uenv_write):
  S1    a save whose image equals the stored one outside the A2 bytes the unit rewrites at run time writes nothing;
  W862  a save that IS due stores the STORED image's run-time bytes, so the env changes only in bytes someone owns and a field
        set + cleared leaves sfp_a2_info as it was, byte for byte (stock2 stores the live bytes at every save).
cred_test.py's rows w862_* run the real config_onu (Save & Apply = `reload`) with the real sfp_i2c (sandbox build) against a
fake EEPROM whose run-time bytes move between steps. This script rebuilds build/mips/sfp_i2c.sbx with ONE source mutation at a
time — with the exact compile command `make -n` prints for it (sbx_mut.py) — and requires each mutant to FAIL its named rows;
the unmutated build must pass every w862_ row first. The runner is tools/mutlib.py (control first, needles exactly once,
mutants in parallel, each in its own directory under --mut-dir).

  a2keep_mutate.py --make-dir <omci-utils-ng> --mut-dir <scratch dir>
  (needs build/mips/{config_onu,config_onu.sbx,sfp_i2c.sbx,co_omcidstub,co_argrec}: `make test-sfp_i2c-a2keep-mutate` builds them)
rc 0 every mutant CAUGHT · 1 a mutant SURVIVED · 2 BROKEN (no compile command, a mutation text not found exactly once, a mutant
that does not compile, the control failing, cred_test not producing a row)
"""
import argparse, os, re, sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sbx_mut as sm  # noqa: E402

mutlib = sm.mutlib

ROWS = "w862_"
# (name, file under src/sfp_i2c, old text (must occur exactly once), new text, rows that must FAIL)
MASK_OFF = ("sfp_img.c", "if (live[i] != stored[i] && !(minor == 1 && sfp_a2_volatile(i))) return false;",
            "if (live[i] != stored[i]) return false;")
KEEP_OFF = ("sfp_i2c.c", "if (dec >= SFP_IMG && sfp_img_keep_stored_volatile(c->minor[i], kv, st) &&",
            "if (0 && dec >= SFP_IMG && sfp_img_keep_stored_volatile(c->minor[i], kv, st) &&")
NOWRITE = ["w862_pw_reload_liveddm_nowrite", "w862_loid_reload_liveddm_nowrite", "w862_sfp_resave_liveddm",
           "w862_sfp_resave_liveddm_uuencoded"]
KEPT = ["w862_loid_set_clear_roundtrip", "w862_vendor_id_written"]
# (name, [(file under src/sfp_i2c — or a tree-relative path —, old text (must occur exactly once), new text)], rows that must FAIL)
MUTANTS = [
    # S1: the change test compares the whole image (the run-time bytes count). Under W862 a save of a CANONICALLY encoded
    # stored image then still writes nothing (the image it would write IS the stored one: env_update sees no change), so only
    # the row whose stored value is in another valid text form catches it alone; with the keep off too, every no-write row does
    ("mask_off", [MASK_OFF], ["w862_sfp_resave_liveddm_uuencoded"]),
    ("mask_and_keep_off", [MASK_OFF, KEEP_OFF], NOWRITE + KEPT),
    # W862: a due save stores the live run-time bytes (stock2's store)
    ("keep_off", [KEEP_OFF], KEPT),
    # W862: the write sequence drops the callback's value (writes what the caller passed: the live image) — omng_env.c's
    # omng_uenv_write since W1363 (sfp_env.c's env_update until then)
    ("value_dropped", [("src/common/omng_env.c", "w->val[w->nb] = val;", "w->val[w->nb] = values[i];")], KEPT),
    # W862: the keep takes only part of the run-time bytes (the DDM words, not the flags / daemon-start bytes)
    ("keep_ddm_only", [("sfp_img.c", "if (sfp_a2_volatile(i) && img[i] != stored[i]) { img[i] = stored[i]; ch = true; }",
                        "if (i < 106 && sfp_a2_volatile(i) && img[i] != stored[i]) { img[i] = stored[i]; ch = true; }")], KEPT),
]


def rows(out):
    r = {}
    for ln in out.splitlines():
        m = re.match(r"^(w862_\S+)\s+(PASS|FAIL|BROKEN)\b", ln)
        if m:
            r[m.group(1)] = m.group(2)
    return r


def main():
    ap = argparse.ArgumentParser()
    for k in ("make-dir", "mut-dir"):
        ap.add_argument("--" + k, required=True)
    a = ap.parse_args()
    mk = os.path.realpath(a.make_dir)
    b = os.path.join(mk, "build/mips")

    def run_cred(sfp, d):
        work = os.path.join(d, "build/scratch/config_onu_cred")     # cred_test refuses any other suffix
        os.makedirs(work, exist_ok=True)
        env = dict(os.environ, QEMU_CPU=os.environ.get("QEMU_CPU", "34Kf"))
        r = mutlib.sh([sys.executable, os.path.join(mk, "src/config_onu/test/cred_test.py"),
                       "--co", os.path.join(b, "config_onu"), "--sbx", os.path.join(b, "config_onu.sbx"), "--sfp", sfp,
                       "--omcidstub", os.path.join(b, "co_omcidstub"), "--argrec", os.path.join(b, "co_argrec"),
                       "--src", os.path.join(mk, "src/config_onu"), "--work", work, "--only", ROWS], cwd=mk, env=env)
        return rows(r.out), r.out

    def control(d):
        r0, out0 = run_cred(os.path.join(mk, sm.SBX), d)
        if len(r0) < 5 or any(v != "PASS" for v in r0.values()):
            return "the rows (%s)\n%s" % (r0, out0[-2000:])

    def one(m, d):
        must = m.row[2]
        r, out = run_cred(sm.build(mk, sm.SBX, m, d), d)
        if any(v == "BROKEN" for v in r.values()) or any(n not in r for n in must):
            raise mutlib.Broken("cred_test did not run its rows\n%s" % out[-1200:])
        bad = sorted(n for n, v in r.items() if v == "FAIL")
        return mutlib.verdict(all(r.get(n) == "FAIL" for n in must), "— FAIL %s, required %s" % (bad, must))

    muts = [mutlib.Mutant(r[0], [(f if "/" in f else sm.SFP + f, o, n) for f, o, n in r[1]], r) for r in MUTANTS]
    return mutlib.run("a2keep_mutate", muts, one, control=control, work=a.mut_dir)


if __name__ == "__main__":
    sys.exit(mutlib.main("a2keep_mutate", main))
