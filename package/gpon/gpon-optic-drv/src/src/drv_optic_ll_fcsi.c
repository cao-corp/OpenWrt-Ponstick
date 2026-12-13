/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/

/** \file
   Device Driver, FCSI Interface - Implementation
*/

/** \addtogroup MAPI_REFERENCE_GOI_INTERNAL Optical Interface API Reference - Internal
   @{
*/

/** \defgroup OPTIC_FCSI_INTERNAL FCSI Register Interface - Internal
   @{
*/
#include "drv_optic_api.h"
#include "drv_optic_ll_fcsi.h"
#include "drv_optic_calc.h"
#include "drv_optic_register.h"
#include "drv_optic_common.h"
#include "drv_optic_reg_fcsic.h"
#ifdef CONFIG_WITH_FALCON_A2X
	#include "drv_optic_ll_tx.h"
#endif

static enum optic_errorcode optic_ll_fcsi_mode_set(
		const struct fcsi_addr_val *fcsi_init,
		uint16_t fcsi_len) {

	uint8_t i;

	for (i=0; i<fcsi_len; i++) {
		if (optic_ll_fcsi_write ( fcsi_init[i].addr, fcsi_init[i].val ) !=
		    OPTIC_STATUS_OK)
			return OPTIC_STATUS_INIT_FAIL;
		/*@ #FAITHFUL-999zzzzzzzzzzh0 (W329 O1-§7): the oracle's table walker @0x13eec lets the analog macro
		   settle 1 ms after EVERY successful write -- `addiu $4,$zero,0x3e8` @0x13f20 in the
		   bnez's delay slot, `jal optic_udelay` @0x13f24 -- including the last entry; the error
		   arm @0x13f48 leaves before it. Ours slammed all 22/23 TXBOSA/TXOMU/BFD/CBIAS/VDLL
		   entries back to back. Process context (optic_ctrl_reset), 22-23 ms total, as stock. */
		optic_udelay(1000);
	}

	return OPTIC_STATUS_OK;
}

/**
	Initialize the FCSI registers.

	This function writes meaningful values to the FCSI registers, because
	the hardware reset leaves all registers at 0x0000.
	The order of accesses must not be changed, otherwise the device
	might be damaged!

	\param p_ctrl - control context

	\return
	- OPTIC_STATUS_OK - success,
	- FCSIC_INIT_FAIL - initialization failed
*/
/*@ #FAITHFUL-999zzzzfe -- THE FCSI BUS WAS UNSERIALISED IN OUR TREE.
   7.5.1's optic_ll_fcsi_read (@0x13cd0) and optic_ll_fcsi_write (@0x13da4) each take a spinlock
   on a named global `optic_reg_lock' (R_MIPS_HI16/LO16 @0x13cd8/0x13ce8); ours took nothing.
   ⚠ IT WAS A TOTAL ABSENCE, NOT FINER GRANULARITY -- the obvious alternative was checked and
   rejected: `optic_reg_lock' did not exist anywhere in our tree, our optic_register_read/write
   take no lock, AND NEITHER DOES THE ORACLE'S (re_callees on the oracle's optic_register_read:
   zero spinlock calls). So 7.5.1 serialises at the FCSI-TRANSACTION level and we serialised
   nowhere. FCSI is the laser/analog control bus and a transaction is a multi-register handshake
   (poll STAT, write CMD, write DATA, poll STAT, read DATA) reachable from the measurement
   thread, the ioctl handlers and the ISR path, so two concurrent transactions interleave.
   SCOPE: all SEVEN optic_reg_lock relocations lie in 0x13cd8..0x13eb4, i.e. inside exactly these
   two functions -- so despite the generic name it is FCSI-local, and a file static is right.
   (The oracle's four optic_fifo_* callers of optic_spinlock_get use a different, per-fifo lock,
   which is what our p_fifo->lock already matches.)
   STATIC INIT, because the oracle does the same: it never calls a spinlock-init on this object --
   there is no such relocation among the seven -- so it relies on static initialisation. Doing it
   in optic_ll_fcsi_init() would RE-INITIALISE it on every mode change (optic_ctrl_reset calls it once per
   mode change since 999zzzzzzzzzzj1, as 7.5.1 does; the NOMODE call it used to make first is gone).
   ⚠ Under __KERNEL__ optic_lock IS spinlock_t and optic_spinlock_get is spin_lock_irqsave
   (drv_optic_linux.c), so this is a real IRQ-safe, NON-RECURSIVE spinlock -- which is exactly
   why the release ordering in optic_ll_fcsi_write below is load-bearing. */
#ifdef __KERNEL__
static DEFINE_SPINLOCK(fcsi_reg_lock);
#else
static optic_lock fcsi_reg_lock;
#endif

enum optic_errorcode optic_ll_fcsi_init ( const enum optic_manage_mode mode )
{
	/* !!! changing this setting/order can cause hardware damage !!! */

	/*@ #FAITHFUL-PORT(473 fcsi init tables) — 999zzzzzzzzzzl93, W608 §0x13f64 / W615 §0x13eec.
	   7.5.1 @0x13f64 is an unconditional three-way switch over THESE three tables (byte-identical to
	   .rodata+0x1968 / +0x18b8 / +0x1800, 22/22/23 entries) and -0xfa1 for any other mode; it has NO
	   chip-version test, although optic_ll_status_chip_get (@0x149bc) accepts A11/A12 as well as
	   A21/A22 — so 7.5.1 programs these tables on every die. Ours kept 4.5.0's A1x tables (chosen when
	   chip_version <= A12), wrote nothing at all for A13..A20, and had a fourth, OPTIC_BOSA_2 table that
	   7.5.1 does not contain (mode 3 is -0xfa1 there; optic_mode_set admits only 1..2 anyway). */
	static const struct fcsi_addr_val fcsi_init_nomode_751[] =
	{
		/* TXBOSA */
		{ FCSI_TXBOSA_DDC0, OPTIC_FCSI_TXBOSA_DDC0_RESET_A21 },
		{ FCSI_TXBOSA_DDC1, OPTIC_FCSI_TXBOSA_DDC1_RESET_A21 },
		{ FCSI_TXBOSA_BDC0, OPTIC_FCSI_TXBOSA_BDC0_RESET_A21 },
		{ FCSI_TXBOSA_BDC1, OPTIC_FCSI_TXBOSA_BDC1_RESET_A21 },
		{ FCSI_TXBOSA_CTRL, OPTIC_FCSI_TXBOSA_CTRL_RESET_A21 },
		{ FCSI_TXBOSA_CC, OPTIC_FCSI_TXBOSA_CC_RESET_A21 },
		{ FCSI_TXBOSA_PH, OPTIC_FCSI_TXBOSA_PH_RESET_A21 },
		{ FCSI_TXBOSA_PDS, OPTIC_FCSI_TXBOSA_PDS_RESET_A21 },
		/* activate TXBOSA -
		 * GPONSW-1035 activation will be done at the end of init */
		/*{ FCSI_TXBOSA_DDC1, OPTIC_FCSI_TXBOSA_DDC1_RESET_A21 |
				    TXBOSA_DDC1_ENPD},
		{ FCSI_TXBOSA_BDC1, OPTIC_FCSI_TXBOSA_BDC1_RESET_A21 |
				    TXBOSA_BDC1_ENPD},*/
		/* TXOMU */
		{ FCSI_TXOMU_TXEC, OPTIC_FCSI_TXOMU_TXEC_RESET },
		{ FCSI_TXOMU_TXDC, OPTIC_FCSI_TXOMU_TXDC_RESET },
		{ FCSI_TXOMU_CTRL, OPTIC_FCSI_TXOMU_CTRL_RESET },
		/* RXBOSA */
		{ FCSI_RXBOSA_CTRL, OPTIC_FCSI_RXBOSA_CTRL_RESET },
		/* RXOMU */
		{ FCSI_RXOMU_CTRL, OPTIC_FCSI_RXOMU_CTRL_RESET },
		/* MM */
		{ FCSI_MM_CTRL, OPTIC_FCSI_MM_CTRL_RESET },
		/* VDAC */
		{ FCSI_VDAC_CTRL, OPTIC_FCSI_VDAC_CTRL_RESET },
		/* BFD */
		{ FCSI_BFD_GVS, OPTIC_FCSI_BFD_GVS_RESET },
		{ FCSI_BFD_CTRL0, OPTIC_FCSI_BFD_CTRL0_RESET },
		{ FCSI_BFD_CTRL1, OPTIC_FCSI_BFD_CTRL1_RESET },
		/* PI */
		{ FCSI_PI_CTRL, OPTIC_FCSI_PI_CTRL_RESET },
		/* CBIAS */
		{ FCSI_CBIAS_CTRL0, OPTIC_FCSI_CBIAS_CTRL0_RESET },
		{ FCSI_CBIAS_CTRL1, OPTIC_FCSI_CBIAS_CTRL1_RESET },
		/* VDLL */
		{ FCSI_VDLL_CTRL, OPTIC_FCSI_VDLL_CTRL_RESET }
	};

