/* SPDX-License-Identifier: GPL-2.0-only */
/*@ ngd_live_test.c — unit tests of ngd_live.c, the "live" sampler's pure tier (TASKS #498 phase 1). Host x86_64 +
 * ASan/UBSan and MIPS under qemu. Every assertion name starts with "live:"; the mutation runner (mutate.py, kind
 * "liveunit") keys on them.
 *
 *   ngd_live_test               run every test
 *   ngd_live_test --ids         print the registry's ids, one per line (live_check.py compares them with the golden schema)
 *   ngd_live_test --emit DIR    (host only) write DIR/live.json, DIR/live_slow.json, DIR/live_inv.json: documents rendered
 *                               from synthetic samples, for the golden-schema check
 */
#include "ngd_live.h"
#define NGD_LIVE_TAIL 16u              /* the 16-sample tail rpcd and the assistant ask the `live` method for */ /*@ W900 */
#include "ngd_shaper.h"
#include "omng_status.h"
#include "str/str.h"
#include "parse/parse.h"
#include <string.h>
#include <errno.h>
#include <sys/stat.h>
#include <stdio.h>                      /* snprintf / sscanf in t_window (both builds) */ /*@ W895 */

#if defined(__mips__)
#define SAY(fmt, ...) dprintf(2, fmt, ##__VA_ARGS__)
#define OUT(fmt, ...) dprintf(1, fmt, ##__VA_ARGS__)
#else
#include <stdio.h>
#define SAY(fmt, ...) fprintf(stderr, fmt, ##__VA_ARGS__)
#define OUT(fmt, ...) printf(fmt, ##__VA_ARGS__)
#endif

static int fails, checks;

static void expect(int cond, const char *name)
{
	checks++;
	if (!cond) {
		fails++;
		SAY("FAIL %s\n", name);
	}
}

static u64 ft[NGD_LIVE_FAST_CAP], st[NGD_LIVE_SLOW_CAP];
static s32 fv[NGD_LIVE_FAST_CAP * NGD_LIVE_MAX], sv[NGD_LIVE_SLOW_CAP * NGD_LIVE_SLOW_COLS];
static struct ngd_live L;

/* a test registry: one of each kind, a 32-bit counter, a bit/s rate (mul 8) */
#define TROW(id, kind, src, w, per, mul) { id, kind, src, w, per, 0, NGD_LIVE_F_SLOW, { 0, 0 }, mul, 1, NULL, NULL }
static const struct ngd_live_row trows[] = {
	TROW("t.gauge", NGD_LK_GAUGE, NGD_LS_LOAD1, 0, NGD_LIVE_PER_FAST, 1),
	TROW("t.rate64", NGD_LK_RATE, NGD_LS_CTXT, NGD_LIVE_W64, NGD_LIVE_PER_FAST, 1),
	TROW("t.rate32", NGD_LK_RATE, NGD_LS_CLI, NGD_LIVE_W32, NGD_LIVE_PER_FAST, 8),
	TROW("t.ratio", NGD_LK_RATIO, NGD_LS_CPU, NGD_LIVE_W64, NGD_LIVE_PER_FAST, 1),
	TROW("t.state", NGD_LK_STATE, NGD_LS_PLOAM_CUR, 0, NGD_LIVE_PER_FAST, 1),
	TROW("t.mid", NGD_LK_RATE, NGD_LS_CLI, NGD_LIVE_W32, NGD_LIVE_PER_MID, 1),      /* read every 5th sample */
	TROW("t.slowg", NGD_LK_GAUGE, NGD_LS_CLI, 0, NGD_LIVE_PER_SLOW, 1),
};
enum { TG, TR64, TR32, TRAT, TST, TMID, TSLG, TN };

static void raw_set(struct ngd_live_raw *r, u64 t, s64 g, u64 c64, u64 c32, u64 busy, u64 total, s64 state)
{
	memset(r, 0, sizeof *r);
	r->t_ms = t;
	r->a[TG] = (u64)g;
	r->a[TR64] = c64;
	r->a[TR32] = c32;
	r->a[TRAT] = busy;
	r->b[TRAT] = total;
	r->a[TST] = (u64)state;
	for (u32 i = 0; i < TN; i++) r->ok[i] = i < TMID;   /* the MID / SLOW rows only when a test sets them */
}

static void fresh(const struct ngd_live_row *rows, u32 n, u64 now)
{
	ngd_live_init(&L, rows, n, ft, fv, st, sv, now);
}

/* ---------------------------------------------------------------------------------------------- counters */
static void t_delta(void)
{
	u64 d = 0;
	expect(ngd_live_delta(NGD_LIVE_W32, 100, 350, &d) == 1 && d == 250, "live: 32-bit delta");
	expect(ngd_live_delta(NGD_LIVE_W32, 0xfffffff0u, 0x10, &d) == 1 && d == 0x20, "live: 32-bit wrap is a delta");
	expect(ngd_live_delta(NGD_LIVE_W32, 0x80000010u, 0x10, &d) == -1, "live: 32-bit decrease by half the range is a reset");
	expect(ngd_live_delta(NGD_LIVE_W32, 5000, 10, &d) == -1, "live: 32-bit small decrease is a reset");
	expect(ngd_live_delta(NGD_LIVE_W32, 0x1ffffff00ull, 0x100000010ull, &d) == 1 && d == 0x110,
	       "live: 32-bit counter compares the low 32 bits only");
	expect(ngd_live_delta(NGD_LIVE_W64, 0xfffffffff0ull, 0x10, &d) == -1, "live: 64-bit decrease is a reset");
	expect(ngd_live_delta(NGD_LIVE_W64, 7, 7, &d) == 1 && d == 0, "live: 64-bit equal is 0");
}

/* ---------------------------------------------------------------------------------------------- samples */
static void t_compute(void)
{
	struct ngd_live_raw r;
	s32 v[NGD_LIVE_MAX];
	fresh(trows, TN, 0);
	raw_set(&r, 1000, 52, 100, 1000, 10, 100, 5);
	ngd_live_compute(&L, &r, v);
	expect(v[TG] == 52 && v[TST] == 5, "live: gauge and state published from the first read");
	expect(v[TR64] == NGD_LIVE_NULL && v[TR32] == NGD_LIVE_NULL && v[TRAT] == NGD_LIVE_NULL,
	       "live: the first sample of a rate is null");
	expect(v[TN] == NGD_LIVE_NULL, "live: rows past the registry are null");
	raw_set(&r, 2000, 60, 350, 2000, 40, 200, 5);
	ngd_live_compute(&L, &r, v);
	expect(v[TR64] == 250, "live: rate = delta per second");
	expect(v[TR32] == 8000, "live: rate x mul (bit/s from bytes)");
	expect(v[TRAT] == 300, "live: ratio per mille (30 of 100 busy)");
	raw_set(&r, 2500, 60, 450, 2000, 40, 200, 5);
	ngd_live_compute(&L, &r, v);
	expect(v[TR64] == 200, "live: rate over a 500 ms interval");
	expect(v[TRAT] == NGD_LIVE_NULL, "live: ratio with no elapsed total is null");
	/* 32-bit wrap: rate over the wrap */
	raw_set(&r, 3500, 60, 450, 0xffffff00u, 40, 300, 5);
	ngd_live_compute(&L, &r, v);
	raw_set(&r, 4500, 60, 460, 0x100, 90, 400, 5);
	ngd_live_compute(&L, &r, v);
	expect(v[TR32] == 0x200 * 8 && !L.any_reset, "live: 32-bit wrap gives the true rate, not a reset");
	/* a reset: null, re-based, reported; the next sample is a normal rate again */
	raw_set(&r, 5500, 60, 10, 0x80, 90, 500, 5);
	u32 resets0 = L.resets;
	ngd_live_compute(&L, &r, v);
	expect(v[TR64] == NGD_LIVE_NULL && L.reset[TR64] && L.resets == resets0 + 2u,
	       "live: a counter reset is null and reported (64-bit and 32-bit)");
	expect(v[TR32] == NGD_LIVE_NULL && L.reset[TR32], "live: 32-bit decrease (not a wrap) is a reset");
	raw_set(&r, 6500, 60, 110, 0x180, 90, 600, 5);
	ngd_live_compute(&L, &r, v);
	expect(v[TR64] == 100 && v[TR32] == 0x100 * 8 && !L.any_reset, "live: after a reset the counter is re-based");
	/* a row not read: null; the next read spans the gap */
	raw_set(&r, 7500, 60, 999, 0x180, 90, 700, 5);
	r.ok[TR64] = 0;
	ngd_live_compute(&L, &r, v);
	expect(v[TR64] == NGD_LIVE_NULL, "live: a source not read is null");
	raw_set(&r, 8500, 60, 310, 0x180, 90, 800, 5);
	ngd_live_compute(&L, &r, v);
	expect(v[TR64] == 100, "live: the delta after a missed read spans the gap (200 in 2 s)");
}

/* 60 FAST reads, then the SLOW sample = their aggregate */
static void t_aggregate(void)
{
	struct ngd_live_raw r;
	s32 v[NGD_LIVE_MAX], s[NGD_LIVE_MAX];
	u64 c = 1000, busy = 0, tot = 0;
	fresh(trows, TN, 0);
	raw_set(&r, 0, 0, c, 0, busy, tot, 1);
	ngd_live_compute(&L, &r, v);               /* the baseline */
	memset(&L.acc, 0, sizeof L.acc);
	for (u32 i = 1; i <= 60; i++) {
		c += (i <= 30) ? 100 : 300;             /* 30 s at 100/s then 30 s at 300/s: the minute's average is 200/s */
		busy += (i <= 30) ? 10 : 50;
		tot += 100;
		raw_set(&r, i * 1000u, (s64)i, c, 0, busy, tot, i == 60 ? 5 : 3);
		ngd_live_compute(&L, &r, v);
	}
	expect(ngd_live_acc_take(&L, s), "live: aggregate has reads");
	expect(s[TG] == 31, "live: SLOW gauge = mean of the FAST samples (30.5 rounds to 31)");
	expect(s[TR64] == 200, "live: SLOW rate = the minute's average (total delta / total time)");
	expect(s[TRAT] == 300, "live: SLOW ratio = total busy / total");
	expect(s[TST] == 5, "live: SLOW state = the last");
	expect(!ngd_live_acc_take(&L, s) && s[TG] == NGD_LIVE_NULL, "live: an empty aggregate is null and says so");
	/* the direct SLOW read: one read of the interval */
	c += 60 * 50;
	raw_set(&r, 120000, 9, c, 0, busy, tot + 6000, 4);
	ngd_live_compute(&L, &r, v);
	ngd_live_acc_take(&L, s);
	expect(s[TR64] == 50 && s[TG] == 9 && s[TST] == 4 && s[TRAT] == 0, "live: a direct SLOW sample = the rates over 60 s");
	/* negative gauges round away from zero */
	fresh(trows, TN, 0);
	raw_set(&r, 0, -3, 0, 0, 0, 0, 0);
	ngd_live_compute(&L, &r, v);
	raw_set(&r, 1, -4, 0, 0, 0, 0, 0);
	ngd_live_compute(&L, &r, v);
	ngd_live_acc_take(&L, s);
	expect(s[TG] == -4, "live: mean of -3 and -4 = -4 (half away from zero)");
}

/* ---------------------------------------------------------------------------------------------- rings */
static void t_rings(void)
{
	s32 v[NGD_LIVE_MAX];
	u32 ok = 1;
	fresh(trows, TN, 0);
	for (u32 i = 1; i <= 305; i++) {
		for (u32 r = 0; r < NGD_LIVE_MAX; r++) v[r] = (s32)(i * 10 + r);
		ngd_live_push(&L.fast, i * 1000u, v);
	}
	expect(L.fast.n == 300 && L.fast.seq == 305, "live: FAST ring capped at 300, seq counts every sample");
	for (u32 k = 0; k < L.fast.n; k++) {
		u32 s = ngd_live_slot(&L.fast, k);
		if (L.fast.t[s] != (u64)(k + 6) * 1000u || L.fast.v[s * L.fast.ncol + TG] != (s32)((k + 6) * 10)) ok = 0;
	}
	expect(ok, "live: ring order oldest first, the 5 oldest dropped");
	expect(L.fast.ncol == TN && L.slow.ncol == TN, "live: one ring column per row (every test row kept SLOW)");
	for (u32 i = 1; i <= 1500; i++) ngd_live_push(&L.slow, i, v);
	expect(L.slow.n == 1440 && L.slow.seq == 1500 && L.slow.t[ngd_live_slot(&L.slow, 0)] == 61 &&
	       L.slow.t[ngd_live_slot(&L.slow, 1439)] == 1500, "live: SLOW ring capped at 1440, oldest first");
}

/* ---------------------------------------------------------------------------------------------- tier */
static void t_tier(void)
{
	/* the heartbeat is the `live` call only (ngd_live_touch) — the live.want file is retired */ /*@ W900 (TASKS #657 C1) */
	fresh(trows, TN, 50000);
	expect(ngd_live_want(&L, 1000) == NGD_LIVE_NONE && !L.fast_on, "live: no call: SLOW only");
	ngd_live_touch(&L, 4000);
	expect(ngd_live_want(&L, 4000) == NGD_LIVE_START && L.fast_on && L.fast_due == 4000,
	       "live: a call starts FAST at once (within one wake-up)");
	expect(ngd_live_due(&L) == 4000, "live: due = the first FAST sample now");
	expect(ngd_live_want(&L, 9000) == NGD_LIVE_NONE && L.fast_on, "live: FAST runs within 10 s");
	ngd_live_touch(&L, 12000);
	expect(ngd_live_want(&L, 12000) == NGD_LIVE_NONE && L.fast_on && L.want_ms == 12000, "live: a later call extends FAST");
	expect(ngd_live_want(&L, 21999) == NGD_LIVE_NONE && L.fast_on, "live: still FAST 9.999 s after");
	L.fast_due = 50000;
	expect(ngd_live_due(&L) == 22000, "live: due includes the stop time");
	expect(ngd_live_want(&L, 22000) == NGD_LIVE_STOP && !L.fast_on, "live: FAST stops 10 s after the last call");
	expect(ngd_live_due(&L) == L.slow_due, "live: stopped: due = the SLOW tick");
	ngd_live_touch(&L, 30000);
	expect(ngd_live_want(&L, 30000) == NGD_LIVE_START, "live: a call restarts FAST");
	expect(ngd_live_want(&L, 41000) == NGD_LIVE_STOP, "live: no call since: FAST stops after 10 s");
}

/* ---------------------------------------------------------------------------------------------- rendering */
static char big[1200000], small_all[1200000];
static u32 small_len;

static int small_flush(struct ngd_live_out *o)
{
	if (small_len + o->sb.len > sizeof small_all) return -1;
	memcpy(small_all + small_len, o->sb.buf, o->sb.len);
	small_len += o->sb.len;
	sb_reset(&o->sb);
	return 0;
}

static void fill(u32 nf, u32 ns)
{
	s32 v[NGD_LIVE_MAX];
	fresh(ngd_live_rows, NGD_LIVE_N, 0);
	for (u32 i = 1; i <= nf; i++) {
		for (u32 r = 0; r < NGD_LIVE_MAX; r++) v[r] = (i % 7 == 0 && r == 3) ? NGD_LIVE_NULL : (s32)(i * 3 + r) - 20;
		ngd_live_push(&L.fast, 1000u * i, v);
	}
	for (u32 i = 1; i <= ns; i++) {
		for (u32 r = 0; r < NGD_LIVE_MAX; r++) v[r] = (r == 0) ? 0x7fffffff : -0x7fffffff + (s32)i;
		ngd_live_push(&L.slow, 60000ull * i, v);
	}
	ngd_live_cost(&L, 1200);
	ngd_live_cost(&L, 800);
	L.inv_seq = 3;
}

static u32 render(char *buf, u32 cap, int ring, u32 last, bool fast, u32 period, u32 chunk)
{
	struct ngd_live_out o;
	if (!chunk) {
		sb_init(&o.sb, buf, cap);
		o.flush = NULL;
	} else {
		static char c[512];
		sb_init(&o.sb, c, chunk);
		o.flush = small_flush;
		small_len = 0;
	}
	o.ctx = NULL;
	o.err = 0;
	ngd_live_body_win(&o, &L, ring, last, 0, fast, period);
	if (chunk) {
		small_flush(&o);
		return o.err || !sb_ok(&o.sb) ? 0 : small_len;
	}
	return sb_ok(&o.sb) ? o.sb.len : 0;
}

static void t_render(void)
{
	u32 n, m;
	fill(305, 1500);
	n = render(big, sizeof big, NGD_LIVE_RING_FAST, NGD_LIVE_TAIL, true, 1000, 0);
	expect(n > 0 && strstr(big, "{\"seq\":305,\"ring\":\"fast\",\"tier\":\"fast\",\"period_ms\":1000,\"inv_seq\":3,"
				      "\"cost\":{\"max_us\":1200,\"mean_us\":1000,\"ticks\":2},\"t\":[290000,") == big,
	       "live: tail head: seq, tier, period, inv_seq, cost, the first of the last 16 times");
	expect(strstr(big, ",305000],\"m\":{\"cpu.util_pm\":[") != NULL, "live: tail ends at the newest sample");
	expect(strstr(big, "\"live.sample_us\":[") != NULL && big[n - 1] == '}' && big[n - 2] == '}',
	       "live: every id present, the body closed");
	expect(strstr(big, "null") != NULL, "live: null rendered");
	m = render(NULL, 0, NGD_LIVE_RING_FAST, NGD_LIVE_TAIL, true, 1000, 211);
	expect(m == n && !memcmp(big, small_all, n), "live: chunked output (211-byte buffer) is byte-identical");
	n = render(big, sizeof big, NGD_LIVE_RING_SLOW, 0, false, 60000, 0);
	m = render(NULL, 0, NGD_LIVE_RING_SLOW, 0, false, 60000, 257);
	expect(n > 100000 && m == n && !memcmp(big, small_all, n), "live: the full SLOW ring through a small buffer");
	SAY("info live: full SLOW ring body %u bytes (1440 samples x %u ids at their widest)\n", n, L.slow.ncol);
	expect(strstr(big, "{\"seq\":1500,\"ring\":\"slow\",\"tier\":\"slow\",\"period_ms\":60000,") == big &&
	       strstr(big, "\"t\":[3660000,") != NULL, "live: SLOW ring rendered oldest first");
	/* empty ring */
	fresh(ngd_live_rows, NGD_LIVE_N, 0);
	n = render(big, sizeof big, NGD_LIVE_RING_FAST, NGD_LIVE_TAIL, false, 60000, 0);
	expect(n && strstr(big, "\"seq\":0,\"ring\":\"fast\",\"tier\":\"slow\",\"period_ms\":60000,") && strstr(big, "\"t\":[],") &&
	       strstr(big, "\"cpu.util_pm\":[],"), "live: an empty ring renders empty arrays");
}

/*@ ---------------------------------------------------------------------------------------------- W895: the `live` method's window */
static u32 render_win(char *buf, u32 cap, int ring, u32 last, u32 skip, bool fast, u32 period)
{
	struct ngd_live_out o;
	sb_init(&o.sb, buf, cap);
	o.flush = NULL;
	o.ctx = NULL;
	o.err = 0;
	ngd_live_body_win(&o, &L, ring, last, skip, fast, period);
	return sb_ok(&o.sb) ? o.sb.len : 0;
}

/* the text inside "<key>":[ … ] of a body (an id or "t"), appended to out with a ',' between pieces */
static void arr_of(const char *body, const char *key, char *out, u32 cap)
{
	char k[64];
	const char *p, *e;
	u32 l = (u32)strlen(out);
	snprintf(k, sizeof k, "\"%s\":[", key);
	p = strstr(body, k);
	if (!p) return;
	p += strlen(k);
	e = strchr(p, ']');
	if (!e || e == p) return;
	if (l && l + 1 < cap) out[l++] = ',';
	if (l + (u32)(e - p) + 1 > cap) return;
	memcpy(out + l, p, (size_t)(e - p));
	out[l + (u32)(e - p)] = 0;
}

static char wbuf[200000], ua[400000], ub[400000], uc[400000], ud[400000];

static void t_window(void)
{
	u32 last, skip, n, m;
	bool more;
	fill(305, 1500);                                  /* FAST: seq 305, 300 held (oldest 6); SLOW: seq 1500, 1440 held */
	more = ngd_live_window(&L.fast, false, 0, 64, &last, &skip);
	expect(last == 1 && skip == 0 && !more, "live: w895: no cursor = the newest sample only (rpcd's #564 rule)");
	more = ngd_live_window(&L.fast, true, 304, 64, &last, &skip);
	expect(last == 1 && skip == 0 && !more, "live: w895: since = seq - 1: the newest only (= live_now.json)");
	ngd_live_window(&L.fast, true, 305, 64, &last, &skip);
	expect(last == 1 && skip == 0, "live: w895: since = seq: the newest again (never an empty answer)");
	ngd_live_window(&L.fast, true, 0xffffffffu, 64, &last, &skip);
	expect(last == 1 && skip == 0, "live: w895: since far ahead (another daemon's numbers): the newest");
	more = ngd_live_window(&L.fast, true, 289, 64, &last, &skip);
	expect(last == 16 && skip == 0 && !more, "live: w895: since = seq - 16: the last 16 (= live_tail.json)");
	more = ngd_live_window(&L.fast, true, 0, 64, &last, &skip);
	expect(last == 64 && skip == 236 && more, "live: w895: since 0: the OLDEST 64 held (6..69), more");
	more = ngd_live_window(&L.fast, true, 100, 64, &last, &skip);
	expect(last == 64 && skip == 141 && more, "live: w895: since 100: 101..164, more");
	more = ngd_live_window(&L.fast, true, 250, 64, &last, &skip);
	expect(last == 55 && skip == 0 && !more, "live: w895: since 250: 251..305, the end");
	expect(!ngd_live_window(&L.fast, true, 0, 0, &last, &skip) && last == 0, "live: w895: page 0: nothing");
	/* skip 0 is the files' body, byte for byte */
	n = render_win(wbuf, sizeof wbuf, NGD_LIVE_RING_FAST, 16, 0, true, 1000);
	m = render(big, sizeof big, NGD_LIVE_RING_FAST, 16, true, 1000, 0);
	expect(n && n == m && !memcmp(wbuf, big, n), "live: w895: window (16, skip 0) == live_tail.json's body");
	n = render_win(wbuf, sizeof wbuf, NGD_LIVE_RING_FAST, 1, 0, true, 1000);
	m = render(big, sizeof big, NGD_LIVE_RING_FAST, 1, true, 1000, 0);
	expect(n && n == m && !memcmp(wbuf, big, n), "live: w895: window (1, skip 0) == live_now.json's body");
	n = render_win(wbuf, sizeof wbuf, NGD_LIVE_RING_FAST, 64, 236, true, 1000);
	expect(n && strstr(wbuf, "{\"seq\":69,\"ring\":\"fast\",") == wbuf && strstr(wbuf, "\"t\":[6000,") &&
	       strstr(wbuf, ",69000],\"m\":{"), "live: w895: a window's seq is its newest sample (69), t 6000..69000");
	/* paging forward from 0 by the document's own seq covers the whole ring once, in order — t and a column */
	ua[0] = ub[0] = uc[0] = ud[0] = 0;
	{
		u32 since = 0, pages = 0, seqv = 0;
		do {
			more = ngd_live_window(&L.fast, true, since, 64, &last, &skip);
			n = render_win(wbuf, sizeof wbuf, NGD_LIVE_RING_FAST, last, skip, true, 1000);
			arr_of(wbuf, "t", ua, sizeof ua);
			arr_of(wbuf, "mem.free_kb", uc, sizeof uc);
			if (sscanf(wbuf, "{\"seq\":%u", &seqv) != 1) break;
			since = seqv;
			pages++;
		} while (more && pages < 20);
		n = render(big, sizeof big, NGD_LIVE_RING_FAST, 0, true, 1000, 0);
		arr_of(big, "t", ub, sizeof ub);
		arr_of(big, "mem.free_kb", ud, sizeof ud);
		expect(pages == 5 && seqv == 305 && !strcmp(ua, ub) && !strcmp(uc, ud) && strlen(ua) > 1000,
		       "live: w895: FAST pages of 64 from since 0 = the whole ring (5 pages, t and a column equal)");
	}
	ua[0] = ub[0] = 0;
	{
		u32 since = 0, pages = 0, seqv = 0;
		do {
			more = ngd_live_window(&L.slow, true, since, 192, &last, &skip);
			render_win(wbuf, sizeof wbuf, NGD_LIVE_RING_SLOW, last, skip, false, 60000);
			arr_of(wbuf, "t", ua, sizeof ua);
			if (sscanf(wbuf, "{\"seq\":%u", &seqv) != 1) break;
			since = seqv;
			pages++;
		} while (more && pages < 20);
		render(big, sizeof big, NGD_LIVE_RING_SLOW, 0, false, 60000, 0);
		arr_of(big, "t", ub, sizeof ub);
		expect(pages == 8 && seqv == 1500 && !strcmp(ua, ub), "live: w895: SLOW pages of 192 = the whole 24 h ring (8 pages)");
	}
	/* a cut window (the reply's room: ngd_live_sys.c keeps the oldest half) is the same samples' body */
	n = render_win(wbuf, sizeof wbuf, NGD_LIVE_RING_FAST, 32, 236 + 32, true, 1000);
	expect(n && strstr(wbuf, "{\"seq\":37,") == wbuf && strstr(wbuf, "\"t\":[6000,") && strstr(wbuf, ",37000],"),
	       "live: w895: the oldest half of a page (6..37)");
	/* the heartbeat */
	fresh(trows, TN, 50000);
	ngd_live_touch(&L, 7000);
	{
		expect(ngd_live_want(&L, 7000) == NGD_LIVE_START && L.fast_on, "live: w895: a `live` call starts FAST");
		ngd_live_touch(&L, 15000);
		expect(ngd_live_want(&L, 24999) == NGD_LIVE_NONE && L.fast_on, "live: w895: a later call extends it");
		expect(ngd_live_want(&L, 25000) == NGD_LIVE_STOP, "live: w895: FAST stops 10 s after the last call");
		ngd_live_touch(&L, 0);
		expect(L.want_ms == 1u, "live: w895: a call at mono 0 still counts");
	}
}

