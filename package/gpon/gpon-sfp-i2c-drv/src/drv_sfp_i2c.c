// SPDX-License-Identifier: GPL-2.0
/*@
 * drv_sfp_i2c.c — SFP EEPROM emulation (mod_sfp_i2c) for the Lantiq/Intel FALC ON GPON SFP.
 *
 * Ported from the 7.5.1 binary oracle; there is no public source for this module. Every offset,
 * width, constant and return code is from the decodes listed in drv_sfp_i2c.h, and the binding
 * summary of adjudications/traps/deviations is
 *     port_scoping/SFP_I2C_PORT_BRIEFING_2026-08-19.md
 *
 * WHAT THIS MODULE IS. The SoC emulates the SFF-8472 A0/A2 EEPROM pages that the host router reads
 * over I2C to identify the module — there is no physical EEPROM chip. The BYTE-LEVEL I2C slave state
 * machine is OUR engine sfp_i2c_tc.bin on thread context 2 (SECTION 5c) — the ONE engine: 7.5.1 ran the
 * vendor's sfp_i2c_vpe.bin on VPE1, and that path is not ported (#FAITHFUL-DEVIATION(sfp_i2c one engine),
 * DEVIATIONS §G, W915). This driver owns the shared-memory region the engine and Linux share, the two
 * character devices, and the 14-verb ioctl surface userland uses to program the pages.
 *
 * ⚠ ONE LOCK, AND ONLY BETWEEN LINUX CALLERS. The oracle imports no spin_lock/mutex/down/up of any kind
 *   and its `unlocked_ioctl` is literally unlocked. Ours adds exactly one mutex, `io_buf_lock`
 *   (#FAITHFUL-FIX(sfp_i2c io_buf lock), DEVIATIONS §C, W1217): the ioctl path stages every payload in
 *   the ONE global io_buf, and its user copies can sleep on a page fault, so a second opener's ioctl
 *   (the EEPROM monitor in omci_ngd, the sfp_i2c applet, rpcd) could overwrite io_buf between another
 *   ioctl's copy-in, handler and copy-out — on one CPU, in stock as here. The mutex is held only in
 *   process context, around that one sequence. Races over the shared REGION — between the two minors'
 *   read/write paths, or between Linux and the engine on TC2 — are untouched and stay as in stock: no
 *   lock is shared with the engine, which is a hardware thread we cannot re-time.
 */

#include <linux/module.h>
#include "pp_driver_rev.h"	/* PP_DRIVER_REV: the driver build tag (package Makefile) */
#include <linux/kernel.h>
#include <linux/fs.h>
#include <linux/cdev.h>
#include <linux/device.h>
#include <linux/poll.h>
#include <linux/string.h>
#include <linux/uaccess.h>
#include <linux/firmware.h>
#include <linux/gpio.h>
#include <linux/proc_fs.h>     /*@ #FAITHFUL-DEVIATION(sfp_i2c stats view): ours only, SECTION 5b */
#include <linux/seq_file.h>
#include <linux/io.h>
#include <linux/interrupt.h>	/* the SMP handshake's handler (SECTION 5c) */
#include <linux/mutex.h>	/*@ io_buf_lock — #FAITHFUL-FIX(sfp_i2c io_buf lock) */
#include <linux/cpumask.h>
#include <asm/cacheflush.h>     /* flush_icache_range: the engine runs from the KSEG0 copy */
#include <asm/time.h>          /* mips_hpt_frequency, printed by the stats view */
#include <asm/vpe.h>		/*@ vpe1_get_load_addr / vpe1_get_max_mem: the vpe1_load_addr= / vpe1_mem= bootargs
				 * (kernel patch 919 since W915; the APRP loader that used to parse them is not built) */
/*@ ltq_sysctl_activate/deactivate. Declared by our kernel patch
 * target/linux/lantiq/patches-6.12/900-falcon-gpon-ext-sysctrl.patch, which adds both the bodies (in
 * arch/mips/lantiq/falcon/sysctrl.c) and the prototypes here. The explicit path is the convention the
 * sibling gpon drivers already use. */
#include <asm/mach-lantiq/falcon/lantiq_soc.h>
/* The MT-ASE CP0 accessors SECTION 5c's TC start/stop uses (settc, mftc0/mttc0, dmt/dvpe, MVPControl). ⚠ the VPEOpt ones
 * (read_c0_vpeopt, write_vpe_c0_vpeopt …) exist only because target/linux/lantiq/patches-6.18/152-lantiq-VPE.patch (upstream
 * OpenWrt's) adds them to mipsmtregs.h; the rest are upstream Linux. */
#include <asm/mipsmtregs.h>
#include <gpon_island.h>		/*@ #FAITHFUL-DEVIATION(gpon cpu0 island): the GPON drivers' CPU on SMP (W707) */
#include <falcon_gpio.h>		/*@ falcon_gpio_irq_set_owner_ack (kernel patch 107): the SMP engine's pin */

#include "drv_sfp_i2c.h"
#include "sfp_i2c_tc.h"       /*@ #FAITHFUL-DEVIATION(sfp_i2c tc engine): ours, SECTION 5c */
#include <linux/mm.h>		/*@ #FAITHFUL-DEVIATION(sfp_i2c window guard): region_intersects, REGION_DISJOINT (TASKS #793) */
#include <linux/ioport.h>	/* IORESOURCE_SYSTEM_RAM, IORES_DESC_NONE */
#include "sfp_tc_window.h"
#include <linux/delay.h>	/*@ #FAITHFUL-DEVIATION(sfp_i2c host census): ours, SECTION 5d */
#include <linux/ktime.h>
#include <linux/mtd/mtd.h>	/*@ #FAITHFUL-DEVIATION(sfp_i2c early serve): ours, SECTION 5e */
#include <linux/crc32.h>
#include <linux/workqueue.h>
#include <linux/slab.h>
#include <linux/math64.h>
#include "sfp_chip_target.h"	/*@ #FAITHFUL-DEVIATION(sfp_i2c chip write): ours, SECTION 5f */

#define SFP_I2C_NAME    "sfp_i2c"

/*@
 * ⚠ `volatile` IS INFERRED, NOT MEASURED — flagged here because it is exactly the kind of qualifier
 *   a later reader "cleans up". The decode reasons it from -O2 keeping four otherwise-eliminable
 *   loads; the region is genuinely written by another processor, so dropping it would be wrong even
 *   if the inference were shaky.
 * ⚠ THIS IS NOT AN ioremap TARGET. 0x9F200200 is KSEG0 — already-mapped, cached. Physically that is
 *   0x1F200200 (~498 MB), far outside this board's single 64 MB DRAM bank
 *   (falcon_lantiq_falcon-sfp.dts: `memory@0 { reg = <0x0 0x4000000>; }`), so the page allocator never
 *   owns it and init's memset cannot corrupt kernel memory. Verified 2026-08-19.
 */
static volatile struct sfp_i2c_region *i2c_slave_dev;

/* SECTION 5c (the TC engine), used by the stats view in 5b and by init/exit */
static void sfp_tc_stats_show(struct seq_file *m);
/* SECTION 5e (the early answer), used by the ioctl path (SECTION 4) and the stats view (5d) */
static bool sfpe_ioctl_seen;
static void sfp_early_end(void);
static void sfp_early_stats_show(struct seq_file *m);

/* The single global staging buffer. Its size is load-bearing: the dispatcher's size check is
 * literally "does the claimed payload fit in here", comparing against 672. */
static u8 io_buf[SFP_I2C_IO_BUF_SIZE];

/*@ #FAITHFUL-FIX(sfp_i2c io_buf lock) — DEVIATIONS §C, W1214 B1, W1217. io_buf is shared by every open
 * file of both minors, and one ioctl uses it three times: copy-in, the handler, copy-out. Either copy can
 * sleep (a page fault on the user buffer), and while it sleeps another opener's ioctl runs on the same CPU
 * and rewrites io_buf: i2c_eeprom_get then returns part of the other caller's bytes, i2c_eeprom_set writes
 * a mixed payload into the emulated EEPROM. 7.5.1 has the same window (no lock import at all). The mutex
 * makes the sequence whole per ioctl; it is taken by sfp_i2c_ioctl (process context: the fops
 * .unlocked_ioctl, after the island entry), by the early answer's work item (SECTION 5e) and, for the whole
 * of a write, by the chip write (SECTION 5f: no ioctl changes the doorbell or a bank meanwhile), and never in
 * an interrupt, a timer or the engine's path. Every return value, error code and byte copied is unchanged;
 * only two ioctls can no longer interleave (and an ioctl waits while the chip is being written). */
static DEFINE_MUTEX(io_buf_lock);

/*
 * The `debug` module parameter. It EXISTS because stock's own /opt/lantiq/bin/reload_i2c.sh does
 *   insmod mod_sfp_i2c debug=${DEBUG_LEVEL}
 * and an insmod naming a parameter the module does not declare FAILS OUTRIGHT -- so without this the
 * stock userland we ship byte-identical could not reload the module at all.
 *
 * Everything about it is transcribed from the oracle, not chosen:
 *   name    "debug"        .rodata.__param_str_debug = 64 65 62 75 67 00  -> "debug"
 *   type    byte           .modinfo carries `parmtype=debug:byte`; the module imports param_ops_byte
 *   perm    0              __param+0x8 (u16) reads 0x0000 -> NOT exposed under /sys/module/.../
 *   default 4              .data.sfp_i2c_debug is one byte, 0x04
 *
 * ⚠ AND IT IS A KNOB THAT GATES NOTHING, DELIBERATELY. No oracle code reads it. Measured both ways,
 *   because this module mixes the two relocation forms and checking one would have proved nothing:
 *   the section form `.data.sfp_i2c_debug` -> 0 hits, the bare symbol form `sfp_i2c_debug` -> 0 hits,
 *   and an open sweep for ANY relocation target containing "debug" -> 0. The positive control for
 *   that same instrument is in the same disassembly: `sfp_i2c_eeprom_function_table` -> 4 hits and
 *   `.bss.i2c_slave_dev` -> 15, so a zero here is a real absence and not a probe that did not run.
 *   ⇒ Do NOT wire this into any print or condition. Gating our output on it would be behaviour the
 *   7.5.1 driver does not have, and the whole point of the parameter is to accept the insmod line.
 */
static unsigned char sfp_i2c_debug = 4;
module_param_named(debug, sfp_i2c_debug, byte, 0);

static dev_t i2c_devt;
static struct cdev i2c_cdev;
static struct class *sfp_i2c_class;
static struct device *sfp_i2c_dev[SFP_I2C_INSTANCES];

/* ================================================================================================
 * SECTION 1 — the 14 ioctl handlers, in table (nr) order.
 *
 * Every handler returns a PAYLOAD status, never an errno: the dispatcher stores the value into the
 * caller's control block and ioctl() itself returns 0. SFP_I2C_ERR_RANGE (-3) is this module's own
 * range literal at 8 independent sites — it is NOT mod_onu's -5, and translating it is an ABI break.
 * ============================================================================================== */

/*@ #FAITHFUL-DEVIATION(sfp_i2c bank loaded) (W1291, DEVIATIONS §G "SFP-TC-SHARE"): per instance, whether userland has loaded
 * its content since the module loaded — a write of at least 256 bytes from offset 0 (what a load does: 640 from the stored
 * image, 256 / 384 the built-in defaults). NOT 96: userland's checksum rewrite is 96 bytes from 0 (A0h CC_BASE/CC_EXT, A2h
 * CC_DMI), and a `-s` before any load would then read as loaded and store the unloaded region (W1298 §9, sbx_diff s0_unloaded). Shown as `loaded:` in the stats view, the one place userland
 * asks "is it loaded?" — it used to judge that from the bytes and a marker file of its own. 7.5.1 keeps no such state. */
static u8 sfp_bank_loaded[SFP_I2C_INSTANCES];

/* nr 0 — write a run of bytes into the emulated EEPROM.  size_in 644 = 4-byte header + 640 data. */
static int i2c_eeprom_set(struct sfp_i2c_instance *inst, u8 *in, u8 *out)
{
	const struct sfp_i2c_block_hdr *h = (const struct sfp_i2c_block_hdr *)in;
	u16 len  = SFP_I2C_BE16(h->count_hi, h->count_lo);
	u16 offs = SFP_I2C_BE16(h->start_hi, h->start_lo);
	int i;

	(void)out;

	/* The bound is on the SUM and is evaluated in `int`. Two separate checks
	 * (`offs < 640 && len <= 640`) would admit inputs stock rejects. It is INCLUSIVE of 0x280:
	 * the highest index written is offs+len-1 <= 0x27F, the last byte of data[640]. Exact. */
	if ((int)offs + (int)len >= 0x281)
		return SFP_I2C_ERR_RANGE;

	/* len == 0 is legal and is a no-op, including when offs == 0x280. */
	for (i = 0; i < len; i++)
		inst->data[offs + i] = in[sizeof(*h) + i];
	if (!offs && len >= 256)	/*@ #FAITHFUL-DEVIATION(sfp_i2c bank loaded) */
		sfp_bank_loaded[inst == &i2c_slave_dev->inst[1]] = 1;

	/* ⚠ NO write-protect consultation, NO dirty flag, NO cursor touch — mechanically verified as
	 * the complete access set of this function. That asymmetry with the byte-level write path is
	 * deliberate: inventing a wr_flags update here would fabricate host-write events that poll()
	 * reports to userland. */
	return 0;
}

/* nr 1 — read a run of bytes back.  ⚠ in == out (the dispatcher passes io_buf twice), so the reply's
 * 4-byte header is the request's header, echoed by aliasing. Do not memset `out` first. */
static int i2c_eeprom_get(struct sfp_i2c_instance *inst, u8 *in, u8 *out)
{
	const struct sfp_i2c_block_hdr *h = (const struct sfp_i2c_block_hdr *)in;
	u16 len  = SFP_I2C_BE16(h->count_hi, h->count_lo);
	u16 offs = SFP_I2C_BE16(h->start_hi, h->start_lo);
	int i;

	if ((int)offs + (int)len >= 0x281)
		return SFP_I2C_ERR_RANGE;

	for (i = 0; i < len; i++)
		out[sizeof(*h) + i] = inst->data[offs + i];

	return 0;
}

/* nr 2 — set this instance's I2C slave address. NO validation whatsoever in the oracle. */
static int drv_sfp_i2c_addr_set(struct sfp_i2c_instance *inst, u8 *in, u8 *out)
{
	(void)out;
	inst->i2c_addr = in[0];
	return 0;
}

/* nr 3 — read it back. size_in 0 / size_out 1. */
static int drv_sfp_i2c_addr_get(struct sfp_i2c_instance *inst, u8 *in, u8 *out)
{
	/*@ 🔴 WRITES THROUGH `in`, NOT `out`, AND THAT IS DELIBERATE (W38, 2026-08-20).
	 * The oracle's 2-arg handler call site (+0x188) is reached from BOTH sides of the size_in test
	 * — i.e. whenever exactly ONE of size_in/size_out is nonzero — and there the single live buffer
	 * is in $5 (argument 2), NEVER $6. $5/$6 are caller-saved and are clobbered by five earlier
	 * __copy_user calls, so the unset one holds a STALE value. This row is nr 3, in 0 / out 1, so
	 * it lands on that site: the oracle emits `sb $3,0x0($5)` and we were emitting `sb $3,0x0($6)`.
	 * It was correct only because our dispatcher passes the same buffer twice
	 * (`e->handler(inst, buf, buf)`). ⛔ If anyone ever reproduces the oracle's three separate call
	 * sites — considered and rejected in the comment above the dispatcher — writing through `out`
	 * becomes a WILD 1-BYTE STORE. Writing through `in` is register-exact with the oracle, the same
	 * size, and safe either way. Two witnesses for the $5 fact: the dispatcher's control flow, and
	 * the oracle's own i2c_eeprom_set (a 2-arg row) using $6 as free scratch — a compiler never
	 * clobbers a live incoming argument. */
	(void)out;
	in[0] = inst->i2c_addr;
	return 0;
}

/*
 * nr 4 / nr 5 — write-protect a run, or release it.
 *
 * The wire header here is a COUNT and a START, not a start/end pair: the oracle's loop counter is
 * initialised to 0 and compared against the count, and the store index is `start + i`. An inverted
 * range therefore cannot occur; the nearest analogue, count == 0, writes nothing and returns 0.
 *
 * ⚠ `wp[]` is ONE BYTE PER DATA BYTE and is bit-granular WITHIN that byte: a set bit protects the
 *   matching data bit, so 0xFF suppresses the byte entirely. It is NOT a bitmap — `wr_flags`/
 *   `rd_flags` four displacements away ARE. Both conventions live in one struct.
 * ⚠ `_set` and `_clear` are byte-identical in the oracle bar the fill value (0xFF vs 0x00). There is
 *   no bound, argument, return or polarity asymmetry to preserve here, unlike the bosa loopmode pair.
 */
