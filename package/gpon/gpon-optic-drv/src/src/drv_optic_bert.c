/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/

/** \file
   Device Driver, BERT Interface - Implementation
*/

/** \addtogroup MAPI_REFERENCE_GOI_INTERNAL Optical Interface API Reference - Internal
   @{
*/

/** \defgroup OPTIC_BERT_INTERNAL BERT Interface - Internal
   @{
*/

#include "drv_optic_api.h"
#include "drv_optic_common.h"
#include "drv_optic_bert_interface.h"

#include "drv_optic_mpd.h"
#include "drv_optic_register.h"
#include "drv_optic_ll_bert.h"
#include "drv_optic_ll_tx.h"
#include "drv_optic_ll_gtc.h"
#include "drv_optic_ll_pll.h"

/**
	The bert_cfg_set function is used to provide configurations for the
	BERT unit within the GOI module.

	\param param.pattern_mode           this parameter selects, if the BERT
	                                    pattern generator/receiver shall be
	                                    used (0) or the GTCPMAIF buffer (1).
	\param param.pattern_type           selects 4 pattern types for the
	                                    BERT pattern generator.
					    = 0: clock pattern (configurable
					         frequency and duty cycle)
                    			    = 1: PRBS pattern (multiple types)
                     			    = 2: fixed pattern (32 bit)
					    = 3: all-zero
	\param param.pattern_length         selects the length of each part of
	     				    the BERT pattern
	\param param.fixed_pattern          fixed pattern definition
	\param param.clock_period           selects the period of a clock
	                                    sub-pattern
	\param param.clock_high             selects the clock sub-pattern
					    duty cycle
	\param param.prbs_type              selects the PRBS pattern type
	\param param.datarate_tx_high       selects the transmit data rate
						- false: 1.244 Gbit/s
						- true : 2.488 Gbit/s
	\param param.datarate_rx_high       selects the treceive data rate
						- false: 1.244 Gbit/s
						- true : 2.488 Gbit/s
	\param param.loop_enable            enables loop back of transmitted
					    data to the receiver

	- pattern_type:
		(0): 1st part of the pattern -> BERT_CONTROL.mux_sel1
		(1): 2nd part of the pattern -> BERT_CONTROL.mux_sel2
                (2): 3rd part of the pattern -> BERT_CONTROL.mux_sel3
                (3): 4th part of the pattern -> BERT_CONTROL.mux_sel4
	- pattern_length:
		if (pattern_mode == 0)
			(0): write to BERT_CNT.endcounter_1
			(1): write to BERT_CNT.endcounter_2
			(2): write to BERT_CNT.endcounter_3
			(3): write to BERT_CNT.endcounter_4
		if (pattern_mode == 1)
			pattern_length[0] -> GTCPMAIF.LTSC.LEN
	- fixed_pattern:
		if (pattern_mode == 0)
			fixed_pattern[0] -> BERT_PATTERN.fixedin
		if (pattern_mode == 1)
			fixed_pattern[0] -> GTCPMAIF.LTSDATA0
			fixed_pattern[1] -> GTCPMAIF.LTSDATA1
			...
			fixed_pattern[19] -> GTCPMAIF.LTSDATA19
	- clock_period: -> BERT_CLK.genclkperiod
	- clock_high: -> BERT_CLK.genclkhi
	- prbs_type:
      switch(nPrbsType):
		- case(7) : BERT_CONTROL.prbs_sel = 7
		- case(11): BERT_CONTROL.prbs_sel = 11
		- case(15): BERT_CONTROL.prbs_sel = 15
		- case(18): BERT_CONTROL.prbs_sel = 18
		- case(21): BERT_CONTROL.prbs_sel = 21
		- case(23): BERT_CONTROL.prbs_sel = 23
		- case(31): BERT_CONTROL.prbs_sel = 31
		- default: error message
	- datarate_tx_high:
		- true : BERT_CONTROL.MODE_2G5_TX = 1
		- false: BERT_CONTROL.MODE_2G5_TX = 0
	- datarate_rx_high
		- true : BERT_CONTROL.MODE_2G5_RX = 1
		- false: BERT_CONTROL.MODE_2G5_RX = 0
	- loop_enable:
		- true : BERT_CONTROL.LOOPBACK_ENABLE = 1
		- false: BERT_CONTROL.LOOPBACK_ENABLE = 0

*/
/*@ #FAITHFUL-999zzzzd9 — RESTORING THE ORACLE'S TWO-LAYER SPLIT.
   7.5.1 keeps a thin ioctl verb and a ctrl-level body:
       bert_cfg_set            8 B  ->  optic_bert_config_set   524 B
       bert_mode_set          ...   ->  optic_bert_mode_set     416 B
   Our 4.5.0 lineage COLLAPSED both pairs, which is why four `optic_bert_*' names read as
   absent (the coverage ledger classes them MERGED, correctly). Un-collapsing them is
   required, not cosmetic: optic_target_level_find calls optic_bert_mode_set TWICE and has
   only a `p_ctrl' -- there is no p_dev to hand a verb, and fabricating one is forbidden.
   ⚠ The bodies are MOVED VERBATIM. The only edits are the signature and the deletion of the
   `p_ctrl = p_dev->p_ctrl' line, which is now the parameter. */