	static const struct fcsi_addr_val fcsi_init_omu_751[] =
	{
		/* TXBOSA */
		{ FCSI_TXBOSA_DDC0, OPTIC_FCSI_TXBOSA_DDC0_RESET_OMU_A21 },
		{ FCSI_TXBOSA_DDC1, OPTIC_FCSI_TXBOSA_DDC1_RESET_OMU_A21 },
		{ FCSI_TXBOSA_BDC0, OPTIC_FCSI_TXBOSA_BDC0_RESET_OMU_A21 },
		{ FCSI_TXBOSA_BDC1, OPTIC_FCSI_TXBOSA_BDC1_RESET_OMU_A21 },
		{ FCSI_TXBOSA_CTRL, OPTIC_FCSI_TXBOSA_CTRL_RESET_OMU_A21 },
		{ FCSI_TXBOSA_CC, OPTIC_FCSI_TXBOSA_CC_RESET_OMU_A21 },
		{ FCSI_TXBOSA_PH, OPTIC_FCSI_TXBOSA_PH_RESET_OMU_A21 },
		{ FCSI_TXBOSA_PDS, OPTIC_FCSI_TXBOSA_PDS_RESET_OMU_A21 },
		/* TXOMU */
		{ FCSI_TXOMU_TXEC, OPTIC_FCSI_TXOMU_TXEC_RESET_OMU },
		{ FCSI_TXOMU_TXDC, OPTIC_FCSI_TXOMU_TXDC_RESET_OMU },
		{ FCSI_TXOMU_CTRL, OPTIC_FCSI_TXOMU_CTRL_RESET_OMU },
		/* RXBOSA */
		{ FCSI_RXBOSA_CTRL, OPTIC_FCSI_RXBOSA_CTRL_RESET_OMU },
		/* RXOMU */
		{ FCSI_RXOMU_CTRL, OPTIC_FCSI_RXOMU_CTRL_RESET_OMU },
		/* MM */
		{ FCSI_MM_CTRL, OPTIC_FCSI_MM_CTRL_RESET_OMU },
		/* VDAC */
		{ FCSI_VDAC_CTRL, OPTIC_FCSI_VDAC_CTRL_RESET_OMU },
		/* BFD */
		{ FCSI_BFD_GVS, OPTIC_FCSI_BFD_GVS_RESET_OMU },
		{ FCSI_BFD_CTRL0, OPTIC_FCSI_BFD_CTRL0_RESET_OMU },
		{ FCSI_BFD_CTRL1, OPTIC_FCSI_BFD_CTRL1_RESET_OMU },
		/* PI */
		{ FCSI_PI_CTRL, OPTIC_FCSI_PI_CTRL_RESET_OMU },
		/* CBIAS */
		{ FCSI_CBIAS_CTRL0, OPTIC_FCSI_CBIAS_CTRL0_RESET_OMU },
		{ FCSI_CBIAS_CTRL1, OPTIC_FCSI_CBIAS_CTRL1_RESET_OMU },
		/* VDLL */
		{ FCSI_VDLL_CTRL, OPTIC_FCSI_VDLL_CTRL_RESET_OMU }
	};

	static const struct fcsi_addr_val fcsi_init_bosa_751[] =
	{
		/* TXBOSA */
		{ FCSI_TXBOSA_DDC0, OPTIC_FCSI_TXBOSA_DDC0_RESET_BOSA_A21 },
		{ FCSI_TXBOSA_DDC1, OPTIC_FCSI_TXBOSA_DDC1_RESET_BOSA_A21 },
		{ FCSI_TXBOSA_BDC0, OPTIC_FCSI_TXBOSA_BDC0_RESET_BOSA_A21 },
		{ FCSI_TXBOSA_BDC1, OPTIC_FCSI_TXBOSA_BDC1_RESET_BOSA_A21 },
		{ FCSI_TXBOSA_CTRL, OPTIC_FCSI_TXBOSA_CTRL_RESET_BOSA_A21 },
		{ FCSI_TXBOSA_CC, OPTIC_FCSI_TXBOSA_CC_RESET_BOSA_A21 },
		{ FCSI_TXBOSA_PH, OPTIC_FCSI_TXBOSA_PH_RESET_BOSA_A21 },
		{ FCSI_TXBOSA_PDS, OPTIC_FCSI_TXBOSA_PDS_RESET_BOSA_A21 },
		/* activate TXBOSA */
		{ FCSI_TXBOSA_CTRL, OPTIC_FCSI_TXBOSA_CTRL_RESET_BOSA_A21 |
		                    TXBOSA_CTRL_FFR },
		/* GPONSW-1035 activation will be done at the end of init */
		/*{ FCSI_TXBOSA_DDC1, OPTIC_FCSI_TXBOSA_DDC1_RESET_BOSA_A21 |
		    	    	    TXBOSA_DDC1_ENPD},
		{ FCSI_TXBOSA_BDC1, OPTIC_FCSI_TXBOSA_BDC1_RESET_BOSA_A21 |
				    TXBOSA_BDC1_ENPD},*/
		/* TXOMU */
		{ FCSI_TXOMU_TXEC, OPTIC_FCSI_TXOMU_TXEC_RESET_BOSA },
		{ FCSI_TXOMU_TXDC, OPTIC_FCSI_TXOMU_TXDC_RESET_BOSA },
		{ FCSI_TXOMU_CTRL, OPTIC_FCSI_TXOMU_CTRL_RESET_BOSA },
		/* RXBOSA */
		{ FCSI_RXBOSA_CTRL, OPTIC_FCSI_RXBOSA_CTRL_RESET_BOSA },
		/* RXOMU */
		{ FCSI_RXOMU_CTRL, OPTIC_FCSI_RXOMU_CTRL_RESET_BOSA },
		/* MM */
		{ FCSI_MM_CTRL, OPTIC_FCSI_MM_CTRL_RESET_BOSA },
		/* VDAC */
		{ FCSI_VDAC_CTRL, OPTIC_FCSI_VDAC_CTRL_RESET_BOSA },
		/* BFD */
		{ FCSI_BFD_GVS, OPTIC_FCSI_BFD_GVS_RESET_BOSA },
		{ FCSI_BFD_CTRL0, OPTIC_FCSI_BFD_CTRL0_RESET_BOSA },
		{ FCSI_BFD_CTRL1, OPTIC_FCSI_BFD_CTRL1_RESET_BOSA },
		/* PI */
		{ FCSI_PI_CTRL, OPTIC_FCSI_PI_CTRL_RESET_BOSA },
		/* CBIAS */
		{ FCSI_CBIAS_CTRL0, OPTIC_FCSI_CBIAS_CTRL0_RESET_BOSA },
		{ FCSI_CBIAS_CTRL1, OPTIC_FCSI_CBIAS_CTRL1_RESET_BOSA },
		/* VDLL */
		{ FCSI_VDLL_CTRL, OPTIC_FCSI_VDLL_CTRL_RESET_BOSA }
	};

