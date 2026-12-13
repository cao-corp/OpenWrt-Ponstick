// SPDX-License-Identifier: GPL-2.0
/*@
 * sfp_i2c_tc — OUR SFP EEPROM engine (A0h 0x50 + A2h 0x51 on the host's I2C, GPIO 39/40), replacing the vendor's closed
 * sfp_i2c_vpe.bin. Runs on TC2, parked in WAIT, woken by GPIO1's interrupt at a START — the vendor's model on a spare thread
 * context, so SMP Linux can have VPE1 (W705; ../sfp_i2c_tc.h).
 *
 * Behaviour is the vendor firmware's, decoded from its bytes:
 *   idle loop / transaction engine — GROK_PE_ANALYSIS_2026-10-02/CLAUDE_PACKET_ENGINE.md §12 (0x8EC loop, 0x390, 0x148, 0x274)
 *   read  — W647 "Read helper" (0xBD0): page window 0x70-0x72 on the 0x51 bank, 0xAA when locked
 *   write — W13 §3 (the host copy; the firmware's own A0 branch @0x954 re-read in W705 §3 and identical): unlock levels,
 *           passwords, A2 0x6E bit 6, page select 0x7F, wr_flags; write_pending at the STOP of a write
 *   init  — §12 "Shared struct" (sfp_i2c_data_init @0x77C)
 * Ours, each a DEVIATIONS row: rd_flags per byte read (what W647's measurement image records; W652 drains it); counters in the
 * header instead of W647's patched block; time-based edge limits (Count) instead of 0xFFFF poll iterations; a late START
 * joined at bit 7 (join.h) — the firmware is never late, a cold TC2 might be; no CP0 write (the VPE may be shared with Linux);
 * SFP-TC-WP (TASKS #624): the host's writes honour wp[] (mod_sfp_i2c's write-protect array, +0x281) — see wp_keep below;
 * SFP-A0-CHIP (TASKS #640, W842; since W1291 part of SFP-TC-SHARE): A0h starts OFF (0xFF); the boot's `sfp_i2c -d yes` sets
 * each bank from mod_sfp_i2c's census of the router's bus (serve / OFF / LISTEN) — see data_init;
 * SFP-TC-OWN (TASKS #761, W1239): a wake engages the engine only for its OWN bus — an SDA fall of its line (the pin's capture,
 * IRNCR) or a START phase on it — as the firmware's idle loop (0x8ec-0x950) engages only on SDA low with SCL high: sharing
 * VPE1 with CPU1, every interrupt of that CPU wakes this thread, and a clock moving without our SDA is someone else's traffic
 * (cages sharing SCL) — see engine_serve; with a fall pending, "both lines high" is joined as bit 7's high phase (join.h);
 * SFP-TC-CONFIRM (W1239): an SDA change seen while SCL reads high is a START / STOP only if a second read still shows SCL high
 * — the firmware's own confirm (0x1fc-0x214); a master whose SDA reaches the pin a little before its falling SCL is not a
 * condition — see rx_bits and join_address;
 * SFP-TC-SHARE (W1291, W1298): a bank serves its address only where no other device answers it. The HOST's request (i2c_addr)
 * stays the host's; the engine's own decisions live in its memory (eff[], published as hdr.bank): a LISTEN bank decides on the
 * router's own address byte (see listen), a serving bank that reads back 0 for a 1 it released stops driving and LISTENS again
 * (see contended, which tells a device's 0 from the router's STOP), and nothing is judged in a transaction during which TC2 was
 * away — known from TC2's OWN clock (see look; W1307), never from the router's waveform — a hold may put the engine out of step
 * with the router, whose own ACK would then read as another device; the G-010S-P's chip shares these wires (W1291 §1). Serving is
 * r682's, with two observations of the bus at the moment: a bit is sampled by the look that sees SCL high (rx_bits), and no ACK
 * is driven once the ninth clock has risen — nor served after one that met the rise (ack).
 */
#include "io.h"
#include "../sfp_i2c_tc.h"
#include "join.h"

/*@ mod_sfp_i2c's region (drv_sfp_i2c.h, offsets proven in W13 §0.4) — mirrored: the engine cannot include kernel headers */
struct inst {
	u8 cursor;		/* +0x000 */
	u8 data[640];		/* +0x001 */
	u8 wp[256];		/* +0x281 */
	u8 wr_flags[32];	/* +0x381 */
	u8 rd_flags[32];	/* +0x3A1 */
	u8 state;		/* +0x3C1 */
	u8 i2c_addr;		/* +0x3C2 */
	u8 write_pending;	/* +0x3C3 */
	u8 password[4];		/* +0x3C4 (big-endian word: A2h 0x7B is the most significant byte) */
	u8 unknown_3c8[4];	/* +0x3C8 */
	u32 unlock_level;	/* +0x3CC */
};
struct region {
	struct inst inst[2];
	u32 gpio_sda;		/* +0x7A0 */
	u32 gpio_scl;		/* +0x7A4 */
	u32 processing_enable;	/* +0x7A8 the host's doorbell */
};
_Static_assert(__builtin_offsetof(struct inst, i2c_addr) == 0x3C2, "i2c_addr");
_Static_assert(__builtin_offsetof(struct inst, password) == 0x3C4, "password");
_Static_assert(__builtin_offsetof(struct inst, unlock_level) == 0x3CC, "unlock_level");
_Static_assert(sizeof(struct inst) == 0x3D0, "stride");
_Static_assert(__builtin_offsetof(struct region, processing_enable) == 0x7A8, "doorbell");
_Static_assert(sizeof(struct sfp_tc_hdr) == 152, "engine.ld SIZEOF_HDR");

#define R		((struct region *)REGION_ADDR)
#define A0_PASSWORD	0x7E755D4Fu	/*@ the firmware's hard-coded master password (W13 §3.6) */
#define UNLOCK_BIT	(1u << (34 - 32))	/*@ GPIO 34: low = unlocked (W13 §3.6) */
#define JOIN_US		30
#define EDGE_US		2000

#ifndef SFP_TC_HOST
extern struct sfp_tc_hdr hdr;		/* engine.ld places it at SFP_TC_LINK + SFP_TC_HDR_OFF */
#else
struct sfp_tc_hdr hdr;
#endif

static u32 sda, scl;

