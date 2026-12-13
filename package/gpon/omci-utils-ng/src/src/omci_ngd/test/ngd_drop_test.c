/* SPDX-License-Identifier: GPL-2.0-only */
/*@ ngd_drop_test.c — unit tests of ngd_drop.c, the drop recorder (TASKS #701, W1097). Host x86_64 + ASan/UBSan and MIPS under
 * qemu. Every assertion name starts with "drop:"; the mutation runner (mutate.py, kind "unit") keys on them.
 *
 * t_replay replays the live unit's 2026-11-03 13:28 event (W1093 / W1094: two Deactivate_ONU-ID 11 s apart, the re-ranging of
 * this ONU and of a neighbour, the OLT's MIB resets) through the REAL event model (ngd_ev.c) element by element, with 5-s and
 * minute samples and omcid's log (omci_log.h's own writer) — and t_day then pushes a full day of ring traffic through the same
 * model, log and samplers: the record must come out byte for byte as it went in. NGD_DROP_TEST_DOC=<dir>: the replayed document
 * is written there (drops.json) for the stripper's check (status_check.py) and test-status-json. */
#include "ngd_drop.h"
#include "ngd_ev.h"
#include "ngd_live.h"
#include "ngd.h"
#include "omci_log.h"
#include "omng_status.h"
#include "str/str.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

#if defined(__mips__)
#define SAY(fmt, ...) dprintf(2, fmt, ##__VA_ARGS__)
#else
#define SAY(fmt, ...) fprintf(stderr, fmt, ##__VA_ARGS__)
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
static bool has(const char *hay, const char *needle) { return strstr(hay, needle) != NULL; }
static u32 count_of(const char *hay, const char *needle)
{
	u32 n = 0;
	for (const char *p = hay; (p = strstr(p, needle)); p += strlen(needle)) n++;
	return n;
}

static void be32(u8 *p, u32 v) { p[0] = (u8)(v >> 24); p[1] = (u8)(v >> 16); p[2] = (u8)(v >> 8); p[3] = (u8)v; }
static u32 el(u8 *b, u32 id, const void *pl, u32 n)
{
	be32(b, id);
	be32(b + 4, n);
	if (n) memcpy(b + 8, pl, n);
	return 8 + n;
}

/* the world: the event model, the recorder over a store this test owns, omcid's log, the clocks */
static struct ngd_ev M;
static struct ngd_drop D;
static struct ngd_drop_store S;
static u8 olog[OLOG_FILE_BYTES] __attribute__((aligned(8)));
static u64 now;
static const s64 OFF = 1793604822000ll;   /*@ wall - mono: mono 107,705,452 ms = 2026-11-03T13:28:47.452Z (W1094's clock map) */
static char doc[NGD_DROP_JSON_CAP + 4096];

/* this ONU's serial and a neighbour's (planted: no form of either may reach the document) */
static const u8 OWN_SN[8] = { 'H', 'W', 'T', 'C', 0x5e, 0xed, 0x1a, 0x2b };
static const u8 NB_SN[8] = { 'Z', 'T', 'E', 'G', 0xc4, 0x51, 0x2a, 0x77 };
static const u8 PW[10] = { 'q', 'Z', '7', 'x', 'P', 'w', '4', 'k', 'R', '2' };

