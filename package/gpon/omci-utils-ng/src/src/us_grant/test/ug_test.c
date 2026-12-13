/* SPDX-License-Identifier: GPL-2.0-only */
/*@ ug_test.c — unit tests of ug_core.c, `omng us_grant`'s pure tier (TASKS #593, W769). Host x86_64 + ASan/UBSan and MIPS
 * under qemu. Every assertion name starts with "ug:"; the mutation runner (test/ug_mutate.py) keys on them.
 *
 *   ug_test        run every test
 *
 * Every expected number below is worked out by hand in the comment beside it (never computed by the code under test):
 * a 400 Mbit/s cap with the line full, Wacke's idle grant (W769 §3.4), a wrap of every 32-bit counter, the 5 % boundary,
 * a stall, a counter reset, the PLOAM state rule, and the real `octrlg` / `tcont_grant` text of a fibre capture.
 */
#include "ug.h"
#include "omng_status.h"
#include "str/str.h"
#include "gpon/gpon.h"
#include <string.h>

#if defined(__mips__)
#define SAY(fmt, ...) dprintf(2, fmt, ##__VA_ARGS__)
#else
#include <stdio.h>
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

static char doc[16384];

static const char *render(const struct ug_acc *a, const struct ug_run *r)
{
	strbuf sb;
	sb_init(&sb, doc, sizeof doc);
	ug_render(&sb, a, r);
	return sb_ok(&sb) ? doc : "";
}

static int has(const char *s, const char *needle)
{
	int ok = strstr(s, needle) != NULL;
	if (!ok) SAY("  missing %s\n", needle);
	return ok;
}

static void run_o5(struct ug_run *r)
{
	memset(r, 0, sizeof *r);
	r->window_ms = 3000;
	r->state0 = r->state1 = 5;
}

/* n intervals of dt_us, each adding the given deltas to every counter (ctrl bit 0 set) */
static void feed(struct ug_acc *a, struct ug_ctr *c, u32 n, u64 dt_us, u32 grant, u32 payload, u32 idle_frames, u32 allocs)
{
	for (u32 i = 0; i < n; i++) {
		struct ug_ctr nx = *c;
		nx.txtcnt += grant;
		nx.txtbcntl += payload;
		nx.txticnt += idle_frames;
		nx.txttcnt += allocs;
		nx.txtpcnt += 1;
		(void)ug_acc_add(a, c, &nx, dt_us);
		*c = nx;
	}
}

/* ------------------------------------------------------------------------------------------- parsing */
/*@ the octrlg block of port_scoping/tester_logs/2026-10-05_r614_wacke_pptp/0828 (fibre, our driver's octrlg_dump) */
static const char OCTRLG[] =
	"ctrl           = 0x00000001\n"
	"cfg0           = 0x040402aa\n"
	"cfg1           = 0x00000fff\n"
	"dctrl          = 0x00000001\n"
	"txtpcnt        = 0x0002a657\n"
	"txttcnt        = 0x00ffb380\n"
	"txticnt        = 0x97de480e\n"
	"txtcnt         = 0xf6c9969e\n"
	"txtbcntl       = 0x010644d2\n"
	"txtbcnth       = 0x00000000\n"
	"txbcntl        = 0x010610e2\n"
	"tcreq          = 0x08152528\n"
	"tcstate        = 0x7f050000\n"
	"irnicr         = 0x00200008\n";

/* the same capture's /proc/driver/onu/tcont_grant */
static const char TCG[] =
	"samples=64\nwindow_ns=457748479\nentries_nonzero=88\nentries_torn=0\nentries_invalid=0\nentries_repeat=47\n"
	"ids_dropped=0\ntcont_used=0x80000001\ntcont_changed=0\nids=2\n"
	"alloc=517 slot=0 omcc=0 hits=44 bytes=419849 bytes_per_s=52481125 idx_mask=0x00000002 flags_or=0x080\n"
	"alloc=13 slot=31 omcc=1 hits=44 bytes=2508 bytes_per_s=313500 idx_mask=0x00000001 flags_or=0x400\n";

