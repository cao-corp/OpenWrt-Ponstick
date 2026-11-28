# SPDX-License-Identifier: GPL-2.0-only
"""cases/optic.py - the vendor `optic` program (TASKS #589, W761 §12.6, W792 §5).

Self-registering tool module. OUR static applet build/mips/optic_cli_test (optic_cli.o + optic_cal.o + optic_sim.o,
the --wrap=ioctl fake /dev/optic0) is run at the fixed path "/optic" beside the vendor ELF across the CLI / -v / -t
/ -d / option / usage cases; every axis must match, and build/mips/optic_cli_test_mut1 (no trailing space in the CLI
join) MUST diverge. optic_sim.c writes /out/ioctl.log identically to fakedev.c so the ioctl-stream axis compares.

Each case is ONE process invocation: argv for the program and, for CLI verbs, a canned reply fixture keyed on the FIRST
word (the "verb", exactly how fakedev/optic_sim key it); for the typed arms (-v, -t) a /fix/ior/<reqhex>.bin fixture.
The program is invoked at "/optic" on BOTH sides so the usage/getopt argv[0] (%s) matches byte for byte.

Reach map (W792 §3): the CLI path is what every shell/rpcd caller uses (optic_mode_set/bosarcg/bertms/berte/goics…);
-v/-t/-d have no caller (tinkerer). The vendor's CLI-ioctl() SYSCALL-failure "command echo" and the x.error!=0 "ERROR:
can't cli from device" paths are only reachable on the REAL driver (fakedev/optic_sim force the CLI arm's x.error=0 and
never fail the syscall, exactly like the real driver's CLI arm) — documented, not a gap (one bench run, W761 §12 (e)).
config_apply / config_save are exercised by the controls further down (the nine SETs, the four per-Kelvin tables through
the optic_shim.c table dump, config_save's CSV, the legacy Tscal_ref text, the legacy Tref + VAPD_bd_ref table rebuild, and
the four tables' CSV loaders on malformed files — control_table_loaders, TASKS #628, W796 §2.4-§2.9).
config_apply's own LINES (stdout / stderr, the vendor's phase-1 rewrite lines stripped from its side), its stop at the first
failed SET stage and its exit code: control_config_apply_lines (forced SET / table-send failures, missing files, the OCAL
version line; TASKS #641, W859) + the lines axis on every vapd_legacy / table_loader / table_range / calc_sat row; the
no-stop mutant build/mips/optic_cli_test_mut3 MUST be caught by every staged fail.* row (control_lines_mutant).
config_save's replacement of goi_table_laser_ref.csv (RV3): a reset inside the write (optic_sim.c's /fix/reset_in_write kills
the program at its rename) leaves the previous file whole and the new text beside it (control_config_save_atomic); the in-place
mutant build/mips/optic_cli_test_mut4 MUST be caught by it (control_save_atomic_mutant).
"""
import os, shutil, subprocess

CLI_REQ = "2000c864"
VERSION_REQ = "40a0c804"   # FIO_OPTIC_VERSION_GET, 160 B
EXTSTAT_REQ = "405cc90f"   # FIO_GOI_EXT_STATUS_GET, 92 B
MMCFG_REQ = "4036cb01"     # FIO_MM_CFG_GET, 54 B

# CLI reply fixtures keyed on the first word (verb). optic returns rc 0 ALWAYS regardless of the reply (unlike onu),
# and prints the reply RAW with NO added newline. A verb with NO fixture gets the shim's "errorcode=-1 ".
OPTIC_CLI_FIX = {
    "optic_mode_set": b"errorcode=0\n",
    "bosarcg":        b"errorcode=0 nDeadZoneElimination=0 nLolThreshold=10\n",
    "bertms":         b"errorcode=0 nBerTime=23\n",
    "berte":          b"errorcode=0",                    # no trailing newline: exercises the raw-no-\n print
    "goics":          b"errorcode=0 ",                   # trailing space, no newline
    "calmgg":         b"errorcode=0 nGain=-1\n",         # the arg "-1" is part of the command, not an option
}

LOGNAME_254 = "a" * 254
LOGNAME_255 = "a" * 255

# (name, argv). A verb with NO fixture ("nofix") exercises the "errorcode=-1 " reply.
OPTIC_CASES = [
    ("mode_set1", ["optic_mode_set", "1"]),
    ("mode_set2", ["optic_mode_set", "2"]),
    ("bosarcg",   ["bosarcg"]),
    ("bertms",    ["bertms", "23"]),
    ("berte",     ["berte"]),
    ("goics",     ["goics", "1", "2"]),
    ("dash_arg",  ["calmgg", "-1"]),         # first word is not '-', so getopt never runs; "-1" joins into the command
    ("missing",   ["nofix"]),
    ("noarg",     []),                        # argc<2: opens device (chroot), then usage, rc 0
    ("help_h",    ["-h"]),
    ("help_long", ["--help"]),
    ("bad_short", ["-z"]),
    ("bad_long",  ["--badopt"]),
    ("f_noarg",   ["-f"]),                    # getopt "requires an argument -- f", rc 255, NO ioctl
    ("f_longnoarg", ["--log-file"]),
    ("f_254",     ["-f", LOGNAME_254, "bosarcg"]),   # accepted + CLI
    ("f_255",     ["-f", LOGNAME_255, "bosarcg"]),   # "missing log file name" + CLI
    ("version",   ["-v"]),
    ("version_long", ["--version"]),
    ("tempmon_refuse", ["-t"]),               # MM_CFG temp-source != 2 -> refusal (one-shot; the loop needs no entry)
    ("daemon_logfail", ["-d", "-f", "/no/such/dir/opticd.log"]),  # device opens, log open fails -> clean one-shot
]

# the cases that MUST record a GPON ioctl: the CLI verbs, -v (VERSION+EXTSTAT), -t refusal (MM_CFG). The option-error,
# usage, and daemon-log-fail cases exit before any driver call.
W855_OPTIC_USAGE = ("bad_short", "bad_long", "f_noarg", "f_longnoarg")
_NO_IOCTL = {"help_h", "help_long", "bad_short", "bad_long", "f_noarg", "f_longnoarg",
             "noarg", "daemon_logfail"}


def optic_fixtures(tree):
    base = tree.p("fix/cli")
    for verb, data in OPTIC_CLI_FIX.items():
        open(os.path.join(base, "optic.%s.txt" % verb), "wb").write(data)
    # FIO_OPTIC_VERSION_GET (160 B): a NUL-terminated version line, the rest zero.
    v = bytearray(160)
    s = b"@(#)GPON Optic Control, version 7.5.1.0 (driver)"
    v[0:len(s)] = s
    open(tree.p("fix/ior/%s.bin" % VERSION_REQ), "wb").write(bytes(v))
    # FIO_GOI_EXT_STATUS_GET (92 B): distinct byte values so every formatted field is exercised (i+1 per byte).
    e = bytes((i + 1) & 0xff for i in range(92))
    open(tree.p("fix/ior/%s.bin" % EXTSTAT_REQ), "wb").write(e)
    # FIO_MM_CFG_GET (54 B): temp-source field (wire +46..+48, big-endian u32) left 0 (!= 2) -> -t refuses.
    open(tree.p("fix/ior/%s.bin" % MMCFG_REQ), "wb").write(bytes(54))


def place_vendor(a, build, workroot, tag):
    t = Tree(a, build, os.path.join(workroot, tag))
    optic_fixtures(t)
    t.put_vendor("optic", "optic", inject=True)
    return t


def place_ours(a, build, workroot, tag, our_elf):
    t = Tree(a, build, os.path.join(workroot, tag))
    optic_fixtures(t)
    shutil.copyfile(our_elf, t.p("optic"))
    os.chmod(t.p("optic"), 0o755)
    return t


def run_case(tree, argv):
    tree.reset_out()
    tree.set_mode("fixed")
    rc, out, err = run_chroot(tree, ["/optic"] + argv)
    return tree.axes(out, err, rc, "out/ioctl.log")


def control_determinism(a, build, workroot):
    print("== optic determinism (vendor vs vendor, every case, all six axes must match)")
    t1 = place_vendor(a, build, workroot, "optic_det1")
    t2 = place_vendor(a, build, workroot, "optic_det2")
    for name, argv in OPTIC_CASES:
        ax1 = run_case(t1, argv)
        ax2 = run_case(t2, argv)
        if name not in _NO_IOCTL and not ioctl_evidence(ax1):
            broken("optic+shim recorded no ioctls for %r (fakedev injection failed? stderr %r)"
                   % (name, ax1["stderr"][:160]))
        cmp = compare_axes(ax1, ax2)
        if not all_equal(cmp):
            report_cmp("det." + name, cmp)
        check("optic.determinism.%s" % name, all_equal(cmp))


def control_ours(a, build, workroot, our):
    print("== optic OURS vs vendor (the musl applet behaves like the shipped ELF, every axis, every case)")
    tv = place_vendor(a, build, workroot, "optic_v")
    to = place_ours(a, build, workroot, "optic_o", our)
    for name, argv in OPTIC_CASES:
        axv = run_case(tv, argv)
        axo = run_case(to, argv)
        if name not in _NO_IOCTL:
            if not check("optic.ours.%s.records_ioctl" % name, ioctl_evidence(axo),
                         "ours recorded no ioctl (stderr %r)" % axo["stderr"][:160]):
                continue
        cmp = compare_axes(axv, axo)
        # W855 (DEVIATIONS §G "onu / optic command line"): an unknown option or one without its value is a usage error,
        # rc 2 (the vendor: 255); the message is getopt's, the same on both sides
        may = ("rc",) if name in W855_OPTIC_USAGE else ()
        same = all(eq for k, (eq, _) in cmp.items() if k not in may)
        if not same:
            report_cmp("ours." + name, cmp)
        check("optic.ours.%s" % name, same,
              "OUR optic applet diverges from the vendor on case %r" % name)
        if may:
            check("optic.ours.%s.w855_rc2" % name, axo["rc"] == 2 and axv["rc"] == 255,
                  "ours rc %r vendor %r" % (axo["rc"], axv["rc"]))
    control_bound(a, build, workroot, our)
    control_optnoverb(a, build, workroot, our)


def control_optnoverb(a, build, workroot, our):
    # §G (fix bugs, never copy them): `optic -f <arg>` with NO trailing verb SEGFAULTS the vendor (rc -11). Its second
    # option scan (vendor 0x401c26) consumes -f + its separate arg, then dereferences argv[argc] (NULL) on the next
    # iteration — a NULL-deref crash. No caller reaches it; OUR parse_options bounds i<argc, so we are graceful:
    # "using log file <arg>" + the usage screen, rc 0. We do NOT reproduce the crash, so there is no vendor byte to
    # match; assert OUR graceful behaviour. (W792 §4.3 class; DEVIATIONS §G `#CLONE-DELTA(optic argv bound)`.)
    print("== optic §G -f-no-verb (ours is graceful where the vendor NULL-derefs)")
    to = place_ours(a, build, workroot, "optic_optnoverb", our)
    ax = run_case(to, ["-f", "mylog"])
    check("optic.optnoverb.rc0", ax["rc"] == 0, "did not exit cleanly: rc=%r stderr=%r" % (ax["rc"], ax["stderr"][:120]))
    check("optic.optnoverb.stdout", ax["stdout"].startswith(b"using log file mylog\n") and b"usage: /optic" in ax["stdout"],
          "expected 'using log file' + usage, got %r" % ax["stdout"][:160])


def control_bound(a, build, workroot, our):
    # W792 §4.3 / §G: the vendor's optctl_cli strcats every argv word with NO length check (a ~5,130 B stack overrun).
    # OUR applet bounds the join to the kernel reply buffer (5120). A huge argv must therefore exit CLEANLY (rc 0) with
    # a well-formed, bounded recorded command, where the vendor overruns its stack (undefined — not run here). This is
    # the §G safety property; it is OUR addition, so there is no vendor byte to match.
    print("== optic §G argv bound (ours stays safe where the vendor overruns)")
    to = place_ours(a, build, workroot, "optic_bound", our)
    ax = run_case(to, ["x" * 6000])
    check("optic.bound.rc0", ax["rc"] == 0, "huge argv did not exit cleanly: rc=%r stderr=%r" % (ax["rc"], ax["stderr"][:120]))
    # the recorded CLI command text (text=[...]) must be bounded well under the vendor's 5,160 B frame
    rec = ax["primary"]
    check("optic.bound.recorded", b" optic cli " in rec and len(rec) < 5300,
          "bound did not hold (record len %d): %r" % (len(rec), rec[:120]))


def control_mutant(a, build, workroot, mut):
    # W792 §5.2 M1: a build that drops the CLI join's trailing space MUST diverge from the vendor on the ioctl stream
    # (text=[bosarcg] vs [bosarcg ]). If it matched, the suite would not bite -> BROKEN PROBE.
    print("== optic MUTANT (ours drops the CLI join's trailing space): the suite MUST catch it")
    tv = place_vendor(a, build, workroot, "optic_mut_v")
    tm = place_ours(a, build, workroot, "optic_mut_m", mut)
    axv = run_case(tv, ["bosarcg"])
    axm = run_case(tm, ["bosarcg"])
    cmp = compare_axes(axv, axm)
    report_cmp("mut", cmp)
    check("optic.mutant.caught", not all_equal(cmp),
          "the no-trailing-space mutant did NOT diverge from the vendor -> the suite would not bite")
    check("optic.mutant.on_ioctl_stream", not cmp["primary"][0],
          "the mutant must change the recorded command text (the ioctl-stream axis)")


# ===================================================================================================================
# config_apply (TASKS #589, optic_cal.c): the nine scalar SET ioctls that drive the laser scalar configuration. The
# exec-diff drives the VENDOR optic ELF and ours over the SAME /etc/config/{goi_defaults,goi_config} + /etc/optic files
# and compares the SET PAYLOAD BYTES of the NINE SCALAR SETs (the primary axis, W792 §5.2). goi_range_cfg's
# sat_min/sat_max (+0x1e/+0x1f) are now DECODED (optic_cal.c calc_sat, the VAPD sqrt), so the struct is byte-exact
# against the vendor and is no longer masked (see DIRTY_STRUCTS below).
# ⚠ goi_table_set (req 0x800ac905) is NOT a per-row SET: its 10-byte payload is {u32 type; u16 count; u32 ptr} — an
# OUT-OF-BAND heap pointer to a userspace-computed per-Kelvin table (W792 table decode; see optic_cal.c §TABLE DECODE).
# It therefore CANNOT be byte-compared in-band (the pointer is per-binary): this control drops those lines, and the tables
# themselves are compared by control_config_tables and the controls after it through optic_shim.c, which dereferences `ptr`
# and dumps `count`*rowsize rows on BOTH sides (the gexdump_shim.c pattern).
import re as _re

# the nine SET ioctl request ids (optic_cal.h §3.5) -> a short name
SET_REQS = {
    "8032c901": "goi_cfg", "8028c903": "goi_range_cfg", "8004ca00": "fcsi_cfg", "8036cb00": "mm_cfg",
    "8064cc00": "mpd_cfg", "800bce00": "omu_cfg", "8016cf00": "bosa_rx_cfg", "8022cf02": "bosa_tx_cfg",
    "8010d100": "dcdc_apd_cfg",
}
TABLE_SET_REQ = "800ac905"   # goi_table_set: out-of-band {type,count,ptr} per-Kelvin table (its rows: optic_shim.c)
_REC_RE = _re.compile(r"^\d+ optic req=0x([0-9a-f]+) size=(\d+) len=(\d+)(?: in=([0-9a-f]*))?$")

# TOP of the repo from this file: cases -> vendor_exec_diff -> tools -> omci-utils-ng -> TOP
_TOP = os.path.realpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", ".."))


