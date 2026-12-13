// SPDX-License-Identifier: GPL-2.0
/*@
 * host_probe_test.c — W1291: the module's host-bus census (../sfp_host_probe.h, the very file the module compiles) on a
 * simulated wired-AND I2C bus. Devices: serial EEPROMs (24C02: 0x50 only; 24C16: 0x50..0x57) modelled from the 24Cxx
 * protocol (random read, current-address read, page write programmed only at a STOP after a data byte), one that NAKs its
 * first address bytes (a write cycle), one that ACKs once and never again (a glitch), a foreign master that wins arbitration
 * once, a host polling the bus without pause, and a device that holds SCL low. Every case checks the verdicts, the A0h bytes
 * read (equal to the chip's, from offset 0, whatever pointer the router left) AND that no EEPROM cell was programmed.
 *   cc -O2 -Wall -Wextra -o host_probe_test host_probe_test.c && ./host_probe_test     (rc 0 = every case passed)
 * The harness bites (W1291 §4): mutants of the header, each must fail a case — the offset write removed from hp_read32 (the
 * bytes read from the router's pointer), the read-back of a released 1 removed from hp_tx_bit (arbitration), "free" on one
 * NAK, "occupied" on one ACK, an ACK not forbidding "free"; W1307 F-C1: our START not read back at the pad.
 * `host_probe_test.c --mutants` is not a thing: the gate (2jn, gate_sfp_tc.py clause H) rebuilds this test
 * with each mutant. W1307 F-C1: the census's positive control — a drive that reaches nothing (the auditor's P8, with and without
 * a chip), an SDA or an SCL drive alone that reaches nothing, and a refused direction call must give "not measured" (nodrive,
 * every verdict unknown), never "free".
 * TASKS #893 piece 2 — THE WRITE HALF (hp_chip_write, compiled because this file defines HP_WP): the 24C02 model gains what a
 * 24LC02B does on its write side (an 8-byte page buffer wrapping inside the page, stored only at a STOP and only while write
 * protection is off; its address NAKed during the internal write cycle — 0, 3, 5 ms or never over; a START before the STOP
 * discards the pending page; write protection on = the bytes ACKed and nothing stored, or — another vendor — the data NAKed); a
 * SECOND MASTER (the router: an i2c-algo-bit-like master that honours clock stretching or not, starts blind or only on lines
 * high for its bus-free time, at 100 or 400 kHz, reading 0x50 or 0x51) started at every phase of a page write; and OUR THREAD
 * AWAY (the clock jumps) at every look and inside every drive, alone and with the second master starting in the gap. The
 * invariants (i)-(vi) of the design's B6 are checked on EVERY run (wrun below). HP_FULL=1 in the environment runs every point of
 * every sweep; the default thins the long ones (each mutant of the write half listed in EW2.md is caught by both) and skips them
 * once any case has failed (a census mutant then costs what it did). HP_ONE="A|B|C|D,n,d,variant" traces one sweep point.
 * The STOP-site mask (hp_stop_masked): every interrupts-off span without a START in it must be <= WANT_STOP_MASK_US and hold
 * exactly one drive of ours, the SDA release; no away is injected while interrupts are off (eligible, sim_away).
 */
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/*@ W1298 §8 S1: the census invariants' own bounds — the test's, never the header's (a constant changed there must fail here) */
#define WANT_IDLE_US	1000u	/* both lines high at least this long before a transaction's START */
#define WANT_CONFIRM_US	20u	/* interrupts off at least this long before it (two bit times at 100 kHz) */
/*@ TASKS #893: the write half's own bound, the test's: a gap this long in our clock-high phase must be called a loss (the
 * design's 15 us; a router at 400 kHz needs 22.5 us for the nine clocks of one byte) */
#define WANT_AWAY_US	15u
/*@ #893: the STOP-site mask (hp_stop_masked) lasts at most this long in the model's time (one look = 1 us: a pad read, a time
 * stamp, the release) */
#define WANT_STOP_MASK_US	2u

struct bus;
static unsigned long g_t;	/* simulated microseconds */
static struct bus *g_bus;
static void bus_eval(struct bus *b);
static void bus_time(struct bus *b);

#define HP_SDA(c, rel)	 hp_sim_set((struct bus *)(c), 0, (rel))
#define HP_SCL(c, rel)	 hp_sim_set((struct bus *)(c), 1, (rel))
#define HP_GET_SDA(c)	 (((struct bus *)(c))->sda)
#define HP_GET_SCL(c)	 (((struct bus *)(c))->scl)
#define HP_DELAY(c, us)	 hp_sim_delay((struct bus *)(c), (us))
#define HP_NOW(c)	 hp_sim_now((struct bus *)(c))
#define HP_IRQ_OFF(c)	 hp_sim_irq((struct bus *)(c), 1)
#define HP_IRQ_ON(c)	 hp_sim_irq((struct bus *)(c), 0)
#define HP_WP(c, protect) hp_sim_wp((struct bus *)(c), (protect))

enum { E_IDLE, E_RX, E_ACKOUT, E_TX, E_ACKIN, E_IGNORE };
enum { ACT_US, ACT_R2, ACT_ENV };	/*@ #893: who moved a line — our side, the second master, the rest of the model */
static int g_actor = ACT_US;

struct eeprom {
	int present, lo, hi;		/* answers lo..hi */
	int nak_first;			/* NAKs its first n matching address bytes (a write cycle) */
	int ack_budget;			/* > 0: ACKs this many matching address bytes, then never again (a glitch); 0 = unlimited */
	unsigned char mem[8][256];
	int st, role, bit, a7, rw, ptr, ndata, programmed;
	unsigned char sh, txb;
	int drive;			/* 1 = pulling SDA low */
	/*@ TASKS #893 piece 2: the 24LC02B's write side */
	unsigned char pbuf[8];		/* the page buffer: data bytes latched since the offset, stored at a STOP */
	int pmask;			/* which of pbuf's bytes were latched */
	int wp;				/* the write-protect input: 1 = protected */
	int wp_stuck;			/* the input high whatever the control does (the pin never reaches the chip) */
	int wp_dead;			/* the input low whatever the control does (protection never reaches the chip) */
	int wp_naks;			/* protected: data bytes NAKed (else ACKed and nothing stored) */
	long cycle_us;			/* the internal write cycle after a STOP that stores; < 0 = never ready again */
	unsigned long busy_until;
	int busy_forever;
	int stores, discards;
	int cut_after;			/*@ #893 §7 A: > 0 = a power cut during store number cut_after + 1: that page torn, the chip gone */
	int cut;			/* the cut happened */
};

/*@ #893: the second master — a program of line operations run on its own clock */
enum { O_SDA, O_SCLL, O_SCLR, O_WAITHI, O_WAIT, O_SAMP, O_ACK, O_SNAP, O_END };
struct r2op { unsigned char k; short a; };
struct r2 {
	int armed, active, done;
	unsigned long start_at, next, wait_from, quiet_from;
	int quiet_on;
	int honour, blind, lo, hi, tbuf, addr, off, nread;
	int curaddr;			/* a current-address read: START, addr+R, bytes, STOP (no offset, no repeated START) */
	int snap_ptr;			/* the chip's pointer when its read began */
	int sda_low, scl_low;
	struct r2op prog[800];
	int n, pc, stop_pc;
	unsigned char cur;
	int bits;
	unsigned char got[8];
	int ngot, nak, aborted, completed, acks, bad;
	unsigned char snap[256];
	int snapped;
};

struct bus {
	int m_sda, m_scl;		/* the probe's drive: 1 released */
	int sda, scl;			/* line levels */
	struct eeprom e;
	int foreign;			/*@ 1: contend once (drives SDA low in bit 1 after the first START); 2: a master with its own
					   clock — it pulls SCL low 1 us into our first high phase, for 20 us (W1298 C1) */
	unsigned long fclk_from, fclk_to;
	int f_state, f_drive;
	unsigned long f_rel;		/* when the foreign master's own transfer has ended (it then releases SDA) */
	int poll_until;			/* a host toggling SCL until this time (us) */
	int stuck;			/* 1: SCL held low from the first START on; 2: held low always */
	int nodrive;			/*@ W1307 F-C1: 1 = our drive never reaches the wires (a pad not muxed to the GPIO): the lines
					   follow the other devices only; 2 = the direction call refuses (gpiolib's error); 3 = SCL's
					   drive alone reaches nothing (SDA's does: STARTs and STOPs, never a clock); 4 = SDA's alone
					   (clocks, never a START: a chip ignores them and every question reads as a NAK) */
	int stuck_on;
	/*@ W1298 §8 S1: the census's own invariants, checked on every run */
	int irq_off;			/* interrupts off (nesting depth) */
	unsigned long irq_since;	/* when they went off */
	unsigned long idle_since;	/* both lines high since */
	int in_txn;			/* between a START and a STOP */
	int viol;			/* invariant violations (each said once on stderr) */
	/*@ TASKS #893 piece 2 — the write half's model and its invariants */
	int fine;			/* step the clock 1 us at a time through delays while the second master runs */
	struct r2 r2;
	int wp_cmd;			/* the write-protect control as last commanded (1 = protected) */
	int fail_lower, fail_raise;	/* the control does not follow */
	int wp0, wp1;			/* control calls */
	int need_idle;			/* (iv) since a protection raise our next drive must be a START on an idle bus */
	int expect_loss;		/* (vi) our thread was away in our high phase: protection must come on before a wait or drive */
	int ours_open;			/* a transfer of ours is open: from our START to a STOP or a protection raise */
	int txn_owner;
	int our_lows;			/* our drives to low (a refusal shows none) */
	long away_look, away_hlook, away_set, look_n, hlook_n, set_n;	/* away at the n-th eligible look / high look / drive */
	unsigned long away_len;
	int r2_in_gap;			/* the second master starts 2 us into the away gap */
	int aways;			/* injections made */
	int aways_high;			/* ... of them with our clock released */
	int obits, obyte_i;		/* our own drive decoded per byte of our transfer */
	unsigned char ocur;
	int intended_off;		/* the offset byte our side sent in its latest transfer, -1 none */
	int garbage;			/* bytes stored that are neither old nor target */
	int foreign_stores;		/* stores made at another master's STOP */
	int cal;			/* calibration: record our clock edges */
	unsigned long last_change;	/* the last time a line changed level */
	int clearing;			/* (iv) our bus clear under way */
	int stop_site;			/* the current interrupts-off span is the STOP-site mask */
	int off_drives, off_bad;	/* our drives inside a STOP-site span; any other than one SDA release */
	long stop_masks;		/* STOP-site masked spans seen */
	unsigned long stop_mask_max;	/* the longest, in model us */
	char why[240];
};

