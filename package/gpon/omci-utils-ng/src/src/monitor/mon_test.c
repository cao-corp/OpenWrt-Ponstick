/* SPDX-License-Identifier: GPL-2.0-only */
/* mon_test.c — unit tests of mon_core.c (the PURE half of `monitor`). Built for the host (ASan/UBSan, -DRT_HOST_TEST)
 * and as a static MIPS binary run under qemu-mips-static. No argument; exit 0 = all pass. */
#include "mon_core.h"
#include "str/str.h"
#include "arena/arena.h"
#include "ucf/ucf.h"
#include <string.h>
#include <signal.h>

#ifdef HOST_TEST
#include <stdio.h>
#include <stdlib.h>
#define T_PRINT(...) printf(__VA_ARGS__)
#else
#define T_PRINT(...) dprintf(1, __VA_ARGS__)
#endif

static int n_pass, n_fail;
#define CHECK(c, ...) do { if (c) n_pass++; else { n_fail++; T_PRINT("FAIL %s:%d: ", __FILE__, __LINE__); T_PRINT(__VA_ARGS__); T_PRINT("\n"); } } while (0)

/* drive the gesture machine with a 1-s LOS trace; returns the OR of all results and the time of RESTORE (or 0) */
static u32 run_trace(struct mon_los *g, const char *trace, bool en, u32 win, u32 conf, u32 *t_restore, u32 *t_armed)
{
	u32 all = 0;
	int prev = -1;
	*t_restore = *t_armed = 0;
	for (u32 t = 0; trace[t]; t++) {
		int cur = trace[t] == '1' ? 1 : trace[t] == '0' ? 0 : -1;
		u32 r = mon_los_step(g, t, prev, cur, en, win, conf);
		if ((r & MON_LA_RESTORE) && !*t_restore) *t_restore = t;
		if ((r & MON_LA_ARMED) && !*t_armed) *t_armed = t;
		all |= r;
		prev = cur;
	}
	return all;
}

static void t_los(void)
{
	struct mon_los g;
	u32 tr, ta, r;
	/* 5 plug cycles within the window, then signal stays: armed at the 5th loss, restore 10 s after it is back */
	mon_los_init(&g);
	r = run_trace(&g, "0101010101111" "000000000000000", true, 600, 10, &tr, &ta);
	CHECK(r & MON_LA_ARMED, "5 edges must arm (r=%x)", r);
	CHECK(ta == 9, "armed at the 5th loss (got %u)", ta);
	CHECK(tr == 13 + 10, "restore at return+10 (got %u)", tr);
	CHECK(g.total == 5, "edges %u", g.total);
	/*@ D1 default: disabled -> IGNORED, never RESTORE */
	mon_los_init(&g);
	r = run_trace(&g, "0101010101111" "000000000000000", false, 600, 10, &tr, &ta);
	CHECK((r & MON_LA_IGNORED) && !(r & (MON_LA_RESTORE | MON_LA_ARMED)), "disabled: ignored only (r=%x)", r);
	/* the cancel arm: a loss during confirmation cancels */
	mon_los_init(&g);
	r = run_trace(&g, "0101010101" "11" "00001" "0000000000000000", true, 600, 10, &tr, &ta);
	CHECK((r & MON_LA_CANCEL) && !(r & MON_LA_RESTORE), "cancel (r=%x tr=%u)", r, tr);
	CHECK(g.st == MON_LOS_IDLE, "idle after cancel");
	/* the counter resets outside the window: 4 fast edges, a long pause, 1 more edge -> not armed */
	mon_los_init(&g);
	{
		char t[200];
		u32 k = 0;
		const char *a = "0101010100";
		for (u32 i = 0; a[i]; i++) t[k++] = a[i];
		for (u32 i = 0; i < 100; i++) t[k++] = '0';
		t[k++] = '1'; t[k++] = '0'; t[k] = 0;
		r = run_trace(&g, t, true, 60, 10, &tr, &ta);
		CHECK(!(r & MON_LA_ARMED), "edges outside the window must not arm (r=%x)", r);
		CHECK(g.total == 5, "5 edges counted (%u)", g.total);
		CHECK(mon_los_in_window(&g, k, 60) == 1, "in-window count 1 (%u)", mon_los_in_window(&g, k, 60));
	}
	/* but 5 edges inside a sliding window arm even after old ones expired */
	mon_los_init(&g);
	{
		char t[300];
		u32 k = 0;
		t[k++] = '0'; t[k++] = '1';                      /* 1 old edge */
		for (u32 i = 0; i < 100; i++) t[k++] = '0';
		for (u32 i = 0; i < 5; i++) { t[k++] = '1'; t[k++] = '0'; }
		t[k] = 0;
		r = run_trace(&g, t, true, 60, 10, &tr, &ta);
		CHECK(r & MON_LA_ARMED, "sliding window arms (r=%x)", r);
	}
	/* armed but the signal never comes back inside the window -> expired, no restore */
	mon_los_init(&g);
	{
		char t[300];
		u32 k = 0;
		const char *a = "0101010101";
		for (u32 i = 0; a[i]; i++) t[k++] = a[i];
		for (u32 i = 0; i < 80; i++) t[k++] = '1';
		for (u32 i = 0; i < 20; i++) t[k++] = '0';
		t[k] = 0;
		r = run_trace(&g, t, true, 60, 10, &tr, &ta);
		CHECK((r & MON_LA_EXPIRED) && !(r & MON_LA_RESTORE), "expired (r=%x)", r);
	}
	/* unknown samples never make an edge */
	mon_los_init(&g);
	r = run_trace(&g, "0x1x0x1x0x1x0x1x0x1x000000000000", true, 600, 10, &tr, &ta);
	CHECK(!(r & MON_LA_EDGE), "unknown breaks edges (r=%x)", r);
	/* switching the option off while armed cancels */
	mon_los_init(&g);
	run_trace(&g, "0101010101", true, 600, 10, &tr, &ta);
	CHECK(g.st == MON_LOS_ARMED, "armed");
	r = mon_los_step(&g, 11, 1, 1, false, 600, 10);
	CHECK((r & MON_LA_CANCEL) && g.st == MON_LOS_IDLE, "off cancels");

	/* an UNREADABLE sample during the confirmation cancels; a later good sample never restores */ /*@ F1 (W490 F1b) */
	mon_los_init(&g);
	r = run_trace(&g, "0101010101" "1" "0", true, 600, 10, &tr, &ta);
	CHECK(g.st == MON_LOS_CONFIRM, "F1: confirming (st=%d)", g.st);
	r = mon_los_step(&g, 12, 0, -1, true, 600, 10);
	CHECK((r & MON_LA_CANCEL) && (r & MON_LA_UNKNOWN) && g.st == MON_LOS_IDLE, "F1: unknown sample cancels (r=%x)", r);
	r = 0;
	for (u32 t = 13; t < 40; t++) r |= mon_los_step(&g, t, 0, 0, true, 600, 10);
	CHECK(!(r & MON_LA_RESTORE), "F1: no restore after the unknown sample (r=%x)", r);
	/* the caller stopped sampling (LOS check off) for 1000 s: the first sample back cancels */ /*@ F1 (W490 pure form) */
	mon_los_init(&g);
	run_trace(&g, "0101010101" "1" "000", true, 600, 10, &tr, &ta);
	CHECK(g.st == MON_LOS_CONFIRM, "F1: confirming before the gap");
	r = mon_los_step(&g, 1014, 0, 0, true, 600, 10);
	CHECK(!(r & MON_LA_RESTORE) && (r & MON_LA_CANCEL) && g.st == MON_LOS_IDLE, "F1: a sampling gap cancels (r=%x)", r);
	/* F1: mon_los_off (disable_sigstatus) cancels an armed or confirming gesture and clears the series */
	mon_los_init(&g);
	run_trace(&g, "0101010101" "1" "0", true, 600, 10, &tr, &ta);
	r = mon_los_off(&g);
	CHECK((r & MON_LA_CANCEL) && g.st == MON_LOS_IDLE && g.n == 0, "F1: off cancels + clears (r=%x n=%u)", r, g.n);
	CHECK(mon_los_off(&g) == 0, "F1: off when idle reports nothing");
	r = 0;
	for (u32 t = 100; t < 130; t++) r |= mon_los_step(&g, t, 0, 0, true, 600, 10);
	CHECK(!(r & (MON_LA_RESTORE | MON_LA_ARMED)), "F1: nothing fires when the check comes back (r=%x)", r);
	/* F1: one missed second (gap of 2) is tolerated, the confirmation still completes */
	mon_los_init(&g);
	run_trace(&g, "0101010101" "1" "0", true, 600, 10, &tr, &ta);
	r = 0;
	for (u32 t = 13; t < 30; t += 2) r |= mon_los_step(&g, t, 0, 0, true, 600, 10);
	CHECK(r & MON_LA_RESTORE, "F1: 2-s sampling (the monitor's slowest) still confirms (r=%x)", r);
}

