/* SPDX-License-Identifier: GPL-2.0-only */
/*@ ocal_cal.c — the ocal %f verbs (W793; parallels src/optic/optic_cal.c).
 *
 * The %f getters/setters and the mpd/laser search + table verbs: C float/double + snprintf("%f") + strtof/strtod (+ libm
 * when a verb needs it); the ocal link appends -lm. The integer handlers, the server, sscanf, dispatch and OC_VERBS are
 * in ocal_cli.c.
 *
 * Every formula here was derived from the shipped vendor `ocal` ELF driven under qemu + the fakedev shim (W793; the
 * recorder is agents/w793_ocal/rec.py), cross-checked instruction-by-instruction where noted, and is PROVEN against
 * the vendor by tools/vendor_exec_diff/cases/ocal.py — the float ack fields with a last-ULP tolerance (musl vs the
 * shipped uClibc 0.9.33 %f), everything else byte-exact. DATA = read from the binary/trace; INFERENCE = a conclusion.
 */
#include "ocal.h"
#include "ocal_usage.h"
#include <stdio.h>     /* snprintf %f, matched by the harness's ULP-tolerant comparator */
#include <stdlib.h>    /* strtof / strtod */
#include "str/str.h"
#include "mono/mono.h"
#include <string.h>
#include <math.h>      /*@ sqrt / floor: the characterisation (W845; oc_pow_half) */

/* (the optic structs reach the kernel in native MIPS big-endian order: lib/base's get_be16/32, set_be16/32) */

/* append "name=%f " exactly like the vendor's IFXOS_FPrintf("%f") (6 fraction digits, default precision). The
 * comparator in cases/ocal.py tolerates the last ULP between musl and uClibc on these fields. */
void ocf_f(strbuf *out, const char *name, double v)
{
	char b[80];
	int n = snprintf(b, sizeof b, "%s=%f ", name, v);
	if (n > 0) sb_puts(out, b);
}

/* ---- the optic ioctl ids this file uses (DATA: recorded from the vendor ocal daemon under qemu + fakedev). ---- */
#define FIO_OCAL_RSSI_AV_GET      0xc005d02fu  /* _IOWR MM/CAL, 5 B: req[0]=0x0a (current source), reply BE16@0 */
#define FIO_OCAL_DCDC_APD_ENABLE  0x2000d102u  /* _IO CAL */
#define FIO_OCAL_DCDC_APD_DISABLE 0x2000d103u  /* _IO CAL */
#define FIO_OCAL_ACTUAL_ITH_SE    0x4018cf0du  /* _IOR BOSA, 24 B: ith = BE16@12/256, se = BE16@14/64 */
#define FIO_OCAL_GOI_RANGES_GET   0x4008c911u  /* _IOR GOI, 8 B: ibias_min = BE16@4/256, imod_min = BE16@6/256 */
#define FIO_OCAL_LASER_BIAS_GET   0x4002d011u  /* _IOR CAL, 2 B: bias_current = BE16@0/256 */
#define FIO_OCAL_LASER_MOD_GET    0x4002d013u  /* _IOR CAL, 2 B: modulation_current = BE16@0/256 */
#define FIO_OCAL_DEBUG_ENABLE     0x2000d000u  /* _IO CAL */
#define FIO_OCAL_MGF_SEL          0x8001d018u  /* _IOW CAL, 1 B: tia_gain_selector */
#define FIO_OCAL_MGF_MODE         0x8001d01cu  /* _IOW CAL, 1 B: constant 2 */
#define FIO_OCAL_OFFSET_FIND      0x2000d026u  /* _IO CAL: run the offset find / apply */
#define FIO_OCAL_MPD_OFFSET_READ  0x400cd025u  /* _IOR CAL, 12 B: tia offsets {coarse@0,fine@2,...,p1c@8,p1f@10} */
#define FIO_OCAL_MPD_LEVEL_GET    0xc00cd029u  /* _IOWR CAL, 12 B: req {0; tia_input@4; burst@8}; levels BE16@0/@2 */
#define FIO_OCAL_TARGET_LEVEL     0xc008d03du  /* _IOWR CAL, 8 B: req 4xBE16=(s32)(f*256); levels BE16@0/@2 */
#define FIO_OCAL_CFR_READ1        0x4004d004u  /* _IOR CAL, 4 B: read-and-discard (a probe the vendor issues first) */
#define FIO_OCAL_CFR_READ2        0x4004cf09u  /* _IOR CAL/BOSA, 4 B: its 4 bytes become the cfr-ratio request[0..3] */
#define FIO_OCAL_CFR_RATIO        0xc006d037u  /* _IOWR CAL, 6 B: req {CFR_READ2[0..3]; 0x00; 0x41}; cfr BE16@0/@2/@4 /512 */
#define FIO_OCAL_BOSA_LOOPMODE_GET 0x4004cf0bu /* _IOR BOSA, 4 B: laser_current_set reads this, then fails -1 (fake) */

/* a scale constant applied to a signed-or-unsigned device codeword. All vendor scales here are exact powers of two,
 * so (float)x * SCALE is exact and uClibc/musl %f agree byte-for-byte on these fixtures (the green cases pick
 * positive codewords; the ULP tolerance covers any non-dyadic value a future fixture might use). */
#define S16   (1.0f / 16384.0f)
#define S256  (1.0f / 256.0f)
#define S64   (1.0f / 64.0f)

/* ⚠ OCAL_MUTANT mis-scales av_curr (1/16384 -> 1/8192): a float MIS-SCALE mutation that the exec-diff float
 * comparator MUST catch (av_curr diverges from the vendor by 2x). */
#ifdef OCAL_MUTANT
#define S_AVCURR (1.0f / 8192.0f)
#else
#define S_AVCURR S16
#endif

/*@ ---- the shared RSSI/APD average-current read (DATA, vendor engine @0x405ea0 -> device read @0x405e54): write the
 * current-source selector 0x0a into byte 0 of a 5-byte buffer, _IOWR 0xc005d02f, value = BE16@0 of the reply. racg
 * reports it directly; apd_current enables the APD first, apd_leak disables it first (DATA, recorder). Each level
 * prints its own failure (W843): the device read "CAL_MEASURE_RSSI_1490_GET FAILED", the engine
 * "ocal_rssi_1490_av_current_int_get FAILED"; both return -1. ---- */
static int oc_rssi_raw(int fd, u32 *raw)                        /*@ @0x405e54 */
{
	u8 b[5] = {0};
	b[0] = 0x0a;
	if (oc_iocmd(fd, FIO_OCAL_RSSI_AV_GET, b, 5) != 0) {
		oc_dbg(OC_ERR, "CAL_MEASURE_RSSI_1490_GET FAILED\n");
		return -1;
	}
	*raw = get_be16(b + 0);
	return 0;
}
static int oc_read_avcurr(int fd, float *out)                   /*@ @0x405ea0 */
{
	u32 raw;
	int e = oc_rssi_raw(fd, &raw);
	if (e) {
		oc_dbg(OC_ERR, "ocal_rssi_1490_av_current_int_get FAILED\n");
		return e;
	}
	*out = (float)(s32)raw * S_AVCURR;
	return 0;
}

int h_racg(int fd, const char *a, strbuf *o)
{
	if (oc_help(a, U_RACG, o)) return 0;
	float v = 0.0f;
	int e = oc_read_avcurr(fd, &v);
	oc_err(o, e); ocf_f(o, "av_curr", (double)v); oc_end(o); return 0;
}
/*@ apd_current_get / apd_leak_get (engines @0x4099e4 / @0x406cc4): the APD switch (a failure prints and ends the verb
 * with -1 — the read is not issued), then the shared read (a failure adds "ocal_rssi_1490_av_current_get execution
 * FAILED"); the value stays 0 on either failure. */
static int oc_apd_then_read(int fd, u32 req, const char *fail, float *v)
{
	if (oc_iocmd(fd, req, 0, 0) != 0) {
		oc_dbg(OC_ERR, "%s", fail);
		return -1;
	}
	if (oc_read_avcurr(fd, v) != 0) {
		oc_dbg(OC_ERR, "ocal_rssi_1490_av_current_get execution FAILED\n");
		*v = 0.0f;
		return -1;
	}
	return 0;
}
int h_acg(int fd, const char *a, strbuf *o)
{
	if (oc_help(a, U_ACG, o)) return 0;
	float v = 0.0f;
	int e = oc_apd_then_read(fd, FIO_OCAL_DCDC_APD_ENABLE, "DCDC_APD_ENABLE execution FAILED\n", &v);
	oc_err(o, e); ocf_f(o, "apd_current_val", (double)v); oc_end(o); return 0;
}
int h_alg(int fd, const char *a, strbuf *o)
{
	if (oc_help(a, U_ALG, o)) return 0;
	float v = 0.0f;
	int e = oc_apd_then_read(fd, FIO_OCAL_DCDC_APD_DISABLE, "DCDC_APD_DISABLE execution FAILED\n", &v);
	oc_err(o, e); ocf_f(o, "leakage_current_val", (double)v); oc_end(o); return 0;
}

/*@ actual_ith_se_get (DATA, engine @0x4095ec): read the 24-B BOSA calibration struct; ith = BE16@12/256, se =
 * BE16@14/64. A failure prints "BOSA_TX_STATUS_GET FAILED" and reports -1 with both 0. */
int h_aisg(int fd, const char *a, strbuf *o)
{
	if (oc_help(a, U_AISG, o)) return 0;
	u8 b[24] = {0};
	int e = 0;
	float ith = 0.0f, se = 0.0f;
	if (oc_iocmd(fd, FIO_OCAL_ACTUAL_ITH_SE, b, 24) != 0) {
		oc_dbg(OC_ERR, "BOSA_TX_STATUS_GET FAILED\n");
		e = -1;
	} else {
		ith = (float)get_be16(b + 12) * S256;
		se  = (float)get_be16(b + 14) * S64;
	}
	oc_err(o, e); ocf_f(o, "ith", (double)ith); ocf_f(o, "se", (double)se); oc_end(o); return 0;
}

/*@ goi_ranges_get (DATA, engine @0x409780): read the 8-B GOI ranges struct; ibias_min = BE16@4/256, imod_min =
 * BE16@6/256. A failure prints "IOCTL execution FAILED" and reports -1 with both 0. */