/* the direct digit writer against known text: u64 times across 2^32 and 1e9 boundaries, s32 extremes, null */
static void t_numbers(void)
{
	static const u64 ts[] = { 0, 9, 4294967295ull, 4294967296ull, 1000000000123ull, 4294967296000000007ull,
				  18446744073709551615ull };
	static const s32 vs[] = { -2147483647, -1, 0, 7, 2147483647, NGD_LIVE_NULL, 1000000000 };
	s32 v[NGD_LIVE_MAX];
	u32 n;
	fresh(trows, 1, 0);
	for (u32 i = 0; i < 7; i++) {
		for (u32 r = 0; r < NGD_LIVE_MAX; r++) v[r] = vs[i];
		ngd_live_push(&L.fast, ts[i], v);
	}
	n = render(big, sizeof big, NGD_LIVE_RING_FAST, 0, true, 1000, 0);
	expect(n && strstr(big, "\"t\":[0,9,4294967295,4294967296,1000000000123,4294967296000000007,18446744073709551615],") != NULL,
	       "live: times rendered exactly (u32, 2^32, > 1e9 x 2^32, u64 max)");
	expect(strstr(big, "\"t.gauge\":[-2147483647,-1,0,7,2147483647,null,1000000000]},"
			      "\"peak\":{\"id\":[],\"v\":[],\"t_ms\":[],\"win_ms\":[]}}") != NULL,
	       "live: values rendered exactly (s32 extremes, null)");
}

/* ---------------------------------------------------------------------------------------------- sidecar */
/*@ (W908, D2 #658: the version-1 sidecar's writer / reader and t_bin went — a pre-r626 file is no longer read) */
/*@ r626 (W713 P7): the SLOW ring in live_slow.bin itself (version 2, mapped MAP_SHARED by the daemon) */
static u64 map2_[(NGD_LIVE_BIN2_HDR + NGD_LIVE_SLOW_CAP * (8 + 4 * NGD_LIVE_SLOW_COLS)) / 8 + 1];
static u64 probe_t;
static u32 probe_n;
void ngd_live_test_probe(const struct ngd_live_ring *R, u32 i);
void ngd_live_test_probe(const struct ngd_live_ring *R, u32 i)   /* ngd_live_push, between the values and the time */
{
	probe_t = R->t[i];
	probe_n++;
}

static void t_bin2(void)
{
	static s32 keep[NGD_LIVE_SLOW_CAP][NGD_LIVE_SLOW_COLS];
	static u64 keept[NGD_LIVE_SLOW_CAP];
	u8 *map = (u8 *)map2_;
	struct ngd_live_bin2 *h = (struct ngd_live_bin2 *)map;
	u64 *tt = (u64 *)(map + NGD_LIVE_BIN2_HDR);
	s32 v[NGD_LIVE_MAX];
	u32 len, ok = 1, seq, s, head;
	fresh(ngd_live_rows, NGD_LIVE_N, 0);
	len = ngd_live_bin2_size(&L);
	expect(len == NGD_LIVE_BIN2_HDR + 1440u * (8u + 4u * L.slow.ncol) && len <= sizeof map2_, "live2: the file's size");
	ngd_live_bin2_format(map, &L);
	expect(ngd_live_bin2_attach(&L, map, len, 1000) == 0 && L.slow.n == 0 && L.slow.t == tt, "live2: a new ring attaches empty, in the mapping");
	probe_n = 0;
	for (u32 i = 1; i <= 1500; i++) {
		for (u32 r = 0; r < NGD_LIVE_MAX; r++) v[r] = (s32)(i * 7 + r);
		ngd_live_push(&L.slow, 60000ull * i, v);
		ngd_live_bin2_commit(map, &L.slow);
		if (probe_t != NGD_LIVE_T_TORN) ok = 0;
	}
	expect(ok && probe_n == 1500, "live2: a sample's time is written LAST (the torn marker while its values are written)");
	expect(!(h->gen & 1u) && h->n == 1440 && h->seq == 1500 && h->head == L.slow.head, "live2: the header committed");
	seq = L.slow.seq;
	for (u32 k = 0; k < L.slow.n; k++) {
		s = ngd_live_slot(&L.slow, k);
		keept[k] = L.slow.t[s];
		memcpy(keep[k], L.slow.v + s * L.slow.ncol, 4u * L.slow.ncol);
	}
	fresh(ngd_live_rows, NGD_LIVE_N, 0);
	expect(ngd_live_bin2_attach(&L, map, len, 1440ull * 60000 + 59999) == -1 && L.slow.t != tt && L.slow.n == 0,
	       "live2: a sample later than uptime: not this boot");
	expect(ngd_live_bin2_attach(&L, map, len, 1500ull * 60000 + 10) == 1, "live2: attached within the same boot");
	for (u32 k = 0; k < L.slow.n; k++) {
		s = ngd_live_slot(&L.slow, k);
		if (L.slow.t[s] != keept[k] || memcmp(L.slow.v + s * L.slow.ncol, keep[k], 4u * L.slow.ncol)) ok = 0;
	}
	expect(ok && L.slow.n == 1440 && L.slow.seq == seq && L.slow_due == 1500ull * 60000 + NGD_LIVE_SLOW_MS,
	       "live2: every sample, the order, seq and the next tick kept");
	/* a push killed before its time: the oldest slot of the full ring reads torn -> dropped, the rest kept */
	head = L.slow.head;
	tt[head] = NGD_LIVE_T_TORN;
	fresh(ngd_live_rows, NGD_LIVE_N, 0);
	expect(ngd_live_bin2_attach(&L, map, len, ~0ull) == 1 && L.slow.n == 1439 && L.slow.t[ngd_live_slot(&L.slow, 0)] == keept[1],
	       "live2: a torn oldest record is dropped, the rest kept");
	/* a push completed but not committed: the oldest slot holds a sample newer than all -> dropped */
	tt[head] = 60000ull * 1501;
	fresh(ngd_live_rows, NGD_LIVE_N, 0);
	expect(ngd_live_bin2_attach(&L, map, len, ~0ull) == 1 && L.slow.n == 1439 &&
	       L.slow.t[ngd_live_slot(&L.slow, 1438)] == keept[1439], "live2: an uncommitted sample over the oldest is dropped");
	tt[head] = keept[0];
	/* a torn record anywhere else, a header being committed, another registry, another size, a bad magic: not attached */
	s = (head + 700u) % 1440u;
	tt[s] = NGD_LIVE_T_TORN;
	fresh(ngd_live_rows, NGD_LIVE_N, 0);
	expect(ngd_live_bin2_attach(&L, map, len, ~0ull) == -1, "live2: a torn record inside the ring: not attached");
	tt[s] = keept[700];
	h->gen |= 1u;
	expect(ngd_live_bin2_attach(&L, map, len, ~0ull) == -1, "live2: a header being committed: not attached");
	h->gen += 1u;
	expect(ngd_live_bin2_attach(&L, map, len, ~0ull) == 1 && L.slow.n == 1440, "live2: the restored file attaches again");
	fresh(trows, TN, 0);
	expect(ngd_live_bin2_attach(&L, map, ngd_live_bin2_size(&L), ~0ull) == -1, "live2: another registry: not attached");
	fresh(ngd_live_rows, NGD_LIVE_N, 0);
	expect(ngd_live_bin2_attach(&L, map, len - 4, ~0ull) == -1, "live2: another size: not attached");
	h->magic ^= 1u;
	expect(ngd_live_bin2_attach(&L, map, len, ~0ull) == -1, "live2: a bad magic: not attached");
	h->magic ^= 1u;
}

/* ---------------------------------------------------------------------------------------------- parsers */
static void t_parsers(void)
{
	static const char stat[] =
		"cpu  100 5 50 800 45 0 0 0 0 0\ncpu0 100 5 50 800 45 0 0 0 0 0\n"
		"intr 123456 0 0 17 0 0\nctxt 987654\nbtime 1\nprocesses 55\n";
	u64 a, b;
	s64 v;
	char buf[128];
	expect(ngd_live_stat_cpu_line(stat, sizeof stat - 1, "cpu", &a, &b) && b == 1000 && a == 155,
	       "live: /proc/stat cpu: total 1000, busy 155 (idle + iowait idle)");
	expect(ngd_live_stat_u64(stat, sizeof stat - 1, "ctxt", &a) && a == 987654, "live: /proc/stat ctxt");
	expect(ngd_live_stat_u64(stat, sizeof stat - 1, "intr", &a) && a == 123456, "live: /proc/stat intr total");
	expect(!ngd_live_stat_u64(stat, sizeof stat - 1, "softirq", &a), "live: /proc/stat absent key");
	expect(ngd_live_stat_cpu_line("cpu  1 2 3 4\n", 13, "cpu", &a, &b) && b == 10 && a == 6, "live: old 4-field cpu line");
	expect(!ngd_live_stat_cpu_line("cpu  1 2 x\n", 11, "cpu", &a, &b), "live: garbage cpu line refused");
	{	/* per CPU: cpu0 / cpu1 by name; the aggregate "cpu" line is not mistaken for either, nor cpu1 for cpu10 */ /*@ #535 */
		static const char smp[] = "cpu  300 0 100 1500 100 0 0 0\ncpu0 250 0 80 600 70 0 0 0\ncpu1 50 0 20 900 30 0 0 0\n"
					  "cpu10 9 9 9 9 9 0 0 0\nintr 1\n";
		expect(ngd_live_stat_cpu_line(smp, sizeof smp - 1, "cpu0", &a, &b) && b == 1000 && a == 330,
		       "live: #535 cpu0 line: total 1000, busy 330");
		expect(ngd_live_stat_cpu_line(smp, sizeof smp - 1, "cpu1", &a, &b) && b == 1000 && a == 70,
		       "live: #535 cpu1 line: total 1000, busy 70 (not cpu10's)");
		expect(ngd_live_stat_cpu_line(smp, sizeof smp - 1, "cpu", &a, &b) && b == 2000 && a == 400,
		       "live: #535 the aggregate line by name");
		expect(!ngd_live_stat_cpu_line(stat, sizeof stat - 1, "cpu1", &a, &b),
		       "live: #535 a CPU the kernel does not have reads false (null)");
	}
	expect(ngd_live_load1("0.52 0.40 0.33 1/55 123\n", 24, &v) && v == 52, "live: loadavg 0.52 -> 52");
	expect(ngd_live_load1("12.5 0 0\n", 9, &v) && v == 1250, "live: loadavg 12.5 -> 1250");
	expect(!ngd_live_load1("abc\n", 4, &v), "live: loadavg garbage");
	static const char mem[] = "MemTotal:          61440 kB\nMemFree:           10240 kB\nMemAvailable:      30000 kB\n"
				  "Cached:             9000 kB\nShmem:               512 kB\n";
	expect(ngd_live_meminfo(mem, sizeof mem - 1, "MemAvailable", &v) && v == 30000, "live: meminfo MemAvailable");
	expect(ngd_live_meminfo(mem, sizeof mem - 1, "Shmem", &v) && v == 512, "live: meminfo Shmem");
	expect(!ngd_live_meminfo(mem, sizeof mem - 1, "Mem", &v), "live: meminfo key must match whole");
	expect(ngd_live_int_file("37\n", 3, &v) && v == 37, "live: conntrack count");
	expect(!ngd_live_int_file("37x\n", 4, &v), "live: conntrack garbage");
	static const char cpu[] = "system type\t\t: SoC Lantiq FALC-ON\ncpu model\t\t: MIPS 34Kc V5.6  \nBogoMIPS\t\t: 265.42\n";
	expect(ngd_live_cpuinfo(cpu, sizeof cpu - 1, "cpu model", buf, sizeof buf) && str_eq(buf, "MIPS 34Kc V5.6"),
	       "live: cpuinfo cpu model trimmed");
	expect(ngd_live_cpuinfo(cpu, sizeof cpu - 1, "BogoMIPS", buf, sizeof buf) && ngd_live_dec100(buf, &v) && v == 26542,
	       "live: BogoMIPS x 100");
	/* the `cli` field parser on canned replies */
	expect(ngd_live_cli_field("errorcode=0 value=-42 other=7", "value", &v) && v == -42, "live: cli field= signed");
	expect(ngd_live_cli_field("errorcode=0 xvalue=1 value=5", "value", &v) && v == 5, "live: cli field= not a suffix match");
	expect(ngd_live_cli_field("errorcode=0, value=0x1f;", "value", &v) && v == 31, "live: cli field= hex, ',' ';' separators");
	expect(!ngd_live_cli_field("errorcode=0 value=12abc", "value", &v), "live: cli field= with trailing garbage refused");
	expect(!ngd_live_cli_field("errorcode=0 value=", "value", &v), "live: cli field= empty refused");
	expect(!ngd_live_cli_field("errorcode=0 values=3", "value", &v), "live: cli field= prefix is not the field");
	expect(!ngd_live_cli_field("errorcode=-1", "value", &v), "live: cli field absent");
	expect(ngd_live_cli_field("value=9223372036854775807", "value", &v) && v == 0x7fffffffffffffffll,
	       "live: cli field= s64 max");
	expect(!ngd_live_cli_field("value=9223372036854775808", "value", &v), "live: cli field= overflow refused");
}

static void t_cli_cmd(void)
{
	char b[96];
	struct ngd_live_cli c = { NGD_LIVE_DEV_ONU, 2, 1, 0, "lantcg", { 3, 0, 0, 0 }, "rx" };
	expect(ngd_live_cli_cmd(&c, b, sizeof b) == 10 && str_eq(b, "lantcg 3 0"), "live: cli command, reset mask 0");
	c.args[1] = 1;
	expect(ngd_live_cli_cmd(&c, b, sizeof b) < 0, "live: a non-zero reset mask is refused");
	c.args[1] = 0xffffffffu;
	expect(ngd_live_cli_cmd(&c, b, sizeof b) < 0, "live: an all-ones reset mask is refused");
	c.args[1] = 0;
	c.verb = "lantcg; true";
	expect(ngd_live_cli_cmd(&c, b, sizeof b) < 0, "live: a verb with other characters is refused");
	c.verb = "lantcg";
	c.reset_arg = 2;
	expect(ngd_live_cli_cmd(&c, b, sizeof b) < 0, "live: a reset index past the arguments is refused");
	c.reset_arg = -1;
	c.nargs = 0;
	expect(ngd_live_cli_cmd(&c, b, sizeof b) == 6 && str_eq(b, "lantcg"), "live: a verb without arguments");
	c.nargs = 5;
	expect(ngd_live_cli_cmd(&c, b, sizeof b) < 0, "live: more than 4 arguments refused");
	c.nargs = 0;
	c.verb = "gtcag";
	expect(ngd_live_cli_cmd(&c, b, sizeof b) < 0, "live: a never-list verb is refused by the command builder");
}

/*@ DESIGN §15 "Allowed" (census classes NONE / IND / MBX; gtcsg ours only, B27). TEST DATA: every command the sampler can send
 * must be on it — the command tables are fixed at build time, so this check over them is the whole of it; the product never
 * consults the list (its run-time guard is the never-list, ngd_live_verb_forbidden in ngd_live_cli_cmd) */
static const char *const allowed_verbs[] = {
	"lanpsg", "gtctcg", "lantcg", "gpegtcg", "gpeigsg", "gpetgsg", "gtcrg", "psmfsg", "scesg", "gpesg", "bosaasg", "bosasg",
	"dcdcasg", "callag", "gtcsg", "gpe_sce_counter_get", "opticvg", "vig",
};

static bool verb_allowed(const char *verb)
{
	if (ngd_live_verb_forbidden(verb)) return false;
	for (u32 i = 0; i < ARRAY_LEN(allowed_verbs); i++)
		if (str_eq(verb, allowed_verbs[i])) return true;
	return false;
}

/* every CLI command the sampler can send: the registry's (each row's, derived) and the inventory's (ngd_live_sys.c sends them
 * at every SLOW tick: the commands ngd_live.h exports for it) */
static u32 sampler_cli(const struct ngd_live_cli **out, u32 cap)
{
	u32 n = 0;
	for (u32 r = 0; r < NGD_LIVE_N; r++)
		if (ngd_live_rows[r].cli && n < cap) out[n++] = ngd_live_rows[r].cli;
	const struct ngd_live_cli *inv[] = { &ngd_live_cli_scesg, &ngd_live_cli_gtcsg, &ngd_live_cli_gpesg, &ngd_live_cli_opticvg,
					     &ngd_live_cli_sce_discard };
	for (u32 i = 0; i < ARRAY_LEN(inv) && n < cap; i++) out[n++] = inv[i];
	for (u32 i = 0; i < NGD_LIVE_GEMS && n < cap; i++) out[n++] = &ngd_live_cli_gpegtcg[i];
	return n;
}

/*@ DESIGN §15: every verb the sampler can send is on the allowed list and none on the never-list; no reset mask anywhere */
static void t_gate(void)
{
	static const char *const never[] = { "gtcag", "gtc_counter_get", "gpegcg", "lan_counter_get", "psm_counter_get",
		"gpe_bridge_counter_get", "gtctcr", "lanplsg", "calmr1490g", "gtccg", "gtcpg", "wolcg", "onurg",
		"gtc_counter_reset", "lan_counter_reset", "cal_mpd_gain_find" };
	static const struct ngd_live_cli *all[NGD_LIVE_N + 5 + NGD_LIVE_GEMS];
	u32 bad = 0, n_all = sampler_cli(all, ARRAY_LEN(all)), rows_cli = 0;
	char b[96];
	for (u32 i = 0; i < ARRAY_LEN(never); i++) bad += !ngd_live_verb_forbidden(never[i]);
	expect(bad == 0, "live: gate: every never-list verb is recognised as forbidden");
	expect(!ngd_live_verb_forbidden("lantcg") && verb_allowed("gtcsg") && !verb_allowed("gtcag") &&
	       !verb_allowed("gpeeqsg"), "live: gate: the allowed list is a list, not a pattern");
	bad = 0;
	for (u32 i = 0; i < n_all; i++) {
		const struct ngd_live_cli *c = all[i];
		if (!verb_allowed(c->verb) || ngd_live_verb_forbidden(c->verb) || ngd_live_cli_cmd(c, b, sizeof b) < 0)
			bad++;
		if (c->reset_arg >= 0) bad++;                    /* no command of the sampler takes a reset mask at all */
	}
	expect(bad == 0, "live: gate: every command of the sampler is allowed, builds, and has no reset mask");
	for (u32 r = 0; r < NGD_LIVE_N; r++) rows_cli += ngd_live_rows[r].cli != NULL;
	expect(rows_cli > 0 && n_all == rows_cli + 5 + NGD_LIVE_GEMS, "live: gate: the checked list holds every registry command and "
	       "the inventory's");
	/* the registry: unique ids, the SLOW columns fit */
	bad = 0;
	for (u32 r = 0; r < NGD_LIVE_N; r++)
		for (u32 q = r + 1; q < NGD_LIVE_N; q++) bad += str_eq(ngd_live_rows[r].id, ngd_live_rows[q].id);
	u32 ks = 0;
	for (u32 r = 0; r < NGD_LIVE_N; r++) ks += (ngd_live_rows[r].fl & NGD_LIVE_F_SLOW) != 0;
	expect(bad == 0 && ks <= NGD_LIVE_SLOW_COLS, "live: registry ids unique, the SLOW set fits its columns");
}

/* MID / SLOW rows carry their last value between reads; FAST rows do not */
static void t_carry(void)
{
	struct ngd_live_raw r;
	s32 v[NGD_LIVE_MAX];
	fresh(trows, TN, 0);
	raw_set(&r, 1000, 5, 0, 0, 0, 0, 1);
	r.ok[TMID] = r.ok[TSLG] = 1;
	r.a[TMID] = 100;
	r.a[TSLG] = 42;
	ngd_live_compute(&L, &r, v);
	raw_set(&r, 6000, 5, 0, 0, 0, 0, 1);
	r.ok[TMID] = 1;
	r.a[TMID] = 600;                                     /* 500 in 5 s */
	ngd_live_compute(&L, &r, v);
	expect(v[TMID] == 100 && v[TSLG] == 42, "live: a MID rate over its own 5 s, a SLOW row carried");
	raw_set(&r, 7000, 5, 0, 0, 0, 0, 1);
	r.ok[TG] = 0;
	ngd_live_compute(&L, &r, v);
	expect(v[TMID] == 100 && v[TSLG] == 42 && v[TG] == NGD_LIVE_NULL, "live: between reads MID/SLOW carry, FAST is null");
	s32 s[NGD_LIVE_MAX];
	ngd_live_acc_take(&L, s);
	expect(s[TMID] == 100 && s[TSLG] == 42, "live: a carried value is not fed twice into the SLOW aggregate");
	expect(ngd_live_due_row(&trows[TMID], 1u << NGD_LIVE_PER_MID) && !ngd_live_due_row(&trows[TMID], 1u << NGD_LIVE_PER_FAST),
	       "live: due mask by the row's period");
}

static void be32w(u8 *p, u32 v) { p[0] = (u8)(v >> 24); p[1] = (u8)(v >> 16); p[2] = (u8)(v >> 8); p[3] = (u8)v; }
static void be16w(u8 *p, u32 v) { p[0] = (u8)(v >> 8); p[1] = (u8)v; }