static void feed(u8 *b, u32 n)
{
	ngd_ev_onu(&M, now, b, n, false);
	ngd_drop_scan(&D, &M, now, OFF);                 /* the daemon scans after every element (omci_ngd.c drain_dev) */
}
static void ploam(u32 dir_id, u8 onu, u8 mid, const u8 c[10])
{
	u8 b[32], m[12];
	m[0] = onu;
	m[1] = mid;
	memcpy(m + 2, c, 10);
	feed(b, el(b, dir_id, m, 12));
}
static void ds(u8 onu, u8 mid, const u8 c[10]) { ploam(NGD_ONU_EV_PLOAM_DS, onu, mid, c); }
static void us(u8 mid, const u8 c[10]) { ploam(NGD_ONU_EV_PLOAM_US, 7, mid, c); }
static void state(u32 st, u32 prev)
{
	u8 b[32], p[12];
	be32(p, st); be32(p + 4, prev); be32(p + 8, (u32)now);
	feed(b, el(b, NGD_ONU_EV_STATE, p, 12));
}
static void link_ev(u32 port, u32 old, u32 nw)
{
	u8 b[40], p[20];
	be32(p, port); be32(p + 4, old); be32(p + 8, nw); be32(p + 12, 5); be32(p + 16, 1);
	feed(b, el(b, NGD_ONU_EV_LINK, p, 20));
}
static void alarm(u32 code, bool set)
{
	u8 b[24], p[8];
	be32(p, code); be32(p + 4, set);
	feed(b, el(b, NGD_ONU_EV_ALARM, p, 8));
}
static void sample5(s32 rx)
{
	s32 v[NGD_DROP_COLS];
	for (u32 c = 0; c < NGD_DROP_COLS; c++) v[c] = (s32)(c * 100u);
	v[2] = rx;
	v[NGD_DROP_COL_MEM] = 19000;
	ngd_drop_sample(&D, 5, now, v);
}
static void samplem(void)
{
	s32 v[NGD_DROP_COLS];
	for (u32 c = 0; c < NGD_DROP_COLS; c++) v[c] = (s32)(c * 7u);
	v[3] = NGD_LIVE_NULL;
	ngd_drop_sample(&D, 60, now, v);
}
/* one OMCI message into omcid's log (baseline: tid, mt, 0x0a, class, instance, 32 content bytes, trailer) */
static void omci(u32 dir, u16 tid, u8 mt, u16 cls, u16 inst, u8 c0, u8 c1, u8 c2)
{
	u8 m[48];
	memset(m, 0, sizeof m);
	m[0] = (u8)(tid >> 8); m[1] = (u8)tid; m[2] = mt; m[3] = 0x0a;
	m[4] = (u8)(cls >> 8); m[5] = (u8)cls; m[6] = (u8)(inst >> 8); m[7] = (u8)inst;
	m[8] = c0; m[9] = c1; m[10] = c2;
	memcpy(m + 20, PW, 10);                         /* a planted "credential" in the contents: the record never holds contents */
	olog_put(olog, dir, 0, dir ? 1u : 3u, (u32)(now / 1000u), (u32)(now % 1000u), m, 48, NULL, 0);
}
static int pull(void) { return ngd_drop_omci(&D, olog, sizeof olog); }
static void step(u32 ms) { now += ms; }
/* the daemon's per-wake order: close a due record (its last OMCI pull first), then scan */
static void wake(void)
{
	if (ngd_drop_close_due(&D, now)) {
		pull();
		ngd_drop_close(&D, now, OFF);
	}
	ngd_drop_scan(&D, &M, now, OFF);
	if (ngd_drop_open_rec(&D)) pull();
}

static const char *render(void)
{
	strbuf sb;
	sb_init(&sb, doc, sizeof doc);
	ngd_drop_json_body(&sb, &D, "t", 7, now, OFF);
	omng_env_close(&sb, 1, (u32)(now / 1000u));
	expect(sb_ok(&sb), "drop: document fits the buffer");
	return doc;
}
/* the "records":[...] part of a rendering (the document's own clock fields move; a frozen record does not) */
static char *records_of(const char *d)
{
	const char *p = strstr(d, "\"records\":["), *q = p ? strstr(p, ",\"uptime_s\":") : NULL;
	if (!p || !q) return strdup("");
	return strndup(p, (size_t)(q - p));
}

/* a serial, its digits or the planted password in any usual form */
static bool leaks(const char *t, const u8 *b, u32 n, u32 from)
{
	char f[4][64];
	strbuf s;
	for (u32 k = 0; k < 4; k++) {
		sb_init(&s, f[k], sizeof f[k]);
		for (u32 i = from; i < n; i++) {
			if (k == 0) sb_putc(&s, (char)b[i]);
			else if (k == 1) sb_printf(&s, "%02x", b[i]);
			else if (k == 2) sb_printf(&s, "%02X", b[i]);
			else sb_printf(&s, i > from ? ",%u" : "%u", b[i]);
		}
		if (has(t, f[k])) return true;
	}
	return false;
}

static void world(void)
{
	memset(&M, 0, sizeof M);
	ngd_ev_init(&M);
	ngd_drop_format(&S, 0);
	expect(ngd_drop_attach(&D, &S, &M, 0), "drop: a fresh store attaches");
	olog_init(olog, sizeof olog, 0, 1);
	now = 100000000ull;
}

static void advance_to(u64 t);