/*@ R_HELD (W1307): SDA ROSE between two looks that both saw SCL high, with TC2 away between them for at least a phase, and SCL then
 * fell (follow_rise: a STOP leaves SCL high until the next START, W1307 R-2) — SCL may have fallen and risen
 * on the next bit meanwhile (a 0, then a 1), so no STOP is known: the engine is out of step and waits for the real STOP. Taking
 * it for the STOP would end the transaction early and the engine would join the data phase that follows (a drive inside a
 * chip's read, W1307 P6). A FALL with TC2 away between is taken for a repeated START inside our own transaction (the worst a
 * hidden clock can do there is a wrong re-address); inside an address byte (join_address) it is R_HELD too — taken for a START it
 * would end the engine's part in someone else's transaction and the engine would join its data phase as an address (W1307 P6) */
enum { R_TMO = -1, R_START = -2, R_STOP = -3, R_HELD = -6 };
static int sr_whole;	/* TC2 was present across the SDA fall rx_bits last returned as R_START */

/* the EARLY ACK. After the seventh address bit, when only one alignment is left, no later one is alive and
 * a bank of ours SERVES those seven bits, the join's verdict no longer depends on the eighth (R/W): join_address sets ack_early and
 * rx_bits pulls SDA low right after that bit's SCL fall — the join, the bank lookup and the counters then run behind the drive,
 * inside the ninth clock's low phase (the drive no longer waits for them: 187 instructions from the fall to the drive before, 20
 * from the look that saw it now — the 187 made 400 kHz at 3x NAK every read). Three guards, each a mutant of clause RE / RX:
 * - the drive's check is the look that saw the eighth bit's fall itself, with no away in the byte (away_max): TC2 held from the
 * fall past the ninth clock's rise sees SCL still high there, records the away, and the ordinary path judges the byte. (A
 * separate read before the drive would only open a window between the check and the drive — a hold landing there drives under
 * the ninth clock's high phase, a START condition: clause RA found it.)
 * - the look right after the drive: TC2 away for a phase since the fall and the ninth clock possibly gone by under it = released
 * at once, nothing served (E_GONE: holding on could hold the router's STOP low); else SCL high = the drive may have come after
 * the rise — the clock is finished, nothing served (E_LATE);
 * - an away as long as a phase between the drive and ack(): released (or, SCL high, the clock finished), nothing served (ack()).
 * The request is cleared after every bit, ended or not: left set, it drove SDA at a later bit's fall and held the bus. */ /*@ W1307 (third look, (b)) */
enum { E_NONE, E_DRIVEN, E_LATE, E_GONE };
static int ack_early, early;

/* SDA low with SCL high: a START under way · both high: idle (always inlined: -Os would call them on the wake path) */
static inline __attribute__((always_inline)) int start_phase(u32 x) { return !(x & sda) && (x & scl); }
static inline __attribute__((always_inline)) int bus_idle(u32 x) { return (x & sda) && (x & scl); }

static void bump(void) { hdr.seq++; }

static inline void sda_low(void) { gw(G_OUTCLR, sda); gw(G_DIRSET, sda); }
static inline void sda_rel(void) { gw(G_DIRCLR, sda); }

/*@ SFP-TC-SHARE (W1307): "was TC2 away, and for how long?" — answered from TC2's OWN clock. Every look stamps CP0 Count (200 MHz =
 * 5 ns a tick). Between two looks TC2 runs a known amount of its own code, priced at three times the 400-MHz core's one instruction
 * a cycle (TC2 shares the pipeline with two busy Linux CPUs: 7.5 ns = 1.5 ticks an instruction): every path between two looks
 * with no WORK of its own fits LOOK_TICKS, the longer ones declare theirs with WORK(n) — the target build's counts (engine/test/icount_h.c,
 * gate 2jn clause I: every look-to-look gap of a read, a random read, a write and a LISTEN at 100 / 400 kHz within its allowance).
 * A gap longer than its allowance = TC2 was held (CPU1's exception entry, 0.8-4.4 us): counted in hdr.aways, its LENGTH kept.
 * LOOK_TICKS (0.5 us) is below the shortest high phase I2C allows (t_HIGH 0.6 us at 400 kHz), so a hold the allowance hides
 * cannot hide a whole high phase; every WORK site starts at an SCL fall, where hiding a high phase takes t_LOW + t_HIGH (1.9 us)
 * — more than any allowance (W1307 R-3) — except listen's, which only leads to wait_stop's first look (nothing is read off it).
 * What an away can do depends on its length (W1307 R-1): it hides two SCL edges — a whole clock, the engine one bit behind the
 * router — only if it is at least as long as an SCL phase. The engine keeps the shortest phase it has seen in this transaction
 * (ph_min, between the looks that saw two consecutive edges: a pause or a hold can only make a measured phase LONGER or, seen
 * late, shorter — the minimum is never overstated by more than one poll, LOOK_TICKS). An away shorter than that left the engine
 * late, never out of step, and decides nothing away; a longer one, or any before two edges were seen, voids the decisions whose
 * evidence it falls in (a listening bank's free / occupied, the collision guard, the ACK of a write or late-joined address on a
 * board where another device may answer, an SDA edge with SCL high read as START / STOP): `held`. At 100 kHz (phases >= 4 us)
 * nearly every hold is harmless; at 400 kHz nearly every one is not. Serving itself is r682's: every bit read where the router
 * puts it. A wake starts the clock afresh (look_restart). hdr.aways / away_peak / margin_min publish the calibration: the number
 * of aways, the longest gap, and the smallest margin a non-away gap left under its allowance (W1307 R-5). */
#define LOOK_TICKS	100u			/* 66 instructions at 1.5 ticks (0.5 us < t_HIGH 0.6 us); the longest WORK-free path is 57 */
#define WORK(n)		do { COST(n); allow += (u32)(n) + ((u32)(n) >> 1); } while (0)	/* n instructions at 1.5 ticks */
/*@ each site's n = the instructions its path runs beyond one poll, from the target build's trace (gate 2jn clause I proves every
 * path fits; the simulator charges n, so its time is the build's) */

static u32 t_look, allow;
static u32 away_bit;		/*@ the longest away since the last bit's SCL fall, a gap over the fall included (rx_bits; ack(), W1307) */
static u32 t_fall0;		/* the earliest that fall can have been */
static u32 away_max;		/* the longest away since the current address byte began (join_address, the repeated START) */
static u32 away_last;		/* the most recent away's length */
static u32 t_edge;		/* this transaction: the last SCL edge seen */
static u32 ph[2];		/*@ ... the shortest low [0] and high [1] phase (0 = none measured yet; W1307 third look: no whole clock is
				 * shorter than both; the shortest phase of all, ph_min, is the smaller) */