/* the typed getters' decoders against hand-built driver structs (sfp_daemon.c ddm_measure's formulas) */
static void t_decoders(void)
{
	u8 rx[32] = { 0 }, tx[24] = { 0 }, k[2], vc[4] = { 0 };
	s64 v;
	be32w(rx + 4, 131072u);                             /* 2^17 raw = 1 mW = 10^6 nW */
	be32w(rx + 16, 1);
	expect(ngd_live_bosa_rx(rx, NGD_OP_RX_NW, &v) && v == 1000000, "live: rx power 2^17 raw = 1 mW = 10^6 nW");
	expect(ngd_live_bosa_rx(rx, NGD_OP_LOS, &v) && v == 1 && ngd_live_bosa_rx(rx, NGD_OP_LOL, &v) && v == 0,
	       "live: los / lol from their words");
	be32w(rx + 4, 1024u);                               /* -21 dBm-ish: 7.8 uW */
	expect(ngd_live_bosa_rx(rx, NGD_OP_RX_NW, &v) && v == 7813, "live: rx power 1024 raw = 7813 nW (rounded)");
	be32w(tx, 1);
	be16w(tx + 4, 12 * 256 + 128);                      /* bias 12.5 mA */
	be16w(tx + 6, 30 * 256);                            /* mod 30 mA */
	be16w(tx + 12, 8 * 256);                            /* threshold 8 mA */
	be16w(tx + 14, 64 * 20);                            /* slope 0.020 mW/mA x 1000 => 20 x 64 */
	expect(ngd_live_bosa_tx(tx, NGD_OP_BIAS, &v) && v == 12500 && ngd_live_bosa_tx(tx, NGD_OP_MOD, &v) && v == 30000,
	       "live: bias / mod in uA");
	/* 20 x (12.5 + 15 - 8) = 390 uW? slope/64 = 20 mW/A units of the SFF formula: 20 x 19.5 = 390 -> nW 390000 */
	expect(ngd_live_bosa_tx(tx, NGD_OP_TX_NW, &v) && v == 390000, "live: TX power by the SFF formula (390 uW)");
	expect(ngd_live_bosa_tx(tx, NGD_OP_TX_ON, &v) && v == 1, "live: tx_on");
	be32w(tx, 0);
	expect(!ngd_live_bosa_tx(tx, NGD_OP_TX_NW, &v) && ngd_live_bosa_tx(tx, NGD_OP_TX_ON, &v) && v == 0,
	       "live: TX power null while tx_enable = 0");
	be16w(k, 318);
	expect(ngd_live_kelvin_c100(k) == 4485, "live: 318 K = 44.85 °C");
	be16w(vc + 2, 54067);                               /* 3.3 V x 2^14 */
	expect(ngd_live_vcc_mv(vc) == 3300, "live: supply 3300 mV");
}

static void t_sources(void)
{
	static const char irq[] = "           CPU0       \n  7:     121964      MIPS   7  timer\n 83:          5       icu  83  fsqm\n"
				  "147:          9       icu 147  fsqm_err\n101:   4294967295       icu 101  gtc_ds\n";
	static const char pe[] = "samples=4096\nwindow_ticks=200000\ntctrl0=0x00000777\npe0_vm0=1024\npe0_vm1=0\npe0_vm2=2048\n"
				 "pe1_vm0=409\niqt4_0=7\niqt4_8=4294967295\nfsqm_free=18426\n";
	struct ngd_live_pe P;
	u64 x;
	s64 v;
	char s[80];
	expect(ngd_live_irq(irq, sizeof irq - 1, "fsqm", &x) && x == 5, "live: irq by its name (fsqm, not fsqm_err)");
	expect(ngd_live_irq(irq, sizeof irq - 1, "timer", &x) && x == 121964 &&
	       ngd_live_irq(irq, sizeof irq - 1, "gtc_ds", &x) && x == 4294967295u, "live: irq timer, a 32-bit count");
	expect(!ngd_live_irq(irq, sizeof irq - 1, "tmu", &x), "live: an absent irq is null");
	{	/* the SMP kernel prints a count per CPU — the row's total is their sum */ /*@ #535 */
		static const char smp[] = "           CPU0       CPU1       \n  7:      19458      19402      MIPS   7  timer\n"
					  " 10:          1          0  gpio_mux   7  sfp_i2c_sda\n 84:        445          0       icu  84  tmu\n";
		expect(ngd_live_irq(smp, sizeof smp - 1, "timer", &x) && x == 38860, "live: irq on SMP, the CPUs' counts summed");
		expect(ngd_live_irq(smp, sizeof smp - 1, "tmu", &x) && x == 445 &&
		       ngd_live_irq(smp, sizeof smp - 1, "sfp_i2c_sda", &x) && x == 1, "live: irq on SMP, a CPU0-only line");
	}
	ngd_live_pe_parse(pe, sizeof pe - 1, &P);
	expect(ngd_live_pe_value(&P, NGD_OP_PE_BUSY_P, "0", &v) && v == 500, "live: PE 0 busy = its busiest VM (2048/4096)");
	expect(ngd_live_pe_value(&P, NGD_OP_PE_BUSY_P, "1", &v) && v == 100, "live: PE 1 busy 409/4096 = 100 per mille");
	expect(!ngd_live_pe_value(&P, NGD_OP_PE_BUSY_P, "2", &v), "live: a PE without a VM line is null");
	expect(ngd_live_pe_value(&P, NGD_OP_PE_BUSY, NULL, &v) && v == 300,
	       "live: all PEs busy = the mean over the RUNNING PEs of each PE's busiest VM ((500+100)/2)");
	{	/* six PEs (num_pe 6) — PEs 4 and 5 have their own rows and count in the mean; 4 PEs: they are null */ /*@ TASKS #540 */
		static const char pe6[] = "samples=4096\npe0_vm0=4096\npe1_vm0=0\npe2_vm0=2048\npe3_vm0=0\npe4_vm0=1024\n"
					  "pe4_vm2=3072\npe5_vm1=409\n";
		struct ngd_live_pe Q;
		s64 a, b, c;
		ngd_live_pe_parse(pe6, sizeof pe6 - 1, &Q);
		expect(ngd_live_pe_value(&Q, NGD_OP_PE_BUSY_P, "4", &a) && a == 750 && ngd_live_pe_value(&Q, NGD_OP_PE_BUSY_P, "5", &b) &&
		       b == 100 && ngd_live_pe_value(&Q, NGD_OP_PE_BUSY, NULL, &c) && c == 392,
		       "live: 6 PEs: pe.4 = 750, pe.5 = 100, the mean (1000+0+500+0+750+100)/6 = 392");
		expect(!ngd_live_pe_value(&P, NGD_OP_PE_BUSY_P, "4", &a) && !ngd_live_pe_value(&P, NGD_OP_PE_BUSY_P, "5", &a),
		       "live: PEs 4 and 5 not running (no VM line): null");
		u32 n4 = 0;
		for (u32 r = 0; r < NGD_LIVE_N; r++)
			if (ngd_live_rows[r].op == NGD_OP_PE_BUSY_P && ngd_live_rows[r].src == NGD_LS_PE) n4++;
		expect(n4 == NGD_LIVE_PES, "live: one pe.<p>.busy_pm row per PE (6)");
	}
	expect(ngd_live_pe_value(&P, NGD_OP_PE_FREE, NULL, &v) && v == 18426 &&
	       ngd_live_pe_value(&P, NGD_OP_PE_VIEW_US, NULL, &v) && v == 1000, "live: pool free, view 1 ms at 200 MHz");
	expect(ngd_live_pe_value(&P, NGD_OP_PE_IQT, "8", &v) && v == 4294967295ll && !ngd_live_pe_value(&P, NGD_OP_PE_IQT, "3", &v),
	       "live: iqt4 present / absent");
	ngd_live_pe_parse("samples=0\n", 10, &P);
	expect(!ngd_live_pe_value(&P, NGD_OP_PE_BUSY, NULL, &v) && !ngd_live_pe_value(&P, NGD_OP_PE_FREE, NULL, &v),
	       "live: an inactive PE complex: nulls");
	expect(ngd_live_cli_sum("errorcode=0 fpcr=9216 gocc=0 gpdc=\"1 2 3 0x10\" qfill=\"0x0\"", "gpdc", &v) && v == 22,
	       "live: a quoted list summed");
	expect(!ngd_live_cli_sum("errorcode=0 gpdc=\"1 x\"", "gpdc", &v) && !ngd_live_cli_sum("gpdc=5", "gpdc", &v),
	       "live: a malformed list is null");
	expect(ngd_live_cli_str("errorcode=0 version=\"7.5.1\x01\" device_type=\"x\"", "version", s, sizeof s) &&
	       str_eq(s, "7.5.1?"), "live: a quoted string, non-printables replaced");
	expect(ngd_live_sce_health("errorcode=0 tstat0=0 terr=0 tctrl0=1911 tdebug0=4 bctrl0=0 bstat0=1 bdis0=0", &v) && v == 6,
	       "live: PE health bits (bstat0, tdebug0)");
}

static void t_inv(void)
{
	static const char cl[] = "console=ttyLTQ0,115200 goi_config=ABCDEF nPassword=3030 ethaddr=02:00:5e:00:00:01 "
				 "blob=0123456789abcdef0123 mem=63M loid_x key=1\n";
	char out[512], sec[512], b[1024];
	strbuf sb;
	struct ngd_live_inv inv;
	ngd_live_cmdline_clean(cl, sizeof cl - 1, out, sizeof out, sec, sizeof sec);
	expect(str_eq(out, "console=ttyLTQ0,115200 goi_config=* nPassword=* ethaddr=02:00:5e:00:00:01 blob=* mem=63M "
			     "loid_x* key=*"), "live: cmdline credential-like values replaced, the MAC kept (personal)");
	expect(str_eq(sec, "goi_config=ABCDEF nPassword=3030 blob=0123456789abcdef0123 loid_x key=1"),
	       "live: cmdline_credentials holds exactly the replaced tokens, as they are (TASKS #521)");
	{
		static const char c2[] = "wan_hw=02-00-5E-00-00-02 MAC=02:00:5e:00:00:03 note=abcdefghijklmnopq ip=192.168.1.1";
		ngd_live_cmdline_clean(c2, sizeof c2 - 1, out, sizeof out, sec, sizeof sec);
		expect(str_eq(out, "wan_hw=02-00-5E-00-00-02 MAC=02:00:5e:00:00:03 note=abcdefghijklmnopq ip=192.168.1.1") &&
		       sec[0] == 0, "live: cmdline MACs and a 17-char non-MAC kept, nothing secret");
	}
	ngd_live_cmdline_clean(cl, sizeof cl - 1, out, 30, sec, 20);
	expect(str_eq(out, "console=ttyLTQ0,115200") && str_eq(sec, "goi_config=ABCDEF"),
	       "live: cmdline (and cmdline_credentials) cut at a whole token");
	ngd_live_cmdline_clean(cl, sizeof cl - 1, out, sizeof out, NULL, 0);
	expect(str_eq(out, "console=ttyLTQ0,115200 goi_config=* nPassword=* ethaddr=02:00:5e:00:00:01 blob=* mem=63M "
			     "loid_x* key=*"), "live: cmdline without a secret buffer");
	memset(&inv, 0, sizeof inv);
	inv.mem_total_kb = -1;
	inv.onu_id = inv.pe_count = inv.pe_vms = inv.pool_segments = -1;
	inv.ds_fec = inv.us_fec = inv.response_time = -1;
	inv.bogomips_x100 = 26542;
	inv.start_uptime_s = 12;
	strlcpy(inv.kernel, "6.12.94", sizeof inv.kernel);
	sb_init(&sb, b, sizeof b);
	ngd_live_inv_body(&sb, &inv, 4);
	expect(str_eq(b, "{\"inv_seq\":4,\"kernel\":\"6.12.94\",\"cmdline\":null,\"cmdline_credentials\":null,\"start_uptime_s\":12,\"mem_total_kb\":null,"
			   "\"cpu_model\":null,\"bogomips_x100\":26542,\"onu_version\":null,\"pe_fw_version\":null,\"cop_versions\":null,"
			   "\"optic_version\":null,\"onu_id\":null,\"ds_fec\":null,\"us_fec\":null,\"response_time\":null,"
			   "\"pe_count\":null,\"pe_vms\":null,\"pool_segments\":null,"
			   "\"gem_in_use\":[]}"),
	       "live: inventory body, unknowns null");
	/* GTC FEC-enable (rendered bool) + ONU response time, from the single gtcsg reply */ /*@ #559 */
	inv.ds_fec = 1;
	inv.us_fec = 0;
	inv.response_time = 34989;
	sb_init(&sb, b, sizeof b);
	ngd_live_inv_body(&sb, &inv, 4);
	expect(strstr(b, "\"onu_id\":null,\"ds_fec\":true,\"us_fec\":false,\"response_time\":34989,\"pe_count\":null") != NULL,
	       "live: inventory GTC fec flags render as bool, response_time as int (#559)");
	inv.gem_in_use = 0x81u;
	sb_init(&sb, b, sizeof b);
	ngd_live_inv_body(&sb, &inv, 4);
	expect(strstr(b, ",\"gem_in_use\":[0,7]}") != NULL, "live: inventory gem_in_use lists the indices in use");
}

/*@ DESIGN §17.2 (phase 5): the 16 per-GEM rows (+ TASKS #672 F8's 16, gem.8-15: not in the 24 h ring), their source, their gate */
static void t_gem(void)
{
	bool used = false;
	u32 n = 0, bad = 0;
	char want[24];
	expect(ngd_live_gem_used("errorcode=0 val=1 rx_frames=0 rx_bytes=0 tx_frames=3 tx_bytes=192 ", &used) && used &&
	       ngd_live_gem_used("errorcode=0 val=2 rx_frames=0 rx_bytes=0 tx_frames=0 tx_bytes=0 ", &used) && !used,
	       "live: gem: in use = a frame counted either way");
	expect(!ngd_live_gem_used("errorcode=-5 val=300 rx_frames=9 rx_bytes=9 tx_frames=9 tx_bytes=9 ", &used) &&
	       !ngd_live_gem_used("errorcode=0 val=1 rx_bytes=0 tx_frames=3 ", &used), "live: gem: an error or a short reply is not in use");
	for (u32 r = 0; r < NGD_LIVE_N; r++) {
		const struct ngd_live_row *w = &ngd_live_rows[r];
		if (!(w->fl & NGD_LIVE_F_GEM)) continue;
		u32 i = n / 2u;
		snprintf(want, sizeof want, "gem.%u.%s_kbps", i, n % 2u ? "tx" : "rx");
		bad += !str_eq(w->id, want) || w->cli != &ngd_live_cli_gpegtcg[i] || w->cli->args[0] != i || !str_eq(w->cli->verb, "gpegtcg")
		       || w->kind != NGD_LK_RATE || w->width != NGD_LIVE_W64 || w->per != NGD_LIVE_PER_FAST ||
		       !(w->fl & NGD_LIVE_F_SLOW) != (i >= 8u) ||
		       w->mul != 8u || w->div != 1000u || !str_eq(w->key, n % 2u ? "tx_bytes" : "rx_bytes");
		bad += ngd_live_row_gem_ok(w, 0) || !ngd_live_row_gem_ok(w, 1u << i) || ngd_live_row_gem_ok(w, ~(1u << i));
		n++;
	}
	expect(n == 32 && bad == 0, "live: gem: 32 rows gem.0..15.rx/tx_kbps, gpegtcg <i>, 64-bit kbit/s, FAST (0-7 also kept 24 h), "
	       "gated by their index");
	expect(ngd_live_row_gem_ok(&ngd_live_rows[0], 0), "live: gem: the gate passes every other row");
}

/*@ ---------------------------------------------------------------------------------------------- W629: GEM peaks */
static u32 row_of(const char *id)
{
	for (u32 r = 0; r < NGD_LIVE_N; r++)
		if (str_eq(ngd_live_rows[r].id, id)) return r;
	return 0xffffffffu;
}

static u8 peakbuf[NGD_LIVE_PEAK_HDR + 16u * NGD_LIVE_MAX];
static u32 peak_render(void)
{
	struct ngd_live_out o;
	sb_init(&o.sb, (char *)peakbuf, sizeof peakbuf);
	o.flush = NULL;
	o.ctx = NULL;
	o.err = 0;
	ngd_live_peak_write(&o, &L);
	return sb_ok(&o.sb) ? o.sb.len : 0;
}

static void t_peak(void)
{
	static char a[4096], b[4096];
	u32 tx = row_of("gem.1.tx_kbps"), rx = row_of("gem.1.rx_kbps"), uni = row_of("uni.tx_kbps"), np = 0, bad = 0, n;
	struct ngd_live_raw r;
	s32 v[NGD_LIVE_MAX];
	struct { u64 t, bytes; bool changed; } seq[] = {
		{ 1000, 0, false },                       /* first read: no rate */
		{ 2000, 125000, true },                   /* 125000 B x 8 / 1000 in 1 s = 1000 kbit/s: the first peak */
		{ 2200, 1125000, false },                 /* 40000 kbit/s over 200 ms: below NGD_LIVE_PEAK_MIN_WIN_MS, never a peak */
		{ 3200, 1125000, false },                 /* 0 */
		{ 4200, 1375000, true },                  /* 2000 kbit/s: the new peak */
		{ 5200, 1475000, false },                 /* 800: below the peak */
		{ 6200, 5, false },                       /* a counter reset: null, no peak */
	};
	for (u32 i = 0; i < NGD_LIVE_N; i++) {
		const struct ngd_live_row *w = &ngd_live_rows[i];
		if (!(w->fl & NGD_LIVE_F_PEAK)) continue;
		np++;
		bad += !(w->fl & NGD_LIVE_F_GEM) || w->kind != NGD_LK_RATE;
	}
	expect(np == 33 && bad == 1, "live: peak: exactly the 32 per-GEM rate rows + pon.us_grant_kbps keep a peak");
	{
		u32 g = row_of("pon.us_grant_kbps");
		expect(g < NGD_LIVE_N && (ngd_live_rows[g].fl & NGD_LIVE_F_PEAK) && !(ngd_live_rows[g].fl & NGD_LIVE_F_GEM) &&
		       ngd_live_rows[g].kind == NGD_LK_RATE && ngd_live_rows[g].per == NGD_LIVE_PER_FAST,
		       "live: peak: pon.us_grant_kbps is the 17th (W638: the OLT's upload ceiling, read every 1 s)");
	}
	bad = 0;
	expect(tx < NGD_LIVE_N && rx < NGD_LIVE_N && uni < NGD_LIVE_N, "live: peak: test rows found");
	fresh(ngd_live_rows, NGD_LIVE_N, 0);
	for (u32 i = 0; i < ARRAY_LEN(seq); i++) {
		memset(&r, 0, sizeof r);
		r.t_ms = seq[i].t;
		r.a[tx] = r.a[uni] = seq[i].bytes;
		r.ok[tx] = r.ok[uni] = 1;
		ngd_live_compute(&L, &r, v);
		bad += L.peak_changed != seq[i].changed; if (L.peak_changed != seq[i].changed) SAY("DBG i=%u changed=%d\n", i, L.peak_changed);
	}
	expect(bad == 0, "live: peak: peak_changed exactly when a new high (>= 500 ms window) arrives");
	expect(L.peak_have[tx] && L.peak_v[tx] == 2000 && L.peak_t[tx] == 4200 && L.peak_win[tx] == 1000,
	       "live: peak: the highest 1 s rate, its end time and window (the 200 ms spike ignored, the reset ignored)");
	expect(!L.peak_have[rx] && !L.peak_have[uni], "live: peak: an unread row and a non-peak row hold none");
	n = render(a, sizeof a, NGD_LIVE_RING_FAST, 1, true, 1000, 0);
	expect(n && strstr(a, "]},\"peak\":{\"id\":[\"gem.1.tx_kbps\"],\"v\":[2000],\"t_ms\":[4200],\"win_ms\":[1000]}}") != NULL,
	       "live: peak: rendered columnar after m, only the rows that hold one");
	/* a second row: registry order, both columns */
	memset(&r, 0, sizeof r);
	r.t_ms = 7200;
	r.a[rx] = 0;
	r.ok[rx] = 1;
	ngd_live_compute(&L, &r, v);
	r.t_ms = 8700;
	r.a[rx] = 1875000;                            /* 1875000 x 8 / 1500 ms = 10000 kbit/s */
	ngd_live_compute(&L, &r, v);
	n = render(a, sizeof a, NGD_LIVE_RING_FAST, 1, true, 1000, 0);
	expect(n && strstr(a, "\"peak\":{\"id\":[\"gem.1.rx_kbps\",\"gem.1.tx_kbps\"],\"v\":[10000,2000],"
				 "\"t_ms\":[8700,4200],\"win_ms\":[1500,1000]}}") != NULL, "live: peak: two rows in registry order");
	/* the restart memory */
	n = peak_render();
	expect(n == NGD_LIVE_PEAK_HDR + 33u * 16u, "live: peak: sidecar = header + 33 records");
	fresh(ngd_live_rows, NGD_LIVE_N, 0);
	expect(!ngd_live_peak_restore(&L, peakbuf, n, 8699) && !L.peak_have[rx], "live: peak: a stamp later than uptime: not this boot");
	expect(!ngd_live_peak_restore(&L, peakbuf, n - 1, ~0ull), "live: peak: a truncated sidecar is not restored");
	expect(ngd_live_peak_restore(&L, peakbuf, n, 9000), "live: peak: restored within the same boot");
	render(b, sizeof b, NGD_LIVE_RING_FAST, 0, true, 1000, 0);
	expect(strstr(b, "\"peak\":{\"id\":[\"gem.1.rx_kbps\",\"gem.1.tx_kbps\"],\"v\":[10000,2000],"
				 "\"t_ms\":[8700,4200],\"win_ms\":[1500,1000]}}") != NULL, "live: peak: the restored peaks render the same");
	peakbuf[0] ^= 1;
	fresh(ngd_live_rows, NGD_LIVE_N, 0);
	expect(!ngd_live_peak_restore(&L, peakbuf, n, ~0ull) && !L.peak_have[tx], "live: peak: a bad magic is not restored");
	peakbuf[0] ^= 1;
	/* the wake: peak-only reads only while FAST is off and a GEM index is in use */
	fresh(ngd_live_rows, NGD_LIVE_N, 0);
	L.peak_due = 1000;
	expect(ngd_live_due(&L) == NGD_LIVE_SLOW_MS, "live: peak: no GEM in use: no peak wake");
	L.peak_watch = true;
	expect(ngd_live_due(&L) == 1000, "live: peak: a GEM in use, FAST off: the peak wake");
	L.fast_on = true;
	L.fast_due = 5000;
	L.want_ms = 1;
	expect(ngd_live_due(&L) == 5000, "live: peak: FAST on: the FAST samples read the peaks, no extra wake");
}

/* ---------------------------------------------------------------------------------------------- the golden fixtures */
#if !defined(__mips__)
static void sh_golden(void);   /* below t_shaper: its fake GPE */
static void tcg_golden(void);  /*@ below t_tcg: W653 §6.1's example */
static void gtot_golden(void); /*@ below t_gtot: W1184's totals after two reads */

static int emit(const char *dir)
{
	static char doc[1200000], path[512];
	struct ngd_live_inv inv;
	strbuf sb;
	struct ngd_live_out o;
	FILE *f;
	struct { const char *name; int ring; u32 last; bool fast; u32 period; } d[] = {
		{ "live.json", NGD_LIVE_RING_FAST, NGD_LIVE_TAIL, true, 1000 },
		{ "live_fast.json", NGD_LIVE_RING_FAST, 0, true, 1000 },
		{ "live_slow.json", NGD_LIVE_RING_SLOW, 0, false, 60000 },
	};
	fill(305, 1500);
	for (u32 r = 0; r < NGD_LIVE_N; r++)          /* two peaks, so the golden documents carry a non-empty "peak" */ /*@ W629 */
		if ((ngd_live_rows[r].fl & NGD_LIVE_F_PEAK) && (str_eq(ngd_live_rows[r].id, "gem.0.rx_kbps") ||
								str_eq(ngd_live_rows[r].id, "gem.0.tx_kbps"))) {
			L.peak_have[r] = true;
			L.peak_v[r] = r & 1u ? 93512 : 1048576;
			L.peak_t[r] = 123456;
			L.peak_win[r] = 1000;
		}
	sh_golden();                                  /* the SLOW document carries a shaper_state with every case */ /*@ W650 */
	tcg_golden();                                 /*@ W659 §6: and a tcont_grant (W653 §6.1's example) */
	gtot_golden();                                /* and the GTC error totals */ /*@ W1184 */
	for (u32 i = 0; i < 3; i++) {
		sb_init(&o.sb, doc, sizeof doc);
		o.flush = NULL;
		o.ctx = NULL;
		o.err = 0;
		bool sl = d[i].ring == NGD_LIVE_RING_SLOW;
		omng_env_open(&o.sb, sl ? "live_slow" : "live", "test", 42);
		sb_puts(&o.sb, sl ? ",\"live_slow\":" : ",\"live\":");
		ngd_live_body_win(&o, &L, d[i].ring, d[i].last, 0, d[i].fast, d[i].period);
		omng_env_close(&o.sb, 5, 7);
		snprintf(path, sizeof path, "%s/%s", dir, d[i].name);
		if (!sb_ok(&o.sb) || !(f = fopen(path, "w"))) return 2;
		fwrite(o.sb.buf, 1, o.sb.len, f);
		fclose(f);
	}
	memset(&inv, 0, sizeof inv);
	strlcpy(inv.kernel, "6.12.94", sizeof inv.kernel);
	strlcpy(inv.cmdline, "console=ttyLTQ0,115200 goi_config=* mem=63M", sizeof inv.cmdline);
	strlcpy(inv.cmdline_credentials, "goi_config=GOICANARY77", sizeof inv.cmdline_credentials);   /* class secret */ /*@ TASKS #521 */
	inv.have_cmdline = true;
	strlcpy(inv.cpu_model, "MIPS 34Kc V5.6", sizeof inv.cpu_model);
	inv.mem_total_kb = 61440;
	inv.bogomips_x100 = 26542;
	strlcpy(inv.onu_version, "7.5.1.0", sizeof inv.onu_version);
	strlcpy(inv.pe_fw_version, "9.90.6.1", sizeof inv.pe_fw_version);
	strlcpy(inv.cop_versions, "3.16", sizeof inv.cop_versions);
	strlcpy(inv.optic_version, "7.5.1.0", sizeof inv.optic_version);
	inv.onu_id = 1;
	inv.ds_fec = 1;            /* GTC ds/us FEC-enable + ONU response time (gtcsg) */ /*@ #559 */
	inv.us_fec = 0;
	inv.response_time = 34989;
	inv.pe_count = 4;
	inv.pe_vms = 3;
	inv.pool_segments = 18432;
	inv.gem_in_use = 0x3u;
	sb_init(&sb, doc, sizeof doc);
	omng_env_open(&sb, "live_inv", "test", 42);
	sb_puts(&sb, ",\"live_inv\":");
	ngd_live_inv_body(&sb, &inv, 1);
	omng_env_close(&sb, 5, 7);
	snprintf(path, sizeof path, "%s/live_inv.json", dir);
	if (!sb_ok(&sb) || !(f = fopen(path, "w"))) return 2;
	fwrite(sb.buf, 1, sb.len, f);
	fclose(f);
	return 0;
}
#endif