int h_grg(int fd, const char *a, strbuf *o)
{
	if (oc_help(a, U_GRG, o)) return 0;
	u8 b[8] = {0};
	int e = 0;
	float ibias = 0.0f, imod = 0.0f;
	if (oc_iocmd(fd, FIO_OCAL_GOI_RANGES_GET, b, 8) != 0) {
		oc_dbg(OC_ERR, "IOCTL execution FAILED\n");
		e = -1;
	} else {
		ibias = (float)get_be16(b + 4) * S256;
		imod  = (float)get_be16(b + 6) * S256;
	}
	oc_err(o, e); ocf_f(o, "ibias_min", (double)ibias); ocf_f(o, "imod_min", (double)imod); oc_end(o); return 0;
}

/*@ laser_current_get (DATA, engine @0x40a2e4): bias_current = BE16@0(0x4002d011)/256, then modulation =
 * BE16@0(0x4002d013)/256. A failed bias read prints and ends the verb (no modulation read, both 0); a failed
 * modulation read prints and keeps the bias already stored. Both failures report -1. */
int h_lcg(int fd, const char *a, strbuf *o)
{
	if (oc_help(a, U_LCG, o)) return 0;
	u8 b0[2] = {0}, b1[2] = {0};
	int e = 0;
	float bias = 0.0f, mod = 0.0f;
	if (oc_iocmd(fd, FIO_OCAL_LASER_BIAS_GET, b0, 2) != 0) {
		oc_dbg(OC_ERR, "CAL_INIT_BIAS_CURRENT_GET FAILED\n");
		e = -1;
	} else {
		bias = (float)get_be16(b0 + 0) * S256;
		if (oc_iocmd(fd, FIO_OCAL_LASER_MOD_GET, b1, 2) != 0) {
			oc_dbg(OC_ERR, "CAL_INIT_MOD_CURRENT_GET FAILED\n");
			e = -1;
		} else {
			mod = (float)get_be16(b1 + 0) * S256;
		}
	}
	oc_err(o, e); ocf_f(o, "bias_current", (double)bias);
	ocf_f(o, "modulation_current", (double)mod); oc_end(o); return 0;
}

/*@ clk_get (DATA, vendor engine @0x403680): clk cfg is unsupported on this optic — no ioctl, return -99, factor 0. */
int h_clkg(int fd, const char *a, strbuf *o)
{
	(void)fd;
	if (oc_help(a, U_CLKG, o)) return 0;
	oc_err(o, -99); ocf_f(o, "clk_div_factor", 0.0); oc_end(o); return 0;
}

/*@ clk_set (DATA, vendor engine @0x404100): parse the float, then return -99 unconditionally (no ioctl). */
int h_cs(int fd, const char *a, strbuf *o)
{
	(void)fd;
	if (oc_help(a, U_CS, o)) return 0;
	float f;
	if (oc_sscanf(a, "%f", &f) != 1) { sb_puts(o, U_CS); return 0; }
	oc_err(o, -99); oc_end(o); return 0;
}

/*@ mpd_offset_find (DATA, vendor engine @0x4098cc): a single _IO 0x2000d026 (run offset-find); errorcode = the driver's
 * code; a failure prints "CAL_MPD_OFFSET_FIND FAILED". */
int h_mof(int fd, const char *a, strbuf *o)
{
	if (oc_help(a, U_MOF, o)) return 0;
	int e = oc_iocmd(fd, FIO_OCAL_OFFSET_FIND, 0, 0);
	if (e) oc_dbg(OC_ERR, "CAL_MPD_OFFSET_FIND FAILED\n");
	oc_err(o, e); oc_end(o); return 0;
}

/*@ the "MPD cmd. execution init" helper (DATA, @0x405d34), shared by mpd_gain_find, laser_get and laser_thr_get:
 * debug enable (0x2000d000); when `cal_current` is given, the tia gain selector (0x8001d018, *gain_sel) and the
 * calibration current (0x8001d01c, *cal_current); the offset find (0x2000d026); when `offs` is given, the 12-B tia
 * offsets read (0x400cd025). The first failure prints its text and returns -1. */
static int oc_mpd_cmd_init(int fd, const u8 *gain_sel, const u8 *cal_current, u8 *offs)
{
	if (oc_iocmd(fd, FIO_OCAL_DEBUG_ENABLE, 0, 0) != 0) {
		oc_dbg(OC_ERR, "IOCTL FIO_CAL_DEBUG_ENABLE execution FAILED\n");
		return -1;
	}
	if (cal_current) {
		u8 g[1] = { *gain_sel }, c[1] = { *cal_current };
		if (oc_iocmd(fd, FIO_OCAL_MGF_SEL, g, 1) != 0) {
			oc_dbg(OC_ERR, "CAL_MPD_DBG_GAIN_SET FAILED\n");
			return -1;
		}
		if (oc_iocmd(fd, FIO_OCAL_MGF_MODE, c, 1) != 0) {
			oc_dbg(OC_ERR, "CAL_MPD_DBG_CAL_CURRENT_SET FAILED\n");
			return -1;
		}
	}
	if (oc_iocmd(fd, FIO_OCAL_OFFSET_FIND, 0, 0) != 0) {
		oc_dbg(OC_ERR, "CAL_MPD_OFFSET_FIND FAILED\n");
		return -1;
	}
	if (offs && oc_iocmd(fd, FIO_OCAL_MPD_OFFSET_READ, offs, 12) != 0) {
		oc_dbg(OC_ERR, "CAL_MPD_DBG_OFFSET_GET FAILED\n");
		return -1;
	}
	return 0;
}

/*@ mpd_gain_find (DATA, vendor engine @0x4072a0):
 *   the calibration-current mode: goi_defaults' monitor.MPD_Calibration_PL<selector> ("%d", cfg_value_get) — 3 when
 *   it reads 3, else 2 (a missing option prints the two cfg lines and falls back to 2);
 *   the MPD cmd init (debug enable; selector -> 0x8001d018; mode -> 0x8001d01c; offset find; tia offsets 0x400cd025)
 *   — a failure adds "MPD cmd. execution init. FAILED" and reports -1 with every field 0;
 *   read 0xc00cd029 (12 B, req {0; tia_input=0xFF@4; burst=2@8}) -> zero_level = BE16@0, one_level = BE16@2 (float)
 *   — a failure prints "ocal_mpd_gain_find:2407 CAL_MPD_LEVEL_FIND execution FAILED" (no newline: the vendor's text)
 *   and reports -1 with the offsets kept and both levels 0. */
int h_mgf(int fd, const char *a, strbuf *o)
{
	if (oc_help(a, U_MGF, o)) return 0;
	unsigned char sel;
	if (oc_sscanf(a, "%bu", &sel) != 1) { sb_puts(o, U_MGF); return 0; }
	char name[32];
	snprintf(name, sizeof name, "monitor.MPD_Calibration_PL%d", sel);
	int pl_mode = 0;
	u8 mode = (oc_cfg_value_get(name, "%d", &pl_mode) == 0 && pl_mode == 3) ? 3 : 2;
	u8 off[12] = {0}, lvl[12] = {0};
	float one_level = 0.0f, zero_level = 0.0f;
	int e = 0;
	bool have_off = false;
	if (oc_mpd_cmd_init(fd, &sel, &mode, off) != 0) {
		oc_dbg(OC_ERR, "MPD cmd. execution init. FAILED\n");
		e = -1;
	} else {
		have_off = true;
		set_be32(lvl + 4, 0xff); set_be32(lvl + 8, 2);
		if (oc_iocmd(fd, FIO_OCAL_MPD_LEVEL_GET, lvl, 12) != 0) {
			oc_dbg(OC_ERR, "%s:%d %s", "ocal_mpd_gain_find", 2407, "CAL_MPD_LEVEL_FIND execution FAILED");
			e = -1;
		} else {
			one_level  = (float)(s16)get_be16(lvl + 2);
			zero_level = (float)(s16)get_be16(lvl + 0);
		}
	}
	if (!have_off) memset(off, 0, sizeof off);
	oc_err(o, e);
	ocf_f(o, "one_level", (double)one_level);
	ocf_f(o, "zero_level", (double)zero_level);
	oc_d(o, "tia_offset_coarse", (s16)get_be16(off + 0));
	oc_d(o, "tia_offset_fine", (s16)get_be16(off + 2));
	oc_d(o, "tia_offset_p1_coarse", (s16)get_be16(off + 8));
	oc_d(o, "tia_offset_p1_fine", (s16)get_be16(off + 10));
	oc_end(o); return 0;
}

/*@ target_level_get (DATA, vendor engine @0x40a560): the 4 float args -> an 8-B request of four BE16 codewords, each
 * (s32)(float * 256) TRUNCATED toward zero (1.003 -> 256, not 257: DATA, two-point); _IOWR 0xc008d03d; level_p0 =
 * (int16)BE16@0 of the reply, level_p1 = (int16)BE16@2. A failure prints "CAL_TARGET_LEVEL_FIND FAILED" and reports
 * -1 with both levels 0. */
static u16 oc_cur256(float f) { return (u16)(s32)(f * 256.0f); }
int h_tlg(int fd, const char *a, strbuf *o)
{
	if (oc_help(a, U_TLG, o)) return 0;
	float bc, mc, bt, mt;
	if (oc_sscanf(a, "%f %f %f %f", &bc, &mc, &bt, &mt) != 4) { sb_puts(o, U_TLG); return 0; }
	u8 b[8];
	set_be16(b + 0, oc_cur256(bc)); set_be16(b + 2, oc_cur256(mc));
	set_be16(b + 4, oc_cur256(bt)); set_be16(b + 6, oc_cur256(mt));
	int e = 0;
	s32 p0 = 0, p1 = 0;
	if (oc_iocmd(fd, FIO_OCAL_TARGET_LEVEL, b, 8) != 0) {
		oc_dbg(OC_ERR, "CAL_TARGET_LEVEL_FIND FAILED\n");
		e = -1;
	} else {
		p0 = (s16)get_be16(b + 0); p1 = (s16)get_be16(b + 2);
	}
	oc_err(o, e); oc_d(o, "level_p0", p0); oc_d(o, "level_p1", p1); oc_end(o); return 0;
}

