#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
r"""mib_build_equiv.py --dump <omcid_mibdump> [--ref FILE] [--work DIR] [--only NAME] [--jobs N] [-v]
   mib_build_equiv.py ... --mutants --host-cc "<cc + flags>" --pure "<sources>"
   mib_build_equiv.py --check-declared   (no build: every EXPECTED declaration names a case; the bless pre-flight's ng.mbe_declared)
— TASKS #619 (DESIGN_NATIVE_CONFIG §5 Step 1 proof (a)): does OUR omcid, configuring itself from UCI and building its MIB in
code (omcid_config.c + omcid_mibfile.c's transform stage), give the SAME MIB the r653 init script gave it — for every case
port_scoping/scripts/mib_slot_check.py enumerates (37 templates x pon_slot -/0/1/2/14 x the layout and identity cases), every
omcid.sh case of vendor_init_equiv.py (uci deltas, env overrides, lists, quoting, the LCT device shapes, no config) and its own
EXTRA_CASES (the shapes a surviving mutant showed missing: lct1-3, every log level shape, the IOP forms, env mib_file edge
cases, cp_hw_ver_sync with the stock version, pon_slot in hex / octal / 255, …) — 396 cases on 2026-10-15? (Since W1189 the
boot loader's mib_file / omci_iop_mask overrides are NOT read: the eight cases that carry one are declared in EXPECTED, 388
equal — 2026-11-10.)

HOW: the REFERENCE is the r653 omcid.sh, pinned byte for byte at src/omcid/mibequiv/omcid.sh.r653 (md5 ddb39c49, the script
the image ran before #619), with its Phase 7b.5 switched off — DECISIONS D35 keeps ME 158 in the MIB always, so the baseline on
that axis is the olt_remote_debug=1 output ("if false && grep" in place of the olt_remote_debug test: the same text path as the
option '1'). Its Phase 4 read (`uci -q get network.lct.device || uci -q get network.lct.ifname`) runs AS IS since W1035: omcid's
-g reads THE LCT device rule again (gpon_keys.c gk_lct_device — netifd's own device, else .device when the option exists, else
.ifname's first word; mibdump has no netifd, so the rule over the configuration), which is the script's precedence (an empty
.device prints nothing and succeeds, so `||` does not reach .ifname: no -g either way). W906 to W1035 the reference was patched
to read .device only (LCT_NEEDLE was replaced), as omcid then did; LCT_NEEDLE is kept as a check that the pinned script still
holds that read. It runs under qemu in vendor_init_equiv.py's box (a copy of the staging rootfs, the image's busybox sed / awk /
uci, logging stubs for omcid / fw_printenv / logger / ubus), once per case, leaving its procd command line (omcid's argv) and
its /tmp/omcid_mib.ini working copy. Per case, the same inputs (etc/config/gpon or none, etc/config/network, the U-Boot env,
a /tmp/.uci delta, every template) are laid out on the host and `omcid_mibdump` (mibdump.c: omcid's own option parser,
configuration resolver, template loader + transform stage, init sequence, MIB and MIB-upload code, on a fake device) runs
TWICE: (1) the reference — the script's argv, -p the working copy (or the template), loaded AS IS; (2) the in-code build — no
argv at all, so omcid reads UCI / env itself and transforms the template. PASS = for every case:
  · the effective options equal (-d -o -i -g -l, as the parser leaves them), and the in-code template = the path the script
    logged ("Use OMCI mib file: …", before its patches);
  · byte for byte: every ME the loader created (class, instance, create flags, the 376-byte image handed to its init), the MIB
    after the build (every ME's class, instance, flags, data), the device ioctl stream of the init and the build, and the MIB
    upload (the count, then every upload-next answer);
  · the decision lines omcid prints = the reference's logger lines ("Use OMCI mib file", "Patching MIB …").
--mutants: each MUTANT (one needle of omcid_mibfile.c / omcid_config.c replaced; the dump tool rebuilt with --host-cc over
--pure) must make at least one case FAIL — a check that has never failed is not evidence. The reference runs once and is reused.
Exit: 0 PASS · 1 a case differs (printed) · 2 BROKEN PROBE (no rootfs / qemu / reference, a case left no omcid start, zero cases,
a mutant that did not compile or matched its needle not exactly once) · 3 usage.
LIMITATIONS: the in-code side reads UCI with ucf (lib/ucf/ucf.h, libuci's model) where the daemon uses libuci itself, and the
env through the 64-byte cap of the daemon's fw_printenv read; the device is a fake (capability / port-map fixtures, zeros) — it
proves what omcid HANDS the driver, both sides on the same fake. A template on the unit that is not one the image ships is not
covered (the transform stage acts on parsed values where the script's sed matched only the shipped templates' literal form:
DEVIATIONS §G "OUR omcid configures itself"). The script's own command stream (failsafe sleep, omcid_record, procd's nice /
PATH / respawn) is vendor_init_equiv.py --script omcid.sh's axis, not this one.
"""
import argparse, os, re, shutil, subprocess, sys, tempfile, json
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
OMNG = os.path.abspath(os.path.join(HERE, "..", "..", ".."))           # omci-utils-ng/
SCRIPTS = os.path.abspath(os.path.join(OMNG, "..", "port_scoping", "scripts"))
sys.path.insert(0, SCRIPTS)
import vendor_init_equiv as vie  # noqa: E402
import mib_slot_check as msc     # noqa: E402

