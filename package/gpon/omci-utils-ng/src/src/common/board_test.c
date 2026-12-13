/* SPDX-License-Identifier: GPL-2.0-only */
/*@ board_test.c — the board fact (omng_board.h, W1178) and what config_apply's key model makes of a board's values, on the host.
 * TEST ONLY.   board_test <goi_defaults> [ma5671a_mtd0.bin|-] [g010sa_mtd0.bin|-]
 *   goi_defaults: the image's shipped file (gpon-stack-config); the two U-Boot partitions are optional real dumps (git-ignored:
 *   device_backup/mtd0_uboot.bin, a tester's G-010S-A mtd0 — never in the tree): each absent one prints SKIP, never a pass.
 * Each check prints "ok <name>" or "FAIL <name>"; rc 0 all passed · 1 a check failed · 2 an input unreadable.
 * The key-model checks run gd_render (the engine `optic config_apply` and the boot's step O run, src/goi_decode) on a SYNTHETIC
 * calibration with the key set of the tester's G-010S-A (names only, invented values; W1178 §3): its merged table is what the
 * driver is handed. */
#include "omng_board.h"
#include "gd.h"
#include "sha256/sha256.h"
#include "str/str.h"
#include "arena/arena.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_fail, g_ok;
static void check(bool c, const char *name)
{
	printf("%s %s\n", c ? "ok" : "FAIL", name);
	if (c) g_ok++; else g_fail++;
}

static char *slurp(const char *p, u32 *len)
{
	FILE *f = fopen(p, "rb");
	if (!f) return NULL;
	static char buf[4][1 << 20];
	static int k;
	char *b = buf[k++ & 3];
	size_t n = fread(b, 1, sizeof buf[0] - 1, f);
	fclose(f);
	b[n] = 0;
	*len = (u32)n;
	return b;
}

static const char *id(const struct omng_board_row *r) { return r ? r->id : "(none)"; }

/*@ the A's calibration KEY SET (W1175 §3 / W1178: the env goi_config's 32 names; no LoopMode, V0K_Tref, VAPD_scal_ref_*) with
 * invented values; OCAL 7.6.4 (newer than 7.0.5: no version default fires, as on the unit) */
static const char CAL_A[] =
	"config goi 'global'\n\toption CalibrationTimestamp '2019-01-01 00:00:00; OCAL V7.6.4'\n"
	"config goi 'transmit_power'\n\toption P1_0 '3500'\n\toption P0_0 '190'\n"
	"config goi 'monitor'\n\toption MPD_Calibration_PL0 '1'\n\toption TiaGain_PL0 '0'\n\toption TiaGain_PL1 '1'\n"
	"\toption MPD_Calibration_PL1 '1'\n\toption TiaGain_PL2 '2'\n\toption MPD_Calibration_PL2 '1'\n"
	"\toption Dcalref0_PL0 '100'\n\toption Dcalref1_PL0 '200'\n\toption Dcalref0_PL1 '100'\n\toption Dcalref1_PL1 '200'\n"
	"\toption Dcalref0_PL2 '100'\n\toption Dcalref1_PL2 '200'\n\toption Dref0_PL0 '10'\n\toption Dref1_PL0 '20'\n"
	"\toption MPDxt_PL0 '1'\n\toption Imodref_PL0 '30'\n\toption Dref0_PL1 '10'\n\toption Dref1_PL1 '20'\n"
	"\toption MPDxt_PL1 '1'\n\toption Imodref_PL1 '30'\n\toption Dref0_PL2 '10'\n\toption Dref1_PL2 '20'\n"
	"\toption MPDxt_PL2 '1'\n\toption Imodref_PL2 '30'\n"
	"config goi 'measurement'\n\toption Tscal_ref '0.510'\n\toption RSSI_1490dark_ref '0.001'\n"
	"\toption RSSI_1490scal_ref '0.04'\n\toption RSSI_1490parabolic_ref '0'\n"
	"config goi 'fcsi'\n\toption GVS '0xFEA5'\n";

