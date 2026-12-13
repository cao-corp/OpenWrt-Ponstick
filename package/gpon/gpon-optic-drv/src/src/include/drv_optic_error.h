/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/

/**
   \file drv_optic_error.h
   This file contains the error code definitions
   used by the FALC(tm) ON Optic Driver.
*/
#ifndef _drv_optic_error_h_
#define _drv_optic_error_h_

#include "drv_optic_std_defs.h"

EXTERN_C_BEGIN

/** \addtogroup MAPI_REFERENCE_GOI Optical Interface API Reference
   @{
*/

/** \defgroup OPTIC_ERROR Optical Interface Error Codes

    This chapter describes the error codes of the optical device driver.
   @{
*/


/** Enumeration for function status return.
    The upper four bits are reserved for error classification.
*/

enum optic_errorcode {
	/* Common error codes */
	/** No error */
	OPTIC_STATUS_OK = 0,
	/** Generic or unknown warning occurred */
	OPTIC_STATUS_WRN = 1,
	/** Generic or unknown error occurred */
	OPTIC_STATUS_ERR = -1,
	/*@* NULL output pointer.
	    ⚠ 7.5.1 returns the LITERAL -2 here and no vendor name is recoverable for it
	      (`name_source = inferred`); the literal is what matters because it crosses the
	      ioctl boundary to stock userland.  TWO sites, and the oracle has exactly two
	      `addiu $2,$zero,-0x2` instructions module-wide: optic_rx_status_get @0xe574
	      and optic_tx_status_get @0xe460 (999g).
	      `addiu $2,$zero,-0x2`.  Do NOT "tidy" this into OPTIC_STATUS_ERR (-1) — that
	      would be a userland-visible ABI change. */
	OPTIC_STATUS_ERR_NULL = -2,
	/** Not supported by software yet */
	OPTIC_STATUS_NOT_IMPLEMENTED = -4000,
	/** Parameter Out Of Range */
	OPTIC_STATUS_POOR = -4001,
	/** Init failure */
	OPTIC_STATUS_INIT_FAIL = -4002,
	/** Memory Allocation error */
	OPTIC_STATUS_ALLOC_ERR = -4003,
	/** Threshold Crossing Alarm */
	OPTIC_STATUS_TCA = 4004,
	/** State change not allowed */
	OPTIC_STATUS_NO_STATECHANGE = 4005,
	/** Measured internal temperature is out of configured range */
	OPTIC_STATUS_INTTEMP_UNDERRUN = -4006,
	/** Measured internal temperature is out of configured range */
	OPTIC_STATUS_INTTEMP_OVERFLOW = -4007,
	/** Measured external temperature is out of configured range */
	OPTIC_STATUS_EXTTEMP_UNDERRUN = -4008,
	/** Measured external temperature is out of configured range */
	OPTIC_STATUS_EXTTEMP_OVERFLOW = -4009,
	/** Requested temperature table is not (yet) initialized */
	OPTIC_STATUS_TABLE_UNINIT = -4010,
	/** More table entries found as memory was allocated,
	    not all found entries are returned */
	OPTIC_STATUS_MORE_ENTRIES = 4011,
	/** No valid calculation, but gain selector was adapted */
	OPTIC_STATUS_GAIN_SELECTOR_UPDATED = 4012,
	/** Mode switching currently not possible, try again */
	OPTIC_STATUS_MODESET_FAIL = -4013,
	/** Parameter invalid */
	OPTIC_STATUS_INVAL = -4014,
	/** Driver is not in the correct state */
	OPTIC_STATUS_WRONG_STATE = -4015,
	/** Parameter for overcurrent invalid, = 0 or exceed bias or imod max */
	OPTIC_STATUS_INVAL_OCTHR = -4016,
	/** No action was needed the calling function may continue */
	OPTIC_STATUS_IGNORE = 4017,
	/*@* gpio_request() failed (in optic_gpio_init, AFTER the one retry).
	    ⚠ 7.5.1 literal -0xfb2 = -4018, at exactly TWO sites and both are ported here:
	        14c6c  addiu $2, $zero, -0xfb2   optic_gpio_init, retry also failed (DELAY SLOT)
	        14d5c  addiu $2, $zero, -0xfb2   optic_gpio_set_input, first request failed
	      A whole-module sweep finds -0xfb2 exactly 2x, so the pair is the complete population.
	      `name_source = inferred` — the oracle ships no string for this code (its only gpio
	      strings are the two IRQ labels and `gpio port %d made free`), so the NAME is a
	      hypothesis and the LITERAL is verified. Same convention as OPTIC_STATUS_FUSE_FORMAT. */
	OPTIC_STATUS_GPIO_REQUEST_FAIL = -4018,
	/*@* gpio_direction_output() failed in optic_gpio_init.
	    ⚠ 7.5.1 literal -0xfb3 = -4019, ONE site (whole-module sweep count = 1):
	        14c88  jal   gpio_direction_output   with $5 = 1
	        14c90  beqz  $2, 0x14c78             success -> carry on
	        14c9c  addiu $2, $zero, -0xfb3       failure
	      `name_source = inferred`. */
	OPTIC_STATUS_GPIO_DIRECTION_FAIL = -4019,
	/*@* gpio_to_irq() returned an irq whose low byte is 0, in optic_gpio_init.
	    ⚠ 7.5.1 literal -0xfb4 = -4020:
	        14ca0  jal   __gpio_to_irq
	        14ca8  andi  $3, $2, 0xff            the store is ONE byte
	        14cac  addiu $2, $zero, -0xfb4       seeded BEFORE the test
	        14cb8  movn  $2, $zero, $3           $3 != 0 -> overwrite with 0 = SUCCESS
	    ⚠⚠ `movn rd,rs,rt` MOVES WHEN rt IS NON-ZERO, so a NON-ZERO irq is the success case
	      and -4020 survives only when the nibble is 0. Reading movn/movz backwards has
	      silently inverted logic on this project before.
	      `name_source = inferred`. */
	OPTIC_STATUS_GPIO_IRQ_FAIL = -4020,
	/*@* The internal fusing structure carries a VERSION TAG this driver does not know,
	    so none of the analog trim values in it can be trusted.
	    ⚠ 7.5.1 literal -0xfb5 = -4021, from optic_ll_status_fuses_get:
	        148b0  srl   $4, $2, 0x1d      fuse word 2, bits [31:29]
	        148b4  addiu $3, $zero, 0x1    the ONLY tag this driver accepts
	        148b8  bne   $4, $3, 0x149a8
	        149a8  addiu $2, $zero, -0xfb5
	      `name_source = inferred` — the oracle ships no string for this code, so the NAME is
	      a hypothesis and the LITERAL is verified. Three independent sites agree the tag is
	      bits [31:29] of fuse word 2 (also optic_ll_fuse_format_get @0x14830 and anon@0x150). */
	OPTIC_STATUS_FUSE_FORMAT = -4021,
	/*@* Laser enable REFUSED because the host has asserted the SFP TX_DISABLE pin.
	    ⚠ 7.5.1 literal -0xfb8 = -4024, from optic_bosa_tx_enable @0xf5f0
	      `addiu $2,$zero,-0xfb8`.  `name_source = inferred` — the oracle ships no string
	      for this code; the NAME is a hypothesis, the LITERAL is verified. */
	OPTIC_STATUS_TX_DISABLED = -4024,