enum optic_errorcode optic_bert_config_set ( struct optic_control *p_ctrl,
                                    const struct optic_bert_cfg *param )
{
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	/* 995: named so the loop bound below and the array cannot drift apart. */
#define OPTIC_BERT_FIXED_PATTERN_WORDS 20
	uint32_t fixed_pattern[OPTIC_BERT_FIXED_PATTERN_WORDS];
	uint32_t words;
	uint8_t i;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	switch (param->pattern_mode) {
	case 0:
		ret = optic_ll_bert_analyzer_set ( OPTIC_ENABLE );
		fixed_pattern[0] = (param->fixed_pattern[0] << 24) |
				   (param->fixed_pattern[1] << 16) |
				   (param->fixed_pattern[2] << 8) |
				   (param->fixed_pattern[3]);

		break;
	case 1:
		ret = optic_ll_bert_analyzer_set ( OPTIC_DISABLE );
		/*@ 🔴🔴 995 — DELIBERATE NON-FAITHFULNESS, AND IT FIXES A LIVE KERNEL STACK SMASH.
		   The loop bound is `(param->pattern_length[0] + 3) / 4` where pattern_length[0] is a
		   uint8_t taken STRAIGHT FROM THE IOCTL PAYLOAD (the table entry is
		   `TE1in(FIO_BERT_CFG_SET, sizeof(struct optic_bert_cfg), ...)`, so the caller supplies
		   all 78+ bytes verbatim). At the maximum 255 that is (255+3)/4 = **64 iterations**
		   writing `fixed_pattern[0..63]` into an array of **20** words — 44 words, 176 bytes,
		   past the end. The saved return address sits well inside that span, so ONE payload byte
		   redirects execution in a function with no stack protector.
		   ⚠ The oracle has the same unbounded loop. We are NOT reproducing it, and that is a
		     considered choice with precedent: the #110 DS-PLOAM drain loop is the same shape —
		     the oracle's ring-full arm SPINS and ours is bounded, recorded as a deliberate
		     divergence rather than "fixed back". Faithfulness is a means to a working ONT, not
		     a reason to ship a reachable stack smash.
		   ⚠ THE CLAMP CANNOT CHANGE ANY CURRENTLY-CORRECT CALL. 20 words is 80 bytes of
		     pattern, i.e. every pattern_length[0] <= 80 behaves EXACTLY as before; only the
		     inputs that would have corrupted the stack are affected, and those cannot have been
		     producing a correct result.
		   ⚠ THE INPUT READ IS ALREADY IN BOUNDS and is left alone: at the old maximum i=63 the
		     widest index is fixed_pattern[i+3] = 66, inside the 78-byte source array. Only the
		     WRITE overflowed. Do not "also fix" the read — the i+0..i+3 sliding window (stepping
		     by ONE, not by four) is the oracle's own shape and changing it would alter the wire
		     semantics of every pattern.
		   ⭐ Found by a reconcile agent and verified here against the struct: fixed_pattern[78],
		     pattern_length[4], both uint8_t (drv_optic_bert_interface.h:78+). */
		/*@ #FAITHFUL-DEVIATION(bert pattern bound) — DEVIATIONS A62 (999zzzzzzzzzzl96 names the
		   995 clamp): 7.5.1 loops `k < (p[5]+3)>>2` with no bound (`slt` @0xdd44) into its 80-byte
		   stack array; pattern_length[0] <= 80 behaves identically. */
		words = ((uint32_t) param->pattern_length[0] + 3u) / 4u;
		if (words > OPTIC_BERT_FIXED_PATTERN_WORDS) {
			OPTIC_DEBUG_ERR("bert_cfg_set: pattern_length %u exceeds the %u-word "
					"buffer; clamping (995)",
					(unsigned) param->pattern_length[0],
					(unsigned) OPTIC_BERT_FIXED_PATTERN_WORDS);
			words = OPTIC_BERT_FIXED_PATTERN_WORDS;
		}
		for (i=0; i<words; i++) {
			fixed_pattern[i] = (param->fixed_pattern[i+0] << 24) |
					   (param->fixed_pattern[i+1] << 16) |
					   (param->fixed_pattern[i+2] << 8) |
					   (param->fixed_pattern[i+3]);
		}

		break;
	default:
		return OPTIC_STATUS_POOR;
	}
	if (ret != OPTIC_STATUS_OK)
		return ret;

	ret = optic_ll_bert_muxsel_set ( param->pattern_type[0],
                                               param->pattern_type[1],
                                               param->pattern_type[2],
                                               param->pattern_type[3] );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	if (param->pattern_mode == 0) {
		/* BERT mode */
		ret = optic_ll_bert_pattern_set ( fixed_pattern[0],
						    param->pattern_length[0],
						    param->pattern_length[1],
						    param->pattern_length[2],
						    param->pattern_length[3] );
	} else {
		/* GTC-PMA mode */
		ret = optic_ll_gtc_pattern_config_set ( OPTIC_PATTERNMODE_BERT,
							fixed_pattern,
							param->pattern_length[0]
							);
	}
	if (ret != OPTIC_STATUS_OK)
		return ret;

	ret = optic_ll_bert_clk_set ( param->clock_period,
					    param->clock_high );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	ret = optic_ll_bert_prbs_set ( param->prbs_type );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	ret = optic_ll_bert_speed_set ( param->datarate_tx_high,
                                              param->datarate_rx_high );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	if (param->loop_enable)
		ret = optic_ll_bert_loop_set (OPTIC_ENABLE );
	else
		ret = optic_ll_bert_loop_set (OPTIC_DISABLE );

	/*@ #FAITHFUL-PORT(473 bert cfg mode) — 999zzzzzzzzzzl96, W605 §0xdc84: 7.5.1's tail
	   @0xde30-0xde74, whatever loop_set returned: a one-byte fixed pattern of 0x00 / 0xff on
	   pattern type 2 records bert mode 0 / 1 in ctrl+0x914 (= bert_mode, the word
	   optic_bert_mode_set stores @0xe1d4 and bert_mode_get / optic_mpd_actual_levels /
	   optic_target_level_find read). Ours had no tail. */
	if ((param->pattern_type[0] == 2) && (param->pattern_length[0] == 1)) {
		if (param->fixed_pattern[0] == 0x00)
			p_ctrl->bert_mode = 0;		/*@ @0xde5c */
		if (param->fixed_pattern[0] == 0xff)
			p_ctrl->bert_mode = 1;		/*@ @0xde74 */
	}

	return ret;
}

