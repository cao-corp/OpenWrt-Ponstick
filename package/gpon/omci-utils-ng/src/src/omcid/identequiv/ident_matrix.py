#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
r"""ident_matrix.py --base OMNG_TREE --work DIR [--new OMNG_TREE] [--mibs DIR ...] [--only NAME] [--list] [-v]
   ident_matrix.py ... --mutants
— TASKS #621 Step 3's proof (DESIGN_NATIVE_CONFIG §5 Step 3, "the identity matrix"): for every identity configuration, does
the identity the OLT receives from OUR omcid configuring itself from UCI (this tree: omcid sets every identity attribute, the
identity rules gone from 00-answers.rules) equal, byte for byte, what r657 sent — r657's omcid reading the EEPROM config_onu
wrote, its transform stage (omcid.sh 7b), and r657's shipped answer rules rewriting its answers in the in-process library?
(Since W1189 the NEW side's configuration is the one the upgrade's migration leaves — w1189_migrate: the software versions'
switch gone, a version it held off deleted — so every row still compares what a unit sends before and after the upgrade.)

HOW: omcid_identdump (identdump.c) is built TWICE from the two trees' own PURE sources with their own flags (printvars.mk asks
each tree's Makefile): the BASE tree is r657's omci-utils-ng (a `git archive` of the r657 commit), the NEW one this tree. Per
case it lays out a unit root — /etc/config/gpon, the U-Boot env (image versions, the LOID pair, mib_file), the A2 EEPROM page
set, the templates — and runs:
  r657  = base dump, the EEPROM AS config_onu LEAVES IT (the CO MODEL below: id_anchor at boot, id_apply_field —
          config_onu.c), the rules dir = r657's src/rules/files (+ /etc/config/omci_rules for a case that switched a shipped
          identity rule on: me6-identity(-space), which the new tree's card identity 'all' replaces);
  new   = new dump, the SAME EEPROM, the new rules dir (config_onu keeps writing the EEPROM: the anchor of #559 and the HOST's
          view of A2 page 0x72 — W797); the case's card identity (r657's gpon.onu.cp_hw_ver_sync) is stated where this tree
          reads it — an item card_identity of a custom profile's `list policy` (O3_RETIRED below);
  new0  = new dump, the EEPROM config_onu found BEFORE (never wrote), for a case whose vendor and equipment id are configured
          and writable: omcid no longer needs config_onu's write.
Each prints every Get answer of ONU-G (masks over attrs 1-4, 1-9, 10, 11), ONU2-G, every ME 6, ME 7 0/1, ME 65530 and the whole
baseline MIB upload, as the 40 message bytes after the rules. PASS = r657 == new (and == new0 where it applies) on every line,
except the EXPECTED rows below (each a knowing difference with its reason, matched by case name and the attribute bytes).
Scenarios: `boot` (config_onu init: id_anchor fills an ABSENT vendor / equipment id from a non-empty stored field, then
id_apply) and `reload` (a Save & Apply: id_apply alone — an absent option reads as '' and clears the field). No old-format
case (#658 D2, W908 / W906: config_onu and omcid apply a pre-D17 file — mib_customized present, or stock's default triple — as
it is, where r657 migrated it and kept the EEPROM's ids; upgrades keep settings from r604 on, whose files are past it).
THE LOID PAIR (D37, W804: ONU-G attrs 10 / 11, ME 65530 attrs 2 / 3 — r657's omcid reads the env, ours the configuration first):
the env each side's omcid reads is what ITS chain leaves (the CRED MODEL below: config_onu writes the LOID / LOID password /
PLOAM password into the EEPROM with `sfp_i2c -i9/-i10/-i11` — the auth-mode byte A2[232] and #586's clear rule, sfp_img.c
sfp_loid_write_mode — and `sfp_i2c -g` mirrors the mode's fields into the env, sfp_i2c.c get_gpon_sn: r657's chain; OURS since
W922 (TASKS #657 D2 step 2) writes no env from the EEPROM — config_onu's anchors_persist writes the configured pair and leaves an
unconfigured one's env copy alone: cred_env's `new` branch). `boot` = config_onu
init (both trees); `reload` = the LOID pair just saved in LuCI, from the booted state: r657's config_onu rewrote each changed
field whose env copy differed (apply_loid(false), the PLOAM password untouched), ours (W798 creds_reconcile) ends at init's
image. The EEPROM's credential area BEFORE is `host` (LOID mode holding the env fixture's pair: a LOID the host wrote) unless
a case names `fresh` (mode 0, empty). THE ONE KNOWING DIFFERENCE (EXPECTED, D37): where r657's chain lost a configured pair
(a PLOAM password configured too: `-g` in mode 2 deletes omci_loid / omci_lpwd at every boot), ours sends it — and what it
sends must equal, byte for byte, r657's own dump with the configured pair in the env (`r657+pair`, r657 after a LuCI LOID
change); a run whose env r657's chain already filled must PASS outright.
`restart` (W1165, TASKS #747; the LOID cases that configure nothing of the identity): omcid (re)started on a configuration
no config_onu run has applied — a hand edit of /etc/config/gpon, then omcid's procd respawn or the monitor's restart; a Save &
Apply's re-registration before config_onu's env write; an env config_onu cannot write. The EEPROM and the env are the ones
before (the fixture's pair on `host`, none on `fresh`) on both sides: r657's omcid sent the env's pair, ours the configured one
(D37, against `r657+pair`). It is the run in which omcid's configured read is the only thing between the option and the wire:
after `boot` / `reload` ours' config_onu has written the configured pair into the env, so an omcid reading the env only sent
the same bytes and the configured read's mutants survived (TASKS #747: the matrix had no such case after W922).
The wire is all it compares: that the traffic management option is PRESENTED and the MIB keeps the template's (omcid's QoS
reads it) is omcid_test t_eq_ident's, with its cli_mutants.py mutant.
--mutants: each MUTANT (one needle of the new tree's omcid_config.c / omcid_me_equip.c / omcid_me_misc.c / omcid_me_swimage.c /
src/common/omng_loid.h) must make at least one case FAIL; a check that never failed is no evidence. `make
test-ident-matrix-mutants` (MUTANT_TESTS) runs them in the tester-release suite: until W1165 only the control ran in a suite,
and five mutants rotted unseen (TASKS #747).
Exit: 0 PASS · 1 a case differs (printed) · 2 BROKEN PROBE (a build failed, a dump failed, zero cases, a mutant that did not
compile or matched its needle not exactly once, the base tree missing) · 3 usage.
LIMITATIONS: baseline frames only — r657's rule engine never touched an extended (0x0B) answer, the new identity is in
extended answers too (a knowing difference, not measured here); no OLT identity and no OLT-pushed ME 7 image (the rules'
olt_image hold is omcid_test t_swdl_ident_presented's); a LOID with a newline is not exercised (the env fixture is one line
per variable — omcid_test t_cfg_loid covers it); the CRED MODEL is sfp_i2c's and config_onu's credential rules re-stated in
Python (cited per function), with a readable env and nPassword absent from it; the CO MODEL is config_onu's identity rules re-stated in Python (config_onu.c
id_anchor / id_desired / id_apply_field, cited per function), proved separately by ident_test.py on the real
binary — not executed here; the rules' gpon text is read with omci_ngd's own pattern parse (ngd_uci_raw) from the SAME file.
"""
import argparse, os, re, shutil, subprocess, sys, tempfile
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
OMNG = os.path.abspath(os.path.join(HERE, "..", "..", ".."))
# (RULES_POL, TASKS #658 W907: the policy stage the rules run in — empty on r657's tree, whose identdump applies the bank)
VARS = ["HOSTCC", "HOST_TEST_FL", "OMCID_INC", "OMCID_PURE_SRC", "PURE_SRC", "RULES_PURE", "RULES_NGD", "RULES_POL", "RULES_INC"]


