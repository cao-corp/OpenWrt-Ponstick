/*@
 * sim_test — the engine (../sfp_i2c_tc.c, compiled with -DSFP_TC_HOST) against a simulated I2C bus:
 *   cc -O2 -Wall -DSFP_TC_HOST -o sim_test sim_test.c && ./sim_test        (exit 0 = every clause held, 1 = a failure)
 *
 * The bus: SCL is the master's; SDA is the wired-AND of the master and the engine (DIRSET after OUTCLR = drive low). Time
 * advances GIN_NS per engine look (38 ns: the target build's poll, gate 2jn clause I-a), 10 ns per write; Count = time / 5 ns. GPIO1's edge
 * latch (IRNCR) captures SDA falls while armed; park() returns `wake_ns` after the next latched edge (the measured TC2 wake is
 * 0.3-0.7 us). The master follows the I2C timing of its speed (100 kHz standard, 400 kHz fast) and NACKs its last read byte.
 *
 * Every master operation is also applied to REF, an independent model of the EEPROM semantics written from the decode tables
 * (W13 §3.5 / §3.6 permission tables, W647's read helper) — not from the engine's code. Clauses:
 *   B  bus: every address byte for 0x50/0x51 ACKed, foreign ones NAKed, every byte read equal to REF's
 *   S  state: after each scenario the region (data, wr_flags, rd_flags, cursor, level, write_pending) equals REF's
 *   L  late wake: wakes up to bit 7 still served; later ones NAKed (never a wrong ACK)
 *   P  processing_enable = 0: every address NAKed
 *   M  positive control: a mutated reference (A0 level 0x10 allowed below 0x80) must make S fail
 *   W  write protect (SFP-TC-WP, TASKS #624): with wp[] set — the Lantiq SDK's set (A0h/A2h 0-127 whole bytes, A2h 110 mask 0x87),
 *      partial masks, Zyxel's 0xC7 on 110, a protected address on a 0x70-0x72 page, random masks under random traffic — the
 *      engine keeps every protected bit, stores every open one, flags only real changes, counts the refusals (hdr.wp_refused =
 *      the reference's count) and leaves the password bytes open; the SDK scenario also checks named bytes against the SDK map
 *      itself (not only against REF); a reference that ignores wp[] (the positive control) must make S fail
 *   C  a physical EEPROM (SFP-A0-CHIP, TASKS #640 / W842): a chip model answers 0x50 on the same wires (open drain, a 256-byte
 *      memory with its own cursor, ACKs its address, NACK ends a read). The engine fresh from data_init — A0h OFF — with
 *      processing enabled and no address set by the host, then an engine whose A0h the host switched off (0xFF) after it served
 *      0x50: every 0x50 transaction is ACKed and read back exactly as the chip's reference says, the engine never drives SDA
 *      while the chip is addressed, bank 0 stays untouched, A2h (0x51) is still the engine's; positive control: the same
 *      traffic with the engine's A0h at 0x50 (the oracle-era default) must fail. The gate (2jn) also rebuilds this test with
 *      data_init's A0h default mutated back to 0x50, and that build must fail
 *   H  SMP host (W707 §3): a Linux CPU on the engine's VPE takes the same interrupt (pin captured AND armed) after a random
 *      latency, masks the pin, and unmasks it when it reads hdr.state == IDLE; every clause above must still hold, the host
 *      must take far fewer interrupts than the bus has SDA falls; and a host that masks WITHOUT the IDLE check (the
 *      negative control) must make B fail — the check is load-bearing
 *   K  stray wakes (SFP-TC-OWN, TASKS #761 / W1239): every clause above again with WAIT also returning for the shared VPE's
 *      OTHER interrupts (CPU1's timer and IPIs on the SMP image, W707 §3: 250/s here, each pending ~2.4 us, not phase-locked to
 *      the master) — except L, whose premise (the first look comes 26 us late) a stray wake breaks by looking earlier
 *   F  a clock without our START (a host whose cages share SCL, one SDA each: another cage's transfer clocks our SCL while our
 *      SDA rests), stray wakes on, the SMP host on: sessions of [foreign clocks, a gap, the host reads us] at 100 kHz, 31 kHz
 *      bit-banged and 400 kHz — every read served, nothing refused, no timeout, the longest serve the read's own length, and
 *      `clock_only` counts the foreign clock (the engine before W1239 served 0 of 20: W1237 E2, the report's own counters)
 *   B7 a first look in bit 7's HIGH phase (a fall pending, both lines high) — 100 kHz at 10 us, 400 kHz minimum timing at 2.0 us,
 *      400 kHz 50 % duty at 2.7 / 3.2 us: every read served, each counted in `bit7_joins`; later still (400 kHz minimum at 3.0 /
 *      4.0 us) every address NAKed, never a wrong ACK (the engine before W1239 took "both high" for an idle bus: W1237 E1)
 *   D  SDA leading the falling SCL by up to one read (a master with no hold time, SDA faster than SCL at our pins): writes ACKed
 *      at 100 / 400 kHz and the cursor set, also when joined in bit 7's high phase (SFP-TC-CONFIRM: the firmware's second read,
 *      in rx_bits and in join_address; one read decided before W1239: W1237 E3)
 *   R  a START landing while the engine finishes the previous transaction — TC2 held 2.5-3 us right after the STOP (CPU1's
 *      exception entry, measured: W1239 step 0), Linux having masked the pin meanwhile, the next read after the minimum t_BUF
 *      at 400 kHz: every read served (the capture latches nothing while the pin is masked, so the engine arms it again as
 *      soon as a transaction ends — SFP-TC-OWN)
 *   E  a START whose SDA fall lands between the idle step's capture read and its next step, and TC2 then held 1.0-2.0 us (CPU1's
 *      exception entry: the START's own fall raises CPU1's interrupt, W1239 §4.3), so the engine's look comes after the START's
 *      hold time: every read served — the idle step acks only a capture it READ, so a fall that latched after the read keeps
 *      the line asserted and WAIT returns at once (W1243; the engine of W1239 acked unconditionally and slept through it)
 *   SH a bank shares its address only with nobody (SFP-TC-SHARE, W1291, W1298), at 100 and 400 kHz, also with stray wakes (K):
 *      LISTEN beside a chip — every 0x50 read is the chip's, the engine never drives, OFF after two foreign ACKs in a row, no
 *      "free"; LISTEN with nobody — the first address byte NAKed, then served = REF; LISTEN joined late (first look in bit 7):
 *      nobody -> free (F3), a chip -> nothing decided; one foreign ACK then a NAK -> served (F2); SERVING beside a chip — the
 *      first garbled read sends the bank to LISTEN, two foreign ACKs to OFF, then the chip alone; two late releases with a
 *      300-ns pull-up rise -> no contention; an OFF bank stays OFF through a repeated START to 0x7F (F5); and across every
 *      other clause no evidence counted at all
 *   RS a hold swept across a whole read, start by start, at 400 kHz (1.5 / 3 us), 400 kHz 50 % and 100 kHz (6 us): no chip,
 *      0xFF served — no contention anywhere (the router's STOP after a late ACK, a later clock's ACK in a held sample); after the
 *      sweep a clean read is served
 *   RA TC2 held over the address ACK's rise: no late ACK (it would serve into the router's STOP) — a repeated START's address
 *      byte (the ordinary ACK) and a current-address read's (the early ACK, held after its drive)
 *   RE (W1307 third look) TC2 held right before / right after the early ACK's drive, 100 kHz and 400 kHz, 1x and 3x: every read
 *      answered right or not at all (each byte the bank's or 0xFF), no router STOP held low, no contention
 *   RW TC2 held over a written byte's ACK for a clock period and more: the engine never pulls SDA low under a bit the router
 *      drives as 1, nor under its STOP
 *   RX a chip at one address, our bank at the other, the chip alone addressed (ACKing or NAKing it), TC2 held for a phase or
 *      more across the address byte: the engine never drives — a hidden clock turns any of 0xA0-0xA3 into another
 *   RU an address byte cut inside its R/W bit (STOP, repeated START, a clock stopped high) while the early ACK is armed: no
 *      drive in it, the next read exact
 *   WD in EVERY clause, the bus watchdog: SDA held low by the engine or the chip with SCL high and the router idle for 3 ms of
 *      simulated time, or a run ending so, FAILs at once (W1307 fourth look: a stale early-ACK request held the bus)
 *   RC a chip board, current-address reads of the chip, held: the engine never answers inside the chip's transaction, and the
 *      router reads the chip's bytes in every read
 *   RF a router holding SCL low longer after every START (+150 % / +400 % of a low): LISTEN frees, served reads are never
 *      "held", the guard fires beside a chip
 *   CT the engine's own instruction time charged (cost model from the target build), no hold, 1x / 2x / 3x, at 100 kHz, 400 kHz
 *      minimum timing and 400 kHz 50 %: served chip-less reads exact and never "held"; LISTEN frees on the first NAK; the guard
 *      fires beside a chip (W1298 B1: a fixed 0.3-us hold limit was tripped by the engine's own join on the SoC)
 *   RH TC2 held at a RANDOM moment of every read (W1298 F4; the header's measured hold distribution, 0.8-4.4 us), at 100 kHz,
 *      400 kHz minimum timing and 400 kHz 50 %: on a bus with NO chip, 2,000 reads with both banks served and 500 with both
 *      listening — no bank ever OFF, no contention, both served after a clean read, every read of a listening bank NAKed, and the
 *      served reads NAKed or garbled no more often than the r682 engine's on the same stimulus (W1307 P3b: 1 in 5,000 at 100 kHz,
 *      67.0 % at 400 kHz minimum timing, 41.6 % at 400 kHz 50 % — no clock stretching: a hold longer than a clock period loses
 *      the read on every engine); beside a chip with bank 0 served — OFF reached, the engine never drives in the chip's
 *      transactions once it has stopped serving, and the router then reads the chip's bytes
 *   RP the router is not ideal and TC2 is held by its own Linux CPU (W1307, the auditor's probes P1-P7), each with the router's
 *      bus result checked against the r682 engine's count on the same stimulus: P1 a controller pausing 0-100 us after every
 *      byte, P2 a master that ACKs its last byte and STOPs (F-E2), P7 a repeated START holding SCL high up to 24 us — every read
 *      exact, no hold counted, no contention; P3 4,000 reads at 100 kHz with CPU1's exceptions at 2,000 / 10,000 a second (the
 *      first look late as measured) — NAKed + garbled <= 5 / 22 (r682: 2 + 3, 4 + 18); P4 a chip-less board whose census was
 *      unknown, 200 boots under the measured conditions and with pausing routers — both banks served in every boot, never OFF;
 *      P5 a chip in its write cycle NAKs one address byte beside a listening A0h — the chip's bytes in all 40 later reads, bank 0
 *      OFF; P6 a chip board (A0h OFF), held current-address reads of the chip at random moments and swept across a read with the
 *      chip holding 0xA0-0xA3 — the engine never drives inside them, takes nothing as a write, A2h stays served, the router reads
 *      the chip's bytes; P5 sweep: a listening A0h beside a chip of 0xFF, a hold swept across its reads — never freed; and the
 *      re-review's N1-N6: N1 a hold as long as a 400-kHz high phase swept across a read (no false contention / foreign ACK —
 *      LOOK_TICKS under t_HIGH, R-3), N2-C a chip board's A2h with 800-ns gaps that hide no clock (none NAKed — an away is judged
 *      by its LENGTH against the shortest SCL phase, R-1), N2-E a chip-less board with bank 1 listening behind an A0h-only router
 *      (r682's NAK rate, R-1), N3 our own release rising slowly (never read as the router's STOP, R-8), N5 reads in two
 *      transactions under CPU1's holds (r682's NAKs, R-2), N6 plain 400-kHz service at the measured look cost (R-4 and the
 *      third look's early ACK: every read exact at 1x, 2x and 3x)
 * The gate (2jn) also rebuilds this test with each change mutated away (gate_sfp_tc.py MUTANTS), and each build must fail
 * its clause.
 * The WAIT model: park() returns `wake_ns` after the pin is captured AND armed (a TC is unblocked within cycles of its VPE's
 * interrupt; the host's handler cannot run within HOST_MIN_NS of it, so it can mask only after the unblock) — or at once while
 * a stray interrupt is pending (K, F). The capture latches only while the pin is armed: measured on the spare (W1239 step 0,
 * 20 of 20 real falling edges with IRNEN clear left IRNCR clear; 20 of 20 latched with it set).
 */
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

unsigned char sim_region[0x7AC] __attribute__((aligned(8)));
static unsigned long long T;			/* ns */
static int m_scl = 1, m_sda = 1;		/* master drives (1 = released) */
static unsigned long m_clobber;			/* RW: a bit the router drives as 1 read 0 at its rise because the engine held SDA low */
static int s_low;				/* engine drives SDA low */
static unsigned long stop_blocked;		/* router STOPs the engine held SDA low under (RA) */
static unsigned long eng_start;			/* START conditions the engine made (SDA pulled low while SCL is high) */
static int line_prev = 1, latch, armed;
static unsigned long long stall_from, stall_to;	/* R: TC2 held (its VPE's other TC in an exception: EXL) */
static unsigned long long r_hold;		/* R: hold TC2 this long from its first bus read after a BUSY ack */
static int r_armed;
static int e_fire;				/* E: land the next START right after the idle step's capture read */
static unsigned long long e_hold;		/* E: then hold TC2 this long */
static unsigned long e_fired;
static int gpio34 = 1;
static unsigned long long wake_ns = 400;

/* the SMP host (clause H) */
#define HOST_MIN_NS	200ULL			/* the earliest a Linux handler's first store can follow the interrupt */
static int host_on, host_check = 1;		/* host_check 0 = the negative control (mask without reading the state) */
static unsigned long long host_lat_max = 3000, host_due = ~0ULL;
static unsigned long host_irqs, host_rearms, sda_falls;
static void host_poll(unsigned long long t);

#ifndef GIN_NS
#define GIN_NS 38				/* ns per engine look: one poll of a wait loop (see below) */
#endif
/*@ The cost model (W1298 B1, W1307 R-4): what the engine's own instructions cost between two looks, from the TARGET-built engine
 * (build_engine.sh's flags). A poll of the wait loops is 15 instructions in the target ELF (wait_scl's loop with look_next():
 * the GPIO read, Count, the allowance compare, the timeout compare) = 38 ns at 2.5 ns an instruction — r682's poll was 12
 * instructions and measured 29 ns on the spare (W706), the same 2.4-2.5 ns an instruction with the uncached GPIO read. The longer
 * paths are charged at the engine's WORK() sites, exactly what each allows itself (gate 2jn clause I proves the target build's
 * paths fit those allowances). ins_factor scales both: 1 = TC2 alone at 400 MHz, 2 and 3 = the pipeline shared with busy Linux
 * CPUs (clause CT). */
static unsigned int ins_factor = 1;
void sim_cost(unsigned int n) { T += (unsigned long long)n * 25 * ins_factor / 10; }
unsigned int gin(void);
unsigned int gpeek(void);
unsigned int gcap(void);
void gw(unsigned int off, unsigned int v);
unsigned int now(void);
void park(void);

#include "../sfp_i2c_tc.c"

/* ------------------------------------------------------------------------------------------------ the master's schedule */
enum { OP_SCL, OP_SDA, OP_WAIT, OP_SAMPLE, OP_CHKACK, OP_END_STOP, OP_MARK };
struct op { int k, v; unsigned long long ns; };
static struct op Q[200000];
static int qn, qi;
static unsigned long long q_due;		/* time the current op becomes due */
static int samples[4096], sn;			/* SAMPLE results, in order */
static int nak_seen;				/* CHKACK found a NAK: the master jumped to its STOP */

/* C: the physical EEPROM at 0x50 (SFP-A0-CHIP). It changes SDA only on a falling SCL, samples on a rising one, and reads a START
 * or a STOP from the master's SDA change while SCL is high — what a 24C02-style part does. */
static int chip_addr = 0x50;		/*@ RX (W1307 third look): the chip's address, and whether it NAKs it (busy: a write cycle) */
static int chip_nak;
static unsigned long eng_drive;			/* every SDA drive the engine made (RX: in a run of only foreign transactions, none) */
enum { C_IDLE, C_ADDR, C_OFF, C_WDATA, C_RDATA };
static int chip_on, c_low, c_st, c_bits, c_sh, c_ack, c_rw, c_nbyte, c_mack, c_sel;
static unsigned char chip_mem[256], c_cur, c_out;
static unsigned long eng_in_chip;		/* engine SDA drives while the chip is addressed (must stay 0) */

static unsigned long long rise_ns, rise_until;	/* SH: the pull-up's rise after the engine releases SDA (0 = instant) */
static int lrel_arm;					/* SH: hold TC2 right before its lrel_arm-th SDA release of the run */
static unsigned long long lrel_hold;
static int sda_line(void) { return m_sda && !s_low && !c_low && T >= rise_until; }

static void chip_drive(void) { c_low = !((c_out >> (7 - c_bits)) & 1); }
static void chip_rise(void)
{
	if (!chip_on)
		return;
	switch (c_st) {
	case C_ADDR:
	case C_WDATA:
		if (!c_ack) {
			c_sh = (c_sh << 1 | sda_line()) & 0xFF;
			c_bits++;
		}
		break;
	case C_RDATA:
		if (c_bits < 8)
			c_bits++;
		else {
			c_mack = sda_line();		/* the master's ACK (0) or NACK (1) */
			c_bits = 9;
		}
		break;
	}
}
static void chip_fall(void)
{
	if (!chip_on)
		return;
	switch (c_st) {
	case C_ADDR:
		if (c_ack) {				/* the end of our ACK clock */
			c_ack = 0;
			c_low = 0;
			c_bits = 0;
			c_sh = 0;
			if (c_rw) {
				c_st = C_RDATA;
				c_out = chip_mem[c_cur++];
				chip_drive();
			} else {
				c_st = C_WDATA;
				c_nbyte = 0;
			}
		} else if (c_bits == 8) {
			if ((c_sh >> 1) == chip_addr && !chip_nak) {
				c_rw = c_sh & 1;
				c_ack = 1;
				c_low = 1;
				c_sel = 1;
			} else {
				c_st = C_OFF;
			}
		}
		break;
	case C_WDATA:
		if (c_ack) {
			c_ack = 0;
			c_low = 0;
			c_bits = 0;
			c_sh = 0;
		} else if (c_bits == 8) {
			if (c_nbyte++ == 0)
				c_cur = (unsigned char)c_sh;
			else
				chip_mem[c_cur++] = (unsigned char)c_sh;
			c_ack = 1;
			c_low = 1;
		}
		break;
	case C_RDATA:
		if (c_bits < 8)
			chip_drive();
		else if (c_bits == 8)
			c_low = 0;			/* released for the master's ACK */
		else if (c_mack) {
			c_st = C_OFF;			/* NACK: wait for the STOP */
			c_low = 0;
		} else {
			c_out = chip_mem[c_cur++];
			c_bits = 0;
			chip_drive();
		}
		break;
	}
}
/* the master moved SDA while SCL is high: a START (fell) or a STOP (rose) */
static void chip_cond(int fell)
{
	c_low = 0;
	c_ack = 0;
	c_sel = 0;
	c_st = fell ? C_ADDR : C_IDLE;
	c_bits = 0;
	c_sh = 0;
}

static void line_update(void)
{
	int l = sda_line();

	if (line_prev && !l) {
		sda_falls++;
		if (armed)
			latch = 1;
	}
	line_prev = l;
}

/* the interrupt line to the VPE: the pin's capture AND its enable */
static int irq_line(void) { return latch && armed; }

/* the Linux CPU's handler, due host_due: mask, sync, read the engine's state, unmask on IDLE; re-entered while the line stays
 * up (the cascade's level line), each time after another random latency */
static void host_poll(unsigned long long t)
{
	if (!host_on)
		return;
	if (host_due == ~0ULL) {
		if (irq_line())
			host_due = t + HOST_MIN_NS + (unsigned long long)rand() % (host_lat_max - HOST_MIN_NS + 1);
		return;
	}
	if (t < host_due)
		return;
	host_irqs++;
	armed = 0;					/* IRNENCLR */
	if (host_check && hdr.state == SFP_TC_ST_IDLE) {
		armed = 1;				/* IRNENSET */
		host_rearms++;
	}
	host_due = ~0ULL;
	if (irq_line())
		host_due = t + HOST_MIN_NS + (unsigned long long)rand() % (host_lat_max - HOST_MIN_NS + 1);
}

static void q(int k, int v, unsigned long long ns) { Q[qn].k = k; Q[qn].v = v; Q[qn].ns = ns; qn++; }

/*@ WD (W1307 fourth look): the bus watchdog, in every clause. SDA held low by the engine or the chip while SCL is high and the
 * router has nothing more to send is a bus nobody can use: after WD_NS of simulated time it FAILs — loudly, whatever the clause's
 * fail_quiet says (no clause stalls a bus on purpose) — releases both drivers and ends the run, so a hang gives a verdict line in
 * seconds instead of running to the gate's timeout. Ending a run with SDA held (park() with nothing queued) is the same failure */
