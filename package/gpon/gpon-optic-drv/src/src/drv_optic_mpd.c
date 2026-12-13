/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/

/** \file
   Device Driver, MPD Interface - Implementation
*/

/** \addtogroup MAPI_REFERENCE_GOI_INTERNAL Optical Interface API Reference - Internal
   @{
*/

/** \defgroup OPTIC_MPD_INTERNAL MPD Interface - Internal
   @{
*/

#include "drv_optic_api.h"
#include "drv_optic_common.h"
#include "drv_optic_mpd_interface.h"
#include "drv_optic_mpd.h"

#include "drv_optic_calc.h"
#include "drv_optic_ll_mpd.h"
#include "drv_optic_ll_bert.h"
/*@ #FAITHFUL-999zzzze1: optic_target_level_find calls optic_ll_tx_path_bert_get to learn
   whether BERT was already running, so it can leave it as it found it. */
#include "drv_optic_ll_tx.h"
#include "drv_optic_ll_dcdc_apd.h"
#include "drv_optic_ll_int.h"

/*@* The 7.5.1 FIO_MPD_CFG_SET/GET payload is EXACTLY 100 bytes. The stock uClibc
    userland (ocal, optic) is byte-compiled against that; a silent size change
    here re-creates the -4001 bug in a form nothing would flag. mpd_cfg_get in the
    oracle memsets 0x64 bytes @0xa534, which is where the 100 comes from. */
typedef char optic_mpd_config_is_100_bytes[
	(sizeof(struct optic_mpd_config) == 100) ? 1 : -1];
/*@ #FAITHFUL-999zzzzzzzzzzg9: mpd_cfg_set walks gain banks and power levels in ONE 3-iteration loop as the oracle does
   (@0xc918 `bne $7,$13(=3)`), so the two bounds must agree. */
typedef char optic_mpd_cfg_loop_bounds_agree[
	(OPTIC_MPD_WIRE_GAINBANKS == 3 && OPTIC_POWERLEVEL_MAX == 3) ? 1 : -1];

/*@ #FAITHFUL-999zzzzzzzzzzi1 (W380 C6b): the DEFAULT_A12/A21 BIASMAX/MODMAX macros went with optic_mpd_biasmod_max_set,
   their only user.  OPTIC_CALC_BIASMAX/MODMAX (drv_optic_calc.h) are the single source, as the oracle's
   converters hard-code 78/95 (@0x5eec/@0x6104). */
/**
   Read MPD configuration data into the context.
*/
enum optic_errorcode mpd_cfg_set ( struct optic_device *p_dev,
                                   const struct optic_mpd_config *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	struct optic_config_monitor *monitor = &(p_ctrl->config.monitor);
	uint8_t gb, pl;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	/*@ #FAITHFUL-999zzzzzzzzzzg9 (W329 O1-§2): ORACLE mpd_cfg_set @0xc824 (436 B) is ONE fused 3-iteration loop
	   (`bne $7,$13(=3)` @0xc918) -- three gain banks AND three power levels walk together, in
	   this order per i: tia_gain_selector check (`sltiu 4` @0xc85c -> -0xfa1) + store + quality;
	   cal_current check (`addiu -2`/`sltiu 2` @0xc888 -> -0xfa1) + store + quality; then the
	   16-bit scalefactor_mod[i] (`lbu 6`/`lbu 7`/`sll 8`/`or` @0xc8a0-0xc8ac) is tested
	   `beqz $9,0xc9c4` @0xc8b0 -> -0xfae (-4014) with NOTHING further stored for that or any
	   later index; only then the per-level stores (@0xc8b8 on). Ours ran two loops and stored a
	   zero scalefactor_mod unconditionally, then advanced the FSM -- every later
	   optic_calc_reg2mod on that level divided by it (the W314/W317 division-by-zero class,
	   -4701 + a repeating ERR line where stock has one clean rejection). Fusing also restores the
	   oracle's precedence (-4014 on index 0 wins over -4001 on index 2). Wire size is asserted
	   elsewhere (optic_mpd_config_is_100_bytes); the loop bounds are pinned equal at file scope above. */
	for (gb = 0; gb < OPTIC_MPD_WIRE_GAINBANKS; gb++) {
		pl = gb;
		if (param->tia_gain_selector[gb] > 3)
			return OPTIC_STATUS_POOR;		/*@ @0xc85c -> @0xc878, -4001 */

		monitor->tia_gain_selector[gb] = param->tia_gain_selector[gb];
		monitor->tia_gain_selector_quality[gb]  = OPTIC_QUALITY_CONFIG;

		/*@ The 7.5.1 oracle accepts ONLY 100uA/1mA here: @0xc888 it does
		   `addiu -2` then `sltiu 2`, i.e. (cal_current - 2) < 2. 4.5.0 also
		   allowed OFF/OPEN. Stock sends "3 3 2" so both would pass -- this is
		   tightened for faithfulness, it is NOT what caused -4001. */
		if ((param->cal_current[gb] != OPTIC_CAL_100UA) &&
		    (param->cal_current[gb] != OPTIC_CAL_1MA))
			return OPTIC_STATUS_POOR;

		monitor->cal_current[gb]         = param->cal_current[gb];
		monitor->cal_current_quality[gb] = OPTIC_QUALITY_CONFIG;

		if (param->scalefactor_mod[pl] == 0)
			return OPTIC_STATUS_INVAL;		/*@ @0xc8b0 -> @0xc9c4, -4014 */
		monitor->scalefactor_mod[pl]  = param->scalefactor_mod[pl];

		/*@ 999zzzzzzzzzzl8: 16-bit stores, oracle `sh` @0xc8c8/0xc8d4/0xc8e0/0xc8ec */
		monitor->dcal_ref_p0[pl]      = (int16_t) param->dcal_ref_p0[pl];
		monitor->dcal_ref_p1[pl]      = (int16_t) param->dcal_ref_p1[pl];
		monitor->dref_p0[pl]          = (int16_t) param->dref_p0[pl];
		monitor->dref_p1[pl]          = (int16_t) param->dref_p1[pl];
		monitor->dref_quality[pl]     = OPTIC_QUALITY_CONFIG;

		monitor->mpd_xt[pl]           = param->mpd_xt[pl];
		monitor->imodref[pl]          = param->imodref[pl];
	}

	monitor->powersave         = param->powersave;

	/*@ the wire word, unchanged (oracle `sw $2,0x6f0($16)` @0xc93c; 999zzzzzzzzzzl1) */
	monitor->rogue_interburst = param->rogue_interburst;
	/*@ oracle @0xc938: `sw $zero, 0x6f4($16)` -- SET always forces 0, GET returns
	   whatever is stored. ocal has no monitor.rogue_onu_intraburst to send. */
	monitor->rogue_intraburst = 0;

	monitor->old_cal_dualloop_reg = param->old_cal_dualloop_reg;
	monitor->old_cal_offset_subst = param->old_cal_offset_subst;
	monitor->old_gain_correction  = param->old_gain_correction;
	monitor->old_cal_fcsi_bfd_reg = param->old_cal_fcsi_bfd_reg;

	/*@ #FAITHFUL-999zzzzzzzzzzi1 (W380 B3/C3): ctrl+0x5c8 = (in[0x4c] != 1) -- oracle `xori $2,$2,0x1' @0xc95c,
	   `sltu $2,$zero,$2' @0xc960, `sw $2,0x5c8($16)' @0xc974.  ctrl+0x5c8 is OUR calibrate.p1_delta_offset
	   (trimming word 3: cal_mpd_trimming_set/get map wire words 0..4 to 0x5b8/0x5bc/0x5c0/0x5c8/0x5cc), read
	   by optic_mpd_mpd_calibration @0xae10 and optic_mpd_p_calibration @0xaff8 -- our two phase gates on
	   p1_delta_offset.  So an old calibration (old_cal_offset_subst == ON) switches the second, TIA-open
	   measurement OFF.  cal_mpd_trimming_set stores the same cell RAW; that asymmetry is the oracle's.
	   ⚠ PLACEMENT: before the config_read test below, because the oracle's store precedes the `bnez'
	     @0xc978 -- a repeat call re-derives it too.  With stock ocal ("0 0 0 0") the result is 1, the
	     optic_ctrl_reset seed, so a stock bring-up is unchanged. */
	p_ctrl->calibrate.p1_delta_offset =
		(param->old_cal_offset_subst != OPTIC_ENABLE) ? 1 : 0;

	/*@ #FAITHFUL-999zzzzzzzzzzi1 (W380 C3): the cid_size_p0/p1 = 8 and cid_match_all_p0/p1 = false seeds that stood here
	   are GONE.  Nothing in the tree reads any of the four (optic_ll_mpd_init writes the two hard-coded
	   dual-loop presets, drv_optic_ll_mpd.c), so they were dead stores, and the oracle's post-loop
	   (@0xc920-0xc97c) has no counterpart of the u16 0x0808 our build merged them into.  The members stay
	   (zero from .bss) so no field moves.  cid_mask_p0/p1 were never seeded and still are not. */
	/*@ ratio_coarse_fine is no longer configured: 7.5.1 MEASURES the coarse/fine
	   ratio (produced by optic_ll_mpd_cfratio_{mpd,p}_find and by optic_init_mpdcf,
	   reported as coarse_fine_ratio_mpd by cal_mpd_offset_find). Leaving this WIRE
	   field 0 = "not calibrated yet", the faithful initial state.
	   🔴 CORRECTED BY PATCH 997: this comment used to say the measured ratio lives
	     at "ctrl+0x77c, zeroed by optic_ctrl_reset". The zeroing is real but the
	     field is not a ratio -- ctrl+0x77c is the calibration DEBUG-MODE enable flag
	     (uint32_t; ours is config.debug_mode). The measured ratios live at
	     ctrl+0x514/0x51a/0x520 as three uint16_t[3] arrays, and ours is
	     optic_control::coarse_fine_ratio_mpd. Two files carried this same wrong
	     offset; both are fixed together, because a claim that survives in one copy is
	     the one the next reader finds. */

	/*@ 🔴🔴 #FAITHFUL (W50 MPD SELF-BLOCK): ON A REPEAT CALL THE ORACLE TAIL-CALLS
	   optic_mpd_init AND RETURNS ITS RC. It does NOT re-run optic_init_mpdcf and does NOT demote
	   the FSM. We did both, unconditionally, and never called optic_mpd_init here at all.
	     ORACLE mpd_cfg_set @0xc824, decoded end to end:
	       c924  lw    $4, 0x7e0($16)      ; config_read[MPD] -- loaded EARLY (GCC scheduling)
	       c978  bnez  $4, 0xc9a8          ; already configured -> the skip path
	       c97c  sw    $3, 0x704($16)      ; DELAY SLOT: a config field store, runs on BOTH arms
	     -- first-call path --
	       c980  addiu $2, $zero, 0x1
	       c988  addiu $5, $zero, 0x3      ; a1 = 3 = OPTIC_POWERLEVEL_MAX
	       c98c  jal   optic_init_mpdcf    [R_MIPS_26]
	       c990  sw    $2, 0x7e0($16)      ; DELAY SLOT: the flag lands BEFORE the callee runs
	       c998  jal   optic_state_set     [R_MIPS_26]
	       c99c  addiu $5, $zero, 0x2      ; DELAY SLOT: a1 = 2 = OPTIC_STATE_CONFIG
	       c9a4  move  $2, $zero           ; return 0
	     -- repeat-call path (0xc9a8) --
	       c9a8  lw    $ra, 0x14($sp)      ; epilogue FIRST ...
	       c9ac  move  $4, $16             ; a0 = ctrl
	       c9b4  j     optic_mpd_init      [R_MIPS_26]   <<< TAIL CALL, so its rc IS the return
	       c9b8  addiu $sp, $sp, 0x18      ; DELAY SLOT: stack teardown
	   ⭐ THE TAIL CALL IS THE FINDING, and it is why this is not just "add a guard". A `j` to a
	   relocated symbol after the epilogue is a TAIL CALL, not a jump within the function: the
	   callee returns straight to OUR caller, so `optic_mpd_init`'s error code reaches userland.
	   Reading `c9a8` as "the guard returns early" would have dropped a whole call AND turned a
	   propagated rc into a silent success.
	   ⚠ PLACEMENT: this guard sits AFTER the config-field copying and BEFORE the flag store, and
	   both halves matter. The oracle's field stores all precede the `bnez` (one is in its DELAY
	   SLOT, so it runs on both arms), so a repeat call still LANDS THE NEW CONFIG -- it just does
	   not re-init or re-enter CONFIG. And the flag must be read before we set it, or the guard
	   would block on the value it just wrote.
	   ⚠ config_read[MPD] is index **4**: enum optic_configtype = GOI 0, RANGE 1, FCSI 2, MM 3,
	   MPD 4 -- matching the oracle's ctrl+0x7e0 given the array base 0x7d0 and 4-byte entries
	   (0x7d0 + 4*4 = 0x7e0). Verified, not assumed.
	   ⭐ WHY IT MATTERS: `mpd_cfg_set` is one of the eight handlers that can demote the FSM out of
	   RUN, and a demotion auto-advances to state 4 where goi_init_ctrl calls optic_mm_init -- the
	   module's SOLE clearer of the measurement walk. So an unguarded repeat call wipes the whole
	   measurement accumulator, which is exactly the cycle 999zzzz8 fixed for the other four. */
	if (p_ctrl->state.config_read[OPTIC_CONFIGTYPE_MPD] != false)
		return optic_mpd_init ( p_ctrl );

	/* ready to read tables & read configs */
	p_ctrl->state.config_read[OPTIC_CONFIGTYPE_MPD] = true;
	/*@ 7.5.1 mpd_cfg_set @0xc7ec: `jal optic_init_mpdcf` @0xc98c, mode 3 from
	   `addiu $5,$zero,0x3` @0xc988. #192, patch 998.
	   🔴🔴 THE DELAY SLOT IS WHAT DECIDES THE ORDER HERE, AND READING TOP-DOWN GETS IT
	     BACKWARDS. The oracle's `sw $2, 0x7e0($16)` -- config_read[MPD] = 1 -- sits in the
	     DELAY SLOT of the jal @0xc990, i.e. AFTER the call instruction in address order but
	     EXECUTED BEFORE the callee's first instruction. A transcriber reading straight down
	     would put the assignment after the call, optic_init_mpdcf's own gate would find
	     config_read[MPD] still clear, and it would return -4802 having done nothing --
	     invisibly, because the rc is discarded. §MIPS traps: a delay slot belongs to the
	     branch, not to the code around it.
	   ⚠ rc DISCARDED to match the oracle (no `beqz $2`/`bnez $2` follows). */
	(void) optic_init_mpdcf ( p_ctrl, OPTIC_POWERLEVEL_MAX );
	optic_state_set ( p_ctrl, OPTIC_STATE_CONFIG );

	return OPTIC_STATUS_OK;
}

/**
   Returns MPD configuration.
*/
enum optic_errorcode mpd_cfg_get ( struct optic_device *p_dev,
				   struct optic_mpd_config *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	struct optic_config_monitor *monitor = &(p_ctrl->config.monitor);
	uint8_t gb, pl;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	memset ( param, 0, sizeof(struct optic_mpd_config) );

	/* monitor -- THREE gain banks on the 7.5.1 wire, not OPTIC_GAINBANK_MAX(4) */
	for (gb=0; gb<OPTIC_MPD_WIRE_GAINBANKS; gb++) {
		param->tia_gain_selector[gb] = monitor->tia_gain_selector[gb];
		param->cal_current[gb]       = monitor->cal_current[gb];
	}

	for (pl=0; pl<OPTIC_POWERLEVEL_MAX; pl++) {
		param->scalefactor_mod[pl]  = monitor->scalefactor_mod[pl];

		param->dcal_ref_p0[pl]      = monitor->dcal_ref_p0[pl];
		param->dcal_ref_p1[pl]      = monitor->dcal_ref_p1[pl];
		param->dref_p0[pl]          = monitor->dref_p0[pl];
		param->dref_p1[pl]          = monitor->dref_p1[pl];

		param->mpd_xt[pl]           = monitor->mpd_xt[pl];
		param->imodref[pl]          = monitor->imodref[pl];
	}

	param->powersave         = monitor->powersave;

	param->rogue_interburst  = monitor->rogue_interburst;
	param->rogue_intraburst  = monitor->rogue_intraburst;

	param->old_cal_dualloop_reg = monitor->old_cal_dualloop_reg;
	param->old_cal_offset_subst = monitor->old_cal_offset_subst;
	param->old_gain_correction  = monitor->old_gain_correction;
	param->old_cal_fcsi_bfd_reg = monitor->old_cal_fcsi_bfd_reg;

	return OPTIC_STATUS_OK;
}

/**
   Returns MPD trace register.
*/
enum optic_errorcode mpd_trace_get ( struct optic_device *p_dev,
			             struct optic_mpd_trace *param )

{
	(void) p_dev;

 	if (param == NULL)
		return OPTIC_STATUS_ERR;

	memset ( param, 0, sizeof(struct optic_mpd_trace) );

	return optic_ll_mpd_trace_get ( &(param->correlator_trace_p0),
					&(param->correlator_trace_p1),
					&(param->trace_pattern_p0),
					&(param->trace_pattern_p1) );
}

/* ----------------------------- NON IOCTL ---------------------------------- */

enum optic_errorcode optic_mpd_init ( struct optic_control *p_ctrl )
{
	enum optic_errorcode ret;
	struct optic_config_monitor *p_mon = &(p_ctrl->config.monitor);

	/*@ #FAITHFUL-999zzzzzzzzzzi1 (W380 B6/C6c1): `sh $zero,0x90c($4)' @0xc6f4 sits in the DELAY SLOT of the first
	   test, so it runs on EVERY call, the -4016 exits included.  ctrl+0x90c is ONE u16 cell: the wire
	   comp_reads (mpd_param_set's `sh' @0xa504) whose LOW byte, 0x90d, is optic_ll_mpd_level_find's
	   settle argument (16 `lbu 0x90d' readers).  Ours keeps the two halves as mpd_comp_reads and
	   calibrate.mpd_settle, so both are cleared. */
	p_ctrl->mpd_comp_reads = 0;
	p_ctrl->calibrate.mpd_settle = 0;

	/*@ check invalid parameter
	   #FAITHFUL-999zzzzzzzzzzi1 (W380 C6b): against the CONSTANTS, as the oracle does (`sltiu 0x5f' @0xc704 on
	   imod - 1, `sltiu 0x4f' @0xc70c on ibias).  optic_mpd_biasmod_max_set, which stored 78/95 into
	   monitor.bias_max/mod_max here on every entry, is deleted: the oracle stores neither (its 332-byte
	   span writes only 0x90c, 0x5b0 and 0x5b2), and its converters carry the constants themselves. */
	if ((p_mon->oc_ibias_thr == 0) || (p_mon->oc_imod_thr == 0) ||
	    (p_mon->oc_ibias_thr > OPTIC_CALC_BIASMAX) ||
	    (p_mon->oc_imod_thr > OPTIC_CALC_MODMAX)) {
		return OPTIC_STATUS_INVAL_OCTHR;
	}

	ret = optic_ll_mpd_init (p_mon, p_ctrl->config.bosa.loop_mode);
	if (ret != OPTIC_STATUS_OK)
		return ret;

	/*@ #FAITHFUL-999zzzzzzzzzzi1 (W380 C6c2): oracle @0xc72c-0xc744, `lhu 0x6ca' / `lhu 0x6d0' then `sh 0x5b0' /
	   `sh 0x5b2': the digit codewords are RE-SEEDED from the P0/P1 reference codewords of slot [0] (a
	   FIXED offset, not [powerlevel]) on every successful init.  Ours never did, so until the first
	   optic_mpd_p_calibration -- and on its fallback paths, which reuse the stored codeword -- the
	   codeword read 0 where stock reads dref[0], and a re-init (goi_range_cfg_set, a repeat
	   mpd_cfg_set, optic_bosa_init) kept a stale value where stock re-seeds it.
	   (int16_t): the oracle's cell is 16 bits wide and its readers load it with `lh'. */
	p_ctrl->calibrate.digit_codeword_p0 = (int16_t) p_mon->dref_p0[0];
	p_ctrl->calibrate.digit_codeword_p1 = (int16_t) p_mon->dref_p1[0];

	/*@ 991 (#193) — THE OVL THRESHOLD CHAIN LIVES HERE, one layer UP from where our tree
	   used to compute it. Oracle optic_mpd_init @0xc6d8 makes exactly these four conversions
	   and then calls optic_ll_mpd_thresholds_set; the three PMA threshold registers have NO
	   other writer in the whole module.
	   🔴 WHAT THIS REPLACES WAS MEASURABLY WRONG ON HARDWARE. drv_optic_ll_mpd.c computed the
	   thresholds with `oc_ibias_thr * 2^11 / bias_max`, and `2^11` is C's XOR, not
	   exponentiation: with `*` and `/` binding tighter it parses as `(a*2) ^ (11/b)`, i.e.
	   `a*2` once 11/78 truncates to 0. The r148 clone read PMA+0x180 = 0x00078140, giving
	   BIAS_THR = 120 and MODULATION_THR = 160 where the comment beside the code states the
	   intended 1575 and 945 — the bias over-current alarm threshold was 13x too low while the
	   measured bias DAC current was 2263. The oracle computes none of that arithmetic: it
	   passes the currents as 8.8 fixed point and lets the converters do the fuse-derived
	   conversion, which is what the four calls below do.

	   ⭐ THE SUM THRESHOLD IS HALVED AS AN INTEGER, then shifted to 8.8 — our own comment's
	   "the configured sum current needs to be divided equally in Bias and Modulation part".
	   #FAITHFUL-999zzzzzzzzzzj0 (W387 §5): 7.5.1 emits `sll 7' + `andi 0xff00' (@0xc788/0xc790,
	   @0xc7b0/0xc7bc) = (x >> 1) << 8, which DROPS bit 0. A bare `x << 7' keeps it (0xff80) and
	   read 0.5 mA high on both sum inputs for an odd threshold.
	   ⭐ COEFFICIENTS 72 AND 88 come from the oracle's shift/add chain @0xc7cc-0xc7f4
	   (out1: sll3 + sll6 = x72; out0: sll4-sll2-x = x11, then sll3 = x88), with the final
	   `addu $6,$6,$2` @0xc7f4 sitting in the delay slot of the call. Our old comment said the
	   modulation coefficient was 122; the oracle says 88.

	   🔴🔴 gain_dac_BIAS IS PASSED TO BOTH mod2reg CALLS ON PURPOSE — DO NOT "FIX" IT TO
	   gain_dac_drive. All 14 converter call sites in the oracle were enumerated: the bias
	   family uses ctrl+0x609 (gain_dac_bias) 8/8, the mod family uses ctrl+0x608
	   (gain_dac_drive) 5/7, and the ONLY two exceptions in the entire module are these two
	   mod2reg calls, both `lbu $4,0x609($16)` (raw 92 04 06 09) @0xc758 and @0xc79c, with zero
	   uses of 0x608 anywhere in optic_mpd_init. Our other mod2reg sites correctly pass
	   gain_dac_drive, which is exactly why the natural thing to write here would be wrong.

	   ⚠ BENCH_DEVIATION, deliberate and labelled: the four output locals are PRE-ZEROED and
	   the return codes are checked. The oracle discards all four and reads its stack slots
	   unconditionally, while the converters do not write their out-param on most error paths
	   (3 of 4 in bias2reg, 4 of 5 in mod2reg) — so stock can feed uninitialised stack into the
	   threshold registers. Reproducing that faithfully would put indeterminate values into a
	   laser over-current alarm. Same call already made for optic_ll_fuse_format_get's `w`. */
	{
		struct optic_fuses *p_fus = &(p_ctrl->config.fuses);
		enum optic_powerlevel pl = p_ctrl->calibrate.powerlevel;
		uint16_t d_ibias = 0, d_imod = 0, d_sum_bias = 0, d_sum_mod = 0;
		uint16_t sf;

		/*@ #FAITHFUL-999zzzzzzzzzzi1 (W380 C6a): NO powerlevel check, as in 7.5.1 (`lw $2,0x558' @0xc750/@0xc794
		   indexes 0x6b8 + 2*pl unguarded).  Same invariant 999zzzzzzzzzzi0 relied on for
		   optic_mpd_biasmod_update/learn (W377 item 7): the only non-zero writer of calibrate.powerlevel,
		   optic_bosa_powerlevel_set, rejects >= OPTIC_POWERLEVEL_MAX (-4014; oracle `sltiu 3' @0xfc78),
		   and the other writer is optic_ctrl_reset's zero.  The -1 that stood here was unreachable, and
		   it is a code the oracle cannot return from this function. */
		sf = p_mon->scalefactor_mod[pl];

		ret = optic_calc_bias2reg ( p_fus->gain_dac_bias,
					    p_mon->oc_ibias_thr <<
					    OPTIC_FLOAT2INTSHIFT_CURRENT,
					    &d_ibias );
		if (ret != OPTIC_STATUS_OK)
			return ret;

		ret = optic_calc_mod2reg ( p_fus->gain_dac_bias, sf,
					   p_mon->oc_imod_thr <<
					   OPTIC_FLOAT2INTSHIFT_CURRENT,
					   &d_imod );
		if (ret != OPTIC_STATUS_OK)
			return ret;

		ret = optic_calc_bias2reg ( p_fus->gain_dac_bias,
					    (p_mon->oc_ibias_imod_thr >> 1) <<
					    OPTIC_FLOAT2INTSHIFT_CURRENT,
					    &d_sum_bias );
		if (ret != OPTIC_STATUS_OK)
			return ret;

		ret = optic_calc_mod2reg ( p_fus->gain_dac_bias, sf,
					   (p_mon->oc_ibias_imod_thr >> 1) <<
					   OPTIC_FLOAT2INTSHIFT_CURRENT,
					   &d_sum_mod );
		if (ret != OPTIC_STATUS_OK)
			return ret;

		optic_ll_mpd_thresholds_set ( d_ibias, d_imod,
					      (72 * d_sum_bias) +
					      (88 * d_sum_mod) );
	}