static int ph_seen;

static __attribute__((noinline)) void away(u32 g)
{
	hdr.aways++;
	away_last = g;
	if (g > away_max)
		away_max = g;
	if (g > away_bit)
		away_bit = g;
	if (g > hdr.away_peak)
		hdr.away_peak = g;
}

static inline __attribute__((always_inline)) u32 look(void)
{
	u32 x = gin(), t = now(), g = t - t_look, lim = LOOK_TICKS + allow;

	if (g > lim)
		away(g);
	else if (g > LOOK_TICKS / 2 && lim - g < hdr.margin_min)
		hdr.margin_min = lim - g;	/* R-5: how close the engine's own code came to its allowance */
	t_look = t;
	allow = 0;
	return x;
}

/*@ a poll inside a wait loop, right after a look of the same loop: no WORK can come between, so the allowance is LOOK_TICKS
 * alone and the margin (R-5) is the path's, measured by the loop's first look — 9 instructions where look() is 16: the loop's
 * pace is the engine's pace at 400 kHz (W1307 R-4) */
static inline __attribute__((always_inline)) u32 look_next(void)
{
	u32 x = gin(), t = now();

	if (t - t_look > LOOK_TICKS)
		away(t - t_look);
	t_look = t;
	return x;
}

/*@ the same look, called: the polling loops inline it (each poll's cost is the engine's pace at 400 kHz, W1307 R-4); the single
 * looks elsewhere share one copy (image + bss + stack must stay inside SFP_TC_WINDOW) */
static __attribute__((noinline)) u32 look1(void)
{
	return look();
}

static inline void look_restart(void)
{
	t_look = now();
	allow = 0;
}

/* an SCL edge just seen by the last look: the phase since the previous one (was_high: SCL fell, the phase was a high one) */
static inline __attribute__((always_inline)) void edge(int was_high)
{
	u32 d = t_look - t_edge, *m = &ph[was_high];

	if (ph_seen && d - 1u < *m - 1u)	/* d < *m, or *m not measured (0) */
		*m = d;
	ph_seen = 1;
	t_edge = t_look;
}

/* an away of g ticks may have hidden a whole phase: no phase known yet, or g (+ the minimum's own one-poll slack) reaches it */
static __attribute__((noinline)) int lost(u32 g)
{
	u32 ph_min = ph[0] - 1u < ph[1] - 1u ? ph[0] : ph[1];	/* the smaller measured one (0: neither) */

	return !ph_min || g + LOOK_TICKS >= ph_min;
}

/* called at a look that sees SCL low after the byte's last fall (t_edge) — the ninth clock may have come and
 * gone since: TC2 was away since that fall or across it (away_bit) and the time since the earliest moment the fall can have been
 * (t_fall0) reaches the shortest low plus the shortest high seen (no whole clock is shorter), or those are not known yet */ /*@ W1307 (third look) */
static __attribute__((noinline)) int clock_gone(void)
{
	return away_bit && (!ph[0] || !ph[1] || t_look - t_fall0 + LOOK_TICKS >= ph[0] + ph[1]);
}

/* the evidence since the current address byte began may belong to another clock */
static inline int addr_lost(void)
{
	return away_max && lost(away_max);
}

/* SDA in this high phase, read up to eight times while SCL stays high: *lo / *hi the reads low / high. Returns the reads taken;
 * fewer than two (SCL fell) decides nothing. Whether TC2 was away meanwhile is the caller's `aways` snapshot */
static int sample_sda(int *lo, int *hi)
{
	int i;

	*lo = *hi = 0;
	for (i = 0; i < 8; i++) {
		u32 x = i ? look_next() : look();

		if (!(x & scl))
			break;
		if (x & sda)
			++*hi;
		else
			++*lo;
	}
	return i;
}

static int wait_scl(int level)
{
	u32 t0 = t_look, x, m = scl;	/* the mask in a register: a poll is 15 instructions (away() may not be assumed to keep scl) */

	for (x = look(); !!(x & m) != level; x = look_next())
		if (t_look - t0 > EDGE_US * COUNT_PER_US) {
			hdr.timeouts++;
			return R_TMO;
		}
	edge(!level);
	return 0;
}

/* n bits from the master, MSB first, appended to v; SDA changing while SCL is high is a START (falls) or a STOP (rises) —
 * SFP-TC-CONFIRM: only if a second read still shows SCL high (the firmware's 0x20c / 0x214); SCL low on that read = SDA
 * changed at the falling edge: the next bit's data, this bit is `b` */
static int follow_rise(void);

static int rx_bits(int n, int v)
{
	int i;

	for (i = 0; i < n; i++) {
		u32 b, x, t0, as;
		int drv;

		/* SFP-TC-SHARE: the bit is sampled by the very look that sees SCL high (SDA is valid from its set-up time
		 * before the rise). A second look after the rise could come after a hold, past the fall, and read the next bit's data:
		 * a write address decoded as a read */ /*@ W1298 */
		t0 = t_look;
		for (x = look(); !(x & scl); x = look_next())
			if (t_look - t0 > EDGE_US * COUNT_PER_US) {
				hdr.timeouts++;
				return R_TMO;
			}
		b = x & sda;
		edge(0);	/* SCL rose: a low phase ended */
		t0 = t_look;
		as = hdr.aways;
		while ((x = look_next()) & scl) {
			if ((x & sda) != b) {
				x = look_next();
				if (!(x & scl))
					break;
				if ((x & sda) != b) {
					/*@ W1307 R-2: across an away shorter than a phase SCL cannot have fallen and risen again */
					int hid = hdr.aways != as && lost(away_last);

					if (!(x & sda)) {
						sr_whole = !hid;
						return R_START;
					}
					if (hid && !follow_rise()) {
						hdr.held++;	/* SCL fell after it: a clock went by unseen — out of step */
						return R_HELD;
					}
					return R_STOP;	/* or SCL stayed high to an idle bus or a new START: the STOP */
				}
			}
			as = hdr.aways;
			if (t_look - t0 > EDGE_US * COUNT_PER_US) {
				hdr.timeouts++;
				return R_TMO;
			}
		}
		drv = ack_early && !away_max;	/* the early ACK (E_NONE): never after an away in the byte */
		if (drv)
			gw(G_DIRSET, sda);	/* first thing after the byte's last fall; OUT is low already */
		away_bit = hdr.aways != as ? away_last : 0;	/* a gap over the fall (ack() asks whether TC2 was away since) */ /*@ W1307 */
		edge(1);	/* SCL fell: a high phase ended */
		t_fall0 = t_edge - away_bit;	/* the earliest the fall can have been: the look before that gap */
		if (drv) {	/* the look after the drive counts a hold between the fall's look and the store */
			WORK(44);	/* from the fall: the drive and the fall's bookkeeping */
			x = look1();
			early = clock_gone() ? E_GONE : (x & scl) ? E_LATE : E_DRIVEN;
		}
		v = (v << 1) | !!b;
	}
	return v;
}