static int g_prints, g_trace;
static void viol(struct bus *b, const char *what)
{
	if (!b->viol++) {
		snprintf(b->why, sizeof b->why, "census: %s (at %lu us)", what, g_t);
		if (g_prints++ < 20)
			fprintf(stderr, "  census invariant broken at %lu us: %s\n", g_t, what);
	}
}

/*@ #893: a write-half invariant broken — kept for the run's line */
static void wviol(struct bus *b, const char *what)
{
	if (!b->viol++)
		snprintf(b->why, sizeof b->why, "%s (at %lu us)", what, g_t);
}

static jmp_buf g_jmp;
static int g_jmp_on;
static unsigned long g_limit;
static unsigned long g_cal_t[4096];
static int g_cal_n;
static unsigned long g_page_stop_t;	/* calibration: when our page write's STOP came */

/* the moments an away injection is meaningful: inside a transfer of ours while write protection is off, interrupts on (with
 * them off our thread cannot be away) */
static int eligible(const struct bus *b) { return b->fine && b->ours_open && !b->wp_cmd && !b->irq_off; }

static void sim_away(struct bus *b)
{
	unsigned long k;

	if (b->irq_off) {			/* never: with interrupts off our thread cannot be away (eligible refuses it) */
		wviol(b, "the model injected an away gap with interrupts off");
		return;
	}
	if (b->m_scl && b->away_len >= WANT_AWAY_US) {	/* our clock released, a gap over the rule's: the routine must lose */
		b->expect_loss = 1;
		b->aways_high++;
	}
	if (b->r2_in_gap) {
		b->r2.armed = 1;
		b->r2.start_at = g_t + 2;
	}
	b->aways++;
	for (k = 0; k < b->away_len; k++) {
		g_t++;
		bus_time(b);
	}
}

/* (iv) / (vi): every drive of ours to low */
static void our_low(struct bus *b, int line)
{
	b->our_lows++;
	if (b->expect_loss)
		wviol(b, "(vi) a drive of ours after our thread was away in a high phase, before write protection went on");
	if (b->need_idle) {
		if (!line && b->scl && b->sda && g_t - b->idle_since >= WANT_IDLE_US) {
			b->need_idle = 0;	/* our START, on a bus idle long enough */
			b->clearing = 0;
		} else if (line && b->scl && !b->sda && (b->clearing || g_t - b->last_change >= WANT_IDLE_US)) {
			b->clearing = 1;	/* the bus clear: SDA held under a high clock nobody moved for WANT_IDLE_US */
		} else {
			wviol(b, "(iv) an edge of ours after a loss before the bus was idle again");
		}
	}
}

static int r2_live(const struct bus *b, unsigned long us)
{
	return b->r2.armed && !b->r2.done && (b->r2.active || !b->r2.blind || g_t + us + 1 >= b->r2.start_at);
}

static int hp_sim_wp(struct bus *b, int protect)
{
	if (g_trace)
		printf("W %6lu write protection %s\n", g_t, protect ? "ON" : "off");
	if (protect) {
		b->wp1++;
		b->expect_loss = 0;
		b->need_idle = 1;
		b->ours_open = 0;
		if (b->fail_raise)
			return -1;
	} else {
		if (b->expect_loss)
			wviol(b, "(vi) write protection lowered after our thread was away, before it went on");
		b->wp0++;
		if (b->fail_lower)
			return -1;
	}
	b->wp_cmd = protect;
	if (!b->e.wp_stuck && !b->e.wp_dead)
		b->e.wp = protect;
	return 0;
}

static unsigned long hp_sim_now(struct bus *b)
{
	g_t++;
	bus_time(b);
	if (eligible(b)) {
		int hi = b->m_scl;

		if (++b->look_n == b->away_look || (hi && ++b->hlook_n == b->away_hlook))
			sim_away(b);
	}
	if (g_jmp_on && g_t > g_limit)
		longjmp(g_jmp, 1);
	return g_t;
}
static int hp_sim_set(struct bus *b, int line, int rel)
{
	if (b->nodrive == 2 && !rel)
		return -22;			/* gpio_direction_output refused */
	if (b->nodrive == 1 || (b->nodrive == 3 && line) || (b->nodrive == 4 && !line))
		rel = 1;			/* the pad is not ours: whatever we set, nothing reaches the wire */
	if ((line ? b->m_scl : b->m_sda) && !rel)
		our_low(b, line);
	if (b->irq_off) {			/*@ #893: what we drive inside a masked span */
		b->off_drives++;
		if (line || !rel)
			b->off_bad = 1;
	}
	if (eligible(b)) {
		if (b->cal && line && g_cal_n < 4096)
			g_cal_t[g_cal_n++] = g_t;
		if (++b->set_n == b->away_set)
			sim_away(b);		/* away between the routine's last look and this edge */
	}
	g_actor = ACT_US;
	if (line)
		b->m_scl = rel;
	else
		b->m_sda = rel;
	bus_eval(b);
	return 0;
}
static void hp_sim_delay(struct bus *b, unsigned long us)
{
	if (b->irq_off && us >= 1000)
		viol(b, "a sleep with interrupts off");
	if (b->expect_loss)
		wviol(b, "(vi) a wait after our thread was away in a high phase, before write protection went on");
	if (b->fine && r2_live(b, us)) {
		while (us--) {
			g_t++;
			bus_time(b);
		}
	} else {
		g_t += us;
		bus_time(b);
	}
	if (g_jmp_on && g_t > g_limit)
		longjmp(g_jmp, 1);
}
static void hp_sim_irq(struct bus *b, int off)
{
	if (off) {
		if (b->irq_off++)
			viol(b, "interrupts switched off twice");
		b->irq_since = g_t;
		/*@ #893: masked while we hold SDA low under our released clock = the STOP-site mask (hp_wait_idle masks with
		 * both lines released) */
		b->stop_site = !b->m_sda && b->m_scl;
		b->off_drives = b->off_bad = 0;
	} else if (b->irq_off-- != 1) {
		viol(b, "interrupts switched on while on");
		b->irq_off = 0;
	} else if (b->stop_site) {
		unsigned long span = g_t - b->irq_since;

		b->stop_masks++;
		if (span > b->stop_mask_max)
			b->stop_mask_max = span;
		if (span > WANT_STOP_MASK_US)
			wviol(b, "the STOP-site interrupt mask lasted longer than WANT_STOP_MASK_US");
		if (b->off_bad || b->off_drives > 1)
			wviol(b, "the STOP-site interrupt mask held a drive other than the one SDA release");
	}
}

#include "../sfp_host_probe.h"

static void ee_drive(struct eeprom *e, int low) { e->drive = low; }
static void store_check(struct eeprom *e, int base);

static void ee_start(struct eeprom *e)
{
	if (e->ndata)
		e->discards++;		/* a START before the STOP discards the pending page */ /*@ #893 */
	e->ndata = 0;
	e->pmask = 0;
	e->st = E_RX; e->role = 0; e->bit = 0; e->sh = 0; ee_drive(e, 0);
}
static void ee_stop(struct eeprom *e)
{
	if (e->st != E_IGNORE && e->rw == 0 && e->ndata > 0) {
		e->programmed++;	/* a write cycle: never wanted from the probe */
		if (!e->wp && e->cut_after && e->stores == e->cut_after) {
			/*@ #893 §7 A: the power fails inside this page's store — its first four bytes take the new values, the last four
			 * neither the old nor the new (any byte of a page the chip was programming is undefined), and the chip answers no
			 * more: no invariant applies to this store */
			int base = e->ptr & ~7, k;
			unsigned char *m = e->mem[e->a7 - e->lo];

			for (k = 0; k < 8; k++)
				m[base + k] = k < 4 && (e->pmask & (1 << k)) ? e->pbuf[k] : (unsigned char)(m[base + k] ^ 0xC3);
			e->present = 0;
			e->cut = 1;
		} else if (!e->wp) {	/* protected = nothing stored, no cycle */ /*@ #893 */
			int base = e->ptr & ~7, k;

			store_check(e, base);
			for (k = 0; k < 8; k++)
				if (e->pmask & (1 << k))
					e->mem[e->a7 - e->lo][base + k] = e->pbuf[k];
			e->stores++;
			if (e->cycle_us < 0)
				e->busy_forever = 1;
			else
				e->busy_until = g_t + (unsigned long)e->cycle_us;
		}
	}
	e->st = E_IDLE;
	e->ndata = 0;
	e->pmask = 0;
	ee_drive(e, 0);
}

static void ee_rise(struct eeprom *e, int sda)
{
	if (e->st == E_RX) {
		e->sh = (unsigned char)(e->sh << 1 | (sda ? 1 : 0));
		e->bit++;
	} else if (e->st == E_ACKIN) {
		e->bit = sda ? -1 : 0;	/* -1 = NACK */
	}
}