/*@ ---------------------------------------------------------------------------------------------- W638: the measurable "gaps" */
static void t_w638(void)
{
	/* /proc/stat irq + softirq (fields 6, 7) and the total */
	static const char stat[] = "cpu  100 0 50 800 10 7 3 0 0 0\ncpu0 100 0 50 800 10 7 3 0 0 0\nintr 5\n";
	/* /proc/driver/onu/status in our driver's format (drv_onu_linux.c "%7s-isr max duration = %8u ticks (%5u usec)") */
	static const char ost[] =
		"     ictrlc-spinlock max duration =        0 ticks (    0 usec) fname = (null) count = 0 flags = 0x0\n"
		"PLOAM[0]\n"
		" gtc_ds-isr max duration =    41000 ticks (  205 usec)\n"
		" gtc_us-isr max duration =      400 ticks (    2 usec)\n"
		"    tmu-isr max duration =  2000000 ticks (10000 usec)\n"
		"   link-isr max duration =        0 ticks (    0 usec)\n"
		" config-isr max duration =     1000 ticks (    5 usec)\n"
		"ploam-state[5] max gtc_ds duration =    41000 ticks (  205 usec)\n"
		"uplink-isr max duration =      999 ticks (    4 usec)\n";
	static const char bad1[] = " gtc_ds-isr max duration =    41000 tocks (  205 usec)\n";
	static const char bad2[] = " gtc_ds-isr max duration =    41000 ticks (  205 msec)\n";
	static const char pst[] = "301 (irq/101-gtc_ds) S 2 0 0 0 -1 2129984 0 0 0 0 7 1234 0 0 -51 0 1 0 15 0 0 4294967295 0 0\n";
	static const char pst2[] = "77 (a) b)) R 1 77 77 0 -1 4194560 10 0 0 0 3 4 0 0 20 0 1 0 99 0 0\n";
	char comm[24];
	u64 a, b;
	s64 v;
	u32 bad = 0;
	expect(ngd_live_stat_cpu_irq(stat, sizeof stat - 1, &a, &b) && a == 10 && b == 970,
	       "live: w638: /proc/stat irq + softirq = 7 + 3, total 970");
	expect(!ngd_live_stat_cpu_irq("cpu  1 2 3 4\n", 13, &a, &b), "live: w638: a cpu line without irq columns is null");
	{
		static const s64 in[] = { 0, 1, 2, 3, 4, 5 }, want[] = { 0, 0, 10, 100, 1000, 2500 };
		for (u32 i = 0; i < 6; i++) bad += !(ngd_live_link_mbps(in[i], &v) && v == want[i]);
		bad += ngd_live_link_mbps(255, &v) || ngd_live_link_mbps(6, &v) || ngd_live_link_mbps(-1, &v);
		expect(bad == 0, "live: w638: lanpsg link_status 0..5 -> 0 0 10 100 1000 2500 Mbit/s, 255 / 6 / -1 null");
	}
	expect(ngd_live_isr_max_us(ost, sizeof ost - 1, "gtc_ds", &a) && a == 205 && ngd_live_isr_max_us(ost, sizeof ost - 1, "tmu", &b)
	       && b == 10000, "live: w638: isr max: gtc_ds 205 us, tmu 10000 us (the %7s name right-aligned)");
	expect(ngd_live_isr_max_us(ost, sizeof ost - 1, "link", &a) && a == 0 && ngd_live_isr_max_us(ost, sizeof ost - 1, "config", &b)
	       && b == 5, "live: w638: isr max: link 0 (never ran), config 5");
	expect(!ngd_live_isr_max_us(ost, sizeof ost - 1, "iqm", &a) && !ngd_live_isr_max_us(ost, sizeof ost - 1, "ink", &a) &&
	       !ngd_live_isr_max_us(ost, sizeof ost - 1, "", &a), "live: w638: isr max: absent / a suffix of another name / empty: null");
	expect(!ngd_live_isr_max_us(bad1, sizeof bad1 - 1, "gtc_ds", &a) && !ngd_live_isr_max_us(bad2, sizeof bad2 - 1, "gtc_ds", &a),
	       "live: w638: isr max: a malformed line is null");
	expect(ngd_live_pid_stat(pst, sizeof pst - 1, comm, sizeof comm, &a) && str_eq(comm, "irq/101-gtc_ds") && a == 1241,
	       "live: w638: /proc/<pid>/stat: comm and utime + stime (7 + 1234)");
	expect(ngd_live_pid_stat(pst2, sizeof pst2 - 1, comm, sizeof comm, &a) && str_eq(comm, "a) b)") && a == 7,
	       "live: w638: /proc/<pid>/stat: a comm with ') ' inside (the LAST ')' ends it)");
	expect(!ngd_live_pid_stat("1 (x) S 1 2\n", 12, comm, sizeof comm, &a), "live: w638: a short stat line is null");
	expect(ngd_live_irq_comm("irq/101-gtc_ds", "gtc_ds") && ngd_live_irq_comm("irq/9-config", "config") &&
	       !ngd_live_irq_comm("irq/101-s-gtc_ds", "gtc_ds") && !ngd_live_irq_comm("irq/-gtc_ds", "gtc_ds") &&
	       !ngd_live_irq_comm("irq/101-gtc_dsx", "gtc_ds") && !ngd_live_irq_comm("irq/84-tmu", "") &&
	       !ngd_live_irq_comm("kworker/0:1", "tmu"), "live: w638: irq thread comm: irq/<n>-<name> only");
	{	/* the registry rows: sources, cadence, units */
		u32 g = row_of("pon.us_grant_kbps"), al = row_of("pon.us_alloc_ps"), sp = row_of("uni.speed_mbps"),
		    ci = row_of("cpu.irq_pm"), nmax = 0, ncpu = 0;
		const struct ngd_live_row *R_ = ngd_live_rows;
		expect(g < NGD_LIVE_N && R_[g].src == NGD_LS_CLI && R_[g].cli && str_eq(R_[g].cli->verb, "gtctcg") &&
		       str_eq(R_[g].key, "tx_gem_bytes_total") && R_[g].width == NGD_LIVE_W32 && R_[g].mul == 8 && R_[g].div == 1000 &&
		       (R_[g].fl & NGD_LIVE_F_SLOW), "live: w638: pon.us_grant_kbps = gtctcg tx_gem_bytes_total (OCTRLG TXTCNT), 32-bit, kbit/s");
		expect(al < NGD_LIVE_N && str_eq(R_[al].key, "allocations_total") && R_[al].width == NGD_LIVE_W32 &&
		       R_[al].per == NGD_LIVE_PER_MID && R_[al].mul == 1000, "live: w638: pon.us_alloc_ps = gtctcg allocations_total, MID");
		expect(sp < NGD_LIVE_N && R_[sp].kind == NGD_LK_STATE && R_[sp].op == NGD_OP_SPEED && R_[sp].cli &&
		       str_eq(R_[sp].cli->verb, "lanpsg"), "live: w638: uni.speed_mbps from lanpsg");
		expect(ci < NGD_LIVE_N && R_[ci].kind == NGD_LK_RATIO && R_[ci].src == NGD_LS_CPU && R_[ci].op == NGD_OP_CPU_IRQ,
		       "live: w638: cpu.irq_pm a ratio of /proc/stat");
		for (u32 r = 0; r < NGD_LIVE_N; r++) {
			nmax += R_[r].src == NGD_LS_ONU_STATUS && R_[r].kind == NGD_LK_GAUGE && R_[r].per == NGD_LIVE_PER_SLOW;
			ncpu += R_[r].src == NGD_LS_IRQ_THREAD && R_[r].kind == NGD_LK_RATE && R_[r].mul == 10 && R_[r].div == 1;
		}
		expect(nmax == NGD_LIVE_IRQ_SRCS && ncpu == NGD_LIVE_IRQ_SRCS,
		       "live: w638: one irq.<name>.max_us (SLOW gauge) and one irq.<name>.cpu_pm (USER_HZ x 10 per mille) per ISR thread");
	}
	{	/* a 32-bit grant counter wrapping between two reads is a delta, not a reset (TXTCNT wraps in 27.6 s at line rate) */
		struct ngd_live_raw r;
		s32 o[NGD_LIVE_MAX];
		u32 g = row_of("pon.us_grant_kbps");
		fresh(ngd_live_rows, NGD_LIVE_N, 0);
		memset(&r, 0, sizeof r);
		r.t_ms = 1000;
		r.a[g] = 0xffffff00ull;
		r.ok[g] = 1;
		ngd_live_compute(&L, &r, o);
		r.t_ms = 2000;
		r.a[g] = 812244ull;                               /* 0x100 + 812244 = 812500 B in 1 s = 6500 kbit/s */
		ngd_live_compute(&L, &r, o);
		expect(o[g] == 6500 && !L.reset[g] && L.peak_have[g] && L.peak_v[g] == 6500,
		       "live: w638: the grant counter's wrap is a delta (6500 kbit/s) and its peak is kept");
	}
}

/*@ ---------------------------------------------------------------------------------------------- W659: W653's driver views */
/*@ gtc_alarm in the driver's own format (W653 §2.1; gtc_ll_alarm_view): raw words, alarm, the 21 fields (physical_equipment_error
 * before loss_of_allocation), five ploam_*, 14 _latch/_acks pairs, latch_resets. lvl/latch/acks indexed like ngd_live_ga_names. */
static u32 ga_text(char *buf, u32 cap, const u32 lvl[19], const u32 latch[14], const u32 acks[14], u32 resets, int drop)
{
	strbuf sb;
	sb_init(&sb, buf, cap);
	sb_printf(&sb, "dsstat_1=0x00002000\ndsistat_1=0x00001ec0\nusistat=0x00000000\nbwmstat=0x%08x\nalarm=1\n", lvl[13]);
	for (u32 f = 0; f < NGD_LIVE_GA_FIELDS; f++) {
		if (f == 13) sb_puts(&sb, "physical_equipment_error=0\n");
		sb_printf(&sb, "%s=%u\n", ngd_live_ga_names[f], lvl[f]);
	}
	for (u32 f = 0; f < NGD_LIVE_GA_LATCHED; f++) {
		sb_printf(&sb, "%s_latch=%u\n", ngd_live_ga_names[f], latch[f]);
		if ((int)f != drop) sb_printf(&sb, "%s_acks=%u\n", ngd_live_ga_names[f], acks[f]);
	}
	sb_printf(&sb, "latch_resets=%u\n", resets);
	return sb.len;
}

static void t_w659(void)
{
	/*@ pe_live with W653 §1.1 (tse*) and §3.1 (fsqm_peak*) appended after every existing line */
	static const char pe[] = "samples=4096\nwindow_ticks=231004\ntctrl0=0x00000777\npe0_vm0=17\niqt4_0=5\nfsqm_free=18342\n"
				 "tse_samples=1024\ntsestat_and=0x01\ntsestat_or=0x3f\ntse0_idle=0\ntse1_idle=1024\ntse2_idle=512\n"
				 "tse3_idle=1\ntse5_idle=2000\n"
				 "fsqm_peak_state=1\nfsqm_pool=18368\nfsqm_min_free=18303\nfsqm_peak_used=65\nfsqm_threshold=18272\n"
				 "fsqm_t4u_irqs=2\nfsqm_t4u_unconfirmed=0\nfsqm_peak_arms=1\n";
	struct ngd_live_pe P;
	struct ngd_live_ga G;
	s64 v, w;
	u32 bad = 0;
	for (u32 f = 0; f < NGD_LIVE_GA_FIELDS; f++) bad += ngd_live_ga_len[f] != strlen(ngd_live_ga_names[f]);
	expect(bad == 0, "live: w659: gtc_alarm name length table = the names' lengths");
	bad = 0;
	ngd_live_pe_parse(pe, sizeof pe - 1, &P);
	expect(ngd_live_pe_value(&P, NGD_OP_PE_FREE, NULL, &v) && v == 18342 && ngd_live_pe_value(&P, NGD_OP_PE_IQT, "0", &w) && w == 5,
	       "live: w659: pe_live's existing lines still parse with W653's lines appended");
	{
		static const char *const k[] = { "0", "1", "2", "3" };
		static const s64 want[] = { 1000, 0, 500, 999 };
		for (u32 i = 0; i < 4; i++) bad += !(ngd_live_pe_value(&P, NGD_OP_PE_TSE, k[i], &v) && v == want[i]);
		expect(bad == 0, "live: w659: tse busy per mille = (samples - idle) x 1000 / samples: 1000 0 500 999");
	}
	expect(!ngd_live_pe_value(&P, NGD_OP_PE_TSE, "4", &v) && !ngd_live_pe_value(&P, NGD_OP_PE_TSE, "5", &v) &&
	       !ngd_live_pe_value(&P, NGD_OP_PE_TSE, "6", &v), "live: w659: tse: a missing line, idle > samples, TSE 6: null");
	{
		static const char nt[] = "samples=0\nfsqm_free=18426\ntse0_idle=0\n";        /* no tse_samples: the loop did not run */
		static const char z[] = "samples=4096\ntse_samples=0\ntse0_idle=0\n";
		struct ngd_live_pe Q;
		bool a, b;
		ngd_live_pe_parse(nt, sizeof nt - 1, &Q);
		a = ngd_live_pe_value(&Q, NGD_OP_PE_TSE, "0", &v);
		ngd_live_pe_parse(z, sizeof z - 1, &Q);
		b = ngd_live_pe_value(&Q, NGD_OP_PE_TSE, "0", &v);
		expect(!a && !b, "live: w659: tse: no tse_samples line, or 0 samples: null");
	}
	expect(ngd_live_pe_value(&P, NGD_OP_PE_FSQM_USED, NULL, &v) && v == 65 && ngd_live_pe_value(&P, NGD_OP_PE_FSQM_MIN, NULL, &w) &&
	       w == 18303, "live: w659: fsqm peak used 65, min free 18303 (W653 §3.1's example)");
	expect(ngd_live_pe_value(&P, NGD_OP_PE_FSQM_POOL, NULL, &v) && v == 18368 && ngd_live_pe_value(&P, NGD_OP_PE_FSQM_STATE, NULL, &w)
	       && w == 1 && ngd_live_pe_value(&P, NGD_OP_PE_FSQM_IRQS, NULL, &v) && v == 2,
	       "live: w659: fsqm pool 18368, state ARMED, 2 T4U interrupts");
	{
		static const char off[] = "fsqm_free=18426\nfsqm_peak_state=0\nfsqm_pool=0\nfsqm_min_free=0\nfsqm_peak_used=0\nfsqm_t4u_irqs=0\n";
		static const char stop[] = "fsqm_peak_state=3\nfsqm_pool=18368\nfsqm_min_free=1000\nfsqm_peak_used=17368\nfsqm_t4u_irqs=64\n";
		static const char bads[] = "fsqm_peak_state=5\nfsqm_pool=18368\nfsqm_min_free=1000\nfsqm_peak_used=17368\n";
		static const char nopool[] = "fsqm_peak_state=1\nfsqm_min_free=1000\nfsqm_peak_used=17368\n";
		struct ngd_live_pe Q;
		u32 nn = 0;
		ngd_live_pe_parse(off, sizeof off - 1, &Q);
		nn += ngd_live_pe_value(&Q, NGD_OP_PE_FSQM_STATE, NULL, &v) && v == 0;
		nn += !ngd_live_pe_value(&Q, NGD_OP_PE_FSQM_USED, NULL, &v) && !ngd_live_pe_value(&Q, NGD_OP_PE_FSQM_MIN, NULL, &v) &&
		      !ngd_live_pe_value(&Q, NGD_OP_PE_FSQM_POOL, NULL, &v) && !ngd_live_pe_value(&Q, NGD_OP_PE_FSQM_IRQS, NULL, &v);
		expect(nn == 2, "live: w659: fsqm never armed (state OFF, pool 0): state 0, every reading null (not 0)");
		ngd_live_pe_parse(stop, sizeof stop - 1, &Q);
		expect(ngd_live_pe_value(&Q, NGD_OP_PE_FSQM_USED, NULL, &v) && v == 17368 && ngd_live_pe_value(&Q, NGD_OP_PE_FSQM_STATE, NULL,
		       &w) && w == 3, "live: w659: fsqm STOPPED: the frozen readings are published");
		ngd_live_pe_parse(bads, sizeof bads - 1, &Q);
		expect(!ngd_live_pe_value(&Q, NGD_OP_PE_FSQM_STATE, NULL, &v) && ngd_live_pe_value(&Q, NGD_OP_PE_FSQM_USED, NULL, &w),
		       "live: w659: an unknown fsqm state (5) is null");
		ngd_live_pe_parse(nopool, sizeof nopool - 1, &Q);
		expect(!ngd_live_pe_value(&Q, NGD_OP_PE_FSQM_USED, NULL, &v), "live: w659: fsqm without its pool line: null");
		{ static const char old[] = "samples=4096\nfsqm_free=18426\n"; ngd_live_pe_parse(old, sizeof old - 1, &Q); }
		expect(!ngd_live_pe_value(&Q, NGD_OP_PE_FSQM_STATE, NULL, &v) && !ngd_live_pe_value(&Q, NGD_OP_PE_TSE, "0", &v),
		       "live: w659: an older pe_live (no W653 line): every new value null");
		{ static const char cut[] = "samples=4096\nfsqm_free=184"; ngd_live_pe_parse(cut, sizeof cut - 1, &Q); }
		expect(!ngd_live_pe_value(&Q, NGD_OP_PE_FREE, NULL, &v), "live: w659: pe_live: a last line cut by the read is not parsed");
	}
	/* gtc_alarm */
	{
		static char buf[4096];
		u32 lvl[19] = { 0 }, latch[14] = { 0 }, acks[14] = { 0 }, n;
		lvl[0] = 1; latch[0] = 1; acks[0] = 3;                 /* sig_fail: now, latched, acked 3 times -> 4 sets */
		lvl[3] = 0; latch[3] = 1; acks[3] = 0;                 /* loss_of_gem_frame: latched once, not now -> 1 */
		lvl[13] = 0x80000001u; latch[13] = 1; acks[13] = 0x80000005u;   /* loss_of_allocation: a word with bit 31; acks past 2^31 */
		lvl[16] = 1;                                           /* ploam_mis */
		latch[1] = 0; acks[1] = 7;                             /* sig_degrade: 7 acks, not latched -> 7 */
		n = ga_text(buf, sizeof buf, lvl, latch, acks, 2, -1);
		expect(n > 1000 && n < sizeof buf - 1, "live: w659: gtc_alarm fixture fits (W653 §2.1: about 1.8 KB at most)");
		ngd_live_ga_parse(buf, n, &G);
		expect(ngd_live_ga_value(&G, NGD_OP_GA_ANY, NULL, &v) && v == 1, "live: w659: gtc_alarm alarm = 1");
		expect(ngd_live_ga_value(&G, NGD_OP_GA_LVL, "sig_fail", &v) && v == 1 && ngd_live_ga_value(&G, NGD_OP_GA_LVL, "sig_degrade", &w)
		       && w == 0, "live: w659: gtc_alarm levels sig_fail 1, sig_degrade 0");
		expect(ngd_live_ga_value(&G, NGD_OP_GA_LVL, "loss_of_allocation", &v) && v == 1,
		       "live: w659: loss_of_allocation (the BWMSTAT word 0x80000001) is 1, never negative");
		expect(ngd_live_ga_value(&G, NGD_OP_GA_LVL, "ploam_mis", &v) && v == 1 && ngd_live_ga_value(&G, NGD_OP_GA_LVL, "ploam_suf", &w)
		       && w == 0, "live: w659: the PLOAM alarms ploam_mis 1, ploam_suf 0");
		expect(!ngd_live_ga_value(&G, NGD_OP_GA_LVL, "physical_equipment_error", &v) &&
		       !ngd_live_ga_value(&G, NGD_OP_GA_LVL, "dsistat_1", &v), "live: w659: no row for physical_equipment_error or a raw word");
		expect(ngd_live_ga_value(&G, NGD_OP_GA_SETS, "sig_fail", &v) && v == 4 && ngd_live_ga_value(&G, NGD_OP_GA_SETS,
		       "loss_of_gem_frame", &w) && w == 1, "live: w659: sets = acks + latch (sig_fail 3 + 1, loss_of_gem_frame 0 + 1)");
		expect(ngd_live_ga_value(&G, NGD_OP_GA_SETS, "sig_degrade", &v) && v == 7, "live: w659: sets: 7 acks, not latched = 7");
		expect(ngd_live_ga_value(&G, NGD_OP_GA_SETS, "loss_of_allocation", &v) && v == 6,
		       "live: w659: sets mod 2^31: acks 0x80000005 + latch = 6 (never a value an s32 sample reads as null)");
		expect(!ngd_live_ga_value(&G, NGD_OP_GA_SETS, "ploam_mis", &v), "live: w659: a PLOAM alarm has no sets (no latch)");
		expect(ngd_live_ga_value(&G, NGD_OP_GA_SETS_ALL, NULL, &v) && v == 18, "live: w659: alarm.sets = the sum of the 14 (4+7+1+6)");
		expect(ngd_live_ga_value(&G, NGD_OP_GA_RESETS, NULL, &v) && v == 2, "live: w659: latch_resets 2");
		{	/* the counter moves: a second read after one more ack of sig_fail and a new latch of counter_overflow */
			acks[0]++; latch[10] = 1;
			n = ga_text(buf, sizeof buf, lvl, latch, acks, 2, -1);
			ngd_live_ga_parse(buf, n, &G);
			expect(ngd_live_ga_value(&G, NGD_OP_GA_SETS, "sig_fail", &v) && v == 5 && ngd_live_ga_value(&G, NGD_OP_GA_SETS_ALL, NULL,
			       &w) && w == 20, "live: w659: a later read: sig_fail 5, the total 20");
		}
		n = ga_text(buf, sizeof buf, lvl, latch, acks, 2, 1);      /* sig_degrade_acks missing */
		ngd_live_ga_parse(buf, n, &G);
		expect(!ngd_live_ga_value(&G, NGD_OP_GA_SETS, "sig_degrade", &v) && !ngd_live_ga_value(&G, NGD_OP_GA_SETS_ALL, NULL, &v) &&
		       ngd_live_ga_value(&G, NGD_OP_GA_SETS, "sig_fail", &w), "live: w659: a missing _acks line: that sets and the total null");
		ngd_live_ga_parse("", 0, &G);
		bad = 0;
		bad += ngd_live_ga_value(&G, NGD_OP_GA_ANY, NULL, &v) || ngd_live_ga_value(&G, NGD_OP_GA_RESETS, NULL, &v) ||
		       ngd_live_ga_value(&G, NGD_OP_GA_SETS_ALL, NULL, &v);
		for (u32 f = 0; f < NGD_LIVE_GA_FIELDS; f++) bad += ngd_live_ga_value(&G, NGD_OP_GA_LVL, ngd_live_ga_names[f], &v);
		expect(bad == 0, "live: w659: an empty gtc_alarm (GTC not mapped): every value null");
		{ static const char cut[] = "alarm=1\nlatch_resets=12"; ngd_live_ga_parse(cut, sizeof cut - 1, &G); }
		expect(ngd_live_ga_value(&G, NGD_OP_GA_ANY, NULL, &v) && !ngd_live_ga_value(&G, NGD_OP_GA_RESETS, NULL, &v),
		       "live: w659: gtc_alarm: a last line cut by the read is not parsed");
		{	/* a line longer than any of the format is skipped WHOLE: read truncated, this one would say acks = 0 */
			static const char lng[] = "sig_fail_latch=1\nsig_fail_acks=00000000000000000000000000000000000000000000000000000005\n"
						  "sig_degrade_latch=0\nsig_degrade_acks=0x10\n";
			ngd_live_ga_parse(lng, sizeof lng - 1, &G);
		}
		expect(!ngd_live_ga_value(&G, NGD_OP_GA_SETS, "sig_fail", &v) && ngd_live_ga_value(&G, NGD_OP_GA_SETS, "sig_degrade", &w) &&
		       w == 16, "live: w659: gtc_alarm: an over-long line is skipped whole (never read truncated); 0x hex accepted");
		{	/* the FRM_RANGE latch lines at the end, as gtc_ll_alarm_view prints them */ /*@ W1282 (DEVIATIONS B55) */
			const u32 all = 1u << NGD_LIVE_GA_FRM_LAST | 1u << NGD_LIVE_GA_FRM_AGE | 1u << NGD_LIVE_GA_FRM_RESETS |
					1u << NGD_LIVE_GA_FRM_NOW;
			n = ga_text(buf, sizeof buf, lvl, latch, acks, 2, -1);
			n += (u32)snprintf(buf + n, sizeof buf - n, "usistat_minsst_acks=7\nfrm_range_resets=4321\n"
					   "frm_range_last=0x000027f3\nfrm_range_last_age_ms=612\nfrm_range_now=0x00001a00\n");
			ngd_live_ga_parse(buf, n, &G);
			expect(G.frm_have == all && G.frm[NGD_LIVE_GA_FRM_LAST] == 0x27f3u && G.frm[NGD_LIVE_GA_FRM_AGE] == 612u &&
			       G.frm[NGD_LIVE_GA_FRM_RESETS] == 4321u && G.frm[NGD_LIVE_GA_FRM_NOW] == 0x1a00u &&
			       ngd_live_ga_value(&G, NGD_OP_GA_SETS, "sig_fail", &v) && v == 5,
			       "live: w1282: gtc_alarm's frm_range_* lines parsed, the alarm fields unchanged");
			n = ga_text(buf, sizeof buf, lvl, latch, acks, 2, -1);
			n += (u32)snprintf(buf + n, sizeof buf - n, "frm_range_resets=0\nfrm_range_now=0xffff0000\n");
			ngd_live_ga_parse(buf, n, &G);
			expect(G.frm_have == (1u << NGD_LIVE_GA_FRM_RESETS | 1u << NGD_LIVE_GA_FRM_NOW),
			       "live: w1282: before the first reset the driver prints no frm_range_last / _last_age_ms");
			n = ga_text(buf, sizeof buf, lvl, latch, acks, 2, -1);
			ngd_live_ga_parse(buf, n, &G);
			expect(G.frm_have == 0, "live: w1282: a driver before B55: no frm_range_* line, no latch");
		}
	}
	{	/* the registry: 47 rows, all FAST from the two views; SLOW only fsqm.peak_used, alarm.any, alarm.sets */
		u32 ntse = 0, nfq = 0, nlvl = 0, nsets = 0, nk = 0, nother = 0, ks = 0;
		bad = 0;
		for (u32 r = 0; r < NGD_LIVE_N; r++) {
			const struct ngd_live_row *w_ = &ngd_live_rows[r];
			ks += (w_->fl & NGD_LIVE_F_SLOW) != 0;
			if (w_->src == NGD_LS_PE && w_->op == NGD_OP_PE_TSE) {
				ntse++;
				bad += w_->kind != NGD_LK_GAUGE || w_->per != NGD_LIVE_PER_FAST || !w_->key || w_->key[0] - '0' != (int)(ntse - 1);
			} else if (w_->src == NGD_LS_PE && w_->op >= NGD_OP_PE_FSQM_STATE && w_->op <= NGD_OP_PE_FSQM_IRQS) {
				nfq++;
				bad += w_->kind != NGD_LK_STATE || w_->per != NGD_LIVE_PER_FAST;
				nk += (w_->fl & NGD_LIVE_F_SLOW) != 0;
			} else if (w_->src == NGD_LS_GTC_ALARM) {
				bad += w_->kind != NGD_LK_STATE || w_->per != NGD_LIVE_PER_FAST || w_->cli;
				nk += (w_->fl & NGD_LIVE_F_SLOW) != 0;
				if (w_->op == NGD_OP_GA_LVL) {
					int f = -1;
					for (u32 i = 0; i < NGD_LIVE_GA_FIELDS; i++) if (w_->key && str_eq(w_->key, ngd_live_ga_names[i])) f = (int)i;
					bad += f != (int)nlvl;
					nlvl++;
				} else if (w_->op == NGD_OP_GA_SETS) {
					bad += !w_->key || !str_eq(w_->key, ngd_live_ga_names[nsets]);
					nsets++;
				} else nother++;
			}
		}
		expect(bad == 0 && ntse == NGD_LIVE_PES && nfq == 5 && nlvl == NGD_LIVE_GA_FIELDS && nsets == NGD_LIVE_GA_LATCHED &&
		       nother == 3, "live: w659: registry: 6 tse (gauge), 5 fsqm, 19 alarm levels, 14 sets, any/sets/latch_resets (state), FAST");
		expect(nk == 3 && ks == NGD_LIVE_SLOW_COLS, "live: w659: SLOW ring: fsqm.peak_used, alarm.any, alarm.sets; the K set fills "
		       "NGD_LIVE_SLOW_COLS exactly (none dropped)");
		{
			u32 a = row_of("alarm.any"), su = row_of("alarm.sets"), pu = row_of("fsqm.peak_used"), sf = row_of("alarm.sig_fail.sets");
			expect(a < NGD_LIVE_N && su < NGD_LIVE_N && pu < NGD_LIVE_N && sf < NGD_LIVE_N && ngd_live_rows[a].op == NGD_OP_GA_ANY &&
			       ngd_live_rows[su].op == NGD_OP_GA_SETS_ALL && ngd_live_rows[pu].op == NGD_OP_PE_FSQM_USED &&
			       ngd_live_rows[sf].op == NGD_OP_GA_SETS, "live: w659: ids alarm.any, alarm.sets, fsqm.peak_used, alarm.sig_fail.sets");
		}
	}
	{	/* a SLOW STATE sample of a count is the minute's LAST value (the "set since" difference survives the aggregate) */
		u32 sf = row_of("alarm.sig_fail.sets");
		struct ngd_live_raw r;
		s32 o[NGD_LIVE_MAX];
		fresh(ngd_live_rows, NGD_LIVE_N, 0);
		memset(&r, 0, sizeof r);
		for (u32 k = 0; k < 3; k++) {
			r.t_ms = 1000u * (k + 1u);
			r.a[sf] = 4u + 3u * k;
			r.ok[sf] = 1;
			ngd_live_compute(&L, &r, o);
		}
		expect(o[sf] == 10 && ngd_live_acc_take(&L, o) && o[sf] == 10, "live: w659: alarm sets: FAST 10, the SLOW aggregate the last (10)");
	}
}