	/* FCSI register hardware access */
	/** FCSIC timeout read */
	OPTIC_STATUS_FCSI_READTIMEOUT = -4101,
	/** FCSIC timeout write */
	OPTIC_STATUS_FCSI_WRITETIMEOUT = -4102,

	/* PLL error codes */
	/** PLL timeout wait for locking */
	OPTIC_STATUS_PLL_LOCKTIMEOUT = -4201,
	/** PLL locked */
	OPTIC_STATUS_PLL_LOCKED = 4202,
	/** PLL not locked */
	OPTIC_STATUS_PLL_NOTLOCKED = 4203,

	/* MPD error codes */
	/** Level/offset DAC saturation */
	OPTIC_STATUS_MPD_SATURATION = -4301,
	/** Comparator didn't react */
	OPTIC_STATUS_MPD_COMPTIMEOUT = -4302,
	/** The dual loop either on P0 or on P1 is still
	    active for the level search */
	OPTIC_STATUS_MPD_ACTIVE_DL = -4303,
	/** MPD stable criteria still adds values for average */
	OPTIC_STATUS_MPD_AVERAGE_NOT_COMPLETE = 4304,
	/** Update of bias/mod value not performed because of update
	    threshold */
	OPTIC_STATUS_MPD_UPDATE_THRES_NOT_REACHED = 4305,
	/** Update counter timeout */
	OPTIC_STATUS_MPD_NOUPDATE_TIMEOUT = 4306,