def _owrt_tree():
    """the openwrt tree whose gpon-stack-config files are OURS here: $VEXD_OWRT, else <outer>/openwrt-build/openwrt, else (a git
    worktree of the outer repo has no gitignored openwrt-build/ — 2026-10-15, W618: this case was a BROKEN PROBE there) the
    main checkout's, found through the common git dir"""
    if os.environ.get("VEXD_OWRT"):
        return os.environ["VEXD_OWRT"]
    here = os.path.join(_TOP, "openwrt-build/openwrt")
    if os.path.isdir(here):
        return here
    try:
        r = subprocess.run(["git", "-C", _TOP, "rev-parse", "--path-format=absolute", "--git-common-dir"],
                           capture_output=True, text=True, timeout=10)
        if r.returncode == 0 and r.stdout.strip():
            return os.path.join(os.path.dirname(r.stdout.strip()), "openwrt-build/openwrt")
    except (OSError, subprocess.SubprocessError):
        pass
    return here


_OWRT = _owrt_tree()
OUR_GOI_DEFAULTS = os.path.join(_OWRT, "package/gpon/gpon-stack-config/files/etc/config/goi_defaults")

# a minimal valid set of the CSV tables config_apply reads (so the vendor's per-Kelvin path has data; we drop its
# goi_table_set from the compare anyway). The header Type lines matter; the rows are a single measured point.
_LASER_CSV = ("# Do not change the Type identifier!;;;\nType=LASER_REF;;;\n# Temp [K]; Ith [mA]; SE [uW/mA]; age [s]\n"
              "305;6.250;121.500;0\n")
_LASER_BASE_CSV = _LASER_CSV.replace("Ith [mA]", "Ith [uA]")
_VAPD_CSV = "# do not change Type;\nType=VAPD_BD;\n# Temp; Vref [V]\n310;41.250\n"
_RSSI_CSV = "# Type;\nType=RSSI_1490_CORR;\n# Temp; factor\n300;1.00\n"
_TEXT_CSV = "# Type;\nType=TEMP_EXT_CORR;\n# nominal; corrected\n290;290\n"

# goi_config variants (DATA: the goi_decode test's vectors — realistic, exercise the sanitizer / previous-slot /
# LosThreshold legacy / signed wires). (name, goi_config text, goi_age).
def _uci(sections):
    out = []
    for name, opts in sections:
        out.append("\nconfig goi '%s'\n" % name)
        for k, v in opts:
            out.append("\toption %s '%s'\n" % (k, v))
    return "".join(out)

_CFG_EMPTY = "".join("config goi %s\n" % s for s in
                     ["global", "ranges", "temperature_tables", "dcdc_apd", "transmitter", "transmit_power",
                      "monitor", "measurement", "omu", "bosa", "fcsi"])
_CFG_CAL = _uci([
    ("global", [("CalibrationTimestamp", "2020-01-02T03:04; OCAL V7.5.1; FW V7.5.3")]),
    ("transmitter", [("P0_0", "181"), ("P1_0", "3511")]),
    ("monitor", [("TiaGain_PL0", "1"), ("MPD_Calibration_PL0", "3"),
                 ("Dcalref0_PL0", "3001"), ("Dcalref1_PL0", "2987"), ("Dcalref0_PL1", "1201"), ("Dcalref1_PL1", "1188"),
                 ("Dcalref0_PL2", "1199"), ("Dcalref1_PL2", "1171"), ("Dref0_PL0", "121"), ("Dref1_PL0", "951"),
                 ("MPDxt_PL0", "1.40625"), ("Imodref_PL0", "27.123456789"),
                 ("Dref0_PL1", "211"), ("Dref1_PL1", "1801"), ("Dref0_PL2", "149"), ("Dref1_PL2", "930")]),
    ("measurement", [("V0K_Tref", "1255"), ("Tscal_ref", "0.4875")]),
    ("bosa", [("LoopMode", "2")])])
# an old OCAL with the LosThreshold legacy (set/clear both ~0 -> LosThreshold used for both), signed wires, sanitizer.
_CFG_LEGACY = ("# c\n" + _uci([
    ("global", [("CalibrationTimestamp", "2015; OCAL V7.0.3")]),
    ("monitor", [("Dcalref0_PL0", "0"), ("Dcalref1_PL0", "3000"), ("Dref0_PL1", "-32768")]),
    ("ranges", [("Overcurrent_Ibias_Thr", "78.5"), ("Overcurrent_Imod_Thr", "95")]),
    ("transmit_power", [("P0_1", "-12"), ("P1_1", "70000")]),
    ("bosa", [("LosThreshold_set", "0.00000001"), ("LosThreshold_clear", "0.0000001"), ("LosThreshold", "0.0005")])]))

# an OLD calibration (Wacke 2026-10-16, r653): Tscal_ref present, V0K_Tref ABSENT -> the vendor sets V0K_Tref 1255 and
# rewrites Tscal_ref = 321/(321/T+55) "%.12lf" (optic @0x404e14..0x404eb4). No earlier case had this combination, so our
# flag-only sanitizer drove his laser from a raw Tscal_ref for a whole release (+27 K on the laser temperature).
def _cfg_tscal(t):
    return _CFG_CAL.replace("\toption V0K_Tref '1255'\n", "").replace("'0.4875'", "'%s'" % t)

CONFIG_APPLY_CASES = [("empty", _CFG_EMPTY, "100"), ("cal", _CFG_CAL, "4242"), ("legacy", _CFG_LEGACY, "7"),
                      ("tscal_old", _cfg_tscal("0.52"), "4242"), ("tscal_old12", _cfg_tscal("0.519876543210"), "4242"),
                      ("tscal_old_int", _cfg_tscal("1"), "4242")]


def place_apply(a, build, workroot, tag, elf):
    t = Tree(a, build, os.path.join(workroot, tag))
    if elf == "vendor":
        t.put_vendor("optic", "optic", inject=True)
    else:
        shutil.copyfile(elf, t.p("optic"))
        os.chmod(t.p("optic"), 0o755)
    for d in ("etc/config", "etc/optic"):
        os.makedirs(t.p(d), exist_ok=True)
    return t


def set_apply_inputs(t, cfg_text, age):
    if not os.path.isfile(OUR_GOI_DEFAULTS):
        broken("our goi_defaults not found: %s" % OUR_GOI_DEFAULTS)
    shutil.copyfile(OUR_GOI_DEFAULTS, t.p("etc/config/goi_defaults"))
    open(t.p("etc/config/goi_config"), "w").write(cfg_text)
    open(t.p("etc/optic/goi_age"), "w").write(age)
    for name, data in (("goi_table_laser_ref.csv", _LASER_CSV), ("goi_table_laser_ref_base.csv", _LASER_BASE_CSV),
                       ("goi_table_vapd_bd.csv", _VAPD_CSV), ("goi_table_rssi1490_corr.csv", _RSSI_CSV),
                       ("goi_table_text_corr.csv", _TEXT_CSV)):
        open(t.p("etc/optic/" + name), "w").write(data)


import json as _json
import subprocess as _sp

GD_HOST = os.path.join(_TOP, "omci-utils-ng", "build", "host", "gd_host")

# the three structs the vendor fills from a NON-goi_config source, so vendor-vs-ours byte parity does NOT hold on them
# (documented, DEVIATIONS §G): mpd_cfg rogue_intraburst (+0x44, vendor leaks uninitialised stack; kernel forces 0),
# bosa_rx_cfg power_threshold_high/low (+0x0e/+0x12, vendor leaks uninitialised stack; omcid owns them), bosa_tx_cfg
# current_threshold_high/low (+0x1e/+0x20, vendor leaks uninitialised stack — here the mpd_cfg it built earlier on the
# same stack, 0x04ce; omcid's startup BOSA get/set owns them; W630 §8 F4; the oracle's optic_check_tx_alarm raises
# alarm 8 while high < the TX current, @0x138a4). ⚠ bosa_tx_cfg was "clean" until 2026-10-13 ONLY because fakedev
# overwrote every _IOW caller buffer with the fixture/zeros, so the residue was always 0 on both sides; fakedev now
# replies only to a READ direction and the leak shows. Everything else matches the vendor byte for byte; the goi_decode
# cross-check below verifies every goi_config-fed field of all nine structs, dirty ones included. ⭐ goi_range_cfg USED to be here ("sat_min/sat_max, undecoded fn_402244 DC/DC float math, send 0"):
# fn_402244 is now DECODED (optic_cal.c calc_sat = the VAPD sqrt -> sat_min/sat_max +0x1e/+0x1f = 111/199 for our
# goi_defaults) and the struct byte-compares EXACT against the vendor, so it is CLEAN now (DEVIATIONS §G row removed).
DIRTY_STRUCTS = {"mpd_cfg", "bosa_rx_cfg", "bosa_tx_cfg"}
_WIDTH = {"u8": 1, "u16": 2, "i16": 2, "u32": 4, "i32": 4, "enum": 4}


def sets_from_log(log):
    """ordered [(name, in_hex)] for the nine scalar SETs (fakedev's non-zero-padded hex); goi_table_set dropped."""
    out = []
    for line in log.decode("latin1").splitlines():
        m = _REC_RE.match(line)
        if not m:
            continue
        req, inhex = m.group(1), (m.group(4) or "")
        if req == TABLE_SET_REQ:
            continue
        name = SET_REQS.get(req)
        if name:
            out.append((name, inhex))
    return out


def setbytes_from_log(blob):
    """{struct_name: raw bytes} from /out/setbytes.log (zero-padded, unambiguous; optic_sim only)."""
    out = {}
    for line in blob.decode("latin1").splitlines():
        parts = line.split()
        if len(parts) != 2:
            continue
        name = SET_REQS.get(parts[0])
        if name:
            out[name] = bytes.fromhex(parts[1])
    return out


def run_apply(t):
    t.reset_out()
    t.set_mode("fixed")
    rc, out, err = run_chroot(t, ["/optic", "config_apply"])
    return rc, out, err, read_bytes(t.p("out/ioctl.log")), read_bytes(t.p("out/setbytes.log"))


def gd_host_fields(cfg, age, tag, workroot):
    """run build/host/gd_host on the SAME inputs and return its fields[] (the proven-exact wire model, W630 §9/§10)."""
    d = os.path.join(workroot, "gd_" + tag)
    os.makedirs(d, exist_ok=True)
    cfgf = os.path.join(d, "goi_config")
    agef = os.path.join(d, "goi_age")
    open(cfgf, "w").write(cfg)
    open(agef, "w").write(age)
    argv = [GD_HOST, "--source", "rootfs", "--cfg", cfgf, "--defaults", OUR_GOI_DEFAULTS, "--age", agef]
    r = _sp.run(argv, capture_output=True)
    if r.returncode != 0:
        broken("gd_host failed (%d): %s" % (r.returncode, r.stderr.decode("latin1")[:200]))
    return _json.loads(r.stdout)["fields"]


def control_config_apply(a, build, workroot, our):
    if not os.path.isfile(GD_HOST):
        broken("gd_host not built: %s" % GD_HOST)
    print("== optic config_apply: SET payloads vs the vendor + the goi_decode wire cross-check (per goi_config variant)")
    tv = place_apply(a, build, workroot, "ca_v", "vendor")
    to = place_apply(a, build, workroot, "ca_o", our)
    for name, cfg, age in CONFIG_APPLY_CASES:
        set_apply_inputs(tv, cfg, age)
        set_apply_inputs(to, cfg, age)
        _rcv, _ov, _ev, lv, _sbv = run_apply(tv)
        _rco, _oo, _eo, lo, sbo = run_apply(to)
        sv = dict(sets_from_log(lv))
        so = dict(sets_from_log(lo))
        ours = setbytes_from_log(sbo)

        # (1) every one of the nine scalar SETs must be issued.
        check("optic.config_apply.%s.all_nine" % name, len(ours) == 9 and set(ours) == set(SET_REQS.values()),
              "ours issued %d/9 scalar SETs: %s" % (len(ours), sorted(ours)))

        # (2) vendor parity on the SIX fully-decoded structs (equal bytes -> equal fakedev hex). The three DIRTY
        #     structs carry the vendor's non-goi_config bytes and are proven by the cross-check below instead.
        clean = [n for n in SET_REQS.values() if n not in DIRTY_STRUCTS]
        bad = [n for n in clean if sv.get(n) != so.get(n)]
        if bad:
            for n in bad:
                print("     %-14s vendor=%s ours=%s" % (n, sv.get(n), so.get(n)))
        check("optic.config_apply.%s.vendor_clean_structs" % name, not bad,
              "clean SET structs diverge from the vendor: %s" % bad)

        # (3) the goi_decode cross-check (W792 §5.2, decode-free witness): every gd_fields[] wire value equals the
        #     byte we laid into its struct. Legacy LosThreshold (optic @0x405d0e) fills set+clear from one key.
        fields = gd_host_fields(cfg, age, name + ("_v" if False else ""), workroot)
        los_legacy = None
        for f in fields:
            w = f.get("wire")
            if f["id"] == "bosa.LosThreshold" and w and w.get("value") is not None:
                los_legacy = w["value"]
        mism = []
        for f in fields:
            w = f.get("wire")
            if not w or w.get("value") is None:
                continue
            st = w["struct"]
            if st not in ours:
                continue
            if los_legacy is not None and f["id"] in ("bosa.LosThreshold_set", "bosa.LosThreshold_clear"):
                continue                                  # the legacy override replaces both; checked separately
            off, width, val = w["offset"], _WIDTH[w["type"]], w["value"]
            exp = (val & ((1 << (8 * width)) - 1)).to_bytes(width, "big")
            got = ours[st][off:off + width]
            if got != exp:
                mism.append((f["id"], st, off, exp.hex(), got.hex()))
        if los_legacy is not None:
            exp = (los_legacy & 0xffff).to_bytes(2, "big")
            rx = ours["bosa_rx_cfg"]
            if rx[0x6:0x8] != exp or rx[0x8:0xa] != exp:
                mism.append(("bosa.LosThreshold(legacy set+clear)", "bosa_rx_cfg", 0x6, exp.hex(),
                             rx[0x6:0x8].hex() + "/" + rx[0x8:0xa].hex()))
        if mism:
            for row in mism[:12]:
                print("     MISMATCH %s %s+0x%x exp=%s got=%s" % row)
        check("optic.config_apply.%s.goi_decode_crosscheck" % name, not mism,
              "%d field(s) diverge from goi_decode's wire model" % len(mism))


# ===================================================================================================================
# config_apply's FOUR per-Kelvin tables + config_save (W792b): the goi_table_set (0x800ac905) / goi_table_get
# (0xc00bc906) payloads carry an OUT-OF-BAND heap pointer, so fakedev.c cannot see the table. A tool-specific shim
# (src/optic/optic_shim.c, the gexdump_shim pattern) DEREFERENCES `ptr` and dumps `count`*rowsize rows to
# /out/tableset.log on BOTH sides (the vendor shim and OUR optic_sim.c dump IDENTICALLY). We compare that log byte
# for byte over a Tref/temp matrix, masking the vendor's uninitialised-heap PAD bytes (§G: WE zero them, don't copy
# the leak). Row/pad layout (W792b): type 3 laser_ref 16-B {T;ith;se;PAD@6..7;age;q;PAD@13..15}; type 4 VAPD 6-B
# {T;vapd;sat;q}; type 5 RSSI 6-B {T;factor;q;PAD@5}; type 6 tcorrext 6-B {nomT;corr;q;PAD@5}.
OUR_OPTIC_DIR = os.path.join(_OWRT, "package/gpon/gpon-stack-config/files/etc/optic")
_SHIM = {}

# laser CSV variants (the matrix's laser axis). None = the shipped goi_table_laser_ref.csv.
_LASER_1 = open(os.path.join(OUR_OPTIC_DIR, "goi_table_laser_ref.csv")).read() if os.path.isdir(OUR_OPTIC_DIR) else ""
_LASER_2 = ("# Do not change the Type identifier!;;;\nType=LASER_REF;;;\n# Temp [K]; Ith [mA]; SE [uW/mA]; age [s]\n"
            "313;7.0;110.0;100\n343;9.25;95.5;200\n")             # Tlow+Tcd(30)=343 measured -> Tc re-derivation fires