static void wait_stop(void);

/* the firmware's 0x274: hold SDA low across the 9th clock (called with SCL low) */
static int ack(void)
{
	int r, late;
	u32 x = look1();
	/* TC2 away for a phase since the byte's last fall (this look counts the latest one) — the ninth clock
	 * may have come and gone: driving now would hold SDA low into the first data bit and serve a clock behind */ /*@ W1307 (third look) */
	int gone = clock_gone(), drove = early == E_DRIVEN;

	early = E_NONE;
	if (drove) {
		/* driven since the eighth bit's fall. SCL low = released (a NAK, or a release inside the first data bit: the
		 * router reads 0xFF); SCL high = the ninth clock (the router saw our ACK: the drive came before its rise, or the look
		 * after the drive would have said E_LATE / E_GONE), finished below, nothing served — releasing under it would itself be
		 * a STOP condition */ /*@ W1307 */
		late = gone;
		if (gone && !(x & scl)) {
			sda_rel();
			goto refused;
		}
	} else {
		/* SFP-TC-SHARE: SCL already high = the ninth clock rose before our ACK (TC2 held): the router has sampled a
		 * NAK and is ending the transaction — an ACK now would make the engine serve into the router's STOP (its SDA low
		 * under a rising SCL then reads as another device). Not ACKing here is what the router already saw; nor after an
		 * away as long as a phase (whatever the router saw, it was not our ACK) */ /*@ W1298 */
		if ((x & scl) || gone)
			goto refused;
		sda_low();
		x = look1();
		late = !!(x & scl);	/* SCL high at the first look after the drive: the drive may have come after the rise */
	}
	/* SCL seen high already = the ninth clock is under way: only its fall is awaited — waiting for a rise
	 * first would take the NEXT clock's if this one falls before the next look, and hold SDA low through the first data bit */ /*@ W1307 (third look) */
	r = (x & scl) ? 0 : wait_scl(1);
	if (!r)
		r = wait_scl(0);
	sda_rel();
	if (r || !late)
		return r;
	/* the router may have sampled a NAK and be setting up its STOP: the clock is completed (a release under SCL high would
	 * itself be a STOP), then nothing is served — a router that did see the ACK reads 0xFF, never a bus held low */
refused:
	hdr.held++;
	wait_stop();
	return R_TMO;
}

/* the end of a transaction: SDA rising while SCL is high. Gives up only after EDGE_US without any SCL edge — a long foreign
 * transfer is followed to its end, not cut at a fixed total time (the firmware spins until SCL then SDA are high) */
static void wait_stop(void)
{
	u32 t0 = now(), x, prev = look1();

	for (;;) {
		x = look_next();
		if ((x & scl) && (prev & scl) && !(prev & sda) && (x & sda))
			return;
		if ((x ^ prev) & scl)
			t0 = now();
		prev = x;
		if (now() - t0 > EDGE_US * COUNT_PER_US) {
			hdr.timeouts++;
			return;
		}
	}
}

static u32 be32(const u8 *p) { return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3]; }

/* SFP-TC-SHARE: per bank, the host's last request (req, a copy of i2c_addr) and what the engine answers now (eff) —
 * equal until the engine decides (LISTEN -> served / OFF, served -> LISTEN). A new request of the host starts the bank again
 * from it; the host re-setting the same value changes nothing (a reload never undoes the engine's decision). `consec`: foreign
 * ACKs in a row. */ /*@ W1298 */
static u8 req[2], eff[2], consec[2];

static void bank_set(int n, u8 v)
{
	eff[n] = v;
	hdr.bank[n] = v;
}

static void bank_sync(int n)
{
	u8 r = R->inst[n].i2c_addr;

	if (r != req[n]) {
		req[n] = r;
		consec[n] = 0;
		bank_set(n, r);
	}
}

/* the 7-bit address a bank answers as (its A0h / A2h semantics): its effective address */
static u8 a7_of(struct inst *b) { return eff[b == &R->inst[1]] & 0x7F; }

/*@ firmware 0xBD0 (W647 "Read helper") */
static u8 read_next_byte(struct inst *b)
{
	u8 cur = b->cursor, page = b->data[127], v;
	unsigned int idx = cur;

	if ((cur & 0x80) && a7_of(b) == 0x51 && page) {
		u32 lvl = b->unlock_level;

		if (page < 0x70 || page > 0x72 || (lvl & ~0x10u) == 0 || lvl == 0x15) {
			v = 0xAA;
			goto out;
		}
		idx = cur + (((page & 0xF) + 1) << 7);
	}
	v = b->data[idx];
out:
	b->rd_flags[cur >> 3] |= (u8)(1u << (cur & 7));
	b->cursor = cur + 1;
	return v;
}

static void level_set(struct inst *b, u32 lvl)
{
	b->unlock_level = lvl;
	b->data[0x7E] = (u8)lvl;
	hdr.isa0write = lvl;
	gw(lvl ? G_OUTCLR : G_OUTSET, UNLOCK_BIT);
}

/*@ SFP-TC-WP (TASKS #624, DEVIATIONS §G "sfp_i2c write protect"): the host's new byte `v` for the data byte `old` at I2C address
 * `cur`, with the bits wp[cur] protects kept. wp[] is mod_sfp_i2c's write-protect array (+0x281, 256 bytes, one per I2C byte
 * address, set and read by the oracle ioctls wp_range_set/_clear and wp_mask_set/_get); its polarity is the oracle's own
 * i2c_eeprom_write_byte's — a SET bit KEEPS the old data bit, 0xFF protects the whole byte (W37 §1.2). In 7.5.1 nothing on the
 * live path reads wp[]: the module's only reader (write_byte) is unreferenced, and the vendor firmware has no 0x281 access (W624
 * census) — the array was configuration nobody enforced. Here it is enforced on every host store into data[]: the stores the
 * unlock levels allow (A0h, A2h, the 0x70-0x72 page window — indexed by the I2C address, so a protected address is protected
 * on every page), A2h 0x6E bit 6 and the page select 0x7F. The password bytes 0x7B-0x7E are not data stores (the register
 * the levels compare), so they stay open: protecting them would lock the levels out and with them the user EEPROM. All-zero
 * wp[] (mod_sfp_i2c's init memset; no `write_protect`) = the merge is the identity: byte for byte the engine without it. */