static int sfp_i2c_wp_range_fill(struct sfp_i2c_instance *inst, const u8 *in, u8 fill)
{
	const struct sfp_i2c_block_hdr *h = (const struct sfp_i2c_block_hdr *)in;
	u16 num   = SFP_I2C_BE16(h->count_hi, h->count_lo);
	u16 start = SFP_I2C_BE16(h->start_hi, h->start_lo);
	int i;

	/*@
	 * #FAITHFUL-DEVIATION(sfp_i2c bound): stock bounds this at start+num <= 640 — the DATA array's
	 * bound applied to the 256-byte wp[] array, because these handlers are the data accessors with
	 * the array displacement swapped and the bound came along with the copy (proven: a byte diff of
	 * the two sections differs in exactly one 4-byte word). In stock, start+num > 256 walks past the
	 * 976-byte instance and silently corrupts the I2C address, the write-pending latch, the
	 * password, the unlock level and the next instance's data; on minor 1 it reaches the GPIO
	 * numbers cleanup_module later frees. We bound it to wp[]'s own size. In-range behaviour is
	 * byte-identical to stock; 256 is the SFF-8472 A0 page size, so no legitimate request exceeds it.
	 */
	if ((int)start + (int)num > (int)SFP_I2C_WP_SIZE)
		return SFP_I2C_ERR_RANGE;

	for (i = 0; i < num; i++)
		inst->wp[start + i] = fill;

	return 0;
}

static int i2c_eeprom_wp_range_set(struct sfp_i2c_instance *inst, u8 *in, u8 *out)
{
	(void)out;
	return sfp_i2c_wp_range_fill(inst, in, 0xFF);
}

static int i2c_eeprom_wp_range_clear(struct sfp_i2c_instance *inst, u8 *in, u8 *out)
{
	(void)out;
	return sfp_i2c_wp_range_fill(inst, in, 0x00);
}

/*
 * nr 6 / nr 7 — drain the "written"/"read" bitmaps.
 *
 * These are CLEAR-ON-READ: each visited bit is reported into out[4 + i] as 0 or 1 and then cleared.
 * The two functions differ in the oracle by exactly four bytes: the bitmap displacement (0x381 vs
 * 0x3A1) in three instructions, one branch offset, and `wr_get`'s extra clear of write_pending on
 * its success path — `rd_get` has no equivalent instruction.
 */
static int sfp_i2c_flags_drain(struct sfp_i2c_instance *inst, const u8 *in, u8 *out, u8 *bitmap)
{
	const struct sfp_i2c_block_hdr *h = (const struct sfp_i2c_block_hdr *)in;
	u16 num  = SFP_I2C_BE16(h->count_hi, h->count_lo);
	u16 offs = SFP_I2C_BE16(h->start_hi, h->start_lo);
	u16 i;

	/*@
	 * #FAITHFUL-DEVIATION(sfp_i2c bound): stock bounds this at offs+num <= 640 while indexing a
	 * 256-BIT (32-byte) bitmap, so for an index >= 256 it both READS and WRITES up to 48 bytes past
	 * the bitmap and 33 bytes past the instance struct — leaking one bit of, and clearing one bit
	 * in, the I2C address, the write-pending latch, the password and the unlock level, then the next
	 * instance's data. Silent: no error, no log. We bound the INDEX SPACE to the bitmap's own 256
	 * bits. In-range behaviour is byte-identical to stock.
	 */
	if ((int)offs + (int)num > (int)SFP_I2C_FLAG_BITS)
		return SFP_I2C_ERR_RANGE;

	for (i = 0; i < num; i++) {
		unsigned int idx = (unsigned int)offs + i;

		out[sizeof(*h) + i] = (u8)((bitmap[idx >> 3] >> (idx & 7)) & 1);
		bitmap[idx >> 3] &= (u8)~(1u << (idx & 7));      /* clear-on-read */
	}

	return 0;
}

static int i2c_eeprom_wr_get(struct sfp_i2c_instance *inst, u8 *in, u8 *out)
{
	int ret = sfp_i2c_flags_drain(inst, in, out, (u8 *)inst->wr_flags);

	/* ⚠ ASYMMETRY WITH rd_get, AND IT IS REAL: only wr_get clears the host-write-pending latch, and
	 * only on the success path. sfp_i2c_poll() gates on that latch, so dropping this clear would
	 * leave poll() permanently reporting a pending write. */
	if (ret == 0)
		inst->write_pending = 0;

	return ret;
}

static int i2c_eeprom_rd_get(struct sfp_i2c_instance *inst, u8 *in, u8 *out)
{
	return sfp_i2c_flags_drain(inst, in, out, (u8 *)inst->rd_flags);
}

/* nr 8 — a pure stub in the oracle: returns 0 and touches nothing. 8 bytes of code. Keep it that
 * way; its name invites "finishing" it. */
static int i2c_eeprom_current_set(struct sfp_i2c_instance *inst, u8 *in, u8 *out)
{
	(void)inst; (void)in; (void)out;
	return 0;
}

/* nr 9 / nr 10 — bulk read/write of the write-protect array. These ARE i2c_eeprom_set/get with the
 * array displacement changed; see the deviation note in sfp_i2c_wp_range_fill for why the bound
 * differs from stock's. */
static int i2c_eeprom_wp_mask_set(struct sfp_i2c_instance *inst, u8 *in, u8 *out)
{
	const struct sfp_i2c_block_hdr *h = (const struct sfp_i2c_block_hdr *)in;
	u16 len  = SFP_I2C_BE16(h->count_hi, h->count_lo);
	u16 offs = SFP_I2C_BE16(h->start_hi, h->start_lo);
	int i;

	(void)out;

	/*@ #FAITHFUL-DEVIATION(sfp_i2c bound): stock uses 640 against a 256-byte array — see
	 * sfp_i2c_wp_range_fill. In-range behaviour is byte-identical. */
	if ((int)offs + (int)len > (int)SFP_I2C_WP_SIZE)
		return SFP_I2C_ERR_RANGE;

	for (i = 0; i < len; i++)
		inst->wp[offs + i] = in[sizeof(*h) + i];

	return 0;
}

static int i2c_eeprom_wp_mask_get(struct sfp_i2c_instance *inst, u8 *in, u8 *out)
{
	const struct sfp_i2c_block_hdr *h = (const struct sfp_i2c_block_hdr *)in;
	u16 len  = SFP_I2C_BE16(h->count_hi, h->count_lo);
	u16 offs = SFP_I2C_BE16(h->start_hi, h->start_lo);
	int i;

	/*@ #FAITHFUL-DEVIATION(sfp_i2c bound): as above. */
	if ((int)offs + (int)len > (int)SFP_I2C_WP_SIZE)
		return SFP_I2C_ERR_RANGE;

	for (i = 0; i < len; i++)
		out[sizeof(*h) + i] = inst->wp[offs + i];

	return 0;
}

/*
 * nr 11 — merge one byte under a mask.
 *
 * ⚠⚠ THE MASK POLARITY HERE IS THE INVERSE OF i2c_eeprom_write_byte's. Here a SET mask bit means
 *    WRITE the new bit; in write_byte a set wp[] bit means KEEP the old bit. Two masked-byte-merge
 *    functions in one module with opposite conventions — sharing a helper between them compiles
 *    cleanly and writes the complement.
 * The bound is a single-address check (`addr < 0x280`), correct for data[640]; no deviation needed.
 */
static int i2c_eeprom_masked_set(struct sfp_i2c_instance *inst, u8 *in, u8 *out)
{
	u16 addr = SFP_I2C_BE16(in[0], in[1]);
	u8  val  = in[2];
	u8  mask = in[3];
	u8  old;

	(void)out;

	if (addr >= SFP_I2C_DATA_SIZE)
		return SFP_I2C_ERR_RANGE;

	old = inst->data[addr];
	inst->data[addr] = (u8)((old & (u8)~mask) | (val & mask));
	return 0;
}

/* Writes the doorbell VPE1 polls. ⚠ MUST be a 32-bit store even though the value is masked to 8
 * bits: a byte store would land on the region's 0x7A8 instead of 0x7AB on this big-endian target.
 * The oracle has no NULL check here; reproduced. */
static void sfp_i2c_processing_enable(u8 enable)
{
	i2c_slave_dev->processing_enable = (u32)(enable & 0xFFu);
}

/* nr 12 — booleanise the payload byte and ring the doorbell. */
static int i2c_processing_enable(struct sfp_i2c_instance *inst, u8 *in, u8 *out)
{
	(void)inst; (void)out;
	sfp_i2c_processing_enable(in[0] ? 1 : 0);
	return 0;
}

/*@
 * nr 13 — VALIDATE-ONLY. The oracle writes nothing at all: it accepts 0x70 and 0x80 and rejects
 * everything else with -1. ⚠ -1 here, not -3: this one handler has its own literal.
 * ✅ RESOLVED 2026-08-20 (W37 §2.4) — this was `TODO(unspecced): what 0x70 / 0x80 mean`, and the
 * TODO is now CLOSED as BOUNDED rather than answered, which is a stronger result:
 *   (a) THE BEHAVIOUR is fully settled and our C already matches it exactly — read one byte, write
 *       nothing, return 0 for {0x70, 0x80} and -1 for everything else. The TODO never gated the port.
 *   (b) THE MEANING IS NOT IN THE ORACLE, with method and span: the whole of `.rodata.str1.4`
 *       (0x2D4 B, the module's only string section) is 24 strings, none mentioning write protection,
 *       0x70, 0x80 or a page. The only other 0x70/0x80 immediates in any executable section bound the
 *       PAGE byte to {0x70,0x71,0x72} inside the two dead byte-level functions — a different field,
 *       with no evidence in the ELF linking the two.
 *   (c) ⭐ THE MEANING IS UNOBSERVABLE IN THE ENTIRE STOCK DELIVERY. This row's command word
 *       0x8001530D occurs in exactly one userland file (`opt/lantiq/bin/sfp_i2c`), inside a wrapper
 *       at vaddr 0x404A74 that NOTHING CALLS — no jal/jalx targets it and no data word holds its
 *       address — and that wrapper applies the SAME {0x80, 0x70} filter before issuing the ioctl,
 *       returning 0 with no ioctl for any other value.
 * ⇒ There is nothing further to learn from the delivery, so do not re-open this as a decode task.
 * The residual is stated: a client that built the ioctl number arithmetically at runtime would evade
 * the census, and the stock userland does not (all five numbers it uses are literal pool words).
 * Original note follows, still accurate: they are the only accepted values and the function has no
 * side effect, so the meaning lives in the userland caller, which is outside the oracle's .ko.
 */
static int drv_sfp_i2c_a0_eeprom_wp_set(struct sfp_i2c_instance *inst, u8 *in, u8 *out)
{
	(void)inst; (void)out;

	if (in[0] == 0x70 || in[0] == 0x80)
		return 0;

	return SFP_I2C_ERR_BADVALUE;
}

/* ================================================================================================
 * SECTION 2 — the dispatch table. NR ORDER IS THE ABI: the id in each row must equal its index, and
 * the dispatcher re-checks that per call as defence in depth.
 * ============================================================================================== */

static const struct sfp_i2c_entry sfp_i2c_eeprom_function_table[SFP_I2C_TABLE_ENTRIES] = {
	/* word0 is the LITERAL userland ioctl number, transcribed from the oracle's own
	 *   .rodata.sfp_i2c_eeprom_function_table (224 B = 14 x 16), NOT computed from _IOC() here.
	 *   Transcribed rather than computed on purpose: computing it would assert OUR kernel's
	 *   _IOC bit layout, when the thing that must match is the 2017 uClibc userland's #define.
	 *   It decodes as _IOC(dir,'S',nr,max(size_in,size_out)) on all 14 rows — dir bit31 = write,
	 *   bit30 = read, and row 8 is _IOC_NONE (0x20000000) because it carries no payload at all. */
	{ 0x82845300u, 644,   0, i2c_eeprom_set              },  /* _IOW ('S', 0, 644) */
	{ 0xc2845301u,   4, 644, i2c_eeprom_get              },  /* _IOWR('S', 1, 644) */
	{ 0x80015302u,   1,   0, drv_sfp_i2c_addr_set        },  /* _IOW ('S', 2,   1) */
	{ 0x40015303u,   0,   1, drv_sfp_i2c_addr_get        },  /* _IOR ('S', 3,   1) */
	{ 0x80045304u,   4,   0, i2c_eeprom_wp_range_set     },  /* _IOW ('S', 4,   4) */
	{ 0x80045305u,   4,   0, i2c_eeprom_wp_range_clear   },  /* _IOW ('S', 5,   4) */
	{ 0xc2845306u,   4, 644, i2c_eeprom_wr_get           },  /* _IOWR('S', 6, 644) */
	{ 0xc2845307u,   4, 644, i2c_eeprom_rd_get           },  /* _IOWR('S', 7, 644) */
	{ 0x20005308u,   0,   0, i2c_eeprom_current_set      },  /* _IO  ('S', 8)      */
	{ 0x82845309u, 644,   0, i2c_eeprom_wp_mask_set      },  /* _IOW ('S', 9, 644) */
	{ 0xc284530au,   4, 644, i2c_eeprom_wp_mask_get      },  /* _IOWR('S',10, 644) */
	{ 0x8004530bu,   4,   0, i2c_eeprom_masked_set       },  /* _IOW ('S',11,   4) */
	{ 0x8001530cu,   1,   0, i2c_processing_enable       },  /* _IOW ('S',12,   1) */
	{ 0x8001530du,   1,   0, drv_sfp_i2c_a0_eeprom_wp_set},  /* _IOW ('S',13,   1) */
};
/*@ 🔴 THE TODO THAT USED TO SIT HERE IS DELETED, AND IT WAS WRONG. It read: "byte 2 of every oracle
 *    word0 is 0x53 and is tested by neither the dispatcher nor the table checker, so it is
 *    reproduced as nothing." Byte 2 IS 'S' and it IS tested — against _IOC_TYPE(cmd) at +0x60 — and
 *    the whole word is the userland #define, not an internal flag soup. It is now reproduced
 *    exactly, and gate 6v (`sfp_i2c_abi_check.py`) compares words 0-2 of all 14 rows — the 'S'
 *    byte and the size field included — with the oracle's own .rodata bytes at every bless. */


/*@
 * Run once from init — #FAITHFUL-PORT(473 sfp_i2c table check) — 2026-09-27 (W613 §C S20): now the oracle's
 * .text.sfp_i2c_ioctl_table_check (260 B) check for check. Per row, the FIRST failing check only
 * (else-if chain: each print is followed by `j 0xd0`, the next row), every row scanned, -1 if any:
 *   @0x58-0x7c  id (word0 & 0xff) != i  -> "[%s] nr mismatch: expected %u, is %u\n" (name, i, id)
 *   @0x80-0xa4  bit31 && size_in == 0   -> "[%s] dir mismatch: write with size_in 0\n"
 *   @0xa8-0xcc  bit30 && size_out == 0  -> "[%s] dir mismatch: read with size_out 0\n"
 * All three KERN_ERR ("\0013", .rodata.str1.4 +0x0/+0x30/+0x5c). It does NOT check the handler
 * pointer (the oracle never loads entry+0xc). The caller prints "error in ioctl table found!".
 * ⚠ OURS USED TO ADD TWO CHECKS (the 'S' type byte, and the size field == max(size_in, size_out));
 *   they are GONE, and nothing is lost: the table is a compile-time constant that gate 6v compares
 *   word for word (words 0-2, all 14 rows) with the oracle's own table, so a wrong type byte or size
 *   field fails the BLESS — before any image — where these checks could only fail an insmod. No arm of
 *   this function can run on either side while the table matches (every row passes every check).
 */