static void t_parse(void)
{
	struct ug_ctr c;
	struct ug_id ids[4];
	u32 n = 99;
	char buf[sizeof OCTRLG];

	expect(ug_parse_octrlg(OCTRLG, &c) == UG_PARSE_OK, "ug:parse.octrlg");
	expect(c.ctrl == 1 && c.txtpcnt == 0x2a657 && c.txttcnt == 0xffb380 && c.txticnt == 0x97de480e &&
	       c.txtcnt == 0xf6c9969e && c.txtbcntl == 0x010644d2, "ug:parse.octrlg_values");
	expect(ug_parse_octrlg("octrlg not activated\n", &c) == UG_PARSE_INACTIVE, "ug:parse.inactive");
	memcpy(buf, OCTRLG, sizeof OCTRLG);
	buf[strstr(buf, "txtcnt ") - buf + 2] = 'X';          /* "txXcnt": the field is gone */
	expect(ug_parse_octrlg(buf, &c) == UG_PARSE_MISSING, "ug:parse.missing_field");
	/* only the exact name, then spaces or '=': a longer name sharing the prefix (a decoy line first) is not the field */
	expect(ug_parse_octrlg("ctrlx = 0x7\nctrl = 0x1\ntxtpcnt = 0x1\ntxttcnt = 0x2\ntxticnt = 0x3\ntxtcnt_hi = 0x99\n"
			       "txtcnt = 0x4\ntxtbcntl = 0x5\n", &c) == UG_PARSE_OK && c.txtcnt == 4 && c.ctrl == 1,
	       "ug:parse.exact_name");
	expect(ug_parse_octrlg("ctrl = 0x1\ntxtpcnt = 0x1\ntxttcnt = 0x2\ntxticnt = 0x3\ntxtbcntl = 0x5\n", &c) == UG_PARSE_MISSING,
	       "ug:parse.absent_field");
	expect(ug_parse_octrlg("ctrl = 0x1\ntxtpcnt = 0x1\ntxttcnt = 0x2\ntxticnt = 0x3\ntxtcnt = zz\ntxtbcntl = 0x5\n", &c) ==
	       UG_PARSE_MISSING, "ug:parse.not_hex");

	expect(gpon_onu_status_state("PLOAM[0]\ncurrent state = 5\nprevious state = 4\n") == 5, "ug:parse.state");
	expect(gpon_onu_status_state("PLOAM[0]\nprevious state = 4\n") == -1, "ug:parse.state_absent");

	expect(ug_parse_tcont_grant(TCG, ids, 4, &n) == 0 && n == 2, "ug:parse.tcg");
	expect(ids[0].alloc == 517 && ids[0].slot == 0 && ids[0].omcc == 0 && ids[0].hits == 44 && ids[0].bytes == 419849 &&
	       ids[1].alloc == 13 && ids[1].slot == 31 && ids[1].omcc == 1 && ids[1].bytes == 2508, "ug:parse.tcg_values");
	/* a driver with patch 999zzzzzzzzzzzzz4 ends a record with hits with the SStart / SStop range; the split
	   reads the same five keys from it as from an older driver's line (the range is not this program's question) */ /*@ W1179 (TASKS #626) */
	expect(ug_parse_tcont_grant("samples=64\nids=2\nalloc=517 slot=0 omcc=0 hits=44 bytes=419849 bytes_per_s=52481125 "
				    "idx_mask=0x00000002 flags_or=0x080 sstart_min=16 sstart_max=300 sstop_min=975 sstop_max=19439\n"
				    "alloc=13 slot=31 omcc=1 hits=0 bytes=0 bytes_per_s=0 idx_mask=0x00000000 flags_or=0x000\n",
				    ids, 4, &n) == 0 && n == 2 && ids[0].alloc == 517 && ids[0].slot == 0 && ids[0].hits == 44 &&
	       ids[0].bytes == 419849 && ids[1].alloc == 13 && ids[1].omcc == 1 && ids[1].hits == 0, "ug:parse.tcg_range_tokens");
	expect(ug_parse_tcont_grant("bwmap dump\n", ids, 4, &n) == -1, "ug:parse.tcg_shape");
	expect(ug_parse_tcont_grant("samples=64\nalloc=517 slot=0 hits=4 bytes=1\n", ids, 4, &n) == -1, "ug:parse.tcg_field");
}