REF = os.path.join(HERE, "omcid.sh.r653")
REF_MD5 = "ddb39c49fbde60b3aadbea6f5da772cc"
# W1036 (the reference box BROKE when TASKS #658 D3 took /lib/falcon.sh out of the image, bf9b7e5c: the r653 script sources it at
# its line 23 and stopped there — "the reference started no omcid" on every case): the r653 tree's /lib/falcon.sh, pinned beside
# the script (openwrt 48c7251e, the tree of omcid.sh.r653's day) and laid into the REFERENCE box only. The script calls none of
# its helpers (checked here: FALCON_FNS), so it is the reference's environment, not an input of the comparison; the new side
# never had it
FALCON_REF = os.path.join(HERE, "falcon.sh.r653")
FALCON_MD5 = "86af9cb864b100f94235bfbcfdf36368"
FALCON_FNS = ("falcon_board_name", "falcon_get_number_of_lan_ports", "falcon_default_lct_get", "falcon_base_mac_get",
              "falcon_mac_get", "falcon_version_get", "falcon_cut_f2")
RD_OFF_NEEDLE = 'if [ "$olt_remote_debug" != "1" ] && grep -qE'
RD_OFF_REPL = 'if false && grep -qE'
LCT_NEEDLE = 'case `uci -q get network.lct.device || uci -q get network.lct.ifname` in'   # run as is (W1035, above)
DECISION = re.compile(r"^(Use OMCI mib file: |Patching MIB)")

# (label, file under src/omcid/, needle, replacement) — each must make at least one case FAIL
MUTANTS = [
    ("slot: ME 5/6 back to stock2's 0xSS01", "omcid_mibfile.c", "out = (u16)(0x0100u | ss);", "out = (u16)(ss << 8 | 0x01u);"),
    ("slot: ME 277 related port not moved", "omcid_mibfile.c", "nstored >= 6 && data[at->offset] == 0x01u",
     "nstored >= 6 && data[at->offset] == 0x02u"),
    ("slot: ME 264 not moved", "omcid_mibfile.c", "return c == 11 || c == 264 || c == 329", "return c == 11 || c == 329"),
    ("prx126: TCP/UDP pointer 0x0000", "omcid_mibfile.c", "nullp[2] = { 0xff, 0xff }", "nullp[2] = { 0x00, 0x00 }"),
    # (TASKS #621: the identity mutants moved to src/omcid/identequiv/ident_matrix.py — the identity bytes are masked here)
    ("config: uci auto.ini not auto", "omcid_config.c", '!str_eq(c->mib_uci, "auto.ini")', "1"),
    ("config: prx126 without veip", "omcid_config.c", 'prx = veip && str_eq(vl, "prx126");', "prx = false;"),
    ("config: slot 14 not the prx126 default", "omcid_config.c", "c->xf.slot = 14;", "c->xf.slot = 1;"),
    ("config: lct1 -> -g1", "omcid_config.c", '{ "lct1", "-g2" }', '{ "lct1", "-g1" }'),
    ("config: the log level 0 refused", "omcid_config.c", "\treturn (int)v;   /* profile-mutant:level_value */",
     "\treturn v ? (int)v : -1;"),
    # (W1189, package C2: the two mutants of the boot loader's overrides — "the env mib_file loses to uci", "the env iop mask
    # loses to uci" — went with the readers they mutated: OMCID-FIX(uboot overrides gone), EXPECTED below)
    # (W1334 §5.6 part O3: the mask is the custom profile's item iop_mask — RETIRED_TO_PROFILE below lays the case's option there)
    ("config: the custom profile's iop mask not read", "omcid_config.c",
     "		if (omcid_prof_from(pr, \"iop_mask\") == OMCID_BY_PROFILE && omcid_prof_policy_states(pr, \"iop_mask\", &m)) {\n			c->iop_src = OMCID_SRC_UCI;",
     "		if (omcid_prof_from(pr, \"iop_mask\") == OMCID_BY_PROFILE && omcid_prof_policy_states(pr, \"iop_mask\", &m)) {\n			m = 0;\n			c->iop_src = OMCID_SRC_UCI;"),
    # (W1334 part RL1: EXPECTED's vie:ident_hostile row stays true only while a refused ont_version is synced nowhere)
    ("config: a refused ont_version synced", "omcid_config.c",
     "\tif (id->me6 != OMCID_ME6_OFF && t[OMCID_PL_VERSION] && !str_eq(t[OMCID_PL_VERSION], OMCID_CFG_STOCK_VER)) {",
     "\tif (!t[OMCID_PL_VERSION] && c->ont_version[0])\n\t\tt[OMCID_PL_VERSION] = c->ont_version;\n"
     "\tif (id->me6 != OMCID_ME6_OFF && t[OMCID_PL_VERSION] && !str_eq(t[OMCID_PL_VERSION], OMCID_CFG_STOCK_VER)) {"),
]


# the cases whose in-code start differs from the r653 script ON PURPOSE (each a decision with its row; a declared case that does
# NOT differ is a failure too: the declaration must stay true). W1036 (OMCID-FIX(option readers refuse what the registry refuses),
# DEVIATIONS §G "The option readers share THE validator's rules"): omcid reads omcc_version / omci_iop_mask through the option
# registry, where r653's omcid.sh handed the text to -o (%u) / -i (%i)
UB_ = ("W1189, OMCID-FIX(uboot overrides gone): the boot loader's %s not read — the settings' value, else the default, is used "
       "(r653: the variable overrode the settings)")