/*@ ---------------------------------------------------------------------------------------------- W659 §6: tcont_grant */
/*@ W653 §6.1's own example (fibre), verbatim */
static const char tcg_fibre[] =
	"samples=64\nwindow_ns=96215040\nentries_nonzero=192\nentries_torn=0\nentries_invalid=0\nentries_repeat=3\nids_dropped=0\n"
	"tcont_used=0x80000003\ntcont_changed=0\nids=3\n"
	"alloc=1024 slot=0 omcc=0 hits=64 bytes=61440 bytes_per_s=7680000 idx_mask=0x00000001 flags_or=0x040\n"
	"alloc=1025 slot=1 omcc=0 hits=64 bytes=6400 bytes_per_s=800000 idx_mask=0x00000002 flags_or=0x040\n"
	"alloc=12 slot=31 omcc=1 hits=64 bytes=1280 bytes_per_s=160000 idx_mask=0x80000000 flags_or=0x0c0\n";

static u32 tcg_render(const struct ngd_tcg *g, char *buf, u32 cap)
{
	struct ngd_live_out o;
	sb_init(&o.sb, buf, cap);
	o.flush = NULL;
	o.ctx = NULL;
	o.err = 0;
	ngd_tcg_body(&o, g, 123456, 97);
	buf[o.sb.len < cap ? o.sb.len : cap - 1] = 0;
	return sb_ok(&o.sb) ? o.sb.len : 0;
}

static bool tcg_ok_text(const char *t)
{
	static struct ngd_tcg G;
	return ngd_tcg_parse(t, (u32)strlen(t), &G);
}

static void t_tcg(void)
{
	static struct ngd_tcg G;
	static char b[8192], t[8192];
	u32 n;
	expect(ngd_tcg_parse(tcg_fibre, sizeof tcg_fibre - 1, &G) && G.samples == 64 && G.window_ns == 96215040u && G.nonzero == 192 &&
	       G.repeat == 3 && G.used == 0x80000003u && !G.changed && G.ids == 3 && G.n == 3,
	       "live: tcg: W653 §6.1's example: the header");
	expect(G.r[0].alloc == 1024 && G.r[0].slot == 0 && !G.r[0].omcc && G.r[0].hits == 64 && G.r[0].bytes == 61440 &&
	       G.r[0].bytes_per_s == 7680000 && G.r[0].idx_mask == 1 && G.r[0].flags_or == 0x40 && G.r[2].alloc == 12 && G.r[2].slot == 31 &&
	       G.r[2].omcc && G.r[2].idx_mask == 0x80000000u && G.r[2].flags_or == 0xc0, "live: tcg: W653 §6.1's example: the records");
	n = tcg_render(&G, b, sizeof b);
	expect(n && strstr(b, "{\"t_ms\":123456,\"read_ms\":97,\"samples\":64,\"window_us\":96215,\"entries_nonzero\":192,"
				 "\"entries_torn\":0,\"entries_invalid\":0,\"entries_repeat\":3,\"ids_dropped\":0,\"tcont_used\":2147483651,"
				 "\"tcont_changed\":false,\"allocs\":[") == b,
	       "live: tcg: the object's header fields (window in us, tcont_used as a number)");
	expect(strstr(b, "{\"alloc\":1024,\"slot\":0,\"omcc\":false,\"hits\":64,\"share_pm\":1000,\"kbps\":61440,\"bytes\":61440,"
			    "\"idx_mask\":1,\"flags_or\":64,\"sstart_min\":null,\"sstart_max\":null,\"sstop_min\":null,\"sstop_max\":null}") != NULL &&
	       strstr(b, "{\"alloc\":12,\"slot\":31,\"omcc\":true,\"hits\":64,\"share_pm\":1000,\"kbps\":1280,") != NULL &&
	       strstr(b, "],\"sum_kbps\":69120}") != NULL && b[n - 1] == '}',
	       "live: tcg: per Alloc-ID: slot, omcc, share 1000 per mille, kbit/s = bytes_per_s x 8 / 1000; the sum 61440+6400+1280");
	{	/* the bench: no BW map — the OMCC slot listed from GTC_TCONT with hits 0; and a fibre unit with no T-CONT */
		static const char bench[] = "samples=64\nwindow_ns=70000000\nentries_nonzero=0\nentries_torn=0\nentries_invalid=0\n"
					    "entries_repeat=0\nids_dropped=0\ntcont_used=0x80000000\ntcont_changed=0\nids=1\n"
					    "alloc=255 slot=31 omcc=1 hits=0 bytes=0 bytes_per_s=0 idx_mask=0x00000000 flags_or=0x000\n";
		static const char none[] = "samples=64\nwindow_ns=70000000\nentries_nonzero=0\nentries_torn=0\nentries_invalid=0\n"
					   "entries_repeat=0\nids_dropped=0\ntcont_used=0x00000000\ntcont_changed=0\nids=0\n";
		bool a = ngd_tcg_parse(bench, sizeof bench - 1, &G) && G.n == 1;
		n = tcg_render(&G, b, sizeof b);
		expect(a && n && strstr(b, "\"hits\":0,\"share_pm\":0,\"kbps\":0,") && strstr(b, "\"sum_kbps\":0}"),
		       "live: tcg: the bench (no BW map): the OMCC listed, 0 share, 0 kbit/s — present, not null");
		a = ngd_tcg_parse(none, sizeof none - 1, &G) && G.n == 0;
		n = tcg_render(&G, b, sizeof b);
		expect(a && n && strstr(b, "\"allocs\":[],\"sum_kbps\":0}"), "live: tcg: no T-CONT: an empty list");
	}
	{	/* a torn-heavy window and a mid-window Assign_Alloc-ID: rendered as read; an Alloc-ID seen only in the BW map: slot null */
		static const char torn[] = "samples=64\nwindow_ns=128000000\nentries_nonzero=40\nentries_torn=1500\nentries_invalid=7\n"
					   "entries_repeat=30\nids_dropped=2\ntcont_used=0x80000001\ntcont_changed=1\nids=1\n"
					   "alloc=777 slot=32 omcc=0 hits=96 bytes=1000 bytes_per_s=125000 idx_mask=0x00000003 flags_or=0xfff\n";
		bool a = ngd_tcg_parse(torn, sizeof torn - 1, &G);
		n = tcg_render(&G, b, sizeof b);
		expect(a && n && strstr(b, "\"entries_torn\":1500,\"entries_invalid\":7,\"entries_repeat\":30,\"ids_dropped\":2,") &&
		       strstr(b, "\"tcont_changed\":true") && strstr(b, "{\"alloc\":777,\"slot\":null,\"omcc\":false,\"hits\":96,"
		       "\"share_pm\":1500,\"kbps\":1000,"), "live: tcg: torn-heavy, changed, slot 32 = null, hits > samples = share > 1000");
	}
	/* all-or-nothing: every malformed input is null (absent), never a partial or zero answer */
	{
		u32 bad = 0;
		char *p;
		bad += tcg_ok_text("");                                              /* GTC not mapped */
		bad += tcg_ok_text("samples=0\n");                                   /* the work buffer was not allocated */
		bad += tcg_ok_text("samples=0\nwindow_ns=0\nentries_nonzero=0\nentries_torn=0\nentries_invalid=0\nentries_repeat=0\n"
				   "ids_dropped=0\ntcont_used=0x0\ntcont_changed=0\nids=0\n");    /* a whole header, but nothing sampled */
		strlcpy(t, tcg_fibre, sizeof t);
		t[sizeof tcg_fibre - 2] = 0;                                         /* the last line cut by the read */
		bad += tcg_ok_text(t);
		strlcpy(t, tcg_fibre, sizeof t);
		p = strstr(t, "ids=3");
		p[4] = '2';                                                          /* ids is not the record count */
		bad += tcg_ok_text(t);
		strlcpy(t, tcg_fibre, sizeof t);
		p = strstr(t, "entries_torn=0\n");
		memmove(p, p + 15, strlen(p + 15) + 1);                        /* a header key missing */
		bad += tcg_ok_text(t);
		strlcpy(t, tcg_fibre, sizeof t);
		p = strstr(t, " flags_or=0x0c0");
		memmove(p, p + 15, strlen(p + 15) + 1);                        /* a record key missing */
		bad += tcg_ok_text(t);
		strlcpy(t, tcg_fibre, sizeof t);
		p = strstr(t, "slot=31");
		p[5] = '4';                                                          /* slot 41: out of range */
		bad += tcg_ok_text(t);
		bad += tcg_ok_text("samples=64\nalloc=1 slot=0 omcc=0 hits=0 bytes=0 bytes_per_s=0 idx_mask=0x0 flags_or=0x0\n");
		strlcpy(t, tcg_fibre, sizeof t);
		strlcat(t, "samples=64\n", sizeof t);                             /* a header line after the records */
		bad += tcg_ok_text(t);
		expect(bad == 0, "live: tcg: empty, samples=0, a cut line, ids != records, a missing header / record key, an out-of-range "
		       "value, a record before the header, a header after the records: all null");
	}
	{	/* 25 records > the driver's 24: refused; an unknown key (a later driver's field) ignored */
		static char big_[8192];
		strbuf sb;
		sb_init(&sb, big_, sizeof big_);
		sb_puts(&sb, "samples=64\nwindow_ns=1\nentries_nonzero=0\nentries_torn=0\nentries_invalid=0\nentries_repeat=0\n"
			   "ids_dropped=0\ntcont_used=0x0\ntcont_changed=0\nids=25\n");
		for (u32 i = 0; i < 25; i++)
			sb_printf(&sb, "alloc=%u slot=32 omcc=0 hits=0 bytes=0 bytes_per_s=0 idx_mask=0x0 flags_or=0x0\n", i);
		expect(!ngd_tcg_parse(big_, sb.len, &G), "live: tcg: more records than the driver's 24: null");
		strlcpy(t, tcg_fibre, sizeof t);
		{
			char *q = strstr(t, "ids=3\n");
			char tail[4096];
			strlcpy(tail, q, sizeof tail);
			strlcpy(q, "future_key=9\n", sizeof t - (size_t)(q - t));
			strlcat(t, tail, sizeof t);
			q = strstr(t, " flags_or=0x040\nalloc=1025");
			strlcpy(tail, q, sizeof tail);
			strlcpy(q, " future=1", sizeof t - (size_t)(q - t));
			strlcat(t, tail, sizeof t);
		}
		expect(tcg_ok_text(t), "live: tcg: an unknown header or record key is ignored");
	}
	{	/* the SStart / SStop range a record with hits carries; an older driver's line has none */ /*@ W1179 (TASKS #626) */
		static const char rng[] = "samples=64\nwindow_ns=96215040\nentries_nonzero=128\nentries_torn=0\nentries_invalid=0\n"
					  "entries_repeat=3\nids_dropped=0\ntcont_used=0x80000001\ntcont_changed=0\nids=3\n"
					  "alloc=1024 slot=0 omcc=0 hits=64 bytes=61440 bytes_per_s=7680000 idx_mask=0x00000001 flags_or=0x040"
					  " sstart_min=16 sstart_max=300 sstop_min=975 sstop_max=19439\n"
					  "alloc=12 slot=31 omcc=1 hits=64 bytes=1280 bytes_per_s=160000 idx_mask=0x80000000 flags_or=0x400\n"
					  "alloc=255 slot=32 omcc=0 hits=0 bytes=0 bytes_per_s=0 idx_mask=0x00000000 flags_or=0x000\n";
		bool a = ngd_tcg_parse(rng, sizeof rng - 1, &G) && G.n == 3;
		expect(a && G.r[0].have_range && G.r[0].sstart_min == 16 && G.r[0].sstart_max == 300 && G.r[0].sstop_min == 975 &&
		       G.r[0].sstop_max == 19439 && !G.r[1].have_range && !G.r[2].have_range && G.r[1].hits == 64,
		       "live: tcg: the range tokens parsed; a record without them (an older driver, or hits 0) has no range");
		n = tcg_render(&G, b, sizeof b);
		expect(a && n && strstr(b, "\"idx_mask\":1,\"flags_or\":64,\"sstart_min\":16,\"sstart_max\":300,\"sstop_min\":975,"
					   "\"sstop_max\":19439}") != NULL &&
		       strstr(b, "\"flags_or\":1024,\"sstart_min\":null,\"sstart_max\":null,\"sstop_min\":null,\"sstop_max\":null}") != NULL,
		       "live: tcg: the range in the object; null where the driver printed none");
		expect(ngd_tcg_parse(tcg_fibre, sizeof tcg_fibre - 1, &G) && G.n == 3 && !G.r[0].have_range && !G.r[1].have_range &&
		       !G.r[2].have_range, "live: tcg: an older driver's file (no range tokens) still parses");
	}
	{	/* the range all-or-nothing: some of its keys, on hits 0, a min above its max, beyond the frame: null */
		u32 bad = 0;
		const char *const h = "samples=64\nwindow_ns=1\nentries_nonzero=1\nentries_torn=0\nentries_invalid=0\nentries_repeat=0\n"
				      "ids_dropped=0\ntcont_used=0x1\ntcont_changed=0\nids=1\n"
				      "alloc=1024 slot=0 omcc=0 hits=1 bytes=10 bytes_per_s=1250 idx_mask=0x1 flags_or=0x0";
		static const char *const tails[] = {
			" sstart_min=16 sstart_max=16 sstop_min=25\n",                      /* three of four */
			" sstart_min=16\n",                                               /* one of four */
			" sstart_max=16 sstop_max=25\n",                                  /* the two maxima: no min > max to catch it */
			" sstart_min=17 sstart_max=16 sstop_min=25 sstop_max=25\n",         /* sstart min > max */
			" sstart_min=16 sstart_max=16 sstop_min=26 sstop_max=25\n",         /* sstop min > max */
			" sstart_min=16 sstart_max=16 sstop_min=25 sstop_max=19440\n",      /* beyond the frame */
		};
		for (u32 i = 0; i < sizeof tails / sizeof tails[0]; i++) {
			snprintf(t, sizeof t, "%s%s", h, tails[i]);
			bad += tcg_ok_text(t);
		}
		bad += tcg_ok_text("samples=64\nwindow_ns=1\nentries_nonzero=0\nentries_torn=0\nentries_invalid=0\nentries_repeat=0\n"
				   "ids_dropped=0\ntcont_used=0x1\ntcont_changed=0\nids=1\nalloc=1024 slot=0 omcc=0 hits=0 bytes=0 "
				   "bytes_per_s=0 idx_mask=0x0 flags_or=0x0 sstart_min=0 sstart_max=0 sstop_min=0 sstop_max=0\n");  /* hits 0 */
		snprintf(t, sizeof t, "%s%s", h, " sstart_min=16 sstart_max=16 sstop_min=25 sstop_max=19439\n");
		expect(bad == 0 && tcg_ok_text(t), "live: tcg: a partial range, a range on hits 0, min > max, a stop beyond the frame: "
		       "all null; the whole range up to 19439 parses");
	}
	{	/* the driver's worst case (24 records, every field at its widest): 4,384 bytes, each line < NGD_TCG_LINE, parsed */
		static char big_[NGD_TCG_FILE];
		strbuf sb;
		sb_init(&sb, big_, sizeof big_);
		sb_puts(&sb, "samples=64\nwindow_ns=18446744073709551615\nentries_nonzero=2048\nentries_torn=2048\nentries_invalid=2048\n"
			   "entries_repeat=2048\nids_dropped=2048\ntcont_used=0xffffffff\ntcont_changed=1\nids=24\n");
		for (u32 i = 0; i < 24; i++)
			sb_printf(&sb, "alloc=%u slot=32 omcc=1 hits=2048 bytes=39813120 bytes_per_s=4976640000 idx_mask=0xffffffff "
				  "flags_or=0xfff sstart_min=19439 sstart_max=19439 sstop_min=19439 sstop_max=19439\n", 4072u + i);
		expect(sb_ok(&sb) && sb.len == 4384u && sb.len < NGD_TCG_FILE && ngd_tcg_parse(big_, sb.len, &G) && G.n == 24 &&
		       G.r[23].alloc == 4095 && G.r[23].have_range,
		       "live: tcg: the driver's worst case (4,384 bytes) fits the read buffer and parses");
	}
}