/* ------------------------------------------------------------------------------------------- the 400 Mbit/s cap */
static void t_full(void)
{
	struct ug_acc a;
	struct ug_run r;
	struct ug_ctr c = { 1, 0, 0, 0, 0, 0 };
	const char *s;
	ug_acc_init(&a);
	run_o5(&r);
	/* 15 x 200 ms; per interval: grant 10,000,000 B (= 50,000,000 B/s = 400,000 kbit/s), payload 9,600,000 B, 40,000 idle
	   frames = 200,000 B (20 per mille -> full), 3,200 allocations (16,000 /s = 2 Alloc-IDs every frame) */
	feed(&a, &c, 15, 200000, 10000000, 9600000, 40000, 3200);
	expect(a.valid == 15 && a.full == 15, "ug:full.intervals");
	s = render(&a, &r);
	expect(has(s, "\"grant_kbps\":400000,") && has(s, "\"cap_kbps\":400000,"), "ug:full.grant");
	/* payload 144,000,000 B / 3 s = 384,000 kbit/s; idle 3,000,000 B / 3 s = 8,000 kbit/s */
	expect(has(s, "\"data_kbps\":384000,") && has(s, "\"idle_kbps\":8000,"), "ug:full.payload_idle");
	expect(has(s, "\"idle_pm\":20,") && has(s, "\"data_pm\":960,"), "ug:full.shares");
	/* 400,000 / 1,244,160 = 321.5 per mille -> 322 (rounded) */
	expect(has(s, "\"line_pm\":322,"), "ug:full.line_pm");
	/* 50,000,000 B/s / 8,000 frames/s = 6,250 B per frame; 16,000 allocations/s = 2.000 per frame; 3,125 B each */
	expect(has(s, "\"bytes_per_125us\":6250,"), "ug:full.bytes_per_frame");
	expect(has(s, "\"allocs_per_s\":16000,") && has(s, "\"allocs_per_125us_pm\":2000,") && has(s, "\"bytes_per_alloc\":3125,"),
	       "ug:full.allocs");
	/* 15 x 200 ms = 3 one-second buckets, all loaded (960 per mille data), flat: a 3-bucket plateau */
	expect(has(s, "\"load\":\"capped\"") && has(s, "\"spread_kbps\":{\"min\":400000,\"max\":400000}") &&
	       has(s, "\"buckets\":{\"count\":3,\"loaded\":3}") &&
	       has(s, "\"plateau\":{\"kbps\":400000,\"min_kbps\":400000,\"max_kbps\":400000,\"spread_pm\":0,\"buckets\":3,"
		      "\"ms\":3000,\"start_ms\":0,\"data_kbps\":384000,\"data_pm\":960,\"idle_pm\":20}"), "ug:full.load");
	expect(has(s, "\"measured_ms\":3000,") && has(s, "\"errors\":[]"), "ug:full.clean");
}

/* ------------------------------------------------------------------------------------------- idle */ /*@ W769 §3.4 */
static void t_idle(void)
{
	struct ug_acc a;
	struct ug_run r;
	struct ug_ctr c = { 1, 100, 200, 300, 400, 500 };
	const char *s;
	ug_acc_init(&a);
	run_o5(&r);
	/*@ Wacke's idle ONU: 18,720,000 B/s granted = 3,744,000 B per 200 ms; 716,800 idle frames = 3,584,000 B (957.3 per mille) */
	feed(&a, &c, 15, 200000, 3744000, 600, 716800, 803);
	s = render(&a, &r);
	expect(has(s, "\"grant_kbps\":149760,") && has(s, "\"idle_pm\":957,"), "ug:idle.grant");
	expect(has(s, "\"load\":\"idle\"") && has(s, "\"cap_kbps\":null"), "ug:idle.no_cap");
}