/*@ the 2026-11-03 13:28 event (W1094's timeline, W1093's steptrace): mono ms 107,705,445 = the first Deactivate_ONU-ID */
static void replay(void)
{
	static const u8 z[10], uo[10] = { 0xaa, 2, 3, 0, 0, 0, 0, 0x20, 0, 0 };
	u8 c[10];
	ngd_ev_seed_state(&M, now, 5, 4, (u32)now);
	us(0x01, (const u8[10]){ 'H', 'W', 'T', 'C', 0x5e, 0xed, 0x1a, 0x2b, 0, 0x05 });   /* our Serial_Number_ONU */
	us(0x02, PW);                                                                       /* the Password (a credential) */
	/* a quiet line: 5-s samples, the OLT's chatter, a PM poll — until 107,640 s */
	while (now < 107640000ull) {
		step(5000);
		sample5(14100);
		ds(255, 0x01, uo);                         /* Upstream_Overhead (chatter) */
		us(0x08, (const u8[10]){ 0, 0, 0, 0, 1 }); /* REI */
		if (now % 60000u < 5000u) samplem();
		if (now % 900000u < 5000u) { omci(0, 0x1000, 0x49, 425, 1, 0x80, 0, 0); omci(1, 0x1000, 0x29, 425, 1, 0, 0x80, 0); }
		wake();
	}
	expect(D.s->recorded == 0, "drop: no record while O5 holds");
	/* 107,661.79 PON-ID broadcast (its id text is personal: never in a record) */
	advance_to(107661790ull);
	ds(255, 0x15, (const u8[10]){ 0x01, 'P', 'O', 'N', 'I', 'D', '1', '2', 0x01, 0x10 });
	wake();
	/* OMCI the minute before: a Get of ONU-G */
	advance_to(107690000ull);
	omci(0, 0x2000, 0x49, 256, 0, 0xff, 0xf0, 0);
	omci(1, 0x2000, 0x29, 256, 0, 0, 0xff, 0xf0);
	wake();
	/* THE CAUSE: Deactivate_ONU-ID x3 to ONU-ID 7, then O5 -> O2 (7 ms later) */
	advance_to(107705445ull);
	ds(7, 0x05, z); ds(7, 0x05, z); ds(7, 0x05, z);
	now = 107705452ull;
	state(2, 5);
	link_ev(0, 1, 0);                              /* the host link follows the PON (onu_netdev): inside the record */
	wake();
	expect(D.s->recorded == 1 && ngd_drop_open_rec(&D), "drop: the O5 exit opened a record");
	/* re-activation: Upstream_Overhead, Serial_Number_Mask, Assign_ONU-ID (ours, then a neighbour's x5), Ranging_Time */
	advance_to(107713760ull); state(3, 2);
	memset(c, 0, sizeof c); c[0] = 1; memcpy(c + 1, OWN_SN, 8);
	now = 107714656ull;
	for (int k = 0; k < 3; k++) { c[0] = 7; ds(255, 0x03, c); }
	memcpy(c + 1, NB_SN, 8);
	for (int k = 0; k < 5; k++) { c[0] = 14; ds(255, 0x03, c); }
	now = 107714657ull; state(4, 3);
	us(0x01, (const u8[10]){ 'H', 'W', 'T', 'C', 0x5e, 0xed, 0x1a, 0x2b, 0, 0x05 });
	now = 107714860ull; ds(7, 0x04, (const u8[10]){ 0, 0, 0x03, 0xf8, 0x33 }); state(5, 4);
	link_ev(0, 0, 1);
	now = 107714920ull; ds(7, 0x0e, (const u8[10]){ 1, 0, 0x70 });
	us(0x09, (const u8[10]){ 0x0e });
	wake();
	/* THE SECOND: 1.4 s after O5 */
	advance_to(107716283ull);
	ds(7, 0x05, z); ds(7, 0x05, z); ds(7, 0x05, z);
	now = 107716292ull; state(2, 5);
	link_ev(0, 1, 0);
	wake();
	advance_to(107720330ull); state(3, 2);
	now = 107720969ull;
	memcpy(c + 1, NB_SN, 8);
	for (int k = 0; k < 3; k++) { c[0] = 14; ds(255, 0x03, c); }
	advance_to(107727070ull);
	memcpy(c + 1, OWN_SN, 8);
	c[0] = 7; ds(255, 0x03, c);
	state(4, 3);
	now = 107727280ull; state(5, 4); link_ev(0, 0, 1);
	/* the OLT's MIB resets and the upload (a stream of MIB upload next: one entry each way) */
	for (u32 r = 0; r < 4; r++) {
		advance_to(107729000ull + r * 2500u);
		omci(0, (u16)(0x3000 + r), 0x4f, 2, 0, 0, 0, 0);
		omci(1, (u16)(0x3000 + r), 0x2f, 2, 0, 0, 0, 0);
	}
	advance_to(107739000ull);
	omci(0, 0x3100, 0x4d, 2, 0, 0, 0, 0);
	omci(1, 0x3100, 0x2d, 2, 0, 0, 0x50, 0);
	for (u32 k = 0; k < 80; k++) {
		now += 10;
		omci(0, (u16)(0x3200 + k), 0x4e, 2, 0, (u8)(k >> 8), (u8)k, 0);
		omci(1, (u16)(0x3200 + k), 0x2e, 2, 0, 0x01, 0x00, 0x00);
	}
	omci(0, 0x3300, 0x48, 84, 1, 0x80, 0, 0);           /* a Set: its attribute mask */
	omci(1, 0x3300, 0x28, 84, 1, 0, 0, 0);
	wake();
	/* to the end of the window, with samples */
	advance_to(107716292ull + NGD_DROP_AFTER_MS + 10000u);
}