# (case name pattern, the line kind, why) — r657 != new is expected on these lines only. Each is a knowing difference.
# A row: (case-name pattern, why[, run pattern]) — the run pattern (W1334 part O2) narrows a row to the runs of the case that
# differ (the run tag `case|template|OMCC|A2|boot-or-reload`): a case whose other runs send what r657 sent is declared run by run
EXPECTED = [
    (r"^pad_equip_long_escape", "ident_pad space + an equipment id of 20 \\xHH escapes (80 characters): r657's rule engine "
     "read the text through omci_ngd's 64-byte buffer and decoded the first 63 characters; omcid decodes the whole text "
     "(DEVIATIONS §G 'ONE identity mechanism')"),
    # W1036 (R2 #8: ONE whitespace rule, gpon_keys.h BLANKS): a blank at either end is never part of a value. r657 sent these
    # three texts RAW — lib_hook's ONU-G version " V1 ", the answer rule's equipment id " MOD" with ident_pad space, the rule's
    # text compare of tm_option " 1" (no match: the template's) — while its config_onu trimmed the same options for the EEPROM
    # (vendor / equipment id: " HWTC " / " HG8245 " are equal here). omcid now reads every option trimmed: "V1", "MOD" space-padded,
    # tm_option 1 (DEVIATIONS §G "The option readers share THE validator's rules")
    (r"^ver__V1_$", "W1036 BLANKS: ont_version ' V1 ' is 'V1' (r657: lib_hook's raw text)"),
    (r"^pad_both_space$", "W1036 BLANKS: equipment_id ' MOD\\0' is 'MOD' — and since W1334 part O2 zero-filled: gpon.onu.ident_pad "
     "is read no more (r657: the rule's raw text, blank-filled)"),
    # (W1334 part O2: tm__1's row went — gpon.onu.tm_option is read no more, so ' 1' and r657's missed compare send the same: the
    # template's)
    # W1189 (§1.4 R3 note, §2 G4): a typed software version applies — the switch beside it is gone. A version stored with NO
    # switch at all (never the old page's doing: it wrote the switch with every version) was not sent by r657 and is now
    (r"^sw_noflag$", "W1189: omcid_version 'V1' with no mod_omcid switch stored is presented on ME 7 (r657: the switch absent "
     "= off, the boot loader's image versions)"),
    # W1334 §5.6 (step 6, part O2): THE OWNER'S TWO LAYERS. C2 ("Unit overrides"): a unit's identity text is taken by THE
    # validator alone (gk_check, the identity grammar's lo 1) — no value is "not set" by its first byte: a text with a zero byte
    # before its last, one longer than its field, one of zero bytes only is refused, named, and the next layer applies (here the
    # module's own: the EEPROM's, the boot loader's versions); r657 sent what its rule engine read of it (cut, or from the 0x00)
    (r"^(ver__0V1|pad_first0_(nul|empty|space|SPACE)|all_first0|ver_ABCDEFGHIJKLMNOP|sw_long|sw_esc)$",
     "W1334 §5.6 C2 (part O2): THE validator alone takes a unit's text — a zero byte before its last, a text longer than its "
     "field, zero bytes only are refused and the module's own applies (r657: the raw text read up to the field / the 0x00)"),
    # ... and gpon.onu.ident_pad, read no more: a value is typed with its own padding, the model's padding fills what it leaves —
    # this matrix has no model: zeros. (gpon.onu.tm_option's rows went with part T18: the owner's TM option is the custom
    # profile's cell 256.4, and the NEW side states the case's value there — O2_CELLS — so it sends what r657 sent)
    (r"^pad_none_space$", "W1334 §5.6 (part O2): gpon.onu.ident_pad is read no more — the EEPROM's own equipment id keeps its "
     "bytes, zero-filled (r657: blank-filled) — where the EEPROM holds one (A2 stored, at boot)", r"\|stored\|boot$"),
    (r"^(pad_(ver|equip)_space|sw12_space|mig_sw_base_off_space|mig_me6s_space|mig_me6_cp1_space|all_all3_space)$",
     "W1334 §5.6 (part O2): gpon.onu.ident_pad is read no more — the identity texts keep their own bytes, zero-filled (r657: "
     "blank-filled)"),
    (r"^pad_long_space$", "W1334 §5.6 (part O2): gpon.onu.ident_pad is read no more — an equipment id of 22 characters no longer "
     "fits a padding rule that cut it: THE validator refuses it and the EEPROM's applies (r657: cut to 20, blank-filled)"),
    (r"^equip__0$", "W1334 §5.6 C2 (part O2): an equipment id of zero bytes only is refused and the EEPROM's own applies — "
     "differs from r657 only where the EEPROM holds another (A2 stored, at boot: r657's config_onu had written its default "
     "SPGMAC over it)", r"\|stored\|boot$"),
    # W1446 IDR (THE CARD-IDENTITY DERIVATION, omcid_config.c card_resolve): the presets 1 and all are maps over ONE source rule —
    # ont_version is the 256.2 in force, never the stock text "CC4.A" (7b.3's rule, kept for every preset). r657 applied that rule
    # to '1' alone: its me6-identity ('all') laid CC4.A on every circuit pack. Ours lays no version there (the template's); the
    # vendor id and equipment id of 'all' are laid as before
    (r"^all_cc4a$", "W1446 IDR: card identity 'all' with ont_version 'CC4.A' — the ont_version source never derives the stock text "
     "(7b.3's rule, now one rule for every preset): the circuit packs keep their template's version (r657: me6-identity laid "
     "CC4.A under 'all')"),
    (r"^full$", "W1334 §5.6 (part O2): gpon.onu.ident_pad is read no more — the texts zero-filled (r657: ident_pad space; its "
     "card identity and TM option are the custom profile's, O3_RETIRED / O2_CELLS, and equal r657's)"),
]


# THE ONE LINE KIND r657 != new on every case (not an identity difference): W1163 (TASKS #736) added G.988's ME 347 attribute 15
# (relay agent options) to omcid's model, uploaded where no persona says its OEM lacks it — r657's upload line of ME 347 with mask bit
# 0x0002 added and its value 0, every other byte the same. Matched by its exact form; any other change of the line still FAILs.
W1163_WHY = ("W1163 (TASKS #736): ME 347's upload carries G.988's attribute 15 (relay agent options, 0) where no persona's OEM lacks "
             "it — a model change, not an identity one")


def expected_row(row, name, tag):
    """an EXPECTED row names this run: its case pattern matches the case and its run pattern (if any) the run tag"""
    return re.search(row[0], name) is not None and (len(row) < 3 or re.search(row[2], tag) is not None)


def w1163_line(la, lb):
    """r657's line la and ours lb: the ME 347 upload (MIB upload next answer) with attribute 15 added, nothing else changed"""
    pa, pb = la.split(" "), lb.split(" ")
    if len(pa) != 3 or len(pb) != 3 or pa[:2] != pb[:2] or pa[0] != "upload" or len(pa[2]) != len(pb[2]):
        return False
    a, b = pa[2], pb[2]
    # header (16 hex: TCI, type, device id, class 2, instance) · content: class 347 (015b), instance, mask, values
    if a[16:20] != "015b" or a[:24] != b[:24] or a[28:] != b[28:]:
        return False
    ma, mb = int(a[24:28], 16), int(b[24:28], 16)
    return not ma & 0x0002 and mb == ma | 0x0002


W922_WHY = ("W922 (TASKS #657 D2 step 2): an env LOID pair beside a configured PLOAM password, the configuration naming none it "
            "takes (absent, blank or refused) — r657's `sfp_i2c -g` deleted it from the env at every boot (the image holds one auth "
            "mode: the password's), ours writes no env from the EEPROM and config_onu leaves an unconfigured credential's anchor "
            "alone, so omcid sends the env's (D37: the env where the configuration names none), byte-equal to r657 given that env "
            "(DEVIATIONS §G 'one store per identity value')")
RESTART_WHY = ("D37 (W804) on `restart`: omcid (re)started on a LOID pair no config_onu run has written to the env (a hand "
               "edit of /etc/config/gpon, then omcid's procd respawn or the monitor's restart; a Save & Apply's re-registration "
               "before config_onu's env write; an env config_onu cannot write) — r657's omcid sent the env's pair, ours sends "
               "the configured one, byte-equal to r657 with that pair in the env (DEVIATIONS §G 'ONE identity mechanism')")
D37_WHY = ("D37 (W804): a LOID pair configured beside a PLOAM password — r657's boot chain dropped it (config_onu init writes "
           "the PLOAM password last, the auth mode A2[232] ends at 2, `sfp_i2c -g` deletes omci_loid / omci_lpwd); ours sends "
           "it at every boot, byte-equal to r657 with the pair in the env (DEVIATIONS §G 'ONE identity mechanism')")


# an r657 chain DEFECT the matrix found (W804, CRED MODEL — INFERENCE from sfp_i2c.c / sfp_img.c / r657's config_onu.c, not
# run on a unit): on a unit with a PLOAM password, the PLOAM password shares the LOID field's first 10 bytes A2[191..200]; a
# Save & Apply that rewrote the LOID PASSWORD (after the LOID itself, if that was a text sfp_i2c cannot hold — a byte >= 0x80
# is a CLEAR, #586, which puts the PLOAM bytes back into the field) switched the image to LOID mode (A2[232] = 1) while the
# LOID field still held the PLOAM password, and `sfp_i2c -g` mirrored that field into omci_loid — so r657 sent the PLOAM
# password's bytes as the LOID until the next boot. Ours never reads that env copy for a configured option, and W798's reload
# ends at init's image (mode 2). case -> the PLOAM password r657 sent as the LOID (every differing line: r657 carries it,
# ours does not).
R657_PW_AS_LOID = {"loid_utf8_pw": "1234567890", "lpwd_only_pw": "1234567890"}
R657_PW_WHY = ("an r657 defect not copied (W804): after this Save & Apply r657 sent the PLOAM password's bytes as the LOID "
               "(they share A2[191..200]; the LOID-password write put the image in LOID mode and `sfp_i2c -g` mirrored the "
               "field into omci_loid); ours sends the configured pair only")


