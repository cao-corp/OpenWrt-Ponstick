#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""wp_mutate.py — TASKS #624 (SFP-WP): do the tests of the EEPROM write protection BITE? Each MUTANT is one plausible defect;
the test that guards it must FAIL on the mutated build (rd_mutate.py's two paths: sbx_mut.img_sbx_main):

  sfp_img.c mutants (the SDK set, the -p index split, the     -> the HOST img_test (section 14) must exit non-zero
  status runs)
  sfp_i2c.c / sfp_daemon.c / sfp_img.c mutants (applied at    -> the sandbox binary; the sbx_diff rows named per mutant must
  boot, at daemon start, on SIGHUP, lifted, -p, the status)      report UNEXPECTED (rc 1)

The required ones (the #624 brief): protection not applied (boot_not_applied, daemon_not_applied, hup_not_synced), a writable
byte protected (sdk_protects_128, sbx_sdk_protects_128), the A2h 110 mask wrong (sdk_110_c7, sbx_sdk_110_c7). The UNMUTATED
sources pass both paths first (else BROKEN, rc 2). rc 0 = every mutant CAUGHT · 1 = one SURVIVED · 2 = BROKEN.
The ENGINE's own mutants (wp ignored, polarity, 0x6E bit 6, page select, the counter, wp by data index, a protected password)
are engine/test/sim_test.c's, run by gate 2jn — this file covers the userland only.

  wp_mutate.py --make-dir <omci-utils-ng> --mut-dir <scratch dir> --sandbox <sandbox_w472>
  (make test-sfp_i2c-wp-mutate; not part of `make test`, like the other -mutate targets)
"""
import os, sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sbx_mut as sm  # noqa: E402

IMG_MUTANTS = [
    ("sdk_protects_128", "wp[i] = i < SFP_WP_SDK_END ? 0xFF : 0;", "wp[i] = i <= SFP_WP_SDK_END ? 0xFF : 0;"),
    ("sdk_110_c7", "if (minor == 1) wp[110] = SFP_WP_SDK_110_MASK;", "if (minor == 1) wp[110] = 0xC7;"),
    ("sdk_110_on_a0", "if (minor == 1) wp[110] = SFP_WP_SDK_110_MASK;", "wp[110] = SFP_WP_SDK_110_MASK;"),
    ("index_640", "*minor = (int)(index >> 8);", "*minor = (int)(index / 640);"),
    ("runs_merge_masks", "while (j + 1 < 256 && wp[j + 1] == wp[i]) j++;", "while (j + 1 < 256 && wp[j + 1]) j++;"),
    # SFP-THR-ZERO (W1291, W1298 F11): img_test section 16
    ("thr_zero_judged", "\treturn f & judged_mask(thr);", "\treturn f;"),
    ("thr_zero_one_quantity_masks_all", "if (thr[0][q] || thr[1][q] || thr[2][q] || thr[3][q]) m |= (u16)(0xC000u >> (2 * q));",
     "if (thr[0][q] || thr[1][q] || thr[2][q] || thr[3][q]) m = 0xFFC0;"),
    # option_yes_on retired (r683): sfp_img.c no longer parses a flag — "only '1' is on" is gk_flag()'s (W1280, gpon_keys_table.c),
    # held by keys_test's flag clauses and their mutants and by gpon_keys_check K11 (one home)
]
SBX_MUTANTS = [
    ("boot_not_applied", "src/sfp_i2c/sfp_i2c.c", "\twp_boot();", "\tif (0) wp_boot();", "^d_wp_on$"),
    ("daemon_not_applied", "src/sfp_i2c/sfp_daemon.c", "if (D.wp_on && !has) {", "if (0 && D.wp_on && !has) {",
     "^dm_wp_on$|^dm_wp_hup_on$"),
    ("hup_not_synced", "src/sfp_i2c/sfp_daemon.c", "\t\twp_sync(\"SIGHUP\");", "\t\t(void)0;", "^dm_wp_hup_on$"),
    ("hup_no_lift", "src/sfp_i2c/sfp_daemon.c", "else if (!D.wp_on && has) {", "else if (0 && has) {", "^dm_wp_hup_off$"),
    ("sbx_sdk_protects_128", "src/sfp_i2c/sfp_img.c", "wp[i] = i < SFP_WP_SDK_END ? 0xFF : 0;",
     "wp[i] = i <= SFP_WP_SDK_END ? 0xFF : 0;", "^d_wp_on$|^dm_wp_on$"),
    ("sbx_sdk_110_c7", "src/sfp_i2c/sfp_img.c", "if (minor == 1) wp[110] = SFP_WP_SDK_110_MASK;",
     "if (minor == 1) wp[110] = 0xC7;", "^d_wp_on$"),
    ("apply_drops_hand_set", "src/sfp_i2c/sfp_i2c.c", "t[i] |= cur[i];", "(void)cur[i];", "^d_wp_keeps_hand_set$"),
    ("cli_inverted", "src/sfp_i2c/sfp_i2c.c", "r = dev_wp_range(minor, mode == 1, start, count);",
     "r = dev_wp_range(minor, mode != 1, start, count);", "^p_sdk$"),
    ("cli_parse_only", "src/sfp_i2c/sfp_i2c.c", "bool wpfail = pmode >= 0 && index != -1",
     "bool wpfail = pmode >= 9 && index != -1", "^p_sdk$"),
    ("status_always_off", "src/sfp_i2c/sfp_daemon.c", "D.wp_on ? \"true\" : \"false\",\n\t\t     !(D.wp_valid",
     "\"false\",\n\t\t     !(D.wp_valid", "^dm_wp_on$"),
]


if __name__ == "__main__":
    sys.exit(sm.img_sbx_main("wp_mutate", sm.SFP + "sfp_img.c", IMG_MUTANTS, SBX_MUTANTS))
