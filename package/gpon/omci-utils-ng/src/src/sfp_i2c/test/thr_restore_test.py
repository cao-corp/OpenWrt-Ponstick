#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""thr_restore_test.py — D31 (user, 2026-10-01; DECISIONS.md): at the boot load (`sfp_i2c -d yes`) a unit whose STORED A2
thresholds (A2[0..39]) are all zero, whose A2 region this run loaded, and whose A0 is the MA5671A's gets the MA5671A factory
table back — in the driver and in the stored image (A2[0..39] ONLY), with ONE env write, one syslog + stderr line — and
nothing else ever changes. Runs in W472's sandbox through sbx_diff.py's runner (the same fake device, file-backed env and
run_sfp.sh), OUR binary only: stock has no such behaviour, so every scenario states its own property.
  restore        zero thresholds, MA5671A A0, `-d yes`       -> driver + stored A2[0..39] = the factory table, the stored
                                                               CC_DMI (A2[95]) = the sum of the stored A2[0..94] (W1243: it
                                                               was the sum over the zero thresholds), every other stored
                                                               byte / env key unchanged, 1 write, the line, rc 0
                 then `-d yes` again, same boot (S26)        -> 0 writes, no line
                 then a new boot (driver + marker cleared)   -> 0 writes, no line, the driver loads the factory table
  restore_cc     W1243: the same with the stored CC_DMI WRONG  -> restored AND stored (1 write, a consistent CC_DMI), no
                 (the load serves it corrected: SFP-CC)          checksum line; the next boot -> 0 writes, no line
  status         a restore, then `sfp_i2c -a` this boot      -> thresholds_restored {at_s, stored: true}, thresholds_zero
                                                               false, the document valid against status_schema_v1.json,
                                                               `thresholds` (TASKS #545, W646) = the factory table, decoded,
                                                               and = the driver's A2[0..39];
                 the daemon on a boot WITHOUT a restore      -> thresholds_restored null, `thresholds` = the stored built-in
                                                               table (= the driver's)
  nonzero        MA5671A A0, non-zero stored thresholds      -> untouched, 0 writes, no line
  other_model    zero thresholds, A0 part number G-010S-P    -> untouched, 0 writes, no line
  default_a0     zero thresholds, no stored A0 (built-in LANTIQ default loaded) -> untouched, 0 writes, no line
  unloaded       zero thresholds, MA5671A, the A2 device absent (the load fails) -> nothing restored, 0 writes, no line
  no_load        the same env, verbs that do not load (`-t 0`, `-P enable`) on an unloaded region -> 0 writes, no line
  write_fail     the env cannot be WRITTEN (overlapping copies: read, never written) -> the driver gets the table, env
                                                               untouched, the failure line on stderr + syslog, rc 0;
                 `-d yes` again the same boot                -> the driver gets it again, NO second write attempt
                                                               (one attempt per boot), the "already tried" line;
                 the next boot, env writable again           -> restored and stored, 1 write
Exit 0 all hold · 1 a property failed · 2 BROKEN PROBE (a run produced no rc or no env).
Each group above (each status part) runs in its own sandbox, <work>/tr/<i>/..., in parallel through the shared pool
(tools/test_slots.py, #512: ~17 s serial -> ~7 s); the rows are printed afterwards in this order.

  thr_restore_test.py --bin build/mips/sfp_i2c.sbx --work <.../build/scratch/sfp_i2c_sandbox> --sandbox <sandbox_w472> [--keep]
  thr_restore_test.py ... --mutate --make-dir <omci-utils-ng> --mut-dir <scratch dir>
      builds each MUTANT of sfp_i2c.c (MUTANTS below: the restore call, the zero test, the identity test, the one-attempt-
      per-boot bound) with the exact compile command `make -n` prints for build/mips/sfp_i2c.sbx and runs the scenarios on
      it (after the UNMUTATED binary passed: else BROKEN, rc 2); rc 0 = every mutant is CAUGHT by the scenarios it names
      (and the sfp_region_loaded(a) test is reported: it is NOT load-bearing inside `-d yes`, whose A2 load always precedes
      it — see IMPL_SFP_I2C.md §3 D31).
"""
import argparse, json, os, re, shlex, signal, subprocess, sys

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sbx_diff as sd                                       # noqa: E402

FACTORY = bytes.fromhex("5f00ce005a00d3008ca0753088b87918afc8000088b800009b8222d07b862bd409cf000d07cb0010")
LINE_OK = "restored the MA5671A factory A2 alarm thresholds: the stored ones were all zero"
LINE_FAIL = "but storing them in the U-Boot environment failed"
LINE_AGAIN = "storing them was already tried this boot"
MARKER = "tmp/run/omci-ng/sfp_i2c.thr_restored"                # /var/run/omci-ng inside the sandbox (var -> /tmp)
HUAWEI = "raw=20:" + b"HUAWEI".ljust(16).hex()
MA5671A = "raw=40:" + b"MA5671A".ljust(16).hex()
G010 = "raw=40:" + b"G-010S-P".ljust(16).hex()
A2Z = 'envset sfp_a2_info "$(img a2 sn=FAKE00000001 mode=2 pw=pw34567890 raw=0:%s)"' % ("00" * 40)
A2N = 'envset sfp_a2_info "$(img a2 sn=FAKE00000001 mode=2 pw=pw34567890)"'   # the built-in A2: non-zero thresholds
A0M = 'envset sfp_a0_low_128 "$(img a0 vsn=FAKESN0001 %s %s)"' % (HUAWEI, MA5671A)
A0G = 'envset sfp_a0_low_128 "$(img a0 vsn=FAKESN0001 %s %s)"' % (HUAWEI, G010)
OVL = "sed -i 's|^/dev/mtd1 0x40000 |/dev/mtd1 0x0 |' $R/etc/fw_env.config"
# a new boot on a chained run: the driver zeroed (insmod), tmpfs gone (the markers), the env config as shipped
REBOOT = ("cp $R/cfg/w472/seed/inst0.bin $R/cfg/w472/state/inst0.bin; cp $R/cfg/w472/seed/inst1.bin $R/cfg/w472/state/inst1.bin; "
          "rm -f $R/tmp/run/omci-ng/sfp_i2c.*; cp $W/fw_env.config.pristine $R/etc/fw_env.config")

MUTANTS = [
    # name, old, new, the scenarios that must FAIL
    ("no_restore_call", "else if (from_env) thr_restore(a0id, buf, dec);", "else if (0) thr_restore(a0id, buf, dec);",
     ("restore", "status", "write_fail")),
    ("no_zero_test", "if (!sfp_thresholds_zero(a2) || dec < SFP_IMG", "if (dec < SFP_IMG", ("nonzero", "restore")),
    ("no_identity_test", "|| !sfp_a0_is_ma5671a(a0id) ", "", ("other_model", "default_a0")),
    ("no_boot_bound", "if (thr_marker(0, &stored_before)) {", "if (0 && thr_marker(0, &stored_before)) {",
     ("write_fail",)),
    # W1243: the stored image keeps the CC_DMI of the zero thresholds; the race check compares the stored image raw (a stored
    # stale CC_DMI then reads as another writer: never stored)
    ("stale_cc_stored", "\tsfp_checksums(img, 1);              /* SFP-CC (W1243)", "\t(void)0;              /* SFP-CC (W1243)",
     ("restore", "restore_cc")),
    ("race_check_raw", "(sfp_cc_fix(st, 1, 0), !memcmp(st, c->orig, SFP_IMG))", "!memcmp(st, c->orig, SFP_IMG)",
     ("restore_cc",)),
]
# reported, not required: (a) is implied by the call site (thr_restore runs only after the A2 load's dev_set succeeded)
SURVIVOR = ("no_loaded_test", "|| !sfp_region_loaded(1, a2)) return;", ") return;")


def a2_stored(res):
    return sd.a2_of(res)


def env_kv(res, when="env_after"):
    return (res[when][0] or {}) if res[when] else {}


def drv(res, lo, hi):
    return bytes(res["inst1"][1 + lo:1 + hi])


def others_same(res):
    """every env key but sfp_a2_info unchanged, and the stored A2 unchanged outside A2[0..39]"""
    b, a = env_kv(res, "env_before"), env_kv(res)
    keys = [k for k in set(b) | set(a) if k != "sfp_a2_info" and b.get(k) != a.get(k)]
    ib, ia = sd.decode_img(b.get("sfp_a2_info")), sd.decode_img(a.get("sfp_a2_info"))
    # A2[95] (CC_DMI) follows the thresholds (W1243): checked by cc_ok, not here
    outside = ib is not None and ia is not None and ib[40:95] == ia[40:95] and ib[96:] == ia[96:]
    return not keys and outside, "other keys changed %s, stored A2[40..639] but CC_DMI unchanged %s" % (sorted(keys), outside)


def cc_ok(a2):
    """the stored A2's CC_DMI = the sum of its bytes 0..94 (summed here)"""
    return a2 is not None and a2[95] == sum(a2[0:95]) & 0xff


def untouched(res):
    ok = sd.writes(res) == 0 and res["envraw_after"] == res["envraw_before"] and "MA5671A factory" not in \
        res["stderr"] + res["syslog"]
    return ok, "writes %s, env file untouched %s, restore line %s" % (
        sd.writes(res), res["envraw_after"] == res["envraw_before"], "MA5671A factory" in res["stderr"] + res["syslog"])


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--bin", required=True)
    ap.add_argument("--work", required=True)
    ap.add_argument("--sandbox", required=True)
    ap.add_argument("--keep", action="store_true")
    ap.add_argument("--mutate", action="store_true")
    ap.add_argument("--make-dir")
    ap.add_argument("--mut-dir")
    ap.add_argument("--only")
    a = ap.parse_args()
    lk = sd.lock_workdir(a.work, "tr")                      # noqa: F841 (held until exit; <work>/tr is this tool's)
    if a.mutate:
        sys.exit(mutate(a))
    sys.exit(run_all(a, a.bin, a.keep, a.only, verbose=True)[0])


def run_all(a, binary, keep, only=None, verbose=True):
    """every scenario group (one status part each) in its own sandbox, in parallel through the shared pool (#512); each
    group returns its report rows and they are printed afterwards in the serial order"""
    failed, broken = set(), 0
    sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "common"))
    import status_check

    def run(sb, name, steps, events=(), timeout=25):
        chained, out = False, []
        for i, (args, setup) in enumerate(steps):
            sb.install("ours")
            ev = events if i == len(steps) - 1 else ()
            r = sb.run("tr_%s_%d" % (name, i), args, setup.replace("%R%", sb.R), chained, timeout, ev)
            r["marker"] = None
            try:
                r["marker"] = open(os.path.join(sb.R, MARKER)).read()
            except OSError:
                pass
            out.append(r)
            chained = True
        return out

    def report(scen, part, ok, why, res):
        nonlocal broken
        if res is None or res["rc"] is None or res["env_after"][0] is None:
            broken += 1
            print("  BROKEN %-12s %-14s no rc / no env" % (scen, part))
            return
        if not ok:
            failed.add(scen)
        if verbose or not ok:
            print("  %-4s %-12s %-14s %s" % ("ok" if ok else "FAIL", scen, part, why))
        if not ok and verbose:
            print("    rc=%s stderr=%r\n    syslog=%r" % (res["rc"], res["stderr"][-300:], res["syslog"][-600:]))

    def want(s):
        return only is None or re.search(only, s)

    groups = []                              # (rough seconds, fn(sandbox) -> [(scen, part, ok, why, res)]), serial order

    def g_restore(sb):
        rows = []
        r1, r2, r3 = run(sb, "restore", [(["-d", "yes"], A2Z + "; " + A0M), (["-d", "yes"], ""), (["-d", "yes"], REBOOT)])
        a2 = a2_stored(r1)
        cc = sum(r1["inst1"][1:1 + 95]) & 0xff
        o_ok, o_why = others_same(r1)
        b2 = sd.decode_img(env_kv(r1, "env_before").get("sfp_a2_info"))
        fixture = b2 is not None and b2[0:40] == bytes(40) and cc_ok(b2)          # zero thresholds, a consistent CC_DMI
        ok = (fixture and drv(r1, 0, 40) == FACTORY and a2 is not None and a2[0:40] == FACTORY and cc_ok(a2) and o_ok and
              sd.writes(r1) == 1 and LINE_OK in r1["stderr"] and LINE_OK in r1["syslog"] and r1["rc"] == 0 and
              r1["inst1"][1 + 95] == cc and r1["marker"] is not None and r1["marker"].rstrip().endswith(" 1"))
        rows.append(("restore", "first boot", ok, "fixture %s, driver %s, stored %s, stored CC_DMI ok %s, %s, writes %s, line "
                     "stderr/syslog %s/%s, rc %s, driver CC_DMI ok %s, marker %r" % (
                         fixture, drv(r1, 0, 40) == FACTORY, a2 is not None and a2[0:40] == FACTORY, cc_ok(a2), o_why,
                         sd.writes(r1), LINE_OK in r1["stderr"], LINE_OK in r1["syslog"], r1["rc"], r1["inst1"][1 + 95] == cc,
                         r1["marker"]), r1))
        ok = sd.writes(r2) == 0 and "MA5671A factory" not in r2["stderr"] + r2["syslog"] and drv(r2, 0, 40) == FACTORY
        rows.append(("restore", "same boot S26", ok, "writes %s, line %s, driver factory %s" % (
            sd.writes(r2), "MA5671A factory" in r2["stderr"] + r2["syslog"], drv(r2, 0, 40) == FACTORY), r2))
        ok = sd.writes(r3) == 0 and "MA5671A factory" not in r3["stderr"] + r3["syslog"] and drv(r3, 0, 40) == FACTORY \
            and r3["marker"] is None
        rows.append(("restore", "next boot", ok, "writes %s, line %s, driver loads the factory table %s, marker %r" % (
            sd.writes(r3), "MA5671A factory" in r3["stderr"] + r3["syslog"], drv(r3, 0, 40) == FACTORY, r3["marker"]), r3))
        return rows

    if want("restore"):
        groups.append((5, g_restore))

    def g_restore_cc(sb):
        """W1243: zero thresholds AND a stored CC_DMI that is not their sum (0x5a over bytes that do not sum to it)"""
        rows = []
        bad = A2Z.replace("raw=0:", "post=95:5a raw=0:")
        r1, r2 = run(sb, "restore_cc", [(["-d", "yes"], bad + "; " + A0M), (["-d", "yes"], REBOOT)])
        b2 = sd.decode_img(env_kv(r1, "env_before").get("sfp_a2_info"))
        fixture = b2 is not None and b2[0:40] == bytes(40) and not cc_ok(b2)
        a2 = a2_stored(r1)
        o_ok, o_why = others_same(r1)
        quiet = "has a wrong checksum" not in r1["syslog"] + r1["stderr"]
        ok = (fixture and drv(r1, 0, 40) == FACTORY and a2 is not None and a2[0:40] == FACTORY and cc_ok(a2) and o_ok and
              sd.writes(r1) == 1 and LINE_OK in r1["syslog"] and quiet and r1["rc"] == 0 and
              r1["inst1"][1 + 95] == sum(r1["inst1"][1:1 + 95]) & 0xff)
        rows.append(("restore_cc", "first boot", ok, "fixture CC_DMI wrong %s, driver %s, stored %s, stored CC_DMI ok %s, %s, "
                     "writes %s, restore line %s, no checksum line %s, rc %s" % (
                         fixture, drv(r1, 0, 40) == FACTORY, a2 is not None and a2[0:40] == FACTORY, cc_ok(a2), o_why,
                         sd.writes(r1), LINE_OK in r1["syslog"], quiet, r1["rc"]), r1))
        quiet2 = "has a wrong checksum" not in r2["syslog"] + r2["stderr"]
        ok = (sd.writes(r2) == 0 and "MA5671A factory" not in r2["stderr"] + r2["syslog"] and quiet2 and
              drv(r2, 0, 40) == FACTORY)
        rows.append(("restore_cc", "next boot", ok, "writes %s, restore line %s, no checksum line %s, driver factory %s" % (
            sd.writes(r2), "MA5671A factory" in r2["stderr"] + r2["syslog"], quiet2, drv(r2, 0, 40) == FACTORY), r2))
        return rows

    if want("restore_cc"):
        groups.append((5, g_restore_cc))

    def g_status(part, first):
        def f(sb):
            TERM = [(6, ("sig", signal.SIGTERM))]
            rs = run(sb, "status_" + part.replace(" ", "_"), [(["-d", "yes"], first), (["-a"], sd.CANNED)], events=TERM,
                     timeout=30)
            r = rs[-1]
            st, errs = None, ["no status file"]
            if r["status"]:
                errs = status_check.validate_text(r["status"], "sfp_i2c", ())
                st = (json.loads(r["status"]) or {}).get("sfp_i2c")
            tr = (st or {}).get("thresholds_restored", "ABSENT")
            # TASKS #545 (W646): the published table is the one the host reads — the factory table after a restore (the
            # daemon starts after this boot's -d yes), the stored built-in one otherwise — and the driver holds it
            want_t = FACTORY if part == "restored" else bytes(sd.a2_default()[0:40])
            t_ok, t_why = sd.thr_matches((st or {}).get("thresholds"), drv(r, 0, 40))
            t_ok = t_ok and drv(r, 0, 40) == want_t
            if part == "restored":
                ok = (not errs and isinstance(tr, dict) and isinstance(tr.get("at_s"), int) and tr.get("stored") is True
                      and st.get("thresholds_zero") is False and t_ok)
            else:
                ok = not errs and tr is None and (st or {}).get("thresholds_zero") is False and t_ok
            return [("status", part, ok, "thresholds_restored %r, thresholds_zero %r, thresholds %s (%s table %s), "
                     "schema errors %s" % (tr, (st or {}).get("thresholds_zero"), t_why,
                                           "factory" if part == "restored" else "stored built-in", drv(r, 0, 40) == want_t,
                                           errs[:3]), r)]
        return f

    if want("status"):
        for part, first in (("restored", A2Z + "; " + A0M), ("no restore", A2N + "; " + A0M)):
            groups.append((9, g_status(part, first)))

    def g_untouched(scen, args, setup):
        def f(sb):
            r = run(sb, scen, [(args, setup)])[0]
            ok, why = untouched(r)
            if scen == "nonzero":
                ok = ok and drv(r, 0, 40) != FACTORY and drv(r, 0, 40) == bytes(sd.a2_default()[0:40])
                why += ", driver keeps the stored thresholds %s" % (drv(r, 0, 40) == bytes(sd.a2_default()[0:40]))
            elif scen != "unloaded":
                ok = ok and drv(r, 0, 40) == b"\0" * 40
                why += ", driver thresholds still zero %s" % (drv(r, 0, 40) == b"\0" * 40)
            return [(scen, "-d yes", ok, why, r)]
        return f

    for scen, args, setup in (("nonzero", ["-d", "yes"], A2N + "; " + A0M),
                              ("other_model", ["-d", "yes"], A2Z + "; " + A0G),
                              ("default_a0", ["-d", "yes"], A2Z),
                              ("unloaded", ["-d", "yes"], A2Z + "; " + A0M + "; rm -f $R/dev/sfp_eeprom1")):
        if want(scen):
            groups.append((2, g_untouched(scen, args, setup)))

    def g_noload(part, args):
        def f(sb):
            r = run(sb, "noload_" + part.strip("-").replace(" ", "_"), [(args, A2Z + "; " + A0M)])[0]
            ok, why = untouched(r)
            return [("no_load", part, ok, why, r)]
        return f

    if want("no_load"):
        for part, args in (("-t", ["-t", "0"]), ("-P enable", ["-P", "enable"])):
            groups.append((2, g_noload(part, args)))

    def g_write_fail(sb):
        rows = []
        r1, r2, r3 = run(sb, "write_fail", [(["-d", "yes"], A2Z + "; " + A0M + "; " + OVL), (["-d", "yes"], ""),
                                            (["-d", "yes"], REBOOT)])
        ok = (drv(r1, 0, 40) == FACTORY and r1["envraw_after"] == r1["envraw_before"] and LINE_FAIL in r1["stderr"] and
              LINE_FAIL in r1["syslog"] and r1["rc"] == 0 and (r1["marker"] or "").rstrip().endswith(" 0"))
        rows.append(("write_fail", "first boot", ok, "driver %s, env untouched %s, line stderr/syslog %s/%s, rc %s, "
                     "marker %r" % (drv(r1, 0, 40) == FACTORY, r1["envraw_after"] == r1["envraw_before"],
                                   LINE_FAIL in r1["stderr"], LINE_FAIL in r1["syslog"], r1["rc"], r1["marker"]), r1))
        attempts = r2["syslog"].count("U-Boot environment write failed") + r2["syslog"].count("factory alarm thresholds")
        ok = (drv(r2, 0, 40) == FACTORY and r2["envraw_after"] == r2["envraw_before"] and attempts == 0 and
              LINE_AGAIN in r2["stderr"] and LINE_AGAIN in r2["syslog"] and r2["rc"] == 0)
        rows.append(("write_fail", "same boot", ok, "driver %s, env untouched %s, env write attempts %d (want 0), "
                     "line %s, rc %s" % (drv(r2, 0, 40) == FACTORY, r2["envraw_after"] == r2["envraw_before"], attempts,
                                         LINE_AGAIN in r2["stderr"], r2["rc"]), r2))
        a2 = a2_stored(r3)
        ok = drv(r3, 0, 40) == FACTORY and a2 is not None and a2[0:40] == FACTORY and sd.writes(r3) == 1 and \
            LINE_OK in r3["syslog"]
        rows.append(("write_fail", "next boot", ok, "driver %s, stored %s, writes %s, line %s" % (
            drv(r3, 0, 40) == FACTORY, a2 is not None and a2[0:40] == FACTORY, sd.writes(r3), LINE_OK in r3["syslog"]), r3))
        return rows

    if want("write_fail"):
        groups.append((5, g_write_fail))

    import queue
    n = max(1, min(sd.test_slots.width(sd.RSS_MB), len(groups)))
    free = queue.Queue()
    for sb_ in sd.sandboxes(a.work, "tr", a.sandbox, binary, keep, n):
        free.put(sb_)

    def one(k):
        sb = free.get()
        try:
            return groups[k][1](sb)
        finally:
            free.put(sb)

    order = sorted(range(len(groups)), key=lambda k: -groups[k][0])          # the daemon groups first
    got = sd.test_slots.pmap(one, order, jobs=n, rss_mb=sd.RSS_MB, label="thr_restore")
    rows = [None] * len(groups)
    for k, r in zip(order, got):
        rows[k] = r
    for g in rows:
        for scen, part, ok, why, res in g:
            report(scen, part, ok, why, res)

    if verbose:
        print("thr_restore_test: %d scenario groups FAILED %s, %d BROKEN" % (len(failed), sorted(failed), broken))
    return (2 if broken else (1 if failed else 0)), failed, broken


def mutate(a):
    if not (a.make_dir and a.mut_dir):
        sys.exit("--mutate needs --make-dir and --mut-dir")
    mk, md = os.path.realpath(a.make_dir), os.path.realpath(a.mut_dir)
    os.makedirs(md, exist_ok=True)
    src = os.path.join(mk, "src/sfp_i2c/sfp_i2c.c")
    p = subprocess.run(["make", "-s", "-n", "-W", "src/sfp_i2c/sfp_i2c.c", "build/mips/sfp_i2c.sbx"], cwd=mk,
                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT, universal_newlines=True)
    cmd = " ".join(l.rstrip("\\").strip() for l in p.stdout.splitlines() if l.strip())
    m = re.search(r"(\S*gcc .*?-o build/mips/sfp_i2c\.sbx\.full .*?build/mips/libng\.a)", cmd)
    if p.returncode or not m or " src/sfp_i2c/sfp_i2c.c " not in m.group(1):
        print("thr_restore_test: BROKEN — cannot read the sbx compile command:\n" + p.stdout[-1500:])
        return 2
    base = m.group(1)
    text = open(src).read()
    # a mutant 'caught' by a harness that fails anyway measures nothing: the unmutated binary must pass first
    r0, f0, b0 = run_all(a, a.bin, keep=True, verbose=False)
    if r0:
        print("thr_restore_test: BROKEN — the unmutated binary does not pass (failed %s, broken %d)" % (sorted(f0), b0))
        return 2
    print("  %-18s passes (the control)" % "unmutated")
    rc = 0
    for name, old, new, must in MUTANTS + [SURVIVOR + ((),)]:
        if text.count(old) != 1:
            print("  BROKEN mutant %s: its text occurs %d times" % (name, text.count(old)))
            rc = 2
            continue
        msrc, mbin = os.path.join(md, name + "_sfp_i2c.c"), os.path.join(md, name + ".sbx")
        open(msrc, "w").write(text.replace(old, new))
        c = base.replace(" src/sfp_i2c/sfp_i2c.c ", " %s " % msrc).replace("-o build/mips/sfp_i2c.sbx.full",
                                                                          "-o %s" % mbin)
        b = subprocess.run(shlex.split(c), cwd=mk, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        if b.returncode:
            print("  BROKEN mutant %s: does not compile\n%s" % (name, b.stdout.decode()[-800:]))
            rc = 2
            continue
        r, failed, broken = run_all(a, mbin, keep=True, verbose=False)
        if not must:
            print("  %-18s %s (reported only: %s)" % (name, "caught by " + ",".join(sorted(failed)) if failed else
                                                    "survives", "the A2 load precedes the call"))
            continue
        caught = set(must) <= failed and not broken
        print("  %-18s %s — failed %s, required %s" % (name, "CAUGHT" if caught else "SURVIVED", sorted(failed), list(must)))
        if not caught:
            rc = rc or 1
    print("thr_restore_test --mutate: rc %d" % rc)
    return rc


if __name__ == "__main__":
    main()