enum optic_errorcode bert_cfg_set ( struct optic_device *p_dev,
                                    const struct optic_bert_cfg *param )
{
	/* thin verb — the oracle's is 8 bytes and does exactly this. */
	return optic_bert_config_set ( p_dev->p_ctrl, param );
}

/*@*
   The bert_cfg_get function is used to read back the basic configuration
   of measurement unit within the GOI module.

   Hardware programming details: See bert_cfg_set.
*/
enum optic_errorcode bert_cfg_get ( struct optic_device *p_dev,
                                    struct optic_bert_cfg *param)
{
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	enum optic_activation mode;
	enum optic_patternmode gtc_mode;
	uint32_t fixed_pattern[20];
	uint8_t i;
	(void) p_dev;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	memset(param, 0x00, sizeof(struct optic_bert_cfg));

	ret = optic_ll_bert_analyzer_get ( &mode );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	param->pattern_mode = (mode == OPTIC_ENABLE) ? 0 : 1;

	ret = optic_ll_bert_muxsel_get ( &(param->pattern_type[0]),
					       &(param->pattern_type[1]),
                                               &(param->pattern_type[2]),
                                               &(param->pattern_type[3]) );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	if (param->pattern_mode == 0) {
		/* BERT mode */
		ret = optic_ll_bert_pattern_get (
						&(fixed_pattern[0]),
						&(param->pattern_length[0]),
		 				&(param->pattern_length[1]),
                                                &(param->pattern_length[2]),
                                                &(param->pattern_length[3]) );

                param->fixed_pattern[0] = (fixed_pattern[0] >> 24) & 0xFF;
                param->fixed_pattern[1] = (fixed_pattern[0] >> 16) & 0xFF;
                param->fixed_pattern[2] = (fixed_pattern[0] >> 8) & 0xFF;
                param->fixed_pattern[3] = (fixed_pattern[0]) & 0xFF;

	} else {
		/* GTC-PMA mode */
		ret = optic_ll_gtc_pattern_config_get ( &gtc_mode,
							fixed_pattern,
							&(param->
							   pattern_length[0]) );

		if (gtc_mode != OPTIC_PATTERNMODE_BERT)
			ret = OPTIC_STATUS_ERR;
		else {
			for (i=0; i<(param->pattern_length[0]+3)/4; i++) {

				if (i >= sizeof(fixed_pattern))
					break;

				if ((i*4 +3) >=
				    ((uint8_t) sizeof(param->fixed_pattern)))
					break;

				param->fixed_pattern[i*4 +0] =
						(fixed_pattern[i] >> 24) & 0xFF;
                		param->fixed_pattern[i*4 +1] =
                				(fixed_pattern[i] >> 16) & 0xFF;
                		param->fixed_pattern[i*4 +2] =
                				(fixed_pattern[i] >> 8) & 0xFF;
                		param->fixed_pattern[i*4 +3] =
                				(fixed_pattern[i]) & 0xFF;
			}
		}
	}
	if (ret != OPTIC_STATUS_OK)
		return ret;

	ret = optic_ll_bert_clk_get ( &param->clock_period,
                                	    &param->clock_high );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	ret = optic_ll_bert_prbs_get ( &param->prbs_type );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	ret = optic_ll_bert_speed_get ( &param->datarate_tx_high,
                                              &param->datarate_rx_high );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	ret = optic_ll_bert_loop_get ( &mode );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	param->loop_enable = (mode == OPTIC_ENABLE) ? true : false;

	return ret;
}

/**
   The bert_enable function is used to enable the
   BERT unit within the GOI module.

*/
enum optic_errorcode bert_start ( struct optic_control *p_ctrl )
{
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	bool invert;