	/** P0, P1 coarse and fine dac value share sign -> should never differ */
	OPTIC_STATUS_DAC_SIGN_CONFLICT = -4307,
	/** Coarse and fine level search type seems not to be aligned */
	OPTIC_STATUS_LEVELSEARCH_TYPE_CONFLICT = -4308,

	/*@ 999n / #192 — 🔴 -4309 AND -4310 BELONG TO THE MPD COMPARATOR-LEVEL ERRORS IN 7.5.1,
	   NOT TO THE APD.  This is a SECOND instance of the defect 999g fixed (where our APD
	   range check returned -4309 and the oracle returns -4504), found while porting
	   optic_ll_mpd_level_find, and it is wire-visible: stock omcid/ocal read the 7.5.1 values.
	   MEASURED, both directions:
	     · the oracle emits -0x10d5 (-4309) and -0x10d6 (-4310) from optic_ll_mpd_level_find's
	       two printing gates, "level too high/too low for comparator";
	     · the oracle's optic_search_apd_saturation @0x6570 (488 B) — the counterpart of the ONE
	       function of ours that used -4310 — returns -0x11fa (-4602), -0x11fb (-4603) or -1,
	       and NEVER -4310.  So the APD meaning of these numbers is 4.5.0's alone.
	   ⚠ WHICH -46xx IS WHICH WAS DECODED, NOT GUESSED: @0x65d0 `beqz $2,0x65f4` sends the
	     interpolation helper's SUCCESS to the success block; the failure path prints the failed
	     return and then `j 0x6614` with `addiu $2,$zero,-0x11fa` IN ITS DELAY SLOT.  So the
	     ipol failure — exactly our drv_optic_calc.c:2799 site — is -4602.  -4603 is a different
	     APD failure we do not currently produce.
	   ⇒ OPTIC_STATUS_IPOL_APD KEEPS ITS NAME AND MOVES TO -4602, so its one caller needs no
	     edit; OPTIC_STATUS_RANGE_APD is DELETED because it has ZERO users (999g moved its only
	     one to -4504) and holding -4309 would collide with the MPD meaning.
	   ⬜ FILED, NOT FIXED HERE (#205): OPTIC_STATUS_APD_TBL (-4311) and OPTIC_STATUS_REGULATION
	     (-4312) are the same shape — the oracle emits **zero** occurrences of either literal,
	     yet each has one live returner in our tree.  They need their oracle counterparts
	     identified the same way -4602 was, and that is a separate measurement per code. */
	/** MPD: measured duty < 77 at BOTH extremes — the level is too HIGH for the comparator */
	OPTIC_STATUS_MPD_LEVEL_TOO_HIGH = -4309,
	/** MPD: measured duty >= 179 at BOTH extremes — the level is too LOW for the comparator */
	OPTIC_STATUS_MPD_LEVEL_TOO_LOW = -4310,
	/*@* APD interpolation failed (7.5.1 optic_search_apd_saturation @0x65f0) */
	OPTIC_STATUS_IPOL_APD = -4602,
	/*@* APD table error.
	    #FAITHFUL 999zzzm (#205, now SETTLED): 7.5.1 returns -4603 here, not -4311.
	    optic_search_apd_saturation @0x6610 `addiu $2,$zero,-0x11fb`, reached through
	    `j 0x6614` whose sibling arm at 0x660c is the plain -1. Its guard is the
	    VAPD-table-read flag (`lw $2,0x7c4($4)` / `beqz`), which matches this name.
	    Counted over the whole oracle module: -0x11fb occurs ONCE and -0x10d7 (=-4311)
	    occurs ZERO times. Controls for that count: -0xfa2 = 34 hits, a nonsense code
	    = 0 hits, so the instrument discriminates. */
	OPTIC_STATUS_APD_TBL = -4603,
	/*@* APD regulation error.
	    #FAITHFUL 999zzzm (#205): 7.5.1 returns -4604, not -4312.
	    optic_dcdc_apd_voltage_set @0x1295c `addiu $2,$zero,-0x11fc`, in the DELAY SLOT
	    of `j 0x12974` and immediately after the ±0x200 vapd nudge. -0x11fc occurs once
	    in the oracle; -0x10d8 (=-4312) occurs zero times.
	    ⚠ BOTH of these escape to userland through cal_function_table slot 44
	    (cal_dcdc_apd_voltage_set tail-calls optic_dcdc_apd_voltage_set), and that ioctl
	    IS issued by stock userland — so this was a code stock can never emit being
	    handed to a daemon that classifies codes. No call site needs editing: every
	    return uses the enumerator, not the literal. */
	OPTIC_STATUS_REGULATION = -4604,