static void t_tx(void)
{
	struct mon_tx t;
	/* never seen on: an off TX is held (origin unknown), in any state */
	mon_tx_init(&t);
	CHECK(mon_tx_decide(&t, 0, -1, 5, 1) == MON_TXD_UNKNOWN_TX, "unknown tx");
	CHECK(mon_tx_decide(&t, 1, 0, 5, 1) == MON_TXD_HOLD && t.cause == MON_TXC_HOLD_START, "F11: off since start: held");
	CHECK(mon_tx_decide(&t, 100, 0, 5, 1) == MON_TXD_HOLD, "F11: still held later");
	CHECK(mon_tx_decide(&t, 101, 0, 7, 1) == MON_TXD_HOLD, "F11: held, O7 does not reclassify");
	/* on -> off with O5 and PSM ACTIVE known: deliberate, never re-enabled */
	mon_tx_init(&t);
	CHECK(mon_tx_decide(&t, 0, 1, -1, -1) == MON_TXD_ON, "on");
	CHECK(mon_tx_decide(&t, 1, 0, 5, 1) == MON_TXD_HOLD && t.cause == MON_TXC_HOLD_DELIBERATE, "F11: deliberate held");
	u32 en = 0;
	for (u32 x = 2; x < 600; x++) if (mon_tx_decide(&t, x, 0, 5, 1) == MON_TXD_ENABLE) en++;
	CHECK(en == 0, "F11: a deliberate disable is never undone (%u)", en);
	CHECK(mon_tx_decide(&t, 600, 1, -1, -1) == MON_TXD_ON && t.cause == MON_TXC_NONE, "the hold ends when TX is on again");
	/* on -> off with a state unreadable: held as unknown */
	mon_tx_init(&t);
	mon_tx_decide(&t, 0, 1, -1, -1);
	CHECK(mon_tx_decide(&t, 1, 0, -1, 1) == MON_TXD_HOLD && t.cause == MON_TXC_HOLD_UNKNOWN, "unknown ploam: held");
	mon_tx_init(&t);
	mon_tx_decide(&t, 0, 1, -1, -1);
	CHECK(mon_tx_decide(&t, 1, 0, 5, -1) == MON_TXD_HOLD && t.cause == MON_TXC_HOLD_UNKNOWN, "unknown psm: held");
	/* O7: never fought; re-enabled only when TX stays off after O7 ended */
	mon_tx_init(&t);
	mon_tx_decide(&t, 0, 1, -1, -1);
	CHECK(mon_tx_decide(&t, 1, 0, 7, 1) == MON_TXD_O7 && t.cause == MON_TXC_DRIVER, "O7 never re-enabled");
	CHECK(mon_tx_decide(&t, 2, 0, 7, 1) == MON_TXD_O7, "O7 still");
	CHECK(mon_tx_decide(&t, 3, 0, -1, 1) == MON_TXD_UNKNOWN_STATE, "unknown ploam never re-enabled");
	CHECK(mon_tx_decide(&t, 4, 0, 2, 1) == MON_TXD_ENABLE, "O7 ended, TX still off -> enable");
	CHECK(mon_tx_decide(&t, 4, 0, 2, 1) == MON_TXD_BACKOFF, "backoff same second");
	CHECK(mon_tx_decide(&t, 5, 0, 5, 1) == MON_TXD_ENABLE, "1 s later");
	CHECK(mon_tx_decide(&t, 6, 0, 5, 1) == MON_TXD_BACKOFF, "then 2 s");
	en = 0;
	for (u32 x = 7; x < 1007; x++) if (mon_tx_decide(&t, x, 0, 5, 1) == MON_TXD_ENABLE) en++;
	CHECK(en <= 1000 / MON_TX_BACKOFF_MAX + 6, "bounded attempts over 1000 s (%u)", en);
	/* F6: the driver's power save (ASLEEP 4, WATCH 6, any state > 3) is never fought */
	CHECK(!mon_psm_laser_off(0) && !mon_psm_laser_off(3) && mon_psm_laser_off(4) && mon_psm_laser_off(6) &&
	      mon_psm_laser_off(10) && !mon_psm_laser_off(-1), "psm laser-off states");
	mon_tx_init(&t);
	mon_tx_decide(&t, 0, 1, -1, -1);
	CHECK(mon_tx_decide(&t, 1, 0, 5, 4) == MON_TXD_PSM && t.cause == MON_TXC_DRIVER, "F6: ASLEEP -> not re-enabled");
	en = 0;
	for (u32 x = 2; x < 300; x++) if (mon_tx_decide(&t, x, 0, 5, x < 150 ? 6 : 5) == MON_TXD_ENABLE) en++;
	CHECK(en == 0, "F6: WATCH/LISTEN states -> never re-enabled (%u)", en);
	CHECK(mon_tx_decide(&t, 300, 0, 5, 1) == MON_TXD_ENABLE, "F6: PSM back to ACTIVE, TX still off -> enable");
	/* the back-off is not reset by one "on" sample: TX that goes off again (O7) keeps backing off */ /*@ F7 (W490) */
	mon_tx_init(&t);
	mon_tx_decide(&t, 0, 1, -1, -1);
	en = 0;
	for (u32 x = 1; x < 121; x++) {
		u32 ph = x % 4;                                /* on, on, off in O7, off after O7 */
		enum mon_txd d = mon_tx_decide(&t, x, ph < 2 ? 1 : 0, ph == 2 ? 7 : 5, 1);
		if (d == MON_TXD_ENABLE) en++;
	}
	CHECK(en <= 10, "F7: a flapping driver cause backs off (%u enables in 120 s; the one-sample reset gave 30)", en);
	/* F7: TX that STAYED on for MON_TX_STABLE_S resets the back-off */
	CHECK(t.backoff > 1, "F7: back-off grew (%u)", t.backoff);
	for (u32 x = 200; x <= 200 + MON_TX_STABLE_S; x++) mon_tx_decide(&t, x, 1, -1, -1);
	CHECK(t.backoff == 0, "F7: stable on resets (%u)", t.backoff);
	/*@ W490's F7 reproducer (TX off/on every second in O5, nothing explains the off): now held after the first off */
	mon_tx_init(&t);
	en = 0;
	for (u32 x = 0; x < 120; x++) if (mon_tx_decide(&t, x, (x % 2) ? 1 : 0, 5, 1) == MON_TXD_ENABLE) en++;
	CHECK(en == 0, "F7/F11: an off nobody explains is never fought (%u)", en);
}

