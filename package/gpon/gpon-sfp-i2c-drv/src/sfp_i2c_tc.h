/* SPDX-License-Identifier: GPL-2.0 */
/*@
 * sfp_i2c_tc.h — the contract between mod_sfp_i2c (the host) and sfp_i2c_tc.bin, OUR SFP EEPROM engine, which replaces the
 * vendor's closed sfp_i2c_vpe.bin (W705, TASKS #535 blocker a).
 *
 * WHY A HARDWARE THREAD: the engine bit-bangs the host's I2C (GPIO 39/40) and must see a START within the master's
 * tHD;STA (~4.5 us at 100 kHz). A Linux interrupt arrives too late ~3% of the time (W705 §5); a thread context parked in
 * WAIT wakes 0.3-0.7 us after the edge WITH ITS VPE TO ITSELF (measured, tc2poll, 2026-10-07). The 34Kc has 4 TCs and 2 VPEs;
 * SMP Linux needs one TC per VPE, so the engine runs on TC2 — the vendor ran on VPE1's own TC, which SMP Linux needs for CPU1.
 * SHARING VPE1 WITH CPU1 the first look is later: CPU1 takes the same interrupt and its exception entry holds the VPE's other
 * thread contexts — measured on the spare (W1239 step 0, software trigger, 5,000-10,000 per load): median 0.8-2.0 us with
 * CPU1 idle, 1.9-3.2 us with CPU1 busy, 99th percentile up to 4.4 us. A late first look is joined at bit 7 (join.h), in its low
 * or (since W1239) its high phase.
 *
 * THE IMAGE: linked at SFP_TC_LINK (vpe1_load_addr, KSEG0: no TLB), entered at offset 0, this header at SFP_TC_HDR_OFF.
 * The engine never takes an exception by construction (KSEG0/KSEG1 only, no CP0 write — the blob gate checks the disassembly), so
 * it can share a VPE with a Linux CPU: the VPE's CP0 state belongs to Linux.
 * The shared region (EEPROM data, flags, doorbell) is unchanged: drv_sfp_i2c.h's struct sfp_i2c_region at 0x9F200200, so
 * the daemon and the 14 ioctls do not change.
 */
#ifndef SFP_I2C_TC_H
#define SFP_I2C_TC_H

#define SFP_TC_FW_NAME		"sfp_i2c_tc.bin"
#define SFP_TC_LINK		0x83F00000u	/* = vpe1_load_addr on our cmdline; the host refuses any other */
#define SFP_TC_WINDOW		0x4000u		/*@ the RAM still hidden from Linux there (DEVIATIONS F-VPE1-RAM): the kernel's own
						 * CONFIG_CMDLINE (falcon/config-6.18) gives Linux [0, 63 MiB) and [0x03f04000, 64 MiB) back
						 * (`mem=63M mem=1008K@0x3f04000`), so [0x03f00000, 0x03f04000) = 16 KiB is nobody's but this
						 * engine's; it bounds mem_size, and gate 2jn clause A derives the hole from that line and fails
						 * when this exceeds it (the 8 KiB of the 4-KiB-page line `mem=1016K@0x3f02000` is gone with that
						 * line, W1336). The rest of vpe1_mem is Linux's */
#define SFP_TC_HDR_OFF		0x20u
#define SFP_TC_MAGIC		0x53465054u	/* 'SFPT' */
#define SFP_TC_VERSION		3u	/*@ 2: W1291 — the listen state and the collision guard, eight counters more; 3: W1307 — the away
					 * calibration (aways, away_peak, margin_min) */
#define SFP_TC_TC		2		/* the thread context */
#define SFP_TC_VPE		1		/* UP: the VPE it is bound to, its own. SMP: the VPE whose ICU carries GPIO1 (CPU0's),
						 * shared with that Linux CPU — mod_sfp_i2c reads it off the ICUs */ /*@ W707 §3 */

/* engine states (hdr.state) — the SMP handshake reads them: a Linux CPU sharing the VPE takes the same interrupt,
 * masks the pin, and unmasks it again only while it reads IDLE */ /*@ W707 §3 */
