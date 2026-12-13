/* SPDX-License-Identifier: GPL-2.0-only */
/*@ optic_cal.h — the vendor `optic config_apply` / `config_save` calibration engine (TASKS #589, W761 §12.6, W792 §5).
 *
 * SHARED so `ocal` (W761 §12 step 7, the production calibration writer) can link the same cal/CSV/goi code: this header
 * + optic_cal.c carry ONLY the engine; the applet front end (CLI, -v/-d/-t, dispatch) is optic_cli.c. The engine reuses
 * the already-proven goi_config key model from src/goi_decode (gd.h: gd_load, gd_find, gd_convert, gd_parse_num,
 * gd_fields[], gd_seq[], gd_cal_markers[]) — the record of every field's conversion/wire/setter is
 * port_scoping/a4_specs/W630_goi_config_decode.md.
 *
 * WHAT config_apply does (DATA, W630 §3 + the vendor main dispatch @0x401cb8 → fn 0x404bb8):
 *   1. load /etc/config/goi_defaults then /etc/config/goi_config into one key table (later overrides), plus
 *      /etc/optic/goi_age as the key "LaserAge";
 *   2. "sanitize" goi_config ALONE (version-gated defaults, zero/int16/over-current removals, legacy V0K_Tref) and
 *      REWRITE /etc/config/goi_config;
 *   3. read each key (gd_seq order, the previous-slot rule), convert (gd_convert), build the nine ioctl structs and
 *      issue the SET family — goi_cfg_set / goi_range_cfg_set / fcsi_cfg_set / mm_cfg_set / mpd_cfg_set / omu_cfg_set /
 *      bosa_rx_cfg_set / bosa_tx_cfg_set / dcdc_apd_cfg_set (the SCALAR laser config — bit-faithful via gd_fields);
 *   4. build FOUR per-Kelvin tables (type 3 laser_ref / 4 VAPD / 5 RSSI1490_corr / 6 tcorrext — ⚠ W792b CLAUSE-2
 *      correction: W792's "4=ibiasimod/5=vapd" was WRONG; ibiasimod is kernel-derived, never sent) in userspace from
 *      the /etc/optic CSV tables and issue ONE goi_table_set per table — the 10-byte payload is {u32 type; u16 count;
 *      u32 ptr}, an OUT-OF-BAND heap pointer to `count` rows (NOT one SET per row). FULLY IMPLEMENTED in the vendor's
 *      float arithmetic; see optic_cal.c §TABLE DECODE. (goi_range_cfg.sat_min/sat_max also = fn_402244 here = 111/199.)
 * config_save (fn 0x4049b0): load the config (for the range + Tci/Tcd), issue the out-of-band FIO_GOI_TABLE_GET
 * (result DISCARDED), re-build the laser table from the CSV, write it back with a goi_table_set, and rewrite
 * /etc/optic/goi_table_laser_ref.csv (with %.3f). ⚠ goi_age is NOT written (DATA, W792b).
 *
 * The nine SET ioctls (DATA, W630 §3.5; ids are the 7.5.1 literals cross-checked against our r536 header snapshot):
 *   goi_cfg_set       0x8032c901  50 B      bosa_rx_cfg_set   0x8016cf00  22 B
 *   goi_range_cfg_set 0x8028c903  40 B      bosa_tx_cfg_set   0x8022cf02  34 B
 *   fcsi_cfg_set      0x8004ca00   4 B      dcdc_apd_cfg_set  0x8010d100  16 B
 *   mm_cfg_set        0x8036cb00  54 B      goi_table_set     0x800ac905  10 B {u32 type;u16 count;u32 ptr} OOB
 *   mpd_cfg_set       0x8064cc00 100 B      goi_table_get     0xc00bc906  11 B {u32 type;u8 flag;u16 count;u32 ptr} OOB
 *   omu_cfg_set       0x800bce00  11 B
 */
#ifndef OPTIC_CAL_H
#define OPTIC_CAL_H
#include "base/base.h"

