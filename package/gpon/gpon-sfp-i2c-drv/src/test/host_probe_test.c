// SPDX-License-Identifier: GPL-2.0
/*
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
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* W1298 §8 S1: the census invariants' own bounds — the test's, never the header's (a constant changed there must fail here) */
#define WANT_IDLE_US	1000u	/* both lines high at least this long before a transaction's START */
#define WANT_CONFIRM_US	20u	/* interrupts off at least this long before it (two bit times at 100 kHz) */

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

enum { E_IDLE, E_RX, E_ACKOUT, E_TX, E_ACKIN, E_IGNORE };

struct eeprom {
	int present, lo, hi;		/* answers lo..hi */
	int nak_first;			/* NAKs its first n matching address bytes (a write cycle) */
	int ack_budget;			/* > 0: ACKs this many matching address bytes, then never again (a glitch); 0 = unlimited */
	unsigned char mem[8][256];
	int st, role, bit, a7, rw, ptr, ndata, programmed;
	unsigned char sh, txb;
	int drive;			/* 1 = pulling SDA low */
};

struct bus {
	int m_sda, m_scl;		/* the probe's drive: 1 released */
	int sda, scl;			/* line levels */
	struct eeprom e;
	int foreign;			/* 1: contend once (drives SDA low in bit 1 after the first START); 2: a master with its own
					   clock — it pulls SCL low 1 us into our first high phase, for 20 us (W1298 C1) */
	unsigned long fclk_from, fclk_to;
	int f_state, f_drive;
	unsigned long f_rel;		/* when the foreign master's own transfer has ended (it then releases SDA) */
	int poll_until;			/* a host toggling SCL until this time (us) */
	int stuck;			/* 1: SCL held low from the first START on; 2: held low always */
	int nodrive;			/* W1307 F-C1: 1 = our drive never reaches the wires (a pad not muxed to the GPIO): the lines
					   follow the other devices only; 2 = the direction call refuses (gpiolib's error); 3 = SCL's
					   drive alone reaches nothing (SDA's does: STARTs and STOPs, never a clock); 4 = SDA's alone
					   (clocks, never a START: a chip ignores them and every question reads as a NAK) */
	int stuck_on;
	/* W1298 §8 S1: the census's own invariants, checked on every run */
	int irq_off;			/* interrupts off (nesting depth) */
	unsigned long irq_since;	/* when they went off */
	unsigned long idle_since;	/* both lines high since */
	int in_txn;			/* between a START and a STOP */
	int viol;			/* invariant violations (each said once on stderr) */
};

static void viol(struct bus *b, const char *what)
{
	if (!b->viol++)
		fprintf(stderr, "  census invariant broken at %lu us: %s\n", g_t, what);
}

static unsigned long hp_sim_now(struct bus *b) { g_t++; bus_time(b); return g_t; }
static int hp_sim_set(struct bus *b, int line, int rel)
{
	if (b->nodrive == 2 && !rel)
		return -22;			/* gpio_direction_output refused */
	if (b->nodrive == 1 || (b->nodrive == 3 && line) || (b->nodrive == 4 && !line))
		rel = 1;			/* the pad is not ours: whatever we set, nothing reaches the wire */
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
	g_t += us;
	bus_time(b);
}
static void hp_sim_irq(struct bus *b, int off)
{
	if (off) {
		if (b->irq_off++)
			viol(b, "interrupts switched off twice");
		b->irq_since = g_t;
	} else if (b->irq_off-- != 1) {
		viol(b, "interrupts switched on while on");
		b->irq_off = 0;
	}
}

#include "../sfp_host_probe.h"

static void ee_drive(struct eeprom *e, int low) { e->drive = low; }

static void ee_start(struct eeprom *e) { e->st = E_RX; e->role = 0; e->bit = 0; e->sh = 0; ee_drive(e, 0); }
static void ee_stop(struct eeprom *e)
{
	if (e->st != E_IGNORE && e->rw == 0 && e->ndata > 0)
		e->programmed++;	/* a write cycle: never wanted from the probe */
	e->st = E_IDLE;
	e->ndata = 0;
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
			if (e->nak_first > 0) { e->nak_first--; e->st = E_IGNORE; break; }
			if (e->ack_budget < 0) { e->st = E_IGNORE; break; }
			if (e->ack_budget > 0 && --e->ack_budget == 0) e->ack_budget = -1;
		} else if (e->role == 1) {
			e->ptr = e->sh;
		} else {
			e->ndata++;	/* data byte: latched into the page buffer, programmed at STOP */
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
	*sda = b->m_sda && !b->e.drive && !b->f_drive;
	*scl = b->m_scl && !b->stuck_on && !(b->poll_until && (int)g_t < b->poll_until && (g_t / 5) % 2) &&
	       !(g_t >= b->fclk_from && g_t < b->fclk_to);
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
		if (sda && scl && !(psda && pscl))
			b->idle_since = g_t;		/* both high from now */
		if (pscl && scl && psda && !sda) {		/* START */
			if (!b->m_sda && !b->in_txn) {		/* ours, opening a transaction (S1) */
				if (!b->irq_off)
					viol(b, "a START with interrupts on");
				else if (g_t - b->irq_since < WANT_CONFIRM_US)
					viol(b, "a START less than WANT_CONFIRM_US after interrupts went off");
				if (g_t - b->idle_since < WANT_IDLE_US + WANT_CONFIRM_US)
					viol(b, "a START without its own idle wait (both lines high WANT_IDLE_US + WANT_CONFIRM_US)");
			}
			b->in_txn = 1;
			ee_start(&b->e);
			if (b->foreign && b->f_state == 0)
				b->f_state = b->foreign == 2 ? 10 : 1;
			if (b->stuck == 1)
				b->stuck_on = 1;
		} else if (pscl && scl && !psda && sda) {	/* STOP */
			b->in_txn = 0;
			ee_stop(&b->e);
		} else if (!pscl && scl) {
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

static void bus_time(struct bus *b)
{
	if (b->f_state == 2 && g_t > b->f_rel) {	/* the winner ends its transfer (its STOP is not modelled: SDA released) */
		b->f_drive = 0;
		b->f_state = 3;
	}
	bus_eval(b);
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

	/* W1307 F-C1 (the auditor's P8): our drive reaches nothing — a chip on the wires the census cannot address. Before the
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

	printf("%s: %d failure(s)\n", fails ? "FAIL" : "PASS", fails);
	return fails ? 1 : 0;
}