static u8 wp_keep(struct inst *b, u8 cur, u8 old, u8 v)
{
	u8 keep = b->wp[cur];

	if ((old ^ v) & keep)
		hdr.wp_refused++;
	return (u8)((v & (u8)~keep) | (old & keep));
}

static void store(struct inst *b, unsigned int off, u8 cur, u8 v)
{
	v = wp_keep(b, cur, b->data[off], v);
	if (b->data[off] == v)
		return;			/*@ an unchanged byte sets no flag (W13 §3.7) — a fully protected one neither */
	b->data[off] = v;
	b->wr_flags[cur >> 3] |= (u8)(1u << (cur & 7));
}

/*@ firmware 0x954 / host i2c_eeprom_write_next_byte (W13 §3.4-3.6); the cursor advances on every path */
static void write_next_byte(struct inst *b, u8 v)
{
	u8 cur = b->cursor, page = b->data[127];
	u32 lvl;

	if (a7_of(b) == 0x50) {
		lvl = hdr.isa0write;
		if (lvl == 0x20 || lvl == 0x15 || (lvl == 0x10 && (cur & 0x80)))
			store(b, cur, cur, v);
	} else if (cur >= 0x7B && cur <= 0x7E) {
		u32 pw;

		b->password[cur - 0x7B] = v;
		pw = be32(b->password);
		if (pw == A0_PASSWORD)
			level_set(b, 0x20);
		else if (pw == be32(&b->data[0x178]))
			level_set(b, 0x10);
		else if (pw == be32(&b->data[0x17C]))
			level_set(b, 0x15);
		else
			level_set(b, 0);
	} else if (cur == 0x6E) {
		if (b->wp[0x6E] & 0x40) {	/* SFP-TC-WP: the soft TX disable bit protected — no store, no flag */
			if ((b->data[0x6E] ^ v) & 0x40)
				hdr.wp_refused++;
		} else {
			b->data[0x6E] = (u8)((b->data[0x6E] & ~0x40) | (v & 0x40));
			b->wr_flags[13] |= 0x40;
		}
	} else if (cur == 0x7F) {
		b->data[0x7F] = wp_keep(b, 0x7F, b->data[0x7F], v);	/* SFP-TC-WP */
	} else {
		lvl = b->unlock_level;
		if (lvl == 0x20) {
			if (!(cur & 0x80) || !page)
				store(b, cur, cur, v);
			else if (page >= 0x70 && page <= 0x72)
				store(b, cur + (((page & 0xF) + 1) << 7), cur, v);
		} else if (lvl == 0x15) {
			if (!(cur & 0x80) || (!page && cur != 0xE6))
				store(b, cur, cur, v);
		} else if (lvl == 0x10) {
			if ((cur & 0x80) && !page)
				store(b, cur, cur, v);
		}
	}
	b->cursor = cur + 1;
}

/*@ the bank serving a7, else the bank LISTENING at a7 (*listen = 1; SFP-TC-SHARE), else none; *n its index. OFF (0xFF) is never
 * "listening at 0x7F" (W1298 F5) */
static struct inst *bank_of(int a7, int *listen, int *n)
{
	int k;

	*listen = 0;
	for (k = 0; k < 2; k++) {
		if (eff[k] == a7) {
			*n = k;
			return &R->inst[k];
		}
	}
	for (k = 0; k < 2; k++)
		if (eff[k] != SFP_TC_OFF && (eff[k] & SFP_TC_LISTEN) && (eff[k] & 0x7F) == a7) {
			*listen = 1;
			*n = k;
			return &R->inst[k];
		}
	return 0;
}

static int addr_whole;	/* the address byte join_address returned was seen whole, from its START (not joined late) */

/* a bank of ours serves a7 (or, listen_too, listens at it) */
static __attribute__((noinline)) int ours_at(int a7, int listen_too)
{
	return eff[0] == a7 || eff[1] == a7 || (listen_too && (eff[0] == (a7 | SFP_TC_LISTEN) || eff[1] == (a7 | SFP_TC_LISTEN)));
}

/*@ SFP-TC-SHARE (W1291, W1298 F2-F3, W1307): a LISTEN bank addressed by the host (called with SCL low before the ninth clock). Never
 * drives. Eight reads in the ninth clock's high phase: all low = another device acknowledged, all high = nobody did; anything
 * else, SCL falling first, or TC2 away since the address byte began for as long as a phase (its bits or this sample may belong
 * to another clock: `held`) decides nothing (listen_undecided). Nobody = served from the next transaction — also after a foreign ACK (the
 * consecutive count starts again), and also from a late-joined address byte (its eight bits were seen, its START was not: it
 * may say "free", never "occupied"). A foreign ACK counts only on an address byte seen whole; the SECOND IN A ROW turns the bank
 * OFF for this request. Then follows the transaction to its STOP. */
static void listen(int n, int a7)
{
	int lo, hi, away, n_rd;

	if (wait_scl(1))
		return;
	n_rd = sample_sda(&lo, &hi);
	away = addr_lost();
	if (away)
		hdr.held++;
	if (!away && n_rd >= 2 && hi == n_rd) {
		consec[n] = 0;
		hdr.listen_free[n]++;
		bank_set(n, (u8)a7);		/* nobody else answers: served from the next transaction */
	} else if (!away && n_rd >= 2 && lo == n_rd && addr_whole) {
		hdr.foreign_ack[n]++;
		if (++consec[n] >= SFP_TC_FOREIGN_OFF)
			bank_set(n, SFP_TC_OFF);	/* occupied: silent for this request */
	} else {
		hdr.listen_undecided[n]++;
	}
	WORK(60);	/* the decision to wait_stop's first look (that look only starts the STOP watch: nothing is read off it) */
	wait_stop();
}