def broken(msg):
    print("BROKEN PROBE: " + msg)
    sys.exit(2)


# ------------------------------------------------------------------------------------------------ the identity grammar
def decode(text, cap=None):
    """omng_ident_decode: the bytes of the WHOLE text (\\0, \\xHH, else the byte itself)"""
    out, i, b = bytearray(), 0, text.encode("latin-1")
    while i < len(b):
        if b[i:i + 2] == b"\\0":
            out.append(0)
            i += 2
        elif b[i:i + 2] == b"\\x" and i + 3 < len(b) + 0 and re.match(rb"[0-9a-fA-F]{2}", b[i + 2:i + 4]):
            out.append(int(b[i + 2:i + 4], 16))
            i += 4
        else:
            out.append(b[i])
            i += 1
    return bytes(out)


def field(text, n):
    d = decode(text)
    return (d + bytes(n))[:n]


def render(b):
    """omng_ident_render"""
    end = len(b)
    while end and b[end - 1] == 0:
        end -= 1
    o = []
    for c in b[:end]:
        o.append("\\x%02x" % c if c < 0x20 or c > 0x7e or c == 0x5c else chr(c))
    return "".join(o)


def co_trim(s):
    return s.strip(" \t\r\n")


# ------------------------------------------------------------------------------------------------ the CO MODEL (config_onu)
FIELDS = [("vendor_id", 532, 4, b"SPGA"), ("equipment_id", 512, 20, b"SPGMAC")]


def eff(b, dflt):
    return b if b[0] else (dflt + bytes(len(b)))[:len(b)]


def present(uci):
    """the options a reader SEES: libuci's parser (and ucf's model of it, lib/ucf/ucf.c set_option) drops an option whose
    value is empty — `option vendor_id ''` is ABSENT to config_onu and to omcid alike"""
    return {k: v for k, v in uci.items() if v != ""}


def co_model(uci, a2, scenario):
    """the UCI and the A2 image config_onu leaves: (uci', a2'). boot = id_anchor then id_apply; reload = id_apply"""
    uci, a2 = present(uci), bytearray(a2)
    if scenario == "boot":                                    # id_anchor: an ABSENT option takes a non-empty stored field
        for key, off, n, _ in FIELDS:
            if key in uci:
                continue
            cur = bytes(a2[off:off + n])
            if cur[0]:
                uci[key] = render(cur)
    for key, off, n, dflt in FIELDS:                           # id_apply_field
        text = co_trim(uci.get(key, ""))
        d = decode(text)
        if any(d[n:]):                                         # omng_ident_fits
            continue
        want = (d + bytes(n))[:n]
        z = want.find(0)
        if z >= 0 and any(want[z:]):                           # omng_ident_tail_zero
            continue
        if eff(want, dflt) != eff(bytes(a2[off:off + n]), dflt):
            a2[off:off + n] = want
    return uci, bytes(a2)


# ------------------------------------------------------------------------------------------------ the CRED MODEL (D37, W804)
# the EEPROM's credential area A2[191..232] as 42 bytes: the LOID field 191..214 (sfp_fields[9]), the LOID password 215..226
# ([10]), the PLOAM password 191..200 ([11], overlapping the LOID), the auth mode 232 (index 41)
CF = {9: (0, 24), 10: (24, 12), 11: (0, 10)}
CRED_KEYS = (("omci_loid", 9, 24), ("omci_lpwd", 10, 12))


def cred_before(kind):
    """the credential area before config_onu runs: `host` = LOID mode holding BASE_ENV's pair (a LOID the host wrote, which
    `-g` mirrored into the env fixture; sfp_i2c pads a field with 0x00); `fresh` = stock's built-in default A2 (stock2's
    sfp_i2c @0x406a3c, = sfp_defaults.h sfp_default_a2: 0xff over 191..226, 0x00 over 227..230, the mode byte 0xff) and an env
    without the pair"""
    if kind == "host":
        img = bytearray(42)
        img[0:11] = b"ENVLOID0001"
        img[24:30] = b"ENVPW1"
        img[41] = 1
        return img
    img = bytearray(b"\xff" * 42)
    img[36:40] = bytes(4)
    return img


def has_value(b):
    """sfp_img.c sfp_loid_has_value: first byte not 0x00, every byte before the first 0x00 < 0x80"""
    return bool(b) and b[0] != 0 and all(c < 0x80 for c in b.split(b"\0")[0])


def clear_mode(idx, img, prev, pwb, env_pw):
    """sfp_img.c sfp_loid_write_mode (env readable): the auth mode an EMPTY (or non-ASCII) LOID field write leaves"""
    fo, fn = CF[idx]
    oo, on = CF[19 - idx]
    if has_value(bytes(img[fo:fo + fn])):
        return 1, None
    if prev == 2:
        return 2, (pwb if idx == 9 else None)
    if prev != 1:
        return prev, None
    if has_value(bytes(img[oo:oo + on])):
        return 1, None
    if env_pw is not None:
        return 2, env_pw
    return 0, None


def sfp_set(img, idx, data, env_pw=None):
    """sfp_i2c.c set_string -> set_field: the field filled (sfp_field_fill, 0x00 padding) and the auth mode"""
    off, n = CF[idx]
    buf = (data + bytes(n))[:n]
    if idx == 11:
        img[41] = 2
        img[off:off + n] = buf
        return
    clr = not has_value(buf)
    prev, pwb = img[41], bytes(img[0:10])
    if not clr:
        img[41] = 1
    img[off:off + n] = buf
    if clr:
        m, pw = clear_mode(idx, img, prev, pwb, env_pw)
        if pw is not None:
            img[0:10] = pw
        img[41] = m


def sfp_get(img, env):
    """sfp_i2c.c get_gpon_sn: mode 2 -> the LOID pair deleted; mode 1 -> each field up to its 0x00 (cstr_from) when ascii_run
    holds (else the env copy is left as it is); other -> both deleted"""
    if img[41] != 1:
        env.pop("omci_loid", None)
        env.pop("omci_lpwd", None)
        return
    for name, idx, n in CRED_KEYS:
        off = CF[idx][0]
        run = bytes(img[off:off + n]).split(b"\0")[0]
        if any(c & 0x80 for c in run):
            continue
        if run:
            env[name] = run.decode("latin-1")
        else:
            env.pop(name, None)


def cred_texts(uci):
    """the three options as config_onu reads them (co_uci_get: trimmed; absent = "")"""
    u = present(uci)
    return tuple(co_trim(u.get(k, "")).encode("utf-8") for k in ("omci_loid", "omci_lpwd", "ploam_password"))


def cred_boot(uci, before):
    """config_onu init (cmd_init / init_creds_stored: LOID, LOID password, PLOAM password, each when set) + `sfp_i2c -g`"""
    img = cred_before(before)
    env = {k: v for k, v in BASE_ENV.items() if before == "host" or k not in ("omci_loid", "omci_lpwd")}
    loid, lpwd, pw = cred_texts(uci)
    if loid:
        sfp_set(img, 9, loid)
    if lpwd:
        sfp_set(img, 10, lpwd)
    if pw:
        sfp_set(img, 11, pw)
    sfp_get(img, env)
    return img, env


def cred_env(side, scenario, uci, before):
    """the env the side's omcid reads (its LOID pair) after the scenario"""
    if scenario == "restart":
        # no chain ran: the env before (host: the fixture's pair — a LOID the host wrote, or an earlier configuration's
        # anchor; fresh: none), on both sides
        return {k: v for k, v in BASE_ENV.items() if before == "host" or k not in ("omci_loid", "omci_lpwd")}
    if side == "new":
        # W922 (TASKS #657 D2 step 2): ours writes NO env from the EEPROM (`sfp_i2c -g` only prints); config_onu's anchors_persist
        # writes the CONFIGURED LOID pair (omng_loid.h, the text omcid reads) at init and at every Save & Apply, and leaves a
        # blank / refused option's env copy alone — so the env is the one before (host: the fixture's pair; fresh: none) with the
        # configured texts over it, after `boot` and `reload` alike
        env = {k: v for k, v in BASE_ENV.items() if before == "host" or k not in ("omci_loid", "omci_lpwd")}
        u = present(uci)
        for name, _, n in CRED_KEYS:
            v = cred_cfg(u.get(name), n)
            if v is not None:
                env[name] = v
        return env
    img, env = cred_boot(uci, before)
    if scenario == "reload" and side == "r657":
        # r657 cmd_reload: is_uci_changed(omci_loid) -> apply_loid(false): written when it differs from its env copy (then
        # the LOID password the same); the PLOAM password unchanged; then `sfp_i2c -g`
        loid, lpwd, _ = cred_texts(uci)
        wrote = False
        for (name, idx, _), text in ((CRED_KEYS[0], loid), (CRED_KEYS[1], lpwd)):
            if text and text != env.get(name, "").encode("latin-1"):
                sfp_set(img, idx, text)
                wrote = True
        if wrote:
            sfp_get(img, env)
    # ours (W798 creds_reconcile): the image init leaves — the booted state already holds it, so nothing is written
    return env