/* time passes to t: a 5-s sample on every 5-s boundary, a minute sample on every minute, the OLT's chatter, a wake-up each */
static void advance_to(u64 t)
{
	static const u8 uo[10] = { 0xaa, 2, 3, 0, 0, 0, 0, 0x20, 0, 0 };
	while ((now / 5000u + 1u) * 5000u <= t) {
		now = (now / 5000u + 1u) * 5000u;
		sample5(14168);
		ds(255, 0x01, uo);
		if (now % 60000u == 0) samplem();
		wake();
	}
	now = t;
}

static const char *find_ploam(const char *d, const char *name, u32 nth)
{
	char n[64];
	snprintf(n, sizeof n, "\"name\":\"%s\"", name);
	const char *p = d;
	for (u32 i = 0; i <= nth; i++) {
		p = strstr(p, n);
		if (!p) return NULL;
		if (i < nth) p += strlen(n);
	}
	return p;
}

static void t_replay(void)
{
	world();
	replay();
	const char *d = render();
	struct ngd_drop_rec *r = &S.rec[0];
	expect(S.recorded == 1 && r->state == NGD_DROP_CLOSED && !ngd_drop_open_rec(&D),
	       "drop: ONE record for the two exits 11 s apart, closed after its window");
	expect(r->trigger == NGD_DROP_T_O5 && r->from == 5 && r->to == 2 && r->exits == 2 && r->link_drops == 2,
	       "drop: trigger o5_exit 5 -> 2, two exits, the host link's two drops counted inside it");
	expect(r->t_ms == 107705452ull && r->start_ms == 107645452ull && r->end_ms == 107716292ull + NGD_DROP_AFTER_MS,
	       "drop: the window runs 60 s before the first exit to 120 s after the last");
	/* the cause is in the record, before the exit */
	const char *dz = find_ploam(d, "Deactivate_ONU-ID", 0), *ex = strstr(d, "\"state\":2,\"previous\":5");
	expect(dz && ex && has(d, "{\"mono_ms\":107705445,\"wall\":\"2026-11-03T13:28:47.445Z\",\"last_ms\":107705445,\"count\":3,"
	                          "\"dir\":\"ds\",\"id\":5,\"name\":\"Deactivate_ONU-ID\",\"onu_id\":7"),
	       "drop: the first Deactivate_ONU-ID (x3, ONU-ID 7, before the exit) is kept — the message the kept ring had lost on 2026-11-03");
	expect(has(d, "{\"mono_ms\":107716283,\"wall\":\"2026-11-03T13:28:58.283Z\",\"last_ms\":107716283,\"count\":3,\"dir\":\"ds\",\"id\":5"),
	       "drop: the second Deactivate_ONU-ID run, copied at its first message, ends with its count (x3)");
	expect(count_of(d, "\"name\":\"Deactivate_ONU-ID\"") == 2, "drop: both Deactivate_ONU-ID runs are in the record");
	expect(has(d, "\"dir\":\"us\",\"id\":1,\"name\":\"Serial_Number_ONU\"") && has(d, "\"name\":\"Acknowledge\""),
	       "drop: upstream PLOAMs (the ONU's own) are in the record");
	expect(has(d, "\"info\":\"assign=7 target=self\",\"maker\":\"HWTC\"") &&
	       has(d, "\"info\":\"target=other neighbour=A\",\"maker\":\"ZTEG\""),
	       "drop: an Assign_ONU-ID says whether its serial was ours, with its maker code; the neighbour by its pseudonym (TASKS #786)");
	expect(count_of(d, "\"info\":\"assign=7 target=self\"") == 2 && count_of(d, "\"info\":\"target=other neighbour=A\"") == 2,
	       "drop: our Assign_ONU-ID and a neighbour's back to back stay separate entries (a run keeps one target)");
	expect(!has(d, "assign=14"), "drop: no neighbour ONU-ID anywhere (TASKS #786)");
	expect(!leaks(d, OWN_SN, 8, 4) && !leaks(d, NB_SN, 8, 4), "drop: no serial digits (ours or the neighbour's) anywhere");
	expect(!leaks(d, PW, 10, 0), "drop: no credential byte (the PLOAM password, an OMCI content) anywhere");
	expect(!has(d, "PONID12") && !has(d, "\"ident\""), "drop: no PON-ID text, no ident field");
	expect(has(d, "\"wall\":\"2026-11-03T13:28:47.452Z\""), "drop: wall-clock time of the exit (mono + the clock's offset)");
	expect(has(d, "\"trigger\":\"o5_exit\"") && has(d, "\"state\":\"closed\""), "drop: the record is closed, trigger named");
	/* OMCI: the minute before and the MIB resets after; a MIB upload next stream is one entry each way */
	expect(has(d, "\"action\":9,\"action_name\":\"Get\",\"ar\":true,\"ak\":false,\"cls\":256,\"inst\":0,\"result\":null,\"result_name\":null,\"mask\":65520"),
	       "drop: the OMCI minute before (a Get of ONU-G with its mask) is in the record");
	expect(count_of(d, "\"action_name\":\"MIB reset\"") == 8, "drop: the four MIB resets, request and answer");
	expect(has(d, "\"count\":80,") && count_of(d, "\"action_name\":\"MIB upload next\"") == 2,
	       "drop: 80 MIB upload next each way are ONE entry each way");
	expect(has(d, "\"action_name\":\"Set\",\"ar\":true,\"ak\":false,\"cls\":84,\"inst\":1,\"result\":null,\"result_name\":null,\"mask\":32768"),
	       "drop: a Set request keeps its attribute mask");
	expect(!has(d, "\"cls\":425"), "drop: OMCI outside the window is not taken");
	/* samples */
	if (!(r->n_s5 >= 34 && r->n_s5 <= 40)) SAY("  n_s5 %u lost %u n_sm %u\n", r->n_s5, r->lost_s5, r->n_sm);
	expect(r->n_s5 >= 34 && r->n_s5 <= 40 && r->lost_s5 == 0, "drop: the 5-s samples cover the window (~38)");
	expect(r->n_sm >= 3 && r->n_sm <= 6, "drop: the minute samples cover the window");
	expect(has(d, "\"optic.rx_nw\":[14168,") && has(d, "\"optic.tx_nw\":[null"), "drop: sample values by column, null kept");
	expect(r->lost_pl == 0 && r->lost_tl == 0 && r->lost_om == 0, "drop: nothing of this event was lost");
	expect(has(d, "\"tool\":\"drops\"") && has(d, "\"recorded\":1") && has(d, "\"kept\":4"), "drop: the envelope and counts");
	const char *dir = getenv("NGD_DROP_TEST_DOC");
	if (dir && *dir) {
		char p[512];
		snprintf(p, sizeof p, "%s/drops.json", dir);
		FILE *f = fopen(p, "w");
		if (f) { fputs(d, f); fclose(f); }
		expect(f != NULL, "drop: the replayed document written for the stripper check");
	}
}

