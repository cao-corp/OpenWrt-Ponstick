#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""a0v_test.py — IO4 (W680; harvest decision APPLY, port_scoping/omci_utils/IMPL_EEPROM_VENDOR_FIELDS.md): the SFF-8472 A0h
vendor fields an Expert user sets in /etc/config/sfp_eeprom `default` (a0_vendor_name, a0_vendor_oui, a0_vendor_pn,
a0_vendor_rev, a0_vendor_sn, a0_date_code). Runs OUR sfp_i2c.sbx in W472's sandbox through sbx_diff.py's runner (the fake
device, the file-backed redundant env, run_sfp.sh) — stock has no such behaviour, so every scenario states its own property.
The test computes every expectation itself (padding, CC_BASE = sum(A0[0..62]), CC_EXT = sum(A0[64..94]), the env decode);
nothing is taken from the code under test. Synthetic values only (D12): FAKESN0001 & co.

  upgrade        stock2's sfp_eeprom (its dead vendor_name 'Lantiq' & co), a stored HUAWEI A0, `-d yes`   -> 0 env writes, the
                 EEPROM A0 = the stored A0 byte for byte, no record, no line (an upgrade from r610 changes nothing the host sees)
  empty          the six a0_* options present and '' -> the same as upgrade
  set_two        a0_vendor_name + a0_vendor_pn, `-d yes` -> EEPROM: the fields space-padded, CC_BASE / CC_EXT right; the stored
                 sfp_a0_low_128 = the EEPROM's 640 bytes; 1 write; every other env key unchanged; the stored A0 changed only in
                 the two fields and the two checksums; the record = the A0[0..95] before; ONE line on stderr AND syslog naming the
                 options and carrying no value;  then `-d yes` again (S26)  -> 0 writes;  then the next boot -> 0 writes, the
                 EEPROM loads the fields from the stored image (written ONCE)
  all_six        every field incl. the OUI (xx:xx:xx -> 3 bytes) and a date code with a lot -> exact bytes, 1 write
  refused        four invalid values + one valid one -> only the valid one is applied (1 write); each refusal named on stderr
                 and syslog with its reason; no configured value appears in any log
  all_invalid    only invalid values -> 0 writes, EEPROM A0 untouched, no record
  default_a0     no stored A0 (the built-in LANTIQ default is loaded) -> the stored A0 is created = default + the field
  record_kept    a record already there -> never replaced
  write_fail     the env cannot be WRITTEN -> the EEPROM gets the fields for this boot, env untouched, the failure line, rc 0;
                 then the daemon on SIGHUP (env writable again) finds the EEPROM right and the STORED image behind -> saves it
  hup            the daemon running on a loaded EEPROM; the options appear, SIGHUP -> the EEPROM at once, the stored image within
                 the D7 save (1 write); status identity.vendor / vendor_oui = the new values, identity_original = the old ones,
                 the document valid against status_schema_v1.json; the SIGHUP line
  hup_unloaded   the daemon on an UNLOADED EEPROM whose driver says nothing about it (a stats view without the `loaded` line:
                 a module older than the flag — so the monitor sets nothing up, W1298 §8 B2) whose A0h request already reads
                 what the reload decides (0xd0, LISTEN: no census — so the reload loads nothing either, W1244), D8: options +
                 SIGHUP -> nothing written to the EEPROM or the env, the line
  hup_none       SIGHUP without a0_* options -> EEPROM A0 and env untouched
  getsn          the A0 serial is also -g's serial fallback (A2 SN = the default): control (no option, no record) -> -g prints the
                 stored A0 serial (stock); after an a0_vendor_sn change -> it prints the serial the RECORD keeps, never the new
                 one; option set and NO record -> no serial taken from A0 at all. W922 (TASKS #657 D2 step 2): -g PRINTS it
                 ("nSerial=<serial>" on stdout) and writes no env — the env's nSerial is the same after as before
TASKS #623 (SFP-BR-LANE: A0h byte 12 follows the host lane, the EEPROM only; the stored A0 is both units' — byte 12 = 12, CC_BASE
valid; sbx_diff.img_br):
  br_lane_<v>    env sgmii_mode unset / 0..5 / garbage  x  sfp_eeprom.default.a0_br_nominal absent / factory / 12 / 25 / 0 / 300 / junk,
                 `-d yes` -> EEPROM byte 12 = this test's table (unset/0/2/5/garbage 25, 1/3/4 the stored 12; a number = it; factory
                 = 12; invalid = the lane's, refusal named on stderr + syslog), CC_BASE = sum(A0[0..62]), every other A0 byte = the
                 stored image, 0 env writes and the env file byte-identical, the change line iff the byte changed, the run record's
                 `applied`; factory: the EEPROM A0 IS the stored image
  br_saves       a0_vendor_pn at the same boot (stored with byte 12 = 12) · S26's second `-d yes` (0 writes) · `-s 0` of an A0 field
                 (stored: the field, byte 12 = 12, CC_BASE valid over the stored bytes) · the next boot (0 writes, 25 again)
  br_hup_<opt>   the daemon on a derived boot, the option becomes factory / 13 + SIGHUP -> the EEPROM at once (factory: the stored
                 bytes back, CC_BASE included), 0 writes, status br_nominal {value, stored 12, source, lane_mode null}, record
  br_status      the daemon after a derived boot: br_nominal {25, 12, lane, 0}
  br_hostwrite   a host write into A0 on a derived boot: D7 stores A0[20] with byte 12 = 12 and the stored CC_BASE, nothing else
W1238 (SFP-CC: the EEPROM serves correct checksums; DEVIATIONS §G — stock2 loads a stored image as stored). The fixtures carry
right sums (mkimg.py); post= puts a wrong one in on purpose. Every expectation is summed HERE:
  cc_a0_bad      stored A0 with CC_BASE AND CC_EXT wrong, `-d yes` -> EEPROM sums right, every other A0 byte = the stored image,
                 0 env writes and the env file byte-identical, ONE line naming both sums (stored -> served);  the next boot -> the
                 same (the stored copy is untouched);  then `-s` of an A0 field (a legitimate save) -> the stored sums right
  cc_a0_ext      only CC_EXT wrong (a tester's unit: A0[95] 0xe0) -> only it corrected, the line names only it, 0 writes
  cc_a2_bad      stored A2 with CC_DMI wrong -> EEPROM A2[95] right, and right already in the A2 LOAD's own data (stock's boot
                 CC_DMI only rewrites it afterwards), NO line (W1243: A2 is corrected quietly — stock serves the same bytes;
                 a unit whose stored A2 carries a stale CC_DMI must not log it at every boot), 0 writes
  cc_ok          right sums -> the EEPROM = the stored images byte for byte, no line, 0 writes
  cc_default     no stored image -> the built-in defaults with right sums (A0 0x2c / 0xc6, A2 0x2e), no line, 0 writes
  cc_hup_factory a stored A0 (byte 12 = 12) with CC_BASE wrong, a derived boot, then the daemon's SIGHUP to a0_br_nominal
                 `factory` -> byte 12 back AND a right CC_BASE (never the stored wrong one), 0 writes
Exit 0 all hold · 1 a property failed · 2 BROKEN PROBE (a run produced no rc or no env).

  a0v_test.py --bin build/mips/sfp_i2c.sbx --work <.../build/scratch/sfp_i2c_sandbox> --sandbox <sandbox_w472> [--keep] [--only RE]
  a0v_test.py ... --mutate --make-dir <omci-utils-ng> --mut-dir <scratch dir>
      builds each MUTANT (MUTANTS below: of sfp_i2c.c, sfp_daemon.c and sfp_img.c) with the exact compile command `make -n` prints
      for build/mips/sfp_i2c.sbx and runs the scenarios on it, after the UNMUTATED binary passed (else BROKEN, rc 2); rc 0 =
      every mutant is CAUGHT by the scenario(s) it names.