/*@ the engine with the vendor engine's own lines (W845 for ocal, W859 for optic): `err` / `out` print to stderr / stdout.
 *  - files = false — ocal's ocal_optic_drv_init: the caller ran the engine's first phase (ocal_goi.c og_sanitize: the
 *    loader's and the sanitizer's lines, goi_config rewritten) and hands in `calibrated` / `ver`; the VAPD CSV is read from
 *    disk as that phase left it.
 *  - files = true — `optic config_apply`: the engine reads the files itself and prints the vendor loader's lines — phase 1
 *    "Can't read GOI config from '…'" / "<path>: ignoring line <n> '<line>'" on goi_config alone, phase 2 the same on
 *    goi_defaults (unreadable: "Can't read default GOI config from '…'" + "goi_config_load error -1", the engine returns -2
 *    before any ioctl) and goi_config (its ignored lines again only when phase 1 left it unchanged — the vendor reloads its
 *    rewritten file otherwise), "Can't read laser age, assuming 0" — and derives `calibrated` (a calibration key in
 *    goi_config ALONE) and `ver` (global.CalibrationTimestamp of the merged files: "; OCAL V%u.%u.%u", else "OCAL%u.%u.%u";
 *    a field that does not parse prints 0 — the vendor prints its stack there, §G "optic config_apply engine lines"). The
 *    sanitizer's lines are NOT printed: they announce the goi_config / CSV rewrite optic's in-memory sanitizer never makes
 *    (DEVIATIONS §G "sanitizer applied IN MEMORY"); the VAPD CSV is the in-memory rebuild.
 * Both: before config_mpd's SET "no backwards compatibility mode used" (not calibrated) or "calibration was done with OCAL V
 * %d.%d.%d" (out); a failed SET's "ERROR: <name> ioctl access" + "<stage> error %d" (err) and the engine returns at the first
 * failed SET stage, -3 config_goi … -10 config_dcdc_apd (a failed bosa_rx is printed only: config_bosa answers bosa_tx);
 * each table step's lines (the CSV loader's — "config table <csv> not found, using defaults" … —, the builders', a failed
 * send's and the step's "read_table_… error %d") and its -14 / -15 / -17 / -18. That return IS optic's exit code: the vendor
 * main returns the verb's result (optic @0x401ce4, W796 §2.9). `l` NULL: no line, every SET sent, the first SET error
 * returned (no caller since W859; kept for a quiet library use). */
struct optic_cal_lines {
	void (*err)(const char *fmt, ...);
	void (*out)(const char *fmt, ...);
	bool calibrated;
	u32 ver[3];
	bool files;
	/*@ the goi_defaults TEXT to use instead of reading /etc/config/goi_defaults (NULL: the file) — config_onu's boot hands in
	 * the P0/P1-normalised copy (W908, #658 F-B: goi_decode's gd_norm in process, where a /tmp copy was bind-mounted over the
	 * file around this call); the loader's lines still name /etc/config/goi_defaults, as they did through the bind */
	const char *def_text;
	u32 def_len;
	/* the board whose goi_defaults values and legacy-rewrite switch apply (src/common/omng_board.h); NULL = this
	 * unit's (omng_board_get). With def_text NULL the file is read and the board's values appended (omng_board_goi_text);
	 * a caller handing def_text hands it with them already (config_onu's step O: before the P0/P1 normaliser, so the
	 * calibration's own power targets still win). */ /*@ W1178 */
	const struct omng_board_row *board;
};
int optic_cal_apply_ex(int fd, const struct optic_cal_lines *l);

/* `optic config_save`: a discarded bulk FIO_GOI_TABLE_GET, then the laser table rebuilt from goi_table_laser_ref.csv is
 * written back (goi_table_set type 3) and the CSV's measured rows rewritten; goi_age is not touched. An ExtCorr
 * span outside 0..1000 does nothing and returns 0; Min > Max returns -1 before any ioctl. The exit code. */ /*@ W792b; #631 */
int optic_cal_save(int fd);

/* config_save's CSV "%.3f" cell as an EXACT 1/1000 decimal of raw/divisor (ith = raw/256, se = raw/64), rounded half
 * up, written as "<int>.<3-digit>" into out — uClibc's tie rounding, which musl's "%.3f" does not have (it rounds a tie to
 * even); the CSV compares byte-exact with the vendor's in cases/optic.py control_config_save (save_tie) / control_save_ranges. */
void optic_cal_fmt_milli3(char *out, u32 cap, s32 raw, u32 divisor);

#endif
