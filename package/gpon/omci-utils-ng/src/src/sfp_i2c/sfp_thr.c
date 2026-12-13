/* SPDX-License-Identifier: GPL-2.0-only */
/*@ sfp_thr.c — the SFF-8472 A2[0..39] alarm/warning threshold table as the status document's `thresholds` members (TASKS #545,
 * W646). PURE (host-testable). Its own file, not sfp_img.c: the dBm needs log10 and "%.2f" (sfp_flt.h, TASKS #617), and
 * sfp_img.c is also linked by config_onu, omng's shared set and the MTD-guard / envguard tests, none of which need libm. */
#include "sfp_img.h"
#include <math.h>      /* log10 (sfp_flt.h) */
#include <stdio.h>     /* snprintf "%.2f" */
#include "base/base.h"

static const char *const thr_qname[5] = { "temperature", "vcc", "tx_bias", "tx_power", "rx_power" };
static const char *const thr_qunit[5] = { "C", "V", "mA", "uW", "uW" };
static const char *const thr_lname[4] = { "high_alarm", "low_alarm", "high_warning", "low_warning" };

struct thr_out { char *o; u32 cap, n; bool ovf; };
static void tput(struct thr_out *w, const char *s)
{
	while (*s) {
		if (w->n + 1 >= w->cap) { w->ovf = true; return; }
		w->o[w->n++] = *s++;
	}
}
static void tput_u(struct thr_out *w, u32 v)
{
	char t[12];
	int n = 0;
	do t[n++] = (char)('0' + v % 10); while ((v /= 10));
	char r[12];
	for (int i = 0; i < n; i++) r[i] = t[n - 1 - i];
	r[n] = 0;
	tput(w, r);
}

/*@ dBm of a power word (0.1 µW units), stock's `-t` float path (float raw / 10000 = mW, extended, log10, x10, truncated to
 * float, "%.2f") — `sfp_i2c -t` prints a threshold's and a reading's "(…dBm)" through THIS function, so the document and the
 * CLI agree digit for digit. SFP-MUSL-FLOAT: musl log10 + "%.2f", where stock has fdlibm log10 + uClibc's 17-digit half-up
 * "%.2f" — the same text on all 65 536 power words (2026-10-15); a word whose text ever differs is a ROW of
 * test/fp_display_ledger.txt (fp_diff.py `dbm`; DEVIATIONS §G). */
void sfp_fmt_dbm(char *out, u32 cap, u16 raw)
{
	double mw = (double)((float)(u32)raw / 10000.0f);           /* __floatunsisf, __divsf3, __extendsfdf2 */
	double db = (double)(float)(log10(mw) * 10.0);              /* __muldf3, __truncdfsf2, __extendsfdf2 */
	snprintf(out, cap, "%.2f", db);
}

u32 sfp_fmt_thresholds(char *out, u32 cap, const u8 *a2)
{
	struct thr_out w = { out, cap, 0, false };
	char n1[40];
	if (!cap) return 0;
	for (int q = 0; q < 5; q++) {
		if (q) tput(&w, ", ");
		tput(&w, "\""); tput(&w, thr_qname[q]); tput(&w, "\": { \"unit\": \""); tput(&w, thr_qunit[q]); tput(&w, "\"");
		for (int k = 0; k < 4; k++) {
			u16 v = (u16)(a2[q * 8 + k * 2] << 8 | a2[q * 8 + k * 2 + 1]);      /* SFF-8472: big-endian, HA LA HW LW */
			tput(&w, ", \""); tput(&w, thr_lname[k]); tput(&w, "\": { \"raw\": "); tput_u(&w, v);
			tput(&w, ", \"value\": ");
			switch (q) {
			case 0: sfp_fmt_temp(n1, sizeof n1, v); tput(&w, n1); break;              /* s16 / 256 °C, 2 decimals */
			case 1: sfp_fmt_1e4(n1, sizeof n1, v); tput(&w, n1); break;               /* x 100 µV -> V, exact */
			case 2: sfp_fmt_1e4(n1, sizeof n1, (u32)v * 20u); tput(&w, n1); break;    /* x 2 µA -> mA, exact */
			default:                                                                   /* x 0.1 µW -> µW, exact */
				tput_u(&w, v / 10u); tput(&w, "."); n1[0] = (char)('0' + v % 10u); n1[1] = 0; tput(&w, n1);
				tput(&w, ", \"dbm\": ");
				if (v) { sfp_fmt_dbm(n1, sizeof n1, v); tput(&w, n1); }
				else tput(&w, "null");                                             /* 0 µW: no logarithm */
			}
			tput(&w, " }");
		}
		tput(&w, " }");
	}
	out[w.n] = 0;
	if (w.ovf) { out[0] = 0; return 0; }
	return w.n;
}