	ret = optic_mpd_saturation_set ( p_ctrl,
					 p_ctrl->config.range.ibias_max,
					 p_ctrl->config.range.imod_max );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	return ret;
}

/*@ #FAITHFUL-999zzzzzzzzzze7 (W261, task #350) — THREE 4.5.0 BODIES DELETED HERE:
   `optic_mpd_level_search', `optic_mpd_offset_cancel' and `optic_mpd_ratio_measure'.
   `readelf -sW port_scoping/oracle_751/ko/mod_optic.ko': ALL THREE ABSENT. They were the
   engine behind the ours-only CLI verb `calmcf' (see drv_optic_cli.c) and nothing else
   reached them — measured, not assumed:
     · re_callees --callers on port_scoping/snapshots/mod_optic.r489.ko:
         optic_mpd_ratio_measure  <- cal_mpd_cfratio_find (the verb) only
         optic_mpd_level_search   <- dac_level_search 2x, ratio_measure 1x
         optic_mpd_offset_cancel  <- NONE
     · `readelf -rW' with NO SECTION FILTER (the address-taken class that produced this
       project's false optic_timer_handler DEAD verdict): each of the six functions this
       patch removes has exactly ONE R_MIPS_32 referrer and every one lives in **.rel.pdr**,
       the MIPS procedure-descriptor DEBUG metadata — not a dispatch table. Genuinely dead.
   ⭐ 7.5.1 DOES measure the coarse/fine ratios; it just does it somewhere else, and WE
   ALREADY HAVE THAT PATH: `optic_mpd_ota_calibration' -> `optic_mpd_cfr_calibration'
   (@0xa81c) -> `optic_ll_mpd_cfratio_p_find' (@0x18934, 6 calls) / `..._mpd_find' (@0x18454,
   2 calls). Our `optic_mpd_ota_calibration' has the SAME twelve-caller set as the oracle's
   (re_callees --callers, both modules; the only row that differs is the adjudicated
   optic_ota_recal_work_fn <-> optic_timer_handler pair). So this deletes a duplicate
   algorithm, not a capability. */

/**
	Calibrate the MPD.

	Note: All MPD DAC accessing routines have to block access via dac_lock!

	- coarse / fine DAC offset cancellation for TIA and P1
	- configure gain, iref dependent of power level
	- measure DAC coarse/fine for P0, P1
	- calculate gain_correction = (coarse * ratio + fine) / Dcalref
	  for P0, P1
	- calculate D (digital codeword) for P0, P1
	  D = MPD_resp_corr[Tbosa] * gain_correct * Dref
	- calculate coarse/fine level DAC setting and reconfigure:
	  optic_ll_mpd_codeword_set()
	- NOTE: DUAL LOOP hast to been restarted afterwards

	\return
	- OPTIC_STATUS_OK - MPD successfully calibrated,
	- OPTIC_STATUS_ERR - MPD not calibrated
*/
/*@ #FAITHFUL-999zzzzfc -- optic_mpd_calibrate_level and optic_mpd_codeword_calc DELETED.
   Both were 4.5.0 scaffolding with NO oracle counterpart (`readelf -sW' on
   port_scoping/oracle_751/ko/mod_optic.ko: ABSENT for both) and they shared ZERO callees
   with optic_mpd_ota_calibration, which is what 7.5.1 calls at every one of the sites that
   used to call them. The fan-in patches 999zzzzf6..fb rewired all of those, taking these
   two to ZERO callers.
   ⚠ 'Zero callers' was checked the RIGHT way before deleting, because the obvious probe is
   the one that gets this wrong: `re_callees --callers' counts CALL relocations and reported
   0, but `readelf -rW' with NO SECTION FILTER still showed one R_MIPS_32 apiece -- an
   ADDRESS-TAKEN reference, the exact class that produced this project's false
   optic_timer_handler 'DEAD' verdict. Attributing the section is what settled it: both live
   in **.rel.pdr**, the MIPS procedure-descriptor DEBUG metadata the assembler emits per
   function, not a dispatch table. So they are genuinely unreferenced.
   ⭐ Deleting them is not tidiness: dead code is padding that hides real gaps (folding dead
   branches once made five pre-existing divergences measurable), and leaving two functions
   that LOOK like the OTA calibration but are a different algorithm is an active trap -- the
   'our block IS that function inlined' hypothesis was believed for months. */
/*@ #FAITHFUL-999zzzzzzzzzze7 (W261, task #350) — `optic_mpd_dac_level_search' DELETED. No oracle symbol; its only
   callers were the two bodies removed above. It is also where W255 §4 residual 1 left the
   LAST unfixed copy of the 4x coarse error: it split a codeword with
   OPTIC_FLOAT2INTSHIFT_COARSEFINERATIO (>>11, /2048) where BOTH oracle converters divide by
   512 (`optic_ll_mpd_level_to_cf' @0x186e4, `optic_ll_mpd_cf_to_level' @0x18834). Deleting
   the body is the faithful answer to that residual, not rewriting it onto the converters:
   7.5.1 has no such function to be faithful to. */

/**
	Calibrate the MPD.

	Note: All MPD DAC accessing routines have to block access via dac_lock!

	- coarse / fine DAC offset cancellation for TIA and P1
	- configure gain, iref dependent of power level
	- measure DAC coarse/fine for P0, P1
	- calculate gain_correction = (coarse * ratio + fine) / Dcalref
	  for P0, P1
	- calculate D (digital codeword) for P0, P1
	  D = MPD_resp_corr[Tbosa] * gain_correct * Dref
	- calculate coarse/fine level DAC setting and reconfigure:
	  optic_ll_mpd_codeword_set()
	- NOTE: DUAL LOOP hast to been restarted afterwards

	\return
	- OPTIC_STATUS_OK - MPD successfully calibrated,
	- OPTIC_STATUS_ERR - MPD not calibrated
*/
/* (see the note above) */
/*@*
	calculate from digital codeword D0 / D1 coarse/fine DAC level
	and set corresponding register

	Note: All MPD DAC accessing routines have to block access via dac_lock!
	      This is not done in this routine - so all calling routines
	      have to care about!

	- calculate coarse/fine level DAC setting and reconfigure

	\return
	- OPTIC_STATUS_OK - MPD successfully calibrated,
	- OPTIC_STATUS_ERR - MPD not calibrated
*/

/*@*
   The level-search failure classifier of optic_mpd_actual_levels.
   #FAITHFUL-PORT the ECLASS_P0 / ECLASS_P1 chains (oracle @0xb7a4 and @0xb8e8), which are exact
   mirrors of each other — hence one helper for both, where the oracle emits the chain twice.

   ⚠ THE SENTINEL GOES TO ALL THREE OUTPUTS of the channel, not just one.
   ⚠ THE DEBUG LEVELS ARE THE ORACLE'S AND THEY ARE NOT UNIFORM: the two "level too low/high"
     cases print at level 0 (the QUIETEST), "comparator not counting" at 1, and the catch-all
     "not found" at 2 (ERR).  So only the last is visible at our default level — which makes its
     absence usable evidence and the other three unusable.  Do not normalise them.
   ⚠ IT RETURNS void ON PURPOSE.  The oracle discards the classified code: after this chain it
     falls into the DAC restore and the function ultimately returns 0.  Propagating `err` here
     would change the ABI its two callers depend on.
   ⚠ THE MESSAGE IS ONE WHOLE LITERAL PER ARM AND THE `%s` IS THE *CALLER'S* __func__.
     #FAITHFUL-999zzzzzzzzzzc4.  This helper used to compose `"%s: %s %s"` from __func__ + a
     channel string + a tail, which is the same English through a different `.rodata`: it put
     `optic_mpd_level_sentinel` on the wire where stock puts `optic_mpd_actual_levels`
     (a2 = .rodata+0x894 @0xb838-0xb83c) and it published three literals where stock publishes
     eight.  The oracle emits the chain TWICE, once per channel, each arm selecting a complete
     format — $LC8..$LC11 for P0 (@0xb7b4/0xb7dc/0xb800/0xb820) and $LC12..$LC15 for P1
     (@0xb8f8/0xb928/0xb950/0xb970).  ⇒ index the table by channel, and take `func` from the
     caller so the printed name is the one stock prints.
*/
static const char * const optic_mpd_level_msg[2][4] = {
	{ "%s: P0 level too low",
	  "%s: P0 level too high",
	  "%s: P0 level comparator not counting",
	  "%s: P0 level not found!" },
	{ "%s: P1 level too low",
	  "%s: P1 level too high",
	  "%s: P1 level comparator not counting",
	  "%s: P1 level not found!" },
};

static void optic_mpd_level_sentinel ( const enum optic_errorcode err,
                                       const unsigned int chan,
                                       const char *func,
                                       int16_t *coarse,
                                       int16_t *fine,
                                       int16_t *level )
{
	int16_t sentinel;
	enum optic_debug_levels lvl;
	unsigned int what;

	switch (err) {
	case OPTIC_STATUS_MPD_LEVEL_TOO_LOW:            /* -4310 */
		sentinel = -32700;
		lvl = OPTIC_DBG_MSG;
		what = 0;
		break;
	case OPTIC_STATUS_MPD_LEVEL_TOO_HIGH:           /* -4309 */
		sentinel = 32700;
		lvl = OPTIC_DBG_MSG;
		what = 1;
		break;
	case OPTIC_STATUS_MPD_COMPTIMEOUT:              /* -4302 */
		sentinel = 32767;
		lvl = OPTIC_DBG_WRN;
		what = 2;
		break;
	default:
		sentinel = -32768;
		lvl = OPTIC_DBG_ERR;
		what = 3;
		break;
	}

	*coarse = sentinel;
	*fine = sentinel;
	*level = sentinel;

	optic_debug_print ( lvl, optic_mpd_level_msg[chan][what], func );
}


/*@*
   Measure the ACTUAL P0 and P1 MPD levels, leaving the DACs as they were found.
   #FAITHFUL-PORT 7.5.1 optic_mpd_actual_levels @0xb694 (900 B, frame 0x50, NINE arguments).
   Spec: port_scoping/OPTIC_MPD_ACTUAL_LEVELS_ORACLE_SPEC_2026-08-13.md

   ⛔⛔ NEVER FROM ATOMIC CONTEXT.  It holds an IFXOS MUTEX across two
     optic_ll_mpd_level_find calls, and that function busy-waits for a bounded but
     multi-second worst case (999n).  Stock does exactly this — a mutex is sleepable — which is
     precisely why the mutex must NOT be turned into a spinlock on our side.
   ⚠ THE MUTEX IS ACQUIRED AND RELEASED BY DIFFERENT FUNCTIONS: optic_ll_set_calibration_mode
     takes p_ctrl->access.dac_lock, optic_ll_reset_calibration_mode is the ONLY release site.
     Every exit past the acquire calls the resetter — INCLUDING the acquire's own failure path,
     which is what the oracle does (spec §8.4).  The two dac_get failures return WITHOUT
     releasing, and that is correct rather than a leak: the mutex is not held yet.

   🔴 THE FAILURE MODEL IS A SENTINEL TABLE, NOT AN ERROR RETURN — reproduce it exactly.
     When optic_ll_mpd_level_find fails, this function CLASSIFIES the code, writes a sentinel to
     ALL THREE outputs of that channel, logs, and then CONTINUES NORMALLY — returning 0.  The
     error code is never propagated (the oracle's $18, the only register that survives to the
     return, is never assigned from level_find's result — verified over all five of its writes).
       -4310 (too low)            -> -32700
       -4309 (too high)           -> +32700
       -4302 (comparator silent)  -> +32767   at debug level 1
       anything else              -> -32768   at debug level 2
       channel deselected         -> +32767   silently, and NO DAC restore
     ⚠⚠ +32767 IS AMBIGUOUS BY CONSTRUCTION — it means BOTH "the comparator never counted" and
       "this channel was not selected".  A consumer cannot tell them apart from the output alone.
       That is the oracle's ABI and its two callers depend on it; do not "improve" it.
     ⭐ The sentinels cannot collide with a real result: optic_ll_mpd_level_to_cf clamps both of
       its outputs to [-255, +255], so a legitimate value is always well inside them.

   ⚠ A SKIPPED CHANNEL IS NOT DAC-RESTORED, and a FAILED SEARCH IS.  That asymmetry is correct:
     only the search perturbs the DAC.  Do not tidy the restores into one exit path.
   ⚠ optic_ll_mpd_bfd_calibration_set's return is DISCARDED at both call sites, faithfully.
     Adding a check changes behaviour on a path stock ignores.
   ⚠ ctrl+0x914 (bert_mode) IS A 3-WAY SELECTOR, NOT A BOOLEAN: ==1 skips P0, ==0 skips P1,
     anything else runs BOTH.  Writing it as if/else gets the "run both" case wrong.
   ⚠ The four saved DAC values are read back SIGNED (`lh`).  optic_ll_mpd_dac_set rejects a
     sign-mismatched pair with -4307, so zero-extending here would make the restore fail.
   ⚠ THE OUT POINTERS ARE NOT NULL-CHECKED, faithfully — the oracle dereferences them
     unconditionally once past its gates.
*/
enum optic_errorcode optic_mpd_actual_levels ( struct optic_control *p_ctrl,
                                               const uint32_t bfd_current,
                                               const uint32_t cal_mode,
                                               int16_t *p0_coarse,
                                               int16_t *p0_fine,
                                               int16_t *p0_level,
                                               int16_t *p1_coarse,
                                               int16_t *p1_fine,
                                               int16_t *p1_level )
{
	uint16_t cfr_p0, cfr_p1;
	int16_t dac_p0_c = 0, dac_p0_f = 0, dac_p1_c = 0, dac_p1_f = 0;
	uint32_t cal_state = 0;
	enum optic_errorcode ret;
	enum optic_errorcode held = OPTIC_STATUS_OK;

	/*@ B0..B2 — the cfratio source.  debug_mode selects the ctrl+0x540/0x542 overrides;
	   otherwise the per-powerlevel table (a scalar on our side, see #206). */
	if (p_ctrl->config.debug_mode == true) {
		cfr_p0 = p_ctrl->calibrate.dbg_ratio_p0;
		cfr_p1 = p_ctrl->calibrate.dbg_ratio_p1;
	} else {
		cfr_p0 = p_ctrl->calibrate.ratio_p0[p_ctrl->calibrate.powerlevel];
		cfr_p1 = p_ctrl->calibrate.ratio_p1[p_ctrl->calibrate.powerlevel];
	}

	/* B3..B6 — snapshot both level DACs BEFORE anything perturbs them.
	   ⚠ These take `enum optic_dac_type`, NOT the level_find channel ids. */
	ret = optic_ll_mpd_dac_get ( OPTIC_DAC_P0_LEVEL, &dac_p0_c, &dac_p0_f );
	if (ret != OPTIC_STATUS_OK)
		return ret;             /* no mutex held yet — see the header note */
	ret = optic_ll_mpd_dac_get ( OPTIC_DAC_P1_LEVEL, &dac_p1_c, &dac_p1_f );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	/* B7 — ACQUIRES the mutex. */
	held = optic_ll_set_calibration_mode ( p_ctrl, cal_mode, &cal_state );
	if (held != OPTIC_STATUS_OK)
		goto release;

	/* B9 — return DISCARDED, faithfully. */
	(void) optic_ll_mpd_bfd_calibration_set ( bfd_current );

	/* ---------------- P0 ---------------- */
	if (p_ctrl->bert_mode == 1) {
		/* B26 SKIP_P0 — silent, and NO DAC restore. */
		*p0_coarse = *p0_fine = *p0_level = 32767;
	} else {
		ret = optic_ll_mpd_level_find ( cal_state,
		                                OPTIC_LL_LEVEL_FIND_CH_P0,
		                                cfr_p0, 21,
		                                p_ctrl->calibrate.mpd_settle,
		                                p_ctrl->config.debug_mode,
		                                p0_level );
		if (ret != OPTIC_STATUS_OK) {
			optic_mpd_level_sentinel ( ret, 0, __func__,
			                           p0_coarse, p0_fine, p0_level );
		} else {
			held = optic_ll_mpd_level_to_cf ( *p0_level, cfr_p0,
			                                  p0_coarse, p0_fine );
			if (held != OPTIC_STATUS_OK)
				goto release;
		}

		/* B23 RESTORE_P0 — reached from success AND from every sentinel arm. */
		held = optic_ll_mpd_dac_set ( OPTIC_DAC_P0_LEVEL, dac_p0_c, dac_p0_f );
		if (held != OPTIC_STATUS_OK)
			goto release;
	}

	/* ---------------- P1 ---------------- */
	if (p_ctrl->bert_mode == 0) {
		/* B44 SKIP_P1 — silent, and NO DAC restore. */
		*p1_coarse = *p1_fine = *p1_level = 32767;
	} else {
		ret = optic_ll_mpd_level_find ( cal_state,
		                                OPTIC_LL_LEVEL_FIND_CH_P1,
		                                cfr_p1, 21,
		                                p_ctrl->calibrate.mpd_settle,
		                                p_ctrl->config.debug_mode,
		                                p1_level );
		if (ret != OPTIC_STATUS_OK) {
			optic_mpd_level_sentinel ( ret, 1, __func__,
			                           p1_coarse, p1_fine, p1_level );
		} else {
			held = optic_ll_mpd_level_to_cf ( *p1_level, cfr_p1,
			                                  p1_coarse, p1_fine );
			if (held != OPTIC_STATUS_OK)
				goto release;
		}

		held = optic_ll_mpd_dac_set ( OPTIC_DAC_P1_LEVEL, dac_p1_c, dac_p1_f );
		if (held != OPTIC_STATUS_OK)
			goto release;
	}

	/* B45/B46 — the teardown is CONDITIONAL on the argument, and its return is DISCARDED. */
	if (bfd_current != 0)
		(void) optic_ll_mpd_bfd_calibration_set ( 0 );

release:
	/* B43 / B47 — the ONLY release site, on every path past the acquire. */
	(void) optic_ll_reset_calibration_mode ( p_ctrl );

	return held;
}

/*@*
   Calibrate the MPD OTA offset: zero both level DACs, measure the MPD level (optionally averaged
   with a second reading through the OPEN TIA input), convert it to a coarse/fine pair, store it,
   and program it into the TIA-offset DAC.
   #FAITHFUL-PORT 7.5.1 optic_mpd_mpd_calibration @0xad64 (480 B).
   Spec: port_scoping/OPTIC_MPD_CALIBRATION_ORACLE_SPEC_2026-08-11.md §4

   ⛔ NEVER FROM ATOMIC CONTEXT — one or two `optic_ll_mpd_level_find` calls, each the multi-second
     busy-wait engine.  Takes no lock; its caller `optic_mpd_ota_calibration` holds the IFXOS mutex.

   ✅ THE SECOND-WRITER HAZARD IS CLOSED (#FAITHFUL-999zzzzzzzzzze7, task #350). This note used to warn
     that `optic_mpd_offset_cancel` writes `dac_offset_tia_c/f[]` too, and to demand a
     "WHICH FUNCTION OWNS THIS STATE" decision before optic_mpd_ota_calibration landed. The
     decision is made and it is the oracle's: `optic_mpd_offset_cancel` — a 4.5.0 iterative
     DAC search with no oracle counterpart, reachable only from the ours-only `calmcf` verb —
     IS DELETED, so this level-find conversion is now the SOLE writer of that state, exactly
     as in 7.5.1. (ota_calibration has since landed and is wired to the oracle's twelve call
     sites; the old "inert today" premise is stale in both directions.)

   THE SHAPE:
     · cfr comes from the DEBUG bank (ctrl+0x53e) when debug_mode != 0, else the per-powerlevel
       table (ctrl+0x514 + 2*pl)
     · both LEVEL DACs are zeroed first (channels 2 and 3 in `enum optic_dac_type` terms)
     · measurement 1 uses TIA input MPD; measurement 2 (TIA OPEN) runs ONLY when the
       `old_cal_offset_subst` trimming at ctrl+0x5c8 is set, and the two are AVERAGED
     · the level converts to (coarse, fine), which is stored in the debug or per-level bank
     · on ANY measurement failure it prints, RESTORES coarse/fine FROM the bank, and still programs
       the DAC — it does not bail out

   ⚠ THE AVERAGE ROUNDS TOWARD ZERO, not down: `(sum + ((uint32_t)sum >> 31)) >> 1`
     (`srl 31` / `addu` / `sra 1` @0xae54-0xae5c).  A bare `>> 1` differs for a negative sum.
   ⚠⚠ THE AVERAGE IS STORED EVEN WHEN THE SECOND MEASUREMENT FAILED — the `sh` @0xae68 is the
     `bnez`'s DELAY SLOT.  So a failed second read still leaves `level` holding the average of a
     good first reading and a garbage second one, and THEN the failure path overwrites coarse/fine
     from the bank anyway.  Reproduced literally; "fixing" it changes which value the restore path
     starts from.
   ⚠ `st` IS LATCHED IN A DELAY SLOT (`move $20,$2` @0xae0c) so it is set unconditionally, and the
     return is `st == 0 ? 0 : -4315` via `movz $2,$zero,$20` — `movz` moves when the source is ZERO.
     Inverting that reports success as failure.
   ⚠ THE STORE TEST IS `== 1`, NOT `!= 0` (`bne $3,1` @0xae8c), while the cfr SEED above uses
     `!= 0`.  Same asymmetry as cfr_calibration; do not collapse them.
   ⚠ `old_cal_offset_subst` LIVES IN `config.monitor`, NOT `config.mpd` — it is a member of
     `struct optic_config_measurement`.  I wrote `.mpd` first; the container is the thing a
     name-grep does not tell you, and this is the second time in two patches.
   ⚠ THE TWO CHANNEL NUMBERINGS COLLIDE HERE MORE THAN ANYWHERE: `dac_set` takes
     `enum optic_dac_type` (TIA_OFFSET=0, P0_LEVEL=1, P1_LEVEL=2) while `level_find` takes the
     oracle's raw id (0/1 = TIA halves, 2 = P0, 3 = P1).  The oracle zeroes level DACs with
     `dac_set(2)`/`dac_set(3)` — those are P0/P1 LEVEL — and measures with `level_find(0)` and
     `level_find(1)`, which are the TIA-offset halves.  Every call below uses the right vocabulary
     for its callee.
*/
enum optic_errorcode optic_mpd_mpd_calibration ( struct optic_control *p_ctrl,
                                                 const uint32_t offs_canc )
{
	int16_t level = 0, coarse = 0, fine = 0;
	uint8_t pl = p_ctrl->calibrate.powerlevel;
	uint16_t cfr;
	enum optic_errorcode st = OPTIC_STATUS_OK;
	enum optic_errorcode ret;

	/* ⚠ `!= 0` for the SEED; the STORE below tests `== 1`. */
	if (p_ctrl->config.debug_mode != false)
		cfr = p_ctrl->dbg_coarse_fine_ratio_mpd;
	else
		cfr = p_ctrl->coarse_fine_ratio_mpd[pl];

	/* zero BOTH level DACs — `enum optic_dac_type` vocabulary */
	ret = optic_ll_mpd_dac_set ( OPTIC_DAC_P0_LEVEL, 0, 0 );
	if (ret != OPTIC_STATUS_OK)
		return ret;
	ret = optic_ll_mpd_dac_set ( OPTIC_DAC_P1_LEVEL, 0, 0 );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	/* measurement 1 — TIA input MPD.  `level_find` vocabulary. */
	st = optic_ll_mpd_level_find ( offs_canc, OPTIC_LL_LEVEL_FIND_CH_TIA_MPD, cfr, 21,
	                               p_ctrl->calibrate.mpd_settle,
	                               p_ctrl->config.debug_mode, &level );
	if (st != OPTIC_STATUS_OK)
		goto restore_and_program;

	/*@ measurement 2 — only when the p1_delta_offset trimming is set.
	   #FAITHFUL-W62: this read WAS `config.monitor.old_cal_offset_subst', which is a
	   DIFFERENT field, and the comment above it already named the right one. The oracle's
	   gate is `lw $2,0x5c8($16)' @0xae10 inside optic_mpd_mpd_calibration @0xad64, and
	   ctrl+0x5c8 is calibrate.p1_delta_offset -- proven by ADJACENCY, not by adding a
	   bias: our p1_delta_offset sits at 0x7b4, exactly 4 bytes below p0_mpdxt_cal at
	   0x7b8, and p0_mpdxt_cal is independently pinned to oracle 0x5cc by
	   drv_optic_cal.c:3049's own comment; 0x5cc - 4 == 0x5c8. Width agrees (the oracle
	   uses `lw', both of ours are 4 bytes) and so does the seed: optic_ctrl_reset writes
	   1 to 0x5c8 (@0x1f18) and we seed p1_delta_offset = 1 at drv_optic_common.c:2795,
	   so THE GATE DEFAULTS OPEN ON BOTH SIDES.
	   🔴 THE BUG THIS FIXES IS BEHAVIOURAL, not cosmetic: old_cal_offset_subst is 0 on a
	   stock unit while p1_delta_offset is 1, so we were SKIPPING the TIA-OPEN second
	   measurement and the two-sample average entirely -- on every call. */
	if (p_ctrl->calibrate.p1_delta_offset != 0) {
		int16_t first = level;
		int32_t sum;

		ret = optic_ll_mpd_level_find ( offs_canc,
		                                OPTIC_LL_LEVEL_FIND_CH_TIA_OPEN, cfr, 21,
		                                p_ctrl->calibrate.mpd_settle,
		                                p_ctrl->config.debug_mode, &level );

		sum = (int32_t) level + (int32_t) first;
		/* rounds TOWARD ZERO — not >>1 — and is stored even when ret != 0 (delay slot). */
		level = (int16_t) ((sum + (int32_t) ((uint32_t) sum >> 31)) >> 1);

		if (ret != OPTIC_STATUS_OK) {
			st = ret;
			goto restore_and_program;
		}
	}

	ret = optic_ll_mpd_level_to_cf ( level, cfr, &coarse, &fine );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	/* ⚠ `== 1` here, deliberately. */
	if (p_ctrl->config.debug_mode == 1) {
		p_ctrl->calibrate.dbg_dac_offset_tia_c = coarse;
		p_ctrl->calibrate.dbg_dac_offset_tia_f = fine;
	} else {
		p_ctrl->calibrate.dac_offset_tia_c[pl] = coarse;
		p_ctrl->calibrate.dac_offset_tia_f[pl] = fine;
	}
	goto program;

restore_and_program:
	OPTIC_DEBUG_ERR("%s: MPD OTA's offset not found! (%d)", __func__, (int) st);
	if (p_ctrl->config.debug_mode == 1) {
		coarse = p_ctrl->calibrate.dbg_dac_offset_tia_c;
		fine   = p_ctrl->calibrate.dbg_dac_offset_tia_f;
	} else {
		coarse = p_ctrl->calibrate.dac_offset_tia_c[pl];
		fine   = p_ctrl->calibrate.dac_offset_tia_f[pl];
	}
	/* fall through — the DAC IS still programmed on the failure path */

program:
	ret = optic_ll_mpd_dac_set ( OPTIC_DAC_TIA_OFFSET, coarse, fine );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	if (st != OPTIC_STATUS_OK)
		return OPTIC_STATUS_MPD_OFFSET_NOT_FOUND;   /* -4315 */

	return OPTIC_STATUS_OK;
}