#define WD_NS 3000000ULL
static jmp_buf done_jb;
static int fails;
static unsigned long long wd_since;
static unsigned long wd_fired;
static void wd_fire(const char *what)
{
	fails++;
	if (++wd_fired <= 20)		/* the first 20 (the count is in the verdict) */
		printf("FAIL WD bus watchdog: SDA held low by the %s with SCL high and the router idle (%s)\n", s_low ? "engine" : "chip",
		       what);
	s_low = 0;
	c_low = 0;
	wd_since = 0;
	longjmp(done_jb, 1);
}
static void bus_watch(void)
{
	if (qi < qn || !m_scl || !(s_low || c_low)) {
		wd_since = 0;
		return;
	}
	if (!wd_since)
		wd_since = T | 1;
	else if (T - wd_since > WD_NS)
		wd_fire("past 3 ms");
}

/* run every master op due by time t */
static void master_to(unsigned long long t)
{
	while (qi < qn && q_due <= t) {
		struct op *o = &Q[qi++];

		switch (o->k) {
		case OP_SCL:
			m_scl = o->v;
			if (o->v && o->ns && m_sda && s_low)
				m_clobber++;
			if (o->v)
				chip_rise();
			else
				chip_fall();
			line_update();
			break;
		case OP_SDA: {
			int before = sda_line();

			if (o->v && !m_sda && m_scl && s_low)
				stop_blocked++;	/* the router releases SDA for its STOP while the engine holds it low */
			m_sda = o->v;
			if (chip_on && m_scl && before != sda_line())
				chip_cond(before);
			line_update();
			break;
		}
		case OP_WAIT: q_due += o->ns; break;
		case OP_SAMPLE: samples[sn++] = sda_line(); break;
		case OP_CHKACK:
			if (samples[sn - 1]) {		/* NAK: skip to the next END_STOP */
				nak_seen = 1;
				while (qi < qn && Q[qi].k != OP_END_STOP)
					qi++;
			}
			break;
		case OP_END_STOP: break;
		case OP_MARK: break;
		}
	}
	host_poll(t);
	bus_watch();
}

/* R: an engine access inside a stall window waits for its end. RP: a whole series of holds through one read (CPU1's
 * exceptions at a Poisson rate) — stalls_from/to[], in time order, consumed by an index */ /*@ W1307 */
#define NSTALL 4096
static unsigned long long stalls_from[NSTALL], stalls_to[NSTALL];
static int nstalls, stall_i;
static void stall(void)
{
	if (T >= stall_from && T < stall_to)
		T = stall_to;
	while (stall_i < nstalls && T >= stalls_from[stall_i]) {
		if (T < stalls_to[stall_i])
			T = stalls_to[stall_i];
		stall_i++;
	}
}

unsigned int gin(void)
{
	if (r_armed) {				/* R: CPU1's interrupt entry lands right here */
		r_armed = 0;
		stall_from = T;
		stall_to = T + r_hold;
	}
	stall();
	T += GIN_NS * ins_factor;
	master_to(T);
	return (m_scl ? (1u << 8) : 0) | (sda_line() ? (1u << 7) : 0) | 0x1E6D;	/* other bank-1 pins: any steady value */
}

/* GPIO1 IRNCR read: the pin's capture (SFP-TC-OWN) */
unsigned int gpeek(void) { return gin(); }	/* the engine's reads that are not looks */ /*@ W1307 */

unsigned int gcap(void)
{
	unsigned int v;

	stall();
	T += GIN_NS * ins_factor;
	master_to(T);
	v = latch ? (1u << 7) : 0;
	/* E: this is the idle step's read (state IDLE), it found nothing, and the master's next op is a START's SDA fall: make the
	 * fall due 1 ns from now — inside the engine's very next access — and hold TC2 from then on */
	if (e_fire && hdr.state == SFP_TC_ST_IDLE && !v && qi < qn && Q[qi].k == OP_SDA && !Q[qi].v) {
		e_fire = 0;
		e_fired++;
		q_due = T + 1;
		stall_from = T + 1;
		stall_to = T + 1 + e_hold;
	}
	return v;
}

/*@ RE (W1307 third look): TC2 held right before (dset_pre) or right after (dset_post) the engine's dset_arm-th SDA drive of a run */
static int dset_arm;
static unsigned long long dset_pre, dset_post;

void gw(unsigned int off, unsigned int v)
{
	int dhit = off == G_DIRSET && (v & (1u << 7)) && dset_arm && !--dset_arm;

	stall();
	if (dhit && dset_pre) {
		T += dset_pre;
		master_to(T);
	}
	T += 10;
	master_to(T);
	if (v & (1u << 7)) {
		if (off == G_DIRSET) {
			eng_drive++;
			if (!s_low && m_scl && m_sda)
				eng_start++;	/* SDA pulled low under a high SCL: a START condition, made by the engine */
			s_low = 1;
			if (c_sel)
				eng_in_chip++;		/* C: the engine drives SDA inside a transaction addressed to the chip */
		}
		if (off == G_DIRCLR) {
			if (lrel_arm && !--lrel_arm) {	/* SH: TC2 held right before this release */
				T += lrel_hold;
				master_to(T);
			}
			if (s_low && rise_ns)
				rise_until = T + rise_ns;
			s_low = 0;
		}
		if (off == G_IRNCR) {
			latch = 0;
			if (r_hold && hdr.state == SFP_TC_ST_BUSY)
				r_armed = 1;		/* R: the end of a transaction */
		}
		if (off == G_IRNENSET)
			armed = 1;
		line_update();
	}
	if (v & (1u << 2)) {
		if (off == G_OUTSET)
			gpio34 = 1;
		if (off == G_OUTCLR)
			gpio34 = 0;
	}
	if (dhit && dset_post) {	/* RE: the drive is out; TC2 held now */
		T += dset_post;
		master_to(T);
	}
}

unsigned int now(void) { return (unsigned int)(T / 5); }

/* K / F: the shared VPE's other interrupts — every stray_period (+ jitter: a timer is not phase-locked to the host's clock) one
 * is pending for STRAY_LEN ns, and WAIT returns at once while it is */ /*@ W707 §3 */
#define STRAY_PERIOD	4000000ULL		/* 250/s */
#define STRAY_LEN	2400ULL
static unsigned long long stray_period, stray_next = ~0ULL;
static unsigned long stray_wakes;

void park(void)
{
	for (;;) {
		unsigned long long next;

		if (irq_line()) {
			T += wake_ns;
			master_to(T);
			return;
		}
		if (stray_period) {
			if (stray_next == ~0ULL)
				stray_next = T + (unsigned long long)rand() % stray_period;
			while (T >= stray_next + STRAY_LEN)
				stray_next += stray_period + (unsigned long long)rand() % 9973;
			if (T >= stray_next) {
				stray_wakes++;
				T += 100;
				master_to(T);
				return;
			}
		}
		if (qi >= qn) {
			if (m_scl && (s_low || c_low))
				wd_fire("at the end of the run");
			longjmp(done_jb, 1);
		}
		next = q_due;
		if (host_on && host_due != ~0ULL && host_due < next)
			next = host_due;		/* the host's handler runs while the engine sleeps */
		if (stray_period && stray_next < next)
			next = stray_next;
		T = next > T ? next : T;
		master_to(T);
	}
}

/* ------------------------------------------------------------------------------------------------ building transactions */
struct tm { unsigned long long low, high, hdsta, susta, susto, buf, hddat; };
static const struct tm SM = { 4700, 4000, 4000, 4700, 4000, 4700, 300 };	/* 100 kHz */
static const struct tm FM = { 1300, 600, 600, 600, 600, 1300, 100 };		/* 400 kHz */
static const struct tm *tm = &SM;
static const struct tm SYM400 = { 1250, 1250, 1250, 1250, 1250, 1300, 100 };		/* 400 kHz, 50 % duty */
static void ru_case(const char *tag, const struct tm *speed, unsigned int f);

static void w(unsigned long long ns) { q(OP_WAIT, 0, ns); }
static unsigned long long gap_max;		/* clause H: a random idle bus before each START (the engine parks in between) */
static unsigned long long start_low_extra;	/* RF: the router holds SCL low this much longer after each (repeated) START */
static void start(void)
{
	if (gap_max)
		w((unsigned long long)rand() % gap_max);
	q(OP_SDA, 0, 0); w(tm->hdsta); q(OP_SCL, 0, 0); w(start_low_extra);
}
static void rstart(void)
{
	q(OP_SDA, 1, 0); w(tm->low - tm->hddat); q(OP_SCL, 1, 0); w(tm->susta); q(OP_SDA, 0, 0); w(tm->hdsta); q(OP_SCL, 0, 0);
	w(start_low_extra);
}
static void stop(void)
{
	q(OP_END_STOP, 0, 0); q(OP_SDA, 0, 0); w(tm->low); q(OP_SCL, 1, 0); w(tm->susto); q(OP_SDA, 1, 0); w(tm->buf);
}
/* a bit, with SCL low on entry and on exit; drive -1 = release and SAMPLE */
static void bit(int drive)
{
	w(tm->hddat);
	q(OP_SDA, drive < 0 ? 1 : drive, 0);
	w(tm->low - tm->hddat);
	q(OP_SCL, 1, drive >= 0);		/* ns = 1: a bit the router drives (RW's m_clobber) */
	if (drive < 0)
		q(OP_SAMPLE, 0, 0);
	w(tm->high);
	q(OP_SCL, 0, 0);
}
/* RP: non-ideal routers — a controller that pauses after every byte (an interrupt or a poll per byte: Linux i2c-mv64xxx,
 * i2c-mt7621, i2c-imx,...), one that pauses before the ACK clock, and a master that ACKs its LAST read byte too, then STOPs */ /*@ W1307 */
static unsigned long long byte_pause;	/* SCL held low this long after every byte's ACK clock */
static unsigned long long preack_pause;	/* ... and this long before every ACK clock */
static int sloppy_ack;
static void tx_byte(int v)
{
	for (int i = 7; i >= 0; i--)
		bit((v >> i) & 1);
	w(preack_pause);
	bit(-1);			/* the slave's ACK */
	q(OP_CHKACK, 0, 0);
	w(byte_pause);
}
static void rx_byte(int last)
{
	for (int i = 0; i < 8; i++)
		bit(-1);
	w(preack_pause);
	bit(last && !sloppy_ack ? 1 : 0);	/* the master ACKs, NACKs the last (RP: or ACKs it too) */
	w(byte_pause);
}

/* ------------------------------------------------------------------------------------------------ the reference model */
struct rinst { unsigned char cursor, data[640], wr[32], rd[32], addr, wp, pw[4], prot[256]; unsigned int level; };
static struct rinst REF[2];
static unsigned int ref_isa0;
static int mutate;				/* clause M: a wrong permission table */
static int nowp;				/* clause W positive control: a reference that ignores the write protection */
static unsigned int ref_refused;		/* data bytes whose change the protection blocked (hdr.wp_refused's model) */

/* W: the protection as specified, written from the rule — a SET prot bit keeps the old data bit, per I2C address */ /*@ #624 */
static unsigned char ref_protect(struct rinst *b, int cur, unsigned char old, unsigned char v)
{
	unsigned char k = nowp ? 0 : b->prot[cur];

	if ((old ^ v) & k)
		ref_refused++;
	return (unsigned char)((old & k) | (v & ~k));
}

static unsigned int rbe(const unsigned char *p) { return (unsigned)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }

/*@ W13 §3.5 A0h table: level 0x20/0x15 any offset, 0x10 the upper half only */
static int a0_may(unsigned int lvl, int cur)
{
	if (lvl == 0x20 || lvl == 0x15)
		return 1;
	if (lvl == 0x10)
		return mutate ? 1 : cur >= 0x80;
	return 0;
}

/*@ W13 §3.5 A2h table: returns the data index written, or -1 */
static int a2_target(unsigned int lvl, int cur, int page)
{
	int upper = cur >= 0x80;

	switch (lvl) {
	case 0x20:
		if (!upper || page == 0)
			return cur;
		if (page >= 0x70 && page <= 0x72)
			return cur + 128 * ((page & 0xF) + 1);
		return -1;
	case 0x15:
		return (!upper || (page == 0 && cur != 0xE6)) ? cur : -1;
	case 0x10:
		return (upper && page == 0) ? cur : -1;
	}
	return -1;
}

static void ref_write(int n, unsigned char v)
{
	struct rinst *b = &REF[n];
	int cur = b->cursor, page = b->data[0x7F], idx = -1;

	if (b->addr == 0x50) {
		if (a0_may(ref_isa0, cur))
			idx = cur;
	} else if (cur >= 0x7B && cur <= 0x7E) {
		unsigned int pw, lvl = 0;

		b->pw[cur - 0x7B] = v;
		pw = rbe(b->pw);
		if (pw == 0x7E755D4Fu)
			lvl = 0x20;
		else if (pw == rbe(&b->data[0x178]))
			lvl = 0x10;
		else if (pw == rbe(&b->data[0x17C]))
			lvl = 0x15;
		b->level = lvl;
		b->data[0x7E] = (unsigned char)lvl;
		ref_isa0 = lvl;
	} else if (cur == 0x6E) {
		if (!nowp && (b->prot[0x6E] & 0x40)) {		/* W: the one bit the host may write there, protected */
			if ((b->data[0x6E] ^ v) & 0x40)
				ref_refused++;
		} else {
			b->data[0x6E] = (b->data[0x6E] & 0xBF) | (v & 0x40);
			b->wr[13] |= 0x40;
		}
	} else if (cur == 0x7F) {
		b->data[0x7F] = ref_protect(b, 0x7F, b->data[0x7F], v);
	} else {
		idx = a2_target(b->level, cur, page);
	}
	if (idx >= 0) {
		unsigned char nv = ref_protect(b, cur, b->data[idx], v);

		if (b->data[idx] != nv) {
			b->data[idx] = nv;
			b->wr[cur >> 3] |= 1 << (cur & 7);
		}
	}
	b->cursor = (unsigned char)(cur + 1);
}

/*@ W647 read helper */
static unsigned char ref_read(int n)
{
	struct rinst *b = &REF[n];
	int cur = b->cursor, page = b->data[0x7F], idx = cur;
	unsigned char v;

	b->rd[cur >> 3] |= 1 << (cur & 7);
	b->cursor = (unsigned char)(cur + 1);
	if (cur >= 0x80 && b->addr == 0x51 && page) {
		if (page < 0x70 || page > 0x72 || (b->level & ~0x10u) == 0 || b->level == 0x15)
			return 0xAA;
		idx = cur + 128 * ((page & 0xF) + 1);
	}
	v = b->data[idx];
	return v;
}

/* ------------------------------------------------------------------------------------------------ scenarios */
static int fail_quiet;				/* SH: a phase garbled by design is not reported */
static unsigned int bad_bytes;			/* bytes the bus delivered unlike the reference, every read of the bank model */
static unsigned long run_nak, run_bad, run_chip_bad;	/* reads NAKed that should not be / bank reads with a wrong byte / chip reads */
#define FAIL(...) do { if (!fail_quiet) { printf("FAIL " __VA_ARGS__); printf("\n"); fails++; } } while (0)

static struct inst *E(int n) { return &((struct region *)sim_region)->inst[n]; }

/* queue a transaction and remember what the bus must show */
struct expect { int kind, n, addr, bytes[300], nb, first_sample; };
static struct expect X[64];
static int xn;

static void t_write(int addr, const int *b, int nb)	/* START addr+W b... STOP */
{
	struct expect *e = &X[xn++];

	e->kind = 0; e->addr = addr; e->first_sample = sn; e->nb = nb;
	start();
	tx_byte(addr << 1);
	for (int i = 0; i < nb; i++) {
		tx_byte(b[i]);
		e->bytes[i] = b[i];
	}
	stop();
}

static void t_read(int addr, int off, int nb)		/* START addr+W off Sr addr+R n... STOP (off < 0: current address) */
{
	struct expect *e = &X[xn++];

	e->kind = 1; e->addr = addr; e->nb = nb; e->n = off;
	start();
	if (off >= 0) {
		tx_byte(addr << 1);
		tx_byte(off);
		rstart();
	}
	tx_byte(addr << 1 | 1);
	for (int i = 0; i < nb; i++)
		rx_byte(i == nb - 1);
	stop();
}

/* C: whether the engine's A0h is expected at 0x50 (the host's `-d yes` found no chip and set it), and the chip's reference — an
 * EEPROM written from the rule (offset byte, then data at the cursor, 8-bit wrap; reads continue at the cursor) */
static int a0_on = 1;
static unsigned char ref_chip[256], ref_ccur;

/* run the queued transactions through the engine, then check the bus results against REF (and the chip's reference) */
static void run(const char *name, int expect_ack)
{
	int si = 0;

	qi = 0; q_due = T + 1000; sn = 0; nak_seen = 0;	/* the master starts after the engine has parked */
	host_due = ~0ULL;
	if (!setjmp(done_jb)) {
		for (;;)
			engine_step();
	}
	for (int k = 0; k < xn; k++) {
		struct expect *e = &X[k];
		int ours = (e->addr == 0x51 || (e->addr == 0x50 && a0_on)) && expect_ack, n = e->addr - 0x50;
		int chip = chip_on && e->addr == chip_addr && !chip_nak && !ours, acked = ours || chip;

		if (e->kind == 0) {
			int acks = 1 + e->nb, nak_at = -1;

			for (int i = 0; i < acks && si < sn; i++, si++)
				if (samples[si]) {
					nak_at = i;
					si++;
					break;
				}
			if (acked && nak_at >= 0)
				FAIL("%s: write to %#x NAKed at byte %d", name, e->addr, nak_at);
			if (!acked && nak_at != 0)
				FAIL("%s: write to %#x not NAKed at the address", name, e->addr);
			if (chip) {
				if (e->nb)
					ref_ccur = (unsigned char)e->bytes[0];
				for (int i = 1; i < e->nb; i++)
					ref_chip[ref_ccur++] = (unsigned char)e->bytes[i];
			}
			if (ours) {
				if (e->nb)
					REF[n].cursor = (unsigned char)e->bytes[0];
				for (int i = 1; i < e->nb; i++)
					ref_write(n, (unsigned char)e->bytes[i]);
				REF[n].wp = 1;
			}
		} else {
			int got[300], nak = 0;

			if (e->n >= 0) {			/* addr+W, offset: two ACK samples; a NAK ends the transaction */
				for (int i = 0; i < 2 && si < sn && !nak; i++)
					if (samples[si++])
						nak = 1;
			}
			if (!nak && si < sn && samples[si++])	/* addr+R ACK */
				nak = 1;
			if (acked && nak) {
				run_nak++;
				FAIL("%s: read of %#x NAKed", name, e->addr);
				continue;
			}
			if (!acked) {
				if (!nak)
					FAIL("%s: read of %#x not NAKed", name, e->addr);
				continue;
			}
			for (int i = 0; i < e->nb; i++) {
				int v = 0;

				for (int b = 0; b < 8; b++)
					v = v << 1 | samples[si++];
				got[i] = v;
			}
			if (chip) {
				if (e->n >= 0)
					ref_ccur = (unsigned char)e->n;
				for (int i = 0; i < e->nb; i++) {
					int want = ref_chip[ref_ccur++];

					if (got[i] != want) {
						run_chip_bad++;
						FAIL("%s: read of the chip %#x+%d: bus %#04x, the chip's reference %#04x", name, e->addr, i,
						     got[i], want);
						break;
					}
				}
				continue;
			}
			if (e->n >= 0)
				REF[n].cursor = (unsigned char)e->n;
			for (int i = 0, said = 0; i < e->nb; i++) {
				int want = ref_read(n);

				if (got[i] != want) {
					bad_bytes++;
					if (!said++) {
						run_bad++;
						FAIL("%s: read %#x+%d: bus %#04x, reference %#04x", name, e->addr, i, got[i], want);
					}
				}
			}
		}
	}
	xn = 0;
	qn = 0;
}

static void check_state(const char *name)
{
	for (int n = 0; n < 2; n++) {
		struct inst *b = E(n);
		struct rinst *r = &REF[n];

		if (memcmp(b->data, r->data, 640))
			FAIL("%s: bank %d data differs", name, n);
		if (memcmp(b->wr_flags, r->wr, 32))
			FAIL("%s: bank %d wr_flags differ", name, n);
		if (memcmp(b->rd_flags, r->rd, 32))
			FAIL("%s: bank %d rd_flags differ", name, n);
		if (b->cursor != r->cursor)
			FAIL("%s: bank %d cursor %#x, reference %#x", name, n, b->cursor, r->cursor);
		if (b->unlock_level != r->level)
			FAIL("%s: bank %d level %#x, reference %#x", name, n, b->unlock_level, r->level);
		if (r->wp && !b->write_pending)
			FAIL("%s: bank %d write_pending not set after a write", name, n);
	}
	if (hdr.wp_refused != ref_refused)
		FAIL("%s: wp_refused %u, reference %u", name, hdr.wp_refused, ref_refused);
	if (gpio34 != (ref_isa0 ? 0 : 1))
		FAIL("%s: GPIO34 %d with level %#x", name, gpio34, ref_isa0);
}