UB_MIB, UB_IOP, UB_BOTH = UB_ % "mib_file is", UB_ % "omci_iop_mask is", UB_ % "mib_file and omci_iop_mask are"
EXPECTED = {
    "vie:squote": "W1036: omcc_version '16 0' is no OMCC version — refused, 160 (r653: `-o 16 0` read 16, told the OLT 0x82)",
    "x:iop_uci_octal": "W1036: omci_iop_mask '010' is 10, a leading 0 being decimal (r653: -i's %i read OCTAL 8)",
    "x:omcc_hex": "W1036: omcc_version '0xA0' is no decimal OMCC version — refused, 160 (r653: -o's %u read 0, told the OLT 0x82)",
    # W1189 (package C2; DEVIATIONS §G "OUR omcid configures itself"): one store per value, the settings' — the cases whose
    # U-Boot environment carries mib_file= (naming a shipped template) or omci_iop_mask=
    "msc:env_mib_ignored_prx126": UB_MIB,
    "msc:env_mib_ignored_slot3": UB_MIB,
    "msc:rd_off_env_ignored_slot3": UB_MIB,
    "msc:id_env_mib_ignored": UB_MIB,
    "vie:env_mib_iop": UB_BOTH,
    "vie:ident_env_mib": UB_MIB,
    "x:iop_env_hex": UB_IOP,
    "x:mib_env_second_eq": UB_MIB,
    # TASKS #774 (OMCID-FIX(log console flag)): '1' alone sends the log to the console; r653's `[ -n ]` took '0' as ON
    "x:console0": "TASKS #774: omci_log_to_console '0' is OFF — -l /tmp/log/omcid_debug (r653: any non-empty value, -l /dev/console)",
    # W1334 part RL1 (C2: a text THE validator refuses is no value anywhere): r653 synced the circuit packs' version to the raw
    # ont_version 'A/B&C\D#E "F'; ours refuses it (a backslash that starts neither \0 nor \xHH), syncs nothing and says
    # "[omcid] gpon.onu.ont_version is refused: ..." — a line this tool does not compare (DECISION), asserted by test-omcid's
    # t_cfg_refused_option. The control: MUTANTS' "config: a refused ont_version synced" makes this case equal, so FAIL (stale)
    "vie:ident_hostile": "W1334 RL1: ont_version 'A/B&C\\D#E \"F' is refused — no Circuit Pack version sync (r653 synced the raw text)",
}
NET = vie.NETWORK
# the shapes neither source list holds (each found missing by a mutant that survived, 2026-10-15): the LCT devices lct1-lct3 and
# a device option that exists but is empty (no -g), every log level and blanks around one, the console
# switch '0', the env / uci IOP mask forms, a hex OMCC version, an env mib_file that is not a file / carries a second '=',
# cp_hw_ver_sync with the stock version (exactly and padded) and without a version, pon_slot in hex / octal / 0 / 255, a
# list-typed uni_type, an over-long vendor id. (name, gpon onu lines, network text, env lines)
EXTRA_CASES = [
    ("lct1", [], NET.replace("option device 'lct0'", "option device 'lct1'"), ""),
    ("lct2", [], NET.replace("option device 'lct0'", "option device 'lct2'"), ""),
    ("lct3", [], NET.replace("option device 'lct0'", "option device 'lct3'"), ""),
    ("lct_dev_empty", [], NET.replace("option device 'lct0'", "option device ''"), ""),
] + [("log%s" % n, ["option omci_log_level '%s'" % v], NET, "") for n, v in
     (("0", "0"), ("1", "1"), ("4", "4"), ("5", "5"), ("7", "7"), ("8", "8"), ("_blank", " 5 "), ("_two", "3 4"),
      ("_neg", "-1"))] + [
    ("console0", ["option omci_log_to_console '0'"], NET, ""),
    ("iop_env_hex", ["option omci_iop_mask '7'"], NET, "omci_iop_mask=0x10\n"),
    ("iop_uci_octal", ["option omci_iop_mask '010'"], NET, ""),
    ("iop_uci_hex", ["option omci_iop_mask '0x20'"], NET, ""),
    ("omcc_hex", ["option omcc_version '0xA0'"], NET, ""),
    ("omcc_176", ["option omcc_version '176'"], NET, ""),
    ("mib_env_missing", ["option mib_file 'data_2g_8q.ini'"], NET, "mib_file=no_such.ini\n"),
    ("mib_env_second_eq", [], NET, "mib_file=data_2g_8q.ini=x\n"),
    ("mib_env_empty", ["option uni_type 'veip'"], NET, "mib_file=\n"),
    ("me6_cc4a", ["option cp_hw_ver_sync '1'", "option ont_version 'CC4.A'"], NET, ""),
    ("me6_cc4a_pad", ["option cp_hw_ver_sync '1'", "option ont_version 'CC4.A\\0'"], NET, ""),
    ("me6_no_version", ["option cp_hw_ver_sync '1'", "option ont_version ''"], NET, ""),
    ("me6_sync_0", ["option cp_hw_ver_sync '0'", "option ont_version '168D.A'"], NET, ""),
    ("me6_veip_slot", ["option cp_hw_ver_sync '1'", "option ont_version '168D.A'", "option uni_type 'veip'",
                       "option veip_layout 'prx126'"], NET, ""),
    ("slot_hex", ["option pon_slot '0x0e'"], NET, ""),
    # (W866: was '010', which r653's shell arithmetic read as OCTAL slot 8 — OMCID-FIX(pon slot decimal), 60f94ff3, reads it as
    # slot 10 on purpose, proven by omcid_test's cfg cases; a leading zero where both readings agree keeps the shape covered)
    ("slot_leading_zero", ["option pon_slot '007'"], NET, ""),
    ("slot_255", ["option pon_slot '255'"], NET, ""),
    ("prx126_slot0", ["option uni_type 'veip'", "option veip_layout 'prx126'", "option pon_slot '0'"], NET, ""),
    ("uni_type_list", ["list uni_type 'veip'", "option veip_layout 'Prx126'"], NET, ""),
    ("vendor_long", ["option vendor_id 'ABCDEFG'", "option equipment_id 'X\\x00Y'"], NET, ""),
]