def cred_cfg(raw, n):
    """INDEPENDENT of omcid_config.c: the text a configured option stands for (D37) — None when it is the env's (absent, blank
    once trimmed, or a byte >= 0x80 among the field's first n bytes)"""
    if raw is None:
        return None
    b = co_trim(raw).encode("utf-8")[:n]
    if not b or any(c & 0x80 for c in b):
        return None
    return b.split(b"\n")[0].decode("latin-1")


def d37_env(uci, env):
    """the env r657's omcid would have needed to send what D37 sends: the configured pair over the chain's env"""
    u = present(uci)
    e = dict(env)
    for name, _, n in CRED_KEYS:
        v = cred_cfg(u.get(name), n)
        if v is not None:
            e[name] = v
    return e


# ------------------------------------------------------------------------------------------------ the cases
def esc20(s):
    return "".join("\\x%02x" % ord(c) for c in s)


BASE_ENV = {"image0_is_valid": "1", "image1_is_valid": "1", "committed_image": "0", "image0_version": "ENV-IMAGE0-V1",
            "image1_version": "ENV-IMAGE1-V2", "omci_loid": "ENVLOID0001", "omci_lpwd": "ENVPW1"}


def cases():
    """(name, uci onu options, rules settings or None, extra env); every case runs per template x OMCC x A2 x scenario"""
    c = []
    add = lambda name, u, rs=None: c.append((name, u, rs))
    add("none", {})
    for v in ["", "HWTC", " HWTC ", "ALCL\\0", "\\x41BCDE", "\\0ABC", "AB", "\\x48WTC", "ZTEG\\0\\0\\0"]:
        add("vendor_%s" % re.sub(r"\W", "_", v or "empty"), {"vendor_id": v})
    for v in ["", "HG8240H5", "G-010S-P\\0\\0", "ABCDEFGHIJKLMNOPQRST", "ABCDEFGHIJKLMNOPQRSTU", "\\0X", " HG8245 ",
              esc20("HG8240H5-EQUIPMENT20"), "\\0"]:
        add("equip_%s" % re.sub(r"\W", "_", v or "empty")[:40], {"equipment_id": v})
    for v in ["", "CC4.A", "168D.A", "CC4.A\\0\\0", "\\0V1", "ABCDEFGHIJKLMN", "ABCDEFGHIJKLMNOP", "V5R019C10S125", " V1 "]:
        add("ver_%s" % re.sub(r"\W", "_", v or "empty"), {"ont_version": v})
    for p in ["nul", "space", "SPACE", ""]:
        for (nm, u) in [("ver", {"ont_version": "168D.A"}), ("equip", {"equipment_id": "HG8240H5"}),
                        ("both", {"ont_version": "V1", "equipment_id": " MOD\\0", "vendor_id": "HWTC"}),
                        ("first0", {"ont_version": "\\0V1", "equipment_id": "\\0M"}),
                        ("long", {"equipment_id": "ABCDEFGHIJKLMNOPQRSTUV"}), ("none", {})]:
            u = dict(u)
            u["ident_pad"] = p
            add("pad_%s_%s" % (nm, p or "empty"), u)
    add("pad_equip_long_escape", {"equipment_id": esc20("HG8240H5-EQUIPMENT20"), "ident_pad": "space"})
    for t in ["", "0", "1", "2", "3", " 1", "01"]:
        add("tm_%s" % re.sub(r"\W", "_", t or "empty"), {"tm_option": t})
    for s in ["0", "1", "yes"]:
        add("cp_%s" % s, {"cp_hw_ver_sync": s, "ont_version": "168D.A"})
        add("cp_%s_cc4a" % s, {"cp_hw_ver_sync": s, "ont_version": "CC4.A"})
        add("cp_%s_all3" % s, {"cp_hw_ver_sync": s, "ont_version": "168D.A", "vendor_id": "HWTC", "equipment_id": "HG8240H5"})
    # card identity 'all' (new: the custom profile's item, O3_RETIRED) = r657's cp_hw_ver_sync '1' + the shipped-off rules
    # me6-identity and me6-identity-space on
    on_both = "config rules 'main'\n\toption enabled '1'\n\tlist enable 'me6-identity'\n\tlist enable 'me6-identity-space'\n"
    for (nm, u) in [("all3", {"ont_version": "168D.A", "vendor_id": "HWTC", "equipment_id": "HG8240H5"}),
                    ("all3_space", {"ont_version": "168D.A", "vendor_id": "ZTEG", "equipment_id": "F660", "ident_pad": "space"}),
                    ("part", {"ont_version": "168D.A", "vendor_id": "HWTC"}),
                    ("cc4a", {"ont_version": "CC4.A", "vendor_id": "HWTC", "equipment_id": "HG8240H5"}),
                    ("first0", {"ont_version": "\\0V", "vendor_id": "HWTC", "equipment_id": "HG8240H5"})]:
        c.append(("all_%s" % nm, dict(u, cp_hw_ver_sync="all"), on_both, dict(u, cp_hw_ver_sync="1")))
    for (nm, u) in [("sw", {"mod_omcid": "1", "omcid_version": "V5R019C10S125"}),
                    ("sw2", {"mod_omcid": "1", "omcid_version2": "W2"}),
                    ("sw12", {"mod_omcid": "1", "omcid_version": "V1", "omcid_version2": "W2"}),
                    ("sw12_space", {"mod_omcid": "1", "omcid_version": "V1", "omcid_version2": "W2", "ident_pad": "space"}),
                    ("sw_off", {"mod_omcid": "0", "omcid_version": "V1"}),
                    ("sw_noflag", {"omcid_version": "V1"}),
                    ("sw_esc", {"mod_omcid": "1", "omcid_version": "\\x41\\0B"}),
                    ("sw_long", {"mod_omcid": "1", "omcid_version": "ABCDEFGHIJKLMNOP"}),
                    ("sw_first0", {"mod_omcid": "1", "omcid_version": "\\0V5"}),
                    ("sw_empty", {"mod_omcid": "1", "omcid_version": ""})]:
        add(nm, u)
    add("full", {"vendor_id": "HWTC", "equipment_id": "HG8245Q2", "ont_version": "V5R019C10S125\\0", "tm_option": "1",
                 "ident_pad": "space", "cp_hw_ver_sync": "1", "mod_omcid": "1", "omcid_version": "V5R019C10S125",
                 "omcid_version2": "V5R019C10S130"})
    # W804: the uci-defaults migration 96_omci_rules_identity (src/rules/files) — each EXACT mapping it makes: r657 with the
    # user's omci_rules switch (its own rules engine) vs this tree with the options the migration leaves (its own test,
    # src/rules/test/idmigrate_test.py, proves the script leaves exactly these). An inert switch: the options unchanged.
    def sw(*lines):
        return "config rules 'main'\n\toption enabled '1'\n" + "".join("\tlist %s '%s'\n" % l for l in lines)
    a3 = {"ont_version": "168D.A", "vendor_id": "HWTC", "equipment_id": "HG8240H5"}
    for (nm, new, rs, old) in [
            ("mig_me6_off_all3", dict(a3, cp_hw_ver_sync="all"), sw(("enable", "me6-identity")), dict(a3)),
            ("mig_me6s_space", dict(a3, cp_hw_ver_sync="all", ident_pad="space"), sw(("enable", "me6-identity-space")),
             dict(a3, ident_pad="space")),
            ("mig_me6_cp1_space", dict(a3, cp_hw_ver_sync="all", ident_pad="space"),
             sw(("enable", "me6-identity"), ("enable", "me6-identity-space")), dict(a3, cp_hw_ver_sync="1", ident_pad="space")),
            ("mig_me6_observe", dict(a3), sw(("observe", "me6-identity")), dict(a3)),
            ("mig_tm_disabled", {}, sw(("disable", "onu-g-tm-option-1")), {"tm_option": "1"}),
            ("mig_tm_observe", {}, sw(("observe", "onu-g-tm-option-0")), {"tm_option": "0"}),
            ("mig_tm_other", {"tm_option": "2"}, sw(("disable", "onu-g-tm-option-1")), {"tm_option": "2"}),
            ("mig_sw_disabled", {"mod_omcid": "0", "omcid_version": "V5R019"}, sw(("disable", "software-version-image")),
             {"mod_omcid": "1", "omcid_version": "V5R019"}),
            ("mig_sw1_disabled", {"mod_omcid": "1", "omcid_version": "V1"}, sw(("disable", "software-version-image-1")),
             {"mod_omcid": "1", "omcid_version": "V1", "omcid_version2": "W2"}),
            ("mig_sw_all_disabled", {"mod_omcid": "0", "omcid_version": "V1", "omcid_version2": "W2"},
             sw(("disable", "software-version-image"), ("disable", "software-version-image-1")),
             {"mod_omcid": "1", "omcid_version": "V1", "omcid_version2": "W2"}),
            ("mig_sw_base_off_space", {"mod_omcid": "1", "omcid_version": "V1", "ident_pad": "space"},
             sw(("disable", "software-version-image")), {"mod_omcid": "1", "omcid_version": "V1", "ident_pad": "space"}),
            ("mig_pad_disabled", {"ont_version": "V1", "equipment_id": "HG8240H5"},
             sw(("disable", "onu-g-version-image-space"), ("disable", "equipment-id-space")),
             {"ont_version": "V1", "equipment_id": "HG8240H5", "ident_pad": "space"}),
            # no equipment id configured: config_onu anchors the EEPROM's at boot (A2 `stored`), which equipment-id-space pads —
            # so the migration removes ident_pad only when that twin is off too
            ("mig_pad_sw_disabled", {"mod_omcid": "1", "omcid_version": "V1"},
             sw(("disable", "software-version-image-space"), ("disable", "equipment-id-space"),
                ("disable", "onu-g-version-image-space")),
             {"mod_omcid": "1", "omcid_version": "V1", "ident_pad": "space"}),
            ("mig_ogv_disabled", {"ont_version": "168D.A"}, sw(("disable", "onu-g-version-image")), {"ont_version": "168D.A"})]:
        c.append((nm, new, rs, old))
    add("loid", {"omci_loid": "UCILOID", "omci_lpwd": "UCIPW"})
    # D37 (W804): the LOID axis — (name, uci, the credential area before: host / fresh). PW = a PLOAM password configured.
    pw = {"ploam_password": "1234567890"}
    for (nm, u, before) in [
            ("loid_absent_host", {}, "host"),                    # a LOID the host wrote, the option absent: the env
            ("loid_absent_fresh", {}, "fresh"),
            ("loid_absent_host_pw", dict(pw), "host"),            # ... beside a PLOAM password: deleted by -g, both sides
            ("loid_set_fresh", {"omci_loid": "UCILOID"}, "fresh"),
            ("loid_set_host", {"omci_loid": "UCILOID"}, "host"),   # the password field keeps the host's (mode 1)
            ("loid_pair_fresh", {"omci_loid": "UCILOID-0123", "omci_lpwd": "UCIPW-01"}, "fresh"),
            ("loid_pair_pw", dict(pw, omci_loid="UCILOID-0123", omci_lpwd="UCIPW-01"), "fresh"),   # D37
            ("loid_pair_pw_host", dict(pw, omci_loid="UCILOID-0123", omci_lpwd="UCIPW-01"), "host"),   # D37
            ("loid_only_pw", dict(pw, omci_loid="UCILOID-0123"), "fresh"),                         # D37
            ("lpwd_only_pw", dict(pw, omci_lpwd="UCIPW-01"), "host"),                              # D37
            ("loid_trim", {"omci_loid": " \tLOID-TRIM  ", "omci_lpwd": " pw "}, "fresh"),
            ("loid_trim_pw", dict(pw, omci_loid=" \tLOID-TRIM  ", omci_lpwd=" pw "), "fresh"),   # D37
            ("loid_long", {"omci_loid": "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123", "omci_lpwd": "pw0123456789xyz"}, "fresh"),
            ("loid_long_pw", dict(pw, omci_loid="ABCDEFGHIJKLMNOPQRSTUVWXYZ0123", omci_lpwd="pw0123456789xyz"), "fresh"),
            ("loid_blank", {"omci_loid": "   ", "omci_lpwd": " "}, "host"),
            ("loid_utf8", {"omci_loid": "LOID\u00e9", "omci_lpwd": "pw"}, "host"),    # a byte >= 0x80: the env (stale)
            ("loid_utf8_fresh", {"omci_loid": "LOID\u00e9"}, "fresh"),
            ("loid_utf8_pw", dict(pw, omci_loid="LOID\u00e9", omci_lpwd="pw"), "host"),   # D37 for the password only
            ("loid_utf8_late", {"omci_loid": "ABCDEFGHIJKLMNOPQRSTUVWX\u00e9"}, "fresh"),   # past the field: never in it
            # ... and beside a PLOAM password (D37): ours must send the field's 24 bytes \u2014 the cut decides, not the whole text
            ("loid_utf8_late_pw", dict(pw, omci_loid="ABCDEFGHIJKLMNOPQRSTUVWX\u00e9"), "fresh"),
            ("loid_escape", {"omci_loid": "AB\\x41C\\0D"}, "fresh"),        # not the identity grammar: literal
            ("loid_full_pw", dict(pw, omci_loid="HWTC-LOID-77", omci_lpwd="lpw77", vendor_id="HWTC",
                                  equipment_id="HG8245Q2", ont_version="V5R019C10S125",
                                  mod_omcid="1", omcid_version="V5R019C10S125"), "host")]:   # D37 among the identity
        c.append((nm, u, None, u, before))
    # the image's own default identity (gpon-stack-config etc/config/gpon: D17's SPGA / SPGMAC / CC4.A) — every fresh install
    add("image_default", {"vendor_id": "SPGA", "equipment_id": "SPGMAC", "ont_version": "CC4.A"})
    norm = []
    for x in c:
        if len(x) == 3:
            x = (x[0], x[1], x[2], x[1], "host")
        elif len(x) == 4:
            x = x + ("host",)
        # W1189 (§2 G4): the NEW side runs the configuration the upgrade's migration leaves (w1189_migrate) — r657's keeps
        # its switch
        norm.append((x[0], w1189_migrate(x[1])) + x[2:])
    return norm            # (name, new uci, r657 rules settings, r657 uci, the EEPROM's credential area before)


