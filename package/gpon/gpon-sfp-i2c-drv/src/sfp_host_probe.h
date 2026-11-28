/* SPDX-License-Identifier: GPL-2.0 */
/*
 * sfp_host_probe.h — W1291 (#FAITHFUL-DEVIATION(sfp_i2c host census), DEVIATIONS §G "SFP-TC-SHARE"): does any OTHER device
 * answer 0x50 (A0h) or 0x51 (A2h) on the HOST's I2C bus (GPIO 39/40, the SFP edge's SDA/SCL)? Asked once, in mod_sfp_i2c's
 * init, BEFORE the EEPROM engine exists — so nothing of ours can answer — and, where 0x50 answers, that device's A0h bytes 0-255
 * read (what the router gets from it). Per address the verdict is
 *   free      HP_NEED_NAK clean NAKs, each on an idle bus, and no ACK ever: nobody else is there (clear evidence: a wrong
 *             "free" puts our answer on top of a chip, so one NAK is never enough)
 *   occupied  HP_NEED_ACK ACKs (repeated evidence: a single ACK may be a glitch, and a wrong "occupied" on a chip-less board leaves
 *             the router without the module's identity)
 *   unknown   neither, within HP_TRIES tries — the bus never idle (no router powering the pull-ups, or a busy one), arbitration
 *             lost, a held clock, or mixed answers. userland then sets the bank to LISTEN (sfp_i2c_tc.h): it decides on the
 *             router's own address byte, never blind.
 * The G-010S-P's chip is on these wires and NOT on the module's i2c-0 (GPIO 37/38): a programmer's A0h read of a G-010S-P under
 * r682 is the wired-AND of that chip and our built-in default A0h, all 128 bytes (W1291 §1).
 *
 * READ-ONLY by construction and multi-master polite (I2C-bus specification UM10204 §3.1.4, §3.1.8):
 *   · starts only after both lines have been high for HP_IDLE_US without a break (a host mid-transfer never leaves SCL and
 *     SDA high that long: its high phases are microseconds);
 *   · every bit this master sends as 1 (SDA released) is read back while SCL is high: low = another master owns the bus
 *     (arbitration lost) — both lines are released at once, no further clock, and the try is not counted;
 *   · the census: address+R, one byte, NACK, STOP (no write phase at all);
 *   · the A0h read: eight random reads of 32 bytes (address+W, the offset, repeated START, address+R, 32 bytes, NACK) — the
 *     offset write only sets the chip's address pointer: a 24Cxx programs nothing unless a DATA byte follows and a STOP ends it;
 *   · SCL released and not high within HP_STRETCH_US = a device holding the clock: the census stops, every verdict left unknown.
 * Nothing else: no data byte is ever written.
 * W1307 F-C1 — THE POSITIVE CONTROL: "nobody answered" is evidence only if our own drive reached the wires. A refused direction
 * call or a pad that is not the GPIO's would make every question read as a NAK — "free / free", the chip-less record, on a board
 * whose chip then gets our answer on top of it. So every transaction proves its own drive: our START is read back AT THE PAD —
 * SDA low with SCL high, then SCL low (nothing but us can pull a line high, so a line read high while we drive it low is a drive
 * that did not arrive, whatever the cause: a refused call, a pad that is not ours; a line read low is no proof — another device
 * may hold it — and a device holding SCL is the stretch check's). A failed control stops
 * the census with every verdict unknown and `nodrive` set: not measured.
 *
 * The algorithm is shared, byte for byte, by the module (drv_sfp_i2c.c SECTION 5d, GPIO ops) and its host test
 * (test/host_probe_test.c: a simulated wired-AND bus with a 24C02, a 24C16, a foreign master, a busy host, a held clock, a chip
 * in its write cycle and a glitch). The includer defines, before including this file:
 *   HP_SDA(c, rel)  HP_SCL(c, rel)   release (rel 1) or drive low (rel 0) the line
 *   HP_GET_SDA(c)   HP_GET_SCL(c)    the line AT THE PAD (nonzero = high), also while we drive it (F-C1: the module reads
 *                                    GPIO1's IN register, as the engine does — gpiolib answers an output's latch)
 *   HP_DELAY(c, us) HP_NOW(c)        wait (≥ 1000 us may sleep); a microsecond clock (unsigned long, wraps)
 *   HP_IRQ_OFF(c)   HP_IRQ_ON(c)     interrupts off / back on: from the idle wait's confirmation to our START's SCL low (W1298
 *                                    C2, §8 S1: one piece — nothing may come between the bus seen idle and our START)
 * W1298 C1: a bit is judged the moment SCL reads high (our released 1 read low = another master), and SCL falling before our high
 * time ends is another master's clock: both lose arbitration at once, as UM10204 §3.1.8 has it.
 * W1298 C3: while the bus is not idle (a busy router, or no pull-ups at all) the idle wait looks once a millisecond and sleeps in
 * between; only an idle bus is followed look by look.
 * W1298 §8 S1: EVERY transaction (each census question, each of the eight 32-byte reads) begins with its own idle wait (hp_begin):
 * both lines high for HP_IDLE_US with interrupts on (asleep while the bus is busy), then HP_CONFIRM_US more looked at with
 * interrupts OFF, and our START at once from there — interrupts back on only once SCL is low. A transfer that began during the
 * interrupts-on part shows a low within the confirmation (any clock of 20 kHz or more); one slower than that is not seen (INFERENCE:
 * no SFP host clocks that slowly).
 * C4 / C5 (INFERENCE, DEVIATIONS SFP-TC-SHARE): an occupied 0x50 is read in eight 32-byte random reads, ~40 ms; on a host whose
 * cages share SCL the census clocks that shared wire and cannot see the other cages' SDA — the idle wait is its only protection
 * there.
 */