def broken(msg):
    print("BROKEN PROBE: " + msg)
    sys.exit(2)


# W1334 §5.6 (step 6, part O3): omcid reads gpon.onu.omci_iop_mask and cp_hw_ver_sync no more — the IOP mask and the card identity
# are items of the custom profile's `list policy` (iop_mask=N, card_identity=0|1|all, the same texts). The reference reads the
# option, so a case that sets one states the SAME value in a custom profile too (gpon.onu.persona names it; no base = the
# automatic choice, as the case had): both sides then read the value from their own home, and the comparison stays the r653
# script's (the forms of the value — 7, 010, 0x20, 1, 0 — included)
RETIRED_TO_PROFILE = (("omci_iop_mask", "iop_mask"), ("cp_hw_ver_sync", "card_identity"))
PROFILE_SECTION = "u_mbe"


def retired_to_profile(text):
    """etc/config/gpon text -> the same text with the onu section's retired options ALSO stated by a custom profile"""
    items, in_onu = [], False
    for line in text.splitlines():
        if line.startswith("config "):
            in_onu = line.strip() == "config gpon 'onu'"
        m = re.match(r"^\s+option (\w+) '([^']*)'\s*$", line) if in_onu else None
        for opt, item in RETIRED_TO_PROFILE:
            if m and m.group(1) == opt:
                items.append("%s=%s" % (item, m.group(2)))
    if not items:
        return text
    out, in_onu = [], False
    for line in text.splitlines():
        if line.startswith("config ") and in_onu:
            out.append("\toption persona '%s'" % PROFILE_SECTION)
        if line.startswith("config "):
            in_onu = line.strip() == "config gpon 'onu'"
        if in_onu and re.match(r"^\s+option persona ", line):
            broken("a case that sets a retired option names a persona of its own (not modelled)")
        out.append(line)
    if in_onu:
        out.append("\toption persona '%s'" % PROFILE_SECTION)
    out.append("")
    out.append("config profile '%s'" % PROFILE_SECTION)
    out += ["\tlist policy '%s'" % i for i in items]
    return "\n".join(out) + "\n"


def fwd_rd_on(spec):
    """a __GPON__ spec with olt_remote_debug '1' (the D35 baseline) — literal texts as they are (the reference's 7b.5 is off)"""
    if isinstance(spec, tuple) and spec and spec[0] == "__GPON__":
        _, own, drop = spec[:3]
        own = [o for o in own if not o.startswith("option olt_remote_debug")] + ["option olt_remote_debug '1'"]
        return ("__GPON__", own, tuple(drop) + ("option olt_remote_debug",)) + tuple(spec[3:])
    return spec


def declared_gone(cl):
    """the EXPECTED keys that name no case — r681: mib_slot_check's env cases were renamed and their declarations silently
    stopped applying, so the four cases read as differences late in the bless"""
    names = {c[0] for c in cl}
    return sorted(k for k in EXPECTED if k not in names)


def check_declared():
    """--check-declared (bless pre-flight, no build, no qemu): every EXPECTED key names a case. rc 0 · 1 a key names no case ·
    2 no staging rootfs (the case texts need its etc/config/gpon)"""
    rfs = os.path.join(vie.RFS, "etc/config/gpon")
    if not os.path.isfile(rfs):
        print("mib_build_equiv --check-declared: no staging rootfs %s (VIE_ROOTFS): not checked" % vie.RFS)
        return 2
    gone = declared_gone(cases(open(rfs).read(), ""))
    for k in gone:
        print("mib_build_equiv: EXPECTED names %s, which is no case" % k)
    print("mib_build_equiv --check-declared: %s — %d declaration(s), %d naming no case" % ("FAIL" if gone else "PASS", len(EXPECTED),
                                                                                            len(gone)))
    return 1 if gone else 0