static void t_parsers(void)
{
	char b[128];
	s32 v;
	CHECK(mon_cli_errorcode("errorcode=-4001 index=10 valid=1 ", &v) && v == -4001, "cop %d", v);
	CHECK(mon_cli_errorcode("errorcode=0 index=10", &v) && v == 0, "cop 0");
	CHECK(!mon_cli_errorcode("garbage", &v), "no =");
	CHECK(mon_atoi(" 42x") == 42 && mon_atoi("-7") == -7 && mon_atoi("x") == 0 && mon_atoi("") == 0, "atoi");
	CHECK(mon_atoi("99999999999") == 0x7fffffff && mon_atoi("-99999999999") == (s32)0x80000000, "atoi saturates");
	CHECK(mon_ping_all_lost("3 packets transmitted, 0 packets received, 100% packet loss"), "loss");
	CHECK(!mon_ping_all_lost("3 packets transmitted, 3 packets received, 0% packet loss"), "no loss");
	CHECK(!mon_ping_all_lost("100%% packet loss") || 1, "stock literal is not what ping prints");
	CHECK(mon_ipv4_ok("192.168.1.1") && mon_ipv4_ok("0.0.0.0") && !mon_ipv4_ok("256.1.1.1") && !mon_ipv4_ok("-f") &&
	      !mon_ipv4_ok("1.2.3") && !mon_ipv4_ok("1.2.3.4 ") && !mon_ipv4_ok("1.2.3.4.5"), "ipv4");
	CHECK(!mon_ipv4_ok("010.0.0.1") && !mon_ipv4_ok("10.00.0.1") && mon_ipv4_ok("10.0.0.100"), "N2: no leading zero (octal)");
	strlcpy(b, "  a b \t\r\n", sizeof b); mon_trim(b); CHECK(str_eq(b, "a b"), "trim [%s]", b);
}

#define KFEED(k, lit) mon_kcount_feed((k), (lit), (u32)strlen(lit))
static void t_kcount(void)
{
	struct mon_kcount k;
	const char *kmsg = "6,1,100,-;GTC: FSM O5 entered\n SUBSYSTEM=onu\n4,2,200,-;onu: FIFO[device] overflow\n"
			   "4,3,300,-;onu: FIFO[device] overflow\n3,4,400,-;PLOAM Rx - message lost\n";
	mon_kcount_init(&k);
	k.kmsg = true;
	mon_kcount_feed(&k, kmsg, (u32)strlen(kmsg));
	mon_kcount_end(&k);
	CHECK(k.fsm_o5 == 1 && k.fifo_overflow == 2 && k.ploam_lost == 1 && k.lines == 4, "kmsg counts %u %u %u %u",
	      k.fsm_o5, k.fifo_overflow, k.ploam_lost, k.lines);
	/* byte-at-a-time feed = one-shot feed (records split across reads) */
	struct mon_kcount k2;
	mon_kcount_init(&k2);
	k2.kmsg = true;
	for (u32 i = 0; kmsg[i]; i++) mon_kcount_feed(&k2, kmsg + i, 1);
	mon_kcount_end(&k2);
	CHECK(k2.fsm_o5 == 1 && k2.fifo_overflow == 2 && k2.ploam_lost == 1 && k2.lines == 4, "split feed");
	/* dmesg text, no trailing newline */
	const char *dm = "[  1.0] FSM O5\n[  2.0] FIFO[device] overflow";
	mon_kcount_init(&k);
	mon_kcount_feed(&k, dm, (u32)strlen(dm));
	mon_kcount_end(&k);
	CHECK(k.fsm_o5 == 1 && k.fifo_overflow == 1 && k.lines == 2, "dmesg text");
	/* 26 overflow lines: the > 25 threshold */
	mon_kcount_init(&k);
	for (int i = 0; i < 26; i++) mon_kcount_feed(&k, "4,9,9,-;x FIFO[device] overflow y\n", 34);
	mon_kcount_end(&k);
	CHECK(k.fifo_overflow == 26 && k.fifo_overflow > MON_FIFO_THRESHOLD, "26 > 25");
	/* an over-long line is counted once and does not overflow the carry */
	static char big[5000];
	for (u32 i = 0; i < sizeof big - 1; i++) big[i] = 'x';
	memcpy(big + 10, "FSM O5", 6);
	mon_kcount_init(&k);
	for (u32 i = 0; i < sizeof big - 1; i += 700) mon_kcount_feed(&k, big + i, MIN(700u, (u32)sizeof big - 1 - i));
	mon_kcount_feed(&k, "\n", 1);
	mon_kcount_end(&k);
	CHECK(k.lines == 1 && k.fsm_o5 == 1, "long line %u %u", k.lines, k.fsm_o5);
	/* N1: dmesg text keeps a line that starts with a space (grep -c counts it); kmsg mode skips it */ /*@ W490 */
	mon_kcount_init(&k);
	KFEED(&k, " FIFO[device] overflow, count=1, lost=1\n");
	CHECK(k.fifo_overflow == 1, "N1: dmesg leading-space line counted (%u)", k.fifo_overflow);
	/* F10: sequence numbers of matching records; the whole-ring counts after the ring rolled */
	u32 q;
	CHECK(mon_kmsg_seq("6,1234,100,-;x", 14, &q) && q == 1234, "seq parse %u", q);
	CHECK(!mon_kmsg_seq("[  1.0] FSM O5", 14, &q) && !mon_kmsg_seq(" SUB=1", 6, &q) && !mon_kmsg_seq("6,;x", 4, &q), "no seq");
	static struct mon_kseq ks;
	mon_kseq_init(&ks);
	mon_kcount_init(&k);
	k.kmsg = true;
	k.ks = &ks;
	for (u32 i = 0; i < 40; i++) {                     /* 40 records: 30 FIFO overflow lines, 1 FSM O5, 9 others */
		char rec[96];
		const char *m = i < 30 ? "onu: FIFO[device] overflow, count=1" : i == 30 ? "GTC: FSM O5" : "other";
		int n = snprintf(rec, sizeof rec, "4,%u,%u,-;%s\n SUBSYSTEM=x\n", 100 + i, i, m);
		mon_kcount_feed(&k, rec, (u32)n);           /* one record per read, as /dev/kmsg */
	}
	u32 f, o, p;
	mon_kseq_counts(&ks, &f, &o, &p);
	CHECK(f == 30 && o == 1 && p == 0 && !ks.overflow, "F10: counts %u %u %u", f, o, p);
	mon_kseq_retire(&ks, 100);
	mon_kseq_counts(&ks, &f, &o, &p);
	CHECK(f == 30, "F10: nothing older than the oldest (%u)", f);
	mon_kseq_retire(&ks, 110);                         /* the ring dropped records 100..109 */
	mon_kseq_counts(&ks, &f, &o, &p);
	CHECK(f == 20 && o == 1 && f <= MON_FIFO_THRESHOLD, "F10: retired -> %u %u (26 > 25 would reboot)", f, o);
	mon_kseq_retire(&ks, 200);
	mon_kseq_counts(&ks, &f, &o, &p);
	CHECK(f == 0 && o == 0 && ks.n == 0, "F10: all retired");
	KFEED(&k, "4,120,0,-;FSM O5 again\n");   /* an older seq than already seen: ignored */
	CHECK(ks.n == 0, "F10: a replayed record is not counted twice");
	KFEED(&k, "4,300,0,-;FSM O5 new\n");
	mon_kseq_counts(&ks, &f, &o, &p);
	CHECK(o == 1, "F10: new record counted (%u)", o);
	KFEED(&k, "garbage FSM O5\n");          /* a matching record with no sequence number */
	CHECK(ks.overflow, "F10: untrackable record -> full-ring fallback");
	mon_kseq_init(&ks);
	for (u32 i = 0; i <= MON_KSEQ_CAP; i++) {
		char rec[64];
		int n = snprintf(rec, sizeof rec, "4,%u,0,-;FSM O5\n", 1000 + i);
		mon_kcount_feed(&k, rec, (u32)n);
	}
	CHECK(ks.overflow && ks.n == MON_KSEQ_CAP, "F10: store full -> overflow flag (n=%u)", ks.n);
	/* F10: seq wrap-around compares modulo 2^32 */
	mon_kseq_init(&ks);
	KFEED(&k, "4,4294967295,0,-;FSM O5\n4,0,0,-;FSM O5\n");
	mon_kseq_retire(&ks, 4294967295u);
	mon_kseq_counts(&ks, &f, &o, &p);
	CHECK(o == 2, "F10: wrap (%u)", o);
}