/*@ ---------------------------------------------------------------------------------------------- W650: the shaper sampler */
/*@ A fake GPE behind the CLI (the driver's reply formats: qos_hw's field names, W648 §1.4's gpetbssg order). */
static struct {
	bool tc_valid[32];
	u32 tc_alloc[32], tc_reg[32], tc_pre[32];
	bool sh_en[256];
	u32 sh_mode[256], sh_cir[256], sh_pir[256], sh_cbs[256], sh_pbs[256], sh_sbin[256];
	u32 sh_w[256][9];
	s32 sh_code[256];                 /* gpetbssg's errorcode */
	u32 sh_index_off[256];            /* added to the index the shaper getters answer (a reply about another index) */
	bool q_en[256];
	u32 q_epn[256], q_sbin[256];
	u32 calls, dead_after;            /* the transport fails from this call on (0 = never) */
	u32 n_cfg, n_link, n_tc, n_qcfg, n_q, n_st, n_other;
	u32 st_idx[64], n_st_log;
	u32 st_max;                       /* the largest index a gpetbssg ever carried */
} G;

static void g_reset(void)
{
	memset(&G, 0, sizeof G);
	for (u32 i = 0; i < 32; i++) G.tc_alloc[i] = 255;
}

static long g_call(void *ctx, const char *cmd, char *reply, u32 cap)
{
	char verb[32];
	u32 a = 0, k = 0;
	const char *p = cmd;
	(void)ctx;
	G.calls++;
	if (G.dead_after && G.calls >= G.dead_after) return -EPIPE;
	while (*p && *p != ' ' && k + 1 < sizeof verb) verb[k++] = *p++;
	verb[k] = 0;
	if (*p != ' ' || parse_u32_full(p + 1, 10, &a)) return -EIO;
	if (str_eq(verb, "gpetbscg")) {
		G.n_cfg++;
		snprintf(reply, cap, "errorcode=0 index=%u enable=%u mode=%u cir=%u pir=%u cbs=%u pbs=%u", a + G.sh_index_off[a & 255],
			    G.sh_en[a & 255], G.sh_mode[a & 255], G.sh_cir[a & 255], G.sh_pir[a & 255], G.sh_cbs[a & 255], G.sh_pbs[a & 255]);
	} else if (str_eq(verb, "gpetbsg")) {
		G.n_link++;
		snprintf(reply, cap, "errorcode=0 index=%u tbs_scheduler_block_input=%u", a, G.sh_sbin[a & 255]);
	} else if (str_eq(verb, "gpe_tcont_get")) {
		G.n_tc++;
		snprintf(reply, cap, "errorcode=0 tcont_idx=%u alloc_id=%u reg_egress_port=%u pre_egress_port=%u", a, G.tc_alloc[a & 31],
			    G.tc_reg[a & 31], G.tc_pre[a & 31]);
	} else if (str_eq(verb, "gpeeqcg")) {
		G.n_qcfg++;
		snprintf(reply, cap, "errorcode=0 index=%u sbin_enable=1 enable=%u weight=0", a, G.q_en[a & 255]);
	} else if (str_eq(verb, "gpeeqg")) {
		G.n_q++;
		snprintf(reply, cap, "errorcode=0 index=%u egress_port_number=%u scheduler_input=%u", a, G.q_epn[a & 255], G.q_sbin[a & 255]);
	} else if (str_eq(verb, "gpetbssg")) {
		const u32 *w = G.sh_w[a & 255];
		G.n_st++;
		if (a > G.st_max) G.st_max = a;
		if (G.n_st_log < 64) G.st_idx[G.n_st_log++] = a;
		snprintf(reply, cap, "errorcode=%d index=%u pass0=%u pass1=%u src0=%u src1=%u tbc0=%u tbc1=%u col=%u qosl=%u ts_tacc=%u",
			    (int)G.sh_code[a & 255], a + G.sh_index_off[a & 255], w[0], w[1], w[2], w[3], w[4], w[5], w[6], w[7], w[8]);
	} else {
		G.n_other++;
		return -EIO;
	}
	return (long)strlen(reply);
}

static void g_shaper(u32 i, u32 cir, u32 pir, u32 cbs, u32 pbs, u32 sbin)
{
	G.sh_en[i] = true;
	G.sh_mode[i] = 1;
	G.sh_cir[i] = cir;
	G.sh_pir[i] = pir;
	G.sh_cbs[i] = cbs;
	G.sh_pbs[i] = pbs;
	G.sh_sbin[i] = sbin;
	G.sh_w[i][NGD_SH_SRC0] = 1000 + i;            /* a live entry: never all zero */
}

/* T-CONT 0 on egress port 0, T-CONT 1 on port 1 (preempt); queues 0, 1 on port 0 (sbin 8, 9), 2 on port 1 (sbin 16), 128 on port
 * 64 (sbin 512, no T-CONT); shapers: 0 at the maximum on queue 0's input (an upstream queue: listed), 1 capped on queue 2's,
 * 2 capped on no queue, 3 at the maximum on queue 128's (no T-CONT: not listed), 4 and 5 at the maximum on no queue */
static void g_model(void)
{
	const u32 M = NGD_SH_RATE_MAX;
	g_reset();
	G.tc_valid[0] = G.tc_valid[1] = true;
	G.tc_alloc[0] = 1024; G.tc_reg[0] = 0; G.tc_pre[0] = 127;
	G.tc_alloc[1] = 1025; G.tc_reg[1] = 127; G.tc_pre[1] = 1;
	G.q_en[0] = G.q_en[1] = G.q_en[2] = G.q_en[128] = true;
	G.q_epn[0] = G.q_epn[1] = 0; G.q_sbin[0] = 8; G.q_sbin[1] = 9;
	G.q_epn[2] = 1; G.q_sbin[2] = 16;
	G.q_epn[128] = 64; G.q_sbin[128] = 512;
	g_shaper(0, M, M, 16000000, 16000000, 8);
	g_shaper(1, 1250000, 2500000, 2000, 4000, 16);
	g_shaper(2, 625000, M, 1000, 16000000, 700);
	g_shaper(3, M, M, 16000000, 16000000, 512);
	g_shaper(4, M, M, 16000000, 16000000, 900);
	g_shaper(5, M, M, 16000000, 16000000, 901);
	/* shaper 1: a PDU of 1514 bytes waits and bucket 0 holds 100 of 2000 bytes — throttling; shaper 0: idle */
	G.sh_w[1][NGD_SH_PASS0] = 0; G.sh_w[1][NGD_SH_PASS1] = 1; G.sh_w[1][NGD_SH_TBC0] = 100; G.sh_w[1][NGD_SH_TBC1] = 3000;
	G.sh_w[1][NGD_SH_QOSL] = 1514; G.sh_w[1][NGD_SH_COL] = 1; G.sh_w[1][NGD_SH_TS] = 4321;
	G.sh_w[0][NGD_SH_PASS0] = 1; G.sh_w[0][NGD_SH_PASS1] = 1; G.sh_w[0][NGD_SH_TBC0] = 16000000; G.sh_w[0][NGD_SH_TBC1] = 8000000;
	memset(G.sh_w[2], 0, sizeof G.sh_w[2]);     /* shaper 2: the all-zero reply of 7.5.1 */
}

static struct ngd_sh SH;
static char shreply[512];

static const char *sh_json(void)
{
	static char b[65536];
	struct ngd_live_out o;
	sb_init(&o.sb, b, sizeof b);
	o.flush = NULL;
	o.ctx = NULL;
	o.err = 0;
	ngd_sh_body(&o, &SH);
	sb_putc(&o.sb, 0);
	return sb_ok(&o.sb) ? b : "";
}

static const struct ngd_sh_ent *sh_ent(u32 idx)
{
	for (u32 k = 0; k < SH.n; k++)
		if (SH.e[k].idx == idx) return &SH.e[k];
	return NULL;
}

static void t_shaper(void)
{
	char b[64];
	u32 w[NGD_SH_NW] = { 0 }, n_cfg;
	const struct ngd_sh_ent *e0, *e1, *e2;
	const char *j;
	/* the command builder */
	expect(ngd_sh_cmd(b, sizeof b, "gpetbssg", 255) > 0 && str_eq(b, "gpetbssg 255") && ngd_sh_cmd(b, sizeof b, "gpetbssg", 256) < 0 &&
	       ngd_sh_cmd(b, sizeof b, "gpetbssg", 0x10005) < 0 && ngd_sh_cmd(b, sizeof b, "gpetbscg", 256) < 0 &&
	       ngd_sh_cmd(b, sizeof b, "gpeeqg", 256) < 0 && ngd_sh_cmd(b, sizeof b, "gpe_tcont_get", 32) < 0 &&
	       ngd_sh_cmd(b, sizeof b, "gpe_tcont_get", 31) > 0, "live: shaper: the builder bounds every index (gpetbssg < 256: the read-only bound)");
	expect(ngd_sh_cmd(b, sizeof b, "gpetbscs", 1) < 0 && ngd_sh_cmd(b, sizeof b, "onurg", 1) < 0 && ngd_sh_cmd(b, sizeof b, NULL, 1) < 0 &&
	       ngd_sh_cmd(b, sizeof b, "gtcag", 0) < 0 && ngd_sh_cmd(b, sizeof b, "gpe_token_bucket_shaper_cfg_set", 0) < 0 &&
	       ngd_sh_cmd(b, sizeof b, "gpetbssg", 0) > 0,
	       "live: shaper: only the table's getters are built");
	{
		static const char *const v[] = { "gpe_tcont_get", "gpetbscg", "gpetbsg", "gpeeqcg", "gpeeqg", "gpetbssg" };
		u32 bad = 0;
		for (u32 i = 0; i < ARRAY_LEN(v); i++) bad += ngd_sh_cmd(b, sizeof b, v[i], 0) < 0 || ngd_live_verb_forbidden(v[i]);
		expect(bad == 0, "live: shaper: its six getters, none on the never-list");
	}
	/* the throttling verdict */
	expect(ngd_sh_throttling(w) == -1, "live: shaper: the all-zero reply (7.5.1) is not measurable");
	w[NGD_SH_TS] = 1;
	expect(ngd_sh_throttling(w) == 0, "live: shaper: one non-zero word is measurable (nothing waits: not throttling)");
	w[NGD_SH_QOSL] = 64;
	w[NGD_SH_PASS0] = w[NGD_SH_PASS1] = 1;
	expect(ngd_sh_throttling(w) == 0, "live: shaper: a waiting PDU both buckets pass is not throttled");
	w[NGD_SH_PASS1] = 0;
	expect(ngd_sh_throttling(w) == 1, "live: shaper: QOSL > 0 and PASS1 == 0 is throttling");
	w[NGD_SH_PASS1] = 1;
	w[NGD_SH_PASS0] = 0;
	expect(ngd_sh_throttling(w) == 1, "live: shaper: QOSL > 0 and PASS0 == 0 is throttling");
	w[NGD_SH_QOSL] = 0;
	expect(ngd_sh_throttling(w) == 0, "live: shaper: an empty bucket with nothing waiting is not throttling");

	/* the first tick: a scan, the selection, one read per listed shaper */
	g_model();
	ngd_sh_init(&SH, g_call, NULL, shreply, sizeof shreply);
	j = sh_json();
	expect(strstr(j, "{\"t_ms\":null,\"scan_t_ms\":null,\"ticks\":0,\"scans\":0,\"window\":60,\"measurable\":null,") == j &&
	       strstr(j, "\"shapers\":[]}") != NULL, "live: shaper: before the first tick: nulls, no shaper");
	ngd_sh_tick(&SH, 60000);
	e0 = sh_ent(0); e1 = sh_ent(1); e2 = sh_ent(2);
	expect(SH.n == 3 && e0 && e1 && e2 && !sh_ent(3) && !sh_ent(4) && SH.enabled == 6 && SH.skipped == 0,
	       "live: shaper: listed = capped or on an upstream queue (0 1 2; not 3 4 5)");
	expect(e0 && e0->queue == 0 && e0->tcont == 0 && e1 && e1->queue == 2 && e1->tcont == 1 && e2 && e2->queue == -1 && e2->tcont == -1 &&
	       e1->cir == 1250000 && e1->pir == 2500000 && e1->cbs == 2000 && e1->pbs == 4000 && e1->sbin == 16,
	       "live: shaper: queue and T-CONT attribution (the preempt port counts), rates from gpetbscg");
	expect(G.n_cfg == 256 && G.n_link == 6 && G.n_tc == 32 && G.n_qcfg == 256 && G.n_q == 4 && G.n_st == 3 && G.n_other == 0 &&
	       SH.calls == G.calls && SH.scanned_now, "live: shaper: a scan = 256 + enabled + 32 + 256 + enabled queues, then one read each");
	expect(G.n_st_log == 3 && G.st_idx[0] == 0 && G.st_idx[1] == 1 && G.st_idx[2] == 2,
	       "live: shaper: the status read only for the listed (scanned) indices");
	expect(e1 && e1->thr == 1 && e1->have && e0 && e0->thr == 0 && e2 && e2->have && e2->thr == -1 && SH.measurable == 1,
	       "live: shaper: verdicts — 1 throttling, 0 idle, 2 not measurable (all zero)");
	j = sh_json();
	expect(strstr(j, "{\"idx\":1,\"queue\":2,\"tcont\":1,\"sbin\":16,\"mode\":1,\"cir\":1250000,\"pir\":2500000,\"cbs\":2000,"
			    "\"pbs\":4000,\"capped\":true,\"pass0\":0,\"pass1\":1,\"src0\":1001,\"src1\":0,\"tbc0\":100,\"tbc1\":3000,\"col\":1,"
			    "\"qosl\":1514,\"ts_tacc\":4321,\"fill0_pm\":50,\"fill1_pm\":750,\"throttling\":true,\"samples\":1,\"throttled\":1,"
			    "\"samples_1h\":1,\"throttled_1h\":1}") != NULL, "live: shaper: json of a throttling shaper (fill per mille of cbs / pbs)");
	expect(strstr(j, "{\"idx\":2,\"queue\":null,\"tcont\":null,") != NULL &&
	       strstr(j, "\"pass0\":0,\"pass1\":0,\"src0\":0,") != NULL &&
	       strstr(j, "\"fill0_pm\":null,\"fill1_pm\":null,\"throttling\":null,\"samples\":0,\"throttled\":0,\"samples_1h\":0") != NULL,
	       "live: shaper: json of an unmeasurable shaper: the words as read, fill and verdict null, no sample counted");
	expect(strstr(j, "\"idx\":0,\"queue\":0,\"tcont\":0,\"sbin\":8,\"mode\":1,\"cir\":312500000,\"pir\":312500000,") != NULL &&
	       strstr(j, "\"capped\":false,") != NULL && strstr(j, "\"fill0_pm\":1000,\"fill1_pm\":500,\"throttling\":false") != NULL,
	       "live: shaper: json of an uncapped upstream shaper");
	expect(strstr(j, "{\"t_ms\":60000,\"scan_t_ms\":60000,\"ticks\":1,\"scans\":1,\"window\":60,\"measurable\":true,\"enabled\":6,"
			    "\"skipped\":0,\"calls\":") == j && strstr(j, "\"errors\":[],\"shapers\":[{") != NULL,
	       "live: shaper: section head");

	/* the schedule: no scan on ticks 2..10, one on tick 11; a MIB reset owes the next 3 */
	n_cfg = G.n_cfg;
	for (u32 t = 2; t <= 10; t++) ngd_sh_tick(&SH, 60000ull * t);
	expect(G.n_cfg == n_cfg && G.n_st == 3 * 10 && SH.scans == 1, "live: shaper: ticks 2..10 read the list, no scan");
	ngd_sh_tick(&SH, 60000ull * 11);
	expect(G.n_cfg == n_cfg + 256 && SH.scans == 2 && SH.scan_t_ms == 660000, "live: shaper: a rescan every 10 ticks");
	ngd_sh_rescan(&SH, NGD_SH_RESCAN_AFTER_RESET);
	n_cfg = G.n_cfg;
	for (u32 t = 12; t <= 15; t++) ngd_sh_tick(&SH, 60000ull * t);
	expect(G.n_cfg == n_cfg + 3 * 256 && SH.scans == 5, "live: shaper: after a MIB reset a scan at each of the next 3 ticks, then none");

	/* the counters: since start and over the last 60 ticks */
	e1 = sh_ent(1);
	expect(e1 && e1->samples == 15 && e1->throttled == 15, "live: shaper: since-start counters across rescans (same index)");
	for (u32 t = 16; t <= 70; t++) ngd_sh_tick(&SH, 60000ull * t);
	G.sh_w[1][NGD_SH_QOSL] = 0;                     /* the upload stops */
	for (u32 t = 71; t <= 80; t++) ngd_sh_tick(&SH, 60000ull * t);
	e1 = sh_ent(1);
	j = sh_json();
	expect(e1 && e1->samples == 80 && e1->throttled == 70 && strstr(j, "\"samples\":80,\"throttled\":70,\"samples_1h\":60,\"throttled_1h\":50}"),
	       "live: shaper: the last hour = the last 60 ticks (50 of them throttling)");
	e0 = sh_ent(0);
	expect(e0 && e0->samples == 80 && e0->throttled == 0, "live: shaper: an idle shaper samples without throttling");

	/* a rescan: a shaper gone, one new; counters follow the index */
	G.sh_en[2] = false;
	g_shaper(9, 100000, 100000, 1000, 1000, 9);     /* on queue 1's input (port 0, T-CONT 0) */
	ngd_sh_rescan(&SH, 1);
	ngd_sh_tick(&SH, 60000ull * 81);
	expect(SH.n == 3 && !sh_ent(2) && sh_ent(9) && sh_ent(9)->queue == 1 && sh_ent(9)->tcont == 0 && sh_ent(9)->samples == 1 &&
	       sh_ent(1)->samples == 81, "live: shaper: a rescan drops a disabled shaper, adds a new one from 0, keeps the others' counters");

	/* errors: a refusing status read, an answer about another index */
	G.sh_code[1] = -5;
	G.sh_index_off[0] = 1;
	ngd_sh_tick(&SH, 60000ull * 82);
	j = sh_json();
	expect(!sh_ent(1)->have && sh_ent(1)->thr == -1 && sh_ent(1)->samples == 81 && !sh_ent(0)->have &&
	       strstr(j, "\"errors\":[\"parse:gpetbssg\",\"code:gpetbssg\"]") != NULL &&
	       strstr(j, "{\"idx\":1,\"queue\":2,\"tcont\":1,\"sbin\":16,\"mode\":1,\"cir\":1250000,\"pir\":2500000,\"cbs\":2000,\"pbs\":4000,"
			    "\"capped\":true,\"pass0\":null,") != NULL, "live: shaper: a failed read is null and named in errors");
	G.sh_code[1] = 0;
	G.sh_index_off[0] = 0;

	/* the transport dying mid-scan: the old list kept, the scan owed, the reads null */
	G.calls = 0;
	G.dead_after = 100;
	n_cfg = G.n_st;
	ngd_sh_rescan(&SH, 1);
	ngd_sh_tick(&SH, 60000ull * 83);
	j = sh_json();
	expect(SH.n == 3 && sh_ent(9) && !SH.scanned_now && SH.rescan_owed == 1 && SH.measurable == -1 && !sh_ent(9)->have &&
	       strstr(j, "\"errors\":[\"transport:gpetbscg\"]") && G.n_st == n_cfg,
	       "live: shaper: a dead transport keeps the list, owes the scan, sends nothing more");
	G.dead_after = 0;
	ngd_sh_tick(&SH, 60000ull * 84);
	expect(SH.scanned_now && SH.rescan_owed == 0 && SH.measurable == 1, "live: shaper: the owed scan runs at the next tick");

	/* a scan reply about another index is not that shaper: never listed, never read */
	g_model();
	G.sh_index_off[2] = 256;                        /* gpetbscg 2 answers index=258 */
	ngd_sh_init(&SH, g_call, NULL, shreply, sizeof shreply);
	ngd_sh_tick(&SH, 1000);
	expect(SH.n == 2 && !sh_ent(2) && G.st_max <= 1 && G.n_st == 2, "live: shaper: only an index the scan confirmed is ever read");

	/* 7.5.1 (every status word zero): measurable false */
	g_model();
	for (u32 i = 0; i < 256; i++) memset(G.sh_w[i], 0, sizeof G.sh_w[i]);
	ngd_sh_init(&SH, g_call, NULL, shreply, sizeof shreply);
	ngd_sh_tick(&SH, 1000);
	j = sh_json();
	expect(SH.n == 3 && SH.measurable == 0 && strstr(j, "\"measurable\":false,") && !strstr(j, "\"throttling\":true") &&
	       !strstr(j, "\"throttling\":false"), "live: shaper: on 7.5.1 (all words zero) nothing is measurable");

	/* no shaper enabled: no T-CONT / queue walk */
	g_reset();
	ngd_sh_init(&SH, g_call, NULL, shreply, sizeof shreply);
	ngd_sh_tick(&SH, 1000);
	expect(SH.n == 0 && G.n_cfg == 256 && G.n_tc == 0 && G.n_qcfg == 0 && G.n_st == 0 && SH.measurable == -1 &&
	       strstr(sh_json(), "\"enabled\":0,\"skipped\":0,") != NULL, "live: shaper: no shaper enabled = 256 commands, no attribution walk");

	/* the cap: 40 capped shapers, 32 listed (lowest index first), 8 skipped */
	g_reset();
	for (u32 i = 0; i < 40; i++) g_shaper(i, 1000000, 1000000, 1000, 1000, 1000);
	ngd_sh_init(&SH, g_call, NULL, shreply, sizeof shreply);
	ngd_sh_tick(&SH, 1000);
	expect(SH.n == NGD_SH_MAX && SH.skipped == 8 && SH.enabled == 40 && SH.e[31].idx == 31 && G.n_st == 32,
	       "live: shaper: at most 32 listed, the rest counted in skipped");
	{                                               /* the whole section through a small chunked buffer: byte-identical */
		static char full[65536];
		u32 n;
		strlcpy(full, sh_json(), sizeof full);
		n = (u32)strlen(full);
		struct ngd_live_out o;
		static char c[700];
		sb_init(&o.sb, c, sizeof c);
		o.flush = small_flush;
		o.ctx = NULL;
		o.err = 0;
		small_len = 0;
		ngd_sh_body(&o, &SH);
		small_flush(&o);
		expect(n > 8192 && small_len == n && !memcmp(full, small_all, n) && !o.err,
		       "live: shaper: 32 shapers through a 700-byte chunked buffer, byte-identical");
	}
	/* the SLOW body carries it; the FAST body does not */
	fill(5, 5);
	L.slow_extra = ngd_sh_body_hook;
	L.slow_extra_arg = &SH;
	{
		u32 n = render(big, sizeof big, NGD_LIVE_RING_SLOW, 0, false, 60000, 0);
		u32 m = render(big + 600000, 600000, NGD_LIVE_RING_FAST, 0, false, 60000, 0);
		big[n] = 0;
		big[600000 + m] = 0;
		expect(n && strstr(big, "]},\"shaper_state\":{\"t_ms\":1000,") && strstr(big, "]},\"tcont_grant\":null,\"gtc_totals\":null}") &&
		       big[n - 1] == '}' && !strstr(big + 600000, "shaper_state") && !strstr(big + 600000, "tcont_grant") &&
		       !strstr(big + 600000, "gtc_totals"),
		       "live: shaper: the SLOW body carries shaper_state, tcont_grant then gtc_totals (W1184), the FAST body none");
	}
	L.slow_extra = NULL;
	{
		u32 n = render(big, sizeof big, NGD_LIVE_RING_SLOW, 0, false, 60000, 0);
		big[n] = 0;
		expect(n && strstr(big, ",\"shaper_state\":null,\"tcont_grant\":null,\"gtc_totals\":null}") != NULL,
		       "live: shaper: no sampler hooked = null (and no tcont_grant reader, no GTC totals = null)");
	}
}

