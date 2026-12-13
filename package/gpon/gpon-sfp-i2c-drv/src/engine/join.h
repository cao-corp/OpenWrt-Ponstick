/* SPDX-License-Identifier: GPL-2.0 */
/*@
 * The LATE-JOIN decision of sfp_i2c_sw, as a pure function (no I/O) so the kernel module and the host test (join_test.c)
 * run the same code.
 *
 * Linux reaches the SDA interrupt microseconds after the START, the firmware within nanoseconds. Measured 2026-10-07 on
 * the live unit: a cold entry lands in the START's low phase or in bit 7 — never later in the quiet case. The address
 * byte is therefore matched by ALIGNMENT against the only bytes we answer, 0xA0-0xA3 = 1 0 1 0 0 0 a b, preceded by the
 * START phase (SDA low, SCL high). JP[] is that pattern; alignment s says "the first symbol seen is JP[s]".
 *
 * POLICY (join_test.c enumerates every address byte x every entry point x every policy): own alignments
 *   s = 0  entry in a high phase with SDA low  — taken as the START phase
 *   s = 1  entry in a high phase with SDA high (bit 7 of 1 0 1 0 ...), or in a low phase (before bit 7's rising edge).
 *          The high-phase form is reached only with an SDA fall of our line pending (sfp_i2c_tc.c SFP-TC-OWN, W1239): without
 *          one, both lines high is an idle bus; before W1239 a wake always read it so and slept, so the late join ended half a
 *          bit earlier than this policy allows (W1237 §2.3 B)
 * An alignment is accepted only when it is the one own candidate left AND no LATER alignment t = 2..8 still fits — a late
 * entry into an address byte nobody acknowledges reads 1 in its ACK slot and is followed by a STOP, so a late alignment that
 * predicts more symbols than were seen is out. Wider policies (s up to 3) recover later entries but answer probes of more
 * foreign addresses; this one answers probes of 0x28/0x68 only, and only when the probe itself was entered late.
 * ⚠ THE SAFETY MODEL IS A DEDICATED BUS: our own missed transactions end in a NAK + STOP, so no data phase exists to be
 * misread. A host that shares the SFP bus with OTHER devices (non-standard — every SFP is 0x50/0x51, so cages cannot share)
 * exposes any late entry, even s = 0, to misreading their data phases. The firmware, never late, has no such exposure.
 */
#ifndef SFP_I2C_SW_JOIN_H
#define SFP_I2C_SW_JOIN_H

#define JOIN_WILD	2
#define JOIN_MORE	(-1)	/* feed another symbol */
#define JOIN_NOMATCH	(-4)
#define JOIN_AMBIG	(-5)

#ifndef JOIN_CONST
#define JOIN_CONST const
#endif
static JOIN_CONST unsigned char JP[9] = { 0, 1, 0, 1, 0, 0, 0, JOIN_WILD, JOIN_WILD };

struct join {
	unsigned char obs[10];
	unsigned int n, own, late;	/* own / late: bitmasks of alignments still consistent */
	unsigned int bits;		/*@ the symbols seen, the latest in bit 0 (W1298: the address byte without a loop) */
};

/*@ W1298 (B1): the decision is INCREMENTAL. jt_own[i][v] / jt_late[i][v] = the alignments s that still fit when the symbol seen at
 * position i is v (own: JP[s+i] matches; late: also the unanswered ACK slot, read 1, at s + i == 9) — built once from JP by
 * join_tables() (the engine's data_init; join_test after it mutates JP), so a fed symbol costs two ANDs and a few compares
 * instead of re-fitting every alignment over every symbol seen (305-507 instructions between two looks on the target, nine
 * times per transaction — longer than a 400-kHz phase: W1298 §8.2). The verdicts are join_fits' exactly (join_test). */
static unsigned short jt_own[10][2], jt_late[10][2];
static unsigned char jt_pref[10];	/* jt_pref[s] = JP[1..s-1] as bits: the part of the address byte alignment s never saw */

static inline void join_tables(void)
{
	unsigned int i, v, s;

	for (i = 0; i < 10; i++)
		for (v = 0; v < 2; v++) {
			unsigned short o = 0, l = 0;

			for (s = 0; s <= 8; s++) {
				if (s + i < 9 && (JP[s + i] == JOIN_WILD || JP[s + i] == v)) {
					o |= (unsigned short)(1u << s);
					l |= (unsigned short)(1u << s);
				} else if (s + i == 9 && v == 1) {
					l |= (unsigned short)(1u << s);	/* late: the unanswered ACK slot reads 1 */
				}
			}
			jt_own[i][v] = o;
			jt_late[i][v] = l;
		}
	for (s = 0; s < 10; s++) {
		unsigned int pf = 0;

		for (i = 1; i < s && i <= 8; i++)
			pf = (pf << 1) | (JP[i] == JOIN_WILD ? 0 : JP[i]);
		jt_pref[s] = (unsigned char)pf;
	}
}

static inline void join_take(struct join *j, int sym)
{
	unsigned int i = j->n, v = sym ? 1 : 0;

	j->obs[j->n++] = (unsigned char)v;
	j->bits = (j->bits << 1) | v;
	if (i < 10) {
		j->own &= jt_own[i][v];
		j->late &= jt_late[i][v];
	} else {
		j->own = j->late = 0;
	}
}

/* after join_init and after each fed symbol: the address byte, JOIN_MORE, or a refusal (the masks are already filtered) */
static inline int join_decide(struct join *j)
{
	unsigned int done, s;

	if (!j->own)
		return JOIN_NOMATCH;
	done = j->n <= 9 ? j->own & (1u << (9 - j->n)) : 0;	/* the alignment that has seen its whole byte now */
	if (!done)
		return j->n >= 9 ? JOIN_AMBIG : JOIN_MORE;
	if (j->own != done || j->late)
		return JOIN_AMBIG;
	s = 9 - j->n;			/* bits 1..8 of the byte: JP's prefix the alignment never saw, then the symbols seen */
	if (!s)
		return (int)(j->bits & 0xFF);
	return (int)(((unsigned int)jt_pref[s] << (9 - s)) | (j->bits & ((1u << (9 - s)) - 1)));
}

static inline int join_feed(struct join *j, int sym)
{
	join_take(j, sym);
	return join_decide(j);
}

/* entry_high: entry inside a high phase (sym = its SDA level); otherwise a low phase (sym ignored) */
static inline void join_init(struct join *j, int entry_high, int sym)
{
	j->n = 0;
	j->bits = 0;
	j->late = 0x1FCu;			/* t = 2..8 */
	if (entry_high) {
		j->own = sym ? 1u << 1 : 1u << 0;
		join_take(j, sym);
	} else {
		j->own = 1u << 1;
	}
}


#endif