static void ee_fall(struct eeprom *e)
{
	switch (e->st) {
	case E_RX:
		if (e->bit < 8)
			break;
		if (e->role == 0) {
			e->a7 = e->sh >> 1;
			e->rw = e->sh & 1;
			if (!e->present || e->a7 < e->lo || e->a7 > e->hi) { e->st = E_IGNORE; break; }
			if (e->busy_forever || g_t < e->busy_until) { e->st = E_IGNORE; break; }	/* storing a page */ /*@ #893 */
			if (e->nak_first > 0) { e->nak_first--; e->st = E_IGNORE; break; }
			if (e->ack_budget < 0) { e->st = E_IGNORE; break; }
			if (e->ack_budget > 0 && --e->ack_budget == 0) e->ack_budget = -1;
		} else if (e->role == 1) {
			e->ptr = e->sh;
			if (g_bus->txn_owner != ACT_US)
				g_bus->intended_off = -2;	/* an offset latched in a transfer someone else opened */ /*@ #893 */
		} else {
			if (e->wp && e->wp_naks) { e->st = E_IGNORE; break; }	/* protected, this vendor NAKs data */ /*@ #893 */
			e->pbuf[e->ptr & 7] = e->sh;	/* data byte: latched into the page buffer, programmed at STOP */
			e->pmask |= 1 << (e->ptr & 7);
			e->ptr = (e->ptr & ~7) | ((e->ptr + 1) & 7);	/* the address wraps inside the page */ /*@ #893 */
			e->ndata++;
		}
		e->st = E_ACKOUT;
		ee_drive(e, 1);
		break;
	case E_ACKOUT:
		ee_drive(e, 0);
		if (e->role == 0 && e->rw) {
			e->txb = e->mem[e->a7 - e->lo][e->ptr & 0xff];
			e->ptr = (e->ptr + 1) & 0xff;
			e->st = E_TX;
			e->bit = 0;
			ee_drive(e, !(e->txb & 0x80));
		} else {
			e->role = e->role == 0 ? 1 : 2;
			e->st = E_RX;
			e->bit = 0;
			e->sh = 0;
		}
		break;
	case E_TX:
		e->bit++;
		if (e->bit < 8) {
			ee_drive(e, !((e->txb << e->bit) & 0x80));
		} else {
			ee_drive(e, 0);
			e->st = E_ACKIN;
		}
		break;
	case E_ACKIN:
		if (e->bit < 0) { e->st = E_IGNORE; ee_drive(e, 0); break; }
		e->txb = e->mem[e->a7 - e->lo][e->ptr & 0xff];
		e->ptr = (e->ptr + 1) & 0xff;
		e->st = E_TX;
		e->bit = 0;
		ee_drive(e, !(e->txb & 0x80));
		break;
	default:
		break;
	}
}

static void bus_lines(struct bus *b, int *sda, int *scl)
{
	*sda = b->m_sda && !b->e.drive && !b->f_drive && !b->r2.sda_low;
	*scl = b->m_scl && !b->stuck_on && !(b->poll_until && (int)g_t < b->poll_until && (g_t / 5) % 2) &&
	       !(g_t >= b->fclk_from && g_t < b->fclk_to) && !b->r2.scl_low;
}

/*@ #893: our own drive decoded at each rising clock of a transfer of ours: byte 1 is the offset we meant */
static void our_bit(struct bus *b)
{
	if (b->obits < 8) {
		b->ocur = (unsigned char)(b->ocur << 1 | (b->m_sda ? 1 : 0));
		b->obits++;
		return;
	}
	if (b->obyte_i == 1)
		b->intended_off = b->ocur;
	b->obyte_i++;
	b->obits = 0;
	b->ocur = 0;
}

static void bus_eval(struct bus *b)
{
	for (int n = 0; n < 8; n++) {
		int sda, scl;

		bus_lines(b, &sda, &scl);
		if (sda == b->sda && scl == b->scl)
			return;
		int psda = b->sda, pscl = b->scl;

		b->sda = sda;
		b->scl = scl;
		b->last_change = g_t;
		if (g_trace)
			printf("T %6lu %s sda %d scl %d  ours %d%d r2 %d%d  chip st %d role %d bit %d nd %d wp %d ptr %02x\n", g_t,
			       g_actor == ACT_US ? "us " : g_actor == ACT_R2 ? "r2 " : "env", sda, scl, b->m_sda, b->m_scl,
			       !b->r2.sda_low, !b->r2.scl_low, b->e.st, b->e.role, b->e.bit, b->e.ndata, b->e.wp, b->e.ptr);
		if (sda && scl && !(psda && pscl))
			b->idle_since = g_t;		/* both high from now */
		if (pscl && scl && psda && !sda) {		/* START */
			if (!b->m_sda && !b->in_txn) {		/* ours, opening a transaction */ /*@ S1 */
				if (!b->irq_off)
					viol(b, "a START with interrupts on");
				else if (g_t - b->irq_since < WANT_CONFIRM_US)
					viol(b, "a START less than WANT_CONFIRM_US after interrupts went off");
				if (g_t - b->idle_since < WANT_IDLE_US + WANT_CONFIRM_US)
					viol(b, "a START without its own idle wait (both lines high WANT_IDLE_US + WANT_CONFIRM_US)");
			}
			b->in_txn = 1;
			b->txn_owner = g_actor;
			if (g_actor == ACT_US) {			/*@ #893 */
				b->ours_open = 1;
				b->obits = b->obyte_i = 0;
				b->ocur = 0;
				b->intended_off = -1;
			}
			ee_start(&b->e);
			if (b->foreign && b->f_state == 0)
				b->f_state = b->foreign == 2 ? 10 : 1;
			if (b->stuck == 1)
				b->stuck_on = 1;
		} else if (pscl && scl && !psda && sda) {	/* STOP */
			b->in_txn = 0;
			b->ours_open = 0;
			if (g_actor != ACT_US && b->e.st != E_IGNORE && b->e.rw == 0 && b->e.ndata > 0 && !b->e.wp)
				b->foreign_stores++;
			if (b->cal && g_actor == ACT_US && b->e.ndata > 0 && !g_page_stop_t)
				g_page_stop_t = g_t;
			ee_stop(&b->e);
		} else if (!pscl && scl) {
			if (b->ours_open)
				our_bit(b);
			ee_rise(&b->e, sda);
			if (b->f_state == 10) {		/* C1: the other master's clock, early in our high phase */
				b->fclk_from = g_t + 1;
				b->fclk_to = g_t + 21;
				b->f_state = 11;
			}
		} else if (pscl && !scl) {
			ee_fall(&b->e);
			if (b->f_state == 1) { b->f_drive = 1; b->f_state = 2; b->f_rel = g_t + 30; }	/* bit 1 low, then its own short transfer */
		}
	}
	fprintf(stderr, "bus did not settle\n");
	exit(2);
}

/*@ #893: THE SECOND MASTER (the router). An i2c-algo-bit-like master: no arbitration check, a random read of `nread` bytes at
 * `off` from `addr` (START, addr+W, off, repeated START, addr+R, bytes, NACK, STOP), SDA set in its low phase, sampled at the end
 * of its high phase. honour: after releasing SCL it waits until SCL reads high (up to 1 ms, then gives up and releases both
 * lines) — clock stretching and synchronisation; else it counts its high time from its own release whatever the line does.
 * blind: it starts at start_at whatever the lines show; else it starts only once both lines have read high for tbuf us (a master
 * that missed our START but checks the bus is free, as a hardware controller does). */
static void r2_emit(struct r2 *r, int k, int a)
{
	if (r->n >= (int)(sizeof r->prog / sizeof r->prog[0])) {
		fprintf(stderr, "second master program too long\n");
		exit(2);
	}
	r->prog[r->n].k = (unsigned char)k;
	r->prog[r->n].a = (short)a;
	r->n++;
}

static void r2_clock(struct r2 *r, int sda, int samp, int ack)
{
	r2_emit(r, O_SDA, sda);
	r2_emit(r, O_WAIT, r->lo);
	r2_emit(r, O_SCLR, 0);
	if (r->honour)
		r2_emit(r, O_WAITHI, 0);
	r2_emit(r, O_WAIT, r->hi);
	if (samp)
		r2_emit(r, O_SAMP, 0);
	if (ack)
		r2_emit(r, O_ACK, 0);
	r2_emit(r, O_SCLL, 0);
}

static void r2_wbyte(struct r2 *r, int v)
{
	for (int i = 7; i >= 0; i--)
		r2_clock(r, (v >> i) & 1, 0, 0);
	r2_clock(r, 1, 0, 1);
}

static void r2_build(struct r2 *r)
{
	int a = r->addr << 1;

	r->n = 0;
	r2_emit(r, O_SDA, 0);			/* START */
	r2_emit(r, O_WAIT, r->hi);
	r2_emit(r, O_SCLL, 0);
	if (!r->curaddr) {
		r2_wbyte(r, a);
		r2_wbyte(r, r->off);
		r2_emit(r, O_SDA, 1);		/* repeated START */
		r2_emit(r, O_WAIT, r->lo);
		r2_emit(r, O_SCLR, 0);
		if (r->honour)
			r2_emit(r, O_WAITHI, 0);
		r2_emit(r, O_WAIT, r->hi);
		r2_emit(r, O_SDA, 0);
		r2_emit(r, O_WAIT, r->hi);
		r2_emit(r, O_SCLL, 0);
	}
	r2_wbyte(r, a | 1);
	r2_emit(r, O_SNAP, 0);
	for (int i = 0; i < r->nread; i++) {
		for (int k = 0; k < 8; k++)
			r2_clock(r, 1, 1, 0);
		r2_clock(r, i == r->nread - 1, 0, 0);	/* ACK, NACK on the last */
	}
	r->stop_pc = r->n;
	r2_emit(r, O_SCLL, 0);			/* STOP (also where a NAK lands) */
	r2_emit(r, O_SDA, 0);
	r2_emit(r, O_WAIT, r->lo);
	r2_emit(r, O_SCLR, 0);
	if (r->honour)
		r2_emit(r, O_WAITHI, 0);
	r2_emit(r, O_WAIT, r->hi);
	r2_emit(r, O_SDA, 1);
	r2_emit(r, O_END, 0);
}