/*@ ---------------------------------------------------------------------------------------------- W1184: the GTC error totals */
/* a gtctcg reply as the driver prints it (drv_onu_cli.c gtc_total_counter_get's format), the six counted fields set */
static const char *gtot_reply(char *b, u32 cap, int err, u64 bip, u64 hc, u64 hu, u64 fb, u64 fc, u64 fu)
{
	snprintf(b, cap, "errorcode=%d bip=%llu hec_error_corr=%llu hec_error_uncorr=%llu bwmap_error_corr=0 bwmap_error_uncorr=0 "
		 "fec_error_corr=%llu fec_words_corr=%llu fec_words_uncorr=%llu fec_words_total=9999 fec_seconds=0 "
		 "tx_gem_frames_total=0 tx_gem_bytes_total=0 tx_gem_idle_frames_total=0 rx_gem_frames_total=0 rx_gem_bytes_total=0 "
		 "rx_gem_frames_dropped=0 omci_drop=0 drop=0 rx_oversized_frames=0 allocations_total=0 allocations_lost=0 \r\n", err,
		 (unsigned long long)bip, (unsigned long long)hc, (unsigned long long)hu, (unsigned long long)fb,
		 (unsigned long long)fc, (unsigned long long)fu);
	return b;
}

static u32 gtot_render(const struct ngd_gtot *g, char *buf, u32 cap)
{
	struct ngd_live_out o;
	sb_init(&o.sb, buf, cap);
	o.flush = NULL;
	o.ctx = NULL;
	o.err = 0;
	ngd_gtot_body(&o, g);
	buf[o.sb.len < cap ? o.sb.len : cap - 1] = 0;
	return sb_ok(&o.sb) ? o.sb.len : 0;
}

static void t_gtot(void)
{
	static struct ngd_gtot GT, R;
	char b[1024], j[1024], s[512];
	u64 t;
	memset(&GT, 0, sizeof GT);
	gtot_render(&GT, j, sizeof j);
	expect(str_eq(j, "null"), "gtot: null before the first read");
	expect(!ngd_gtot_feed(&GT, gtot_reply(b, sizeof b, -1, 1, 1, 1, 1, 1, 1), 1000) && !GT.have,
	       "gtot: a reply with errorcode != 0 counts nothing");
	expect(!ngd_gtot_feed(&GT, "errorcode=0 bip=5 hec_error_corr=1 \r\n", 1000) && !GT.have,
	       "gtot: a reply without every field counts nothing");
	/* the first read: the registers' values ARE the since-boot counts */
	expect(ngd_gtot_feed(&GT, gtot_reply(b, sizeof b, 0, 7, 3, 2, 100, 0xfffff0, 4), 5000) && GT.have && GT.changed &&
	       GT.total[0] == 7 && GT.total[1] == 3 && GT.total[2] == 2 && GT.total[3] == 100 && GT.total[4] == 0xfffff0 && GT.total[5] == 4 &&
	       GT.since_ms == 5000 && GT.t_ms == 5000 && GT.reads == 1, "gtot: the first read is the since-boot count");
	/* a read with nothing new: not changed (no rewrite of the state file on a clean line) */
	expect(ngd_gtot_feed(&GT, gtot_reply(b, sizeof b, 0, 7, 3, 2, 100, 0xfffff0, 4), 10000) && !GT.changed && GT.reads == 2 &&
	       GT.t_ms == 10000, "gtot: an unchanged read changes nothing");
	/* the 24-bit codeword counter wraps (0xfffff0 -> 0x10: +0x20), the 32-bit HEC wraps from 0xffffffff, bip grows */
	GT.last[1] = 0xffffffffull;
	t = GT.total[1];
	expect(ngd_gtot_feed(&GT, gtot_reply(b, sizeof b, 0, 9, 4, 2, 100, 0x10, 4), 15000) && GT.changed && GT.total[4] == 0xfffff0 + 0x20 &&
	       GT.total[1] == t + 5 && GT.total[0] == 9 && GT.driver_resets == 0, "gtot: a 24-bit and a 32-bit wrap are counted on, not resets");
	/* a 24-bit value above 2^24 from the driver is masked to its width: on a later read and on the first (the seed) */
	{
		struct ngd_gtot F;
		memset(&F, 0, sizeof F);
		expect(ngd_gtot_feed(&GT, gtot_reply(b, sizeof b, 0, 9, 4, 2, 100, 0x1000011, 4), 20000) && GT.total[4] == 0xfffff0 + 0x21 &&
		       GT.last[4] == 0x11 && ngd_gtot_feed(&F, gtot_reply(b, sizeof b, 0, 1, 1, 1, 1, 0x1000005, 1), 1000) &&
		       F.total[4] == 5 && F.last[4] == 5, "gtot: a field is read at its width (24 bits)");
	}
	/* the driver's counters reset by hand (onu gtctcr): bip falls (64-bit), the others fall by more than half their range */
	t = GT.total[0];
	{
		u64 hc = GT.total[1], fb = GT.total[3];
		expect(ngd_gtot_feed(&GT, gtot_reply(b, sizeof b, 0, 2, 1, 0, 5, 3, 0), 25000) && GT.driver_resets == 1 &&
		       GT.total[0] == t + 2 && GT.total[1] == hc + 1 && GT.total[3] == fb + 5,
		       "gtot: a reset of the driver's counters counts the new values from 0: a total never goes down");
	}
	/* the rendering: every name, the bookkeeping */
	gtot_render(&GT, j, sizeof j);
	snprintf(s, sizeof s, "\"bip\":%llu,", (unsigned long long)GT.total[0]);
	expect(strstr(j, "\"t_ms\":25000,\"since_ms\":5000,\"reads\":5,\"restored\":false,\"driver_resets\":1") && strstr(j, s) &&
	       strstr(j, "\"hec_corrected\":") && strstr(j, "\"hec_uncorrected\":") && strstr(j, "\"fec_corrected_bytes\":") &&
	       strstr(j, "\"fec_corrected_codewords\":") && strstr(j, "\"fec_uncorrectable_codewords\":") && j[strlen(j) - 1] == '}',
	       "gtot: the object carries every total and its bookkeeping");
	/* the restart memory: this boot's line restores exactly; another boot's, a damaged one, a total below its register: not */
	u32 n = ngd_gtot_save(s, sizeof s, &GT, "abcdef12-3456-7890-abcd-ef1234567890");
	memset(&R, 0, sizeof R);
	expect(n > 0 && s[n - 1] == '\n' && ngd_gtot_restore(&R, s, n, "abcdef12-3456-7890-abcd-ef1234567890") && R.restored &&
	       R.have && !memcmp(R.total, GT.total, sizeof R.total) && !memcmp(R.last, GT.last, sizeof R.last) && R.reads == GT.reads &&
	       R.since_ms == GT.since_ms && R.t_ms == GT.t_ms && R.driver_resets == GT.driver_resets, "gtot: save + restore round trip");
	memset(&R, 0, sizeof R);
	expect(!ngd_gtot_restore(&R, s, n, "00000000-3456-7890-abcd-ef1234567890") && !R.have, "gtot: another boot's line is refused");
	expect(!ngd_gtot_restore(&R, s, n - 1, "abcdef12-3456-7890-abcd-ef1234567890") && !R.have, "gtot: a line without its end is refused");
	expect(!ngd_gtot_restore(&R, s, n, "") && !R.have, "gtot: an unreadable boot id does not take a boot's line");
	{
		struct ngd_gtot D = GT;
		char d[512];
		D.total[0] = D.last[0] - 1u;            /* bip's total below its register: damaged */
		u32 dn = ngd_gtot_save(d, sizeof d, &D, "abcdef12-3456-7890-abcd-ef1234567890");
		expect(dn > 0 && !ngd_gtot_restore(&R, d, dn, "abcdef12-3456-7890-abcd-ef1234567890") && !R.have,
		       "gtot: a total below its register is refused (damaged)");
	}
	{
		struct ngd_gtot Z;
		memset(&Z, 0, sizeof Z);
		Z.have = true;
		n = ngd_gtot_save(s, sizeof s, &Z, "");
		memset(&R, 0, sizeof R);
		expect(n > 0 && !strncmp(s, "gtc_totals 1 - ", 15) && ngd_gtot_restore(&R, s, n, "") && R.have,
		       "gtot: without a boot id the line says '-' and only an unreadable id takes it");
	}
	/* a restored state goes on from its registers (a daemon restart in the same boot) */
	R = GT;
	R.restored = true;
	t = R.total[5];
	expect(ngd_gtot_feed(&R, gtot_reply(b, sizeof b, 0, 2, 1, 0, 5, 3, 10), 30000) && R.total[5] == t + 10 && R.restored,
	       "gtot: a restored state counts on from its last read");
	/* the field table: the widths and the driver names the totals are fed from */
	expect(ngd_gtot_fields[0].width == 64 && ngd_gtot_fields[4].width == 24 && ngd_gtot_fields[5].width == 24 &&
	       ngd_gtot_fields[1].width == 32 && str_eq(ngd_gtot_fields[3].field, "fec_error_corr") &&
	       str_eq(ngd_gtot_fields[5].field, "fec_words_uncorr"), "gtot: the field table (widths, driver names)");
}

#if !defined(__mips__)
static struct ngd_gtot gtot_g;
static void gtot_golden_hook(struct ngd_live_out *o, const void *arg)
{
	ngd_gtot_body(o, arg);
}

static void gtot_golden(void)
{
	char b[1024];
	memset(&gtot_g, 0, sizeof gtot_g);
	ngd_gtot_feed(&gtot_g, gtot_reply(b, sizeof b, 0, 12, 3, 1, 400, 20, 2), 61000);
	ngd_gtot_feed(&gtot_g, gtot_reply(b, sizeof b, 0, 15, 3, 1, 480, 24, 2), 66000);
	L.slow_gtot = gtot_golden_hook;
	L.slow_gtot_arg = &gtot_g;
}

static struct ngd_tcg tcg_g;
static void tcg_golden_hook(struct ngd_live_out *o, const void *arg)
{
	ngd_tcg_body(o, arg, 123456, 97);
}

static void tcg_golden(void)
{
	if (ngd_tcg_parse(tcg_fibre, sizeof tcg_fibre - 1, &tcg_g)) {
		tcg_g.r[2].slot = 32;                     /* one null slot in the golden document too */
		L.slow_tcg = tcg_golden_hook;
		L.slow_tcg_arg = &tcg_g;
	}
}

/* the golden documents' shaper_state: the model's three listed shapers after two ticks (throttling, idle, not measurable) */
static void sh_golden(void)
{
	g_model();
	ngd_sh_init(&SH, g_call, NULL, shreply, sizeof shreply);
	ngd_sh_tick(&SH, 60000);
	ngd_sh_tick(&SH, 120000);
	SH.cost_us = 4321;
	L.slow_extra = ngd_sh_body_hook;
	L.slow_extra_arg = &SH;
}
#endif

/*@ ---------------------------------------------------------------------------------------------- W1269: the PON tree */
#include "tree_load_cases.h"

static void tree_o5(struct ngd_tree *T, u64 t, u32 mx)
{
	ngd_tree_feed(T, t, 5, true, 0x00260000u | mx, 500u);
}

static void t_tree(void)
{
	struct ngd_tree T;
	u32 bad = 0;
	/* the extent: (MAX + 1) x 1000 / 19440, floored; the word's validity */
	expect(ngd_tree_extent_pm(0x00264befu) == 1000 && ngd_tree_extent_pm(0x000027f3u) == 526 &&
	       ngd_tree_extent_pm(0x00004b2cu) == 989 && ngd_tree_extent_pm(0x00004b2du) == 990 &&
	       ngd_tree_extent_pm(0x00000000u) == 0, "live: tree: extent = (MAX + 1) x 1000 / 19440, floored");
	expect(ngd_tree_extent_pm(0xffff0000u) == NGD_LIVE_NULL && ngd_tree_extent_pm(0x00004bf0u) == NGD_LIVE_NULL &&
	       ngd_tree_extent_pm(0x00110010u) == NGD_LIVE_NULL && ngd_tree_extent_pm(0x00100010u) == 0,
	       "live: tree: no BW map since the reset, MAX past the frame, MIN above MAX: null");
	/*@ W1282: the value is the driver's latch (gtc_alarm, DEVIATIONS B55) — the sampler sends no register read at all */
	expect(ngd_live_verb_forbidden("onurg") && ngd_live_verb_forbidden("onu_register_get"),
	       "live: tree: onurg is forbidden without exception (the latch comes from gtc_alarm)");
	/* a session: unknown until PIN_N reads over PIN_MS at the frame end, then pinned; one low read makes it varies for good */
	memset(&T, 0, sizeof T);
	expect(ngd_tree_class(&T) == NGD_LIVE_NULL, "live: tree: no session before an O5 read: class null");
	tree_o5(&T, 1000, 0x4bef);
	expect(T.now_pm == 1000 && ngd_tree_class(&T) == NGD_TREE_UNKNOWN, "live: tree: one read at the frame end is unknown");
	tree_o5(&T, 1000 + NGD_TREE_PIN_MS - 1u, 0x4bef);
	expect(ngd_tree_class(&T) == NGD_TREE_UNKNOWN, "live: tree: pinned needs PIN_MS between the first and the last read");
	tree_o5(&T, 1000 + NGD_TREE_PIN_MS, 0x4b6f);
	expect(ngd_tree_class(&T) == NGD_TREE_PINNED && T.now_pm == 993, "live: tree: every read at the frame end over PIN_MS: pinned");
	ngd_tree_feed(&T, 40000, 5, true, 0x00002000u, NGD_TREE_FRESH_MS + 1u);
	ngd_tree_feed(&T, 40200, 5, false, 0x00002000u, 0u);
	ngd_tree_feed(&T, 40500, 5, true, 0xffff0000u, 0u);
	expect(ngd_tree_class(&T) == NGD_TREE_PINNED && T.now_pm == NGD_LIVE_NULL && T.n_valid == 3,
	       "live: tree: a stale latch (the driver stopped resetting), no latch, or an invalid word is not counted");
	ngd_tree_feed(&T, 40700, 5, true, 0x00264befu, NGD_TREE_FRESH_MS);
	expect(T.now_pm == 1000 && T.n_valid == 4, "live: tree: a latch exactly FRESH_MS old still counts");
	ngd_tree_feed(&T, 41000, -1, true, 0x00000100u, 0u);
	expect(ngd_tree_class(&T) == NGD_TREE_PINNED && T.now_pm == NGD_LIVE_NULL && T.n_valid == 4,
	       "live: tree: an unknown PLOAM state neither counts nor ends the session");
	tree_o5(&T, 42000, 0x2000);
	expect(ngd_tree_class(&T) == NGD_TREE_VARIES && T.now_pm == 421, "live: tree: a read below the floor: varies");
	for (u32 i = 0; i < 100; i++) tree_o5(&T, 43000 + 1000u * i, 0x4bef);
	expect(ngd_tree_class(&T) == NGD_TREE_VARIES, "live: tree: varies is sticky for the session");
	ngd_tree_feed(&T, 200000, 2, false, 0u, 0u);
	expect(ngd_tree_class(&T) == NGD_LIVE_NULL && T.now_pm == NGD_LIVE_NULL && ngd_tree_max_pm(&T, 200000) == NGD_LIVE_NULL,
	       "live: tree: out of O5: class, extent and window null");
	tree_o5(&T, 201000, 0x4bef);
	expect(ngd_tree_class(&T) == NGD_TREE_UNKNOWN, "live: tree: a new O5 session starts unknown");
	memset(&T, 0, sizeof T);
	tree_o5(&T, 0, 0x4b2d);                           /* 990: the floor itself */
	tree_o5(&T, NGD_TREE_PIN_MS, 0x4b2d);
	expect(ngd_tree_class(&T) == NGD_TREE_PINNED, "live: tree: 990 per mille is at the frame end (the floor is not below it)");
	tree_o5(&T, NGD_TREE_PIN_MS + 1000u, 0x4b2c);    /* 989 */
	expect(ngd_tree_class(&T) == NGD_TREE_VARIES, "live: tree: 989 per mille is below the floor");
	/* the rolling window: the highest extent of the reads younger than WIN_MS */
	memset(&T, 0, sizeof T);
	tree_o5(&T, 0, 0x4600);                           /* 921 */
	tree_o5(&T, 10000, 0x2000);                       /* 421 */
	expect(ngd_tree_max_pm(&T, 10000) == 921 && ngd_tree_max_pm(&T, NGD_TREE_WIN_MS - 1u) == 921 &&
	       ngd_tree_max_pm(&T, NGD_TREE_WIN_MS) == 421 && ngd_tree_max_pm(&T, 10000 + NGD_TREE_WIN_MS) == NGD_LIVE_NULL,
	       "live: tree: the window's highest, a read older than WIN_MS dropped");
	memset(&T, 0, sizeof T);
	for (u32 i = 0; i < 3u * NGD_TREE_RING; i++) tree_o5(&T, 1000u * i, i == 3u * NGD_TREE_RING - 5u ? 0x3000u : 0x1000u);
	expect(T.n == NGD_TREE_RING && ngd_tree_max_pm(&T, 1000u * (3u * NGD_TREE_RING - 1u)) == 632,
	       "live: tree: the window over a wrapped ring");
	/*@ the real captures (port_scoping/scripts/tree_load_fixture.py): every capture gets the class read off its values */
	{
		static const char *const cls[] = { "unknown", "varies", "pinned" };
		const char *lid[32];
		s32 lcls[32];
		u32 nl = 0, ncap = 0, nv = 0, np = 0;
		u32 n = (u32)ARRAY_LEN(tree_cases);
		for (u32 i = 0; i < n;) {
			u32 j = i;
			memset(&T, 0, sizeof T);
			while (j < n && str_eq(tree_cases[j].cap, tree_cases[i].cap)) {
				ngd_tree_feed(&T, tree_cases[j].t_ms, tree_cases[j].ploam, true, tree_cases[j].word, tree_cases[j].age_ms);
				j++;
			}
			s32 c = ngd_tree_class(&T), e = tree_cases[i].expect;
			if (c == NGD_LIVE_NULL) c = NGD_TREE_UNKNOWN;     /* a capture that ends out of O5 */
			if (c != e) {
				bad++;
				SAY("info live: tree: capture %s (line %s): %s, expected %s\n", tree_cases[i].cap, tree_cases[i].line,
				    cls[c], cls[e]);
			}
			u32 l = 0;
			while (l < nl && !str_eq(lid[l], tree_cases[i].line)) l++;
			if (l == nl && nl < ARRAY_LEN(lid)) { lid[nl] = tree_cases[i].line; lcls[nl++] = NGD_TREE_UNKNOWN; }
			if (l < nl && (c == NGD_TREE_VARIES || (c == NGD_TREE_PINNED && lcls[l] == NGD_TREE_UNKNOWN))) lcls[l] = c;
			ncap++;
			i = j;
		}
		for (u32 l = 0; l < nl; l++) { nv += lcls[l] == NGD_TREE_VARIES; np += lcls[l] == NGD_TREE_PINNED; }
		expect(n >= 200 && ncap >= 80 && nl >= 17, "live: tree: the capture fixture is there (>= 200 reads, 80 captures)");
		expect(bad == 0, "live: tree: every real capture gets the class read off its values");
		expect(nv == 5 && np >= 12, "live: tree: 5 lines vary, 12 or more are pinned (W1263 §4.3)");
		SAY("info live: tree: %u captures, %u lines: %u vary, %u pinned\n", ncap, nl, nv, np);
	}
	/* the rows: FAST; the rolling highest and the class kept 24 h, the per-period extent not */
	{
		u32 a = row_of("pon.tree_us_pm"), b = row_of("pon.tree_us_max_pm"), c = row_of("pon.tree_us_class");
		const struct ngd_live_row *R_ = ngd_live_rows;
		expect(a < NGD_LIVE_N && b < NGD_LIVE_N && c < NGD_LIVE_N && R_[a].src == NGD_LS_TREE && R_[b].src == NGD_LS_TREE &&
		       R_[c].src == NGD_LS_TREE && R_[a].op == NGD_OP_TREE_NOW && R_[b].op == NGD_OP_TREE_MAX &&
		       R_[c].op == NGD_OP_TREE_CLASS && R_[a].kind == NGD_LK_GAUGE && R_[b].kind == NGD_LK_STATE &&
		       R_[c].kind == NGD_LK_STATE && R_[a].per == NGD_LIVE_PER_FAST && R_[b].per == NGD_LIVE_PER_FAST &&
		       R_[c].per == NGD_LIVE_PER_FAST && !(R_[a].fl & NGD_LIVE_F_SLOW) && (R_[b].fl & NGD_LIVE_F_SLOW) &&
		       (R_[c].fl & NGD_LIVE_F_SLOW), "live: tree: the three rows' wiring");
	}
}

/*@ ---- W1436: the shared fibre (/proc/driver/onu/pon_load): a fake view file per read, the rows' arithmetic ---- */
struct plv { u64 fec, uss, use, frames, bytes, mc, gen, mode, latched, sweeps, fsum, cb, cn; };

/* the view as the driver prints it (version 2: one key=value per line), parsed as one read at t */
static void pl_at(struct ngd_pl *p, u64 t, const struct plv *v, u32 ver)
{
	char b[1024];
	int n = snprintf(b, sizeof b,
			 "pon_load_version=%u\nploam_state=5\nds_fec=%llu\nus_samples=%llu\nus_extent_pm_sum=%llu\nus_skipped=3\n"
			 "frm_resets=1200\nds_rx_frames=%llu\nds_rx_bytes=%llu\nds_mc_bytes=%llu\nds_mc_gen=%llu\nsweep_mode=%llu\n"
			 "sweep_latched=%llu\nsweep_trips=%llu\nsweep_last_trip=0x%x\nsweeps=%llu\nds_foreign_bps_sum=%llu\n"
			 "ds_closed_bytes=%llu\nds_closed_ns=%llu\n",
			 ver, (unsigned long long)v->fec, (unsigned long long)v->uss, (unsigned long long)v->use,
			 (unsigned long long)v->frames, (unsigned long long)v->bytes, (unsigned long long)v->mc,
			 (unsigned long long)v->gen, (unsigned long long)v->mode, (unsigned long long)v->latched,
			 (unsigned long long)v->latched, v->latched ? 0x40u : 0u, (unsigned long long)v->sweeps,
			 (unsigned long long)v->fsum, (unsigned long long)v->cb, (unsigned long long)v->cn);
	ngd_pl_parse(b, (u32)n, t, p);
}

static void pl_sample(struct ngd_pl_state *S, u64 t, const struct plv *v, s32 cls)
{
	struct ngd_pl p;
	pl_at(&p, t, v, NGD_PL_VERSION);
	ngd_pl_sample(S, &p, cls);
}