static unsigned char a0_default;		/* C: the A0h address data_init leaves (SFP-A0-CHIP: OFF) */

static void chip_reset(int on)
{
	chip_on = on;
	chip_addr = 0x50;
	chip_nak = 0;
	c_low = c_ack = c_sel = c_bits = c_sh = 0;
	c_st = C_IDLE;
	eng_in_chip = 0;
	for (int i = 0; i < 256; i++)
		chip_mem[i] = ref_chip[i] = (unsigned char)rand();
	c_cur = ref_ccur = 0;
}

static void load(unsigned seed)
{
	srand(seed);
	memset(sim_region, 0, sizeof sim_region);	/* mod_sfp_i2c's init memsets the region before it starts the engine */
	data_init();
	a0_default = E(0)->i2c_addr;
	if (a0_default < 0x80 || E(1)->i2c_addr < 0x80)
		FAIL("data_init: A0h at %#x, A2h at %#x — both must start OFF (an address >= 0x80: SFP-A0-CHIP, SFP-TC-SHARE)",
		     a0_default, E(1)->i2c_addr);
	E(0)->i2c_addr = 0x50;				/* the boot's `sfp_i2c -d yes` on a census free / free: addr_set(0, 0x50) */
	E(1)->i2c_addr = 0x51;				/* and addr_set(1, 0x51) */
	a0_on = 1;
	chip_reset(0);
	sda = 1u << 7;
	scl = 1u << 8;
	memset(REF, 0, sizeof REF);
	REF[0].addr = 0x50;
	REF[1].addr = 0x51;
	ref_isa0 = 0;
	hdr.isa0write = 0;
	ref_refused = 0;
	hdr.wp_refused = 0;
	gpio34 = 1;					/* mod_sfp_i2c's init drives GPIO34 high (locked) */
	for (int n = 0; n < 2; n++)
		for (int i = 0; i < 640; i++) {
			E(n)->data[i] = REF[n].data[i] = (unsigned char)rand();
		}
	E(1)->data[0x7F] = REF[1].data[0x7F] = 0;	/* page 0 */
	E(1)->data[0x7E] = REF[1].data[0x7E] = 0;
	((struct region *)sim_region)->processing_enable = 1;
}

static int pw_bytes[5] = { 0x7B, 0x7E, 0x75, 0x5D, 0x4F };

/* W: the same wp[] byte in the engine's region (what mod_sfp_i2c's wp ioctls write) and in the reference */
static void protect(int n, int addr, unsigned char mask)
{
	E(n)->wp[addr] = mask;
	REF[n].prot[addr] = mask;
}

/* the Lantiq SDK's sfp_eeprom.sh set: `-i 0 -l 128 -p 1` (A0h 0-127), `-i 256 -l 128 -p 1` (A2h 0-127), `-i 366 -p 2 -m 0x87`
 * (A2h 110: bits 7, 2, 1, 0 kept) */
static void protect_sdk(void)
{
	for (int i = 0; i < 128; i++) {
		protect(0, i, 0xFF);
		protect(1, i, 0xFF);
	}
	protect(1, 110, 0x87);
}

/*@ C (SFP-A0-CHIP, TASKS #640 / W842): a physical EEPROM answers 0x50 on the host's wires. The traffic is the host's: A0h reads and
 * writes go to the chip, A2h (and its password) to the engine. engine_a0 < 0: the engine as data_init left it (no `-d yes` has
 * set an address — the daemon's or any processing enable before it); otherwise that address (0xFF: the `-d yes` that found the
 * chip switched A0h off; 0x50: the positive control — the oracle-era default, or a `-d yes` that left it on). */
static void chip_traffic(const char *name, int engine_a0)
{
	int r1[] = { 0x10, 0x01, 0x02, 0x03 }, r2[] = { 0x7E, 0xAA, 0x55 }, a2w[] = { 0x80, 0x31, 0x32 }, a0w[] = { 0x60, 0x99 };

	chip_reset(1);
	a0_on = 0;
	if (engine_a0 >= 0)
		E(0)->i2c_addr = (unsigned char)engine_a0;
	else
		E(0)->i2c_addr = a0_default;
	t_read(0x50, 0x00, 96);			/* the host identifies the module: A0h from the chip */
	t_read(0x51, 0x60, 16);			/* the live values: A2h from the engine */
	t_write(0x50, r1, 4);
	t_read(0x50, 0x0E, 8);
	t_read(0x50, -1, 4);			/* current address: the chip's own cursor */
	t_write(0x51, pw_bytes, 5);
	t_write(0x51, a2w, 3);
	t_write(0x50, r2, 3);			/* wraps at 0x7F -> 0x80 in the chip */
	t_write(0x50, a0w, 2);			/* what an unlocked A0h write would be on the engine: here the chip's */
	t_read(0x51, 0x00, 32);
	t_read(0x50, 0xF8, 16);			/* the chip wraps at 256 */
	run(name, 1);
	for (int k = 0; k < 10; k++) {
		int addr = 0x50 + (rand() & 1), off = rand() & 0xFF;

		if (addr == 0x51 && off >= 0x74 && off <= 0x7E)
			off = 0x40;			/* keep the A2h level */
		if (rand() % 3) {
			t_read(addr, (rand() % 4) ? off : -1, 1 + rand() % 24);
		} else {
			int b[9], nb = 2 + rand() % 7;

			b[0] = off;
			for (int i = 1; i < nb; i++)
				b[i] = rand() & 0xFF;
			t_write(addr, b, nb);
		}
	}
	run(name, 1);
	check_state(name);				/* bank 0 untouched (REF[0] saw no transaction), bank 1 per the reference */
	if (memcmp(chip_mem, ref_chip, 256))
		FAIL("%s: the chip's memory differs from its reference", name);
	if (eng_in_chip)
		FAIL("%s: the engine drove SDA %lu time(s) inside a transaction addressed to the chip", name, eng_in_chip);
	if (E(0)->i2c_addr != (engine_a0 >= 0 ? (unsigned char)engine_a0 : a0_default))
		FAIL("%s: the engine changed its own A0h address (%#x)", name, E(0)->i2c_addr);
	chip_reset(0);
	a0_on = 1;
}

/*@ SH (SFP-TC-SHARE, W1291, W1298) — evidence the clauses below may produce; anything else counted is false evidence */
static unsigned long sh_cont_ok, sh_foreign_ok, sh_free_ok, sh_und_ok;
static unsigned long sh_sum(const u32 *v) { return (unsigned long)v[0] + v[1]; }

#define SH_ALLOW(stmt) do { \
	unsigned long c0 = sh_sum(hdr.contention), f0_ = sh_sum(hdr.foreign_ack), l0 = sh_sum(hdr.listen_free), \
		      j0 = sh_sum(hdr.listen_undecided); \
	stmt; \
	sh_cont_ok += sh_sum(hdr.contention) - c0; sh_foreign_ok += sh_sum(hdr.foreign_ack) - f0_; \
	sh_free_ok += sh_sum(hdr.listen_free) - l0; sh_und_ok += sh_sum(hdr.listen_undecided) - j0; \
} while (0)

/* what bank n answers now (the engine never writes the host's i2c_addr: hdr.bank is its decision; a request the host made since
 * the engine last looked counts from now, as the engine's next bank_of takes it) */
static u8 BANK(int n)
{
	bank_sync(n);
	return (u8)hdr.bank[n];
}

static void sh_listen_chip(const char *tag)
{
	char name[160];
	u32 fa = hdr.foreign_ack[0], lf = hdr.listen_free[0];

	snprintf(name, sizeof name, "%sSH LISTEN beside a physical EEPROM", tag);
	load(51);
	chip_reset(1);
	a0_on = 0;
	E(0)->i2c_addr = SFP_TC_LISTEN | 0x50;
	t_read(0x50, 0x00, 96);			/* the chip answers, the engine listens */
	t_read(0x51, 0x60, 16);			/* A2h: the engine's */
	t_read(0x50, 0x10, 8);
	t_read(0x50, -1, 4);
	t_read(0x50, 0x40, 16);
	run(name, 1);
	check_state(name);
	if (eng_in_chip)
		FAIL("%s: the engine drove SDA %lu time(s) inside a transaction addressed to the chip", name, eng_in_chip);
	if (BANK(0) != SFP_TC_OFF || E(0)->i2c_addr != (SFP_TC_LISTEN | 0x50))
		FAIL("%s: bank 0 answers %#x (request %#x) after the chip's ACKs, want OFF with the host's request untouched", name,
		     BANK(0), E(0)->i2c_addr);
	if (hdr.foreign_ack[0] - fa != SFP_TC_FOREIGN_OFF || hdr.listen_free[0] != lf)
		FAIL("%s: %u foreign ACKs, %u 'free' — want %u in a row, then OFF, and no 'free'", name, hdr.foreign_ack[0] - fa,
		     hdr.listen_free[0] - lf, SFP_TC_FOREIGN_OFF);
	chip_reset(0);
	a0_on = 1;
}

static void sh_listen_free(const char *tag)
{
	char name[160];
	int w[] = { 0x60, 0x12, 0x34 };
	u32 lf = hdr.listen_free[0];

	snprintf(name, sizeof name, "%sSH LISTEN with nobody at 0x50", tag);
	load(53);
	E(0)->i2c_addr = SFP_TC_LISTEN | 0x50;
	a0_on = 0;
	t_read(0x50, 0x00, 8);			/* nobody acknowledges: NAKed, and decides "free" */
	run(name, 1);
	if (BANK(0) != 0x50 || hdr.listen_free[0] - lf != 1)
		FAIL("%s: bank 0 answers %#x, listen_free +%u after a NAKed address byte — want served at 0x50 after one", name,
		     BANK(0), hdr.listen_free[0] - lf);
	a0_on = 1;
	t_read(0x50, 0x00, 96);			/* served from the next transaction */
	t_write(0x51, pw_bytes, 5);
	t_write(0x50, w, 3);
	t_read(0x50, 0x5E, 8);
	t_read(0x51, 0x00, 16);
	run(name, 1);
	check_state(name);
}

/*@ W1298 F3: an address byte joined late (its eight bits seen, its START not) may say "free" — never "occupied" */
static void sh_listen_late(const char *tag, int with_chip)
{
	char name[160];
	u32 lf = hdr.listen_free[0], fa = hdr.foreign_ack[0];
	unsigned long long w0 = wake_ns, sn = stray_next;

	snprintf(name, sizeof name, "%sSH LISTEN joined late (first look in bit 7), %s", tag, with_chip ? "beside a chip" : "nobody");
	load(55);
	E(0)->i2c_addr = SFP_TC_LISTEN | 0x50;
	a0_on = 0;
	if (with_chip)
		chip_reset(1);
	wake_ns = tm == &FM ? 2000 : 6000;	/* B7's served bit-7 joins: the address is known, its START was not seen */
	stray_next = ~0ULL;			/* K: a stray wake before the START would make the join whole — not this clause */
	fail_quiet = with_chip;			/* the chip's reads are the chip's; only the decision matters here */
	t_read(0x50, 0x00, 8);
	if (with_chip) {
		t_read(0x50, 0x00, 8);
		t_read(0x50, 0x00, 8);
	}
	run(name, 1);
	fail_quiet = 0;
	wake_ns = w0;
	stray_next = sn;
	if (with_chip) {
		if (BANK(0) != (SFP_TC_LISTEN | 0x50) || hdr.foreign_ack[0] != fa || hdr.listen_free[0] != lf || eng_in_chip)
			FAIL("%s: bank 0 answers %#x, foreign +%u, free +%u, drove %lu — a late join must decide nothing beside a chip",
			     name, BANK(0), hdr.foreign_ack[0] - fa, hdr.listen_free[0] - lf, eng_in_chip);
		chip_reset(0);
	} else if (BANK(0) != 0x50 || hdr.listen_free[0] == lf) {
		FAIL("%s: bank 0 answers %#x — a late-joined, NAKed address byte must free the bank (F3)", name, BANK(0));
	}
	a0_on = 1;
}

/*@ W1298 F2: one foreign ACK, then nobody acknowledges (a chip in its write cycle, or a false sample): a clean NAK frees the bank */
static void sh_listen_unsure(const char *tag)
{
	char name[160];
	u32 lf = hdr.listen_free[0];

	snprintf(name, sizeof name, "%sSH LISTEN: one foreign ACK, then a NAK", tag);
	load(57);
	chip_reset(1);
	a0_on = 0;
	E(0)->i2c_addr = SFP_TC_LISTEN | 0x50;
	t_read(0x50, 0x00, 16);			/* the chip answers once */
	run(name, 1);
	chip_reset(0);				/* then nobody */
	t_read(0x50, 0x00, 16);
	run(name, 1);
	if (BANK(0) != 0x50 || hdr.listen_free[0] - lf != 1)
		FAIL("%s: bank 0 answers %#x — a NAK after one foreign ACK must free it (consecutive both ways)", name, BANK(0));
	a0_on = 1;
}

/* the collision guard: A0h SERVED at 0x50 beside a chip (a wrong "free", or the owner's forced emulation) — the first garbled
 * read sends the bank back to LISTEN, the chip's next two ACKs turn it OFF, then the chip alone */
static void sh_contention(const char *tag)
{
	char name[160];
	u32 c0 = hdr.contention[0], f0 = hdr.foreign_ack[0];

	snprintf(name, sizeof name, "%sSH SERVING beside a physical EEPROM (the collision guard)", tag);
	load(59);
	chip_reset(1);
	for (int i = 0; i < 256; i++)
		chip_mem[i] = ref_chip[i] = (unsigned char)(i * 37 + 11);	/* bytes with 1s where the engine's data has 0s */
	for (int i = 0; i < 128; i++)
		E(0)->data[i] = REF[0].data[i] = (unsigned char)~chip_mem[i];
	for (int k = 0; k < 3; k++)
		t_read(0x50, (unsigned char)(k * 16), 16);
	fail_quiet = 1;				/* the first read is garbled by design */
	run(name, 1);
	fail_quiet = 0;
	if (BANK(0) != SFP_TC_OFF || hdr.contention[0] - c0 != 1 || hdr.foreign_ack[0] - f0 != SFP_TC_FOREIGN_OFF)
		FAIL("%s: bank 0 answers %#x after contention +%u, foreign ACKs +%u — want LISTEN after the first, OFF after two "
		     "foreign ACKs in a row", name, BANK(0), hdr.contention[0] - c0, hdr.foreign_ack[0] - f0);
	a0_on = 0;
	eng_in_chip = 0;
	t_read(0x50, 0x00, 96);			/* from then on: the chip alone */
	t_read(0x51, 0x60, 16);
	t_read(0x50, 0x80, 32);
	run(name, 1);
	if (eng_in_chip)
		FAIL("%s: the engine drove SDA %lu time(s) in the chip's transactions after OFF", name, eng_in_chip);
	chip_reset(0);
	a0_on = 1;
}

/*@ W1298 F5: OFF is not "listening at 0x7F" — a repeated START to 7-bit address 0x7F that nobody acknowledges leaves an OFF bank
 * OFF (it once made it serve 0x7F) */
static void sh_off_final(const char *tag)
{
	char name[160];

	snprintf(name, sizeof name, "%sSH OFF is final (a repeated START to 0x7F)", tag);
	load(63);
	E(0)->i2c_addr = SFP_TC_OFF;
	start();
	tx_byte(0xA2);				/* 0x51 write: bank 1 serves */
	tx_byte(0x10);
	rstart();
	tx_byte(0xFF);				/* 0x7F read: nobody */
	stop();
	run(name, 1);
	if (BANK(0) != SFP_TC_OFF)
		FAIL("%s: bank 0 answers %#x after an unacknowledged 0x7F — OFF must stay OFF", name, BANK(0));
}

/*@ the collision guard must not take a late release for another device: TC2 held right before it releases SDA for a 1 in the
 * middle of a read, the pull-up rising slowly — at 400 kHz with a 300-ns rise, 2 us (a clock late: out of step, the held bit is
 * lost by construction) or 1.15 us (just before SCL rises); at 100 kHz with the standard-mode limit, a 1000-ns rise, 4 us (the
 * release lands in the last 0.7 us of the 4.7-us low phase, SDA still rising when SCL goes high). No contention may be counted
 * and the bank stays served; in step (`whole`) the read must also be served whole — W1298: not judging a release that came
 * too close to the rise (the release-timing rule) is what keeps the rest of the read, where the STOP discriminator alone would
 * end the serving at SDA's slow rise */
static void sh_late_release(const char *tag, const struct tm *speed, unsigned int rise, unsigned long long hold, int whole)
{
	char name[160];
	u32 c0 = hdr.contention[0];
	const struct tm *t0 = tm;

	snprintf(name, sizeof name, "%sSH late release (%s, TC2 held %llu ns mid-read, %u-ns rise)", tag, speed == &SM ? "100k" : "400k",
		 hold, rise);
	load(61);
	tm = speed;
	for (int i = 0; i < 128; i++)
		E(0)->data[i] = REF[0].data[i] = (unsigned char)(i & 1 ? 0x55 : 0xAA);
	rise_ns = rise;
	lrel_arm = 40;
	lrel_hold = hold;
	t_read(0x50, 0x00, 32);
	bad_bytes = 0;
	fail_quiet = 1;				/* the held bit: the router samples it while SDA is still rising */
	run(name, 1);
	fail_quiet = 0;
	if (whole && bad_bytes != 1)
		FAIL("%s: %u of 32 bytes wrong — want only the held bit's byte (the rest of the read served)", name, bad_bytes);
	rise_ns = rise_until = 0;
	lrel_arm = 0;
	tm = t0;
	if (hdr.contention[0] != c0 || BANK(0) != 0x50)
		FAIL("%s: %u contention(s) counted, bank 0 answers %#x — a late release taken for another device", name,
		     hdr.contention[0] - c0, BANK(0));
}

/*@ ---- RH (W1298 F4): TC2 held at a RANDOM moment of every read — the header's measured distribution (CPU1's exception entry:
 * median 0.8-2.0 us idle, 1.9-3.2 us busy, up to 4.4 us at the 99th percentile) — anywhere from the START to the last clock,
 * address byte and its ACK included */
static unsigned long long rh_hold(void)
{
	int r = rand() % 100;

	return r < 70 ? 800 + rand() % 1200 : r < 95 ? 1900 + rand() % 1300 : 3200 + rand() % 1200;
}

/* the window of the queued read: from its START to its last SCL fall (the queue's times, as run() will play them) */
static void rh_window(unsigned long long *a, unsigned long long *b)
{
	unsigned long long t = T + 1000;

	*a = t;
	*b = t;
	for (int i = 0; i < qn; i++) {
		if (Q[i].k == OP_WAIT)
			t += Q[i].ns;
		if (Q[i].k == OP_SCL && !Q[i].v)
			*b = t;
	}
}

/*@ one read with one hold at a random moment; returns what the router saw: 0 exact, 1 NAKed, 2 a wrong byte (a held read may be
 * either — the callers bound how often, W1307). After it the reference's cursor follows the engine's: a held read leaves the cursor
 * wherever the router's clocks took it */
static int rh_read(const char *name, int addr, int nb)
{
	unsigned long long a, b;
	unsigned long n0 = run_nak, b0 = run_bad;

	t_read(addr, (rand() % 3) ? rand() & 0x7F : -1, nb);
	rh_window(&a, &b);
	stall_from = a + (unsigned long long)rand() % (b - a + 1);
	stall_to = stall_from + rh_hold();
	fail_quiet = 1;
	run(name, 1);
	fail_quiet = 0;
	stall_from = stall_to = 0;
	REF[addr - 0x50].cursor = E(addr - 0x50)->cursor;
	return run_nak != n0 ? 1 : run_bad != b0 ? 2 : 0;
}

static unsigned long rh_off_chipless, rh_reads_chipless, rh_cont_chipless, rh_listen_chipless, rh_held_reads;

/* RH-a: no chip; bank 0 serving at 0x50, bank 1 at 0x51; n reads of either with a hold each: a bank must never be OFF, and a
 * clean read at the end is served exactly (a false return to LISTEN would cost one NAKed read, never the bank) */