def w1189_migrate(u):
    """the mod_omcid step of src/config_onu/files/gpon_config_migrate (retired(): W1189 §2 G4) on a configuration: the switch
    of the two software versions goes; where it is set and not '1' the versions it held off go with it (they were never sent
    to the OLT). With no switch stored nothing is deleted: a version typed applies (the row sw_noflag, EXPECTED). The script's
    own test: src/config_onu/test/migrate_test.py"""
    u = dict(u)
    if "mod_omcid" in u and u["mod_omcid"] != "1":
        u.pop("omcid_version", None)
        u.pop("omcid_version2", None)
    u.pop("mod_omcid", None)
    return u


A2_BEFORE = {"empty": bytes(640), "stored": None}


def a2_stored():
    b = bytearray(640)
    b[0] = 0xff
    b[512:532] = (b"EEPROM-EQUIPMENT" + bytes(20))[:20]
    b[532:536] = b"EEPV"
    return bytes(b)


# W1334 §5.6 (step 6, part O3): this tree reads gpon.onu.cp_hw_ver_sync no more — the owner's card identity is the item
# card_identity of the custom profile's `list policy` (the same texts: 0 | 1 | all; any other is refused there and named, as r657
# ignored it). The NEW side states the case's value in that home: a section `config profile 'u_im'` with no base (the automatic
# choice, as the case had) named by gpon.onu.persona; r657 reads the option. Every case's card identity is so compared with
# r657's answers (part T18: until then the new side carried the dead option and six cases FAILED on it).
O3_RETIRED = (("cp_hw_ver_sync", "card_identity"),)
O3_SECTION = "u_im"
# ... and W1334 §5.6 part O2: gpon.onu.tm_option is read no more — the owner's traffic management option is the custom profile's
# cell 256.4 (`list cell '256.4=V'`, the same section). Part T18: until then the matrix declared tm_0 / tm_1 / full EXPECTED ("read
# no more") although the owner's TM option still reaches ONU-G attribute 4 — and its mutant `tm: never presented` survived
O2_CELLS = (("tm_option", "256.4"),)