static int sfp_i2c_ioctl_table_check(const struct sfp_i2c_entry *table, u32 count)
{
	u32 i;
	int ret = 0;

	for (i = 0; i < count; i++) {
		const struct sfp_i2c_entry *e = &table[i];
		u32 id = e->flags_id & 0xFFu;

		if (id != i) {
			pr_err("[%s] nr mismatch: expected %u, is %u\n", SFP_I2C_NAME, i, id);
			ret = -1;
		} else if ((e->flags_id & SFP_I2C_F_HAS_IN) && e->size_in == 0) {
			pr_err("[%s] dir mismatch: write with size_in 0\n", SFP_I2C_NAME);
			ret = -1;
		} else if ((e->flags_id & SFP_I2C_F_HAS_OUT) && e->size_out == 0) {
			pr_err("[%s] dir mismatch: read with size_out 0\n", SFP_I2C_NAME);
			ret = -1;
		}
	}
	return ret;
}

/*@ ================================================================================================
 * SECTION 3 — the dispatcher (ported 2026-08-19; the order and the bounds are below).
 * ============================================================================================== */

/*@
 * The dispatcher — PORTED 2026-08-19 from W14_SFP_I2C_EEPROM_IOCTL_CTRL_BLOCK.md, which settled the
 * one thing that had kept this a stub: the layout of the 12-byte userland control block. Every field
 * of it is now `verified` against the disassembly, so nothing here is invented.
 *
 * ORDER IS THE SPEC. The oracle's checks run in exactly this sequence, and two of them are ordered in
 * a way that matters:
 *   +0x04  _IOC_SIZE(cmd) >= 672  -> printk + return -0x16.  This is FIRST, before the type check, so
 *                                   an oversized command is reported as a size error even when its
 *                                   type is wrong. 672 == sizeof(io_buf), from readelf -SW.
 *   +0x60  _IOC_TYPE(cmd) != 'S'  -> return -5.  ⚠ THIS is the 0x53 test. See the long note on
 *                                   `state` in the header: it is NOT a check on instance+0x3C1.
 *   +0x6c  nr >= 14               -> return -5
 *   +0x84  table[nr] id != nr     -> return -5   (byte 3 of word0, re-checked per call)
 *
 * ⚠ NO -EFAULT EXISTS ANYWHERE IN THIS FUNCTION. All five __copy_user residuals are discarded, and
 *   the oracle even returns 0 at +0x238 when access_ok() on the control block fails AFTER the handler
 *   has already run. So a bad userland pointer produces a silent partial operation, not an error.
 *   That is faithful, it is strange, and it must not be "fixed" -- the stock userland's error
 *   handling is written against this behaviour.
 *
 * ⚠ ARITY: the oracle has THREE call sites, picked by (size_in!=0, size_out!=0) -- 3-arg at +0x16c
 *   with in and out ALIASED to the same io_buf, 2-arg at +0x190, 1-arg at +0x1a4. Our handlers all
 *   share one 3-arg signature, so we always pass three; on O32 the surplus arguments are harmless
 *   and every handler that lacks a payload ignores them. The aliasing on the 3-arg path is NOT an
 *   accident to be tidied away -- it IS the ABI, and i2c_eeprom_get/wr_get/rd_get rely on reading
 *   their input out of the same buffer they write their output into.
 */
static long sfp_i2c_eeprom_ioctl(struct sfp_i2c_instance *inst, unsigned int cmd,
				 unsigned long arg, u8 *buf)
{
	struct sfp_i2c_ioctl_ctrl ctrl = { 0, 0, 0 };
	const struct sfp_i2c_entry *e;
	u32 nr, len;
	int rc;

	if (SFP_I2C_IOC_SIZE(cmd) >= SFP_I2C_IO_BUF_SIZE) {
		/*@ W35 D10: no trailing newline in the oracle's format string. */
		pr_err("[%s] buffer size", SFP_I2C_NAME);
		return SFP_I2C_ERR_BUFSIZE;
	}

	if (SFP_I2C_IOC_TYPE(cmd) != SFP_I2C_IOC_MAGIC)
		return SFP_I2C_ERR_DISPATCH;

	nr = cmd & 0xffu;
	if (nr >= SFP_I2C_TABLE_ENTRIES)
		return SFP_I2C_ERR_DISPATCH;

	e = &sfp_i2c_eeprom_function_table[nr];
	if ((e->flags_id & 0xffu) != nr)
		return SFP_I2C_ERR_DISPATCH;

	/* The block is read whole. Its rc field is pre-zeroed (+0x28) and never loaded, so whatever
	 * userland put there is irrelevant; the zeroing only matters on a path that copies the block
	 * back without having reached a handler. A failed copy leaves the zeros in place. */
	if (copy_from_user(&ctrl, (void __user *)arg, sizeof(ctrl))) {
		/* residual deliberately discarded -- see the NO -EFAULT note above */
	}
	ctrl.rc = 0;

	if (e->size_in) {
		/* UNSIGNED compare, and userland's length CAPS ours rather than overriding it. */
		len = (ctrl.len < e->size_in) ? ctrl.len : e->size_in;
		if (copy_from_user(buf, (void __user *)(uintptr_t)ctrl.pdata, len)) {
			/* residual deliberately discarded */
		}
		/*@ #FAITHFUL-FIX(eeprom short copy-in) — stock hands the handler size_in bytes of which only `len` came from this
		 * caller: the rest is whatever the previous ioctl left in io_buf, and i2c_eeprom_set stores `count` bytes of it
		 * (the count is the caller's header) into the EEPROM the host reads. Ours zeroes the part the caller did not send
		 * (found by the outside hand-over, W1448 part DRV F-SFP01.1; DEVIATIONS §C) */
		if (len < e->size_in)
			memset(buf + len, 0, e->size_in - len);
	}

	/*@ ⛔ THE UNIFORM 3-ARG CALL IS LOAD-BEARING, NOT A STYLE CHOICE (W38 A0.1, 2026-08-20).
	 * The oracle has THREE call sites, and on its 2-ARG site — reached whenever exactly ONE of
	 * `size_in`/`size_out` is nonzero — the single live buffer is in **$5, argument 2, never $6**.
	 * $5/$6 are caller-saved and are clobbered by the five earlier `__copy_user` calls, so whichever
	 * one the oracle did not set holds a STALE value. Passing `buf` twice here makes every handler
	 * correct regardless of which register it reads.
	 * ⇒ If you ever split this into the oracle's three arities, audit every row with exactly one
	 *   nonzero size field, because each lands on that 2-arg site. Audited 2026-08-20: only nr 3
	 *   (`drv_sfp_i2c_addr_get`) both lands there AND writes to its buffer, and it has since been
	 *   made register-exact (`in[0] = ...`, i.e. $5). nr 12 already reads `in`/$5. Every row with
	 *   BOTH sizes nonzero uses the 3-arg site and is unaffected. */
	rc = e->handler(inst, buf, buf);

	ctrl.rc = (u32)rc;

	if (e->size_out) {
		if (copy_to_user((void __user *)(uintptr_t)ctrl.pdata, buf, e->size_out)) {
			/* residual deliberately discarded */
		}
	}

	/*@ The oracle's two stores (+0x1f8 size_out, +0x1fc zero) collapse to one assignment.
	 * 🔴 THE REASON THIS COMMENT USED TO GIVE WAS FALSE (W35 D9, corrected 2026-08-20). It claimed
	 * "table_check has already established size_out == 0 exactly when HAS_OUT is clear". It has not:
	 * table_check only checks `HAS_OUT => size_out != 0`, never the converse. The equivalence holds
	 * because the fourteen SHIPPED rows happen to have `size_out == 0` on every bit30-clear row —
	 * not because anything enforces it. Our own extra check (`_IOC_SIZE == max(size_in,size_out)`)
	 * makes it almost enforced, but a row with `size_in >= size_out != 0` and bit30 clear would
	 * still slip through. ⇒ The collapse is correct for THIS TABLE, which is a compile-time
	 * constant, so it is safe — but it rests on the table's contents, not on a checked invariant.
	 * ⚠ Related, same function: we gate the two copies on `size_in`/`size_out` where the oracle
	 * gates them on word0 bit31/bit30 (`bgez` at +0xd0, `ext $2,$2,0x1e,0x1` at +0x1b4). Identical
	 * for all 14 shipped rows; internal only. */
	ctrl.len = e->size_out;

	if (copy_to_user((void __user *)arg, &ctrl, sizeof(ctrl))) {
		/*@ residual deliberately discarded -- the oracle returns 0 here too (+0x238) */
	}

	return 0;
}

/* ================================================================================================
 * SECTION 4 — the file operations.
 * ============================================================================================== */

static __attribute__((__noipa__)) int sfp_i2c_open(struct inode *inode, struct file *filp)
{
	unsigned int minor = iminor(inode);

	if (minor >= SFP_I2C_INSTANCES)
		return SFP_I2C_ERR_NODEV;
	if (!i2c_slave_dev)
		return SFP_I2C_ERR_NODEV;

	/* The oracle computes minor*61*16 == minor*0x3D0 by shifts; indexing the array is the same
	 * arithmetic and keeps the stride tied to the struct the assertions pin. */
	filp->private_data = (void *)&i2c_slave_dev->inst[minor];
	return 0;
}
/* ⚠ There is no .release handler in the oracle, and none is needed: open() allocates nothing, it
 * just computes a pointer into an always-present region. */

static __attribute__((__noipa__)) long sfp_i2c_ioctl(struct file *filp, unsigned int cmd, unsigned long arg)
{
	struct sfp_i2c_instance *inst = filp->private_data;
	long ret;

	/*@ The oracle's sfp_i2c_ioctl is a 4-instruction tail call that injects &io_buf as a 4th
	 * argument the kernel's own ioctl triplet does not carry. Ours wraps that call in io_buf_lock
	 * (#FAITHFUL-FIX(sfp_i2c io_buf lock)): mutex_lock, not _interruptible, so a signal cannot add
	 * an error code 7.5.1 never returns; the wait is bounded by the holder's two user copies. */
	mutex_lock(&io_buf_lock);
	/*@ #FAITHFUL-DEVIATION(sfp_i2c early serve) (SECTION 5e): userland's first ioctl ends the early answer — from here on the
	 * module is in the state 7.5.1's userland finds after an insmod (processing off, both banks off, the region's data zero) */
	if (unlikely(!sfpe_ioctl_seen))
		sfp_early_end();
	ret = sfp_i2c_eeprom_ioctl(inst, cmd, arg, io_buf);
	mutex_unlock(&io_buf_lock);
	return ret;
}

/*
 * Non-blocking by construction: the oracle never calls poll_wait and never references the
 * poll_table at all. It scans the 32 write-flag bytes and gates on the write-pending latch.
 */
static __attribute__((__noipa__)) __poll_t sfp_i2c_poll(struct file *filp, struct poll_table_struct *wait)
{
	struct sfp_i2c_instance *inst = filp->private_data;
	unsigned int i;

	(void)wait;

	for (i = 0; i < SFP_I2C_FLAG_BYTES; i++) {
		if (inst->wr_flags[i] && inst->write_pending)
			return 1;
	}

	return 0;
}

static __attribute__((__noipa__)) ssize_t sfp_i2c_read(struct file *filp, char __user *ubuf, size_t len, loff_t *ppos)
{
	struct sfp_i2c_instance *inst = filp->private_data;

	/* `inst->data` is deliberately `inst + 1`: data[] starts at instance +0x001 because +0x000 is
	 * the cursor. This is the call that proves it. */
	return simple_read_from_buffer(ubuf, len, ppos, (void *)inst->data, SFP_I2C_DATA_SIZE);
}

static __attribute__((__noipa__)) ssize_t sfp_i2c_write(struct file *filp, const char __user *ubuf, size_t len, loff_t *ppos)
{
	struct sfp_i2c_instance *inst = filp->private_data;

	return simple_write_to_buffer((void *)inst->data, SFP_I2C_DATA_SIZE, ppos, ubuf, len);
}

/*@ #FAITHFUL-DEVIATION(gpon cpu0 island) — DEVIATIONS §F, TASKS #535, W707. (The wrapped functions are `__noipa__`: each has one
 * caller now, its wrapper, and stays a function of its own for the oracle pairing.) The ioctls drain clear-on-read bitmaps and
 * write the shared region with no region lock (7.5.1's: two of them interleave only where one sleeps, on one CPU; io_buf
 * itself is held whole per ioctl by io_buf_lock, #FAITHFUL-FIX(sfp_i2c io_buf lock)); on an SMP
 * kernel every system-call entry runs on GPON_ISLAND_CPU — the calling task is pinned there by its first call. The
 * engine (TC2) is a separate processor either way. UP: the plain calls. */
static int sfp_i2c_open_island(struct inode *inode, struct file *filp)
{
	int r = gpon_island_enter("sfp_i2c open");

	return r ? r : sfp_i2c_open(inode, filp);
}

static long sfp_i2c_ioctl_island(struct file *filp, unsigned int cmd, unsigned long arg)
{
	int r = gpon_island_enter("sfp_i2c ioctl");

	return r ? r : sfp_i2c_ioctl(filp, cmd, arg);
}

static __poll_t sfp_i2c_poll_island(struct file *filp, struct poll_table_struct *wait)
{
	return gpon_island_enter("sfp_i2c poll") ? EPOLLERR : sfp_i2c_poll(filp, wait);
}

static ssize_t sfp_i2c_read_island(struct file *filp, char __user *ubuf, size_t len, loff_t *ppos)
{
	int r = gpon_island_enter("sfp_i2c read");

	return r ? r : sfp_i2c_read(filp, ubuf, len, ppos);
}

static ssize_t sfp_i2c_write_island(struct file *filp, const char __user *ubuf, size_t len, loff_t *ppos)
{
	int r = gpon_island_enter("sfp_i2c write");

	return r ? r : sfp_i2c_write(filp, ubuf, len, ppos);
}

static const struct file_operations i2c_fops = {
	.owner		= THIS_MODULE,
	.read		= sfp_i2c_read_island,
	.write		= sfp_i2c_write_island,
	.poll		= sfp_i2c_poll_island,
	.unlocked_ioctl	= sfp_i2c_ioctl_island,
	.open		= sfp_i2c_open_island,
	/* no .release, no .llseek, no .compat_ioctl — the oracle's fops has exactly these six slots
	 * populated and nothing else. */
};

/* ================================================================================================
 * SECTION 5 — functions that are UNREACHABLE in the shipped stock module.
 *
 * Three independent witnesses agree these five are referenced by ZERO relocations anywhere in the
 * oracle .ko: an exhaustive relocation census over all 24 .rel* sections with 19 positive controls,
 * plus two later per-function decode passes. They are the software I2C-MASTER bit-bang primitive set;
 * the byte-level state machine that actually runs lived in 7.5.1's sfp_i2c_vpe.bin on VPE1 and is OUR
 * engine here (SECTION 5c, engine/sfp_i2c_tc.c).
 *
 * They are kept because they DOCUMENT the struct semantics in code — the cursor's wrap, the write
 * protect polarity, the page window. ⛔ Nothing references them, and nothing should: wiring one up
 * would put a second writer on state the engine owns.
 * ============================================================================================== */

/* ⚠ MASK POLARITY IS THE OPPOSITE OF i2c_eeprom_masked_set's: a SET wp[] bit KEEPS the old bit. */
static void __maybe_unused i2c_eeprom_write_byte(struct sfp_i2c_instance *inst, u8 addr, u8 value)
{
	u8 keep = inst->wp[addr];

	inst->data[addr] = (u8)((inst->data[addr] & keep) | (value & (u8)~keep));
}

static void __maybe_unused i2c_eeprom_set_offs(struct sfp_i2c_instance *inst, u8 offs)
{
	inst->cursor = offs;
}

/* 8-bit WRAPPING read-modify-write of the cursor — the wrap is the semantic, not an accident. */
static void __maybe_unused i2c_eeprom_adjust_offs(struct sfp_i2c_instance *inst, u8 delta)
{
	inst->cursor = (u8)(inst->cursor + delta);
}

static u8 __maybe_unused i2c_eeprom_read_next_byte(struct sfp_i2c_instance *inst)
{
	u8 v = inst->data[inst->cursor];

	inst->cursor = (u8)(inst->cursor + 1);          /* wraps at 256 */
	return v;
}

/*@
 * 🔴 NOT PORTED, ON PURPOSE — this is a decision, not an omission.
 * `i2c_eeprom_write_next_byte` is 612 bytes — **12.6% of the oracle module's 4,840 executable
 * bytes** (this said "17%" until 2026-08-20; that figure used a `.text.*`-only denominator of 3,568 B
 * which EXCLUDES `.init.text` 1,096 B and `.exit.text` 176 B. W16's "26.5%" for the whole dead set
 * shares the same inflated denominator and is 19.5% on the honest one. State the denominator) — and entirely
 * unreachable in the shipped .ko. A half-transcribed 21-block state machine would be worse than
 * nothing: it would look portable and be wrong. The complete decode — the unlock levels (0x10 upper
 * half / 0x15 lower + page-0 upper except 0xE6 / 0x20 everything incl. pages 0x70-0x72), the
 * hard-coded password 0x7E755D4F, the two soft passwords at data[0x178]/data[0x17C], GPIO34 driven
 * LOW on unlock and HIGH on failure, and the fact that the cursor advances on EVERY path so a
 * refused write leaves a HOLE rather than shifting later bytes — is in
 * port_scoping/a4_specs/W13_SFP_I2C_BIG_BODIES.md §3. Port it from there if a reason ever appears.
 */