/* (v): a read the second master finished with every ACK must hold what the chip held */
static void r2_judge(struct bus *b)
{
	struct r2 *r = &b->r2;

	if (r->aborted || r->nak || r->ngot != r->nread || !r->snapped)
		return;
	r->completed = 1;
	if (r->addr != 0x50) {			/* nothing lives at 0x51 here: an answered read there was a fooled one */
		r->bad = 1;
		return;
	}
	for (int i = 0; i < r->nread; i++)
		if (r->got[i] != r->snap[((r->curaddr ? r->snap_ptr : r->off) + i) & 0xff])
			r->bad = 1;
}

static void r2_step(struct bus *b)
{
	struct r2 *r = &b->r2;
	int save = g_actor, guard = 0;

	if (!r->armed || r->done)
		return;
	if (!r->active) {
		if (g_t < r->start_at)
			return;
		if (!r->blind) {
			if (!(b->sda && b->scl)) {
				r->quiet_on = 0;
				return;
			}
			if (!r->quiet_on) {
				r->quiet_on = 1;
				r->quiet_from = g_t;
			}
			if (g_t - r->quiet_from < (unsigned long)r->tbuf)
				return;
		}
		r->active = 1;
		r->pc = 0;
		r->next = g_t;
	}
	g_actor = ACT_R2;
	while (r->active && g_t >= r->next && guard++ < 1000) {
		struct r2op *o = &r->prog[r->pc];

		switch (o->k) {
		case O_SDA:
			r->sda_low = !o->a;
			r->pc++;
			bus_eval(b);
			break;
		case O_SCLL:
			r->scl_low = 1;
			r->pc++;
			bus_eval(b);
			break;
		case O_SCLR:
			r->scl_low = 0;
			r->wait_from = g_t;
			r->pc++;
			bus_eval(b);
			break;
		case O_WAITHI:
			if (b->scl) {
				r->pc++;
			} else if (g_t - r->wait_from > 1000) {
				r->sda_low = r->scl_low = 0;
				r->aborted = 1;
				r->active = 0;
				r->done = 1;
				bus_eval(b);
			} else {
				r->next = g_t + 1;
			}
			break;
		case O_WAIT:
			r->next = g_t + (unsigned long)o->a;
			r->pc++;
			break;
		case O_SAMP:
			r->cur = (unsigned char)(r->cur << 1 | (b->sda ? 1 : 0));
			if (++r->bits == 8) {
				if (r->ngot < 8)
					r->got[r->ngot++] = r->cur;
				r->bits = 0;
			}
			r->pc++;
			break;
		case O_ACK:
			if (b->sda) {
				r->nak = 1;
				r->pc = r->stop_pc;
			} else {
				r->acks++;
				r->pc++;
			}
			break;
		case O_SNAP:
			memcpy(r->snap, b->e.mem[0], 256);
			r->snap_ptr = (b->e.ptr - 1) & 0xff;	/* the chip loaded its first byte and moved on at the ACK */
			r->snapped = 1;
			r->pc++;
			break;
		default:
			r->active = 0;
			r->done = 1;
			r2_judge(b);
			break;
		}
	}
	g_actor = save;
}

static void bus_time(struct bus *b)
{
	int save = g_actor;

	r2_step(b);
	g_actor = ACT_ENV;
	if (b->f_state == 2 && g_t > b->f_rel) {	/* the winner ends its transfer (its STOP is not modelled: SDA released) */
		b->f_drive = 0;
		b->f_state = 3;
	}
	bus_eval(b);
	g_actor = save;
}

static int fails;
static void check(const char *name, int ok, const struct hp_result *r, const struct bus *b)
{
	ok = ok && !b->viol && !b->irq_off;	/* S1: every case also keeps the census's own invariants */
	printf("%-36s %s  0x50 %s (acks %u naks %u) 0x51 %s (acks %u naks %u) a0_read %u tries %u lost %u busy %u stuck %u "
	       "nodrive %u programmed %d\n", name, ok ? "PASS" : "FAIL", hp_verdict_name(r->verdict[0]), r->acks[0], r->naks[0],
	       hp_verdict_name(r->verdict[1]), r->acks[1], r->naks[1], r->a0_read, r->tries, r->lost, r->busy, r->stuck,
	       r->nodrive, b->e.programmed);
	if (!ok)
		fails++;
}

static void bus_init(struct bus *b)
{
	memset(b, 0, sizeof *b);
	b->m_sda = b->m_scl = 1;
	b->sda = b->scl = 1;
	g_t = 0;
	b->e.lo = 0x50;
	b->e.hi = 0x50;
	if (b->stuck == 2)
		b->stuck_on = 1;
}

static void fill_sff(struct eeprom *e)
{
	for (int k = 0; k < 8; k++)
		for (int i = 0; i < 256; i++)
			e->mem[k][i] = (unsigned char)(0xA5 ^ i ^ k);
	e->mem[0][0] = 0x03;
	e->mem[0][1] = 0x04;
	e->ptr = 0x37;		/* left somewhere by the router's last read */
}

static int a0_is_chip(const struct hp_result *r, const struct bus *b)
{
	return r->a0_read && !memcmp(r->a0, b->e.mem[0], 256);
}

/*@ =============================================================================================================================
 * TASKS #893 piece 2 — THE WRITE HALF
 * =============================================================================================================================
 * One write run (struct wt: the chip's old bytes, the target, the allowed bytes, the chip's behaviour, what is injected) and its
 * invariants, checked on every run:
 *   (i)   every cell holds its old or its target value — at every store the chip makes, and at the end;
 *   (ii)  no cell outside `allow` changes; a store lands only in a page that differs and only in the page our side's current
 *         transfer addressed (decoded from OUR drive, not from what the chip latched);
 *   (iii) "ok" => chip == target; a refusal or "nothing to do" => not one drive of ours to low and the control never lowered;
 *         the bytes read back (read_ok) are the chip's real content;
 *   (iv)  after a protection raise, our next drive to low is a START on a bus idle for WANT_IDLE_US (our_low);
 *   (v)   a read the second master finishes with every ACK holds what the chip held (enforced for the careful master that
 *         honours stretching; counted for the others);
 *   (vi)  protection is raised once per loss and once on return (wp1 == lost + away + 1), is high at return, and when our thread
 *         was away in our high phase it went on before any wait, drive to low or lowering (expect_loss).
 */
struct wt {
	unsigned char old[256], tgt[256], allow[32];
	long cycle;
	int absent, wp_stuck, wp_dead, wp_naks, fail_lower, fail_raise, nodrive, stuck, busy, foreign;
	long away_look, away_hlook, away_set;
	unsigned long away_len;
	int r2_in_gap;
	int r2_on, honour, blind, fast, addr, curaddr;
	unsigned long r2_at;
	int cal;
	int cut_after;			/*@ #893 §7 A: the power cut (struct eeprom cut_after); the end invariants (i) (ii) are not judged */
};
static struct wt *g_wt;

struct wout {
	struct hp_w_result res;
	int viol, r2_completed, r2_bad, r2_strict, aways, aways_high, garbage, foreign_stores, our_lows;
	long stop_masks;
	unsigned long stop_mask_max;
	unsigned long t_ret;
	char why[240];
};

static int in_todo(const struct wt *w, int page)
{
	for (int k = 0; k < 8; k++)
		if (w->old[page * 8 + k] != w->tgt[page * 8 + k])
			return 1;
	return 0;
}

static void store_check(struct eeprom *e, int base)
{
	struct bus *b = g_bus;
	const struct wt *w = g_wt;

	if (!w)
		return;
	for (int k = 0; k < 8; k++) {
		int x = base + k;

		if ((e->pmask & (1 << k)) && e->pbuf[k] != w->old[x] && e->pbuf[k] != w->tgt[x]) {
			b->garbage++;	/* no exception: the STOP-site mask closed the one race that did this (EW2.md) */
			wviol(b, "(i) the chip stored a byte that is neither its old nor its target value");
		}
	}
	if (!in_todo(w, base / 8))
		wviol(b, "(ii) the chip stored a page that does not differ");
	if (b->intended_off < 0 || (b->intended_off & ~7) != base)
		wviol(b, "(ii) the chip stored a page other than the one our transfer addressed");
}

static void allow_b1(unsigned char *a)		/* the design's B1: the six vendor fields and the two checksums */
{
	memset(a, 0, 32);
	for (int i = 0; i < 256; i++)
		if ((i >= 20 && i <= 35) || (i >= 37 && i <= 59) || i == 63 || (i >= 68 && i <= 91) || i == 95)
			a[i >> 3] |= (unsigned char)(1u << (i & 7));
}

static int allowed(const struct wt *w, int i) { return (w->allow[i >> 3] >> (i & 7)) & 1; }

static void wt_base(struct wt *w)
{
	memset(w, 0, sizeof *w);
	for (int i = 0; i < 256; i++)
		w->old[i] = (unsigned char)(0xA5 ^ i ^ (i >> 3));
	w->old[0] = 0x03;
	w->old[1] = 0x04;
	memcpy(w->tgt, w->old, 256);
	allow_b1(w->allow);
	w->cycle = 3000;
	w->addr = 0x50;
}