def uci_text(onu, mib, new=False):
    onu, items, cells = dict(onu), [], []
    if new:
        for opt, item in O3_RETIRED:
            if opt in onu:
                items.append("%s=%s" % (item, onu.pop(opt)))
        for opt, cell in O2_CELLS:
            if opt in onu:
                cells.append("%s=%s" % (cell, onu.pop(opt)))
        if items or cells:
            if "persona" in onu:
                broken("a case that sets a retired option names a persona of its own (not modelled)")
            onu["persona"] = O3_SECTION
    lines = ["config gpon 'onu'", "\toption mib_file '%s'" % mib]
    for k, v in onu.items():
        lines.append("\toption %s '%s'" % (k, v))
    if items or cells:
        lines += ["", "config profile '%s'" % O3_SECTION] + ["\tlist policy '%s'" % i for i in items] + \
            ["\tlist cell '%s'" % c for c in cells]
    return "\n".join(lines) + "\n"


# ------------------------------------------------------------------------------------------------ the builds
def tree_vars(tree):
    out = {}
    # run as a FRESH make: under a parent `make -C …` the inherited MAKEFLAGS carry -w, and the child then prints
    # "make[1]: Entering directory" into the value read here (2026-10-18: the matrix died with FileNotFoundError 'make[1]:')
    env = {k: val for k, val in os.environ.items() if k not in ("MAKEFLAGS", "MFLAGS", "MAKELEVEL", "MAKEOVERRIDES")}
    for v in VARS:
        r = subprocess.run(["make", "-s", "--no-print-directory", "-C", tree, "-f", "Makefile", "-f",
                            os.path.join(HERE, "printvars.mk"), "print-" + v], capture_output=True, text=True, env=env)
        if r.returncode != 0:
            broken("make print-%s in %s: %s" % (v, tree, r.stderr[-300:]))
        out[v] = r.stdout.strip()
    return out


def build(tree, out, src=None):
    v = tree_vars(tree)
    srcs, seen = [], set()
    for s in (v["OMCID_PURE_SRC"] + " " + v["PURE_SRC"] + " " + v["RULES_PURE"] + " " + v["RULES_NGD"] + " " + v["RULES_POL"]).split():
        if s not in seen:
            seen.add(s)
            srcs.append(s)
    cmd = (v["HOSTCC"].split() + v["HOST_TEST_FL"].split() + v["OMCID_INC"].split() + v["RULES_INC"].split() +
           ["-I" + os.path.join(tree, "src/omcid"), "-o", out, src or os.path.join(HERE, "identdump.c")] + srcs)
    r = subprocess.run(cmd, cwd=tree, capture_output=True, text=True)
    if r.returncode != 0:
        return r.stderr[-3000:]
    return None


def run_dump(binary, root, rules, settings, omcc):
    cmd = [binary, "--root", root, "--rules", rules]
    if settings:
        cmd += ["--rules-settings", settings]
    cmd += ["--", "-o", str(omcc)] if omcc != 160 else []
    r = subprocess.run(cmd, capture_output=True, text=True, timeout=60)
    if r.returncode != 0 or not r.stdout.strip():
        return None, "rc %d: %s %s" % (r.returncode, r.stdout[-300:], r.stderr[-300:])
    return r.stdout.splitlines(), None


def lay_root(d, mibs, mib, onu, a2, env, new=False):
    os.makedirs(os.path.join(d, "etc/config"), exist_ok=True)
    os.makedirs(os.path.join(d, "w532"), exist_ok=True)
    os.makedirs(os.path.join(d, "eeprom"), exist_ok=True)
    if not os.path.exists(os.path.join(d, "etc/mibs")):
        os.symlink(mibs, os.path.join(d, "etc/mibs"))
    open(os.path.join(d, "etc/config/gpon"), "w", encoding="utf-8").write(uci_text(onu, mib, new))
    open(os.path.join(d, "eeprom/a2.bin"), "wb").write(a2)
    open(os.path.join(d, "w532/env"), "w").write("".join("%s=%s\n" % kv for kv in env.items()))


def one(args, bins, case, mib, omcc, a2name, scenario):
    name, onu_new, settings_text, onu_old, cbefore = case
    tag = "%s|%s|%d|%s|%s" % (name, mib, omcc, a2name, scenario)
    work = tempfile.mkdtemp(prefix="im.", dir=args.work)
    try:
        before = bytes(640) if a2name == "empty" else a2_stored()
        if scenario == "restart":
            # RESTART: neither chain ran on this configuration — the EEPROM and the env are what the previous one left
            uci_old, a2_old = present(onu_old), before
            uci_new, a2_new = present(onu_new), before
        else:
            uci_old, a2_old = co_model(onu_old, before, scenario)
            uci_new, a2_new = co_model(onu_new, before, scenario)
        settings = None
        if settings_text:
            settings = os.path.join(work, "omci_rules")
            open(settings, "w").write(settings_text)
        env_old = cred_env("r657", scenario, onu_old, cbefore)
        env_new = cred_env("new", scenario, onu_new, cbefore)
        env_d37 = d37_env(onu_new, env_old)        # D37: what ours must send, as r657 sent it with the pair in the env
        d37 = env_d37 != env_old
        # W922: ours' env KEEPS a pair r657's `-g` deleted (an env-only / refused LOID beside a configured PLOAM password) — the
        # reference is then r657 with OURS' env: what ours sends must equal what r657 would send from it. (Not on `restart`:
        # there both envs are the previous configuration's, and what ours sends is the configured pair, D37's reference.)
        w922 = scenario != "restart" and env_new != env_d37
        if w922:
            env_d37 = env_new
        res = {}
        for side, binary, rules, uci, a2, st, env in (
                ("r657", bins["base"], args.base_rules, uci_old, a2_old, settings, env_old),
                ("r657+pair", bins["base"], args.base_rules, uci_old, a2_old, settings, env_d37),
                ("new", bins["new"], args.new_rules, uci_new, a2_new, None, env_new),
                ("new0", bins["new"], args.new_rules, uci_new, before, None, env_new)):
            if side == "new0" and not new0_applies(uci_new):
                continue
            if side == "r657+pair" and not (d37 or w922):
                continue
            root = os.path.join(work, side.replace("+", "_"))
            lay_root(root, args.mibdir, mib, uci, a2, env, new=side.startswith("new"))
            lines, err = run_dump(binary, root, rules, st, omcc)
            if lines is None:
                return tag, "BROKEN", "%s: %s" % (side, err)
            res[side] = lines
        seen_w1163 = []
        def cmp(ref):
            out = []
            for side in ("new", "new0"):
                if side not in res:
                    continue
                a, b = res[ref], res[side]
                if len(a) != len(b):
                    out.append("%s: %d lines vs %s's %d" % (side, len(b), ref, len(a)))
                for la, lb in zip(a, b):
                    if la != lb and w1163_line(la, lb):
                        seen_w1163.append(lb)
                    elif la != lb:
                        out.append("%s: %s %s\n        %s %s" % (side, ref, la, " " * (len(side) + len(ref) - 4), lb))
            return out
        diffs = cmp("r657")
        if w922:
            # W922 (TASKS #657 D2 step 2): r657's chain deleted an env LOID pair ours keeps; both halves must hold — a difference
            # from r657, none from r657 given ours' env
            dref = cmp("r657+pair")
            if not diffs:
                return tag, "FAIL", "W922: ours' env keeps a LOID pair r657's chain deleted, but ours sends what r657 sent"
            if dref:
                return tag, "FAIL", "W922: ours differs from r657 given ours' env:\n    " + "\n    ".join(dref[:12])
            return tag, "EXPECTED", W922_WHY + (" — and " + D37_WHY if d37 else "") + "\n    " + "\n    ".join(diffs[:6])
        if d37:
            # D37 (W804): r657's chain lost the configured pair (or, on `restart`, never wrote it: r657 sent the env's stale
            # one); ours sends it — and exactly as r657 sent it after a LuCI LOID change (the pair in the env). Both halves
            # must hold: a difference from r657, none from r657+pair.
            dref = cmp("r657+pair")
            if not diffs:
                return tag, "FAIL", "D37: r657's chain dropped the configured LOID pair here, but ours sends what r657 sent " \
                    "(the configured pair is not reaching the OLT)"
            if dref:
                return tag, "FAIL", "D37: ours differs from r657 with the configured pair in the env:\n    " + \
                    "\n    ".join(dref[:12])
            return tag, "EXPECTED", (RESTART_WHY if scenario == "restart" else D37_WHY) + "\n    " + "\n    ".join(diffs[:6])
        if not diffs:
            # a case declared to differ (EXPECTED) that does not: the mechanism the row names is gone — a FAIL, never a PASS
            # (W1165: a dropped trim in omcid's option reader showed only as a PASS here)
            for row in EXPECTED:
                if expected_row(row, name, tag):
                    return tag, "FAIL", "declared to differ from r657 (%s), but sends what r657 sent" % row[1]
            return (tag, "EXPECTED", W1163_WHY + "\n    " + seen_w1163[0]) if seen_w1163 else (tag, "PASS", "")
        if name in R657_PW_AS_LOID and scenario == "reload":
            # an r657 DEFECT ours does not copy: every differing line is r657 carrying the PLOAM password's bytes where
            # ours carries none of them
            pwh = R657_PW_AS_LOID[name].encode().hex()
            bad = [d for d in diffs if pwh not in d.split("\n")[0] or pwh in d.split("\n")[1]]
            if bad:
                return tag, "FAIL", "the r657 PLOAM-as-LOID row differs otherwise:\n    " + "\n    ".join(bad[:6])
            return tag, "EXPECTED", R657_PW_WHY + "\n    " + "\n    ".join(diffs[:6])
        for row in EXPECTED:
            if expected_row(row, name, tag):
                return tag, "EXPECTED", row[1] + "\n    " + "\n    ".join(diffs[:6])
        return tag, "FAIL", "\n    ".join(diffs[:12])
    finally:
        if not args.keep:
            shutil.rmtree(work, ignore_errors=True)