#ifndef SFP_HOST_PROBE_H
#define SFP_HOST_PROBE_H

#define HP_IDLE_US	1000u	/* both lines high this long before a START (interrupts on) */
#define HP_CONFIRM_US	50u	/* ... then this long more with interrupts off, and the START at once */
#define HP_IDLE_MAX_US	200000u	/* give up waiting for an idle bus after this (one try) */
#define HP_GAP_US	10000u	/* between tries */
#define HP_TRIES	8	/* census tries at most */
#define HP_NEED_NAK	3	/* clean NAKs for "free" */
#define HP_NEED_ACK	2	/* ACKs for "occupied" */
#define HP_A0_TRIES	3	/* attempts at reading an occupied 0x50's bytes 0-255 */
#define HP_HALF_US	5u	/* half an SCL period: ~100 kHz at most */
#define HP_STRETCH_US	1000u

enum hp_verdict { HP_UNKNOWN = 0, HP_FREE, HP_OCCUPIED };

struct hp_result {
	int ran;			/* the census ran (the module sets it) */
	unsigned char verdict[2];	/* enum hp_verdict, [0] = 0x50, [1] = 0x51 */
	unsigned char acks[2], naks[2];	/* the answers counted */
	unsigned char tries;		/* census tries used */
	unsigned char lost;		/* tries that lost arbitration */
	unsigned char busy;		/* tries that found no idle bus */
	unsigned char stuck;		/* a device held SCL: the census stopped */
	unsigned char nodrive;		/* W1307 F-C1: our own drive did not reach the wires — not measured */
	unsigned char a0_read;		/* 1: a0[] holds the device at 0x50's bytes 0-255 */
	unsigned char a0[256];
};

enum { HP_OK = 0, HP_E_LOST = -1, HP_E_STUCK = -2, HP_E_BUSY = -3, HP_E_NODRIVE = -4 };

static inline const char *hp_verdict_name(int v)
{
	return v == HP_FREE ? "free" : v == HP_OCCUPIED ? "occupied" : "unknown";
}

/* one clock with our SDA already set: SCL released and seen high, SDA judged AT ONCE (bit_rel: we released it, so low = another
 * master), then held high HP_HALF_US — SCL falling early is another master's clock. *sda_out = SDA as first seen high. */
static int hp_clock(void *c, int bit_rel, int *sda_out)
{
	unsigned long t0 = HP_NOW(c);
	int sd;

	HP_SCL(c, 1);
	while (!HP_GET_SCL(c))
		if (HP_NOW(c) - t0 > HP_STRETCH_US)
			return HP_E_STUCK;
	sd = !!HP_GET_SDA(c);
	if (bit_rel && !sd)
		return HP_E_LOST;
	t0 = HP_NOW(c);
	while (HP_NOW(c) - t0 < HP_HALF_US) {
		if (!HP_GET_SCL(c))
			return HP_E_LOST;
		if (bit_rel && !HP_GET_SDA(c))
			return HP_E_LOST;
	}
	if (sda_out)
		*sda_out = sd;
	return HP_OK;
}

static int hp_scl_high(void *c)
{
	unsigned long t0 = HP_NOW(c);

	HP_SCL(c, 1);
	while (!HP_GET_SCL(c))
		if (HP_NOW(c) - t0 > HP_STRETCH_US)
			return HP_E_STUCK;
	HP_DELAY(c, HP_HALF_US);
	return HP_OK;
}

static void hp_release(void *c)
{
	HP_SDA(c, 1);
	HP_SCL(c, 1);
}