"""
import argparse, base64, json, os, re, signal, subprocess, sys

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sbx_diff as sd                                       # noqa: E402

RECORD = "etc/omci-ng/sfp_a0_original"
STOCK2_CFG = open(sd.STOCK2_SFP_EEPROM).read()
HUAWEI = "raw=20:" + b"HUAWEI".ljust(16).hex()
MA5671A = "raw=40:" + b"MA5671A".ljust(16).hex()
DATE = "raw=84:" + b"171115".ljust(8).hex()
A0M = 'envset sfp_a0_low_128 "$(img a0 vsn=FAKESN0001 %s %s %s raw=37:000000)"' % (HUAWEI, MA5671A, DATE)
A2N = 'envset sfp_a2_info "$(img a2 sn=FAKE00000001 mode=2 pw=pw34567890)"'
A2D = 'envset sfp_a2_info "$(img a2 mode=0)"'                 # A2 SN = the built-in default (ff x 8): -g falls back to A0
FRESH = "rm -rf $R/etc/omci-ng"                              # a scenario's first step: no record left by another one
OVL = "sed -i 's|^/dev/mtd1 0x40000 |/dev/mtd1 0x0 |' $R/etc/fw_env.config"     # read, never written
PRISTINE_ENVCFG = "cp $W/fw_env.config.pristine $R/etc/fw_env.config"
REBOOT = ("cp $R/cfg/w472/seed/inst0.bin $R/cfg/w472/state/inst0.bin; cp $R/cfg/w472/seed/inst1.bin $R/cfg/w472/state/inst1.bin; "
          "rm -f $R/tmp/run/omci-ng/sfp_i2c.*; " + PRISTINE_ENVCFG)
SECRETS = ("ACME", "XG-99", "NEWSN99", "zz:00:11", "171332", "LEADING", "XXXXXXXXXXXXXXXXX", "FAKESN0001")


def cfg_text(**opts):
    """stock2's /etc/config/sfp_eeprom (section `default` last) + the given a0_* options"""
    t = STOCK2_CFG.rstrip("\n") + "\n"
    for k, v in opts.items():
        t += "\toption '%s' '%s'\n" % (k, v)
    return t


def cfg_setup(**opts):
    return "echo %s | base64 -d > $R/etc/config/sfp_eeprom" % base64.b64encode(cfg_text(**opts).encode()).decode()


def pad(s, n):
    return s.encode().ljust(n, b" ")


def a0_drv(res):
    return bytes(res["inst0"][1:1 + 640])


def a0_stored(res):
    return sd.decode_img((res["env_after"][0] or {}).get("sfp_a0_low_128"))


def a0_stored_before(res):
    return sd.decode_img((res["env_before"][0] or {}).get("sfp_a0_low_128"))


def cks_ok(a0):
    return a0[63] == sum(a0[0:63]) & 0xff and a0[95] == sum(a0[64:95]) & 0xff


def others_same(res, key="sfp_a0_low_128"):
    b, a = res["env_before"][0] or {}, res["env_after"][0] or {}
    return sorted(k for k in set(b) | set(a) if k != key and b.get(k) != a.get(k))


def changed_only(before, after, spans):
    """every byte outside spans (list of (off, len)) and the two checksums equal"""
    if before is None or after is None:
        return False
    keep = set(range(len(before)))
    for o, n in spans + [(63, 1), (95, 1)]:
        keep -= set(range(o, o + n))
    return all(before[i] == after[i] for i in keep if i < len(after))


def no_values_logged(res, extra=()):
    text = res["stderr"] + res["syslog"]
    leaked = [s for s in SECRETS + tuple(extra) if s in text]
    return not leaked, leaked


MUTANTS = [
    # (file, name, old, new, the scenarios that must FAIL)
    ("sfp_i2c.c", "no_boot_apply", "\ta0v_boot(addr[0] == SFP_OFF);", "\tif (0) a0v_boot(addr[0] == SFP_OFF);", ("set_two", "all_six", "default_a0")),
    ("sfp_i2c.c", "boot_no_store", "r = sfp_store_image(0, img, \"A0 vendor fields\", &written);", "r = 0; (void)written;",
     ("set_two",)),
    ("sfp_i2c.c", "boot_always_store", "if (!ch) return;                                                    /* the loaded A0",
     "if (!ch && 0) return;                                                    /* the loaded A0", ("set_two",)),
    ("sfp_i2c.c", "record_replaced", "if (stat(SFP_A0V_RECORD, &st) == 0) return;", "(void)st;", ("record_kept",)),
    ("sfp_i2c.c", "no_record", "\tsfp_a0v_record(before);\n\tsfp_a0v_names(names, sizeof names, ch);\n\tint r = dev_set(0, img, 96, 0);",
     "\tsfp_a0v_names(names, sizeof names, ch);\n\tint r = dev_set(0, img, 96, 0);", ("set_two", "getsn")),
    # (W933: re-aimed at W922's -g — the record / guard became `rec` / `set` around sfp_a0_serial; the old texts were gone at
    # 0a01c450, so these two reported BROKEN): the CURRENT A0 serial instead of the recorded original; no guard for a configured
    # a0_vendor_sn without a record
    ("sfp_i2c.c", "getsn_current", "bool rec = sfp_a0v_original(orig);", "bool rec = 0 && sfp_a0v_original(orig);",
     ("getsn",)),
    ("sfp_i2c.c", "getsn_no_guard", "bool set = !rec && (", "bool set = 0 && !rec && (", ("getsn",)),
    ("sfp_i2c.c", "refused_applied", "int r = g == 0 ? sfp_a0v_parse(f, v, want[f])",
     "int r = g == 0 ? (sfp_a0v_parse(f, v, want[f]) < 0 ? SFP_A0V_SET : sfp_a0v_parse(f, v, want[f]))", ("refused", "all_invalid")),
    ("sfp_i2c.c", "value_logged", "\"sfp_eeprom.default.%s not applied: %s\", sfp_a0v_fields[f].opt, sfp_a0v_error(r));\n\t\t\tif",
     "\"sfp_eeprom.default.%s not applied: %s %s\", sfp_a0v_fields[f].opt, sfp_a0v_error(r), v);\n\t\t\tif", ("refused",)),
    ("sfp_daemon.c", "no_hup_apply", "\t\ta0v_live();                                               /* IO4 */",
     "\t\tif (0) a0v_live();",
     ("hup",)),
    ("sfp_daemon.c", "hup_no_save", "\t\t\tsave_mark(0);\n\t\t\tslog(LOG_NOTICE, \"SIGHUP: A0", "\t\t\tslog(LOG_NOTICE, \"SIGHUP: A0",
     ("hup",)),
    # hup_no_identity RETIRED 2026-11-05: equivalent since TASKS #681 (W1055, a5d3fa92) — every publish re-reads the identity
    # (identity_follow), so the SIGHUP's identity_refresh() no longer changes what hup_none observes; the re-read itself is
    # guarded by test-sfp_i2c-authmode-mutate ("a re-read without a rebuild"). The redundant call was removed (TASKS #716).
    ("sfp_daemon.c", "hup_unloaded_writes", "\tif (!sfp_region_loaded(0, img)) {", "\tif (0) {", ("hup_unloaded",)),
    ("sfp_daemon.c", "hup_no_stored_check", "if (got == 1 && sfp_a0v_apply(st, want, set)) {",
     "if ((void)got, 0) {", ("write_fail",)),
    ("sfp_daemon.c", "no_oui_status", "\t\t\toui_put(&sb, D.a0id);                   /* IO4: additive */", "", ("hup",)),
    ("sfp_img.c", "no_checksums", "\tif (changed) sfp_checksums(a0, 0);", "", ("set_two", "all_six")),
    ("sfp_img.c", "nul_padding", "out[i] = i < n ? (u8)text[i] : (u8)' ';", "out[i] = i < n ? (u8)text[i] : (u8)0;",
     ("set_two",)),
    ("sfp_img.c", "no_date_range", "if (mm < 1 || mm > 12 || dd < 1 || dd > 31) return SFP_A0V_E_DATE_RANGE;",
     "if (0 && (mm < 1 || mm > 12 || dd < 1 || dd > 31)) return SFP_A0V_E_DATE_RANGE;",
     ("refused",)),
    # TASKS #623 (SFP-BR-LANE)
    ("sfp_img.c", "br_no_checksum", "\ta0[63] = same63(a0, base) ? base[63] : sum63(a0);\n",
     "\ta0[63] = same63(a0, base) ? base[63] : (u8)(sum63(a0) * 0 + a0[63]);\n", ("br_lane_unset", "br_lane_5")),
    ("sfp_i2c.c", "br_store_live", "\t\tif (sfp_br_unapply(view)) img = view;\n", "\t\t(void)view;\n", ("br_saves",)),
    ("sfp_daemon.c", "br_flush_live", "\t\t\tsfp_br_unapply(img[0]);             /* SFP-BR-LANE (#623): the stored A0 keeps its own byte 12 */\n",
     "", ("br_hostwrite",)),
    ("sfp_daemon.c", "br_no_hup", "\t\tbr_live();                                                /* SFP-BR-LANE (#623) */\n",
     "\t\tif (0) br_live();\n",
     ("br_hup_factory", "br_hup_13")),
    ("sfp_i2c.c", "br_no_boot", "\tbr_boot(addr[0] == SFP_OFF);", "\tif (0) br_boot(addr[0] == SFP_OFF);",
     ("br_lane_unset", "br_saves", "br_status")),
    ("sfp_i2c.c", "br_not_recorded", "\t\tb.applied = r == 0;", "\t\tb.applied = false;", ("br_saves", "br_lane_unset")),
    # (a first version mutated sfp_br_want's FACTORY arm: EQUIVALENT — br_boot / br_live pass lane -1 for `factory`, and
    # sfp_br_lane_value(-1, stored) is the stored byte; so the option's parse is mutated instead)
    ("sfp_img.c", "br_factory_follows_lane", "if (str_is(t, \"factory\")) return SFP_BR_SRC_FACTORY;",
     "if (str_is(t, \"factory\")) return SFP_BR_SRC_LANE;", ("br_lane_unset", "br_lane_5", "br_hup_factory")),
    ("sfp_img.c", "br_1g_lane_25", "(lane_mode == 0 || lane_mode == 2 || lane_mode == 5) ? SFP_BR_25G", "(lane_mode != 9) ? SFP_BR_25G",
     ("br_lane_1", "br_lane_3", "br_lane_4")),
    ("sfp_img.c", "br_view_cc_kept", "(u8)(img[63] + base[SFP_BR_OFF] - live)", "img[63]", ("br_saves", "br_hostwrite")),
    # W1238 (SFP-CC)
    ("sfp_i2c.c", "cc_no_repair", "\t\tif (from_env) cc_repair(m, buf);", "\t\tif (0) cc_repair(m, buf);",
     ("cc_a0_bad", "cc_a0_ext", "cc_a2_bad")),
    ("sfp_i2c.c", "cc_repair_stores", "\t\tif (from_env) cc_repair(m, buf);",
     "\t\tif (from_env) { cc_repair(m, buf); sfp_store_image(m, buf, \"cc\", 0); }", ("cc_a0_bad", "cc_a0_ext", "cc_a2_bad")),
    ("sfp_i2c.c", "cc_silent", "\tif (!bad || minor) return;\n\tchar t[96];", "\tif (1) return;\n\tchar t[96];",
     ("cc_a0_bad", "cc_a0_ext")),
    # W1243: the A2 half says its line again (t initialised: with only CC_DMI wrong no part is written into it)
    ("sfp_i2c.c", "cc_a2_loud", "\tif (!bad || minor) return;\n\tchar t[96];", "\tif (!bad) return;\n\tchar t[96] = \"\";",
     ("cc_a2_bad",)),
    ("sfp_img.c", "cc_ext_unfixed", "\tif (t[95] != b[95]) { b[95] = t[95];", "\tif (0) { b[95] = t[95];",
     ("cc_a0_bad", "cc_a0_ext", "cc_a2_bad")),
    ("sfp_daemon.c", "cc_hup_stored_base", "\tif (got) sfp_cc_fix(st, 0, 0);", "\tif (0) sfp_cc_fix(st, 0, 0);",
     ("cc_hup_factory",)),
]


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
    lk = sd.lock_workdir(a.work, "av")                      # noqa: F841 (held until exit; <work>/av is this tool's)
    if a.mutate:
        sys.exit(mutate(a))
    sys.exit(run_all(a, a.bin, a.keep, a.only, verbose=True)[0])


