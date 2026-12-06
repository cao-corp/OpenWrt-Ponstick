/* SPDX-License-Identifier: GPL-2.0-only */
/* sfp_flt.h — sfp_i2c's float code: plain C float/double + musl's libm / strtod / float printf (TASKS #617, user
 * 2026-10-15: "let's do it for the next release"; float is allowed anywhere in omng since TASKS #606, 2026-10-21).
 *
 * ┌─ WHERE sfp_i2c USES FLOAT ─────────────────────────────────────────────────────────────────────────────────────────────────┐
 * │ sfp_daemon.c (ddm_measure; the temp_slope / temp_offset parse and start line), sfp_thr.c (sfp_fmt_dbm, the dBm of `-t`   │
 * │ and of the status) and this header. Until #617 sfp_i2c carried its own IEEE soft-float (sfp_sf.c, + sfp_shift.c) and     │
 * │ copies of uClibc 0.9.33's log10, "%f" and strtod (sfp_fp.c); dropping them took 11,504 B off omng's text.                │
 * │ · The EEPROM DDM words are BIT-IDENTICAL: the same IEEE operations in stock's order (libgcc __mulsf3 / __divsf3 / …, RNE),  │
 * │   EXACT against stock2's own libgcc_s in test/fp_diff.py, and the words end to end in test/sbx_diff.py — but for ONE     │
 * │   deliberate difference: below 0 °C the temperature is SFF-8472's signed word, stock's is 0 (SFP-SIGNED-TEMP below).     │
 * │ · `-t`'s temperature / Vcc / bias / mW print through the integer formatters (sfp_fmt_tval, sfp_img.c): stock's text on   │
 * │   every input — uClibc rounds a temperature tie (x.125 °C) up where musl's "%.2f" rounds it to even.                     │
 * │ · The dBm is musl log10 + "%.2f" where stock has fdlibm log10 + uClibc's 17-digit half-up "%.2f": the same text on all  │
 * │   65,536 power words (fp_diff.py, 2026-10-15). The DISPLAY that may differ (DEVIATIONS §G "sfp_i2c display rounding =    │
 * │   musl", marker SFP-MUSL-FLOAT) is the daemon's start line ("%f" of temp_slope / temp_offset: exact ties at 6 decimals,  │
 * │   > 17 digits, a negative NaN) — every difference a pinned line of test/fp_display_ledger.txt.                            │
 * └────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────┘
 *
 * The conversions below are the one place the C cast alone is not enough: stock converts with libgcc's __fixunssfsi /
 * __fixunsdfsi, which SATURATE (MEASURED against stock2's /lib/libgcc_s.so.1: negative -> 0, >= 2^32 or +inf -> 0xffffffff, a
 * NaN by its sign, + -> 0xffffffff, - -> 0), while C leaves an out-of-range float->unsigned conversion undefined. In range the
 * C conversion (truncation toward zero) is exact, so it is the same call stock makes; out of range the result is written out.
 * ddm_measure reaches the out-of-range side through the temperature (below 0 C, where stock's -> 0 is NOT kept: sfp_temp_word;
 * a NaN temp_slope from the env, kept). */
#ifndef SFP_FLT_H
#define SFP_FLT_H

#include "base/base.h"
#include <stdlib.h>

/* strtod as stock's uClibc answers a NaN: musl's strtod drops the sign of "-nan", uClibc 0.9.33 keeps it (MEASURED by
 * test/fp_diff.py: "-nan" -> 0xfff7ffffffffffff vs musl 0x7ff7ffffffffffff). The sign reaches the EEPROM: a NaN
 * temp_slope / temp_offset makes the DDM temperature a NaN that sfp_d2u saturates BY ITS SIGN (- -> 0x0000, + -> 0xffff),
 * so the env's "-nan" is given back its '-'. Every other answer is musl's correctly rounded one; fp_diff.py checks that the
 * FLOAT of each (what the daemon keeps) equals stock's. */
static inline double sfp_strtod(const char *s, char **end)
{
	double d = strtod(s, end);
	if (d != d) {
		while (*s == ' ' || (*s >= '\t' && *s <= '\r')) s++;
		if (*s == '-' && !__builtin_signbit(d)) d = -d;
	}
	return d;
}

static inline u32 sfp_f2u(float x)
{
	if (x >= 0x1p32f) return 0xffffffffu;
	if (x >= 0.0f) return (u32)x;                       /* [0, 2^32): defined, truncation (-0.0 -> 0) */
	if (x != x && !__builtin_signbit(x)) return 0xffffffffu;
	return 0;                                           /* negative, -inf, a negative NaN */
}

static inline u32 sfp_d2u(double x)
{
	if (x >= 0x1p32) return 0xffffffffu;
	if (x >= 0.0) return (u32)x;
	if (x != x && !__builtin_signbit(x)) return 0xffffffffu;
	return 0;
}