	switch (mode) {
	case OPTIC_NOMODE:	/*@ @0x13f8c: .rodata+0x1968, 22 entries */
		return optic_ll_fcsi_mode_set(fcsi_init_nomode_751, ARRAY_SIZE(fcsi_init_nomode_751));
	case OPTIC_OMU:		/*@ @0x13f9c: .rodata+0x18b8, 22 entries */
		return optic_ll_fcsi_mode_set(fcsi_init_omu_751, ARRAY_SIZE(fcsi_init_omu_751));
	case OPTIC_BOSA:	/*@ @0x13fac: .rodata+0x1800, 23 entries */
		return optic_ll_fcsi_mode_set(fcsi_init_bosa_751, ARRAY_SIZE(fcsi_init_bosa_751));
	default:		/*@ @0x13f84-0x13f88 */
		return OPTIC_STATUS_POOR;
	}
}

/*@ 999zzzzo fcsi_bosa_2nd_stage2 — WE HAD ONLY STAGE 1 OF A TWO-STAGE FUNCTION, so the BFD
   control register was never re-programmed after the FCSI table init.
   The oracle takes TWO ARGUMENTS and ours took NONE, which is why the whole second stage had
   nowhere to come from. Decoded independently in port_scoping/a4_specs/W83_FCSI_INIT_BOSA_2ND.md
   (626 lines) — oracle @0x13fe4, 188 B, 47 instructions, `jr $ra` @0x14098.
   ⭐ THE ARGUMENTS, established through the SHARED WIRE ABI rather than guessed. The oracle's
   caller is `optic_bosa_init` @0xf878 (a `jal`, the only relocation naming this function
   file-wide) passing `ctrl+0x704` and `ctrl+0x5fc`, with a1 in the jal's DELAY SLOT @0xf87c.
   Then `mpd_cfg_set` @0xc96c-0xc97c copies `lwl $3,0x54($5)` / `lwr $3,0x57($5)` into
   `sw $3,0x704($16)` — an UNALIGNED 4-byte load, i.e. a member of the __PACKED__ wire struct at
   offset 0x54. Laying `struct optic_mpd_config` out by hand (GAINBANKS 3, POWERLEVELS 3, no
   padding) puts `old_gain_correction` at 0x50 and `old_cal_fcsi_bfd_reg` at 0x54, total 0x64:
     0x00 tia_gain_selector[3] · 0x03 cal_current[3] · 0x06 scalefactor_mod[3]
     0x0c dcal_ref_p0[3] · 0x18 dcal_ref_p1[3] · 0x24 dref_p0[3] · 0x30 dref_p1[3]
     0x3c powersave · 0x40 rogue_interburst · 0x44 rogue_intraburst
     0x48 old_cal_dualloop_reg · 0x4c old_cal_offset_subst
     0x50 old_gain_correction  -> ctrl+0x700
     0x54 old_cal_fcsi_bfd_reg -> ctrl+0x704   <== a0
   ⭐⭐ AND THE NAME IS THE CORROBORATION: `old_cal_fcsi_bfd_reg` is "FCSI BFD register", and the
   only register stage 2 touches is FCSI index 0x12 = FCSI_BFD_CTRL1. The field is named for
   exactly what this stage does. `ctrl+0x5fc` is the manage mode (written by `optic_mode_set`,
   zeroed by `optic_context_init`), which is why the oracle tests a1 against 1 / {0,2}.
   ⛔ THREE ORDERING REQUIREMENTS A TIDIER PORT BREAKS — all DATA from the oracle:
   1. STAGE 1 RUNS BEFORE ANY ARGUMENT VALIDATION. Both the `a0 != 1' early-out (@0x14030) and
      the -4001 rejection (@0x14080) sit AFTER the reg-4 read/RMW. Validating up front would skip
      a hardware action stock performs.
   2. rc1 IS RETURNED ON SUCCESS, not discarded and not converted (@0x14088). The stage-1 write's
      return is NOT checked and does NOT abort (@0x14028); returning 0 unconditionally would hide
      -4101/-4102 from `optic_bosa_init`, which aborts on any non-zero (@0xf880).
   3. A STAGE-2 FAILURE OVERWRITES rc1 WITH -4002 (@0x1407c) — not OR-ed, not chained. Note
      0x1407c serves TWO conditions: the reg-4 read returning -1, and the 0x12 write failing.
   ⚠ a1 == 1 is tested FIRST and a1 ∈ {0,2} SHARE the 0x0200 write; a1 == 3 (OPTIC_BOSA_2) is the
   -4001 path. Treating 2 as an error would be wrong.
   ⚠ NO udelay and NO lock of its own — the oracle's 6 in-span relocations are 4 `jal` + 2 `.text`.
   `optic_ll_fcsi_read`/`_write` each take and release `optic_reg_lock` internally, and `_write`
   RELEASES IT BEFORE ITS OWN READ-BACK VERIFY (@0x13e8c then `jal optic_ll_fcsi_read` @0x13e94),
   so stock is serialised PER TRANSACTION and the group is NOT atomic. ⛔ Do not wrap this
   sequence in one lock scope: that is a deviation, not a faithfulness fix, and it lengthens the
   worst-case hold time (each write can spin 100 polls x 4 retries).
   ⚠ Index 0x04 is a read-modify-write of BIT 0 ONLY (`ori`, so no other bit may be disturbed);
   the 0x12 write is a FULL 16-bit overwrite, not a read-modify-write.
   ⭐ CROSS-CHECK WITH 999zzzzh (r241), which fixed FCSI index 0x12 in the init TABLES from 0x0200
   to the oracle's 0x0300: the two are consistent, not contradictory. The tables set BFD_CTRL1 to
   0x0300 (LDO field = 3) at init, and THIS function lowers it to 0x0200 (LDO = 2) afterwards —
   but only when old_cal_fcsi_bfd_reg is enabled. Our tables having carried 0x0200 looks exactly
   like the post-stage-2 value having been written into the init tables at some point. */