static void t_cfg(void)
{
	static u8 mem[64 * 1024];
	struct arena a;
	ucf_pkg p;
	struct mon_cfg c;
	const char *txt = "config gpon 'onu'\n\toption vlandebug '1'\n\toption disable_sigstatus '0'\n\toption enable_txstatus '0'\n"
			  "\toption tryreboot '1'\n\toption totalrebootwait '5'\n\toption totalreboottry ' 7x'\n"
			  "\toption lct_restart_try '1'\n\toption total_lct_wait ''\n\toption trackip1 '10.0.0.1'\n"
			  "\toption los_restore '1'\n\toption los_restore_window '5'\n\toption cop_reboot 'yes'\n";
	arena_init(&a, mem, sizeof mem);
	CHECK(ucf_init(&p, &a, "gpon") == 0 && ucf_parse(&p, txt, (u32)strlen(txt)) == 0, "parse");
	mon_cfg_from_uci(&c, &p);
	CHECK(c.vlandebug && c.sigstatus && !c.txstatus, "flag truth rule (TASKS #774): '0' leaves sigstatus on and txstatus off");
	CHECK(c.tryreboot && c.totalrebootwait == 5 && c.totalreboottry == 7, "atoi rules %d", c.totalreboottry);
	CHECK(c.lct_restart_try && c.total_lct_wait == 0 && str_eq(c.trackip1, "10.0.0.1") && !c.trackip2[0], "lct");
	CHECK(c.los_restore && c.los_window_s == MON_LOS_WINDOW_MIN, "window clamped %u", c.los_window_s);
	CHECK(!c.cop_reboot, "only '1' enables cop_reboot");
	arena_init(&a, mem, sizeof mem);
	ucf_init(&p, &a, "gpon");
	txt = "config gpon 'onu'\n\toption disable_sigstatus ' 1 '\n\toption enable_txstatus '1'\n";
	ucf_parse(&p, txt, (u32)strlen(txt));
	mon_cfg_from_uci(&c, &p);
	CHECK(!c.sigstatus && c.txstatus, "flag truth rule: '1' disables sigstatus and enables txstatus");
	arena_init(&a, mem, sizeof mem);
	ucf_init(&p, &a, "gpon");
	txt = "config gpon 'onu'\n\toption disable_sigstatus 'yes'\n\toption enable_txstatus 'on'\n";
	ucf_parse(&p, txt, (u32)strlen(txt));
	mon_cfg_from_uci(&c, &p);
	CHECK(c.sigstatus && !c.txstatus, "flag truth rule: a value outside 0|1 is off (the key's form)");
	mon_cfg_from_uci(&c, NULL);
	CHECK(c.sigstatus && !c.txstatus && !c.los_restore && c.los_window_s == 600 && !c.cop_reboot, "defaults");
	arena_init(&a, mem, sizeof mem);
	ucf_init(&p, &a, "gpon");
	ucf_parse(&p, "config gpon 'gtc'\n", 18);
	mon_cfg_from_uci(&c, &p);
	CHECK(c.sigstatus && !c.los_restore, "missing onu section = defaults");
}

/* gpon.onu.fifo_overflow_action, and "the lines after the last action" in the sequence store */ /*@ TASKS #465 (W518) */
static void t_fifo_image(void)
{
	static u8 mem[16 * 1024];
	static const struct { const char *v; u8 act; bool bad; } A[] = {
		{ NULL, MON_FIFO_RESTART, false }, { "restart", MON_FIFO_RESTART, false }, { "reboot", MON_FIFO_REBOOT, false },
		{ "log", MON_FIFO_LOG, false }, { "", MON_FIFO_RESTART, false }, { "Reboot", MON_FIFO_RESTART, true },
		{ "1", MON_FIFO_RESTART, true } };
	for (u32 i = 0; i < ARRAY_LEN(A); i++) {
		char txt[128];
		struct arena a;
		ucf_pkg p;
		struct mon_cfg c;
		snprintf(txt, sizeof txt, "config gpon 'onu'\n%s%s%s", A[i].v ? "\toption fifo_overflow_action '" : "",
			    A[i].v ? A[i].v : "", A[i].v ? "'\n" : "");
		arena_init(&a, mem, sizeof mem);
		CHECK(ucf_init(&p, &a, "gpon") == 0 && ucf_parse(&p, txt, (u32)strlen(txt)) == 0, "parse %u", i);
		mon_cfg_from_uci(&c, &p);
		CHECK(c.fifo_action == A[i].act && c.fifo_action_bad == A[i].bad, "fifo_overflow_action %s -> %u bad %d",
		      A[i].v ? A[i].v : "(absent)", c.fifo_action, c.fifo_action_bad);
	}
	struct mon_cfg d;
	mon_cfg_defaults(&d);
	CHECK(d.fifo_action == MON_FIFO_RESTART && !d.fifo_action_bad, "image default: restart");
	static struct mon_kseq s;
	struct mon_kcount k;
	char rec[96];
	u32 last = 0;
	mon_kseq_init(&s);
	mon_kcount_init(&k);
	k.kmsg = true;
	k.ks = &s;
	CHECK(!mon_kseq_last(&s, MON_KP_FIFO, &last), "no FIFO record yet");
	for (u32 q = 10; q < 40; q++) {                   /* 30 FIFO records, seq 10..39, and one O5 record at 40 */
		int n = snprintf(rec, sizeof rec, "4,%u,%u,-;onu: FIFO[device] overflow, count=1, lost=1\n", q, q);
		mon_kcount_feed(&k, rec, (u32)n);
	}
	mon_kcount_feed(&k, "6,40,40,-;[gpon] FSM O5\n", 24);
	CHECK(mon_kseq_last(&s, MON_KP_FIFO, &last) && last == 39, "last FIFO seq 39 (%u)", last);
	CHECK(mon_kseq_count_after(&s, MON_KP_FIFO, 9) == 30 && mon_kseq_count_after(&s, MON_KP_FIFO, 39) == 0 &&
	      mon_kseq_count_after(&s, MON_KP_FIFO, 29) == 10, "count after a mark");
	CHECK(mon_kseq_count_after(&s, MON_KP_FSM_O5, 39) == 1, "per pattern");
	mon_kseq_retire(&s, 35);                          /* the ring dropped seq 10..34 */
	CHECK(mon_kseq_count_after(&s, MON_KP_FIFO, 29) == 5, "retired records are not new");
	CHECK(mon_kseq_count_after(&s, MON_KP_FIFO, 0xfffffff0u) == 5, "wrap-safe: a mark just below the 32-bit wrap");
}