/* SFP-SIGNED-TEMP (W1439 part SM; DEVIATIONS §G): the DDM temperature word, d = the temperature x 256. SFF-8472 states A2[96..97]
 * as a SIGNED 16-bit value in 1/256 °C (two's complement, -128 to +127.996 °C), and the alarm / warning flags compare it signed
 * (sfp_img.c sfp_ddm_flags, the factory low limits -50 / -45 °C = 0xCE00 / 0xD300). Stock converts with __fixunsdfsi, which
 * saturates a negative to 0: a module below 0 °C read 0 °C on the host and never raised its low-temperature alarm or warning —
 * stock's defect, not copied.
 *   d >= 0 (-0.0 included) and a NaN: stock's conversion, unchanged (sfp_d2u, the low 16 bits) — every word at and above 0 °C is
 *     stock's bit for bit (test/fp_diff.py ddmt, EXACT against stock2's libgcc_s);
 *   d < 0: floor(d) as two's complement — the same quantisation as the positive side, where truncation is the floor (the word w
 *     holds [w, w+1) / 256 °C, so a low flag rises as soon as the temperature is under its limit) — saturated at -128 °C (0x8000),
 *     -inf included. */
static inline u16 sfp_temp_word(double d)
{
	if (d >= 0.0 || d != d) return (u16)sfp_d2u(d);
	if (d <= -32768.0) return 0x8000u;
	s32 t = (s32)d;                                           /* toward zero: defined, -32768 < d < 0 */
	if ((double)t != d) t--;                                  /* the floor */
	return (u16)t;
}

/* ---- the five SFF-8472 DDM words (A2[96..105]) as stock's ddm pass computes them (stock fn_4026b8, IMPL_SFP_I2C.md §2):
 * each IEEE operation stock calls, with stock's operands, in stock's order. Here, not in sfp_daemon.c, so that test/fp_cli.c
 * runs THESE functions (ddmt / ddmv / ddmb / ddmp / ddmr) and test/fp_diff.py compares every word EXACT with the same chain
 * run on stock2's libgcc_s. */

/* temperature: ((raw - 273.15) * slope + offset) * 256 in DOUBLE, slope / offset the env's floats */
static inline u16 sfp_ddm_temp(u16 raw, float slope, float offset)
{
	double d = (double)(s32)raw;                              /* __floatsidf */
	d = d - 0x1.1126666666666p+8;                             /* 273.15 (0x4071126666666666) */
	d = d * (double)slope;                                    /* __extendsfdf2, __muldf3 */
	/* __adddf3(d, offset): with BOTH operands NaN libgcc returns the FIRST (MEASURED on stock2's libgcc_s: (-NaN) + (+NaN) =
	 * -NaN), and GCC may swap the operands of a commutative '+' — so the NaN d is kept by hand: a NaN temp_slope with a NaN
	 * temp_offset of the other sign is stock's 0x0000 / 0xFFFF, not the reverse (fp_diff.py ddmt) */
	d = d != d ? d : d + (double)offset;
	d = d * 256.0;
	return sfp_temp_word(d);                                  /* stock: __fixunsdfsi (below 0 C -> 0); ours: SFP-SIGNED-TEMP */
}
/* Vcc: raw * 2^-14 * 10000 in SINGLE */
static inline u16 sfp_ddm_vcc(u16 raw)
{
	float f = (float)(u32)raw;                                /* __floatunsisf */
	f = f * 0x1p-14f;
	f = f * 10000.0f;
	return (u16)sfp_f2u(f);
}
/* TX bias: bias * 2^-8 * 500 in SINGLE */
static inline u16 sfp_ddm_bias(u32 bias)
{
	return (u16)sfp_f2u((float)bias * 0x1p-8f * 500.0f);
}
/* TX power (when the laser runs): (bias*2^-8 + mod*2^-8*0.5 - thr*2^-8) * slope*2^-6 * 10 in SINGLE */
static inline u16 sfp_ddm_txp(u32 slope, u32 bias, u32 mod, u32 thr)
{
	float se = (float)slope * 0x1p-6f;
	float fb = (float)bias * 0x1p-8f;
	float fm = (float)mod * 0x1p-8f * 0.5f;
	float s = fb + fm;
	float t = (float)thr * 0x1p-8f;
	float u = s - t;
	float w = se * u;
	return (u16)sfp_f2u(w * 10.0f);
}
/* RX power: rssi * 2^-17 * 10000 in SINGLE (the caller maps 0 to 1) */
static inline u16 sfp_ddm_rx(u32 rssi)
{
	return (u16)sfp_f2u((float)rssi * 0x1p-17f * 10000.0f);
}

#endif