def run_all(a, binary, keep, only=None, verbose=True):
    failed, broken = set(), 0
    sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "common"))
    import status_check

    def run(sb, name, steps, events=(), timeout=25):
        chained, out = False, []
        for i, (args, setup) in enumerate(steps):
            sb.install("ours")
            ev = [(n, ("tool", [x.replace("%A0%", sb.R + "/cfg/w472/state/inst0.bin").replace(
                "%A2%", sb.R + "/cfg/w472/state/inst1.bin") for x in act[1]]) if act[0] == "tool" else act)
                  for n, act in events] if i == len(steps) - 1 else ()
            r = sb.run("av_%s_%d" % (name, i), args, setup.replace("%R%", sb.R), chained, timeout, ev)
            try:
                r["record"] = open(os.path.join(sb.R, RECORD)).read()
            except OSError:
                r["record"] = None
            out.append(r)
            chained = True
        return out

    def report(scen, part, ok, why, res):
        nonlocal broken
        if res is None or res["rc"] is None or res["env_after"][0] is None:
            broken += 1
            print("  BROKEN %-12s %-16s no rc / no env" % (scen, part))
            return
        if not ok:
            failed.add(scen)
        if verbose or not ok:
            print("  %-4s %-12s %-16s %s" % ("ok" if ok else "FAIL", scen, part, why))
        if not ok and verbose:
            print("    rc=%s stderr=%r\n    syslog=%r" % (res["rc"], res["stderr"][-400:], res["syslog"][-700:]))

    def want(s):
        return only is None or re.search(only, s)

    def untouched_boot(r):
        s = a0_stored(r)
        ok = (sd.writes(r) == 0 and r["envraw_after"] == r["envraw_before"] and s is not None and a0_drv(r)[:256] == s[:256]
              and r["record"] is None and "A0 vendor fields" not in r["stderr"] + r["syslog"] and r["rc"] == 0)
        return ok, "writes %s, env untouched %s, EEPROM A0 = stored %s, record %s, line %s, rc %s" % (
            sd.writes(r), r["envraw_after"] == r["envraw_before"], s is not None and a0_drv(r)[:256] == s[:256],
            r["record"] is not None, "A0 vendor fields" in r["stderr"] + r["syslog"], r["rc"])

    groups = []

    def g_untouched(scen, setup):
        def f(sb):
            r1, r2 = run(sb, scen, [(["-d", "yes"], FRESH + "; " + A2N + "; " + A0M + "; " + setup), (["-d", "yes"], REBOOT)])
            rows = []
            for part, r in (("boot", r1), ("next boot", r2)):
                ok, why = untouched_boot(r)
                if scen == "upgrade":            # stock2's dead defaults never reach the EEPROM
                    lantiq = b"Lantiq" in a0_drv(r) or b"Part Number" in a0_drv(r)
                    ok = ok and not lantiq and a0_drv(r)[20:36] == pad("HUAWEI", 16)
                    why += ", EEPROM vendor HUAWEI %s, a dead default in A0 %s" % (a0_drv(r)[20:36] == pad("HUAWEI", 16), lantiq)
                rows.append((scen, part, ok, why, r))
            return rows
        return f

    if want("upgrade"):
        groups.append((3, g_untouched("upgrade", ":")))
    if want("empty"):
        groups.append((3, g_untouched("empty", cfg_setup(a0_vendor_name="", a0_vendor_oui="", a0_vendor_pn="", a0_vendor_rev="",
                                                         a0_vendor_sn="", a0_date_code=""))))

    def g_set_two(sb):
        rows = []
        r1, r2, r3 = run(sb, "set_two", [(["-d", "yes"], FRESH + "; " + A2N + "; " + A0M + "; " +
                                          cfg_setup(a0_vendor_name="ACME", a0_vendor_pn="XG-99")),
                                         (["-d", "yes"], ""), (["-d", "yes"], REBOOT)])
        d, s, b = a0_drv(r1), a0_stored(r1), a0_stored_before(r1)
        fields = d[20:36] == pad("ACME", 16) and d[40:56] == pad("XG-99", 16)
        line = "A0 vendor fields set from sfp_eeprom: a0_vendor_name, a0_vendor_pn (stored)"
        nv, leaked = no_values_logged(r1)
        rec_ok = r1["record"] is not None and r1["record"] == "sfp_a0_original 1\n" + b[:96].hex() + "\n"
        ok = (fields and cks_ok(d) and s is not None and s == d and sd.writes(r1) == 1 and not others_same(r1) and
              changed_only(b, s, [(20, 16), (40, 16)]) and rec_ok and line in r1["stderr"] and line in r1["syslog"] and nv and
              r1["rc"] == 0)
        rows.append(("set_two", "boot", ok, "fields %s, CC ok %s, stored == EEPROM %s, writes %s, other keys changed %s, only "
                     "the fields changed %s, record = A0 before %s, line stderr/syslog %s/%s, values in logs %s, rc %s" % (
                         fields, cks_ok(d), s == d, sd.writes(r1), others_same(r1), changed_only(b, s, [(20, 16), (40, 16)]),
                         rec_ok, line in r1["stderr"], line in r1["syslog"], leaked, r1["rc"]), r1))
        ok = sd.writes(r2) == 0 and a0_drv(r2) == d and "A0 vendor fields" not in r2["stderr"] + r2["syslog"]
        rows.append(("set_two", "same boot S26", ok, "writes %s, EEPROM unchanged %s, line %s" % (
            sd.writes(r2), a0_drv(r2) == d, "A0 vendor fields" in r2["stderr"] + r2["syslog"]), r2))
        ok = sd.writes(r3) == 0 and a0_drv(r3)[:256] == d[:256] and "A0 vendor fields" not in r3["stderr"] + r3["syslog"]
        rows.append(("set_two", "next boot", ok, "writes %s, the EEPROM loads the fields from the stored image %s, line %s" % (
            sd.writes(r3), a0_drv(r3)[:256] == d[:256], "A0 vendor fields" in r3["stderr"] + r3["syslog"]), r3))
        return rows

    if want("set_two"):
        groups.append((4, g_set_two))

    def g_all_six(sb):
        r = run(sb, "all_six", [(["-d", "yes"], FRESH + "; " + A2N + "; " + A0M + "; " + cfg_setup(
            a0_vendor_name="ACME Optics", a0_vendor_oui="00:1a:2B", a0_vendor_pn="XG-99", a0_vendor_rev="B2",
            a0_vendor_sn="NEWSN99", a0_date_code="2403157X"))])[0]
        d, s, b = a0_drv(r), a0_stored(r), a0_stored_before(r)
        exp = {(20, 16): pad("ACME Optics", 16), (37, 3): bytes([0x00, 0x1a, 0x2b]), (40, 16): pad("XG-99", 16),
               (56, 4): pad("B2", 4), (68, 16): pad("NEWSN99", 16), (84, 8): b"2403157X"}
        bad = ["%d+%d" % k for k, v in exp.items() if d[k[0]:k[0] + k[1]] != v]
        nv, leaked = no_values_logged(r, ("ACME Optics", "2403157X"))
        ok = (not bad and cks_ok(d) and s == d and sd.writes(r) == 1 and changed_only(b, s, list(exp)) and nv and r["rc"] == 0)
        return [("all_six", "boot", ok, "fields wrong %s, CC ok %s, stored == EEPROM %s, writes %s, only the fields %s, values "
                 "in logs %s" % (bad, cks_ok(d), s == d, sd.writes(r), changed_only(b, s, list(exp)), leaked), r)]

    if want("all_six"):
        groups.append((2, g_all_six))

    def g_refused(scen, opts, applied):
        def f(sb):
            r = run(sb, scen, [(["-d", "yes"], FRESH + "; " + A2N + "; " + A0M + "; " + cfg_setup(**opts))])[0]
            d, s, b = a0_drv(r), a0_stored(r), a0_stored_before(r)
            bad_opts = [k for k in opts if k not in applied]
            named = [k for k in bad_opts if ("sfp_eeprom.default.%s not applied:" % k) in r["stderr"] and
                     ("sfp_eeprom.default.%s not applied:" % k) in r["syslog"]]
            nv, leaked = no_values_logged(r, tuple(v.strip() for v in opts.values() if len(v.strip()) >= 3))
            if applied:
                ok = (d[56:60] == pad("B2", 4) and cks_ok(d) and s == d and sd.writes(r) == 1 and
                      changed_only(b, s, [(56, 4)]) and r["record"] is not None)
                why = "rev applied %s, only it %s, writes %s" % (d[56:60] == pad("B2", 4), changed_only(b, s, [(56, 4)]),
                                                                 sd.writes(r))
            else:
                ok = sd.writes(r) == 0 and r["envraw_after"] == r["envraw_before"] and s is not None and d[:256] == s[:256] \
                    and r["record"] is None
                why = "writes %s, EEPROM A0 = stored %s, record %s" % (sd.writes(r), s is not None and d[:256] == s[:256],
                                                                       r["record"] is not None)
            ok = ok and sorted(named) == sorted(bad_opts) and nv and r["rc"] == 0
            return [(scen, "boot", ok, why + ", refusals named %s of %s, values in logs %s, rc %s" % (
                sorted(named), sorted(bad_opts), leaked, r["rc"]), r)]
        return f

    BAD = dict(a0_vendor_oui="zz:00:11", a0_date_code="171332", a0_vendor_name=" LEADING", a0_vendor_sn="X" * 17)
    if want("refused"):
        groups.append((2, g_refused("refused", dict(BAD, a0_vendor_rev="B2"), ("a0_vendor_rev",))))
    if want("all_invalid"):
        groups.append((2, g_refused("all_invalid", dict(BAD, a0_vendor_pn="P\u00e9"), ())))

    def g_default_a0(sb):
        r = run(sb, "default_a0", [(["-d", "yes"], FRESH + "; " + A2N + "; envset sfp_a0_low_128 ''; " +
                                    cfg_setup(a0_vendor_name="ACME"))])[0]
        d, s = a0_drv(r), a0_stored(r)
        dflt = bytearray(open(sd.STOCK, "rb").read()[0x6bbc:0x6bbc + 256]) + bytearray(384)   # stock's built-in A0
        ok = (s is not None and s == d and d[20:36] == pad("ACME", 16) and changed_only(bytes(dflt), s, [(20, 16)]) and
              cks_ok(d) and sd.writes(r) == 1 and "sfp_a0_low_128" not in (r["env_before"][0] or {}))
        return [("default_a0", "boot", ok, "stored A0 created %s = default + the field %s, CC ok %s, writes %s" % (
            s is not None, s is not None and changed_only(bytes(dflt), s, [(20, 16)]), cks_ok(d), sd.writes(r)), r)]

    if want("default_a0"):
        groups.append((2, g_default_a0))

    def g_record_kept(sb):
        old = "sfp_a0_original 1\n" + "ab" * 96 + "\n"
        setup = (FRESH + "; mkdir -p $R/etc/omci-ng; printf '" + old.replace("\n", "\\n") + "' > $R/" + RECORD + "; " + A2N +
                 "; " + A0M + "; " + cfg_setup(a0_vendor_name="ACME"))
        r = run(sb, "record_kept", [(["-d", "yes"], setup)])[0]
        ok = r["record"] == old and a0_drv(r)[20:36] == pad("ACME", 16) and sd.writes(r) == 1
        return [("record_kept", "boot", ok, "record unchanged %s, field applied %s, writes %s" % (
            r["record"] == old, a0_drv(r)[20:36] == pad("ACME", 16), sd.writes(r)), r)]

    if want("record_kept"):
        groups.append((2, g_record_kept))

    TERM = (12, ("sig", signal.SIGTERM))

    def daemon(sb, name, prep_setup, cfg_bytes, extra_events=(), extra_setup=""):
        ev = list(extra_events) + [(3, ("file", "etc/config/sfp_eeprom", cfg_bytes)), (4, ("sig", signal.SIGHUP)), TERM]
        steps = ([(["-d", "yes"], prep_setup)] if prep_setup is not None else []) + \
            [(["-a"], (sd.CANNED + ("; " + PRISTINE_ENVCFG if prep_setup is not None else "; " + FRESH + "; " + A2N + "; " + A0M)
                       + extra_setup))]
        return run(sb, name, steps, events=ev, timeout=30)

    def g_hup(sb):
        rs = daemon(sb, "hup", FRESH + "; " + A2N + "; " + A0M,
                    cfg_text(a0_vendor_name="ACME", a0_vendor_oui="00:1a:2b").encode())
        r = rs[-1]
        d, s = a0_drv(r), a0_stored(r)
        errs = status_check.validate_text(r["status"], "sfp_i2c", ()) if r["status"] else ["no status file"]
        st = sd.status_of(r) or {}
        idn, org = st.get("identity") or {}, st.get("identity_original") or {}
        line = "SIGHUP: A0 vendor fields set from sfp_eeprom: a0_vendor_name, a0_vendor_oui"
        ok = (d[20:36] == pad("ACME", 16) and d[37:40] == bytes([0, 0x1a, 0x2b]) and cks_ok(d) and s is not None and
              s[:256] == d[:256] and sd.writes(r) == 1 and not errs and idn.get("vendor") == "ACME" and
              idn.get("vendor_oui") == "00:1A:2B" and org.get("vendor") == "HUAWEI" and org.get("vendor_oui") == "00:00:00" and
              org.get("vendor_sn") == "FAKESN0001" and org.get("date_code") == "171115" and line in r["syslog"] and
              r["record"] is not None)
        return [("hup", "daemon", ok, "EEPROM fields %s, CC ok %s, stored %s, writes %s, schema errors %s, identity %s/%s, "
                 "original %s/%s/%s, line %s" % (
                     d[20:36] == pad("ACME", 16) and d[37:40] == bytes([0, 0x1a, 0x2b]), cks_ok(d),
                     s is not None and s[:256] == d[:256], sd.writes(r), errs[:3], idn.get("vendor"), idn.get("vendor_oui"),
                     org.get("vendor"), org.get("vendor_oui"), org.get("date_code"), line in r["syslog"]), r)]

    if want("hup"):
        groups.append((14, g_hup))

    def g_hup_unloaded(sb):
        rs = daemon(sb, "hup_unloaded", None, cfg_text(a0_vendor_name="ACME").encode(),
                    extra_setup="; mkdir -p $R/cfg/w472/state; printf 'engine: tc\\nstate: present\\nloaded: 0 1\\n' > $R/cfg/w472/state/vpe1_stats"
                                "; python3 $W/eeprom_tool.py poke $R/cfg/w472/state/inst0.bin 961 d0")
        r = rs[-1]
        d = a0_drv(r)
        st = sd.status_of(r) or {}
        ok = (d[:96] == b"\0" * 96 and sd.writes(r) == 0 and r["envraw_after"] == r["envraw_before"] and
              "A0 vendor fields not applied: EEPROM 0 was never loaded" in r["syslog"] and r["record"] is None and
              st.get("identity_original", "ABSENT") is None)
        return [("hup_unloaded", "daemon", ok, "EEPROM A0 still zero %s, writes %s, env untouched %s, line %s, record %s" % (
            d[:96] == b"\0" * 96, sd.writes(r), r["envraw_after"] == r["envraw_before"],
            "EEPROM 0 was never loaded" in r["syslog"], r["record"] is not None), r)]

    if want("hup_unloaded"):
        groups.append((14, g_hup_unloaded))

    def g_hup_none(sb):
        # a LOCAL driver-side write (no host flags: what a CLI `sfp_i2c -s` does) before the SIGHUP: the status identity follows
        # the EEPROM after the SIGHUP even when no a0_* option is set (and nothing is stored: not a host write, no option)
        rs = daemon(sb, "hup_none", FRESH + "; " + A2N + "; " + A0M, STOCK2_CFG.encode(),
                    extra_events=[(2, ("tool", ["poke", "%A0%", "20", "504f4b45"]))])
        r, p = rs[-1], rs[0]
        want = bytearray(a0_drv(p)[:256])
        want[20:24] = b"POKE"
        idn = (sd.status_of(r) or {}).get("identity") or {}
        ok = a0_drv(r)[:256] == bytes(want) and sd.writes(r) == 0 and "A0 vendor fields" not in r["syslog"] and \
            idn.get("vendor") == "POKEEI"
        return [("hup_none", "daemon", ok, "EEPROM A0 = the loaded one + the local poke %s, writes %s, line %s, status vendor %r "
                 "(want 'POKEEI')" % (a0_drv(r)[:256] == bytes(want), sd.writes(r), "A0 vendor fields" in r["syslog"],
                                      idn.get("vendor")), r)]

    if want("hup_none"):
        groups.append((14, g_hup_none))

    def g_write_fail(sb):
        rows = []
        cfg = cfg_setup(a0_vendor_pn="XG-99")
        rs = daemon(sb, "write_fail", FRESH + "; " + A2N + "; " + A0M + "; " + cfg + "; " + OVL,
                    cfg_text(a0_vendor_pn="XG-99").encode())
        r1, r2 = rs
        fail_line = "storing them in the U-Boot environment FAILED"
        ok = (a0_drv(r1)[40:56] == pad("XG-99", 16) and r1["envraw_after"] == r1["envraw_before"] and
              fail_line in r1["stderr"] and fail_line in r1["syslog"] and r1["rc"] == 0)
        rows.append(("write_fail", "boot", ok, "EEPROM field %s, env untouched %s, line %s, rc %s" % (
            a0_drv(r1)[40:56] == pad("XG-99", 16), r1["envraw_after"] == r1["envraw_before"], fail_line in r1["stderr"],
            r1["rc"]), r1))
        s = a0_stored(r2)
        line = "the stored image does not: saving it"
        ok = s is not None and s[40:56] == pad("XG-99", 16) and sd.writes(r2) == 1 and line in r2["syslog"] and cks_ok(s)
        rows.append(("write_fail", "daemon SIGHUP", ok, "stored now %s, writes %s, line %s" % (
            s is not None and s[40:56] == pad("XG-99", 16), sd.writes(r2), line in r2["syslog"]), r2))
        return rows

    if want("write_fail"):
        groups.append((14, g_write_fail))

    def g_getsn(part):
        def f(sb):
            base = FRESH + "; " + A2D + "; " + A0M
            if part == "control":
                rs = run(sb, "getsn_" + part, [(["-d", "yes"], base), (["-g"], "")])
                wantsn = "FAKESN0001"
            elif part == "after change":
                rs = run(sb, "getsn_after", [(["-d", "yes"], base + "; " + cfg_setup(a0_vendor_sn="NEWSN99")), (["-g"], "")])
                wantsn = "FAKESN0001"
            else:                                    # option set, record gone
                rs = run(sb, "getsn_norec", [(["-d", "yes"], base + "; " + cfg_setup(a0_vendor_sn="NEWSN99")),
                                             (["-g"], "rm -f $R/" + RECORD)])
                wantsn = None
            r = rs[-1]
            env = r["env_after"][0] or {}
            stored = a0_stored(r)
            sn_stored = stored[68:84] if stored else None
            same = (r["env_before"][0] or {}).get("nSerial") == env.get("nSerial")      # W922: -g writes no env
            if part == "control":
                ok = same and ("nSerial=%s\n" % wantsn) in r["stdout"] and sn_stored == pad("FAKESN0001", 16)
            elif part == "after change":
                ok = same and sn_stored == pad("NEWSN99", 16) and ("nSerial=%s\n" % wantsn) in r["stdout"]
            else:
                ok = same and "is not taken from it" in r["syslog"] and "NEWSN99" not in r["stdout"] and \
                    "nSerial=\n" in r["stdout"]
            return [("getsn", part, ok, "-g printed %r (want %r), env nSerial unchanged %s, stored A0 SN %r" % (
                r["stdout"][-40:], wantsn, same, sn_stored), r)]
        return f

    if want("getsn"):
        for part in ("control", "after change", "no record"):
            groups.append((3, g_getsn(part)))

    # ---- TASKS #623 (SFP-BR-LANE): A0h byte 12 follows the host lane, in the EEPROM only. The expectations are this test's own
    # table (lib/falcon.sh falcon_sgmii_mode + lan.sh's SFP arm + the vendor's bitrate_config, corrected): never the code's.
    BR_LANE = {None: 25, "0": 25, "1": 12, "2": 25, "3": 12, "4": 12, "5": 25, "garbage": 25}
    BR_OPT = {None: None, "factory": 12, "12": 12, "25": 25, "0": "bad", "300": "bad", "junk": "bad"}
    # the one syslog line of a change (W814: plain words — the rate in MBd and why; the stored byte is 12 = 1200 MBd)
    BR_ANY = re.compile(r"EEPROM bit rate \d+ -> \d+ MBd ")
    BR_LANE25 = "EEPROM bit rate 1200 -> 2500 MBd for the 2.5G host lane (the router reads it at its next EEPROM read)"
    BR_BAD = "sfp_eeprom.default.a0_br_nominal not applied"
    BR_REC = "tmp/run/omci-ng/sfp_i2c.br"

    def br_record(sb):
        try:
            return open(os.path.join(sb.R, BR_REC)).read()
        except OSError:
            return None

    def br_cc(a0):
        return a0[63] == sum(a0[0:63]) & 0xff

    def g_br_lane(lane):
        """every override on one lane value: byte 12, CC_BASE (summed here), the rest of A0 = the stored image, the env
        untouched (0 writes, raw bytes equal), the change line iff the byte changed, the refusal named iff invalid, and
        `factory`: the EEPROM A0 IS the stored image"""
        def f(sb):
            rows = []
            for opt, ov in BR_OPT.items():
                r = run(sb, "br_%s_%s" % (lane or "unset", opt or "absent"), [(["-d", "yes"], FRESH + "; " + sd.img_br(lane, opt))])[0]
                rec = br_record(sb)
                want_b = BR_LANE[lane] if ov in (None, "bad") else ov
                d, s = a0_drv(r), a0_stored(r)
                rest = s is not None and all(d[i] == s[i] for i in range(256) if i not in (12, 63))
                said = ("EEPROM bit rate 1200 -> %d MBd %s (the router reads it at its next EEPROM read)" % (
                    want_b * 100, "as set in sfp_eeprom a0_br_nominal" if opt == "25" else "for the 2.5G host lane"))
                line = said in r["syslog"] if want_b != 12 else BR_ANY.search(r["syslog"]) is not None
                bad = BR_BAD in r["syslog"] and BR_BAD in r["stderr"]
                ok = (d[12] == want_b and br_cc(d) and rest and sd.writes(r) == 0 and r["envraw_after"] == r["envraw_before"] and
                      s[12] == 12 and line == (want_b != 12) and bad == (ov == "bad") and r["rc"] == 0 and rec is not None and
                      rec.split(" ")[3] == ("1" if want_b != 12 else "0"))
                if opt == "factory":
                    ok = ok and d[:256] == s[:256]
                rows.append(("br_lane_%s" % (lane or "unset"), "opt %s" % (opt or "absent"), ok,
                             "byte 12 %d (want %d), CC ok %s, rest = stored %s, writes %s, env bytes same %s, line %s, refusal %s, "
                             "record applied %s" % (d[12], want_b, br_cc(d), rest, sd.writes(r), r["envraw_after"] == r["envraw_before"],
                                                    line, bad, rec.split(" ")[3] if rec else None), r))
            return rows
        return f

    for lane in BR_LANE:
        if want("br_lane_%s" % (lane or "unset")):
            groups.append((9, g_br_lane(lane)))

    def g_br_saves(sb):
        """the derived byte never reaches the stored image: S26's second `-d yes` (0 writes), a CLI `-s` of an A0 field (the
        field stored, byte 12 = 12, CC_BASE valid over the STORED bytes), a configured a0_* field at the same boot (a0v_boot
        stores before the derivation), the next boot (loads 12, derives 25 again, 0 writes)"""
        rows = []
        r1, r2, r3, r4 = run(sb, "br_saves", [(["-d", "yes"], FRESH + "; " + sd.img_br() + "; " + cfg_setup(a0_vendor_pn="XG-99")),
                                              (["-d", "yes"], ""), (["-i0", "-s", "Vendor"], ""), (["-d", "yes"], REBOOT)])
        s1, d1 = a0_stored(r1), a0_drv(r1)
        ok = (s1 is not None and s1[12] == 12 and br_cc(s1) and s1[40:56] == pad("XG-99", 16) and d1[12] == 25 and br_cc(d1) and
              d1[40:56] == pad("XG-99", 16) and sd.writes(r1) == 1)
        rows.append(("br_saves", "boot + a0_vendor_pn", ok, "stored byte 12 %s CC ok %s field %s; EEPROM byte 12 %d CC ok %s; "
                     "writes %s" % (s1[12] if s1 else None, s1 is not None and br_cc(s1), s1 is not None and s1[40:56] == pad("XG-99", 16),
                                    d1[12], br_cc(d1), sd.writes(r1)), r1))
        ok = sd.writes(r2) == 0 and a0_drv(r2)[:96] == d1[:96]
        rows.append(("br_saves", "same boot S26", ok, "writes %s, EEPROM unchanged %s" % (sd.writes(r2), a0_drv(r2)[:96] == d1[:96]), r2))
        s3, d3 = a0_stored(r3), a0_drv(r3)
        ok = (s3 is not None and s3[20:26] == b"Vendor" and s3[12] == 12 and br_cc(s3) and d3[12] == 25 and br_cc(d3) and
              sd.writes(r3) == 1 and all(s3[i] == d3[i] for i in range(256) if i not in (12, 63)))
        rows.append(("br_saves", "-s A0 field", ok, "stored field %s byte 12 %s CC ok %s; EEPROM byte 12 %d CC ok %s; writes %s" % (
            s3 is not None and s3[20:26] == b"Vendor", s3[12] if s3 else None, s3 is not None and br_cc(s3), d3[12], br_cc(d3),
            sd.writes(r3)), r3))
        d4 = a0_drv(r4)
        ok = sd.writes(r4) == 0 and d4[12] == 25 and br_cc(d4) and d4[20:26] == b"Vendor" and BR_LANE25 in r4["syslog"]
        rows.append(("br_saves", "next boot", ok, "writes %s, EEPROM byte 12 %d CC ok %s, line %s" % (
            sd.writes(r4), d4[12], br_cc(d4), BR_LANE25 in r4["syslog"]), r4))
        return rows

    if want("br_saves"):
        groups.append((5, g_br_saves))

    def g_br_hup(opt, want_b, src):
        """the daemon on a derived boot: the option changes, SIGHUP -> the EEPROM byte 12 (+ CC_BASE) at once, 0 env writes, the
        record and the status `br_nominal` follow; `factory` puts the stored byte AND the stored CC_BASE back"""
        def f(sb):
            prep = FRESH + "; " + sd.img_br()
            rs = daemon(sb, "br_hup_%s" % opt, prep, cfg_text(a0_br_nominal=opt).encode())
            r = rs[-1]
            d, s = a0_drv(r), a0_stored(r)
            st = (sd.status_of(r) or {}).get("br_nominal") or {}
            errs = status_check.validate_text(r["status"], "sfp_i2c", ()) if r["status"] else ["no status file"]
            rec = br_record(sb)
            line = ("SIGHUP: EEPROM bit rate 2500 -> %d MBd %s (the router reads it at its next EEPROM read)" % (
                want_b * 100, "back to the factory value" if opt == "factory" else "as set in sfp_eeprom a0_br_nominal")) in r["syslog"]
            ok = (d[12] == want_b and br_cc(d) and sd.writes(r) == 0 and s is not None and s[12] == 12 and
                  st == {"value": want_b, "stored": 12, "source": src, "lane_mode": None} and not errs and line and
                  rec is not None and rec.split(" ")[3] == ("1" if want_b != 12 else "0"))
            if opt == "factory":
                ok = ok and d[:256] == s[:256]
            return [("br_hup_%s" % opt, "daemon", ok, "EEPROM byte 12 %d (want %d) CC ok %s, writes %s, status %r, schema errors %s, "
                     "line %s, record %r" % (d[12], want_b, br_cc(d), sd.writes(r), st, errs[:2], line, rec and rec[:40]), r)]
        return f

    for opt, want_b, src in (("factory", 12, "factory"), ("13", 13, "override")):
        if want("br_hup_%s" % opt):
            groups.append((14, g_br_hup(opt, want_b, src)))

    def g_br_status(sb):
        """the daemon after a derived boot, NO SIGHUP (daemon() always sends one, and br_live would write its own record):
        status br_nominal = {25, 12, lane, 0} from `-d yes`'s record"""
        rs = run(sb, "br_status", [(["-d", "yes"], FRESH + "; " + sd.img_br()), (["-a"], sd.CANNED + "; " + PRISTINE_ENVCFG)],
                 events=[TERM], timeout=30)
        r = rs[-1]
        st = (sd.status_of(r) or {}).get("br_nominal")
        ok = st == {"value": 25, "stored": 12, "source": "lane", "lane_mode": 0} and a0_drv(r)[12] == 25
        return [("br_status", "daemon", ok, "status br_nominal %r" % (st,), r)]

    if want("br_status"):
        groups.append((14, g_br_status))

    def g_br_hostwrite(sb):
        """a host write into A0 on a derived boot: D7 stores the host's byte with the STORED byte 12 and the CC_BASE the host
        left, shifted back by the byte-12 difference (here: the stored CC_BASE, the host did not fix it)"""
        rs = daemon(sb, "br_hostwrite", FRESH + "; " + sd.img_br(), STOCK2_CFG.encode(),
                    extra_events=[(2, ("tool", ["hostwrite", "%A0%", "20", "58"]))])
        r, p = rs[-1], rs[0]
        s, s0 = a0_stored(r), a0_stored(p)
        ok = (s is not None and s0 is not None and s[20] == 0x58 and s[12] == 12 and s[63] == s0[63] and sd.writes(r) == 1 and
              all(s[i] == s0[i] for i in range(640) if i != 20))
        return [("br_hostwrite", "daemon", ok, "stored A0[20] 0x%02x, byte 12 %s, CC_BASE kept %s, only A0[20] changed %s, writes %s" % (
            s[20] if s else 0, s[12] if s else None, s is not None and s0 is not None and s[63] == s0[63],
            s is not None and s0 is not None and all(s[i] == s0[i] for i in range(640) if i != 20), sd.writes(r)), r)]

    if want("br_hostwrite"):
        groups.append((14, g_br_hostwrite))

    # ------------------------------------------------------------------ W1238 (SFP-CC): the served copy's checksums
    CC_TAIL = "the router reads the corrected value; the stored copy is corrected at its next save"
    CC_ANY = "has a wrong checksum ("

    def a2_drv(res):
        return bytes(res["inst1"][1:1 + 640])

    def a2_stored(res, when="env_after"):
        return sd.decode_img((res[when][0] or {}).get("sfp_a2_info"))

    def cc_sums(img, minor):
        return (sum(img[0:63]) & 0xff, sum(img[64:95]) & 0xff) if minor == 0 else (None, sum(img[0:95]) & 0xff)

    def cc_line(minor, parts):
        return "EEPROM %s: the stored %s has a wrong checksum (%s): %s" % (
            "A2h" if minor else "A0h", "sfp_a2_info" if minor else "sfp_a0_low_128",
            ", ".join("%s 0x%02x -> 0x%02x" % p for p in parts), CC_TAIL)

    def cc_served(r, minor, b):
        """(ok, why): the EEPROM instance = the stored image b with its sums made right (summed here), nothing else moved"""
        d = a0_drv(r) if minor == 0 else a2_drv(r)
        pos = (63, 95) if minor == 0 else (95,)
        s0, s1 = cc_sums(d, minor)
        right = d[95] == s1 and (minor == 1 or d[63] == s0)
        rest = b is not None and all(d[i] == b[i] for i in range(640) if i not in pos)
        return right and rest, "EEPROM sums right %s, rest = stored %s" % (right, rest)

    def env_quiet(r):
        return sd.writes(r) == 0 and r["envraw_after"] == r["envraw_before"]

    def g_cc_a0(scen, post):
        def f(sb):
            setup = FRESH + "; " + A2N + "; " + A0M.replace(" raw=37:000000)", " raw=37:000000 %s)" % post)
            r1, r2, r3 = run(sb, scen, [(["-d", "yes"], setup), (["-d", "yes"], REBOOT), (["-i0", "-s", "Vendor"], "")])
            b = a0_stored_before(r1)
            want0, want1 = cc_sums(b, 0) if b else (None, None)
            parts = ([("base", b[63], want0)] if b and b[63] != want0 else []) + \
                    ([("extended", b[95], want1)] if b and b[95] != want1 else [])
            line = cc_line(0, parts)
            fixture = bool(parts) and len(parts) == (1 if scen == "cc_a0_ext" else 2)
            rows = []
            for part, r in (("boot", r1), ("next boot", r2)):
                ok_s, why = cc_served(r, 0, b)
                n = r["syslog"].count(line)
                ok = fixture and ok_s and env_quiet(r) and n == 1 and r["syslog"].count(CC_ANY) == 1 and r["rc"] == 0
                rows.append((scen, part, ok, "fixture sums wrong %s (%s), %s, writes %s, env bytes same %s, the line x%d" % (
                    fixture, parts, why, sd.writes(r), r["envraw_after"] == r["envraw_before"], n), r))
            s3 = a0_stored(r3)
            ok = s3 is not None and s3[20:26] == b"Vendor" and cks_ok(s3) and sd.writes(r3) == 1 and cks_ok(a0_drv(r3))
            rows.append((scen, "-s A0 field", ok, "the save stores right sums %s (field %s), writes %s" % (
                s3 is not None and cks_ok(s3), s3 is not None and s3[20:26] == b"Vendor", sd.writes(r3)), r3))
            return rows
        return f

    if want("cc_a0_bad"):
        groups.append((4, g_cc_a0("cc_a0_bad", "post=63:00 post=95:e0")))
    if want("cc_a0_ext"):
        groups.append((4, g_cc_a0("cc_a0_ext", "post=95:e0")))

    def g_cc_a2(sb):
        a2 = A2N.replace("pw34567890)", "pw34567890 post=95:00)")
        r = run(sb, "cc_a2_bad", [(["-d", "yes"], FRESH + "; " + a2 + "; " + A0M)])[0]
        b = a2_stored(r, "env_before")
        want = cc_sums(b, 1)[1] if b else None
        line = cc_line(1, [("diagnostics", b[95], want)]) if b else "-"
        ok_s, why = cc_served(r, 1, b)
        fixture = b is not None and b[95] != want
        n = r["syslog"].count(line)
        # the A2 load itself (the first whole-image set of SFP1) already carries the right sum: the repair, not stock's later
        # CC_DMI pass, is what the EEPROM holds from the first byte
        rx = re.compile(r"^SFP1 cmd=82845300 nr=0\(set\) ctrl\.len=\d+ count=(\d+) start=0 data=\[([0-9a-f ]*)\]")
        loads = [m for m in (rx.match(l) for l in sd.norm_ioctl(r["ioctl"], False)) if m and int(m.group(1)) >= 96]
        ld = bytes.fromhex(loads[0].group(2)) if loads else b""
        load_ok = len(ld) >= 96 and ld[95] == sum(ld[0:95]) & 0xff
        quiet = CC_ANY not in r["syslog"]
        ok = fixture and ok_s and load_ok and env_quiet(r) and quiet and r["rc"] == 0
        return [("cc_a2_bad", "boot", ok, "fixture CC_DMI wrong %s, %s, the load's CC_DMI right %s (%d load(s)), writes %s, "
                 "no checksum line %s (the old line x%d)" % (fixture, why, load_ok, len(loads), sd.writes(r), quiet, n), r)]

    if want("cc_a2_bad"):
        groups.append((2, g_cc_a2))

    def g_cc_ok(sb):
        r = run(sb, "cc_ok", [(["-d", "yes"], FRESH + "; " + A2N + "; " + A0M)])[0]
        b0, b2 = a0_stored_before(r), a2_stored(r, "env_before")
        same0 = b0 is not None and a0_drv(r) == bytes(b0[:640])
        same2 = b2 is not None and a2_drv(r) == bytes(b2[:640])
        fixture = b0 is not None and b2 is not None and cks_ok(b0) and b2[95] == cc_sums(b2, 1)[1]
        ok = fixture and same0 and same2 and env_quiet(r) and CC_ANY not in r["syslog"] and r["rc"] == 0
        return [("cc_ok", "boot", ok, "fixture sums right %s, EEPROM A0 / A2 = stored byte for byte %s / %s, writes %s, "
                 "a line %s" % (fixture, same0, same2, sd.writes(r), CC_ANY in r["syslog"]), r)]

    if want("cc_ok"):
        groups.append((2, g_cc_ok))

    def g_cc_default(sb):
        r = run(sb, "cc_default", [(["-d", "yes"], FRESH + "; envset sfp_a2_info ''; envset sfp_a0_low_128 ''")])[0]
        d0, d2 = a0_drv(r), a2_drv(r)
        k = r["env_before"][0] or {}
        fixture = "sfp_a0_low_128" not in k and "sfp_a2_info" not in k
        dflt = open(sd.STOCK, "rb").read()
        st0, st2 = dflt[0x6bbc:0x6bbc + 256], dflt[0x6a3c:0x6a3c + 384]           # stock's built-in images (wrong sums)
        rest = all(d0[i] == st0[i] for i in range(256) if i not in (63, 95)) and \
            all(d2[i] == st2[i] for i in range(384) if i != 95)
        sums = (d0[63], d0[95], d2[95]) == (0x2c, 0xc6, 0x2e) and cks_ok(d0) and d2[95] == cc_sums(d2, 1)[1]
        ok = fixture and rest and sums and env_quiet(r) and CC_ANY not in r["syslog"] and r["rc"] == 0
        return [("cc_default", "boot", ok, "no stored image %s, EEPROM = stock's defaults but the sums %s, sums "
                 "%02x/%02x/%02x right %s, writes %s, a line %s" % (fixture, rest, d0[63], d0[95], d2[95], sums, sd.writes(r),
                                                                   CC_ANY in r["syslog"]), r)]

    if want("cc_default"):
        groups.append((2, g_cc_default))

    def g_cc_hup_factory(sb):
        prep = FRESH + "; " + sd.img_br().replace("raw=12:0c)", "raw=12:0c post=63:00)")
        rs = daemon(sb, "cc_hup_factory", prep, cfg_text(a0_br_nominal="factory").encode())
        p, r = rs[0], rs[-1]
        b = a0_stored_before(p)
        d, dp = a0_drv(r), a0_drv(p)
        fixture = b is not None and b[12] == 12 and b[63] != cc_sums(b, 0)[0]
        ok = (fixture and d[12] == 12 and br_cc(d) and b is not None and all(d[i] == b[i] for i in range(640) if i != 63) and
              sd.writes(p) == 0 and sd.writes(r) == 0 and dp[12] == 25 and br_cc(dp))
        return [("cc_hup_factory", "daemon", ok, "fixture CC_BASE wrong %s, boot byte 12 %d CC ok %s, after SIGHUP byte 12 %d "
                 "CC_BASE 0x%02x right %s, writes %s/%s" % (fixture, dp[12], br_cc(dp), d[12], d[63], br_cc(d),
                                                          sd.writes(p), sd.writes(r)), r)]

    if want("cc_hup_factory"):
        groups.append((14, g_cc_hup_factory))

    import queue
    n = max(1, min(sd.test_slots.width(sd.RSS_MB), len(groups)))
    free = queue.Queue()
    for sb_ in sd.sandboxes(a.work, "av", a.sandbox, binary, keep, n):
        free.put(sb_)

    def one(k):
        sb = free.get()
        try:
            return groups[k][1](sb)
        finally:
            free.put(sb)

    order = sorted(range(len(groups)), key=lambda k: -groups[k][0])
    got = sd.test_slots.pmap(one, order, jobs=n, rss_mb=sd.RSS_MB, label="a0v")
    rows = [None] * len(groups)
    for k, r in zip(order, got):
        rows[k] = r
    for g in rows:
        for scen, part, ok, why, res in g:
            report(scen, part, ok, why, res)
    if not groups:
        broken += 1
        print("  BROKEN: --only %r selects no scenario" % only)
    if verbose:
        print("a0v_test: %d scenario groups, FAILED %s, %d BROKEN" % (len(groups), sorted(failed), broken))
    return (2 if broken else (1 if failed else 0)), failed, broken