enum optic_errorcode optic_ll_fcsi_init_bosa_2nd (
                                     const enum optic_activation
                                     old_cal_fcsi_bfd_reg,
                                     const enum optic_manage_mode mode )
{
	/* !!! changing this setting/order can cause hardware damage !!! */
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	enum optic_errorcode wret;
	uint32_t data;
	uint16_t payload;

	if (optic_ll_fcsi_read ( FCSI_TXBOSA_CTRL, &data) != OPTIC_STATUS_OK)
		return OPTIC_STATUS_INIT_FAIL;

	if ((data & TXBOSA_CTRL_FFR) != TXBOSA_CTRL_FFR)
		ret = optic_ll_fcsi_write ( FCSI_TXBOSA_CTRL,
		                                  data | TXBOSA_CTRL_FFR );

	/* stage 2 — gated on a0, and only AFTER stage 1 has touched the hardware */
	if (old_cal_fcsi_bfd_reg != OPTIC_ENABLE)
		return ret;

	switch (mode) {
	case OPTIC_OMU:
		payload = 0x0000;
		break;
	case OPTIC_NOMODE:
	case OPTIC_BOSA:
		payload = 0x0200;
		break;
	default:
		return OPTIC_STATUS_POOR;
	}

	wret = optic_ll_fcsi_write ( FCSI_BFD_CTRL1, payload );
	if (wret != OPTIC_STATUS_OK)
		return OPTIC_STATUS_INIT_FAIL;

#if ((OPTIC_DEBUG == ACTIVE) && (OPTIC_DEBUG_PRINTOUT_FCSI == ACTIVE))
	optic_ll_fcsi_dump ();
#endif
	return ret;
}

enum optic_errorcode optic_ll_fcsi_bfd_cfg ( const struct optic_config_fcsi
                                             *config_fcsi )
{
#if ((OPTIC_DEBUG == ACTIVE) && (OPTIC_DEBUG_PRINTOUT_FCSI == ACTIVE))
	uint32_t reg;
#endif

	/* BFD */
	if (config_fcsi == NULL)
		return OPTIC_STATUS_ERR;

	/* 980: routed through the oracle primitive rather than writing index 0x10
	   directly, so PMA-side FCSI register 0x10 has exactly one writer.  Same
	   register, same value, same failure code ⇒ behaviour unchanged. */
	if (optic_ll_fcsi_tia_gain_set ( config_fcsi->gvs ) != OPTIC_STATUS_OK)
		return OPTIC_STATUS_INIT_FAIL;


#if ((OPTIC_DEBUG == ACTIVE) && (OPTIC_DEBUG_PRINTOUT_FCSI == ACTIVE))
	optic_ll_fcsi_read ( FCSI_BFD_GVS, &reg );
	OPTIC_DEBUG_MSG("FCSI #%d: 0x%04X", FCSI_BFD_GVS, reg);
#endif
	return OPTIC_STATUS_OK;
}

/*@*
	Set the BFD TIA gain via FCSI register 0x10 (FCSI_BFD_GVS).

	ORACLE_FAITHFUL — oracle optic_ll_fcsi_tia_gain_set @0x13fb8, 44 B.

	🔴 THE ARGUMENT ORDER IS SET ACROSS THE BRANCH, which is exactly the shape
	that produces swapped arguments if read naively:
	    andi $5,$4,0xffff  @0x13fbc   <- a1 = data, BEFORE the call
	    jal  optic_ll_fcsi_write @0x13fc4
	    addiu $4,$zero,0x10 @0x13fc8  <- a0 = 0x10, IN THE DELAY SLOT
	Reading a0 from before the branch would pass the caller's gain as the
	register address.  All three oracle call sites corroborate: each builds a
	16-bit gain into $4 and none of them passes 0x10, so 0x10 belongs to this
	wrapper.  In our tree FCSI_BFD_GVS == FCSI_BFD_BASE + 0 == 0x10.

	The `andi 0xffff` fixes the real argument width at 16 bits.
	Returns OPTIC_STATUS_OK, or OPTIC_STATUS_INIT_FAIL — which is the enum name
	for the oracle's literal `addiu $2,$zero,-0xfa2` = -4002.  The selection is a
	`movz $3,$zero,$2` @0x13fd4, and movz moves when its rt is ZERO, i.e. on
	SUCCESS; inverting it to movn would return -4002 on every successful write.

	⚠ The lock lives INSIDE optic_ll_fcsi_write (optic_spinlock_get @0x13e08),
	not here, and that callee has its own bounded polling loop.
*/
enum optic_errorcode optic_ll_fcsi_tia_gain_set ( const uint16_t gain )
{
	if (optic_ll_fcsi_write ( FCSI_BFD_GVS, gain ) != OPTIC_STATUS_OK)
		return OPTIC_STATUS_INIT_FAIL;

	return OPTIC_STATUS_OK;
}

/*@*
	Write a FCSI register.

	\param addr 8 bit fcsi register address
	\param data 16 bit register value to write

	\return (the four exits of 7.5.1's optic_ll_fcsi_write @0x13da4, W508 1.6)
	- OPTIC_STATUS_OK - a read-back matched, OR four read-backs all differed
	  (the write is then reported OK, as the oracle does @0x13e70)
	- OPTIC_STATUS_FCSI_WRITETIMEOUT (-4102) - the ready poll ran out (@0x13eb8)
	- OPTIC_STATUS_FCSI_READTIMEOUT (-4101) - the verify read itself timed out
	  (the oracle maps its read's -1 to -0x1005 @0x13eac; ours returns it)
*/
enum optic_errorcode optic_ll_fcsi_write ( const vuint16_t *addr,
                                           const uint32_t data )
{
	enum optic_errorcode ret;
	uint32_t cnt = 100, data_;
	uint8_t cycle = 4;
	ulong_t reg = (ulong_t) addr;
	ulong_t flags;

#if ((OPTIC_DEBUG == ACTIVE) && (OPTIC_DEBUG_PRINTOUT_DUMP == ACTIVE))
	OPTIC_DEBUG_MSG("FCSI #%d: w 0x%04X", reg, data);
#endif
#ifdef EVENT_LOGGER_DEBUG
	EL_LOG_EVENT_REG_WR (1, 0, 0, (uint32_t)addr, &data, 1);
#endif

	while (cycle) {
		/*@ #FAITHFUL-FIX(fcsi retry budget) — W405 OR-14 (a), user D9 2026-09-24.  Oracle @0x13dec sets
		   $16 = 100 ONCE, before the loop head @0x13e04, so a retry after a failed verify polled only what the
		   earlier attempts left and could time out early.  Each attempt gets its own 100 polls; the first
		   attempt (every write that verifies) is unchanged, and each spin_lock_irqsave span keeps the same
		   100-poll bound.  DEVIATIONS §C `fcsi retry budget`. */
		cnt = 100;
		/*@ #FAITHFUL-999zzzzfe: the lock is taken PER ITERATION and dropped again before the
		   verify read, mirroring the oracle exactly (get @0x13e08, release @0x13e8c, then
		   `jal optic_ll_fcsi_read' @0x13e94, plus the second release @0x13eb0 for the other
		   exit path).
		   🔴 THIS ORDERING IS NOT COSMETIC -- IT IS WHY THE PORT DOES NOT DEADLOCK. This
		   function calls optic_ll_fcsi_read, which now takes the SAME non-recursive
		   spin_lock_irqsave. Holding it across that call self-deadlocks the laser control bus
		   with interrupts off. The oracle releases first and lets the nested read re-acquire;
		   so do we. ⛔ Do not 'simplify' this by hoisting the lock out of the loop. */
		optic_spinlock_get ( &fcsi_reg_lock, &flags );
		/* wait until command fifo is empty and transmitter ready */
		while ((cnt) && (( fcsic_r32 (stat) &
		       (FCSIC_STAT_XR | FCSIC_STAT_XE)) !=
		       (FCSIC_STAT_XR_FRDY | FCSIC_STAT_XE_FEMP)))
			cnt--;

		if (cnt) {
			fcsic_w32 ( FCSIC_CMD_CMD_WRITE |
				    ((0 << FCSIC_CMD_LEN_OFFSET) &
				           FCSIC_CMD_LEN_MASK) |
				    ((reg << FCSIC_CMD_ADDR_OFFSET) &
					     FCSIC_CMD_ADDR_MASK), cmd );

			fcsic_w32 ( (data << FCSIC_DATA_DATA_OFFSET) &
					     FCSIC_DATA_DATA_MASK, data );

		} else {
			optic_spinlock_release ( &fcsi_reg_lock, flags );
			return OPTIC_STATUS_FCSI_WRITETIMEOUT;
		}

		/* released BEFORE the nested read -- see the note above */
		optic_spinlock_release ( &fcsi_reg_lock, flags );

		/* double check written value */
		ret = optic_ll_fcsi_read ( addr, &data_ );
		if (ret != OPTIC_STATUS_OK)
			return ret;

		if (data_ != data) {
			/* TEXTPARITY-751-OPTIC: %lu, not %d. This is the ONLY FCSI
			   literal that reaches either built module, and the oracle's
			   is "FCSI #%lu: w 0x%04X, r 0x%04X". Same 4-byte argument on
			   MIPS32; only the rendering differed. */
			OPTIC_DEBUG_MSG("FCSI #%lu: w 0x%04X, r 0x%04X",
					reg, data, data_);
			cycle --;
		} else
			break;
	}

	/*@ #FAITHFUL-PORT(fcsi unverified write) — 999zzzzzzzzzzk7, TASKS #461, W508 + W511.  7.5.1 after the FOURTH
	   read-back mismatch: `bnez $17` @0x13e6c falls through with `move $2,$zero` in its delay slot @0x13e70 and
	   returns 0.  The only trace is the per-attempt level-0 line above (`move $4,$zero` @0x13e54, the string
	   "FCSI #%lu: w 0x%04X, r 0x%04X"), which optic_debug_print drops at the default optic_debug_level 2.  There is
	   NO other print on this path and no "unverified" string anywhere in the oracle (W508 4).
	   ⛔ This used to be a SOFT deviation (999zzzzzzzzzzk1, user D9 OR-14 b): an ERR line
	   "FCSI #%lu: w 0x%04X not verified after 4 read-backs".  It is gone: the oracle decides, and it prints nothing
	   at ERR here.  Do not re-add it, and do not return OPTIC_STATUS_FCSI_WRITETIMEOUT here either: the oracle's
	   -0x1006 is the READY-POLL timeout only, and every internal caller turns a non-zero write into -4002 or
	   propagates it (W508 3), so a register that legitimately reads back differently would abort goi/bosa init.
	   DEVIATIONS §C `fcsi unverified write` (RETIRED) and §D record why. */
	return OPTIC_STATUS_OK;
}