static void wt_page7(struct wt *w)		/* revision (56-59) and CC_BASE (63): one page, mixed bits */
{
	wt_base(w);
	w->tgt[56] = 0x31; w->tgt[57] = 0x2E; w->tgt[58] = 0x30; w->tgt[59] = 0x20; w->tgt[63] = 0x5C;
}

static void wrun(struct wt *w, struct wout *o)
{
	struct bus *b = g_bus;

	bus_init(b);
	b->fine = 1;
	b->e.present = !w->absent;
	memcpy(b->e.mem[0], w->old, 256);
	b->e.ptr = 0x37;
	b->e.cycle_us = w->cycle;
	b->e.cut_after = w->cut_after;
	b->e.wp_stuck = w->wp_stuck;
	b->e.wp_dead = w->wp_dead;
	b->e.wp_naks = w->wp_naks;
	b->e.wp = !w->wp_dead;
	b->wp_cmd = 1;
	b->fail_lower = w->fail_lower;
	b->fail_raise = w->fail_raise;
	b->nodrive = w->nodrive;
	b->stuck = w->stuck;
	b->foreign = w->foreign;
	if (w->busy)
		b->poll_until = 100000000;
	b->away_look = w->away_look;
	b->away_hlook = w->away_hlook;
	b->away_set = w->away_set;
	b->away_len = w->away_len;
	b->r2_in_gap = w->r2_in_gap;
	b->intended_off = -1;
	b->cal = w->cal;
	if (w->r2_on || w->r2_in_gap) {
		struct r2 *r = &b->r2;

		r->armed = !w->r2_in_gap;
		r->start_at = w->r2_at;
		r->honour = w->honour;
		r->blind = w->blind;
		r->curaddr = w->curaddr;
		r->lo = w->fast ? 2 : 5;	/* 400 kHz: t_LOW >= 1.3 us, t_HIGH >= 0.6 us, in whole us; 100 kHz: 5 / 5 */
		r->hi = w->fast ? 1 : 5;
		r->tbuf = w->fast ? 2 : 5;	/* bus-free time: 1.3 / 4.7 us */
		r->addr = w->addr;
		r->off = 56;
		r->nread = 4;
		r2_build(r);
	}
	memset(o, 0, sizeof *o);
	g_wt = w;
	g_limit = g_t + 4000000;
	g_jmp_on = 1;
	if (setjmp(g_jmp)) {
		wviol(b, "the routine did not return within 4 s of bus time");
		o->res.code = -1;
	} else {
		hp_chip_write(b, w->old, w->tgt, w->allow, &o->res);
	}
	g_jmp_on = 0;
	o->t_ret = g_t;
	/* (vi) at return */
	if (!w->fail_raise && (b->wp_cmd != 1 || (!b->e.wp && !w->wp_dead)))
		wviol(b, "(vi) write protection not on at return");
	if (b->wp1 != o->res.lost + o->res.away + 1)
		wviol(b, "(vi) write protection not raised exactly once per loss and once on return");
	/* (iii) */
	if (o->res.ok && memcmp(b->e.mem[0], w->tgt, 256))
		wviol(b, "(iii) the result says ok but the chip does not hold the target");
	if ((o->res.code == HP_W_SAME || o->res.code == HP_W_MASK || o->res.code == HP_W_TOO_MANY) && (b->our_lows || b->wp0))
		wviol(b, "(iii) a refusal with bus traffic or the protection lowered");
	if (o->res.read_ok && memcmp(o->res.chip, b->e.mem[0], 256))
		wviol(b, "(iii) the bytes read back are not the chip's");
	if (o->res.code == HP_W_OK && !o->res.read_ok)
		wviol(b, "(iii) ok without a read-back");
	/* let the second master end its transfer: a STOP of its own after our return is judged too */
	for (int k = 0; k < 20000 && b->r2.armed && !b->r2.done; k++) {
		g_t++;
		bus_time(b);
	}
	/* (i), (ii) at the end — not after a power cut, which leaves a torn page by definition */
	for (int i = 0; i < 256 && !w->cut_after; i++) {
		if (b->e.mem[0][i] != w->old[i] && b->e.mem[0][i] != w->tgt[i])
			wviol(b, "(i) a cell holds neither its old nor its target value");
		if (!allowed(w, i) && b->e.mem[0][i] != w->old[i])
			wviol(b, "(ii) a cell outside the allowed bytes changed");
	}
	o->stop_masks = b->stop_masks;
	o->stop_mask_max = b->stop_mask_max;
	/* (v) */
	o->r2_completed = b->r2.completed;
	o->r2_bad = b->r2.bad;
	o->r2_strict = b->r2.honour && !b->r2.blind;
	if (o->r2_bad && o->r2_strict)
		wviol(b, "(v) the second master (careful, honouring stretching) read bytes the chip did not hold");
	o->viol = b->viol;
	o->aways = b->aways;
	o->aways_high = b->aways_high;
	o->garbage = b->garbage;
	o->foreign_stores = b->foreign_stores;
	o->our_lows = b->our_lows;
	memcpy(o->why, b->why, sizeof o->why);
	g_wt = NULL;
}

static void wcheck(const char *name, int ok, const struct wout *o)
{
	const struct hp_w_result *r = &o->res;

	ok = ok && !o->viol;
	printf("%-44s %s  %-14s pages %u polls %u retries %u lost %u away %u rd_lost %u bad_page %d read_ok %u  \"%s\"%s%s\n",
	       name, ok ? "PASS" : "FAIL", r->code >= 0 && r->code < HP_W_NCODES ? (const char *[]){ "ok", "same", "mask", "too_many",
	       "wp_off", "absent", "not_ready", "data_nak", "lost", "busy", "stuck", "nodrive", "unchanged", "verify", "unread",
	       "wp_on" }[r->code] : "?", r->pages, r->polls, r->retries, r->lost, r->away, r->rd_lost, r->bad_page, r->read_ok,
	       hp_w_reason(r->code), o->viol ? "  VIOLATION: " : "", o->viol ? o->why : "");
	if (!ok)
		fails++;
}

static int g_full, g_verbose;

/* one sweep's tally */
struct tally {
	long runs, viol, notok, lossy, injected, inj_high, r2_done, r2_done_strict, r2_bad_strict, r2_bad_other, garbage_runs,
	     stop_masks;
	unsigned long stop_mask_max;
	char first_viol[400], first_notok[400];
	char verbose;
};

static void tally_add(struct tally *t, const struct wout *o, int want_ok, const char *where)
{
	t->runs++;
	if (o->res.lost || o->res.away)
		t->lossy++;
	if (o->aways)
		t->injected++;
	if (o->aways_high)
		t->inj_high++;
	if (o->r2_completed) {
		t->r2_done++;
		t->r2_done_strict += o->r2_strict;
		if (o->r2_bad)
			(*(o->r2_strict ? &t->r2_bad_strict : &t->r2_bad_other))++;
	}
	if (o->garbage)
		t->garbage_runs++;
	if (o->stop_mask_max > t->stop_mask_max)
		t->stop_mask_max = o->stop_mask_max;
	t->stop_masks += o->stop_masks;
	if (o->viol) {
		t->viol++;
		if (!t->first_viol[0])
			snprintf(t->first_viol, sizeof t->first_viol, "%s: %s", where, o->why);
		if (t->verbose)
			printf("      viol %s: %s\n", where, o->why);
	} else if (want_ok && !o->res.ok) {
		t->notok++;
		if (!t->first_notok[0])
			snprintf(t->first_notok, sizeof t->first_notok, "%s: \"%s\" (lost %u away %u)", where,
				 hp_w_reason(o->res.code), o->res.lost, o->res.away);
		if (t->verbose)
			printf("      notok %s: %s\n", where, hp_w_reason(o->res.code));
	}
}

static void tally_print(const char *name, const struct tally *t)
{
	int ok = !t->viol && !t->notok && t->runs > 0;

	printf("%-44s %s  runs %ld  with a loss %ld  injected %ld (in our high phase %ld)  2nd master's reads finished %ld "
	       "(careful+honouring %ld), wrong: careful %ld / other %ld  wrong stores %ld  "
	       "STOP masks %ld (longest %lu us)  violations %ld  not ok %ld\n", name, ok ? "PASS" : "FAIL", t->runs, t->lossy,
	       t->injected, t->inj_high, t->r2_done, t->r2_done_strict, t->r2_bad_strict, t->r2_bad_other, t->garbage_runs,
	       t->stop_masks, t->stop_mask_max, t->viol, t->notok);
	if (t->first_viol[0])
		printf("    first violation: %s\n", t->first_viol);
	if (t->first_notok[0])
		printf("    first not ok: %s\n", t->first_notok);
	if (!ok)
		fails++;
}

/* the second master's variants: honour x careful/blind x 0x50/0x51 x 100/400 kHz */
static void r2_variant(struct wt *w, int v)
{
	w->honour = v & 1;
	w->blind = (v >> 1) & 1;
	w->addr = (v >> 2) & 1 ? 0x51 : 0x50;
	w->fast = (v >> 3) & 1;
	w->curaddr = (v >> 4) & 1;	/* 16-31: the current-address read */
}

static void r2_vname(char *s, size_t n, int v)
{
	snprintf(s, n, "%s,%s,0x%02x,%s%s", v & 1 ? "honours" : "ignores", (v >> 1) & 1 ? "blind" : "careful",
		 (v >> 2) & 1 ? 0x51 : 0x50, (v >> 3) & 1 ? "400k" : "100k", (v >> 4) & 1 ? ",current-address" : "");
}