static void rh_chipless(const char *tag, int listen_start, int n)
{
	char name[160];
	u32 c0 = hdr.contention[0] + hdr.contention[1], h0 = hdr.held, f0 = hdr.foreign_ack[0] + hdr.foreign_ack[1];
	int served = 0, lost = 0, lis_acked = 0;
	/*@ W1307: the router's result, bounded by the r682 engine's on this stimulus (W1307 P3b: NAKed + garbled of 5,000 one-hold
	 * reads — 1 at 100 kHz; 3,351 at 400 kHz minimum timing, 2,080 at 400 kHz 50 %, its join's instructions charged like ours) */
	unsigned long limit_ppm = tm == &SM ? 200 : tm == &FM ? 670200 : 416000;

	snprintf(name, sizeof name, "%sRH no chip, %s, %d reads each held at a random moment", tag,
		 listen_start ? "both banks LISTEN" : "both banks served", n);
	load(71);
	if (listen_start) {
		E(0)->i2c_addr = SFP_TC_LISTEN | 0x50;
		E(1)->i2c_addr = SFP_TC_LISTEN | 0x51;
	}
	for (int k = 0; k < n; k++) {
		int addr = 0x50 + (rand() & 1), was_lis = !!(BANK(addr - 0x50) & SFP_TC_LISTEN);
		int r = rh_read(name, addr, 1 + rand() % 16);

		if (was_lis) {
			lis_acked += r != 1;	/* a listening bank never answers: the router must see a NAK */
		} else {
			served++;
			lost += r != 0;
		}
		for (int m = 0; m < 2; m++) {
			if (BANK(m) == SFP_TC_OFF) {
				rh_off_chipless++;
				FAIL("%s: bank %d is OFF after read %d — a chip-less bank switched off", name, m, k);
				return;
			}
			if (BANK(m) & SFP_TC_LISTEN)
				rh_listen_chipless++;
		}
	}
	rh_reads_chipless += (unsigned long)n;
	if (lis_acked)
		FAIL("%s: %d read(s) of a listening bank not NAKed", name, lis_acked);
	if ((unsigned long)lost * 1000000ul > limit_ppm * (unsigned long)(served ? served : 1) + (tm == &SM ? 1000000ul : 0))
		FAIL("%s: %d of %d served reads NAKed or garbled — more than the r682 engine (%lu ppm)", name, lost, served, limit_ppm);
	printf("RH %s: %d of %d served reads NAKed or garbled\n", name, lost, served);
	rh_cont_chipless += hdr.contention[0] + hdr.contention[1] - c0;
	rh_held_reads += hdr.held - h0;
	if (hdr.foreign_ack[0] + hdr.foreign_ack[1] != f0)
		FAIL("%s: %u foreign ACK(s) counted on a bus with no chip", name, hdr.foreign_ack[0] + hdr.foreign_ack[1] - f0);
	/* two clean reads (the first may be a LISTEN bank's NAK that frees it), then everything served = REF */
	a0_on = 0;
	fail_quiet = 1;
	t_read(0x50, 0x00, 4);
	t_read(0x51, 0x00, 4);
	run(name, 1);
	fail_quiet = 0;
	a0_on = 1;
	if (BANK(0) != 0x50 || BANK(1) != 0x51)
		FAIL("%s: after the holds and a clean read each, banks answer %#x / %#x — want 0x50 / 0x51", name, BANK(0), BANK(1));
}

/* RH-b: a chip at 0x50; bank 0 SERVED there (a wrong "free") — reads held at random moments: the bank must reach OFF, and once it
 * has left serving the engine never drives inside the chip's transactions again */
static void rh_chip(const char *tag, int n)
{
	char name[160];
	int k, left = -1;
	unsigned long drove = 0, chip_lost = 0;

	snprintf(name, sizeof name, "%sRH a chip at 0x50, bank 0 served beside it, reads held at random moments", tag);
	load(73);
	chip_reset(1);
	a0_on = 0;
	for (k = 0; k < n && BANK(0) != SFP_TC_OFF; k++) {
		unsigned long e0 = eng_in_chip, cb0 = run_chip_bad + run_nak;

		if (left < 0 && k >= 20) {
			FAIL("%s: bank 0 still serving beside the chip after %d reads — the collision guard never fired", name, k);
			break;
		}

		rh_read(name, 0x50, 1 + rand() % 16);
		if (left >= 0) {
			drove += eng_in_chip - e0;
			chip_lost += run_chip_bad + run_nak - cb0;
		}
		if (left < 0 && BANK(0) != 0x50)
			left = k;
	}
	if (BANK(0) != SFP_TC_OFF)
		FAIL("%s: bank 0 answers %#x after %d reads — never reached OFF beside the chip", name, BANK(0), n);
	if (drove)
		FAIL("%s: the engine drove SDA %lu time(s) in the chip's transactions after it stopped serving (read %d)", name, drove,
		     left);
	if (chip_lost)
		FAIL("%s: %lu read(s) of the chip NAKed or wrong after the bank stopped serving — the chip alone answers then", name,
		     chip_lost);
	printf("RH %-6s chip at 0x50: bank 0 left serving at read %d, OFF at read %d\n", tag, left, k);
	chip_reset(0);
	a0_on = 1;
}

/* at 100 and 400 kHz with the measured wake (0.4 us): the listen decisions rest on address bytes seen whole (occupied) or at least
 * their eight bits (free) */
static void share_scenarios(const char *tag)
{
	static const struct tm *const speeds[] = { &SM, &FM };
	const struct tm *t0 = tm;
	unsigned long long w0 = wake_ns;
	char t[96];

	for (int i = 0; i < 2; i++) {
		tm = speeds[i];
		wake_ns = 400;
		snprintf(t, sizeof t, "%s%s ", tag, i ? "400k" : "100k");
		SH_ALLOW(sh_listen_chip(t));
		SH_ALLOW(sh_listen_free(t));
		SH_ALLOW(sh_listen_late(t, 0));
		SH_ALLOW(sh_listen_late(t, 1));
		SH_ALLOW(sh_listen_unsure(t));
		SH_ALLOW(sh_contention(t));
	}
	SH_ALLOW(sh_off_final(tag));
	SH_ALLOW(sh_late_release(tag, &FM, 300, 2000, 0));	/* a clock late: out of step */
	SH_ALLOW(sh_late_release(tag, &FM, 300, 1150, 1));	/* in step, just before SCL rises */
	SH_ALLOW(sh_late_release(tag, &SM, 1000, 4000, 1));	/* standard mode's rise limit, in step */
	tm = t0;
	wake_ns = w0;
}

/*@ CT (W1298 B1): the engine's own instruction time charged (the cost model), NO hold anywhere, at 1x / 2x / 3x the target's time
 * per instruction (TC2 alone; the pipeline shared with a busy Linux CPU): a served chip-less bank serves every read exactly and
 * never calls itself held; a listening chip-less bank serves after the router's first unacknowledged read; beside a chip a served
 * bank's guard fires and the bank ends OFF. The first version of the hold detector (a fixed 0.3 us between two looks) was held in
 * every transaction on the SoC: the join alone ran 305-507 instructions between two looks (W1298 §8.2) */
/*@ the collision guard fired beside a chip and the bank fell silent: OFF (two foreign ACKs on address bytes seen whole), or —
 * W1307, measured cost: at 400 kHz minimum timing with the pipeline shared three ways the engine's first look after a START comes
 * past t_HD;STA (0.6 us), every later address byte is joined late, and a foreign ACK on a byte whose START was unseen never counts
 * (F3, by design) — still LISTENING (it never drives) with those late joins counted. Anything else fails. */
static int guard_silenced(u32 c0, u32 jl0)
{
	if (hdr.contention[0] == c0)
		return 0;
	if (BANK(0) == SFP_TC_OFF)
		return 1;
	return BANK(0) == (SFP_TC_LISTEN | 0x50) && hdr.joined_late != jl0;
}

static void ct_case(const char *tag, unsigned int factor)
{
	char name[160];
	u32 h0, lf0, c0, jl0;

	ins_factor = factor;
	snprintf(name, sizeof name, "%sCT %ux instruction time, no hold: served, no chip", tag, factor);
	load(81);
	h0 = hdr.held;
	for (int k = 0; k < 40; k++) {
		t_read(0x50 + (k & 1), (k * 7) & 0x7F, 1 + k % 16);
		run(name, 1);
	}
	check_state(name);
	if (hdr.held != h0)
		FAIL("%s: %u transaction(s) called themselves held — the detector trips on the engine's own time", name, hdr.held - h0);
	snprintf(name, sizeof name, "%sCT %ux instruction time, no hold: LISTEN, no chip", tag, factor);
	load(83);
	E(0)->i2c_addr = SFP_TC_LISTEN | 0x50;
	lf0 = hdr.listen_free[0];
	a0_on = 0;
	t_read(0x50, 0x00, 4);
	run(name, 1);
	a0_on = 1;
	if (BANK(0) != 0x50 || hdr.listen_free[0] - lf0 != 1)
		FAIL("%s: bank 0 answers %#x after the router's first unacknowledged read — want served", name, BANK(0));
	snprintf(name, sizeof name, "%sCT %ux instruction time, no hold: served beside a chip", tag, factor);
	load(85);
	chip_reset(1);
	for (int i = 0; i < 256; i++)
		chip_mem[i] = ref_chip[i] = (unsigned char)(i * 37 + 11);
	for (int i = 0; i < 128; i++)
		E(0)->data[i] = REF[0].data[i] = (unsigned char)~chip_mem[i];
	c0 = hdr.contention[0];
	jl0 = hdr.joined_late;
	for (int k = 0; k < 3; k++)
		t_read(0x50, (unsigned char)(k * 16), 16);
	fail_quiet = 1;
	run(name, 1);
	fail_quiet = 0;
	if (!guard_silenced(c0, jl0))
		FAIL("%s: bank 0 answers %#x, contention +%u — the guard must fire and the bank end OFF", name, BANK(0),
		     hdr.contention[0] - c0);
	chip_reset(0);
	ins_factor = 1;
}

static void ct_scenarios(void)
{
	static const struct tm *const speeds[] = { &SM, &FM, &SYM400 };
	static const char *const names[] = { "100k ", "400k ", "400k50 " };
	const struct tm *t0 = tm;

	for (int i = 0; i < 3; i++)
		for (unsigned int f = 1; f <= 3; f++) {
			tm = speeds[i];
			wake_ns = 400;
			SH_ALLOW(ct_case(names[i], f));
		}
	tm = t0;
}

/* RH, once (not per pass): thousands of held reads */
/*@ RS (W1298 B1): the hold SWEPT across a whole read, start by start (20-50 ns apart), no chip, bank 0 served with 0xFF (every bit
 * a release the guard judges): wherever TC2 is held — over the address byte's ACK (the engine then ACKs at or after the ninth
 * clock's rise: the router saw a NAK and sets up its STOP), inside a bit's eight-read sample (a later clock's router ACK), over a
 * release — no contention may be counted and the bank stays served. (A hold that hides a clock while the engine drives a 0
 * keeps driving it into whatever the router does next — that is the hold, not a decision the engine can avoid; the one it can
 * avoid is RA's.) The random RH reads meet these moments about once in 2,000 */
static void rs_sweep(const char *tag, const struct tm *speed, unsigned long long hold, unsigned int step)
{
	char name[160];
	u32 c0 = hdr.contention[0];
	unsigned long long a, b, off;
	unsigned long reads = 0;

	snprintf(name, sizeof name, "%sRS hold %llu ns swept across a read every %u ns, no chip", tag, hold, step);
	tm = speed;
	load(75);
	for (int i = 0; i < 128; i++)
		E(0)->data[i] = REF[0].data[i] = 0xFF;	/* every bit a release the guard judges */
	for (off = 0;; off += step) {
		t_read(0x50, 0x00, 2);
		rh_window(&a, &b);
		if (a + off > b) {
			qn = 0;
			break;
		}
		stall_from = a + off;
		stall_to = stall_from + hold;
		fail_quiet = 1;
		run(name, 1);
		fail_quiet = 0;
		stall_from = stall_to = 0;
		reads++;
		if (BANK(0) == SFP_TC_OFF) {
			FAIL("%s: bank 0 OFF with the hold %llu ns into the read", name, off);
			return;
		}
	}
	if (hdr.contention[0] != c0)
		FAIL("%s: %u contention(s) in %lu reads on a bus with no chip — a hold read as another device", name,
		     hdr.contention[0] - c0, reads);

	a0_on = 0;
	fail_quiet = 1;
	t_read(0x50, 0x00, 4);
	run(name, 1);
	fail_quiet = 0;
	a0_on = 1;
	if (BANK(0) != 0x50)
		FAIL("%s: bank 0 answers %#x after the sweep and a clean read — want 0x50", name, BANK(0));
}

/* the queued transaction's n-th SCL rise / fall (the START's own fall is the first fall) */
static unsigned long long q_edge_n(int rise, int n)
{
	unsigned long long t = T + 1000;

	for (int i = 0; i < qn; i++) {
		if (Q[i].k == OP_WAIT)
			t += Q[i].ns;
		if (Q[i].k == OP_SCL && Q[i].v == rise && !--n)
			return t;
	}
	return 0;
}

/*@ RA (W1298): TC2 held from just after an address byte's eighth SCL fall to around the ninth clock's rise — resuming from 60 ns
 * before it to 400 ns after, 5 ns apart. Resuming after the rise the engine reaches its ACK with SCL already high: the router has
 * sampled a NAK and sets up its STOP — the engine must not ACK then: the drive itself, SDA pulled low under a high SCL, is a START
 * condition every other device on the bus sees, and serving after it holds a driven 0 (0x7F's first bit) under the router's STOP.
 * Resuming just before it, the ACK can land with the rise itself (the check, then the drive): the router may sample a NAK and set
 * up its STOP under the engine's first release (0xFF) — the router ending the read, never another device. Two address bytes
 * (W1307 third look): a repeated START's (the ordinary ACK: the hold from 20 ns after the fall) and a current-address read's
 * first (the early ACK, driven at the fall: the hold from 60 ns, after the drive — a hold AT the drive is clause RE's) */
static void ra_late_ack(const char *tag, const struct tm *speed)
{
	char name[160];
	u32 c0;
	unsigned long sb0 = stop_blocked, es = 0;

	snprintf(name, sizeof name, "%sRA held over the address ACK's rise", tag);
	tm = speed;
	load(77);
	c0 = hdr.contention[0];
	for (int sr = 0; sr < 2; sr++)
		for (int pat = 0; pat < 2; pat++) {
			for (int i = 0; i < 128; i++)
				E(0)->data[i] = REF[0].data[i] = pat ? 0xFF : 0x7F;
			for (int d = -60; d <= 400; d += 5) {
				unsigned long long fall8, rise9;

				if (sr) {
					t_read(0x50, 0x10, 2);	/* the re-addressed byte: falls 1 (START) + 9 + 9 + 1 (Sr), then its 8th */
					fall8 = q_edge_n(0, 28);
					rise9 = q_edge_n(1, 28);
				} else {
					t_read(0x50, -1, 2);	/* the current address: the first address byte is the read */
					fall8 = q_edge_n(0, 9);
					rise9 = q_edge_n(1, 9);
				}
				stall_from = fall8 + (sr ? 20 : 60);
				stall_to = rise9 + d;
				fail_quiet = 1;
				{
					unsigned long e0 = eng_start;

					run(name, 1);
					if (d >= 50)	/* resumed well after the rise: an ACK drive now would be a START */
						es += eng_start - e0;
				}
				fail_quiet = 0;
				stall_from = stall_to = 0;
			}
		}
	if (es)
		FAIL("%s: the engine pulled SDA low under a high SCL %lu time(s) after resuming past the ninth clock's rise — a START "
		     "condition on the bus, not an ACK", name, es);
	if (stop_blocked != sb0 || hdr.contention[0] != c0 || BANK(0) != 0x50)
		FAIL("%s: the engine held SDA low under %lu router STOP(s), contention +%u, bank 0 answers %#x — no ACK once the ninth "
		     "clock has risen, and the router's STOP is not another device", name, stop_blocked - sb0, hdr.contention[0] - c0,
		     BANK(0));
}

/*@ RE (W1307 third look, (b)): the EARLY ACK's guards, TC2 held at the drive itself — right BEFORE the store that drives (0.1-3 us:
 * the drive then lands after the ninth clock's rise, E_LATE, or after its fall) or right AFTER it (an away between the drive and
 * ack(), long enough to hide the ninth clock). Current-address reads of 0x7F / 0xFF, no chip, both banks served, 400 kHz minimum
 * timing / 50 % and 100 kHz, 1x and 3x; one hold per read, so the rest runs in step. Before the drive: holds up to the first data
 * bit's rise less 0.3 us; after it: holds shorter than a clock period (a longer one with SDA driven keeps it low under the next
 * rise on any engine — a drive cannot be taken back while TC2 is held, nor the engine's own work after it: limit (a)).
 * Every read is answered right or not at all: each byte the router reads is the bank's or 0xFF (a released bus), no router STOP
 * held low, no contention, the bank served */
static void re_case(const char *tag, const struct tm *speed, unsigned int f)
{
	char name[160];
	u32 c0;
	unsigned long sb0 = stop_blocked, runs = 0, acked = 0, wrong = 0;
	unsigned int bad_v = 0, bad_h = 0;
	int bad_post = 0;

	snprintf(name, sizeof name, "%sRE TC2 held at the early ACK's drive, %ux", tag, f);
	tm = speed;
	load(79);
	ins_factor = f;
	c0 = hdr.contention[0];
	for (int pat = 0; pat < 2; pat++) {
		unsigned char v = pat ? 0xFF : 0x7F;

		for (int i = 0; i < 640; i++)
			E(0)->data[i] = REF[0].data[i] = v;
		for (int post = 0; post < 2; post++) {
			unsigned int step = post ? 100 : 20, cap = post ? (unsigned int)(speed->low + speed->high) - 1 :
								   (unsigned int)(2 * speed->low + speed->high) - 300;

			for (unsigned int h = step; h <= cap; h += step) {
				t_read(0x50, -1, 2);
				dset_arm = 1;
				dset_pre = post ? 0 : h;
				dset_post = post ? h : 0;
				fail_quiet = 1;
				run(name, 1);
				fail_quiet = 0;
				dset_arm = 0;
				dset_pre = dset_post = 0;
				runs++;
				if (sn >= 1 && !samples[0]) {
					acked++;
					for (int b = 0; b < 2 && 1 + 9 * b + 8 <= sn; b++) {
						unsigned int got = 0;

						for (int k = 0; k < 8; k++)
							got = got << 1 | (unsigned int)samples[1 + 9 * b + k];
						if (got != v && got != 0xFF && !wrong++) {
							bad_v = got;
							bad_h = h;
							bad_post = post;
						}
					}
				}
			}
		}
	}
	ins_factor = 1;
	printf("%s: %lu reads, %lu ACKed, %lu bytes answered wrong, router STOPs held low +%lu\n", name, runs, acked, wrong,
	       stop_blocked - sb0);
	if (wrong || stop_blocked != sb0 || hdr.contention[0] != c0 || BANK(0) != 0x50)
		FAIL("%s: %lu byte(s) answered wrong (first %#x, held %u ns %s the drive), %lu router STOP(s) held low, contention +%u, "
		     "bank 0 %#x — a read is answered right or not at all", name, wrong, bad_v, bad_h, bad_post ? "after" : "before",
		     stop_blocked - sb0, hdr.contention[0] - c0, BANK(0));
}

/*@ RW (W1307 third look): a write's data-byte ACK when TC2 is held from just after that byte's eighth SCL fall (0-60 ns, 10 ns
 * apart: before the engine can have driven its ACK — a hold over a drive keeps it on any engine) for a clock period and more (the
 * ninth clock gone by before the engine looks again), no chip, 400 kHz minimum timing / 50 %, 1x and 3x: the engine never pulls
 * SDA low under a bit the router drives as 1 nor under its STOP (the router saw a NAK and STOPs: an ACK driven a clock late holds
 * that STOP low, or lands in the router's next byte — data written wrong, to us or to anyone). Refusing is what is left */
static void rw_case(const char *tag, const struct tm *speed, unsigned int f)
{
	char name[160];
	unsigned long c0 = m_clobber, sb0 = stop_blocked, runs = 0;
	static const int wb[4] = { 0x20, 0xFF, 0xFF, 0xFF };

	snprintf(name, sizeof name, "%sRW TC2 held over a written byte's ACK, %ux", tag, f);
	tm = speed;
	load(83);
	ins_factor = f;
	for (int byte = 1; byte <= 2; byte++)
		for (unsigned long long h = speed->low + speed->high; h <= 2 * speed->low + speed->high; h += 100)
			for (unsigned long long d = 0; d <= 60; d += 10) {
				unsigned long long f8;

				t_write(0x50, wb, 4);
				f8 = q_edge_n(0, 1 + 9 * byte + 8);
				stall_from = f8 + d;
				stall_to = stall_from + h;
				fail_quiet = 1;
				run(name, 1);
				fail_quiet = 0;
				stall_from = stall_to = 0;
				runs++;
			}
	ins_factor = 1;
	printf("%s: %lu writes, %lu router bit(s) pulled low, router STOPs held low +%lu\n", name, runs, m_clobber - c0,
	       stop_blocked - sb0);
	if (m_clobber != c0 || stop_blocked != sb0)
		FAIL("%s: the engine pulled SDA low under %lu bit(s) the router drove as 1 and held %lu router STOP(s) low — an ACK "
		     "driven after the ninth clock", name, m_clobber - c0, stop_blocked - sb0);
}