/**
	Read a FCSI register.

	\param addr 8 bit fcsi register address
	\param data 16 bit register value to write

	\return
	- OPTIC_STATUS_OK - success,
	- OPTIC_STATUS_FCSI_READTIMEOUT - read failed
*/
enum optic_errorcode optic_ll_fcsi_read ( const vuint16_t *addr,
                                          uint32_t *data )
{
	uint32_t cnt = 100;
	ulong_t reg = (ulong_t) addr;
	ulong_t flags;

	if (data == NULL)
		return OPTIC_STATUS_ERR;		/* before the lock: no hardware touched */

	/*@ #FAITHFUL-999zzzzfe: the oracle brackets the WHOLE transaction (get @0x13cf0,
	   releases @0x13d50 and @0x13d74 -- one per exit path). Every early return below
	   must release, which is why the timeouts are no longer bare returns. */
	optic_spinlock_get ( &fcsi_reg_lock, &flags );

	/* wait until command fifo is empty and transmitter ready */
	while ((cnt) && (( fcsic_r32 (stat) &
	       (FCSIC_STAT_XR | FCSIC_STAT_XE)) !=
	       (FCSIC_STAT_XR_FRDY | FCSIC_STAT_XE_FEMP)))
		cnt--;

	if (cnt) {
		fcsic_w32 ( FCSIC_CMD_CMD_READ |
			    ((0 << FCSIC_CMD_LEN_OFFSET) & FCSIC_CMD_LEN_MASK) |
			    ((reg << FCSIC_CMD_ADDR_OFFSET) &
				     FCSIC_CMD_ADDR_MASK), cmd );
	} else {
		optic_spinlock_release ( &fcsi_reg_lock, flags );
		return OPTIC_STATUS_FCSI_READTIMEOUT;
	}

	cnt = 100;
	/* wait until receiver is ready, result fifo provides new data */
	while ((cnt) && ((fcsic_r32(stat) & FCSIC_STAT_RR) !=
                                                  	FCSIC_STAT_RR_FRDY))
		cnt--;

	if (cnt) {
		*data = ( fcsic_r32 (data) &
			  FCSIC_DATA_DATA_MASK ) >> FCSIC_DATA_DATA_OFFSET;
	} else {
		optic_spinlock_release ( &fcsi_reg_lock, flags );
		return OPTIC_STATUS_FCSI_READTIMEOUT;
	}

	optic_spinlock_release ( &fcsi_reg_lock, flags );

#if ((OPTIC_DEBUG == ACTIVE) && (OPTIC_DEBUG_PRINTOUT_DUMP == ACTIVE))
	OPTIC_DEBUG_WRN("FCSI #%d: r 0x%04X", reg, *data);
#endif
#ifdef EVENT_LOGGER_DEBUG
	EL_LOG_EVENT_REG_RD (1, 1, 0, (uint32_t)addr, data, 1);
#endif

	return OPTIC_STATUS_OK;
}

/**
	Store fusing information in FCSI CBIAS CTRL1 register

	\param tbgp 3 bit nFuseTbgp, to store in FCSI.CBIAS.CTRL1.BGPT
	\param vbgp 3 bit nFuseVbgp, to store in FCSI.CBIAS.CTRL1.BGPV
	\param irefbpg 4 bit nFuseIREFbgp, to store in FCSI.CBIAS.CTRL1.UICT

	\return
	- OPTIC_STATUS_OK - success,
	- OPTIC_STATUS_FCSI_READTIMEOUT - read failed
	- OPTIC_STATUS_FCSI_WRITETIMEOUT - write failed
*/
enum optic_errorcode optic_ll_fcsi_fuses_set ( const uint8_t tbgp,
                                               const uint8_t vbgp,
                                               const uint8_t irefbpg )
{
	enum optic_errorcode ret;
	uint32_t reg, set, clear;

	if ((tbgp > 0x7) || (vbgp > 0x7) || (irefbpg > 0xF))
		return OPTIC_STATUS_POOR;

	clear = CBIAS_CTRL1_UICT_MASK | CBIAS_CTRL1_BGPT_MASK |
		CBIAS_CTRL1_BGPV_MASK;

	/* TBGP is fused in a wrong way - just ignore it (value 0) */
	set = /*((tbgp << CBIAS_CTRL1_BGPT_OFFSET) & CBIAS_CTRL1_BGPT_MASK) |*/
	      ((vbgp << CBIAS_CTRL1_BGPV_OFFSET) & CBIAS_CTRL1_BGPV_MASK) |
	      ((irefbpg << CBIAS_CTRL1_UICT_OFFSET) & CBIAS_CTRL1_UICT_MASK);

	ret = optic_ll_fcsi_read (FCSI_CBIAS_CTRL1, &reg);
	if (ret != OPTIC_STATUS_OK)
		return ret;

	reg &= ~clear;
	reg |= set;

	ret = optic_ll_fcsi_write (FCSI_CBIAS_CTRL1, reg);
	if (ret != OPTIC_STATUS_OK)
		return ret;

	return ret;
}