/* ------------------------------------------------------------------------------------------- the plateau rule */
static const char *load_of(struct ug_acc *a, struct ug_run *r)
{
	const char *l = ug_load(a, r);
	return l ? l : "(null)";
}

static void t_plateau(void)
{
	struct ug_acc a;
	struct ug_run r;
	struct ug_ctr c = { 1, 0, 0, 0, 0, 0 };
	const char *s;
	run_o5(&r);
	/* the live MEO shape: 5 s of household traffic (300 Mbit/s granted = 37,500,000 B/s, data 700 per mille,
	   2,250,000 idle frames = 11,250,000 B) then 10 s at the cap: 62,500,000 B/s = 500,000 kbit/s, data 900 per mille, idle
	   1,250,000 frames = 6,250,000 B = 100 per mille — NOT ONE interval passes the 5 % FULL rule, the cap must still be found */ /*@ W769 §3.6 */
	ug_acc_init(&a);
	feed(&a, &c, 5, 1000000, 37500000, 26250000, 2250000, 16000);
	feed(&a, &c, 10, 1000000, 62500000, 56250000, 1250000, 16000);
	s = render(&a, &r);
	expect(a.full == 0 && has(s, "\"load\":\"capped\"") && has(s, "\"cap_kbps\":500000,"), "ug:plateau.idle10");
	expect(has(s, "\"plateau\":{\"kbps\":500000,\"min_kbps\":500000,\"max_kbps\":500000,\"spread_pm\":0,\"buckets\":10,"
		      "\"ms\":10000,\"start_ms\":5000,\"data_kbps\":450000,\"data_pm\":900,\"idle_pm\":100}") &&
	       has(s, "\"buckets\":{\"count\":15,\"loaded\":10}"), "ug:plateau.fields");
	/* loaded but the grant moves (300 / 450 Mbit/s alternating, spread 333 per mille): no cap */
	ug_acc_init(&a);
	for (u32 i = 0; i < 4; i++) {
		feed(&a, &c, 1, 1000000, 37500000, 36000000, 0, 16000);
		feed(&a, &c, 1, 1000000, 56250000, 54000000, 0, 16000);
	}
	s = render(&a, &r);
	expect(str_eq(load_of(&a, &r), "loaded") && has(s, "\"cap_kbps\":null") && has(s, "\"plateau\":null"), "ug:plateau.unstable");
	/* the loaded edge: data exactly 850 per mille is loaded, 849.999 is not */
	ug_acc_init(&a);
	feed(&a, &c, 5, 1000000, 1000000, 850000, 0, 10);
	expect(str_eq(load_of(&a, &r), "capped"), "ug:plateau.loaded_at_850");
	ug_acc_init(&a);
	feed(&a, &c, 5, 1000000, 1000000, 849999, 0, 10);
	expect(str_eq(load_of(&a, &r), "idle"), "ug:plateau.below_850");
	/* the minimum: 2 stable loaded buckets are not a plateau, 3 are */
	ug_acc_init(&a);
	feed(&a, &c, 2, 1000000, 62500000, 60000000, 0, 16000);
	expect(str_eq(load_of(&a, &r), "loaded"), "ug:plateau.two_buckets");
	feed(&a, &c, 1, 1000000, 62500000, 60000000, 0, 16000);
	expect(str_eq(load_of(&a, &r), "capped"), "ug:plateau.three_buckets");
	/* the spread edge: 1,000,000 / 950,000 / 1,000,000 kbit/s = 50 per mille of the highest -> a plateau; 949,999 -> not */
	ug_acc_init(&a);
	feed(&a, &c, 1, 1000000, 125000000, 125000000, 0, 16000);
	feed(&a, &c, 1, 1000000, 118750000, 118750000, 0, 16000);
	feed(&a, &c, 1, 1000000, 125000000, 125000000, 0, 16000);
	s = render(&a, &r);
	expect(str_eq(load_of(&a, &r), "capped") && has(s, "\"spread_pm\":50,"), "ug:plateau.spread_at_50");
	ug_acc_init(&a);
	feed(&a, &c, 1, 1000000, 125000000, 125000000, 0, 16000);
	feed(&a, &c, 1, 1000000, 118749875, 118749875, 0, 16000);
	feed(&a, &c, 1, 1000000, 125000000, 125000000, 0, 16000);
	expect(str_eq(load_of(&a, &r), "loaded"), "ug:plateau.spread_above_50");
	/* a dropped interval (a counter reset) splits two 2-bucket runs: no plateau may span it */
	ug_acc_init(&a);
	feed(&a, &c, 2, 1000000, 62500000, 60000000, 0, 16000);
	{
		struct ug_ctr jump = c;
		jump.txtcnt += 3000000000u;
		(void)ug_acc_add(&a, &c, &jump, 1000000);
		c = jump;
	}
	feed(&a, &c, 2, 1000000, 62500000, 60000000, 0, 16000);
	expect(a.implausible == 1 && a.n_buckets == 4 && str_eq(load_of(&a, &r), "loaded"), "ug:plateau.gap");
	/* the LONGEST run wins: 3 buckets at 300 Mbit/s, one unloaded bucket, 5 at 500 Mbit/s -> 500,000 */
	ug_acc_init(&a);
	feed(&a, &c, 3, 1000000, 37500000, 36000000, 0, 16000);
	feed(&a, &c, 1, 1000000, 37500000, 1000000, 7000000, 16000);
	feed(&a, &c, 5, 1000000, 62500000, 60000000, 0, 16000);
	s = render(&a, &r);
	expect(has(s, "\"cap_kbps\":500000,") && has(s, "\"buckets\":5,"), "ug:plateau.longest");
	/* 200 ms intervals make 1 s buckets: 14 intervals = 2 full buckets + an open one that is never judged */
	ug_acc_init(&a);
	feed(&a, &c, 14, 200000, 12500000, 12000000, 0, 3200);
	expect(a.n_buckets == 2 && str_eq(load_of(&a, &r), "loaded"), "ug:plateau.open_bucket");
	/* the STRICT tier (intervals.full, reported only): 10,000 idle frames = 50,000 B of 1,000,000 = 50 per mille -> full; one
	   frame more -> not */
	ug_acc_init(&a);
	feed(&a, &c, 1, 200000, 1000000, 900000, 10000, 10);
	expect(a.full == 1, "ug:boundary.at_50");
	ug_acc_init(&a);
	feed(&a, &c, 1, 200000, 1000000, 900000, 10001, 10);
	expect(a.full == 0, "ug:boundary.above_50");
	/* no grant at all */
	ug_acc_init(&a);
	feed(&a, &c, 5, 200000, 0, 0, 0, 0);
	expect(str_eq(load_of(&a, &r), "none"), "ug:load.none");
}