/*@ ================================================================================================
 * SECTION 5b — /proc/driver/sfp_i2c/stats: the engine's counters. OURS ONLY.
 *
 * #FAITHFUL-DEVIATION(sfp_i2c stats view) — DEVIATIONS §B B37, TASKS #546, W652; since W915 the engine's view alone.
 * 7.5.1 has no /proc file and imports no proc/seq_file symbol. This is a READ-ONLY view of OUR engine's header (sfp_i2c_tc.h, 152 bytes since W1307) at
 * load address + SFP_TC_HDR_OFF (sfp_i2c_tc.h), printed by sfp_tc_stats_show (SECTION 5c): `engine: tc …`, `load_addr`,
 * on SMP the pin IRQ's counters, then `state: present` + the engine's counters (read until two copies agree, `consistent`)
 * — or `state: not present` when the engine is not running. The view's first form read the W647 measurement copy of the
 * vendor blob (hook/magic words in VPE1's image); that blob is not shipped since W915 (one engine), and the form went with it.
 * ⚠ What it does NOT do: no write anywhere (engine memory, the shared region, a register), no CP0 access, no lock, no
 *   sleep, no allocation beyond seq_file's own. The window [load, load + SFP_TC_WINDOW) is RAM our kernel does not own
 *   (DEVIATIONS §F F-VPE1-RAM), so the read touches no kernel data.
 * ============================================================================================== */

/*@ ================================================================================================
 * SECTION 5d — the host-bus census. OURS ONLY.
 *
 * #FAITHFUL-DEVIATION(sfp_i2c host census) — DEVIATIONS §G "SFP-TC-SHARE", W1291. Does another device answer 0x50 (A0h) or 0x51
 * (A2h) on the HOST's I2C bus (GPIO 39/40)? Asked once in init, after the pins are ours and BEFORE the engine is loaded — so the
 * module itself answers nothing — and where 0x50 answers, that device's A0h bytes 0-255 read (what the router gets from it).
 * Published in /proc/driver/sfp_i2c/stats (host_census · host_a0 · host_a2 · host_tries · host_a0_read: no personal byte) and,
 * the chip's own bytes (a vendor serial among them), in the root-only /proc/driver/sfp_i2c/chip_a0 (256 bytes, absent unless
 * read; since TASKS #893 a write to it writes the chip, and its read-back replaces these bytes: SECTION 5f, the census's read-only
 * rule stays the census's). `sfp_i2c -d yes` sets each bank from it: free = serve, occupied = OFF, unknown = LISTEN (sfp_i2c_tc.h). The G-010S-P's
 * chip is on these wires and NOT on i2c-0 (W1291 §1). The algorithm, its read-only and multi-master rules: sfp_host_probe.h
 * (and its host test, test/host_probe_test.c, gate 2jn clause H). 7.5.1 drives these pins only from its engine, as a slave.
 * ============================================================================================== */
#define GPIO1_PHYS		0x1E800100u	/* GPIO1 (pins 32-63): the census reads its pads, SECTION 5c its interrupt registers */
#define GPIO1_IN		0x04
/*@ #FAITHFUL-DEVIATION(sfp_i2c chip write): each accessor names its context `c` ((void)), nothing more — the write half keeps the
 * context in a local it passes only to these, which -Werror=unused-variable would otherwise refuse */
#define HP_SDA(c, rel)	((void)(c), sfp_hp_line(i2c_slave_dev->gpio_sda, (rel)))
#define HP_SCL(c, rel)	((void)(c), sfp_hp_line(i2c_slave_dev->gpio_scl, (rel)))
#define HP_GET_SDA(c)	((void)(c), sfp_hp_pad(i2c_slave_dev->gpio_sda))
#define HP_GET_SCL(c)	((void)(c), sfp_hp_pad(i2c_slave_dev->gpio_scl))
#define HP_DELAY(c, us)	((void)(c), sfp_hp_delay(us))
#define HP_NOW(c)	((void)(c), (unsigned long)ktime_to_us(ktime_get()))
static unsigned long sfp_hp_flags;
#define HP_IRQ_OFF(c)	local_irq_save(sfp_hp_flags)
#define HP_IRQ_ON(c)	local_irq_restore(sfp_hp_flags)
/* the write half of sfp_host_probe.h (the chip write, SECTION 5f): the chip's write-protect pin, GPIO 34 */
static int sfp_cw_wp(int protect);
#define HP_WP(c, protect)	sfp_cw_wp(protect)	/*@ #FAITHFUL-DEVIATION(sfp_i2c chip write) */

/* lines driven low since the counter was cleared: the chip write tells "nothing was put on the bus" from "something was" */
static unsigned int sfp_hp_drives;

/*@ open drain: released = input (the host's pull-up), low = output 0. W1307 F-C1: a refused call is said (once) — the census's
 * positive control (sfp_host_probe.h hp_begin) then reads the line at the pad and calls the census "not measured" */
static void sfp_hp_line(unsigned int gpio, int rel)
{
	int r = rel ? gpio_direction_input(gpio) : gpio_direction_output(gpio, 0);

	if (!rel)
		sfp_hp_drives++;	/*@ #FAITHFUL-DEVIATION(sfp_i2c chip write) */
	if (r)
		pr_warn_once("[%s] the census could not set GPIO %u (%d)\n", SFP_I2C_NAME, gpio, r);
}

/*@ W1307 F-C1: the line AT THE PAD — GPIO1's IN register, as the engine reads it (gpiolib answers an output's latch, so a drive
 * that never reached the wire would read as done). The pins are GPIO1's (39/40, the SFP edge); a pin outside it reads high,
 * which the control takes for a drive that did not arrive.
 * #FAITHFUL-DEVIATION(sfp_i2c chip write): the map stays after the census (the chip write and the stats view read GPIO 34's pad
 * through it), and the function is never inlined: its read barrier stays under the name gate 6w admits (CENSUS_ALLOW "PAD") */
static void __iomem *sfp_hp_gpio1;

static __attribute__((__noinline__)) int sfp_hp_pad(unsigned int gpio)
{
	if (!sfp_hp_gpio1 || gpio / 32 != 1)
		return 1;
	return !!(__raw_readl(sfp_hp_gpio1 + GPIO1_IN) & BIT(gpio & 31));
}

static void sfp_hp_delay(unsigned long us)
{
	if (us >= 1000)
		usleep_range(us, us + 100);	/* the gaps between tries: no reason to spin */
	else
		udelay(us);
}

#include "sfp_host_probe.h"

static struct hp_result sfp_hp_res;

static void __init sfp_hp_run(void)
{
	struct hp_result *r = &sfp_hp_res;

	sfp_hp_gpio1 = ioremap(GPIO1_PHYS, 0x80);	/* kept: the chip write and chip_wp read pads through it (exit unmaps) */
	hp_probe(NULL, r);
	hp_release(NULL);	/* both pins inputs again: the engine sets them up itself */
	r->ran = 1;
	if (r->nodrive)
		pr_warn("[%s] the router's I2C bus before the emulation: not measured — the census's own START did not reach "
			"the pins\n", SFP_I2C_NAME);
	else
		pr_info("[%s] the router's I2C bus before the emulation: 0x50 %s, 0x51 %s (%u tr%s%s)\n", SFP_I2C_NAME,
			hp_verdict_name(r->verdict[0]), hp_verdict_name(r->verdict[1]), r->tries, r->tries == 1 ? "y" : "ies",
			r->stuck ? ", a device holds the clock" : r->busy == r->tries ? ", the bus never idle" : "");
}

/*@ #FAITHFUL-DEVIATION(sfp_i2c chip write) (SECTION 5f): one writer at a time (sfp_cw_lock, tried: a second writer is refused,
 * never queued), and the module's copy of the chip (sfp_hp_res.a0, replaced by a write's read-back) with the last write's record
 * (sfp_cw_data, held only to copy them). Both are mutexes, taken in process context only: no spinlock, so no barrier or interrupt
 * mask lands in these functions (gate 6w) */
static DEFINE_MUTEX(sfp_cw_lock);
static DEFINE_MUTEX(sfp_cw_data);
static void sfp_cw_stats_show(struct seq_file *m);
static ssize_t sfp_chip_a0_write_island(struct file *file, const char __user *ubuf, size_t len, loff_t *ppos);

static int sfp_i2c_stats_show(struct seq_file *m, void *v)
{
	const struct hp_result *r = &sfp_hp_res;
	unsigned char a0_read;

	(void)v;
	mutex_lock(&sfp_cw_data);	/* a chip write may drop the copy (SECTION 5f) */
	a0_read = r->a0_read;
	mutex_unlock(&sfp_cw_data);
	sfp_tc_stats_show(m);
	/*@ #FAITHFUL-DEVIATION(sfp_i2c host census) */
	seq_printf(m, "host_census: %s\nhost_a0: %s acks %u naks %u\nhost_a2: %s acks %u naks %u\n"
		   "host_tries: %u lost %u busy %u stuck %u\nhost_a0_read: %s\nloaded: %u %u\n",
		   !r->ran ? "not run" : r->nodrive ? "not measured" : "ran",
		   hp_verdict_name(r->verdict[0]), r->acks[0], r->naks[0], hp_verdict_name(r->verdict[1]), r->acks[1], r->naks[1],
		   r->tries, r->lost, r->busy, r->stuck, a0_read ? "yes" : "no", sfp_bank_loaded[0], sfp_bank_loaded[1]);
	sfp_cw_stats_show(m);		/*@ #FAITHFUL-DEVIATION(sfp_i2c chip write) */
	sfp_early_stats_show(m);	/*@ #FAITHFUL-DEVIATION(sfp_i2c early serve) */
	return 0;
}

/* the chip's A0h: as the census read it, or as the last chip write read it back (root only: it carries the chip's vendor
 * serial) */
static int sfp_i2c_chip_a0_show(struct seq_file *m, void *v)
{
	(void)v;
	mutex_lock(&sfp_cw_data);
	if (sfp_hp_res.a0_read)
		seq_write(m, sfp_hp_res.a0, sizeof(sfp_hp_res.a0));
	mutex_unlock(&sfp_cw_data);
	return 0;
}

/*@ #FAITHFUL-DEVIATION(sfp_i2c chip write) + #FAITHFUL-DEVIATION(gpon cpu0 island): a writable file has its own proc_ops, and
 * each of its entries enters the island like the character devices' (gate 2jo S2: open / read / lseek name *_island) */
static int sfp_i2c_chip_a0_open_island(struct inode *inode, struct file *file)
{
	int r = gpon_island_enter("sfp_i2c chip_a0");

	(void)inode;
	return r ? r : single_open(file, sfp_i2c_chip_a0_show, NULL);
}

static ssize_t sfp_i2c_chip_a0_read_island(struct file *file, char __user *ubuf, size_t len, loff_t *ppos)
{
	int r = gpon_island_enter("sfp_i2c chip_a0");

	return r ? r : seq_read(file, ubuf, len, ppos);
}

static loff_t sfp_i2c_chip_a0_lseek_island(struct file *file, loff_t off, int whence)
{
	int r = gpon_island_enter("sfp_i2c chip_a0");

	return r ? r : seq_lseek(file, off, whence);
}

/* read: the chip's 256 bytes; write: exactly 256 bytes at offset 0, the image the chip is to hold (SECTION 5f) */
static const struct proc_ops sfp_i2c_chip_a0_ops = {
	.proc_open	= sfp_i2c_chip_a0_open_island,
	.proc_read	= sfp_i2c_chip_a0_read_island,
	.proc_lseek	= sfp_i2c_chip_a0_lseek_island,
	.proc_release	= single_release,
	.proc_write	= sfp_chip_a0_write_island,
};

/* created LAST in init (after the engine start, or its failure), removed FIRST in exit; a failure only loses the view */
static void sfp_i2c_stats_create(void)
{
	struct proc_dir_entry *d = proc_mkdir("driver/sfp_i2c", NULL);

	if (!d || !proc_create_single("stats", 0444, d, sfp_i2c_stats_show))
		pr_err("[%s] no /proc/driver/sfp_i2c/stats\n", SFP_I2C_NAME);
	/*@ sfp_i2c host census; #FAITHFUL-DEVIATION(sfp_i2c chip write): 0600 (was 0400), root writes the chip through it */
	if (d && !proc_create_data("chip_a0", 0600, d, &sfp_i2c_chip_a0_ops, NULL))
		pr_err("[%s] no /proc/driver/sfp_i2c/chip_a0\n", SFP_I2C_NAME);
}


/*@ ================================================================================================
 * SECTION 5c — THE TC ENGINE: our sfp_i2c_tc.bin on thread context 2, instead of the vendor's sfp_i2c_vpe.bin on VPE1.
 *
 * #FAITHFUL-DEVIATION(sfp_i2c tc engine) — DEVIATIONS §G, TASKS #535 blocker (a), W705/W706. The EEPROM emulation is the
 * vendor model (a program on a hardware thread bit-bangs GPIO 39/40 around this module's shared region), with two changes:
 * the program is OURS (engine/sfp_i2c_tc.c — same region, same doorbell, same semantics, tested against a reference model
 * in engine/test/sim_test.c) and it runs on TC2, not VPE1's own TC — the 34Kc has 4 TCs and SMP Linux needs one per VPE,
 * so VPE1's TC is freed for Linux's CPU1.
 * #FAITHFUL-DEVIATION(sfp_i2c one engine) — DEVIATIONS §G, TASKS #658 D3, W915 (user 2026-10-25: "We only ship one thing").
 * This is the module's ONLY engine. 7.5.1's vendor path — request sfp_i2c_vpe.bin, copy it to the load address, its
 * 0xC0DAFEED fixup pass, the three CP0 read-modify-writes (MVPControl bit 3, VPEConf0 bit 16, VPEOpt bit 11) and
 * vpe1_sw_start / vpe1_sw_stop — is not ported, the vendor blob is not shipped, and the kernel builds no APRP loader.
 *
 * What this section does, under Linux's control (the engine itself writes only GPIO1's atomic set/clear registers):
 *   · validates the image header (sfp_i2c_tc.h): magic, version, linked at THIS load address, mem_size within the 16 KiB
 *     still hidden from Linux there (SFP_TC_WINDOW, F-VPE1-RAM — NOT vpe1_mem's 1 MiB, most of which Linux took back);
 *   · copies it to the load address (KSEG0, hidden from Linux: DEVIATIONS F-VPE1-RAM), zeroes bss + stack, flushes;
 *   · GPIO1 pin 7 (SDA) falling-edge capture, VPE1's ICU IM1 bit 5 (GPIO1 -> IP3) — what the vendor main() wrote itself;
 *   · caches: partitioning on (MVPControl bit 3, as the oracle's pre-start RMW), VPE1 confined to way 3 (VPEOpt 0x700) and
 *     VPE0 excluded from none — DEVIATIONS F-ICACHE's measured end state (Linux on all four ways);
 *   · TC2: bound to VPE1, TCRestart = load address, interrupt-exempt, kernel mode, VPE1 Status = IM3 only (IE 0): WAIT
 *     wakes on GPIO1's interrupt and nothing is ever taken as an exception (measured with VPE1 to itself: 0.3-0.7 us,
 *     tc2poll 2026-10-07).
 * SMP (TASKS #535, W707 §3) — when VPE1 is a Linux CPU the engine cannot have a VPE to itself: it SHARES one with Linux.
 *   · TC2 is bound to the VPE whose ICU carries GPIO1's interrupt. Before requesting the pin this module routes GPIO1's
 *     cascade to the LAST online CPU (falcon_gpio_irq_route_cascade, kernel patch 107; `engine_cpu=` overrides): CPU1 on
 *     the SMP image, so the engine shares VPE1 with CPU1 — away from CPU0, which takes every GPON interrupt and runs the
 *     GPON drivers (the island) — and stays beside CPU0 under `nosmp` or when the bank is already shared. The engine
 *     wakes from WAIT on every interrupt its VPE's ICU delivers (it ignores those that are not its own bus: SFP-TC-OWN,
 *     W1239), and the CPU's exception entry for the same START holds it: its first look comes a median 0.8-2.0 us after
 *     the edge with CPU1 idle, 1.9-3.2 us with CPU1 busy (W1239 step 0, against 0.3-0.7 us with a VPE to itself) — the
 *     quieter VPE is the better neighbour. That VPE's Status, Cause, VPEConf0 and VPEOpt
 *     are Linux's and are not written — only VPEControl.TE is set, so TC2 issues beside the CPU's TC. WAIT wakes on the
 *     Linux CPU's IM3, which Linux keeps unmasked. sfp_tc_sda_isr() then runs on that CPU: it touches no GPON driver
 *     state (only GPIO1's atomic IRNENSET/IRNENCLR and the engine's header) — the one handler of the five modules that is
 *     deliberately OFF the island (DEVIATIONS F-ISLAND).
 *   · The pin is a Linux IRQ (gpiolib, falling edge) whose capture its owner acks (falcon_gpio_irq_set_owner_ack): the
 *     line stays asserted until the ENGINE has seen the START. Linux takes the same interrupt: sfp_tc_sda_isr() masks
 *     the pin, syncs, and unmasks it again only while the engine's published state reads IDLE — the engine publishes
 *     IDLE before it re-arms and BUSY right after WAIT returns, so the pin is armed whenever it sleeps (engine_step).
 *     Linux therefore takes about one interrupt per transaction, never one per SDA edge.
 *   · there is no other engine to fall back to (UP or SMP): an engine that cannot start leaves the EEPROM unemulated, loudly.
 * ============================================================================================== */