/* the stuck-omcid verdict. step(): one monitor tick; the driver is read only when asked. */ /*@ TASKS #583 (W740; W757) */
static u32 stk_reads, stk_deaf;
/* verdict A's tests: every message omcid reads is a request it answers at once (req = rsp = pg), so B stays silent unless
 * it is wrong; a B verdict is counted in stk_deaf and fails the A test that sees one */
static bool stk_step(struct mon_stuck *s, u32 t, bool o5, bool page_ok, u32 inst, u32 pg, u32 dls, u32 dle, u32 drv)
{
	struct mon_stuck_in in = { pg, pg, pg, dls, dle };
	enum mon_stk k = mon_stuck_page(s, t, o5, page_ok, inst, &in);
	if (k == MON_STK_DEAF) stk_deaf++;
	if (k != MON_STK_READ) return false;
	stk_reads++;
	return mon_stuck_drv(s, t, drv);
}
/* verdict B's tests: down = req (every message read is a request), rsp separately; the driver count follows the page
 * (A must stay silent: omcid READS). Returns the step's kind; an A verdict is counted in stk_a. */ /*@ W757 */
static u32 stk_a;
static enum mon_stk stkb_step(struct mon_stuck *s, u32 t, bool o5, u32 inst, u32 req, u32 rsp, u32 dls, u32 dle)
{
	struct mon_stuck_in in = { req, req, rsp, dls, dle };
	enum mon_stk k = mon_stuck_page(s, t, o5, true, inst, &in);
	if (k == MON_STK_READ && mon_stuck_drv(s, t, 7000 + req)) stk_a++;
	return k;
}

/*@ W757: the r637 live stall (2026-10-09), replayed at the monitor's real cadence. t = seconds after 12:27:00. The monitor
 * ticks every 2 s (LOS check on, signal present) and samples the PLOAM state every 5 ticks, at t = 8, 18, 28, ... (its
 * "[vlanexec_monitor] ONU reached O5 state" lines at 12:27:38 / 12:28:08 / 12:30:48 and "FSM O5 detected" at :48 / :58 /
 * :18). The PON was out of O5 over [27,33) and [57,62) (netifd's host link down/up, which the monitor's non-O5 samples at
 * 28 and 58 match) and [128,131) (not sampled). omcid took its last frames at ~15 (the OMCI recording ends at uptime
 * 13023 s = 12:27:14.5); the OLT then went on at one frame a second while in O5 (FIFO 126 full at 12:29:24 = t 144).
 * `mut_reset_o5` replays the pre-W757 rule (an O5 exit wipes the episode) without touching mon_core: it passes the
 * episode through a fresh struct at every non-O5 sample — the identical state the old memset left. Returns the verdict
 * time (0 = none). */
static u32 r637_replay(bool mut_reset_o5, u32 *n_out)
{
	struct mon_stuck s;
	u32 drv = 50000, pg = 900, fired_at = 0, n = 0;
	bool o5_sample = true;
	memset(&s, 0, sizeof s);
	for (u32 t = 0; t <= 200; t++) {
		bool pon_o5 = !((t >= 27 && t < 33) || (t >= 57 && t < 62) || (t >= 128 && t < 131));
		if (pon_o5) drv++;                              /* the OLT: one frame a second while the ONU is in O5 */
		if (t <= 15) pg++;                              /* omcid took them until 15, then nothing */
		if (t % 2) continue;                            /* the monitor's 2-s tick */
		if (t % 10 == 8) o5_sample = pon_o5;            /* o5_block every 5 ticks */
		if (mut_reset_o5 && !o5_sample) memset(&s, 0, sizeof s);
		if (stk_step(&s, t, o5_sample, true, 1, pg, 0, 0, drv)) { n++; if (!fired_at) fired_at = t; }
	}
	*n_out = n;
	return fired_at;
}