/*@ cfratio_get (DATA, vendor engine @0x4097f0): read the CAL debug status 0x4004d004 (4 B; its result is NOT tested —
 * only the wrapper's failure line prints); when that word is 1 (calibration debug mode) the ratios come from the
 * 6-B DBG read 0x4006d039, else read the powerlevel 0x4004cf09 (4 B) -> request[0..3], request[4..5] = {0x00, 0x41},
 * _IOWR 0xc006d037 (6 B). The three cfratios are the reply's BE16@0, @2, @4, each / 512. A failure prints its text
 * ("CAL_DBG_CFRATIO_GET FAILED", "BOSA_POWERLEVEL_GET FAILED", "CAL_CFRATIO_GET FAILED") and reports -1 with all 0.
 * (Until W843 ours had no debug-mode arm and passed the status read's error on.) */
#define FIO_OCAL_CFR_DBG_RATIO    0x4006d039u  /*@ _IOR CAL, 6 B: the debug-mode cfratios (DATA, pool @0x4098b0) */
int h_cfrg(int fd, const char *a, strbuf *o)
{
	if (oc_help(a, U_CFRG, o)) return 0;
	u8 d1[4] = {0}, cf[4] = {0}, r[6] = {0};
	(void)oc_iocmd(fd, FIO_OCAL_CFR_READ1, d1, 4);
	int e = 0;
	if (get_be32(d1 + 0) == 1) {
		if (oc_iocmd(fd, FIO_OCAL_CFR_DBG_RATIO, r, 6) != 0) { oc_dbg(OC_ERR, "CAL_DBG_CFRATIO_GET FAILED\n"); e = -1; }
	} else if (oc_iocmd(fd, FIO_OCAL_CFR_READ2, cf, 4) != 0) {
		oc_dbg(OC_ERR, "BOSA_POWERLEVEL_GET FAILED\n"); e = -1;
	} else {
		r[0] = cf[0]; r[1] = cf[1]; r[2] = cf[2]; r[3] = cf[3]; r[4] = 0x00; r[5] = 0x41;
		if (oc_iocmd(fd, FIO_OCAL_CFR_RATIO, r, 6) != 0) { oc_dbg(OC_ERR, "CAL_CFRATIO_GET FAILED\n"); e = -1; }
	}
	float mpd = 0.0f, p0 = 0.0f, p1 = 0.0f;
	if (e == 0) {
		mpd = (float)get_be16(r + 0) * (1.0f / 512.0f);
		p0  = (float)get_be16(r + 2) * (1.0f / 512.0f);
		p1  = (float)get_be16(r + 4) * (1.0f / 512.0f);
	}
	oc_err(o, e);
	ocf_f(o, "cfratio_mpd", (double)mpd); ocf_f(o, "cfratio_p0", (double)p0);
	ocf_f(o, "cfratio_p1", (double)p1); oc_end(o); return 0;
}

/*@ laser_current_set (DATA, vendor engine @0x40a1ec): read the BOSA loop mode (0x4004cf0b, BE32); a mode of 2 or more
 * is refused ("BOSA mode is not correct!"); debug enable (0x2000d000); then each current that is not negative is set
 * as (u16)(current * 256): bias -> 0x8002d010, modulation -> 0x8002d012 (2 B each). Every failure prints its text and
 * reports -1. (Until W843 ours read the loop mode and reported -1 whatever it was.) */
#define FIO_OCAL_INIT_BIAS_SET    0x8002d010u  /*@ _IOW CAL, 2 B (pool @0x40a2d4) */
#define FIO_OCAL_INIT_MOD_SET     0x8002d012u  /*@ _IOW CAL, 2 B (pool @0x40a2dc) */
/*@ __fixunssfsi as stock2's libgcc_s.so.1 (soft-fp) computes it, then the 16-bit store: below 1.0 — negatives included —
 * 0, 2^32 or more all ones, else truncation. DATA (W845): the characterisation's modulation for a current under the bias
 * read back goes out as 0x0000 (cases/ocal.py MCG_CASES mod_neg); the same library gives optic's measured "a negative
 * laser age is sent as 0" (cases/optic.py laser.neg_age). (Until W845 this took libgcc2's signed path: -2.0 -> 0xfffe.)
 * NaN: all ones (INFERENCE, soft-fp's overflow arm; as optic_cal.c cal_fixunsd). */
u32 oc_fixuns(double x)
{
	if (x != x || x >= 4294967296.0) return 0xffffffffu;
	if (x < 1.0) return 0;
	return (u32)x;
}
static u16 oc_fixu16(float f) { return (u16)oc_fixuns((double)f); }
static int oc_laser_currents_set(int fd, float bc, float mc)
{
	u8 lm[4] = {0};
	if (oc_iocmd(fd, FIO_OCAL_BOSA_LOOPMODE_GET, lm, 4) != 0) {
		oc_dbg(OC_ERR, "BOSA_LOOPMODE_GET FAILED\n");
		return -1;
	}
	if (get_be32(lm + 0) >= 2) {
		oc_dbg(OC_ERR, "BOSA mode is not correct!\n");
		return -1;
	}
	if (oc_iocmd(fd, FIO_OCAL_DEBUG_ENABLE, 0, 0) != 0) {
		oc_dbg(OC_ERR, "CAL_DEBUG_ENABLE execution FAILED\n");
		return -1;
	}
	if (!(bc < 0.0f)) {                                        /* __gesf2(bc, 0) >= 0 */
		u8 b[2]; set_be16(b, oc_fixu16(bc * 256.0f));
		if (oc_iocmd(fd, FIO_OCAL_INIT_BIAS_SET, b, 2) != 0) {
			oc_dbg(OC_ERR, "CAL_INIT_BIAS_CURRENT_SET FAILED\n");
			return -1;
		}
	}
	if (!(mc < 0.0f)) {
		u8 b[2]; set_be16(b, oc_fixu16(mc * 256.0f));
		if (oc_iocmd(fd, FIO_OCAL_INIT_MOD_SET, b, 2) != 0) {
			oc_dbg(OC_ERR, "CAL_INIT_MOD_CURRENT_SET FAILED\n");
			return -1;
		}
	}
	return 0;
}
int h_lcs(int fd, const char *a, strbuf *o)
{
	if (oc_help(a, U_LCS, o)) return 0;
	float bc, mc;
	if (oc_sscanf(a, "%f %f", &bc, &mc) != 2) { sb_puts(o, U_LCS); return 0; }
	oc_err(o, oc_laser_currents_set(fd, bc, mc)); oc_end(o); return 0;
}

/*@ ---- the APD DAC/ADC settling loop (DATA, vendor helper @0x405dd0): write the DAC codeword to 0x8002d02c (2 B),
 * then read the ADC 0x4002d02d (2 B) up to 100 times; converged (0) when |adc - dac| < dac/100, else sleep 10 ms
 * (the vendor's msleep @0x410470 -> nanosleep) and retry; after 100 reads -3. A failed write or read prints its text
 * and returns -3. Under the fakedev's constant reads it never converges -> exactly 100 reads -> -3. (Until W843 ours
 * did not sleep, so on a real APD the 100 reads ran before the voltage could settle.) ---- */
#define FIO_OCAL_APD_DAC   0x8002d02cu  /* _IOW CAL, 2 B: APD voltage DAC codeword */
#define FIO_OCAL_APD_ADC   0x4002d02du  /* _IOR CAL, 2 B: APD current ADC reading */
static int oc_apd_settle(int fd, u16 dac)
{
	u8 w[2]; set_be16(w, dac);
	if (oc_iocmd(fd, FIO_OCAL_APD_DAC, w, 2) != 0) {
		oc_dbg(OC_ERR, "CAL_DCDC_APD_VOLTAGE_SET FAILED\n");
		return -3;
	}
	s32 tol = (s32)(dac / 100u);
	for (int i = 100; ; ) {
		u8 r[2] = {0};
		if (oc_iocmd(fd, FIO_OCAL_APD_ADC, r, 2) != 0) {
			oc_dbg(OC_ERR, "CAL_DCDC_APD_VOLTAGE_GET FAILED\n");
			return -3;
		}
		s32 d = (s32)get_be16(r + 0) - (s32)dac;
		if (d < 0) d = -d;
		if (d < tol) return 0;
		mono_sleep_ms(10);
		if (--i == 0) return -3;
	}
}

/*@ the APD codeword of a voltage (DATA: __mulsf3 by 512.0f — pool @0x406bfc / @0x406cb4 = 0x44000000 — then
 * __fixunssfsi and the 16-bit store). Until W843 ours scaled by 32: invisible on the harness because the recorder's
 * unpadded per-byte hex prints 20 V as "280" either way (0x2800 vs 0x0280). */
static u16 oc_apd_dac(float v) { return oc_fixu16(v * 512.0f); }

/*@ apd_dark_get (DATA, vendor engine @0x406c30): enable the APD (0x2000d102; a failure prints and ends with -1); settle
 * at the voltage's codeword (a failure ends with -1, the settle loop having printed); read the average current (a
 * failure prints "ocal_rssi_1490_av_current_get execution FAILED" and ends with -1) -> dark_current_val. */
int h_adg(int fd, const char *a, strbuf *o)
{
	if (oc_help(a, U_ADG, o)) return 0;
	float apd_voltage, error_limit;
	if (oc_sscanf(a, "%f %f", &apd_voltage, &error_limit) != 2) { sb_puts(o, U_ADG); return 0; }
	u16 dac = oc_apd_dac(apd_voltage);
	float dark = 0.0f;
	int e = 0;
	if (oc_iocmd(fd, FIO_OCAL_DCDC_APD_ENABLE, 0, 0) != 0) {
		oc_dbg(OC_ERR, "DCDC_APD_ENABLE execution FAILED\n");
		e = -1;
	} else if (oc_apd_settle(fd, dac) != 0) {
		e = -1;
	} else if (oc_read_avcurr(fd, &dark) != 0) {
		oc_dbg(OC_ERR, "ocal_rssi_1490_av_current_get execution FAILED\n");
		dark = 0.0f;
		e = -1;
	}
	oc_err(o, e); ocf_f(o, "dark_current_val", (double)dark); oc_end(o); return 0;
}