def mutate(a):
    if not (a.make_dir and a.mut_dir):
        sys.exit("--mutate needs --make-dir and --mut-dir")
    mk, md = os.path.realpath(a.make_dir), os.path.realpath(a.mut_dir)
    os.makedirs(md, exist_ok=True)
    p = subprocess.run(["make", "-s", "-n", "-W", "src/sfp_i2c/sfp_i2c.c", "build/mips/sfp_i2c.sbx"], cwd=mk,
                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT, universal_newlines=True)
    cmd = " ".join(l.rstrip("\\").strip() for l in p.stdout.splitlines() if l.strip())
    m = re.search(r"(\S*gcc .*?-o build/mips/sfp_i2c\.sbx\.full .*?build/mips/libng\.a)", cmd)
    if p.returncode or not m:
        print("a0v_test: BROKEN — cannot read the sbx compile command:\n" + p.stdout[-1500:])
        return 2
    base = m.group(1)
    for f in ("sfp_i2c.c", "sfp_daemon.c", "sfp_img.c"):
        if " src/sfp_i2c/%s " % f not in base:
            print("a0v_test: BROKEN — %s is not in the sbx compile command" % f)
            return 2
    r0, f0, b0 = run_all(a, a.bin, keep=True, verbose=False)
    if r0:
        print("a0v_test: BROKEN — the unmutated binary does not pass (failed %s, broken %d)" % (sorted(f0), b0))
        return 2
    print("  %-22s passes (the control)" % "unmutated")
    rc, caught = 0, 0
    for fname, name, old, new, must in MUTANTS:
        src = os.path.join(mk, "src/sfp_i2c", fname)
        text = open(src).read()
        if text.count(old) != 1:
            print("  BROKEN mutant %s: its text occurs %d times in %s" % (name, text.count(old), fname))
            rc = 2
            continue
        msrc, mbin = os.path.join(md, name + "_" + fname), os.path.join(md, name + ".sbx")
        open(msrc, "w").write(text.replace(old, new))
        c = base.replace(" src/sfp_i2c/%s " % fname, " %s " % msrc).replace("-o build/mips/sfp_i2c.sbx.full", "-o %s" % mbin)
        b = subprocess.run(c, shell=True, cwd=mk, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, universal_newlines=True)
        if b.returncode:
            print("  BROKEN mutant %s: does not compile\n%s" % (name, b.stdout[-800:]))
            rc = 2
            continue
        r, failed, broken = run_all(a, mbin, keep=True, only="|".join("^%s$" % re.escape(x) for x in must), verbose=False)
        ok = all(x in failed for x in must) and not broken
        caught += ok
        print("  %-22s %s (%s; failed %s)" % (name, "CAUGHT" if ok else "SURVIVED", ", ".join(must), sorted(failed)))
        if not ok:
            rc = rc or 1
    print("a0v_test: %d/%d mutants caught" % (caught, len(MUTANTS)))
    return rc


if __name__ == "__main__":
    main()