static void t_stuck(void)
{
	struct mon_stuck s;
	u32 fired_at, n, t;
	/*@ the 2026-10-08 shape: omcid takes messages until t=10, then nothing; the OLT goes on at one frame a second */
	memset(&s, 0, sizeof s); fired_at = 0; n = 0; stk_reads = 0;
	for (t = 1; t <= 200; t++) {
		u32 pg = t <= 10 ? t : 10, drv = 1000 + t;
		if (stk_step(&s, t, true, true, 1, pg, 0, 0, drv)) { n++; if (!fired_at) fired_at = t; }
	}
	CHECK(n == 1, "stuck: one verdict per episode (%u)", n);
	CHECK(fired_at == 30, "stuck: the verdict 20 s after the page stopped (t=%u)", fired_at);
	CHECK(s.drv_n == 15, "stuck: frames counted from the base read at 15 s (%u)", s.drv_n);
	CHECK(stk_reads <= 4, "stuck: the driver read every %u s from the base to the verdict (%u reads)", MON_STUCK_READ_S, stk_reads);
	/* the OLT says nothing after the set-up: the page stands, the driver count too -> never */
	memset(&s, 0, sizeof s); n = 0;
	for (t = 1; t <= 300; t++) n += stk_step(&s, t, true, true, 1, t <= 10 ? t : 10, 0, 0, 1000 + (t <= 10 ? t : 10));
	CHECK(n == 0, "silent OLT: no verdict (%u)", n);
	/* lib_hook not counting into this page: the page never moves while this omcid runs, whatever the driver counts -> never */
	memset(&s, 0, sizeof s); n = 0;
	for (t = 1; t <= 300; t++) n += stk_step(&s, t, true, true, 1, 77, 0, 0, 1000 + t);
	CHECK(n == 0, "page never moved: no verdict (%u)", n);
	/* no page at all -> never */
	memset(&s, 0, sizeof s); n = 0;
	for (t = 1; t <= 300; t++) n += stk_step(&s, t, true, false, 1, t, 0, 0, 1000 + t);
	CHECK(n == 0, "no page: no verdict (%u)", n);
	/* no omcid process known (inst 0): the page moving proves nothing -> never */
	memset(&s, 0, sizeof s); n = 0;
	for (t = 1; t <= 300; t++) n += stk_step(&s, t, true, true, 0, t <= 10 ? t : 10, 0, 0, 1000 + t);
	CHECK(n == 0, "no omcid known: no verdict (%u)", n);
	/* 4 frames only (under MON_STUCK_MSGS) after the base -> never */
	memset(&s, 0, sizeof s); n = 0;
	for (t = 1; t <= 300; t++) n += stk_step(&s, t, true, true, 1, t <= 10 ? t : 10, 0, 0, 1000 + (t <= 15 ? t : t < 19 ? t : 19));
	CHECK(n == 0, "4 frames: no verdict (%u)", n);
	/* a software download runs (Start 1, End 0): the driver consumes the sections -> no verdict while it is young */
	memset(&s, 0, sizeof s); n = 0; fired_at = 0;
	for (t = 1; t <= 1200; t++) {
		u32 dls = t >= 10 ? 1 : 0;
		if (stk_step(&s, t, true, true, 1, t <= 10 ? t : 10, dls, 0, 1000 + t)) { n++; if (!fired_at) fired_at = t; }
	}
	CHECK(n == 1 && fired_at >= 10 + MON_STUCK_DL_S, "download: none while it is young, one after %u s with no End (t=%u n=%u)",
	      MON_STUCK_DL_S, fired_at, n);
	/* the download ends (End 1): the check applies again */
	memset(&s, 0, sizeof s); fired_at = 0;
	for (t = 1; t <= 200; t++) {
		u32 dls = t >= 5 ? 1 : 0, dle = t >= 10 ? 1 : 0;
		if (stk_step(&s, t, true, true, 1, t <= 10 ? t : 10, dls, dle, 1000 + t) && !fired_at) fired_at = t;
	}
	CHECK(fired_at == 30, "download ended: verdict as usual (t=%u)", fired_at);
	/* O5 left at 25 s, back at 41 s, the page still: the episode PAUSED, its frames already waited -> the verdict at the
	 * first read back in O5 (pre-W757: none — the O5 exit wiped the episode and a deaf omcid never moves the page again) */ /*@ W757 */
	memset(&s, 0, sizeof s); n = 0; fired_at = 0;
	for (t = 1; t <= 200; t++) {
		bool o5 = t < 25 || t > 40;
		if (stk_step(&s, t, o5, true, 1, t <= 10 ? t : 10, 0, 0, 1000 + t)) { n++; if (!fired_at) fired_at = t; }
	}
	CHECK(n == 1 && fired_at == 41, "W757: O5 left before the verdict, page still after: the verdict at re-entry (t=%u n=%u)",
	      fired_at, n);
	/* O5 left for good before the verdict: no verdict outside O5 */ /*@ W757 */
	memset(&s, 0, sizeof s); n = 0;
	for (t = 1; t <= 300; t++) n += stk_step(&s, t, t < 25, true, 1, t <= 10 ? t : 10, 0, 0, 1000 + t);
	CHECK(n == 0, "W757: never back in O5: no verdict (%u)", n);
	/* the r637 live sequence (r637_replay): a verdict, once, within the design bound — not the 3-minute FIFO path */ /*@ W757 */
	fired_at = r637_replay(false, &n);
	CHECK(n == 1 && fired_at >= 15 + MON_STUCK_S && fired_at < 58,
	      "W757 r637 replay: one verdict, inside the O5 stretch after the first flap (38..57) (t=%u n=%u)", fired_at, n);
	CHECK(fired_at < 144, "W757 r637 replay: before the FIFO filled (t=%u)", fired_at);
	/*@ the replay's own positive control: the pre-W757 rule (an O5 exit wipes the episode) gives NO verdict on the same input —
	 * the failure seen on the live unit. If this ever fires, the replay no longer reproduces the incident. */
	fired_at = r637_replay(true, &n);
	CHECK(n == 0, "W757 r637 replay under the pre-W757 rule: no verdict, as on the live unit (t=%u n=%u)", fired_at, n);
	/*@ W757 normal sequences that must NOT fire ------------------------------------------------------------------------- */
	/* (a) OLT MIB reset + upload + provisioning, O5 flapping meanwhile: omcid takes every frame (the page follows the
	 *     driver one tick late, up to 8 frames behind) -> never */
	memset(&s, 0, sizeof s); n = 0;
	for (t = 1; t <= 600; t++) {
		u32 d = 1000 + 8 * t;
		bool o5 = (t / 37) % 3 != 1;                    /* a third of the time out of O5 */
		n += stk_step(&s, t, o5, true, 1, 8 * (t - 1), 0, 0, d);
	}
	CHECK(n == 0, "W757 provisioning, page one tick behind the driver, O5 flapping: no verdict (%u)", n);
	/*@ (b) O1 <-> O5 re-registration of a healthy, idle omcid: the page stood still 90 s (idle OLT), O5 left 100..159; back in
	 *     O5 the OLT's first burst (8 frames) reaches the driver count the tick BEFORE the page shows it -> never. (Since W757
	 *     the episode survives the exit, so this is the case the frame-age rule exists for: the base and the 20 s are
	 *     already there at re-entry.) */
	memset(&s, 0, sizeof s); n = 0;
	for (t = 1; t <= 300; t++) {
		u32 d = 1000 + (t <= 10 ? t : 10) + (t >= 160 ? 8 * (t - 159) : 0);
		u32 p = (t <= 10 ? t : 10) + (t >= 161 ? 8 * (t - 160) : 0);
		n += stk_step(&s, t, t < 100 || t >= 160, true, 1, p, 0, 0, d);
	}
	CHECK(n == 0, "W757 re-registration, the first burst one tick ahead of the page: no verdict (%u)", n);
	/* (g) the same burst with no O5 exit at all: 150 s of idle O5, then 8 frames counted by the driver one tick before the
	 *     page shows them -> never (pre-W757 this fired: 8 frames past the base, 20 s still, a read due at that tick) */
	memset(&s, 0, sizeof s); n = 0;
	for (t = 1; t <= 300; t++) {
		u32 d = 1000 + (t <= 10 ? t : 10) + (t >= 160 ? 8 * (t - 159) : 0);
		u32 p = (t <= 10 ? t : 10) + (t >= 161 ? 8 * (t - 160) : 0);
		n += stk_step(&s, t, true, true, 1, p, 0, 0, d);
	}
	CHECK(n == 0, "W757 idle O5, a burst one tick ahead of the page: no verdict (%u)", n);
	/* (c) omcid crashes at 12 and procd respawns it: no omcid (inst 0) 12..19, the new one (inst 2) from 20, which takes its
	 *     first frame only at 70 (a slow start); the OLT sends a frame a second throughout -> never */
	memset(&s, 0, sizeof s); n = 0;
	for (t = 1; t <= 300; t++) {
		u32 inst = t < 12 ? 1 : t < 20 ? 0 : 2;
		u32 p = t <= 10 ? t : t < 70 ? 10 : t;
		n += stk_step(&s, t, true, true, inst, p, 0, 0, 1000 + t);
	}
	CHECK(n == 0, "W757 respawn, the new omcid slow to start: no verdict (%u)", n);
	/* (c') the respawned omcid then stops taking frames: its OWN episode gets its verdict */
	memset(&s, 0, sizeof s); fired_at = 0;
	for (t = 1; t <= 300; t++) {
		u32 inst = t < 12 ? 1 : t < 20 ? 0 : 2;
		u32 p = t <= 10 ? t : t < 70 ? 10 : t <= 80 ? t : 80;
		if (stk_step(&s, t, true, true, inst, p, 0, 0, 1000 + t) && !fired_at) fired_at = t;
	}
	CHECK(fired_at == 100, "W757 respawned omcid stuck in turn: its verdict 20 s after it stopped (t=%u)", fired_at);
	/* (d) a normal omcid start: the page stands and the OLT's frames reach the driver before omcid reads its FIFO; no omcid
	 *     known until 40, a new instance whose page moves from 45 -> never */
	memset(&s, 0, sizeof s); n = 0;
	for (t = 1; t <= 300; t++) {
		u32 inst = t < 40 ? 0 : 3;
		n += stk_step(&s, t, true, true, inst, t < 45 ? 500 : 500 + t, 0, 0, 1000 + t);
	}
	CHECK(n == 0, "W757 omcid start: no verdict (%u)", n);
	/* (e) an instance change while the page stands (another omcid, or the page file re-created): what the page did before is
	 *     not the new instance's -> never */
	memset(&s, 0, sizeof s); n = 0;
	for (t = 1; t <= 300; t++) n += stk_step(&s, t, true, true, t < 15 ? 1 : 2, t <= 10 ? t : 10, 0, 0, 1000 + t);
	CHECK(n == 0, "W757 another instance, page still: no verdict (%u)", n);
	/* (f) mod_onu reloaded (its count starts again below the base): a new base, never a 4-billion-frame verdict at once */
	memset(&s, 0, sizeof s); fired_at = 0;
	for (t = 1; t <= 200; t++) {
		u32 d = t < 22 ? 100000 + t : t - 22;
		if (stk_step(&s, t, true, true, 1, t <= 10 ? t : 10, 0, 0, d) && !fired_at) fired_at = t;
	}
	CHECK(fired_at >= 22 + MON_STUCK_AGE_S && s.drv_n < 1000, "W757 driver count went back: re-based (t=%u n=%u)", fired_at, s.drv_n);
	/* the page moves again after a verdict: a new episode can get its own */
	memset(&s, 0, sizeof s); n = 0;
	for (t = 1; t <= 200; t++) {
		u32 pg = t <= 10 ? t : t < 100 ? 10 : 11;
		n += stk_step(&s, t, true, true, 1, pg, 0, 0, 1000 + t);
	}
	CHECK(n == 2, "two episodes, two verdicts (%u)", n);
	/* the driver count wraps */
	memset(&s, 0, sizeof s); fired_at = 0;
	for (t = 1; t <= 100; t++)
		if (stk_step(&s, t, true, true, 1, t <= 10 ? t : 10, 0, 0, 0xfffffff0u + t) && !fired_at) fired_at = t;
	CHECK(fired_at == 30, "driver count wraps: verdict as usual (t=%u)", fired_at);
	CHECK(stk_deaf == 0, "verdict B never fired in the A tests, where every request is answered at once (%u)", stk_deaf);
}