/*@ apd_break_get (DATA, vendor engine @0x406924, decoded W843): the APD breakdown-voltage search.
 *   iA = (u16)(max_current_val * 16384) — the current limit in RSSI units (pool @0x406c10 = 16384.0f);
 *   debug enable, APD enable (each failure prints and ends with -1); settle at min_voltage_val and read the current:
 *   raw - iA > 0 there prints "Invalid VAPD voltage interval! min_voltage_val=%f is too high" and ends with -7;
 *   COARSE: from (dac(min)/121)*121 up to dac(max_voltage_val), step 968, settle + read + an MSG line ("coarse
 *   voltage = %.2f current = %.4f"), stopping when (raw - iA) changes sign against the first point;
 *   back off 484 (settle + read); if the current is still not above iA the coarse point is kept; past dac(max) prints
 *   "Invalid VAPD voltage interval! max_voltage_val=%f is too low" and ends with -6;
 *   FINE: a bisection on [x - 726, x + 242] with an MSG line per point ("fine   voltage = ..."), each half moved ±60
 *   past the midpoint, until the interval is under 122 codewords or the current equals iA; a midpoint whose current
 *   agrees in sign with BOTH ends prints "Unexpected RSSI 1490 average current behaviour!" and ends with -5;
 *   breakdown_voltage_val = the codeword / 512. A settle failure ends with its -3, a read failure with -1.
 * max_voltage_err is parsed and not used, as in the vendor. (Until W843 ours stopped after the first settle.) */
static int oc_apd_break(int fd, float A, float B, float D, float *out)
{
	u32 raw;
	int r;
	*out = 0.0f;
	u16 dacB = oc_apd_dac(B);
	if (oc_iocmd(fd, FIO_OCAL_DEBUG_ENABLE, 0, 0) != 0) {
		oc_dbg(OC_ERR, "CAL_DEBUG_ENABLE execution FAILED\n");
		return -1;
	}
	if (oc_iocmd(fd, FIO_OCAL_DCDC_APD_ENABLE, 0, 0) != 0) {
		oc_dbg(OC_ERR, "DCDC_APD_ENABLE execution FAILED\n");
		return -1;
	}
	if ((r = oc_apd_settle(fd, dacB)) != 0) return r;
	if (oc_rssi_raw(fd, &raw) != 0) return -1;
	s32 iA = (s32)oc_fixu16(A * 16384.0f);
	s32 diff0 = (s32)raw - iA;
	if (diff0 >= 1) {
		oc_dbg(OC_ERR, "Invalid VAPD voltage interval! min_voltage_val=%f is too high\n", (double)B);
		return -7;
	}
	u16 dacD = oc_apd_dac(D);
	u16 dac = (u16)((dacB / 121) * 121);
	s32 last = 0;
	while (!(dacD < dac)) {                                       /* coarse */
		if ((r = oc_apd_settle(fd, dac)) != 0) return r;
		if (oc_rssi_raw(fd, &raw) != 0) return -1;
		last = (s32)raw - iA;
		oc_dbg(OC_MSG, "ocal_apd_break_get coarse voltage = %.2f current = %.4f\n",
		       (double)((float)dac * (1.0f / 512.0f)), (double)((float)(s32)raw * (1.0f / 16384.0f)));
		if ((s32)((u32)diff0 * (u32)last) < 0) break;
		dac = (u16)(dac + 968);
	}
	u16 x = (u16)(dac - 484);
	if ((r = oc_apd_settle(fd, x)) != 0) return r;
	if (oc_rssi_raw(fd, &raw) != 0) return -1;
	if (!(iA < (s32)raw)) x = dac;
	if (dacD < x) {
		oc_dbg(OC_ERR, "Invalid VAPD voltage interval! max_voltage_val=%f is too low\n", (double)D);
		return -6;
	}
	u16 hi = (u16)(x + 242), lo = (u16)(x - 726), res = 0;
	for (;;) {                                                    /* fine */
		s32 mid = ((s32)lo + (s32)hi) >> 1;
		u16 m = (u16)mid;
		if ((r = oc_apd_settle(fd, m)) != 0) return r;
		if (oc_rssi_raw(fd, &raw) != 0) return -1;
		s32 cur = (s32)raw - iA;
		oc_dbg(OC_MSG, "ocal_apd_break_get fine   voltage = %.2f current = %.4f\n",
		       (double)((float)mid * (1.0f / 512.0f)), (double)((float)(s32)raw * (1.0f / 16384.0f)));
		s32 next;
		if ((s32)((u32)diff0 * (u32)cur) < 0) {
			last = cur; hi = m; next = m - 60;
		} else if ((s32)((u32)cur * (u32)last) < 0) {
			diff0 = cur; lo = m; next = m + 60;
		} else {
			if (cur != 0) {
				oc_dbg(OC_ERR, "Unexpected RSSI 1490 average current behaviour!\n");
				return -5;
			}
			res = m;
			break;
		}
		res = (u16)next;
		if ((s32)hi - (s32)lo < 122) break;
	}
	*out = (float)res * (1.0f / 512.0f);
	return 0;
}
int h_abg(int fd, const char *a, strbuf *o)
{
	if (oc_help(a, U_ABG, o)) return 0;
	float max_current, min_voltage, max_voltage_err, max_voltage;
	if (oc_sscanf(a, "%f %f %f %f", &max_current, &min_voltage, &max_voltage_err, &max_voltage) != 4) {
		sb_puts(o, U_ABG); return 0;
	}
	float bd = 0.0f;
	int e = oc_apd_break(fd, max_current, min_voltage, max_voltage, &bd);
	oc_err(o, e); ocf_f(o, "breakdown_voltage_val", (double)bd); oc_end(o); return 0;
}

/*@ ---- the open-loop step shared by laser_get (@0x406ff8) and the characterisation (@0x408118): read the BOSA loop
 * mode (0x4004cf0b); unless it is already 1, set it to 1 (0x8004cf0a) and read it back up to 100 times until it is 1.
 * Each failure prints its text ("BOSA_LOOPMODE_GET FAILED", "BOSA_LOOPMODE_SET FAILED", "Loop mode changing FAILED")
 * and returns -1; *orig is the mode found, *changed whether it was switched. (Until W843 ours always set 1 and then
 * waited for 0 — under the fakedev's constant reads the same 100 polls.) ---- */
#define FIO_OCAL_BOSA_LOOPMODE_SET 0x8004cf0au  /* _IOW BOSA, 4 B: loop_mode (BE32) */
static int oc_open_loop(int fd, u32 *orig, bool *changed)
{
	u8 lm[4] = {0};
	*changed = false;
	if (oc_iocmd(fd, FIO_OCAL_BOSA_LOOPMODE_GET, lm, 4) != 0) {
		oc_dbg(OC_ERR, "BOSA_LOOPMODE_GET FAILED\n");
		return -1;
	}
	*orig = get_be32(lm + 0);
	if (*orig == 1) return 0;
	*changed = true;
	u8 one[4] = {0, 0, 0, 1};
	if (oc_iocmd(fd, FIO_OCAL_BOSA_LOOPMODE_SET, one, 4) != 0) {
		oc_dbg(OC_ERR, "BOSA_LOOPMODE_SET FAILED\n");
		return -1;
	}
	for (int n = 100; ; ) {
		if (oc_iocmd(fd, FIO_OCAL_BOSA_LOOPMODE_GET, lm, 4) != 0) {
			oc_dbg(OC_ERR, "BOSA_LOOPMODE_GET FAILED\n");
			return -1;
		}
		if (get_be32(lm + 0) == 1) return 0;
		if (--n == 0) {
			oc_dbg(OC_ERR, "Loop mode changing FAILED\n");
			return -1;
		}
	}
}
static int oc_loop_restore(int fd, u32 orig)
{
	u8 b[4]; set_be32(b, orig);
	if (oc_iocmd(fd, FIO_OCAL_BOSA_LOOPMODE_SET, b, 4) != 0) {
		oc_dbg(OC_ERR, "BOSA_LOOPMODE_SET FAILED\n");
		return -1;
	}
	return 0;
}

#define FIO_OCAL_MPD_PRE_A    0x4002d014u  /* _IOR CAL, 2 B: bias current */
#define FIO_OCAL_MPD_PRE_B    0x4002d015u  /* _IOR CAL, 2 B: modulation current */
#define FIO_OCAL_MPD_PRE_C    0x4004d004u  /* _IOR CAL, 4 B: debug status (= CFR_READ1) */
#define FIO_OCAL_BERT_GET     0x400ccd05u  /* _IOR BERT, 12 B */
#define FIO_OCAL_BERT_MODE_GET 0x4004cd07u /* _IOR BERT, 4 B */
#define FIO_OCAL_BERT_MODE_SET 0x8004cd06u /* _IOW BERT, 4 B */

/*@ tscal_ref_get (DATA, vendor engine @0x4074d0, formula confirmed over 4 points): read the laser temperature
 * (0x4002cb03, BE16 -> P; a failure prints "MM_LASER_TEMPERATURE_GET FAILED" and ends with -1) and the 54-B MM config
 * (0x4036cb01, BE16@0 -> M; "MM_CFG_GET execution FAILED", -1); temp_scale_ref = M / 2048 * temp_ext_val / P in the
 * vendor's float order (P = 0 divides by zero as the vendor does: inf / nan, no guard). */
#define FIO_OCAL_MM_TEMP   0x4002cb03u  /* _IOR MM, 2 B: laser temperature codeword */
#define FIO_OCAL_MM_CFG54  0x4036cb01u  /* _IOR MM, 54 B: MM config; BE16@0 is the tscal numerator */
int h_trg(int fd, const char *a, strbuf *o)
{
	if (oc_help(a, U_TRG, o)) return 0;
	unsigned short t;
	if (oc_sscanf(a, "%hu", &t) != 1) { sb_puts(o, U_TRG); return 0; }
	u8 tb[2] = {0}, mm[54] = {0};
	int e = 0;
	float r = 0.0f;
	if (oc_iocmd(fd, FIO_OCAL_MM_TEMP, tb, 2) != 0) {
		oc_dbg(OC_ERR, "MM_LASER_TEMPERATURE_GET FAILED\n");
		e = -1;
	} else if (oc_iocmd(fd, FIO_OCAL_MM_CFG54, mm, 54) != 0) {
		oc_dbg(OC_ERR, "MM_CFG_GET execution FAILED\n");
		e = -1;
	} else {
		volatile float q = (float)get_be16(mm + 0) * (1.0f / 2048.0f);   /* each step rounded to float, as the libgcc calls */
		q = q * (float)t;
		r = q / (float)get_be16(tb + 0);
	}
	oc_err(o, e); ocf_f(o, "temp_scale_ref", (double)r); oc_end(o); return 0;
}