/* both lines high for HP_IDLE_US without a break, then HP_CONFIRM_US more with interrupts OFF, within HP_IDLE_MAX_US. HP_OK
 * returns with interrupts OFF: the caller's START follows at once (hp_begin) */
static int hp_wait_idle(void *c)
{
	unsigned long t0 = HP_NOW(c), since = t0, off_at = 0;
	int fresh = 0, off = 0;

	for (;;) {
		unsigned long t = HP_NOW(c);

		if (!HP_GET_SDA(c) || !HP_GET_SCL(c)) {
			if (off) {
				HP_IRQ_ON(c);
				off = 0;
			}
			if (t - t0 > HP_IDLE_MAX_US)
				return HP_E_BUSY;
			HP_DELAY(c, 1000);	/* C3: not idle: look again in a millisecond, asleep meanwhile */
			fresh = 1;
			continue;
		}
		if (fresh) {			/* idle counts from this look on, never across the sleep */
			since = t;
			fresh = 0;
		}
		if (!off && t - since >= HP_IDLE_US) {
			HP_IRQ_OFF(c);		/* S1: the confirmation and the START are one piece */
			off = 1;
			off_at = HP_NOW(c);
			continue;
		}
		if (off && t - off_at >= HP_CONFIRM_US)
			return HP_OK;		/* interrupts still off */
		if (!off && t - t0 > HP_IDLE_MAX_US)
			return HP_E_BUSY;
		HP_DELAY(c, 1);
	}
}

/* a repeated START (entered with SCL low, inside our own transaction) */
static int hp_rstart(void *c)
{
	int r;

	HP_SDA(c, 1);
	HP_DELAY(c, HP_HALF_US);
	r = hp_scl_high(c);
	if (r)
		return r;
	if (!HP_GET_SDA(c))
		return HP_E_LOST;	/* someone else holds SDA */
	HP_SDA(c, 0);
	HP_DELAY(c, HP_HALF_US);
	HP_SCL(c, 0);
	HP_DELAY(c, HP_HALF_US);
	return HP_OK;
}

/* a transaction's beginning: its own idle wait, then the START from inside the wait's interrupts-off confirmation (C2, S1);
 * interrupts back on once SCL is low. F-C1: the START read back at the pad — SDA low under a high SCL, then SCL low */
static int hp_begin(void *c)
{
	int r = hp_wait_idle(c);

	if (r)
		return r;
	HP_SDA(c, 0);
	HP_DELAY(c, HP_HALF_US);
	r = HP_GET_SDA(c) ? HP_E_NODRIVE : HP_OK;	/* SDA high while we drive it low: the drive did not arrive */
	HP_SCL(c, 0);
	HP_IRQ_ON(c);
	HP_DELAY(c, HP_HALF_US);
	if (!r && HP_GET_SCL(c))
		r = HP_E_NODRIVE;	/* our drive did not reach the wires: nothing this census reads would be evidence */
	return r;
}

/* one bit out (SCL low on entry and exit); a released 1 read back low = arbitration lost */
static int hp_tx_bit(void *c, int bit)
{
	int r;

	HP_SDA(c, bit);
	HP_DELAY(c, HP_HALF_US);
	r = hp_clock(c, bit, NULL);	/* C1: judged as SCL rises, and through our high time */
	if (r)
		return r;
	HP_SCL(c, 0);
	return HP_OK;
}

/* one bit in (SDA released; SCL low on entry and exit) */
static int hp_rx_bit(void *c, int *bit)
{
	int r;

	HP_SDA(c, 1);
	HP_DELAY(c, HP_HALF_US);
	r = hp_clock(c, 0, bit);	/* the slave's bit as SCL rises; SCL falling early = another master */
	if (r)
		return r;
	HP_SCL(c, 0);
	return HP_OK;
}

/* a byte out, then the ACK clock: *ack = 1 when the slave pulled SDA low */
static int hp_tx_byte(void *c, unsigned int v, int *ack)
{
	int i, r, b = 1;

	for (i = 7; i >= 0; i--) {
		r = hp_tx_bit(c, (v >> i) & 1);
		if (r)
			return r;
	}
	r = hp_rx_bit(c, &b);
	*ack = !b;
	return r;
}

/* a byte in, then our ACK (more = 1) or NACK */
static int hp_rx_byte(void *c, unsigned char *v, int more)
{
	int i, r, b = 1;
	unsigned int x = 0;

	for (i = 0; i < 8; i++) {
		r = hp_rx_bit(c, &b);
		if (r)
			return r;
		x = (x << 1) | (unsigned int)b;
	}
	*v = (unsigned char)x;
	return hp_tx_bit(c, !more);
}

