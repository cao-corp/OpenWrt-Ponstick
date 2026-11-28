/* join_test — host test of join.h (sfp_i2c_sw's late join). cc -O2 -o join_test test/join_test.c (from engine/) && ./join_test
 * Enumerates every address byte x every entry point (in the high phase of symbol k, or in the low phase before it) and
 * drives the bus the way a master does: START phase, 8 address bits, the ACK slot, then a STOP when nobody acknowledged,
 * or data when a foreign device did. Clauses:
 *   A  our four bytes 0xA0-0xA3: entries H0 (the START), H1 (bit 7), L1 (before bit 7) decode right, at bit 0
 *   B  our four bytes: no entry ever decodes WRONG (another byte, or at the wrong symbol)
 *   C  probes nobody answers (a dedicated bus): the only claims are 7-bit 0x28 / 0x68, and only from late entries
 *   D  positive control: a corrupted pattern must fail A
 * Informational: claims on a bus shared with devices that ACK (the documented exposure).
 * Exit 0 all clauses hold · 1 a clause failed. */
#include <stdio.h>
#include <string.h>
#define JOIN_CONST
#include "../join.h"

#define STOP 9
static int run(const unsigned char *bus, int n, int start, int high, int *used)
{
	struct join j;
	int i = start, r;

	if (high) {
		if (bus[i] == STOP)
			return JOIN_NOMATCH;
		join_init(&j, 1, bus[i++]);
	} else {
		join_init(&j, 0, 0);
	}
	for (r = join_decide(&j); r == JOIN_MORE; r = join_feed(&j, bus[i++]))
		if (i >= n || bus[i] == STOP)
			return JOIN_NOMATCH;
	*used = (int)j.n;
	return r;
}

static int build(unsigned char *bus, int addr, int acked, int data)
{
	int n = 0, i;

	bus[n++] = 0;				/* START phase */
	for (i = 7; i >= 0; i--)
		bus[n++] = (addr >> i) & 1;
	bus[n++] = acked ? 0 : 1;		/* ACK slot */
	if (acked)
		for (i = 7; i >= 0; i--)
			bus[n++] = (data >> i) & 1;
	bus[n++] = STOP;
	return n;
}

static int check(int quiet)
{
	unsigned char bus[32];
	int fails = 0, addr, start, high, used, r, n, probe_claims = 0, shared_claims = 0, d;
	static const int datas[] = { 0x00, 0x55, 0xA0, 0xFF, 0x50, 0x28 };

	for (addr = 0; addr < 256; addr++) {
		int ours = (addr >> 2) == 0x28;

		n = build(bus, addr, 0, 0);
		for (start = 0; start <= 9; start++)
			for (high = 1; high >= 0; high--) {
				int expect_ok = ours && (start == 0 ? high : start == 1);

				if (!high && start == 0)
					continue;
				r = run(bus, n, start, high, &used);
				if (ours) {
					int right = r == addr && used == 9 - start;

					if (r >= 0 && !right) {
						if (!quiet)
							printf("B FAIL %#04x %c%d -> %#04x after %d\n", addr, high ? 'H' : 'L', start, r, used);
						fails++;
					}
					if (expect_ok && !right) {
						if (!quiet)
							printf("A FAIL %#04x %c%d -> %d\n", addr, high ? 'H' : 'L', start, r);
						fails++;
					}
				} else if (r >= 0) {
					probe_claims++;
					if (((addr >> 1) != 0x28 && (addr >> 1) != 0x68) || start == 0) {
						if (!quiet)
							printf("C FAIL probe %#04x %c%d claimed as %#04x\n", addr >> 1, high ? 'H' : 'L', start, r);
						fails++;
					}
				}
			}
		if (!ours)
			for (d = 0; d < 6; d++) {
				n = build(bus, addr, 1, datas[d]);
				for (start = 0; start < n - 1; start++)
					for (high = 1; high >= 0; high--)
						if ((high || start) && run(bus, n, start, high, &used) >= 0)
							shared_claims++;
			}
	}
	if (!quiet)
		printf("probe claims (dedicated bus): %d · shared-bus claims (informational): %d\n", probe_claims, shared_claims);
	return fails;
}

int main(void)
{
	join_tables();
	int fails = check(0), ctl;
	unsigned char saved = JP[3];

	/* D: corrupt the pattern (bit 5 of 0xA0 read as 0) — clause A must catch it */
	JP[3] = 0;
	join_tables();
	ctl = check(1);
	JP[3] = saved;
	join_tables();
	printf("A/B/C: %s · D (corrupted pattern caught): %s\n", fails ? "FAIL" : "ok", ctl ? "ok" : "FAIL — the test is blind");
	return (fails || !ctl) ? 1 : 0;
}