/*@ SFP-TC-SHARE (W1291, W1298 F2, W1307 F-E2, R-8): called right after SCL rose on a bit the engine sent as 1. SDA read low through
 * the sample with SCL high is either another device driving its 0 — which lasts to SCL's fall — or the master setting up a STOP,
 * which releases SDA while SCL is still high (only a master moves SDA while SCL is high: a master that ACKed its last byte and
 * STOPs looks so), or our own release still rising (a weak pull-up). So the line is followed to SCL's fall: SCL falling with SDA
 * low = another device — unless TC2 was away since the address byte began for as long as a phase (the router's own ACK clock may
 * then read as a 0: `held`) — stop driving (the caller already released), count it, and LISTEN again; never OFF directly (the
 * address byte's ACK slot, which a timing accident cannot fill twice in a row, decides that). SDA rising first is followed on
 * (follow_rise). */
static int contended(int n, int a7)
{
	int lo, hi, n_rd = sample_sda(&lo, &hi);
	u32 t0;

	if (hi || !lo)
		return 0;
	for (t0 = t_look;;) {
		u32 x = look1();

		if (!(x & scl))
			break;			/* SCL fell with SDA low: a device's bit */
		if ((x & sda) && (look1() & scl))
			return follow_rise();
		if (t_look - t0 > EDGE_US * COUNT_PER_US) {
			hdr.timeouts++;
			return 1;
		}
	}
	if (addr_lost() || n_rd < 2) {
		hdr.held++;
		return 0;
	}
	hdr.contention[n]++;
	consec[n] = 0;
	bank_set(n, (u8)(SFP_TC_LISTEN | a7));
	wait_stop();
	return 1;
}

/*@ W1307 R-8: SDA rose with SCL high after reading low under our released 1. SCL then falling = it was our own 1 rising slowly (the
 * bit goes on: keep serving); SDA falling again with SCL high = a repeated START; neither within EDGE_US = the router's STOP and an
 * idle bus. Both end the read. */
static int follow_rise(void)
{
	u32 t0 = t_look;

	for (;;) {
		u32 x = look1();

		if (!(x & scl))
			return 0;
		if (!(x & sda) && (look1() & scl))
			return 1;
		if (t_look - t0 > EDGE_US * COUNT_PER_US)
			return 1;
	}
}

/* entered inside a high phase or a low phase of the address byte; returns it with SCL low before its ACK clock, or < 0.
 * A high phase with SDA high is bit 7's (SFP-TC-OWN: entered so only with a fall of ours pending) — or an idle bus, which
 * JOIN_US ends */
static int join_address(void)
{
	u32 t0 = now(), x;
	struct join j;
	int r, sym, on_time = 0, bit7 = 0;

	away_max = 0;			/* SFP-TC-SHARE: this address byte's evidence starts here (the clock runs from the wake) */ /*@ W1307 */
	ph_seen = 0;			/* ... and this transaction's phases */
	ph[0] = ph[1] = 0;
	x = look1();
	if (x & scl) {
		sym = !!(x & sda);
		on_time = !sym;
		while ((x = look_next()) & scl) {
			if (!!(x & sda) != sym) {
				x = look_next();	/* SFP-TC-CONFIRM */
				if (!(x & scl))
					break;		/* SCL fell with it: the high phase ended on `sym` */
				if (!!(x & sda) == sym)
					continue;
				if (x & sda)
					return R_STOP;	/* SDA rose with SCL high */
				sym = 0;		/* SDA fell with SCL high: a START, on time */
				on_time = 1;
				t0 = now();
			}
			if (now() - t0 > (sym ? JOIN_US : EDGE_US) * COUNT_PER_US)
				return R_TMO;		/* an idle bus: the edge was a stray one */
		}
		bit7 = sym;
		join_init(&j, 1, sym);
	} else {
		join_init(&j, 0, 0);
	}
	WORK(75);	/*@ join_init and the first join_decide, to rx_bits' first look (W1307 R-4: a late join pays no more than it runs) */
	early = E_NONE;
	for (r = join_decide(&j); r == JOIN_MORE; r = join_feed(&j, sym)) {
		/* the next symbol is the byte's last and either value is accepted (one alignment, s = 0 or 1, none later), and a
		 * bank of ours serves the seven bits seen: ACK right after its fall (E_NONE) */ /*@ W1307 */
		if (j.n >= 7) {		/* s = 1 or 0: the seventh address bit is in */
			WORK(11);	/* the early-ACK test */
			if (!j.late && j.own == 1u << (8 - j.n) && ours_at((int)(j.bits & 0x7F), 0)) {
				ack_early = 1;
				gw(G_OUTCLR, sda);	/* the drive is then one store (OUT low is inert while SDA is an input) */
			}
		}
		sym = rx_bits(1, 0);
		ack_early = 0;		/* also when the bit did not end (a timeout, an SDA edge with SCL high): never a later rx_bits' */
		if (early >= E_LATE) {	/* the drive came after the ninth clock's rise (E_LATE: finish the clock) or later: serve nothing */
			if (early == E_LATE)
				(void)wait_scl(0);
			sda_rel();
			early = E_NONE;
			hdr.held++;
			return R_HELD;
		}
		if (early) {		/* driven (E_DRIVEN): the verdict was settled at the drive — the byte is the seven bits and R/W */
			WORK(98);	/* nothing more to join: the shortest way to ack(), which awaits the ninth clock */
			j.n++;
			r = (int)((j.bits & 0x7F) << 1 | (u32)sym);
			break;
		}
		if (sym == R_START && !sr_whole) {
			hdr.held++;
			return R_HELD;		/* an SDA fall across TC2 away inside the address byte: no START known */ /*@ W1307 */
		}
		if (sym < 0)
			return sym;
		WORK(154);	/*@ this symbol's join (join_feed + join_decide), from the bit's SCL fall to the next look; after the
				 * last symbol the bank lookup up to ack()'s look too (W1307 third look: the count of the longest) */
	}
	if (r < 0) {
		if (on_time)
			hdr.nomatch++;	/* the whole address byte seen: someone else's */
		else
			hdr.refused++;	/* joined too late to tell: the host saw a NAK */
		return r;
	}
	addr_whole = j.n == 9;
	if (j.n != 9) {
		hdr.joined_late++;
		if (bit7)
			hdr.bit7_joins++;	/* SFP-TC-OWN: entered in bit 7's high phase */
	}
	return r;
}