/*@ RX (W1307 third look, (9)): a hidden clock turns any of 0xA0-0xA3 into another — 0xA2 ACKed by a device at 0x51 reads 0xA0,
 * 0xA1 NAKed (a chip busy in a write cycle) reads 0xA3, 0xA2 NAKed reads 0xA1, 0xA1 ACKed reads 0xA2. A chip at one address and
 * our bank at the other (the chip's address OFF in the other bank), only the CHIP addressed, TC2 held for a phase or more at every
 * moment of the address byte (20-100 ns apart): the engine never drives SDA — every transaction is someone else's */
static void rx_case(const char *tag, const struct tm *speed, unsigned long long hold, unsigned int step, int caddr, int cnak,
		    const char *what)
{
	char name[200];
	unsigned long d0, runs = 0, bad_runs = 0;
	long first = -1;
	unsigned long long a, b;
	int ours = caddr ^ 1, ob = caddr == 0x50 ? 0 : 1;

	snprintf(name, sizeof name, "%sRX %s, held %llu ns across the address byte", tag, what, hold);
	tm = speed;
	load(81);
	chip_reset(1);
	chip_addr = caddr;
	chip_nak = cnak;
	E(ob)->i2c_addr = SFP_TC_OFF;		/* the chip's address: the census found it (OFF), our bank at the other one */
	E(!ob)->i2c_addr = (u8)ours;
	a0_on = ours == 0x50;
	d0 = eng_drive;
	for (unsigned long long off = 0;; off += step) {
		static const int wb[2] = { 0x10, 0x5A };
		unsigned long dr = eng_drive;

		if (caddr == 0x50 || cnak)
			t_read(caddr, -1, 1);		/* 0xA1 */
		if (caddr == 0x51)
			t_write(caddr, wb, 2);		/* 0xA2 */
		a = T + 1000;
		b = a;
		for (int i = 0; i < qn; i++)
			if (Q[i].k == OP_WAIT)
				b += Q[i].ns;
		if (off > b - a) {
			qn = 0;
			xn = 0;
			break;
		}
		stall_from = a + off;
		stall_to = stall_from + hold;
		fail_quiet = 1;
		run(name, 0);
		fail_quiet = 0;
		stall_from = stall_to = 0;
		runs++;
		if (eng_drive != dr && !bad_runs++)
			first = (long)off;
	}
	chip_reset(0);
	printf("%s: %lu transactions, %lu with an engine drive\n", name, runs, bad_runs);
	if (eng_drive != d0)
		FAIL("%s: the engine drove SDA in %lu of %lu transactions (first with the hold %ld ns in) — someone else's transaction "
		     "answered", name, bad_runs, runs, first);
}

/*@ RF (W1298 §9 F12): a router that sends the address from an interrupt after "START sent" (Linux i2c-mv64xxx: Marvell Armada,
 * Allwinner) holds SCL low longer after every START — 1.5x to 5x a low phase extra, no hold anywhere, the engine's own time at 1x
 * and 3x: a listening bank with nobody there frees at the router's first read, a served chip-less bank serves every read and calls
 * nothing held, and beside a chip a served bank's guard fires and the bank ends OFF. Measured, that low was a hold in every
 * transaction: a listening bank never freed (the reviewer's s_probe2, first low x2.5-x5) */
static void rf_case(const char *tag, const struct tm *speed, unsigned int factor, unsigned int pct)
{
	char name[192];
	u32 h0, lf0, c0, jl0;

	tm = speed;
	ins_factor = factor;
	start_low_extra = speed->low * pct / 100;
	snprintf(name, sizeof name, "%sRF START's low +%u%%, %ux: LISTEN, no chip", tag, pct, factor);
	load(93);
	E(0)->i2c_addr = SFP_TC_LISTEN | 0x50;
	lf0 = hdr.listen_free[0];
	a0_on = 0;
	t_read(0x50, 0x00, 4);
	run(name, 1);
	a0_on = 1;
	if (BANK(0) != 0x50 || hdr.listen_free[0] - lf0 != 1)
		FAIL("%s: bank 0 answers %#x after the router's first read — want served (free +%u)", name, BANK(0), hdr.listen_free[0] - lf0);
	snprintf(name, sizeof name, "%sRF START's low +%u%%, %ux: served, no chip", tag, pct, factor);
	load(94);
	h0 = hdr.held;
	for (int k = 0; k < 20; k++) {
		t_read(0x50 + (k & 1), (k * 11) & 0x7F, 1 + k % 8);
		run(name, 1);
	}
	t_read(0x50, -1, 4);				/* a current-address read too */
	run(name, 1);
	if (hdr.held != h0)
		FAIL("%s: %u transaction(s) called themselves held — the router's own START low read as a hold", name, hdr.held - h0);
	snprintf(name, sizeof name, "%sRF START's low +%u%%, %ux: served beside a chip", tag, pct, factor);
	load(95);
	chip_reset(1);
	for (int i = 0; i < 128; i++)
		E(0)->data[i] = REF[0].data[i] = (unsigned char)~chip_mem[i];
	c0 = hdr.contention[0];
	jl0 = hdr.joined_late;
	for (int k = 0; k < 4; k++)
		t_read(0x50, (unsigned char)(k * 16), 16);
	fail_quiet = 1;
	run(name, 1);
	fail_quiet = 0;
	if (!guard_silenced(c0, jl0))
		FAIL("%s: bank 0 answers %#x, contention +%u — the guard must fire and the bank end OFF", name, BANK(0),
		     hdr.contention[0] - c0);
	chip_reset(0);
	start_low_extra = 0;
	ins_factor = 1;
}

/*@ RC (W1298 §9 F13): a CHIP board as the census leaves it (A0h OFF — the chip answers 0x50 —, A2h served at 0x51), the router
 * reading the chip with CURRENT-ADDRESS reads (first byte 0xA1), TC2 held once per read — at a random moment with the header's
 * distribution, and a 1.5-us hold swept across the read 20 ns apart at 400 kHz. One of 0xA1's 0 clocks unseen and the chip's ACK
 * taken for the last bit reads 0xA2, "write to 0x51": the engine must never drive SDA inside the chip's transaction and its A2h
 * must stay untouched (before F13: 594 of 20,000 reads at 400 kHz, the reviewer's s_alias2) */
static void rc_chip_current(const char *tag, const struct tm *speed, int n, unsigned long long sweep_hold)
{
	char name[192];
	static unsigned char before[640];
	unsigned long reads = 0, drove = 0, touched = 0, nak0 = run_nak, bad0 = run_chip_bad;

	snprintf(name, sizeof name, "%sRC chip board, current-address reads of the chip, %s", tag,
		 sweep_hold ? "a hold swept across the read" : "one hold at a random moment");
	tm = speed;
	load(97);
	E(0)->i2c_addr = SFP_TC_OFF;
	a0_on = 0;
	chip_reset(1);
	memcpy(before, E(1)->data, sizeof before);
	for (unsigned long long off = 0, k = 0;; off += 20, k++) {
		unsigned long long a, b;
		unsigned char cur = E(1)->cursor;

		if (!sweep_hold && (int)k >= n)
			break;
		eng_in_chip = 0;
		t_read(0x50, -1, 8);
		rh_window(&a, &b);
		if (sweep_hold) {
			if (a + off > b) {
				qn = 0;
				xn = 0;
				break;
			}
			stall_from = a + off;
			stall_to = stall_from + sweep_hold;
		} else {
			stall_from = a + (unsigned long long)rand() % (b - a + 1);
			stall_to = stall_from + rh_hold();
		}
		fail_quiet = 1;
		run(name, 1);
		fail_quiet = 0;
		stall_from = stall_to = 0;
		reads++;
		if (eng_in_chip)
			drove++;
		if (memcmp(before, E(1)->data, sizeof before) || E(1)->cursor != cur || E(1)->write_pending) {
			touched++;
			memcpy(before, E(1)->data, sizeof before);
			E(1)->write_pending = 0;
		}
	}
	chip_reset(0);
	a0_on = 1;
	if (drove || touched || run_nak != nak0 || run_chip_bad != bad0)
		FAIL("%s: in %lu reads the engine drove SDA inside the chip's transaction in %lu, its A2h touched in %lu, the router saw "
		     "%lu NAKed and %lu wrong reads of the chip — an address byte read out of step must not be ACKed", name, reads, drove,
		     touched, run_nak - nak0, run_chip_bad - bad0);
}

static void hold_scenarios(void)
{
	static const struct tm *const speeds[] = { &SM, &FM, &SYM400 };
	static const char *const names[] = { "100k", "400k", "400k50" };
	const struct tm *t0 = tm;

	for (int i = 0; i < 3; i++) {
		char t[32];

		tm = speeds[i];
		wake_ns = 400;
		snprintf(t, sizeof t, "%s ", names[i]);
		SH_ALLOW(rh_chipless(t, 0, 2000));
		SH_ALLOW(rh_chipless(t, 1, 500));
		SH_ALLOW(rh_chip(t, 300));
	}
	SH_ALLOW(rs_sweep("400k ", &FM, 1500, 20));
	SH_ALLOW(rs_sweep("400k ", &FM, 3000, 20));
	SH_ALLOW(rs_sweep("400k50 ", &SYM400, 1500, 20));
	SH_ALLOW(rs_sweep("400k50 ", &SYM400, 3000, 20));
	SH_ALLOW(rs_sweep("100k ", &SM, 6000, 50));
	SH_ALLOW(ra_late_ack("100k ", &SM));
	SH_ALLOW(ra_late_ack("400k ", &FM));
	SH_ALLOW(ra_late_ack("400k50 ", &SYM400));
	for (unsigned int f = 1; f <= 3; f += 2) {
		SH_ALLOW(rw_case("400k ", &FM, f));
		SH_ALLOW(rw_case("400k50 ", &SYM400, f));
		SH_ALLOW(re_case("400k ", &FM, f));
		SH_ALLOW(re_case("400k50 ", &SYM400, f));
		SH_ALLOW(re_case("100k ", &SM, f));
	}
	SH_ALLOW(rx_case("400k ", &FM, 2000, 20, 0x51, 0, "a device at 0x51 alone, writes to it"));
	SH_ALLOW(rx_case("400k ", &FM, 2000, 20, 0x51, 1, "a device at 0x51 NAKing its address, writes to it"));
	SH_ALLOW(rx_case("400k ", &FM, 2000, 20, 0x50, 1, "a chip at 0x50 NAKing its address, reads of it"));
	SH_ALLOW(rx_case("400k ", &FM, 2000, 20, 0x50, 0, "a chip at 0x50, reads of it"));
	SH_ALLOW(rx_case("100k ", &SM, 4400, 100, 0x51, 0, "a device at 0x51 alone, writes to it"));
	SH_ALLOW(rx_case("100k ", &SM, 4400, 100, 0x50, 1, "a chip at 0x50 NAKing its address, reads of it"));
	SH_ALLOW(rc_chip_current("400k ", &FM, 4000, 0));
	SH_ALLOW(rc_chip_current("400k50 ", &SYM400, 4000, 0));
	SH_ALLOW(rc_chip_current("400k ", &FM, 0, 1500));
	{
		static const struct tm *const sp[] = { &SM, &FM, &SYM400 };
		static const char *const nm[] = { "100k ", "400k ", "400k50 " };
		static const unsigned int pct[] = { 150, 400 };

		for (int i = 0; i < 3; i++)
			for (int f = 1; f <= 3; f += 2)
				for (int k = 0; k < 2; k++)
					SH_ALLOW(rf_case(nm[i], sp[i], (unsigned)f, pct[k]));
	}
	tm = t0;
	printf("RH no chip: %lu reads held at random moments (%lu with a hold the engine saw): %lu bank(s) OFF, %lu contention(s), "
	       "%lu bank-reads spent listening\n", rh_reads_chipless, rh_held_reads, rh_off_chipless, rh_cont_chipless,
	       rh_listen_chipless);
	if (rh_cont_chipless)
		FAIL("RH no chip: %lu contention(s) on a bus with no chip — a hold read as another device", rh_cont_chipless);
}

static unsigned chip_runs, chip_bad;

static void chip_scenarios(const char *tag)
{
	char name[96];
	int f0 = fails;

	/* the engine fresh from data_init, processing on, no address set by the host */
	snprintf(name, sizeof name, "%s physical EEPROM, A0h as data_init left it", tag);
	load(31);
	chip_traffic(name, -1);
	/* A0h served at 0x50 first (a unit without the chip, or before the probe), then switched off by the host: from the next
	 * transaction on, 0x50 is the chip's alone */
	snprintf(name, sizeof name, "%s A0h at 0x50, then switched off (0xFF) beside a physical EEPROM", tag);
	load(37);
	{
		int w[] = { 0x05, 0x11 };

		t_write(0x51, pw_bytes, 5);
		t_write(0x50, w, 2);
		t_read(0x50, 0x00, 16);
		run(name, 1);
		check_state(name);
	}
	chip_traffic(name, 0xFF);
	if (host_on && !host_check)
		return;				/* H's negative control: failures there are the point */
	chip_runs++;
	if (fails > f0)
		chip_bad++;
}

static int scenarios(const struct tm *speed, unsigned long long wake, const char *tag)
{
	char name[80];
	int f0 = fails;

	tm = speed;
	wake_ns = wake;
	load(7);
	snprintf(name, sizeof name, "%s reads", tag);
	t_read(0x50, 0x00, 96);
	t_read(0x51, 0x60, 16);
	t_read(0x50, -1, 8);			/* current address: continues after the previous A0 read */
	t_read(0x51, 0xF8, 16);			/* wraps at 256 */
	t_read(0x52, 0x00, 4);			/* foreign: NAK */
	run(name, 1);
	check_state(name);

	snprintf(name, sizeof name, "%s locked writes", tag);
	{
		int b1[] = { 0x10, 1, 2, 3 }, b2[] = { 0x90, 9, 8 }, b3[] = { 0x6E, 0xFF }, b4[] = { 0x7F, 0x71 };

		t_write(0x51, b1, 4);		/* level 0: refused, cursor advances */
		t_write(0x50, b2, 3);		/* A0 at isa0write 0: refused */
		t_write(0x51, b3, 2);		/* 0x6E bit 6 only, any level */
		t_write(0x51, b4, 2);		/* page select, any level */
		t_read(0x51, 0x80, 8);		/* page 0x71 while locked: 0xAA */
		run(name, 1);
		check_state(name);
	}

	snprintf(name, sizeof name, "%s master password", tag);
	{
		int b1[] = { 0x7F, 0x70 }, b2[] = { 0x80, 0x11, 0x22, 0x33 }, b3[] = { 0x10, 0x44 }, b4[] = { 0x20, 0x55, 0x66 },
		    b5[] = { 0x7F, 0x00 };

		t_write(0x51, pw_bytes, 5);	/* unlock 0x20 (3 stale compares first, as the firmware does) */
		t_write(0x51, b1, 2);
		t_write(0x51, b2, 4);		/* page 0x70 upper */
		t_read(0x51, 0x80, 8);		/* through the window */
		t_write(0x51, b3, 2);		/* lower half */
		t_write(0x50, b4, 3);		/* A0 at isa0write 0x20 */
		t_write(0x51, b5, 2);
		t_read(0x50, 0x1E, 6);
		run(name, 1);
		check_state(name);
	}

	snprintf(name, sizeof name, "%s soft passwords", tag);
	{
		int s10[] = { 0x7B, 0x01, 0x02, 0x03, 0x04 }, s15[] = { 0x7B, 0x0A, 0x0B, 0x0C, 0x0D }, w1[] = { 0x05, 0x99 },
		    w2[] = { 0xA0, 0x98 }, w3[] = { 0xE6, 0x97 }, w4[] = { 0x40, 0x96, 0x95 }, bad[] = { 0x7E, 0x00 };

		REF[1].data[0x178] = E(1)->data[0x178] = 0x01; REF[1].data[0x179] = E(1)->data[0x179] = 0x02;
		REF[1].data[0x17A] = E(1)->data[0x17A] = 0x03; REF[1].data[0x17B] = E(1)->data[0x17B] = 0x04;
		REF[1].data[0x17C] = E(1)->data[0x17C] = 0x0A; REF[1].data[0x17D] = E(1)->data[0x17D] = 0x0B;
		REF[1].data[0x17E] = E(1)->data[0x17E] = 0x0C; REF[1].data[0x17F] = E(1)->data[0x17F] = 0x0D;
		t_write(0x51, s10, 5);		/* level 0x10 */
		t_write(0x51, w1, 2);		/* lower: refused at 0x10 */
		t_write(0x51, w2, 2);		/* upper page 0: stored */
		t_write(0x50, w4, 3);		/* A0 lower at 0x10: refused */
		t_write(0x51, s15, 5);		/* level 0x15 */
		t_write(0x51, w1, 2);		/* lower: stored */
		t_write(0x51, w3, 2);		/* 0xE6: refused at 0x15 */
		t_write(0x50, w4, 3);		/* A0 at 0x15: stored */
		t_write(0x51, bad, 2);		/* a wrong byte: level 0, GPIO34 high */
		t_read(0x51, 0x00, 128);
		run(name, 1);
		check_state(name);
	}

	snprintf(name, sizeof name, "%s random traffic", tag);
	for (int round = 0; round < 6; round++) {
		for (int k = 0; k < 8; k++) {
			int addr = 0x50 + (rand() & 1), off = rand() & 0xFF;

			if (rand() % 3) {
				t_read(addr, (rand() % 4) ? off : -1, 1 + rand() % 24);
			} else {
				int b[9], nb = 1 + rand() % 8;

				b[0] = off;
				for (int i = 1; i < nb; i++)
					b[i] = rand() & 0xFF;
				t_write(addr, b, nb);
			}
		}
		run(name, 1);
		check_state(name);
	}

	/* W: the SDK set, then the explicit map (named bytes against the set itself, not only against REF) */ /*@ #624 */
	snprintf(name, sizeof name, "%s write protect (SDK set)", tag);
	{
		int a0lo[] = { 0x10, 0x01, 0x02, 0x03 }, a0hi[] = { 0x90, 0x04, 0x05 }, a2lo[] = { 0x10, 0x06, 0x07 },
		    a2_118[] = { 0x76, 0xA5 }, b110[] = { 0x6E, 0xFF }, page[] = { 0x7F, 0x70 }, user[] = { 0x80, 0x08, 0x09, 0x0A },
		    u247[] = { 0xF7, 0x11 }, u248[] = { 0xF8, 0x12 };
		unsigned char a0_10[3], a2_10[2], a2_76, b6e;

		load(17);
		protect_sdk();
		E(1)->data[0x6E] &= 0xBF;		/* bit 6 clear, so the open write below is a change */
		REF[1].data[0x6E] = E(1)->data[0x6E];
		memcpy(a0_10, &E(0)->data[0x10], 3);
		memcpy(a2_10, &E(1)->data[0x10], 2);
		a2_76 = E(1)->data[0x76];
		b6e = E(1)->data[0x6E];
		t_write(0x51, pw_bytes, 5);		/* the password bytes stay open: level 0x20 */
		t_write(0x50, a0lo, 4);			/* A0h 0-127: protected */
		t_write(0x50, a0hi, 3);			/* A0h 128-255: open */
		t_write(0x51, a2lo, 3);			/* A2h 0-127: protected */
		t_write(0x51, a2_118, 2);		/* A2h 118 (extended control): protected by the SDK set */
		t_write(0x51, b110, 2);			/* A2h 110 bit 6 (soft TX disable): open under 0x87 */
		t_write(0x51, page, 2);			/* A2h 127 page select: protected by the SDK set (stays page 0) */
		t_write(0x51, user, 4);			/* A2h 128-247 user EEPROM: open */
		t_write(0x51, u247, 2);
		t_write(0x51, u248, 2);			/* 248-255 (vendor specific): open too */
		t_read(0x51, 0x00, 128);
		t_read(0x51, 0x80, 128);
		t_read(0x50, 0x00, 160);
		run(name, 1);
		check_state(name);
		if (memcmp(a0_10, &E(0)->data[0x10], 3) || memcmp(a2_10, &E(1)->data[0x10], 2) || E(1)->data[0x76] != a2_76)
			FAIL("%s: a protected byte changed", name);
		if (E(0)->data[0x90] != 0x04 || E(0)->data[0x91] != 0x05)
			FAIL("%s: A0h 0x90/0x91 not written", name);
		if (E(1)->data[0x80] != 0x08 || E(1)->data[0x82] != 0x0A || E(1)->data[0xF7] != 0x11 || E(1)->data[0xF8] != 0x12)
			FAIL("%s: the A2h user EEPROM not written", name);
		if (E(1)->data[0x7F] != 0)
			FAIL("%s: the page select changed (%#x)", name, E(1)->data[0x7F]);
		if (E(1)->data[0x6E] != (unsigned char)(b6e | 0x40) || !(E(1)->wr_flags[13] & 0x40))
			FAIL("%s: A2h 110 bit 6 not written (%#x, was %#x)", name, E(1)->data[0x6E], b6e);
		if (E(1)->unlock_level != 0x20)
			FAIL("%s: the password did not unlock (level %#x)", name, E(1)->unlock_level);
		if (E(0)->wr_flags[2] || E(1)->wr_flags[2])
			FAIL("%s: a protected byte was flagged as written", name);
		if (!hdr.wp_refused)
			FAIL("%s: no refusal counted", name);
	}

	/* W: partial masks; Zyxel's 0xC7 on 110 (bit 6 protected too); a protected address through the 0x70 page window; then the
	 * protection lifted (all wp[] 0) and the same writes stored */
	snprintf(name, sizeof name, "%s write protect (masks, page, lifted)", tag);
	{
		int w20[] = { 0x20, 0x5A }, b110[] = { 0x6E, 0x40 }, b110b[] = { 0x6E, 0x00 }, p70[] = { 0x7F, 0x70 },
		    up[] = { 0x90, 0x33, 0x44 }, p0[] = { 0x7F, 0x00 }, a0w[] = { 0x05, 0x66 };

		load(19);
		protect(1, 0x20, 0xF0);			/* A2h 0x20: the high nibble kept */
		protect(1, 0x6E, 0xC7);
		protect(1, 0x90, 0xFF);			/* on every page */
		protect(0, 0x05, 0x0F);
		t_write(0x51, pw_bytes, 5);
		t_write(0x51, w20, 2);
		t_write(0x51, b110, 2);
		t_write(0x51, b110b, 2);
		t_write(0x51, p70, 2);
		t_write(0x51, up, 3);			/* page 0x70: 0x90 kept, 0x91 written */
		t_write(0x51, p0, 2);
		t_write(0x50, a0w, 2);
		t_read(0x51, 0x00, 128);
		run(name, 1);
		check_state(name);
		for (int n = 0; n < 2; n++)
			for (int i = 0; i < 256; i++)
				protect(n, i, 0);
		t_write(0x51, w20, 2);
		t_write(0x51, b110, 2);
		t_write(0x51, p70, 2);
		t_write(0x51, up, 3);
		t_write(0x51, p0, 2);
		t_write(0x50, a0w, 2);
		run(name, 1);
		check_state(name);
		if (E(1)->data[0x20] != 0x5A || E(0)->data[0x05] != 0x66 || E(1)->data[0x90 + 128] != 0x33)
			FAIL("%s: after the protection was lifted the writes did not land", name);
	}

	/* W: random masks on random addresses, then random traffic at the master level */
	snprintf(name, sizeof name, "%s write protect (random)", tag);
	load(23);
	for (int k = 0; k < 96; k++)
		protect(rand() & 1, rand() & 0xFF, (unsigned char)(rand() & 1 ? 0xFF : rand()));
	t_write(0x51, pw_bytes, 5);
	run(name, 1);
	for (int round = 0; round < 4; round++) {
		for (int k = 0; k < 8; k++) {
			int addr = 0x50 + (rand() & 1), off = rand() & 0xFF;
			int b[9], nb = 2 + rand() % 7;

			if (addr == 0x51 && off >= 0x74 && off <= 0x7E)
				off = 0x40;			/* keep the level: a run through a password byte would lock the bank */
			b[0] = off;
			for (int i = 1; i < nb; i++)
				b[i] = rand() & 0xFF;
			t_write(addr, b, nb);
			if (rand() & 1)
				t_read(addr, rand() & 0xFF, 1 + rand() % 24);
		}
		run(name, 1);
		check_state(name);
	}

	chip_scenarios(tag);
	share_scenarios(tag);
	return fails - f0;
}