static int engine_cpu = -1;
module_param(engine_cpu, int, 0444);
MODULE_PARM_DESC(engine_cpu, "SMP: the CPU whose VPE the engine shares (-1 = the last online CPU, default)");

static bool tc_running;
static u32 tc_load;
static bool tc_smp;			/* VPE1 is a Linux CPU: the engine shares a VPE with Linux (SMP) */
static unsigned int tc_vpe;		/* the VPE TC2 is bound to */
static int tc_sda_irq = -1;		/* SMP: the pin's Linux IRQ */
static void __iomem *tc_gpio1;		/* SMP: GPIO1, for the handler's IRNENCLR / IRNENSET */
static unsigned long tc_sda_irqs, tc_sda_rearms;	/* SMP: handler entries; of those, re-arms (the engine read IDLE) */


#define GPIO1_EXINTCR0		0x18
#define GPIO1_IRNCR		0x20
#define GPIO1_IRNCFG		0x2C
#define GPIO1_IRNENSET		0x30
#define GPIO1_IRNENCLR		0x34
#define ICU0_IM1_IER_PHYS	0x1F880230u	/* VPE0's ICU, IM1 enable */
#define ICU1_IM1_IER_PHYS	0x1F880330u	/* VPE1's ICU, IM1 enable; IM1 drives IP3 */
#define ICU_GPIO1_BIT		BIT(5)		/* hwirq 45 = cascade 8 + IM1*32 + 5 */ /*@ W706 */

/* SMP: Linux's half of the handshake — mask, sync, unmask while the engine reads IDLE. The edge capture is the
 * engine's to ack (owner ack), so a masked pin keeps its capture and the engine sees it at its next re-arm. */ /*@ W707 §3 */
static irqreturn_t sfp_tc_sda_isr(int irq, void *dev)
{
	const volatile struct sfp_tc_hdr *h = (const volatile struct sfp_tc_hdr *)(uintptr_t)(tc_load + SFP_TC_HDR_OFF);
	u32 sda = BIT(SFP_I2C_GPIO_SDA & 31);

	__raw_writel(sda, tc_gpio1 + GPIO1_IRNENCLR);
	mb();		/* the mask is out before the state is read: Dekker order with the engine's IDLE, sync, IRNENSET */
	tc_sda_irqs++;
	if (h->state == SFP_TC_ST_IDLE) {
		__raw_writel(sda, tc_gpio1 + GPIO1_IRNENSET);
		tc_sda_rearms++;
	}
	return IRQ_HANDLED;
}

/* SMP: the pin as a Linux IRQ, and the VPE whose ICU now carries GPIO1 — the one TC2 must share */
static int sfp_tc_hw_smp(bool on)
{
	void __iomem *icu0, *icu1;
	unsigned int cpu;
	u32 ier0, ier1;
	int irq, ret;

	if (!on) {
		if (tc_sda_irq >= 0)
			free_irq(tc_sda_irq, &tc_sda_irq);	/* gpio-falcon drops the owner ack and the capture */
		tc_sda_irq = -1;
		if (tc_gpio1)
			iounmap(tc_gpio1);
		tc_gpio1 = NULL;
		return 0;
	}
	tc_gpio1 = ioremap(GPIO1_PHYS, 0x80);
	icu0 = ioremap(ICU0_IM1_IER_PHYS, 4);
	icu1 = ioremap(ICU1_IM1_IER_PHYS, 4);
	ret = -ENOMEM;
	if (!tc_gpio1 || !icu0 || !icu1)
		goto out;
	irq = gpio_to_irq(SFP_I2C_GPIO_SDA);
	if (irq < 0) {
		pr_err("[%s] GPIO%d has no IRQ (%d)\n", SFP_I2C_NAME, SFP_I2C_GPIO_SDA, irq);
		ret = irq;
		goto out;
	}
	/* the engine's neighbour: the last online CPU (CPU1 on the SMP image), unless overridden — see SECTION 5c */
	cpu = engine_cpu >= 0 ? (unsigned int)engine_cpu : cpumask_last(cpu_online_mask);
	if (cpu) {
		ret = falcon_gpio_irq_route_cascade(irq, cpu);
		if (ret) {
			pr_warn("[%s] GPIO1 cannot be routed to CPU%u (%d): the engine shares CPU0's VPE\n", SFP_I2C_NAME, cpu, ret);
			cpu = 0;
		}
	}
	ret = request_irq(irq, sfp_tc_sda_isr, IRQF_TRIGGER_FALLING, "sfp_i2c_sda", &tc_sda_irq);
	if (ret) {
		pr_err("[%s] GPIO%d IRQ %d: request failed (%d)\n", SFP_I2C_NAME, SFP_I2C_GPIO_SDA, irq, ret);
		/*@ W1436 part DF item 5 (found by the outside review): only freeing the pin's IRQ undoes a route, and there is
		   none to free — route the bank back to CPU0, or every other GPIO1 pin's IRQ stays refused (-EBUSY) */
		if (cpu)
			(void)falcon_gpio_irq_route_cascade(irq, 0);
		goto out;
	}
	tc_sda_irq = irq;
	ret = falcon_gpio_irq_set_owner_ack(irq, true);
	if (ret) {
		pr_err("[%s] GPIO%d IRQ %d: owner ack refused (%d)\n", SFP_I2C_NAME, SFP_I2C_GPIO_SDA, irq, ret);
		goto out;
	}
	/* the cascade is enabled now (the first child IRQ of the bank): exactly one ICU must carry it */
	ier0 = __raw_readl(icu0) & ICU_GPIO1_BIT;
	ier1 = __raw_readl(icu1) & ICU_GPIO1_BIT;
	if (!!ier0 == !!ier1) {
		pr_err("[%s] GPIO1's interrupt is enabled on %s ICU: no VPE to bind the engine to\n", SFP_I2C_NAME,
		       ier0 ? "both" : "neither");
		ret = -EIO;
		goto out;
	}
	tc_vpe = ier0 ? 0 : 1;
	if (tc_vpe != cpu)
		pr_warn("[%s] GPIO1 was routed to CPU%u but ICU%u delivers it: the engine follows the ICU (VPE%u)\n",
			SFP_I2C_NAME, cpu, tc_vpe, tc_vpe);
	ret = 0;
out:
	if (icu0)
		iounmap(icu0);
	if (icu1)
		iounmap(icu1);
	if (ret)
		sfp_tc_hw_smp(false);
	return ret;
}

/* the pins and the interrupt path, before the engine runs (it only writes the atomic GPIO1 registers) */
static int sfp_tc_hw(bool on)
{
	void __iomem *g = ioremap(GPIO1_PHYS, 0x80), *icu = ioremap(ICU1_IM1_IER_PHYS, 4);
	u32 sda = BIT(SFP_I2C_GPIO_SDA & 31);
	unsigned long flags;

	if (tc_smp) {
		if (g)
			iounmap(g);
		if (icu)
			iounmap(icu);
		return sfp_tc_hw_smp(on);
	}
	if (!g || !icu) {
		if (g)
			iounmap(g);
		if (icu)
			iounmap(icu);
		return -ENOMEM;
	}
	local_irq_save(flags);
	if (on) {
		__raw_writel(__raw_readl(g + GPIO1_IRNCFG) & ~sda, g + GPIO1_IRNCFG);	/* edge */
		__raw_writel(__raw_readl(g + GPIO1_EXINTCR0) | sda, g + GPIO1_EXINTCR0);	/* falling */
		__raw_writel(sda, g + GPIO1_IRNCR);
		__raw_writel(__raw_readl(icu) | ICU_GPIO1_BIT, icu);
	} else {
		__raw_writel(sda, g + GPIO1_IRNENCLR);
		__raw_writel(sda, g + GPIO1_IRNCR);
		__raw_writel(__raw_readl(icu) & ~ICU_GPIO1_BIT, icu);
	}
	local_irq_restore(flags);
	iounmap(g);
	iounmap(icu);
	return 0;
}

static int sfp_tc_load(u32 load_addr)
{
	const struct firmware *fw;
	const struct sfp_tc_hdr *h;
	int ret = -EINVAL;

	/*@ #FAITHFUL-DEVIATION(sfp_i2c window guard) — DEVIATIONS B57, TASKS #793: no byte of the window may be System RAM
	 * (sfp_tc_window.h) — a boot line whose mem= covers it gave that memory to Linux */
	if (!sfp_tc_window_free(CPHYSADDR(load_addr), SFP_TC_WINDOW)) {
		pr_err("[%s] engine not started: its memory at 0x%08lx is Linux's RAM (the boot command line's mem= covers it; the "
		       "stock line is mem=63M)\n", SFP_I2C_NAME, (unsigned long)CPHYSADDR(load_addr));
		return -EBUSY;
	}
	/*@ W1436 part DF item 5 (found by the outside review): init does not test device_create's result, so the node may be an
	   ERR_PTR — request_firmware would dereference it in its messages; NULL is a device it accepts */
	if (request_firmware(&fw, SFP_TC_FW_NAME, IS_ERR_OR_NULL(sfp_i2c_dev[0]) ? NULL : sfp_i2c_dev[0])) {
		pr_err("[%s] Error loading engine: %s!\n", SFP_I2C_NAME, SFP_TC_FW_NAME);
		return -ENOENT;
	}
	h = (const struct sfp_tc_hdr *)(fw->data + SFP_TC_HDR_OFF);
	if (fw->size < SFP_TC_HDR_OFF + sizeof(*h) || h->magic != SFP_TC_MAGIC || h->version != SFP_TC_VERSION ||
	    h->hdr_size != sizeof(*h)) {
		pr_err("[%s] %s: not an engine image (magic 0x%08x)\n", SFP_I2C_NAME, SFP_TC_FW_NAME,
		       fw->size >= SFP_TC_HDR_OFF + 4 ? h->magic : 0);
		goto out;
	}
	/* ⚠ the bound is the WINDOW still hidden from Linux (16 KiB, F-VPE1-RAM), not vpe1_mem (1 MiB): the kernel took the rest
	 * back, so a larger image would be copied over Linux's own RAM */
	if (h->link != load_addr || h->image_size != fw->size || h->mem_size < h->image_size ||
	    h->mem_size > min_t(u32, vpe1_get_max_mem(0), SFP_TC_WINDOW)) {
		pr_err("[%s] %s: linked at 0x%08x for %u/%u B, VPE memory at 0x%08x (%u B)\n", SFP_I2C_NAME, SFP_TC_FW_NAME,
		       h->link, h->image_size, h->mem_size, load_addr, vpe1_get_max_mem(0));
		goto out;
	}
	memcpy((void *)load_addr, fw->data, fw->size);
	memset((void *)(load_addr + fw->size), 0, h->mem_size - fw->size);
	flush_icache_range(load_addr, load_addr + h->mem_size);
	tc_load = load_addr;		/* before the SMP handler can run: it reads the header there */
	pr_info("[%s] engine <%s> with size <%d bytes> loaded\n", SFP_I2C_NAME, SFP_TC_FW_NAME, (int)fw->size);
	ret = 0;
out:
	release_firmware(fw);
	return ret;
}

/* TC2: the vpe_run() sequence (arch/mips/kernel/vpe-mt.c) for a TC that is not its VPE's own. UP: bound to VPE1, which it
 * then has to itself. SMP: bound to tc_vpe (a Linux CPU's) — only the TC's own registers and VPEControl.TE are written */
static __attribute__((__noipa__)) void sfp_tc_start(u32 load_addr)
{
	unsigned long flags, mtflags, vpflags, val;

	local_irq_save(flags);
	mtflags = dmt();
	vpflags = dvpe();
	set_c0_mvpcontrol(MVPCONTROL_VPC);
	if (!tc_smp)
		write_c0_mvpcontrol(read_c0_mvpcontrol() | (1u << 3));	/* cache partitioning on (the oracle's bit) */
	settc(SFP_TC_TC);
	if ((read_tc_c0_tcstatus() & TCSTATUS_A) || !(read_tc_c0_tchalt() & TCHALT_H)) {
		pr_err("[%s] TC%d is active already\n", SFP_I2C_NAME, SFP_TC_TC);
		goto out;
	}
	write_tc_c0_tcrestart((unsigned long)load_addr);
	write_tc_c0_tccontext(0);
	val = read_tc_c0_tcstatus();
	val = (val & ~(TCSTATUS_DA | TCSTATUS_TKSU)) | TCSTATUS_A | TCSTATUS_IXMT;
	write_tc_c0_tcstatus(val);
	write_tc_c0_tcbind((read_tc_c0_tcbind() & ~TCBIND_CURVPE) | tc_vpe);
	back_to_back_c0_hazard();
	if (tc_smp) {
		/* the VPE is a Linux CPU's: its Status (IM3 set by Linux), Cause, VPEConf0 and VPEOpt stay Linux's; TE lets
		 * TC2 issue beside that CPU's TC (smp-mt's setup cleared it on every VPE) */
		write_vpe_c0_vpecontrol(read_vpe_c0_vpecontrol() | VPECONTROL_TE);
		goto run;
	}
	write_vpe_c0_vpeconf0(read_vpe_c0_vpeconf0() & ~VPECONF0_VPA);
	back_to_back_c0_hazard();
	write_vpe_c0_vpeconf0((read_vpe_c0_vpeconf0() & ~VPECONF0_XTC) | (SFP_TC_TC << VPECONF0_XTC_SHIFT));
	back_to_back_c0_hazard();
	write_vpe_c0_vpeopt((read_vpe_c0_vpeopt() & ~0xf00) | 0x700);	/* the engine: I-cache way 3 only */
	write_c0_vpeopt(read_c0_vpeopt() & ~0xf00);			/*@ Linux: all four ways (DEVIATIONS F-ICACHE) */
	write_vpe_c0_status(STATUSF_IP3);				/* IM3 only, IE 0: WAIT wakes, nothing is taken */
	write_vpe_c0_cause(0);
	write_vpe_c0_vpeconf0(read_vpe_c0_vpeconf0() | VPECONF0_VPA);
run:
	write_tc_c0_tchalt(0);
	tc_running = true;
	tc_load = load_addr;
out:
	clear_c0_mvpcontrol(MVPCONTROL_VPC);
	evpe(EVPE_ENABLE);
	emt(mtflags);
	local_irq_restore(flags);
	(void)vpflags;
}

static __attribute__((__noipa__)) void sfp_tc_stop(void)
{
	unsigned long flags, mtflags, vpflags;

	if (!tc_running)
		return;
	local_irq_save(flags);
	mtflags = dmt();
	vpflags = dvpe();
	set_c0_mvpcontrol(MVPCONTROL_VPC);
	settc(SFP_TC_TC);
	write_tc_c0_tchalt(TCHALT_H);
	back_to_back_c0_hazard();
	write_tc_c0_tcstatus(read_tc_c0_tcstatus() & ~TCSTATUS_A);
	if (!tc_smp)				/* SMP: the VPE is a Linux CPU's — it stays active */
		write_vpe_c0_vpeconf0(read_vpe_c0_vpeconf0() & ~VPECONF0_VPA);
	clear_c0_mvpcontrol(MVPCONTROL_VPC);
	evpe(vpflags);
	emt(mtflags);
	local_irq_restore(flags);
	tc_running = false;
	sfp_tc_hw(false);
}