static void t_pl(void)
{
	struct ngd_pl_state S;
	struct ngd_pl p;
	struct plv v = { .fec = 1, .uss = 800, .use = 800u * 300u, .frames = 5000000u, .bytes = 0x10000000u, .mc = 7000000u,
			 .gen = 2, .mode = 1, .sweeps = 10, .fsum = 10u * 400000000ull, .cb = 9000000u, .cn = 900000000u };
	/* the view: every field, hex included; another version; a read cut short */
	pl_at(&p, 1000, &v, NGD_PL_VERSION);
	expect(p.ok && p.have == (1u << NGD_PL_N) - 1u && p.v[NGD_PL_SWEEP_LAST_TRIP] == 0 && p.v[NGD_PL_US_SKIPPED] == 3 &&
	       p.v[NGD_PL_RX_BYTES] == 0x10000000u && p.v[NGD_PL_CLOSED_NS] == 900000000u, "live: pl: the version-2 view parsed");
	pl_at(&p, 1000, &v, 3);
	expect(!p.ok && !p.have, "live: pl: a view of another version is not read");
	{
		static const char cut[] = "pon_load_version=2\nds_mc_bytes=5\nds_rx_frames=99999999999\nfoo=1\nbar\nds_mc_gen=7";
		ngd_pl_parse(cut, (u32)strlen(cut), 5, &p);
		expect(p.ok && p.have == 1u << NGD_PL_MC_BYTES && p.v[NGD_PL_MC_BYTES] == 5,
		       "live: pl: an out-of-range 32-bit register, unknown keys and a last line cut short are not read");
	}
	/* the first read: no difference yet; the sweep's state needs one read */
	ngd_pl_init(&S);
	pl_sample(&S, 10000, &v, NGD_TREE_VARIES);
	expect(S.us_mean_pm == NGD_LIVE_NULL && S.own_ds_kbps == NGD_LIVE_NULL && S.mc_ds_kbps == NGD_LIVE_NULL &&
	       S.tree_ds_pm == NGD_LIVE_NULL && S.tree_ds_max_pm == NGD_LIVE_NULL && S.sweep_state == 1,
	       "live: pl: the first read: every difference null, the sweep measuring");
	/* steady state, 1 s: 8 windows of 250 permille; 1,000 frames, 1,000,000 payload bytes, 200,000 of them multicast */
	v.uss += 8; v.use += 8u * 250u; v.frames += 1000u; v.bytes += 1000000u; v.mc += 200000u;
	pl_sample(&S, 11000, &v, NGD_TREE_VARIES);
	expect(S.us_mean_pm == 250 && S.own_ds_kbps == 6440 && S.mc_ds_kbps == 1600 && S.tree_ds_pm == NGD_LIVE_NULL,
	       "live: pl: steady state: upstream mean 250, own (payload + 5 per frame - multicast) x 8 / ms, multicast; no sweep: null");
	/* the class pinned: no upstream mean; no window sampled: null */
	v.uss += 8; v.use += 8u * 990u;
	pl_sample(&S, 12000, &v, NGD_TREE_PINNED);
	expect(S.us_mean_pm == NGD_LIVE_NULL && S.own_ds_kbps == 0 && S.mc_ds_kbps == 0, "live: pl: the OLT hands out the whole "
	       "frame (pinned): the upstream mean is null; nothing received: 0 kbit/s");
	pl_sample(&S, 13000, &v, NGD_TREE_VARIES);
	expect(S.us_mean_pm == NGD_LIVE_NULL, "live: pl: no upstream window sampled in the tick: null");
	/* ds_rx_bytes wraps at 2^32 */
	v.bytes = 0xffff0000u;
	pl_sample(&S, 14000, &v, NGD_TREE_VARIES);
	expect(S.own_ds_kbps == NGD_LIVE_NULL, "live: pl: bytes jumping by more than the line carries in 1 s: a new epoch, null");
	v.bytes = 0x0001fff0u; v.frames += 100u;          /* + 0x2fff0 = 196,592 bytes through the wrap */
	pl_sample(&S, 15000, &v, NGD_TREE_VARIES);
	expect(S.own_ds_kbps == (s32)((196592u + 500u) * 8u / 1000u), "live: pl: a 32-bit wrap of ds_rx_bytes is carried on");
	/* the multicast ports changed: one difference skipped (own too: it subtracts it) */
	v.mc += 999999999u; v.gen++; v.bytes += 1000u; v.frames += 1u;
	pl_sample(&S, 16000, &v, NGD_TREE_VARIES);
	expect(S.mc_ds_kbps == NGD_LIVE_NULL && S.own_ds_kbps == NGD_LIVE_NULL, "live: pl: ds_mc_gen moved: multicast and own null");
	v.mc += 125000u; v.bytes += 250000u; v.frames += 200u;
	pl_sample(&S, 17000, &v, NGD_TREE_VARIES);
	expect(S.mc_ds_kbps == 1000 && S.own_ds_kbps == (s32)((250000u + 1000u - 125000u) * 8u / 1000u),
	       "live: pl: the next difference after a multicast change counts again");
	/* multicast a little above the accepted total (two counting points): own 0; far above: null */
	v.mc += 102000u; v.bytes += 99500u; v.frames += 100u;
	pl_sample(&S, 18000, &v, NGD_TREE_VARIES);
	expect(S.own_ds_kbps == 0, "live: pl: multicast within 1/20 above the total: own 0");
	v.mc += 200000u; v.bytes += 99500u; v.frames += 100u;
	pl_sample(&S, 19000, &v, NGD_TREE_VARIES);
	expect(S.own_ds_kbps == NGD_LIVE_NULL && S.mc_ds_kbps == 1600, "live: pl: multicast far above the total: own null");
	/* counters that went back: null, never negative */
	v.mc -= 10u; v.uss -= 1u;
	pl_sample(&S, 20000, &v, NGD_TREE_VARIES);
	expect(S.mc_ds_kbps == NGD_LIVE_NULL && S.own_ds_kbps == NGD_LIVE_NULL && S.us_mean_pm == NGD_LIVE_NULL,
	       "live: pl: a counter that went back: null");
	v.frames = 100u;                                  /* the frame counter reset by hand: a new epoch */
	pl_sample(&S, 21000, &v, NGD_TREE_VARIES);
	expect(S.own_ds_kbps == NGD_LIVE_NULL, "live: pl: ds_rx_frames reset: null");
	/* sweeps: none, one, several; FEC on / off; the cap; impossible */
	v.cb += 1250000u; v.cn += 100000000u;             /* closed intervals moved but no sweep completed */
	pl_sample(&S, 22000, &v, NGD_TREE_VARIES);
	expect(S.tree_ds_pm == NGD_LIVE_NULL, "live: pl: no sweep completed in the tick: tree_ds_pm null");
	v.sweeps += 1u; v.fsum += 500000000u; v.cb += 1250000u; v.cn += 100000000u;   /* own 100,000 + foreign 500,000 kbit/s */
	pl_sample(&S, 23000, &v, NGD_TREE_VARIES);
	expect(S.tree_ds_pm == 600000 * 1000 / 2329728 && S.tree_ds_max_pm == S.tree_ds_pm,
	       "live: pl: one sweep: (own in the closed intervals + foreign) over the FEC-on capacity");
	v.fec = 0; v.sweeps += 1u; v.fsum += 500000000u; v.cb += 1250000u; v.cn += 100000000u;
	pl_sample(&S, 24000, &v, NGD_TREE_VARIES);
	expect(S.tree_ds_pm == 600000 * 1000 / 2486400, "live: pl: FEC off: the larger capacity");
	v.fec = 1; v.sweeps += 3u; v.fsum += 1200000000u; v.cb += 3750000u; v.cn += 300000000u;   /* foreign mean 400,000 */
	pl_sample(&S, 25000, &v, NGD_TREE_VARIES);
	expect(S.tree_ds_pm == 500000 * 1000 / 2329728 && S.tree_ds_max_pm == 600000 * 1000 / 2329728,
	       "live: pl: several sweeps: their mean foreign rate; the window keeps the highest");
	v.sweeps += 1u; v.fsum += 2400000000ull; v.cb += 1250000u; v.cn += 100000000u;   /* 2,500,000 kbit/s: above the capacity */
	pl_sample(&S, 26000, &v, NGD_TREE_VARIES);
	expect(S.tree_ds_pm == 1000 && S.tree_ds_max_pm == 1000, "live: pl: above the capacity: 1000");
	v.sweeps += 1u; v.fsum += 2600000000ull; v.cb += 1250000u; v.cn += 100000000u;   /* beyond what the line carries */
	pl_sample(&S, 27000, &v, NGD_TREE_VARIES);
	expect(S.tree_ds_pm == NGD_LIVE_NULL, "live: pl: a rate the line cannot carry: null");
	expect(ngd_pl_tree_ds_max_pm(&S, 26000 + NGD_TREE_WIN_MS) == NGD_LIVE_NULL &&
	       ngd_pl_tree_ds_max_pm(&S, 25000 + NGD_TREE_WIN_MS) == 1000, "live: pl: the window drops values older than WIN_MS");
	/*@ W1437 PL2: the figure HELD — a read with no new figure keeps the last one until it is NGD_PL_TREE_HOLD_MS old; the next
	   figure covers everything since the read the last one was computed to; only fresh figures enter the peak window */
	{
		struct ngd_pl_state H;
		struct plv w = v;

		w.fec = 1; w.mode = 1; w.latched = 0;
		ngd_pl_init(&H);
		pl_sample(&H, 40000, &w, NGD_TREE_VARIES);
		w.sweeps += 8u; w.fsum += 8u * 500000000ull; w.cb += 1250000u; w.cn += 100000000u;
		pl_sample(&H, 41000, &w, NGD_TREE_VARIES);
		expect(H.tree_ds_pm == 600000 * 1000 / 2329728, "live: pl: held: a figure");
		w.cb += 1250000u; w.cn += 100000000u;
		pl_sample(&H, 42000, &w, NGD_TREE_VARIES);
		expect(H.tree_ds_pm == 600000 * 1000 / 2329728 && H.n == 1, "live: pl: held: no new figure in the read: the last one");
		pl_sample(&H, 41000 + NGD_PL_TREE_HOLD_MS + 1, &w, NGD_TREE_VARIES);
		expect(H.tree_ds_pm == NGD_LIVE_NULL, "live: pl: held: older than the hold: null");
		w.sweeps += 2u; w.fsum += 2u * 400000000ull; w.cb += 1250000u; w.cn += 100000000u;
		pl_sample(&H, 47000, &w, NGD_TREE_VARIES);
		expect(H.tree_ds_pm == 500000 * 1000 / 2329728 && H.n == 2,
		       "live: pl: held: the next figure covers the closed intervals since the last figure's read");
	}
	/* the sweep latched by a safety check: state 2, no sweep, no figure */
	v.mode = 0; v.latched = 1;
	pl_sample(&S, 28000, &v, NGD_TREE_VARIES);
	expect(S.sweep_state == 2 && S.tree_ds_pm == NGD_LIVE_NULL, "live: pl: the sweep latched: state 2, tree_ds_pm null");
	v.latched = 0;
	pl_sample(&S, 29000, &v, NGD_TREE_VARIES);
	expect(S.sweep_state == 0, "live: pl: the sweep off: state 0");
	/* another version mid-run: every row null; the next version-2 read is a first read again */
	pl_at(&p, 30000, &v, 3);
	ngd_pl_sample(&S, &p, NGD_TREE_VARIES);
	expect(S.sweep_state == NGD_LIVE_NULL && S.own_ds_kbps == NGD_LIVE_NULL, "live: pl: a read of another version: null");
	pl_sample(&S, 31000, &v, NGD_TREE_VARIES);
	expect(S.own_ds_kbps == NGD_LIVE_NULL && S.sweep_state == 0, "live: pl: after it, a first read again");
	/* a minute between two samples (no page open): exact when only one difference fits the frames' payload ... */
	v.frames += 1000000u; v.bytes = (v.bytes + 3000000000u) & 0xffffffffu; v.mc += 30000000u;
	pl_sample(&S, 91000, &v, NGD_TREE_VARIES);
	expect(S.own_ds_kbps == (s32)((3000000000ull + 5000000u - 30000000u) * 8u / 60000u),
	       "live: pl: a minute's gap, one wrap at most possible: exact");
	/* ... null where two would fit (more than 2^32 bytes could have passed), exact with the 1-s reads in between */
	v.frames += 10200000u; v.bytes = (v.bytes + 15000000000ull) & 0xffffffffu; v.mc += 30000000u;
	pl_sample(&S, 151000, &v, NGD_TREE_VARIES);
	expect(S.own_ds_kbps == NGD_LIVE_NULL, "live: pl: a minute's gap at 2 Gbit/s without the reads between: null");
	for (u32 i = 1; i <= 60u; i++) {
		v.frames += 170000u;
		v.bytes = (v.bytes + 250000000u) & 0xffffffffu;
		if (i < 60u) {
			pl_at(&p, 151000u + 1000u * i, &v, NGD_PL_VERSION);
			ngd_pl_keep(&S, &p);
		}
	}
	v.mc += 30000000u;
	pl_sample(&S, 211000, &v, NGD_TREE_VARIES);
	expect(S.own_ds_kbps == (s32)((60ull * (250000000u + 850000u) - 30000000u) * 8u / 60000u),
	       "live: pl: a minute at 2 Gbit/s with the 1-s reads between: exact");
	/* the rows' wiring (contract: three of them kept 24 h) */
	{
		static const char *const id[] = { "pon.tree_us_mean_pm", "pon.own_ds_kbps", "pon.mc_ds_kbps", "pon.tree_ds_pm",
						   "pon.tree_ds_max_pm", "pon.sweep_state" };
		static const u8 op[] = { NGD_OP_PL_US_MEAN, NGD_OP_PL_OWN_DS, NGD_OP_PL_MC_DS, NGD_OP_PL_TREE_DS,
					 NGD_OP_PL_TREE_DS_MAX, NGD_OP_PL_SWEEP };
		static const u8 kind[] = { NGD_LK_GAUGE, NGD_LK_GAUGE, NGD_LK_GAUGE, NGD_LK_GAUGE, NGD_LK_STATE, NGD_LK_STATE };
		static const bool slow[] = { true, true, false, true, false, false };
		u32 bad = 0;
		for (u32 i = 0; i < ARRAY_LEN(id); i++) {
			u32 r = row_of(id[i]);
			if (r >= NGD_LIVE_N || ngd_live_rows[r].src != NGD_LS_TREE || ngd_live_rows[r].op != op[i] ||
			    ngd_live_rows[r].kind != kind[i] || ngd_live_rows[r].per != NGD_LIVE_PER_FAST ||
			    !(ngd_live_rows[r].fl & NGD_LIVE_F_SLOW) != !slow[i])
				bad++;
		}
		expect(!bad, "live: pl: the six rows' wiring");
	}
}


/* a gpe_gem_port view as the driver prints it (gpe_gem_port_dump's header and row format); row[i] = {Port-ID,
 * GPIX, OMCI, multicast, decryption, direction}. Returns its length. */ /*@ W1437 (part YL) */
static u32 yl_gp_text(char *b, u32 cap, const u32 (*row)[6], u32 n)
{
	u32 len = (u32)snprintf(b, cap, "GEM PORT ID  GEM PORT IDX  OMCI  MC  ENCRYPT  DIR\n");
	for (u32 i = 0; i < n && len < cap; i++)
		len += (u32)snprintf(b + len, cap - len, "%11d  %12d  %4d  %2d  %7d  %3d\n", (int)row[i][0], (int)row[i][1],
				     (int)row[i][2], (int)row[i][3], (int)row[i][4], (int)row[i][5]);
	return len;
}

/* the owner's four readings — the GEM port view counted, the host lane's sums, and the rows' wiring */ /*@ W1437 (part YL) */
static void t_yl(void)
{
	static const u32 rows[5][6] = {
		{ 1, 0, 1, 0, 0, 3 },          /* the OMCI channel: not a data port */
		{ 1100, 1, 0, 0, 1, 3 },       /* data, both directions, decrypted */
		{ 1101, 2, 0, 0, 0, 2 },       /* data, downstream only, clear */
		{ 1102, 3, 0, 0, 1, 1 },       /* upstream only: not counted */
		{ 4000, 4, 0, 1, 0, 2 },       /* the multicast port: not counted */
	};
	static char gp[1024];
	static const char hl[] = "port=0\npoll=serdes\nspeed=2500\nan=on\nin_sync=yes\ndecision=page\npolls=1200\nsync_losses=9\n"
				 "rekicks=1\nrate_switches=0\nbringups=1\nan_pages=2\nan_fallbacks=0\nsgmii_swaps=0\nlink=up\nlook=none\n"
				 "looks=40\nloss_gone_reread=3\nloss_gone_4ms=1\nloss_gone_12ms=0\nloss_gone_28ms=2\nloss_gone_60ms=0\n"
				 "loss_gone_124ms=1\nloss_down_1s=1\nloss_down_10s=0\nloss_down_longer=1\nloss_down_open=0\n"
				 "rx_code_errors=4294967290\nrx_code_errors_full=0\n";
	struct ngd_hl h;
	s64 v = 0, w = 0, x = 0;
	u32 rw[5][6], n;
	struct ngd_gp g;
	n = yl_gp_text(gp, sizeof gp, rows, 5);
	ngd_gp_parse(gp, n, NGD_GP_FILE, &g);
	expect(g.have && g.ds == 2 && g.ds_enc == 1, "live: yl: downstream data ports counted (not OMCI, not multicast, not "
	       "upstream-only) and the decrypted ones among them");
	n = yl_gp_text(gp, sizeof gp, rows, 0);
	ngd_gp_parse(gp, n, NGD_GP_FILE, &g);
	expect(g.have && g.ds == 0 && g.ds_enc == 0, "live: yl: no GEM port (the header alone): 0 and 0, not null");
	n = yl_gp_text(gp, sizeof gp, rows, 5);
	ngd_gp_parse(gp, n, n + 1u, &g);
	expect(!g.have, "live: yl: a read that filled the buffer (possibly cut) is null");
	ngd_gp_parse(gp, n - 1u, NGD_GP_FILE, &g);
	expect(!g.have, "live: yl: a view whose last line has no newline is null");
	ngd_gp_parse(gp + 1, n - 1u, NGD_GP_FILE, &g);
	expect(!g.have, "live: yl: a text that does not open with the view's header is null");
	ngd_gp_parse("", 0, NGD_GP_FILE, &g);
	expect(!g.have, "live: yl: an absent or empty view is null");
	memcpy(rw, rows, sizeof rw);
	rw[0][5] = 7;
	n = yl_gp_text(gp, sizeof gp, (const u32 (*)[6])rw, 5);
	ngd_gp_parse(gp, n, NGD_GP_FILE, &g);
	expect(!g.have, "live: yl: a direction outside 1-3 makes the whole view null");
	memcpy(rw, rows, sizeof rw);
	rw[3][4] = 2;
	n = yl_gp_text(gp, sizeof gp, (const u32 (*)[6])rw, 5);
	ngd_gp_parse(gp, n, NGD_GP_FILE, &g);
	expect(!g.have, "live: yl: a flag other than 0/1 makes the whole view null");
	{	/* a line of five fields, or seven */
		static const char five[] = "GEM PORT ID  x\n 1 0 0 0 1\n", seven[] = "GEM PORT ID  x\n 1 0 0 0 1 2 9\n";
		ngd_gp_parse(five, sizeof five - 1, NGD_GP_FILE, &g);
		expect(!g.have, "live: yl: a line of five fields is null");
		ngd_gp_parse(seven, sizeof seven - 1, NGD_GP_FILE, &g);
		expect(!g.have, "live: yl: a line of seven fields is null");
	}
	ngd_hl_parse(hl, sizeof hl - 1, &h);
	expect(ngd_hl_value(&h, NGD_OP_HL_RX_ERR, &v) && v == 4294967290ll && ngd_hl_value(&h, NGD_OP_HL_ABSORBED, &w) && w == 7 &&
	       ngd_hl_value(&h, NGD_OP_HL_DOWN, &x) && x == 2, "live: yl: host lane: the 32-bit error count, every loss_gone_* "
	       "class summed (3+1+0+2+0+1), the three loss_down_* summed");
	{
		static const char none[] = "port=-1\npoll=none\nrx_code_errors=0\nloss_gone_reread=0\nloss_down_1s=0\nloss_down_10s=0\n"
					   "loss_down_longer=0\n";
		static const char old[] = "port=0\npoll=serdes\npolls=5\nsync_losses=1\n";                 /* B56 only */
		static const char part[] = "port=0\npoll=sgmii\nloss_gone_reread=1\nloss_down_1s=1\nloss_down_10s=1\n";
		static const char wide[] = "port=0\npoll=fixed\nloss_gone_reread=4294967295\nloss_gone_4ms=2\nloss_down_1s=2147483648\n"
					  "loss_down_10s=1\nloss_down_longer=0\n";
		ngd_hl_parse(none, sizeof none - 1, &h);
		expect(!ngd_hl_value(&h, NGD_OP_HL_RX_ERR, &v) && !ngd_hl_value(&h, NGD_OP_HL_ABSORBED, &v) &&
		       !ngd_hl_value(&h, NGD_OP_HL_DOWN, &v), "live: yl: no host lane (port -1, poll none): every lane row null");
		ngd_hl_parse(old, sizeof old - 1, &h);
		expect(!ngd_hl_value(&h, NGD_OP_HL_RX_ERR, &v) && !ngd_hl_value(&h, NGD_OP_HL_ABSORBED, &v) &&
		       !ngd_hl_value(&h, NGD_OP_HL_DOWN, &v), "live: yl: a driver before the confirmation: null, never 0");
		ngd_hl_parse(part, sizeof part - 1, &h);
		expect(ngd_hl_value(&h, NGD_OP_HL_ABSORBED, &v) && v == 1 && !ngd_hl_value(&h, NGD_OP_HL_DOWN, &v),
		       "live: yl: loss_down without all three lines is null");
		ngd_hl_parse(wide, sizeof wide - 1, &h);
		expect(ngd_hl_value(&h, NGD_OP_HL_ABSORBED, &v) && v == 1 && ngd_hl_value(&h, NGD_OP_HL_DOWN, &w) && w == 1,
		       "live: yl: the sums are published mod 2^31");
		ngd_hl_parse(hl, 40, &h);                     /* cut inside the lines: nothing past the cut */
		expect(!ngd_hl_value(&h, NGD_OP_HL_ABSORBED, &v), "live: yl: a read cut short reads no later line");
	}
	{	/* the rows' wiring */
		static const char *const id[] = { "pon.ds_ports", "pon.ds_ports_enc", "pon.us_refused_ps", "lane.rx_err_ps",
						  "lane.loss_absorbed", "lane.loss_down" };
		static const u8 src[] = { NGD_LS_GEM_PORTS, NGD_LS_GEM_PORTS, NGD_LS_CLI, NGD_LS_HOST_LANE, NGD_LS_HOST_LANE,
					  NGD_LS_HOST_LANE };
		static const u8 op[] = { NGD_OP_GP_DS, NGD_OP_GP_DS_ENC, NGD_OP_INT, NGD_OP_HL_RX_ERR, NGD_OP_HL_ABSORBED,
					 NGD_OP_HL_DOWN };
		static const u8 kind[] = { NGD_LK_STATE, NGD_LK_STATE, NGD_LK_RATE, NGD_LK_RATE, NGD_LK_STATE, NGD_LK_STATE };
		static const u8 per[] = { NGD_LIVE_PER_SLOW, NGD_LIVE_PER_SLOW, NGD_LIVE_PER_MID, NGD_LIVE_PER_FAST,
					  NGD_LIVE_PER_FAST, NGD_LIVE_PER_FAST };
		u32 bad = 0, al = row_of("pon.us_alloc_ps"), rf = row_of("pon.us_refused_ps");
		for (u32 i = 0; i < ARRAY_LEN(id); i++) {
			u32 r = row_of(id[i]);
			if (r >= NGD_LIVE_N || ngd_live_rows[r].src != src[i] || ngd_live_rows[r].op != op[i] ||
			    ngd_live_rows[r].kind != kind[i] || ngd_live_rows[r].per != per[i] || ngd_live_rows[r].fl != 0)
				bad++;
		}
		expect(!bad, "live: yl: the six rows' wiring (none kept 24 h)");
		expect(al < NGD_LIVE_N && rf < NGD_LIVE_N && ngd_live_rows[rf].cli == ngd_live_rows[al].cli &&
		       str_eq(ngd_live_rows[rf].key, "allocations_lost") && ngd_live_rows[rf].width == NGD_LIVE_W32 &&
		       ngd_live_rows[rf].mul == 1000 && ngd_live_rows[rf].per == ngd_live_rows[al].per,
		       "live: yl: pon.us_refused_ps = the same gtctcg reply as pon.us_alloc_ps (allocations_lost, 32-bit), no new call");
	}
}
int main(int argc, char **argv)
{
	if (argc == 2 && str_eq(argv[1], "--ids")) {
		for (u32 r = 0; r < NGD_LIVE_N; r++) OUT("%s\n", ngd_live_rows[r].id);
		return 0;
	}
	if (argc == 2 && str_eq(argv[1], "--slow-ids")) {
		for (u32 r = 0; r < NGD_LIVE_N; r++)
			if (ngd_live_rows[r].fl & NGD_LIVE_F_SLOW) OUT("%s\n", ngd_live_rows[r].id);
		return 0;
	}
#if !defined(__mips__)
	if (argc == 3 && str_eq(argv[1], "--emit")) return emit(argv[2]);
#endif
	t_delta();
	t_compute();
	t_aggregate();
	t_rings();
	t_tier();
	t_render();
	t_window();
	t_numbers();
	t_bin2();
	t_parsers();
	t_cli_cmd();
	t_gate();
	t_carry();
	t_decoders();
	t_sources();
	t_inv();
	t_gem();
	t_peak();
	t_w638();
	t_w659();
	t_tcg();
	t_shaper();
	t_gtot();
	t_tree();
	t_pl();
	t_yl();
	SAY("ngd_live_test: %d checks, %d failures\n", checks, fails);
	return fails ? 1 : 0;
}