#define SFP_TC_ST_BOOT		0	/* not started yet (the host zeroed the header) */
#define SFP_TC_ST_IDLE		1	/* about to re-arm the pin and WAIT (published before the re-arm) */
#define SFP_TC_ST_BUSY		2	/* awake: looking at the bus or following a transaction (published right after WAIT) */
/* SFP-TC-SHARE: a bank's i2c_addr (struct inst +0x3C2, set by the host's oracle ioctl addr_set) is the HOST's
 * request, one of
 * 0x00-0x7F SERVE that 7-bit address
 * 0x80 | a LISTEN at address a (a = 0x50 / 0x51): never ACK, never drive; decide on the router's own address byte (listen)
 * 0xFF OFF (never "listening at 0x7F"; any other value >= 0x80 whose low seven bits are not 0x50 / 0x51 is off too —
 * the vendor's "0x80 or higher values disable this EEPROM instance" holds for every value it ever wrote)
 * The engine never writes i2c_addr. Its own decisions — LISTEN -> served (a NAKed address byte nobody acknowledged) or OFF (two
 * foreign ACKs in a row on address bytes seen whole), served -> LISTEN (contention) — live in its memory and are published as
 * hdr.bank[]; a new request of the host starts the bank again from it. Both banks start OFF (data_init). */ /*@ W1291, W1298 */
#define SFP_TC_LISTEN		0x80u
#define SFP_TC_OFF		0xFFu
#define SFP_TC_FOREIGN_OFF	2u	/* foreign ACKs IN A ROW that turn a LISTEN bank OFF */

struct sfp_tc_hdr {
	/* written by the build */
	u32 magic;		/* SFP_TC_MAGIC */
	u32 version;		/* SFP_TC_VERSION */
	u32 hdr_size;		/* sizeof(struct sfp_tc_hdr) */
	u32 link;		/* SFP_TC_LINK — the address the image runs at */
	u32 image_size;		/* bytes the host copies (the file) */
	u32 mem_size;		/* bytes the engine uses from link: image + bss + stack (the host zeroes past the file) */
	/* written by the engine */
	u32 state;		/* SFP_TC_ST_* */
	u32 seq;		/* +1 after every counter update — the host re-reads until two reads agree */
	u32 wakes;		/* WAIT returns */
	u32 starts;		/* START conditions followed */
	u32 txn;		/* address bytes that matched one of the two banks */
	u32 nomatch;		/* address bytes for someone else (seen whole, from the START) */
	u32 rd_bytes;
	u32 wr_bytes;
	u32 timeouts;		/* a bus edge that never came (the transaction was abandoned) */
	u32 joined_late;	/* START already past when the engine looked (join.h, bit-7 alignment) */
	u32 refused;		/* entered too late to decode the address byte: the host saw a NAK (a miss) */
	u32 busy_ticks;		/* Count ticks (CPU/2) spent following transactions */
	u32 busy_max;		/* the longest one */
	u32 isa0write;		/*@ the A0 write level (the firmware's load+0xFDC, the host copy's .bss.isa0write) */
	u32 wp_refused;		/* SFP-TC-WP: host data bytes whose change wp[] blocked, in whole or in part */ /*@ TASKS #624 */
	/* SFP-TC-OWN: the engine engages only on its own bus — an SDA fall of its line or a START phase on it */ /*@ TASKS #761, W1239 */
	u32 strays;		/* wakes with no SDA fall of ours pending and no START phase: another interrupt of the shared VPE */
	u32 clock_only;		/* of those, wakes that found the bus busy: a clock moving without our START (someone else's traffic,
				 * ignored) — non-zero on a host whose cages share SCL */
	u32 bit7_joins;		/* of joined_late, the joins entered in bit 7's HIGH phase (a first look after t_HD;STA + t_LOW) */
	/* SFP-TC-SHARE: a bank serves its address only where no other device answers it. Per bank (0 = A0h, 1 = A2h): */ /*@ W1291, W1298 */
	u32 foreign_ack[2];	/* LISTEN: whole address bytes ACKed by another device (the second in a row turns the bank OFF) */
	u32 listen_free[2];	/* LISTEN: address bytes nobody ACKed (the bank then serves) */
	u32 listen_undecided[2];	/* LISTEN: samples that decided nothing (a hold, mixed reads, a late join that saw an ACK) */
	u32 contention[2];	/* SERVING: transactions in which a 1 released in step read back 0 (another device driving): the
				 * engine stops driving and LISTENS again */
	u32 held;		/*@ decisions not taken because TC2 was away for as long as an SCL phase (W1307: from its CP0 Count) —
				 * a listen or guard sample, an ACK, an SDA edge read as START / STOP */
	u32 bank[2];		/* what each bank answers now: its address, 0x80 | it (LISTEN), 0xFF (OFF) */
	/*@ SFP-TC-SHARE (W1307 R-5): the own-clock rule's calibration, in Count ticks (5 ns) */
	u32 aways;		/* gaps between two looks longer than the engine's own code allows: TC2 held */
	u32 away_peak;		/* the longest such gap */
	u32 margin_min;		/* the smallest margin a gap NOT counted as away left under its allowance (0xFFFFFFFF = none yet);
				 * near 0 on a unit = the allowance is tight for this SoC */
};

#endif