/* ------------------------------------------------------------------------------------------- wrap, stall, reset */
static void t_wrap(void)
{
	struct ug_acc a;
	struct ug_run r;
	/* every counter just below its wrap, the next sample past it: modulo 2^32 the deltas are exact —
	   txtpcnt/txttcnt/txticnt +0x200, txtcnt +0x20000, txtbcntl +0x10000 (order: ctrl, txtpcnt, txttcnt, txticnt, txtcnt, txtbcntl) */
	struct ug_ctr p = { 1, 0xffffff00u, 0xffffff00u, 0xffffff00u, 0xffff0000u, 0xffff8000u };
	struct ug_ctr c = { 1, 0x100, 0x100, 0x100, 0x10000, 0x8000 };
	ug_acc_init(&a);
	run_o5(&r);
	expect(ug_acc_add(&a, &p, &c, 200000) == UG_IV_VALID, "ug:wrap.valid");
	expect(a.grant == 0x20000 && a.payload == 0x10000 && a.idle == 0x200 * 5u && a.allocs == 0x200, "ug:wrap.delta");

	/* a 25 s gap: txtcnt may have wrapped twice — never summed */
	ug_acc_init(&a);
	expect(ug_acc_add(&a, &p, &c, 25000000) == UG_IV_STALLED && a.valid == 0 && a.stalled == 1, "ug:stall.dropped");
	expect(has(render(&a, &r), "\"errors\":[\"stalled\",\"too_short\"]"), "ug:stall.reported");

	/* a counter reset (gtctcr) between two samples: the modulo delta is ~4 GB in 200 ms > the line rate */
	{
		struct ug_ctr hi = { 1, 0, 0, 0, 3000000000u, 0 }, lo = { 1, 0, 0, 0, 1000, 0 };
		ug_acc_init(&a);
		expect(ug_acc_add(&a, &hi, &lo, 200000) == UG_IV_IMPLAUSIBLE && a.implausible == 1, "ug:reset.implausible");
	}
	/* the line-rate bound itself: 200 ms at 155,520,000 B/s = 31,104,000 B (+2 % + 1 KB) passes, 4 % above does not */
	{
		struct ug_ctr z = { 1, 0, 0, 0, 0, 0 }, ok = { 1, 0, 0, 0, 31104000, 0 }, over = { 1, 0, 0, 0, 32348160, 0 };
		ug_acc_init(&a);
		expect(ug_acc_add(&a, &z, &ok, 200000) == UG_IV_VALID, "ug:bound.line_rate_ok");
		expect(ug_acc_add(&a, &z, &over, 200000) == UG_IV_IMPLAUSIBLE, "ug:bound.line_rate_over");
	}
	/* idle bytes can never exceed the bytes sent */
	{
		struct ug_ctr z = { 1, 0, 0, 0, 0, 0 }, bad = { 1, 0, 0, 1000000, 1000, 0 };
		ug_acc_init(&a);
		expect(ug_acc_add(&a, &z, &bad, 200000) == UG_IV_IMPLAUSIBLE, "ug:bound.idle_le_grant");
	}
	/* OCTRLG switched off (ctrl bit 0 clear): 7.5.1 reads zeros — never a measurement */
	{
		struct ug_ctr off = { 0, 0, 0, 0, 5000, 0 }, on = { 1, 0, 0, 0, 0, 0 };
		ug_acc_init(&a);
		expect(ug_acc_add(&a, &on, &off, 200000) == UG_IV_OFF && a.valid == 0, "ug:off.dropped");
		feed(&a, &on, 3, 200000, 1000, 1000, 0, 1);
		expect(ug_load(&a, &r) == NULL && has(render(&a, &r), "\"octrlg_off\""), "ug:off.no_verdict");
	}
	ug_acc_init(&a);
	expect(ug_acc_add(&a, &p, &c, 0) == UG_IV_EMPTY && a.valid == 0, "ug:clock.zero_dt");
}