	/*@ 999l / #192 — THE 7.5.1 MPD SWEEP-ENGINE STATUS BLOCK, 4313..4317.
	   4.5.0's enum stops at -4312; 7.5.1 extends it and the literals below are read
	   straight off the oracle's instruction stream, not inferred from a name:
	     +0x10d9 = +4313  optic_mpd_p_calibration  "gain correction not possible"
	     -0x10da = -4314  optic_mpd_p_calibration / optic_mpd_cfr_calibration
	     -0x10db = -4315  optic_mpd_mpd_calibration  "offset not found"
	     +0x10dc = +4316  optic_mpd_integration, swallowed by bosa_dualloop_ctrl
	     -0x10dd = -4317  optic_ll_mpd_level_search_fine  "no level found"
	   ⚠⚠ FOUR OF THE FIVE ARE POSITIVE OR MIXED-SIGN, AND THAT IS NOT A TYPO.
	     This enum ALREADY has positive members (4304/4305/4306 above), so "an
	     optic_errorcode is negative" is false and a search for a NEGATIVE literal
	     will miss them — which is exactly how a decode of optic_mpd_integration
	     concluded +4316 was "not a member of the optic_errorcode family".
	   ⚠ ONLY -4317 HAS A CONSUMER IN THIS PATCH.  The other four are declared here
	     so the calibration engine lands against a settled enum instead of
	     renumbering it under itself; each is unreferenced until its function lands.
	   ⛔ DO NOT RENUMBER THESE.  They are wire-visible: stock omcid/ocal read the
	     7.5.1 values, so a different number is a userland-visible ABI bug. */
	/** Gain correction not possible (soft, non-fatal — optic_bosa_init tolerates it) */
	OPTIC_STATUS_MPD_GAIN_CORR_IMPOSSIBLE = 4313,
	/** Current reference level not found */
	OPTIC_STATUS_MPD_REF_LEVEL_NOT_FOUND = -4314,
	/** MPD offset not found */
	OPTIC_STATUS_MPD_OFFSET_NOT_FOUND = -4315,
	/** biasmod_learn reported something; the dual-loop caller treats it as non-fatal */
	OPTIC_STATUS_MPD_LEARN_REPORTED = 4316,
	/** The fine-index sweep ran off max_index without crossing both thresholds */
	OPTIC_STATUS_MPD_LEVEL_NOT_FOUND = -4317,