/* the stock clauses, one pass; K runs them again with stray wakes (`pass` prefixes every name) */
static void stock_clauses(const char *pass)
{
	char tag0[96];
	int f;

	chip_runs = chip_bad = 0;
	snprintf(tag0, sizeof tag0, "%s100k wake 0.4us", pass);
	f = scenarios(&SM, 400, tag0);
	printf("%s100 kHz, TC2 wake 0.4 us: %s\n", pass, f ? "FAIL" : "ok");
	snprintf(tag0, sizeof tag0, "%s400k wake 0.4us", pass);
	f = scenarios(&FM, 400, tag0);
	printf("%s400 kHz, TC2 wake 0.4 us: %s\n", pass, f ? "FAIL" : "ok");
	snprintf(tag0, sizeof tag0, "%s100k wake 6us (bit-7 join)", pass);
	f = scenarios(&SM, 6000, tag0);
	printf("%s100 kHz, wake 6 us (late: joined at bit 7): %s · joined_late %u\n", pass, f ? "FAIL" : "ok", hdr.joined_late);

	/* L: far too late (bit 5): every transaction must be refused, never ACKed wrongly. Not under K: a stray wake looks
	 * earlier than 26 us, and the engine then serves the transaction (correctly — the other clauses check that) */
	if (stray_period)
		printf("%s100 kHz, wake 26 us: not run (a stray wake looks earlier)\n", pass);
	else {
		int f0 = fails, b[] = { 0x10, 0x5A };
		unsigned refused0 = hdr.refused;

		tm = &SM;
		wake_ns = 26000;
		load(9);
		t_read(0x50, 0x00, 4);
		t_write(0x51, b, 2);
		run("late 26us", 0);
		printf("100 kHz, wake 26 us (too late): %s · refused %u\n", fails == f0 ? "ok (all NAKed)" : "FAIL",
		       hdr.refused - refused0);
	}
	/* P: processing off */
	{
		int f0 = fails;

		tm = &SM;
		wake_ns = 400;
		load(11);
		((struct region *)sim_region)->processing_enable = 0;
		t_read(0x50, 0x00, 4);
		t_read(0x51, 0x00, 4);
		run("processing off", 0);
		printf("processing_enable 0: %s\n", fails == f0 ? "ok (all NAKed)" : "FAIL");
	}
	/* M: the positive control — a reference with the wrong A0 table must fail the state check */
	{
		int f0 = fails, real = fails;
		int s10[] = { 0x7B, 0x01, 0x02, 0x03, 0x04 }, w4[] = { 0x40, 0x96, 0x95 };

		tm = &SM;
		wake_ns = 400;
		load(13);
		REF[1].data[0x178] = E(1)->data[0x178] = 0x01; REF[1].data[0x179] = E(1)->data[0x179] = 0x02;
		REF[1].data[0x17A] = E(1)->data[0x17A] = 0x03; REF[1].data[0x17B] = E(1)->data[0x17B] = 0x04;
		mutate = 1;
		t_write(0x51, s10, 5);
		t_write(0x50, w4, 3);
		run("mutant", 1);
		check_state("mutant");
		mutate = 0;
		printf("positive control (wrong A0 table): %s\n", fails > f0 ? "caught" : "NOT CAUGHT — the test is blind");
		if (fails > f0)
			fails = real;
		else
			fails++;
	}
	/* W: the positive control — a reference that ignores the protection must fail the state check on the SDK set */
	{
		int f0 = fails, real = fails;
		int a2lo[] = { 0x10, 0x06, 0x07 }, a0lo[] = { 0x10, 0x01, 0x02 };

		tm = &SM;
		wake_ns = 400;
		load(29);
		protect_sdk();
		nowp = 1;
		t_write(0x51, pw_bytes, 5);
		t_write(0x51, a2lo, 3);
		t_write(0x50, a0lo, 3);
		run("mutant wp", 1);
		check_state("mutant wp");
		nowp = 0;
		printf("positive control (a reference without the write protection): %s\n",
		       fails > f0 ? "caught" : "NOT CAUGHT — the test is blind to wp[]");
		if (fails > f0)
			fails = real;
		else
			fails++;
	}
	/* C: the positive control — the engine's A0h at 0x50 beside the chip (the oracle-era data_init, or a `-d yes` that left A0h on)
	 * must fail: the engine ACKs and drives SDA in the chip's transactions, the bus reads the AND of both */
	{
		int f0 = fails, real = fails;
		unsigned long drove;

		tm = &SM;
		wake_ns = 400;
		load(41);
		SH_ALLOW(chip_traffic("mutant A0h at 0x50 beside a physical EEPROM", 0x50));
		drove = eng_in_chip;
		printf("positive control (A0h at 0x50 beside a physical EEPROM): %s\n",
		       fails > f0 ? "caught" : "NOT CAUGHT — the test is blind to an emulation answering beside the chip");
		(void)drove;
		if (fails > f0)
			fails = real;
		else
			fails++;
	}
	/* H: the SMP host — a Linux CPU on the engine's VPE takes the same interrupt */
	{
		static const unsigned long long lat[] = { 3000, 400000 };	/* a fast handler; one later than whole transactions */

		host_on = 1;
		gap_max = 300000;
		for (unsigned i = 0; i < 2; i++) {
			char tag[64];

			for (int sp = 0; sp < 2; sp++) {
				host_lat_max = lat[i];
				host_irqs = host_rearms = sda_falls = 0;
				snprintf(tag, sizeof tag, "SMP host %s, handler <= %llu us", sp ? "400k" : "100k", lat[i] / 1000);
				f = scenarios(sp ? &FM : &SM, 400, tag);
				if (!f && host_irqs * 4 > sda_falls) {
					FAIL("%s: %lu host interrupts for %lu SDA falls — the pin is not masked while the engine serves",
					     tag, host_irqs, sda_falls);
					f = 1;
				}
				printf("%s: %s · host irqs %lu (re-armed %lu) for %lu SDA falls\n", tag, f ? "FAIL" : "ok", host_irqs,
				       host_rearms, sda_falls);
			}
		}
		/* the negative control: a host that masks without reading the state must lose transactions */
		{
			int f0 = fails, real = fails;

			host_check = 0;
			host_lat_max = 400000;
			f = scenarios(&SM, 400, "SMP host WITHOUT the IDLE check");
			host_check = 1;
			printf("negative control (host masks without the IDLE check): %s\n",
			       fails > f0 ? "caught" : "NOT CAUGHT — the IDLE check is not load-bearing here");
			if (fails > f0)
				fails = real;
			else
				fails++;
		}
		host_on = 0;
		gap_max = 0;
	}
	printf("%sphysical EEPROM at 0x50 (A0h off, A2h served): %u of %u runs %s\n", pass, chip_runs - chip_bad, chip_runs,
	       chip_bad ? "FAIL" : "ok — the engine never drove SDA in the chip's transactions");
}

/* ------------------------------------------------------------------------------------------------ K F B7 D */ /*@ W1239 */
static const struct tm SYM100 = { 5000, 5000, 5000, 5000, 5000, 5000, 300 };		/* 100 kHz, 50 % duty */
static const struct tm BB31 = { 16000, 16000, 16000, 16000, 16000, 16000, 2000 };	/* ~31 kHz, bit-banged */

/* run the queued ops without the expectation bookkeeping of run(): the engine starts parked, the first op `lead` ns away */
static void raw_run(unsigned long long lead)
{
	qi = 0; q_due = T + lead; sn = 0; nak_seen = 0;
	host_due = ~0ULL;
	if (!setjmp(done_jb)) {
		for (;;)
			engine_step();
	}
	qn = 0;
	xn = 0;
}

/* START addr+W off Sr addr+R nb… STOP, a compliant master (a NAK jumps to its STOP) */
static void own_read(int addr, int off, int nb)
{
	start();
	tx_byte(addr << 1);
	tx_byte(off);
	rstart();
	tx_byte(addr << 1 | 1);
	for (int i = 0; i < nb; i++)
		rx_byte(i == nb - 1);
	stop();
}

/* another cage's transfer on a SHARED SCL: the clock toggles, our SDA rests released (that cage's START and STOP are on its
 * own SDA) */
static void foreign_clocks(int n)
{
	w(tm->hdsta);
	for (int i = 0; i < n; i++) {
		q(OP_SCL, 0, 0); w(tm->low); q(OP_SCL, 1, 0); w(tm->high);
	}
	w(tm->susto + tm->buf);
}

struct ctr { unsigned starts, nomatch, rd, timeouts, late, refused, strays, clock_only, bit7; };
static struct ctr snap(void)
{
	struct ctr c = { hdr.starts, hdr.nomatch, hdr.rd_bytes, hdr.timeouts, hdr.joined_late, hdr.refused, hdr.strays,
			 hdr.clock_only, hdr.bit7_joins };
	return c;
}

/* F: sessions of [another cage's transfer on the shared SCL, a gap, the host reads us] */
static void clause_f(const char *name, const struct tm *speed, int clocks, unsigned long long gap_ns)
{
	struct ctr a, b;
	int served = 0, sessions = 20, f0 = fails;
	unsigned long sw0;
	double busy_ms;

	tm = speed;
	wake_ns = 400;
	stray_period = STRAY_PERIOD;
	stray_next = ~0ULL;
	host_on = 1; host_check = 1; host_lat_max = 3000;
	load(43);
	hdr.busy_max = 0;
	sw0 = stray_wakes;
	a = snap();
	for (int k = 0; k < sessions; k++) {
		unsigned rd0 = hdr.rd_bytes;

		foreign_clocks(clocks);
		w(gap_ns);
		own_read(0x51, 0x60, 4);
		raw_run(20000000ULL + (unsigned long long)rand() % 4000000ULL);	/* ~20 ms idle before each session */
		if (hdr.rd_bytes - rd0 == 4)
			served++;
	}
	b = snap();
	busy_ms = hdr.busy_max / 200000.0;
	if (served != sessions)
		FAIL("F %s: %d of %d reads served after another cage's transfer", name, served, sessions);
	if (b.refused != a.refused || b.timeouts != a.timeouts)
		FAIL("F %s: refused +%u timeouts +%u (the engine followed someone else's clock)", name, b.refused - a.refused,
		     b.timeouts - a.timeouts);
	if (busy_ms > 4.0)
		FAIL("F %s: the longest serve %.2f ms — longer than our own read (captured by the foreign clock)", name, busy_ms);
	if (b.clock_only == a.clock_only)
		FAIL("F %s: clock_only did not count the foreign clock (strays +%u)", name, b.strays - a.strays);
	if (b.strays - a.strays > stray_wakes - sw0)
		FAIL("F %s: %u strays counted for %lu stray wakes (the engine does not sleep through someone else's clock)", name,
		     b.strays - a.strays, stray_wakes - sw0);
	printf("F %-32s %s · served %d/%d starts +%u refused +%u timeouts +%u strays +%u clock_only +%u busy_max %.2f ms\n", name,
	       fails > f0 ? "FAIL" : "ok", served, sessions, b.starts - a.starts, b.refused - a.refused, b.timeouts - a.timeouts,
	       b.strays - a.strays, b.clock_only - a.clock_only, busy_ms);
	host_on = 0;
	stray_period = 0;
}

/* B7: 40 reads with the first look `wake` ns after the START; want = 1: every read served, each a bit-7 join; 0: every
 * address NAKed (never a wrong ACK) */
static void clause_b7(const char *name, const struct tm *speed, unsigned long long wake, int want)
{
	struct ctr a, b;
	int served = 0, n = 40, f0 = fails;

	tm = speed;
	wake_ns = wake;
	stray_period = 0;
	host_on = 0;
	load(47);
	a = snap();
	for (int k = 0; k < n; k++) {
		unsigned rd0 = hdr.rd_bytes;

		nak_seen = 0;
		own_read(0x51, 0x60, 4);
		raw_run(50000 + (unsigned long long)rand() % 100000);
		if (hdr.rd_bytes - rd0 == 4)
			served++;
		else if (hdr.rd_bytes != rd0 || !nak_seen)
			FAIL("B7 %s: read %d neither served nor NAKed (rd +%u, NAK %d)", name, k, hdr.rd_bytes - rd0, nak_seen);
	}
	b = snap();
	if (want && served != n)
		FAIL("B7 %s: %d of %d reads served with the first look in bit 7's high phase", name, served, n);
	if (want && b.bit7 - a.bit7 != (unsigned)served)
		FAIL("B7 %s: bit7_joins +%u for %d reads served", name, b.bit7 - a.bit7, served);
	if (!want && served)
		FAIL("B7 %s: %d reads served past the bit-7 window (a late alignment ACKed)", name, served);
	printf("B7 %-31s %s · served %d/%d joined_late +%u bit7_joins +%u refused +%u nomatch +%u\n", name,
	       fails > f0 ? "FAIL" : "ok", served, n, b.late - a.late, b.bit7 - a.bit7, b.refused - a.refused, b.nomatch - a.nomatch);
	wake_ns = 400;
}

/* D: a master whose SDA change LEADS the falling SCL by `lead` ns at our pins (every bit, and its release for the ACK) */
static void tx_byte_lead(int v, unsigned long long lead)
{
	w(tm->hddat);
	q(OP_SDA, (v >> 7) & 1, 0);
	w(tm->low - tm->hddat);
	for (int i = 7; i >= 0; i--) {
		int next = i ? (v >> (i - 1)) & 1 : 1;

		q(OP_SCL, 1, 0);
		w(tm->high - lead);
		q(OP_SDA, next, 0);
		w(lead);
		q(OP_SCL, 0, 0);
		w(tm->low);
	}
	q(OP_SCL, 1, 0);
	q(OP_SAMPLE, 0, 0);
	w(tm->high);
	q(OP_SCL, 0, 0);
	q(OP_CHKACK, 0, 0);
}
static void clause_d(const char *name, const struct tm *speed, unsigned long long lead, unsigned long long wake)
{
	int acked = 0, n = 40, f0 = fails;

	tm = speed;
	wake_ns = wake;
	stray_period = 0;
	host_on = 0;
	load(53);
	for (int k = 0; k < n; k++) {
		unsigned t0 = hdr.txn;
		int off = 0x20 + k;

		if (wake > 400)
			wake_ns = wake + (unsigned long long)rand() % 1500;	/* anywhere in the first 1.5 us of the window */
		start();
		tx_byte_lead(0x51 << 1, lead);
		tx_byte_lead(off, lead);
		stop();
		nak_seen = 0;
		raw_run(50000 + (unsigned long long)rand() % 100000);
		if (hdr.txn - t0 == 1 && !nak_seen && E(1)->cursor == off)
			acked++;
	}
	if (acked != n)
		FAIL("D %s: %d of %d offset writes ACKed and stored with SDA leading the falling SCL", name, acked, n);
	printf("D  %-31s %s · %d/%d ACKed with the cursor set\n", name, fails > f0 ? "FAIL" : "ok", acked, n);
	wake_ns = 400;
}

/*@ R: a START landing while the engine finishes the previous transaction. CPU1's interrupt entry holds TC2 (EXL: measured,
 * W1239 step 0 — the first store after a trigger came 0.8-3 us late) for `hold` ns from the engine's first bus read after it
 * acked the transaction's edges, Linux masked the pin while the engine was BUSY, and the host starts the next read after the
 * minimum t_BUF: the capture latches nothing while the pin is masked, so the engine must arm the pin again as soon as its
 * transaction ends (SFP-TC-OWN) */
static void clause_r(const char *name, const struct tm *speed, unsigned long long hold)
{
	int served = 0, n = 40, f0 = fails;

	tm = speed;
	wake_ns = 400;
	stray_period = 0;
	host_on = 1; host_check = 1; host_lat_max = 3000;
	load(59);
	r_hold = hold;
	for (int k = 0; k < n / 2; k++) {
		unsigned rd0 = hdr.rd_bytes;

		own_read(0x51, 0x60, 4);		/* stop() waits the minimum t_BUF */
		own_read(0x51, 0x70, 4);
		raw_run(50000 + (unsigned long long)rand() % 100000);
		served += (hdr.rd_bytes - rd0) / 4;
		r_armed = 0;
	}
	r_hold = 0;
	stall_from = stall_to = 0;
	host_on = 0;
	if (served != n)
		FAIL("R %s: %d of %d reads served (the second START of each pair landed while TC2 was held)", name, served, n);
	printf("R  %-31s %s · %d/%d served\n", name, fails > f0 ? "FAIL" : "ok", served, n);
}

/* E: n reads, each START landing between the idle step's capture read and its next access, TC2 held `hold` ns from that fall —
 * every read served; one that is not must at least be NAKed (never a wrong ACK) */
static void clause_e(const char *name, const struct tm *speed, unsigned long long hold)
{
	int served = 0, n = 40, f0 = fails;
	unsigned long fired0 = e_fired;

	tm = speed;
	wake_ns = 400;
	stray_period = 0;
	host_on = 0;
	load(61);
	e_hold = hold;
	for (int k = 0; k < n; k++) {
		unsigned rd0 = hdr.rd_bytes;

		e_fire = 1;
		own_read(0x51, 0x60, 4);
		raw_run(50000 + (unsigned long long)rand() % 100000);
		if (hdr.rd_bytes - rd0 == 4)
			served++;
		else if (hdr.rd_bytes != rd0 || !nak_seen)
			FAIL("E %s: read %d neither served nor NAKed (rd +%u, NAK %d)", name, k, hdr.rd_bytes - rd0, nak_seen);
		e_fire = 0;
	}
	stall_from = stall_to = 0;
	if (e_fired - fired0 != (unsigned long)n)
		FAIL("E %s: BROKEN PROBE — the START landed in the window %lu of %d times", name, e_fired - fired0, n);
	if (served != n)
		FAIL("E %s: %d of %d reads served (a START between the capture read and its ack)", name, served, n);
	printf("E  %-31s %s · %d/%d served (window hit %lu/%d)\n", name, fails > f0 ? "FAIL" : "ok", served, n,
	       e_fired - fired0, n);
}