/*@ laser_get (DATA, vendor engine @0x406ff8, decoded W843): the open loop; bert_disable ("level_search:2175
 * BERT_DISABLE execution FAILED"); the MPD cmd init without the gain/current writes ("level_search:2185 MPD cmd.
 * execution init. FAILED") — its tia offsets are the reply's; the tx level -> BERT mode (0x8004cd06; a failure
 * prints "BERT_MODE_SET execution FAILED" and skips the restore); bias / modulation (u16)(current * 256) -> 0x8002d010
 * / 0x8002d012 (":2206" / ":2216"); bert_enable (":2222 BERT enable FAILED"); the level read 0xc00cd029 with a zero
 * 12-B request (":2234 CAL_MPD_LEVEL_FIND FAILED") -> level_p0/p1. A switched loop mode is set back (on success, and
 * after a "level_search:<line>" failure, which then also runs bert_disable). Every failure ends with "level_search
 * execution FAILED" and -1. ref_dig_val is never written by the vendor (0). */
int h_lg(int fd, const char *a, strbuf *o)
{
	if (oc_help(a, U_LG, o)) return 0;
	float bc, mc; unsigned char sel; unsigned int tx;
	if (oc_sscanf(a, "%f %f %bu %u", &bc, &mc, &sel, &tx) != 4) { sb_puts(o, U_LG); return 0; }
	u8 off[12] = {0}, lvl[12] = {0};
	s16 levels[2] = {0, 0}, offs[4] = {0, 0, 0, 0};
	u32 orig = 0;
	bool changed = false;
	int line = 0;
	const char *text = 0;
	int e = -1;
	if (oc_open_loop(fd, &orig, &changed) != 0) goto fail;
	if (oc_bert_disable(fd) != 0) { line = 2175; text = "BERT_DISABLE execution FAILED\n"; goto fail_restore; }
	if (oc_mpd_cmd_init(fd, &sel, 0, off) != 0) { line = 2185; text = "MPD cmd. execution init. FAILED\n"; goto fail_restore; }
	{
		u8 b[4]; set_be32(b, tx);
		if (oc_iocmd(fd, FIO_OCAL_BERT_MODE_SET, b, 4) != 0) {
			oc_dbg(OC_ERR, "BERT_MODE_SET execution FAILED\n");
			goto fail;
		}
	}
	{
		u8 b[2]; set_be16(b, oc_fixu16(bc * 256.0f));
		if (oc_iocmd(fd, FIO_OCAL_INIT_BIAS_SET, b, 2) != 0) { line = 2206; text = "CAL_INIT_BIAS_CURRENT_SET FAILED\n"; goto fail_restore; }
		set_be16(b, oc_fixu16(mc * 256.0f));
		if (oc_iocmd(fd, FIO_OCAL_INIT_MOD_SET, b, 2) != 0) { line = 2216; text = "CAL_INIT_MOD_CURRENT_SET FAILED\n"; goto fail_restore; }
	}
	if (oc_bert_enable(fd) != 0) { line = 2222; text = "BERT enable FAILED\n"; goto fail_restore; }
	if (oc_iocmd(fd, FIO_OCAL_MPD_LEVEL_GET, lvl, 12) != 0) { line = 2234; text = "CAL_MPD_LEVEL_FIND FAILED\n"; goto fail_restore; }
	levels[0] = (s16)get_be16(lvl + 0); levels[1] = (s16)get_be16(lvl + 2);
	if (changed && oc_loop_restore(fd, orig) != 0) goto fail;
	offs[0] = (s16)get_be16(off + 0); offs[1] = (s16)get_be16(off + 2); offs[2] = (s16)get_be16(off + 8); offs[3] = (s16)get_be16(off + 10);
	e = 0;
	goto out;
fail_restore:
	oc_dbg(OC_ERR, "%s:%d %s", "level_search", line, text);
	if (changed && oc_loop_restore(fd, orig) != 0) goto fail;
	(void)oc_bert_disable(fd);
fail:
	oc_dbg(OC_ERR, "level_search execution FAILED\n");
out:
	oc_err(o, e); ocf_f(o, "ref_dig_val", 0.0);
	oc_d(o, "tia_offset_coarse", offs[0]); oc_d(o, "tia_offset_fine", offs[1]);
	oc_d(o, "tia_offset_p1_coarse", offs[2]); oc_d(o, "tia_offset_p1_fine", offs[3]);
	oc_d(o, "level_p0", levels[0]); oc_d(o, "level_p1", levels[1]); oc_end(o); return 0;
}

/*@ (float)pow((double)x, 0.5) — the vendor's square root at the characterisation's three sites below — without pow, which
 * omng linked for nothing else (pow + its log table: 8 KB; W1355, TASKS #792 O4). The same float, bit for bit, for EVERY
 * float x (measured 2026-11-17 over all 2^32 inputs: the toolchain's own libc.a pow / sqrt under qemu, and musl 1.2.6's
 * pow.c / sqrt.c compiled for the host): ±0 and ±inf return pow's own answers (pow.c: x * x, so +0 and +inf, where sqrt
 * gives -0 and NaN); every other input, NaNs and negatives included, takes sqrt's (pow and sqrt both answer a negative
 * with __math_invalid(x), a NaN as the same soft-float NaN). Never inline, and it takes the double: inlined into a
 * float caller, GCC narrows (float)sqrt((double)f) to sqrtf(f), whose NaN differs from pow's (8,388,605 inputs). */
__attribute__((noinline)) static float oc_pow_half(double d)
{
	if (d == 0) return 0.0f;
	if (isinf(d)) return INFINITY;
	return (float)sqrt(d);
}

/*@ ==================================================================== the MPD laser characterisation (W845) ====
 * DATA (W845 decode of the vendor engine @0x408118, 4,992 B of MIPS16e, and its one helper @0x4028c0; the arithmetic is
 * single precision step by step — each libgcc __addsf3/__subsf3/__mulsf3/__divsf3 call is one C float operation here,
 * in the vendor's operand order; omng is -msoft-float, so the same libgcc soft-fp routines round every step and no
 * contraction can occur). Proven on the vendor by cases/ocal.py MCG_CASES (a fake laser answering every read: the
 * linear and the curved fit branch, the loop already closed and switched, each request failing, the refusal lines).
 *
 * oc_mpd_fit (@0x4028c0) — the least-squares parabola y = a·x² + b·x + c through n points, from the central moments
 * (means of x, x², x³, x⁴, y, xy, x²y); a is clamped to <= 0 (a > 0 → 0). Refusals, each an ERR line and -1: n < 2
 * "too few points", b <= 0 "no or negative gradient", c > 0 "negative zero-point", b² < 4ac "no zero crossing". The
 * zero crossing: when (double)(4ac)·65536 < (double)b² (a negligible) x0 = -c/b and slope = b; else
 * slope = (float)pow(b² - 4ac, 0.5) and x0 = (slope - b)·0.5 / a. */
static int oc_mpd_fit(const float *x, const float *y, int n, float *x0, float *slope, float *curv)
{
	if (n < 2) {
		oc_dbg(OC_ERR, "too few points\n");
		return -1;
	}
	float sx = 0.0f, sx2 = 0.0f, sx3 = 0.0f, sx4 = 0.0f, sy = 0.0f, sxy = 0.0f, sx2y = 0.0f;
	for (int i = 0; i < n; i++) {
		float xi = x[i], x2 = xi * xi, yi = y[i];
		sx = sx + xi;
		sx2 = sx2 + x2;
		sx3 = sx3 + x2 * xi;
		sx4 = sx4 + x2 * x2;
		sy = sy + yi;
		sxy = sxy + yi * xi;
		sx2y = sx2y + yi * x2;
	}
	float fn = (float)n;
	float mx = sx / fn, mx2 = sx2 / fn, my = sy / fn;
	float var = mx2 - mx * mx;
	float c12 = sx3 / fn - mx * mx2;
	float cxy = sxy / fn - my * mx;
	float num = (sx2y / fn - my * mx2) * var - cxy * c12;
	float c22 = (sx4 / fn - mx2 * mx2) * var;
	float a = num / (c22 - c12 * c12);
	if (a > 0.0f) a = 0.0f;
	*curv = a;
	/* the three refusals are written so that a NaN or an infinity (a degenerate sweep: var or the denominator 0) is refused
	 * with the vendor's line, where its `b <= 0` / `c > 0` / `b2 < fac` let them through to a NaN threshold; finite values
	 * take the same branches as the vendor's */
	float b = (cxy - a * c12) / var;
	if (!(b > 0.0f) || isinf(b)) {
		oc_dbg(OC_ERR, "no or negative gradient\n");
		return -1;
	}
	float c = my - b * mx - a * mx2;
	if (!(c <= 0.0f) || isinf(c)) {
		oc_dbg(OC_ERR, "negative zero-point\n");
		return -1;
	}
	float b2 = b * b, fac = a * 4.0f * c;
	if (!(b2 >= fac)) {
		oc_dbg(OC_ERR, "no zero crossing\n");
		return -1;
	}
	if ((double)fac * 65536.0 < (double)b2) {
		*slope = b;
		*x0 = -c / b;
		return 0;
	}
	float sq = oc_pow_half((double)(b2 - fac));
	*slope = sq;
	*x0 = (sq - b) * 0.5f / a;
#ifdef OCAL_MUT_FIT
	*x0 = *x0 + 0.25f;                       /* the fit mutant: cases/ocal.py MCG_CASES must catch it */ /*@ W845 */
#endif
	return 0;
}