enum optic_errorcode optic_ll_fcsi_powersave_set ( const enum optic_activation
                                                   powersave )
{
	enum optic_errorcode ret;
	uint32_t reg;
	ret = optic_ll_fcsi_read (FCSI_TXBOSA_PDS, &reg);
	/*@ 🔴 999zzzzzz4 — ON A FAILED FCSI READ THIS VERB RETURNS **-4101**, NOT THE READ'S OWN rc.
	   The oracle's whole error path, from the same 60-byte body 999zzzzx decoded:
	       14134  jal   optic_ll_fcsi_read
	       1413c  addiu $3, $zero, -0x1       the read's FAILURE SENTINEL
	       14140  beq   $2, $3, 0x1415c       read failed ->
	       1415c  addiu $2, $zero, -0x1005      = -4101 = OPTIC_STATUS_FCSI_READTIMEOUT
	   ⚠ WHY THE MAPPING IS NOT A PASS-THROUGH, and this is the whole point: 7.5.1's
	     `optic_ll_fcsi_read' returns the VALUE READ, using -1 as an in-band error sentinel, so
	     the oracle CANNOT propagate an errorcode here — it has none to propagate and substitutes
	     its own. Ours returns a status with the value in an out-parameter, so `return ret' looked
	     like the faithful thing and is not: it hands userland whatever the read layer reported
	     instead of the single code this verb is specified to give.
	   ⭐ Found by `ret_set.py --diff --fn`, which showed exactly `ORACLE-ONLY const:-4101` vs
	     `OURS-ONLY prop:optic_ll_fcsi_read` — the signature of a substituted code being
	     propagated instead. With this, the function's return set EQUALS the oracle's and it can
	     go on gate 6u-b's CLOSED burn-up list. */
	if (ret != OPTIC_STATUS_OK)
		return OPTIC_STATUS_FCSI_READTIMEOUT;	/*@ -4101, oracle @0x1415c */

	/*@ 999zzzzx — 7.5.1 DISCARDS ITS ARGUMENT AND CLEARS THE BIT UNCONDITIONALLY.
	   optic_ll_fcsi_powersave_set @0x1412c, all 60 bytes of it:
	       14134  jal   optic_ll_fcsi_read
	       14138  addiu $4, $zero, 0x7        DELAY SLOT — $4 OVERWRITTEN WITH THE REGISTER
	                                          INDEX, so whatever the caller passed is gone
	       14140  beq   $2, $3, 0x1415c       read returned -1 -> -0x1005 = -4101
	       14148  addiu $5, $zero, -0x201     = ~0x200, i.e. ~TXBOSA_PDS_PSPRE
	       14150  and   $5, $2, $5            CLEAR bit 9. No test, no other arm.
	       14154  j     optic_ll_fcsi_write   TAIL CALL, $4 = 7 again
	   There is no branch on the argument anywhere in the function, and no SET path at all.
	   ⭐ TWO divergences, and dropping only the chip test would leave the second one:
	     (a) the `!is_falcon_chip_a2x()` arm — ours-only by construction, because
	         `chip_version` exists in the oracle at .bss+0x934 with exactly two sites
	         (written by optic_ctrl_reset, read by goi_ext_status_get) and is a PREDICATE at
	         NEITHER: 7.5.1 stores the stepping and only reports it.
	     (b) the `powersave == OPTIC_ENABLE` test itself, which the oracle also does not make.
	   ⚠ NO BEHAVIOUR CHANGE ON THIS HARDWARE, and that is why this is safe to land without a
	     boot: drv_optic_ll_status.c normalises every A2x stepping to 0xA21, so
	     `!is_falcon_chip_a2x()` is already FALSE here and the `else` arm is the only one that
	     ever ran. What is removed is emitted-but-unreachable divergent code, not a live path.
	   ⚠ The argument is KEPT in the signature — the oracle takes one in $4 and simply
	     overwrites it, so 7.5.1's own C almost certainly still declared it. The single caller
	     (drv_optic_common.c:1076, `monitor->powersave`) is unchanged. */
	(void) powersave;
	reg &= ~TXBOSA_PDS_PSPRE;		/*@ oracle @0x14148-0x14150, unconditional */

	ret = optic_ll_fcsi_write (FCSI_TXBOSA_PDS, reg);
	if (ret != OPTIC_STATUS_OK)
		return ret;

	return ret;
}