_LASER_3 = "Type=LASER_REF;;;\n300;6.0;120.0;0\n350;8.5;100.0;0\n400;11.0;80.0;0\n"   # interpolation between rows
# W835: every Ith / SE cell an exact tie at 3 decimals with an EVEN third digit (x.0625, x.3125, x.5625, x.8125): uClibc's
# %.3f rounds it away from zero, musl's to even — config_save's CSV must keep the vendor's digits (optic_cal_fmt_milli3)
_LASER_TIE = "Type=LASER_REF;;;\n300;7.0625;110.3125;5\n330;8.5625;100.8125;6\n360;10.3125;90.0625;7\n"

# a goi_config overriding the table params (Tci/Tcd, extrap slopes, ExtCorr/ExtNom range, and every calc_sat input).
_CFG_TT = ("config goi temperature_tables\n\toption Tci_Ith_low '77'\n\toption Tci_Ith_high '55'\n"
           "\toption Tci_SE_low '-150'\n\toption Tci_SE_high '-80'\n\toption Tcd_Ith_low '20'\n"
           "\toption Tcd_Ith_high '25'\n\toption Tcd_SE_low '20'\n\toption Tcd_SE_high '25'\n"
           "\toption VAPD_scal_ref_low '0.06'\n\toption VAPD_scal_ref_high '0.03'\n"
           "config goi ranges\n\toption TableTemp_ExtCorr_Min '230'\n\toption TableTemp_ExtCorr_Max '410'\n"
           "\toption TableTemp_ExtNom_Min '210'\n\toption TableTemp_ExtNom_Max '440'\n"
           "\toption VAPD_Min '25'\n\toption VAPD_Max '55'\n"
           "config goi dcdc_apd\n\toption VAPD_offset '2.5'\n\toption VAPD_ext_inductivity '15'\n"
           "\toption VAPD_ext_supply '3.0'\n\toption VAPD_efficiency '60'\n\toption VAPD_current_limit '1.5'\n")

# (name, goi_config text, laser CSV or None=shipped)
TABLE_MATRIX = [
    ("empty",     _CFG_EMPTY, None),
    ("cal",       _CFG_CAL,   None),
    ("legacy",    _CFG_LEGACY, None),
    ("tt",        _CFG_TT,    None),
    ("laser2",    _CFG_EMPTY, _LASER_2),
    ("laser3",    _CFG_EMPTY, _LASER_3),
    ("laser2_tt", _CFG_TT,    _LASER_2),
    ("laser3_tt", _CFG_TT,    _LASER_3),
]

_PADMASK = {3: (6, 7, 13, 14, 15), 4: (), 5: (5,), 6: (5,)}
_ROWSZ = {3: 16, 4: 6, 5: 6, 6: 6}


def optic_shim(a, build, workroot):
    if "p" in _SHIM:
        return _SHIM["p"]
    src = os.path.join(_TOP, "omci-utils-ng", "src", "optic", "optic_shim.c")
    if not os.path.isfile(src):
        broken("optic_shim.c not found at %s" % src)
    gccinc = _sp.run([a.cc, "-print-file-name=include"], capture_output=True, text=True).stdout.strip()
    staging = os.environ.get("STAGING_DIR") or \
        os.path.dirname(os.path.dirname(os.path.dirname(os.path.realpath(a.cc))))
    env = dict(os.environ, STAGING_DIR=staging)
    out = os.path.join(workroot, "build", "libvxdf0_optic.so.1")
    r = _sp.run([a.cc, "-O2", "-fPIC", "-shared", "-nostdlib", "-fno-stack-protector", "-ffreestanding",
                 "-mno-mips16", "-nostdinc", "-isystem", gccinc, "-G0", "-mips32r2", "-EB",
                 "-Wl,-soname,libvxdf0.so.1", "-o", out, src, "-Wl,--no-as-needed", build.libgcc_stub],
                capture_output=True, text=True, env=env)
    if r.returncode or not os.path.isfile(out):
        broken("optic shim build failed: %s" % (r.stderr or r.stdout).strip()[:400])
    _SHIM["p"] = out
    return out


def _tbl_setup(t, cfg_text, laser_csv):
    for d in ("etc/config", "etc/optic", "fix/tblget"):
        os.makedirs(t.p(d), exist_ok=True)
    if not os.path.isfile(OUR_GOI_DEFAULTS):
        broken("our goi_defaults not found: %s" % OUR_GOI_DEFAULTS)
    shutil.copyfile(OUR_GOI_DEFAULTS, t.p("etc/config/goi_defaults"))
    open(t.p("etc/config/goi_config"), "w").write(cfg_text)
    open(t.p("etc/optic/goi_age"), "w").write("0")
    for f in ("goi_table_laser_ref.csv", "goi_table_laser_ref_base.csv", "goi_table_vapd_bd.csv",
              "goi_table_rssi1490_corr.csv", "goi_table_text_corr.csv"):
        src = os.path.join(OUR_OPTIC_DIR, f)
        if os.path.isfile(src):
            shutil.copyfile(src, t.p("etc/optic/" + f))
    if laser_csv is not None:
        open(t.p("etc/optic/goi_table_laser_ref.csv"), "w").write(laser_csv)


def place_tbl_vendor(a, build, workroot, tag, cfg_text, laser_csv):
    t = Tree(a, build, os.path.join(workroot, tag))
    t.put_vendor("optic", "optic", inject=True)
    shutil.copyfile(optic_shim(a, build, workroot), t.p("lib/libvxdf0.so.1"))
    _tbl_setup(t, cfg_text, laser_csv)
    return t


def place_tbl_ours(a, build, workroot, tag, elf, cfg_text, laser_csv):
    t = Tree(a, build, os.path.join(workroot, tag))
    shutil.copyfile(elf, t.p("optic"))
    os.chmod(t.p("optic"), 0o755)
    _tbl_setup(t, cfg_text, laser_csv)
    return t


def _run_mode(t, mode, timeout=60):
    t.reset_out()
    open(t.p("out/tableset.log"), "w").close()      # both sides APPEND to it: a reused tree must not carry a stale table
    t.set_mode("fixed")
    rc, out, err = run_chroot(t, ["/optic", mode], timeout=timeout)
    return rc, out, err, read_bytes(t.p("out/tableset.log"))


def parse_tableset(blob):
    """-> {type:int -> (count, rows_bytes)} for S lines; {"G<type>": (flag,count)} for G lines."""
    out = {}
    for line in blob.decode("latin1").splitlines():
        p = line.split()
        if p and p[0] == "S":
            out[int(p[1])] = (int(p[2]), bytes.fromhex(p[3]) if len(p) > 3 else b"")
        elif p and p[0] == "G":
            out["G%s" % p[1]] = (p[2], p[3])
    return out