/*@ ---- RP (W1307): the router is not ideal, TC2 is held by its own Linux CPU — the auditor's probes P1-P7 (W1307 §2.2), each with
 * the router's bus result checked. Limits: the r682 engine's own counts on the same stimulus (W1307 §2.2's tables) or better.
 * one_read: a random read (START addr+W off Sr addr+R nb STOP) and what the ROUTER saw */
enum { RP_OK, RP_NAK_ADDRW, RP_NAK_OFF, RP_NAK_SR, RP_GARBLED, RP_SHORT, RP_N };

static int one_read(int addr, int off, int nb)
{
	int n = addr - 0x50, si = 0;

	fail_quiet = 1;
	t_read(addr, off, nb);
	run("RP", 1);
	fail_quiet = 0;
	if (sn < 1)
		return RP_SHORT;
	if (samples[si++])
		return RP_NAK_ADDRW;
	if (sn < 2)
		return RP_SHORT;
	if (samples[si++])
		return RP_NAK_OFF;
	if (sn < 3)
		return RP_SHORT;
	if (samples[si++])
		return RP_NAK_SR;
	if (sn < 3 + 8 * nb)
		return RP_SHORT;
	for (int i = 0; i < nb; i++) {
		int v = 0;

		for (int b = 0; b < 8; b++)
			v = v << 1 | samples[si++];
		if (v != E(n)->data[(off + i) & 0xFF])
			return RP_GARBLED;
	}
	return RP_OK;
}

static int rp_naks(const int *c) { return c[RP_NAK_ADDRW] + c[RP_NAK_OFF] + c[RP_NAK_SR]; }

/*@ P1: a controller that pauses after every byte's ACK clock (an interrupt or a poll per byte), chip-less, both banks served: every
 * read exact, never "held" (the engine before W1307 judged the re-addressed byte on the whole transaction's phases: F-E1) */
static void rp_pause(void)
{
	static const struct tm *const sp[] = { &SM, &FM, &SYM400 };
	static const char *const nm[] = { "100k", "400k", "400k50" };
	static const unsigned long long pause[] = { 0, 2000, 5000, 8000, 10000, 15000, 30000, 100000 };

	for (int s = 0; s < 3; s++)
		for (unsigned p = 0; p < sizeof pause / sizeof pause[0]; p++) {
			int c[RP_N] = { 0 };
			u32 h0;

			tm = sp[s];
			byte_pause = pause[p];
			load(1000 + p);
			h0 = hdr.held;
			for (int k = 0; k < 200; k++)
				c[one_read(0x50 + (k & 1), 0x10 + (k % 64), 8)]++;
			byte_pause = 0;
			if (c[RP_OK] != 200 || hdr.held != h0)
				FAIL("RP P1 %s, a %llu-ns pause after every byte: %d of 200 reads exact (NAK %d, garbled %d), held +%u — the r682 "
				     "engine: 200, 0", nm[s], pause[p], c[RP_OK], rp_naks(c), c[RP_GARBLED], hdr.held - h0);
		}
}

/* P2: a master that ACKs its LAST read byte too, then STOPs (F-E2): every read exact, no contention, no bank listening */
static void rp_sloppy(void)
{
	static const struct tm *const sp[] = { &SM, &FM, &SYM400 };
	static const char *const nm[] = { "100k", "400k", "400k50" };

	for (int s = 0; s < 3; s++)
		for (int nb = 1; nb <= 4; nb += 3) {
			int c[RP_N] = { 0 }, lis = 0;
			u32 c0;

			tm = sp[s];
			sloppy_ack = 1;
			load(2000 + (unsigned)s);
			c0 = hdr.contention[0] + hdr.contention[1];
			for (int k = 0; k < 300; k++) {
				c[one_read(0x50 + (k & 1), 0x10 + (k % 64), nb)]++;
				if ((BANK(0) | BANK(1)) & SFP_TC_LISTEN)
					lis++;
			}
			sloppy_ack = 0;
			if (c[RP_OK] != 300 || hdr.contention[0] + hdr.contention[1] != c0 || lis)
				FAIL("RP P2 %s, %d-byte reads, the master ACKs its last byte then STOPs: %d of 300 exact (NAK %d, garbled %d), "
				     "contention +%u, %d reads left a bank listening — the r682 engine: 300, 0, 0", nm[s], nb, c[RP_OK],
				     rp_naks(c), c[RP_GARBLED], hdr.contention[0] + hdr.contention[1] - c0, lis);
		}
}

/* P7: a regular router whose repeated START holds SCL high longer than the minimum: every read exact */
static void rp_long_sr(void)
{
	static const unsigned long long su[] = { 4700, 6000, 7000, 10000, 20000 };
	static const unsigned long long su4[] = { 600, 1250, 2000, 3000, 5000 };
	const struct tm *t0 = tm;
	struct tm t;

	for (int f = 0; f < 2; f++)
		for (unsigned i = 0; i < 5; i++) {
			int c[RP_N] = { 0 };

			t = f ? SYM400 : SM;
			t.susta = f ? su4[i] : su[i];
			tm = &t;
			load(7000 + (unsigned)f);
			for (int k = 0; k < 100; k++)
				c[one_read(0x50 + (k & 1), 0x10 + k % 64, 8)]++;
			if (c[RP_OK] != 100)
				FAIL("RP P7 %s, repeated START with SCL high %.2f us: %d of 100 exact (NAK at Sr %d, other %d) — the r682 "
				     "engine: 100", f ? "400k50" : "100k", (t.susta + t.hdsta) / 1000.0, c[RP_OK], c[RP_NAK_SR],
				     100 - c[RP_OK] - c[RP_NAK_SR]);
		}
	tm = t0;
}

/* the measured SMP conditions (sfp_i2c_tc.h): the first look late behind CPU1's exception entry, and CPU1's exceptions at a
 * Poisson rate through the read, each holding TC2 for the header's distribution (rh_hold) */
static unsigned long long rp_wake(int busy)
{
	int r = rand() % 100;

	if (!busy)
		return r < 99 ? 800 + (unsigned)rand() % 1200 : 2000 + (unsigned)rand() % 2400;
	return r < 99 ? 1900 + (unsigned)rand() % 1300 : 3200 + (unsigned)rand() % 1200;
}

static double rp_urand(void) { return (rand() + 1.0) / (RAND_MAX + 2.0); }

/* ln x for 0 < x <= 1 without libm (the gate builds this test without -lm): x = m * 2^-e with m in [0.5, 1), then
 * ln m = 2 atanh((m - 1) / (m + 1)) by its series — exact to double precision well within the 30 terms */
static double rp_ln(double x)
{
	double m = x, z, z2, t, sum = 0;
	int e = 0;

	while (m < 0.5) {
		m *= 2;
		e++;
	}
	z = (m - 1) / (m + 1);
	z2 = z * z;
	t = z;
	for (int k = 1; k < 60; k += 2) {
		sum += t / k;
		t *= z2;
	}
	return 2 * sum - e * 0.69314718055994530942;
}

static void rp_poisson(unsigned long long a, unsigned long long b, double rate)
{
	unsigned long long tt = a;

	nstalls = 0;
	stall_i = 0;
	while (rate > 0 && nstalls < NSTALL) {
		tt += (unsigned long long)(-rp_ln(rp_urand()) / rate * 1e9);
		if (tt > b)
			break;
		stalls_from[nstalls] = tt;
		stalls_to[nstalls] = tt + rh_hold();
		nstalls++;
	}
}

/*@ P3: chip-less, both banks served, 4,000 random 8-byte reads under those conditions at 100 kHz (the engine's dependable speed:
 * at 400 kHz a hold garbles a read on every engine — no clock stretching, W1307 F-E5): NAKed + garbled reads at most the r682
 * engine's on the same stimulus (W1307 §2.2: 2 + 3 at 2,000 holds/s, 4 + 18 at 10,000), no bank OFF, no contention */
static void rp_holds(double rate, int limit)
{
	int c[RP_N] = { 0 }, off = 0;
	u32 c0;

	tm = &SM;
	ins_factor = 2;
	load(3000);
	c0 = hdr.contention[0] + hdr.contention[1];
	for (int k = 0; k < 4000 && !off; k++) {
		unsigned long long a, b;
		int addr = 0x50 + (k & 1), o = 0x10 + (k % 64);

		wake_ns = rp_wake(1);
		t_read(addr, o, 8);
		rh_window(&a, &b);
		xn = 0;
		qn = 0;
		rp_poisson(a, b, rate);
		c[one_read(addr, o, 8)]++;
		if (BANK(0) == SFP_TC_OFF || BANK(1) == SFP_TC_OFF)
			off = 1;
	}
	nstalls = stall_i = 0;
	ins_factor = 1;
	wake_ns = 400;
	printf("RP P3 100k, CPU1 busy, %.0f holds/s: %d of 4000 exact, NAK %d, garbled %d, short %d (limit %d NAK + garbled)\n", rate,
	       c[RP_OK], rp_naks(c), c[RP_GARBLED], c[RP_SHORT], limit);
	if (rp_naks(c) + c[RP_GARBLED] + c[RP_SHORT] > limit || off || hdr.contention[0] + hdr.contention[1] != c0)
		FAIL("RP P3 100k, CPU1 busy, %.0f holds/s: NAK %d + garbled %d + short %d > %d (the r682 engine's), bank OFF %d, "
		     "contention +%u", rate, rp_naks(c), c[RP_GARBLED], c[RP_SHORT], limit, off,
		     hdr.contention[0] + hdr.contention[1] - c0);
}

/* P4: a chip-less board whose census was "unknown" (both banks LISTEN) — 200 boots, each up to 60 random reads alternating 0x50 /
 * 0x51 under the measured conditions and with routers of different clocking: both banks served in every boot, never OFF */
static void rp_listen(const char *nm, const struct tm *t, int busy, double rate, unsigned factor, unsigned long long bp,
		      unsigned long long pre, unsigned long long sl)
{
	int never = 0, off = 0, worst = 0;

	tm = t;
	ins_factor = factor;
	byte_pause = bp;
	preack_pause = pre;
	start_low_extra = sl;
	for (int bt = 0; bt < 200; bt++) {
		int k;

		load(4000 + (unsigned)bt);
		E(0)->i2c_addr = SFP_TC_LISTEN | 0x50;
		E(1)->i2c_addr = SFP_TC_LISTEN | 0x51;
		for (k = 0; k < 60; k++) {
			unsigned long long a, b;
			int addr = 0x50 + (k & 1);

			if (BANK(0) == 0x50 && BANK(1) == 0x51)
				break;
			wake_ns = rp_wake(busy);
			t_read(addr, 0x10, 4);
			rh_window(&a, &b);
			xn = 0;
			qn = 0;
			rp_poisson(a, b, rate);
			(void)one_read(addr, 0x10, 4);
			if (BANK(0) == SFP_TC_OFF || BANK(1) == SFP_TC_OFF) {
				off++;
				break;
			}
		}
		nstalls = stall_i = 0;
		if (k >= 60)
			never++;
		else if (k > worst)
			worst = k;
	}
	ins_factor = 1;
	byte_pause = preack_pause = start_low_extra = 0;
	wake_ns = 400;
	if (never || off)
		FAIL("RP P4 %s: both banks LISTEN on a chip-less board — never served within 60 reads in %d of 200 boots, a bank OFF in "
		     "%d", nm, never, off);
	printf("RP P4 %s: served in every boot, worst after %d reads\n", nm, worst);
}

/*@ P5: a chip board whose census was "unknown" (bank 0 LISTEN at 0x50): the chip NAKs ONE address byte (a 24Cxx in its write
 * cycle), then answers again — the next 40 reads of the chip all deliver the chip's bytes, nothing garbled or NAKed, and bank 0
 * ends OFF (the guard fires; the engine before W1307 stayed "served" on top of the chip behind a byte-wise router) */
static void rp_write_cycle(const char *nm, const struct tm *t, unsigned long long pause)
{
	int ok = 0, bad = 0, nak = 0;

	tm = t;
	byte_pause = pause;
	load(5000);
	chip_reset(1);
	for (int i = 0; i < 256; i++)
		chip_mem[i] = ref_chip[i] = (unsigned char)(i * 37 + 11);
	for (int i = 0; i < 256; i++)
		E(0)->data[i] = REF[0].data[i] = (unsigned char)~chip_mem[i];	/* our image differs from the chip's */
	a0_on = 0;
	E(0)->i2c_addr = SFP_TC_LISTEN | 0x50;
	chip_on = 0;				/* the write cycle: nobody ACKs this one address byte */
	fail_quiet = 1;
	t_read(0x50, 0x00, 8);
	run("RP P5", 1);
	chip_on = 1;
	c_st = C_IDLE;
	c_low = 0;
	for (int k = 0; k < 40; k++) {
		int si = 3, wrong = 0, o = (k * 8) & 0xFF;

		t_read(0x50, o, 8);
		run("RP P5", 1);
		if (sn < 3 || samples[0] || samples[1] || samples[2]) {
			nak++;
			continue;
		}
		for (int i = 0; i < 8 && si + 8 <= sn; i++) {
			int v = 0;

			for (int b = 0; b < 8; b++)
				v = v << 1 | samples[si++];
			if (v != chip_mem[(o + i) & 0xFF])
				wrong = 1;
		}
		if (wrong)
			bad++;
		else
			ok++;
	}
	fail_quiet = 0;
	if (ok != 40 || BANK(0) != SFP_TC_OFF)
		FAIL("RP P5 %s, pause %llu ns: after the chip's one NAK, %d of 40 reads deliver the chip's bytes (%d garbled, %d NAKed), "
		     "bank 0 ends %#x — want 40 and OFF", nm, pause, ok, bad, nak, BANK(0));
	chip_reset(0);
	a0_on = 1;
	byte_pause = 0;
}

/*@ P6: a chip board as the census leaves it (A0h OFF, A2h served): current-address reads of the chip (0x50), one hold each at a
 * random moment — the engine never drives inside them, takes nothing as a write, A2h stays served, and the router reads the
 * chip's bytes in every read (the engine before W1307: 3 drives in 3,000 at 400 kHz 50 %, A2h left listening) */
static void rp_chip_board(const char *nm, const struct tm *t)
{
	unsigned long drove0, nak0, bad0;
	u32 wr0;

	tm = t;
	load(6000);
	chip_reset(1);
	a0_on = 0;
	E(0)->i2c_addr = SFP_TC_OFF;
	drove0 = eng_in_chip;
	nak0 = run_nak;
	bad0 = run_chip_bad;
	wr0 = hdr.wr_bytes;
	for (int k = 0; k < 3000; k++) {
		unsigned long long a, b;
		int nb = 1 + rand() % 8;

		t_read(0x50, -1, nb);
		rh_window(&a, &b);
		xn = 0;
		qn = 0;
		stall_from = a + (unsigned long long)rand() % (b - a + 1);
		stall_to = stall_from + rh_hold();
		fail_quiet = 1;
		t_read(0x50, -1, nb);
		run("RP P6", 1);
		fail_quiet = 0;
		stall_from = stall_to = 0;
	}
	if (eng_in_chip != drove0 || hdr.wr_bytes != wr0 || BANK(1) != 0x51 || run_nak != nak0 || run_chip_bad != bad0)
		FAIL("RP P6 %s: 3000 held reads of the chip — the engine drove SDA inside them %lu times, took %u bytes as writes, A2h "
		     "answers %#x, the router saw %lu NAKed and %lu wrong reads — want 0, 0, 0x51, 0, 0", nm, eng_in_chip - drove0,
		     hdr.wr_bytes - wr0, BANK(1), run_nak - nak0, run_chip_bad - bad0);
	chip_reset(0);
	a0_on = 1;
}

/* RP-C sweep: a chip board as the census leaves it (A0h OFF, A2h served), the chip's memory full of bytes that look like
 * our own addresses (0xA2 / 0xA3 / 0xA0 / 0xA1), current-address reads of the chip with a hold swept across the read: the engine
 * may lose the transaction (TC2 away: an SDA edge with SCL high it cannot place), but it never takes a data byte for an address of
 * its own — never drives inside the chip's read, takes nothing as a write, and the router reads the chip's bytes */ /*@ W1307 */
static void rp_chip_sweep(const char *nm, const struct tm *t, unsigned long long hold, unsigned int step)
{
	unsigned long drove0, nak0, bad0, reads = 0;
	u32 wr0;

	tm = t;
	load(6100);
	chip_reset(1);
	for (int i = 0; i < 256; i++)
		chip_mem[i] = ref_chip[i] = (unsigned char)(0xA0 | ((i * 7 + 2) & 3));
	a0_on = 0;
	E(0)->i2c_addr = SFP_TC_OFF;
	drove0 = eng_in_chip;
	nak0 = run_nak;
	bad0 = run_chip_bad;
	wr0 = hdr.wr_bytes;
	for (unsigned long long off = 0;; off += step) {
		unsigned long long a, b;

		t_read(0x50, -1, 6);
		rh_window(&a, &b);
		if (a + off > b) {
			qn = xn = 0;
			break;
		}
		stall_from = a + off;
		stall_to = stall_from + hold;
		fail_quiet = 1;
		run("RP chip sweep", 1);
		fail_quiet = 0;
		stall_from = stall_to = 0;
		reads++;
	}
	if (eng_in_chip != drove0 || hdr.wr_bytes != wr0 || BANK(1) != 0x51 || run_nak != nak0 || run_chip_bad != bad0)
		FAIL("RP P6 sweep %s, hold %llu ns: %lu reads of a chip holding 0xA0-0xA3 — the engine drove SDA inside them %lu times, "
		     "took %u bytes as writes, A2h answers %#x, the router saw %lu NAKed and %lu wrong reads — want 0, 0, 0x51, 0, 0", nm,
		     hold, reads, eng_in_chip - drove0, hdr.wr_bytes - wr0, BANK(1), run_nak - nak0, run_chip_bad - bad0);
	chip_reset(0);
	a0_on = 1;
}

/* RP-L sweep: bank 0 LISTENING beside a chip at 0x50 whose memory is all 0xFF, current-address reads of the chip with a
 * hold swept across the read: a sample of the ninth clock taken after TC2 was away may land on a later clock — a data 1 that reads
 * "nobody answered". The bank must never be served beside the chip, never drive, and the router reads the chip's bytes */ /*@ W1307 */
static void rp_listen_sweep(const char *nm, const struct tm *t, unsigned long long hold, unsigned int step)
{
	unsigned long drove0, nak0, bad0, reads = 0, freed = 0;

	tm = t;
	load(6200);
	chip_reset(1);
	for (int i = 0; i < 256; i++)
		chip_mem[i] = ref_chip[i] = 0xFF;
	a0_on = 0;
	drove0 = eng_in_chip;
	nak0 = run_nak;
	bad0 = run_chip_bad;
	for (unsigned long long off = 0;; off += step) {
		unsigned long long a, b;

		E(0)->i2c_addr = SFP_TC_LISTEN | 0x50;
		consec[0] = 0;
		bank_set(0, SFP_TC_LISTEN | 0x50);
		t_read(0x50, -1, 2);
		rh_window(&a, &b);
		if (a + off > b) {
			qn = xn = 0;
			break;
		}
		stall_from = a + off;
		stall_to = stall_from + hold;
		fail_quiet = 1;
		run("RP listen sweep", 1);
		fail_quiet = 0;
		stall_from = stall_to = 0;
		reads++;
		if (BANK(0) == 0x50)
			freed++;
	}
	if (freed || eng_in_chip != drove0 || run_nak != nak0 || run_chip_bad != bad0)
		FAIL("RP P5 sweep %s, hold %llu ns: %lu reads of the chip with bank 0 listening — freed beside the chip %lu times, drove "
		     "%lu, the router saw %lu NAKed and %lu wrong reads — want all 0", nm, hold, reads, freed, eng_in_chip - drove0,
		     run_nak - nak0, run_chip_bad - bad0);
	chip_reset(0);
	a0_on = 1;
	E(0)->i2c_addr = 0x50;
}

/*@ ---- RP, the re-review's probes (W1307 §re-review N1-N6), the router's result checked */

/* N1 (R-3): at 400 kHz minimum timing a TC2 hold as long as the high phase (0.6-0.72 us) but shorter than a WORK-free gap's old
 * allowance (0.75 us) hid a clock with no "away": false contentions with both banks served, false foreign ACKs on a listening
 * bank of an empty bus. One hold per read, swept across the read; chip-less: no contention, no foreign ACK, no bank OFF */