	/*@ #183, patch 880 — the two arithmetic-overflow codes optic_mult_i32 reports. Both were
	   ABSENT from our tree; the literals are the oracle's, read off the instruction stream:
	     -0x1261 = -4705  @0x3f14, logged with "multiplication overflow in %s/%s #%d"
	     -0x1260 = -4704  @0x3f50, logged with "mult sign loss in %s/%s #%d"
	   Both strings resolved by RELOCATION SYMBOL INDEX ($LC5 -> .rodata.str1.4+0xe24,
	   $LC6 -> +0xe4c), never by a name grep — `$LC` labels repeat once per translation unit.
	   ⚠ Both are logged at optic_debug_print level 2 = ERR, so they PRINT at the default
	   onu_debug_lvl. That is why their absence is evidence and why silently wrapping was wrong. */
	/** 32-bit multiplication overflowed */
	OPTIC_STATUS_MULT_OVERFLOW = -4705,
	/** multiplication result lost its sign on negation */
	OPTIC_STATUS_MULT_SIGN_LOSS = -4704,

	/*@ #193, patch 910 — THE REST OF 7.5.1's CHECKED-ARITHMETIC ERROR SET. Patch 880 landed
	   only the two MULTIPLY codes; the DIVIDE and SHIFT helpers report five more, and all
	   five were ABSENT. Literals read off the instruction stream, message text is the
	   oracle's own `.rodata`:
	     -0x125d = -4701  optic_div_round_{u32,i32} @0x42c4/@0x40f4, optic_div_unround_i32
	                      @0x40b8   "division by zero in %s/%s #%d"      (4 sites)
	     -0x125e = -4702  optic_div_round_i32 @0x4208 "div sign loss in %s/%s #%d"  (1 site)
	     -0x125f = -4703  optic_div_round_{u32,i32} @0x4310/@0x4184/@0x41a0
	                      "division overflow in %s/%s #%d"                          (3 sites)
	     -0x1262 = -4706  optic_shift_{i32,u32} @0x3dd0/@0x3e84 "shift sign loss ..."(2 sites)
	     -0x1263 = -4707  optic_shift_{i32,u32} @0x3d8c/@0x3e3c "shift overflow ..." (2 sites)
	   ⚠ All are logged at optic_debug_print level 2 = ERR, and mod_optic's default level
	   PRINTS WRN (measured r144), so ERR certainly prints. Their absence IS evidence.
	   ⭐ The numbering is a coherent block: 4701-4703 divide, 4704-4705 multiply,
	   4706-4707 shift. Nothing was guessed — every literal has a quoted instruction. */
	/** divisor was zero */
	OPTIC_STATUS_DIV_BY_ZERO = -4701,
	/** quotient lost its sign on negation */
	OPTIC_STATUS_DIV_SIGN_LOSS = -4702,
	/** quotient * divisor did not reproduce the dividend */
	OPTIC_STATUS_DIV_OVERFLOW = -4703,
	/** shift result lost its sign on negation */
	OPTIC_STATUS_SHIFT_SIGN_LOSS = -4706,
	/** left shift discarded significant bits */
	OPTIC_STATUS_SHIFT_OVERFLOW = -4707,

	/** Level/offset DAC saturation */
	OPTIC_STATUS_RXDAC_SATURATION = -4401,

	/** DCDC APD sw ramp needed */
	OPTIC_STATUS_DCDC_APD_RAMP = 4501,
	/** DCDC APD target voltage reached */
	OPTIC_STATUS_DCDC_APD_CHANGE= 4502,
	/** DCDC APD target voltage wait for ramp step */
	OPTIC_STATUS_DCDC_APD_RAMP_WAIT = 4503,
	/*@* DCDC APD voltage outside [vapd_min, vapd_max].
	    999g / #192.  THE NUMERIC VALUE IS THE REQUIREMENT AND THE IDENTIFIER IS OURS:
	    7.5.1 returns the literal -0x1198 = -4504 from optic_rangecheck_apd_dcdc
	    @0x12ba0, and that literal occurs EXACTLY ONCE in the whole oracle module, so
	    it is this check's private code.  mod_optic ships no error-name table, so no
	    vendor spelling is recoverable; stock userland reads the NUMBER.
	    ⚠ NEGATIVE, unlike the three 45xx codes above.  Those are POSITIVE
	      informational statuses (ramp needed / target reached / wait); this is an
	      error.  Mixed signs inside one group is our header's existing convention
	      (see OPTIC_STATUS_RXDAC_SATURATION = -4401 immediately above them).
	    ⚠ REPLACES OPTIC_STATUS_RANGE_APD (-4309) at the single site that returned it.
	      -4309 is the 4.5.0 numbering; 7.5.1 moved this error into the DCDC/APD
	      group.  The -4309 enumerator is deliberately KEPT (it documents the
	      lineage) but nothing returns it now. */
	OPTIC_STATUS_DCDC_APD_RANGE = -4504,