def _mask(ty, blob):
    rs = _ROWSZ.get(ty, 6)
    b = bytearray(blob)
    pads = _PADMASK.get(ty, ())
    for i in range(len(b) // rs):
        for off in pads:
            b[i * rs + off] = 0
    return bytes(b)


def _cmp_tables(pv, po):
    bad = []
    for ty in sorted(set(list(pv) + list(po)), key=str):
        if ty not in pv or ty not in po:
            bad.append("%s missing (v=%s o=%s)" % (ty, ty in pv, ty in po)); continue
        if isinstance(ty, str):
            if pv[ty] != po[ty]:
                bad.append("%s: v=%s o=%s" % (ty, pv[ty], po[ty]))
            continue
        cv, bv = pv[ty]; co, bo = po[ty]
        if cv != co or _mask(ty, bv) != _mask(ty, bo):
            nb = sum(1 for i in range(min(len(bv), len(bo))) if _mask(ty, bv)[i:i+1] != _mask(ty, bo)[i:i+1])
            bad.append("type %d count %d/%d, %d byte diffs" % (ty, cv, co, nb))
    return bad


def control_config_tables(a, build, workroot, our):
    print("== optic config_apply TABLES (laser/VAPD/RSSI/tcorrext goi_table_set vs vendor, pad-masked byte-exact)")
    for name, cfg, laser in TABLE_MATRIX:
        tv = place_tbl_vendor(a, build, workroot, "tbv_" + name, cfg, laser)
        to = place_tbl_ours(a, build, workroot, "tbo_" + name, our, cfg, laser)
        _rcv, _ov, _ev, lv = _run_mode(tv, "config_apply")
        _rco, _oo, _eo, lo = _run_mode(to, "config_apply")
        pv, po = parse_tableset(lv), parse_tableset(lo)
        if not (3 in pv and 4 in pv and 5 in pv and 6 in pv):
            broken("optic+shim recorded no tables for config_apply %r (stderr %r)" % (name, _ev[:160]))
        bad = _cmp_tables(pv, po)
        if bad:
            for row in bad[:8]:
                print("     %s" % row)
        check("optic.config_tables.%s" % name, not bad,
              "the per-Kelvin tables diverge from the vendor on %r" % name)


def control_config_save(a, build, workroot, our):
    print("== optic config_save (goi_table_set type 3 + goi_table_laser_ref.csv, byte-exact; goi_age untouched)")
    for name, cfg, laser in [("save_ship", _CFG_EMPTY, None), ("save_2", _CFG_EMPTY, _LASER_2),
                             ("save_tt", _CFG_TT, _LASER_3), ("save_tie", _CFG_EMPTY, _LASER_TIE)]:
        tv = place_tbl_vendor(a, build, workroot, "sv_" + name, cfg, laser)
        to = place_tbl_ours(a, build, workroot, "so_" + name, our, cfg, laser)
        # seed a DISTINGUISHABLE goi_age so "goi_age untouched" is a real assertion (not vacuous)
        open(tv.p("etc/optic/goi_age"), "w").write("777")
        open(to.p("etc/optic/goi_age"), "w").write("777")
        _rcv, _ov, _ev, lv = _run_mode(tv, "config_save")
        _rco, _oo, _eo, lo = _run_mode(to, "config_save")
        pv, po = parse_tableset(lv), parse_tableset(lo)
        if 3 not in pv:
            broken("optic+shim recorded no type-3 table for config_save %r (stderr %r)" % (name, _ev[:160]))
        bad = _cmp_tables(pv, po)
        check("optic.config_save.%s.tableset" % name, not bad, "config_save tables diverge: %s" % bad[:4])
        csv_v = read_bytes(tv.p("etc/optic/goi_table_laser_ref.csv"))
        csv_o = read_bytes(to.p("etc/optic/goi_table_laser_ref.csv"))
        check("optic.config_save.%s.csv" % name, csv_v == csv_o,
              "laser_ref.csv diverges:\n   v=%r\n   o=%r" % (csv_v[:300], csv_o[:300]))
        age_v = read_bytes(tv.p("etc/optic/goi_age"))
        age_o = read_bytes(to.p("etc/optic/goi_age"))
        check("optic.config_save.%s.goi_age_untouched" % name, age_v == age_o == b"777",
              "goi_age changed (v=%r o=%r); the vendor leaves it" % (age_v, age_o))


# RV3: config_save rewrites goi_table_laser_ref.csv on the flash overlay at every 12-hour laser-age event; it REPLACES it
# (io_replace_file: written beside itself, flushed, renamed over), so a reset inside the write leaves the previous file whole.
# The reset: optic_sim.c's /fix/reset_in_write kills the program at the rename — every byte written and flushed, nothing
# replaced yet (the latest a power cut can land and still matter). The CSVs are the save matrix's own, each changed by the
# save (a save that writes back the same bytes could not tell the old file from the new: BROKEN PROBE).
_CSV = "etc/optic/goi_table_laser_ref.csv"
_SAVE_RESET = [("save_2", _CFG_EMPTY, _LASER_2), ("save_tt", _CFG_TT, _LASER_3), ("save_tie", _CFG_EMPTY, _LASER_TIE)]


def _save_reset(a, build, workroot, tag, elf, cfg, laser):
    """-> (rc, old bytes, bytes after, {temp name: bytes}) of one config_save with the reset fixture"""
    t = place_tbl_ours(a, build, workroot, tag, elf, cfg, laser)
    old = read_bytes(t.p(_CSV))
    open(t.p("fix/reset_in_write"), "w").close()
    rc, _o, _e, _l = _run_mode(t, "config_save")
    d = os.path.dirname(t.p(_CSV))
    tmp = {f: read_bytes(os.path.join(d, f)) for f in os.listdir(d) if f.startswith("goi_table_laser_ref.csv.")}
    return rc, old, read_bytes(t.p(_CSV)), tmp


def control_config_save_atomic(a, build, workroot, our):
    print("== optic config_save: a reset inside the laser CSV's write leaves the previous file whole (RV3)")
    for name, cfg, laser in _SAVE_RESET:
        tr = place_tbl_ours(a, build, workroot, "sar_" + name, our, cfg, laser)
        _rc, _o, _e, _l = _run_mode(tr, "config_save")
        new = read_bytes(tr.p(_CSV))
        rc, old, after, tmp = _save_reset(a, build, workroot, "sak_" + name, our, cfg, laser)
        if old == new:
            broken("config_save wrote back the same bytes on %r: the reset could not be told from no write" % name)
        tag = "optic.config_save.reset.%s" % name
        check(tag + ".killed", rc in (-9, 137), "the program was not killed at the rename (rc %r)" % (rc,))
        check(tag + ".old_whole", after == old, "the file after a reset in the write is not the previous one:\n   %r" % after[:300])
        check(tag + ".new_beside", list(tmp.values()) == [new],
              "the new text is not whole beside the file (%d temporary file(s))" % len(tmp))


def control_save_atomic_mutant(a, build, workroot, mut):
    # RV3: mut4 writes the CSV in place (open O_TRUNC, write over: the pre-RV3 code) with the reset inside it — the control
    # above MUST catch it (the file left cut). A pass = BROKEN PROBE.
    print("== optic config_save MUTANT (the laser CSV written in place): a reset in the write MUST be caught")
    for name, cfg, laser in _SAVE_RESET:
        rc, old, after, _tmp = _save_reset(a, build, workroot, "sam_" + name, mut, cfg, laser)
        check("optic.config_save.reset_mutant.%s.caught" % name, after != old and rc in (-9, 137),
              "the in-place mutant left the previous file whole (rc %r): the reset control would not bite" % (rc,))


def control_table_mutant(a, build, workroot, mut):
    # W792b: mut2 is optic_cal with -DOPTIC_MUTANT_TABLE (laser Ith scale 256->255) — a laser-DRIVING perturbation.
    # The table matrix MUST catch it (the type-3 bytes diverge from the vendor). A pass = BROKEN PROBE.
    print("== optic TABLE MUTANT (ours mis-scales the laser Ith): the matrix MUST catch it")
    tv = place_tbl_vendor(a, build, workroot, "tmv", _CFG_EMPTY, None)
    tm = place_tbl_ours(a, build, workroot, "tmm", mut, _CFG_EMPTY, None)
    _r1, _o1, _e1, lv = _run_mode(tv, "config_apply")
    _r2, _o2, _e2, lm = _run_mode(tm, "config_apply")
    bad = _cmp_tables(parse_tableset(lv), parse_tableset(lm))
    caught = any(row.startswith("type 3") for row in bad)
    check("optic.table_mutant.caught", caught,
          "the Ith-mis-scale mutant did NOT change the type-3 table -> the matrix would not bite (diffs=%s)" % bad[:4])


# The legacy Tscal_ref rewrite's TEXT (TASKS #625). The wire check above sees Tscal_ref only through x2048 truncation; the
# vendor also writes its "%.12lf" text back into /etc/config/goi_config, so compare that text, digit for digit, with
# goi_decode's sanitized value over a sweep of realistic old calibrations (1..12 decimals, both sides of every carry).
TSCAL_SWEEP = ["0.52", "0.5", "0.48", "0.4875", "0.519876543210", "0.333333333333", "0.6", "0.75", "0.123", "1", "2.5",
               "0.499999999999", "0.500000000001", "0.45", "0.55", "0.5123", "0.47123456789", "0.512", "0.3",
               "0.987654321098", "0.0001", "10", "0.4",
               # W835: the same doubles outside the old exact model's domain (T <= 0 or below 1e-15, infinite T)
               "-1", "-0.3", "-100", "1e-20", "5e-16", "inf", "-inf", "123456", "1e300", "nan", "-nan", "NaN"]


def control_tscal_text(a, build, workroot):
    print("== optic config_apply: the legacy Tscal_ref rewrite TEXT (vendor's goi_config write-back vs goi_decode)")
    if not os.path.isfile(GD_HOST):
        broken("gd_host not built: %s" % GD_HOST)
    tv = place_apply(a, build, workroot, "ts_v", "vendor")
    bad = []
    for i, t in enumerate(TSCAL_SWEEP):
        cfg = _cfg_tscal(t)
        set_apply_inputs(tv, cfg, "4242")
        run_apply(tv)
        txt = open(tv.p("etc/config/goi_config")).read()
        m = _re.search(r"option\s+'?Tscal_ref'?\s+'?([^'\n]+)'?", txt)     # the vendor writes the key quoted
        vend = m.group(1).strip() if m else None
        f = {x["id"]: x for x in gd_host_fields(cfg, "4242", "ts%d" % i, workroot)}
        ours = f["measurement.Tscal_ref"].get("raw")
        if vend is None or vend != ours:
            bad.append((t, vend if vend is not None else "(no Tscal_ref line: %r)" % txt[-160:], ours))
    for row in bad[:8]:
        print("     T=%s vendor=%s ours=%s" % row)
    check("optic.config_apply.tscal_text_sweep", not bad and len(TSCAL_SWEEP) > 20,
          "%d of %d legacy Tscal_ref rewrites differ from the vendor's text" % (len(bad), len(TSCAL_SWEEP)))


# The legacy APD breakdown-table rebuild (TASKS #625, W796): an OLD calibration carries temperature_tables.Tref +
# VAPD_bd_ref; the vendor sanitizer (optic @0x404cc2..0x404db6 + the CSV writer fn_402818, type 1 = VAPD_BD) then rewrites
# /etc/optic/goi_table_vapd_bd.csv to its header + ONE row "%d;%.3f" ((u16)Tref, (float)VAPD_bd_ref) and, on success, copies
# VAPD_scal_ref into VAPD_scal_ref_low/_high in goi_config. Until 2026-10-17 goi_decode only FLAGGED it, so such a unit's
# type-4 table (the APD bias per Kelvin) was built from the shipped CSV and goi_defaults' slopes, not stock's.
# Three axes per case: the CSV TEXT the vendor leaves on disk vs goi_decode's rebuilt text (digit for digit; an
# unfired step must leave the file untouched on both), the four goi_table_set tables (pad-masked byte-exact), and the
# _low/_high write-back, plus the exit code and the ordered ioctl stream (a failed VAPD load ends config_apply with -15).
# ⚠ Synthetic values only (D12): no unit's calibration is copied here. VEXD_VAPD_DUMP=1 prints each case's vendor CSV,
# stdout/stderr and type-4 rows (a diagnostic; the checks do not depend on it).
_VAPD_MULTI = "# h1;\nType=VAPD_BD;\n# Temp; Vref [V]\n300;40.0\n# mid\n320;41.0\n"
_VAPD_FILES = {
    "ship": None,                                                   # the shipped file (no trailing newline)
    "absent": False,                                                # no file at all: the vendor creates an EMPTY one
    "multi": _VAPD_MULTI,
    "empty": "",
    "notype": "# only comments\n300;40.0\n",
    "wrongtype": "# c\nType=LASER_REF;\n300;40\n",
    "ws_comment": "  # indented\nType=VAPD_BD;\n300;40\n",
    "blank_first": "# c\n\nType=VAPD_BD;\n300;40\n",
    "crlf": "# c\r\nType=VAPD_BD;\r\n# T\r\n300;40\r\n",
    "longline": "# c\nType=VAPD_BD;\n" + "3" * 130 + ";40\n",
    "longcomment": "#" + "x" * 300 + "\nType=VAPD_BD;\n300;40\n",
    "typesuffix": "Type=VAPD_BD_X; # tail\n# after\n300;40\n",
    "eof_after_type": "# c\nType=VAPD_BD;\n# T",
    "frac_t": "Type=VAPD_BD;\n312.7;40.5\n",                   # T is (u16)trunc((float)T) in the vendor loader
    "out_of_range": "Type=VAPD_BD;\n300;40\n500;48\n",          # a row beyond ExtCorr_Max fails the whole load
}


_REQ_RE = _re.compile(r"(?m)^\d+ optic req=0x([0-9a-f]+)")     # every request, the goi_table_set "tbl=" lines included


def _cfg_vapd(tref, bd, scal=None, base=None):
    opts = [(k, v) for k, v in (("Tref", tref), ("VAPD_bd_ref", bd), ("VAPD_scal_ref", scal)) if v is not None]
    return (_CFG_CAL if base is None else base) + _uci([("temperature_tables", opts)])


# (name, goi_config, csv key). Tref: both edges, outside, sign/format corners; VAPD_bd_ref: %.3f ties (k/16), rounding.
VAPD_CASES = [
    ("ship_313",      _cfg_vapd("313", "46.0"), "ship"),
    ("scal",          _cfg_vapd("313", "45.5", "0.05"), "ship"),
    ("scal_absent",   _cfg_vapd("313", "45.5", "0.05"), "absent"),
    ("scal_no_tref",  _cfg_vapd(None, "45.5", "0.05"), "ship"),
    ("tref_only",     _cfg_vapd("313", None, "0.05"), "ship"),
    ("bd_only",       _cfg_vapd(None, "45.5"), "ship"),
    ("tref_0",        _cfg_vapd("0", "40.1"), "ship"),
    ("tref_1000",     _cfg_vapd("1000", "40.1"), "ship"),
    ("tref_1000p",    _cfg_vapd("1000.0001", "40.1"), "ship"),
    ("tref_neg",      _cfg_vapd("-1", "40.1"), "ship"),
    ("tref_negzero",  _cfg_vapd("-0", "40.1"), "ship"),
    ("tref_frac",     _cfg_vapd("312.999", "40.1"), "ship"),
    ("tref_exp",      _cfg_vapd("1e3", "40.1"), "ship"),
    ("tref_text",     _cfg_vapd("abc", "40.1"), "ship"),
    ("tref_inf",      _cfg_vapd("inf", "40.1"), "ship"),
    ("tref_nan",      _cfg_vapd("nan", "40.1"), "ship"),
    ("tref_trail",    _cfg_vapd("330K", "40.1"), "ship"),
    ("tref_hex",      _cfg_vapd("0x139", "40.1"), "ship"),
    ("bd_tie1",       _cfg_vapd("313", "46.0625"), "ship"),
    ("bd_tie2",       _cfg_vapd("313", "46.1875"), "ship"),
    ("bd_tie3",       _cfg_vapd("313", "0.0625"), "ship"),
    ("bd_neg",        _cfg_vapd("313", "-3.5"), "ship"),
    ("bd_negzero",    _cfg_vapd("313", "-0"), "ship"),
    ("bd_negtiny",    _cfg_vapd("313", "-0.0001"), "ship"),
    ("bd_round",      _cfg_vapd("313", "45.6789"), "ship"),
    ("bd_text",       _cfg_vapd("313", "x"), "ship"),
    ("uncal",         _cfg_vapd("313", "44.4", "0.07", base=_CFG_EMPTY), "ship"),
    ("scal_zero",     _cfg_vapd("313", "45.5", "0"), "ship"),            # copied 0 slopes: no extrapolation, short table
    ("scal_text",     _cfg_vapd("313", "45.5", " 0.05 "), "ship"),       # the TEXT is copied verbatim
    ("bd_inf",        _cfg_vapd("313", "inf"), "ship"),
    ("bd_neginf",     _cfg_vapd("313", "-inf"), "ship"),
    ("bd_nan",        _cfg_vapd("313", "nan"), "ship"),
    ("nolegacy_absent", _CFG_CAL, "absent"),                             # no step; a missing file -> the default row
    ("nolegacy_empty",  _CFG_CAL, "empty"),
    ("nolegacy_wrongtype", _CFG_CAL, "wrongtype"),
    ("nolegacy_frac_t", _CFG_CAL, "frac_t"),
    ("nolegacy_out_of_range", _CFG_CAL, "out_of_range"),
] + [("csv_" + k, _cfg_vapd("305", "43.21", "0.06"), k) for k in sorted(_VAPD_FILES) if k not in ("ship",)]

# the %.3f text of (float)VAPD_bd_ref over a sweep: every k/16 in 40..42 (a 3-decimal TIE whenever k is odd), small and
# negative values, and realistic 1..6-decimal voltages
VAPD_BD_SWEEP = (["%g" % (40 + k / 16.0) for k in range(33)] +
                 ["0.0005", "0.0015", "0.0025", "0.03125", "-0.0625", "-46.0625", "1.0005", "2.0005", "99.9995",
                  "12345.678", "123456.789", "1234567.5", "0.1", "0.2", "0.3", "33.3333333", "46.00049", "46.00051",
                  "45.12345", "47.999999", "39.95", "41.05", "52.4", "60.333", "58.0001", "1e1", "4.25e1", "425e-1",
                  "  44.5", "+44.5", "44.5V", ".5", "5.", "0", "-inf", "INFINITY", "nan", "-nan", "1e-40", "-1e-40"])


def _vapd_place(t, cfg, key):
    _tbl_setup(t, cfg, None)
    v = _VAPD_FILES[key]
    f = t.p("etc/optic/goi_table_vapd_bd.csv")
    if v is False:
        os.remove(f)
    elif v is not None:
        open(f, "w", newline="").write(v)
    for n in os.listdir(t.p("etc/optic")):
        if n.startswith("temp_"):
            os.remove(t.p("etc/optic/" + n))


def _find_key(doc, key):
    """the first value of `key` anywhere in a JSON document (None when absent)"""
    if isinstance(doc, dict):
        if key in doc:
            return doc[key]
        doc = list(doc.values())
    if isinstance(doc, list):
        for x in doc:
            r = _find_key(x, key)
            if r is not None:
                return r
    return None


def _gd_vapd(t, cfg, tag, workroot):
    """goi_decode's view of the SAME inputs: (vapd_bd table object, fields by id)"""
    d = os.path.join(workroot, "gdv_" + tag)
    os.makedirs(d, exist_ok=True)
    open(os.path.join(d, "goi_config"), "w").write(cfg)
    open(os.path.join(d, "goi_age"), "w").write("0")
    argv = [GD_HOST, "--source", "rootfs", "--cfg", os.path.join(d, "goi_config"), "--defaults", OUR_GOI_DEFAULTS,
            "--age", os.path.join(d, "goi_age")]
    for k, f in enumerate(("goi_table_laser_ref.csv", "goi_table_laser_ref_base.csv", "goi_table_vapd_bd.csv",
                           "goi_table_rssi1490_corr.csv", "goi_table_text_corr.csv")):
        if os.path.isfile(t.p("etc/optic/" + f)):
            argv += ["--tab", str(k), t.p("etc/optic/" + f)]
    r = _sp.run(argv, capture_output=True)
    if r.returncode != 0:
        broken("gd_host failed (%d): %s" % (r.returncode, r.stderr.decode("latin1")[:200]))
    doc = _json.loads(r.stdout)
    return doc["tables"]["vapd_bd"], {x["id"]: x for x in doc["fields"]}, doc


def _vendor_cfg_opt(t, key):
    txt = open(t.p("etc/config/goi_config")).read()
    sec, out = None, None
    for line in txt.splitlines():
        m = _re.match(r"\s*config\s+'?goi'?\s+'?([^'\s]+)'?", line)
        if m:
            sec = m.group(1)
            continue
        m = _re.match(r"\s*option\s+'?([^'\s]+)'?\s+'([^']*)'", line) or _re.match(r"\s*option\s+(\S+)\s+(\S+)", line)
        if m and "%s.%s" % (sec, m.group(1)) == key:
            out = m.group(2)
    return out


def control_vapd_legacy(a, build, workroot, our):
    print("== optic config_apply: the legacy Tref+VAPD_bd_ref APD table rebuild (CSV text, tables, _low/_high write-back)")
    if not os.path.isfile(GD_HOST):
        broken("gd_host not built: %s" % GD_HOST)
    dump = os.environ.get("VEXD_VAPD_DUMP")
    fired = 0
    for name, cfg, key in VAPD_CASES:
        tv = place_tbl_vendor(a, build, workroot, "vdv_" + name, cfg, None)
        to = place_tbl_ours(a, build, workroot, "vdo_" + name, our, cfg, None)
        _vapd_place(tv, cfg, key)
        _vapd_place(to, cfg, key)
        tab, F, doc = _gd_vapd(to, cfg, name, workroot)           # before the run: ours never writes the file
        before = read_bytes(to.p("etc/optic/goi_table_vapd_bd.csv")) if os.path.isfile(to.p("etc/optic/goi_table_vapd_bd.csv")) else None
        _rcv, ov, ev, lv = _run_mode(tv, "config_apply")
        _rco, _oo, _eo, lo = _run_mode(to, "config_apply")
        lv_ioctl, lo_ioctl = read_bytes(tv.p("out/ioctl.log")), read_bytes(to.p("out/ioctl.log"))
        vf = tv.p("etc/optic/goi_table_vapd_bd.csv")
        vcsv = read_bytes(vf) if os.path.isfile(vf) else None
        after = read_bytes(to.p("etc/optic/goi_table_vapd_bd.csv")) if os.path.isfile(to.p("etc/optic/goi_table_vapd_bd.csv")) else None
        reb = tab.get("rebuilt")
        if dump:
            print("     [%s] vendor rc=%r csv=%r rebuilt=%r" % (name, _rcv, vcsv, reb))
            print("          vendor stdout=%r stderr=%r" % (ov[:400], ev[:200]))
        if reb is not None:
            fired += 1
            ours_csv = reb["text"].encode("latin1")
        else:
            ours_csv = before
        check("optic.vapd_legacy.%s.csv_text" % name, vcsv == ours_csv,
              "vendor leaves %r, goi_decode models %r" % (vcsv, ours_csv))
        check("optic.vapd_legacy.%s.ours_no_write" % name, after == before,
              "OUR config_apply changed goi_table_vapd_bd.csv (%r -> %r): it applies the rebuild in memory" % (before, after))
        check("optic.vapd_legacy.%s.rc" % name, _rcv == _rco, "exit code: vendor %r, ours %r" % (_rcv, _rco))
        why = [m.get("detail") for m in _find_key(doc, "stock_rewrites") or [] if m.get("code") == "legacy_vapd_bd_not_written"]
        check_lines("optic.vapd_legacy.%s.lines" % name, (_rcv, ov, ev), (_rco, _oo, _eo),       # W859
                    vapd_why=why[0] if why else None)
        reqs_v = _REQ_RE.findall(lv_ioctl.decode("latin1"))
        reqs_o = _REQ_RE.findall(lo_ioctl.decode("latin1"))
        check("optic.vapd_legacy.%s.ioctl_order" % name, reqs_v == reqs_o and len(reqs_v) >= 10,
              "ioctl request streams differ: vendor %s, ours %s" % (reqs_v, reqs_o))
        pv, po = parse_tableset(lv), parse_tableset(lo)
        bad = _cmp_tables(pv, po)
        for row in bad[:4]:
            print("     %s" % row)
        if dump and 4 in pv:
            rows = pv[4][1]
            print("          v4 first/mid/last: %s %s %s" % (rows[:12].hex(), rows[600:612].hex(), rows[-12:].hex()))
            if 4 in po:
                rows = po[4][1]
                print("          o4 first/mid/last: %s %s %s" % (rows[:12].hex(), rows[600:612].hex(), rows[-12:].hex()))
        check("optic.vapd_legacy.%s.tables" % name, not bad, "the goi_table_set tables diverge from the vendor")
        for k in ("temperature_tables.VAPD_scal_ref_low", "temperature_tables.VAPD_scal_ref_high"):
            vv = _vendor_cfg_opt(tv, k)
            f = F.get(k) or {}
            ovv = f.get("raw") if f.get("from") == "calibration" else None
            check("optic.vapd_legacy.%s.%s" % (name, k.split(".")[1]), vv == ovv,
                  "vendor goi_config %s=%r, goi_decode %r" % (k, vv, ovv))
    check("optic.vapd_legacy.fired", fired >= 20, "only %d case(s) fired the rebuild in goi_decode" % fired)

    print("== optic config_apply: the rebuilt row's %.3f text over a VAPD_bd_ref sweep (vendor uClibc printf vs ours)")
    tv = place_tbl_vendor(a, build, workroot, "vds_v", _CFG_CAL, None)
    to = place_tbl_ours(a, build, workroot, "vds_o", our, _CFG_CAL, None)
    bad = []
    for i, bd in enumerate(VAPD_BD_SWEEP):
        cfg = _cfg_vapd("313", bd)
        _vapd_place(tv, cfg, "ship")
        _vapd_place(to, cfg, "ship")
        _run_mode(tv, "config_apply")
        vtxt = read_bytes(tv.p("etc/optic/goi_table_vapd_bd.csv"))
        tab, _F, _d = _gd_vapd(to, cfg, "s%d" % i, workroot)
        reb = tab.get("rebuilt")
        otxt = reb["text"].encode("latin1") if reb else None
        if vtxt != otxt:
            bad.append((bd, vtxt[-24:], otxt[-24:] if otxt else None))
    for row in bad[:10]:
        print("     bd=%r vendor=%r ours=%r" % row)
    check("optic.vapd_legacy.bd_text_sweep", not bad and len(VAPD_BD_SWEEP) > 60,
          "%d of %d rebuilt rows differ from the vendor's text" % (len(bad), len(VAPD_BD_SWEEP)))


# The per-Kelvin table LOADERS on a malformed CSV (TASKS #628). Every image ships the four CSVs, so these shapes are not
# seen on a unit — but the laser table (type 3) DRIVES the laser, and stock's loader (fn_4039c8 / fn_402af0 / fn_402d8c,
# W796 §2.4-§2.8) has its own rules for a file that is missing, empty, of another Type, holds a too-long line or a row
# outside the table's span. One case = one table's CSV replaced (the other three stay the shipped files); the axes are the
# exit code, the ordered ioctl request stream and the four goi_table_set tables (pad-masked byte-exact).
# ⚠ Synthetic values only (D12). VEXD_TBL_DUMP=1 prints each case's vendor rc / stdout / stderr and the table summary.
_TL_TABLES = {
    # key: (csv file, goi_table_set type, Type= name, a valid row at T, a second valid row at T)
    "laser": ("goi_table_laser_ref.csv", 3, "LASER_REF", "%d;7.0;110.0;5", "%d;9.5;95.0;7"),
    "rssi":  ("goi_table_rssi1490_corr.csv", 5, "RSSI_1490_CORR", "%d;1.25", "%d;0.75"),
    "tcorr": ("goi_table_text_corr.csv", 6, "TEMP_EXT_CORR", "%d;%d", "%d;%d"),
    "vapd":  ("goi_table_vapd_bd.csv", 4, "VAPD_BD", "%d;44.0", "%d;46.5"),
}


def _tl_row(key, which, t):
    fmt = _TL_TABLES[key][3 if which == 0 else 4]
    if key == "tcorr":
        return fmt % (t, t + (3 if which == 0 else -2))
    return fmt % t


def _tl_shapes(key):
    """{shape: CSV text | False (no file)} for one table; rows inside both default spans unless the shape says otherwise"""
    ty = _TL_TABLES[key][2]
    hdr = "# do not change Type;\nType=%s;\n# columns\n" % ty
    r1, r2 = _tl_row(key, 0, 300), _tl_row(key, 1, 340)
    return {
        "absent":        False,
        "empty":         "",
        "comments_only": "# only a comment\n",
        "header_only":   hdr,
        "wrongtype":     "# c\nType=OTHER_TABLE;\n%s\n" % r1,
        "notype":        "# c\n%s\n%s\n" % (r1, r2),
        "rows_before_type": "%s\nType=%s;\n%s\n" % (r1, ty, r2),
        "typesuffix":    "Type=%s_X;\n%s\n" % (ty, r1),
        "blank_line":    hdr + r1 + "\n\n" + r2 + "\n",
        "crlf":          (hdr + r1 + "\n" + r2 + "\n").replace("\n", "\r\n"),
        "longline":      hdr + r1 + "\n" + "3" * 130 + ";1\n" + r2 + "\n",
        "longcomment":   "#" + "x" * 300 + "\n" + hdr + r1 + "\n",
        "long_row_comment": hdr + r1 + " #" + "y" * 140 + "\n" + r2 + "\n",
        "single":        hdr + r1 + "\n",
        "two":           hdr + r1 + "\n" + r2 + "\n",
        "unsorted":      hdr + r2 + "\n" + r1 + "\n",
        "duplicate":     hdr + r1 + "\n" + _tl_row(key, 1, 300) + "\n",
        "frac_t":        hdr + _tl_row(key, 0, 300).replace("300", "312.7", 1) + "\n",
        "edges":         hdr + _tl_row(key, 0, 223) + "\n" + _tl_row(key, 1, 423) + "\n",
        "below_range":   hdr + _tl_row(key, 0, 150) + "\n",
        "above_range":   hdr + _tl_row(key, 0, 500) + "\n",
        "mixed_range":   hdr + r1 + "\n" + _tl_row(key, 1, 500) + "\n",
        "negative_t":    hdr + _tl_row(key, 0, 300).replace("300", "-5", 1) + "\n" + r2 + "\n",
        "text_t":        hdr + "abc;1\n" + r1 + "\n",
        "short_row":     hdr + "300\n" + r2 + "\n",
        "no_newline":    hdr + r1,
    }


def _tl_cases():
    """(name, {table key: CSV text | False}, goi_config text)"""
    out = []
    for key in ("laser", "rssi", "tcorr", "vapd"):
        for shape, text in sorted(_tl_shapes(key).items()):
            out.append(("%s.%s" % (key, shape), {key: text}, _CFG_EMPTY))
    hdr = dict((k, "Type=%s;\n" % v[2]) for k, v in _TL_TABLES.items())
    one = lambda key, text, cfg=_CFG_EMPTY: {key: hdr[key] + text}
    extra = [
        # the value rules: rssi factors at / beyond (0.1, 10), tcorr's corrected T truncated (and negative), a laser age < 0
        ("rssi.factor_bounds", one("rssi", "300;0.1\n310;10\n320;0.05\n330;9.99\n340;0.1000001\n"), _CFG_EMPTY),
        ("tcorr.frac_corr", one("tcorr", "300;290.7\n310;311.99\n"), _CFG_EMPTY),
        ("tcorr.neg_corr", one("tcorr", "300;-5\n310;70000.5\n320;-0.5\n"), _CFG_EMPTY),
        ("laser.neg_age", one("laser", "300;7.0;110.0;-5\n310;7.5;105.0;5e9\n320;8.0;100.0;-0.5\n"), _CFG_EMPTY),
        ("laser.zero_ith", one("laser", "300;0;110.0;0\n330;9.0;95.0;0\n"), _CFG_EMPTY),
        # sscanf's literal ';' (a blank before it ends the conversion), fgets(128) chunks and the 127-character stop
        ("rssi.space_before_sep", one("rssi", "300 ;1.25\n340; 0.75\n"), _CFG_EMPTY),
        ("rssi.len125", one("rssi", "300;1.25" + " " * 117 + "\n340;0.75\n"), _CFG_EMPTY),
        ("rssi.len126", one("rssi", "300;1.25" + " " * 118 + "\n340;0.75\n"), _CFG_EMPTY),
        ("rssi.chunk_row", one("rssi", "300;1.25 #" + "y" * 117 + "340;0.75\n350;1.5\n"), _CFG_EMPTY),
        ("rssi.num_forms", one("rssi", "300;.5\n301;5.\n302;+1.5\n303;1.5e0\n304;2e\n305;0x1p-1\n306;inf\n307;  1.25\n"
                                         "308;1,5\n309;1.5x\n3.1e2;1.25\n311;2E+0\n312;-1.5\n313;0.75;9\n 314 ;1\n"
                                         "315;1e-1\n316;9.9999999\n317;nan\n318;INF\n319;1.5e\n320;.\n321;-.5e1\n"), _CFG_EMPTY),
        ("rssi.one_char_tail", one("rssi", "300;1.25\n5"), _CFG_EMPTY),
        ("rssi.hash_at_1", one("rssi", "3#00;1.25\n340;0.75\n"), _CFG_EMPTY),
        # stock's interpolation stops when the next measured row is the span's LAST temperature (fn_402dc8)
        ("laser.interp_to_max", one("laser", "300;7.0;110.0;0\n350;9.0;95.0;0\n423;12.0;80.0;0\n"), _CFG_EMPTY),
        ("vapd.interp_to_max", one("vapd", "300;44.0\n350;45.0\n423;47.0\n"), _CFG_EMPTY),
        ("laser.at_max", one("laser", "423;12.0;80.0;0\n"), _CFG_EMPTY),
        ("laser.at_min", one("laser", "223;5.0;130.0;0\n"), _CFG_EMPTY),
        # the laser's Tci / Tcd parameters: a zero one means no table; Tcd is a u8
        ("laser.tcd_zero", {}, _CFG_EMPTY + "config goi temperature_tables\n\toption Tcd_SE_high '0'\n"),
        ("laser.tci_zero", {}, _CFG_EMPTY + "config goi temperature_tables\n\toption Tci_Ith_low '0'\n"),
        ("laser.tcd_u8", one("laser", "300;7.0;110.0;0\n344;9.0;95.0;0\n"),
         _CFG_EMPTY + "config goi temperature_tables\n\toption Tcd_Ith_low '300'\n"),
        # default rows under other goi_config texts and together (stock reads an uninitialised heap byte there: W796 §2.5)
        ("laser.empty_cal", {"laser": ""}, _CFG_CAL),
        ("laser.empty_tt", {"laser": ""}, _CFG_TT),
        ("laser.empty_legacy", {"laser": ""}, _CFG_LEGACY),
        ("all.empty", {"laser": "", "vapd": "", "rssi": "", "tcorr": ""}, _CFG_EMPTY),
        ("all.absent", {"laser": False, "vapd": False, "rssi": False, "tcorr": False}, _CFG_CAL),
        ("tcorr.empty_cal", {"tcorr": ""}, _CFG_CAL),
        ("combo.lwrong_vempty", {"laser": "Type=OTHER;\n300;1;1;1\n", "vapd": ""}, _CFG_EMPTY),
        ("combo.lempty_vwrong", {"laser": "", "vapd": "Type=OTHER;\n300;40\n"}, _CFG_EMPTY),
        ("combo.llong_vabsent", {"laser": "#" + "x" * 300 + "\n", "vapd": False}, _CFG_TT),
        ("combo.lrange_vempty", {"laser": "Type=LASER_REF;\n500;1;1;1\n", "vapd": ""}, _CFG_EMPTY),
        ("combo.lzero_vempty", {"laser": "Type=LASER_REF;\n300;0;110;0\n330;9;95;0\n", "vapd": ""}, _CFG_EMPTY),
        ("combo.lempty_vempty_cal", {"laser": "", "vapd": ""}, _CFG_CAL),
        ("combo.lempty_vempty_tt", {"laser": "", "vapd": ""}, _CFG_TT),
        ("combo.lempty_vempty_leg", {"laser": "", "vapd": ""}, _CFG_LEGACY),
        ("combo.lempty_vlegacy", {"laser": ""}, _cfg_vapd("313", "46.0")),
        ("combo.l2_vempty", {"laser": "Type=LASER_REF;\n300;7;110;0\n340;9;95;0\n", "vapd": ""}, _CFG_EMPTY),
        ("combo.l4_vempty", {"laser": "Type=LASER_REF;\n300;7;110;0\n320;8;100;0\n340;9;95;0\n360;10;90;0\n",
                             "vapd": ""}, _CFG_EMPTY),
        ("combo.l2range_vempty", {"laser": "Type=LASER_REF;\n300;7;110;0\n500;9;95;0\n", "vapd": ""}, _CFG_EMPTY),
        ("combo.lbefore_vempty", {"laser": "300;7;110;0\nType=OTHER;\n", "vapd": ""}, _CFG_EMPTY),
        ("combo.lshort_vempty", {"laser": "Type=LASER_REF;\n300\n", "vapd": ""}, _CFG_EMPTY),
        ("combo.lbelow_vempty", {"laser": "Type=LASER_REF;\n100;7;110;0\n", "vapd": ""}, _CFG_EMPTY),
        ("combo.lok_vrange", {"vapd": "Type=VAPD_BD;\n500;40\n"}, _CFG_EMPTY),
        ("combo.lempty_rempty_tempty", {"laser": "", "rssi": "", "tcorr": ""}, _CFG_EMPTY),
        ("combo.lzero_short_vempty", {"laser": "Type=LASER_REF;\n300;0;110;0\n310;9;95;0\n", "vapd": ""}, _CFG_EMPTY),
        ("combo.lzero_wide_vempty", {"laser": "Type=LASER_REF;\n300;0;110;0\n330;9;95;0\n", "vapd": ""},
         _CFG_EMPTY + "config goi ranges\n\toption TableTemp_ExtCorr_Min '224'\n"),
        ("combo.lempty_vempty_even", {"laser": "", "vapd": ""},
         _CFG_EMPTY + "config goi ranges\n\toption TableTemp_ExtCorr_Min '224'\n"),
        ("combo.lempty_vlegacy_empty", {"laser": "", "vapd": ""}, _cfg_vapd("313", "46.0", "0.05")),
    ]
    return out + extra


TABLE_LOADER_CASES = _tl_cases()

# DEVIATIONS §G `#CLONE-DELTA(optic default row)`: stock never writes the default row's valid byte (fn_4039c8), so a VAPD
# default row (no usable VAPD CSV) is valid only by heap accident. The byte is then a byte of the FREED laser table
# (measured: count 0 when the laser load failed or defaulted, count 1 — the default row alone — when the span's row count
# is even); with a healthy laser and the default 223..423 span it reads 1 (extrapolated), the arm W796 fixed and ours
# always takes. For these cases: every other table, the exit code and the ioctl order byte-exact; type 4 = OUR documented
# arm (default row q2 + the extrapolated span, q4) and the vendor's still one of the measured heap arms (count 0 or 1) —
# a vendor that ever extrapolates here makes this ledger row stale.
_TL_HEAP_DEV = {"all.empty", "all.absent", "combo.lwrong_vempty", "combo.lempty_vwrong", "combo.llong_vabsent",
                "combo.lrange_vempty", "combo.lempty_vempty_cal", "combo.lempty_vempty_tt", "combo.lempty_vempty_leg",
                "combo.l2range_vempty", "combo.lshort_vempty", "combo.lbelow_vempty", "combo.lzero_wide_vempty",
                "combo.lempty_vempty_even"}


def _tl_place(t, files, cfg):
    _tbl_setup(t, cfg, None)
    for key, text in files.items():
        f = t.p("etc/optic/" + _TL_TABLES[key][0])
        if text is False:
            if os.path.exists(f):
                os.remove(f)
        else:
            open(f, "w", newline="").write(text)
    for n in os.listdir(t.p("etc/optic")):
        if n.startswith("temp_"):
            os.remove(t.p("etc/optic/" + n))


def _tl_summary(p):
    out = []
    for ty in (3, 4, 5, 6):
        if ty not in p:
            out.append("%d:-" % ty)
            continue
        c, rows = p[ty]
        rs = _ROWSZ[ty]
        qoff = {3: 12, 4: 5, 5: 4, 6: 4}[ty]
        qs = {}
        for i in range(len(rows) // rs):
            q = rows[i * rs + qoff]
            qs[q] = qs.get(q, 0) + 1
        out.append("%d:n%d q%s" % (ty, c, ",".join("%d*%d" % kv for kv in sorted(qs.items()))))
    return " ".join(out)


def control_table_loaders(a, build, workroot, our):
    print("== optic config_apply: the table LOADERS on missing / empty / wrong-Type / long-line / out-of-range CSVs (#628)")
    dump = os.environ.get("VEXD_TBL_DUMP")
    tv = place_tbl_vendor(a, build, workroot, "tlv", _CFG_EMPTY, None)
    to = place_tbl_ours(a, build, workroot, "tlo", our, _CFG_EMPTY, None)
    for name, files, cfg in TABLE_LOADER_CASES:
        _tl_place(tv, files, cfg)
        _tl_place(to, files, cfg)
        rcv, ov, ev, lv = _run_mode(tv, "config_apply")
        rco, oo, eo, lo = _run_mode(to, "config_apply")
        iv, io_ = read_bytes(tv.p("out/ioctl.log")), read_bytes(to.p("out/ioctl.log"))
        pv, po = parse_tableset(lv), parse_tableset(lo)
        if not pv:
            broken("optic+shim recorded no goi_table_set for table-loader case %r (stderr %r)" % (name, ev[:160]))
        if dump:
            print("     [%s] vendor rc=%r %s | ours rc=%r %s" % (name, rcv, _tl_summary(pv), rco, _tl_summary(po)))
            print("          vendor stdout=%r stderr=%r" % (ov[-300:], ev[-200:]))
            print("          ours   stdout=%r stderr=%r" % (oo[-300:], eo[-200:]))
        check("optic.table_loader.%s.rc" % name, rcv == rco, "exit code: vendor %r, ours %r" % (rcv, rco))
        # W859: the lines too; on a heap-arm row (#CLONE-DELTA(optic default row)) the vendor's VAPD default row may be the
        # unset one, and its builder then says so — ours takes the documented extrapolated arm and does not
        evh = ev.replace(b"no vapd values for inter/extrapolation defined\n", b"", 1) if name in _TL_HEAP_DEV else ev
        check_lines("optic.table_loader.%s.lines" % name, (rcv, ov, evh), (rco, oo, eo))
        reqs_v = _REQ_RE.findall(iv.decode("latin1"))
        reqs_o = _REQ_RE.findall(io_.decode("latin1"))
        check("optic.table_loader.%s.ioctl_order" % name, reqs_v == reqs_o and len(reqs_v) >= 9,
              "ioctl request streams differ: vendor %s, ours %s" % (reqs_v, reqs_o))
        bad = _cmp_tables(pv, po)
        for row in bad[:4]:
            print("     %s" % row)
        if dump and bad:
            for ty in (3, 4, 5, 6):
                if ty in pv and ty in po:
                    rs = _ROWSZ[ty]
                    mv, mo = _mask(ty, pv[ty][1]), _mask(ty, po[ty][1])
                    for i in range(0, min(len(mv), len(mo)), rs):
                        if mv[i:i + rs] != mo[i:i + rs]:
                            print("          type %d first diff row: vendor %s ours %s" % (ty, mv[i:i + rs].hex(), mo[i:i + rs].hex()))
                            break
        if name in _TL_HEAP_DEV:
            bad = [b for b in _cmp_tables(dict((k, v) for k, v in pv.items() if k != 4),
                                          dict((k, v) for k, v in po.items() if k != 4))]
            check("optic.table_loader.%s.tables_but_vapd" % name, not bad and 4 in po,
                  "tables other than type 4 diverge (or ours sent no type 4): %s" % bad[:4])
            qo = [po[4][1][i * 6 + 5] for i in range(po[4][0])] if 4 in po else []
            check("optic.table_loader.%s.vapd_default_arm" % name,
                  4 in pv and pv[4][0] in (0, 1) and len(qo) > 1 and qo.count(2) == 1 and qo.count(4) == len(qo) - 1,
                  "expected vendor type 4 count 0/1 (heap arm) and ours the extrapolated default (vendor %s | ours %s)"
                  % (_tl_summary(pv), _tl_summary(po)))
            continue
        check("optic.table_loader.%s.tables" % name, not bad,
              "the goi_table_set tables diverge from the vendor (vendor %s | ours %s)" % (_tl_summary(pv), _tl_summary(po)))
    check("optic.table_loader.matrix", len(TABLE_LOADER_CASES) > 130, "only %d cases" % len(TABLE_LOADER_CASES))


# The table SPANS and the steps' own gates (TASKS #631, W796 §2.10): config_apply reads ranges.TableTemp_ExtCorr_Min/Max
# (laser, VAPD, RSSI) and _ExtNom_Min/Max (text_corr) per step and SKIPS the step when either is < 0 (__ltdf2) or > 1000
# (__gtdf2); the laser and VAPD steps round() the span, RSSI and text_corr truncate it; the VAPD step also needs
# dcdc_apd.VAPD_enable != 0 (__eqdf2). Axes: exit code, the ordered ioctl request stream, the six clean SET structs, the
# four goi_table_set tables pad-masked byte-exact — a table the vendor does not send must not be sent (an all-skipped
# config_apply sends none). ⚠ Synthetic values only (D12). VEXD_TBL_DUMP=1 prints each case's summary.
def _cfg_ranges(**opts):
    sec = {"cmin": "TableTemp_ExtCorr_Min", "cmax": "TableTemp_ExtCorr_Max", "nmin": "TableTemp_ExtNom_Min",
           "nmax": "TableTemp_ExtNom_Max"}
    rng = [(sec[k], v) for k, v in sorted(opts.items()) if k in sec]
    dc = [("VAPD_enable", opts["en"])] if "en" in opts else []
    return _CFG_EMPTY + (_uci([("ranges", rng)]) if rng else "") + (_uci([("dcdc_apd", dc)]) if dc else "")


_TR_VOUT = {"vapd": "Type=VAPD_BD;\n300;44\n500;46\n"}            # a VAPD row past 423: a run VAPD step ends with -15
TABLE_RANGE_CASES = [
    # ExtCorr outside 0..1000: the laser, VAPD and RSSI steps are skipped (text_corr still runs)
    ("corr.min_neg1",      _cfg_ranges(cmin="-1"), {}),
    ("corr.min_neg_small", _cfg_ranges(cmin="-0.4"), {}),
    ("corr.min_negtiny",   _cfg_ranges(cmin="-1e-300"), {}),
    ("corr.min_negzero",   _cfg_ranges(cmin="-0"), {}),
    ("corr.min_zero",      _cfg_ranges(cmin="0"), {}),
    ("corr.min_over",      _cfg_ranges(cmin="1000.5"), {}),
    ("corr.min_1000",      _cfg_ranges(cmin="1000", cmax="1000"), {}),
    ("corr.max_over",      _cfg_ranges(cmax="1000.0001"), {}),
    ("corr.max_1000",      _cfg_ranges(cmax="1000"), {}),
    ("corr.max_neg",       _cfg_ranges(cmax="-5"), {}),
    ("corr.both_out",      _cfg_ranges(cmin="-5", cmax="5000"), {}),
    ("corr.min_inf",       _cfg_ranges(cmin="inf"), {}),
    ("corr.min_neginf",    _cfg_ranges(cmin="-inf"), {}),
    ("corr.max_inf",       _cfg_ranges(cmax="inf"), {}),
    ("corr.min_nan",       _cfg_ranges(cmin="nan"), {}),
    ("corr.min_text",      _cfg_ranges(cmin="abc"), {}),
    ("corr.min_hex",       _cfg_ranges(cmin="0xe0"), {}),
    ("corr.min_trail",     _cfg_ranges(cmin="230K"), {}),
    # in range, but the steps convert differently: round() for laser / VAPD, truncation for RSSI
    ("corr.frac_half",     _cfg_ranges(cmin="222.5", cmax="423.5"), {}),
    ("corr.frac_low",      _cfg_ranges(cmin="223.4", cmax="422.6"), {}),
    ("corr.frac_high",     _cfg_ranges(cmin="222.7", cmax="423.2"), {}),
    ("corr.max_999_5",     _cfg_ranges(cmax="999.5"), {}),
    ("corr.max_1000_frac", _cfg_ranges(cmax="999.9999"), {}),
    # equal / swapped / narrow spans
    ("corr.eq_313",        _cfg_ranges(cmin="313", cmax="313"), {}),
    ("corr.eq_300",        _cfg_ranges(cmin="300", cmax="300"),
     {"laser": "Type=LASER_REF;\n300;7;110;0\n", "vapd": "Type=VAPD_BD;\n300;44\n"}),
    ("corr.zero_zero",     _cfg_ranges(cmin="0", cmax="0"), {}),
    ("corr.swap",          _cfg_ranges(cmin="423", cmax="223"), {}),
    ("corr.swap_adj",      _cfg_ranges(cmin="301", cmax="300"), {}),
    ("corr.swap_adj_empty", _cfg_ranges(cmin="301", cmax="300"),
     {"laser": "", "vapd": "", "rssi": ""}),
    ("corr.swap_half",     _cfg_ranges(cmin="300.4", cmax="299.6"), {}),
    # ExtNom outside 0..1000: only the text_corr step is skipped
    ("nom.min_neg1",       _cfg_ranges(nmin="-1"), {}),
    ("nom.min_negzero",    _cfg_ranges(nmin="-0"), {}),
    ("nom.max_over",       _cfg_ranges(nmax="1001"), {}),
    ("nom.max_1000",       _cfg_ranges(nmax="1000"), {}),
    ("nom.min_nan",        _cfg_ranges(nmin="nan"), {}),
    ("nom.max_inf",        _cfg_ranges(nmax="inf"), {}),
    ("nom.frac",           _cfg_ranges(nmin="199.7", nmax="450.9"), {}),
    ("nom.eq_290",         _cfg_ranges(nmin="290", nmax="290"), {}),
    ("nom.swap",           _cfg_ranges(nmin="450", nmax="200"), {}),
    ("nom.swap_adj",       _cfg_ranges(nmin="291", nmax="290"), {}),
    # both spans out: no table at all
    ("all.out",            _cfg_ranges(cmin="-1", nmax="2000"), {}),
    # VAPD_enable == 0 skips the VAPD step only
    ("en.zero",            _cfg_ranges(en="0"), {}),
    ("en.negzero",         _cfg_ranges(en="-0"), {}),
    ("en.zero_frac",       _cfg_ranges(en="0.000"), {}),
    ("en.text",            _cfg_ranges(en="abc"), {}),
    ("en.tiny",            _cfg_ranges(en="1e-300"), {}),
    ("en.nan",             _cfg_ranges(en="nan"), {}),
    ("en.two",             _cfg_ranges(en="2"), {}),
    ("en.neg",             _cfg_ranges(en="-1"), {}),
    # a skipped step never reads its CSV: an out-of-range row there no longer ends config_apply
    ("skip.corr_vout",     _cfg_ranges(cmin="-1"), _TR_VOUT),
    ("skip.corr_rout",     _cfg_ranges(cmax="1001"), {"rssi": "Type=RSSI_1490_CORR;\n500;1.5\n"}),
    ("skip.nom_tout",      _cfg_ranges(nmin="-1"), {"tcorr": "Type=TEMP_EXT_CORR;\n100;101\n"}),
    ("skip.en0_vout",      _cfg_ranges(en="0"), _TR_VOUT),
    ("skip.en0_rout",      _cfg_ranges(en="0"), {"rssi": "Type=RSSI_1490_CORR;\n500;1.5\n"}),
    ("skip.corr_out_rssi_absent", _cfg_ranges(cmin="-1"), {"rssi": False, "laser": False, "vapd": False}),
    # Min > Max reaching the RSSI step (VAPD off): the RSSI load fails too
    ("swap.en0",           _cfg_ranges(cmin="423", cmax="223", en="0"), {}),
    ("swap.en0_empty",     _cfg_ranges(cmin="301", cmax="300", en="0"), {"rssi": ""}),
    # VAPD's own gates after its loader: tmin == 0 / tmin == tmax send nothing and return the loader's result
    ("vgate.zero_scal0",   _cfg_ranges(cmin="0") + _uci([("temperature_tables", [("VAPD_scal_ref_low", "0")])]), {}),
    ("vgate.eq_scal0",     _cfg_ranges(cmin="313", cmax="313", en="1") +
     _uci([("temperature_tables", [("VAPD_scal_ref_high", "0")])]), {"rssi": "Type=RSSI_1490_CORR;\n313;1.5\n"}),
    ("vgate.zero_row0",    _cfg_ranges(cmin="0"), {"vapd": "Type=VAPD_BD;\n0;44\n300;45\n"}),
    ("vgate.eq_ok",        _cfg_ranges(cmin="313", cmax="313"), {"rssi": "Type=RSSI_1490_CORR;\n313;1.5\n"}),
    ("vgate.one_k_up",     _cfg_ranges(cmin="313", cmax="314"), {"rssi": "Type=RSSI_1490_CORR;\n313;1.5\n"}),
    ("vgate.zero_scal0_empty", _cfg_ranges(cmin="0") + _uci([("temperature_tables", [("VAPD_scal_ref_low", "0")])]),
     {"vapd": ""}),
    # strtod's inf / nan through __fixdfsi (the laser's Tci, s16) and __fixunsdfsi (Tcd, u8): the sign of a NaN decides
    ("conv.tci_inf",       _CFG_EMPTY + _uci([("temperature_tables", [("Tci_Ith_low", "inf")])]), {}),
    ("conv.tci_neginf",    _CFG_EMPTY + _uci([("temperature_tables", [("Tci_Ith_low", "-inf")])]), {}),
    ("conv.tci_nan",       _CFG_EMPTY + _uci([("temperature_tables", [("Tci_SE_high", "nan")])]), {}),
    ("conv.tci_negnan",    _CFG_EMPTY + _uci([("temperature_tables", [("Tci_SE_high", "-nan")])]), {}),
    ("conv.tcd_nan",       _CFG_EMPTY + _uci([("temperature_tables", [("Tcd_Ith_low", "nan")])]),
     {"laser": "Type=LASER_REF;\n300;7.0;110.0;0\n555;9.0;95.0;0\n"}),
    ("conv.set_inf",       _CFG_EMPTY + _uci([("ranges", [("Ibias_Max", "Infinity"), ("Imod_Max", "-INF"),
                                                         ("TableTemp_IntCorr_Min", "nan"), ("TableTemp_IntNom_Max", "-nan")])]), {}),
    # NaN as Max: stock's span becomes ..65535 and it never returns (DEVIATIONS §G `#CLONE-DELTA(optic NaN span)`)
    ("hang.corr_max_nan",  _cfg_ranges(cmax="nan"), {}),
    ("hang.nom_max_nan",   _cfg_ranges(nmax="nan"), {}),
    # W835 (TASKS #606): the CLI's numbers are doubles. A decimal just below a dyadic boundary (10^-22 under it) is read by
    # strtod as the boundary itself, so the wire takes the next integer where exact rational arithmetic would not. Only keys
    # of a CLEAN struct discriminate here (the R / RS keys, LosThreshold and the int16 sanitizer's monitor.* keys all land
    # in DIRTY_STRUCTS, compared only through the goi_decode cross-check; goi_decode_test.py conv.* covers those branches).
    ("frontier.ibias_m256",  _CFG_EMPTY + _uci([("ranges", [("Ibias_Max", "100.0039062499999999999999")])]), {}),
    ("frontier.vapd_m512",   _CFG_EMPTY + _uci([("ranges", [("VAPD_Min", "30.0019531249999999999999")])]), {}),
    # ... and the sanitizer compares doubles (optic @0x404dc4 __eqdf2, @0x404ec2 (double)(s16)__fixdfsi(v) != v,
    # @0x404f48 __gtdf2): a NaN is not zero and not over the maximum, so it stays; -inf is not over it either
    ("sanit.overmax_nan",    _CFG_EMPTY + _uci([("ranges", [("Overcurrent_Ibias_Thr", "nan")])]), {}),
    ("sanit.overmax_neginf", _CFG_EMPTY + _uci([("ranges", [("Overcurrent_Imod_Thr", "-inf")])]), {}),
    ("sanit.overmax_inf",    _CFG_EMPTY + _uci([("ranges", [("Overcurrent_IbiasImod_Thr", "inf")])]), {}),
    ("sanit.nonzero_tiny",   _CFG_EMPTY + _uci([("ranges", [("Overcurrent_IbiasImod_Thr", "1e-400")])]), {}),
]
# the vendor does not return within _TR_HANG_S seconds (measured: 332 s at 100 % CPU, no goi_table_set after the SETs, then
# killed); ours fails the step like an unloadable table instead: {case: our exit code}. The ioctl stream up to the hang,
# the SETs and the tables sent before it must still match.
_TR_HANG = {"hang.corr_max_nan": 241, "hang.nom_max_nan": 238}
_TR_HANG_S = 10


def control_table_ranges(a, build, workroot, our):
    print("== optic config_apply: the table spans (ExtCorr / ExtNom outside 0..1000, round vs trunc, swapped) and "
          "VAPD_enable (#631)")
    dump = os.environ.get("VEXD_TBL_DUMP")
    tv = place_tbl_vendor(a, build, workroot, "trv", _CFG_EMPTY, None)
    to = place_tbl_ours(a, build, workroot, "tro", our, _CFG_EMPTY, None)
    skipped = 0
    for name, cfg, files in TABLE_RANGE_CASES:
        _tl_place(tv, files, cfg)
        _tl_place(to, files, cfg)
        hang = name in _TR_HANG
        rcv, ov, ev, lv = _run_mode(tv, "config_apply", timeout=_TR_HANG_S if hang else 60)
        rco, oo, eo, lo = _run_mode(to, "config_apply")
        iv, io_ = read_bytes(tv.p("out/ioctl.log")), read_bytes(to.p("out/ioctl.log"))
        pv, po = parse_tableset(lv), parse_tableset(lo)
        reqs_v = _REQ_RE.findall(iv.decode("latin1"))
        reqs_o = _REQ_RE.findall(io_.decode("latin1"))
        if len(reqs_v) < 9:
            broken("the vendor issued %d requests for table-range case %r (stderr %r)" % (len(reqs_v), name, ev[:160]))
        if not hang:
            skipped += 4 - len([t for t in (3, 4, 5, 6) if t in pv])
        if dump:
            print("     [%s] vendor rc=%r %s | ours rc=%r %s" % (name, rcv, _tl_summary(pv), rco, _tl_summary(po)))
            print("          vendor stderr=%r stdout=%r" % (ev[-200:], ov[-300:]))
        if hang:
            check("optic.table_range.%s.vendor_hangs" % name, rcv is None,
                  "the vendor returned %r within %d s: the ledger row #CLONE-DELTA(optic NaN span) is stale" % (rcv, _TR_HANG_S))
            check("optic.table_range.%s.rc" % name, rco == _TR_HANG[name],
                  "exit code: ours %r, the documented arm %r" % (rco, _TR_HANG[name]))
        else:
            check("optic.table_range.%s.rc" % name, rcv == rco, "exit code: vendor %r, ours %r" % (rcv, rco))
            check_lines("optic.table_range.%s.lines" % name, (rcv, ov, ev), (rco, oo, eo))        # W859
        check("optic.table_range.%s.ioctl_order" % name, reqs_v == reqs_o,
              "ioctl request streams differ: vendor %s, ours %s" % (reqs_v, reqs_o))
        sv, so = dict(sets_from_log(iv)), dict(sets_from_log(io_))
        badset = [n for n in SET_REQS.values() if n not in DIRTY_STRUCTS and sv.get(n) != so.get(n)]
        for n in badset[:3]:
            print("     %-14s vendor=%s ours=%s" % (n, sv.get(n), so.get(n)))
        check("optic.table_range.%s.sets" % name, not badset, "clean SET structs diverge: %s" % badset)
        bad = _cmp_tables(pv, po)
        for row in bad[:4]:
            print("     %s" % row)
        if dump and bad:
            for ty in (3, 4, 5, 6):
                if ty in pv and ty in po:
                    rs = _ROWSZ[ty]
                    mv, mo = _mask(ty, pv[ty][1]), _mask(ty, po[ty][1])
                    rows = [i for i in range(0, min(len(mv), len(mo)), rs) if mv[i:i + rs] != mo[i:i + rs]]
                    for i in rows[:3] + rows[-2:]:
                        print("          type %d row %d: vendor %s ours %s" % (ty, i // rs, mv[i:i + rs].hex(), mo[i:i + rs].hex()))
        check("optic.table_range.%s.tables" % name, not bad,
              "the goi_table_set tables diverge from the vendor (vendor %s | ours %s)" % (_tl_summary(pv), _tl_summary(po)))
    # a matrix in which the vendor never skipped a table would not exercise the rule it exists for
    check("optic.table_range.skips_seen", skipped >= 40, "the vendor skipped only %d table steps" % skipped)


# calc_sat (fn_402244): a DC/DC saturation over 254 is sent as 255 with the vendor's warning "calc_sat: saturation %f is cut
# to 255" on STDERR (@0x40232a: the print hook @0x4190a0 -> 0x402138 = vfprintf(stderr), the pre-round double). Until W835
# ours printed "%d.%03u". Axes: the warning lines (exact text), the exit code, the clean SET structs (goi_range_cfg carries
# sat_min / sat_max) and the tables.
SAT_CUT_CASES = [      # (name, goi_config, whether the vendor must warn)
    ("max_cut",   _CFG_EMPTY + _uci([("ranges", [("VAPD_Max", "123.456")])]), True),
    ("both_cut",  _CFG_EMPTY + _uci([("ranges", [("VAPD_Min", "200"), ("VAPD_Max", "300.5")])]), True),
    ("supply",    _CFG_EMPTY + _uci([("dcdc_apd", [("VAPD_ext_supply", "1.1")])]), True),
    ("no_cut",    _CFG_EMPTY, False),
]


def _txt(b):
    return b.decode("latin1") if isinstance(b, (bytes, bytearray)) else (b or "")


def control_calc_sat_cut(a, build, workroot, our):
    print("== optic config_apply: calc_sat's cut-to-255 warning (text + channel) and the saturation bytes")
    tv = place_tbl_vendor(a, build, workroot, "scv", _CFG_EMPTY, None)
    to = place_tbl_ours(a, build, workroot, "sco", our, _CFG_EMPTY, None)
    for name, cfg, cut in SAT_CUT_CASES:
        _tl_place(tv, {}, cfg)
        _tl_place(to, {}, cfg)
        rcv, ov, ev, lv = _run_mode(tv, "config_apply")
        rco, oo, eo, lo = _run_mode(to, "config_apply")
        wv = [l for l in _txt(ev).splitlines() if "calc_sat" in l]
        wo = [l for l in _txt(eo).splitlines() if "calc_sat" in l]
        check("optic.calc_sat.%s.vendor_warns" % name, bool(wv) == cut, "vendor warning lines %r (expected %s)" % (wv, cut))
        check("optic.calc_sat.%s.stderr" % name, wv == wo, "warning lines: vendor %r, ours %r" % (wv, wo))
        check("optic.calc_sat.%s.stdout" % name, not [l for l in _txt(oo).splitlines() if "calc_sat" in l] and
              not [l for l in _txt(ov).splitlines() if "calc_sat" in l], "a calc_sat line on stdout")
        check("optic.calc_sat.%s.rc" % name, rcv == rco, "exit code: vendor %r, ours %r" % (rcv, rco))
        check_lines("optic.calc_sat.%s.lines" % name, (rcv, ov, ev), (rco, oo, eo))               # W859
        iv, io_ = read_bytes(tv.p("out/ioctl.log")), read_bytes(to.p("out/ioctl.log"))
        sv, so = dict(sets_from_log(iv)), dict(sets_from_log(io_))
        badset = [n for n in SET_REQS.values() if n not in DIRTY_STRUCTS and sv.get(n) != so.get(n)]
        check("optic.calc_sat.%s.sets" % name, not badset, "clean SET structs diverge: %s" % badset)
        bad = _cmp_tables(parse_tableset(lv), parse_tableset(lo))
        check("optic.calc_sat.%s.tables" % name, not bad, "tables diverge: %s" % bad[:4])


# config_save reads the same ExtCorr span with the laser step's rule (optic @0x4049cc..0x404a4a): outside 0..1000 it does
# nothing at all (no GET, no SET, the CSV untouched) and returns 0. Axes: exit code, ioctl stream, the type-3 table, the CSV.
SAVE_RANGE_CASES = [
    ("min_neg",   _cfg_ranges(cmin="-1")),
    ("max_over",  _cfg_ranges(cmax="1000.5")),
    ("min_nan",   _cfg_ranges(cmin="nan")),
    ("frac_half", _cfg_ranges(cmin="222.5", cmax="423.5")),
    ("frac_low",  _cfg_ranges(cmin="223.4", cmax="422.6")),
    ("min_zero",  _cfg_ranges(cmin="0")),
    ("max_1000",  _cfg_ranges(cmax="1000")),
    ("eq_313",    _cfg_ranges(cmin="313", cmax="313")),
    ("swap",      _cfg_ranges(cmin="423", cmax="223")),
    ("swap_adj",  _cfg_ranges(cmin="314", cmax="313")),
]


def control_save_ranges(a, build, workroot, our):
    print("== optic config_save: the ExtCorr span rule (#631)")
    dump = os.environ.get("VEXD_TBL_DUMP")
    for name, cfg in SAVE_RANGE_CASES:
        tv = place_tbl_vendor(a, build, workroot, "srv_" + name, cfg, None)
        to = place_tbl_ours(a, build, workroot, "sro_" + name, our, cfg, None)
        rcv, _ov, ev, lv = _run_mode(tv, "config_save")
        rco, _oo, eo, lo = _run_mode(to, "config_save")
        iv, io_ = read_bytes(tv.p("out/ioctl.log")), read_bytes(to.p("out/ioctl.log"))
        reqs_v = _REQ_RE.findall(iv.decode("latin1"))
        reqs_o = _REQ_RE.findall(io_.decode("latin1"))
        pv, po = parse_tableset(lv), parse_tableset(lo)
        if dump:
            print("     [save.%s] vendor rc=%r %s %s | ours rc=%r %s %s" % (name, rcv, reqs_v, _tl_summary(pv), rco, reqs_o,
                                                                      _tl_summary(po)))
            print("          vendor stderr=%r" % ev[-200:])
        check("optic.save_range.%s.rc" % name, rcv == rco, "exit code: vendor %r, ours %r" % (rcv, rco))
        check("optic.save_range.%s.ioctl_order" % name, reqs_v == reqs_o,
              "ioctl request streams differ: vendor %s, ours %s" % (reqs_v, reqs_o))
        bad = _cmp_tables(pv, po)
        check("optic.save_range.%s.tables" % name, not bad, "tables diverge: %s" % bad[:4])
        csv_v = read_bytes(tv.p("etc/optic/goi_table_laser_ref.csv"))
        csv_o = read_bytes(to.p("etc/optic/goi_table_laser_ref.csv"))
        check("optic.save_range.%s.csv" % name, csv_v == csv_o,
              "laser_ref.csv diverges:\n   v=%r\n   o=%r" % (csv_v[:300], csv_o[:300]))


# ===================================================================================================================
# config_apply's OWN LINES, its stop at the first failed SET stage and its exit code (TASKS #641, W859). DATA (the vendor
# under fakedev, fix/force/<req>): a failed SET prints the driver's "ERROR: ex.error = %d", "ERROR: <name> ioctl access" and
# "<stage> error %d" on stderr and the engine returns the STAGE's code — config_goi -3 … config_dcdc_apd -10 (exit 253..246)
# with no further request; a failed bosa_rx_cfg_set is printed and config_apply goes on (exit 0); before config_mpd's SET it
# prints "calibration was done with OCAL V %d.%d.%d" or "no backwards compatibility mode used" (stdout); the table loaders
# say "config table <csv> not found, using defaults"; the goi loader "Can't read GOI config …" (twice: both phases),
# "Can't read default GOI config …" + "goi_config_load error -1" (exit 254, no ioctl), "Can't read laser age, assuming 0",
# "<path>: ignoring line <n> '<line>'". Axes per row: exit code, stdout, stderr, the request stream (request, size, length
# and the payload bytes of the six clean SET structs).
# ⚠ The vendor's PHASE-1 lines are stripped from ITS side before the compare and must never appear on ours: they announce the
# goi_config / CSV rewrite (stdout "… updated to …", "removed from …", "… setting updated", "… set up", "is not yet
# calibrated"; stderr "…=0 is not allowed ..", "… is out of range (…) ..", "… moved to …", "… set to …") that OUR in-memory
# sanitizer never makes (DEVIATIONS §G "optic config_apply's sanitizer is applied IN MEMORY"). A calibration whose OCAL
# version does not parse prints the vendor's uninitialised stack there; ours prints 0 for the field (the ver.none /
# ver.two_fields rows, #CLONE-DELTA(optic ocal version)).
# ⚠ Synthetic values only (D12). VEXD_LINES_DUMP=1 prints each row's vendor and our rc / stdout / stderr.
_P1_OUT_RE = _re.compile(rb"(?m)^(?:/etc/config/goi_config is not yet calibrated|[\w.]+ updated to [^\n]*|"
                         rb"/etc/config/goi_config calibration setting updated|goi_table_vapd_bd\.csv set up|"
                         rb"removed from /etc/config/goi_config|/etc/config/goi_config setting updated)\n")
_P1_ERR_RE = _re.compile(rb"[\w.]+=0 is not allowed \.\.|[\w.]+ = -?\d+ is out of range \((?:0xFFFF|> -?\d+)\) \.\.|"
                         rb"(?m:^)(?:goi_table_vapd_bd\.csv could not be written|Can't save GOI config to '[^'\n]*'|"
                         rb"[\w.]+ moved to [\w.]+|dcdc_apd\.VAPD_enable set to 1)\n")
_VER_LINE_RE = _re.compile(rb"calibration was done with OCAL V (\d+)\.(\d+)\.(\d+)\n")


def strip_phase1(out, err):
    """the vendor's (stdout, stderr) without its phase-1 rewrite lines, and how many were removed"""
    o, n1 = _P1_OUT_RE.subn(b"", out or b"")
    e, n2 = _P1_ERR_RE.subn(b"", err or b"")
    return o, e, n1 + n2


# the legacy VAPD CSV rewrite's own line (phase 1, ocal_goi.c og_vapd_write), keyed by the failure goi_decode reports for it
# (stock_rewrites legacy_vapd_bd_not_written, detail): its temp file missing, the old head's long line or other Type. The
# table LOADER prints the last two texts too (phase 2: a rewritten head can carry a long comment), so only the line of the
# failure goi_decode names is stripped, and only as the FIRST stderr line.
_P1_VAPD_WHY = {
    "table_missing": _re.compile(rb"^config table /etc/optic/temp_goi_table_vapd_bd\.csv not found\n"),
    "line_too_long": _re.compile(rb"^read line too long\n"),
    "type_mismatch": _re.compile(rb"^table type: [^\n]*\n? expect: VAPD_BD\n"),
}


def check_lines(tag, v, o, ver_parsed=None, vapd_why=None):
    """the stdout / stderr axes of one config_apply row: v / o = (rc, stdout, stderr). ver_parsed = the version fields that
    parse (None = all three): the vendor's other fields are its stack, ours must print 0 there. vapd_why: the legacy VAPD CSV
    rewrite failed this way (its line is phase 1 too). Returns the phase-1 count."""
    vo, ve, n = strip_phase1(v[1], v[2])
    if vapd_why:
        if vapd_why not in _P1_VAPD_WHY:
            broken("%s: goi_decode reports a VAPD rewrite failure %r this harness has no vendor line for" % (tag, vapd_why))
        ve, k = _P1_VAPD_WHY[vapd_why].subn(b"", ve, count=1)
        check(tag + ".vapd_rewrite_line", k == 1, "the vendor printed no %s line first: %r" % (vapd_why, ve[:200]))
        n += k
    if ver_parsed is not None:
        mv, mo = _VER_LINE_RE.search(vo), _VER_LINE_RE.search(o[1] or b"")
        want = [str(x).encode() for x in ver_parsed] + [b"0"] * (3 - len(ver_parsed))
        okv = bool(mv and mo and [mo.group(i + 1) for i in range(3)] == want and
                   [mv.group(i + 1) for i in range(len(ver_parsed))] == want[:len(ver_parsed)])
        check(tag + ".version_line", okv, "version line: vendor %r, ours %r, the parsed fields %r"
              % (mv and mv.group(0), mo and mo.group(0), ver_parsed))
        if mv and mo:
            vo = vo.replace(mv.group(0), mo.group(0))
    check(tag + ".stdout", vo == (o[1] or b""), "stdout: vendor (phase 1 stripped) %r, ours %r" % (vo[-400:], (o[1] or b"")[-400:]))
    check(tag + ".stderr", ve == (o[2] or b""), "stderr: vendor (phase 1 stripped) %r, ours %r" % (ve[-400:], (o[2] or b"")[-400:]))
    check(tag + ".no_rewrite_lines", not _P1_OUT_RE.search(o[1] or b"") and not _P1_ERR_RE.search(o[2] or b""),
          "OUR config_apply printed a line announcing a goi_config rewrite it does not make: %r / %r" % (o[1], o[2]))
    return n


_STREAM_RE = _re.compile(r"^\d+ optic req=0x([0-9a-f]+) size=(\d+) len=(\d+)(?: in=([0-9a-f]*))?")


def req_stream(log):
    """[(req, size, len, payload-or-None)]: the payload of the six clean SET structs only (DIRTY_STRUCTS carry the vendor's
    stack, goi_table_set an out-of-band pointer)"""
    out = []
    for line in log.decode("latin1").splitlines():
        m = _STREAM_RE.match(line)
        if not m:
            continue
        name = SET_REQS.get(m.group(1))
        keep = name is not None and name not in DIRTY_STRUCTS
        out.append((m.group(1), m.group(2), m.group(3), (m.group(4) or "") if keep else None))
    return out


_TS = "2020-01-02T03:04; OCAL V7.5.1; FW V7.5.3"
_CFG_BADLINE = "\toption broken\n"          # one option word: no pattern of the reader takes it ("ignoring line")
_SET_NAMES = ["goi_cfg", "goi_range_cfg", "fcsi_cfg", "mm_cfg", "mpd_cfg", "omu_cfg", "bosa_rx_cfg", "bosa_tx_cfg",
              "dcdc_apd_cfg"]
_SET_REQ_OF = dict((v, k) for k, v in SET_REQS.items())
# (stage exit code of a failed SET, 0 = printed and config_apply goes on) — DATA, measured on the vendor (W859)
_STAGE_RC = {"goi_cfg": 253, "goi_range_cfg": 252, "fcsi_cfg": 251, "mm_cfg": 250, "mpd_cfg": 249, "omu_cfg": 248,
             "bosa_rx_cfg": 0, "bosa_tx_cfg": 247, "dcdc_apd_cfg": 246}


def _lines_cases():
    """(name, goi_config, files {path: text|False}, force {reqhex: text}, ver_parsed, expected vendor rc or None)"""
    cal = _CFG_CAL
    rows = []
    for name, cfg, age in CONFIG_APPLY_CASES:
        rows.append(("clean." + name, cfg, {"etc/optic/goi_age": age}, {}, None, 0))
    for csv in ("goi_table_laser_ref.csv", "goi_table_vapd_bd.csv", "goi_table_rssi1490_corr.csv", "goi_table_text_corr.csv"):
        rows.append(("nocsv." + csv.split(".")[0][10:], cal, {"etc/optic/" + csv: False}, {}, None, None))
    rows += [
        ("nofile.goi_age", cal, {"etc/optic/goi_age": False}, {}, None, 0),
        ("nofile.goi_age_empty", cal, {"etc/optic/goi_age": ""}, {}, None, 0),
        ("nofile.goi_age_blankline", cal, {"etc/optic/goi_age": "\n42\n"}, {}, None, 0),
        ("nofile.goi_config", cal, {"etc/config/goi_config": False}, {}, None, 0),
        ("nofile.goi_defaults", cal, {"etc/config/goi_defaults": False}, {}, None, 254),
        ("nofile.both", cal, {"etc/config/goi_config": False, "etc/config/goi_defaults": False}, {}, None, 254),
        ("empty.goi_config", "", {}, {}, None, 0),
        ("ignored.cal", cal.replace("\nconfig goi 'monitor'\n", "\nconfig goi 'monitor'\n" + _CFG_BADLINE), {}, {}, None, 0),
        ("ignored.legacy", _CFG_LEGACY + _CFG_BADLINE, {}, {}, None, 0),       # phase 1 rewrites: the reload is clean
        ("ignored.empty", _CFG_EMPTY + _CFG_BADLINE, {}, {}, None, 0),
        ("ignored.blank_spaces", cal + "   \n", {}, {}, None, 0),
        ("ver.ocal_nospace", cal.replace(_TS, "OCAL7.1.2"), {}, {}, None, 0),
        ("ver.semicolon_first", cal.replace(_TS, "x; OCAL V7.2.3; OCAL V9.9.9"), {}, {}, None, 0),
        # the version from goi_defaults when goi_config has none (the merged table)
        ("ver.from_defaults", cal.replace("CalibrationTimestamp", "Foo"),
         {"subdef": ('"OCAL V7.5.0"', '"x; OCAL V7.4.9"')}, {}, None, 0),
        # #CLONE-DELTA(optic ocal version): the vendor prints its stack for a field that does not parse, ours 0
        ("ver.none", cal.replace("CalibrationTimestamp", "Foo"), {}, {}, [], 0),
        ("ver.two_fields", cal.replace(_TS, "x; OCAL V7.5"), {}, {}, [7, 5], 0),
        ("ver.uncal_with_ts", _CFG_EMPTY + _uci([("global", [("CalibrationTimestamp", _TS)])]), {}, {}, None, 0),
    ]
    for n in _SET_NAMES:
        rows.append(("fail.%s" % n, cal, {}, {_SET_REQ_OF[n]: "-5"}, None, _STAGE_RC[n]))
    rows += [
        ("fail.mm_cfg_code1", cal, {}, {_SET_REQ_OF["mm_cfg"]: "-1"}, None, 250),        # the stage's code, not the driver's
        ("fail.goi_cfg_code4001", cal, {}, {_SET_REQ_OF["goi_cfg"]: "-4001"}, None, 253),
        ("fail.mpd_cfg_uncal", _CFG_EMPTY, {}, {_SET_REQ_OF["mpd_cfg"]: "-5"}, None, 249),
        ("fail.bosa_rx_then_tx", cal, {}, {_SET_REQ_OF["bosa_rx_cfg"]: "-5", _SET_REQ_OF["bosa_tx_cfg"]: "-5"}, None, 247),
        ("fail.mm_cfg_legacy", _CFG_LEGACY, {}, {_SET_REQ_OF["mm_cfg"]: "-5"}, None, 250),
    ]
    for k, (step, rc) in enumerate((("laser", 242), ("vapd", 241), ("rssi", 239), ("tcorr", 238))):
        rows.append(("fail.table_%s" % step, cal, {}, {TABLE_SET_REQ: "-5@%d" % k}, None, rc))
    return rows


LINES_CASES = _lines_cases()


def _lines_place(t, cfg, files, force):
    set_apply_inputs(t, cfg, "4242")
    for path, text in files.items():
        if path == "subdef":
            f = t.p("etc/config/goi_defaults")
            d = open(f).read()
            if text[0] not in d:
                broken("goi_defaults no longer holds %r: the ver.from_defaults row tests nothing" % text[0])
            open(f, "w").write(d.replace(text[0], text[1]))
        elif text is False:
            os.remove(t.p(path))
        else:
            open(t.p(path), "w").write(text)
    fd = t.p("fix/force")
    os.makedirs(fd, exist_ok=True)
    for n in os.listdir(fd):
        os.remove(os.path.join(fd, n))
    for req, text in force.items():
        open(os.path.join(fd, req), "w").write(text)


def _lines_run(t):
    rc, out, err, log, _sb = run_apply(t)
    return rc, out, err, req_stream(log)


def control_config_apply_lines(a, build, workroot, our):
    print("== optic config_apply: its lines, the stop at the first failed SET stage, the exit code (TASKS #641, W859)")
    dump = os.environ.get("VEXD_LINES_DUMP")
    tv = place_apply(a, build, workroot, "cl_v", "vendor")
    to = place_apply(a, build, workroot, "cl_o", our)
    stripped = forced = 0
    for name, cfg, files, force, verp, want_rc in LINES_CASES:
        _lines_place(tv, cfg, files, force)
        _lines_place(to, cfg, files, force)
        v = _lines_run(tv)
        o = _lines_run(to)
        if dump:
            print("     [%s] vendor rc=%r out=%r err=%r n=%d" % (name, v[0], v[1], v[2], len(v[3])))
            print("     [%s] ours   rc=%r out=%r err=%r n=%d" % (name, o[0], o[1], o[2], len(o[3])))
        tag = "optic.config_apply.lines." + name
        if want_rc is not None:
            check(tag + ".vendor_rc", v[0] == want_rc, "the vendor exited %r, the recorded behaviour is %r" % (v[0], want_rc))
        check(tag + ".rc", v[0] == o[0], "exit code: vendor %r, ours %r" % (v[0], o[0]))
        stripped += check_lines(tag, v[:3], o[:3], verp)
        check(tag + ".ioctl", v[3] == o[3], "request streams differ:\n   v=%s\n   o=%s" % (v[3], o[3]))
        if force:
            forced += 1
            # a forced row the vendor did not fail would test nothing
            check(tag + ".forced_seen", b"ex.error = " in (v[2] or b""), "the vendor printed no forced error: %r" % v[2])
    check("optic.config_apply.lines.phase1_seen", stripped >= 10,
          "only %d vendor phase-1 lines were stripped: the strip rule is not exercised" % stripped)
    check("optic.config_apply.lines.matrix", len(LINES_CASES) >= 40 and forced >= 15,
          "%d rows, %d forced" % (len(LINES_CASES), forced))


def control_lines_mutant(a, build, workroot, mut):
    # W859: mut3 is optic_cal with -DOPTIC_MUTANT_NOSTOP (a failed SET stage keeps sending — the pre-W859 rule). Every staged
    # fail.* row must catch it on the request stream AND the exit code; the rows where the vendor goes on (bosa_rx, the
    # clean runs) must NOT — the mutant changes the stop alone.
    print("== optic config_apply MUTANT (no stop at a failed SET stage): the fail.* rows MUST catch it")
    tv = place_apply(a, build, workroot, "clm_v", "vendor")
    tm = place_apply(a, build, workroot, "clm_m", mut)
    caught = rc_caught = 0
    for name, cfg, files, force, verp, want_rc in LINES_CASES:
        staged = name.startswith("fail.") and not name.startswith("fail.table_") and name != "fail.bosa_rx_cfg"
        if not (staged or name in ("clean.cal", "fail.bosa_rx_cfg", "clean.legacy")):
            continue
        _lines_place(tv, cfg, files, force)
        _lines_place(tm, cfg, files, force)
        v, m = _lines_run(tv), _lines_run(tm)
        diverges = (v[0], v[3]) != (m[0], m[3])
        if staged:
            caught += diverges
            rc_caught += v[0] != m[0]
            # the stream always shows it; the exit code only where the driver's code differs from the stage's (fcsi's
            # stage code is -5, the forced -5 too)
            check("optic.config_apply.mutant.%s.caught" % name, v[3] != m[3],
                  "the no-stop mutant matched the vendor's request stream on %s" % name)
        else:
            check("optic.config_apply.mutant.%s.same" % name, not diverges,
                  "the no-stop mutant diverged on a row with no failed stage (%s)" % name)
    check("optic.config_apply.mutant.caught_count", caught >= 10 and rc_caught >= 8,
          "only %d staged rows caught it (%d on the exit code)" % (caught, rc_caught))


OUR_BINS = [
    ("--our-optic","OUR optic applet (static build/mips/optic_cli_test): run the optic our-vs-vendor controls"),
    ("--our-optic-mut1", "the mutant applet that drops the CLI join's trailing space (build/mips/optic_cli_test_mut1)"),
    ("--our-optic-mut2", "the laser-table mutant (Ith scale 256->255, build/mips/optic_cli_test_mut2)"),
    ("--our-optic-mut3", "the no-stop mutant: a failed SET stage keeps sending (build/mips/optic_cli_test_mut3, W859)"),
    ("--our-optic-mut4", "the in-place mutant: config_save's laser CSV written over in place (build/mips/optic_cli_test_mut4)"),
]


def run(a, build, workroot):
    control_determinism(a, build, workroot)
    if a.our_optic:
        if not os.path.isfile(a.our_optic):
            broken("--our-optic is not a file: %s" % a.our_optic)
        our = os.path.realpath(a.our_optic)
        control_ours(a, build, workroot, our)
        control_config_apply(a, build, workroot, our)
        control_config_apply_lines(a, build, workroot, our)
        control_tscal_text(a, build, workroot)
        control_vapd_legacy(a, build, workroot, our)
        control_table_loaders(a, build, workroot, our)
        control_table_ranges(a, build, workroot, our)
        control_calc_sat_cut(a, build, workroot, our)
        control_save_ranges(a, build, workroot, our)
        control_config_tables(a, build, workroot, our)
        control_config_save(a, build, workroot, our)
        control_config_save_atomic(a, build, workroot, our)
    if a.our_optic_mut1:
        if not os.path.isfile(a.our_optic_mut1):
            broken("--our-optic-mut1 is not a file: %s" % a.our_optic_mut1)
        control_mutant(a, build, workroot, os.path.realpath(a.our_optic_mut1))
    if a.our_optic_mut2:
        if not os.path.isfile(a.our_optic_mut2):
            broken("--our-optic-mut2 is not a file: %s" % a.our_optic_mut2)
        control_table_mutant(a, build, workroot, os.path.realpath(a.our_optic_mut2))
    if a.our_optic_mut3:
        if not os.path.isfile(a.our_optic_mut3):
            broken("--our-optic-mut3 is not a file: %s" % a.our_optic_mut3)
        control_lines_mutant(a, build, workroot, os.path.realpath(a.our_optic_mut3))
    if a.our_optic_mut4:
        if not os.path.isfile(a.our_optic_mut4):
            broken("--our-optic-mut4 is not a file: %s" % a.our_optic_mut4)
        control_save_atomic_mutant(a, build, workroot, os.path.realpath(a.our_optic_mut4))


def register(h):
    h.add_tool("optic", 50, "optic", OUR_BINS, run)