/* called with SCL low right after the address byte `a` (its ACK clock is next) */
static void transaction(int a)
{
	for (;;) {			/* one pass per (repeated) START */
		struct inst *b;
		int r, cnt = 0, lis, n = 0;

		if (a < 0) {
			away_max = 0;		/* the re-addressed byte's own evidence starts here */ /*@ W1307 */
			a = rx_bits(8, 0);	/* a repeated START: in step, plain receive */
			addr_whole = 1;
			WORK(84);		/* from its eighth bit's fall: the bank lookup, up to the ACK */
		}
		if (a == R_HELD)
			wait_stop();
		if (a < 0)
			return;
		/* after an early ACK: the bank that served the seven bits (eff[] changes only between transactions, in listen and in
		 * contended) */
		b = bank_of(a >> 1, &lis, &n);
		if (!b) {
			hdr.nomatch++;
			wait_stop();
			return;
		}
		if (lis) {			/* SFP-TC-SHARE */
			listen(n, a >> 1);
			return;
		}
		/*@ SFP-TC-SHARE (W1307 R-1 and the third look, replacing W1298 §9 F13): no ACK for an address byte that a clock hidden
		 * from TC2 could have made out of SOMEONE ELSE's transaction. A hidden clock drops one of the byte's eight bits and takes
		 * the ACK slot for the last, so within 0xA0-0xA3 every byte can become another: 0xA1 ACKed by a device at 0x50 reads 0xA2
		 * (594 of 20,000 held reads at 400 kHz, W1298 §9.6), 0xA2 ACKed by a device at 0x51 reads 0xA0, 0xA1 NAKed reads 0xA3, 0xA2
		 * NAKed reads 0xA1. A byte for one of our addresses can therefore be someone else's only when the OTHER address (0x50 <->
		 * 0x51) is not ours: refused then — for 0xA2 (the common alias: every read of 0x50) unless a bank serves 0x50, for the
		 * others unless a bank serves or LISTENS at it (a listening bank decides at that address's first read: a device there
		 * is "not known", W1307 R-1 — the census or two foreign ACKs make it known) — and a late-joined byte (fitted to the
		 * pattern) when either bank is not served — each only after an away as long as a phase (a shorter one hides one edge at
		 * most: the engine was late, not a bit behind) and never after an early ACK (driven with no away in the byte; ack()
		 * judges the aways since). Both banks served (no chip): every byte ACKed as r682 did. */
		if (early != E_DRIVEN && addr_lost() && (!ours_at((a >> 1) ^ 1, a != 0xA2) ||
							  (!addr_whole && ((eff[0] | eff[1]) & SFP_TC_LISTEN)))) {
			hdr.held++;
			wait_stop();
			return;
		}
		hdr.txn++;
		if (ack())
			return;
		WORK(80);	/* from the ACK clock's fall to the first data bit's rise */
		if (a & 1) {			/* the host reads */
			for (;;) {
				u8 v = read_next_byte(b);
				int i;

				WORK(15);	/* a byte boundary (read_next_byte), from the master ACK clock's fall */
				for (i = 7; i >= 0; i--) {
					int one = (v >> i) & 1;

					if (one)
						sda_rel();
					else
						sda_low();
					WORK(65);	/* a served bit, from the previous clock's fall to this one's rise */
					if (wait_scl(1)) {
						sda_rel();
						return;
					}
					if (one && contended(n, a >> 1))
						return;	/* SFP-TC-SHARE: another device drives SDA, or the router STOPped */
					if (wait_scl(0)) {
						sda_rel();
						return;
					}
				}
				sda_rel();
				hdr.rd_bytes++;
				WORK(55);	/* from the eighth bit's fall to the master ACK clock's rise */
				if (wait_scl(1))
					return;
				if (look1() & sda) {	/* NACK: the host is done */
					wait_stop();
					return;
				}
				if (wait_scl(0))
					return;
			}
		}
		for (;;) {			/* the host writes: the offset, then data */
			r = rx_bits(8, 0);
			if (r == R_START) {
				if (wait_scl(0))
					return;
				WORK(54);	/* from the repeated START's fall to the re-addressed byte's first look */
				a = -1;
				break;		/* re-address */
			}
			if (r == R_STOP) {
				b->write_pending = 1;
				return;
			}
			if (r == R_HELD) {	/* out of step — the bytes taken stay taken (as at a STOP), the rest is the router's */ /*@ W1307 */
				b->write_pending = 1;
				wait_stop();
				return;
			}
			WORK(61);		/* from the eighth bit's fall to the ACK */
			if (r < 0 || ack())
				return;
			WORK(89);		/* from the ACK clock's fall: the store, then the next byte's first look */
			if (!cnt++) {
				b->cursor = (u8)r;	/* i2c_eeprom_set_offs */
			} else {
				write_next_byte(b, (u8)r);
				hdr.wr_bytes++;
			}
		}
	}
}

/*@ SFP-A0-CHIP (TASKS #640, W842; DEVIATIONS §G `SFP-TC-SHARE`, which replaced that row in W1291): the address A0h starts at.
 * An address byte carries a 7-bit address (bank_of compares a >> 1, 0..0x7F), so 0xFF never matches: the bank is OFF and every
 * transaction at 0x50 is someone else's. The oracle-era firmware (e2bc335d: the 7.5.1 stack, stock2, FS) starts it at 0x50; the
 * vendor's own later builds (Huawei's official MA5671A image and Nokia's G-010S-P images, 1e0f2346 / 578feaec; the community
 * G-010S-P build, fe48a527) start it at 0xFF, the same `li $3,X; sb $3,0x3c2($4)` with X = 0xFFFF — and their sfp_i2c switches
 * it to 0x50 only when its probe finds no physical EEPROM at i2c-0 0x50. Ours sets it from mod_sfp_i2c's census of the ROUTER's
 * bus (W1291: on the G-010S-P the chip is there and not on i2c-0, so a probe of i2c-0 left our A0h on top of the chip). On the
 * MA5671A nothing the host can see changes: the engine serves nothing until processing is enabled, and the `-d yes` that enables
 * it sets 0x50 first. */
#define SFP_TC_A0_OFF	0xFF