	/*@ 7.5.1 CALIBRATION/DEBUG FAMILY (48xx) -- #192, patch 997. Two literals our enum
	   never received. THE NUMERIC VALUE IS THE REQUIREMENT AND THE IDENTIFIER IS OURS:
	   mod_optic ships no error-name table, so no vendor spelling is recoverable from the
	   binary for either code. Stock userland reads the NUMBERS.
	   ⚠ Do NOT substitute a -47xx or -4014 because it "looks close" -- those are the
	     checked-arithmetic helpers and they mean something else entirely.
	   ❗ -4802 occurs 5x in the oracle (`addiu $N, $zero, -0x12c2`); the first consumer
	     ported is optic_init_mpdcf's config_read gate (@0x2348).
	   ⭐ +4801 IS POSITIVE, and that is not a typo -- it is a STATUS, not a failure,
	     returned by cal_dbg_cfratio_set / cal_dbg_scalefactor_set when the calibration
	     debug flag (ctrl+0x77c) is 0. Both are ported (#476 note); the member landed with its
	     sibling because the header is open and because the sign is the thing a later
	     transcriber would get wrong. Our enum already carries positive members
	     (4004/4005/4011/4012/4017/4501-4503), so this is the established shape. */
	/** a config the calibration step depends on has not been read yet */
	OPTIC_STATUS_CAL_CONFIG_INCOMPLETE = -4802,
	/** calibration debug mode is disabled, so the debug setter did nothing */
	OPTIC_STATUS_CAL_DEBUG_DISABLED = 4801,

	/* ⭐ +4505 -- POSITIVE, a STATUS not a failure, and it belongs to the 45xx DCDC_APD family
	   alongside 4501/4502/4503/-4504 above. Read from the bytes in BOTH consumers:
	     cal_vapd_table_set  106e4 lw $4,0x644($3) / 106e8 beqz $4 / 106ec addiu $2,$zero,0x1199
	     cal_vapd_table_get  10e24 lw $3,0x644($2) / 10e28 bnez $3 / 10e4c addiu $2,$zero,0x1199
	   Immediate bit 15 is clear, so it is 0x00001199 = 4505 and NOT a negated form; the module
	   contains no -0x1199 anywhere. The oracle's own string for the condition is
	   "VAPD not enabled", which is what names this member.
	   ⚠ THE NUMERIC VALUE IS THE REQUIREMENT AND THE IDENTIFIER IS OURS -- mod_optic ships no
	     error-name table, so no vendor spelling is recoverable. Stock userland reads the NUMBER. */
	/** the APD DC/DC converter is disabled, so the VAPD table verb did nothing */
	OPTIC_STATUS_DCDC_APD_DISABLED = 4505,


#if 0
   /* GOI specific errors */
   /** Invalid function parameter */
   OPTIC_STATUS_INVALID_CTL
   /** The operation is not supported by hardware */
   OPTIC_STATUS_NO_SUPPORT
   /** Timeout */
   OPTIC_STATUS_TIMEOUT
   /** Counter overflow */
   OPTIC_STATUS_COUNTER_ERR
   /** Resource not available */
   OPTIC_STATUS_NOT_AVAILABLE
   /** Self-test failure or similar */
   OPTIC_STATUS_SELF_TEST_FAIL
   /** Self-test failure or similar */
   OPTIC_STATUS_CALIBRATION_FAIL
#endif

};

/*! @} */

/*! @} */

EXTERN_C_END

#endif /* _drv_optic_error_h_ */