/*@ W1435 Z45: an OLD-layout calibration (the T&W board's: its APD DC/DC values under temperature_tables; names as on the three
 * dumps, invented values) — calibrated by its MPD keys */
static const char CAL_OLD[] =
	"config goi 'monitor'\n\toption Dcalref0_PL0 '100'\n\toption Dcalref1_PL0 '200'\n\toption Dref0_PL0 '10'\n"
	"\toption Dref1_PL0 '20'\n"
	"config goi 'temperature_tables'\n\toption VAPD_offset '5.5'\n\toption VAPD_ext_supply '3.31'\n"
	"\toption Tref '301'\n\toption VAPD_bd_ref '38.125'\n\toption VAPD_scal_ref '0.09'\n";

static struct gd_tab g_t;
static bool g_dcdc;                    /*@ gd_in.dcdc_old_place for merged() (W1435 Z45) */
/* the merged table config_apply sends for (defaults text, calibration, board's rewrite switch) */
static const char *merged(const char *def, u32 dl, const char *cfg, bool no_legacy, const char *key)
{
	static u8 mem[96 * 1024];
	static struct co_goi g;
	static char out[768 * 1024];
	struct gd_in in;
	memset(&in, 0, sizeof in);
	in.source = "rootfs";
	in.cfg_text = cfg;
	in.cfg_len = (u32)strlen(cfg);
	in.def_text = def;
	in.def_len = dl;
	in.def_path = "/etc/config/goi_defaults";
	in.no_legacy_tref = no_legacy;
	in.dcdc_old_place = g_dcdc;
	struct arena a;
	arena_init(&a, mem, sizeof mem);
	strbuf sb;
	sb_init(&sb, out, sizeof out);
	memset(&g_t, 0, sizeof g_t);
	if (gd_render(&in, &a, &g, &g_t, &sb) < 0) return "(overflow)";
	struct gd_kv *kv = gd_find(&g_t, key);
	return kv ? kv->val : "(absent)";
}