/* ------------------------------------------------------------------------------------------- the PLOAM state, the split */
static void t_state_split(void)
{
	struct ug_acc a;
	struct ug_run r;
	struct ug_ctr c = { 1, 0, 0, 0, 0, 0 };
	const char *s;
	ug_acc_init(&a);
	run_o5(&r);
	feed(&a, &c, 15, 200000, 10000000, 9600000, 40000, 3200);
	r.state1 = 2;                                   /* the ONU left O5 during the window */
	s = render(&a, &r);
	expect(has(s, "\"o5\":false") && has(s, "\"load\":null") && has(s, "\"cap_kbps\":null") && has(s, "\"not_o5\""),
	       "ug:state.left_o5");
	expect(has(s, "\"ploam_state\":{\"start\":5,\"end\":2}") && has(s, "\"grant_kbps\":400000,"), "ug:state.numbers_kept");
	r.state0 = r.state1 = -1;
	r.errors = UG_E_NO_STATUS;
	s = render(&a, &r);
	expect(has(s, "\"load\":null") && has(s, "\"no_status\"") && !strstr(s, "not_o5"), "ug:state.unknown");

	/* the split: 419,849 + 2,508 = 422,357 B sampled; 517 = 994.06 per mille -> 994, OMCC 5.94 -> 6 */
	run_o5(&r);
	r.split_wanted = true;
	r.split_read = true;
	r.n_ids = 2;
	r.ids[0] = (struct ug_id){ 517, 0, 0, 44, 419849 };
	r.ids[1] = (struct ug_id){ 13, 31, 1, 44, 2508 };
	s = render(&a, &r);
	expect(has(s, "\"split\":\"tcont_grant\"") &&
	       has(s, "{\"alloc\":517,\"slot\":0,\"omcc\":false,\"hits\":44,\"bytes_per_hit\":9542,\"share_pm\":994,"
		      "\"est_kbps\":397600}") &&
	       has(s, "{\"alloc\":13,\"slot\":31,\"omcc\":true,\"hits\":44,\"bytes_per_hit\":57,\"share_pm\":6,\"est_kbps\":2400}"),
	       "ug:split.values");
	r.ids[1].slot = UG_NO_SLOT;
	expect(has(render(&a, &r), "{\"alloc\":13,\"slot\":null,"), "ug:split.no_slot");
	r.errors = UG_E_NO_SPLIT;
	r.split_read = false;
	r.n_ids = 0;
	s = render(&a, &r);
	expect(has(s, "\"split\":null") && has(s, "\"alloc_ids\":[]") && has(s, "\"no_split\""), "ug:split.absent");
}

