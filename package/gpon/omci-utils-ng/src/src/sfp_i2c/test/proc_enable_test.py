#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""proc_enable_test.py — the EEPROM set-up of `sfp_i2c -d yes` / `-P enable` (D22, TASKS #470; W1291 SFP-TC-SHARE), in W472's
sandbox through sbx_diff.py's runner (the same fake device, file-backed env and run_sfp.sh), one binary per scenario — there is
no stock counterpart (stock2 measured i2c-0), so every scenario states its own property. The census of the router's bus is
mod_sfp_i2c's (its stats view: the fake device's /cfg/w472/state/vpe1_stats, `host_a0` / `host_a2`; the A0h bytes it read:
/cfg/w472/state/chip_a0); `-d yes` sets each bank from it — free = serve (0x50 / 0x51), occupied = OFF (0xff), unknown or no
census = LISTEN (0xd0 / 0xd1) — and touches no I2C bus of its own:
  alone          fresh device, `-P enable`                        -> nr 12 val=01, rc 0 (nothing judges "is it loaded?" any more)
  load_enable    stored images, no census, `-d yes -e 1 -P enable` -> both banks LISTEN, both loaded, nr 12 AFTER the last set
  badenv         env unreadable, `-d yes -P enable`                -> no nr 12 (this run loaded nothing), rc 1
  free           census free/free                                 -> addr 50 / 51, both loaded, enabled
  occupied       census occupied/free + a valid chip A0h          -> A0h 0xff never loaded ("skip A0 init value"), A2h 51, enabled;
                                                                     the census line no warning
  auto_blank     census occupied/free + a BLANK chip (256 x 0xFF)  -> A0h 50, loaded (RV3: the chip never pulls the data line, the
                                                                     router reads ours through it — r682's result); said, no warning
  auto_nearblank census occupied/free + 0xFF but one byte (the 201st) -> not blank: A0h OFF + the warning (every byte is judged)
  auto_invalid   census occupied/free + a device without module data (byte 0 not 03) -> A0h 0xff, the census line a WARNING naming 'emulated'
  auto_badcc     census occupied/free + module data with a WRONG CC_BASE (a chip write cut short) -> still the chip: A0h 0xff,
                 'a chip with valid module data', no warning (TASKS #893 b §7 A: the identifier alone decides)
  auto_unread    census occupied/free, the chip's data not read     -> A0h 0xff, "could not be read", no warning (as before RV3)
  a2_occupied    census occupied/occupied                         -> both OFF; A2h still LOADED (its region is the module's own
                                                                     store: omcid's vendor / equipment ids — W1298); enabled
  unknown        census unknown/unknown                           -> d0 / d1, both loaded
  not_run        host_census: not run                             -> d0 / d1 (an older module: no census)
  no_i2c         no scenario opens /dev/i2c-0 (the bus of the old check)
  src_chip       a0_source chip, census unknown                   -> A0h LISTEN d0 (W1307 F-A1: never OFF on an unknown census — the
                 engine turns OFF itself on the chip's second ACK)
  src_chip_free  a0_source chip, census free                      -> refused (one line), A0h 50
  src_chip_valid / src_chip_blank / src_chip_invalid / src_chip_unread  a0_source chip beside each device -> A0h 0xff (the owner's
                 word), the warning beside a blank or invalid one
  src_emul       a0_source emulated, census unknown               -> A0h 50 (obeyed while the census is unknown)
  src_emul_chip  a0_source emulated, census occupied, valid chip  -> refused (one line), A0h 0xff
  src_emul_invalid a0_source emulated, census occupied, chip without valid data -> obeyed with a warning, A0h 50
  src_emul_badcc a0_source emulated beside module data with a wrong CC_BASE -> refused (both would answer), A0h 0xff
  src_emul_blank a0_source emulated, census occupied, blank chip  -> obeyed, A0h 50, no "both together" warning (ours is read)
  src_emul_unread a0_source emulated, census occupied, chip not read -> refused ("could not be read"), A0h 0xff
  src_bad        a0_source 'yes'                                  -> the validator's line, read as auto
  live_chip      daemon reload, a0_source chip over census occupied after an emulated boot (blank chip) -> A0h off at once
  live_emul      daemon reload, a0_source emulated beside a chip without valid data, A0h off and never loaded at boot -> A0h
                 loaded by the reload and at 0x50
  live_auto_blank daemon reload, a0_source chip -> auto beside a blank chip, A0h off and never loaded at boot -> loaded, A0h 50
  live_same      daemon reload, auto, the request unchanged -> no address set (the engine's own decisions live in the engine
                 and survive: a reload never re-enables a bank it turned off — W1298)
  mon_disabled   the early step never ran (driver: A2h not loaded), the monitor starts -> it sets the EEPROM up itself: both
                 loaded, 50 / 51, processing on (W1298 §8 B2: ONE owner, the early step only does it sooner)
  mon_failed     the early step ran and loaded nothing (env unreadable then, readable now) -> the monitor's set-up loads, enables
  mon_failed_again  the env still unreadable at the monitor -> nothing loaded, processing stays off, said
  mon_loaded     the early step loaded (driver: loaded 1 1) -> the monitor sets nothing up, enables
  mon_no_optic   the early step never ran AND /dev/optic0 is missing (W1307 R-7): the monitor sets up, cannot run, and still enables
                 processing before it gives up (the router reads the module)
  mon_unreadable the stats view exists but cannot be read, no early step -> the monitor sets up (d0 / d1: no census), enables
                 (W1298 §9 F14: "cannot read" is "never loaded" — the fail-safe direction)
  snap_store     W1455 part EE2: the monitor after a free/free set-up -> env sfp_snapshot = both banks, the driver's A0h 0..255 and
                 A2h 0..95, A2h 96..127 the not-ready block, CRC right; ONE env write, no other variable touched
  snap_same      the monitor started twice -> the second writes nothing (count 0, the env byte-identical)
  snap_a0_off    A0h OFF (a valid chip at 0x50) -> the snapshot serves A2h alone, A0h all 0
  snap_listen    both banks LISTEN (census unknown) -> no snapshot, no write (only an address served is ever served early)
  snap_once      EE2b: the start, then a reload that sets an A0h vendor field -> ONE snapshot write, holding the field
  snap_unloaded  the set-up loads nothing (env unreadable) -> no snapshot, the env untouched
Exit 0 all hold · 1 a property failed · 2 BROKEN PROBE (a run produced no rc).
  proc_enable_test.py --bin build/mips/sfp_i2c.sbx --work <.../build/scratch/sfp_i2c_sandbox>
                      --sandbox <sandbox_w472> [--keep] [--only SCENARIO,…]   (--only: run and judge those alone)
  proc_enable_test.py ... --mutate --make-dir <omci-utils-ng> --mut-dir <scratch dir>
      builds each MUTANT of sfp_i2c.c / sfp_daemon.c (MUTANTS below) from build/mips/sfp_i2c.sbx.plan (tools/mutlib.py Plan: the
      tree plus the mutated file) and requires its named scenarios to FAIL, each mutant a child of this tool (`--only` those
      scenarios, a sandbox of its own, killed whole past MUT_LIMIT_S: TIMEOUT), side by side through the machine's test pool; the
      unmutated binary passes every scenario first, each scenario a control of its own (TASKS #834 part BL7). rc 0 all caught ·
      1 one survived · 2 BROKEN / TIMEOUT; mutlib's controls MUTLIB_PLANT_SURVIVOR=1|each, MUTLIB_PLANT_BROKEN=1, MUTLIB_PLANT_HUNG=1
"""
import argparse, json, os, re, signal, sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sbx_diff as sd                                       # noqa: E402
sys.path.insert(0, os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "tools")))
import mutlib                                               # noqa: E402  (TASKS #834 part BL7: --mutate)


def nr12(res):
    return [l for l in res["ioctl"].splitlines() if "nr=12(" in l]


def last_set_before(res, line):
    lines = res["ioctl"].splitlines()
    i = lines.index(line)
    sets = [j for j, l in enumerate(lines) if "nr=0(set)" in l]
    mins = {m for m in (0, 1) if any(("SFP%d " % m) in lines[j] for j in sets if j < i)}
    return mins == {0, 1} and all(j < i for j in sets)


ADDR_SET = re.compile(r"SFP([01]) cmd=80015302 nr=2\(addr_set\) ctrl\.len=\d+ val=([0-9a-f]{2}) ")


def stats(a0, a2, ran=True, loaded="0 0"):
    """the fake device's stats view with a census (sfp_rd.h sfp_census_parse reads it), one line per row — real newlines: a
    printf FORMAT turns `\\n` into a newline, an ARGUMENT keeps it as two characters (until W1298 §8 the rows went in the format
    doubled, so the file held literal backslash-n, nothing was parsed, and every census scenario saw "no census"). The fake never
    updates it, so `loaded` is what the real driver would say when the step that READS it runs: "1 1" after a successful set-up"""
    rows = ["engine: tc", "state: present", "host_census: %s" % ("ran" if ran else "not run"),
            "host_a0: %s acks 0 naks 3" % a0, "host_a2: %s acks 0 naks 3" % a2, "loaded: %s" % loaded]
    return "mkdir -p $R/cfg/w472/state; printf '%%s\\n' %s > $R/cfg/w472/state/vpe1_stats" % " ".join("'%s'" % r for r in rows)


def chip(valid=True, blank=False, hole=None, bad_cc=False):
    """the A0h bytes the census read at 0x50: 03 04 and a right CC_BASE (module data) — valid=False: byte 0 not 03 (NO module
    data: the identifier decides, TASKS #893 b §7 A); bad_cc: module data whose CC_BASE is wrong (still the chip); blank = all 256
    bytes 0xFF (RV3), with hole = one byte index 0x00 instead (a chip that is NOT blank)"""
    b = bytearray(256)
    b[0], b[1] = (3 if valid else 0x55), 4
    b[63] = (sum(b[:63]) & 0xFF) ^ (0xFF if bad_cc else 0)
    if blank:
        b = bytearray(b"\xff" * 256)
        if hole is not None:
            b[hole] = 0
    # one backslash: printf's FORMAT turns \NNN into the byte (doubled, until W1298 §8, the file held the escapes as text)
    return "printf '%s' > $R/cfg/w472/state/chip_a0" % "".join("\\%03o" % x for x in b)


SRC = "uciset sfp_eeprom.default.a0_source=%s"
BLANK, INVALID, BADCC = chip(blank=True), chip(False), chip(bad_cc=True)
CENSUS_LINE = re.compile(r"<(\d+)>[^\n]*?(EEPROM: on the router's I2C bus [^\n]*)")
UNRECOGNISED = "the router may not recognise the module: setting sfp_eeprom.default.a0_source to 'emulated'"


def census_line(res):
    """(syslog severity, text) of the boot's census line, (None, '') if absent (severity = PRI & 7: 4 warning, 5 notice)"""
    m = CENSUS_LINE.search(res.get("syslog", "")) if res else None
    return (int(m.group(1)) & 7, m.group(2)) if m else (None, "")


def warned(res):
    sev, txt = census_line(res)
    return sev == 4 and UNRECOGNISED in txt


def quiet(res):
    sev, txt = census_line(res)
    return sev is not None and sev > 4 and UNRECOGNISED not in txt

STATE_FILES = ("cfg/w472/state/vpe1_stats", "cfg/w472/state/chip_a0")

MUTANTS = [
    # name, old, new, the scenarios that must FAIL
    ("census_ignored", "return c->v[n] == SFP_CENSUS_FREE ? a : c->v[n] == SFP_CENSUS_OCCUPIED ? SFP_OFF : (u8)(SFP_LISTEN | a);",
     "return a;", ("occupied", "unknown", "not_run")),
    ("unknown_serves", "return c->v[n] == SFP_CENSUS_FREE ? a : c->v[n] == SFP_CENSUS_OCCUPIED ? SFP_OFF : (u8)(SFP_LISTEN | a);",
     "return c->v[n] == SFP_CENSUS_OCCUPIED ? SFP_OFF : a;", ("unknown", "not_run", "load_enable")),
    ("off_loaded", 'if (m == 0 && addr[0] == SFP_OFF) { OUT("skip A0 init value\\n"); continue; }', "if (0) continue;",
     ("occupied",)),
    ("a2_skipped_when_off", 'if (m == 0 && addr[0] == SFP_OFF) { OUT("skip A0 init value\\n"); continue; }',
     'if (addr[m] == SFP_OFF) { OUT("skip A0 init value\\n"); continue; }', ("a2_occupied",)),
    ("P_after_failed_load", "if (proc_enable && dflt == 1 && !did_defaults) {", "if (0) {", ("badenv",)),
    ("src_ignored", "int src = a0_source(&c, chip);", "int src = 0 ? a0_source(&c, chip) : A0S_AUTO;", ("src_emul",)),
    ("chip_off_while_unknown", "return c->v[0] == SFP_CENSUS_OCCUPIED ? SFP_OFF : (u8)(SFP_LISTEN | a);",
     "return SFP_OFF;", ("src_chip",)),
    ("chip_never_refused", "if (s == A0S_CHIP && c->v[0] == SFP_CENSUS_FREE) {", "if (0) {", ("src_chip_free",)),
    ("emul_never_refused", "\t\tif (chip == CHIP_VALID || chip == CHIP_UNREAD) {", "\t\tif (0) {",
     ("src_emul_chip", "src_emul_unread")),
    ("emul_refused_blank", "\t\tif (chip == CHIP_VALID || chip == CHIP_UNREAD) {", "\t\tif (1) {",
     ("src_emul_invalid", "src_emul_blank")),
    ("unread_is_blank", "\t\tif (chip == CHIP_VALID || chip == CHIP_UNREAD) {", "\t\tif (chip == CHIP_VALID) {",
     ("src_emul_unread",)),
    ("chip_valid_no_id", "\treturn a0[0] == 0x03 && a0[1] == 0x04 ? CHIP_VALID : CHIP_INVALID;", "\treturn CHIP_VALID;",
     ("src_emul_invalid", "auto_invalid")),
    # TASKS #893 b §7 A: module data is judged by the identifier alone — the checksum test put back
    ("chip_valid_by_cc", "\treturn a0[0] == 0x03 && a0[1] == 0x04 ? CHIP_VALID : CHIP_INVALID;",
     "\tu8 s_ = 0; for (int i = 0; i < 63; i++) s_ = (u8)(s_ + a0[i]);\n\treturn a0[0] == 0x03 && a0[1] == 0x04 && s_ == a0[63] ? "
     "CHIP_VALID : CHIP_INVALID;", ("auto_badcc", "src_emul_badcc")),
    # RV3: a blank chip at 0x50 — the fix removed, the blank test weakened, the warning dropped
    ("blank_off", "\tif (n == 0 && chip == CHIP_BLANK) return a;", "", ("auto_blank", "live_auto_blank")),
    ("blank_not_detected", "\tif (all == 0xFF) return CHIP_BLANK;", "", ("auto_blank", "src_emul_blank")),
    ("blank_first_byte", "\tfor (int i = 0; i < 256; i++) all &= a0[i];", "\tall = a0[0];", ("auto_nearblank",)),
    ("blank_emul_warned", "\t\tif (chip == CHIP_INVALID)   /*", "\t\tif (chip != CHIP_VALID)   /*", ("src_emul_blank",)),
    ("unrecognised_not_warned", "\tslog(unknown_id ? LOG_WARNING :", "\tslog(0 ? LOG_WARNING :", ("auto_invalid",)),
    ("unrecognised_never", "\tbool unknown_id = addr[0] == SFP_OFF && (chip == CHIP_BLANK || chip == CHIP_INVALID);",
     "\tbool unknown_id = false;", ("auto_invalid", "src_chip_blank", "src_chip_invalid")),
    ("unrecognised_always", "\tbool unknown_id = addr[0] == SFP_OFF && (chip == CHIP_BLANK || chip == CHIP_INVALID);",
     "\tbool unknown_id = addr[0] == SFP_OFF;", ("occupied", "auto_unread", "src_chip_valid")),
    ("src_no_validator", "if (gk_check(A0S_KEY, v, NULL, NULL, why, sizeof why) != GK_OK) {", "if (0) {", ("src_bad",)),
    ("live_ignored", "int sfp_a0_source_live(void)\n{\n", "int sfp_a0_source_live(void)\n{\n\treturn -1;\n",
     ("live_chip", "live_emul")),
    ("live_no_load", "\tif (want != SFP_OFF && !sfp_region_loaded(0, NULL)) {", "\tif (0) {", ("live_emul",)),
    ("live_sets_unchanged", "\tu8 want = bank_addr(0, s, &c, chip);\n\tif (want == cur) return cur;",
     "\tu8 want = bank_addr(0, s, &c, chip);", ("live_same",)),
    # W1298 §8 B2 — the monitor owns the set-up (5th field: the file mutated, default sfp_i2c.c)
    ("monitor_never_sets_up", "\tif (sfp_load_needed()) {", "\tif (0) {", ("mon_disabled", "mon_failed"), "sfp_daemon.c"),
    ("no_enable_without_devices", "\t\tif (load_ok && dev_processing(1) == 0)\n", "\t\tif (0)\n", ("mon_no_optic",),
     "sfp_daemon.c"),   # W1307 R-7
    ("monitor_enables_empty", "\tD.processing_ok = load_ok && dev_processing(1) == 0;", "\tD.processing_ok = dev_processing(1) == 0;",
     ("mon_failed_again",), "sfp_daemon.c"),
    ("chip_a0_cut", "long n = sio_read_chip_a0(a0, sizeof a0);", "long n = sio_read_chip_a0(a0, 256);",
     ("src_emul_invalid", "src_emul_chip", "auto_blank")),   # io_read_file's terminator byte: a 256-byte read of 256 is -EFBIG
    ("unreadable_says_loaded", "\treturn l == 0 || l == -2;", "\treturn l == 0;", ("mon_unreadable",)),
    ("monitor_always_sets_up", "\treturn l == 0 || l == -2;", "\t(void)l;\n\treturn true;", ("mon_loaded",)),
]
SFPE = open(sd.STOCK2_SFP_EEPROM, "rb").read().rstrip(b"\n") + b"\n"


def live_events(src):
    ev = [(4, ("sig", signal.SIGHUP)), (10, ("sig", signal.SIGTERM))]
    return ([(3, ("file", "etc/config/sfp_eeprom", SFPE + b"\toption 'a0_source' '%s'\n" % src.encode()))] if src else []) + ev


def addr_sets(res, inst=0):
    return [m.group(2) for m in map(ADDR_SET.search, res["ioctl"].splitlines()) if m and m.group(1) == str(inst)]


LOAD = re.compile(r"SFP([01]) cmd=\S+ nr=0\(set\) ctrl\.len=\d+ count=(\d+) start=0 ")


def loads(res, inst):
    """the set-up's loads of instance `inst`: the whole region from offset 0 (640 bytes; >= 256 here) — never the monitor's DDM
    writes (A2h 96..127 every pass) nor fix_checksums' 96-byte rewrite of A2h 0..95 (CC_DMI), which follows every set-up"""
    return [l for l in res["ioctl"].splitlines() for m in [LOAD.search(l)] if m and m.group(1) == str(inst) and int(m.group(2)) >= 256]


def load_before_start_writes(res):
    """the monitor's set-up loads A2h BEFORE its start writes A2h 110 (a load after them would overwrite them)"""
    lines = res["ioctl"].splitlines()
    ld = [i for i, l in enumerate(lines) for m in [LOAD.search(l)] if m and m.group(1) == "1" and int(m.group(2)) >= 256]
    w110 = [i for i, l in enumerate(lines) if "SFP1 cmd=" in l and "nr=0(set)" in l and " start=110 " in l]
    return bool(ld and w110) and ld[-1] < w110[0]


def a0_loads(res):
    return loads(res, 0)


def a1_loads(res):
    return loads(res, 1)


def inst0_addr(res):
    return res["inst0"][0x3C2] if res and len(res["inst0"]) > 0x3C2 else None


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--bin", required=True)
    ap.add_argument("--work", required=True)
    ap.add_argument("--sandbox", required=True)
    ap.add_argument("--keep", action="store_true")
    ap.add_argument("--only", default="", help="comma list of scenarios: run and judge only those (a mutant's run)")
    ap.add_argument("--mutate", action="store_true")
    ap.add_argument("--make-dir")
    ap.add_argument("--mut-dir")
    a = ap.parse_args()
    if a.mutate:                                            # (each mutant's child locks its own sandbox)
        sys.exit(mutlib.main("proc_enable_test --mutate", lambda: mutate(a)))
    lk = sd.lock_workdir(a.work, "pe")                      # noqa: F841 (held until exit; <work>/pe is this tool's)
    rc, failed, broken = run_all(a, a.bin, a.keep, True, [x for x in a.only.split(",") if x] or None)
    sys.exit(rc)


def scenarios():
    """(name, steps) of every scenario, in the report's order"""
    I, P = ["-d", "yes", "-e", "1", "-P", "enable"], sd.IMG
    return [("alone", [("test", ["-P", "enable"], "")]),
            ("load_enable", [("test", I, P)]),
            ("badenv", [("test", ["-d", "yes", "-P", "enable"], P + "; " + sd.BADCRC)]),
            ("free", [("test", I, P + "; " + stats("free", "free"))]),
            ("occupied", [("test", I, P + "; " + stats("occupied", "free") + "; " + chip())]),
            ("auto_blank", [("test", I, P + "; " + stats("occupied", "free") + "; " + BLANK)]),
            ("auto_nearblank", [("test", I, P + "; " + stats("occupied", "free") + "; " + chip(blank=True, hole=200))]),
            ("auto_invalid", [("test", I, P + "; " + stats("occupied", "free") + "; " + INVALID)]),
            ("auto_unread", [("test", I, P + "; " + stats("occupied", "free"))]),
            ("auto_badcc", [("test", I, P + "; " + stats("occupied", "free") + "; " + BADCC)]),
            ("a2_occupied", [("test", I, P + "; " + stats("occupied", "occupied"))]),
            ("unknown", [("test", I, P + "; " + stats("unknown", "unknown"))]),
            ("not_run", [("test", I, P + "; " + stats("unknown", "unknown", ran=False))]),
            ("src_chip", [("test", I, P + "; " + stats("unknown", "free") + "; " + SRC % "chip")]),
            ("src_chip_free", [("test", I, P + "; " + stats("free", "free") + "; " + SRC % "chip")]),
            ("src_chip_valid", [("test", I, P + "; " + stats("occupied", "free") + "; " + chip() + "; " + SRC % "chip")]),
            ("src_chip_blank", [("test", I, P + "; " + stats("occupied", "free") + "; " + BLANK + "; " + SRC % "chip")]),
            ("src_chip_invalid", [("test", I, P + "; " + stats("occupied", "free") + "; " + INVALID + "; " + SRC % "chip")]),
            ("src_chip_unread", [("test", I, P + "; " + stats("occupied", "free") + "; " + SRC % "chip")]),
            ("src_emul", [("test", I, P + "; " + stats("unknown", "free") + "; " + SRC % "emulated")]),
            ("src_emul_chip", [("test", I, P + "; " + stats("occupied", "free") + "; " + chip() + "; " + SRC % "emulated")]),
            ("src_emul_invalid", [("test", I, P + "; " + stats("occupied", "free") + "; " + INVALID + "; " + SRC % "emulated")]),
            ("src_emul_blank", [("test", I, P + "; " + stats("occupied", "free") + "; " + BLANK + "; " + SRC % "emulated")]),
            ("src_emul_badcc", [("test", I, P + "; " + stats("occupied", "free") + "; " + BADCC + "; " + SRC % "emulated")]),
            ("src_emul_unread", [("test", I, P + "; " + stats("occupied", "free") + "; " + SRC % "emulated")]),
            ("src_bad", [("test", I, P + "; " + stats("free", "free") + "; " + SRC % "yes")]),
            # the switch applied at once by the daemon's reload (steps: kind, args, setup, events)
            ("live_chip", [("oprep", I, P + "; " + stats("occupied", "free", loaded="1 1") + "; " + chip(False) + "; " + SRC % "emulated"),
                           ("test", ["-a"], sd.CANNED, live_events("chip"))]),
            ("live_emul", [("oprep", I, P + "; " + stats("occupied", "free", loaded="0 1") + "; " + chip(False)),
                           ("test", ["-a"], sd.CANNED, live_events("emulated"))]),
            ("live_auto_blank", [("oprep", I, P + "; " + stats("occupied", "free", loaded="0 1") + "; " + BLANK + "; " + SRC % "chip"),
                                 ("test", ["-a"], sd.CANNED, live_events("auto"))]),
            ("live_same", [("oprep", I, P + "; " + stats("unknown", "free", loaded="1 1")),
                           ("test", ["-a"], sd.CANNED, live_events(None))]),  # the engine decided "free": A0h 0x50
            # W1298 §8 B2: the monitor's own set-up
            ("mon_disabled", [("test", ["-a"], sd.CANNED + "; " + P + "; " + stats("free", "free"), live_events(None))]),
            ("mon_no_optic", [("test", ["-a"], sd.CANNED + "; " + P + "; " + stats("free", "free") + "; rm -f $R/dev/optic0",
                               live_events(None))]),
            ("mon_failed", [("oprep", ["-d", "yes", "-P", "enable"], P + "; " + sd.BADCRC + "; " + stats("free", "free")),
                            ("test", ["-a"], sd.CANNED + "; " + P, live_events(None))]),
            ("mon_failed_again", [("oprep", ["-d", "yes", "-P", "enable"], P + "; " + sd.BADCRC + "; " + stats("free", "free")),
                                  ("test", ["-a"], sd.CANNED, live_events(None))]),
            ("mon_unreadable", [("test", ["-a"], sd.CANNED + "; " + P + "; mkdir -p $R/cfg/w472/state/vpe1_stats",
                                 live_events(None))]),       # a directory: open() works, read() fails (EISDIR)
            ("mon_loaded", [("oprep", I, P + "; " + stats("free", "free", loaded="1 1")),
                            ("test", ["-a"], sd.CANNED, live_events(None))]),
            # W1455 part EE2: env sfp_snapshot, the monitor's (sfp_i2c.c sfp_snapshot_sync) — written once, then never again
            ("snap_store", [("oprep", I, P + "; " + stats("free", "free", loaded="1 1")),
                            ("test", ["-a"], sd.CANNED, live_events(None))]),
            ("snap_same", [("oprep", I, P + "; " + stats("free", "free", loaded="1 1")),
                           ("test", ["-a"], sd.CANNED, live_events(None)),
                           ("test", ["-a"], sd.CANNED, live_events(None))]),
            ("snap_a0_off", [("oprep", I, P + "; " + stats("occupied", "free", loaded="1 1") + "; " + chip()),
                             ("test", ["-a"], sd.CANNED, live_events(None))]),
            ("snap_listen", [("oprep", I, P + "; " + stats("unknown", "unknown", loaded="1 1")),
                             ("test", ["-a"], sd.CANNED, live_events(None))]),
            # EE2b: the served image changes twice in one run (the start, then a reload with an A0h vendor field) -> ONE write, of
            # the last value (the settle rule; at the stop when it has not settled sooner)
            ("snap_once", [("oprep", I, P + "; " + stats("free", "free", loaded="1 1")),
                           ("test", ["-a"], sd.CANNED, [(3, ("file", "etc/config/sfp_eeprom",
                                                             SFPE + b"\toption 'a0_vendor_name' 'EE2ONCE'\n")),
                                                         (4, ("sig", signal.SIGHUP)), (10, ("sig", signal.SIGTERM))])]),
            ("snap_unloaded", [("test", ["-a"], sd.CANNED + "; " + P + "; " + sd.BADCRC + "; " + stats("free", "free"),
                                live_events(None))])]


def snapshot(r):
    """env sfp_snapshot of a run, decoded and checked against the driver's format (the OpenWrt tree's sfp_early.h): None when
    absent; else (banks, a0 bytes, a2 bytes, problems[])"""
    import base64, zlib
    kv = (r or {}).get("env_after", (None,))[0] or {}
    v = kv.get("sfp_snapshot")
    if v is None:
        return None
    bad = []
    try:
        b = base64.b64decode(v, validate=True)
    except Exception:
        return 0, b"", b"", ["not base64"]
    if len(v) != 528 or len(b) != 396:
        return 0, b"", b"", ["length %d / %d" % (len(v), len(b))]
    if b[:5] != b"SFPS\x01" or b[6:8] != b"\x01\x80":
        bad.append("header %s" % b[:8].hex())
    if zlib.crc32(b[:392]) & 0xffffffff != int.from_bytes(b[392:], "big"):
        bad.append("crc")
    a0, a2 = b[8:264], b[264:392]
    if b[5] & 2 and a2[96:] != bytes(14) + b"\x01" + bytes(17):
        bad.append("A2h 96..127 not the not-ready block: %s" % a2[96:].hex())
    return b[5], a0, a2, bad


def snap_matches(r, banks):
    """the snapshot holds the banks named and, for each, exactly the driver's bytes (A0h 0..255, A2h 0..95), the others all 0"""
    s = snapshot(r)
    if not s or s[0] != banks or s[3]:
        return False
    a0, a2 = s[1], s[2]
    d0, d1 = bytes(r["inst0"][1:257]), bytes(r["inst1"][1:97])
    return (a0 == d0 if banks & 1 else a0 == bytes(256)) and (a2[:96] == d1 if banks & 2 else a2 == bytes(128))


def run_all(a, binary, keep, verbose, only=None):
    bad, broken = 0, 0
    failed = set()
    # (name, steps). Run ONE AT A TIME in one sandbox (#512, measured: ~3 s serial; four short CLI runs gain ~1.5 s from
    # the pool and lose more waiting for a slot when the pool is busy); <work>/pe is this tool's alone, so under make -j
    # it runs beside sbx_diff and thr_restore_test. Raise n to parallelise: each scenario then gets its own sandbox.
    SCEN = scenarios()
    if only is not None:                                  # TASKS #834 part BL7: a mutant's run — the scenarios its verdict names
        unknown = sorted(set(only) - {s_[0] for s_ in SCEN})
        if unknown:
            print("  BROKEN --only names no scenario: %s" % ", ".join(unknown))
            return 2, failed, 1
        SCEN = [s_ for s_ in SCEN if s_[0] in only]
    n = 1
    import queue
    free = queue.Queue()
    for sb_ in sd.sandboxes(a.work, "pe", a.sandbox, binary, keep, n):
        free.put(sb_)

    def run(item):
        name, steps = item
        sb = free.get()
        try:
            for f in STATE_FILES:                                 # planted files are one scenario's alone
                q = os.path.join(sb.R, f)
                try:
                    os.rmdir(q) if os.path.isdir(q) else os.remove(q)   # mon_unreadable plants a directory
                except OSError:
                    pass
            chained, last = False, None
            for i, step in enumerate(steps):
                kind, args, setup = step[:3]
                events = step[3] if len(step) > 3 else ()                # W1244: a daemon step's events (the reload)
                sb.install("stock" if kind == "prep" else "ours")        # oprep: ours prepares (SFP-A0-CHIP)
                last = sb.run("pe_%s_%d" % (name, i), args, setup.replace("%R%", sb.R), chained, 30 if events else 20,
                              events=events)
                chained = True
            return last
        finally:
            free.put(sb)

    ran = {s_[0] for s_ in SCEN}
    res = dict(zip([s[0] for s in SCEN], sd.test_slots.pmap(run, SCEN, jobs=n, rss_mb=sd.RSS_MB, label="proc_enable")))

    def report(name, ok, why, res):
        nonlocal bad, broken
        if name != "no_i2c" and name not in ran:          # BL7: a scenario that did not run (--only) is not judged
            return
        if res is None or res["rc"] is None:
            broken += 1
            print("  BROKEN %-12s no rc" % name)
            return
        if verbose or not ok:
            print("  %-4s %-12s %s" % ("ok" if ok else "FAIL", name, why))
        if not ok:
            bad += 1
            failed.add(name)
            if verbose:
                print("    rc=%s stdout=%r stderr=%r\n    nr12=%r addr_set=%r/%r inst0 addr=%r\n    syslog=%r" % (
                    res["rc"], res["stdout"][-200:], res["stderr"][-200:], nr12(res), addr_sets(res), addr_sets(res, 1),
                    inst0_addr(res), res.get("syslog", "")[-400:]))

    def enabled(r):
        n = nr12(r) if r else []
        return len(n) == 1 and "val=01" in n[0] and r["rc"] == 0

    def banks(r, a0, a2):
        return r and addr_sets(r) == [a0] and addr_sets(r, 1) == [a2]

    r = res.get("alone")
    report("alone", r and enabled(r), "processing_enable(1), rc 0 — no judging from bytes or a marker file", r)
    r = res.get("load_enable")
    n = nr12(r) if r else []
    report("load_enable", r and enabled(r) and last_set_before(r, n[0]) and banks(r, "d0", "d1"),
           "no census in the stats view: both banks LISTEN, both loaded, enabled after the last set", r)
    r = res.get("badenv")
    report("badenv", r and not nr12(r) and r["rc"] == 1 and "this run's -d yes loaded nothing" in r["stderr"],
           "env unreadable: nothing loaded, not enabled, rc 1", r)
    r = res.get("free")
    report("free", r and enabled(r) and banks(r, "50", "51") and a0_loads(r) and a1_loads(r), "free: served at 50 / 51", r)
    r = res.get("occupied")
    report("occupied", r and enabled(r) and banks(r, "ff", "51") and not a0_loads(r) and a1_loads(r) and
           "skip A0 init value" in r["stdout"] and inst0_addr(r) == 0xFF and "0x50 is taken by another device" in r["syslog"]
           and quiet(r), "0x50 occupied by a valid chip: A0h OFF, never loaded; A2h served; no warning", r)
    r = res.get("auto_blank")
    report("auto_blank", r and enabled(r) and banks(r, "50", "51") and a0_loads(r) and a1_loads(r) and quiet(r) and
           "(a blank chip: every byte reads 0xFF)" in census_line(r)[1] and "both answer at 0x50" in census_line(r)[1],
           "0x50 occupied by a blank chip: A0h served and loaded (the router reads ours through it), said, no warning", r)
    r = res.get("auto_nearblank")
    report("auto_nearblank", r and banks(r, "ff", "51") and not a0_loads(r) and warned(r),
           "0xFF but one byte: not blank — A0h OFF, the warning", r)
    r = res.get("auto_invalid")
    report("auto_invalid", r and enabled(r) and banks(r, "ff", "51") and not a0_loads(r) and warned(r) and
           "(a device without valid module data)" in census_line(r)[1],
           "0x50 occupied by a device without valid module data: A0h OFF, a WARNING naming 'emulated'", r)
    r = res.get("auto_badcc")
    report("auto_badcc", r and enabled(r) and banks(r, "ff", "51") and not a0_loads(r) and quiet(r) and
           "(a chip with valid module data)" in census_line(r)[1],
           "0x50: module data with a WRONG checksum (a write cut short): still the chip — A0h OFF, no 'emulated' advice", r)
    r = res.get("auto_unread")
    report("auto_unread", r and enabled(r) and banks(r, "ff", "51") and not a0_loads(r) and quiet(r) and
           "(its data could not be read)" in census_line(r)[1], "0x50 occupied, its data not read: A0h OFF as before, no warning", r)
    r = res.get("a2_occupied")
    report("a2_occupied", r and enabled(r) and banks(r, "ff", "ff") and not a0_loads(r) and a1_loads(r),
           "both occupied: both OFF; A2h loaded all the same (the module's own store)", r)
    r = res.get("unknown")
    report("unknown", r and enabled(r) and banks(r, "d0", "d1") and a0_loads(r) and a1_loads(r),
           "unknown: both LISTEN (never served blind), loaded for the engine's decision", r)
    r = res.get("not_run")
    report("not_run", r and enabled(r) and banks(r, "d0", "d1") and "measured nothing" in r["syslog"],
           "no census taken: LISTEN, said", r)
    report("no_i2c", all(x and "/dev/i2c-0" not in x["ioctl"] for x in res.values()), "no scenario touches /dev/i2c-0",
           res.get("free") or next(iter(res.values()), None))
    r = res.get("src_chip")
    report("src_chip", r and banks(r, "d0", "51"), "a0_source chip while the census is unknown: A0h listens, never OFF", r)
    r = res.get("src_chip_free")
    report("src_chip_free", r and banks(r, "50", "51") and "'chip' is ignored: nothing else answers" in r["syslog"],
           "a0_source chip where nothing else answers: refused, A0h served", r)
    for nm, warn in (("src_chip_valid", False), ("src_chip_blank", True), ("src_chip_invalid", True), ("src_chip_unread", False)):
        r = res.get(nm)
        report(nm, r and banks(r, "ff", "51") and not a0_loads(r) and (warned(r) if warn else quiet(r)),
               "a0_source chip beside the device at 0x50: A0h OFF (the owner's word)%s" % ("; the warning" if warn else ""), r)
    r = res.get("src_emul")
    report("src_emul", r and banks(r, "50", "51"), "a0_source emulated while the census is unknown: obeyed", r)
    r = res.get("src_emul_chip")
    report("src_emul_chip", r and banks(r, "ff", "51") and "'emulated' is ignored: the module's own EEPROM chip" in r["syslog"],
           "a0_source emulated beside a valid chip: refused, A0h OFF", r)
    r = res.get("src_emul_invalid")
    report("src_emul_invalid", r and banks(r, "50", "51") and "holds no valid module data" in r["syslog"] and quiet(r),
           "a0_source emulated beside a chip without valid data: obeyed, said", r)
    r = res.get("src_emul_blank")
    report("src_emul_blank", r and banks(r, "50", "51") and "holds no valid module data" not in r["syslog"] and quiet(r) and
           "'emulated' is ignored" not in r["syslog"] and
           "both answer at 0x50" in census_line(r)[1], "a0_source emulated beside a blank chip: obeyed, no warning", r)
    r = res.get("src_emul_badcc")
    report("src_emul_badcc", r and banks(r, "ff", "51") and "'emulated' is ignored: the module's own EEPROM chip" in r["syslog"],
           "a0_source emulated beside module data with a wrong checksum: refused (both would answer), A0h OFF", r)
    r = res.get("src_emul_unread")
    report("src_emul_unread", r and banks(r, "ff", "51") and "its data could not be read" in r["syslog"],
           "a0_source emulated beside a device whose data was not read: refused, A0h OFF", r)
    r = res.get("src_bad")
    report("src_bad", r and banks(r, "50", "51") and "a0_source" in r["syslog"], "an invalid value: the validator's line, auto", r)
    r = res.get("live_chip")
    report("live_chip", r and addr_sets(r) == ["ff"] and inst0_addr(r) == 0xFF and "reload: the emulated A0h is off now" in r["syslog"],
           "a0_source chip saved while the daemon runs + its reload: A0h off at once", r)
    r = res.get("live_emul")
    report("live_emul", r and addr_sets(r) == ["50"] and inst0_addr(r) == 0x50 and a0_loads(r) and
           "reload: the emulated A0h is served now" in r["syslog"],
           "a0_source emulated + the reload while A0h is off and was never loaded: loaded, served at once", r)
    r = res.get("live_auto_blank")
    report("live_auto_blank", r and addr_sets(r) == ["50"] and inst0_addr(r) == 0x50 and a0_loads(r) and
           "reload: the emulated A0h is served now" in r["syslog"],
           "a0_source chip -> auto beside a blank chip + the reload: A0h loaded, served at once", r)
    r = res.get("live_same")
    report("live_same", r and addr_sets(r) == [] and "reload: the emulated A0h" not in r["syslog"],
           "auto + a reload with the request unchanged: no address set", r)
    SETUP = "setting it up now"
    r = res.get("mon_disabled")
    report("mon_disabled", r and enabled(r) and banks(r, "50", "51") and a0_loads(r) and a1_loads(r) and SETUP in r["syslog"]
           and load_before_start_writes(r) and "EEPROM[0]@0x50 EEPROM[1]@0x51" in r["stdout"],
           "no early set-up: the monitor loads both, 50 / 51 (read back at its start), before its own A2h writes, and enables", r)
    r = res.get("mon_no_optic")
    gave_up = r and r["rc"] != 0 and len(nr12(r)) == 1 and "val=01" in nr12(r)[0]   # enabled once, then the monitor exits non-zero
    report("mon_no_optic", gave_up and a0_loads(r) and a1_loads(r) and SETUP in r["syslog"] and
           "enabled without it" in r["syslog"],
           "no early set-up and no optic device: the monitor sets the EEPROM up and enables processing before it gives up", r)
    r = res.get("mon_failed")
    report("mon_failed", r and enabled(r) and banks(r, "50", "51") and a1_loads(r) and SETUP in r["syslog"],
           "early set-up loaded nothing: the monitor's own set-up loads and enables", r)
    r = res.get("mon_failed_again")
    report("mon_failed_again", r and not nr12(r) and not a1_loads(r) and "could not be loaded" in r["syslog"],
           "the env still unreadable at the monitor: nothing loaded, processing off, said", r)
    r = res.get("mon_unreadable")
    report("mon_unreadable", r and enabled(r) and banks(r, "d0", "d1") and a1_loads(r) and SETUP in r["syslog"],
           "a stats view that cannot be read and no early set-up: the monitor sets up (LISTEN: no census), enables", r)
    r = res.get("mon_loaded")
    report("mon_loaded", r and enabled(r) and addr_sets(r) == [] and addr_sets(r, 1) == [] and not a1_loads(r) and
           SETUP not in r["syslog"], "the early step loaded: the monitor sets nothing up, enables", r)
    # W1455 part EE2: the snapshot — ONE env write when it is new, none when it is unchanged, never a bank not served
    r = res.get("snap_store")
    report("snap_store", r and snap_matches(r, 3) and sd.writes_raw(r) == 1 and "snapshot stored" in r["syslog"] and
           set((r["env_after"][0] or {})) - set((r["env_before"][0] or {})) == {"sfp_snapshot"},
           "the monitor stores what the module serves: both banks, the driver's bytes, A2h not ready; ONE env write", r)
    r = res.get("snap_same")
    report("snap_same", r and snap_matches(r, 3) and sd.writes_raw(r) == 0 and r["envraw_after"] == r["envraw_before"],
           "a second start over an unchanged EEPROM: the env not written (count 0, byte-identical)", r)
    r = res.get("snap_a0_off")
    report("snap_a0_off", r and snap_matches(r, 2) and sd.writes_raw(r) == 1,
           "A0h off (another device at 0x50): the snapshot serves A2h alone, A0h all 0", r)
    s = snapshot(res.get("snap_listen"))
    r = res.get("snap_listen")
    report("snap_listen", r and s is None and sd.writes_raw(r) == 0,
           "both banks LISTEN (census unknown): no snapshot, no write — the early answer never serves a bank not served", r)
    r = res.get("snap_once")
    s = snapshot(r)
    said = (r or {}).get("syslog", "").count("EEPROM: snapshot stored")
    report("snap_once", r and snap_matches(r, 3) and said == 1 and s and s[1][20:27] == b"EE2ONCE",
           "two changes of what is served in one run (start + a reload): ONE snapshot write, of the last value (%s)" % said, r)
    r = res.get("snap_unloaded")
    report("snap_unloaded", r and snapshot(r) is None and r["envraw_after"] == r["envraw_before"],
           "nothing loaded (the env unreadable at the monitor's set-up): no snapshot, no write", r)

    if verbose:
        print("proc_enable_test: %d scenarios, %d FAIL, %d BROKEN" % (len(SCEN), bad, broken))
    return (2 if broken else (1 if bad else 0)), failed, broken


# TASKS #834 part BL7: a mutant's run is a CHILD of this tool (`--only` its named scenarios, in a sandbox of its own, a session of
# its own: mutlib.sh_mutant kills it whole past MUT_LIMIT_S — TIMEOUT, never caught); the longest needs 2 daemon scenarios of
# ~11 s at their 30 s limits
MUT_LIMIT_S = 600
MUT_RSS_MB = 250                 # a child: python + one sandbox's qemu sfp_i2c and its syslogd
FAIL_RE = re.compile(r"^  (FAIL|BROKEN) (\S+)", re.M)


def mut_list():
    """MUTANTS as mutlib mutants: (name, [(src/sfp_i2c/<file>, needle, replacement)], row = the scenarios that must FAIL)"""
    return [mutlib.Mutant(m[0], [("src/sfp_i2c/" + (m[4] if len(m) > 4 else "sfp_i2c.c"), m[1], m[2])], row=tuple(m[3]))
            for m in MUTANTS]


def mutate(a):
    """every MUTANT built from the sandbox build's plan (build/mips/sfp_i2c.sbx.plan: the tree plus the one mutated file, in a
    shadow of the tree — no copy, no make) and run on the scenarios that must FAIL, side by side through the machine's test
    pool (tools/mutlib.py run); the unmutated binary passes every scenario first, each scenario a control of its own, side by
    side. CAUGHT = every named scenario FAILED and none was BROKEN (no rc); SURVIVED = one of them passed. The verdict reads the
    named scenarios only — the old serial loop ran all 34 per mutant and read the same ones (a BROKEN one elsewhere then failed
    the mutant; the controls prove every scenario runs on the unmutated binary)."""
    if not (a.make_dir and a.mut_dir):
        raise mutlib.Broken("--mutate needs --make-dir and --mut-dir")
    mk, md = os.path.realpath(a.make_dir), os.path.realpath(a.mut_dir)
    plan = mutlib.Plan(mk, "build/mips/sfp_i2c.sbx.plan")
    me = os.path.abspath(__file__)
    muts = mut_list()

    def child(binary, d, scen, limit, m=None):
        """(failed, broken) of one child run of `scen` on `binary` in d's own sandbox"""
        cmd = [sys.executable, me, "--bin", binary, "--work", os.path.join(d, "build/scratch/sfp_i2c_sandbox"), "--sandbox",
               a.sandbox, "--only", ",".join(scen)]
        r = mutlib.sh_mutant(m, cmd, limit) if m else mutlib.sh_bounded(cmd, limit)
        got = FAIL_RE.findall(r.out)
        failed, broken = {n for k, n in got if k == "FAIL"}, {n for k, n in got if k == "BROKEN"}
        if r.rc not in (0, 1, 2) or (r.rc == 1 and not failed) or (r.rc == 2 and not broken) or (r.rc == 0 and got):
            raise mutlib.Broken("proc_enable_test rc %d%s, FAIL %s BROKEN %s:\n%s" % (
                r.rc, r.signal_note(), sorted(failed), sorted(broken), r.out[-1500:]))
        return failed, broken

    def control_of(name):
        def control(d):
            failed, broken = child(a.bin, d, (name,), MUT_LIMIT_S)
            return "failed %s broken %s" % (sorted(failed), sorted(broken)) if failed or broken else None
        return control

    def one(m, d):
        prog = plan.rebuild(mutlib.mutate_texts(m, lambda f: open(os.path.join(mk, f)).read()), os.path.join(d, "b"))
        failed, broken = child(prog, d, m.row, MUT_LIMIT_S, m)
        detail = "failed %s, required %s" % (sorted(failed), list(m.row))
        if broken:
            raise mutlib.Broken("%s; BROKEN (no rc) %s" % (detail, sorted(broken)))
        return mutlib.verdict(set(m.row) <= failed, detail)

    scen = [n for n, _ in scenarios()]
    bad = sorted({x for m in muts for x in m.row} - set(scen))
    if bad:
        raise mutlib.Broken("MUTANTS name scenarios that do not exist: %s" % ", ".join(bad))
    if os.environ.get("MUTLIB_ONLY"):                 # a targeted run: the controls of the scenarios its mutants name
        named = {x for m in mutlib.select(muts, os.environ["MUTLIB_ONLY"]) for x in m.row}
        scen = [n for n in scen if n in named]
    return mutlib.run("proc_enable_test", muts, one, control=[(n, control_of(n)) for n in scen], work=md, rss_mb=MUT_RSS_MB,
                      cost_file=md + ".cost.json", plant_key=lambda m: ",".join(m.row), bounded=True,
                      plant_broken=lambda ms: mutlib.Mutant("_planted_broken", [(ms[0].edits[0][0], ms[0].edits[0][1],
                                                            ms[0].edits[0][1] + "\n#error planted build failure\n")], ms[0].row))


if __name__ == "__main__":
    main()