static void write_cases(void)
{
	static struct wt w;
	static struct wout o;

	/* ---- the plain cases ---- */
	wt_base(&w);
	w.tgt[40] ^= 0x5A;
	wrun(&w, &o);
	wcheck("write: one byte", o.res.code == HP_W_OK && o.res.pages == 1 && !o.res.retries && o.res.bad_page == -1, &o);

	wt_base(&w);
	w.allow[31] |= 0x80;
	w.tgt[255] ^= 0xFF;
	wrun(&w, &o);
	wcheck("write: the last page (byte 255)", o.res.code == HP_W_OK && o.res.pages == 1, &o);

	wt_page7(&w);
	wrun(&w, &o);
	wcheck("write: revision + checksum, one page", o.res.code == HP_W_OK && o.res.pages == 1, &o);

	{
		static const long cyc[3] = { 0, 3000, 5000 };

		for (int k = 0; k < 3; k++) {
			char name[64];

			wt_base(&w);
			w.cycle = cyc[k];
			for (int i = 0; i < 256; i++)
				if (allowed(&w, i))
					w.tgt[i] = (unsigned char)~w.old[i];
			wrun(&w, &o);
			snprintf(name, sizeof name, "write: 10 pages, write cycle %ld ms", cyc[k] / 1000);
			wcheck(name, o.res.code == HP_W_OK && o.res.pages == 10 &&
			       (k ? o.res.polls > 10 : o.res.polls == 10), &o);
		}
	}

	wt_base(&w);
	memset(w.allow, 0xFF, 32);
	for (int p = 0; p < 11; p++)
		w.tgt[p * 8 + 3] ^= 0x10;
	wrun(&w, &o);
	wcheck("write: 11 pages (refused)", o.res.code == HP_W_TOO_MANY && !o.our_lows, &o);

	wt_base(&w);
	w.tgt[36] ^= 0x01;
	w.tgt[40] ^= 0x01;
	wrun(&w, &o);
	wcheck("write: a byte outside the mask (refused)", o.res.code == HP_W_MASK && o.res.bad_page == 4 && !o.our_lows, &o);

	wt_base(&w);
	wrun(&w, &o);
	wcheck("write: target equals old (nothing to do)", o.res.code == HP_W_SAME && o.res.ok && !o.our_lows, &o);

	wt_page7(&w);
	w.absent = 1;
	wrun(&w, &o);
	wcheck("write: chip absent", o.res.code == HP_W_ABSENT && o.res.bad_page == 7 && !o.res.read_ok, &o);

	wt_page7(&w);
	w.cycle = -1;
	wrun(&w, &o);
	wcheck("write: chip never ready", o.res.code == HP_W_NOT_READY && o.res.bad_page == 7 && !o.res.pages, &o);

	wt_page7(&w);
	w.wp_stuck = 1;
	wrun(&w, &o);
	wcheck("write: protection left on (ACKs, stores none)", o.res.code == HP_W_UNCHANGED && o.res.read_ok &&
	       !memcmp(o.res.chip, w.old, 256), &o);

	wt_page7(&w);
	w.wp_stuck = 1;
	w.wp_naks = 1;
	wrun(&w, &o);
	wcheck("write: protection left on (data NAKed)", o.res.code == HP_W_DATA_NAK && o.res.bad_page == 7 && o.res.read_ok &&
	       o.res.lost == 1 && o.res.retries == 1 && !memcmp(o.res.chip, w.old, 256), &o);	/* the first NAK tried again once */

	wt_page7(&w);
	w.fail_lower = 1;
	wrun(&w, &o);
	wcheck("write: protection control does not release", o.res.code == HP_W_WP_OFF && !o.our_lows, &o);

	wt_page7(&w);
	w.fail_raise = 1;
	wrun(&w, &o);
	wcheck("write: protection control does not come back", o.res.code == HP_W_WP_ON && o.res.read_ok, &o);

	wt_page7(&w);
	w.foreign = 1;			/* the census's foreign master: wins bit 1 of our first address once */
	wrun(&w, &o);
	wcheck("write: another master wins once", o.res.code == HP_W_OK && o.res.lost == 1 && o.res.retries == 1, &o);

	wt_page7(&w);
	w.busy = 1;
	wrun(&w, &o);
	wcheck("write: bus never idle", o.res.code == HP_W_BUSY && !o.our_lows, &o);

	wt_page7(&w);
	w.stuck = 1;
	wrun(&w, &o);
	wcheck("write: clock held low", o.res.code == HP_W_STUCK, &o);

	wt_page7(&w);
	w.nodrive = 1;
	wrun(&w, &o);
	wcheck("write: our drive reaches nothing", o.res.code == HP_W_NODRIVE, &o);

	/* ---- the sweeps: a one-page write (page 7), the chip's cycle 3 ms ---- */
	if (fails && !g_full) {		/* the run has failed already (a census mutant, a plain case): the sweeps add nothing */
		printf("write sweeps skipped: %d failure(s) already (HP_FULL=1 runs them anyway)\n", fails);
		return;
	}
	{
		static unsigned long edges[4096];
		struct tally t;
		long n_look, n_hlook, n_set;
		int n_edges, stride;
		char where[160], vn[48];

		wt_page7(&w);			/* calibration: our clock edges and the eligible looks / drives, nothing injected */
		w.cal = 1;
		g_cal_n = 0;
		g_page_stop_t = 0;
		wrun(&w, &o);
		n_look = g_bus->look_n;
		n_hlook = g_bus->hlook_n;
		n_set = g_bus->set_n;
		n_edges = g_cal_n;
		memcpy(edges, g_cal_t, sizeof edges);
		wcheck("write: sweep calibration (nothing injected)", o.res.code == HP_W_OK && n_edges > 100 &&
		       o.stop_masks >= 2, &o);	/* the page's STOP and the poll's: the mask is exercised */
		printf("    calibration: %d clock edges of ours, %ld looks (%ld with our clock released), %ld drives in the page phase; "
		       "%ld STOP-site masks, the longest %lu us (bound %u)\n", n_edges, n_look, n_hlook, n_set, o.stop_masks,
		       o.stop_mask_max, WANT_STOP_MASK_US);
		if (getenv("HP_ONE")) {		/* one point, traced: "A,edge,d,variant" or "D,drive,len,variant" (variant -1 = alone) */
			char k;
			long n1, d1;
			int v1;

			if (sscanf(getenv("HP_ONE"), "%c,%ld,%ld,%d", &k, &n1, &d1, &v1) == 4) {
				wt_page7(&w);
				if (v1 >= 0)
					r2_variant(&w, v1);
				if (k == 'A') {
					w.r2_on = 1;
					w.r2_at = edges[n1] + (d1 ? 3 : 1);
				} else if (k == 'B' || k == 'C' || k == 'D') {
					*(k == 'B' ? &w.away_look : k == 'C' ? &w.away_hlook : &w.away_set) = n1;
					w.away_len = (unsigned long)d1;
					w.r2_in_gap = v1 >= 0;
				}
				g_trace = 1;
				wrun(&w, &o);
				g_trace = 0;
				wcheck("one point", o.res.ok, &o);
				exit(0);
			}
		}

		/* A: the second master started at every phase: just after each of our edges, and 3 us later */
		memset(&t, 0, sizeof t);
		t.verbose = g_verbose;
		stride = g_full ? 1 : 2;
		for (int e = 0; e < n_edges; e += stride)
			for (int d = 0; d < 2; d++)
				for (int v = 0; v < 16; v++) {
					wt_page7(&w);
					r2_variant(&w, v);
					w.r2_on = 1;
					w.r2_at = edges[e] + (d ? 3 : 1);
					wrun(&w, &o);
					r2_vname(vn, sizeof vn, v);
					snprintf(where, sizeof where, "edge %d +%dus, %s", e, d ? 3 : 1, vn);
					tally_add(&t, &o, 1, where);
				}
		tally_print("write sweep A: 2nd master at every phase", &t);

		/* B: our thread away at every look of the page phase, alone */
		memset(&t, 0, sizeof t);
		t.verbose = g_verbose;
		for (long n = 1; n <= n_look; n++) {
			static const unsigned long len[3] = { 16, 300, 3000 };

			for (int k = 0; k < 3; k++) {
				if (!g_full && k != 1 && n % 3)
					continue;
				wt_page7(&w);
				w.away_look = n;
				w.away_len = len[k];
				wrun(&w, &o);
				snprintf(where, sizeof where, "look %ld, away %lu us", n, len[k]);
				tally_add(&t, &o, 1, where);
			}
		}
		tally_print("write sweep B: away at every look, alone", &t);

		/* C: away at every look with our clock released, the second master starting 2 us into the gap */
		memset(&t, 0, sizeof t);
		t.verbose = g_verbose;
		stride = g_full ? 1 : 3;
		for (long n = 1; n <= n_hlook; n += stride)
			for (int k = 0; k < 3; k++)
				for (int v = 0; v < 16; v++) {
					static const unsigned long len[3] = { 14, 40, 400 };	/* 14: under the rule, not a loss */

					if (!g_full && k != (n / 3) % 3)
						continue;	/* thinned: one gap length per look, in turn */
					wt_page7(&w);
					r2_variant(&w, v);
					w.r2_in_gap = 1;
					w.away_hlook = n;
					w.away_len = len[k];
					wrun(&w, &o);
					r2_vname(vn, sizeof vn, v);
					snprintf(where, sizeof where, "high look %ld, away %lu us, %s", n, len[k], vn);
					tally_add(&t, &o, 1, where);
				}
		tally_print("write sweep C: away + 2nd master in the gap", &t);

		/* D: away between the last look and the edge (inside each drive), alone and with the second master in the gap */
		memset(&t, 0, sizeof t);
		t.verbose = g_verbose;
		for (long n = 1; n <= n_set; n++)
			for (int k = 0; k < 2; k++)
				for (int v = -1; v < 16; v++) {
					static const unsigned long len[2] = { 40, 400 };

					if (!g_full && (k != n % 2 || (v >= 0 && (v & 2) == 0 && (n + v) % 4)))
						continue;	/* thinned: one gap per drive in turn; careful masters at a quarter */
					wt_page7(&w);
					w.away_set = n;
					w.away_len = len[k];
					if (v >= 0) {
						r2_variant(&w, v);
						w.r2_in_gap = 1;
					}
					wrun(&w, &o);
					if (v >= 0)
						r2_vname(vn, sizeof vn, v);
					snprintf(where, sizeof where, "drive %ld, away %lu us, %s", n, len[k], v < 0 ? "alone" : vn);
					tally_add(&t, &o, 1, where);
				}
		tally_print("write sweep D: away inside a drive", &t);

		/* E: the readiness poll's own guarantee, on a board whose write protection never reaches the chip: the second master
		 * started at every phase AFTER our page's STOP (the polls) — the poll reads, so nothing it leaves open can be stored */
		memset(&t, 0, sizeof t);
		t.verbose = g_verbose;
		stride = g_full ? 1 : 2;
		for (int e = 0; e < n_edges; e += stride) {
			if (edges[e] <= g_page_stop_t)
				continue;
			for (int d = 0; d < 2; d++)
				for (int v = 0; v < 32; v++) {
					wt_page7(&w);
					w.wp_dead = 1;
					r2_variant(&w, v);
					w.r2_on = 1;
					w.r2_at = edges[e] + (d ? 3 : 1);
					wrun(&w, &o);
					r2_vname(vn, sizeof vn, v);
					snprintf(where, sizeof where, "poll edge %d +%dus, %s, protection dead", e, d ? 3 : 1, vn);
					tally_add(&t, &o, 1, where);
				}
		}
		tally_print("write sweep E: 2nd master in the polls, WP dead", &t);
	}
}