static void rp_n1(unsigned factor, unsigned long long hold, int listen_mode)
{
	unsigned long long a, b, span;
	u32 c0, f0;
	int off = 0;

	tm = &FM;
	ins_factor = factor;
	load(9000);
	t_read(0x50, 0x10, 4);
	rh_window(&a, &b);
	xn = qn = 0;
	span = b - a;
	c0 = hdr.contention[0] + hdr.contention[1];
	f0 = hdr.foreign_ack[0] + hdr.foreign_ack[1];
	for (unsigned long long o = 0; o < span; o += 50) {
		if (listen_mode) {
			E(0)->i2c_addr = SFP_TC_LISTEN | 0x50;
			consec[0] = 0;
			bank_set(0, SFP_TC_LISTEN | 0x50);
		} else if (BANK(0) != 0x50) {
			bank_set(0, 0x50);
		}
		t_read(0x50, 0x10, 4);
		rh_window(&a, &b);
		xn = qn = 0;
		stall_from = a + o;
		stall_to = stall_from + hold;
		(void)one_read(0x50, 0x10, 4);
		stall_from = stall_to = 0;
		if (BANK(0) == SFP_TC_OFF)
			off++;
	}
	ins_factor = 1;
	E(0)->i2c_addr = 0x50;
	if (hdr.contention[0] + hdr.contention[1] != c0 || hdr.foreign_ack[0] + hdr.foreign_ack[1] != f0 || off)
		FAIL("RP N1 400k minimum x%u, hold %llu ns swept, %s: contention +%u, foreign ACK +%u, bank OFF %d — a hidden clock "
		     "read as another device", factor, hold, listen_mode ? "bank 0 listening" : "both served",
		     hdr.contention[0] + hdr.contention[1] - c0, hdr.foreign_ack[0] + hdr.foreign_ack[1] - f0, off);
}

static void rp_place(double rate, unsigned long long hold, unsigned long long lead)
{
	unsigned long long a, b, tt;

	rh_window(&a, &b);
	xn = qn = 0;
	nstalls = stall_i = 0;
	tt = a > lead ? a - lead : a;
	while (rate > 0 && nstalls < NSTALL) {
		tt += (unsigned long long)(-rp_ln(rp_urand()) / rate * 1e9);
		if (tt > b)
			break;
		stalls_from[nstalls] = tt;
		stalls_to[nstalls] = tt + (hold ? hold : rh_hold());
		nstalls++;
	}
}

/* N2-C (R-1): a chip board (A0h OFF beside the chip), the emulated A2h read at 100 kHz with 800-ns gaps that hide no clock at a
 * Poisson rate — the write-address gate refused 128 of 1,000 at 2,000/s and 743 at 20,000/s (any away voided the address): now
 * an away shorter than the shortest phase voids nothing */
static void rp_n2c(double rate, int limit)
{
	int c[RP_N] = { 0 };

	tm = &SM;
	load(9300);
	chip_reset(1);
	a0_on = 0;
	E(0)->i2c_addr = SFP_TC_OFF;
	for (int k = 0; k < 1000; k++) {
		t_read(0x51, 0x10 + k % 64, 8);
		rp_place(rate, 800, 3000);
		c[one_read(0x51, 0x10 + k % 64, 8)]++;
	}
	nstalls = stall_i = 0;
	chip_reset(0);
	a0_on = 1;
	printf("RP N2-C 100k chip board, A2h reads, %.0f gaps/s of 800 ns: %d of 1000 exact, NAK %d, garbled %d\n", rate, c[RP_OK],
	       rp_naks(c), c[RP_GARBLED]);
	if (rp_naks(c) + c[RP_GARBLED] + c[RP_SHORT] > limit)
		FAIL("RP N2-C 100k chip board, %.0f gaps/s of 800 ns: NAK %d + garbled %d > %d — a short away voided an address", rate,
		     rp_naks(c), c[RP_GARBLED], limit);
}

/* N2-E (R-1): a chip-less board whose census was unknown behind a router that reads only A0h: bank 0 frees at the first read,
 * bank 1 listens for good and kept the write-address gate on — 292 / 426 of 3,000 A0h reads NAKed at 1,500 / 2,000 holds/s
 * (the header's distribution). Limit: the r682 engine's rate on the same holds (P3: 2 + 3 per 4,000 at 2,000/s) */
static void rp_n2e(double rate, unsigned factor, int limit)
{
	int c[RP_N] = { 0 };

	tm = &SM;
	ins_factor = factor;
	load(9400);
	E(0)->i2c_addr = SFP_TC_LISTEN | 0x50;
	E(1)->i2c_addr = SFP_TC_LISTEN | 0x51;
	for (int k = 0; k < 20 && BANK(0) != 0x50; k++)
		(void)one_read(0x50, 0x10, 4);		/* the router's first reads free A0h */
	for (int k = 0; k < 3000; k++) {
		int o = 0x10 + k % 64;

		t_read(0x50, o, 8);
		rp_place(rate, 0, 0);
		c[one_read(0x50, o, 8)]++;
	}
	nstalls = stall_i = 0;
	ins_factor = 1;
	printf("RP N2-E 100k chip-less, A0h only, bank 1 listening, %.0f holds/s x%u: %d of 3000 exact, NAK %d, garbled %d\n", rate,
	       factor, c[RP_OK], rp_naks(c), c[RP_GARBLED]);
	if (rp_naks(c) + c[RP_GARBLED] + c[RP_SHORT] > limit)
		FAIL("RP N2-E 100k, %.0f holds/s x%u: NAK %d + garbled %d > %d — the write-address gate on a chip-less board", rate,
		     factor, rp_naks(c), c[RP_GARBLED], limit);
}

/* N3 (R-8): the engine's own released 1 rising slowly (a weak pull-up), no hold: the guard took the rise for the router's STOP and
 * stopped serving (at 400 kHz from a 1.5-1.8-us rise). Now SCL falling after the rise is the bit going on: no read cut, no
 * contention, the bank still served — up to a rise longer than the low phase (1.5 us at 400 kHz at 1x / 2x, 1.35 us at 3x, where
 * the engine's own look comes later into the high phase; at 1.8 us the release is still rising into the next clock's high phase
 * and the router's own bits are lost too: a bus out of specification, 300 ns there) */
static void rp_n3(const char *nm, const struct tm *t, unsigned long long rise)
{
	int cut = 0;
	u32 c0;

	tm = t;
	load(8000);
	rise_ns = rise;
	c0 = hdr.contention[0];
	for (int k = 0; k < 100; k++) {
		u32 rb = hdr.rd_bytes;

		(void)one_read(0x50, 0x10 + (k % 64), 8);
		if (hdr.rd_bytes - rb != 8)
			cut++;
	}
	rise_ns = rise_until = 0;
	if (cut || hdr.contention[0] != c0 || BANK(0) != 0x50)
		FAIL("RP N3 %s %ux, our release rising in %llu ns: %d of 100 reads cut, contention +%u, bank %#x — a slow pull-up read "
		     "as the router's STOP", nm, ins_factor, rise, cut, hdr.contention[0] - c0, BANK(0));
}

/*@ N5 (R-2): reads in TWO transactions (write the offset, STOP, read), CPU1's holds at 100 kHz: a STOP seen across a short away was
 * not believed and the second transaction followed as someone else's (15 / 104 of 6,000 NAKed at the second transaction at 2,000 /
 * 10,000 holds/s). Limit: the r682 engine's NAKs over the whole read on the same holds — 1 / 9 (W1307 rr/probe out_n5.txt) */
static int rp_split(int addr, int off, int nb)
{
	int n = addr - 0x50, si = 0, b1[1] = { off };

	fail_quiet = 1;
	t_write(addr, b1, 1);
	t_read(addr, -1, nb);
	run("RP N5", 1);
	fail_quiet = 0;
	if (sn < 3 || samples[0] || samples[1] || samples[2])
		return RP_NAK_SR;
	if (sn < 3 + 8 * nb)
		return RP_SHORT;
	si = 3;
	for (int i = 0; i < nb; i++) {
		int v = 0;

		for (int b = 0; b < 8; b++)
			v = v << 1 | samples[si++];
		if (v != E(n)->data[(off + i) & 0xFF])
			return RP_GARBLED;
	}
	return RP_OK;
}

static void rp_n5(double rate, int limit)
{
	int c[RP_N] = { 0 };

	tm = &SM;
	load(9500);
	for (int k = 0; k < 6000; k++) {
		int addr = 0x50 + (k & 1), o = 0x10 + k % 64, b1[1] = { o };

		t_write(addr, b1, 1);
		t_read(addr, -1, 8);
		rp_place(rate, 0, 0);
		c[rp_split(addr, o, 8)]++;
	}
	nstalls = stall_i = 0;
	printf("RP N5 100k split reads, %.0f holds/s: %d of 6000 exact, NAK %d, garbled %d (limit %d)\n", rate, c[RP_OK], rp_naks(c),
	       c[RP_GARBLED], limit);
	if (rp_naks(c) + c[RP_SHORT] > limit)
		FAIL("RP N5 100k split reads, %.0f holds/s: NAK %d + short %d > %d (the r682 engine's)", rate, rp_naks(c), c[RP_SHORT],
		     limit);
}

/*@ N6 (R-4): plain service at 400 kHz, no hold, an ideal router, at the engine's measured look cost: every read exact with the
 * first look at 0.4 us and at 1.4 us (past t_HD;STA: a bit-7 join), at 1x, 2x and 3x (W1307 third look: the early ACK — before it
 * every 3x read was NAKed: the path from the eighth bit's fall to the drive was 148 instructions) */
static void rp_n6(const char *nm, const struct tm *t, unsigned factor, unsigned long long wake, int judge)
{
	int c[RP_N] = { 0 };

	tm = t;
	ins_factor = factor;
	wake_ns = wake;
	load(9600);
	for (int k = 0; k < 1000; k++)
		c[one_read(0x50 + (k & 1), 0x10 + k % 64, 8)]++;
	ins_factor = 1;
	wake_ns = 400;
	printf("RP N6 %s x%u, first look %llu ns, no hold: %d of 1000 exact, NAK %d, garbled %d%s\n", nm, factor, wake, c[RP_OK],
	       rp_naks(c), c[RP_GARBLED], judge ? "" : " (not judged)");
	if (c[RP_GARBLED] || c[RP_SHORT] || (judge && c[RP_OK] != 1000))
		FAIL("RP N6 %s x%u, first look %llu ns: %d of 1000 exact, NAK %d, garbled %d — plain service at the measured look cost",
		     nm, factor, wake, c[RP_OK], rp_naks(c), c[RP_GARBLED]);
}

static void rp2_scenarios(void)
{
	const struct tm *t0 = tm;

	for (unsigned f = 1; f <= 3; f += 2)
		for (unsigned h = 600; h <= 720; h += 120) {
			SH_ALLOW(rp_n1(f, h, 0));
			SH_ALLOW(rp_n1(f, h, 1));
		}
	SH_ALLOW(rp_n2c(2000, 2));
	SH_ALLOW(rp_n2c(20000, 2));
	SH_ALLOW(rp_n2e(1500, 1, 5));
	SH_ALLOW(rp_n2e(2000, 2, 5));
	rp_n3("100k", &SM, 4500);
	for (unsigned f = 1; f <= 3; f++)
		for (unsigned long long r = 1200; r <= (f < 3 ? 1500u : 1350u); r += 150) {
			ins_factor = f;
			rp_n3("400k minimum", &FM, r);
			ins_factor = f;
			rp_n3("400k 50 %", &SYM400, r);
		}
	ins_factor = 1;
	rp_n5(2000, 1);
	rp_n5(10000, 9);
	for (unsigned f = 1; f <= 3; f += 2) {
		ru_case("400k minimum ", &FM, f);
		ru_case("100k ", &SM, f);
	}
	for (unsigned f = 1; f <= 3; f++) {
		rp_n6("400k minimum", &FM, f, 400, 1);
		rp_n6("400k minimum", &FM, f, 1400, 1);
		rp_n6("400k 50 %", &SYM400, f, 400, 1);
		rp_n6("400k 50 %", &SYM400, f, 1400, 1);
	}
	tm = t0;
}

/*@ RU (W1307 fourth look, the auditor's ua.c): an address byte for 0x50 (served, both banks served: the early ACK is armed after its
 * seventh bit) cut inside its R/W bit — by a STOP, by a repeated START (then a STOP), or by the clock stopping high for 20 ms —
 * 100 rounds each at 400 kHz minimum timing and 100 kHz, 1x and 3x: the engine never drives in the cut transaction, the bus is
 * never left held (WD), and the next read is exact */
static void ru_case(const char *tag, const struct tm *speed, unsigned int f)
{
	unsigned long drives = 0, bad = 0;

	tm = speed;
	load(91);
	ins_factor = f;
	for (int k = 0; k < 300; k++) {
		int kind = k % 3;
		unsigned long d0 = eng_drive;

		start();
		for (int i = 6; i >= 0; i--)
			bit((0x50 >> i) & 1);
		w(tm->hddat);			/* the R/W bit: a read, cut while SCL is high */
		q(OP_SDA, kind == 0 ? 0 : 1, 0);
		w(tm->low - tm->hddat);
		q(OP_SCL, 1, 0);
		if (kind == 0) {		/* a STOP */
			w(tm->susto);
			q(OP_SDA, 1, 0);
			w(tm->buf);
		} else if (kind == 1) {		/* a repeated START, then a STOP */
			w(tm->susta);
			q(OP_SDA, 0, 0);
			w(tm->hdsta);
			q(OP_SCL, 0, 0);
			stop();
		} else {			/* the clock stopped high */
			w(20000000);
		}
		raw_run(1000);
		drives += eng_drive - d0;
		bad += one_read(0x50, (k * 13) & 0x7F, 4) != 0;
	}
	ins_factor = 1;
	printf("RU %s%ux: 300 address bytes cut in their R/W bit (STOP / re-START / stopped clock), %lu engine drive(s) in them, %lu "
	       "next read(s) not exact\n", tag, f, drives, bad);
	if (drives || bad)
		FAIL("RU %s%ux: %lu engine drive(s) in a cut address byte, %lu next read(s) not exact", tag, f, drives, bad);
}

static void rp_scenarios(void)
{
	const struct tm *t0 = tm;
	unsigned long long w0 = wake_ns;

	wake_ns = 400;
	rp_pause();
	rp_sloppy();
	rp_long_sr();
	rp_holds(2000, 5);
	rp_holds(10000, 22);
	SH_ALLOW(rp_listen("100k, CPU1 busy x2, 2,000 holds/s", &SM, 1, 2000, 2, 0, 0, 0));
	SH_ALLOW(rp_listen("100k, CPU1 busy x3, 10,000 holds/s", &SM, 1, 10000, 3, 0, 0, 0));
	SH_ALLOW(rp_listen("100k, 30-us pause after each byte and START", &SM, 1, 2000, 2, 30000, 0, 30000));
	SH_ALLOW(rp_listen("100k, 15-us pause before each ACK clock", &SM, 1, 2000, 2, 0, 15000, 0));
	SH_ALLOW(rp_listen("400k minimum, CPU1 busy x3", &FM, 1, 2000, 3, 0, 0, 0));
	SH_ALLOW(rp_listen("400k 50 %, CPU1 busy x3", &SYM400, 1, 2000, 3, 0, 0, 0));
	SH_ALLOW(rp_write_cycle("100k", &SM, 0));
	SH_ALLOW(rp_write_cycle("100k", &SM, 30000));
	SH_ALLOW(rp_write_cycle("400k50", &SYM400, 0));
	SH_ALLOW(rp_write_cycle("400k50", &SYM400, 30000));
	SH_ALLOW(rp_chip_board("400k minimum", &FM));
	SH_ALLOW(rp_chip_board("400k 50 %", &SYM400));
	SH_ALLOW(rp_chip_board("100k", &SM));
	SH_ALLOW(rp_chip_sweep("400k minimum", &FM, 1500, 20));
	SH_ALLOW(rp_chip_sweep("400k minimum", &FM, 3000, 20));
	SH_ALLOW(rp_chip_sweep("400k 50 %", &SYM400, 1500, 20));
	SH_ALLOW(rp_chip_sweep("400k 50 %", &SYM400, 3000, 20));
	SH_ALLOW(rp_chip_sweep("100k", &SM, 6000, 50));
	SH_ALLOW(rp_listen_sweep("400k minimum", &FM, 1500, 20));
	SH_ALLOW(rp_listen_sweep("400k 50 %", &SYM400, 3000, 20));
	SH_ALLOW(rp_listen_sweep("100k", &SM, 6000, 50));
	tm = t0;
	wake_ns = w0;
}

int main(void)
{
	stock_clauses("");
	stray_period = STRAY_PERIOD;		/* K */
	stray_next = ~0ULL;
	stray_wakes = 0;
	stock_clauses("K ");
	printf("K stray wakes: %lu (strays counted %u, clock_only %u)\n", stray_wakes, hdr.strays, hdr.clock_only);
	stray_period = 0;

	clause_f("100k, 1000 clocks, gap 0.5 ms", &SYM100, 1000, 500000);
	clause_f("100k, 8000 clocks, gap 0.5 ms", &SYM100, 8000, 500000);
	clause_f("100k, 100 clocks, gap 20 us", &SYM100, 100, 20000);
	clause_f("100k, 8000 clocks, gap 10 ms", &SYM100, 8000, 10000000);
	clause_f("31k bit-banged, 2500 clocks", &BB31, 2500, 500000);
	clause_f("400k, 8000 clocks, gap 0.2 ms", &SYM400, 8000, 200000);

	clause_b7("100k minimum, look at 10 us", &SM, 10000, 1);
	clause_b7("400k minimum, look at 2.0 us", &FM, 2000, 1);
	clause_b7("400k 50%, look at 2.7 us", &SYM400, 2700, 1);
	clause_b7("400k 50%, look at 3.2 us", &SYM400, 3200, 1);
	clause_b7("400k minimum, look at 3.0 us", &FM, 3000, 0);
	clause_b7("400k minimum, look at 4.0 us", &FM, 4000, 0);

	clause_d("100k, SDA leads by 10 ns", &SYM100, 10, 400);
	clause_d("100k, SDA leads by 20 ns", &SYM100, 20, 400);
	clause_d("400k, SDA leads by 10 ns", &SYM400, 10, 400);
	clause_d("400k, SDA leads by 20 ns", &SYM400, 20, 400);
	clause_d("100k, leads 20 ns, look at 10-11.5 us", &SM, 20, 10000);	/* joined in bit 7's high phase: join_address confirms */

	clause_r("400k minimum, TC2 held 2.5 us", &FM, 2500);
	clause_r("400k 50%, TC2 held 3.0 us", &SYM400, 3000);

	clause_e("400k minimum, TC2 held 1.0 us", &FM, 1000);
	clause_e("400k minimum, TC2 held 1.5 us", &FM, 1500);
	clause_e("400k 50%, TC2 held 1.6 us", &SYM400, 1600);
	clause_e("400k 50%, TC2 held 2.0 us", &SYM400, 2000);

	hold_scenarios();
	ct_scenarios();
	rp_scenarios();
	rp2_scenarios();
	if (sh_sum(hdr.contention) != sh_cont_ok || sh_sum(hdr.foreign_ack) != sh_foreign_ok ||
	    sh_sum(hdr.listen_free) != sh_free_ok || sh_sum(hdr.listen_undecided) != sh_und_ok)
		FAIL("SH false evidence: contention %lu (allowed %lu), foreign ACKs %lu (%lu), listen free %lu (%lu), undecided %lu "
		     "(%lu) outside the clauses that make them", sh_sum(hdr.contention), sh_cont_ok, sh_sum(hdr.foreign_ack),
		     sh_foreign_ok, sh_sum(hdr.listen_free), sh_free_ok, sh_sum(hdr.listen_undecided), sh_und_ok);
	printf("SH evidence: contention %lu, foreign ACKs %lu, listen free %lu, listen undecided %lu, held %u\n",
	       sh_sum(hdr.contention), sh_sum(hdr.foreign_ack), sh_sum(hdr.listen_free), sh_sum(hdr.listen_undecided), hdr.held);
	printf("engine counters: wakes %u starts %u txn %u nomatch %u rd %u wr %u timeouts %u joined_late %u refused %u "
	       "wp_refused %u strays %u clock_only %u bit7_joins %u\n", hdr.wakes, hdr.starts, hdr.txn, hdr.nomatch, hdr.rd_bytes,
	       hdr.wr_bytes, hdr.timeouts, hdr.joined_late, hdr.refused, hdr.wp_refused, hdr.strays, hdr.clock_only,
	       hdr.bit7_joins);
	if (wd_fired)
		printf("FAIL WD bus watchdog: %lu run(s) ended with the bus held\n", wd_fired);
	printf("%s\n", fails ? "SIM TEST FAILED" : "SIM TEST PASSED");
	return fails ? 1 : 0;
}