/* STOP (entered with SCL low): SDA low, SCL high, SDA high — SDA must then read high */
static int hp_stop(void *c)
{
	int r;

	HP_SDA(c, 0);
	HP_DELAY(c, HP_HALF_US);
	r = hp_scl_high(c);
	if (r)
		return r;
	HP_SDA(c, 1);
	HP_DELAY(c, HP_HALF_US);
	return HP_GET_SDA(c) ? HP_OK : HP_E_LOST;
}

/* the census question for one address: address+R, one byte, NACK, STOP; *ack = it answered */
static int hp_addr(void *c, unsigned int a, int *ack)
{
	unsigned char dummy;
	int r;

	*ack = 0;
	r = hp_begin(c);
	if (!r)
		r = hp_tx_byte(c, (a << 1) | 1, ack);
	if (!r && *ack)
		r = hp_rx_byte(c, &dummy, 0);
	if (r)
		return r;
	return hp_stop(c);
}

/* 32 bytes from offset `off` at 0x50 by a random read; *ok = all of it answered */
static int hp_read32(void *c, unsigned int off, unsigned char *buf, int *ok)
{
	int r, k = 0, i;

	*ok = 0;
	r = hp_begin(c);
	if (!r)
		r = hp_tx_byte(c, 0x50 << 1, &k);
	if (!r && k)
		r = hp_tx_byte(c, off, &k);	/* the offset: sets the pointer, programs nothing */
	if (!r && k)
		r = hp_rstart(c);
	if (!r && k)
		r = hp_tx_byte(c, (0x50 << 1) | 1, &k);
	for (i = 0; !r && k && i < 32; i++)
		r = hp_rx_byte(c, &buf[i], i < 31);
	if (r)
		return r;
	*ok = k;
	return hp_stop(c);
}

static void hp_decide(struct hp_result *res, int n)
{
	if (res->acks[n] >= HP_NEED_ACK)
		res->verdict[n] = HP_OCCUPIED;
	else if (!res->acks[n] && res->naks[n] >= HP_NEED_NAK)
		res->verdict[n] = HP_FREE;
}

/* the whole measurement */
static void hp_probe(void *c, struct hp_result *res)
{
	int t, n;

	res->verdict[0] = res->verdict[1] = HP_UNKNOWN;
	res->acks[0] = res->acks[1] = res->naks[0] = res->naks[1] = 0;
	res->tries = res->lost = res->busy = res->stuck = res->nodrive = res->a0_read = 0;
	hp_release(c);
	for (t = 0; t < HP_TRIES && (res->verdict[0] == HP_UNKNOWN || res->verdict[1] == HP_UNKNOWN); t++) {
		int r = HP_OK;

		if (t)
			HP_DELAY(c, HP_GAP_US);	/* longer than a 24Cxx write cycle */
		res->tries++;
		{
			int ack[2] = { 0, 0 }, asked[2] = { 0, 0 };

			for (n = 0; n < 2 && !r; n++) {
				if (res->verdict[n] != HP_UNKNOWN)
					continue;
				r = hp_addr(c, 0x50 + n, &ack[n]);	/* each question after its own idle wait (S1) */
				asked[n] = !r;
			}
			hp_release(c);
			if (r == HP_E_STUCK) {
				res->stuck = 1;
				return;
			}
			if (r == HP_E_NODRIVE) {	/* F-C1: not measured — every verdict unknown, the answers counted dropped */
				res->nodrive = 1;
				res->verdict[0] = res->verdict[1] = HP_UNKNOWN;
				return;
			}
			if (r == HP_E_BUSY) {		/* never idle: this try counts for nothing */
				res->busy++;
				continue;
			}
			if (r) {			/* another master: this try counts for nothing */
				res->lost++;
				continue;
			}
			for (n = 0; n < 2; n++)
				if (asked[n]) {
					if (ack[n])
						res->acks[n]++;
					else
						res->naks[n]++;
					hp_decide(res, n);
				}
		}
	}
	if (res->verdict[0] != HP_OCCUPIED)
		return;
	for (t = 0; t < HP_A0_TRIES && !res->a0_read; t++) {
		int r = HP_OK, ok = 1;
		unsigned int off;

		HP_DELAY(c, HP_GAP_US);
		for (off = 0; off < 256 && !r && ok; off += 32)
			r = hp_read32(c, off, &res->a0[off], &ok);	/* each read after its own idle wait (S1) */
		hp_release(c);
		if (r == HP_E_STUCK) {
			res->stuck = 1;
			return;
		}
		if (r == HP_E_NODRIVE) {
			res->nodrive = 1;
			return;
		}
		res->a0_read = !r && ok;
	}
}

#endif