def cases(pristine, only):
    """[(name, {rel: text}, [rel removed])] — mib_slot_check's cases, then vendor_init_equiv's omcid.sh cases"""
    out = []
    for name, extra, envx, _exp in msc.cases():
        spec = fwd_rd_on(vie.gpon_with(extra, drop=("option olt_remote_debug",)))
        out.append(("msc:" + name, {"etc/config/gpon": vie.gpon_text(pristine, spec), "etc/config/network": vie.NETWORK,
                                    "w532/env": envx + vie.BASE_ENV}, []))
    for c in vie.CASES["omcid.sh"]:
        name, files, links, removes = c[:4]
        if links:
            broken("vendor_init_equiv omcid.sh case %s has links (not modelled here)" % name)
        f = {"etc/config/network": vie.NETWORK, "w532/env": vie.BASE_ENV}
        g = files.get("etc/config/gpon", vie.gpon_with([]))
        for rel, v in files.items():
            if rel != "etc/config/gpon":
                f[rel] = v
        rem = list(removes)
        if "etc/config/gpon" not in rem:
            g = fwd_rd_on(g)
            f["etc/config/gpon"] = vie.gpon_text(pristine, g) if isinstance(g, tuple) else g
        out.append(("vie:" + name, f, rem))
    for name, onu, net, envx in EXTRA_CASES:
        out.append(("x:" + name, {"etc/config/gpon": vie.gpon_text(pristine, fwd_rd_on(vie.gpon_with(onu, drop=tuple(
            " ".join(o.split()[:2]) for o in onu)))), "etc/config/network": net, "w532/env": envx + vie.BASE_ENV}, []))
    for _name, f, _rem in out:
        if isinstance(f.get("etc/config/gpon"), str):
            f["etc/config/gpon"] = retired_to_profile(f["etc/config/gpon"])
    if only:
        out = [c for c in out if c[0] == only or c[0].split(":", 1)[1] == only]
    return out


DRIVER = r"""
mkdir -p /w619/out
while read -r c; do
	rm -rf /tmp/omcid_mib.ini /tmp/.w532cmd /tmp/.uci /tmp/omci_status /tmp/dual_vlan.conf /etc/config/gpon
	mkdir -p /tmp/.uci
	cp -a "/w619/in/$c/." /
	[ -f "/w619/rm.$c" ] && while read -r r; do rm -f "/$r"; done < "/w619/rm.$c"
	/etc/init.d/omcid.sh start > "/w619/out/$c.out" 2>&1
	[ -f /tmp/omcid_mib.ini ] && cp /tmp/omcid_mib.ini "/w619/out/$c.mib"
	[ -f /tmp/.w532cmd ] && cp /tmp/.w532cmd "/w619/out/$c.log"
done < /w619/cases
"""


def write(path, text, binary=False):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb" if binary else "w", **({} if binary else {"encoding": "utf-8", "errors": "surrogateescape"})) as f:
        f.write(text)


def run_ref(ref_text, chunk, tmpl):
    """the reference script over one chunk of cases in one box -> {name: (argv list | None, mib bytes | None, logger lines)}"""
    tmp, box = vie.make_box(vie.RFS)
    try:
        with open(os.path.join(box, "etc/config/gpon")) as f:
            pristine = f.read()
        tree = vie.work_tree()
        tree["etc/init.d/omcid.sh"] = ref_text
        tree["lib/falcon.sh"] = open(FALCON_REF).read()        # W1036: the r653 reference's sourced library (FALCON_REF)
        vie.apply_tree(box, tree, set(tree))
        vie.install_stubs(box)
        vie.reset_box(box, pristine, {}, {}, ())
        for n, t in tmpl.items():
            vie.write(box, "etc/mibs/" + n, t)
        keys = []
        for i, (name, files, rem) in enumerate(chunk):
            key = "c%03d" % i
            keys.append(key)
            for rel, txt in files.items():
                write(os.path.join(box, "w619/in", key, rel), txt)
            if rem:
                vie.write(box, "w619/rm." + key, "\n".join(rem) + "\n")
        vie.write(box, "w619/cases", "\n".join(keys) + "\n")
        vie.write(box, "w619/run.sh", DRIVER)
        vie.chroot_run(box, "/bin/sh /w619/run.sh", False, timeout=1800, what="omcid.sh reference cases")
        res = {}
        od = os.path.join(box, "w619/out")
        for key, (name, _, _) in zip(keys, chunk):
            lp, mp = os.path.join(od, key + ".log"), os.path.join(od, key + ".mib")
            log = open(lp, encoding="latin-1").read() if os.path.exists(lp) else ""   # bytes as bytes, as the dump's
            mib = open(mp, "rb").read() if os.path.exists(mp) else None
            argv, decisions = None, []
            for l in log.splitlines():
                stub, args = vie.stub_line(l)
                if stub == "ubus" and args[:3] == ["call", "service", "set"] and len(args) >= 4:
                    try:
                        js = json.loads(args[3])
                    except ValueError:
                        continue
                    for inst in (js.get("instances") or {}).values():
                        if inst.get("command"):
                            argv = inst["command"]
                elif stub == "logger" and args[:2] == ["-t", "[omcid]"] and len(args) >= 3 and DECISION.match(args[2]):
                    decisions.append(args[2])
            res[name] = (argv, mib, decisions)
        return res
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


def host_case(work, idx, files, rem, ref, tmpl_dir):
    d = os.path.join(work, "c%03d" % idx)
    if os.path.exists(d):
        shutil.rmtree(d)
    for rel, txt in files.items():
        if rel not in rem:
            write(os.path.join(d, rel), txt)
    os.makedirs(os.path.join(d, "etc"), exist_ok=True)
    os.symlink(tmpl_dir, os.path.join(d, "etc", "mibs"))
    if ref[1] is not None:
        write(os.path.join(d, "tmp/omcid_mib.ini"), ref[1], binary=True)
    return d


