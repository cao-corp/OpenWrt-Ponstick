/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omng_envguard.h — the U-Boot variables no omci-utils-ng program may DELETE (W523, TASKS #465 follow-up, 2026-09-26).
 *
 * WHY. These hold THIS unit's identity, credential or calibration, and the U-Boot environment is often their ONLY copy:
 *   nPassword    the PLOAM password's env anchor: what the boot's onu step hands to `onu gtccs` when /etc/config/gpon
 *                names none (without it: the vendor default); factory- or ISP-provisioned, not in /etc/config/gpon unless
 *                someone put it there;
 *   nSerial      the GPON serial's env anchor (W922: config_onu's anchors_persist writes both from the configuration);
 *   goi_config   the optic calibration — per unit, lost = the laser never fires (CLAUDE.md HAZARDS);
 *   ethaddr      the unit's MAC.
 * W523 (bench, r569, 2026-09-26): a LOID change applied the LuCI way ran `sfp_i2c -g`, whose mode-1 branch wrote
 * `nPassword=""` — a delete — and the unit lost its PLOAM password. The env writers' tripwire (every variable OUTSIDE the
 * batch must survive byte-identical) could not see it: nPassword was IN the batch. This is the second, per-key rule.
 *
 * THE RULE (every env writer of the tree — config_onu, sfp_i2c, the monitor's `--env-write` child and ocal through
 * omng_env.c's write sequence omng_uenv_write, W1363; unit_env through its own ue_write_ok): a batch that would DELETE (empty
 * value) one of these while it is PRESENT is refused whole, logged, and nothing is written. No path has
 * a purpose that is "remove this variable" (DATA, W523 census: every writer of these four sets a non-empty value —
 * factoryreset/restore keep a parseable ethaddr, `update` writes a parsed goi_config, config_onu's anchors_persist writes
 * nSerial from a value that is one — `sfp_i2c -g`'s mirror until W922, which now writes nothing) EXCEPT the PLOAM password's
 * removal — the one exception below. A path whose purpose is to CHANGE one of them writes the new value and is not affected.
 * Deleting an ABSENT one is a no-op everywhere and stays allowed.
 * NOT covered, on purpose: omci_loid / omci_lpwd. Deleting them is a purpose of existing paths — a LOID the user removed
 * (config_onu's anchors_persist) and `factoryreset` — and the user's copy of both lives in /etc/config/gpon, which
 * `config_onu init` re-applies at every boot. nPassword is covered: an ISP's password may live in the env ONLY, so no path may
 * delete it by accident (sfp_i2c S19 — stock's -g did; W922: -g writes nothing at all); its deliberate removal is the one
 * exception below.
 *
 * PURE (no syscall, no runtime dependency): host tests include it as is. */
#ifndef OMNG_ENVGUARD_H
#define OMNG_ENVGUARD_H

#include <stdbool.h>

static const char *const OMNG_ENV_PROTECTED[] = { "nPassword", "nSerial", "goi_config", "ethaddr" };

static inline bool omng_env_name_eq(const char *a, const char *b)
{
	if (!a || !b) return false;
	while (*a && *a == *b) { a++; b++; }
	return *a == *b;
}

/* true for the four variables above (exact, case-sensitive name) */
static inline bool omng_env_protected(const char *name)
{
	for (unsigned i = 0; i < sizeof OMNG_ENV_PROTECTED / sizeof OMNG_ENV_PROTECTED[0]; i++)
		if (omng_env_name_eq(name, OMNG_ENV_PROTECTED[i])) return true;
	return false;
}

/* true when writing `value` to `name` would delete a protected variable that is present now (`present`): the refusal */
static inline bool omng_env_refuse_delete(const char *name, const char *value, bool present)
{
	return present && (!value || !value[0]) && omng_env_protected(name);
}

/*@ THE ONE EXCEPTION (W844, TASKS #637 — the reset to defaults; design port_scoping/omci_utils/DESIGN_FACTORY_RESET_FLASH_TOOLS.md
 * §2.4; W1036, R2 #5 — every removal of the PLOAM password). nPassword is the one protected variable with no factory value to
 * set instead, and "no PLOAM password" has ONE env form: the variable ABSENT — the boot's onu step then hands the driver the
 * vendor default (config_onu co_pure.h CO_PW_VENDOR_DEFAULT_WORDS; /etc/config/gpon's gpon.ploam.nPassword until W922 step 4),
 * what a unit that never had one uses (DATA: stock2's onu.sh took env nPassword, else its config's ten 0x30; the live unit's
 * env holds none). Ten 0x00 — what stock2's `sfp_i2c -g` mirrored from a cleared EEPROM field, and config_onu wrote for a
 * clear until W1036 — reached the OLT as a password of ten zero bytes, a third value; no writer makes it any more. The
 * exception is EXACTLY that one name, and it is ARMED only by the callers whose purpose is that removal: config_onu's
 * co_env_set_pw_clear — the anchor of a PLOAM password the user removed from /etc/config/gpon (anchors_persist, the intent
 * record's set -> absent) and `config_onu factoryreset` —; `omng unit_env reset` in preinit, from an env whose marker (pp_reset) names the slot that is booting
 * (src/unit_env/ue_core.c ue_reset_write_ok) — and (W848, TASKS #639, Q4) `omng unit_env restore` of ANOTHER module's archive
 * whose configuration holds no PLOAM password, for the identity rows of that restore only (ue_write_ok's foreign_id): the
 * backup's identity exactly, never this module's password left under it — and (W876) the restore of THIS module's own archive
 * whose snapshot holds no nPassword (and whose configuration no PLOAM password), for that one delete row (ue_write_ok's
 * own_lacks: the backup's identity exactly in that direction too, never another module's password left under the own backup's
 * — the r660 spare procedure found one there). nSerial is SET to the factory serial, never deleted;
 * goi_config and ethaddr are never written by any of them. Every other writer reaches omng_env_refuse_delete_reset with the
 * exception unarmed (omng_uenv_write's credential guard; only config_onu's co_env_set_pw_clear arms it) and is not affected.
 * Mutation-tested: src/unit_env/test/ue_mutate.py (the exception unarmed, widened to every protected name, …) and
 * src/common/envguard_test.py's `unit_env` writers. */
#define OMNG_ENV_RESET_MAY_DELETE "nPassword"
static inline bool omng_env_refuse_delete_reset(const char *name, const char *value, bool present, bool reset_armed)
{
	if (reset_armed && omng_env_name_eq(name, OMNG_ENV_RESET_MAY_DELETE)) return false;
	return omng_env_refuse_delete(name, value, present);
}

#endif