/* the vendor's float -> int conversions (libgcc __fixsfsi / __fixdfsi: truncation toward zero, saturating at the s32
 * range; C's cast is undefined there, so the range is tested first). */
static s32 oc_fixs(double d)
{
	if (d != d) return 0x7fffffff;
	if (d >= 2147483647.0) return 0x7fffffff;
	if (d <= -2147483648.0) return (s32)0x80000000u;
	return (s32)d;
}

/* the level read 0xc00cd029 with a zero 12-B request; P0 = BE16@0, P1 = BE16@2 (s16) */
static int oc_level_read(int fd, s16 *p0, s16 *p1)
{
	u8 b[12] = {0};
	int e = oc_iocmd(fd, FIO_OCAL_MPD_LEVEL_GET, b, 12);
	*p0 = (s16)get_be16(b + 0); *p1 = (s16)get_be16(b + 2);
	return e;
}
/*@ a level the vendor treats as absent (no measurement): -32768, 32767, -32700 — and 32700 is "too high" (DATA:
 * @0x4083d4-0x4083f4 the (u16)(v + 32767) < 65534 test, then == -32700, then == 32700) */
static bool oc_level_none(s16 v) { return (u16)((u16)v + 32767u) >= 65534u || v == -32700; }

struct oc_mcg_req { u32 zmeas; float csc, csf, cmax; u8 sel; };
#define OC_MCG_POINTS_MAX 65536    /* the coarse sweep's points: one per value of the 16-bit current codeword (I·256) */
struct oc_mcg_out { float ith, se, curv, ibmin, ibmax, immin, immax, imax; s16 z0, z1; };

#define FIO_OCAL_TX_DISABLE   0x2000cf07u  /* _IO BOSA: BOSA TX off (the zero measurement) */
#define FIO_OCAL_TX_ENABLE    0x2000cf06u  /* _IO BOSA */
#define FIO_OCAL_DEBUG_DISABLE 0x2000d001u /* _IO CAL */
#define FIO_OCAL_MCG_GAIN_SET 0x8001d018u  /* _IOW CAL, 1 B: tia gain selector (= FIO_OCAL_MGF_SEL) */

/*@ ocal_mpd_characteristic_get (DATA, vendor engine @0x408118). In order:
 *  prologue — the bias (0x4002d014) and modulation (0x4002d015) codewords, the debug status (0x4004d004), the BERT
 *    status (0x400ccd05, 12 B) and mode (0x4004cd07) are read and kept for the restore; the open loop (":3514").
 *  set-up — bert_disable (":3517"), debug enable 0x2000d000 (":3521 could not enable manual mode"), the tia gain
 *    selector 0x8001d018 (":3526"), the offset find 0x2000d026 (any code but 0 and 4313 is ":3532 OTA calibration
 *    FAILED"), BOSA TX off 0x2000cf07 (":3536"), BERT mode 31 (":3541"), bert_enable (":3543").
 *  zero measurement — zero_measurements level reads (fewer than 2: a WRN line, then 2); a level the vendor treats as
 *    absent is "%s: Zero level (P0|P1) not found!" (no newline); from them the P0/P1 means and the P0 standard
 *    deviation sigma = pow(Σp0²-(Σp0)²/N)/(N-1), 0.5).
 *  bert_disable (":3594"), BOSA TX on (":3597"), the goi_defaults limits ranges.Ibias_Max / Imod_Max / IbiasImod_Max
 *    (":3603" / ":3606" / ":3610"), the goi ranges 0x4008c911 (its result is NOT tested; ibias_min / imod_min =
 *    BE16@4 / @6 / 256).
 *  coarse sweep — n = floor((min(current_max, IbiasImod_Max) - ibias_min) / step_coarse) + 1 currents
 *    I = ibias_min + i·step; the bias limit starts at Ibias_Max - imod_min. Below limit + imod_min the BIAS is set
 *    (0x8002d010, BERT mode 0) and P0 read; above it the MODULATION is set to I - bias read back (0x8002d012, BERT mode
 *    1) and P1 read; the measured current is the read-back. The first point whose (level - zero mean) exceeds 6·sigma
 *    moves the bias limit to I + step. The sweep ends at n points, when I - limit exceeds Imod_Max, or at a level of
 *    32700 ("Current too high for gain!", WRN).
 *  fit 1 — over the points above the bias limit: x0.
 *  fine sweep — floor((min(x0+4, Ibias_Max) - max(x0-1, ibias_min)) / step_fine) more bias points from
 *    max(x0-1, ibias_min); fit 2 over every point above x0.
 *  line — a least-squares line through the points in (x0 + 6·sigma/slope, x0 + 4]: x0 = -c/slope;
 *  constrained parabola through x0 over every point above x0 + 6·sigma/slope: curvature (<= 0) and slope; se =
 *    pow(slope² + 4·curv·x0·(curv·x0 + slope), 0.5) when the curvature is negative, else the slope.
 *  restore — bias, modulation, the loop mode when it was neither 0 nor 1 (so a loop found OPEN stays closed — the
 *    vendor's own rule), debug enable/disable and BERT mode/state as read in the prologue.
 * The return codes and which exits skip the restore are the vendor's (see the labels below). ⚠ #FAITHFUL-FIX(ocal mcg
 * level-not-found code): on a level the vendor treats as absent (zero measurement, coarse or fine sweep) it prints its
 * ERR line and returns 0 — success, with the outputs never written; ours returns -1 (§G). Our arrays are freed on every
 * exit (the vendor leaks them on four) and the fine sweep never shrinks them below the points held (the vendor's realloc
 * to n2 < count reads past it). */