def dump(tool, root, argv):
    p = subprocess.run([tool, "--root", root, "--"] + argv, capture_output=True)
    return p.returncode, p.stdout.decode("latin-1"), p.stderr.decode("latin-1")


def lay_out(work, cl, refs, tmpl_dir):
    """the host case dirs (inputs + the reference's working copy) -> [dir]"""
    out = []
    for i, (name, files, rem) in enumerate(cl):
        if refs[name][0] is None:
            broken("case %s: the reference started no omcid (no procd command)" % name)
        out.append(host_case(work, i, files, rem, refs[name], tmpl_dir))
    return out


def par(fn, items, jobs):
    with ThreadPoolExecutor(max(1, jobs)) as ex:
        return list(ex.map(fn, items))


def ref_dumps(tool, cl, refs, dirs, jobs):
    """the reference side: the script's argv, -p its working copy (or the template), loaded as it is"""
    return par(lambda i: dump(tool, dirs[i], refs[cl[i][0]][0][1:]), range(len(cl)), jobs)


# TASKS #621 (W797): the IDENTITY bytes are not compared here. r653's omcid.sh wrote the decoded texts into the template
# (7b.1 / 7b.3) and on the unit the inits then overwrote the vendor / equipment ids with the EEPROM config_onu wrote and the
# answer rules rewrote the version / tm option / ME 7 — the template level was never what the OLT got. Since #621 omcid sets
# the identity itself with the bytes the OLT got from r657, which `make test-ident-matrix` (src/omcid/identequiv/) proves
# against r657's own code + rules. Masked on both sides: ONU-G 256/0 attrs 1-2, ONU2-G 257/0 attr 1, every ME 6 attrs 4 / 5 / 9
# — in the loader's creates, the MIB and the upload. The script's "Patching MIB identity" decision line has no counterpart:
# omcid does not say it (W1403: with the model texts' filler it held at every start), so it is left out of the reference's lines.
ID_SIZES = {256: [4, 14, 8, 1, 1, 1, 1, 1, 1, 24, 12, 1, 2], 257: [20, 1, 2, 1, 1, 2, 1, 1, 2, 4, 2, 1, 2, 2],
            6: [1, 1, 8, 14, 4, 1, 1, 1, 20, 1, 1, 1, 1, 4]}
ID_ATTRS = {256: (1, 2), 257: (1,), 6: (4, 5, 9)}


def id_spans(cls, mask=0xffff, base=0):
    """the identity attributes' byte spans of class cls in an image (mask 0xffff) or an upload chunk (its mask)"""
    out, off = [], base
    for a, n in enumerate(ID_SIZES[cls], 1):
        if mask & (0x8000 >> (a - 1)):
            if a in ID_ATTRS[cls]:
                out.append((off, off + n))
            off += n
    return out


def mask_hex(h, spans):
    h = list(h)
    for a, b in spans:
        for i in range(2 * a, min(2 * b, len(h))):
            h[i] = "-"
    return "".join(h)


def mask_ident(lines):
    out = []
    for l in lines:
        w = l.split(" ")
        if w[0] in ("create", "me") and len(w) >= 5 and w[1].isdigit():
            cls, inst = int(w[1]), int(w[2])
            if cls in ID_SIZES and (cls == 6 or inst == 0):
                w[4] = mask_hex(w[4], id_spans(cls))
        elif w[0] == "upload" and len(w) >= 3 and len(w[2]) == 64:
            c = bytes.fromhex(w[2])
            cls, inst, mask = c[0] << 8 | c[1], c[2] << 8 | c[3], c[4] << 8 | c[5]
            if cls in ID_SIZES and (cls == 6 or inst == 0):
                w[2] = mask_hex(w[2], id_spans(cls, mask, 6))
        out.append(" ".join(w))
    return out


# W855 — the cases where OUR omcid knowingly differs from the r653 script, on the options axis only: a stored log level 5-7 (the
# script passed it on as -d 5..7; omcid's setter takes 0..4, so it was ignored — dbg=-1 as the parser now leaves it — while the
# status said 5). Ours reads only 0..4 (omcid_config.h OMCID_LOG_LEVEL_MAX): such a text is the default -d 3, logged and in the
# status. Each row: case name -> (the reference's dbg, ours' dbg); every OTHER option, the MIB and the ioctl stream must still
# be equal, and the row must still differ as declared (a row that no longer differs is reported).
OPTS_FIX = {"x:log5": ("-1", "3"), "x:log7": ("-1", "3"), "x:log_blank": ("-1", "3"),
            "vie:mib_uci": ("-1", "3")}   # vie:mib_uci stores level 7