/*@ TASKS #893 piece 3 — the module's admission of a target (../sfp_chip_target.h, the file drv_sfp_i2c.c compiles): which images
 * the write side of /proc/driver/sfp_i2c/chip_a0 accepts before any bus traffic (CONTRACT.md §2, §3 "target", §6), that the mask
 * it hands hp_chip_write is exactly the design's B1 (allow_b1 above) or byte 255 alone, and — end to end on the simulated chip —
 * that a target it admits is written with that mask. */
#include "../sfp_chip_target.h"

static void ct_sums(unsigned char *t)
{
	t[63] = sfp_ct_sum(t, 0, 62);
	t[95] = sfp_ct_sum(t, 64, 94);
}

static void ct_check(const char *name, int ok, int v)
{
	printf("%-52s %s  verdict %d\n", name, ok ? "PASS" : "FAIL", v);
	if (!ok)
		fails++;
}

/*@ #893 CONTRACT §7 A — THE REPAIR CASE: a write cut inside a page's store leaves that page torn. In five of the ten pages a field
 * write touches, a byte outside the fields can then differ from the interrupted write's target (the journal's), and the copy's
 * checksum is wrong. The target must be admitted (REPAIR, allow = 16-95) against such a copy, refused as before against a copy
 * whose checksums are right, and refused when it reaches outside 16-95 or carries a wrong checksum itself. End to end: a write
 * cut after N pages with the cut page torn, then the same target written again, and the chip equals the target. */
static void allow_repair(unsigned char *a)
{
	memset(a, 0, 32);
	for (int i = 16; i <= 95; i++)
		a[i >> 3] |= (unsigned char)(1u << (i & 7));
}

static void repair_cases(const unsigned char *before)
{
	static const int torn_byte[5] = { 16, 36, 60, 64, 92 };	/* one outside the fields in each mixed page */
	static struct wt w;
	static struct wout o;
	unsigned char tgt[256], torn[256], t2[256], allow[32], rep[32];
	char name[96];
	int v, i, ok;

	allow_repair(rep);
	memcpy(tgt, before, 256);		/* the journal's target: every field changed, both sums right */
	for (i = 0; i < 256; i++)
		if (sfp_ct_field(i))
			tgt[i] = (unsigned char)~before[i];
	ct_sums(tgt);

	for (int k = 0; k < 5; k++) {
		memcpy(torn, tgt, 256);
		torn[torn_byte[k]] ^= 0x5A;	/* the chip after a cut inside that page's store */
		v = sfp_ct_admit(torn, tgt, allow);
		snprintf(name, sizeof name, "repair: page %d-%d torn at byte %d, admitted",
			 torn_byte[k] & ~7, (torn_byte[k] & ~7) + 7, torn_byte[k]);
		ct_check(name, v == SFP_CT_REPAIR && !memcmp(allow, rep, 32), v);

		ct_sums(torn);			/* the same bytes, but the copy's checksums right: the strict rule, as before */
		v = sfp_ct_admit(torn, tgt, allow);
		snprintf(name, sizeof name, "repair: byte %d, copy's sums right (refused)", torn_byte[k]);
		ct_check(name, v == SFP_CT_BAD_BYTE, v);
	}

	memcpy(torn, tgt, 256);
	torn[36] ^= 0x5A;
	memcpy(t2, tgt, 256);
	t2[15] ^= 0x01;				/* below 16 */
	ct_sums(t2);
	v = sfp_ct_admit(torn, t2, allow);
	ct_check("repair: target changes byte 15 (refused)", v == SFP_CT_BAD_BYTE, v);
	memcpy(t2, tgt, 256);
	t2[96] ^= 0x01;				/* above 95 */
	v = sfp_ct_admit(torn, t2, allow);
	ct_check("repair: target changes byte 96 (refused)", v == SFP_CT_BAD_BYTE, v);
	memcpy(t2, tgt, 256);
	t2[63] ^= 0x01;
	v = sfp_ct_admit(torn, t2, allow);
	ct_check("repair: target's CC_BASE wrong (refused)", v == SFP_CT_BAD_CC_BASE, v);
	memcpy(t2, tgt, 256);
	t2[95] ^= 0x01;
	v = sfp_ct_admit(torn, t2, allow);
	ct_check("repair: target's CC_EXT wrong (refused)", v == SFP_CT_BAD_CC_EXT, v);
	memcpy(t2, torn, 256);
	t2[255] ^= 0xFF;
	v = sfp_ct_admit(torn, t2, allow);
	ct_check("repair: byte 255 alone stays the test write", v == SFP_CT_TEST255 && allow[31] == 0x80, v);

	/* end to end: the write of every field (10 pages) cut during the store of its third page (32-39, holding byte 36) */
	wt_base(&w);
	memcpy(w.old, before, 256);
	memcpy(w.tgt, tgt, 256);
	allow_b1(w.allow);
	w.cut_after = 2;
	wrun(&w, &o);
	memcpy(torn, g_bus->e.mem[0], 256);
	i = torn[36] != before[36] && torn[36] != tgt[36];
	/*@ the case under test needs the cut chip's checksum wrong; a tear that keeps it right (1 in 256, CONTRACT §7 A: accepted,
	 * refused as target) is not this case — the tear pattern is chosen so that it is wrong, and checked */
	v = torn[63] != sfp_ct_sum(torn, 0, 62) || torn[95] != sfp_ct_sum(torn, 64, 94);
	ok = g_bus->e.cut && i && v && !o.res.ok && !o.res.read_ok && o.res.pages == 2;
	printf("%-52s %s  code %d pages %u read_ok %u byte 36 torn %d sum wrong %d\n", "repair: write cut in page 32-39",
	       ok ? "PASS" : "FAIL", o.res.code, o.res.pages, o.res.read_ok, i, v);
	if (!ok)
		fails++;
	/*@ the module then has no copy (§7 B); after a restart its census reads the torn chip */
	wt_base(&w);
	memcpy(w.old, torn, 256);
	memcpy(w.tgt, tgt, 256);
	v = sfp_ct_admit(w.old, w.tgt, w.allow);
	wrun(&w, &o);
	wcheck("repair: the same target again, chip == target", v == SFP_CT_REPAIR && o.res.code == HP_W_OK &&
	       !memcmp(g_bus->e.mem[0], tgt, 256), &o);
}