/*@*
   Measure and store the three coarse/fine ratios (P0 level, P1 level, MPD offset), averaging
   FIVE samples per level channel and FOUR for the MPD channel.
   #FAITHFUL-PORT 7.5.1 optic_mpd_cfr_calibration @0xa81c (1352 B, frame 0x70).
   Spec: port_scoping/OPTIC_MPD_CALIBRATION_ORACLE_SPEC_2026-08-11.md §6

   TWO arguments.  `offs_canc` is forwarded UNCHANGED to all ten `*_find` calls — the oracle's $18 is
   never reassigned anywhere in the 1352-byte span.  It is the calibration-mode state that
   optic_ll_set_calibration_mode returns (0 or 1), which is also what those finds use to pick their
   status register.

   ⛔⛔ NEVER FROM ATOMIC CONTEXT — TEN cfratio finds, each of which is itself minutes of
     busy-waiting (999r/999s, and §7.3 puts one `cfratio_p_find` at ~4.5 min worst case).  This is
     the single longest-running function in the driver by a wide margin.  It takes no lock;
     serialisation belongs to its caller, `optic_mpd_ota_calibration`, which holds the IFXOS mutex.

   🔴 THE THREE S2 FAILURES ARE PRINTED AND **DROPPED** — this is the shape most likely to be
     "tidied" into a bug.  The first un-flagged find on each of the three channels can fail, and the
     oracle prints at ERR and CARRIES ON, without recording the code in either status accumulator.
     Only the LATER (flagged) samples feed the accumulators.  Returning early there would abort a
     calibration stock completes.

   ⚠⚠ THE SEED TEST AND THE WRITE-BACK TEST ARE NOT THE SAME TEST, and that asymmetry is the
     oracle's.  The SEED reads the debug bank when `ctrl+0x77c != 0` (`beqz` @0xa854); every
     WRITE-BACK selects it only when `ctrl+0x77c == 1` (an explicit compare against 1, e.g. @0xa8f4).
     So a debug_mode value of 2 would seed FROM the debug bank and write back to the per-powerlevel
     bank.  Reproduced literally; do not collapse the two into one predicate.

   ⚠⚠ THE TWO ACCUMULATORS HAVE DIFFERENT WIDTHS, and it is not a transcription slip:
     · the FIVE-sample level averages accumulate in 16 BITS (`andi 0xffff` after every `addu`,
       @0xabc8/@0xabd0), so 5 ratios near the 0xfe00 maximum WRAP before the divide;
     · the FOUR-sample MPD average accumulates in 32 BITS with NO masking (@0xacbc..0xacf0).
     Widening the first to 32 bits would change the result on exactly the inputs the clamp allows.

   ⚠ THE SAMPLE STORES SIT IN `jal` DELAY SLOTS (@0xaaec, @0xab3c) AND THEY SEED THE IN/OUT
     ARGUMENT: pass i hands optic_ll_mpd_cfratio_p_find `&A[i]` / `&B[i]` (@0xaab0 `move $7,$19`,
     @0xab34 `move $7,$17`) after storing the S3 primer's ratio into it, and p_find reads that
     seed (`lhu 0($21)`) before overwriting it.  r_p0/r_p1 are NOT written inside the loop, so
     the five averaged samples are the S3 primer + four refinements EACH SEEDED FROM THE PRIMER.
     #FAITHFUL-PORT(473 cfr seed) — 999zzzzzzzzzzl6, W603 §0xa81c: this note used to read "each
     iteration saves the PREVIOUS result", and the loop passed &r_p0/&r_p1, chaining every
     refinement from the one before — a different ratio_p0/p1 persisted on every OTA calibration.

   ⚠ RETURNS: 0 on success · the `optic_div_round_i32` error verbatim if an average fails ·
     -4314 when a level-channel sample failed (`st20 | st21` non-zero) · and on an MPD-find failure
     -4314 if a level sample had also failed, else -4315.  No other literal.

   ⬜ #206 BITES HERE, and benignly: the oracle writes `ratio_p0[pl]`/`ratio_p1[pl]` at
     ctrl+0x51a/0x520 indexed by POWERLEVEL, while ours are DE-ARRAYED scalars.  With
     calibrate.powerlevel == 0 on our bench the scalar IS slot [0], so every path that runs today is
     equivalent.  The MPD ratio is unaffected — coarse_fine_ratio_mpd[] is a real array (and a
     DIRECT optic_control member, not under .calibrate).
*/
enum optic_errorcode optic_mpd_cfr_calibration ( struct optic_control *p_ctrl,
                                                 const uint32_t offs_canc )
{
#define OPTIC_CFR_CAL_SAMPLES 5      /* level channels: 2 primers + 3 loop passes + the live one */
#define OPTIC_CFR_CAL_MPD_SAMPLES 4  /* MPD channel */

	uint16_t p0s[OPTIC_CFR_CAL_SAMPLES - 1];
	uint16_t p1s[OPTIC_CFR_CAL_SAMPLES - 1];
	uint16_t scratch_a, scratch_b, scratch_c, scratch_d;
	uint16_t r_p0, r_p1, r_mpd;
	uint16_t sum0, sum1;
	uint32_t sum_mpd;
	uint8_t pl = p_ctrl->calibrate.powerlevel;
	enum optic_errorcode st0 = OPTIC_STATUS_OK, st1 = OPTIC_STATUS_OK;
	enum optic_errorcode ret;
	bool ok0, ok1;
	uint8_t i;

	/* ---- S1: seed the three ratios.  NOTE `!= 0` here, `== 1` on every write-back. ---- */
	if (p_ctrl->config.debug_mode != false) {
		r_p0  = p_ctrl->calibrate.dbg_ratio_p0;
		r_p1  = p_ctrl->calibrate.dbg_ratio_p1;
		r_mpd = p_ctrl->dbg_coarse_fine_ratio_mpd;
	} else {
		r_p0  = p_ctrl->calibrate.ratio_p0[p_ctrl->calibrate.powerlevel];          /*@ ⬜ #206: [pl] on the oracle */
		r_p1  = p_ctrl->calibrate.ratio_p1[p_ctrl->calibrate.powerlevel];          /*@ ⬜ #206 */
		r_mpd = p_ctrl->coarse_fine_ratio_mpd[pl];
	}

	/* ---- S2: one UNFLAGGED find per channel.  Failures are printed and DROPPED. ---- */
	ret = optic_ll_mpd_cfratio_p_find ( p_ctrl, offs_canc, OPTIC_LL_LEVEL_FIND_CH_P0,
	                                    &r_p0, &scratch_a, &scratch_b, 0 );
	if (ret != OPTIC_STATUS_OK)
		OPTIC_DEBUG_ERR("%s: P0 level DAC's coarse fine ratio not found! (%d)",
		                __func__, (int) ret);
	else if (p_ctrl->config.debug_mode == 1)
		p_ctrl->calibrate.dbg_ratio_p0 = r_p0;
	else
		p_ctrl->calibrate.ratio_p0[p_ctrl->calibrate.powerlevel] = r_p0;           /*@ ⬜ #206 */

	ret = optic_ll_mpd_cfratio_p_find ( p_ctrl, offs_canc, OPTIC_LL_LEVEL_FIND_CH_P1,
	                                    &r_p1, &scratch_c, &scratch_d, 0 );
	if (ret != OPTIC_STATUS_OK)
		OPTIC_DEBUG_ERR("%s: P1 level DAC's coarse fine ratio not found! (%d)",
		                __func__, (int) ret);
	else if (p_ctrl->config.debug_mode == 1)
		p_ctrl->calibrate.dbg_ratio_p1 = r_p1;
	else
		p_ctrl->calibrate.ratio_p1[p_ctrl->calibrate.powerlevel] = r_p1;           /*@ ⬜ #206 */

	ret = optic_ll_mpd_cfratio_mpd_find ( p_ctrl, offs_canc, &r_mpd );
	if (ret != OPTIC_STATUS_OK)
		OPTIC_DEBUG_ERR("%s: MPD OTA offset DAC's coarse fine ratio not found! (%d)",
		                __func__, (int) ret);
	else if (p_ctrl->config.debug_mode == 1)
		p_ctrl->dbg_coarse_fine_ratio_mpd = r_mpd;
	else
		p_ctrl->coarse_fine_ratio_mpd[pl] = r_mpd;

	/* ---- S3: the two primer samples, this time FLAGGED. ---- */
	st0 = optic_ll_mpd_cfratio_p_find ( p_ctrl, offs_canc, OPTIC_LL_LEVEL_FIND_CH_P0,
	                                    &r_p0, &scratch_a, &scratch_b, 1 );
	ok0 = (st0 == OPTIC_STATUS_OK);
	if (!ok0)
		OPTIC_DEBUG_ERR("%s: P0 level DAC's coarse fine ratio not found! (%d)",
		                __func__, (int) st0);

	st1 = optic_ll_mpd_cfratio_p_find ( p_ctrl, offs_canc, OPTIC_LL_LEVEL_FIND_CH_P1,
	                                    &r_p1, &scratch_c, &scratch_d, 1 );
	ok1 = (st1 == OPTIC_STATUS_OK);
	if (!ok1)
		OPTIC_DEBUG_ERR("%s: P1 level DAC's coarse fine ratio not found! (%d)",
		                __func__, (int) st1);

	/*@ ---- S4: four refinements, each SEEDED with the S3 primer's ratio in its own slot
	   (oracle @0xaaec / @0xab3c, the jal delay-slot stores) — r_p0/r_p1 stay the primer. ---- */
	for (i = 0; i < (OPTIC_CFR_CAL_SAMPLES - 1); i++) {
		if (!ok0 || !ok1)
			goto mpd_only;

		p0s[i] = r_p0;
		st0 = optic_ll_mpd_cfratio_p_find ( p_ctrl, offs_canc,
		                                    OPTIC_LL_LEVEL_FIND_CH_P0, &p0s[i], &scratch_a, &scratch_b, 1 );
		ok0 = (st0 == OPTIC_STATUS_OK);
		if (!ok0)
			OPTIC_DEBUG_ERR("%s: P0 level DAC's coarse fine ratio not found! (%d)",
			                __func__, (int) st0);

		p1s[i] = r_p1;
		st1 = optic_ll_mpd_cfratio_p_find ( p_ctrl, offs_canc,
		                                    OPTIC_LL_LEVEL_FIND_CH_P1, &p1s[i], &scratch_c, &scratch_d, 1 );
		ok1 = (st1 == OPTIC_STATUS_OK);
		if (!ok1)
			OPTIC_DEBUG_ERR("%s: P1 level DAC's coarse fine ratio not found! (%d)",
			                __func__, (int) st1);
	}

	if (!ok0 || !ok1)
		goto mpd_only;

	/* ---- S5: average FIVE per level channel.  ⚠ 16-BIT accumulator, deliberately. ---- */
	sum0 = r_p0;
	sum1 = r_p1;
	for (i = 0; i < (OPTIC_CFR_CAL_SAMPLES - 1); i++) {
		sum0 = (uint16_t) (sum0 + p0s[i]);
		sum1 = (uint16_t) (sum1 + p1s[i]);
	}

	r_p0 = (uint16_t) optic_div_round_i32 ( sum0, OPTIC_CFR_CAL_SAMPLES, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;
	if (p_ctrl->config.debug_mode == 1)
		p_ctrl->calibrate.dbg_ratio_p0 = r_p0;
	else
		p_ctrl->calibrate.ratio_p0[p_ctrl->calibrate.powerlevel] = r_p0;           /*@ ⬜ #206 */

	r_p1 = (uint16_t) optic_div_round_i32 ( sum1, OPTIC_CFR_CAL_SAMPLES, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;
	if (p_ctrl->config.debug_mode == 1)
		p_ctrl->calibrate.dbg_ratio_p1 = r_p1;
	else
		p_ctrl->calibrate.ratio_p1[p_ctrl->calibrate.powerlevel] = r_p1;           /*@ ⬜ #206 */

mpd_only:
	/* ---- S6: FOUR MPD finds.  ⚠ 32-BIT accumulator here, NO masking. ---- */
	for (i = 0; i < OPTIC_CFR_CAL_MPD_SAMPLES; i++) {
		ret = optic_ll_mpd_cfratio_mpd_find ( p_ctrl, offs_canc, &(p0s[i]) );
		if (ret != OPTIC_STATUS_OK) {
			OPTIC_DEBUG_ERR("%s: MPD OTA offset DAC's coarse fine ratio not "
			                "found! (%d)", __func__, (int) ret);
			/* the oracle ORs the two level statuses and picks the literal from that */
			if ((st0 != OPTIC_STATUS_OK) || (st1 != OPTIC_STATUS_OK))
				return OPTIC_STATUS_MPD_REF_LEVEL_NOT_FOUND;   /* -4314 */
			return OPTIC_STATUS_MPD_OFFSET_NOT_FOUND;              /* -4315 */
		}
	}

	sum_mpd = 0;
	for (i = 0; i < OPTIC_CFR_CAL_MPD_SAMPLES; i++)
		sum_mpd += p0s[i];

	r_mpd = (uint16_t) optic_div_round_i32 ( (int32_t) sum_mpd,
	                                         OPTIC_CFR_CAL_MPD_SAMPLES, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;
	if (p_ctrl->config.debug_mode == 1)
		p_ctrl->dbg_coarse_fine_ratio_mpd = r_mpd;
	else
		p_ctrl->coarse_fine_ratio_mpd[pl] = r_mpd;

	if ((st0 != OPTIC_STATUS_OK) || (st1 != OPTIC_STATUS_OK))
		return OPTIC_STATUS_MPD_REF_LEVEL_NOT_FOUND;   /* -4314 */

	return OPTIC_STATUS_OK;

#undef OPTIC_CFR_CAL_SAMPLES
#undef OPTIC_CFR_CAL_MPD_SAMPLES
}

/*@*
	Calibrate one P-level reference point.

	#FAITHFUL-PORT 7.5.1 `optic_mpd_p_calibration` @0xaf44 (1648 B).  Oracle decode:
	`port_scoping/a4_specs/W60_MPD_P_CALIBRATION.md` §4 (+ its §4.1 traps), cross-checked
	against `port_scoping/OPTIC_MPD_PCAL_ORACLE_SPEC_2026-08-12.md` §3.  Ours-side field map:
	`port_scoping/a4_specs/W62_PCAL_FIELD_MAP_OURS.md` §2 — 34 offsets, every row verified at
	`struct_offset.py` rc 0, ZERO absent.  The goto shape below is the oracle's own control
	flow; it is deliberately not restructured.

	⛔⛔ THE ONE THING A VERBATIM TRANSCRIPTION GETS CATASTROPHICALLY WRONG.  The oracle uses
	ONE value (2 for idx 0, 3 for idx 1) for BOTH the level-search channel AND the DAC
	selector.  In OUR tree those are two DIFFERENT numbering spaces:
	    OPTIC_LL_LEVEL_FIND_CH_P0 = 2 · CH_P1 = 3        (drv_optic_ll_mpd.h:206-207)
	    OPTIC_DAC_P0_LEVEL        = 1 · P1_LEVEL = 2      (drv_optic_ll_mpd.h:42-46)
	Passing the oracle's literal to `optic_ll_mpd_dac_set` would select P1_LEVEL for idx 0 and
	OPTIC_DAC_MAX (out of range) for idx 1 — i.e. it would mis-program the laser DAC.  Hence
	`ch` and `dac` are TWO variables here.  Measured, not inferred: every existing
	`dac_set` call site in our tree uses the OPTIC_DAC_* enumerators.

	⚠ FIVE MORE TRAPS, all from W60's own DATA:
	1. `gain` is seeded ONCE in phase 0 with optic_float_init(100,100,11) == 2048 (unity, Q11),
	   and the `delta <= 0` arm deliberately leaves it at that unity value rather than loading
	   the stored correction factor (§4.1(a)).  Seeding `gain` from the stored field diverges
	   silently.
	2. TWO PATHS READ THE idx-0 GAIN SLOT AND STORE IT INTO THE idx-1 SLOT (oracle 0xb298 and
	   0xb384) — the phase-5 `old_gain_correction` arm and the loop-failure prologue.  It looks
	   like a 7.5.1 copy/paste defect.  ⛔ PORT IT ANYWAY; the failure arm below reloads the
	   correct slot, which is what makes the asymmetry visible rather than harmless.
	3. `dbg` is RE-READ from config.debug_mode at four separate points (oracle 0xb10c, 0xb244,
	   0xb318, 0xb40c, 0xb368).  It is not a loop-invariant: phase 1's non-debug arms force it
	   to 0 locally, and phase 2 reloads the real value.  Do not hoist it.
	4. The averaging divisor is a CHECKED divide by 5 — `optic_div_round_i32`, not `/5` — and
	   `n` is masked to 8 bits each round (oracle `andi 0xff` in the back-edge's delay slot).
	5. `first_st` is latched by phase 2 and consumed only at the very END: a non-zero value
	   turns an otherwise successful run into -4314.  It is NOT an early exit.

	\param p_ctrl Pointer to the optic control structure
	\param idx    0 = P0, 1 = P1
	\param offs   the offset-cancellation selector handed to the level search
	\return 0 · +4313 (soft: gain correction impossible) · -4314 (offset not found) ·
	        or a propagated checked-arithmetic / converter error
*/
enum optic_errorcode optic_mpd_p_calibration ( struct optic_control *p_ctrl,
                                               const int8_t idx,
                                               const uint32_t offs )
{
	struct optic_calibrate *cal = &(p_ctrl->calibrate);
	struct optic_config *cfg = &(p_ctrl->config);
	enum optic_errorcode err = OPTIC_STATUS_OK;
	uint32_t pl = cal->powerlevel;
	uint32_t ch;
	enum optic_dac_type dac;
	uint32_t cal_current;
	int32_t divisor, dref, gain, dbg;
	uint16_t cfr;
	int16_t off_level = 0, coarse = 0, fine = 0, lvl = 0, ref = 0;
	int32_t first_st = 0, soft_fail = 0, st;
	int32_t acc, avg, delta;
	uint8_t n;

	/* ---- PHASE 0 — unity gain (2048, Q11) and the power level ---------- 0xaf88 */
	gain = optic_float_init ( 100, 100, 11 );

	/* ---- PHASE 1 — pick the P0/P1 parameter set, normal or debug ------- 0xaf9c */
	dbg = (int32_t) cfg->debug_mode;
	if (idx == 0) {
		ch  = OPTIC_LL_LEVEL_FIND_CH_P0;        /* oracle 2 */
		dac = OPTIC_DAC_P0_LEVEL;               /* NOT 2 — see the header note */
		if (dbg) {
			divisor     = cfg->debug.dcal_ref_p0;
			dref        = cfg->debug.dref_p0;
			cfr         = cal->dbg_ratio_p0;
			cal_current = (uint32_t) cfg->debug.cal_current;
		} else {
			divisor     = cfg->monitor.dcal_ref_p0[pl];
			dref        = cfg->monitor.dref_p0[pl];
			cfr         = cal->ratio_p0[pl];
			cal_current = (uint32_t) cfg->monitor.cal_current[pl];
			dbg         = 0;                /*@ oracle 0xaff4 */
		}
	} else {
		ch  = OPTIC_LL_LEVEL_FIND_CH_P1;        /* oracle 3 */
		dac = OPTIC_DAC_P1_LEVEL;               /* NOT 3 */
		if (dbg) {
			divisor     = cfg->debug.dcal_ref_p1;
			dref        = cfg->debug.dref_p1;
			cfr         = cal->dbg_ratio_p1;
			cal_current = (uint32_t) cfg->debug.cal_current;
		} else {
			divisor     = cfg->monitor.dcal_ref_p1[pl];
			dref        = cfg->monitor.dref_p1[pl];
			cfr         = cal->ratio_p1[pl];
			cal_current = (uint32_t) cfg->monitor.cal_current[pl];
			dbg         = 0;
		}
	}

	/* ---- PHASE 2 — establish the level OFFSET -------------------------- 0xaff8 */
	if (cal->p1_delta_offset != 0) {
		first_st = (int32_t) optic_ll_mpd_level_find ( offs, ch, cfr, 21,
		                                              cal->mpd_settle,
		                                              (uint32_t) dbg, &lvl );
		if (first_st == 0) {
			off_level = lvl;        /*@ the PRE-CALL lvl — oracle 0xb04c DS */
			err = optic_ll_mpd_level_to_cf ( lvl, cfr, &coarse, &fine );
			if (err != OPTIC_STATUS_OK)
				return err;
		} else {
			OPTIC_DEBUG_ERR("%s: P%d level offset not found! (%d)",
					"optic_mpd_p_calibration", idx, first_st);
			if (dbg == 1) {         /*@ oracle 0xb090 tests == 1, not != 0 */
				if (idx == 0) {
					coarse = cal->dbg_dac_offset_delta_p0_c;
					fine   = cal->dbg_dac_offset_delta_p0_f;
				} else {
					coarse = cal->dbg_dac_offset_delta_p1_c;
					fine   = cal->dbg_dac_offset_delta_p1_f;
				}
			} else {
				if (idx == 0) {
					coarse = cal->dac_offset_delta_p0_c[pl];
					fine   = cal->dac_offset_delta_p0_f[pl];
				} else {
					coarse = cal->dac_offset_delta_p1_c[pl];
					fine   = cal->dac_offset_delta_p1_f[pl];
				}
			}
			err = optic_ll_mpd_cf_to_level ( coarse, fine, cfr, &off_level );
			if (err != OPTIC_STATUS_OK)
				return err;
		}
		dbg = (int32_t) cfg->debug_mode;        /*@ RELOAD — oracle 0xb10c */
	} else {
		coarse = 0; fine = 0; off_level = 0; first_st = 0;
		/* dbg keeps PHASE 1's (possibly forced-0) value */
	}

	/* ---- PHASE 3 — write coarse/fine back ----------------------------- 0xb130 */
	if (dbg) {
		if (idx == 0) {
			cal->dbg_dac_offset_delta_p0_c = coarse;
			cal->dbg_dac_offset_delta_p0_f = fine;
		} else {
			cal->dbg_dac_offset_delta_p1_c = coarse;
			cal->dbg_dac_offset_delta_p1_f = fine;
		}
	} else {
		if (idx == 0) {
			cal->dac_offset_delta_p0_c[pl] = coarse;
			cal->dac_offset_delta_p0_f[pl] = fine;
		} else {
			cal->dac_offset_delta_p1_c[pl] = coarse;
			cal->dac_offset_delta_p1_f[pl] = fine;
		}
	}

	/* ---- PHASE 4 GATE ------------------------------- 0xb530 / 0xb510 */
	if (((idx == 0) ? cal->p0_gain_cal : cal->p1_gain_cal) == 0)
		goto use_stored;

	/* ---- PHASE 4 — arm the BFD, average 5 level_find results ---------- 0xb17c */
	optic_ll_mpd_bfd_calibration_set ( cal_current );
	acc = 0;
	n   = 5;
	do {
		soft_fail = (int32_t) optic_ll_mpd_level_find ( offs, ch, cfr, 21,
		                                               cal->mpd_settle,
		                                               (uint32_t) cfg->debug_mode,
		                                               &lvl );
		n = (uint8_t) (n - 1);
		if (soft_fail != 0)
			goto loop_failed;
		acc += lvl;
	} while (n);
	optic_ll_mpd_bfd_calibration_set ( 1 );

	avg = optic_div_round_i32 ( acc, 5, &err );
	if (err != OPTIC_STATUS_OK)
		return err;

	delta = (int16_t) (avg - (uint16_t) off_level);
	lvl   = (int16_t) delta;

	if (delta <= 0) {
		if (dbg == 1)
			OPTIC_DEBUG_WRN("%s: Negative P%d current reference level!",
					"optic_mpd_p_calibration", idx);
		else
			OPTIC_DEBUG_ERR("%s: Negative P%d current reference level!",
					"optic_mpd_p_calibration", idx);
		dbg       = (int32_t) cfg->debug_mode;
		soft_fail = -1;
		/*@ ⚠ `gain' STAYS at phase 0's unity 2048 here — W60 §4.1(a). */
		if (idx == 0) {
			ref = (int16_t) cal->digit_codeword_p0;
			goto store_p0;
		}
		ref = (int16_t) cal->digit_codeword_p1;
		goto store_p1;
	}

	/* ---- PHASE 5 — the gain correction -------------------------------- 0xb260 */
	if ((idx == 1) && ((int32_t) cfg->monitor.old_gain_correction == (int32_t) idx)) {
		/*@ ⚠ THE idx-0 SLOT, deliberately, even though idx == 1 — W60 §4.1(b). */
		gain = dbg ? cal->dbg_gain_correct_p0 : cal->gain_correct_p0[pl];
	} else {
		int32_t t = optic_shift_i32 ( delta, 11, &err );
		if (err != OPTIC_STATUS_OK)
			return err;
		gain = optic_div_round_i32 ( t, divisor, &err );
		if (err != OPTIC_STATUS_OK)
			return err;
	}

	st = (int32_t) optic_calc_target ( p_ctrl, (int16_t) dref,
					   (uint32_t) (idx == 0),
					   (int16_t) gain, &lvl );
	if (st == 0)
		goto st_ok;

	OPTIC_DEBUG_ERR("%s: P%d gain correction not possible!",
			"optic_mpd_p_calibration", idx);
	dbg = (int32_t) cfg->debug_mode;
	if (idx == 0) {
		gain = dbg ? cal->dbg_gain_correct_p0 : cal->gain_correct_p0[pl];
		ref  = (int16_t) cal->digit_codeword_p0;
		goto store_p0;
	}
	gain = dbg ? cal->dbg_gain_correct_p1 : cal->gain_correct_p1[pl];
	ref  = (int16_t) cal->digit_codeword_p1;
	goto store_p1;

use_stored:                                             /* 0xb3e4 */
	lvl  = (int16_t) (uint16_t) ((idx == 0) ? cal->digit_codeword_p0
	                                        : cal->digit_codeword_p1);
	gain = optic_float_init ( 100, 100, 11 );        /* 2048 AGAIN — 0xb400 */
	/* falls through */
st_ok:                                                  /* 0xb40c */
	dbg       = (int32_t) cfg->debug_mode;
	ref       = (int16_t) lvl;
	soft_fail = 0;
	if (idx != 0)
		goto store_p1;
store_p0:                                               /* 0xb41c */
	if (dbg)
		cal->dbg_gain_correct_p0 = (uint16_t) gain;
	else
		cal->gain_correct_p0[pl] = (uint16_t) gain;
	cal->digit_codeword_p0 = ref;
	goto tail;
store_p1:                                               /* 0xb444 */
	if (dbg)
		cal->dbg_gain_correct_p1 = (uint16_t) gain;
	else
		cal->gain_correct_p1[pl] = (uint16_t) gain;
	cal->digit_codeword_p1 = ref;
tail:                                                   /* 0xb468 */
	lvl = (int16_t) (ref + (uint16_t) off_level);
	err = optic_ll_mpd_level_to_cf ( lvl, cfr, &coarse, &fine );
	if (err != OPTIC_STATUS_OK)
		return err;
	err = optic_ll_mpd_dac_set ( dac, coarse, fine );
	if (err != OPTIC_STATUS_OK)
		return err;

	if (first_st != 0)
		return OPTIC_STATUS_MPD_REF_LEVEL_NOT_FOUND;            /* -4314 */

	return soft_fail ? OPTIC_STATUS_MPD_GAIN_CORR_IMPOSSIBLE     /* +4313, POSITIVE */
	                 : OPTIC_STATUS_OK;

loop_failed:                                            /* 0xb4c4 */
	optic_ll_mpd_bfd_calibration_set ( 1 );
	if (dbg == 1)
		OPTIC_DEBUG_WRN("%s: P%d current reference level not found! (%d)",
				"optic_mpd_p_calibration", idx, soft_fail);
	else
		OPTIC_DEBUG_ERR("%s: P%d current reference level not found! (%d)",
				"optic_mpd_p_calibration", idx, soft_fail);
	dbg = (int32_t) cfg->debug_mode;
	/*@ ⚠ ALWAYS the idx-0 slot, even when idx == 1 — W60 §4.1(b), oracle 0xb384. */
	gain = dbg ? cal->dbg_gain_correct_p0 : cal->gain_correct_p0[pl];
	if (idx == 0) {
		ref = (int16_t) cal->digit_codeword_p0;
		goto store_p0;
	}
	/*@ ⚠ arg3 is a LITERAL 0 here, not (idx == 0) — oracle 0xb3a4 move $6,$zero. */
	st = (int32_t) optic_calc_target ( p_ctrl, (int16_t) dref, 0,
					   (int16_t) gain, &lvl );
	if (st == 0) {
		ref = (int16_t) lvl;
		goto store_p1;
	}
	dbg  = (int32_t) cfg->debug_mode;
	gain = dbg ? cal->dbg_gain_correct_p1 : cal->gain_correct_p1[pl];
	ref  = (int16_t) cal->digit_codeword_p1;
	goto store_p1;
}

/*@*
	Run the full OTA (over-the-air) calibration sequence.

	#FAITHFUL-PORT 7.5.1 `optic_mpd_ota_calibration` @0xb5b4 (224 B).  Decode:
	`port_scoping/a4_specs/W59_MPD_OTA_CALIBRATION.md` §3.2 — a verify pass which found the
	prior decode (`OPTIC_MPD_CALIBRATION_ORACLE_SPEC_2026-08-11.md` §3) correct in every
	particular, the rare spec needing no correction.

	⛔⛔ THE LOCK SCOPE IS A PROPERTY OF THIS FUNCTION, and it is why the warning above is so
	strong.  `optic_ll_set_calibration_mode` TAKES `IFXOS_MutexGet(ctrl+0x108)` and never
	releases it; `optic_ll_reset_calibration_mode` TAIL-CALLS `IFXOS_MutexRelease` on the same
	mutex.  W59 walked the 47-node transitive closure and found EXACTLY ONE MutexGet, ONE
	MutexRelease and ONE `optic_udelay` in it.  So these 224 bytes wrap four multi-minute
	calibrations in a single critical section — sleepable lock only, never merged with
	`ctrl+0x0`/`0x118`.

	⚠ THE FIVE DELAY-SLOT CAPTURES ARE THE THING THAT MAKES THIS FUNCTION LOOK SIMPLE AND
	READ WRONG.  In the oracle every `$17/$18/$19/$20` assignment sits in a `jal`'s delay
	slot, so each captures the PREVIOUS call's `$2`, not the call being made:
	  0xb618 -> cfr_calibration's return   · 0xb62c -> mpd_calibration's
	  0xb640 -> p_calibration(0)'s         · 0xb64c -> p_calibration(1)'s
	⇒ both `optic_ll_mpd_bfd_calibration_set` returns and both
	`optic_ll_reset_calibration_mode` returns are NEVER CAPTURED — discarded.  Reading 0xb64c
	as "capture the call I am making" would attribute bfd_calibration_set's value to the
	reduction and lose p_calibration(1)'s status entirely; and since bfd_calibration_set is
	`void` (44 B, never writes `$2` — measured), that misreading would feed a stale register
	into the error reduction.

	⚠ NO EARLY EXIT.  All four calibrations ALWAYS run, whatever the earlier ones returned;
	only the final reduction looks at the statuses, with priority cfr > mpd > P0 > P1.

	⚠ THE ABORT PATH IS INCOHERENT IN THE ORACLE — REPRODUCED, NOT FIXED.  On a
	set_calibration_mode failure the callee returns without having saved anything and without
	owning the mutex (its branch jumps past the five saves), and this function then calls
	reset_calibration_mode UNCONDITIONALLY, which restores five PMA words from never-written
	slots and releases a mutex it does not hold.  W59 is explicit that the mitigation belongs
	upstream (a non-failing acquire), not in a guard here.  ⚠ On that path
	`temperature_int_ota` is deliberately NOT updated (0xb668/0xb670 are unreachable from
	0xb5f0).  Only `-1` is reachable from this call site — `-4001` cannot occur because the
	mode argument is the literal 2 (0xb5b8).

	\param p_ctrl Pointer to the optic control structure
	\return 0, or the first non-zero status in the order cfr > mpd > P0 > P1, or -1
*/
enum optic_errorcode optic_mpd_ota_calibration ( struct optic_control *p_ctrl )
{
	struct optic_calibrate *cal = &(p_ctrl->calibrate);
	enum optic_errorcode r;
	uint32_t mode_out = 0;
	int32_t s_cfr, s_mpd, s_p0, s_p1;

	r = optic_ll_set_calibration_mode ( p_ctrl, 2, &mode_out );
	if (r != OPTIC_STATUS_OK) {
		(void) optic_ll_reset_calibration_mode ( p_ctrl );
		return r;
	}

	optic_ll_mpd_bfd_calibration_set ( 1 );

	s_cfr = (int32_t) optic_mpd_cfr_calibration ( p_ctrl, mode_out );
	s_mpd = (int32_t) optic_mpd_mpd_calibration ( p_ctrl, mode_out );
	s_p0  = (int32_t) optic_mpd_p_calibration ( p_ctrl, 0, mode_out );
	s_p1  = (int32_t) optic_mpd_p_calibration ( p_ctrl, 1, mode_out );

	optic_ll_mpd_bfd_calibration_set ( 0 );
	(void) optic_ll_reset_calibration_mode ( p_ctrl );

	/* first-non-zero reduction, priority cfr > mpd > P0 > P1.  The oracle emits this as
	   two `movz' plus one `bnez', and the P0/P1 fold at 0xb65c runs UNCONDITIONALLY. */
	if (s_p0 == 0)
		s_p0 = s_p1;
	if (s_cfr == 0) {
		s_cfr = s_mpd;
		if (s_mpd == 0)
			s_cfr = s_p0;
	}

	/*@ the die-temperature snapshot — oracle `lhu 0x574` @0xb668 / `sh 0x576` @0xb670 */
	cal->temperature_int_ota = cal->temperature_int;

	return (enum optic_errorcode) s_cfr;
}

/*@*
	Search for the DAC level at which the measured current reaches `target'.

	#FAITHFUL-PORT 7.5.1 `optic_target_level_search` @0xba18 (892 B).  Decode:
	`port_scoping/a4_specs/W61_TARGET_LEVEL_SEARCH.md` §3.1 (port-ready C, every offset DATA),
	ours-side signature and type resolution: `W63_TARGET_LEVEL_SEARCH_FIELD_MAP_OURS.md` §1.
	W61 is a verify pass over `OPTIC_TARGET_LEVEL_ORACLE_SPEC_2026-08-17.md`, which it confirmed
	structurally with three numeric refinements.

	⛔⛔ IT IS NOT A BISECTION, AND THE ORACLE ALREADY BOUNDS IT — ADD NO CAP.  W61 proved both
	bounds mechanically (51 transfers, 31 intra-function edges, exactly 3 loop back-edges each
	carrying exactly one counter decrement): STAGE 1 is capped at **51**, STAGE 2 at **2001**,
	both as literals in the oracle.  It also proved the state cannot go stationary — both probe
	updates are UNCONDITIONAL (each branch's offset is `imm=4`, so the update is both the branch
	target and the fall-through) — and that the two latches are write-once 0->1 with no clearable
	request flag.  ⇒ The ours-only 512-round cap this project carries belongs to a DIFFERENT
	function, `optic_ll_mpd_level_find` (`OPTIC_LL_LEVEL_FIND_MAX_ROUNDS`, drv_optic_ll_mpd.h:222);
	W63 settled that attribution in our tree after W61 mis-assigned it.  Adding a cap here would
	truncate a search the oracle completes.

	⚠ THE ×8 / ×4 ASYMMETRY IS REAL.  The one-shot pre-step scales by **8** (`sll 0x3` @0xba98,
	which OVERWRITES the just-computed `a0`) and STAGE 1's step scales by **4** (`sll 0x2`
	@0xbbe0).  They look like the same expression and are not.

	⚠ THE TOLERANCE COMPARE IS UNSIGNED (`sltu` @0xbbd4) against |delta|, and STAGE 1's budget
	decrement sits in the branch's DELAY SLOT (@0xbbe8), i.e. it runs on BOTH arms — including the
	iteration that breaks out.

	⚠ THE INTEGRATOR BRACKET.  The oracle calls the BODY `anon@0xa7ac` directly, bypassing the
	guarded wrapper `optic_mpd_cint_set @0xccf4`.  Ours is ONE function containing both halves, so
	we call it — for the only two literals used here (2 = fast, 7 = slow/precise) that is
	behaviourally identical on an A2x part.  ⛔ Its return is DISCARDED at both oracle sites;
	checking it would add an error path 7.5.1 does not have.  ⚠ W63 flags two live divergences in
	that shared function (our guard returns -4001 where the oracle's returns 0, and an
	`is_falcon_chip_a1x()` branch the oracle has no counterpart for) — neither is reachable from
	these two literals, both are recorded there, and neither is touched here.

	⚠ "NOT FOUND" RETURNS 0.  All three give-up paths return OPTIC_STATUS_OK and signal ONLY by
	writing -32768 into `*p_level`; the wrapper `cal_target_level_find` mints -4317 by re-testing
	the OUTPUT.  A port that "improves" this into an error return breaks cal ioctl 61.
	⚠ And the two `level == -32768` / `probe == -32768` guards return WITHOUT a debug print, unlike
	the two budget-exhaustion paths.
	#FAITHFUL-FIX(target level bounds) (W678 §2, DEVIATIONS §C): those two guards are now Nokia's
	±0x7fbb window, and the search has three more "not found" answers, each with rc 0 — -32768 when
	the measured current comes within 10 LSB of range.ibias_max/imod_max (or of the DAC-code-1
	minimum), and ±0x7fbc when the level is pinned at the DAC's full scale while still short.
	optic_target_level_find's OPTIC_TLF_IN_RANGE rejects every one of them, as it rejects -32768.

	\param p_ctrl     Pointer to the optic control structure
	\param target     the current to reach
	\param which      OPTIC_BIAS or OPTIC_MOD — selects the integrator channel
	\param measure    the current getter for `which'
	\param scale      proportional-step divisor
	\param corrfactor coarse/fine ratio, Q9
	\param dac_sel    which DAC to drive
	\param p_level    IN: the starting level.  OUT: the found level, or -32768
	\return OPTIC_STATUS_OK (including the not-found cases), or a propagated error
*/
/*@ #FAITHFUL-PORT helpers for optic_target_level_find.  Oracle-verified at 0xd288-0xd2a4 and
   six more sites: the plausibility window is an UNSIGNED-WRAPPING test, which is what makes it
   symmetric.  |v| <= 32699, i.e. it rejects the -32768 sentinel and the extremes. */
#define OPTIC_TLF_IN_RANGE(v) \
	((uint16_t)((uint16_t)(v) + 0x7fbb) < 0xff77)
/* The oracle prints the CALLER-SIDE line number as a bare integer; those literals are its own
   and are reproduced so a log line can still be matched against 7.5.1's. */
#define OPTIC_TLF_ERR(line, fmt, val) \
	OPTIC_DEBUG_ERR("%s (%d): " fmt, "optic_target_level_find", (line), (val))
#define OPTIC_TLF_WRN(fmt, val) \
	OPTIC_DEBUG_WRN("%s: " fmt, "optic_target_level_find", (val))

/*@*
	Find the P0/P1 DAC levels that hit the requested bias/modulation targets.

	#FAITHFUL-PORT 7.5.1 `optic_target_level_find` @0xcf28 (2944 B).  Decode:
	`port_scoping/OPTIC_TARGET_LEVEL_FIND_ORACLE_SPEC_2026-08-13.md` (§11 carries the phase
	skeleton this follows); ours-side field map, signature and callee survey:
	`port_scoping/a4_specs/W65_TARGET_LEVEL_FIND_FIELD_MAP_OURS.md`.

	⛔⛔ PROCESS CONTEXT ONLY.  It spends >= 1.6 s busy-waiting, and PHASES E-G do so while
	holding `access.dac_lock` -- a `struct semaphore` taken with `down()`.  Never call it from
	atomic context, and never convert that mutex to a spinlock.

	⛔ THE TWO optic_debug_switch CALLS BRACKET THE LOCK REGION, AND THAT ORDER IS THE SAFETY
	PROPERTY.  The enable is in PHASE A, BEFORE `IFXOS_MutexGet`; the disable is in PHASE H,
	AFTER `IFXOS_MutexRelease`.  `optic_debug_switch` takes the SAME `access.dac_lock`
	internally, so moving either call inside the lock region produces an unkillable D-state
	task and an ioctl that never returns.  The oracle is safe purely by this ordering
	(0xd07c before 0xd468; 0xd918 after 0xd830).

	⚠ NINE PHASES, and three structural facts a transcription gets wrong:
	1. PHASES A6/A7/A8 return DIRECTLY on failure -- they do NOT go through the teardown,
	   because the instrument state they would undo has not been set up yet.  Every failure
	   from PHASE B onward DOES go through `teardown:`.
	2. `*p_level_p0` / `*p_level_p1` are seeded with the -32768 NOT-FOUND sentinel at the very
	   top, and PHASE E overwrites each UNCONDITIONALLY (the store is in the branch's delay
	   slot) even when the range test then fails.  So a caller cannot distinguish "never
	   attempted" from "attempted and out of range" -- and `cal_target_level_find` is what
	   turns the sentinel into -4317.
	3. PHASE H's final "failed to disable manual mode" print is UNCONDITIONAL in the oracle --
	   it runs whether or not the disable failed, and whether or not it was even attempted.
	   ⚠ On stock it is INVISIBLE (that module's debug level is ERR and this is a WRN); in ours
	   the level is WRN, so it WILL appear once per ioctl.  Faithful, not a defect.

	⚠ FOUR ARITY / TYPE DIVERGENCES from the oracle, all in OUR favour and all deliberate:
	· `optic_ll_mpd_loop_set` takes a fourth argument here (an in/out `loopmode` array) that the
	   oracle's three-arg form does not; we pass `calibrate.loopmode`, as every existing call
	   site in this file already does.
	· `optic_ll_tx_path_bert_get` fills a `bool`, not a `uint32_t`.
	· `optic_mpd_bias_get`/`_mod_get` carry the 4.5.0 `init` flag (#182) -- passed **false**,
	   the runtime path, and passed as the function POINTER's third parameter through
	   `optic_current_measure_fn`.
	· `optic_bert_mode_set` is the ctrl-level function restored by 999zzzzd9; before that patch
	   there was no p_ctrl-level way to set the BERT mode at all.

	⚠ THE SCALE DIVISOR IS (P1 - P0), NOT (P0 - P1) -- oracle 0xd334, and the spec records this
	as correction #1 against an earlier reading.  Sign-inverting it would drive the search the
	wrong way from the first step.

	\param p_ctrl       Pointer to the optic control structure
	\param bias_current starting bias current
	\param mod_current  starting modulation current
	\param bias_target  bias current to hit
	\param mod_target   modulation current to hit
	\param p_level_p0   OUT: P0 level, or -32768 if not found
	\param p_level_p1   OUT: P1 level, or -32768 if not found
	\return OPTIC_STATUS_OK, or a propagated error
*/
enum optic_errorcode optic_target_level_find ( struct optic_control *p_ctrl,
                                               const uint16_t bias_current,
                                               const uint16_t mod_current,
                                               const uint16_t bias_target,
                                               const uint16_t mod_target,
                                               int16_t *p_level_p0,
                                               int16_t *p_level_p1 )
{
	struct optic_calibrate *cal = &(p_ctrl->calibrate);
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	bool bert_was_on = false;
	uint16_t saved_bias = 0, saved_mod = 0;
	int16_t dac2_lo = 0, dac2_hi = 0, dac3_lo = 0, dac3_hi = 0;
	int16_t lvl_p0 = 0, lvl_p1 = 0;
	uint32_t scale = 0;
	int32_t cal2, cal3, cal4, cal5;
	uint16_t cfr_p0, cfr_p1;
	int32_t corr_p0, corr_p1;
	uint32_t dbg_on_entry, saved_bert_mode;
	enum optic_bosa_loop_mode saved_loopmode;
	uint32_t pl = (uint32_t) cal->powerlevel;

	/* ---- PHASE A — snapshot the parameter set and the instrument state ------ */
	if (p_ctrl->config.debug_mode) {
		cal2    = (int16_t) cal->dbg_dac_offset_delta_p0_c;
		cal3    = (int16_t) cal->dbg_dac_offset_delta_p0_f;
		cal4    = (int16_t) cal->dbg_dac_offset_delta_p1_c;
		cal5    = (int16_t) cal->dbg_dac_offset_delta_p1_f;
		cfr_p0  = cal->dbg_ratio_p0;
		cfr_p1  = cal->dbg_ratio_p1;
		corr_p0 = (int16_t) cal->dbg_gain_correct_p0;
		corr_p1 = (int16_t) cal->dbg_gain_correct_p1;
	} else {
		/*@ NO BOUND CHECK — the invariant lives in the writer (spec §10) */
		cal2    = (int16_t) cal->dac_offset_delta_p0_c[pl];
		cal3    = (int16_t) cal->dac_offset_delta_p0_f[pl];
		cal4    = (int16_t) cal->dac_offset_delta_p1_c[pl];
		cal5    = (int16_t) cal->dac_offset_delta_p1_f[pl];
		cfr_p0  = cal->ratio_p0[pl];
		cfr_p1  = cal->ratio_p1[pl];
		corr_p0 = (int16_t) cal->gain_correct_p0[pl];
		corr_p1 = (int16_t) cal->gain_correct_p1[pl];
	}

	*p_level_p0 = (int16_t) 0x8000;		/* the NOT-FOUND sentinel */
	*p_level_p1 = (int16_t) 0x8000;

	dbg_on_entry    = (uint32_t) p_ctrl->config.debug_mode;
	saved_loopmode  = p_ctrl->config.bosa.loop_mode;
	(void) optic_ll_tx_path_bert_get ( &bert_was_on );	/* rc DISCARDED */
	saved_bert_mode = p_ctrl->bert_mode;

	ret = optic_mpd_bias_get ( p_ctrl, false, &saved_bias );
	if (ret != OPTIC_STATUS_OK)
		return ret;				/* NO teardown — A6 */
	ret = optic_mpd_mod_get ( p_ctrl, false, &saved_mod );
	if (ret != OPTIC_STATUS_OK)
		return ret;				/* NO teardown — A7 */

	if (dbg_on_entry == 0) {
		ret = optic_debug_switch ( p_ctrl, true );
		if (ret != OPTIC_STATUS_OK)
			return ret;			/* NO teardown — A8 */
	}

	/* ---- PHASE B — instrument setup; every failure below goes to teardown --- */
	ret = optic_bert_mode_set ( p_ctrl, 0x1f );
	if (ret != OPTIC_STATUS_OK) {
		OPTIC_TLF_ERR(1064, "failed to set BERT mode (%d)", ret);
		goto teardown;
	}
	ret = bert_start ( p_ctrl );
	if (ret != OPTIC_STATUS_OK) {
		OPTIC_TLF_ERR(1067, "failed to enable BERT (%d)", ret);
		goto teardown;
	}
	ret = optic_ll_mpd_loop_set ( &(p_ctrl->config.monitor), cal->loopmode,
				      OPTIC_LOOPMODE_INTERBURST,
				      OPTIC_LOOPMODE_INTERBURST );
	if (ret != OPTIC_STATUS_OK) {
		OPTIC_TLF_ERR(1073, "failed to set open-loop mode (%d)", ret);
		goto teardown;
	}
	ret = optic_mpd_bias_set ( p_ctrl, bias_current );
	if (ret != OPTIC_STATUS_OK) {
		OPTIC_TLF_ERR(1077, "failed to set bias current (%d)", ret);
		goto teardown;
	}
	ret = optic_mpd_mod_set ( p_ctrl, mod_current );
	if (ret != OPTIC_STATUS_OK) {
		OPTIC_TLF_ERR(1079, "failed to set modulation current (%d)", ret);
		goto teardown;
	}
	ret = optic_mpd_actual_levels ( p_ctrl, 0, 0, &dac2_lo, &dac2_hi, &lvl_p0,
					&dac3_lo, &dac3_hi, &lvl_p1 );
	if (ret != OPTIC_STATUS_OK) {
		OPTIC_TLF_ERR(1083, "failed to read levels (%d)", ret);
		goto teardown;
	}

	/* ---- PHASE C — plausibility gates and the DAC scale --------------------- */
	if (!(lvl_p0 < lvl_p1)) {
		OPTIC_TLF_ERR(1087, "p0 target >= p1 target (%d)", (int) 0xffff8000);
		goto teardown;
	}
	if (!OPTIC_TLF_IN_RANGE(lvl_p0) || !OPTIC_TLF_IN_RANGE(lvl_p1)) {
		OPTIC_TLF_ERR(1090, "bad bias or modulation current (%d)", (int) 0xffff8000);
		goto teardown;
	}
	ret = optic_mpd_mod_get ( p_ctrl, false, &saved_mod );	/* RE-READ, same slot */
	if (ret != OPTIC_STATUS_OK) {
		OPTIC_TLF_ERR(1094, "failed to read modulation current (%d)", ret);
		goto teardown;
	}
	/*@ ⚠ the divisor is (P1 - P0) — oracle 0xd334, spec correction #1 */
	scale = optic_div_round_u32 ( (uint32_t) saved_mod << 3,
				      (uint32_t) ((int32_t) lvl_p1 - (int32_t) lvl_p0),
				      &ret );
	if (ret != OPTIC_STATUS_OK) {
		OPTIC_TLF_ERR(1098, "division failure (%d)", ret);
		goto teardown;
	}

	/* ---- PHASE D — retarget, re-read the DACs, take the lock ---------------- */
	ret = optic_mpd_bias_set ( p_ctrl, bias_target );
	if (ret != OPTIC_STATUS_OK) {
		OPTIC_TLF_ERR(1102, "failed to set bias current (%d)", ret);
		goto teardown;
	}
	ret = optic_mpd_mod_set ( p_ctrl, mod_target );
	if (ret != OPTIC_STATUS_OK) {
		OPTIC_TLF_ERR(1106, "failed to set modulation current (%d)", ret);
		goto teardown;
	}
	ret = optic_mpd_actual_levels ( p_ctrl, 0, 0, &dac2_lo, &dac2_hi, &lvl_p0,
					&dac3_lo, &dac3_hi, &lvl_p1 );
	if (ret != OPTIC_STATUS_OK) {
		OPTIC_TLF_ERR(1110, "failed to read levels (%d)", ret);
		goto teardown;
	}

	/*@ ⛔ SLEEPING mutex, held across >= 1.6 s below.  A failure here skips the
	   ENTIRE teardown, which is the oracle's behaviour (0xd470/0xda70). */
	if (IFXOS_MutexGet(&p_ctrl->access.dac_lock) != IFX_SUCCESS)
		return OPTIC_STATUS_ERR;

	ret = optic_ll_mpd_dac_get ( OPTIC_DAC_P0_LEVEL, &dac2_lo, &dac2_hi );
	if (ret != OPTIC_STATUS_OK) {
		OPTIC_TLF_ERR(1119, "failed to read DAC settings (%d)", ret);
		goto unlock;
	}
	ret = optic_ll_mpd_dac_get ( OPTIC_DAC_P1_LEVEL, &dac3_lo, &dac3_hi );
	if (ret != OPTIC_STATUS_OK) {
		OPTIC_TLF_ERR(1123, "failed to read DAC settings (%d)", ret);
		goto unlock;
	}

	/* ---- PHASE E — search round 1 ------------------------------------------- */
	*p_level_p0 = lvl_p0;			/* UNCONDITIONAL — delay slot */
	if (OPTIC_TLF_IN_RANGE(lvl_p0)) {
		ret = optic_ll_mpd_loop_set ( &(p_ctrl->config.monitor), cal->loopmode,
					      OPTIC_LOOPMODE_DUALLOOP,
					      OPTIC_LOOPMODE_INTERBURST );
		if (ret != OPTIC_STATUS_OK) {
			OPTIC_TLF_ERR(1131, "failed to set single-loop mode (%d)", ret);
			goto unlock;
		}
		ret = optic_target_level_search ( p_ctrl, bias_target, OPTIC_BIAS,
						  optic_mpd_bias_get, (int32_t) scale,
						  cfr_p0, OPTIC_DAC_P0_LEVEL, p_level_p0 );
		if (ret != OPTIC_STATUS_OK) {
			OPTIC_TLF_ERR(1136, "P0 target level search failed (%d)", ret);
			goto unlock;
		}
	}
	*p_level_p1 = lvl_p1;			/* UNCONDITIONAL — delay slot */
	if (OPTIC_TLF_IN_RANGE(lvl_p1)) {
		ret = optic_ll_mpd_loop_set ( &(p_ctrl->config.monitor), cal->loopmode,
					      OPTIC_LOOPMODE_INTERBURST,
					      OPTIC_LOOPMODE_DUALLOOP );
		if (ret != OPTIC_STATUS_OK) {
			OPTIC_TLF_ERR(1145, "failed to set single-loop mode (%d)", ret);
			goto unlock;
		}
		ret = optic_target_level_search ( p_ctrl, mod_target, OPTIC_MOD,
						  optic_mpd_mod_get, (int32_t) scale,
						  cfr_p1, OPTIC_DAC_P1_LEVEL, p_level_p1 );
		if (ret != OPTIC_STATUS_OK) {
			OPTIC_TLF_ERR(1150, "P1 target level search failed (%d)", ret);
			goto unlock;
		}
	}

	/* ---- PHASE F — round 2, BOTH loops closed.  Gate re-tests the LOCALS. --- */
	if (OPTIC_TLF_IN_RANGE(lvl_p0) && OPTIC_TLF_IN_RANGE(lvl_p1)) {
		/* rc deliberately NOT tested here — the oracle does not test it */
		ret = optic_ll_mpd_loop_set ( &(p_ctrl->config.monitor), cal->loopmode,
					      OPTIC_LOOPMODE_DUALLOOP,
					      OPTIC_LOOPMODE_DUALLOOP );
		ret = optic_target_level_search ( p_ctrl, bias_target, OPTIC_BIAS,
						  optic_mpd_bias_get, (int32_t) scale,
						  cfr_p0, OPTIC_DAC_P0_LEVEL, p_level_p0 );
		if (ret != OPTIC_STATUS_OK) {
			OPTIC_TLF_ERR(1164, "P0 target level search failed (%d)", ret);
			goto unlock;
		}
		ret = optic_target_level_search ( p_ctrl, mod_target, OPTIC_MOD,
						  optic_mpd_mod_get, (int32_t) scale,
						  cfr_p1, OPTIC_DAC_P1_LEVEL, p_level_p1 );
		if (ret != OPTIC_STATUS_OK)
			OPTIC_TLF_ERR(1170, "P1 target level search failed (%d)", ret);
		/* falls through — the oracle does not branch away here */
	}

unlock:						/* ---- PHASE G ---- */
	ret = optic_ll_mpd_dac_set ( OPTIC_DAC_P0_LEVEL, dac2_lo, dac2_hi );
	if (ret != OPTIC_STATUS_OK)
		OPTIC_TLF_WRN("P0 DAC set failed (%d)", ret);
	ret = optic_ll_mpd_dac_set ( OPTIC_DAC_P1_LEVEL, dac3_lo, dac3_hi );
	if (ret != OPTIC_STATUS_OK)
		OPTIC_TLF_WRN("P1 DAC set failed (%d)", ret);
	IFXOS_MutexRelease(&p_ctrl->access.dac_lock);

teardown:					/* ---- PHASE H ---- */
	p_ctrl->config.bosa.loop_mode = saved_loopmode;
	ret = optic_mpd_loopmode ( p_ctrl );
	if (ret != OPTIC_STATUS_OK)
		OPTIC_TLF_WRN("failed to set loop mode (%d)", ret);
	ret = optic_mpd_bias_set ( p_ctrl, saved_bias );
	if (ret != OPTIC_STATUS_OK)
		OPTIC_TLF_WRN("failed to set bias current (%d)", ret);
	ret = optic_mpd_mod_set ( p_ctrl, saved_mod );
	if (ret != OPTIC_STATUS_OK)
		OPTIC_TLF_WRN("failed to set modulation current (%d)", ret);
	ret = optic_bert_mode_set ( p_ctrl, saved_bert_mode );
	if (ret != OPTIC_STATUS_OK)
		OPTIC_TLF_WRN("failed to set BERT mode (%d)", ret);
	if (!bert_was_on)
		(void) bert_stop ( p_ctrl );		/* rc fully discarded */
	if (dbg_on_entry == 0)
		ret = optic_debug_switch ( p_ctrl, false );
	/* 🔴 UNCONDITIONAL in the oracle — see note 3 in the header comment. */
	OPTIC_TLF_WRN("failed to disable manual mode (%d)", ret);

	/* ---- PHASE I — level -> corrected level --------------------------------- */
	if (OPTIC_TLF_IN_RANGE(*p_level_p0)) {
		int16_t cf;
		int32_t t;

		ret = optic_ll_mpd_cf_to_level ( (int16_t) cal2, (int16_t) cal3,
						 cfr_p0, &cf );
		if (ret != OPTIC_STATUS_OK)
			return ret;
		*p_level_p0 = (int16_t) ((uint16_t) *p_level_p0 - (uint16_t) cf);
		t = optic_shift_i32 ( *p_level_p0, 11, &ret );
		if (ret != OPTIC_STATUS_OK)
			return ret;
		/* the store is a DELAY SLOT — it happens even on the error path */
		*p_level_p0 = (int16_t) optic_div_round_i32 ( t, corr_p0, &ret );
		if (ret != OPTIC_STATUS_OK)
			return ret;
	}
	if (OPTIC_TLF_IN_RANGE(*p_level_p1)) {
		int16_t cf;
		int32_t t;

		ret = optic_ll_mpd_cf_to_level ( (int16_t) cal4, (int16_t) cal5,
						 cfr_p1, &cf );
		if (ret != OPTIC_STATUS_OK)
			return ret;
		*p_level_p1 = (int16_t) ((uint16_t) *p_level_p1 - (uint16_t) cf);
		t = optic_shift_i32 ( *p_level_p1, 11, &ret );
		if (ret != OPTIC_STATUS_OK)
			return ret;
		*p_level_p1 = (int16_t) optic_div_round_i32 ( t, corr_p1, &ret );
		return ret;
	}

	return OPTIC_STATUS_OK;
}

enum optic_errorcode optic_target_level_search ( struct optic_control *p_ctrl,
                                                 const uint16_t target,
                                                 const enum optic_current_type which,
                                                 optic_current_measure_fn measure,
                                                 const int32_t scale,
                                                 const uint16_t corrfactor,
                                                 const enum optic_dac_type dac_sel,
                                                 int16_t *p_level )
{
	/*@ #FAITHFUL-FIX(target level bounds) — W678 §2, DEVIATIONS §C `target level bounds`, decode W675 G4.2. The 7.5.1
	   search below (stages, budgets, tolerance, udelays, cint bracket: all unchanged) gains Nokia G-010S-A's bounds
	   (BGCB22 optic_target_level_search @0xbe28): the DAC level stays within ±lmax (the representable full scale), and the
	   search stops 10 LSB short of the unit's own current limits. New "not found" answers: -32768 (a current limit
	   reached) and ±0x7fbc (pinned at ±lmax while still short) — all outside OPTIC_TLF_IN_RANGE, so the caller's
	   handling is unchanged. ⚠ Nokia added each stage-1 step to the ±0x7fbc SENTINEL (a wrapping int16 that can drive
	   the DAC to the opposite limit); ours keeps the level at ±lmax and carries the sentinel in `pinned'. */
	static const char tls[] = "optic_target_level_search";
	enum optic_errorcode err = OPTIC_STATUS_OK;
	int16_t cf_hi = 0, cf_lo = 0;
	uint16_t meas = 0;
	int32_t bound_a = 0, bound_b = 0;
	int16_t level = *p_level;
	int32_t tol, delta;
	int32_t budget1, budget2;
	int16_t probe;
	int32_t dir, flag_a, flag_b;
	/*@ Nokia @0xbe3c-0xbe84: `sll 8; subu; sra 9; addiu 0xff; andi 0xffff; seh' */
	const int16_t lmax = (int16_t) ((((int32_t) corrfactor * 255) >> 9) + 255);
	uint16_t cur_min = 0;		/*@ Nokia: sp+0x18, never pre-set there — ours is 0 if the converter declines */
	int32_t cur_limit;
	int16_t pinned = 0;

	switch (which) {
	case OPTIC_BIAS:		/*@ Nokia @0xbe90-0xbea0: rc of the converter discarded */
		(void) optic_calc_reg2bias ( p_ctrl->config.fuses.gain_dac_bias,
					     OPTIC_CALC_BIASMAX, 1, &cur_min );
		cur_limit = (int32_t) p_ctrl->config.range.ibias_max;
		break;
	case OPTIC_MOD:			/*@ Nokia @0xbeb8-0xbed0; powerlevel is bounded at its only store */
		(void) optic_calc_reg2mod ( p_ctrl->config.fuses.gain_dac_drive,
					    p_ctrl->config.monitor.scalefactor_mod[
						p_ctrl->calibrate.powerlevel],
					    OPTIC_CALC_MODMAX, 1, &cur_min );
		cur_limit = (int32_t) p_ctrl->config.range.imod_max;
		break;
	default:			/*@ Nokia @0xbedc-0xbefc: level 2, -0xfa1. Unreachable (callers pass 0/1). */
		OPTIC_DEBUG_ERR("%s: unknown current type (%d)", tls, (int) which);
		return OPTIC_STATUS_POOR;
	}

	/*@ P0 — integrator to its FAST setting.  Return DISCARDED (oracle @0xba64). */
	(void) optic_mpd_cint_set ( p_ctrl, which, 2 );

	/*@ Nokia @0xbf0c-0xbf90: the seed is clamped to [0, lmax] and APPLIED before the first measurement */
	if (level > lmax) {
		OPTIC_DEBUG_WRN("%s: target level too high (%d)", tls, level);
		level = lmax;
	} else if (level < 0) {
		level = 0;
	}
	err = optic_ll_mpd_level_to_cf ( level, corrfactor, &cf_hi, &cf_lo );
	if (err != OPTIC_STATUS_OK)
		return err;
	err = optic_ll_mpd_dac_set ( dac_sel, cf_hi, cf_lo );
	if (err != OPTIC_STATUS_OK)
		return err;
	optic_udelay ( 20 );
	err = measure ( p_ctrl, false, &meas );
	if (err != OPTIC_STATUS_OK)
		return err;

	/*@ the ONE double-weighted pre-step: x8, not x4 (oracle `sll 0x3' @0xba98) */
	level = (int16_t) (level + optic_div_round_i32 (
				((int32_t) target - (int32_t) meas) << 3, scale, &err ));
	if (err != OPTIC_STATUS_OK)
		return err;
	/*@ Nokia @0xbfcc-0xbffc: clamped to [0, lmax] again */
	if (level > lmax) {
		OPTIC_DEBUG_WRN("%s: target level too high (%d)", tls, level);
		level = lmax;
	} else if (level < 0) {
		level = 0;
	}

	err = optic_ll_mpd_level_to_cf ( level, corrfactor, &cf_hi, &cf_lo );
	if (err != OPTIC_STATUS_OK)
		return err;
	err = optic_ll_mpd_dac_set ( dac_sel, cf_hi, cf_lo );
	if (err != OPTIC_STATUS_OK)
		return err;
	optic_udelay ( 20 );
	err = measure ( p_ctrl, false, &meas );
	if (err != OPTIC_STATUS_OK)
		return err;

	/* ---- STAGE 1 — coarse proportional loop, oracle cap 51 ---------------- */
	budget1 = 51;
	tol     = 3 * scale;
	delta   = (int32_t) target - (int32_t) meas;

	for (;;) {
		int32_t mag = (delta < 0) ? -delta : delta;
		/*@ UNSIGNED compare, oracle `sltu' @0xbbd4 */
		int32_t out_of_tol = ((uint32_t) tol < (uint32_t) mag);

		budget1--;              /*@ DELAY SLOT @0xbbe8 — runs on BOTH arms */

		if (!out_of_tol)
			break;

		if (budget1 == 0) {
			OPTIC_DEBUG_ERR("%s: coarse target level not found!", tls);
			*p_level = -32768;
			return OPTIC_STATUS_OK;
		}

		/*@ x4 here, NOT x8 (oracle `sll 0x2' @0xbbe0) */
		level = (int16_t) (level + optic_div_round_i32 ( delta << 2,
								scale, &err ));
		if (err != OPTIC_STATUS_OK)
			return err;
		/*@ Nokia @0xc0e0-0xc140: each step clamped to [-lmax, lmax] */
		if (level > lmax) {
			OPTIC_DEBUG_WRN("%s: target level too high (%d)", tls, level);
			level = lmax;
		} else if (level < -lmax) {
			OPTIC_DEBUG_WRN("%s: target level too low (%d)", tls, level);
			level = (int16_t) -lmax;
		}
		err = optic_ll_mpd_level_to_cf ( level, corrfactor, &cf_hi, &cf_lo );
		if (err != OPTIC_STATUS_OK)
			return err;
		err = optic_ll_mpd_dac_set ( dac_sel, cf_hi, cf_lo );
		if (err != OPTIC_STATUS_OK)
			return err;
		optic_udelay ( 20 );
		err = measure ( p_ctrl, false, &meas );
		if (err != OPTIC_STATUS_OK)
			return err;
		delta = (int32_t) target - (int32_t) meas;

		/*@ Nokia @0xc19c-0xc258: the current limits, then the pinned level */
		pinned = 0;
		if (delta > 0) {
			if ((int32_t) meas > cur_limit - 10) {
				OPTIC_DEBUG_WRN("%s: maximum current reached", tls);
				*p_level = -32768;
				return OPTIC_STATUS_OK;
			}
			if (level == lmax) {
				OPTIC_DEBUG_WRN("%s: target level too high (%d)", tls, level);
				pinned = 0x7fbc;
			}
		} else if (delta < 0) {
			if ((int32_t) meas < (int32_t) cur_min + 10) {
				OPTIC_DEBUG_WRN("%s: minimum current reached", tls);
				*p_level = -32768;
				return OPTIC_STATUS_OK;
			}
			if (level == (int16_t) -lmax) {
				OPTIC_DEBUG_WRN("%s: target level too low (%d)", tls, level);
				pinned = -0x7fbc;
			}
		}
	}

	/*@ Nokia @0xc278-0xc28c: accept only a level inside ±0x7fbb (replaces 7.5.1's `level == -32768' test,
	   which it covers); a pinned exit returns its sentinel, no debug print on this arm */
	if (pinned != 0)
		level = pinned;
	if (!OPTIC_TLF_IN_RANGE(level)) {
		*p_level = level;
		return OPTIC_STATUS_OK;
	}

	/* P2 — integrator to its SLOW/precise setting.  Return DISCARDED. */
	(void) optic_mpd_cint_set ( p_ctrl, which, 7 );

	/* ---- STAGE 2 — +-1 crossing walk, oracle cap 2001 -------------------- */
	if (delta > 0) {
		probe = (int16_t) (level + 1);
		dir   = 1;
	} else {
		probe = (int16_t) (level - 1);
		dir   = -1;
	}
	budget2 = 2001;
	flag_a  = 0;
	flag_b  = 0;
	bound_a = 0;
	bound_b = 0;

	for (;;) {
		budget2--;              /* exactly once per iteration, both paths */
		if (budget2 == 0) {
			OPTIC_DEBUG_ERR("%s: target level not found!", tls);
			*p_level = -32768;
			return OPTIC_STATUS_OK;
		}
		err = optic_ll_mpd_level_to_cf ( probe, corrfactor, &cf_hi, &cf_lo );
		if (err != OPTIC_STATUS_OK)
			return err;
		err = optic_ll_mpd_dac_set ( dac_sel, cf_hi, cf_lo );
		if (err != OPTIC_STATUS_OK)
			return err;
		optic_udelay ( 200 );
		err = measure ( p_ctrl, false, &meas );
		if (err != OPTIC_STATUS_OK)
			return err;

		delta = (int32_t) target - (int32_t) meas;
		if (delta > 0) {
			/*@ Nokia @0xc370-0xc400 */
			if ((int32_t) meas > cur_limit - 10) {
				OPTIC_DEBUG_WRN("%s: maximum current reached", tls);
				*p_level = -32768;
				return OPTIC_STATUS_OK;
			}
			if (probe >= lmax) {
				OPTIC_DEBUG_WRN("%s: target level too high (%d)", tls, probe);
				*p_level = 0x7fbc;
				return OPTIC_STATUS_OK;
			}
			if (dir == -1) {
				bound_a = probe;
				flag_a  = 1;
				dir     = 1;
			}
			probe = (int16_t) (probe + 1);   /* UNCONDITIONAL */
		} else {
			/*@ Nokia @0xc3a0-0xc454: the minimum test only when past the target (delta == 0 skips it) */
			if ((delta < 0) && ((int32_t) meas < (int32_t) cur_min + 10)) {
				OPTIC_DEBUG_WRN("%s: minimum current reached", tls);
				*p_level = -32768;
				return OPTIC_STATUS_OK;
			}
			if (probe <= (int16_t) -lmax) {
				OPTIC_DEBUG_WRN("%s: target level too low (%d)", tls, probe);
				*p_level = -0x7fbc;
				return OPTIC_STATUS_OK;
			}
			if (dir == 1) {
				bound_b = probe;
				flag_b  = 1;
				dir     = -1;
			}
			probe = (int16_t) (probe - 1);   /* UNCONDITIONAL */
		}
		if (!flag_b)
			continue;
		if (!flag_a)
			continue;
		break;
	}

	/*@ Nokia @0xc49c-0xc4a8: the same ±0x7fbb window (replaces `probe == -32768') */
	if (!OPTIC_TLF_IN_RANGE(probe)) {
		*p_level = probe;
		return OPTIC_STATUS_OK;
	}

	/* signed /2, TRUNCATING TOWARD ZERO (oracle srl 0x1f + addu + sra 0x1) */
	*p_level = (int16_t) ((bound_a + bound_b) / 2);

	return OPTIC_STATUS_OK;
}
enum optic_errorcode optic_mpd_codeword_set ( struct optic_control *p_ctrl,
                                              bool p0 )
{
	enum optic_errorcode ret;
	int16_t dac_coarse, dac_fine;
	/* 999o: ONE pair of locals now serves BOTH branches, mirroring the oracle, which uses
	   the same two registers ($4/$5) on its P0 and P1 arms. */
	int16_t dac_offset_delta_coarse, dac_offset_delta_fine;
	/*@ #FAITHFUL-999zzzzzzzzzze1 — THE ORACLE'S OWN LOCALS.  optic_mpd_codeword_set @0xbd94
	   (272 B) keeps exactly four live values across its two arms: $16 = cfratio (`lhu`),
	   $17 = the stored LEVEL (`lh 0x5b0` @0xbdf4 / `lh 0x5b2` @0xbe3c), $18 = the DAC id
	   (`addiu $18,$zero,0x2` @0xbdfc / `0x3` @0xbe40), and the (coarse,fine) pair it spills
	   to sp+0x14 / sp+0x12.  `type_c`/`type_f`, `offset_codeword`, `digit_codeword` and
	   `shift` are gone with the open-coded split they served — see the block below. */
	uint8_t powerlevel = p_ctrl->calibrate.powerlevel;
	uint16_t ratio;
	enum optic_dac_type dac;
	int16_t cw_off_level = 0, cw_base, cw_level;

	if (p0 == true) {
		dac = OPTIC_DAC_P0_LEVEL;	/* NOT 2 — see the numbering note in
					   drv_optic_ll_mpd.h; our enum and the oracle's
					   raw channel id differ by one. */

		/*@ 🔴 999o / #204 — WAS `offset_codeword = 0`, i.e. THE P0 CODEWORD GOT NO DELTA
		   CORRECTION AT ALL while the P1 branch below applied its own.  The oracle's two
		   arms are PERFECTLY SYMMETRIC — decoded at optic_mpd_codeword_set @0xbdb0:
		     P0 arm @0xbde0:  lh $4,0x4fc($3)  lh $5,0x502($3)  lhu $16,0x51a($3)
		     P1 arm @0xbe28:  lh $4,0x508($3)  lh $5,0x50e($3)  lhu $16,0x520($3)
		   — the same three loads at the P0 offsets, and all four delta loads are `lh`
		   (SIGNED).  Ours simply had no storage for ctrl+0x4fc/0x502; 999o adds it and the
		   ioctl fields that fill it. */
		if (p_ctrl->config.debug_mode == true) {
			dac_offset_delta_coarse = p_ctrl->calibrate.
						dbg_dac_offset_delta_p0_c;
			dac_offset_delta_fine = p_ctrl->calibrate.
						dbg_dac_offset_delta_p0_f;
			/*@ #FAITHFUL-999zzzzzzzzzze1 `lhu $16,0x540($2)` @0xbdc8 — the DEBUG arm
			   takes the DEBUG cfratio.  Ours read ratio_p0[powerlevel] on BOTH arms,
			   so a debug_mode override of the ratio was silently ignored here while
			   optic_mpd_p_calibration (same file) already honoured it. */
			ratio = p_ctrl->calibrate.dbg_ratio_p0;
		} else {
			dac_offset_delta_coarse = p_ctrl->calibrate.
					dac_offset_delta_p0_c[powerlevel];
			dac_offset_delta_fine = p_ctrl->calibrate.
					dac_offset_delta_p0_f[powerlevel];
			ratio = p_ctrl->calibrate.ratio_p0[powerlevel];
		}

		/*@ #FAITHFUL-999zzzzzzzzzze1 `lh $17,0x5b0($2)` @0xbdf4 — the oracle's storage is
		   int16 and it reads it SIGN-EXTENDED.  Ours is int32_t holding the sign-extended
		   value (every writer narrows, 999zzzzzzzzzzl9992); the cast keeps this read 16-bit. */
		cw_base = (int16_t) p_ctrl->calibrate.digit_codeword_p0;
	} else {
		dac = OPTIC_DAC_P1_LEVEL;	/* NOT 3 */

		/* !! P1 offset !! */
		if (p_ctrl->config.debug_mode == true) {
			dac_offset_delta_coarse = p_ctrl->calibrate.
						dbg_dac_offset_delta_p1_c;
			dac_offset_delta_fine = p_ctrl->calibrate.
						dbg_dac_offset_delta_p1_f;
			/*@ #FAITHFUL-999zzzzzzzzzze1 `lhu $16,0x542($2)` @0xbe10 — the mirror of the
			   P0 arm above. */
			ratio = p_ctrl->calibrate.dbg_ratio_p1;
		} else {
			dac_offset_delta_coarse = p_ctrl->calibrate.
					dac_offset_delta_p1_c[powerlevel];
			dac_offset_delta_fine = p_ctrl->calibrate.
					dac_offset_delta_p1_f[powerlevel];
			ratio = p_ctrl->calibrate.ratio_p1[powerlevel];
		}

		/*@ #FAITHFUL-999zzzzzzzzzze1 `lh $17,0x5b2($2)` @0xbe3c. */
		cw_base = (int16_t) p_ctrl->calibrate.digit_codeword_p1;

	}

	/*@ 🔴🔴 #FAITHFUL-999zzzzzzzzzze1 — TASK #316.  THIS FUNCTION NO LONGER DOES ITS OWN
	   COARSE/FINE ARITHMETIC.  The oracle's optic_mpd_codeword_set @0xbd94 contains NO
	   divide, NO shift and NO multiply: its whole callee multiset is
	       {optic_ll_mpd_cf_to_level ×1 @0xbe48, optic_ll_mpd_level_to_cf ×1 @0xbe6c,
	        optic_ll_mpd_dac_set ×1 @0xbe84}
	   (./re_callees.py --ko port_scoping/oracle_751/ko/mod_optic.ko optic_mpd_codeword_set).
	   Ours was {optic_ll_mpd_level_set ×2} — ZERO overlap, which is why ko_audit carried
	   both an OURS-EXTRA-CALLEE and a MISSING-CALLEE row on this name.

	   WHAT WAS WRONG, AND IT IS NOT THE 1-LSB ROUNDING THE TASK DESCRIBED.  The old body
	   built the level in the CODEWORD domain and divided by the cfratio as if it were
	   Q11:  coarse = (digit_codeword << 7) / ratio,  fine = (rem) >> 11.  The oracle's two
	   converters divide by 512, i.e. they read the SAME stored cfratio as Q9
	   (optic_ll_mpd_cf_to_level @0x18834 `div_round_i32(·,512)` @0x18908;
	   optic_ll_mpd_level_to_cf @0x186e4 `shift_i32(level,9)` @0x18718).  So ours came out
	   a FACTOR OF FOUR off on `coarse`, not one fine step off:
	       ratio 2253, level 100 → oracle (22, 3), ours (5, 0)
	   Modelled over 1,514,412 (coarse,fine,ratio,base) tuples: the old body differed from
	   the oracle in 1,513,604 of them (99.9%), and 1,404,269 of those had a DIFFERENT
	   COARSE code.  The remainder-rounding (floor vs round-half-away-from-zero) is real and
	   is worth 7.94% on its own, but it was never the dominant term here.

	   ⭐ THE FIX IS TO CALL THE TWO CONVERTERS WE ALREADY HAVE, WHICH ARE ALREADY THE
	     ORACLE'S.  optic_mpd_p_calibration in this file already ends with exactly this
	     chain (cf_to_level → seh(base + level) → level_to_cf → dac_set), so this makes the
	     two siblings agree instead of inventing anything.  With it, our (coarse,fine) is
	     identical to the oracle's on every one of the 1,514,412 modelled tuples, and the
	     converters' inverse-pair identity — cf_to_level(level_to_cf(L,r),r) == L — holds on
	     all 893,743 un-saturated (L,r) cases.

	   ⚠ THE ±255 CLAMPS MOVE INTO optic_ll_mpd_level_to_cf, WHICH IS WHERE THE ORACLE PUTS
	     THEM.  999zzzzzzzzzz6 had added a coarse clamp here and none on fine; the converter
	     clamps BOTH (0x1874c/0x18774 silent, 0x187b4/0x187e4 with a WRN), so this is
	     strictly more faithful, not a removal.
	   ⚠ optic_ll_mpd_level_set IS GONE (#FAITHFUL-999zzzzzzzzzze7, task #350). This note used to read
	     "IS NOT ORPHANED — 4 other callers / 9 jal sites keep it": true when 999zzzzzzzzzze1
	     landed, false now. All four of those callers were the ours-only `calmcf' chain, so
	     removing the verb took it to zero and it went with them. Its 4.5.0 refresh-toggle
	     never had an oracle counterpart (no such FUNC symbol in mod_optic.ko at all);
	     optic_ll_mpd_dac_set is the oracle's single-`sw` writer and keeps its own
	     adjudicated toggle, which is now the ONLY writer of the p0level/p1level fields. */
	ret = optic_ll_mpd_cf_to_level ( dac_offset_delta_coarse,
					 dac_offset_delta_fine, ratio,
					 &cw_off_level );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	/*@ `lhu $2,0x10($sp)` @0xbe58 / `addu $4,$17,$2` @0xbe64 / `seh $4,$4` @0xbe68 — the
	   sum is taken on the UNSIGNED 16-bit level and then sign-extended, so a wrap is the
	   oracle's own behaviour.  Same idiom as optic_mpd_p_calibration's tail. */
	cw_level = (int16_t) (cw_base + (uint16_t) cw_off_level);

	ret = optic_ll_mpd_level_to_cf ( cw_level, ratio, &dac_coarse, &dac_fine );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	/*@ set coarse / fine level DAC — ONE 32-bit store, `sw $3,0x0($16)` @0x1654c inside
	   optic_ll_mpd_dac_set, not two read-modify-write field writes. */
	return optic_ll_mpd_dac_set ( dac, dac_coarse, dac_fine );
}

enum optic_errorcode optic_mpd_biasmod_average ( struct optic_control *p_ctrl,
					         const enum optic_current_type
					         type )
{
	enum optic_errorcode ret;
	uint32_t temp;
	uint16_t abias, amod;

	switch (type) {
	case OPTIC_BIAS:
		/* read new amod value */
		ret = optic_mpd_bias_get ( p_ctrl, false, &abias );
		if (ret != OPTIC_STATUS_OK)
			return ret;

		temp = p_ctrl->calibrate.abias_average * 80;
		temp += (abias * 20);

		p_ctrl->calibrate.abias_average =
					optic_div_round_u32 ( temp, 100, &ret );
		if (ret != OPTIC_STATUS_OK)
			return ret;
		break;
	case OPTIC_MOD:
		/* read new amod value */
		ret = optic_mpd_mod_get ( p_ctrl, false, &amod );
		if (ret != OPTIC_STATUS_OK)
			return ret;

		temp = p_ctrl->calibrate.amod_average * 80;
		temp += (amod * 20);

		p_ctrl->calibrate.amod_average = optic_div_round_u32 ( temp, 100,
								       &ret );
		if (ret != OPTIC_STATUS_OK)
			return ret;
		break;
	default:
		return OPTIC_STATUS_ERR;
	}

	return OPTIC_STATUS_OK;
}



/**
	decide about stable criteria for bias and modulation current
*/
enum optic_errorcode optic_mpd_stable_get ( struct optic_control *p_ctrl,
					    const enum optic_current_type type,
					    const uint16_t average,
					    bool *reset)
{
	enum optic_errorcode ret;
	/*@ #FAITHFUL-999zzzzzzzzzzg8: the two previous-average file-statics that used to be
	   declared here now live in struct optic_calibrate as abias_average_prev /
	   amod_average_prev, because 7.5.1 keeps them in optic_control and clears them from
	   optic_mm_init.  A file-static has no clear at all, and this function is their only
	   other toucher on both sides. */
	uint16_t abias_average_new = 0, amod_average_new = 0;
	uint16_t ibias, imod, temp_index;
	uint32_t temp;
	struct optic_calibrate *cal = &(p_ctrl->calibrate);
	enum optic_powerlevel pl = p_ctrl->calibrate.powerlevel;
	struct optic_table_temperature_corr *table =
						p_ctrl->table_temperature_corr;

	/*@ #FAITHFUL-PORT(473 stable etemp rc) — 999zzzzzzzzzzl6, W604 §0xbf8c: 7.5.1 stores this
	   rc into the SAME stack slot every later optic_div_round_u32 uses as its &err (delay slot
	   @0xbfe8), so it is overwritten unread: out of the correction table's range the test runs
	   on the clamped edge row (the rangecheck writes it on both rejection arms). Ours returned
	   -4008/-4009 here and the bias/mod servo stopped on every tick. */
	(void) optic_rangecheck_etemp_corr ( &(p_ctrl->config.range),
					     cal->temperature_ext,
					     &temp_index );

	if (reset == NULL)
		return OPTIC_STATUS_ERR;

	*reset = false;

	switch (type) {
	case OPTIC_BIAS:
		/* get current average value */
		abias_average_new = average;
		ibias = table[temp_index].ibiasimod.ibias[pl];

		/* variation new average <-> init value */
		temp = abs(abias_average_new - ibias);
	/*@ #FAITHFUL (checked-arith CONVERT-SAFE, checked_arith_sweep.py): the oracle calls
	   optic_div_round_u32 DIRECTLY here and propagates its error; we reached it through the
	   4.5.0 wrapper optic_uint_div_rounded, which discards the out-param. Verdict CONVERT-SAFE
	   means our EFFECTIVE helper sequence already matches the oracle's, so only the report
	   was missing -- no reordering. Oracle sequence: div_round_u32 x4. */
	/* ⚠ `temp * 100' stays a PLAIN multiply: the oracle's sequence here is four
	   div_round_u32 and NO mult_u32, so the multiply is unchecked on BOTH sides.
	   Converting it would ADD a call the oracle does not make. */
		temp = optic_div_round_u32 ( temp * 100, ibias, &ret );
		if (ret != OPTIC_STATUS_OK)
			return ret;

		/*   abs(abias - ibias)      Reset threshold
		     ------------------  =   ---------------
		              ibias              100
		*/

		/* variation new average / init value <-> reset threshold */
		if (temp > p_ctrl->config.bosa.resetthreshold[OPTIC_BIAS]) {
			cal->stable[OPTIC_BIAS] = false;
			/*@ #FAITHFUL: the RESET arm, and ONLY this arm, increments the
			   lifetime error counter (oracle read-modify-write of
			   optic_control+0x5a0/+0x5a4).  The not-stable arm below clears
			   stable[] WITHOUT touching err_cnt -- do not hoist this. */
			cal->err_cnt[OPTIC_BIAS]++;
			*reset = true;
			/*@ #FAITHFUL-999zzzzzzzzzzc5 oracle @0xc084: LEVEL 0 and the bare
			   literal $LC18.  Ours announced at level 2 — which PRINTS at the
			   module default — and added "regulated" and " -> reset". */
			OPTIC_DEBUG_MSG("bias out of range (%d percentage)", temp);
		} else if (cal->abias_average_prev == 0) {
			/*@ #FAITHFUL-999zzzzzzzzzzg8 -- THE ZERO-PREVIOUS GUARD, AND IT IS
			   NOT DEFENSIVE CODING.  The previous average starts at zero and
			   the ONLY store to it sits at the BOTTOM of this arm, AFTER the
			   `return ret' that a failed division takes.  So the first call
			   that reaches the dividing branch with a zero previous average
			   makes optic_div_round_u32 set OPTIC_STATUS_DIV_BY_ZERO (-4701),
			   returns it, never reaches the store -- and every later call
			   repeats.  A permanent latch, not a first-call hiccup, and it is
			   proved from the source and the object, not from a log.
			   ⚠ WHAT THE BOOT LOG DOES NOT SETTLE.  wake_logs/bootlog_ram.txt
			   (r517, on fibre) carries 22 distinct-timestamp
			   "bosa_dualloop_ctrl/optic_mpd_stable_get()=-4701" lines paired
			   1:1 with 22 "division by zero" lines over 79 s (a plain grep -c
			   says 37: the file holds a dmesg block and a logread block that
			   overlap).  That is CONSISTENT with this latch and does not prove
			   it, because the FIRST division in this arm -- divisor ibias, from
			   the temperature-correction table -- is also unguarded.
			   ⭐ AND OUR UNGUARDED FIRST DIVISION IS FAITHFUL: W314 §1.3
			   decodes the oracle's own first divide (lhu $5,0x4($20) @0xc020,
			   jal @0xc048, bnez $2,0xc218 @0xc058) and finds NO guard, so a
			   zero table cell makes STOCK return -4701 too.  ⇒ if the storm
			   survives this patch it is a goi_range_cfg_set / goi_config
			   problem, NOT a port defect in this function.  W314 §7 names the
			   discriminator: the BIAS and MOD arms read different table
			   displacements (0x4 vs 0xa), so WHICH ARM prints separates them.
			   ⚠ The reset arm's own print cannot discriminate: it is
			   OPTIC_DEBUG_MSG, level 0, and optic_debug_level is OPTIC_DBG_ERR
			   (2) with the filter `level >= optic_debug_level', so it is
			   SUPPRESSED and its absence is not evidence.
			   ⚠ THE THREE THINGS THIS ARM MUST NOT DO, all confirmed
			   against the oracle by W314 §1.4 (zero path = delay slot
			   `addiu $2,$zero,1' @0xc0a0, `sw $2,0x598($16)' @0xc100,
			   `sh $19,0x592($16)' @0xc104, `move $2,$zero' @0xc10c):
			     1. it does NOT write *reset.  The out-parameter keeps the
			        false written at entry -- the oracle leaves $17 untouched
			        on this path.  Both callers branch on it to decide whether
			        optic_mpd_integration runs, so setting it here would invert
			        that.
			     2. it does NOT touch err_cnt.  That belongs to the RESET arm
			        alone.
			     3. it does NOT back-fill prev and then divide (the shape W87
			        proposes for optic_mpd_regulation_get).  That computes
			        100*0/level and decides stable via the THRESHOLD compare
			        instead of unconditionally; same answer for a non-negative
			        threshold, but it is not what the oracle emits.
			   stable[] is set TRUE, and the store at the bottom of the arm
			   still runs -- that store is what arms the next call. */
			cal->stable[OPTIC_BIAS] = true;
		} else {
			/* variation new average <-> old average */
			temp = abs(abias_average_new - cal->abias_average_prev);
			temp = optic_div_round_u32 ( temp * 100,
						     cal->abias_average_prev, &ret );
			if (ret != OPTIC_STATUS_OK)
				return ret;

			/*   abs(abias_new - abias_old)      stable threshold
			     --------------------------  =   ----------------
				      abias_old                    100
			*/

			/* variation new average / old average
			   <-> stable threshold */
			if (temp >
			    p_ctrl->config.bosa.stablethreshold[OPTIC_BIAS]) {
				cal->stable[OPTIC_BIAS] = false;
			} else {
				cal->stable[OPTIC_BIAS] = true;
			}
		}

		cal->abias_average_prev = abias_average_new;
		break;
	case OPTIC_MOD:
		/* get current average value */
		amod_average_new = average;
		imod = table[temp_index].ibiasimod.imod[pl];

		/* variation new average <-> init value */
		temp = abs(amod_average_new - imod);
		temp = optic_div_round_u32 ( temp * 100, imod, &ret );
		if (ret != OPTIC_STATUS_OK)
			return ret;

		/*   abs(amod - imod)      Reset threshold
		     ------------------  =   ---------------
		              imod              100
		*/

		/* variation new average / init value <-> reset threshold */
		if (temp > p_ctrl->config.bosa.resetthreshold[OPTIC_MOD]) {
			cal->stable[OPTIC_MOD] = false;
			/*@ #FAITHFUL: the RESET arm, and ONLY this arm, increments the
			   lifetime error counter (oracle read-modify-write of
			   optic_control+0x5a0/+0x5a4).  The not-stable arm below clears
			   stable[] WITHOUT touching err_cnt -- do not hoist this. */
			cal->err_cnt[OPTIC_MOD]++;
			*reset = true;
			/*@ #FAITHFUL-999zzzzzzzzzzc5 oracle @0xc184 ($LC19), the mirror of the
			   bias arm above. */
			OPTIC_DEBUG_MSG("mod out of range (%d percentage)", temp);
		} else if (cal->amod_average_prev == 0) {
			/*@ #FAITHFUL-999zzzzzzzzzzg8 -- the mirror of the bias arm above;
			   read its comment.  Same first-call divide-by-zero, same -4701,
			   same permanent latch.  Oracle: `beqz $22,0xc200' @0xc19c, flag
			   ctrl+0x59c := 1 @0xc200, store ctrl+0x596 @0xc204 (W314 §1.4). */
			cal->stable[OPTIC_MOD] = true;
		} else {
			/* variation new average <-> old average */
			temp = abs(amod_average_new - cal->amod_average_prev);
			temp = optic_div_round_u32 ( temp * 100,
						     cal->amod_average_prev, &ret );
			if (ret != OPTIC_STATUS_OK)
				return ret;

			/*   abs(amod_new - amod_old)        stable threshold
			     --------------------------  =   ----------------
				      amod_old                    100
			*/

			/* variation new average / old average
			   <-> stable threshold */
			if (temp >
			    p_ctrl->config.bosa.stablethreshold[OPTIC_MOD]) {
				cal->stable[OPTIC_MOD] = false;
			} else {
				cal->stable[OPTIC_MOD] = true;
			}
		}

		cal->amod_average_prev = amod_average_new;
		break;
	}

	return OPTIC_STATUS_OK;
}

/*@ #FAITHFUL-999zzzzzzzzzzh0 (W329 O1-§9): the MPD regulation SCRATCH -- the oracle's ctrl+0x91c..0x92f: per-leg
   sample count (0x91c/0x91d), last average (0x91e/0x920), accumulator (0x924/0x928) and stall
   count (0x92c/0x92e). They were optic_mpd_regulation_get's function-local statics, which is
   why W67 §4.4 filed the oracle's memset(ctrl+0x91c, 0, 0x18) as having "no single site to
   port to". Hoisted to file scope so optic_mpd_regulation_reset() can clear them where the
   oracle clears the block: optic_bosa_init @0xf684 (this patch). The same idiom also opens
   optic_ctrl_reset @0x1e70, bosa_tx_cfg_set @0xedcc and bosa_loopmode_set @0xf248 -- filed,
   not landed here. p0_cnt_old/ib_check_old are OUTSIDE the 24 bytes and
   stay function-local, never cleared (abias_old/amod_old, ours-only, were deleted by
   999zzzzzzzzzzi1) (W84 §7.4). */
static uint8_t abias_index = 0, amod_index = 0;
static uint16_t abias_average_old = 0, amod_average_old = 0;
static uint32_t abias_sum = 0, amod_sum = 0;
static uint16_t abias_noupdate_cnt = 0, amod_noupdate_cnt = 0;

void optic_mpd_regulation_reset(void)
{
	abias_index = 0;
	amod_index = 0;
	abias_average_old = 0;
	amod_average_old = 0;
	abias_sum = 0;
	amod_sum = 0;
	abias_noupdate_cnt = 0;
	amod_noupdate_cnt = 0;
}

/*@ #FAITHFUL-999zzzzzzzzzzh2 (W329 O1-§16, W87 P5): THE 4.5.0 GPONSW-593 LOW-BIAS WORKAROUND IS GONE, WHOLE.
   7.5.1 does not have it and never did: the oracle's optic_mpd_regulation_get @0xc240 (556 B) takes FOUR
   arguments (frame 0x30, sp+0x40 never read), its FIRST act is optic_ll_mpd_update_get @0xc270, and its
   entire callee set is {optic_ll_mpd_update_get, bias_get@0xa74c, optic_mpd_mod_get, optic_div_round_u32 x2}.
   Ours ran, on every servo tick: an extra optic_rangecheck_etemp_corr that could return BEFORE the update
   read (reversing the oracle's first action), a SECOND hardware bias read, a percentage-deviation test, up
   to three optic_ll_mpd_ib_handle writes of PMA+0x1B8 bit 0 (P0_IB_CHECK), a p0-counter override of
   *update via optic_ll_mpd_p0cnt_get, and a 5th out-parameter that made bosa_dualloop_ctrl call
   optic_mpd_p0_correct and suppress the normal bias bookkeeping.
   ⭐ THE ORACLE'S OWN LOW-BIAS MECHANISM IS optic_mpd_biaslowsat_update/optic_ll_mpd_biaslowsat_write,
   WHICH WE ALSO RUN -- so until now BOTH mechanisms drove the bias servo on the same tick.
   ⭐ NOT A RELOCATION (the one way this could have been wrong): the oracle's optic_ll_mpd_* family is fully
   emitted as 41 named LOCAL statics and contains no ib_handle and no p0cnt_get; every oracle 0x1b8($reg)
   site lies in ll_mpd_init/exit/calib/az_delay/min_det/capture_width/rogue_int/set+reset_calibration_mode,
   none inside a bosa_*_ctrl closure; and optic_mpd_p0_correct @0xc46c has ZERO references in 46,251
   disassembled lines (positive control: optic_mpd_stable_get = 27) -- 7.5.1 kept the code and cut the call.
   Nothing in DEVIATIONS.md or either task ledger sanctioned it.
   ⚠ optic_mpd_p0_correct itself is LEFT IN PLACE, unreferenced, exactly as the oracle leaves it. */
enum optic_errorcode optic_mpd_regulation_get ( struct optic_control *p_ctrl,
						const enum optic_current_type
					        type,
						bool *update,
 						uint16_t *average)
{
	/*@ #FAITHFUL-999zzzzzzzzzzi1 (W380 B5/C5): THE ORACLE'S TWO-ARM BODY, @0xc240 (556 B), in its order:
	     c270  optic_ll_mpd_update_get(type, intcoeff[type], update) FIRST, unconditionally; rc -> return
	     bias arm @0xc29c / mod arm @0xc384, each owning ITS OWN watchdog, count, sum and last average:
	       *update == 0: ++cnt >= 100 (`sltiu 0x64') -> cnt = 0, *average = last, return 0x10d2
	       *update != 0: cnt = 0
	       sample = optic_mpd_bias_get / optic_mpd_mod_get (0 with rc 0 while ctrl+0x8f4 bit 22 is set)
	       sum += sample, n++; n < 10 (`sltiu 0xa') -> seed last if 0, *average = last, return 0x10d0
	       *average = div_round(sum, n), stored BEFORE the error test; last = it; n = sum = 0; return 0
	     any other type: -1 (@0xc290)
	   REMOVED, all ours-only: (R1) `if (sample != sample_old) cnt = 0' after every completed average,
	   which ran on A2x -- the oracle writes 0x92c/0x92e ONLY inside the watchdog (@0xc2c4/0xc2cc/0xc2d4), so
	   ours reset the stall watchdog on any sample change and its 0x10d2 practically never fired;
	   (R2) the is_falcon_chip_a2x()/a1x() arms -- no chip variance in the oracle's span, and on this
	   A2x-only part they reduced to this path anyway; (R3) the abias_old/amod_old statics only R1 read.
	   The GPONSW-593 workaround stays deleted (999zzzzzzzzzzh2).
	   ⛔ Do NOT fold the two legs into shared code: each must reset only its own counter
	     (999zzzzr noupdate_own_leg), and the two-arm shape is what guarantees it. */
	enum optic_errorcode ret;
	uint16_t sample;

	ret = optic_ll_mpd_update_get ( type,
				p_ctrl->calibrate.intcoeff[type],
				update );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	switch (type) {
	case OPTIC_BIAS:
		if (*update == false) {
			abias_noupdate_cnt++;
			if (abias_noupdate_cnt >= OPTIC_NOUPDATE_MAX) {
				abias_noupdate_cnt = 0;
				*average = abias_average_old;
				return OPTIC_STATUS_MPD_NOUPDATE_TIMEOUT;	/*@ 0x10d2 @0xc2d0 */
			}
		} else {
			abias_noupdate_cnt = 0;
		}

		ret = optic_mpd_bias_get ( p_ctrl, false, &sample );
		if (ret != OPTIC_STATUS_OK)
			return ret;

		abias_sum += sample;
		abias_index++;
		if (abias_index < OPTIC_DUALLOOP_STABLE_DEPTH) {
			if (abias_average_old == 0)		/* 999zzzzs average_old_seed = oracle */
				abias_average_old = sample;
			*average = abias_average_old;
			return OPTIC_STATUS_MPD_AVERAGE_NOT_COMPLETE;	/*@ 0x10d0 @0xc424 */
		}

		*average = (uint16_t) optic_div_round_u32 ( abias_sum, abias_index, &ret );
		if (ret != OPTIC_STATUS_OK)
			return ret;
		abias_average_old = *average;
		abias_index = 0;
		abias_sum = 0;
		return OPTIC_STATUS_OK;

	case OPTIC_MOD:
		if (*update == false) {
			amod_noupdate_cnt++;
			if (amod_noupdate_cnt >= OPTIC_NOUPDATE_MAX) {
				amod_noupdate_cnt = 0;
				*average = amod_average_old;
				return OPTIC_STATUS_MPD_NOUPDATE_TIMEOUT;	/*@ 0x10d2 @0xc3b8 */
			}
		} else {
			amod_noupdate_cnt = 0;
		}

		ret = optic_mpd_mod_get ( p_ctrl, false, &sample );
		if (ret != OPTIC_STATUS_OK)
			return ret;

		amod_sum += sample;
		amod_index++;
		if (amod_index < OPTIC_DUALLOOP_STABLE_DEPTH) {
			if (amod_average_old == 0)		/* 999zzzzs average_old_seed = oracle */
				amod_average_old = sample;
			*average = amod_average_old;
			return OPTIC_STATUS_MPD_AVERAGE_NOT_COMPLETE;	/*@ 0x10d0 @0xc424 */
		}

		*average = (uint16_t) optic_div_round_u32 ( amod_sum, amod_index, &ret );
		if (ret != OPTIC_STATUS_OK)
			return ret;
		amod_average_old = *average;
		amod_index = 0;
		amod_sum = 0;
		return OPTIC_STATUS_OK;

	default:
		return OPTIC_STATUS_ERR;			/*@ -1, @0xc290 */
	}
}


/**
	set Ibias/Imod dependent of difference between actual bias/mod and
	configured Ibias/Imod (for given temperature and power level) -
	according update threshold setting
*/
enum optic_errorcode optic_mpd_biasmod_update ( struct optic_control *p_ctrl,
						const enum optic_current_type
						type )
{
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	uint16_t temp_index = 0, ibias, imod, abias, amod;
	uint32_t temp, temp_percentage;
	struct optic_calibrate *cal = &(p_ctrl->calibrate);
	enum optic_powerlevel pl = p_ctrl->calibrate.powerlevel;
	struct optic_config_bosa *bosa = &(p_ctrl->config.bosa);
	struct optic_table_temperature_corr *table =
						p_ctrl->table_temperature_corr;

	/*@ #FAITHFUL-999zzzzzzzzzzh2 (W330 O2-§13): ORACLE optic_mpd_biasmod_update @0xcbe8/0xcbf4 -- the return of optic_rangecheck_etemp_corr is CLOBBERED
	   before it is ever tested ($2 is overwritten in the next delay slot; no `sw $2`/reload exists in
	   the span, and the sibling clobbers it identically), so stock keeps servoing off the CLAMPED row
	   (0 at the bottom, the last valid row at the top -- the rangecheck writes the index on both
	   rejection paths, #FAITHFUL-999zzzb). Ours returned -4008/-4009 and FROZE the bias/modulation
	   self-learning the moment case temperature left the calibrated range. The `= 0` initialiser is
	   belt and braces: the rangecheck's two early optic_shift_u32 exits (@0x4844/@0x487c) are the only
	   ones that leave *out untouched, and they cannot fire for a u16 bound (drv_optic_calc.c). */
	(void) optic_rangecheck_etemp_corr ( &(p_ctrl->config.range),
						  cal->temperature_ext,
						  &temp_index );

	/*@ #FAITHFUL-999zzzzzzzzzzi0 (W377 item 7): NO powerlevel check here, as in 7.5.1. The oracle's body @0xcbc0..0xccf3 loads
	   pl with `lw $18,0x558($16)' @0xcbec and indexes the row with it directly; it contains no compare on
	   pl. The invariant pl < OPTIC_POWERLEVEL_MAX is established ONCE, at the only non-zero writer of
	   calibrate.powerlevel -- optic_bosa_powerlevel_set's `sltiu $2,$5,0x3' @0xfc78 -> -4014 (ours: the
	   same bound, drv_optic_bosa.c); the other writer is optic_ctrl_reset's zero. The check that stood
	   here returned -1, a code 7.5.1 cannot produce from this function, and it was unreachable.
	   ⚠ If a new writer of calibrate.powerlevel is ever added, it must carry the setter's bound. */
	switch (type) {
	case OPTIC_BIAS:
		ibias = table[temp_index].ibiasimod.ibias[pl];
		/* use average bias current */
		abias = p_ctrl->calibrate.abias_average;

		/*
			abs (abias-ibias)      update threshold
			-----------------   =  ----------------
			    ibias                    100
		*/

		temp = abs(abias-ibias) * 100;
		temp_percentage = bosa->updatethreshold[OPTIC_BIAS] * ibias;

		if (temp > temp_percentage) {
			/*@ the `debug_mode -> return` that stood here is GONE (#FAITHFUL-999zzzzzzzzzzh2, W330 O2-§13):
			   oracle 0xcc5c falls straight through to optic_mpd_bias_set @0xcc64 with no such
			   test, and the callee's own debug fork is what the debug mode changes. */
			ret = optic_mpd_bias_set ( p_ctrl, ibias );
			if (ret != OPTIC_STATUS_OK)
				return ret;
		} else
			return OPTIC_STATUS_MPD_UPDATE_THRES_NOT_REACHED;
		break;
	case OPTIC_MOD:
		imod = table[temp_index].ibiasimod.imod[pl];
		/* use average mod current */
		amod = p_ctrl->calibrate.amod_average;

		/*
			abs (amod-imod)        update trheshold
			-----------------   =  ----------------
			    imod                    100
		*/

		temp = abs(amod-imod) * 100;
		temp_percentage = bosa->updatethreshold[OPTIC_MOD] * imod;

		if (temp > temp_percentage) {
			/*@ ditto, oracle 0xccc4 -> optic_mpd_mod_set @0xcccc (#FAITHFUL-999zzzzzzzzzzh2). */
			ret = optic_mpd_mod_set ( p_ctrl, imod );
			if (ret != OPTIC_STATUS_OK)
				return ret;
		} else
			return OPTIC_STATUS_MPD_UPDATE_THRES_NOT_REACHED;
		break;
	default:
		return OPTIC_STATUS_POOR;
	}

	return ret;
}


/**
	GPONSW-593
	This function is a workaround in case BIAS current drops below
	"ResetThreshold_Bias" limit from goi_config
	(add OPTIC_DUALLOOP_ZERO_P0INC fine DAC steps to P0 DAC in monitor path)
*/
enum optic_errorcode optic_mpd_p0_correct ( struct optic_control *p_ctrl )
{
	enum optic_errorcode ret;

	if (IFXOS_MutexGet(&p_ctrl->access.dac_lock) != IFX_SUCCESS)
		return OPTIC_STATUS_ERR;

	/*@ #FAITHFUL-999zzzzzzzzzze1 — THE UNIT, and it is coupled to the rework above.
	   The oracle's optic_mpd_p0_correct @0xc46c adds a BARE 4:
	       c494  lhu   $2, 0x5b0($16)
	       c49c  addiu $2, $2, 0x4
	       c4a4  sh    $2, 0x5b0($16)      (delay slot of the codeword_set call)
	   ctrl+0x5b0 is a LEVEL in fine-DAC steps — optic_mpd_codeword_set now adds it to
	   optic_ll_mpd_cf_to_level's output, which is Q0 by construction — so the old
	   `<< OPTIC_FLOAT2INTSHIFT_DREF` made this correction SIXTEEN TIMES the oracle's.
	   It was consistent with the Q4 reading the open-coded split assumed; that reading is
	   gone, and leaving the shift here would re-introduce the divergence one level up.
	   #FAITHFUL-PORT(473 p0 correct 16-bit) 999zzzzzzzzzzl9992, R1: the oracle's cell is int16 and the
	   add WRAPS at the `sh` (0x7fff + 4 -> -32765). Our cell is int32_t (gate 2gj/C4 pins the layout
	   after it), so the sum is narrowed on the store: the cell then always holds the sign-extension of
	   the oracle's 16-bit value, as every other writer already guarantees. */
	p_ctrl->calibrate.digit_codeword_p0 =
		(int16_t) (p_ctrl->calibrate.digit_codeword_p0 + OPTIC_DUALLOOP_ZERO_P0INC);
	ret = optic_mpd_codeword_set ( p_ctrl, true);

	/*@ 🔴🔴 #FAITHFUL-PORT(999zzzzzzzzzz3): DAC_LOCK LEAK ON THE FAILURE PATH — A PERMANENT
	   SEMAPHORE WEDGE, AND IT WAS AN UNCONDITIONAL `return ret;` RIGHT HERE.
	   `IFXOS_MutexGet` is `down(&sem)` (ifxos_linux_mutex_drv.c) — a SLEEPING SEMAPHORE, not a
	   try-lock and not a spinlock. So a single failure of `optic_mpd_codeword_set` returned with
	   `dac_lock` still DOWN and nothing ever up'd it again: every later acquirer blocks forever
	   in `down()`. That is the measurement thread (`optic_thread_measure` -> the bosa servo) plus
	   every `cal_*` ioctl that touches a DAC — i.e. the optic half stops, silently, with no oops
	   and no error code, on the FIRST failing codeword write.
	   ⭐ THE ORACLE RELEASES ON BOTH PATHS and returns the SAVED rc (a4_specs/W166 §5.1a,
	     `jal IFXOS_MutexRelease` @0xc4ac), so this is a straight restoration, not a new design.
	   ⭐ AND OUR OWN SIBLING CALLER ALREADY DOES IT RIGHT — `cal_mpd_level_set`
	     (drv_optic_cal.c) has the identical Get/call/Release/return-rc shape. One caller of the
	     same callee under the same lock was correct and the other leaked, which is why reading
	     either one alone looked fine. Same class as the four `dac_lock` leaks fixed in
	     `999zzzzd8`; this one survived because it is the only site that does work BETWEEN the
	     acquire and the call.
	   ⚠ THE `+=` IS DELIBERATELY NOT ROLLED BACK. On failure `digit_codeword_p0` keeps the
	     increment, which is what the oracle does — it has no rollback either, and the field is
	     recomputed from the servo on the next tick. Reverting it here would be an ours-only
	     "fix" to a field stock leaves advanced. */
	IFXOS_MutexRelease (&p_ctrl->access.dac_lock);

	return ret;
}

/**
	update Ibias/Imod lookup table entry dependent of difference between
	actual bias/mod and configured Ibias/Imod
	(for given temperature and power level) - according learn
	threshold setting
*/
enum optic_errorcode optic_mpd_biasmod_learn ( struct optic_control *p_ctrl,
					       const enum optic_current_type
					       type,
					       bool *learn )
{
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	uint16_t temp_index = 0, ibias, imod;
	uint32_t temp, temp_percentage;
	struct optic_calibrate *cal = &(p_ctrl->calibrate);
	enum optic_powerlevel pl = p_ctrl->calibrate.powerlevel;
	struct optic_config_bosa *bosa = &(p_ctrl->config.bosa);
	struct optic_table_temperature_corr *table =
						p_ctrl->table_temperature_corr;

	/*@ #FAITHFUL-999zzzzzzzzzzh2 (W330 O2-§22): ORACLE optic_mpd_biasmod_learn @0xc50c/0xc514 (returns 0 via `move $2,$zero` @0xc544/0xc5bc/0xc614/0xc620) -- the return of optic_rangecheck_etemp_corr is CLOBBERED
	   before it is ever tested ($2 is overwritten in the next delay slot; no `sw $2`/reload exists in
	   the span, and the sibling clobbers it identically), so stock keeps servoing off the CLAMPED row
	   (0 at the bottom, the last valid row at the top -- the rangecheck writes the index on both
	   rejection paths, #FAITHFUL-999zzzb). Ours returned -4008/-4009 and FROZE the bias/modulation
	   self-learning the moment case temperature left the calibrated range. The `= 0` initialiser is
	   belt and braces: the rangecheck's two early optic_shift_u32 exits (@0x4844/@0x487c) are the only
	   ones that leave *out untouched, and they cannot fire for a u16 bound (drv_optic_calc.c). */
	(void) optic_rangecheck_etemp_corr ( &(p_ctrl->config.range),
					    cal->temperature_ext,
					    &temp_index );

	/*@ #FAITHFUL-999zzzzzzzzzzi0 (W377 item 7) -- NO powerlevel check, as in 7.5.1, and the 999zzzzw note that justified one
	   was a MISREAD. It quoted `c548 beqz $18' / `c554 beq $18,$2' / `c560 addiu $2,$zero,-0xfa1' as a
	   dispatch on the LEVEL; in the oracle $18 is a1, the current TYPE (`move $18,$5' @0xc4f0), and pl is
	   $20 (`lw $20,0x558($16)' @0xc508). That -4001 is the type default, ported as the switch default
	   below. The body 0xc4d4..0xc643 has no compare on pl at all: pl < OPTIC_POWERLEVEL_MAX is the
	   invariant optic_bosa_powerlevel_set establishes (`sltiu 3' @0xfc78, ours the same), so the check that
	   stood here was unreachable. */
	/* GPONSW-908, disable selflearning */
	if(bosa->learnthreshold[OPTIC_BIAS] > bosa->resetthreshold[OPTIC_BIAS] ||
	   bosa->learnthreshold[OPTIC_MOD] > bosa->resetthreshold[OPTIC_MOD] ) {
		*learn = false;
		return ret;
	}

	switch (type) {
	case OPTIC_BIAS:
		ibias = table[temp_index].ibiasimod.ibias[pl];

		/*
			abs (learn_value-ibias)      learn treshold
			-----------------------   =  ----------------
			        ibias                    100
		*/

		temp = abs(p_ctrl->calibrate.abias_average - ibias) * 100;
		temp_percentage = bosa->learnthreshold[OPTIC_BIAS] * ibias;

		if (learn != NULL)
			*learn = (temp > temp_percentage)? true : false;

		break;
	case OPTIC_MOD:
		imod = table[temp_index].ibiasimod.imod[pl];

		/*
			abs (learn_value - imod)      learn treshold
			-----------------------   =  ----------------
			        imod                      100
		*/

		temp = abs(p_ctrl->calibrate.amod_average - imod) * 100;
		temp_percentage = bosa->learnthreshold[OPTIC_MOD] * imod;

		if (learn != NULL)
			*learn = (temp > temp_percentage)? true : false;

		break;
	default:
		return OPTIC_STATUS_POOR;
	}

	return ret;
}

/*@ #FAITHFUL-999zzzzzzzzzzi1 (W380 C6b): optic_mpd_biasmod_max_set is DELETED.  No such symbol exists in 7.5.1
   (readelf -sW: 0 matches); it filled monitor.bias_max/mod_max with 78/95 on every optic_mpd_init,
   a store the oracle never makes.  Its readers now use OPTIC_CALC_BIASMAX/MODMAX directly. */

/**
	Calculate Bias (init) current to register value
	and write register.

	\param ibias - write bias current
*/
enum optic_errorcode optic_mpd_saturation_set ( struct optic_control *p_ctrl,
				                const uint16_t bias_sat,
				                const uint16_t mod_sat )
{
	enum optic_errorcode ret;
	enum optic_powerlevel powerlevel = p_ctrl->calibrate.powerlevel;
	struct optic_fuses *fuses = &(p_ctrl->config.fuses);
	struct optic_config_monitor *monitor = &(p_ctrl->config.monitor);
	uint16_t dbias_sat, dmod_sat, sf;

	ret = optic_calc_bias2reg ( fuses->gain_dac_bias,
				    bias_sat, &dbias_sat );
	if (ret != OPTIC_STATUS_OK)
	 	return ret;

	/*@ #FAITHFUL-999zzzzzzzzzzh2 (W330 O2-§11): ORACLE optic_mpd_saturation_set @0xc67c/0xc680/0xc68c/0xc698 -- `lw ctrl+0x77c` (config.debug_mode), `beqz`, and on the
	   debug arm `lhu ctrl+0x716` = config.debug.scalefactor_mod; only the non-debug arm indexes
	   monitor->scalefactor_mod[powerlevel] at ctrl+0x6b8+2*pl. Ours always used the per-powerlevel
	   table, so FIO_CAL_DBG_SCALEFACTOR_SET was inert on the modulation DAC while debug mode was on. */
	if (p_ctrl->config.debug_mode != false)
		sf = p_ctrl->config.debug.scalefactor_mod;
	else
		/*@ the `powerlevel >= OPTIC_POWERLEVEL_MAX -> -1` test that stood here is GONE (#FAITHFUL-999zzzzzzzzzzh2):
		   the oracle's 3-powerlevel span has no equivalent, and the index is already bounded at its
		   only non-zeroing writer, optic_bosa_powerlevel_set (`sltiu $2,$5,0x3` @0xfc78 -> -0xfae;
		   ours drv_optic_bosa.c:1901), so it was unreachable. */
		sf = monitor->scalefactor_mod[powerlevel];

	ret = optic_calc_mod2reg ( fuses->gain_dac_drive,
				   sf,
				   mod_sat, &dmod_sat );
	if (ret != OPTIC_STATUS_OK)
	 	return ret;

	ret = optic_ll_mpd_saturation_write ( dbias_sat, dmod_sat );
	if (ret != OPTIC_STATUS_OK)
	 	return ret;

	return OPTIC_STATUS_OK;
}



/**
	Calculate Bias (init) current to register value
	and write register.

	\param ibias - write bias current
*/
enum optic_errorcode optic_mpd_bias_set ( struct optic_control *p_ctrl,
				          const uint16_t ibias )
{
	enum optic_errorcode ret;
	uint16_t dbias;

	ret = optic_calc_bias2reg ( p_ctrl->config.fuses.gain_dac_bias,
				    ibias, &dbias );
	if (ret != OPTIC_STATUS_OK)
	 	return ret;

	ret = optic_ll_mpd_bias_write ( dbias );
	if (ret != OPTIC_STATUS_OK)
	 	return ret;

	p_ctrl->calibrate.dbias = dbias;

	return OPTIC_STATUS_OK;
}
/*@*
   Reprogram the bias LOW SATURATION for the current temperature row.
   #FAITHFUL-PORT 7.5.1 optic_mpd_biaslowsat_update @0xca70 (224 B).

   THE SEQUENCE, instruction for instruction:
     @0xca90  a0 = ctrl+0x610 (= &config.range) ; a1 = ctrl+0x578 (temperature_ext) ;
              a2 = &row  -> optic_rangecheck_etemp_corr
     @0xcaa4  RE-READS temperature_ext after the call
     @0xcab0  beq  cache, temp  -> RETURN 0 when the temperature has not moved
     @0xcad0  lhu  table[row].ibias[powerlevel]   (row*32 + (ctrl+0x558)*2 stride)
     @0xcae0  mul  by ctrl+0x764 = config.bosa.resetthreshold[OPTIC_BIAS]
     @0xcae4  optic_div_round_u32(..., 100, &err)
     @0xcae8  sh   temperature_ext -> the .bss cache   <-- DELAY SLOT
     @0xcb00-0xcb10  r*8 - r*2 = r*6 ; (r*6)*16 - r*6 = r*90   <-- 90*r, strength-reduced
     @0xcb14  optic_div_round_u32(90*r, 100, &err)
     @0xcb30  optic_mpd_biaslowsat_set(ctrl, r & 0xffff)

   ⚠⚠ THE CACHE UPDATE IS IN A DELAY SLOT, SO IT IS UNCONDITIONAL — it happens even when
     the division that follows fails.  A failed programming attempt is therefore NEVER
     RETRIED for that temperature.  That is the oracle's behaviour and it is reproduced
     here deliberately; "fixing" it would make us retry where stock does not.
   ⚠⚠ THE RANGECHECK'S RETURN IS DISCARDED.  Its status is stored at sp+0x10 @0xcaac and
     then OVERWRITTEN by the first optic_div_round_u32's err out-param, which uses the SAME
     stack slot (a2 = sp+0x10 @0xcadc).  The `bnez` @0xcaf4 therefore tests the DIVISION,
     never the range check.  Only the `row` out-parameter is consumed.  The assignment
     below looks redundant for exactly that reason and is faithful.
   ⚠ 90*r is emitted as shifts and subtracts, not a multiply — that is codegen, not
     semantics.  Do not assert the instruction shape anywhere.

   Loop-free and udelay-free (unlike its neighbours in this file), so it is safe to call
   from a locked context.
*/
enum optic_errorcode optic_mpd_biaslowsat_update ( struct optic_control *p_ctrl )
{
	/*@ oracle .bss+0x964 -- the last temperature this ran for. */
	static uint16_t biaslowsat_temp_old;
	/*@ THE `= 0` IS BELT AND BRACES, NOT A DEVIATION. optic_rangecheck_etemp_corr writes its
	   out-parameter on BOTH rejection arms, in ours and in 7.5.1 (row 0 below the range, the
	   LAST row above it: oracle `sh $zero' @0x489c / `sh $2' @0x4930, #FAITHFUL-999zzzb — see
	   drv_optic_calc.c), and its only non-writing exits (the two early optic_shift_u32 error
	   returns) cannot fire for a u16 bound. So an out-of-range temperature reads a CLAMPED row
	   on both sides; the oracle's uninitialised `row' slot (sp+0x14) is always written before
	   it is read. (An earlier version of this note said 7.5.1 indexes the table with stack
	   garbage; that premise described our pre-999zzzb rangecheck, not the oracle.)
	   ⚠ The out-of-range case IS reached on our bench: r162 logged `temp_ext_corr=424 outside
	     extcorr range [223..423]` during startup. */
	uint16_t temp_index = 0;
	uint16_t temp_ext;
	uint32_t ibias;
	enum optic_errorcode ret;

	ret = optic_rangecheck_etemp_corr ( &(p_ctrl->config.range),
	                                    p_ctrl->calibrate.temperature_ext,
	                                    &temp_index );

	temp_ext = p_ctrl->calibrate.temperature_ext;
	if (biaslowsat_temp_old == temp_ext)
		return OPTIC_STATUS_OK;

	ibias = p_ctrl->table_temperature_corr[temp_index].ibiasimod.ibias
						[p_ctrl->calibrate.powerlevel];

	ibias = optic_div_round_u32 ( ibias *
			p_ctrl->config.bosa.resetthreshold[OPTIC_BIAS], 100, &ret );
	biaslowsat_temp_old = temp_ext;
	if (ret != OPTIC_STATUS_OK)
		return ret;

	ibias = optic_div_round_u32 ( ibias * 90, 100, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	return optic_mpd_biaslowsat_set ( p_ctrl, (uint16_t) ibias );
}


enum optic_errorcode optic_mpd_biaslowsat_set ( struct optic_control *p_ctrl,
				          const uint16_t ibias )
{
	enum optic_errorcode ret;
	uint16_t dbias;

	ret = optic_calc_bias2reg ( p_ctrl->config.fuses.gain_dac_bias,
				    ibias, &dbias );
	if (ret != OPTIC_STATUS_OK)
	 	return ret;

	ret = optic_ll_mpd_biaslowsat_write ( dbias );
	if (ret != OPTIC_STATUS_OK)
	 	return ret;

	p_ctrl->calibrate.dbias = dbias;

	return OPTIC_STATUS_OK;
}


/**
	read bias current

	\param init - select reading init or current bias current
	\param mod - read bias current
*/
enum optic_errorcode optic_mpd_bias_get ( struct optic_control *p_ctrl,
					  const bool init,
					  uint16_t *bias )
{
	enum optic_errorcode ret;
	uint16_t dbias;

	if (bias == NULL)
		return OPTIC_STATUS_ERR;

	if (init == true) {
		dbias = p_ctrl->calibrate.dbias;
		/*@ #FAITHFUL-780 (#182) -- THE EXTRA CONJUNCT WAS THE ZERO.
		   Oracle optic_mpd_bias_get @0xa788 is THIRTY-SIX BYTES, nine instructions,
		   and there is no room in it for anything but this:
		       a788  lw    $2, 0x8f4($4)      ; alarm shadow word
		       a78c  ext   $2, $2, 0x16, 0x1  ; bit 22 = rogue_ont_p0
		       a790  bnez  $2, 0xa7a0         ; set -> *out = 0, return 0
		       a798  j     0xa74c             ; else TAIL into the real body
		       a7a0  sh    $zero, 0x0($5)
		       a7a4  jr    $ra                ; a7a8 move $2,$zero  => rc 0
		   ONE gate: bit 22. The `mode == OPTIC_ENABLE` conjunct we had ANDed onto it is
		   4.5.0-only -- it made the reported current depend on whether the DC/DC APD
		   (a RECEIVE-side bias supply) happened to be enabled, which has nothing to do
		   with the transmit bias DAC. optic_ll_dcdc_apd_get goes with it: the oracle
		   never calls it here (its callee set is optic_ll_mpd_bias_read + reg2bias).
		   The bit-22 half is KEPT -- our tx_p0_interburst_alarm IS oracle bit 22, and
		   `*out = 0; return OK` on that path is oracle-exact.

		   🔴 HOW THIS WAS CAUGHT, because the method is the point: the oracle's
		   optic_calc_reg2bias ends `addiu $2,$2,0x28d`, i.e. it adds +653
		   UNCONDITIONALLY on the success path (mod: +727). So a reported 0 is
		   ARITHMETICALLY IMPOSSIBLE from the measurement path -- a raw readback of 0
		   still yields 653. r134 reported bias=0 with tx_enable=1, bit 22 clear and
		   errorcode 0, which rules out all four oracle causes of a zero at once. The
		   only remaining explanation was a branch the oracle does not have, and this
		   was it. We DO emit the +0x28d floor, so the divergence had to be upstream.
		   🔴 CORRECTED 999zzzl — THIS SENTENCE WAS INVERTED, AND SO WAS ITS CONCLUSION.
		   It used to read "EVERY runtime call site passes init=false (13 sites; only
		   cal_actual_bias_current_get passes true), so this arm is the one the whole
		   driver uses." Measured over every call site in the tree: init=true has exactly
		   TWO callers, cal_init_bias_current_get (drv_optic_cal.c:744) and
		   cal_init_mod_current_get (:781); init=false has fourteen, INCLUDING the
		   cal_actual_* pair (:801, :822) the old text named as the lone `true`. So this
		   arm is NOT what the driver uses — it is reached only by the two cal_init_*
		   ioctl verbs, and every internal servo path takes the else arm below.
		   Spec: port_scoping/OPTIC_STATE9_AND_BIAS_ORACLE_SPEC_2026-08-09.md §B.
		   ⬜ NOT changed here: the `init` parameter itself, and reg2bias/reg2mod's extra
		   max/scale arguments, are ours-extra vs the oracle's arity-2/arity-3 shapes.
		   They are scaffolding with one real user, not the defect. Filed under #182. */
	} else {
		if (p_ctrl->state.interrupts.tx_p0_interburst_alarm == false) {
			ret = optic_ll_mpd_bias_read ( &dbias );
			if (ret != OPTIC_STATUS_OK)
				return ret;
		} else {
			*bias = 0;
			return OPTIC_STATUS_OK;
		}
	}

	/*@ #FAITHFUL-999zzzzzzzzzzi1 (W380 C6b): the CONSTANT, as goi_ext_status_get / goi_ranges_get already pass.  The
	   oracle's reg2bias hard-codes 78 (@0x5eec); monitor.bias_max has no writer any more, and while it
	   had one it was .bss 0 until the first optic_mpd_init. */
	ret = optic_calc_reg2bias ( p_ctrl->config.fuses.gain_dac_bias,
				    OPTIC_CALC_BIASMAX,
				    dbias, bias );
	if (ret != OPTIC_STATUS_OK)
	 	return ret;

	return OPTIC_STATUS_OK;
}

/**
	Calculate Modulation (init) current to register value
	and write register.

	\param imod - write modulation current
*/
enum optic_errorcode optic_mpd_mod_set ( struct optic_control *p_ctrl,
                                         const uint16_t imod )
{
	enum optic_errorcode ret;
	enum optic_powerlevel powerlevel = p_ctrl->calibrate.powerlevel;
	struct optic_fuses *fuses = &(p_ctrl->config.fuses);
	struct optic_config_monitor *monitor = &(p_ctrl->config.monitor);
	uint16_t dmod, sf;

	/*@ #FAITHFUL-999zzzzzzzzzzh2 (W330 O2-§12): ORACLE optic_mpd_mod_set @0xcb5c/0xcb68/0xcb74/0xcb84 -- `lw ctrl+0x77c` (config.debug_mode), `beqz`, and on the
	   debug arm `lhu ctrl+0x716` = config.debug.scalefactor_mod; only the non-debug arm indexes
	   monitor->scalefactor_mod[powerlevel] at ctrl+0x6b8+2*pl. Ours always used the per-powerlevel
	   table, so FIO_CAL_DBG_SCALEFACTOR_SET was inert on the modulation DAC while debug mode was on. */
	if (p_ctrl->config.debug_mode != false)
		sf = p_ctrl->config.debug.scalefactor_mod;
	else
		/* same unreachable powerlevel bound as in optic_mpd_saturation_set, dropped for the same
		   reason: optic_bosa_powerlevel_set is the only writer and it rejects >= 3 on both sides. */
		sf = monitor->scalefactor_mod[powerlevel];

	ret = optic_calc_mod2reg ( fuses->gain_dac_drive,
				   sf,
				   imod, &dmod );
	if (ret != OPTIC_STATUS_OK)
	 	return ret;

	ret = optic_ll_mpd_mod_write ( dmod );
	if (ret != OPTIC_STATUS_OK)
	 	return ret;

	p_ctrl->calibrate.dmod = dmod;

	return OPTIC_STATUS_OK;
}

/**
	read modulation current

	\param init - select reading init or current modulation current
	\param mod - read modulation current
*/
enum optic_errorcode optic_mpd_mod_get ( struct optic_control *p_ctrl,
					 const bool init,
					 uint16_t *mod )
{
	enum optic_errorcode ret;
	enum optic_powerlevel powerlevel = p_ctrl->calibrate.powerlevel;
	struct optic_fuses *fuses = &(p_ctrl->config.fuses);
	struct optic_config_monitor *monitor = &(p_ctrl->config.monitor);
	uint16_t dmod, sf;

	if (mod == NULL)
		return OPTIC_STATUS_ERR;

	if (init == true) {
		dmod = p_ctrl->calibrate.dmod;
	} else {
		/*@ #FAITHFUL-780: identical defect and identical fix -- see the block comment
		   in optic_mpd_bias_get above. Oracle optic_mpd_mod_get @0xa6a0 gates on bit
		   22 alone (`ext $2,$2,0x16,0x1` @0xa6c8) and never reads the DC/DC APD mode.
		   Its zero path is `sh $zero,0($5)` @0xa6f0 + `move $2,$zero` @0xa6f8 = rc 0,
		   which is what we keep. */
		if (p_ctrl->state.interrupts.tx_p0_interburst_alarm == false) {
			ret = optic_ll_mpd_mod_read ( &dmod );
			if (ret != OPTIC_STATUS_OK)
				return ret;
		} else {
			*mod = 0;
			return OPTIC_STATUS_OK;
		}
	}

	/*@ #FAITHFUL-999zzzzzzzzzzh2 (W330 O2-§12 sibling): ORACLE optic_mpd_mod_get @0xa6dc/0xa6e0/0xa700 -- `lw ctrl+0x77c` (config.debug_mode), `beqz`, and on the
	   debug arm `lhu ctrl+0x716` = config.debug.scalefactor_mod; only the non-debug arm indexes
	   monitor->scalefactor_mod[powerlevel] at ctrl+0x6b8+2*pl. Ours always used the per-powerlevel
	   table, so FIO_CAL_DBG_SCALEFACTOR_SET was inert on the modulation DAC while debug mode was on. */
	/*@ #FAITHFUL-999zzzzzzzzzzj1 (W392 §3): the debug selection is the RUNTIME getter's only. The init
	   reply (cal_init_mod_current_get @0x118b4, 52 B) passes scalefactor_mod[pl] unconditionally
	   (`lhu 0x6b8+2pl' in the tail-call delay slot @0x118dc; no 0x77c load). */
	if ((init == false) && (p_ctrl->config.debug_mode != false))
		sf = p_ctrl->config.debug.scalefactor_mod;
	else
		sf = monitor->scalefactor_mod[powerlevel];

	/*@ #FAITHFUL-999zzzzzzzzzzi1 (W380 C6b): the CONSTANT -- the oracle's reg2mod hard-codes 95 (@0x6104). */
	ret = optic_calc_reg2mod ( fuses->gain_dac_drive,
				   sf,
				   OPTIC_CALC_MODMAX,
				   dmod, mod );
	if (ret != OPTIC_STATUS_OK)
	 	return ret;

	return OPTIC_STATUS_OK;
}


/**
	Sets the integration coefficient for Bias/Modulation.
*/
enum optic_errorcode optic_mpd_cint_set ( struct optic_control *p_ctrl,
					  const enum optic_current_type type,
                                          const uint8_t intcoeff )
{
	enum optic_errorcode ret;
	uint16_t saturation;

	/*@ 🔴 #FAITHFUL-PORT(999zzzzzzzz3): THE `is_falcon_chip_a1x()` ARM IS DELETED — 7.5.1 HAS
	   NO CHIP PREDICATE HERE AT ALL, and carrying one was 4.5.0 scaffolding.
	   ORACLE `optic_mpd_cint_set` @0xccf4 is SIX instructions, in full:
	     ccf4  andi  $6,$6,0xff        ; intcoeff &= 0xff
	     ccf8  sltiu $2,$6,0xb         ; $2 = (intcoeff < 11)   <-- ONE bound, and only one
	     ccfc  beqz  $2,0xcd0c         ; out of range -> the bare epilogue
	     cd00  nop
	     cd04  j     0xa7ac            ; in range -> the shared body
	     cd0c  jr    $ra               ; NOTHING here writes $2  => returns 0 = OK
	   There is no chip-version test, no second bound and no second shift base. Ours carried
	   `if (is_falcon_chip_a1x()) { if (intcoeff > 7) return POOR; saturation = 1 << (7 -
	   intcoeff); }`, i.e. a DIFFERENT bound (8) AND a different shift base (7).
	   ⚠ IT WAS NOT DEAD CODE. `is_falcon_chip_a1x()` compiles to a LIVE runtime test in our
	   build — `sltiu $2,$2,0xa13` @0xe73c against `gpe_chip_version` — so both arms were
	   emitted and the a1x arm's `-0xfa1` (-4001) survived at @0xe7fc. That is why the
	   `ret_set` row stayed OPEN after 999zzzzzzzz2 fixed the a2x arm's return: the fix was
	   correct and there were simply TWO ours-only rejections, only one of which that patch
	   could see.
	   ⇒ Deleting the arm is the faithful direction, not a simplification for its own sake:
	   it removes an ours-only bound, an ours-only shift base and an ours-only rejection in
	   one edit, and leaves exactly the oracle's single path.
	   ⭐ On the out-of-range edge stock returns OK and writes nothing — a SILENT NO-OP —
	   because `sltiu` leaves `$2 = 0` on precisely the branching edge. Reachable: three call
	   sites pass an unbounded coefficient (`drv_optic_mpd.c` x2, `drv_optic_common.c:2269`)
	   and nothing bounds `range.intcoeff_max`, which `drv_optic_goi.c:264` copies raw off the
	   ioctl. `optic_mpd_integration` treats a non-OK as fatal and abandons the channel's
	   tick, so the old -4001 stopped the MPD integration loop on stock's own inputs. */
	if (intcoeff > 10)
		return OPTIC_STATUS_OK;
	saturation = 1 << (10 - intcoeff);
	if (saturation > 32)
		saturation = 32;

	ret = optic_ll_mpd_cint_set ( type, intcoeff, saturation );
	if (ret != OPTIC_STATUS_OK)
	 	return ret;

	p_ctrl->calibrate.intcoeff[type] = intcoeff;

	return OPTIC_STATUS_OK;
}

/*@*
	One integration step for one current channel.

	#FAITHFUL-PORT 7.5.1 `optic_mpd_integration` @0xdad8 (176 B).  ⭐ EXTRACTED, NOT WRITTEN:
	the identical logic was already inline in `dualloop()`, and the extraction is what lets
	`bosa_singleloop_ctrl` reach it — 7.5.1 calls this function from BOTH servos
	(`re_callees --callers`: bosa_dualloop_ctrl 1x, bosa_singleloop_ctrl 1x).

	FIELD MAP, each confirmed by the array STRIDE the oracle indexes with, not by name:
	  ctrl+0x598 + 4*type -> calibrate.stable[type]      (4-byte stride, `lw`)
	  ctrl+0x550 +   type -> calibrate.intcoeff[type]    (1-byte stride, `lbu`)
	  ctrl+0x628 +   type -> config.range.intcoeff_max[type]   (1-byte, `lbu`)
	  ctrl+0x75c +   type -> config.bosa.intcoeff_init[type]   (1-byte, `lbu`)
	The 0x598 pair is corroborated independently: `optic_ctrl_reset` zeroes 0x598 AND 0x59c,
	which is exactly our `calibrate.stable[0]`/`[1]`.

	✅ NO KNOWN DIVERGENCE (#FAITHFUL-999zzzzzzzzzzh0, W329 O1-§4, Opus 2026-09-16). This block used to list two
	"deliberately left" divergences and both had ALREADY been closed by later patches; a census
	triage paraphrased the stale text into a false DIVERGENT. The record now:
	· The oracle's `(uint8_t)(coeff +/- 1) < 11` pre-check returning 0 (@0xdb18/0xdb20) IS ours:
	  optic_mpd_cint_set's `if (intcoeff > 10) return OPTIC_STATUS_OK;` (999zzzzzzzz3) inlines
	  to the same `sltiu 0xb` + `move $2,$zero`.
	· The 0x10dc collapse of ANY optic_mpd_biasmod_learn failure (`movz $16,$zero,$2` @0xdb40)
	  IS ours: OPTIC_STATUS_MPD_LEARN_REPORTED below.
	· Residual, unreachable: ours tests optic_ll_mpd_cint_set's return and would skip the
	  intcoeff store where the oracle stores unconditionally (@0xa800, its ll_cint_set returns
	  junk). Our ll_cint_set fails only for type >= 2 and both callers pass 0/1.
	⚠ `calibrate.stable[]` is a `bool[2]` in our header against the oracle's 4-byte-strided
	array — a WIDTH row that belongs to that member, not to this function.  Reading it as a
	truth value, as here, is correct either way.
*/
enum optic_errorcode optic_mpd_integration ( struct optic_control *p_ctrl,
					     const enum optic_current_type type,
					     bool *learn )
{
	enum optic_errorcode ret;

	if (p_ctrl->calibrate.stable[type] == true) {
		/* integration coefficient increasable ? */
		if (p_ctrl->calibrate.intcoeff[type] <
		    p_ctrl->config.range.intcoeff_max[type]) {
			ret = optic_mpd_cint_set ( p_ctrl, type,
					p_ctrl->calibrate.intcoeff[type] + 1 );
			if (ret != OPTIC_STATUS_OK)
				return ret;
		} else {
			/* Abias/Amod <-> LUT (learn -> LUT): TRY to learn, if the
			   learn thresholds are exceeded */
			ret = optic_mpd_biasmod_learn ( p_ctrl, type, learn );
			if (ret != OPTIC_STATUS_OK)
				/*@ #FAITHFUL-PORT oracle @0xdb38-0xdb40: `addiu $16,$zero,0x10dc'
				   followed by `movz $16,$zero,$2' IN THE DELAY SLOT of the exit
				   `j' — i.e. the oracle COLLAPSES any biasmod_learn failure to the
				   single positive sentinel +0x10dc = 4316, and returns 0 when learn
				   succeeded.  ⭐ THE SENTINEL IS NOT COSMETIC: bosa_dualloop_ctrl
				   tests for it EXACTLY (`beq $2,$23' @0x100a4, $23 preloaded with
				   0x10dc @0xffd4) and treats it as "skip this channel", while
				   bosa_singleloop_ctrl does NOT special-case it and aborts the tick
				   (`beqz $2,0x1037c' @0x10354).  Propagating the callee's own code
				   instead, as we did, makes that asymmetry unexpressible.
				   ⚠ 4316 IS POSITIVE and OPTIC_STATUS_MPD_LEARN_REPORTED was
				   declared by 999l precisely for this site and left unreferenced
				   until it landed.  This is its first consumer. */
				return OPTIC_STATUS_MPD_LEARN_REPORTED;
		}
	} else {
		/* integration coefficient decreasable ? */
		if (p_ctrl->calibrate.intcoeff[type] >
		    p_ctrl->config.bosa.intcoeff_init[type]) {
			ret = optic_mpd_cint_set ( p_ctrl, type,
					p_ctrl->calibrate.intcoeff[type] - 1 );
			if (ret != OPTIC_STATUS_OK)
				return ret;
		}
	}

	return OPTIC_STATUS_OK;
}

/*@*
	Program the MPD loop mode, re-latch the DACs, restore the integration coefficients, and
	re-program bias/mod from the temperature table.

	#FAITHFUL-PORT 7.5.1 `optic_mpd_loopmode` @0xcd14 (532 B), decoded instruction by
	instruction over the whole span.  Ours was 232 B: it set the loop mode and (on two arms)
	the integration coefficients, and did nothing else.  THE OTHER ~300 BYTES ARE REAL WORK.

	FIELD MAP.  Every offset below is corroborated, not assumed — `ctrl+0x784`/`0x78c` are
	ADJACENT in the oracle and our `table_temperature_corr`/`state.current_state` are adjacent
	at 0x9d0/0x9d8, the same 8-byte gap; and `ctrl+0x5e2` is identified as `config.temp_ref`
	by ROLE as well as width, because `goi_init_ctrl` seeds
	`calibrate.temperature_ext = config.temp_ref << 4` — the very expression the tail uses as
	its non-RUN temperature.
	  ctrl+0x730 config.bosa.loop_mode   ctrl+0x558 calibrate.powerlevel
	  ctrl+0x550/1 calibrate.intcoeff[]  ctrl+0x75c/d config.bosa.intcoeff_init[]
	  ctrl+0x690 &config.monitor         ctrl+0x610 &config.range
	  ctrl+0x5e2 config.temp_ref         ctrl+0x578 calibrate.temperature_ext
	  ctrl+0x784 table_temperature_corr  ctrl+0x78c state.current_state

	⭐⭐ THE INTCOEFF RE-APPLY ON THE OPENLOOP ARM IS THE OTHER HALF OF 999zzzze2's GPONSW-998
	DELETION.  That patch removed an inline block from the measure thread's openloop arm which
	hand-inlined `optic_mpd_cint_set` with the A1x shift base 7, arguing that the PRODUCER
	survives because 7.5.1 sets the coefficients at mode-change time.  This decode confirms it
	and supplies the missing piece: the oracle re-applies the CURRENT `calibrate.intcoeff[]`
	here, under the SAME predicate the deleted block used — `(ctrl->[0x550] & 0xffff0000) != 0`
	is exactly `intcoeff[0] != 0 || intcoeff[1] != 0`, the two bytes being the high half of
	that word on big-endian.  So the deleted predicate was right and only its location and its
	shift base were wrong.

	⚠ THE `< 11` BOUNDS ARE THE ORACLE'S, AT THE CALLER (@0xcdac, @0xcdc4, @0xce40, @0xce58),
	and they are NOT redundant with `optic_mpd_cint_set`'s own `> 10 -> POOR`: the oracle SKIPS
	the call and keeps going, where ours would return POOR and abandon the rest of the
	function.  Reproducing the caller-side test is what makes the two agree.
	⚠ COMBILOOP's bias bound is `1 <= v <= 10`, not `< 11` — `addiu $2,$6,-1` then
	`sltiu $2,0xa` @0xce3c-0xce40.  Zero is excluded there and only there.
	⚠ AND ITS TWO SOURCES DIFFER: COMBILOOP takes BIAS from `calibrate.intcoeff[]` (the live
	value) and MOD from `config.bosa.intcoeff_init[]` (the configured one).  Ours previously
	did only the intcoeff_init BIAS half — wrong source AND missing channel.

	⛔ THE RANGECHECK'S RETURN IS DELIBERATELY DISCARDED, and this is not an oversight to
	"fix": @0xcecc the oracle stores it to a local and then branches on the TABLE VALUE, never
	on the status, continuing with whatever index came back.  That is only safe because
	`optic_rangecheck_etemp_corr` writes `*temp_index` on BOTH error paths — which ours does
	too, made faithful by 999zzzb for this exact reason (a clamp to 0 on underrun and to
	tabletemp_extcorr_max on overflow).  `temp_index` is initialised anyway.

	⚠ THE ROW STRIDE DIFFERS AND THE FIELD ACCESS IS WHAT MATTERS.  The oracle indexes with
	`sll $3,$3,0x5` (32-byte rows) and reads ibias at row+0xc, imod at row+0x12; our
	`struct optic_table_temperature_corr` is 40 B with `ibiasimod` at 0x14, i.e. EXACTLY 8 B
	higher — our extra `laserref` member at 0xc.  Both are `(ibias[3], imod[3])` u16 pairs, so
	`.ibiasimod.ibias[powerlevel]` is the same datum.
	⛔ I CHECKED WHETHER THAT 8-BYTE DIFFERENCE IS WIRE-VISIBLE BEFORE ACCEPTING IT, because a
	row struct 8 B wider than stock's would be the 820/830 defect at table scale: it is not.
	`goi_function_table` slots 5/6 (FIO_GOI_TABLE_SET/_GET) declare 10/0 and 11/2 on BOTH
	sides — the table is transferred ELEMENT BY ELEMENT, never as a row.

	⬜ RESIDUAL, STATED: our `optic_ll_mpd_loop_set` keeps its ours-only 2nd parameter
	(`calibrate.loopmode`); W69 measured the oracle's `$4` as a DEAD parameter and its real
	arity as 2.  That is a separate ledgered row and is not touched here.
*/
enum optic_errorcode optic_mpd_loopmode ( struct optic_control *p_ctrl )
{
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	struct optic_config_bosa *bosa = &(p_ctrl->config.bosa);
	struct optic_calibrate *cal = &(p_ctrl->calibrate);
	uint16_t relatch = 0;
	uint16_t temp, temp_index = 0;
	uint16_t ibias, imod;

	switch (bosa->loop_mode) {
	case OPTIC_BOSA_NOLOOP:
	case OPTIC_BOSA_OPENLOOP:
		/*@ DAC RE-LATCH, both channels: read the register and write the SAME value back
		   (oracle @0xcd58-0xcd74, four calls, each return discarded).  The value does
		   not change; the write is the point, because the hardware only consumes the
		   register on a write. */
		if (optic_ll_mpd_bias_read ( &relatch ) == OPTIC_STATUS_OK)
			(void) optic_ll_mpd_bias_write ( relatch );
		if (optic_ll_mpd_mod_read ( &relatch ) == OPTIC_STATUS_OK)
			(void) optic_ll_mpd_mod_write ( relatch );

		ret = optic_ll_mpd_loop_set ( &(p_ctrl->config.monitor),
					      p_ctrl->calibrate.loopmode,
					      OPTIC_LOOPMODE_INTERBURST,
					      OPTIC_LOOPMODE_INTERBURST );
		if (ret != OPTIC_STATUS_OK)
			return ret;

		/*@ re-apply the CURRENT integration coefficients — oracle @0xcd94-0xcdd0 */
		if ((cal->intcoeff[OPTIC_BIAS] != 0) ||
		    (cal->intcoeff[OPTIC_MOD] != 0)) {
			if (cal->intcoeff[OPTIC_BIAS] < 11) {
				ret = optic_mpd_cint_set ( p_ctrl, OPTIC_BIAS,
							   cal->intcoeff[OPTIC_BIAS] );
				if (ret != OPTIC_STATUS_OK)
					return ret;
			}
			if (cal->intcoeff[OPTIC_MOD] < 11) {
				ret = optic_mpd_cint_set ( p_ctrl, OPTIC_MOD,
							   cal->intcoeff[OPTIC_MOD] );
				if (ret != OPTIC_STATUS_OK)
					return ret;
			}
		}
		break;
	case OPTIC_BOSA_DUALLOOP:
		ret = optic_ll_mpd_loop_set ( &(p_ctrl->config.monitor),
					      p_ctrl->calibrate.loopmode,
					      OPTIC_LOOPMODE_DUALLOOP,
					      OPTIC_LOOPMODE_DUALLOOP );
		if (ret != OPTIC_STATUS_OK)
			return ret;

		/*@ oracle @0xcdf4-0xce68: each channel under its own `< 11' caller-side bound */
		if (bosa->intcoeff_init[OPTIC_BIAS] < 11) {
			ret = optic_mpd_cint_set ( p_ctrl, OPTIC_BIAS,
						   bosa->intcoeff_init[OPTIC_BIAS] );
			if ( ret != OPTIC_STATUS_OK)
				return ret;
		}
		if (bosa->intcoeff_init[OPTIC_MOD] < 11) {
			ret = optic_mpd_cint_set ( p_ctrl, OPTIC_MOD,
						   bosa->intcoeff_init[OPTIC_MOD] );
			if (ret != OPTIC_STATUS_OK)
				return ret;
		}
		break;
	case OPTIC_BOSA_COMBILOOP:
		/*@ BIAS-ONLY re-latch here — the oracle @0xce0c-0xce18 does not touch mod */
		if (optic_ll_mpd_bias_read ( &relatch ) == OPTIC_STATUS_OK)
			(void) optic_ll_mpd_bias_write ( relatch );

		ret = optic_ll_mpd_loop_set ( &(p_ctrl->config.monitor),
					      p_ctrl->calibrate.loopmode,
					      OPTIC_LOOPMODE_INTERBURST,
					      OPTIC_LOOPMODE_DUALLOOP );
		if ( ret != OPTIC_STATUS_OK)
			return ret;

		/*@ oracle @0xce38-0xce50: BIAS from the LIVE coefficient, bound 1..10 */
		if ((cal->intcoeff[OPTIC_BIAS] >= 1) &&
		    (cal->intcoeff[OPTIC_BIAS] <= 10)) {
			ret = optic_mpd_cint_set ( p_ctrl, OPTIC_BIAS,
						   cal->intcoeff[OPTIC_BIAS] );
			if (ret != OPTIC_STATUS_OK)
				return ret;
		}
		/*@ oracle @0xce54-0xce68: MOD from the CONFIGURED coefficient, bound < 11 */
		if (bosa->intcoeff_init[OPTIC_MOD] < 11) {
			ret = optic_mpd_cint_set ( p_ctrl, OPTIC_MOD,
						   bosa->intcoeff_init[OPTIC_MOD] );
			if (ret != OPTIC_STATUS_OK)
				return ret;
		}
		break;
	}

	/*@ ============ THE COMMON TAIL, oracle @0xce6c-0xcf1c — EVERY arm reaches it ============
	   Re-program bias and mod from the temperature-correction table for the current power
	   level.  This is the largest single piece our version was missing: after a loop-mode
	   change we left both currents wherever they happened to be. */
	if (p_ctrl->state.current_state == OPTIC_STATE_RUN) {
		/*@ oracle @0xce80, the DELAY SLOT of the `j' taken when ctrl+0x78c == 9 */
		temp = cal->temperature_ext;
	} else {
		/*@ oracle @0xce84-0xcea0: the configured reference, scaled by the temperature
		   shift, through the CHECKED shift so a wrap is reported rather than silent. */
		temp = (uint16_t) optic_shift_u32 ( p_ctrl->config.temp_ref,
						    OPTIC_FLOAT2INTSHIFT_TEMPERATURE,
						    &ret );
		if (ret != OPTIC_STATUS_OK)
			return ret;
	}

	/* return DISCARDED on purpose — see the header block */
	(void) optic_rangecheck_etemp_corr ( &(p_ctrl->config.range), temp, &temp_index );

	/*@ #FAITHFUL-DEVIATION(temp table null), DEVIATIONS A51 (999zzzzzzzzzzl92, W604 §0xcd14): 7.5.1
	   reads the row with no NULL test (@0xceb4-0xced4); bosa_loopmode_set reaches here from an
	   ioctl before any GOI range set, when the table is NULL (stock oopses). Ours programs the
	   loop and returns without the bias/mod write. */
	if (p_ctrl->table_temperature_corr == NULL)
		return ret;

	ibias = p_ctrl->table_temperature_corr[temp_index].ibiasimod.ibias
			[cal->powerlevel];
	imod  = p_ctrl->table_temperature_corr[temp_index].ibiasimod.imod
			[cal->powerlevel];

	if (ibias != 0) {
		ret = optic_mpd_bias_set ( p_ctrl, ibias );
		if (ret != OPTIC_STATUS_OK)
			return ret;
	}
	if (imod != 0)
		ret = optic_mpd_mod_set ( p_ctrl, imod );

	return ret;
}

enum optic_errorcode optic_mpd_tia_offset_set ( struct optic_control *p_ctrl,
						const enum optic_gainbank
						gainbank )
{
	enum optic_errorcode ret;
	struct optic_calibrate *cal= &(p_ctrl->calibrate);
	int16_t dac_offset_tia_coarse, dac_offset_tia_fine;

	if (p_ctrl->config.debug_mode == true) {
		dac_offset_tia_coarse = cal->dbg_dac_offset_tia_c;
		dac_offset_tia_fine = cal->dbg_dac_offset_tia_f;
	} else {
		dac_offset_tia_coarse = cal->dac_offset_tia_c[gainbank];
		dac_offset_tia_fine = cal->dac_offset_tia_f[gainbank];
	}

	ret =  optic_ll_mpd_dac_set ( OPTIC_DAC_TIA_OFFSET,
				      dac_offset_tia_coarse,
				      dac_offset_tia_fine );
	if (ret != OPTIC_STATUS_OK)
		return ret;


	return ret;
}

/* ------------------------------------------------------------------------- */

/*@ #FAITHFUL-PORT 7.5.1 mpd_param_set @0xa4f0 (32 B) — #192, patch 920.
   Oracle body, COMPLETE (8 instructions):
       a4f0  lbu  $3, 0x0($5)     payload byte 0
       a4f4  lbu  $2, 0x1($5)     payload byte 1
       a4f8  lw   $4, 0x1460($4)  ctrl = *(p_dev + 0x1460)
       a4fc  sll  $3, $3, 0x8
       a500  or   $2, $2, $3      BIG-ENDIAN u16, assembled BYTE-WISE
       a504  sh   $2, 0x90c($4)   ctrl+0x90c = comp_reads
       a508  jr   $ra
       a50c  move $2, $zero       DELAY SLOT: literal 0, unconditionally
   ⚠ Zero callees, no lock, no NULL check, no range check. Return is always 0.
   ⚠⚠ ctrl+0x90c IS NOT WRITE-ONLY, and the probe that said so is the lesson (#FAITHFUL-999zzzzzzzzzzi1, W380
   C6c1).  An operand-position scan for `,0x90c(' finds exactly two `sh' (here, and optic_mpd_init's clear)
   and no load at THAT displacement -- but on big-endian this halfword store also writes byte 0x90d, and
   16 `lbu ...,0x90d(' readers (mpd_calibration, p_calibration, actual_levels, both cfratio finds) hand it
   to optic_ll_mpd_level_find as its settle argument.  A scan keyed on one displacement cannot see a wider
   store that covers it; key on the BYTE RANGE.  So comp_reads' low byte IS the settle, and both halves
   are written below. */
enum optic_errorcode mpd_param_set ( struct optic_device *p_dev,
				     struct optic_mpd_param *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;

	p_ctrl->mpd_comp_reads = param->comp_reads;
	/*@ #FAITHFUL-999zzzzzzzzzzi1 (W380 C6c1): the SAME `sh' @0xa504 writes the settle byte 0x90d. */
	p_ctrl->calibrate.mpd_settle = (uint8_t) (param->comp_reads & 0xff);

	return OPTIC_STATUS_OK;
}

const struct optic_entry mpd_function_table[OPTIC_MPD_MAX] =
{
/*  0 */  TE1in  (FIO_MPD_CFG_SET,     sizeof(struct optic_mpd_config),         mpd_cfg_set),
/*  1 */  TE1out (FIO_MPD_CFG_GET,     sizeof(struct optic_mpd_config),         mpd_cfg_get),
/*  2 */  TE1out (FIO_MPD_TRACE_GET,   sizeof(struct optic_mpd_trace),          mpd_trace_get),
/*  3 */  TE1in  (FIO_MPD_PARAM_SET,   sizeof(struct optic_mpd_param),          mpd_param_set),
};

/*! @} */

/*! @} */