	/*@ ORACLE_FAITHFUL — oracle `bert_start` @0xe22c, 144 B, arity 1 (ctrl).
	   Factored out of bert_enable by patch 990 so that oracle slots 9 and 10
	   (`bert_enable_wo_calib` / `bert_disable_wo_calib`) have the leaf they tail-call.
	   The body is UNCHANGED from what bert_enable already did — this is a pure
	   re-parameterisation from p_dev to p_ctrl, deliberately not a rewrite.

	   ⭐ THE ORACLE'S ctrl OFFSETS MAP EXACTLY ONTO OUR FIELD NAMES, checked rather than
	   assumed: ctrl+0x5e8 = config.bias_polarity_regular (oracle tests `== 0`, i.e. the
	   inversion) · ctrl+0x5ec = config.mod_polarity_regular · ctrl+0x5fc = config.mode,
	   tested `== 1` where our `enum optic_manage_mode` has OPTIC_OMU == 1, and `== 2` in
	   bert_enable where OPTIC_BOSA == 2.

	   🔴🔴 AND THE TWO A1X CHIP-VERSION BRANCHES ARE REMOVED HERE, ON EVIDENCE. I first wrote
	   that they were dead code folded away by the build config — THAT WAS WRONG, and the
	   disassembly said so: BOTH `optic_ll_tx_biaspath_data_set` call sites were emitted, one
	   with `a0 = 0xf` and one with `a0 = 0`. Cause: `drv_optic_common.h` defines BOTH
	   CONFIG_WITH_FALCON_A1X (:1277) AND CONFIG_WITH_FALCON_A2X (:1278), which selects the
	   RUNTIME `chip_version` flavour of is_falcon_chip_a1x() — so the branch is live.
	   The oracle has NO such branch, measured directly rather than read off the spec:
	     · `./re_callees.py --ko mod_optic bert_start` = optic_ll_tx_biaspath_data_set **x1**
	     · that one site is @0xe25c with `addiu $4,$zero,0xf` in the delay slot @0xe260
	     · and step 2's a1 is an unconditional `sltiu $5,$5,0x1` @0xe258 on ctrl+0x5e8
	   The oracle is ALSO a dual-chip build (`chip_version` is a live OBJECT in it too), so
	   its unconditional write is a 7.5.1 decision, not an artefact of our build flags.
	   ⇒ 7.5.1 dropped the A12 BIASPATH-bit-3 workaround from this path. Keeping it would be
	   an ours-extra branch on the laser bias path, which §REFUTED settles: faithful means
	   working like stock, and a mismatch is a missed faithful step, never a licence. */
	ret = optic_ll_bert_counter_config (OPTIC_BERTCNT_RESET);
	if (ret != OPTIC_STATUS_OK)
		return ret;

	/*@ oracle step 2, @0xe258: a1 = `sltiu $5,$5,0x1` on ctrl+0x5e8, UNCONDITIONAL.
	   The `is_falcon_chip_a1x() ? true : ...` arm this replaces was live (both chip
	   CONFIGs are defined ⇒ runtime chip_version) and the oracle has no counterpart. */
	invert = !(p_ctrl->config.bias_polarity_regular);
	
	/* bias path: flip, invert, burst, power forced */
	optic_ll_tx_path_activate (OPTIC_BIAS, invert);
	/*@ oracle step 3, @0xe25c: ONE call site, `a0 = 0xf` in the delay slot @0xe260.
	   The A12 `data_prg = 0` arm removed here was LIVE, not folded — see the note above. */
	optic_ll_tx_biaspath_data_set (0xF);
	/* invert modulation polarity is mode dependend */
	if (p_ctrl->config.mode == OPTIC_OMU)
		invert = !p_ctrl->config.mod_polarity_regular;
	else
		invert = p_ctrl->config.mod_polarity_regular;

	/* data path: flip, invert, burst, power forced */
	optic_ll_tx_path_activate (OPTIC_MOD, invert);

	ret = optic_ll_bert_analyzer_set (OPTIC_ENABLE);
	if (ret != OPTIC_STATUS_OK)
		return ret;

	/* activate data/bias path for bert */
	/* only for datapath enable bert! */
	ret = optic_ll_tx_path_bert_set (OPTIC_ENABLE);
	if (ret != OPTIC_STATUS_OK)
		return ret;

	/*@ oracle @0xe2a8: this last call is a TAIL CALL (`j`), a0 = 2 set before the jump */
	return optic_ll_bert_counter_config (OPTIC_BERTCNT_RUN);
}

/*@*
   Enable the BERT unit (ABI slot 2, FIO_BERT_ENABLE).

   The oracle's `bert_enable` @0xe2bc has EXACTLY two callees, verified with
   `./re_callees.py --ko mod_optic bert_enable` (`bert_start`, and
   `optic_mpd_ota_calibration` as a TAIL CALL):

       bert_start(ctrl);
       if (ctrl->config.mode == OPTIC_BOSA)        <- oracle: ctrl+0x5fc == 2
               return optic_mpd_ota_calibration(...);

   Ported by 999zzzzf6 (the note in the body). Slot 9, bert_enable_wo_calib, is the bare
   bert_start.
   ⚠ Do not "simplify" either slot into the other: they are DIFFERENT verbs in stock and only
   one of them calibrates.
*/
enum optic_errorcode bert_enable ( struct optic_device *p_dev )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	enum optic_errorcode ret;

	/*@ #FAITHFUL-999zzzzf6 -- 7.5.1's bert_enable is NOT a bare tail call into
	   bert_start: that is what its SIBLING bert_enable_wo_calib does (oracle 8 B,
	   a single `j bert_start'), and OUR bert_enable had been a copy of the sibling.
	   The real one runs the OTA calibration afterwards.
	   Guard, from port_scoping/a4_specs/W78_OTA_CALIBRATION_CALL_SITES.md SS16 row
	   3: `bert_start(ctrl) == 0' AND `ctrl+0x5fc == 2',
	   both as fall-through branches, then a TAIL CALL whose value is propagated
	   verbatim.  W78 notes the two functions are byte-identical in the oracle and
	   differ only in which relocation the worker call carries.
	   `ctrl+0x5fc' is config.mode and `== 2' is EXACTLY OPTIC_BOSA:
	   enum optic_manage_mode is { OPTIC_NOMODE=0, OPTIC_OMU=1, OPTIC_BOSA=2,
	   OPTIC_BOSA_2=3 }, so the common `!= OPTIC_OMU' idiom would be LOOSER -- it
	   also admits NOMODE and BOSA_2.  Do not substitute it.
	   ⚠ The mode-gate failure returns the ZERO already in $2 (i.e. bert_start's own
	   success), not an error: W78 SS16.1 records that the five `mode == 2' sites use
	   THREE different failure conventions (-1, 0, +4017) and must not be unified. */
	ret = bert_start ( p_ctrl );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	if (p_ctrl->config.mode != OPTIC_BOSA)
		return ret;

	return optic_mpd_ota_calibration ( p_ctrl );
}