/* a full day of ring traffic after the record closed: 17,280 5-s samples, 1,440 minute samples, ~17,000 PLOAM entries (chatter
 * whose decode changes), link TCAs and 15-min intervals, alarms set / cleared, ~9,600 OMCI messages (the 128 KiB log wraps ~5
 * times) — and no trigger. The record must be byte for byte what it was. */
static void t_day(void)
{
	world();
	replay();
	char *before = records_of(render());
	u32 rec_before = S.recorded;
	u8 c[10];
	u64 end = now + 86400000ull;
	u32 k = 0;
	while (now < end) {
		step(5000);
		k++;
		sample5((s32)(14000 + k % 300));
		memset(c, 0, sizeof c);
		c[0] = (u8)(k % 251);                       /* a guard that changes: no chatter merge */
		ds(255, 0x01, c);
		us(0x08, (const u8[10]){ 0, 0, 0, (u8)k, (u8)(k & 15) });
		if (k % 3 == 0) { c[0] = (u8)k; ds(255, 0x12, c); }
		if (k % 12 == 0) samplem();
		if (k % 180 == 0) {                         /* every 15 min: an interval end, a TCA, an alarm pair, a PM poll */
			u8 b[16], tca[2] = { 0, 1 };
			feed(b, el(b, NGD_ONU_EV_15MIN, NULL, 0));
			feed(b, el(b, NGD_ONU_EV_GPE_TCA, tca, 2));
			alarm(0, true);
			alarm(0, false);
			link_ev(1, 0, 1);                       /* a link coming UP is no drop */
			for (u32 q = 0; q < 50; q++) { omci(0, (u16)q, 0x5c, 334, (u16)q, 0, 0, 0); omci(1, (u16)q, 0x3c, 334, (u16)q, 0, 0, 0); }
		}
		wake();
	}
	char *after = records_of(render());
	expect(S.recorded == rec_before, "drop: a day of ring traffic without a trigger opens no record");
	SAY("  day: pl_n %u lk_n %u al_n %u log head %u\n", M.pl_n, M.lk_n, M.al_n, ((const struct olog_hdr *)olog)->head);
	expect(M.pl_n > 10000u && M.lk_n > 250u && M.al_n > 150u && ((const struct olog_hdr *)olog)->head > 9000u,
	       "drop: the day really went through the rings and the log (probe: the rings wrapped many times)");
	if (strcmp(before, after)) {
		u32 i = 0;
		while (before[i] && before[i] == after[i]) i++;
		SAY("  differs at %u: before ...%.120s\n  after ...%.120s\n", i, before + (i > 40 ? i - 40 : 0), after + (i > 40 ? i - 40 : 0));
	}
	expect(!strcmp(before, after), "drop: the record is byte for byte the same after a day of ring traffic");
	free(before);
	free(after);
}