def judge(tool, cl, refs, dirs, rdumps, jobs, quiet=False):
    """-> (failing case names, stats); the in-code side: no argv at all"""
    ndumps = par(lambda d: dump(tool, d, []), dirs, jobs)
    fails, st = [], {"cases": 0, "transformed": 0, "mes": 0, "uploads": 0, "ioctls": 0, "creates": 0}
    pick = lambda ls, k: [l for l in ls if l.startswith(k + " ")]
    for i, (name, files, rem) in enumerate(cl):
        ref = refs[name]
        (rrc, rout, rerr), (nrc, nout, nerr) = rdumps[i], ndumps[i]
        errs = []
        if rrc != 0:
            errs.append("the reference's MIB did not build (rc %d): %s %s" % (rrc, rout[-300:], rerr[-300:]))
        if nrc != 0 and not errs:
            errs.append("the in-code MIB did not build (rc %d): %s %s" % (nrc, nout[-300:], nerr[-300:]))
        rl, nl = mask_ident(rout.splitlines()), mask_ident(nout.splitlines())
        if not errs:
            ro, no = pick(rl, "opts"), pick(nl, "opts")
            if name in OPTS_FIX:
                want_r, want_n = OPTS_FIX[name]
                dr = re.search(r"\bdbg=(-?\d+)", ro[0] if ro else "")
                dn = re.search(r"\bdbg=(-?\d+)", no[0] if no else "")
                if not dr or not dn or (dr.group(1), dn.group(1)) != (want_r, want_n):
                    errs.append("options (declared W855 difference): reference dbg=%s, in-code dbg=%s, want %s / %s" % (
                        dr and dr.group(1), dn and dn.group(1), want_r, want_n))
                ro = [re.sub(r"\bdbg=-?\d+", "dbg=*", x) for x in ro]
                no = [re.sub(r"\bdbg=-?\d+", "dbg=*", x) for x in no]
            if ro != no:
                errs.append("options: reference %s, in-code %s" % (pick(rl, "opts"), pick(nl, "opts")))
            npath = (pick(nl, "path") or ["path ?"])[0][5:]
            used = [x[len("Use OMCI mib file: "):] for x in ref[2] if x.startswith("Use OMCI mib file: ")]
            if used != [npath]:
                errs.append("template: in-code %s, the reference logged %s" % (npath, used))
            for k in ("create", "me", "ioctl", "upload", "error"):
                a, b = pick(rl, k), pick(nl, k)
                if a != b:
                    bad = [j for j in range(max(len(a), len(b))) if (a[j:j + 1] or [None]) != (b[j:j + 1] or [None])]
                    errs.append("%s: %d line(s) differ (%d vs %d), first #%d\n        ref  %s\n        ours %s" % (
                        k, len(bad), len(a), len(b), bad[0], (a[bad[0]:bad[0] + 1] or ["-"])[0][:200],
                        (b[bad[0]:bad[0] + 1] or ["-"])[0][:200]))
            nd = [l[len("log [omcid] "):] for l in nl if l.startswith("log [omcid] ") and
                  DECISION.match(l[len("log [omcid] "):])]
            rd = [x for x in ref[2] if not x.startswith("Patching MIB identity")]
            if nd != rd:
                errs.append("decision lines: reference %s, in-code %s" % (rd, nd))
            st["mes"] += len(pick(nl, "me"))
            st["creates"] += len(pick(nl, "create"))
            st["uploads"] += len(pick(nl, "upload"))
            st["ioctls"] += len(pick(nl, "ioctl"))
            if ref[1] is not None:
                st["transformed"] += 1
        st["cases"] += 1
        exp = EXPECTED.get(name)
        if exp and not errs:
            errs = ["declared different (%s) but equal: the declaration is stale" % exp]
        elif exp:
            errs = []
        if not quiet:
            print("  %-4s %-44s %s%s" % ("ok" if not errs else "FAIL", name,
                                         ref[0][ref[0].index("-p") + 1] if "-p" in ref[0] else "-",
                                         ("  (expected: %s)" % exp) if exp and not errs else ""))
            for e in errs:
                print("      " + e)
        if errs:
            fails.append(name)
    return fails, st


def build_dump(cc, pure, srcs, out):
    cmd = cc.split() + ["-Wl,--wrap=mib_me_create_ex", "-o", out, os.path.join(HERE, "mibdump.c")] + srcs + pure.split()
    p = subprocess.run(cmd, capture_output=True, text=True, cwd=OMNG)
    return p.returncode, p.stderr