/*@*
   Enable the BERT unit without the OTA calibration (ABI slot 9).

   ORACLE_FAITHFUL — oracle `bert_enable_wo_calib` @0xe308, 8 B: a single `j bert_start`
   with `lw $4, 0x1460($4)` in the delay slot, i.e. the ONLY thing it does is dereference
   p_dev->p_ctrl. Return value is bert_start's, verbatim.
*/
enum optic_errorcode bert_enable_wo_calib ( struct optic_device *p_dev )
{
	return bert_start ( p_dev->p_ctrl );
}

/**
   The bert_stop function tears down the BERT unit and restores the invert bit settings.
*/
enum optic_errorcode bert_stop ( struct optic_control *p_ctrl )
{
	enum optic_errorcode ret = OPTIC_STATUS_OK;

	/*@ ORACLE_FAITHFUL — oracle `bert_stop` @0xe310, 100 B, arity 1 (ctrl). Factored out of
	   bert_disable, body unchanged.
	   ⚠ optic_ll_tx_path_init's return value is DISCARDED, and that is faithful, not sloppy:
	   the oracle's `bnez $2` @0xe350 tests the value returned by the analyzer_set call at
	   0xe348, and nothing spills tx_path_init's $2 before it is overwritten. Adding an error
	   check here would be a divergence. */
	ret = optic_ll_bert_counter_config ( OPTIC_BERTCNT_FREEZE );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	/* reset values */
	optic_ll_tx_path_init (p_ctrl->config.mode,
		!p_ctrl->config.bias_polarity_regular, 
		!p_ctrl->config.mod_polarity_regular);

	ret = optic_ll_bert_analyzer_set (OPTIC_DISABLE);
	if (ret != OPTIC_STATUS_OK)
		return ret;

	/*@ oracle @0xe360: TAIL CALL (`j`), a0 = 0 set at 0xe35c */
	return optic_ll_tx_path_bert_set (OPTIC_DISABLE);
}

/**
   Disable the BERT unit (ABI slot 3, FIO_BERT_DISABLE).

   ⚠ Unlike its enable counterpart this one is COMPLETE: the oracle's `bert_disable` has no
   calibration step to omit, so slots 3 and 10 are legitimately the same two instructions in
   stock too.
*/
enum optic_errorcode bert_disable ( struct optic_device *p_dev )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	enum optic_errorcode ret;

	/*@ #FAITHFUL-999zzzzf6 -- 7.5.1's bert_disable is NOT a bare tail call into
	   bert_stop: that is what its SIBLING bert_disable_wo_calib does (oracle 8 B,
	   a single `j bert_stop'), and OUR bert_disable had been a copy of the sibling.
	   The real one runs the OTA calibration afterwards.
	   Guard, from port_scoping/a4_specs/W78_OTA_CALIBRATION_CALL_SITES.md SS16 row
	   4: `bert_stop(ctrl) == 0' AND `ctrl+0x5fc == 2',
	   both as fall-through branches, then a TAIL CALL whose value is propagated
	   verbatim.  W78 notes the two functions are byte-identical in the oracle and
	   differ only in which relocation the worker call carries.
	   `ctrl+0x5fc' is config.mode and `== 2' is EXACTLY OPTIC_BOSA:
	   enum optic_manage_mode is { OPTIC_NOMODE=0, OPTIC_OMU=1, OPTIC_BOSA=2,
	   OPTIC_BOSA_2=3 }, so the common `!= OPTIC_OMU' idiom would be LOOSER -- it
	   also admits NOMODE and BOSA_2.  Do not substitute it.
	   ⚠ The mode-gate failure returns the ZERO already in $2 (i.e. bert_stop's own
	   success), not an error: W78 SS16.1 records that the five `mode == 2' sites use
	   THREE different failure conventions (-1, 0, +4017) and must not be unified. */
	ret = bert_stop ( p_ctrl );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	if (p_ctrl->config.mode != OPTIC_BOSA)
		return ret;

	return optic_mpd_ota_calibration ( p_ctrl );
}

/*@*
   Disable the BERT unit (ABI slot 10).

   ORACLE_FAITHFUL — oracle `bert_disable_wo_calib` @0xe3c0, 8 B, pure tail call into
   `bert_stop` with p_dev->p_ctrl loaded in the delay slot.
*/
enum optic_errorcode bert_disable_wo_calib ( struct optic_device *p_dev )
{
	return bert_stop ( p_dev->p_ctrl );
}