/*@ sfp_i2c_data_init @0x77C (§12 "Shared struct") */
static void data_init(void)
{
	struct inst *b0 = &R->inst[0], *b1 = &R->inst[1];
	unsigned int i;

	b0->state = 0;
	b0->i2c_addr = SFP_TC_A0_OFF;	/* SFP-A0-CHIP: the oracle-era firmware's 0x50 */
	b0->write_pending = 0;
	b0->password[0] = b0->password[1] = b0->password[2] = b0->password[3] = 0;
	b0->unknown_3c8[0] = 0;
	b0->unlock_level = 0;
	b1->state = 1;
	b1->i2c_addr = SFP_TC_OFF;	/* SFP-TC-SHARE: like bank 0 — the host's -d yes sets it from the census */ /*@ W1298 */
	b1->write_pending = 0;
	b1->password[0] = b1->password[1] = b1->password[2] = b1->password[3] = 0;
	b1->unknown_3c8[0] = 0;
	b1->unlock_level = 0;
	join_tables();			/*@ W1298 B1: the incremental join's tables */
	hdr.margin_min = ~0u;		/*@ W1307 R-5: no gap measured yet */
	req[0] = req[1] = SFP_TC_OFF;	/* SFP-TC-SHARE: no decision yet */
	consec[0] = consec[1] = 0;
	bank_set(0, SFP_TC_OFF);
	bank_set(1, SFP_TC_OFF);
	for (i = 0; i < 640; i++) {
		b0->data[i] = 0;
		b1->data[i] = 0;
	}
}

/*@ one wake: follow every transaction of OUR bus that is under way, then go back to sleep. `pend`: an SDA fall of our line
 * latched (the pin's capture) and not answered yet; `woke`: WAIT returned, and the capture is read here, AFTER the first
 * look — nothing comes between a wake and that look but the BUSY store (W1239 step 0: the first look already lands ~2 us
 * after a START, behind the shared CPU's exception entry).
 * SFP-TC-OWN (TASKS #761, W1239; DEVIATIONS §G): the firmware's gate (0x8ec-0x950) — SDA low with SCL high is a START, nothing
 * else engages it. Sharing VPE1 with CPU1 this thread wakes for every interrupt of that CPU (~2,000/s), and a wake that took
 * any busy bus for a late START followed a clock that moved without our SDA (another cage's transfer on a shared SCL) for
 * up to its whole length — deaf to our host's real START meanwhile (a host that read nothing, TASKS #761). So a wake with no
 * fall of ours and no START phase is counted and ignored. With a fall pending, the address byte may be under way: entered
 * in a low phase, or — both lines high — in bit 7's high phase; join_address decides (an idle bus ends it in JOIN_US). */
void engine_serve(int woke, u32 pend)
{
	u32 t0 = now(), x, dt;

	hdr.wakes++;
	x = gpeek();
	look_restart();			/* the wake's latency is not TC2 away inside a transaction */ /*@ W1307 */
	if (woke && !start_phase(x))
		pend = gcap() & sda;
	if (!pend && !start_phase(x)) {
		hdr.strays++;
		if (!bus_idle(x))
			hdr.clock_only++;
		goto out;
	}
	if (!R->processing_enable)
		goto out;
	for (;;) {
		int a = join_address();

		if (a >= 0) {
			hdr.starts++;
			transaction(a);
		} else if (a == JOIN_NOMATCH || a == JOIN_AMBIG || a == R_HELD) {
			wait_stop();	/* let someone else's transaction (or our refused one) run to its STOP */
		} else {
			break;
		}
		/*@ drop the edges latched meanwhile and arm the pin NOW, so the next START latches while this thread finishes: the
		 * capture latches nothing while the pin is masked (W1239 step 0), and Linux masks it while this thread is BUSY */
		gw(G_IRNCR, sda);
		gw(G_IRNENSET, sda);
		x = gpeek();
		if (!start_phase(x))
			break;		/* loop only for a START already under way */
	}
out:
	bank_sync(0);			/* a request the host changed during the burst (engine_step syncs at every wake; never here in */
	bank_sync(1);			/* the address byte's last gap, the ACK's path) */
	dt = now() - t0;
	hdr.busy_ticks += dt;
	if (dt > hdr.busy_max)
		hdr.busy_max = dt;
	bump();
}

/*@ one idle step: ack the fall it read, re-arm, then sleep — unless a fall of ours is pending or a START is already under way
 * (SFP-TC-OWN: the capture is read before the ack, and after WAIT returns right behind engine_serve's first look; a busy bus
 * without either is not ours). The
 * firmware acks and parks (its 0x950 delay slot, then WAIT), so a START landing between its last transaction and that ack is
 * slept through until a later edge; reading the capture and looking at the bus once after the ack closes that window (an
 * edge after the look is latched).
 * SFP-TC-OWN: the ack clears only a fall this step READ (W1243). With none read, an unconditional ack could only drop a fall
 * that latched after the read — a START whose hold time then ends before the look (TC2 held behind CPU1's exception entry,
 * which that START's own fall raises: W1239 §4.3) was slept through, one NAK. Left unacked, the capture keeps the line
 * asserted: WAIT returns at once and engine_serve reads it.
 * THE SMP HANDSHAKE (W707 §3) — when this thread shares its VPE with a Linux CPU, that CPU takes the same interrupt; its
 * handler masks the pin (IRNENCLR), syncs, reads hdr.state and unmasks it again (IRNENSET) when it reads IDLE. Ordering
 * makes the pin armed whenever this thread is in WAIT: IDLE is published (sync) BEFORE the re-arm, so a handler whose mask
 * lands after the re-arm reads IDLE and unmasks; one whose mask lands before is overridden by the re-arm. BUSY is published
 * right after WAIT returns, before any other work: from then on a masking handler only saves Linux the per-edge interrupts
 * of the transaction — the pin stays masked until this thread re-arms it. The edge capture (IRNCR) is acked only by this
 * thread (the host's cascade leaves this pin's to its owner): here only a fall it read, in engine_serve the edges of a
 * transaction it followed — so the line stays asserted until this thread has seen it. */
void engine_step(void)
{
	u32 x, pend;
	int woke;

	bank_sync(0);			/*@ W1298 D1: hdr.bank follows a new request of the host within a wake, not at the router's */
	bank_sync(1);			/* next read of that address */
	hdr.state = SFP_TC_ST_IDLE;
	sync_mem();
	pend = gcap() & sda;
	if (pend)
		gw(G_IRNCR, sda);	/* SFP-TC-OWN: only the fall read here */
	gw(G_IRNENSET, sda);
	sync_mem();
	x = gpeek();
	woke = !pend && !start_phase(x);
	if (woke)
		park();
	hdr.state = SFP_TC_ST_BUSY;
	sync_mem();
	engine_serve(woke, pend);
}

void engine_main(void)
{
	data_init();
	sda = 1u << (R->gpio_sda & 31);
	scl = 1u << (R->gpio_scl & 31);
	gw(G_DIRCLR, sda | scl);
	bump();
	for (;;)
		engine_step();
}