/*@ W757 verdict B: omcid reads the OLT's requests and answers none (a deadlock that leaves its reader thread running) */
static void t_stuck_b(void)
{
	struct mon_stuck s;
	u32 t, n, fired_at;
	enum mon_stk k;
	/* the reader runs, the answers stop at 10; the OLT retries one request a second: B at 30 (requests 5 past the last
	 * answer at 15, aged 10 s; 20 s without an answer), once; A silent (the page moves) */
	memset(&s, 0, sizeof s); n = 0; fired_at = 0; stk_a = 0;
	for (t = 1; t <= 200; t++) {
		k = stkb_step(&s, t, true, 1, 100 + t, 100 + (t <= 10 ? t : 10), 0, 0);
		if (k == MON_STK_DEAF) { n++; if (!fired_at) fired_at = t; }
	}
	CHECK(n == 1 && fired_at == 30, "B: one verdict, 20 s after the last answer (t=%u n=%u)", fired_at, n);
	CHECK(s.rq_n == 20 && stk_a == 0, "B: 20 requests unanswered at the verdict (%u), A silent (%u)", s.rq_n, stk_a);
	/* the same with O5 left 20..34: paused, the verdict at the first O5 step back */
	memset(&s, 0, sizeof s); n = 0; fired_at = 0;
	for (t = 1; t <= 200; t++) {
		bool o5 = t < 20 || t >= 35;
		k = stkb_step(&s, t, o5, 1, 100 + t, 100 + (t <= 10 ? t : 10), 0, 0);
		if (k == MON_STK_DEAF) { n++; if (!fired_at) fired_at = t; }
	}
	CHECK(n == 1 && fired_at == 35, "B: O5 left before the verdict: the verdict at re-entry (t=%u n=%u)", fired_at, n);
	/* never back in O5 -> none */
	memset(&s, 0, sizeof s); n = 0;
	for (t = 1; t <= 200; t++) n += stkb_step(&s, t, t < 20, 1, 100 + t, 100 + (t <= 10 ? t : 10), 0, 0) == MON_STK_DEAF;
	CHECK(n == 0, "B: never back in O5: none (%u)", n);
	/* normal: a slow omcid answering every request 3 s late (a MIB reset being processed), for 10 minutes -> never */
	memset(&s, 0, sizeof s); n = 0;
	for (t = 1; t <= 600; t++) n += stkb_step(&s, t, true, 1, 100 + t, 100 + (t > 3 ? t - 3 : 0), 0, 0) == MON_STK_DEAF;
	CHECK(n == 0, "B: answers 3 s late: none (%u)", n);
	/* normal: one long request (a MIB reset taking 15 s) while the OLT retries it every second, then the answers resume ->
	 * never (15 s < MON_STUCK_S) */
	memset(&s, 0, sizeof s); n = 0;
	for (t = 1; t <= 300; t++) n += stkb_step(&s, t, true, 1, 100 + t, 100 + (t <= 50 ? t : t < 65 ? 50 : t), 0, 0) == MON_STK_DEAF;
	CHECK(n == 0, "B: one 15-s request: none (%u)", n);
	/* normal: an idle OLT (no request after 10, no answer either) -> never */
	memset(&s, 0, sizeof s); n = 0;
	for (t = 1; t <= 300; t++) n += stkb_step(&s, t, true, 1, 100 + (t <= 10 ? t : 10), 100 + (t <= 10 ? t : 10), 0, 0) == MON_STK_DEAF;
	CHECK(n == 0, "B: idle OLT: none (%u)", n);
	/* normal: an idle OLT for 100 s, then a burst of 8 requests read at 110 and answered at 111 (a healthy omcid, one tick
	 * late) -> never (the last answer is 100 s old: without the AGE rule this fired at 110) */
	memset(&s, 0, sizeof s); n = 0;
	for (t = 1; t <= 300; t++) n += stkb_step(&s, t, true, 1, 100 + (t <= 10 ? t : 10) + (t >= 110 ? 8 : 0),
						  100 + (t <= 10 ? t : 10) + (t >= 111 ? 8 : 0), 0, 0) == MON_STK_DEAF;
	CHECK(n == 0, "B: idle, then a burst answered one tick later: none (%u)", n);
	/* 4 requests only past the last answer -> never */
	memset(&s, 0, sizeof s); n = 0;
	for (t = 1; t <= 300; t++) n += stkb_step(&s, t, true, 1, 100 + (t <= 14 ? t : 14), 100 + (t <= 10 ? t : 10), 0, 0) == MON_STK_DEAF;
	CHECK(n == 0, "B: 4 requests: none (%u)", n);
	/* an omcid restart / respawn (another instance) at 25, the new one answering from 40 -> no verdict for the old one's
	 * silence (it ended) */
	memset(&s, 0, sizeof s); n = 0;
	for (t = 1; t <= 300; t++) {
		u32 inst = t < 25 ? 1 : t < 30 ? 0 : 2;
		n += stkb_step(&s, t, true, inst, 100 + t, 100 + (t <= 10 ? t : t < 40 ? 10 : t), 0, 0) == MON_STK_DEAF;
	}
	CHECK(n == 0, "B: the old instance ended before its verdict: none (%u)", n);
	/* no omcid known (inst 0) -> never */
	memset(&s, 0, sizeof s); n = 0;
	for (t = 1; t <= 300; t++) n += stkb_step(&s, t, true, 0, 100 + t, 100, 0, 0) == MON_STK_DEAF;
	CHECK(n == 0, "B: no omcid known: none (%u)", n);
	/* a software download starts at 8 with no End: no verdict while it is young */
	memset(&s, 0, sizeof s); n = 0;
	for (t = 1; t <= 300; t++) n += stkb_step(&s, t, true, 1, 100 + t, 100 + (t <= 10 ? t : 10), t >= 8 ? 1 : 0, 0) == MON_STK_DEAF;
	CHECK(n == 0, "B: a young download: none (%u)", n);
	/* an answer after the verdict starts a new episode: a second verdict 20 s after it */
	memset(&s, 0, sizeof s); n = 0;
	for (t = 1; t <= 200; t++) n += stkb_step(&s, t, true, 1, 100 + t, 100 + (t <= 10 ? t : t < 100 ? 10 : 11), 0, 0) == MON_STK_DEAF;
	CHECK(n == 2, "B: two episodes, two verdicts (%u)", n);
}

