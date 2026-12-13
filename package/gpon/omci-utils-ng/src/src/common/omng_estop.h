/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omng_estop.h — the OLT's EMERGENCY-STOP LATCH, our own persisted state (TASKS #632 (b), user 2026-10-27).
 *
 * G.984.3 O7: an ONU the OLT switched off (Disable_Serial_Number) stays off — across a restart too — until the OLT ends it.
 * The driver takes the latch at every boot as gtc_cfg_set's emergency-stop word (`onu gtccs … <estop> …`, config_onu boot's
 * onu step); omcid sets it 2 s after it enters O7 and clears it when it leaves O7 for O2 (omcid_alarm.c, stock2's event_cb).
 * Stock2 kept it in the U-Boot env (`fw_setenv ploam_emergency_stop_state 1|0`, its usock shell; onu.sh's
 * falcon_ploam_emergency_stop_state_get read it). U-Boot itself never reads that variable (W940: 0 in the live unit's U-Boot
 * strings), so the env was only a store — on mtd1, beside this unit's only goi_config. OUR store is a file:
 *   OMNG_ESTOP_PATH   one line, "1\n" (stopped) or "0\n" (the OLT ended it), 0644, replaced atomically (temp + fsync +
 *                     rename) and only when omcid's latch changes. Absent = 0. Kept by a sysupgrade (/etc/omci-ng/ is in
 *                     omci-utils-ng's keep.d list: a sysupgrade that keeps the settings is a restart, and G.984 wants the
 *                     stop kept), cleared by a factory reset (the overlay; the user's choice 2026-10-27 — an OLT that still
 *                     wants the module silent stops it again from its serial), never taken from a restored backup
 *                     (src/unit_env/ue.h UE_KEEP_OWN: the latch is this module's, set by its OLT).
 *   OMNG_ESTOP_ENV    the env variable it replaced: config_onu boot reads it ONLY while the file is absent, writes the file
 *                     from it and deletes it through config_onu's env writer (co_env_set: the MTD guard, the env-safety
 *                     verdict, compare-first) — a unit coming from stock2 or from an older image of ours keeps its stop, and
 *                     the variable is gone after one boot. Readers: config_onu boot (co_sys.c co_estop_boot), the logger (its
 *                     BUILD section), omcid only writes. */
#ifndef OMNG_ESTOP_H
#define OMNG_ESTOP_H

#include "base/base.h"
#include "io/io.h"
#include <string.h>
#include <sys/stat.h>

#define OMNG_ESTOP_DIR  "/etc/omci-ng"
#define OMNG_ESTOP_PATH "/etc/omci-ng/ploam_emergency_stop_state"
#define OMNG_ESTOP_ENV  "ploam_emergency_stop_state"

/* PURE: the latch a stored text means — "1" when its first line is exactly 1 (a CR before the newline tolerated), else "0"
 * (the rule of the old env reader: "0" or "1", anything else "0"). NULL (no file) = "0". */
static inline const char *omng_estop_of(const char *t)
{
	if (!t || t[0] != '1') return "0";
	return (t[1] == 0 || t[1] == '\n' || (t[1] == '\r' && (t[2] == 0 || t[2] == '\n'))) ? "1" : "0";
}

/* Write the latch ("1\n" / "0\n"); OMNG_ESTOP_DIR made when absent. 0 or -errno (nothing replaced). */
static inline int omng_estop_store(bool on)
{
	(void)mkdir(OMNG_ESTOP_DIR, 0755);
	return io_replace_file(OMNG_ESTOP_PATH, on ? "1\n" : "0\n", 2, 0644);
}

#endif