# the LOID pair's own options (and the PLOAM password, which nothing reads on `restart`): a case of these alone runs `restart`
RESTART_KEYS = {"omci_loid", "omci_lpwd", "ploam_password"}


def restart_applies(uci):
    """`restart` measures the LOID pair: a case that configures it and nothing of the identity (for a vendor / equipment id
    r657's omcid read the EEPROM config_onu had not written yet, ours the option — DEVIATIONS §G 'ONE identity mechanism')"""
    u = present(uci)
    return set(u) <= RESTART_KEYS and any(k in u for k in ("omci_loid", "omci_lpwd"))


def new0_applies(uci):
    """omcid needs no EEPROM write: both ids configured and writable"""
    uci = present(uci)
    for key, _, n, _ in FIELDS:
        if key not in uci:
            return False
        d = decode(co_trim(uci[key]))
        if any(d[n:]):
            return False
        w = (d + bytes(n))[:n]
        z = w.find(0)
        if z >= 0 and any(w[z:]):
            return False
    return True


# THE CONTROL (a comparison that cannot fail measures nothing): on r657's side each identity mechanism must CHANGE the wire
# against the `none` case — the EEPROM path (vendor / equipment id), 7b.1 + onu-g-version-image, the tm rules, the pad rules,
# 7b.3, the shipped-off me6-identity switched on, the software-version rules for image 0 and image 1.
CONTROL = ["vendor_HWTC", "equip_HG8240H5", "ver_168D_A", "tm_1", "pad_ver_space", "pad_equip_space", "cp_1",
           "all_all3", "sw", "sw2"]


def control(args, bins):
    byname = {c[0]: c for c in cases()}
    mib = "alu_voice_4g_8q.ini" if "alu_voice_4g_8q.ini" in args.mib_names else args.mib_names[0]
    out = {}
    for name in ["none"] + CONTROL:
        _, _, settings_text, onu_old, _ = byname[name]
        work = tempfile.mkdtemp(prefix="ctl.", dir=args.work)
        uci, a2 = co_model(onu_old, bytes(640), "reload")
        st = None
        if settings_text:
            st = os.path.join(work, "omci_rules")
            open(st, "w").write(settings_text)
        lay_root(os.path.join(work, "r"), args.mibdir, mib, uci, a2, dict(BASE_ENV))
        lines, err = run_dump(bins["base"], os.path.join(work, "r"), args.base_rules, st, 160)
        if not args.keep:
            shutil.rmtree(work, ignore_errors=True)
        if lines is None:
            broken("control %s: %s" % (name, err))
        out[name] = lines
    dead = [n for n in CONTROL if out[n] == out["none"]]
    print("ident_matrix control: %d of %d identity mechanisms change r657's wire against `none` on %s%s" %
          (len(CONTROL) - len(dead), len(CONTROL), mib, (" — DEAD: " + ", ".join(dead)) if dead else ""))
    return not dead


# W804: the migration cases' own control — on r657's side the user's omci_rules switch must CHANGE the wire (the mapping
# reproduces something real) or, for the switches the migration calls inert, must NOT (their claim)
MIG_INERT = {"mig_me6_observe", "mig_tm_other", "mig_sw_base_off_space", "mig_ogv_disabled"}


def mig_control(args, bins):
    byname = {c[0]: c for c in cases()}
    mib = "alu_voice_4g_8q.ini" if "alu_voice_4g_8q.ini" in args.mib_names else args.mib_names[0]
    bad = []
    names = sorted(n for n in byname if n.startswith("mig_"))
    for name in names:
        _, _, settings_text, onu_old, _ = byname[name]
        out = []
        for st_text in (settings_text, None):
            work = tempfile.mkdtemp(prefix="mig.", dir=args.work)
            uci, a2 = co_model(onu_old, a2_stored(), "boot")
            st = None
            if st_text:
                st = os.path.join(work, "omci_rules")
                open(st, "w").write(st_text)
            lay_root(os.path.join(work, "r"), args.mibdir, mib, uci, a2, dict(BASE_ENV))
            lines, err = run_dump(bins["base"], os.path.join(work, "r"), args.base_rules, st, 162)
            if not args.keep:
                shutil.rmtree(work, ignore_errors=True)
            if lines is None:
                broken("mig control %s: %s" % (name, err))
            out.append(lines)
        if (out[0] == out[1]) != (name in MIG_INERT):
            bad.append(name)
    print("ident_matrix mig control: %d migration cases, %d acting / %d inert as declared on r657 at OMCC 162 on %s%s" %
          (len(names), len(names) - len(MIG_INERT), len(MIG_INERT), mib, (" — WRONG: " + ", ".join(bad)) if bad else ""))
    return not bad


def run_matrix(args, bins, label=""):
    cs = cases()
    if args.only:
        cs = [x for x in cs if re.search(args.only, x[0])]
    jobs = []
    for case in cs:
        for mib in args.mib_names:
            for omcc in (160, 162):
                for a2name in ("empty", "stored"):
                    # (no `held` — config_onu unable to read the env — for a new-format file it IS a knowing difference:
                    # r657 sent the stale EEPROM field, omcid the configured value — DEVIATIONS §G "ONE identity mechanism";
                    # the old-format cases that ran it are gone, #658 D2)
                    for scenario in ("boot", "reload") + (("restart",) if restart_applies(case[1]) else ()):
                        jobs.append((case, mib, omcc, a2name, scenario))
    if not jobs:
        broken("zero cases")
    with ThreadPoolExecutor(max_workers=args.jobs) as ex:
        results = list(ex.map(lambda j: one(args, bins, *j), jobs))
    counts = {}
    for tag, verdict, text in results:
        counts[verdict] = counts.get(verdict, 0) + 1
        if verdict in ("FAIL", "BROKEN") or (args.verbose and verdict == "EXPECTED"):
            if not label:
                print("%s %s\n    %s" % (verdict, tag, text))
    return counts, results


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[1])
    ap.add_argument("--base", required=True, help="r657's omci-utils-ng tree (a git archive of the r657 commit)")
    ap.add_argument("--new", default=OMNG)
    ap.add_argument("--work", required=True)
    ap.add_argument("--mibs", default=None, help="the templates directory (default: the new tree's test fixtures)")
    ap.add_argument("--mib", action="append", default=None, help="a template name (repeatable)")
    ap.add_argument("--only", default=None)
    ap.add_argument("--jobs", type=int, default=os.cpu_count() or 4)
    ap.add_argument("--mutants", action="store_true")
    ap.add_argument("--keep", action="store_true")
    ap.add_argument("-v", "--verbose", action="store_true")
    args = ap.parse_args()
    args.base = os.path.abspath(args.base)
    args.new = os.path.abspath(args.new)
    if not os.path.isfile(os.path.join(args.base, "src/omcid/omcid_config.c")):
        broken("no r657 tree at %s" % args.base)
    args.mibdir = os.path.abspath(args.mibs or os.path.join(args.new, "src/omcid/test/fixtures/mibs"))
    args.mib_names = args.mib or sorted(f for f in os.listdir(args.mibdir) if f.endswith(".ini"))
    args.base_rules = os.path.join(args.base, "src/rules/files")
    args.new_rules = os.path.join(args.new, "src/rules/files")
    os.makedirs(args.work, exist_ok=True)
    args.work = os.path.abspath(args.work)
    bins = {"base": os.path.join(args.work, "identdump.r657"), "new": os.path.join(args.work, "identdump.new")}
    for side, tree in (("base", args.base), ("new", args.new)):
        err = build(tree, bins[side])
        if err:
            broken("the %s build failed:\n%s" % (side, err))
    if not control(args, bins):
        broken("the control: an identity mechanism of r657 changed nothing — the comparison would measure nothing")
    if not mig_control(args, bins):
        broken("the migration control: a switch the migration maps changed nothing on r657 (or an inert one did)")
    counts, _ = run_matrix(args, bins)
    total = sum(counts.values())
    print("ident_matrix: %d runs (%d cases x %d templates x OMCC 160/162 x A2 empty/stored x boot/reload, + restart for the LOID cases): %s" %
          (total, len([c for c in cases() if not args.only or re.search(args.only, c[0])]), len(args.mib_names),
           ", ".join("%s %d" % kv for kv in sorted(counts.items()))))
    rc = 0 if not counts.get("FAIL") and not counts.get("BROKEN") else (2 if counts.get("BROKEN") else 1)
    if args.mutants and rc == 0:
        rc = mutants(args, bins)
    print("ident_matrix: %s" % {0: "PASS", 1: "FAIL", 2: "BROKEN PROBE"}[rc])
    return rc