static int oc_mpd_characteristic(int fd, const struct oc_mcg_req *rq, struct oc_mcg_out *out)
{
	static const char FN[] = "ocal_mpd_characteristic_get";
	static const struct { u32 req; u32 len; int line; const char *text; } pro[] = {
		{ FIO_OCAL_MPD_PRE_A, 2, 3497, "bias current get FAILED\n" },
		{ FIO_OCAL_MPD_PRE_B, 2, 3501, "modulation current get FAILED\n" },
		{ FIO_OCAL_MPD_PRE_C, 4, 3506, "debug status get FAILED\n" },
		{ FIO_OCAL_BERT_GET, 12, 3509, "could not read BERT status\n" },
		{ FIO_OCAL_BERT_MODE_GET, 4, 3512, "could not read BERT mode\n" },
	};
	u8 pb[5][12];
	memset(pb, 0, sizeof pb);
	for (u32 i = 0; i < sizeof pro / sizeof pro[0]; i++) {
		int e = oc_iocmd(fd, pro[i].req, pb[i], pro[i].len);
		if (e != 0) {
			oc_dbg(OC_ERR, "%s:%d %s", FN, pro[i].line, pro[i].text);
			return e;
		}
	}
	u16 bias0 = get_be16(pb[0] + 0), mod0 = get_be16(pb[1] + 0);
	u32 dbg0 = get_be32(pb[2] + 0), bert0 = get_be32(pb[3] + 0);
	u32 orig;
	bool changed;
	if (oc_open_loop(fd, &orig, &changed) != 0) {
		oc_dbg(OC_ERR, "%s:%d %s", FN, 3514, "open loop FAILED\n");
		return -1;
	}
	float *x1 = 0, *y1 = 0, *x2 = 0, *y2 = 0;     /* all points (current, delta) / the selection a fit runs over */
	int r;                                          /* the vendor's s1: the code returned */
	int line = 0;
	const char *text = 0;
	if ((r = oc_bert_disable(fd)) != 0) { line = 3517; goto bert_fail; }
	if ((r = oc_iocmd(fd, FIO_OCAL_DEBUG_ENABLE, 0, 0)) != 0) { line = 3521; text = "could not enable manual mode\n"; goto fail_restore; }
	{
		u8 g = rq->sel;
		if ((r = oc_iocmd(fd, FIO_OCAL_MCG_GAIN_SET, &g, 1)) != 0) { line = 3526; text = "MPD debug gain set FAILED\n"; goto fail_restore; }
	}
	r = oc_iocmd(fd, FIO_OCAL_OFFSET_FIND, 0, 0);
	if (r != 4313 && r != 0) { line = 3532; text = "OTA calibration FAILED\n"; goto fail_restore; }
	if ((r = oc_iocmd(fd, FIO_OCAL_TX_DISABLE, 0, 0)) != 0) { line = 3536; text = "Can't disable BOSA TX\n"; goto fail_restore; }
	{
		u8 m[4]; set_be32(m, 31);
		if ((r = oc_iocmd(fd, FIO_OCAL_BERT_MODE_SET, m, 4)) != 0) { line = 3541; text = "BERT mode set FAILED\n"; goto fail_restore; }
	}
	if ((r = oc_bert_enable(fd)) != 0) { line = 3543; text = "BERT enable FAILED\n"; goto fail_restore; }

	/* ---- the zero measurement ---- */
	u32 nz = rq->zmeas;
	if (nz < 2) {
		oc_dbg(OC_WRN, "zero_measurements is less than two\n");
		nz = 2;
	}
	float sq = 0.0f, s0 = 0.0f, s1 = 0.0f;
	for (u32 k = 1; k <= nz; k++) {
		s16 p0, p1;
		if ((r = oc_level_read(fd, &p0, &p1)) != 0) { line = 3562; text = "MPD level search failed"; goto fail_restore; }
		if (oc_level_none(p0) || p0 == 32700) { oc_dbg(OC_ERR, "%s: Zero level (P0) not found!", FN); r = -1; goto restore; }
		s0 = s0 + (float)p0;
		sq = sq + (float)((s32)p0 * (s32)p0);
		if (oc_level_none(p1) || p1 == 32700) { oc_dbg(OC_ERR, "%s: Zero level (P1) not found!", FN); r = -1; goto restore; }
		s1 = s1 + (float)p1;
	}
	float N = (float)nz;
	float sigma = oc_pow_half((double)((sq - s0 * s0 / N) / (float)(nz - 1)));
	float m0 = s0 / N, m1 = s1 / N;
	if ((r = oc_bert_disable(fd)) != 0) { line = 3594; text = "BERT disable FAILED\n"; goto fail_restore; }  /*@ @0x4084e4 */
	if ((r = oc_iocmd(fd, FIO_OCAL_TX_ENABLE, 0, 0)) != 0) { line = 3597; text = "Can't enable BOSA TX\n"; goto fail_restore; }
	float ib_max = 0.0f, im_max = 0.0f, ibim_max = 0.0f;
	if ((r = oc_cfg_value_get("ranges.Ibias_Max", "%f", &ib_max)) != 0) { line = 3603; text = "Can't read ranges.Ibias_Max\n"; goto fail_restore; }
	if ((r = oc_cfg_value_get("ranges.Imod_Max", "%f", &im_max)) != 0) { line = 3606; text = "Can't read ranges.Imod_Max\n"; goto fail_restore; }
	if ((r = oc_cfg_value_get("ranges.IbiasImod_Max", "%f", &ibim_max)) != 0) { line = 3610; text = "Can't read ranges.IbiasImod_Max\n"; goto fail_restore; }
	float ib_min, im_min;
	{
		u8 g[8] = {0};
		(void)oc_iocmd(fd, FIO_OCAL_GOI_RANGES_GET, g, 8);         /*@ its result is not tested (DATA @0x408586) */
		ib_min = (float)get_be16(g + 4) * S256;
		im_min = (float)get_be16(g + 6) * S256;
	}

	/* ---- the coarse sweep ---- */
	float top = rq->cmax < ibim_max ? rq->cmax : ibim_max;
	s32 n = oc_fixs(floor((double)((top - ib_min) / rq->csc)) + 1.0);
	/*@ #FAITHFUL-FIX(ocal mcg step bound) (§G): the vendor sizes the arrays n << 2 in 32 bits, so a mistyped coarse step (a
	 * tiny, negative or infinite one) wraps the size to a few bytes and the sweep writes past it — here in omci_ngd's heap,
	 * beside the EEPROM monitor. A step that is not a positive finite number, or more points than the 16-bit current
	 * codeword has values, gets the answer the vendor gives a count its malloc cannot hold: the line, -1, no restore. */
	if (!(rq->csc > 0.0f) || isinf(rq->csc) || n < 0 || n > OC_MCG_POINTS_MAX) {
		oc_dbg(OC_ERR, "No memory for points\n");
		r = -1;
		goto free_out;
	}
	size_t cap = (size_t)n * sizeof(float);
	x1 = malloc(cap); y1 = malloc(cap);
	if (!x1 || !y1) {
		oc_dbg(OC_ERR, "No memory for points\n");
		r = -1;
		goto free_out;                                         /* the vendor returns -1 without the restore */
	}
	x2 = malloc(cap); y2 = malloc(cap);
	if (!x2 || !y2) {
		oc_dbg(OC_ERR, "No memory for points\n");
		r = -1;
		goto free_out;
	}
	float limit = ib_max - im_min;
	bool rising = false;
	u32 cnt = 0;
	for (u32 i = 0; i != (u32)n; i++, cnt = i) {
		float I = ib_min + (float)i * rq->csc;
		if (I - limit > im_max) break;
		float cur;
		s32 delta;
		u8 b[2], m[4];
		s16 p0, p1;
		if (I < limit + im_min) {
			set_be16(b, oc_fixu16(I * 256.0f));
			if ((r = oc_iocmd(fd, FIO_OCAL_INIT_BIAS_SET, b, 2)) != 0) { line = 3658; text = "CAL_INIT_BIAS_CURRENT_SET FAILED\n"; goto fail_free; }
			set_be32(m, 0);
			if ((r = oc_iocmd(fd, FIO_OCAL_BERT_MODE_SET, m, 4)) != 0) { line = 3664; text = "BERT mode set FAILED\n"; goto fail_free; }
			if ((r = oc_bert_enable(fd)) != 0) { line = 3667; text = "BERT enable FAILED\n"; goto fail_free; }
			if ((r = oc_iocmd(fd, FIO_OCAL_MPD_PRE_A, b, 2)) != 0) { line = 3673; text = "bias current get FAILED\n"; goto fail_free; }
			cur = (float)get_be16(b + 0) * S256;
			if ((r = oc_level_read(fd, &p0, &p1)) != 0) { line = 3685; text = "MPD level search failed\n"; goto fail_free; }
			if (oc_level_none(p0)) { oc_dbg(OC_ERR, "%s: P0 level not found!\n", FN); r = -1; goto free_restore; }
			if (p0 == 32700) { oc_dbg(OC_WRN, "Current too high for gain!\n"); break; }
			delta = oc_fixs((double)((float)p0 - m0));
		} else {
			if ((r = oc_iocmd(fd, FIO_OCAL_MPD_PRE_A, b, 2)) != 0) { line = 3705; text = "bias current get FAILED\n"; goto fail_free; }
			float ib = (float)get_be16(b + 0) * S256;
			set_be16(b, oc_fixu16((I - ib) * 256.0f));
			if ((r = oc_iocmd(fd, FIO_OCAL_INIT_MOD_SET, b, 2)) != 0) { line = 3717; text = "CAL_INIT_MOD_CURRENT_SET FAILED\n"; goto fail_free; }
			set_be32(m, 1);
			if ((r = oc_iocmd(fd, FIO_OCAL_BERT_MODE_SET, m, 4)) != 0) { line = 3723; text = "BERT mode set FAILED\n"; goto fail_free; }
			if ((r = oc_bert_enable(fd)) != 0) { line = 3726; text = "BERT enable FAILED\n"; goto fail_free; }
			if ((r = oc_iocmd(fd, FIO_OCAL_MPD_PRE_B, b, 2)) != 0) { line = 3732; text = "modulation current get FAILED\n"; goto fail_free; }
			cur = ib + (float)get_be16(b + 0) * S256;
			if ((r = oc_level_read(fd, &p0, &p1)) != 0) { line = 3745; text = "MPD level search failed\n"; goto fail_free; }
			if (oc_level_none(p1)) { oc_dbg(OC_ERR, "%s: P1 level not found!\n", FN); r = -1; goto free_restore; }
			if (p1 == 32700) { oc_dbg(OC_WRN, "Current too high for gain!\n"); break; }
			delta = oc_fixs((double)((float)p1 - m1));
		}
		if (!rising && (float)delta > sigma * 6.0f) {
			limit = I + rq->csc;
			rising = true;
		}
		x1[i] = cur;
		y1[i] = (float)delta;
	}
	if ((r = oc_bert_disable(fd)) != 0) { line = 3772; goto bert_fail; }
	if (!rising) {
		oc_dbg(OC_ERR, "No significant increase of MPD current seen\n");
		r = -1;
		goto free_restore;
	}
	int k = 0;
	for (u32 j = 0; j < cnt; j++)
		if (x1[j] > limit) { x2[k] = x1[j]; y2[k] = y1[j]; k++; }
	float x0, slope, curv;
	if (oc_mpd_fit(x2, y2, k, &x0, &slope, &curv) != 0) { r = -1; goto free_restore; }

	/* ---- the fine sweep around the first threshold ---- */
	float hi = x0 + 4.0f;
	if (!(hi < ib_max)) hi = ib_max;
	float lo = x0 - 1.0f;
	if (!(lo > ib_min)) lo = ib_min;
	s32 n2 = oc_fixs((double)cnt + floor((double)((hi - lo) / rq->csf)));
	u32 capn;                                  /* the points the arrays now hold */
	{
		u32 want = (u32)n2 << 2, have = cnt << 2;
		if (want < have) want = have;          /* the vendor shrinks to n2 < cnt and then reads past the end */
		capn = want >> 2;
		float *t;
		if (!(t = realloc(x1, want))) goto nomem2;
		x1 = t;
		if (!(t = realloc(y1, want))) goto nomem2;
		y1 = t;
		if (!(t = realloc(x2, want))) goto nomem2;
		x2 = t;
		if (!(t = realloc(y2, want))) goto nomem2;
		y2 = t;
	}
	{
		u8 m[4]; set_be32(m, 0);
		(void)oc_iocmd(fd, FIO_OCAL_BERT_MODE_SET, m, 4);           /*@ its result is not tested (DATA @0x408b8a) */
	}
	u32 tot = cnt;
	for (; tot < (u32)n2 && tot < capn; tot++) {      /* the vendor's unsigned compare; capn: a wrapped n2 << 2 */
		float l2 = x0 - 1.0f;
		if (!(l2 > ib_min)) l2 = ib_min;
		float I = l2 + (float)(tot - cnt) * rq->csf;
		u8 b[2], m[4];
		s16 p0, p1;
		set_be16(b, oc_fixu16(I * 256.0f));
		if ((r = oc_iocmd(fd, FIO_OCAL_INIT_BIAS_SET, b, 2)) != 0) { line = 3831; text = "CAL_INIT_BIAS_CURRENT_SET FAILED\n"; goto fail_free; }
		set_be32(m, 0);
		if ((r = oc_iocmd(fd, FIO_OCAL_BERT_MODE_SET, m, 4)) != 0) { line = 3836; text = "BERT mode set FAILED\n"; goto fail_free; }
		if ((r = oc_bert_enable(fd)) != 0) { line = 3838; text = "BERT enable FAILED\n"; goto fail_free; }
		if ((r = oc_iocmd(fd, FIO_OCAL_MPD_PRE_A, b, 2)) != 0) { line = 3844; text = "bias current get FAILED\n"; goto fail_free; }
		float cur = (float)get_be16(b + 0) * S256;
		if ((r = oc_level_read(fd, &p0, &p1)) != 0) { line = 3855; text = "MPD level search failed\n"; goto fail_restore_free; }
		if (oc_level_none(p0) || p0 == 32700) { oc_dbg(OC_ERR, "%s: Zero level (P0) not found!\n", FN); r = -1; goto free_restore; }
		x1[tot] = cur;
		y1[tot] = (float)oc_fixs((double)((float)p0 - m0));
	}
	if ((r = oc_bert_disable(fd)) != 0) { line = 3871; goto bert_fail; }
	k = 0;
	for (u32 j = 0; j < tot; j++)
		if (x1[j] > x0) { x2[k] = x1[j]; y2[k] = y1[j]; k++; }
	if ((r = oc_mpd_fit(x2, y2, k, &x0, &slope, &curv)) != 0) { r = -1; goto free_restore; }

	/* ---- the line above the threshold: x0 ---- */
	k = 0;
	for (u32 j = 0; j < tot; j++) {
		float v = x1[j];
		if (v > sigma * 6.0f / slope + x0 && v <= x0 + 4.0f) { x2[k] = v; y2[k] = y1[j]; k++; }
	}
	if (k < 2) { oc_dbg(OC_ERR, "too few points\n"); r = -1; goto free_restore; }
	{
		float sx = 0.0f, sxx = 0.0f, sy = 0.0f, syx = 0.0f;
		for (int j = 0; j < k; j++) {
			float xv = x2[j], yv = y2[j];
			sx = sx + xv;
			sxx = sxx + xv * xv;
			sy = sy + yv;
			syx = syx + yv * xv;
		}
		float fn = (float)k;
		float mx = sx / fn, my = sy / fn, mxy = syx / fn;
		float cov = mxy - my * mx;
		slope = cov / (sxx / fn - mx * mx);
		/* NaN / infinity refused, as in oc_mpd_fit */
		if (!(slope > 0.0f) || isinf(slope)) { oc_dbg(OC_ERR, "no or negative gradient\n"); r = -1; goto free_restore; }
		float c = my - slope * mx;
		if (!(c <= 0.0f) || isinf(c)) { oc_dbg(OC_ERR, "negative zero-point\n"); r = -1; goto free_restore; }
		x0 = -c / slope;
	}
	k = 0;
	for (u32 j = 0; j < tot; j++) {
		float v = x1[j];
		if (v > sigma * 6.0f / slope + x0) { x2[k] = v; y2[k] = y1[j]; k++; }
	}
	if (!(x0 >= 0.0f)) { oc_dbg(OC_ERR, "negative zero-point\n"); r = -1; goto free_restore; }
	if (k < 2) { oc_dbg(OC_ERR, "too few points\n"); r = -1; goto free_restore; }

	/* ---- the parabola through x0: curvature and slope ---- */
	{
		float sx = 0.0f, sx2 = 0.0f, sx3 = 0.0f, sx4 = 0.0f, sy = 0.0f, syx = 0.0f, syx2 = 0.0f;
		for (int j = 0; j < k; j++) {
			float xv = x2[j], xx = xv * xv, yv = y2[j];
			sx = sx + xv;
			sx2 = sx2 + xx;
			sx3 = sx3 + xx * xv;
			sx4 = sx4 + xx * xx;
			sy = sy + yv;
			syx = syx + yv * xv;
			syx2 = syx2 + yv * xx;
		}
		float fn = (float)k;
		float mx = sx / fn, mx2 = sx2 / fn;
		float d1 = mx2 - (mx + mx - x0) * x0;
		float d2 = sx3 / fn - (mx2 + (mx - x0) * x0) * x0;
		float myx0 = sy / fn * x0;
		float e1 = syx / fn - myx0;
		float e2 = syx2 / fn - myx0 * x0;
		float num = e2 * d1 - e1 * d2;
		float den = (sx4 / fn - (mx2 + mx2 - x0 * x0) * x0 * x0) * d1 - d2 * d2;
		curv = num / den;
		if (curv > 0.0f) curv = 0.0f;
		float s2 = (e1 - curv * d2) / d1;
		if (!(s2 > 0.0f) || isinf(s2)) { oc_dbg(OC_ERR, "no or negative gradient\n"); r = -1; goto free_restore; }
		if (curv < 0.0f)
			slope = oc_pow_half((double)(s2 * s2 + curv * 4.0f * x0 * (curv * x0 + s2)));
		else
			slope = s2;
	}
	out->ith = x0; out->se = slope; out->curv = curv;
	out->ibmin = ib_min; out->ibmax = ib_max; out->immin = im_min; out->immax = im_max; out->imax = ibim_max;
	out->z0 = (s16)oc_fixs((double)m0);
	out->z1 = (s16)oc_fixs((double)m1);
	r = 0;
	goto free_restore;

nomem2:
	oc_dbg(OC_ERR, "No memory for new points\n");
	r = -1;
	goto free_out;                                         /* the vendor returns -1 without the restore */
bert_fail:                                    /* :3517 / :3772 / :3871 — a bert_disable failure returns its code, no restore */
	oc_dbg(OC_ERR, "%s:%d %s", FN, line, "BERT disable FAILED\n");
	goto free_out;
fail_restore:                                                  /*@ the vendor's @0x408cfc: the line, then the restore */
	oc_dbg(OC_ERR, "%s:%d %s", FN, line, text);
	goto restore;
fail_restore_free:
	oc_dbg(OC_ERR, "%s:%d %s", FN, line, text);
	goto free_restore;
fail_free:                                                     /*@ @0x408766: the line, the arrays freed, the restore */
	oc_dbg(OC_ERR, "%s:%d %s", FN, line, text);
free_restore:
	free(x1); free(y1); free(x2); free(y2);
	x1 = y1 = x2 = y2 = 0;
restore:                                                       /*@ @0x409302: every result ignored but the loop's */
	{
		u8 b[2], m[4];
		set_be16(b, bias0);
		(void)oc_iocmd(fd, FIO_OCAL_INIT_BIAS_SET, b, 2);
		set_be16(b, mod0);
		(void)oc_iocmd(fd, FIO_OCAL_INIT_MOD_SET, b, 2);
#ifdef OCAL_MUT_RESTORE
		if (orig != 1) {                          /* the restore-gate mutant: cases/ocal.py must catch it */ /*@ W845 */
#else
		if (orig != 0 && orig != 1) {
#endif
			set_be32(m, orig);
			if (oc_iocmd(fd, FIO_OCAL_BOSA_LOOPMODE_SET, m, 4) != 0)
				oc_dbg(OC_ERR, "BOSA_LOOPMODE_SET FAILED\n");
		}
		(void)oc_iocmd(fd, dbg0 ? FIO_OCAL_DEBUG_ENABLE : FIO_OCAL_DEBUG_DISABLE, 0, 0);
		(void)oc_iocmd(fd, FIO_OCAL_BERT_MODE_SET, pb[4], 4);
		if (bert0) (void)oc_bert_enable(fd);
		else (void)oc_bert_disable(fd);
	}
free_out:
	free(x1); free(y1); free(x2); free(y2);
	return r;
}

/*@ mpd_characteristic_get (DATA, vendor wrapper @0x4032d8 -> engine @0x408118): request {zero_measurements, the two
 * current steps, current_max, tia_gain_selector}; the reply prints the engine's ten outputs. The vendor's outputs are
 * written only on success — on any failure its reply shows the wrapper's uninitialised stack there; ours reports 0
 * (§G: ocal error-path uninit fields; the harness compares those fields as "ours 0, vendor anything" when the
 * errorcode is not 0). */
int h_mcg(int fd, const char *a, strbuf *o)
{
	if (oc_help(a, U_MCG, o)) return 0;
	struct oc_mcg_req rq;
	if (oc_sscanf(a, "%u %f %f %f %bu", &rq.zmeas, &rq.csc, &rq.csf, &rq.cmax, &rq.sel) != 5) { sb_puts(o, U_MCG); return 0; }
	struct oc_mcg_out r;
	memset(&r, 0, sizeof r);
	int e = oc_mpd_characteristic(fd, &rq, &r);
	oc_err(o, e);
	ocf_f(o, "ith", (double)r.ith); ocf_f(o, "se", (double)r.se); ocf_f(o, "curvature", (double)r.curv);
	ocf_f(o, "ibias_min", (double)r.ibmin); ocf_f(o, "ibias_max", (double)r.ibmax);
	ocf_f(o, "imod_min", (double)r.immin); ocf_f(o, "imod_max", (double)r.immax); ocf_f(o, "i_max", (double)r.imax);
	oc_d(o, "zero_p0", r.z0); oc_d(o, "zero_p1", r.z1);
	oc_end(o); return 0;
}

/*@ laser_thr_get (DATA, vendor engine @0x4094a8): the MPD cmd init with tia gain selector 3 and without the gain/current
 * writes (a failure prints "ocal_laser_thr_get:2329 MPD cmd. execution init. FAILED" and reports -1 with every field
 * 0) — its tia offsets are reported; then the characterisation with ten zero measurements, the three input currents
 * and selector 3. Its failure prints "ocal_laser_thr_get:2348 MPD laser characteristic's slope and intercept search
 * failed" and reports -1 with the offsets kept and the two %f fields 0; on success laser_thr_current is its ith.
 * dref0_ith is never written by the vendor (0 from its memset). */
int h_ltg(int fd, const char *a, strbuf *o)
{
	if (oc_help(a, U_LTG, o)) return 0;
	struct oc_mcg_req rq = { 10, 0.0f, 0.0f, 0.0f, 3 };
	if (oc_sscanf(a, "%f %f %f", &rq.csc, &rq.csf, &rq.cmax) != 3) { sb_puts(o, U_LTG); return 0; }
	u8 off[12] = {0};
	u8 sel = 3;
	int e = -1;
	float thr = 0.0f;
	if (oc_mpd_cmd_init(fd, &sel, 0, off) != 0) {
		oc_dbg(OC_ERR, "%s:%d %s", "ocal_laser_thr_get", 2329, "MPD cmd. execution init. FAILED\n");
		memset(off, 0, sizeof off);
	} else {
		struct oc_mcg_out r;
		memset(&r, 0, sizeof r);
		if (oc_mpd_characteristic(fd, &rq, &r) != 0) {
			oc_dbg(OC_ERR, "%s:%d %s", "ocal_laser_thr_get", 2348,
			       "MPD laser characteristic's slope and intercept search failed\n");
		} else {
			e = 0;
			thr = r.ith;
		}
	}
	oc_err(o, e); ocf_f(o, "laser_thr_current", (double)thr); ocf_f(o, "dref0_ith", 0.0);
	oc_d(o, "tia_offset_coarse", (s16)get_be16(off + 0)); oc_d(o, "tia_offset_fine", (s16)get_be16(off + 2));
	oc_d(o, "tia_offset_p1_coarse", (s16)get_be16(off + 8)); oc_d(o, "tia_offset_p1_fine", (s16)get_be16(off + 10));
	oc_end(o); return 0;
}