int main(int argc, char **argv)
{
	if (argc < 2) {
		fputs("usage: board_test <goi_defaults> [ma5671a_mtd0.bin|-] [g010sa_mtd0.bin|-]\n", stderr);
		return 2;
	}
	u32 dl;
	char *def = slurp(argv[1], &dl);
	if (!def) { fprintf(stderr, "board_test: cannot read %s\n", argv[1]); return 2; }
	const char *bs;
	const struct omng_board_row *cig = omng_board_by_id("cig"), *sps = omng_board_by_id("sps"), *dflt = omng_board_default();
	const struct omng_board_row *tw = omng_board_by_id("tw");
	check(cig && sps && tw && cig->asc0_pin_mode && !sps->asc0_pin_mode, "rows.present");
	if (!tw) return 1;
	/*@ W1435 Z45: T&W's package lacks pads 5 and 6; every other row has every pad */
	check(!omng_board_has_pad(tw, 5) && !omng_board_has_pad(tw, 6) && omng_board_has_pad(tw, 4) && omng_board_has_pad(tw, 45) &&
	      omng_board_has_pad(sps, 5) && omng_board_has_pad(cig, 5) && omng_board_has_pad(dflt, 5) && omng_board_has_pad(NULL, 5),
	      "pads.tw_no_5_6_only");
	check(tw->goi_dcdc_old_place && !sps->goi_dcdc_old_place && !cig->goi_dcdc_old_place && !dflt->goi_dcdc_old_place,
	      "rows.dcdc_old_place_tw_only");

	/* ---- the match: U-Boot bytes, then the env ---- */
	static u8 part[256 * 1024];
	memset(part, 0xff, sizeof part);
	static const char A_BANNER[] = "U-Boot 2015.04-lantiq-gpon-1.3.6.1 (Feb 07 2018 - 17:12:06)";
	static const char M_BANNER[] = "U-Boot 2011.12-lantiq-gpon-1.2.24 (Nov 03 2014 - 22:46:28)";
	memcpy(part + 0x2b000, A_BANNER, sizeof A_BANNER);
	const struct omng_board_row *r = omng_board_match(NULL, part, sizeof part, NULL, &bs);
	check(r == cig && str_eq(bs, "uboot_release"), "match.release_a");
	memset(part, 0xff, sizeof part);
	memcpy(part + 0x2b000, M_BANNER, sizeof M_BANNER);
	r = omng_board_match(NULL, part, sizeof part, NULL, &bs);
	check(r == sps && str_eq(bs, "uboot_release"), "match.release_ma");
	memset(part, 0xff, sizeof part);
	memcpy(part + 0x2b000, "U-Boot 2015.04 (", 16);
	check(omng_board_match(NULL, part, sizeof part, NULL, &bs) == NULL && str_eq(bs, "none"), "match.bare_2015_bytes_none");
	/* a LATER release whose text starts with the row's is another U-Boot (the release ends at " (") */
	{
		static u8 p2[4096];
		static const char LATER[] = "U-Boot 2015.04-lantiq-gpon-1.3.6.12 (Jan 01 2020 - 00:00:00)";
		memcpy(p2, LATER, sizeof LATER);
		check(omng_board_match(NULL, p2, sizeof p2, NULL, &bs) == NULL &&
		      omng_board_match(NULL, NULL, 0, LATER, &bs) == NULL, "match.release_prefix_none");
	}
	/* the partition was read and names nothing: an env `ver` saying G-010S-A does not override its bytes */
	check(omng_board_match(NULL, part, sizeof part, A_BANNER, &bs) == NULL, "match.bytes_beat_env");
	check(omng_board_match(NULL, NULL, 0, A_BANNER, &bs) == cig && str_eq(bs, "env_ver"), "match.env_a");
	check(omng_board_match(NULL, NULL, 0, "U-Boot 2015.04", &bs) == NULL, "match.env_bare_2015_none");
	check(omng_board_match(NULL, NULL, 0, M_BANNER, &bs) == sps, "match.env_ma");
	/*@ W1435 Z45: both T&W builds, by their banner and by the env's `ver` (each unit's env carries its own build's) */
	{
		static const char T1[] = "U-Boot 2011.12-lantiq-gpon-1.2.16-svn24575 (Oct 11 2014 - 10:00:00)";
		static const char T2[] = "U-Boot 2011.12-lantiq-gpon-1.2.16-gDCC7715 (May 05 2016 - 10:00:00)";
		static u8 p2[4096];
		bool ok = true;
		for (int k = 0; k < 2; k++) {
			const char *b = k ? T2 : T1;
			memset(p2, 0xff, sizeof p2);
			memcpy(p2 + 100, b, strlen(b));
			ok &= omng_board_match(NULL, p2, sizeof p2, NULL, &bs) == tw && str_eq(bs, "uboot_release");
			ok &= omng_board_match(NULL, NULL, 0, b, &bs) == tw && str_eq(bs, "env_ver");
		}
		check(ok, "match.tw_both_builds");
	}
	check(omng_board_match(NULL, NULL, 0, NULL, &bs) == NULL && str_eq(bs, "none"), "match.nothing");
	u8 h[32] = { 0 };
	check(omng_board_match(h, NULL, 0, NULL, &bs) == NULL, "match.unknown_sha");

	/* the real partitions (optional): the sha256 names the row, and each is NOT the other's */
	for (int k = 2; k <= 3; k++) {
		const char *want = k == 2 ? "sps" : "cig", *nm = k == 2 ? "real.ma5671a_sha" : "real.g010sa_sha";
		u32 n = 0;
		char *m = argc > k && strcmp(argv[k], "-") ? slurp(argv[k], &n) : NULL;
		if (!m) { printf("SKIP %s (no dump given)\n", nm); continue; }
		struct sha256 c;
		sha256_init(&c);
		sha256_update(&c, m, n);
		sha256_final(&c, h);
		r = omng_board_match(h, (const u8 *)m, n, NULL, &bs);
		check(r && str_eq(r->id, want) && str_eq(bs, "uboot_sha256"), nm);
		r = omng_board_match(NULL, (const u8 *)m, n, NULL, &bs);
		check(r && str_eq(r->id, want) && str_eq(bs, "uboot_release"), k == 2 ? "real.ma5671a_release" : "real.g010sa_release");
		printf("  %s: board %s\n", nm, id(r));
	}

	/* ---- the goi_defaults text ---- */
	static char txt[64 * 1024];
	check(omng_board_goi_text(dflt, def, dl, txt, sizeof txt) == 0 && omng_board_goi_text(sps, def, dl, txt, sizeof txt) == 0,
	      "goi.text_none_off_board");
	u32 tl = omng_board_goi_text(cig, def, dl, txt, sizeof txt);
	check(tl > dl && !memcmp(txt, def, dl), "goi.text_keeps_file");
	check(omng_board_goi_text(cig, def, dl, txt, dl + 8) == 0, "goi.text_too_small_none");
	tl = omng_board_goi_text(cig, def, dl, txt, sizeof txt);
	/* every board value is what the merged table holds; every other key what goi_defaults alone gives */
	struct gd_tab plain, brd;
	memset(&plain, 0, sizeof plain);
	memset(&brd, 0, sizeof brd);
	gd_load(&plain, def, dl, GD_SRC_DEFAULT);
	gd_load(&brd, txt, tl, GD_SRC_DEFAULT);
	bool vals = brd.ignored_lines == plain.ignored_lines, others = true;
	for (u32 i = 0; i < cig->ngoi; i++) {
		char k[160];
		snprintf(k, sizeof k, "%s.%s", cig->goi[i].section, cig->goi[i].key);
		struct gd_kv *kv = gd_find(&brd, k);
		vals &= kv && str_eq(kv->val, cig->goi[i].value);
	}
	for (u32 i = 0; i < plain.n; i++) {
		bool boardkey = false;
		for (u32 j = 0; j < cig->ngoi; j++) {
			char k[160];
			snprintf(k, sizeof k, "%s.%s", cig->goi[j].section, cig->goi[j].key);
			boardkey |= str_eq(k, plain.kv[i].key);
		}
		struct gd_kv *kv = gd_find(&brd, plain.kv[i].key);
		if (!boardkey) others &= kv && str_eq(kv->val, plain.kv[i].val);
	}
	check(vals, "goi.board_values_read");
	check(others && brd.n == plain.n, "goi.other_keys_unchanged");

	/* ---- what config_apply hands the driver (the A's key set) ---- */
	/*@ MA5671A / G-010S-P / any board without a row: the file as it is, the legacy rewrite on — as before W1178 */
	check(str_eq(merged(def, dl, CAL_A, false, "bosa.LoopMode"), "1"), "apply.default_loopmode_1");
	check(str_eq(merged(def, dl, CAL_A, false, "measurement.V0K_Tref"), "1255"), "apply.default_v0k_1255");
	check(!str_eq(merged(def, dl, CAL_A, false, "measurement.Tscal_ref"), "0.510"), "apply.default_tscal_rewritten");
	check(str_eq(merged(def, dl, CAL_A, false, "measurement.Tbosa_source"), "1"), "apply.default_tbosa_1");
	/* the G-010S-A: its own defaults, no rewrite (Nokia's optic), and the unit's keys still win */
	check(str_eq(merged(txt, tl, CAL_A, true, "bosa.LoopMode"), "2"), "apply.cig_loopmode_2");
	check(str_eq(merged(txt, tl, CAL_A, true, "measurement.V0K_Tref"), "1200"), "apply.cig_v0k_1200");
	check(str_eq(merged(txt, tl, CAL_A, true, "measurement.Tscal_ref"), "0.510"), "apply.cig_tscal_own");
	check(str_eq(merged(txt, tl, CAL_A, true, "measurement.Tbosa_source"), "0"), "apply.cig_tbosa_0");
	check(str_eq(merged(txt, tl, CAL_A, true, "transmit_power.P0_0"), "190") &&
	      str_eq(merged(txt, tl, CAL_A, true, "transmit_power.P1_0"), "3500"), "apply.cig_unit_power_wins");
	check(str_eq(merged(txt, tl, CAL_A, true, "ranges.TableTemp_IntNom_Min"), "177"), "apply.cig_table_min");
	/* a calibration WITH V0K_Tref keeps its own on both */
	static char cal_v[sizeof CAL_A + 64];
	snprintf(cal_v, sizeof cal_v, "%sconfig goi 'measurement'\n\toption V0K_Tref '1230'\n", CAL_A);
	check(str_eq(merged(txt, tl, cal_v, true, "measurement.V0K_Tref"), "1230") &&
	      str_eq(merged(def, dl, cal_v, false, "measurement.V0K_Tref"), "1230"), "apply.unit_v0k_wins");
	/* the normaliser's plan on the board's text: the calibration's transmitter P0/P1 still land last (step O's order) */
	static char cal_t[sizeof CAL_A + 128], ovl[96 * 1024];
	snprintf(cal_t, sizeof cal_t, "%s", CAL_A);
	char *tp = strstr(cal_t, "config goi 'transmit_power'");
	if (tp) memcpy(tp, "config goi 'transmitter'   ", 27);
	struct gd_norm np;
	u32 ol = 0;
	gd_norm(cal_t, (u32)strlen(cal_t), txt, tl, &np, ovl, sizeof ovl, &ol);
	check(np.verdict == GD_NORM_ADD && str_eq(merged(ovl, ol, cal_t, true, "transmit_power.P0_0"), "190") &&
	      str_eq(merged(ovl, ol, cal_t, true, "bosa.LoopMode"), "2"), "apply.cig_normaliser_after_board");

	/*@ W1435 Z45 — T&W: an old-layout calibration's own DC/DC value is the one sent (its firmware runs it), the board's
	 * default stands where the calibration has none; on every other board goi_defaults' new-place value still wins (7.5.1's
	 * CLI on stock2's files) */
	{
		static char twt[64 * 1024];
		u32 twl = omng_board_goi_text(tw, def, dl, twt, sizeof twt);
		g_dcdc = true;
		bool tw_own = twl && str_eq(merged(twt, twl, CAL_OLD, false, "dcdc_apd.VAPD_offset"), "5.5") &&
			      str_eq(merged(twt, twl, CAL_OLD, false, "dcdc_apd.VAPD_ext_supply"), "3.31") &&
			      str_eq(merged(twt, twl, CAL_OLD, false, "temperature_tables.VAPD_offset"), "(absent)");
		bool tw_dflt = str_eq(merged(twt, twl, CAL_OLD, false, "dcdc_apd.VAPD_current_limit"), "2.00") &&
			       str_eq(merged(twt, twl, CAL_OLD, false, "dcdc_apd.VAPD_enable"), "1");
		/* a calibration holding the NEW place keeps it (the rule only lifts a DEFAULT) */
		static char cal_n[sizeof CAL_OLD + 64];
		snprintf(cal_n, sizeof cal_n, "%sconfig goi 'dcdc_apd'\n\toption VAPD_offset '4.25'\n", CAL_OLD);
		bool tw_new = str_eq(merged(twt, twl, cal_n, false, "dcdc_apd.VAPD_offset"), "4.25");
		g_dcdc = false;
		bool ma = str_eq(merged(def, dl, CAL_OLD, false, "dcdc_apd.VAPD_offset"), "3.0") &&
			  str_eq(merged(def, dl, CAL_OLD, false, "dcdc_apd.VAPD_ext_supply"), "3.30");
		check(tw_own, "apply.tw_dcdc_unit_old_place_wins");
		check(tw_dflt, "apply.tw_dcdc_board_default_stands");
		check(tw_new, "apply.tw_dcdc_unit_new_place_wins");
		check(ma, "apply.default_dcdc_defaults_win");
	}

	printf("board_test: %d ok, %d failed\n", g_ok, g_fail);
	return g_fail ? 1 : 0;
}