/**
	Store predriver configuration in FCSI DDC0,1 BDC0,1 register.

	\param dd_loadn - DDC0.RTN
	\param dd_bias_en - DDC0.FT
	\param dd_loadp - DDC1.RTP
	\param dd_cm_load - DDC1.CMR
	\param bd_loadn - BDC0.RTN
	\param bd_bias_en - BDC0.FT
	\param bd_loadp - BDC1.RTP
	\param bd_cm_load - BDC1.CMR

	- disable predriver: DDC1.en_predrv, BDC1.en_predrv
	- configure predriver settings: DDC0, DDC1, BDC0, BDC1
	- enable predriver: DDC1.en_predrv, BDC1.en_predrv

	\return
	- OPTIC_STATUS_OK - success,
	- OPTIC_STATUS_FCSI_READTIMEOUT - read failed
	- OPTIC_STATUS_FCSI_WRITETIMEOUT - write failed
*/
enum optic_errorcode optic_ll_fcsi_predriver_set ( uint8_t dd_loadn,
						   uint8_t dd_bias_en,
						   uint8_t dd_loadp,
						   uint8_t dd_cm_load,
						   uint8_t bd_loadn,
						   uint8_t bd_bias_en,
						   uint8_t bd_loadp,
						   uint8_t bd_cm_load )
{
	uint32_t reg_ddc0, reg_bdc0, reg_ddc1, reg_bdc1;
	enum optic_errorcode ret;
	bool enpd_restore;

	ret = optic_ll_fcsi_read (FCSI_TXBOSA_DDC0, &reg_ddc0);
	if (ret != OPTIC_STATUS_OK)
		return ret;
	ret = optic_ll_fcsi_read (FCSI_TXBOSA_DDC1, &reg_ddc1);
	if (ret != OPTIC_STATUS_OK)
		return ret;
	ret = optic_ll_fcsi_read (FCSI_TXBOSA_BDC0, &reg_bdc0);
	if (ret != OPTIC_STATUS_OK)
		return ret;
	ret = optic_ll_fcsi_read (FCSI_TXBOSA_BDC1, &reg_bdc1);
	if (ret != OPTIC_STATUS_OK)
		return ret;

	/*@ #FAITHFUL-PORT(473 predriver enpd flag) — 999zzzzzzzzzzl992, W608 §0x14168 + V1 item 1.
	   7.5.1 switches the predriver off around the reconfiguration ONLY when it was on in BOTH
	   halves (`andi 0x8000` + `beqz` on DDC1 @0x14210/0x14214 and on BDC1 @0x14218/0x1421c, flag
	   sp+0x20 @0x1425c/0x14260), and switches it back on ONLY in that case (`beqz` on the flag
	   @0x14328). Otherwise every ENPD bit is written back as it was read (the middle writes' keep
	   mask 0xffff83e0 = ~(RTP|CMR) preserves bit 15). Ours cleared and then SET both bits
	   unconditionally — at optic_bosa_init step B6 that turned the TX predriver ON before the MPD
	   calibration, where 7.5.1 (ENPD clear in every optic_ll_fcsi_init table) keeps it off until
	   optic_state_set(9). The ours-only caller cal_fcsi_predriver_set inherits the same rule. */
	enpd_restore = ((reg_ddc1 & TXBOSA_DDC1_ENPD) != 0) &&
		       ((reg_bdc1 & TXBOSA_BDC1_ENPD) != 0);

	if (enpd_restore) {
		/** disable pre driver */
		reg_ddc1 &= ~TXBOSA_DDC1_ENPD;		/*@ @0x14224-0x14230 */
		reg_bdc1 &= ~TXBOSA_BDC1_ENPD;		/*@ @0x14240-0x14248 */

		ret = optic_ll_fcsi_write ( FCSI_TXBOSA_DDC1, reg_ddc1 );
		if (ret != OPTIC_STATUS_OK)
			return ret;
		ret = optic_ll_fcsi_write ( FCSI_TXBOSA_BDC1, reg_bdc1 );
		if (ret != OPTIC_STATUS_OK)
			return ret;
	}

	/** configure DDC0, DDC1, BDC0, BDC1 */
	reg_ddc0 &= ~(TXBOSA_DDC0_RTN_MASK | TXBOSA_DDC0_FT_MASK);
	reg_ddc0 |= (((dd_loadn << TXBOSA_DDC0_RTN_OFFSET) &
	                           TXBOSA_DDC0_RTN_MASK) |
		     ((dd_bias_en << TXBOSA_DDC0_FT_OFFSET) &
		                     TXBOSA_DDC0_FT_MASK));
	reg_ddc1 &= ~(TXBOSA_DDC1_RTP_MASK | TXBOSA_DDC1_CMR_MASK);
	reg_ddc1 |= (((dd_loadp << TXBOSA_DDC1_RTP_OFFSET) &
	                           TXBOSA_DDC1_RTP_MASK) |
		     ((dd_cm_load << TXBOSA_DDC1_CMR_OFFSET) &
		                    TXBOSA_DDC1_CMR_MASK));
	reg_bdc0 &= ~(TXBOSA_BDC0_RTN_MASK | TXBOSA_BDC0_FT_MASK);
	reg_bdc0 |= (((bd_loadn << TXBOSA_BDC0_RTN_OFFSET) &
	                           TXBOSA_BDC0_RTN_MASK) |
		     ((bd_bias_en << TXBOSA_BDC0_FT_OFFSET) &
		                     TXBOSA_BDC0_FT_MASK));
	reg_bdc1 &= ~(TXBOSA_BDC1_RTP_MASK | TXBOSA_BDC1_CMR_MASK);
	reg_bdc1 |= (((bd_loadp << TXBOSA_BDC1_RTP_OFFSET) &
	                           TXBOSA_BDC1_RTP_MASK) |
		     ((bd_cm_load << TXBOSA_BDC1_CMR_OFFSET) &
		                     TXBOSA_BDC1_CMR_MASK));

	ret = optic_ll_fcsi_write ( FCSI_TXBOSA_DDC0, reg_ddc0 );
	if (ret != OPTIC_STATUS_OK)
		return ret;
	ret = optic_ll_fcsi_write ( FCSI_TXBOSA_DDC1, reg_ddc1 );
	if (ret != OPTIC_STATUS_OK)
		return ret;
	ret = optic_ll_fcsi_write ( FCSI_TXBOSA_BDC0, reg_bdc0 );
	if (ret != OPTIC_STATUS_OK)
		return ret;
	ret = optic_ll_fcsi_write ( FCSI_TXBOSA_BDC1, reg_bdc1 );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	if (!enpd_restore)			/*@ @0x14324/0x14328 */
		return OPTIC_STATUS_OK;

	/** enable pre driver — only because it was enabled on entry */
	reg_ddc1 |= TXBOSA_DDC1_ENPD;		/*@ @0x14338 */
	reg_bdc1 |= TXBOSA_BDC1_ENPD;		/*@ @0x14364 */

	ret = optic_ll_fcsi_write ( FCSI_TXBOSA_DDC1, reg_ddc1 );
	if (ret != OPTIC_STATUS_OK)
		return ret;
	ret = optic_ll_fcsi_write ( FCSI_TXBOSA_BDC1, reg_bdc1 );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	return ret;
}

/**
	Reads back predriver configuration of FCSI DDC0,1 BDC0,1 register.

	\param dd_loadn - DDC0.RTN
	\param dd_bias_en - DDC0.FT
	\param dd_loadp - DDC1.RTP
	\param dd_cm_load - DDC1.CMR
	\param bd_loadn - BDC0.RTN
	\param bd_bias_en - BDC0.FT
	\param bd_loadp - BDC1.RTP
	\param bd_cm_load - BDC1.CMR

	\return
	- OPTIC_STATUS_OK - success,
	- OPTIC_STATUS_FCSI_READTIMEOUT - read failed
*/
enum optic_errorcode optic_ll_fcsi_predriver_get ( uint8_t *dd_loadn,
						   uint8_t *dd_bias_en,
						   uint8_t *dd_loadp,
						   uint8_t *dd_cm_load,
						   uint8_t *bd_loadn,
						   uint8_t *bd_bias_en,
						   uint8_t *bd_loadp,
						   uint8_t *bd_cm_load )
{
	uint32_t reg_ddc0, reg_bdc0, reg_ddc1, reg_bdc1;
	enum optic_errorcode ret;

	ret = optic_ll_fcsi_read (FCSI_TXBOSA_DDC0, &reg_ddc0);
	if (ret != OPTIC_STATUS_OK)
		return ret;
	ret = optic_ll_fcsi_read (FCSI_TXBOSA_DDC1, &reg_ddc1);
	if (ret != OPTIC_STATUS_OK)
		return ret;
	ret = optic_ll_fcsi_read (FCSI_TXBOSA_BDC0, &reg_bdc0);
	if (ret != OPTIC_STATUS_OK)
		return ret;
	ret = optic_ll_fcsi_read (FCSI_TXBOSA_BDC1, &reg_bdc1);
	if (ret != OPTIC_STATUS_OK)
		return ret;

	if (dd_loadn != NULL)
		*dd_loadn = ((reg_ddc0 & TXBOSA_DDC0_RTN_MASK) >>
				         TXBOSA_DDC0_RTN_OFFSET);
	if (dd_bias_en != NULL)
		*dd_bias_en = ((reg_ddc0 & TXBOSA_DDC0_FT_MASK) >>
				           TXBOSA_DDC0_FT_OFFSET);
	if (dd_loadp != NULL)
		*dd_loadp = ((reg_ddc1 & TXBOSA_DDC1_RTP_MASK) >>
				         TXBOSA_DDC1_RTP_OFFSET);
	if (dd_cm_load != NULL)
		*dd_cm_load = ((reg_ddc1 & TXBOSA_DDC1_CMR_MASK) >>
				           TXBOSA_DDC1_CMR_OFFSET);

	if (bd_loadn != NULL)
		*bd_loadn = ((reg_bdc0 & TXBOSA_BDC0_RTN_MASK) >>
				         TXBOSA_BDC0_RTN_OFFSET);
	if (bd_bias_en != NULL)
		*bd_bias_en = ((reg_bdc0 & TXBOSA_BDC0_FT_MASK) >>
				           TXBOSA_BDC0_FT_OFFSET);
	if (bd_loadp != NULL)
		*bd_loadp = ((reg_bdc1 & TXBOSA_BDC1_RTP_MASK) >>
				         TXBOSA_BDC1_RTP_OFFSET);
	if (bd_cm_load != NULL)
		*bd_cm_load = ((reg_bdc1 & TXBOSA_BDC1_CMR_MASK) >>
				           TXBOSA_BDC1_CMR_OFFSET);

	return ret;
}