/* the store's bound: N records, the oldest replaced; every list capped and its overflow counted */
static void t_bound(void)
{
	static const u8 z[10];
	world();
	ngd_ev_seed_state(&M, now, 5, 4, (u32)now);
	for (u32 i = 0; i < NGD_DROP_N + 3u; i++) {
		now += 1000000u;
		ds(7, 0x05, z);
		state(2, 5);
		wake();
		/* a storm inside the record: more PLOAM entries than it holds (alternating types: no run merge) */
		for (u32 q = 0; q < NGD_DROP_PL_N + 50u; q++) { now += 10; ds(7, (u8)(q & 1 ? 0x0a : 0x08), (const u8[10]){ (u8)q, (u8)q, (u8)(q << 4) }); }
		state(5, 4);
		now += NGD_DROP_AFTER_MS + 1000u;
		wake();
	}
	u32 ids = 0, open = 0;
	for (u32 i = 0; i < NGD_DROP_N; i++) { ids += S.rec[i].id; open += S.rec[i].state == NGD_DROP_OPEN; }
	expect(S.recorded == NGD_DROP_N + 3u && !open, "drop: every exit made a record");
	expect(ids == 4u + 5u + 6u + 7u, "drop: only the newest N records are kept (the oldest replaced)");
	expect(S.rec[0].n_pl == NGD_DROP_PL_N && S.rec[0].lost_pl > 0, "drop: a list stops at its cap and counts the rest");
	const char *d = render();
	expect(has(d, "\"recorded\":7,\"replaced\":3"), "drop: the document says how many records were replaced");
	expect(count_of(d, "{\"id\":") == NGD_DROP_N, "drop: N records in the document");
	SAY("ngd_drop_test: store %u B (%u records), drops.bin the same\n", (unsigned)sizeof(struct ngd_drop_store), NGD_DROP_N);
	expect(sizeof(struct ngd_drop_store) <= 96u * 1024u, "drop: the store is a fixed block under 96 KiB");
}