/* the engine's counters, read until two reads agree (it bumps hdr.seq after every update) */
static void sfp_tc_stats_show(struct seq_file *m)
{
	const volatile struct sfp_tc_hdr *h = (const volatile struct sfp_tc_hdr *)(uintptr_t)(tc_load + SFP_TC_HDR_OFF);
	struct sfp_tc_hdr a, b;
	int i, ok = 0;

	seq_printf(m, "engine: tc (TC%d on VPE%u%s)\nload_addr: 0x%08x\n", SFP_TC_TC, tc_vpe,
		   tc_smp ? ", shared with Linux CPU" : "", tc_load);
	if (tc_smp)
		seq_printf(m, "sda_irq: %d\nsda_irqs: %lu\nsda_rearms: %lu\n", tc_sda_irq, tc_sda_irqs, tc_sda_rearms);
	if (!tc_running || h->magic != SFP_TC_MAGIC) {
		seq_puts(m, "state: not present\n");
		return;
	}
	for (i = 0; i < 8 && !ok; i++) {
		memcpy_fromio(&a, (const void __iomem *)h, sizeof(a));
		memcpy_fromio(&b, (const void __iomem *)h, sizeof(b));
		ok = !memcmp(&a, &b, sizeof(a));
	}
	seq_printf(m, "state: present\nengine_state: %s\nwakes: %u\nstarts: %u\ntxn: %u\nnomatch: %u\nrd_bytes: %u\nwr_bytes: %u\n"
		   "timeouts: %u\njoined_late: %u\nrefused: %u\nbusy_ticks: %u\nbusy_max_ticks: %u\nseq: %u\nconsistent: %s\n"
		   "count_hz: %u\nwp_refused: %u\nstrays: %u\nclock_only: %u\nbit7_joins: %u\n"
		   "foreign_ack: %u %u\nlisten_free: %u %u\nlisten_undecided: %u %u\ncontention: %u %u\nheld: %u\n"
		   "bank: %02x %02x\naways: %u\naway_peak: %u\nmargin_min: %d\n",
		   a.state == SFP_TC_ST_IDLE ? "idle" : a.state == SFP_TC_ST_BUSY ? "busy" : "boot", a.wakes, a.starts, a.txn,
		   a.nomatch, a.rd_bytes, a.wr_bytes, a.timeouts, a.joined_late, a.refused, a.busy_ticks, a.busy_max, a.seq,
		   ok ? "yes" : "no", mips_hpt_frequency, a.wp_refused,	/* SFP-TC-WP: host bytes wp[] refused */ /*@ #624 */
		   a.strays, a.clock_only, a.bit7_joins,		/*@ SFP-TC-OWN (#761, W1239) */
		   a.foreign_ack[0], a.foreign_ack[1], a.listen_free[0], a.listen_free[1],	/* SFP-TC-SHARE: */ /*@ W1291 */
		   a.listen_undecided[0], a.listen_undecided[1], a.contention[0], a.contention[1],	/* per bank, A0h A2h */
		   a.held, a.bank[0] & 0xFF, a.bank[1] & 0xFF,
		   /*@ W1307 R-5: the own-clock rule's calibration, Count ticks — margin_min -1 = no gap measured yet */
		   a.aways, a.away_peak, a.margin_min == 0xFFFFFFFFu ? -1 : (int)a.margin_min);		/* holds seen; what each bank answers now */ /*@ W1298 */
}

/*@ ================================================================================================
 * SECTION 5e — THE EARLY ANSWER: the stored snapshot served from the engine's start to userland's first ioctl. OURS ONLY.
 *
 * #FAITHFUL-DEVIATION(sfp_i2c early serve) — DEVIATIONS §G, W1455 part EE2 (the owner, 2026-12-06: "can we use env to store
 * something the emulator reads from to set the identity properly?"). 7.5.1's init zeroes the region (processing_enable 0, both
 * i2c_addr 0) and sets neither (its .init.text stores into the region at +0x7A0 / +0x7A4 only — W1455 EE2.md §1): the router reads
 * NOTHING until userland's `sfp_i2c -d yes … -P enable` (~7.7 s built in). Ours, built in, answers from about half a second:
 *   · a work item on the island CPU (queued in init after the engine started — the boot does not wait for the flash) reads the
 *     uboot_env partition (both copies, by its size), takes the copy U-Boot boots (sfp_early.h sfpe_select: CRC, flags, and NOTHING
 *     when the two copies disagree), and in it the variable sfp_snapshot — what this module served at the last complete start,
 *     written by userland (omci-utils-ng sfp_i2c.c sfp_snapshot_sync) only when that changes; its format: sfp_early.h;
 *   · it serves each bank the snapshot marks served AND this init's census found FREE (sfpe_serve): never over another device;
 *     A2h with the live values NOT ready (A2h 110 bit 0) and every flag clear; nothing at all without a valid snapshot;
 *   · it installs under io_buf_lock and only if no ioctl came yet; userland's FIRST ioctl ends it (sfp_early_end): processing
 *     off, both banks off, the engine left to finish a transaction (<= 50 ms), every field of the two instances the engine or the
 *     host touches zeroed — the module is then as 7.5.1's userland finds it after an insmod, and the boot's load runs as today.
 *     A host write during the early answer is not kept (the monitor that acts on host writes is not running yet).
 * Seen in the log ("early EEPROM: …" with the times) and in /proc/driver/sfp_i2c/stats (early*, at_us).
 * ============================================================================================== */
#define SFPE_CRC32_LE(seed, p, n) crc32_le((seed), (p), (n))
#include "sfp_early.h"

enum { SFPE_ST_NONE, SFPE_ST_SERVING, SFPE_ST_ENDED };
static int sfpe_state;
static const char *sfpe_why = "not started";	/* SFPE_ST_NONE: why nothing is served */
static u8 sfpe_banks;				/* the banks served (SFPE_BANK_*) */
static u64 sfpe_from_us, sfpe_until_us, sfpe_env_us;	/* ktime_get(), µs */
static u32 sfpe_txn0, sfpe_rd0, sfpe_txn, sfpe_rd;	/* the engine's txn / rd_bytes at the start; their growth at the end */
static struct work_struct sfpe_work;
static bool sfpe_queued;

static const volatile struct sfp_tc_hdr *sfpe_hdr(void)
{
	return (const volatile struct sfp_tc_hdr *)(uintptr_t)(tc_load + SFP_TC_HDR_OFF);
}

static u64 sfpe_now_us(void)
{
	return (u64)ktime_to_us(ktime_get());
}

static u32 sfpe_ms(u64 us)
{
	return (u32)div_u64(us, 1000);
}

static const char *sfpe_banks_name(u8 b)
{
	return b == (SFPE_BANK_A0 | SFPE_BANK_A2) ? "A0h at 0x50 and A2h at 0x51" : b == SFPE_BANK_A0 ? "A0h at 0x50"
	     : b == SFPE_BANK_A2 ? "A2h at 0x51" : "nothing";
}

static void sfpe_work_fn(struct work_struct *w)
{
	const volatile struct sfp_tc_hdr *h;
	struct mtd_info *mtd;
	u8 *buf = NULL, bin[SFPE_BIN_LEN], serve;
	u64 t0 = sfpe_now_us();
	u32 n, i, frac;
	int r, tries;

	(void)w;
	gpon_island_assert("sfp_i2c early");
	mtd = get_mtd_device_nm("uboot_env");
	if (IS_ERR(mtd)) {
		sfpe_why = "no uboot_env partition";
		goto out;
	}
	n = sfpe_copies(mtd->size);
	buf = n ? kvmalloc(n * SFPE_COPY_SIZE, GFP_KERNEL) : NULL;
	if (!buf) {
		put_mtd_device(mtd);
		sfpe_why = n ? "no memory for the U-Boot environment" : "the uboot_env partition holds no environment copy";
		goto out;
	}
	for (i = 0; i < n; i++) {
		size_t got = 0;

		r = mtd_read(mtd, i ? SFPE_COPY1_OFF : 0, SFPE_COPY_SIZE, &got, buf + i * SFPE_COPY_SIZE);
		if ((r && !mtd_is_bitflip(r)) || got != SFPE_COPY_SIZE) {
			put_mtd_device(mtd);
			sfpe_why = "the U-Boot environment could not be read";
			goto out;
		}
	}
	put_mtd_device(mtd);
	sfpe_env_us = sfpe_now_us() - t0;
	r = sfpe_load(n, buf, n == 2 ? buf + SFPE_COPY_SIZE : NULL, bin);
	if (r) {
		sfpe_why = sfpe_err_name(-r);
		goto out;
	}
	serve = sfpe_serve(bin[5], sfp_hp_res.verdict, HP_FREE);
	if (!serve) {
		sfpe_why = "the census found no address of the snapshot free";
		goto out;
	}
	/* the engine's data_init (both banks off, data zero) must be behind us: it ran when the state left BOOT */
	h = sfpe_hdr();
	for (tries = 0; tries < 100 && h->state == SFP_TC_ST_BOOT; tries++)
		usleep_range(1000, 1100);
	if (h->state == SFP_TC_ST_BOOT) {
		sfpe_why = "the engine did not reach its loop";
		goto out;
	}
	mutex_lock(&io_buf_lock);
	if (sfpe_ioctl_seen) {
		mutex_unlock(&io_buf_lock);
		sfpe_why = "userland's load came first";
		goto out;
	}
	/* processing is still 0 here (init zeroed it, only an ioctl sets it): the engine serves nothing while these are written */
	if (serve & SFPE_BANK_A0)
		memcpy((void *)i2c_slave_dev->inst[0].data, bin + SFPE_A0_OFF, SFPE_A0_LEN);
	if (serve & SFPE_BANK_A2)
		memcpy((void *)i2c_slave_dev->inst[1].data, bin + SFPE_A2_OFF, SFPE_A2_LEN);
	wmb();
	i2c_slave_dev->inst[0].i2c_addr = serve & SFPE_BANK_A0 ? 0x50 : SFP_TC_OFF;
	i2c_slave_dev->inst[1].i2c_addr = serve & SFPE_BANK_A2 ? 0x51 : SFP_TC_OFF;
	wmb();
	sfpe_txn0 = h->txn;
	sfpe_rd0 = h->rd_bytes;
	sfp_i2c_processing_enable(1);
	sfpe_banks = serve;
	sfpe_from_us = sfpe_now_us();
	sfpe_state = SFPE_ST_SERVING;
	mutex_unlock(&io_buf_lock);
	pr_info("[%s] early EEPROM: serving the stored snapshot, %s, from %llu.%06u s until userland loads the EEPROM "
		"(the environment read in %u ms; the census: 0x50 %s, 0x51 %s)\n", SFP_I2C_NAME, sfpe_banks_name(serve),
		div_u64_rem(sfpe_from_us, 1000000, &frac), frac, sfpe_ms(sfpe_env_us), hp_verdict_name(sfp_hp_res.verdict[0]),
		hp_verdict_name(sfp_hp_res.verdict[1]));
	kvfree(buf);
	return;
out:
	kvfree(buf);
	pr_info("[%s] early EEPROM: nothing served before userland's load: %s\n", SFP_I2C_NAME, sfpe_why);
}

/*@
 * the ioctl path, under io_buf_lock: the first ioctl ends the early answer (and keeps a pending one from starting).
 * OUT OF LINE (`__noipa__`), like the engine's start / stop: its two barriers stay in a function of this name, where gate 6w
 * (sfp_i2c_fidelity_check.py, CENSUS_ALLOW "EARLY") admits them — inlined into sfp_i2c_ioctl they would sit in the ioctl path
 * unaccounted (r700's first bless).
 */
static __attribute__((__noipa__)) void sfp_early_end(void)
{
	const volatile struct sfp_tc_hdr *h = sfpe_hdr();
	unsigned int m;
	int waited;
	u32 frac;

	sfpe_ioctl_seen = true;
	if (sfpe_state != SFPE_ST_SERVING)
		return;
	sfp_i2c_processing_enable(0);
	i2c_slave_dev->inst[0].i2c_addr = SFP_TC_OFF;
	i2c_slave_dev->inst[1].i2c_addr = SFP_TC_OFF;
	mb();
	/* a transaction under way runs to its end (BUSY); with processing off the engine starts no other one */
	for (waited = 0; waited < 50 && h->state != SFP_TC_ST_IDLE; waited++)
		usleep_range(1000, 1100);
	sfpe_txn = h->txn - sfpe_txn0;
	sfpe_rd = h->rd_bytes - sfpe_rd0;
	for (m = 0; m < SFP_I2C_INSTANCES; m++) {
		volatile struct sfp_i2c_instance *in = &i2c_slave_dev->inst[m];

		memset((void *)in, 0, offsetof(struct sfp_i2c_instance, state));	/* cursor, data, wp, wr_flags, rd_flags */
		in->write_pending = 0;
		in->password = 0;
		in->unlock_level = 0;
	}
	mb();
	sfpe_until_us = sfpe_now_us();
	sfpe_state = SFPE_ST_ENDED;
	pr_info("[%s] early EEPROM: ended at %llu.%06u s by userland's first ioctl after %u ms (%s; the router's transactions "
		"meanwhile %u, bytes it read %u)%s\n", SFP_I2C_NAME, div_u64_rem(sfpe_until_us, 1000000, &frac), frac,
		sfpe_ms(sfpe_until_us - sfpe_from_us), sfpe_banks_name(sfpe_banks), sfpe_txn, sfpe_rd,
		h->state == SFP_TC_ST_IDLE ? "" : " — the engine was still busy after 50 ms");
}

static void sfp_early_stats_show(struct seq_file *m)
{
	const volatile struct sfp_tc_hdr *h = sfpe_hdr();
	bool on = sfpe_state == SFPE_ST_SERVING;

	seq_printf(m, "early: %s\n", sfpe_state == SFPE_ST_SERVING ? "serving" : sfpe_state == SFPE_ST_ENDED ? "ended" : "none");
	if (sfpe_state == SFPE_ST_NONE)
		seq_printf(m, "early_why: %s\n", sfpe_why);
	seq_printf(m, "early_banks: %s\nearly_from_us: %llu\nearly_until_us: %llu\nearly_env_ms: %u\nearly_txn: %u\n"
		   "early_rd_bytes: %u\nat_us: %llu\n", sfpe_banks_name(sfpe_banks), sfpe_from_us, sfpe_until_us, sfpe_ms(sfpe_env_us),
		   on && tc_running ? h->txn - sfpe_txn0 : sfpe_txn, on && tc_running ? h->rd_bytes - sfpe_rd0 : sfpe_rd,
		   sfpe_now_us());
}

/* init, after the census and the engine's start: the work reads the flash, the boot goes on */
static void sfp_early_start(void)
{
	if (!tc_running) {
		sfpe_why = "the engine is not running";
		return;
	}
	INIT_WORK(&sfpe_work, sfpe_work_fn);
	sfpe_queued = true;
	queue_work_on(GPON_ISLAND_CPU, system_percpu_wq, &sfpe_work);	/*@ gate 2jo S7: bound to the island CPU */
}

/*@ ================================================================================================
 * SECTION 5f — THE CHIP WRITE: the write side of /proc/driver/sfp_i2c/chip_a0. OURS ONLY.
 *
 * #FAITHFUL-DEVIATION(sfp_i2c chip write) — DEVIATIONS §G SFP-CHIP-WRITE, TASKS #893 piece 3. The records live in the outer tree's
 * port_scoping/sfp_chip_write/: CONTRACT.md (the interface the userland is built to, §1-§7), DESIGN.md (B2, B4) and the coders'
 * records (EW2.md the routine, EW3.md / EW3b.md this wiring).
 * 7.5.1 never writes the board's own memory chip: its engine only moves GPIO 34 when the router gives a password.
 * ============================================================================================== */