/* Be careful with using predriver_switch as it can cause HW damage.
 * Only enable predriver if the configuration was done before properly!
 */
enum optic_errorcode optic_ll_fcsi_predriver_switch (
		const enum optic_activation mode  )
{
	uint32_t reg_ddc1, reg_bdc1;
	enum optic_errorcode ret;

	ret = optic_ll_fcsi_read (FCSI_TXBOSA_DDC1, &reg_ddc1);
	if (ret != OPTIC_STATUS_OK)
		return ret;

	ret = optic_ll_fcsi_read (FCSI_TXBOSA_BDC1, &reg_bdc1);
	if (ret != OPTIC_STATUS_OK)
		return ret;

	if(mode == OPTIC_ENABLE) {
		/* enable pre driver */
		/* ATTENTION: never switch on pre driver,
		 * having set configuration before !!!!
		 * Otherwise this can produce HW damage !!!! */
		reg_ddc1 |= TXBOSA_DDC1_ENPD;
		reg_bdc1 |= TXBOSA_BDC1_ENPD;
	}
	else {
		/* disable pre driver */
		reg_ddc1 &= ~TXBOSA_DDC1_ENPD;
		reg_bdc1 &= ~TXBOSA_BDC1_ENPD;
	}

	ret = optic_ll_fcsi_write ( FCSI_TXBOSA_DDC1, reg_ddc1 );
	if (ret != OPTIC_STATUS_OK)
		return ret;
	ret = optic_ll_fcsi_write ( FCSI_TXBOSA_BDC1, reg_bdc1 );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	return OPTIC_STATUS_OK;
}

enum optic_errorcode optic_ll_fcsi_predriver_switch_get (enum optic_activation *mode)
{
	uint32_t reg_ddc1, reg_bdc1;
	enum optic_errorcode ret;

	ret = optic_ll_fcsi_read (FCSI_TXBOSA_DDC1, &reg_ddc1);
	if (ret != OPTIC_STATUS_OK)
		return ret;

	ret = optic_ll_fcsi_read (FCSI_TXBOSA_BDC1, &reg_bdc1);
	if (ret != OPTIC_STATUS_OK)
		return ret;

	if (reg_ddc1 & TXBOSA_DDC1_ENPD && 
		reg_bdc1 & TXBOSA_BDC1_ENPD)
		*mode = OPTIC_ENABLE;
	else
		*mode = OPTIC_DISABLE;

	return OPTIC_STATUS_OK;
}


enum optic_errorcode optic_ll_fcsi_video_cfg_set ( const uint16_t video_word,
					           const bool video_range_low )
{
	uint32_t reg;
	enum optic_errorcode ret;

	ret = optic_ll_fcsi_read ( FCSI_VDAC_CTRL, &reg );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	reg &= ~(VDAC_CTRL_VWD_MASK | VDAC_CTRL_LREN);

	reg |= (((video_word << VDAC_CTRL_VWD_OFFSET) & VDAC_CTRL_VWD_MASK) |
	        ((video_range_low == true)? VDAC_CTRL_LREN_EN :
	         			    VDAC_CTRL_LREN_DIS));

	ret = optic_ll_fcsi_write ( FCSI_VDAC_CTRL, reg );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	return OPTIC_STATUS_OK;
}

enum optic_errorcode optic_ll_fcsi_video_cfg_get ( uint32_t *video_word,
					           uint32_t *video_range_low )
{
	uint32_t reg;
	enum optic_errorcode ret;

	ret = optic_ll_fcsi_read ( FCSI_VDAC_CTRL, &reg );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	if (video_word != NULL)
		*video_word = (reg & VDAC_CTRL_VWD_MASK) >>
				     VDAC_CTRL_VWD_OFFSET;

	if (video_range_low != NULL)
		*video_range_low = ((reg & VDAC_CTRL_LREN) ==
		                    	   VDAC_CTRL_LREN_EN)? true : false;

	return OPTIC_STATUS_OK;
}

enum optic_errorcode optic_ll_fcsi_video_set ( const enum optic_activation
					       mode )
{
	uint32_t reg;
	enum optic_errorcode ret;

	ret = optic_ll_fcsi_read ( FCSI_VDAC_CTRL, &reg );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	switch (mode) {
	case OPTIC_ENABLE:
		reg &= ~(VDAC_CTRL_OM_PD);
		break;
	case OPTIC_DISABLE:
		reg |= VDAC_CTRL_OM_PD;
		break;
	default:
		return OPTIC_STATUS_POOR;
	}

	ret = optic_ll_fcsi_write ( FCSI_VDAC_CTRL, reg );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	return OPTIC_STATUS_OK;
}

enum optic_errorcode optic_ll_fcsi_bfd_get ( struct optic_bfd *bfd )
{
	uint32_t reg;
	enum optic_errorcode ret;

	ret = optic_ll_fcsi_read ( FCSI_BFD_CTRL0, &reg );
	if (ret != OPTIC_STATUS_OK)
		return ret;
	bfd->ctrl0 = reg;

	ret = optic_ll_fcsi_read ( FCSI_BFD_GVS, &reg );
	if (ret != OPTIC_STATUS_OK)
		return ret;
	bfd->gvs = reg;

	return OPTIC_STATUS_OK;
}

enum optic_errorcode optic_ll_fcsi_video_get ( enum optic_activation *mode )
{
	uint32_t reg;
	enum optic_errorcode ret;

	ret = optic_ll_fcsi_read ( FCSI_VDAC_CTRL, &reg );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	if (mode != NULL)
		*mode = ((reg & VDAC_CTRL_OM_PD) == VDAC_CTRL_OM_PD)?
			OPTIC_DISABLE : OPTIC_ENABLE;

	return OPTIC_STATUS_OK;
}

#if ((OPTIC_DEBUG == ACTIVE) && (OPTIC_DEBUG_PRINTOUT_FCSI == ACTIVE))
enum optic_errorcode  optic_ll_fcsi_dump ( void )
{
	vuint16_t *addr[] = {
		FCSI_TXBOSA_DDC0, FCSI_TXBOSA_DDC1, FCSI_TXBOSA_BDC0,
		FCSI_TXBOSA_BDC1, FCSI_TXBOSA_CTRL, FCSI_TXBOSA_CC,
		FCSI_TXBOSA_PH, FCSI_TXBOSA_PDS,
		FCSI_TXOMU_TXEC, FCSI_TXOMU_TXDC, FCSI_TXOMU_CTRL,
		FCSI_RXBOSA_CTRL,
		FCSI_RXOMU_CTRL,
		FCSI_MM_CTRL,
		FCSI_VDAC_CTRL,
		FCSI_BFD_GVS, FCSI_BFD_CTRL0, FCSI_BFD_CTRL1,
		FCSI_CBIAS_CTRL0, FCSI_CBIAS_CTRL1,
		FCSI_VDLL_CTRL };
	uint32_t reg;
	uint8_t i;

	for (i=0; i<(sizeof(addr)/sizeof(addr[0])); i++) {
		optic_ll_fcsi_read ( addr[i], &reg );
		OPTIC_DEBUG_MSG("FCSI #%d: 0x%04X", addr[i], reg);
	}

	return OPTIC_STATUS_OK;
}
#endif

/*! @} */
/*! @} */