/*@ ------------------------------------------------------------------------------------------- refused grants (W1437 SO) */
static void t_refused(void)
{
	struct ug_acc a;
	struct ug_run r;
	struct ug_ctr c = { 1, 0, 0, 0, 0, 0 };
	const char *s;
	u64 v = 7;
	/*@ the driver's view: allocations_lost among the gtc_alarm lines (DEVIATIONS B64) */
	expect(ug_parse_lost("bwm_late_prev=0\nstart_offset_enable=0\nstart_offset_mode=auto\nallocations_lost=6835\n"
			     "start_offset_streak=0\n", &v) == 0 && v == 6835, "ug:lost.parse");
	expect(ug_parse_lost("bwm_late_prev=0\nstart_offset_enable=0\n", &v) == -1, "ug:lost.absent");
	expect(ug_parse_lost("allocations_lost=x\n", &v) == -1 && ug_parse_lost("allocations_lost=12x\n", &v) == -1,
	       "ug:lost.not_a_number");
	/* the 400 Mbit/s plateau of t_full: grants refused during it -> refused, no cap; none refused -> capped as before */
	ug_acc_init(&a);
	run_o5(&r);
	feed(&a, &c, 15, 200000, 10000000, 9600000, 40000, 3200);
	r.lost_have = true;
	r.lost_allocs = 4200;
	s = render(&a, &r);
	expect(has(s, "\"load\":\"refused\"") && has(s, "\"cap_kbps\":null") && has(s, "\"lost_allocs\":4200,") &&
	       has(s, "\"plateau\":{\"kbps\":400000,"), "ug:refused.plateau");
	r.lost_allocs = 0;
	s = render(&a, &r);
	expect(has(s, "\"load\":\"capped\"") && has(s, "\"cap_kbps\":400000,") && has(s, "\"lost_allocs\":0,"),
	       "ug:refused.none_capped");
	r.lost_have = false;
	r.errors = UG_E_NO_LOST;
	s = render(&a, &r);
	expect(has(s, "\"load\":\"capped\"") && has(s, "\"lost_allocs\":null,") && has(s, "\"no_lost\""), "ug:refused.unknown");
	/* idle with refused grants: still idle (nothing was being sent) */
	ug_acc_init(&a);
	run_o5(&r);
	feed(&a, &c, 15, 200000, 3744000, 600, 716800, 803);
	r.lost_have = true;
	r.lost_allocs = 90;
	expect(has(render(&a, &r), "\"load\":\"idle\""), "ug:refused.idle_stays");
}

int main(int argc, char **argv)
{
	(void)argc;
	(void)argv;
	t_parse();
	t_full();
	t_idle();
	t_plateau();
	t_wrap();
	t_state_split();
	t_refused();
	SAY("ug_test: %d checks, %d failures\n", checks, fails);
	return fails ? 1 : 0;
}