/*
 * Root writes the image the board's own SFP memory chip (a 24C02-class EEPROM at 0x50 on the router's I2C wires) is to hold:
 * one write(2) of exactly 256 bytes at offset 0. The call returns when the write is over. What the module decides, in this
 * order, before anything is put on the bus:
 *   - the length and offset (EINVAL "target"); another write running (EBUSY "in_progress");
 *   - the census: it ran and measured, 0x50 answered, its bytes were read (and no later write lost them) and hold a module's
 *     data (ENODEV "no_chip"), and 0x51 was free (ENXIO "second_device");
 *   - the target against the module's copy of the chip (sfp_chip_target.h): equal = done (256, nothing written); only the
 *     vendor fields and right checksums, or byte 255 alone (the test write), or — when the copy's own checksum is wrong, as a
 *     write cut part-way leaves it — any byte of 16-95 with right checksums (the repair), else EINVAL "target";
 *   - with the ioctl lock held (no doorbell or bank change, no early answer meanwhile): the early answer is not serving, the
 *     engine answers nothing at 0x50 (EBUSY "engine"), the router has not unlocked the chip with its password (EBUSY
 *     "router_unlocked");
 *   - the engine paused (the doorbell off, then idle within 50 ms, else EBUSY "engine") and the last two looked at again, now
 *     that nothing can change them;
 *   - write protection: GPIO 34 driven high must read high AT THE PAD (EIO "wp_control").
 * Then hp_chip_write (sfp_host_probe.h) writes the pages that differ, lowering write protection for each page and raising it
 * on every loss and at its end, and reads the whole chip back; the module's copy becomes what was read back, and when the bus
 * was used but nothing could be read back the module has no copy until it starts again (EIO "unread"). Write protection
 * is not lowered for a new page more than SFP_CW_DEADLINE_US after the first. On every return GPIO 34 is high and the doorbell
 * holds what it held. No interruptible sleep: a signal does not cut a write short.
 */
#define SFP_CW_DEADLINE_US	1000000u	/* no new page later than this after the write began */
#define SFP_CW_IDLE_MS		50		/* the engine finishes a transaction under way within this */

enum { SFP_CW_NEVER, SFP_CW_OK, SFP_CW_REFUSED, SFP_CW_FAILED };
static const char *const sfp_cw_states[] = { "never", "ok", "refused", "failed" };

/* the last write, as the stats view shows it (under sfp_cw_data) */
static struct {
	u8 state, pages, retries, lost, away;
	u16 polls;
	const char *reason;
	u64 at_us;
} sfp_cw_last = { .state = SFP_CW_NEVER, .reason = "-" };

static u8 sfp_cw_target[256];		/* under sfp_cw_lock */
static struct hp_w_result sfp_cw_res;	/* under sfp_cw_lock */
static unsigned long sfp_cw_t0;		/* when the write began (HP_NOW) */
static bool sfp_cw_late;		/* a page was not begun: past the deadline */

/* the result of a write; a read-back, whatever the outcome, becomes the module's copy of the chip. A write that put anything on
 * the bus and could not read the chip back leaves the module with NO copy until it starts again: the chip may hold a mix of the
 * old and the new bytes, and a copy that is not what the chip holds would be wrong for every reader (chip_a0, host_a0_read, and
 * the next write's check, which then refuses no_chip before any bus traffic). Under sfp_cw_data, like every reader of the copy */
/*@ #FAITHFUL-DEVIATION(sfp_i2c chip write): CONTRACT §7 B (the copy is never stale) */
static void sfp_cw_record(int state, const char *reason, const struct hp_w_result *res)
{
	mutex_lock(&sfp_cw_data);
	sfp_cw_last.state = state;
	sfp_cw_last.reason = reason;
	sfp_cw_last.pages = res ? res->pages : 0;
	sfp_cw_last.retries = res ? res->retries : 0;
	sfp_cw_last.lost = res ? res->lost : 0;
	sfp_cw_last.away = res ? res->away : 0;
	sfp_cw_last.polls = res ? res->polls : 0;
	sfp_cw_last.at_us = (u64)ktime_to_us(ktime_get());
	if (res && res->read_ok)
		memcpy(sfp_hp_res.a0, res->chip, sizeof(sfp_hp_res.a0));
	else if (res && sfp_hp_drives)
		sfp_hp_res.a0_read = 0;
	mutex_unlock(&sfp_cw_data);
}

/* the routine's write-protect hook (HP_WP): drive GPIO 34 (low = the chip writable) and read the pad; 0 = it followed. A page
 * is not begun past the deadline: the hook then refuses to lower the pin and the routine stops with protection on */
static int sfp_cw_wp(int protect)
{
	if (!protect && HP_NOW(NULL) - sfp_cw_t0 > SFP_CW_DEADLINE_US) {
		sfp_cw_late = true;
		return 1;
	}
	gpio_set_value(SFP_I2C_GPIO_UNLOCK, protect ? 1 : 0);
	udelay(HP_HALF_US);
	return sfp_hp_pad(SFP_I2C_GPIO_UNLOCK) == !!protect ? 0 : 1;
}

/* a bank request or engine decision that answers no address: >= 0x80 and not LISTEN at 0x50 / 0x51 (sfp_i2c_tc.h) */
static bool sfp_cw_off(u32 v)
{
	return v >= SFP_TC_LISTEN && (v & 0x7F) != 0x50 && (v & 0x7F) != 0x51;
}

/* nothing of ours answers A0h: the request for bank 0 and, with the engine running, the engine's own decision for it */
static bool sfp_cw_a0_off(void)
{
	if (!sfp_cw_off(i2c_slave_dev->inst[0].i2c_addr))
		return false;
	return !tc_running || sfp_cw_off(sfpe_hdr()->bank[0] & 0xFF);
}

/* the router has given a password: an unlock level on either bank, or the engine's write level (it drives GPIO 34 low then) */
static bool sfp_cw_unlocked(void)
{
	if (i2c_slave_dev->inst[0].unlock_level || i2c_slave_dev->inst[1].unlock_level)
		return true;
	return tc_running && sfpe_hdr()->isa0write;
}

/*@ OUT OF LINE (`__noipa__`) for the same reason as sfp_early_end: its barrier must stay in a function of this name, which gate 6w
 * (sfp_i2c_fidelity_check.py CENSUS_ALLOW) admits by name — the row "CHIPW" */
/* the engine stops serving: the doorbell off, then a transaction under way runs to its end (it reads IDLE). With the doorbell
 * off it starts no transaction, drives no line and never moves GPIO 34; it still wakes on SDA edges, ours too, and sleeps again */
static __attribute__((__noipa__)) int sfp_cw_pause(void)
{
	const volatile struct sfp_tc_hdr *h = sfpe_hdr();
	int waited;

	sfp_i2c_processing_enable(0);
	mb();		/* "processing off" is out before the state is read: the engine publishes BUSY, syncs, then reads it */
	for (waited = 0; waited < SFP_CW_IDLE_MS && h->state != SFP_TC_ST_IDLE; waited++)
		usleep_range(1000, 1100);
	return h->state == SFP_TC_ST_IDLE ? 0 : -EBUSY;
}

/* errno and reason word of a routine result other than OK / SAME */
static int sfp_cw_errno(int code, const char **reason)
{
	switch (code) {
	case HP_W_MASK:
	case HP_W_TOO_MANY:
		*reason = "target";
		return -EINVAL;
	case HP_W_WP_OFF:
		if (sfp_cw_late) {
			*reason = "bus_busy";	/* the pages took too long: the router's bus kept the routine waiting */
			return -EAGAIN;
		}
		*reason = "wp_control";
		return -EIO;
	case HP_W_WP_ON:
		*reason = "wp_control";
		return -EIO;
	case HP_W_ABSENT:
	case HP_W_NODRIVE:
		*reason = "no_chip";	/* no answer at 0x50, or our drive did not reach the wires: the chip cannot be reached */
		return -ENODEV;
	case HP_W_NOT_READY:
		*reason = "not_ready";
		return -EIO;
	case HP_W_LOST:
	case HP_W_BUSY:
	case HP_W_STUCK:
		*reason = "bus_busy";
		return -EAGAIN;
	case HP_W_DATA_NAK:
		*reason = "nak";	/* the chip refused the offset or a byte */
		return -EIO;
	case HP_W_UNCHANGED:
		*reason = "unchanged";	/* sent and acknowledged, and the chip kept what it held: it is protected by other means */
		return -EIO;
	case HP_W_UNREAD:		/* the pages went out, and the chip could not be read back: the module has no copy now */
		*reason = "unread";
		return -EIO;
	default:			/* HP_W_VERIFY: the chip holds bytes other than the target */
		*reason = "verify";
		return -EIO;
	}
}

/* Every write(2) the module judges rewrites the chip_write line, with a new at_us (the kernel's monotonic clock, µs): the wrong
 * length or offset and a second writer, each with its own early return, and every other path at the one label `out`, refusals
 * and "equal, nothing to write" included. Two returns leave the line alone, because nothing was judged: a fault copying the
 * caller's 256 bytes (EFAULT: the module never saw a target) and, before this function, a caller that cannot be placed on the
 * GPON CPU (sfp_chip_a0_write_island). */
/*@ #FAITHFUL-DEVIATION(sfp_i2c chip write): CONTRACT §7 C */
static __attribute__((__noipa__)) ssize_t sfp_chip_write(const char __user *ubuf, size_t len, loff_t *ppos)
{
	const struct hp_result *cen = &sfp_hp_res;
	struct hp_w_result *res = &sfp_cw_res;
	const char *reason = "-";
	unsigned char allow[32];
	bool paused = false, ran = false;
	int state = SFP_CW_REFUSED, code;
	ssize_t ret;
	u32 was = 0;

	if (len != sizeof(sfp_cw_target) || *ppos != 0) {
		sfp_cw_record(SFP_CW_REFUSED, "target", NULL);
		return -EINVAL;
	}
	if (!mutex_trylock(&sfp_cw_lock)) {
		sfp_cw_record(SFP_CW_REFUSED, "in_progress", NULL);
		return -EBUSY;
	}
	if (copy_from_user(sfp_cw_target, ubuf, sizeof(sfp_cw_target))) {
		mutex_unlock(&sfp_cw_lock);
		return -EFAULT;
	}
	/* the census: a chip at 0x50 whose bytes were read and hold a module's data, and nothing at 0x51 */
	if (!cen->ran || cen->nodrive || cen->verdict[0] != HP_OCCUPIED || !cen->a0_read || !sfp_ct_copy_valid(cen->a0)) {
		reason = "no_chip";
		ret = -ENODEV;
		goto out;
	}
	if (cen->verdict[1] != HP_FREE) {
		reason = "second_device";
		ret = -ENXIO;
		goto out;
	}
	switch (sfp_ct_admit(cen->a0, sfp_cw_target, allow)) {
	case SFP_CT_SAME:
		state = SFP_CW_OK;
		ret = len;
		goto out;
	case SFP_CT_FIELDS:
	case SFP_CT_TEST255:
	case SFP_CT_REPAIR:		/*@ #FAITHFUL-DEVIATION(sfp_i2c chip write): CONTRACT §7 A, a write cut part-way is repaired */
		break;
	default:
		reason = "target";
		ret = -EINVAL;
		goto out;
	}

	mutex_lock(&io_buf_lock);	/* no ioctl (the doorbell, a bank's address) and no early answer start meanwhile */
	ret = -EBUSY;
	if (sfpe_state == SFPE_ST_SERVING || !sfp_cw_a0_off()) {
		reason = "engine";
		goto out_io;
	}
	if (sfp_cw_unlocked()) {
		reason = "router_unlocked";
		goto out_io;
	}
	was = i2c_slave_dev->processing_enable;
	if (tc_running) {
		paused = true;
		if (sfp_cw_pause()) {
			reason = "engine";
			goto out_resume;
		}
		/* paused: neither can change now — looked at again */
		if (!sfp_cw_a0_off()) {
			reason = "engine";
			goto out_resume;
		}
		if (sfp_cw_unlocked()) {
			reason = "router_unlocked";
			goto out_resume;
		}
	}
	/* write protection on, and the pad follows the pin: high reads high (the routine checks low before each page) */
	gpio_set_value(SFP_I2C_GPIO_UNLOCK, 1);
	udelay(HP_HALF_US);
	if (!sfp_hp_pad(SFP_I2C_GPIO_UNLOCK)) {
		reason = "wp_control";
		ret = -EIO;
		goto out_resume;
	}

	sfp_hp_drives = 0;
	sfp_cw_late = false;
	sfp_cw_t0 = HP_NOW(NULL);
	code = hp_chip_write(NULL, cen->a0, sfp_cw_target, allow, res);
	ran = true;
	if (code == HP_W_OK || code == HP_W_SAME) {
		state = SFP_CW_OK;
		ret = len;
	} else {
		state = sfp_hp_drives ? SFP_CW_FAILED : SFP_CW_REFUSED;
		ret = sfp_cw_errno(code, &reason);
	}
out_resume:
	gpio_set_value(SFP_I2C_GPIO_UNLOCK, 1);		/* protection on, whatever happened (the routine raised it already) */
	if (paused)
		i2c_slave_dev->processing_enable = was;	/* the doorbell as it was */
out_io:
	mutex_unlock(&io_buf_lock);
out:
	sfp_cw_record(state, reason, ran ? res : NULL);
	mutex_unlock(&sfp_cw_lock);
	return ret;
}

/* the island: like every system-call entry of the GPON drivers, the writer runs on GPON_ISLAND_CPU from here on */
static ssize_t sfp_chip_a0_write_island(struct file *file, const char __user *ubuf, size_t len, loff_t *ppos)
{
	int r = gpon_island_enter("sfp_i2c chip write");

	(void)file;
	return r ? r : sfp_chip_write(ubuf, len, ppos);
}

static void sfp_cw_stats_show(struct seq_file *m)
{
	seq_printf(m, "chip_wp: %s\n", !sfp_hp_gpio1 ? "unknown" : sfp_hp_pad(SFP_I2C_GPIO_UNLOCK) ? "on" : "off");
	mutex_lock(&sfp_cw_data);
	seq_printf(m, "chip_write: %s %s pages %u polls %u retries %u lost %u away %u at_us %llu\n",
		   sfp_cw_states[sfp_cw_last.state], sfp_cw_last.reason, sfp_cw_last.pages, sfp_cw_last.polls,
		   sfp_cw_last.retries, sfp_cw_last.lost, sfp_cw_last.away, sfp_cw_last.at_us);
	mutex_unlock(&sfp_cw_data);
}

/*@ ================================================================================================
 * SECTION 6 — module init and exit.
 *
 * ⚠ SEVERAL STEPS BELOW LOOK LIKE BUGS AND ARE REPRODUCED DELIBERATELY. Each is measured in the
 *   oracle's .init.text/.exit.text; "fixing" one silently diverges the port:
 *     · the region memset is the FIRST substantive act, before the table check;
 *     · GPIO 34 is requested and configured, and STOCK never frees it — its number is never even
 *       stored where cleanup could find it. ⭐ OURS DOES FREE IT, in sfp_i2c_exit — the one step of
 *       this section we do NOT reproduce (#FAITHFUL-FIX(sfp_i2c gpio34 free), DEVIATIONS §C, 2026-09-23);
 *     · GPIO 34's request LABEL is the literal string "gpio34 request failed\n" — a vendor
 *       copy-paste slip, reproduced verbatim;
 *     · gpio_direction_output(34, 1)'s return value is not checked;
 *     · if the GPIO 34 request fails, GPIOs 39/40 are NOT freed on that path, though other paths
 *       do free them;
 *     · NO engine failure makes init return nonzero (7.5.1's four VPE/firmware failures did not either:
 *       the module loads, the ioctls and /dev nodes work, the host is answered by nothing).
 * ============================================================================================== */