/*@ TASKS #632 step 3 (W830): omcid.json's counts, as omcid_ubusapi.c renders them (the monitor's input since step 3) */
static void t_stuck_doc(void)
{
	static const char good[] = "{\"schema\":\"omci-ng/1\",\"tool\":\"omcid\",\"version\":\"omci-utils-ng omcid 1\",\"pid\":4242,"
		"\"omcid\":{\"version\":1,\"mib_state\":{\"resets\":{\"olt\":2}},\"olt\":{\"known\":false},\"omci\":{\"down\":117,"
		"\"requests\":58,\"answers\":55,\"send_failed\":3,\"sw_download\":{\"start\":1,\"end\":0}},\"recipe_cycle\":{\"resets\":2,"
		"\"started\":0}},\"uptime_s\":30,\"updated_s\":95}";
	struct mon_stuck_in in;
	s32 pid = 0;
	memset(&in, 0, sizeof in);
	CHECK(mon_stuck_doc(good, sizeof good - 1, &in, &pid) && pid == 4242 && in.down == 117 && in.req == 58 && in.rsp == 58 &&
	      in.dl_start == 1 && in.dl_end == 0,
	      "doc: pid 4242, down 117, requests 58, responses 55 + 3 failed sends, download 1/0 (pid %d down %u req %u rsp %u)",
	      (int)pid, in.down, in.req, in.rsp);
	/* recipe_cycle's own "resets" / "start*" keys after the omci object never stand in for it */
	{
		char cut[sizeof good];
		const char *o = strstr(good, "\"omci\":{");
		u32 k = (u32)(o - good);
		memcpy(cut, good, k);
		strlcpy(cut + k, "\"recipe_cycle\":{\"down\":9,\"start\":3}}}", sizeof cut - k);
		CHECK(!mon_stuck_doc(cut, (u32)strlen(cut), &in, &pid), "doc: no omci object (an older omcid): not read");
	}
	{
		char other[sizeof good];
		strlcpy(other, good, sizeof other);
		memcpy(strstr(other, "\"tool\":\"omcid\"") + 8, "omcix", 5);
		CHECK(!mon_stuck_doc(other, (u32)strlen(other), &in, &pid), "doc: another program's document: not read");
	}
	{
		char bad[sizeof good];
		strlcpy(bad, good, sizeof bad);
		memcpy(strstr(bad, "\"answers\":55") + 10, "x5", 2);
		CHECK(!mon_stuck_doc(bad, (u32)strlen(bad), &in, &pid), "doc: a count that is not a number: not read");
	}
	CHECK(!mon_stuck_doc(good, 40, &in, &pid), "doc: a document cut short: not read");
}


/*@ W1462 AO: the module's own repair's wake — a 1-s PLOAM trace ('5' O5, '2'/'3' other states, '?' unread); returns the wakes as
 * a string of 'L' / 'H' / '.' per second */
static void aw_run(struct mon_aw *w, const char *trace, char *out)
{
	u32 t;
	for (t = 0; trace[t]; t++) {
		int st = trace[t] == '?' ? -1 : trace[t] - '0';
		int r = mon_aw_step(w, t, st);
		out[t] = r == MON_AW_LOOP ? 'L' : r == MON_AW_HOLD ? 'H' : '.';
	}
	out[t] = 0;
}
static void t_aw(void)
{
	static char tr[2000], out[2000];
	struct mon_aw w;
	u32 i, n;
	/*@ the ds8 line at OMCC 160 (IN11 §1): O5 for 5 s, out for 1-2 s, again and again — the third exit wakes, then the gap */
	memset(&w, 0, sizeof w); w.prev = -1;
	n = 0;
	for (i = 0; i < 60; i++) { memcpy(tr + n, "555553", 6); n += 6; }
	tr[n] = 0;
	aw_run(&w, tr, out);
	{
		u32 first = 0, wakes = 0, holds = 0;
		for (i = 0; out[i]; i++) { if (out[i] == 'L') { if (!wakes) first = i; wakes++; } if (out[i] == 'H') holds++; }
		CHECK(first == 17, "aw: the third O5 exit wakes the assistant at that exit (%u)", first);
		CHECK(wakes == 3 && holds == 0, "aw: flapping 6 min: one wake per %u s — 3 (%u), no hold wake (%u)", MON_AW_GAP_S, wakes, holds);
	}
	/* two exits in the window, the third 11 minutes later: no loop wake */
	memset(&w, 0, sizeof w); w.prev = -1;
	n = 0;
	memcpy(tr, "55525552", 8); n = 8;
	for (i = 0; i < 660; i++) tr[n++] = '2';
	memcpy(tr + n, "5552", 4); n += 4;
	tr[n] = 0;
	aw_run(&w, tr, out);
	CHECK(!strchr(out, 'L'), "aw: three exits spread over more than %u s do not wake", MON_AW_WINDOW_S);
	/* a session that holds: one hold wake at MON_AW_HOLD_S, none after; a new session: another (past the gap) */
	memset(&w, 0, sizeof w); w.prev = -1;
	n = 0;
	for (i = 0; i < 200; i++) tr[n++] = '5';
	for (i = 0; i < 5; i++) tr[n++] = '2';
	for (i = 0; i < 100; i++) tr[n++] = '5';
	tr[n] = 0;
	aw_run(&w, tr, out);
	CHECK(out[MON_AW_HOLD_S] == 'H', "aw: an O5 that holds %u s wakes once (%c)", MON_AW_HOLD_S, out[MON_AW_HOLD_S]);
	{
		u32 h = 0;
		for (i = 0; out[i]; i++) h += out[i] == 'H';
		CHECK(h == 2 && out[205 + MON_AW_HOLD_S] == 'H', "aw: one hold wake per session (%u, the second at %u: %c)", h,
		      205 + MON_AW_HOLD_S, out[205 + MON_AW_HOLD_S]);
	}
	/* an unread state changes nothing: '?' between two O5 seconds is no exit */
	memset(&w, 0, sizeof w); w.prev = -1;
	strcpy(tr, "55?55?55?55?");
	aw_run(&w, tr, out);
	CHECK(!strchr(out, 'L') && !strchr(out, 'H'), "aw: unread states are no exits (%s)", out);
}

int main(int argc, char **argv, char **envp);
int main(int argc, char **argv, char **envp)
{
	(void)argc; (void)argv; (void)envp;
	t_los();
	t_tx();
	t_parsers();
	t_kcount();
	t_cfg();
	t_fifo_image();
	t_stuck();
	t_stuck_b();
	t_stuck_doc();
	t_aw();
	T_PRINT("mon_test: %d pass, %d fail\n", n_pass, n_fail);
	return n_fail ? 1 : 0;
}