/*@ #FAITHFUL-PORT 7.5.1 optic_bert_disable @0xe3c8 (12 B) — #192, patch 999.
   The whole function, all three instructions:
       lui   $4, %hi(optic_ctrl)          ; R_MIPS_HI16 optic_ctrl
       j     bert_stop                    ; R_MIPS_26 — a TAIL CALL, not a jal
       addiu $4, $4, %lo(optic_ctrl)      ; DELAY SLOT: a0 = &optic_ctrl[0]
   ⇒ ARITY 0. It takes no argument and reaches the control block through the module GLOBAL,
     which is what makes it callable from outside the ioctl layer — the reason it is exported.
   ⚠ `j` not `jal`: a tail call. Both carry R_MIPS_26 against .text and only `jal` is an
     ordinary call, so a walker that filters on the mnemonic alone would miss this callee
     entirely (§jal vs j).
   ⭐ WHY THIS IS WORTH THE FOUR LINES DESPITE HAVING NO CONSUMER: it is pure ABI-SURFACE
     PARITY. The oracle exports it and no stock module imports it (verified across all 53
     objects in the stack), so landing it changes no behaviour today — but an absent export is
     indistinguishable from an absent implementation to anything checking the symbol table, and
     our import/export diff against the oracle is one of the few whole-module invariants we
     have. Cheap to add, and it removes a permanent asterisk from that diff.
   ⚠ Instance 0 only, exactly as the oracle does — `optic_ctrl` is an array of
     OPTIC_INSTANCES_MAX and the oracle takes its base address with no index arithmetic. */
enum optic_errorcode optic_bert_disable ( void )
{
	return bert_stop ( &optic_ctrl[0] );
}
EXPORT_SYMBOL(optic_bert_disable);

/**
   The bert_synchronize function is used to force synchronisation of the
   received PRBS pattern to the internal PRBS generator within the GOI module.

*/
enum optic_errorcode bert_synchronize ( struct optic_device *p_dev )
{
	(void) p_dev;

	optic_ll_bert_sync ();
	return OPTIC_STATUS_OK;
}


/*@*
   The bert_status_get function is used to read back the status
   of measurement unit within the GOI module.

*/
enum optic_errorcode bert_status_get ( struct optic_device *p_dev,
                                       struct optic_bert_status *param )
{
	bool bert_on = false;

	if (param == NULL)
		return OPTIC_STATUS_ERR;		/* -1, oracle has this guard */

	memset(param, 0x00, sizeof(struct optic_bert_status));

	/*@ #FAITHFUL-999zzzzfd -- WE WERE READING THE WRONG REGISTER, and it is wire-visible.
	   `bert_enable' is FIO_BERT_STATUS_GET's payload word at +0x00 (W74 SS8, uint32_t, named
	   from the oracle's own help blob AND its printf format).  The oracle sources it from
	   `optic_ll_tx_path_bert_get' -- we used `optic_ll_bert_analyzer_get'.  Those are two
	   DIFFERENT registers and two different bits, decoded from the oracle:
	       optic_ll_tx_path_bert_get  @0x16040: `lw +0x200' then `ext $3,$3,0x9,0x1'  -> bit 9
	                                            of the TX-slice datapath register
	       optic_ll_bert_analyzer_get @0x19364: `lw +0x300' then `andi $3,$3,0x1'     -> bit 0
	                                            of the BERT control register
	   So stock reports "the TX datapath is routed through the BERT" and we reported "the BERT
	   analyzer is enabled".  ⚠ The oracle HAS optic_ll_bert_analyzer_get (44 B) and simply does
	   not call it from this verb, so this is not an absence -- it is the wrong choice of two
	   available getters, which is why no coverage instrument could see it.  ko_audit found it as
	   an OURS-EXTRA-CALLEE row with no artefact annotation; that is what made it worth a decode.
	   ⚠ BOTH CALLEE RETURNS ARE DISCARDED, and that is the oracle's behaviour, not sloppiness:
	   W74 SS8 shows `move $2,$zero' in the delay slot of the final `j', with neither callee's $2
	   tested.  A failed register read therefore reports zeros and success, exactly as stock does.
	   Do not "harden" this into an error path 7.5.1 does not have.
	   ⚠ The oracle compares the word it received against the literal 1 (`xori`+`sltiu` @0xdc28),
	   not against a truthiness -- preserved below. */
	(void) optic_ll_tx_path_bert_get ( &bert_on );

	param->bert_enable = (bert_on == true) ? 1 : 0;

	(void) optic_ll_bert_counter_get ( &(param->word_cnt),
	                                  &(param->error_cnt) );

	return OPTIC_STATUS_OK;
}