/* the worst-case document: every record full, every string at its longest */
static void t_size(void)
{
	world();
	for (u32 i = 0; i < NGD_DROP_N; i++) {
		struct ngd_drop_rec *r = &S.rec[i];
		r->id = i + 1u;
		r->state = NGD_DROP_CLOSED;
		r->trigger = NGD_DROP_T_LINK;
		r->t_ms = r->end_ms = r->last_trigger_ms = r->closed_ms = 0xffffffffffull;
		r->from = r->to = r->port = r->exits = r->link_drops = 0xffffffffu;
		r->wall_off_ms = -0x7fffffffffffll;
		r->n_tl = NGD_DROP_TL_N; r->n_pl = NGD_DROP_PL_N; r->n_al = NGD_DROP_AL_N; r->n_lk = NGD_DROP_LK_N;
		r->n_os = NGD_DROP_OS_N; r->n_om = NGD_DROP_OM_N; r->n_s5 = NGD_DROP_S5_N; r->n_sm = NGD_DROP_SM_N;
		r->lost_tl = r->lost_pl = r->lost_al = r->lost_lk = r->lost_os = r->lost_om = r->lost_s5 = r->lost_sm = r->omci_skipped = 0xffffffffu;
		for (u32 k = 0; k < NGD_DROP_TL_N; k++) r->tl[k] = (struct ngd_drop_tl){ 0xffffffffffull, 0xffffffffu, 0xffffffffu };
		for (u32 k = 0; k < NGD_DROP_PL_N; k++) {
			struct ngd_drop_pl *e = &r->pl[k];
			e->t_ms = e->last_ms = 0xffffffffffull; e->count = 0xffffffffu; e->dir = NGD_DIR_DS; e->id = 0x16; e->onu_id = 255;
			e->has_onu = e->secret = e->has_maker = 1; memset(e->maker, 0x01, 4);    /* \x01 x4: the longest maker text */
			memset(e->info, '"', NGD_EV_INFO - 1u); e->info[NGD_EV_INFO - 1u] = 0;   /* every byte escaped */
		}
		for (u32 k = 0; k < NGD_DROP_AL_N; k++) r->al[k] = (struct ngd_drop_al){ 0xffffffffffull, 0xffffffffu, NGD_AL_OPTIC, NGD_ALK_TX_DISABLE, 1, 0 };
		for (u32 k = 0; k < NGD_DROP_LK_N; k++)
			r->lk[k] = (struct ngd_drop_lk){ 0xffffffffffull, 0xffffffffu, 0xffffffffu, 0xffffffffu, 0xffffffffu, 0xffffffffu, 0xffffffffu, NGD_LK_BRIDGE_PORT_TCA, 0x1f, { 0, 0 } };
		for (u32 k = 0; k < NGD_DROP_OS_N; k++) r->os[k] = (struct ngd_drop_os){ 0xffffffffffull, 0xffffffffu };
		for (u32 k = 0; k < NGD_DROP_OM_N; k++)
			r->om[k] = (struct ngd_drop_om){ 0xffffffffffull, 0xffffffffffull, 0xffffffffu, 0xffffffffu, 0xffff, 0xffff, 0xffff, 0xffff, 0xffff,
							 1, 0x7c, 9, 1, 1, 2, 0xff, 0 };
		for (u32 k = 0; k < NGD_DROP_S5_N; k++) { r->s5[k].t_ms = 0xffffffffffull; for (u32 c = 0; c < NGD_DROP_COLS; c++) r->s5[k].v[c] = -2147483647; }
		for (u32 k = 0; k < NGD_DROP_SM_N; k++) { r->sm[k].t_ms = 0xffffffffffull; for (u32 c = 0; c < NGD_DROP_COLS; c++) r->sm[k].v[c] = -2147483647; }
	}
	S.recorded = 0xffffffffu;
	S.attached = 0xffffffffu;
	strbuf sb;
	sb_init(&sb, doc, sizeof doc);
	ngd_drop_json_body(&sb, &D, "omci-utils-ng 9.99.99-worst", 2147483647, 0xffffffffffull, -0x7fffffffffffll);
	omng_env_close(&sb, 0xffffffffu, 0xffffffffu);
	SAY("ngd_drop_test: worst-case drops.json %u B (cap %u)\n", sb.len, NGD_DROP_JSON_CAP);
	expect(sb_ok(&sb) && sb.len + 64u <= NGD_DROP_JSON_CAP, "drop: the worst-case document fits NGD_DROP_JSON_CAP");
}

/* a restart: the store attaches, an open record says `restarted`; a store that does not hold is refused */
static void t_attach(void)
{
	static const u8 z[10];
	world();
	ngd_ev_seed_state(&M, now, 5, 4, (u32)now);
	now += 100000u;
	ds(7, 0x05, z);
	state(2, 5);
	wake();
	expect(ngd_drop_open_rec(&D) != NULL, "drop: open before the restart");
	struct ngd_ev m2;
	struct ngd_drop d2;
	ngd_ev_init(&m2);
	expect(ngd_drop_attach(&d2, &S, &m2, now + 10), "drop: the store of a daemon of this boot attaches");
	expect(ngd_drop_open_rec(&d2) && ngd_drop_open_rec(&d2)->restarted && S.attached == 2,
	       "drop: the open record survives a restart and says so");
	struct ngd_drop_store bad = S;
	bad.rec[0].n_pl = NGD_DROP_PL_N + 1u;
	expect(!ngd_drop_attach(&d2, &bad, &m2, now + 10), "drop: a store with a count past its cap is refused");
	bad = S;
	expect(!ngd_drop_attach(&d2, &bad, &m2, 1000), "drop: a store with times after now (another boot's) is refused");
	bad = S;
	bad.magic ^= 1u;
	expect(!ngd_drop_attach(&d2, &bad, &m2, now + 10), "drop: a store with another magic is refused");
	bad = S;
	bad.open = 0;
	expect(!ngd_drop_attach(&d2, &bad, &m2, now + 10), "drop: an open record the header does not name is refused");
}