# (label, file under src/omcid/, needle, replacement) — each must make at least one run FAIL.
# W1165 (TASKS #747): two mutants measured code that changed nothing and went WITH that code (ONE WAY) — `vendor: the trim
# dropped` (a co_trim of a text omcid's uget had already trimmed: the vendor / equipment id are read through uget only) and `loid:
# not trimmed` (omng_loid_config's own co_trim, a second one on omcid's path: the trim is the readers' now — uget, whose mutant
# is cli_mutants.py uget_untrimmed, and config_onu's co_uci_get, ident_mutate.py loid_untrimmed). The LOID read's mutants
# (`reads the env only`, `the field cut lost`) survived because after boot / reload config_onu has written the configured pair
# into the env: the `restart` scenario catches them.
MUTANTS = [
    # W1036 BLANKS: the ONE trim of omcid's option reader (uget) — the W1036 rows (ver__V1_, pad_both_space, tm__1) must differ
    ("trim: omcid's option reader keeps the blanks", "omcid_config.c", "\tco_trim(out);   /* W1036 (gpon_keys.h BLANKS)",
     "\t(void)out;   /* W1036 (gpon_keys.h BLANKS)"),
    # (W1334 part O5c, W1421 B5: "vendor: a first byte 0 not SPGA" and "vendor: a refused value written anyway" went WITH their
    # code — omcid_config.c ident_field's own refusal and first-byte-0 default, reached only by a blank-only option once THE
    # validator judged every text, are gone: a text in force is one the validator took, an option of blanks alone is no value;
    # the unit tests' mutants ident_refused_written / ident_blank_default hold the arm that is left. "pad: trailing zeros kept"
    # moved to the harness that has a model with space padding: cli_mutants.py persona_pad_trailing_zeros_kept. W1334 §5.6
    # part O2: "pad: the equipment id / the version never padded" went with gpon.onu.ident_pad — the padding is the MODEL's
    # alone, and this matrix has no model: omcid_test_resolve.c t_persona_resolve_r3 and cli_mutants persona_pad_* prove it)
    ("tm: never presented", "omcid_me_equip.c", "	if (id && id->tm >= 0)\n		me->data[26] = (u8)id->tm;", "	if (0)\n		me->data[26] = (u8)id->tm;"),
    # (W1446 IDR2: re-aimed at THE CARD-IDENTITY DERIVATION, omcid_config.c card_resolve / omcid_card_preset — the r657 rules are
    # its presets 1 and all)
    ("me6: the CC4.A test dropped", "omcid_config.c",
     "laid = t[w] && !(w == OMCID_PL_VERSION && str_eq(t[w], OMCID_CFG_STOCK_VER));", "laid = t[w] != NULL;"),
    ("me6: all lays the version alone", "omcid_config.c", "	if (word >= OMCID_ME6_ALL) {", "	if (0) {"),
    # (part T18) the card identity's home since W1334 part O3: the custom profile's item card_identity (O3_RETIRED) — the cases
    # cp_1*, all_* and mig_me6_* must differ when omcid does not read it
    ("me6: the custom profile's card identity not read", "omcid_config.c",
     '	if (omcid_prof_from(pr, "card_identity") == OMCID_BY_PROFILE && omcid_prof_policy_states(pr, "card_identity", &card))',
     "	if (0)"),
    ("me6: vendor not with ONU-G's", "omcid_me_equip.c", "	ident_vendor(me->data + 24);", "	eeprom_id(me->data + 24, 532, 4, \"SPGA\", 4);"),
    ("sw: image 1 never its own", "omcid_config.c",
     "	{ \"gpon.onu.omcid_version2\", offsetof(struct omcid_cfg, omcid_version2) },",
     "	{ \"gpon.onu.omcid_version2x\", offsetof(struct omcid_cfg, omcid_version2) },"),
    # (W1189: "sw: mod_omcid ignored" went with the switch — a typed version applies; what the switch held off is the
    # migration's to delete: w1189_migrate, the rows sw_off / mig_sw_disabled / mig_sw_all_disabled)
    ("sw: image 1 does not follow image 0", "omcid_config.c",
     "				for (u32 k = 0; k < ARRAY_LEN(FALLBACK) && r->from == OMCID_BY_MODULE; k++)",
     "				for (u32 k = 0; 0 && k < ARRAY_LEN(FALLBACK) && r->from == OMCID_BY_MODULE; k++)"),
    ("sw: a version that decodes to nothing presented", "omcid_config.c",
     "	return t[0] && gk_check(uci, t, NULL, NULL, NULL, 0) == GK_OK;   /* profile-mutant:unit_takes */",
     "	return t[0] != 0;"),
    ("sw: never presented", "omcid_me_swimage.c", "	if (!id || (me->instance >> 8) || !id->sw_set[img] || (g_olt & (1u << img)))", "	if (1)"),
    ("equip: the init reads the EEPROM", "omcid_me_equip.c", "	ident_equip(me->data + 0);", "	eeprom_id(me->data + 0, 512, 20, \"SPGMAC\", 7);"),
    # D37 (W804): the LOID pair UCI first
    ("loid: ONU-G reads the env only", "omcid_me_equip.c", "	if (omcid_ident_cred_read(name, buf, sizeof buf)) {\n		r = 0;",
     "	if (0) {\n		r = 0;"),
    ("loid: ME 65530 reads the env only", "omcid_me_misc.c", "	if (omcid_ident_cred_read(name, buf, cap))\n		return 0;\n", ""),
    ("loid: blank is configured", "../common/omng_loid.h", "	unsigned n = 0, i;\n	if (!raw[0])\n		return OMNG_LOID_ENV;",
     "	unsigned n = 0, i;"),
    ("loid: a byte >= 0x80 sent", "../common/omng_loid.h", "		if ((unsigned char)raw[n] & 0x80u)\n			return OMNG_LOID_REFUSED;\n", ""),
    ("loid: the field cut lost", "../common/omng_loid.h", "	while (n < len && raw[n]) {", "	while (raw[n]) {"),
    ("loid: the password from the LOID option", "../common/omng_loid.h",
     "#define OMNG_LOID_KEY(i) ((i) ? \"gpon.onu.omci_lpwd\" : \"gpon.onu.omci_loid\")",
     "#define OMNG_LOID_KEY(i) ((i) ? \"gpon.onu.omci_loid\" : \"gpon.onu.omci_loid\")"),
]


def mutants(args, bins):
    import hashlib
    fails = 0
    survived = []
    for label, fn, needle, repl in MUTANTS:
        mt = os.path.join(args.work, "mut_" + hashlib.md5(label.encode()).hexdigest()[:8])
        shutil.rmtree(mt, ignore_errors=True)
        shutil.copytree(args.new, mt, ignore=shutil.ignore_patterns("build", ".git"))
        p = os.path.join(mt, "src/omcid", fn)
        s = open(p).read()
        if s.count(needle) != 1:
            broken("mutant '%s': the needle matches %d times in %s" % (label, s.count(needle), fn))
        open(p, "w").write(s.replace(needle, repl))
        b = os.path.join(args.work, "identdump.mut")
        err = build(mt, b, os.path.join(mt, "src/omcid/identequiv/identdump.c"))
        if err:
            broken("mutant '%s' does not compile:\n%s" % (label, err))
        counts, _ = run_matrix(args, {"base": bins["base"], "new": b}, label=label)
        caught = counts.get("FAIL", 0) + counts.get("BROKEN", 0)
        print("  mutant %-40s %s (%d runs differ)" % (label, "caught" if caught else "SURVIVED", caught))
        if not caught:
            survived.append(label)
        if not args.keep:
            shutil.rmtree(mt, ignore_errors=True)
    if survived:
        print("ident_matrix: %d mutant(s) survived: %s" % (len(survived), ", ".join(survived)))
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