/**
   The bert_mode_set function is used to set one of the basic BERT
   configurations.

*/
enum optic_errorcode optic_bert_mode_set ( struct optic_control *p_ctrl,
                                           const uint32_t mode )
{
	struct optic_bert_cfg bert_cfg;
	uint8_t i;

	bert_cfg.pattern_mode = 0;

	switch (mode) {
	case OPTIC_BERT_CONST_ZERO:
		for (i=0; i<4; i++) {
			bert_cfg.pattern_type[i] = 2;
			bert_cfg.pattern_length[i] = 1;
			bert_cfg.fixed_pattern[i] = 0;
		}
		bert_cfg.clock_period = 0;
		bert_cfg.clock_high = 0;
		bert_cfg.prbs_type = 0;
		bert_cfg.datarate_tx_high = false;
		bert_cfg.datarate_rx_high = false;
		bert_cfg.loop_enable = false;
		break;
	case OPTIC_BERT_CONST_ONE:
		for (i=0; i<4; i++) {
			bert_cfg.pattern_type[i] = 2;
			bert_cfg.pattern_length[i] = 1;
			bert_cfg.fixed_pattern[i] = 255;
		}
		bert_cfg.clock_period = 0;
		bert_cfg.clock_high = 0;
		bert_cfg.prbs_type = 0;
		bert_cfg.datarate_tx_high = false;
		bert_cfg.datarate_rx_high = false;
		bert_cfg.loop_enable = false;
		break;
	/*@ 7.5.1 optic_bert_mode_set @0xe058 — the FAST_CLOCK (2) and CLOCK (3) arms. #192, patch 999,
	   #FAITHFUL-PORT(999zzzzzzzzzzj5) (W405 OR-01).
	   ⭐ THE ARMS ARE NOT IN SOURCE ORDER: the oracle dispatches through `jr $2` on a table at
	     `.rodata + 0x970 + 4*mode` (bounded by `sltiu $2,$5,0x20`): mode 0 -> 0xe098, 1 -> 0xe0c8,
	     2 -> 0xe150, 3 -> 0xe10c, 4/5/6 -> 0xe1e8 (the -4001 reject), 7 -> 0xe198.
	   The struct is built at sp+0x10 (`addiu $5,$sp,0x10` @0xe1dc is a1 of optic_bert_config_set),
	   packed: pattern_mode +0, pattern_type[4] +1, pattern_length[4] +5, fixed_pattern[78] +9,
	   clock_period +0x57 (sp+0x67), clock_high +0x58, prbs_type +0x59, datarate_tx_high +0x5a (sp+0x6a),
	   datarate_rx_high +0x5e (sp+0x6e), loop_enable +0x62 (sp+0x72). optic_bert_config_set reads
	   +0x5a/+0x5e into optic_ll_bert_speed_set (@0xdde8-0xddf8) and +0x62 as loop_enable (@0xde04).
	   Entry zeroes tx_high and loop_enable (`swl/swr $zero` 0x6a/0x6d and 0x72/0x75 @0xe064-0xe078);
	   each arm then writes rx_high: CONST_ZERO/ONE 0 (@0xe100/0xe108), CLOCK 1 (@0xe144/0xe14c, value
	   from `addiu $2,$zero,1` @0xe130), FAST_CLOCK 1 (@0xe18c/0xe194, @0xe17c), PRBS 0 (@0xe1cc/0xe1d0).
	   ⚠ Until r551 both clock arms stored rx_high = FALSE: that reading was made against our old 93-byte
	     struct, in which sp+0x6e lay past the end and the store "could not be named"; the struct was then
	     widened to the oracle's 102 bytes and that store IS datarate_rx_high. goi_init_ctrl runs mode 2 on
	     every GOI init (both sides), so BERT_CONTROL (pma+0x300) bit 17 is set on stock after every boot
	     — optic_ll_bert_speed_set ORs 0x20000 iff rx_high != 0 — and was clear on ours.
	   THE FAST_CLOCK ARM @0xe150: type=2, length=2, fixed=0xAA (`addiu $6,$zero,-0x56`, a 1-0-1-0 bit
	     pattern) over the 4 lanes, clock_period=1, clock_high=1 (sb @0x67/0x68), prbs_type=0. */
	case OPTIC_BERT_FAST_CLOCK:
		for (i=0; i<4; i++) {
			bert_cfg.pattern_type[i] = 2;
			bert_cfg.pattern_length[i] = 2;
			bert_cfg.fixed_pattern[i] = 0xAA;
		}
		bert_cfg.clock_period = 1;
		bert_cfg.clock_high = 1;
		bert_cfg.prbs_type = 0;
		bert_cfg.datarate_tx_high = false;
		bert_cfg.datarate_rx_high = true;
		bert_cfg.loop_enable = false;
		break;
	/*@ THE CLOCK ARM @0xe10c: lane 0 length=2, the rest 0; clock_period=4, clock_high=2 (a square wave),
	   prbs_type=0, rx_high=1 as above. (Its datarate_rx_high was `true` in 4.5.0, set false by patch 999
	   on the 93-byte reading, and is `true` again since 999zzzzzzzzzzj5.) */
	case OPTIC_BERT_CLOCK:
		for (i=0; i<4; i++) {
			bert_cfg.pattern_type[i] = 0;
			bert_cfg.pattern_length[i] = 0;
			bert_cfg.fixed_pattern[i] = 0;
		}
		bert_cfg.pattern_length[0] = 2;

		bert_cfg.clock_period = 4;
		bert_cfg.clock_high = 2;
		bert_cfg.prbs_type = 0;
		bert_cfg.datarate_tx_high = false;
		bert_cfg.datarate_rx_high = true;
		bert_cfg.loop_enable = false;
		break;
	case OPTIC_BERT_PRBS7:
	case OPTIC_BERT_PRBS11:
	case OPTIC_BERT_PRBS15:
	case OPTIC_BERT_PRBS18:
	case OPTIC_BERT_PRBS21:
	case OPTIC_BERT_PRBS23:
	case OPTIC_BERT_PRBS31:
		for (i=0; i<4; i++) {
			bert_cfg.pattern_type[i] = 1;
			bert_cfg.pattern_length[i] = 2;
			bert_cfg.fixed_pattern[i] = 0;
		}
		bert_cfg.clock_period = 0;
		bert_cfg.clock_high = 0;
		bert_cfg.prbs_type = mode;
		bert_cfg.datarate_tx_high = false;
		bert_cfg.datarate_rx_high = false;
		bert_cfg.loop_enable = false;
		break;
	default:
		return OPTIC_STATUS_POOR;
	}

	/*@ 7.5.1 optic_bert_mode_set @0xe1d4 `sw $5,0x914($4)` — RECORD THE MODE.
	   🔴 THIS STORE WAS MISSING and it is a real omission, not a cosmetic one: without it
	   ctrl->bert_mode stays 0, so bert_mode_get would report CONST_ZERO for every mode, and
	   the two un-ported readers (optic_mpd_actual_levels, optic_target_level_find) would
	   later see a wrong mode rather than an absent one — the failure mode that is hardest to
	   notice. Stored BEFORE the delegation, matching the oracle, so a failing bert_cfg_set
	   still leaves the requested mode recorded. */
	p_ctrl->bert_mode = (uint32_t) mode;

	return optic_bert_config_set ( p_ctrl, &bert_cfg );
}