static __attribute__((__noipa__)) int __init sfp_i2c_init(void)
{
	u32 load_addr;
	unsigned int i;
	int ret;

	/*@ 🔴 THE BANNER IS BACK, AND ITS DELETION IS THE MOST INSTRUCTIVE MISTAKE IN THIS MODULE.
	 * It was removed 2026-08-19 on the grounds that "the ORACLE HAS NO SUCH STRING — its whole
	 * message set is five format strings and that is not one of them", backed by a bench count of
	 * `[sfp_i2c]` lines (stock 1, ours 3). Both halves were wrong, and W36 found it 2026-08-20:
	 *   · the oracle's $LC0 IS this string, printed as init's FIRST act, BEFORE the memset;
	 *   · it is in stock's own dmesg (stock_dmesg_baseline.txt:38);
	 *   · it carries NO `[%s]` and NO argument — so a probe that counts `[sfp_i2c]`-prefixed lines
	 *     is STRUCTURALLY BLIND to it. The measurement that justified the deletion could not see
	 *     the evidence that refutes it.
	 * ⭐ That is a sharper failure than METHOD 4's "a probe that did not run": this probe RAN, and
	 *    its selector excluded the answer. Verified three ways before restoring (stock dmesg, the
	 *    oracle .ko, and absence from ours). ⛔ Do not delete it again on a line-count argument. */
	printk(KERN_INFO "GPON SFP I2C Slave Driver, Version 2.2.1 "
			 "(c) Copyright 2015, Lantiq Beteiligungs-GmbH & Co. KG\n");
	/*@ #FAITHFUL-DEVIATION(driver build tag) (DEVIATIONS §B, user 2026-10-07): which Peter-Pon build this is — the banner above and
	 * MODULE_VERSION stay 2.2.1; a boot log could not tell ours from stock2's without this line. */
	printk(KERN_INFO "Peter-Pon driver " PP_DRIVER_REV " (a port of the 2.2.1 driver above)\n");

	i2c_slave_dev = (volatile struct sfp_i2c_region *)SFP_I2C_SLAVE_BASE;
	memset((void *)i2c_slave_dev, 0, SFP_I2C_REGION_SIZE);
	/*@ The region is now all-zero. That is the whole story, and the note that used to sit here was
	 * WRONG in a way that mattered:
	 *
	 * 🔴 IT CLAIMED "instance->state is 0 and NOT 0x53 — so every ioctl would be rejected with -5
	 *    until something writes the magic", and hypothesised a VPE1 ready-handshake. REFUTED
	 *    2026-08-19 (W14). The 0x53 test in sfp_i2c_eeprom_ioctl is on **_IOC_TYPE(cmd)** — the
	 *    command word — not on this byte. The oracle does `lbu $4,0x3c1($3)` at +0x24 and then
	 *    DESTROYS $4 at +0x2c with `ext $4,$5,0x8,0x8` before the `bne` at +0x60, so the load is
	 *    dead and instance+0x3C1 gates nothing. Nobody needs to write it and no handshake is
	 *    implied. An all-zero region is fully functional, which the r185 bench run confirms: all
	 *    fourteen verbs are reachable with the region left at zero.
	 * ⇒ Nothing is owed here. Do not add a seed, and do not re-file the handshake question. */

	/*@ W36 D3: EVERY nonzero return in the oracle's .init.text is a PROPAGATED value — the section
	 * contains NO `addiu $2,$zero,-N` anywhere. We used to substitute our own constants here
	 * (-EINVAL / -EBUSY x3), which is `insmod`-observable. Reproduced 2026-08-20:
	 *   · the table check's own -1 is returned verbatim (W35 reached the same -1 from the
	 *     checker's end, independently — two agents, two methods, one answer);
	 *   · each gpio_request failure returns THE CALLEE's errno. */
	/*@ #FAITHFUL-PORT(473 sfp_i2c init prints) — 2026-09-27 (W613 §C S28, oracle .init.text re-read):
	 * every failure path from here to the class below is now the oracle's, print for print and
	 * step for step. Oracle literals (.rodata.str1.4, all KERN_ERR "\0013", arg "sfp_i2c" = $LC2):
	 *   +0x100 "[%s] error in ioctl table found!\n"        @0x74-0x88 (table check failed)
	 *   +0x294 "[%s] I2C pin setup failed!\n"              @0x3e8-0x3fc (ALL THREE gpio_request fails)
	 *   +0x15c "[%s] unable to allocate char dev region\n" @0x128-0x13c
	 *   +0x188 "[%s] Error creating sfp-i2c class!\n"      @0x198-0x1a4
	 * What changed (each was a DIVERGENT-LOW row of W613 §C, visible in dmesg only when a load fails —
	 * e.g. a second insmod on stock, where GPIO 34 is still claimed):
	 *   · the SDA request's failure was SILENT here and prints the pin-setup line in the oracle
	 *     (@0xb0 `bnez` -> 0x3e8, the same printer as SCL and 34);
	 *   · our pin-setup text had no trailing "\n" (the oracle's has one);
	 *   · our chrdev/class texts were our own ("alloc_chrdev_region failed" / "class_create failed");
	 *   · the table-check failure returned without the caller's "error in ioctl table found!" line;
	 *   · gpio_sda/gpio_scl are stored in the region BEFORE the requests, which pass the stored
	 *     numbers (@0x8c-0xa4 `sw 0x27,0x7a0` / `sw 0x28,0x7a4` / `lw $4,0x7a0`), and every unwind
	 *     frees from the region fields (@0x3d0/@0x3d8);
	 *   · the SCL failure frees SDA BEFORE printing (@0xd0-0xdc: gpio_free, then `j 0x3ec`);
	 *   · every failure return clears the region pointer (`sw $zero` @0x88, @0x3e4, @0x3fc) — the
	 *     oracle's epilogue store; nothing can read it after a failed init (the module is gone), so it
	 *     is kept for fidelity, not for effect.
	 * Return values are unchanged: always the callee's (W36 D3). */
	ret = sfp_i2c_ioctl_table_check(sfp_i2c_eeprom_function_table,
					SFP_I2C_TABLE_ENTRIES);
	if (ret != 0) {
		pr_err("[%s] error in ioctl table found!\n", SFP_I2C_NAME);
		i2c_slave_dev = NULL;
		return ret;
	}

	i2c_slave_dev->gpio_sda = SFP_I2C_GPIO_SDA;
	i2c_slave_dev->gpio_scl = SFP_I2C_GPIO_SCL;

	ret = gpio_request(i2c_slave_dev->gpio_sda, "sfp_i2c:sda");
	if (ret)
		goto err_pin;
	ret = gpio_request(i2c_slave_dev->gpio_scl, "sfp_i2c:scl");
	if (ret) {
		gpio_free(i2c_slave_dev->gpio_sda);
		goto err_pin;
	}
	/* ⚠ The label really is an error sentence in the oracle. Reproduced, not tidied. */
	ret = gpio_request(SFP_I2C_GPIO_UNLOCK, "gpio34 request failed\n");
	if (ret) {
		/*@ #FAITHFUL-FIX(sfp_i2c gpio34 unwind) — stock jumps straight to the error printer on this path
		 * (@0xf4 `bnez` -> 0x3e8), skipping the two gpio_free calls its other paths perform: SDA and SCL stay
		 * claimed and a reload answers -EBUSY. Ours frees them (W1448 part DRV F-SFP01.2; DEVIATIONS §C) */
		gpio_free(i2c_slave_dev->gpio_scl);
		gpio_free(i2c_slave_dev->gpio_sda);
		goto err_pin;   /*@ W36 D3: the callee's errno, not a hard -EBUSY */
	}
	/* Return value deliberately unchecked, as in stock. */
	gpio_direction_output(SFP_I2C_GPIO_UNLOCK, 1);

	ret = alloc_chrdev_region(&i2c_devt, 0, SFP_I2C_INSTANCES, SFP_I2C_NAME);
	if (ret) {
		pr_err("[%s] unable to allocate char dev region\n", SFP_I2C_NAME);
		goto err_gpio;
	}

	cdev_init(&i2c_cdev, &i2c_fops);
	ret = cdev_add(&i2c_cdev, i2c_devt, SFP_I2C_INSTANCES);
	if (ret)
		goto err_chrdev;        /*@ no print on this path in the oracle (@0x164 -> 0x3c0) */

	/* ⚠ 6.12 class_create() takes ONE argument; the oracle's __class_create(owner, name) form does
	 * not compile. */
	sfp_i2c_class = class_create(SFP_I2C_NAME);
	if (IS_ERR(sfp_i2c_class)) {
		pr_err("[%s] Error creating sfp-i2c class!\n", SFP_I2C_NAME);
		cdev_del(&i2c_cdev);
		/*@ W36 D2, 2026-08-20: the brief's claim that stock "unwinds and still returns 0" here is
		 * REFUTED. The oracle's +0x1b0 loads $16 from .bss.sfp_i2c_class, which +0x18c has just
		 * filled with the ERR_PTR, and that path never reaches the `move $16,$zero` at +0x3a4 —
		 * so it returns PTR_ERR(class). Its `j 0x3c4` at +0x1b4 ALSO passes through
		 * unregister_chrdev_region (a0 set in the j's delay slot). */
		ret = PTR_ERR(sfp_i2c_class);
		goto err_chrdev;
	}

	for (i = 0; i < SFP_I2C_INSTANCES; i++)
		sfp_i2c_dev[i] = device_create(sfp_i2c_class, NULL,
					       MKDEV(MAJOR(i2c_devt), i), NULL,
					       "sfp_eeprom%u", i);

	ltq_sysctl_activate(SFP_I2C_SYSCTL_MODULE, SFP_I2C_SYSCTL_MASK);

	/*@ THE ENGINE — #FAITHFUL-DEVIATION(sfp_i2c one engine) (DEVIATIONS §G, W915) + #FAITHFUL-DEVIATION(sfp_i2c tc engine)
	 * (§G, W706): our engine on TC2 (SECTION 5c), the only one. Where 7.5.1 ran its vendor path here (W36 D1, W18, W22: the
	 * load address, request_firmware("sfp_i2c_vpe.bin"), "vpe code <…> loaded!", the 0xC0DAFEED fixups, the three CP0
	 * read-modify-writes, vpe1_sw_start), ours loads and starts sfp_i2c_tc.bin.
	 * Kept from the oracle: the load address comes from vpe1_get_load_addr() (the vpe1_load_addr= bootarg), and a zero prints
	 * the oracle's own line; no failure here makes init return nonzero (the oracle's four did not either).
	 * Changed: a zero address no longer goes on to start anything — 7.5.1 ran its CP0 triple and vpe1_sw_start(0) anyway
	 * (W36 D1); there is nothing to start without an image at a known address, so it says so and stops. */
	/*@ #FAITHFUL-DEVIATION(sfp_i2c host census) (W1291, SECTION 5d): the router's bus asked before anything of ours can
	 * answer on it; userland sets each bank from the result (serve / OFF / LISTEN) */
	sfp_hp_run();

	tc_smp = num_possible_cpus() > 1;
	tc_vpe = SFP_TC_VPE;
	load_addr = vpe1_get_load_addr(0);
	if (!load_addr) {
		pr_err("[%s] Error: no memory address for vpe!\n", SFP_I2C_NAME);	/* the oracle's line */
	} else if (!sfp_tc_load(load_addr) && !sfp_tc_hw(true)) {
		sfp_tc_start(load_addr);
		if (!tc_running)
			sfp_tc_hw(false);
	}
	if (!tc_running)
		pr_err("[%s] engine <%s> did not start: the EEPROM is NOT emulated\n", SFP_I2C_NAME, SFP_TC_FW_NAME);
	/*@ #FAITHFUL-DEVIATION(sfp_i2c early serve) (SECTION 5e): the stored snapshot, read and served by a work item */
	sfp_early_start();

	/*@ #FAITHFUL-DEVIATION(sfp_i2c stats view) (B37, W652): ours only, after the engine's start (or its failure: the view
	 * then reads "state: not present"); its own failure prints one line and leaves init's result alone. */
	sfp_i2c_stats_create();

	return 0;

	/*@ The oracle's shared unwind tail (.init.text 0x3c0-0x3fc), reached by `j` from each failure
	 * above. Order as the oracle: unregister_chrdev_region @0x3c4, gpio_free(scl) @0x3d0,
	 * gpio_free(sda) @0x3d8, region pointer cleared @0x3e4; the pin printer @0x3e8-0x3fc. */
err_chrdev:
	unregister_chrdev_region(i2c_devt, SFP_I2C_INSTANCES);
err_gpio:
	gpio_free(i2c_slave_dev->gpio_scl);
	gpio_free(i2c_slave_dev->gpio_sda);
	i2c_slave_dev = NULL;
	return ret;
err_pin:
	pr_err("[%s] I2C pin setup failed!\n", SFP_I2C_NAME);
	i2c_slave_dev = NULL;
	return ret;
}

static __attribute__((__noipa__)) void __exit sfp_i2c_exit(void)
{
	unsigned int i;

	/*@ #FAITHFUL-DEVIATION(sfp_i2c stats view) (B37, W652): the view goes first, before anything it
	 * reads is stopped; removing a missing entry is a no-op. */
	remove_proc_subtree("driver/sfp_i2c", NULL);
	if (sfp_hp_gpio1)	/*@ #FAITHFUL-DEVIATION(sfp_i2c chip write): the census's map, kept for the chip write */
		iounmap(sfp_hp_gpio1);
	sfp_hp_gpio1 = NULL;
	if (sfpe_queued)
		cancel_work_sync(&sfpe_work);	/*@ #FAITHFUL-DEVIATION(sfp_i2c early serve): before the engine and the region go */

	sfp_tc_stop();		/*@ #FAITHFUL-DEVIATION(sfp_i2c one engine): the engine's stop, where 7.5.1 called vpe1_sw_stop(0);
				 * a no-op when it never started */
	/*@ SFP-TC-SHARE (W1307 F-A5, DEVIATIONS §G): TC2 halted mid-transaction may leave SDA driven low (its ACK, a 0 bit) — the
	 * router's bus held low until the next insmod's census, for good if that insmod fails. Both pins released before they are
	 * freed (gpio_free leaves a direction as it is). 7.5.1 frees them as they are. */
	gpio_direction_input(i2c_slave_dev->gpio_sda);
	gpio_direction_input(i2c_slave_dev->gpio_scl);
	ltq_sysctl_deactivate(SFP_I2C_SYSCTL_MODULE, SFP_I2C_SYSCTL_MASK);

	for (i = 0; i < SFP_I2C_INSTANCES; i++)
		device_destroy(sfp_i2c_class, MKDEV(MAJOR(i2c_devt), i));

	class_destroy(sfp_i2c_class);
	cdev_del(&i2c_cdev);
	unregister_chrdev_region(i2c_devt, SFP_I2C_INSTANCES);

	/* Stock frees these two by reading their numbers back out of the shared region. */
	gpio_free(i2c_slave_dev->gpio_scl);
	gpio_free(i2c_slave_dev->gpio_sda);
	/*@ #FAITHFUL-FIX(sfp_i2c gpio34 free), DEVIATIONS §C (user, 2026-09-23). Stock never frees GPIO 34
	 * (its number is stored nowhere cleanup can see), so a second insmod fails at gpio_request(34) with
	 * "[sfp_i2c] I2C pin setup failed!" — and init's error path for 34 keeps 39/40 as well, so all three
	 * stay claimed until reset (measured on the spare, r543). Stock's userland never unloads this module,
	 * so only a reload sees the difference; while loaded, behaviour is unchanged. Freed AFTER the two
	 * frees above and BEFORE the region-pointer clear below, so the oracle's own order is untouched. */
	gpio_free(SFP_I2C_GPIO_UNLOCK);

	/*@ W36, 2026-08-20: the oracle's `.exit.text+0xa0` clears the region pointer, and this ONE
	 * missing store was the entire −4 B exit-size delta at the time. Our exit is now larger than the
	 * oracle's by exactly two calls: gpio_free(34) above (2026-09-23) and remove_proc_subtree at the
	 * top (B37, 2026-10-03), and by nothing else. Note the
	 * clear must come AFTER the gpio_free calls, two of which read their pin numbers back out of
	 * the region. */
	i2c_slave_dev = NULL;
}

/*@ #FAITHFUL-DEVIATION(gpon cpu0 island): init and exit run on GPON_ISLAND_CPU (the engine's VPE is chosen there, its pin
 * IRQ is requested there) — CPU0's kworker unless the loader already lives there. UP: the plain calls. */
static long __init sfp_i2c_init_on_island(void *arg)
{
	return sfp_i2c_init();
}

static int __init sfp_i2c_init_island(void)
{
	return (int)gpon_island_call(sfp_i2c_init_on_island, NULL, "mod_sfp_i2c init");
}

static long __exit sfp_i2c_exit_on_island(void *arg)
{
	sfp_i2c_exit();
	return 0;
}

static void __exit sfp_i2c_exit_island(void)
{
	gpon_island_call(sfp_i2c_exit_on_island, NULL, "mod_sfp_i2c exit");
}

module_init(sfp_i2c_init_island);
module_exit(sfp_i2c_exit_island);

MODULE_DESCRIPTION("Lantiq FALC ON SFP EEPROM emulation (I2C slave)");
MODULE_AUTHOR("Peter Pon project");
MODULE_LICENSE("Dual BSD/GPL");   /* the oracle's .modinfo says exactly `license=Dual BSD/GPL` */
MODULE_VERSION("2.2.1");
MODULE_INFO(peterpon, PP_DRIVER_REV);	/*@ #FAITHFUL-DEVIATION(driver build tag) */
MODULE_FIRMWARE(SFP_TC_FW_NAME);
