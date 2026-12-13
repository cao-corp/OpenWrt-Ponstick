// SPDX-License-Identifier: GPL-2.0
/*@
 * icount_h.c — gate 2jn clause I (W1298 re-review, W1307 R-6): how many instructions does the engine execute between two of its
 * looks at the bus, and does each gap stay within what the engine allows itself (LOOK_TICKS + WORK)? The engine source
 * (-DENGINE_C="…/sfp_i2c_tc.c", -DSFP_TC_HOST: its I/O calls gin / gpeek / now / gw are functions here) compiled with the
 * target's own flags (build_engine.sh) into a freestanding MIPS program with a scripted I2C master; gate_sfp_tc.py runs it under
 * qemu-mips with one instruction per block and the exec log; gin() records the allowance the engine grants the gap that ends
 * there. SCEN: 1 a current-address read of 2 bytes · 2 a LISTEN bank, nobody answers · 3 a write (offset + 2 bytes) · 4 a random
 * read (offset, repeated START, 2 bytes). HALF_NS = half an SCL period (5000 = 100 kHz, 1250 = 400 kHz). Not for the host cc.
 */
typedef unsigned char u8;
typedef unsigned int u32;
unsigned char sim_region[0x7AC] __attribute__((aligned(8)));
void sim_cost(unsigned int n) { (void)n; }	/* the simulator's cost model: nothing on the target (io.h: COST is empty there) */
#include ENGINE_C		/* the gate passes the engine source: -DENGINE_C="…/engine/sfp_i2c_tc.c" */

#ifndef HALF_NS
#define HALF_NS 5000
#endif
#define HALF (HALF_NS / 5)		/* ticks */
#ifndef SCEN
#define SCEN 1
#endif

static u32 h_T;			/* 5-ns ticks (the engine's Count) */
static int h_mscl = 1, h_msda = 1, h_slow, h_latch, h_armed, h_prev = 1;
struct h_ev { u32 t; u8 scl, sda; };
static struct h_ev h_q[400];
static int h_n, h_i;

static int h_sda(void) { return h_msda && !h_slow; }
static void h_line(void)
{
	int l = h_sda();

	if (h_prev && !l && h_armed)
		h_latch = 1;
	h_prev = l;
}
static void h_to(u32 t)
{
	while (h_i < h_n && h_q[h_i].t <= t) {
		h_mscl = h_q[h_i].scl;
		h_msda = h_q[h_i].sda;
		h_i++;
		h_line();
	}
}
static u32 h_allow[120000];
static int h_na;
static void h_exit(void)
{
	register long a0 __asm__("$4") = 1;
	register long a1 __asm__("$5") = (long)h_allow;
	register long a2 __asm__("$6") = (long)(h_na * 4);
	register long v0 __asm__("$2") = 4004;
	__asm__ __volatile__("syscall" : "+r"(v0) : "r"(a0), "r"(a1), "r"(a2) : "memory");
	__asm__ __volatile__("li $2, 4001\n\tli $4, 0\n\tsyscall");
	for (;;)
		;
}
u32 gin(void)
{
	if (h_na < 119998) {
		h_allow[h_na++] = allow;
		h_allow[h_na++] = (u32)(unsigned long)__builtin_return_address(0);
	}
	h_T += 6;
	h_to(h_T);
	return (h_mscl ? (1u << 8) : 0) | (h_sda() ? (1u << 7) : 0) | 0x1E6D;
}
u32 gpeek(void)
{
	h_T += 6;
	h_to(h_T);
	return (h_mscl ? (1u << 8) : 0) | (h_sda() ? (1u << 7) : 0) | 0x1E6D;
}
u32 gcap(void)
{
	h_T += 6;
	h_to(h_T);
	return h_latch ? (1u << 7) : 0;
}
void gw(u32 off, u32 v)
{
	h_T += 2;
	h_to(h_T);
	if (v & (1u << 7)) {
		if (off == G_DIRSET)
			h_slow = 1;
		if (off == G_DIRCLR)
			h_slow = 0;
		if (off == G_IRNCR)
			h_latch = 0;
		if (off == G_IRNENSET)
			h_armed = 1;
		h_line();
	}
}
u32 now(void) { return h_T; }
void park(void)
{
	for (;;) {
		if (h_latch && h_armed) {
			h_T += 80;
			h_to(h_T);
			return;
		}
		if (h_i >= h_n)
			h_exit();
		if (h_q[h_i].t > h_T)
			h_T = h_q[h_i].t;
		h_to(h_T);
	}
}

static u32 h_t;
static int h_s = 1, h_d = 1;
static void h_put(u32 dt, int scl, int sda)
{
	h_t += dt;
	if (scl >= 0)
		h_s = scl;
	if (sda >= 0)
		h_d = sda;
	h_q[h_n].t = h_t;
	h_q[h_n].scl = (u8)h_s;
	h_q[h_n].sda = (u8)h_d;
	h_n++;
}
static void h_bit(int sda)		/* SCL low on entry and exit */
{
	h_put(60, -1, sda);
	h_put(HALF - 60, 1, -1);
	h_put(HALF, 0, -1);
}
static void h_byte(int v)
{
	int i;

	for (i = 7; i >= 0; i--)
		h_bit((v >> i) & 1);
}

void __start(void)
{
	int i;

	data_init();
	sda = 1u << 7;
	scl = 1u << 8;
	R->inst[0].i2c_addr = SCEN == 2 ? (SFP_TC_LISTEN | 0x50) : 0x50;
	R->inst[1].i2c_addr = 0x51;
	for (i = 0; i < 256; i++)
		R->inst[0].data[i] = (u8)(0x5A ^ i);
	R->processing_enable = 1;
	h_t = 4000;
	h_put(0, 1, 0);			/* START */
	h_put(HALF - 200 > 120 ? HALF - 200 : 120, 0, -1);
	if (SCEN == 3) {		/* a write: offset 0x10, two data bytes */
		h_byte(0xA0); h_bit(1);
		h_byte(0x10); h_bit(1);
		h_byte(0x3C); h_bit(1);
		h_byte(0xC3); h_bit(1);
	} else if (SCEN == 4) {		/* a random read: offset, repeated START, two bytes */
		h_byte(0xA0); h_bit(1);
		h_byte(0x10); h_bit(1);
		h_put(60, -1, 1); h_put(HALF - 60, 1, -1); h_put(HALF, -1, 0); h_put(HALF, 0, -1);	/* Sr */
		h_byte(0xA1); h_bit(1);
		h_byte(0xFF); h_bit(0);
		h_byte(0xFF); h_bit(1);
	} else {
	h_byte(0xA1);
	h_bit(1);			/* the ACK slot: released */
	}
	if (SCEN == 1) {
		h_byte(0xFF);		/* the engine's first byte: the master's SDA released */
		h_bit(0);		/* ACK */
		h_byte(0xFF);
		h_bit(1);		/* NACK */
	}
	h_put(60, -1, 0);		/* STOP */
	h_put(HALF, 1, -1);
	h_put(HALF, -1, 1);
	h_put(10000, -1, -1);
	for (;;)
		engine_step();
}