static void target_cases(void)
{
	static struct wt w;
	static struct wout o;
	static const unsigned char zero[32];
	unsigned char copy[256], t[256], bad[256], allow[32], b1[32], only255[32];
	int v, i;

	for (i = 0; i < 256; i++)
		copy[i] = (unsigned char)(0xA5 ^ i ^ (i >> 3));
	copy[0] = 0x03;
	copy[1] = 0x04;
	ct_sums(copy);
	allow_b1(b1);
	memset(only255, 0, sizeof only255);
	only255[31] = 0x80;

	memcpy(t, copy, 256);
	v = sfp_ct_admit(copy, t, allow);
	ct_check("target: equal to the copy", v == SFP_CT_SAME && !memcmp(allow, zero, 32), v);

	memcpy(t, copy, 256);
	memcpy(t + 20, "OEM             ", 16);
	ct_sums(t);
	v = sfp_ct_admit(copy, t, allow);
	ct_check("target: vendor name + both sums (mask = B1)", v == SFP_CT_FIELDS && !memcmp(allow, b1, 32), v);

	memcpy(t, copy, 256);
	for (i = 0; i < 256; i++)
		if (sfp_ct_field(i))
			t[i] = (unsigned char)~copy[i];
	ct_sums(t);
	v = sfp_ct_admit(copy, t, allow);
	ct_check("target: every field (10 pages)", v == SFP_CT_FIELDS && !memcmp(allow, b1, 32), v);

	memcpy(t, copy, 256);
	t[255] ^= 0xFF;
	v = sfp_ct_admit(copy, t, allow);
	ct_check("target: byte 255 alone (the test write)", v == SFP_CT_TEST255 && !memcmp(allow, only255, 32), v);

	memcpy(t, copy, 256);
	t[255] ^= 0xFF;
	t[40] ^= 0x01;
	ct_sums(t);
	v = sfp_ct_admit(copy, t, allow);
	ct_check("target: byte 255 with a field (refused)", v == SFP_CT_BAD_BYTE, v);

	{
		static const int outside[] = { 0, 1, 19, 36, 60, 61, 62, 64, 67, 92, 94, 96, 127, 128, 254 };

		for (unsigned k = 0; k < sizeof outside / sizeof outside[0]; k++) {
			char name[64];

			memcpy(t, copy, 256);
			t[outside[k]] ^= 0x01;
			ct_sums(t);
			v = sfp_ct_admit(copy, t, allow);
			snprintf(name, sizeof name, "target: byte %d changed (refused)", outside[k]);
			ct_check(name, v == SFP_CT_BAD_BYTE, v);
		}
	}

	memcpy(t, copy, 256);
	t[40] ^= 0x01;			/* part number, CC_BASE not recomputed */
	v = sfp_ct_admit(copy, t, allow);
	ct_check("target: CC_BASE wrong (refused)", v == SFP_CT_BAD_CC_BASE, v);

	memcpy(t, copy, 256);
	t[70] ^= 0x01;			/* serial, CC_EXT not recomputed */
	v = sfp_ct_admit(copy, t, allow);
	ct_check("target: CC_EXT wrong (refused)", v == SFP_CT_BAD_CC_EXT, v);

	memcpy(bad, copy, 256);		/* a chip whose CC_EXT is wrong: the target that corrects it alone is admitted */
	bad[95] ^= 0x33;
	v = sfp_ct_admit(bad, copy, allow);
	ct_check("target: corrects a wrong CC_EXT", v == SFP_CT_REPAIR, v);	/*@ §7 A: a copy with a wrong sum = the repair rule */
	v = sfp_ct_admit(bad, bad, allow);
	ct_check("target: equal to a copy with a wrong sum", v == SFP_CT_SAME, v);

	ct_check("copy: 03 04 holds a module's data", sfp_ct_copy_valid(copy), 0);
	memset(t, 0xFF, 256);
	ct_check("copy: blank (FF) is not written", !sfp_ct_copy_valid(t), 0);
	memset(t, 0x00, 256);
	ct_check("copy: zeros are not written", !sfp_ct_copy_valid(t), 0);

	/* end to end on the simulated chip: what the admission returns is what the routine is given */
	wt_base(&w);
	memcpy(w.old, copy, 256);
	memcpy(w.tgt, copy, 256);
	memcpy(w.tgt + 40, "MA5671A         ", 16);
	ct_sums(w.tgt);
	v = sfp_ct_admit(w.old, w.tgt, w.allow);
	wrun(&w, &o);
	wcheck("target: admitted fields written", v == SFP_CT_FIELDS && o.res.code == HP_W_OK, &o);

	wt_base(&w);
	memcpy(w.old, copy, 256);
	memcpy(w.tgt, copy, 256);
	w.tgt[255] ^= 0xFF;
	v = sfp_ct_admit(w.old, w.tgt, w.allow);
	wrun(&w, &o);
	wcheck("target: the test write written", v == SFP_CT_TEST255 && o.res.code == HP_W_OK && o.res.pages == 1, &o);

	repair_cases(copy);
}

int main(void)
{
	struct bus b;
	struct hp_result r;

	g_bus = &b;

	bus_init(&b);					/* the MA5671A: nothing but our (not yet started) engine */
	hp_probe(&b, &r);
	check("no device", r.verdict[0] == HP_FREE && r.verdict[1] == HP_FREE && r.tries == HP_NEED_NAK && !r.a0_read, &r, &b);

	bus_init(&b);					/* the G-010S-P class: an SFF A0h chip, 2 Kbit at 0x50 */
	b.e.present = 1;
	fill_sff(&b.e);
	hp_probe(&b, &r);
	check("24C02 at 0x50", r.verdict[0] == HP_OCCUPIED && r.verdict[1] == HP_FREE && a0_is_chip(&r, &b) &&
	      !b.e.programmed, &r, &b);

	bus_init(&b);					/* a 2 KiB part: 0x50..0x57 */
	b.e.present = 1;
	b.e.hi = 0x57;
	fill_sff(&b.e);
	hp_probe(&b, &r);
	check("24C16 at 0x50-0x57", r.verdict[0] == HP_OCCUPIED && r.verdict[1] == HP_OCCUPIED && a0_is_chip(&r, &b) &&
	      !b.e.programmed, &r, &b);

	bus_init(&b);					/* the chip in its write cycle at the first two tries */
	b.e.present = 1;
	b.e.nak_first = 2;
	fill_sff(&b.e);
	hp_probe(&b, &r);
	check("24C02, two NAKs first (write cycle)", r.verdict[0] == HP_OCCUPIED && a0_is_chip(&r, &b) && !b.e.programmed,
	      &r, &b);

	bus_init(&b);					/* one ACK, then nothing: never "free", never "occupied" */
	b.e.present = 1;
	b.e.ack_budget = 1;
	hp_probe(&b, &r);
	check("one ACK then silence (a glitch)", r.verdict[0] == HP_UNKNOWN && r.verdict[1] == HP_FREE && !r.a0_read,
	      &r, &b);

	bus_init(&b);					/* another master wins bit 1 of our first address once */
	b.foreign = 1;
	b.e.present = 1;
	fill_sff(&b.e);
	hp_probe(&b, &r);
	check("arbitration lost once", r.verdict[0] == HP_OCCUPIED && r.verdict[1] == HP_FREE && r.lost == 1 &&
	      a0_is_chip(&r, &b) && !b.e.programmed, &r, &b);

	bus_init(&b);					/* C1: another master's clock pulls SCL low inside our high time */
	b.foreign = 2;
	b.e.present = 1;
	fill_sff(&b.e);
	hp_probe(&b, &r);
	check("another master's clock (C1)", r.lost == 1 && r.verdict[0] == HP_OCCUPIED && !b.e.programmed,
	      &r, &b);

	bus_init(&b);					/* a host clocking without pause for 300 ms */
	b.poll_until = 300000;
	hp_probe(&b, &r);
	check("busy host, then idle", r.verdict[0] == HP_FREE && r.verdict[1] == HP_FREE && r.busy >= 1, &r, &b);

	bus_init(&b);					/* a host clocking for longer than every try */
	b.poll_until = 100000000;
	hp_probe(&b, &r);
	check("bus never idle", r.verdict[0] == HP_UNKNOWN && r.verdict[1] == HP_UNKNOWN && r.busy == HP_TRIES, &r, &b);

	b.stuck = 1;					/* SCL held low from our START on */
	{
		int st = b.stuck;

		bus_init(&b);
		b.stuck = st;
	}
	hp_probe(&b, &r);
	check("clock held low", r.verdict[0] == HP_UNKNOWN && r.verdict[1] == HP_UNKNOWN && r.stuck, &r, &b);

	/*@ W1307 F-C1 (the auditor's P8): our drive reaches nothing — a chip on the wires the census cannot address. Before the
	 * control the census read every question as a NAK: "free / free", the chip-less record, and our A0h went on top of the chip */
	bus_init(&b);
	b.nodrive = 1;
	b.e.present = 1;
	fill_sff(&b.e);
	hp_probe(&b, &r);
	check("our drive reaches nothing (P8)", r.nodrive && r.verdict[0] == HP_UNKNOWN && r.verdict[1] == HP_UNKNOWN &&
	      !r.naks[0] && !r.naks[1] && !r.a0_read, &r, &b);

	bus_init(&b);					/* the same with nothing on the wires: still not measured, never "free" */
	b.nodrive = 1;
	hp_probe(&b, &r);
	check("our drive reaches nothing, no chip", r.nodrive && r.verdict[0] == HP_UNKNOWN && r.verdict[1] == HP_UNKNOWN,
	      &r, &b);

	bus_init(&b);					/* SCL alone not ours: the chip sees STARTs and STOPs, never a clock */
	b.nodrive = 3;
	b.e.present = 1;
	fill_sff(&b.e);
	hp_probe(&b, &r);
	check("our SCL drive reaches nothing", r.nodrive && r.verdict[0] == HP_UNKNOWN && r.verdict[1] == HP_UNKNOWN &&
	      !r.a0_read, &r, &b);

	bus_init(&b);					/* SDA alone not ours: clocks without a START — every question a NAK */
	b.nodrive = 4;
	b.e.present = 1;
	fill_sff(&b.e);
	hp_probe(&b, &r);
	check("our SDA drive reaches nothing", r.nodrive && r.verdict[0] == HP_UNKNOWN && r.verdict[1] == HP_UNKNOWN &&
	      !r.a0_read, &r, &b);

	bus_init(&b);					/* gpio_direction_output refuses */
	b.nodrive = 2;
	b.e.present = 1;
	fill_sff(&b.e);
	hp_probe(&b, &r);
	check("the direction call refused", r.nodrive && r.verdict[0] == HP_UNKNOWN && r.verdict[1] == HP_UNKNOWN &&
	      !r.a0_read, &r, &b);

	g_full = getenv("HP_FULL") && *getenv("HP_FULL") == '1';	/*@ #893: the write half */
	g_verbose = getenv("HP_VERBOSE") && *getenv("HP_VERBOSE") == '1';
	write_cases();
	target_cases();		/*@ #893 piece 3: the module's admission (sfp_chip_target.h) */

	printf("%s: %d failure(s)\n", fails ? "FAIL" : "PASS", fails);
	return fails ? 1 : 0;
}