enum optic_errorcode bert_mode_set ( struct optic_device *p_dev,
                                     const struct optic_bert_mode *param )
{
	/* thin verb. ⚠ `mode' is widened to uint32_t here on purpose: the oracle's
	   ctrl-level function takes a raw word (it is what lands in ctrl->bert_mode),
	   and optic_target_level_find passes the literal 0x1f, which is not an
	   enum optic_bert_modi value. */
	return optic_bert_mode_set ( p_dev->p_ctrl, (uint32_t) param->mode );
}

/*@ #FAITHFUL-PORT 7.5.1 bert_mode_get @0xdb90 (32 B) — #192, patch 970. Table slot 7.
   Oracle body, all eight instructions:
       beqz  $5, 0xdba8              ; if (param == NULL) -> return -1
       lw    $2, 0x1460($4)          ; DELAY SLOT, UNCONDITIONAL: ctrl = p_dev->p_ctrl
       lw    $3, 0x914($2)          ; the stored mode, a FULL 32-bit word
       move  $2, $zero               ; ret = 0
       jr    $ra
       sw    $3, 0x0($5)             ; DELAY SLOT: *(uint32_t *)param = mode
     0xdba8: jr $ra ; addiu $2,$zero,-0x1   ; the NULL arm returns literal -1
   ⚠ The NULL check is UNREACHABLE THROUGH THE IOCTL — optic_ll_copy always passes
     p_dev->io_buf, which is never NULL — and it is ported anyway, because it is two
     instructions and the function is reachable from anywhere else that gains a caller.
     The spec makes the same point; this is not an accident of transcription.
   ⚠ Returns literal -1 (OPTIC_STATUS_ERR), NOT -5 and NOT -3011. Quoted from the operand. */
enum optic_errorcode bert_mode_get ( struct optic_device *p_dev,
				     struct optic_bert_mode *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	param->mode = (enum optic_bert_modi) p_ctrl->bert_mode;

	return OPTIC_STATUS_OK;
}

/**
   The bert counters are resetted.

*/
enum optic_errorcode bert_counter_reset ( struct optic_device *p_dev )
{
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	(void) p_dev;

	ret = optic_ll_bert_counter_config ( OPTIC_BERTCNT_RESET );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	ret = optic_ll_bert_counter_config ( OPTIC_BERTCNT_RUN );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	return ret;
}
/* ------------------------------------------------------------------------- */

const struct optic_entry bert_function_table[OPTIC_BERT_MAX] =
{
/*  0 */  TE1in  (FIO_BERT_CFG_SET,     sizeof(struct optic_bert_cfg),
					bert_cfg_set),
/*  1 */  TE1out (FIO_BERT_CFG_GET,     sizeof(struct optic_bert_cfg),
					bert_cfg_get),
/*  2 */  TE0    (FIO_BERT_ENABLE,      bert_enable),
/*  3 */  TE0    (FIO_BERT_DISABLE,     bert_disable),
/*  4 */  TE0    (FIO_BERT_SYNC,        bert_synchronize),
/*  5 */  TE1out (FIO_BERT_STATUS_GET,  sizeof(struct optic_bert_status),
					bert_status_get),
/*  6 */  TE1in  (FIO_BERT_MODE_SET,    sizeof(struct optic_bert_mode),
					bert_mode_set),
/*  7 */  TE1out (FIO_BERT_MODE_GET,    sizeof(struct optic_bert_mode),
					bert_mode_get),
/*  8 */  TE0    (FIO_BERT_CNT_RESET,   bert_counter_reset),
/* 990 — slots 9 and 10. ⚠ optic_ioctl asserts _IOC_NR(id) == index, so these MUST be
   contiguous with slot 8: appending 10 without 9 would make every bert ioctl from 9 up
   return -EINVAL. Both are 0/0 payload in the oracle (TE0). */
/*  9 */  TE0    (FIO_BERT_ENABLE_WITHOUT_CALIBRATION,  bert_enable_wo_calib),
/* 10 */  TE0    (FIO_BERT_DISABLE_WITHOUT_CALIBRATION, bert_disable_wo_calib),
};

/*! @} */

/*! @} */