/* the host link: up -> down opens a record; down -> up does not; a drop inside an O5 record extends it */
static void t_link(void)
{
	world();
	ngd_ev_seed_state(&M, now, 5, 4, (u32)now);
	now += 100000u; link_ev(0, 0, 1); wake();
	expect(S.recorded == 0, "drop: a link coming up is no drop");
	now += 100000u; link_ev(0, 3, 0); wake();
	expect(S.recorded == 1 && S.rec[0].trigger == NGD_DROP_T_LINK && S.rec[0].from == 3 && S.rec[0].to == 0 && S.rec[0].port == 0,
	       "drop: the host link going down opens a record (host_link_down, old -> new)");
	now += 30000u; link_ev(0, 0, 3); now += 10000u; link_ev(0, 3, 0); wake();
	expect(S.rec[0].link_drops == 2 && S.recorded == 1 && S.rec[0].end_ms == now + NGD_DROP_AFTER_MS,
	       "drop: a second drop inside the window extends the same record");
	/* extensions stop at MAX after the first trigger */
	for (u32 k = 0; k < 12; k++) { now += 100000u; link_ev(0, 3, 0); wake(); link_ev(0, 0, 3); wake(); }
	expect(S.recorded >= 2 && S.rec[0].state == NGD_DROP_CLOSED && S.rec[0].end_ms <= S.rec[0].t_ms + NGD_DROP_MAX_MS,
	       "drop: a record extended without end closes MAX after its first trigger; the next drop opens a new one");
	const char *d = render();
	expect(has(d, "\"trigger\":\"host_link_down\"") && has(d, "\"port\":0"), "drop: the document names a host-link trigger and its port");
}

/* the OMCI walk: two pulls take every message once; a new log (omcid made it again) is followed */
static void t_omci(void)
{
	static const u8 z[10];
	world();
	ngd_ev_seed_state(&M, now, 5, 4, (u32)now);
	for (u32 i = 0; i < 2500; i++) { now += 20; omci(0, (u16)i, 0x49, 7, (u16)i, 0, 0, 0); }   /* wraps the 128 KiB log */
	now += 1000;
	ds(7, 0x05, z);
	state(2, 5);
	wake();
	u32 n1 = S.rec[0].n_om;
	expect(n1 > 0 && n1 <= NGD_DROP_OM_N, "drop: the minute before is taken from the log");
	expect(pull() == 0 && S.rec[0].n_om == n1, "drop: a second pull takes nothing twice");
	now += 1000; omci(1, 0x7777, 0x29, 7, 1, 0, 0, 0);
	expect(pull() == 1, "drop: a new message is taken once");
	olog_init(olog, sizeof olog, (u32)(now / 1000u), 1);   /* omcid re-made its log: seqs from 1 */
	now += 1000; omci(1, 0x7778, 0x29, 7, 2, 0, 0, 0);
	expect(pull() == 1, "drop: a re-made log is followed");
	expect(ngd_drop_omci(&D, olog, 32) == -1, "drop: a map that is not a log is refused");
}

/* every column is a SLOW-ring row of the live registry (the 5-s read and the minute samples read them) */
static void t_cols(void)
{
	u32 ok = 0;
	for (u32 c = 0; c < NGD_DROP_COLS; c++)
		for (u32 r = 0; r < NGD_LIVE_N; r++)
			if (!strcmp(ngd_live_rows[r].id, ngd_drop_cols[c])) { ok += (ngd_live_rows[r].fl & NGD_LIVE_F_SLOW) != 0; break; }
	expect(ok == NGD_DROP_COLS, "drop: every 5-s / minute column is a SLOW row of ngd_live_rows");
	expect(!strcmp(ngd_drop_cols[NGD_DROP_COL_MEM], "mem.avail_kb"), "drop: the floor column is mem.avail_kb");
	char iso[32];
	ngd_drop_iso(0, iso);
	expect(!strcmp(iso, "1970-01-01T00:00:00.000Z"), "drop: iso epoch");
	ngd_drop_iso(951782400123ll, iso);
	expect(!strcmp(iso, "2000-02-29T00:00:00.123Z"), "drop: iso leap day");
	ngd_drop_iso(-1, iso);
	expect(!iso[0], "drop: iso of a negative time is empty");
}

int main(void)
{
	t_cols();
	t_replay();
	t_day();
	t_bound();
	t_size();
	t_attach();
	t_link();
	t_omci();
	SAY("ngd_drop_test: %d checks, %d failures\n", checks, fails);
	return fails ? 1 : 0;
}