def main():
    if sys.argv[1:2] == ["--check-declared"]:
        sys.exit(check_declared())
    ap = argparse.ArgumentParser(add_help=True)
    ap.add_argument("--dump", required=True)
    ap.add_argument("--ref", default=REF)
    ap.add_argument("--work")
    ap.add_argument("--only")
    ap.add_argument("--jobs", type=int, default=max(1, min(8, os.cpu_count() or 1)))
    ap.add_argument("--mutants", action="store_true")
    ap.add_argument("--host-cc")
    ap.add_argument("--pure")
    ap.add_argument("-v", "--verbose", action="store_true")
    try:
        a = ap.parse_args()
    except SystemExit as e:
        sys.exit(3 if e.code else 0)
    if a.mutants and not (a.host_cc and a.pure):
        print("--mutants needs --host-cc and --pure")
        sys.exit(3)
    if not os.path.isfile(a.ref):
        broken("no reference script " + a.ref)
    import hashlib
    if not os.path.isfile(FALCON_REF) or hashlib.md5(open(FALCON_REF, "rb").read()).hexdigest() != FALCON_MD5:
        broken("the pinned reference library %s is missing or not r653's /lib/falcon.sh (md5 %s)" % (FALCON_REF, FALCON_MD5))
    raw = open(a.ref, "rb").read()
    used = [f for f in FALCON_FNS if re.search(r"\b%s\b" % f, raw.decode("latin-1"))]
    if used:
        broken("the reference script calls %s of /lib/falcon.sh: the pinned library is then an input, not its environment" % used)
    if a.ref == REF and hashlib.md5(raw).hexdigest() != REF_MD5:
        broken("the pinned reference %s is not the r653 omcid.sh (md5 %s)" % (a.ref, REF_MD5))
    ref_text = raw.decode()
    if ref_text.count(RD_OFF_NEEDLE) != 1:
        broken("the reference's 7b.5 test (%r) is not there exactly once" % RD_OFF_NEEDLE)
    ref_text = ref_text.replace(RD_OFF_NEEDLE, RD_OFF_REPL)
    if ref_text.count(LCT_NEEDLE) != 1:
        broken("the reference's Phase 4 read (%r) is not there exactly once" % LCT_NEEDLE)
    if not os.access(a.dump, os.X_OK):
        broken("no dump tool " + a.dump)
    if not os.path.isdir(vie.RFS):
        broken("no staging rootfs %s (VIE_ROOTFS)" % vie.RFS)
    tmpl = msc.templates()
    with open(os.path.join(vie.RFS, "etc/config/gpon")) as f:
        pristine = f.read()
    cl = cases(pristine, a.only)
    if not cl:
        broken("zero cases")
    if not a.only:
        undeclared = declared_gone(cl)
        if undeclared:
            broken("EXPECTED declares a difference for case(s) that do not exist (renamed or removed): " + ", ".join(undeclared))
    work = a.work or tempfile.mkdtemp(prefix="mib_build_equiv_")
    os.makedirs(work, exist_ok=True)
    tmpl_dir = os.path.join(work, "mibs")
    if os.path.exists(tmpl_dir):
        shutil.rmtree(tmpl_dir)
    os.makedirs(tmpl_dir)
    for n, t in tmpl.items():
        write(os.path.join(tmpl_dir, n), t)
    print("[mib_build_equiv] %d case(s) (%d mib_slot_check, %d vendor_init_equiv omcid.sh, %d of its own), %d templates; "
          "reference %s (7b.5 off: D35); %s" % (len(cl), sum(1 for c in cl if c[0].startswith("msc:")),
                                                sum(1 for c in cl if c[0].startswith("vie:")),
                                                sum(1 for c in cl if c[0].startswith("x:")), len(tmpl), a.ref, vie.RFS))
    n = max(1, min(a.jobs, len(cl)))
    chunks = [cl[i::n] for i in range(n)]
    refs = {}
    with ThreadPoolExecutor(n) as ex:
        for r in ex.map(lambda c: run_ref(ref_text, c, tmpl), chunks):
            refs.update(r)
    dirs = lay_out(os.path.join(work, "cases"), cl, refs, tmpl_dir)
    rdumps = ref_dumps(a.dump, cl, refs, dirs, a.jobs)
    fails, st = judge(a.dump, cl, refs, dirs, rdumps, a.jobs)
    print("[mib_build_equiv] %d case(s), %d with a working copy; compared %d loader creates, %d MEs, %d upload rows, %d ioctls"
          % (st["cases"], st["transformed"], st["creates"], st["mes"], st["uploads"], st["ioctls"]))
    rc = 0
    if fails:
        print("[mib_build_equiv] FAIL: %d case(s): %s" % (len(fails), ", ".join(fails[:12])))
        rc = 1
    else:
        print("[mib_build_equiv] PASS")
    if a.mutants:
        # the reference dumps are the argv start (no transform stage, no resolver): computed once with the real tool
        ok = True
        pure = a.pure.split()
        for k, (label, fn, needle, repl) in enumerate(MUTANTS, 1):
            src = os.path.join(OMNG, "src/omcid", fn)
            text = open(src).read()
            if text.count(needle) != 1:
                print("  FAIL mutant %d (%s): the needle matches %d times, not once" % (k, label, text.count(needle)))
                ok = False
                continue
            md = os.path.join(work, "mut%02d" % k)
            os.makedirs(md, exist_ok=True)
            mpath = os.path.join(md, fn)
            open(mpath, "w").write(text.replace(needle, repl))
            srcs = [mpath if os.path.abspath(os.path.join(OMNG, s)) == src else s for s in pure if s.endswith(".c")]
            others = " ".join(s for s in pure if not s.endswith(".c"))
            tool = os.path.join(md, "omcid_mibdump")
            brc, berr = build_dump(a.host_cc, others, srcs, tool)
            if brc != 0:
                print("  FAIL mutant %d (%s): did not compile: %s" % (k, label, berr[-400:]))
                ok = False
                continue
            mf, _ = judge(tool, cl, refs, dirs, rdumps, a.jobs, quiet=True)
            print("  %s mutant %d: %s -> %d case(s) FAIL" % ("ok  " if mf else "FAIL", k, label, len(mf)))
            ok = ok and bool(mf)
            if mf:
                shutil.rmtree(md, ignore_errors=True)
        print("[mib_build_equiv] mutants %s" % ("PASS (every one caught)" if ok else "FAIL"))
        if not ok:
            rc = rc or 1
    if rc == 0 and not a.work:
        shutil.rmtree(work, ignore_errors=True)
    sys.exit(rc)


if __name__ == "__main__":
    main()
