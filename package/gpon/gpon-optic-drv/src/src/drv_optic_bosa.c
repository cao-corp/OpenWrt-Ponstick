/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/

/** \file
   Device Driver, BOSA Interface - Implementation
*/

/** \addtogroup MAPI_REFERENCE_GOI_INTERNAL Optical Interface API Reference - Internal
   @{
*/

/** \defgroup OPTIC_BOSA_INTERNAL BOSA Interface - Internal
   @{
*/

#include "drv_optic_api.h"
#include "drv_optic_common.h"
#include "drv_optic_bosa_interface.h"
#include "drv_optic_bosa.h"

#include "drv_optic_calc.h"
#include "drv_optic_fcsi.h"
#include "drv_optic_rx.h"
#include "drv_optic_tx.h"
#include "drv_optic_dcdc_apd.h"
#include "drv_optic_mpd.h"
#include "drv_optic_ll_fcsi.h"
#include "drv_optic_ll_mm.h"
#include "drv_optic_ll_mpd.h"
#include "drv_optic_ll_pll.h"
#include "drv_optic_ll_rx.h"
#include "drv_optic_ll_tx.h"
#include "drv_optic_ll_gpio.h"
#include "drv_optic_ll_int.h"
#include "drv_optic_ll_dcdc_apd.h"

/*@ Pin the recovered 7.5.1 wire size so a future field edit cannot silently re-break the ioctl
   number (the size is encoded in it). 22 = 0x16, confirmed by the oracle's usage[] block, a
   byte-offset decode of its handler, and the oracle's own ioctl id 0x8016cf00. */
typedef char optic_bosa_rx_config_is_22_bytes[
	(sizeof(struct optic_bosa_rx_config) == 22) ? 1 : -1];

/**
	Set the BOSA receiver configuration
*/
enum optic_errorcode bosa_rx_cfg_set ( struct optic_device *p_dev,
                                       const struct optic_bosa_rx_config
                                       *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	struct optic_config_bosa *bosa = &(p_ctrl->config.bosa);
	enum optic_errorcode ret = OPTIC_STATUS_OK;

	/*@ Oracle bosa_rx_cfg_set range-checks ONLY the two lol bytes against 0x65 (@0xec2c /
	   @0xec3c) and validates nothing else -- notably NOT los set >= clear. Reproduce that. */
	if (param->lol_threshold_set > 100)
		return OPTIC_STATUS_POOR;
	if (param->lol_threshold_clear > 100)
		return OPTIC_STATUS_POOR;

	bosa->dead_zone_elimination = param->dead_zone_elimination;	/*@ raw, @0xec58 */
	bosa->threshold_lol_set     = param->lol_threshold_set;
	bosa->threshold_lol_clear   = param->lol_threshold_clear;
	bosa->los_threshold_set     = param->los_threshold_set;
	bosa->los_threshold_clear   = param->los_threshold_clear;
	bosa->rx_overload_threshold = param->rx_overload_threshold;
	bosa->power_threshold_high  = param->power_threshold_high;
	bosa->power_threshold_low   = param->power_threshold_low;

	/* ready to read tables & read configs */
	p_ctrl->state.config_read[OPTIC_CONFIGTYPE_BOSA_RX] = true;
	/*@ 🔴 #FAITHFUL (W50 SELF-BLOCK): the CONFIG transition is GATED ON state == INIT in the
	   oracle, and the config_read flag is set REGARDLESS. Four of the oracle's eight `*_cfg_set'
	   handlers carry this guard; we had it in NONE of them, so every config-set ioctl demoted the
	   FSM out of RUN, and each demotion auto-advances CONFIG->TABLE_INIT->TABLE_CALC->CALIBRATE,
	   where `goi_init_ctrl' calls `optic_mm_init' -- the module's SOLE clearer of the measurement
	   walk (`measure_index[0..19]' plus a 20x40-byte memset of the history). So a re-issued
	   cfg_set wipes the entire measurement accumulator. Measured on our side:
	     state_history OURS  "9 8 4 3 2 8 4 3 2 9"   (cycling)
	     state_history STOCK "9 8 4 3 2 1 6 0 0 0"   (enters RUN once and stays)
	   ⭐ W50's ring-content discriminator identifies the cause from that history alone: a ring
	   containing the **2** means a RE-ISSUED cfg_set (as opposed to `6 8 6 8' = the state_set(9)
	   mpd retry, or `3 4 8 9' with no 2 = event injection). Ours contains the 2.
	   ORACLE bosa_rx_cfg_set @0xec1c: reads 0x78c @0xec4c; `0xecb8 bne $2,$6,0xecd4' with $6 = 1 @0xec44.
	   ⚠ THE FLAG IS SET UNCONDITIONALLY AND THAT ASYMMETRY IS DELIBERATE. In all four
	   guarded oracle handlers the `config_read[]' store lands BEFORE or IN the branch --
	   `goi_cfg_set' stores at 0x71c4 immediately before the `bne' at 0x71c8, and
	   `goi_range_cfg_set' stores at 0x77e0 in the **DELAY SLOT** of the `bne' at 0x77dc, so
	   it executes on both arms. Moving the flag inside the `if' would be a real behaviour
	   change: the table/config readers gate on these flags, and a config that arrived but
	   did not trigger a transition must still be marked as read. */
	if (p_ctrl->state.current_state == OPTIC_STATE_INIT)
		optic_state_set ( p_ctrl, OPTIC_STATE_CONFIG );

	return ret;
}

/**
	Read back the BOSA receiver configuration
*/
enum optic_errorcode bosa_rx_cfg_get ( struct optic_device *p_dev,
                                       struct optic_bosa_rx_config *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	struct optic_config_bosa *bosa = &(p_ctrl->config.bosa);

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	memset ( param, 0, sizeof(struct optic_bosa_rx_config) );

	param->dead_zone_elimination = bosa->dead_zone_elimination;	/*@ raw, @0xed14 */
	param->lol_threshold_set     = bosa->threshold_lol_set;
	param->lol_threshold_clear   = bosa->threshold_lol_clear;
	param->los_threshold_set     = bosa->los_threshold_set;
	param->los_threshold_clear   = bosa->los_threshold_clear;
	param->rx_overload_threshold = bosa->rx_overload_threshold;
	param->power_threshold_high  = bosa->power_threshold_high;
	param->power_threshold_low   = bosa->power_threshold_low;

	return OPTIC_STATUS_OK;
}

/**
	Set the BOSA transmitter configuration
*/
enum optic_errorcode bosa_tx_cfg_set ( struct optic_device *p_dev,
                                       const struct optic_bosa_tx_config
                                       *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	struct optic_config_bosa *bosa = &(p_ctrl->config.bosa);
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	uint8_t i;

	/*@ #FAITHFUL-999zzx: 7.5.1 REJECTS an integration coefficient that is at or above the
	   configured maximum, with -4001, and it does so BEFORE touching anything. We accepted
	   every value and stored it.

	   ORACLE bosa_tx_cfg_set @0xed94 (0x16c B) -- two separate branches, both to the same
	   reject block at 0xeee4, both unsigned BYTE compares:
	       eda8  lbu  $3, 0x4($5)        payload[0x04]
	       edac  lbu  $2, 0x628($17)     optic_control+0x628
	       edb0  sltu $2, $3, $2         accept iff payload < limit
	       edb4  beqz $2, 0xeee4         so reject iff payload >= limit
	       edbc  lbu  $3, 0x5($5)        payload[0x05]  \  same shape against
	       edc0  lbu  $2, 0x629($17)     ctrl+0x629     /  ctrl+0x629
	       eee4  addiu $16, $zero, -0xfa1     -4001
	   Two branches, not one fused test, so the return cannot say WHICH field failed.

	   ⭐ THE PAYLOAD MAPPING IS THE PART THAT HAD TO BE MEASURED, NOT EYEBALLED -- mapping a
	   payload offset by eye is how four cal payload-size defects shipped (#211). THREE
	   independent witnesses agree:
	     1. offset arithmetic on our own __PACKED__ struct optic_bosa_tx_config puts
	        loop_mode at 0x00-0x03 and intcoeff_init[2] at 0x04/0x05 -- the compared bytes;
	        and on struct optic_range_config, intcoeff_max[2] lands at 0x18/0x19 -- exactly
	        the bytes the oracle's goi_range_cfg_set stores from (0x76a4/0x76ac, both `sb`).
	     2. the SIZES AGREE on both sides, so no offset skew can be hiding: optic_table_dump
	        reports FIO_BOSA_TX_CFG_SET 34/0 and FIO_GOI_RANGE_CFG_SET 40/0 for oracle AND
	        ours. A per-field offset claim is only as good as the total it sits in.
	     3. the FIELD NAMES say the same thing: "integration coefficient (initial value)"
	        bounded by "integration coefficient maximum value" -- and our own
	        optic_mpd_integration already compares calibrate.intcoeff[i] against
	        config.range.intcoeff_max[i], the same pairing the oracle reads at 0xdb04.

	   ⚠ -4001 IS STOCK'S ANSWER UNTIL FIO_GOI_RANGE_CFG_SET HAS RUN, and that is faithful,
	   not a regression: optic_control is .bss, goi_range_cfg_set is the ONLY writer of
	   ctrl+0x628/0x629 in the whole oracle module (ctx_access: 4 and 3 sites, one store
	   each), so before range config both limits are 0 and every intcoeff_init >= 0 is
	   refused. We run the byte-identical stock userland, so it issues the same ioctls in the
	   same order and sees the same answer it sees on stock.
	   ⚠ The test goes BEFORE the first store for the same reason 999zzu's does: the real
	   dispatcher is optic_ll_copy @0x1aa34 and it calls handler(base, base+8), so in and out
	   ALIAS. The oracle performs NO store on the reject path -- verified over its full span,
	   no sb/sh/sw uses the payload pointer as a base -- so a rejected request leaves the
	   caller's buffer byte-identical.
	   ⚠ AND THE ASYMMETRY WITH loop_mode SURVIVES UNCHANGED: this function still stores
	   loop_mode with no 0..3 test, exactly as the oracle does. 999zzt validates it in
	   bosa_loopmode_set and this one does not; that is the faithful shape. */
	if ((param->intcoeff_init[OPTIC_BIAS] >=
	     p_ctrl->config.range.intcoeff_max[OPTIC_BIAS]) ||
	    (param->intcoeff_init[OPTIC_MOD] >=
	     p_ctrl->config.range.intcoeff_max[OPTIC_MOD]))
		return OPTIC_STATUS_POOR;

	/*@ #FAITHFUL-999zzzzzzzzzzh2 (W330 O2-§8): ORACLE bosa_tx_cfg_set @0xedcc-0xede0 -- `memset(ctrl+0x91c, 0, 0x18)` clears the 24-byte MPD
	   regulation scratch (per-leg sample index, previous average, accumulator, no-update count) plus
	   mod_sat_limit at ctrl+0x930, so the next servo tick after this write starts from a clean
	   accumulator and a stale saturation shadow cannot suppress a reprogram. In our tree those 24
	   bytes are optic_mpd_regulation_get's file-statics, which is why this is a call and not a memset;
	   optic_mpd_regulation_reset() was added by 999zzzzzzzzzzh0 for optic_bosa_init (W329 O1-§9).
	   ⛔ Do NOT extend it to abias_old/amod_old -- those lie OUTSIDE the 0x18 span (W84 §7.4). */
	optic_mpd_regulation_reset();
	p_ctrl->mod_sat_limit = 0;		/*@ ctrl+0x930, inside the same 24-byte span */
	p_ctrl->loop_restart  = 1;		/*@ oracle `addiu $2,1` @0xede8, `sw $2,0x918($17)` @0xedec */

	bosa->loop_mode = param->loop_mode;

	for (i=OPTIC_BIAS; i<=OPTIC_MOD; i++) {
		bosa->intcoeff_init[i]        = param->intcoeff_init[i];
		bosa->updatethreshold[i]      = param->updatethreshold[i];
		bosa->learnthreshold[i]       = param->learnthreshold[i];
		bosa->stablethreshold[i]      = param->stablethreshold[i];
		bosa->resetthreshold[i]       = param->resetthreshold[i];
	}
	bosa->pi_control                    = param->pi_control;

	for (i=0; i<3; i++) {
		bosa->p0[i]                 = param->p0[i];
		bosa->p1[i]                 = param->p1[i];
	}

	bosa->current_threshold_high        = param->current_threshold_high;
	bosa->current_threshold_low         = param->current_threshold_low;

	/* ready to read tables & read configs */
	p_ctrl->state.config_read[OPTIC_CONFIGTYPE_BOSA_TX] = true;
	/*@ 🔴 #FAITHFUL (W50 SELF-BLOCK): the CONFIG transition is GATED ON state == INIT in the
	   oracle, and the config_read flag is set REGARDLESS. Four of the oracle's eight `*_cfg_set'
	   handlers carry this guard; we had it in NONE of them, so every config-set ioctl demoted the
	   FSM out of RUN, and each demotion auto-advances CONFIG->TABLE_INIT->TABLE_CALC->CALIBRATE,
	   where `goi_init_ctrl' calls `optic_mm_init' -- the module's SOLE clearer of the measurement
	   walk (`measure_index[0..19]' plus a 20x40-byte memset of the history). So a re-issued
	   cfg_set wipes the entire measurement accumulator. Measured on our side:
	     state_history OURS  "9 8 4 3 2 8 4 3 2 9"   (cycling)
	     state_history STOCK "9 8 4 3 2 1 6 0 0 0"   (enters RUN once and stays)
	   ⭐ W50's ring-content discriminator identifies the cause from that history alone: a ring
	   containing the **2** means a RE-ISSUED cfg_set (as opposed to `6 8 6 8' = the state_set(9)
	   mpd retry, or `3 4 8 9' with no 2 = event injection). Ours contains the 2.
	   ORACLE bosa_tx_cfg_set @0xed94: reads 0x78c @0xee9c; `0xeec8 bne $2,$3,0xeee8' with $3 = 1 @0xeeb4.
	   ⚠ THE FLAG IS SET UNCONDITIONALLY AND THAT ASYMMETRY IS DELIBERATE. In all four
	   guarded oracle handlers the `config_read[]' store lands BEFORE or IN the branch --
	   `goi_cfg_set' stores at 0x71c4 immediately before the `bne' at 0x71c8, and
	   `goi_range_cfg_set' stores at 0x77e0 in the **DELAY SLOT** of the `bne' at 0x77dc, so
	   it executes on both arms. Moving the flag inside the `if' would be a real behaviour
	   change: the table/config readers gate on these flags, and a config that arrived but
	   did not trigger a transition must still be marked as read. */
	if (p_ctrl->state.current_state == OPTIC_STATE_INIT)
		optic_state_set ( p_ctrl, OPTIC_STATE_CONFIG );

	return ret;
}

/**
	Read back the BOSA transmitter configuration
*/
enum optic_errorcode bosa_tx_cfg_get ( struct optic_device *p_dev,
                                       struct optic_bosa_tx_config
                                       *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	struct optic_config_bosa *bosa = &(p_ctrl->config.bosa);
	uint8_t i;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	memset ( param, 0, sizeof(struct optic_bosa_tx_config) );

	param->loop_mode = bosa->loop_mode;

	for (i=OPTIC_BIAS; i<=OPTIC_MOD; i++) {
		param->intcoeff_init[i]        = bosa->intcoeff_init[i];
		param->updatethreshold[i]      = bosa->updatethreshold[i];
		param->learnthreshold[i]       = bosa->learnthreshold[i];
		param->stablethreshold[i]      = bosa->stablethreshold[i];
		param->resetthreshold[i]       = bosa->resetthreshold[i];
	}

	param->pi_control                    = bosa->pi_control;

	for (i=0; i<3; i++) {
		param->p0[i]                 = bosa->p0[i];
		param->p1[i]                 = bosa->p1[i];
	}

	param->current_threshold_high        = bosa->current_threshold_high;
	param->current_threshold_low         = bosa->current_threshold_low;

	return OPTIC_STATUS_OK;
}

/**
	Set the power level
*/
enum optic_errorcode bosa_powerlevel_set ( struct optic_device *p_dev,
                                           const struct optic_bosa_powerlevel
                                           *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;

	/*@ 🔴 #FAITHFUL-PORT(999zzzzzzzz6): STOCK CLEARS RSSI AUTOLEVEL HERE. WE LEFT IT ON.
	   The oracle writes `config.measurement.RSSI_autolevel := 0` — `sw $zero,0x67c($4)` — at
	   EXACTLY TWO addresses in the whole module, and both are power-level entry points:
	   `bosa_powerlevel_set+0x4` @0xfd90 and `optic_powerlevel_set+0x18` @0xfdbc (the latter in
	   the tail `j`'s DELAY SLOT, so it executes). Census method: a raw-byte scan over all 38,245
	   instructions, 100% of the AX bytes, agreeing site-for-site with llvm-objdump; 8 sites
	   touch +0x67c, exactly 2 are `sw $zero`. Positive control: `ctx_access` returns 4
	   ARG-PASSED for 0x1408 and 0 here, so the detector was live.
	   ⛔ THE CLEAR IS UNCONDITIONAL AND PRECEDES THE WORKER CALL, so even a level the worker
	   rejects with -4014 still leaves autolevel disabled. Keep that order.

	   WHAT THIS REPLACES: a GPONSW-998 block that saved the level into
	   `calibrate.auto_powerlevel` when autolevel was ON. **GPONSW-998 IS NOT IN 7.5.1**,
	   established from BEHAVIOUR rather than from a tag: the oracle's shadow field at +0x558 has
	   exactly two writers (`optic_bosa_powerlevel_set`, `optic_ctrl_reset`), neither entry point
	   contains ANY conditional, and its `optic_powerlevel_get` is 36 B / 9 instructions with ONE
	   branch (the NULL guard) where ours is 60 B with two. The three blocks are byte-identical
	   in the pristine 4.5.0 tree, trailing-space `powerlevel ;` typo included.
	   ⭐ AND THE FEATURE WAS UNREACHABLE ANYWAY, which is why deleting the producer is safe:
	   the shadow field's ONLY reader is inside `optic_powerlevel_get`, and NOTHING CALLS THAT
	   FUNCTION — 7.5.1's `mod_onu` imports `optic_powerlevel_set` and not `_get` (positive
	   control: 12+ other UND `optic_*`), ours matches, and zero `R_MIPS_26` target it in either
	   `mod_optic`. Its own comment said the value is "returned to PLOAM state machine during
	   powerlevel_get call"; that call never happens.
	   ⚠ LATENT, NOT ACTIVE, and said plainly: `RSSI_autolevel` defaults to "0" in stock's
	   `goi_defaults:144` and in our shipped copy, nothing in bring-up issues `mmcs`, so today
	   the oracle writes 0 over 0 and our branch never fires. This is a correctness fix; one
	   config edit springs it. What it then prevents: on an OLT Change_Power_Level, stock kills
	   the servo and we would leave it running, so the servo could override the OLT's commanded
	   TX level on the next tick and re-run `optic_mpd_ota_calibration`.
	   ⛔ `calibrate.auto_powerlevel` IS STILL DECLARED even though it is now dead: it sits at
	   +0x74c, before `calibrate.temperature_ext` at +0x75c. (The reason first written here —
	   that it guarded the load-bearing `goi_init` temperature_ext seed — expired when that seed
	   was removed, 999zzzzzzzzzzd8+d9, DEVIATIONS B14 closed.) Removing the 4 bytes is a
	   separate patch, to be decided on its own merits. */
	p_ctrl->config.measurement.RSSI_autolevel = 0;

	return optic_bosa_powerlevel_set ( p_ctrl, param->powerlevel );
}

/**
	Read the power level
*/
enum optic_errorcode bosa_powerlevel_get ( struct optic_device *p_dev,
                                           struct optic_bosa_powerlevel
                                           *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;

	memset ( param, 0, sizeof(struct optic_bosa_powerlevel) );

	/* in case of automatic smooth power scaling return 
	   the true power level  */
	param->powerlevel = p_ctrl->calibrate.powerlevel;

	return OPTIC_STATUS_OK;
}

/**
	Configure the bosa loop mode
*/
enum optic_errorcode bosa_loopmode_set ( struct optic_device *p_dev,
                                         const struct optic_bosa_loopmode
                                         *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	struct optic_config_bosa *bosa = &(p_ctrl->config.bosa);

	/*@ ⭐ THE RANGE REJECT WE WERE MISSING — oracle bosa_loopmode_set @0xf218 (144 B):
	     0xf23c beqz  $4,0xf298            ; $4 = sltiu($3, 4)
	     0xf240 addiu $2,$zero,-0xfa1      ; DELAY SLOT: -4001
	   `$3` is an UNALIGNED 32-bit read of the payload (`lwl`/`lwr` off a1), i.e. this very field,
	   and the guard is `sltiu ..., 4` — so the accepted domain is exactly {0,1,2,3}, which is
	   exactly `enum optic_bosa_loop_mode` = {NOLOOP, OPENLOOP, DUALLOOP, COMBILOOP}. Two
	   witnesses agreeing on the bound: the oracle's immediate, and our own enum's member count.
	   ⚠ WHY IT IS USER-REACHABLE, which is the part that makes it owed rather than cosmetic:
	     `FIO_BOSA_LOOPMODE_SET` declares `size_in = 4` and the dispatcher `copy_from_user`s those
	     four bytes straight into the payload, so `loop_mode` is a RAW 32-bit wire value. Without
	     this test we accepted any of 2^32 values, stored it into `config.bosa.loop_mode`, and
	     handed it to `optic_mpd_loopmode()`.
	   ⚠ AND IT COMES AFTER THE "same value, nothing to do" EARLY RETURN — 999zzzzzzzzzzl96,
	     W605 §0xf218: `beq loop_mode,new` @0xf234 is tested FIRST and the `sltiu 4` sits in its
	     delay slot (@0xf238), so a stored out-of-range value re-sent returns 0 on stock. (This
	     line used to claim the opposite order, and the code followed it.)
	   ⛔ NOTE THE ASYMMETRY AND DO NOT "FIX" IT: `bosa_tx_cfg_set` writes the SAME field from its
	     own payload with NO `< 4` check in the oracle (verified — it is a straight-line unpack).
	     Faithful means this function checks and that one does not, so any future invariant of the
	     form "config.bosa.loop_mode is always 0..3" is FALSE and must not be relied on. */
	if (bosa->loop_mode == param->loop_mode)	/*@ oracle @0xf234 */
		return ret;

	if (param->loop_mode > OPTIC_BOSA_COMBILOOP)
		return OPTIC_STATUS_POOR;		/*@ -4001, oracle @0xf23c/0xf240 */

	bosa->loop_mode = param->loop_mode;

	/*@ #FAITHFUL-W67 F9 — oracle @0xf264 `sw $3,0x918($16)', in the DELAY SLOT of
	   `bnez $2,0xf274', so it is UNCONDITIONAL once the mode change is accepted.  Without it
	   a mode change never forces the servo's next tick to re-transfer the bias/mod DACs, which
	   is the whole purpose of the latch.
	   ⭐ The memset that goes with it landed as #FAITHFUL-999zzzzzzzzzzh2 (W330 O2-§2) — see just below; W67 §4.4's
	      residual is closed for this site and for bosa_tx_cfg_set. */
	/*@ #FAITHFUL-999zzzzzzzzzzh2 (W330 O2-§2): ORACLE bosa_loopmode_set @0xf248-0xf254, before the latch @0xf264 -- `memset(ctrl+0x91c, 0, 0x18)` clears the 24-byte MPD
	   regulation scratch (per-leg sample index, previous average, accumulator, no-update count) plus
	   mod_sat_limit at ctrl+0x930, so the next servo tick after this write starts from a clean
	   accumulator and a stale saturation shadow cannot suppress a reprogram. In our tree those 24
	   bytes are optic_mpd_regulation_get's file-statics, which is why this is a call and not a memset;
	   optic_mpd_regulation_reset() was added by 999zzzzzzzzzzh0 for optic_bosa_init (W329 O1-§9).
	   ⛔ Do NOT extend it to abias_old/amod_old -- those lie OUTSIDE the 0x18 span (W84 §7.4). */
	optic_mpd_regulation_reset();
	p_ctrl->mod_sat_limit = 0;		/*@ ctrl+0x930, inside the same 24-byte span */
	p_ctrl->loop_restart = 1;

	if (p_ctrl->config.monitor.rogue_interburst ||
	    p_ctrl->config.monitor.rogue_intraburst)
		optic_ll_mpd_rogue_int_set (0, 0);

	ret = optic_mpd_loopmode ( p_ctrl );

	return ret;
}

/**
	Reads back loop mode
*/
enum optic_errorcode bosa_loopmode_get ( struct optic_device *p_dev,
					 struct optic_bosa_loopmode *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;

	memset ( param, 0, sizeof(struct optic_bosa_loopmode) );

	param->loop_mode = p_ctrl->config.bosa.loop_mode;

	return OPTIC_STATUS_OK;
}


/**
	Enable the BOSA laser receiver input
*/
enum optic_errorcode bosa_rx_enable ( struct optic_device *p_dev )
{
	enum optic_errorcode ret;
	(void) p_dev;

	ret = optic_ll_rx_dsm_switch(OPTIC_ENABLE);
	if (ret != OPTIC_STATUS_OK)
		return ret;

	ret = optic_ll_rx_cdr_bpd(OPTIC_ENABLE);
	if (ret != OPTIC_STATUS_OK)
		return ret;

	ret =  optic_ll_rx_afectrl_set ( OPTIC_ENABLE, false );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	return OPTIC_STATUS_OK;
}


/**
	Disable the BOSA laser receiver input
*/
enum optic_errorcode bosa_rx_disable ( struct optic_device *p_dev )
{
	enum optic_errorcode ret;
	(void) p_dev;

	/* Switching on/off of RX slice via RSTN of PLL is not allowed 
	 * Switching off RX slice is realized via
	 * switching off data path from GTC to PMA
	 * 
	 * To enable the feature:
	 * "Disable CDR if RX not there but TX eye-measurement wanted"
	 * 
	 * Disabling of bipolar phase detection must be disabled and
	 * LOAD bit in TX slice in register PI_CTRL needs to be set, 
	 * in order to keep frequency and phase constant for TX and 
	 * not having any RX CDR.
	 * (LOAD bit is always set, therefore no function call here)
	 * */
	ret = optic_ll_rx_afectrl_set ( OPTIC_DISABLE, false );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	ret = optic_ll_rx_cdr_bpd(OPTIC_DISABLE);
	if (ret != OPTIC_STATUS_OK)
		return ret;

	ret = optic_ll_rx_dsm_switch(OPTIC_DISABLE);
	if (ret != OPTIC_STATUS_OK)
		return ret;

	return OPTIC_STATUS_OK;
}

/*@*
	Enable the BOSA laser transmitter output.

   #FAITHFUL-PORT 7.5.1 optic_bosa_tx_enable @0xf57c (188 B).

   🔴🔴 WHAT THIS REPLACED WAS THE **4.5.0** BODY, NOT A PARTIAL 7.5.1 PORT.  The tell was
     the vendor ticket comment (GPONSW-909) that shipped with the 4.5.0 source: our
     bosa_tx_enable did rogue-int + optic_ll_int_reset + predriver_switch and nothing else.
     7.5.1 splits the function in two — an 8-byte `bosa_tx_enable` that tail-calls this
     188-byte body — and the body adds FOUR things we did not have:
       (a) an event-FIFO notification (id 8, u32 payload 0) when a TX-FAULT pin is configured
       (b) ⭐ an SFP **TX_DISABLE interlock**: if a TX_DISABLE pin is configured and reads 1,
           REFUSE to light the laser and return -4024.  This is a genuine safety interlock —
           the host asserting TX_DISABLE must not be overridden by the driver.
       (c) optic_alarm_state_reset() with its return code **PROPAGATED** (we called
           optic_ll_int_reset and DISCARDED the result; the oracle aborts the enable on it)
       (d) optic_ll_int_all_set(ENABLE), which the oracle calls HERE and 4.5.0 did not
     ⚠ (c) is not a rename: our optic_alarm_state_reset is a one-line wrapper around
       optic_ll_int_reset, so the reset itself is unchanged — what changes is that a failure
       now aborts instead of being swallowed.  The 52-B-vs-376-B body gap on
       optic_alarm_state_reset is a SEPARATE, pre-existing ko_audit row; this patch does not
       touch it and must not be read as closing it.

   ⚠ FIELD MAPPING, and it is the one place a transcription would plausibly go wrong:
       oracle +0x778 (= our tx_fault_pin)   gates the FIFO WRITE
       oracle +0x779 (= our tx_disable_pin) is the pin actually READ by optic_gpio_get
     They are DIFFERENT fields doing DIFFERENT jobs one byte apart.  Swapping them would
     compile, run, and silently interlock on the wrong signal.

   ⚠ GPIO POLARITY — oracle 0xf5ec `bne $2,$3` with `$3 = 1`, and the FALL-THROUGH (gpio
     **== 1**) is the leg that loads -0xfb8 in the preceding delay slot.  So **1 = refuse**;
     0 and every error return continue to enable.  Inverting this would either light the
     laser while the host says don't, or never light it at all.

   ⬜ NOT BENCH-OBSERVABLE TODAY, said plainly: both pins are OPTIC_PIN_UNUSED until
     userland calls optic_pin_cfg_set (ported, event_function_table slot 3; our bring-up does
     not call it), so on our bench (a) and (b) never fire and
     the observable behaviour is (c)+(d) only.  This is NOT the #110 synce_mode mistake —
     that arm was gated on a predicate GCC could PROVE constant and would have folded away.
     Here the gate is a runtime read of a .bss struct field, so both arms are emitted; gate
     2dl asserts exactly that.
*/
/*@*
	Switch the transmitter OFF.

	#FAITHFUL-PORT 7.5.1 `optic_bosa_tx_disable` @0xf640 (8 B).  The whole body is
	`j optic_ll_fcsi_predriver_switch` with `move $4,$zero` in the DELAY SLOT, i.e. it
	overwrites its own `a0` and calls `predriver_switch(OPTIC_DISABLE)` — so the p_ctrl
	argument is genuinely unused, exactly as in the oracle.
	⚠ BYTE-IDENTICAL to the oracle's `bosa_tx_disable` @0xf334, which we already have as
	the ioctl-facing verb (drv_optic_bosa.c:539).  7.5.1 carries BOTH symbols; this is the
	`optic_`-prefixed, ctrl-taking twin that the event path tail-calls.  Adding it is
	faithful, not a duplication of our own making.
*/
enum optic_errorcode optic_bosa_tx_disable ( struct optic_control *p_ctrl )
{
	(void) p_ctrl;

	return optic_ll_fcsi_predriver_switch ( OPTIC_DISABLE );
}

/*@*
	Handle an OPTIC_FIFO_TX_DISABLE event.

	#FAITHFUL-PORT 7.5.1 `optic_event_tx_disable` @0x14c0 (24 B):
	```
	14c0: beqz $5,0x14d0          ; pin_level == 0 ?
	14c8: j    optic_bosa_tx_disable    ; non-zero -> TX OFF
	14d0: j    optic_bosa_tx_enable     ; zero     -> TX ON
	```
	Both arms are TAIL calls, so the callee's return is this function's return.
	⚠ THE POLARITY IS THE EASY THING TO INVERT, and it is physical: the payload is the
	level sampled from the TX_DISABLE pin, which is ACTIVE HIGH — pin asserted means the
	host wants the transmitter off.  Our producer already samples it that way
	(drv_optic_linux.c:1691, `optic_gpio_get(tx_disable_pin)`).
*/
enum optic_errorcode optic_event_tx_disable ( struct optic_control *p_ctrl,
                                              const uint32_t pin_level )
{
	if (pin_level == 0)
		return optic_bosa_tx_enable ( p_ctrl );

	return optic_bosa_tx_disable ( p_ctrl );
}

enum optic_errorcode optic_bosa_tx_enable ( struct optic_control *p_ctrl )
{
	enum optic_errorcode ret;
	uint32_t msg = 0;

	/*@ (a) oracle 0xf588 `lbu $3,0x778($4)` / 0xf594 `beq $3,$2` against 0xFF */
	if (p_ctrl->tx_fault_pin != OPTIC_PIN_UNUSED)
		(void) optic_fifo_write ( &(p_ctrl->event_worker),
					  &(p_ctrl->fifo_worker),
					  OPTIC_FIFO_TX_FAULT,
					  (void *) &msg, sizeof(msg) );

	/*@ (b) oracle 0xf5b8 `lbu $4,0x779($16)` -> optic_gpio_get -> 0xf5ec `bne $2,$3`,$3=1 */
	if (p_ctrl->tx_disable_pin != OPTIC_PIN_UNUSED) {
		if (optic_gpio_get ( p_ctrl->tx_disable_pin ) == 1)
			return OPTIC_STATUS_TX_DISABLED;
	}

	/*@ (c) oracle 0xf5c8 `jal optic_alarm_state_reset` / 0xf5d0 `beqz $2,0xf5fc` */
	ret = optic_alarm_state_reset ( p_ctrl );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	/*@ enable rogue ont interrupt — oracle 0xf5fc..0xf610, the `||` guard is oracle-exact
	   (`bnez $4` then `beqz $5`, i.e. call unless BOTH are zero) */
	if ((p_ctrl->config.monitor.rogue_interburst) ||
	    (p_ctrl->config.monitor.rogue_intraburst))
		(void) optic_ll_mpd_rogue_int_set (
			p_ctrl->config.monitor.rogue_interburst,
			p_ctrl->config.monitor.rogue_intraburst);

	/*@ (d) oracle 0xf618 `jal optic_ll_int_all_set` with `addiu $4,$zero,0x1` in the slot */
	(void) optic_ll_int_all_set ( OPTIC_ENABLE );

	/* GPONSW-909 (the one 4.5.0 comment that is STILL TRUE on 7.5.1 — the oracle ends on
	 * exactly this call, 0xf620 with `addiu $4,$zero,0x1` in the delay slot):
	 * Switching on the TX part via PLL reset bit is not allowed!
	 * For "software rogue" feature, TX shall be switched on by simple
	 * enabling laser light to fiber via switching on pre driver in PMD.
	 *
	 * ⚠ The oracle has NO `move $2,$zero` anywhere in this function — success is whatever
	 *   this last callee returns, which can itself be -4101.  Do not manufacture a 0. */
	return optic_ll_fcsi_predriver_switch ( OPTIC_ENABLE );
}

/*@*
	Enable the BOSA laser transmitter output (ABI/CLI entry).

   #FAITHFUL-PORT 7.5.1 bosa_tx_enable @0xf638 (8 B) — `j optic_bosa_tx_enable` with
   `move $4,$2` style forwarding; a pure tail call, no frame, no extra work.
   It stays the goi_function_table / FIO_BOSA_TX_ENABLE / `bosate` entry point.
*/
enum optic_errorcode bosa_tx_enable ( struct optic_device *p_dev )
{
	return optic_bosa_tx_enable ( p_dev->p_ctrl );
}

/**
	Disable the BOSA laser transmitter output
*/
enum optic_errorcode bosa_tx_disable ( struct optic_device *p_dev )
{
	(void) p_dev;

	/* GPONSW-909
	 * Switching off the TX part via PLL reset bit is not allowed!
	 * For "software rogue" feature, TX shall be switched off by simple
	 * "cutting" laser light to fiber via switching off pre driver in PMD
	 * */
	return optic_ll_fcsi_predriver_switch ( OPTIC_DISABLE);
}

/**
	Read the BOSA's receiver status
*/
enum optic_errorcode bosa_rx_status_get ( struct optic_device *p_dev,
                                          struct optic_bosa_rx_status
                                          *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	struct optic_interrupts *irq = &(p_ctrl->state.interrupts);
 	enum optic_activation mode;
	struct optic_calibrate *cal = &(p_ctrl->calibrate);
 	enum optic_errorcode ret = OPTIC_STATUS_OK;

	memset ( param, 0, sizeof(struct optic_bosa_rx_status) );

	/* read bosa rx state */
	ret = optic_ll_pll_module_get ( OPTIC_PLL_RX, &mode );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	param->rx_enable = (mode == OPTIC_ENABLE) ? true : false;

	param->meas_power_1490_rssi   = cal->meas_power_1490_rssi;
	param->meas_voltage_1490_rssi = cal->meas_voltage_1490_rssi;
	param->meas_current_1490_rssi = cal->meas_current_1490_rssi;
	/*@ #FAITHFUL-999zzzf: is_positive is GONE from this payload -- the oracle has no such member and
	   ours shifted every later field by a byte. The sign information is not lost to userland: the
	   current value itself is what the oracle reports. (The internal calibrate sign flag is deleted too
	   -- #446.) */
	param->meas_voltage_1550_rssi = cal->meas_voltage_1550_rssi;
	param->meas_voltage_1550_rf   = cal->meas_voltage_1550_rf;

	param->loss_of_signal = irq->signal_lost;
	param->loss_of_lock = irq->rx_lock_lost;
	/*@ #FAITHFUL-999zzzf: the two fields we were short. The oracle reads bits 26 and 25 of
	   optic_ctrl+0x8f4; our equivalents are these two, and drv_optic_common.h already records that
	   they are "Maintained ONLY by optic_check_rx_alarm" -- the very function the oracle sets those
	   bits in. So this is the same source of truth reached by our own field names. */
	param->power_threshold_high = irq->rx_threshold_high;
	param->power_threshold_low  = irq->rx_threshold_low;

	return ret;
}



/*@ #FAITHFUL-PORT 7.5.1 optic_bosa_ith_se_get @0x103b4 (184 B). Callee: optic_shift_temp_back.
   Reads the temperature-corrected laser threshold current (ith) and slope efficiency (se) out of
   the per-degree correction table. Its only caller is optic_check_tx_alarm.

   ⭐⭐ THE TABLE GEOMETRY DIFFERS FROM THE ORACLE'S AND THAT IS A REAL FINDING, MEASURED HERE.
   The oracle's row is 32 bytes with ith at +4: `sll $3,$2,0x5` (stride 0x20), `lhu 0x4($3)`,
   `lhu 0x6($19)`; and optic_dcdc_apd_update reads vapd at row+0x18 with the same stride, which
   corroborates it independently. OURS IS 40 BYTES WITH ith AT +12 — corroborated just as
   independently by the r131 panic, whose faulting instruction was `lhu $19, 0x14($2)` reading
   ibiasimod.ibias[pl] at row+0x14 (see the comment in optic_bosa_init below).
   THE CAUSE, and it is the same shape as patch 710: `factor[OPTIC_CFACTOR_MAX]` leads the row,
   and 4.5.0 has FIVE conversion factors (PTH, MPDRESP, RSSI1490, RSSI1550, RF1550) where the
   oracle's 4-byte lead-in leaves room for exactly TWO. 710 already established that 7.5.1 drops
   RSSI1550/RF1550 from the table-type space; this is the conversion-factor array telling the
   same story. Shrinking OPTIC_CFACTOR_MAX would make the row 32 bytes and match exactly.
   ⛔ NOT DONE HERE, deliberately: OPTIC_CFACTOR_MAX is a wire-visible dimension (the cal_*
   table verbs write factor[] by index), so changing it is a calibration-ABI change with its own
   blast radius, and this file's own history has a memo about widening a shared constant without
   grepping its uses first. Filed as a separate measured item, not smuggled into an alarm patch.
   ⭐ THIS FUNCTION IS CORRECT EITHER WAY: it indexes rows with [] and reads .laserref.ith /
   .laserref.se BY NAME, so it follows whatever layout the compiler chose. The only assertion
   kept below is the one that is layout-INDEPENDENT and still catches a real defect — that ith
   and se stay adjacent uint16 in that order, which is what the oracle's +4/+6 pair encodes.
   🔴 The three absolute-offset asserts I first wrote (size==32, ith==4, se==6) FAILED THE BUILD,
   and that is the whole reason this is known rather than assumed. An assertion that fires is
   doing its job; the fix is to assert the PROPERTY, not the emission.

   BOTH OUT-POINTERS ARE INDEPENDENTLY OPTIONAL (`beqz $18` / `beqz $17` guard each write
   separately, four times over the two paths). optic_check_tx_alarm passes se = NULL, with
   `move $6, $zero` sitting in the jal's DELAY SLOT @0x13890.

   🔴 THE 0xFFFF SENTINEL IS DELIBERATE AND MUST NOT BE "FIXED". Out of range, the oracle writes
   -1 to both outputs and NOTHING downstream tests for it: optic_check_tx_alarm's
   `bias + (mod >> 1) - ith` then underflows, and because the comparison is `sltu` the result
   reads as enormously ABOVE the high threshold, so alarm 8 is raised. That is the oracle's
   actual behaviour. Do not widen to int, do not clamp, do not add a range check.

   ⚠ BENCH_DEVIATION, one line: the oracle does NOT NULL-check the table pointer. Ours does,
   because table_temperature_corr is NULL until the calibration tables load and an ioctl-reachable
   path must not oops the kernel — the same guard bosa_tx_status_get already carries and for the
   same reason. It takes the out-of-range arm, so the observable behaviour is identical to the
   oracle's for any state the oracle could reach. */
typedef char optic770_laserref_se_follows_ith[
	((offsetof(struct optic_laserref, se) -
	  offsetof(struct optic_laserref, ith) == 2) &&
	 (sizeof(((struct optic_laserref *)0)->ith) == 2) &&
	 (sizeof(((struct optic_laserref *)0)->se) == 2)) ? 1 : -1];

void optic_bosa_ith_se_get ( struct optic_control *p_ctrl,
			     uint16_t *ith,
			     uint16_t *se )
{
	struct optic_table_temperature_corr *table = p_ctrl->table_temperature_corr;
	struct optic_config_range *range = &(p_ctrl->config.range);
	uint16_t temp = optic_shift_temp_back ( p_ctrl->calibrate.temperature_ext );
	uint16_t index;

	/*@ oracle @0x103e8-0x103fc: `sltu $4,$2,$3` then `sltu $4,$4,$2` -- two UNSIGNED
	   comparisons against range+0x0 / range+0x2, which are tabletemp_extcorr_min/max.
	   #FAITHFUL-DEVIATION(temp table null), DEVIATIONS A51 (999zzzzzzzzzzl92): the `table == NULL`
	   term is ours — reachable from bosa_tx_status_get and optic_check_tx_alarm before any range
	   set; it takes the out-of-range arm. */
	if ((table == NULL) ||
	    (temp < range->tabletemp_extcorr_min) ||
	    (range->tabletemp_extcorr_max < temp)) {
		if (ith != NULL)
			*ith = 0xFFFF;
		if (se != NULL)
			*se = 0xFFFF;
		return;
	}

	index = (uint16_t) (temp - range->tabletemp_extcorr_min);

	if (ith != NULL)
		*ith = table[index].laserref.ith;
	if (se != NULL)
		*se = table[index].laserref.se;
}

/**
	Read the BOSA's transmitter status
*/
/*@*
   Clamp the modulation saturation so that bias + 2*mod stays inside iavg_max.
   #FAITHFUL-PORT 7.5.1 bosa_avg_current_limit @0xfa14 (148 B).

   THE ARITHMETIC, from the oracle instruction for instruction:
     @0xfa28  optic_mpd_bias_get(ctrl, &bias)          <- 2 args in the oracle; ours takes
                                                          an `init` flag, passed false
     @0xfa30  $4 = range.iavg_max   (ctrl+0x624)
     @0xfa38  $2 = range.imod_max   (ctrl+0x622)
     @0xfa3c  subu  -> iavg_max - bias
     @0xfa40  sll 1 -> (iavg_max - bias) * 2
     @0xfa44  andi 0xffff           <- truncated to 16 bits BEFORE the compare
     @0xfa48  sltu  -> clamp to imod_max when imod_max < limit
     @0xfa60  beq   -> RETURN 0 when the shadow already equals the limit
     @0xfa78  sh    -> store the shadow (in the delay-slot region, before the print)
     @0xfa8c  optic_mpd_saturation_set(ctrl, range.ibias_max, limit)

   ⚠ THE ORACLE'S SUBTRACTION IS UNSIGNED AND WRAPS.  With bias > iavg_max by d, the truncated
     limit is (65536 - 2d) & 0xffff, which exceeds imod_max unless d is near 32768, so the `sltu`
     then sets limit = imod_max: on stock the limiter RELEASES (maximum modulation) exactly when
     the bias alone is over the average-current budget (W404 CAL-02).  Ours floors the limit at 0 on
     that arm only (user D9, 2026-09-24; DEVIATIONS §C `avg current limit floor`, marked in the
     body).  bias <= iavg_max keeps the oracle's arithmetic (@0xfa3c-0xfa48) unchanged, and the
     vendor defaults (Ibias_Max 60 < Iavg_Max 80 mA) never reach the floored arm.
   ⚠ THE COMPARE IS `imod_max < limit` (sltu $4,$2,$3), i.e. clamp only when the computed
     limit EXCEEDS imod_max.  Equal leaves it alone.
   ⚠ optic_debug_print is called at level 0 (`move $4,$zero` @0xfa74), which is MSG.
     optic_debug_level initialises to 2 and the oracle prints only when level >= that, so
     this line is SILENT on a stock boot.  Do not build an absence-probe on it.

   Returns 0 when nothing changed, else optic_mpd_saturation_set's status verbatim -- the
   oracle has no `move $2,$zero` after that call.
*/
enum optic_errorcode bosa_avg_current_limit ( struct optic_control *p_ctrl )
{
	struct optic_config_range *range = &(p_ctrl->config.range);
	uint16_t bias = 0;
	uint16_t limit;

	(void) optic_mpd_bias_get ( p_ctrl, false, &bias );

	limit = (uint16_t) ((range->iavg_max - bias) * 2);
	/*@ #FAITHFUL-FIX(avg current limit floor) — W404 CAL-02 (a), user D9 2026-09-24.  Oracle
	   @0xfa3c-0xfa54: `subu` / `sll 1` / `andi 0xffff` / `sltu imod_max < limit`, so a bias above iavg_max
	   wraps to >= 0x8000 and the clamp picks imod_max: the limiter RELEASED to maximum modulation exactly
	   when the bias alone was over budget.  With Iavg = Ibias + Imod/2 the modulation allowed there is
	   none, so the limit floors at 0 — the value the oracle itself programs at bias == iavg_max.
	   bias <= iavg_max is untouched.  DEVIATIONS §C `avg current limit floor`. */
	if (bias > range->iavg_max)
		limit = 0;
	if (range->imod_max < limit)
		limit = range->imod_max;

	if (p_ctrl->mod_sat_limit == limit)
		return OPTIC_STATUS_OK;

	p_ctrl->mod_sat_limit = limit;

	/*@ #FAITHFUL-999zzzzzzzzzzc7 oracle @0xfa68-0xfa80: LEVEL 0 ($LC12).
	   ⚠ BOTH conversions get the NEW value in 7.5.1 — `move $6,$17' @0xfa6c
	   and `move $7,$17' in the jal's delay slot @0xfa80, where $17 is the
	   incoming limit.  The OLD value is loaded once (`lhu $4,0x930($16)'
	   @0xfa58) purely for the `beq' that skips this block, and $4 is then
	   reused for the level.  So stock prints "N -> N".  Reproduced, because
	   the alternative is inventing an argument stock does not pass; the
	   message is level 0 and therefore silent at the default anyway.
	   ⛔ Do NOT "fix" this to print the old value. */
	OPTIC_DEBUG_MSG("mod_sat updated %d -> %d", limit, limit);

	return optic_mpd_saturation_set ( p_ctrl, range->ibias_max, limit );
}


enum optic_errorcode bosa_tx_status_get ( struct optic_device *p_dev,
                                          struct optic_bosa_tx_status
                                          *param )
{
 	struct optic_control *p_ctrl = p_dev->p_ctrl;
	/*@ #FAITHFUL-DEVIATION(tx status stale slot) — 999zzzzzzzzzzl91: pre-set so a failed
	   predriver read takes the "not enabled" arm; see below. */
	enum optic_activation predrv_mode = OPTIC_DISABLE;
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	uint16_t val, ith_se;

	memset ( param, 0, sizeof(struct optic_bosa_tx_status) );

	/*@ #FAITHFUL-PORT(473 tx status) — 999zzzzzzzzzzl91, W606 §0x1046c: the early
	   `table == NULL → -1` that stood here is gone — 7.5.1 fills every field; the table is
	   touched only by optic_bosa_ith_se_get's in-range arm below, whose NULL test is the
	   `#FAITHFUL-DEVIATION(temp table null)' site (DEVIATIONS A51). */

	/*@ 🔴 999zzzzz4 (W97 §B) — `tx_enable' IS THE PREDRIVER TERM ALONE. We were ANDing in a
	   PLL term the oracle does not read here, which made the verb report TX disabled for a
	   reason stock never reports it for.
	   ORACLE: `tx_enable = (optic_ll_fcsi_predriver_switch_get(&w) == 0) && (w == 1)', and
	   that callee computes `w = FCSI[1].bit15 AND FCSI[3].bit15' (both masks in delay slots
	   @0x145c4/@0x145cc) reading the **fcsic** block — a hardware read-back of the predriver
	   switch, whose setter twin writes bit 15 of the same two registers as a pair.
	   FOUR INDEPENDENT LINES REFUTE A PLL TERM IN THIS FUNCTION: no `pma' relocation anywhere
	   in its 308-byte span · no `optic_ll_pll_*' in its callee closure ·
	   `optic_ll_pll_dll_rstn_enable' has exactly ONE relocation module-wide (from
	   `optic_dll_enable') · and the TX reset bit is bit 10 of `*pma+0x280', ACTIVE-LOW, which
	   `optic_ll_pll_start' deliberately preserves (`andi $5,$2,0xc00').
	   ⚠⚠ AND THE CONTRAST IS WHY THIS LOOKED RIGHT FOR SO LONG — two NEIGHBOURING verbs DO
	     take a PLL term, so "the RX twin reads the PLL" is true and misleading:
	       · `bosa_rx_status_get''s rx_enable IS PLL-derived (bit 0 of `*pma+0x280' via
	         `optic_ll_pll_module_get(0)'), computed branchlessly with `xori'+`sltiu';
	       · `goi_status_get''s tx_enable takes a PLL term on `mode == 1' and the FCSI term on
	         `mode == 2'.
	     ⛔ So do NOT generalise this deletion to either of those. It is specific to
	       `bosa_tx_status_get'.
	   ⚠ ONE DELIBERATE DEVIATION: when `predriver_switch_get' FAILS the oracle does not write
	     its out-param and then branches on that UNINITIALISED stack slot (its only prior stores
	     are five register spills). `tx_enable' comes out 0 either way, but stock's returned
	     errorcode depends on stack residue. We fold the rc into the expression instead, which
	     is deterministic and identical on every success path. */
	/* read bosa predriver tx state */
	ret = optic_ll_fcsi_predriver_switch_get (&predrv_mode);

	/*@ #FAITHFUL-PORT(473 tx status) — 999zzzzzzzzzzl91, W606 §0x1046c: bias and modulation are
	   read ONLY while the predriver reads back ENABLED (@0x104c4-0x104cc: `bne w,1 → 0x1052c`
	   skips both); otherwise both stay 0. Ours read them unconditionally — a live bias with the
	   laser off. The predriver rc stays the return value unless bias/mod ran (then it is
	   mod_get's). Both values pass through a temporary and are copied only on success
	   (oracle sp+0x16).
	   #FAITHFUL-DEVIATION(tx status stale slot), DEVIATIONS A60: when the predriver read FAILS,
	   7.5.1 branches on its never-written stack slot (@0x104ac/0x104b4) — bias/mod run iff the
	   residue happens to be 1. predrv_mode is pre-set to DISABLE instead, i.e. stock's result
	   whenever the residue is not 1: no bias/mod, the rc returned. */
	if (predrv_mode == OPTIC_ENABLE) {
		if (ret == OPTIC_STATUS_OK)
			param->tx_enable = true;		/*@ oracle @0x104d4 */

		/* read (actual) bias current */
		ret = optic_mpd_bias_get ( p_ctrl, false, &val );
		if (ret != OPTIC_STATUS_OK)
			return ret;
		param->bias_current = val;

		/* read (actual) modulation current */
		ret = optic_mpd_mod_get ( p_ctrl, false, &val );
		if (ret != OPTIC_STATUS_OK)
			return ret;
		param->modulation_current = val;
	}

	/*@ oracle @0x10534: the helper, not an inline copy; through locals (sp+0x16/0x14 in the
	   oracle) because the reply struct is __PACKED__ */
	optic_bosa_ith_se_get ( p_ctrl, &val, &ith_se );
	param->laser_threshold = val;
	param->slope_efficiency = ith_se;

	/*@ #FAITHFUL-FIX(tx status power model) — #599, W772 item 1, DEVIATIONS §C `tx status power
	   model`.  7.5.1 leaves wire +0x8 at the memset 0 (no store in its 308-byte span, re-verified
	   W772 §2); we fill it from the laser model so bosatsg agrees with bosatpg, ANI-G and DDM.
	   Through an aligned local because the reply struct is __PACKED__ (gate 2jb).  The model's rc
	   is DISCARDED here so this verb's own rc stays exactly 7.5.1's (0 power on any model error). */
	{
		uint32_t tx_pw_model = 0;
		(void) optic_calc_mpd_tx_power ( p_ctrl, &tx_pw_model );
		param->power = tx_pw_model;
	}

	/*@ wire +0x10 / +0x14 -- optic_control+0x8f4 bits 24 and 23 (W74 SS12).  Our
	   storage for those two bits is state.interrupts.tx_threshold_{high,low},
	   named from bosa_alarm_status_get's ABI (W73).  Same bits, different wire
	   name per verb; do not unify the two names. */
	param->power_threshold_high = p_ctrl->state.interrupts.tx_threshold_high;
	param->power_threshold_low  = p_ctrl->state.interrupts.tx_threshold_low;

	return ret;
}

/**
	Read the BOSA's alarm status
*/
enum optic_errorcode bosa_alarm_status_get ( struct optic_device *p_dev,
                                             struct optic_bosa_alarm
                                             *param )
{
  	struct optic_control *p_ctrl = p_dev->p_ctrl;

	memset ( param, 0, sizeof(struct optic_bosa_alarm) );

	param->loss_of_signal = p_ctrl->state.interrupts.signal_lost;
	param->loss_of_lock = p_ctrl->state.interrupts.rx_lock_lost;
	param->rx_overload = p_ctrl->state.interrupts.signal_overload;

	param->laser_overload = p_ctrl->state.interrupts.tx_overcurrent;
	param->bias_overload = p_ctrl->state.interrupts.tx_bias_limit;
	param->modulation_overload = p_ctrl->state.interrupts.tx_mod_limit;
	/*@ #FAITHFUL-PORT all FOURTEEN fields, in the oracle's store order.  Ours filled EIGHT; the
	   other six were absent from the struct entirely (see the header note).  Every member on the
	   right is the pairing our own tree already used for the first eight, extended to the tail
	   with W73's bit map — bits 18/17 are the INTRABURST pair and 26/25/24/23 the thresholds
	   patches 690 and 770 already maintain. */
	param->rogue_ont_p0 = p_ctrl->state.interrupts.tx_p0_interburst_alarm;
	param->rogue_ont_p1 = p_ctrl->state.interrupts.tx_p1_interburst_alarm;

	/*@ 🔴🔴 rogue_onu_p0 (bit 18) AND rogue_onu_p1 (bit 17) ARE DELIBERATELY LEFT AT ZERO, and
	   this correction arrived AFTER this patch was already written and built.  W73's per-bit
	   census (method + span stated, absence verified over all 8 writers) finds that the oracle
	   NEVER WRITES bits 17, 18, 19 or 21: they are readable and announceable but nothing sets
	   them, so alarm codes 13 and 14 are UNREACHABLE in 7.5.1 and stock ALWAYS reports 0 in
	   these two fields.  The `memset' above already produces that.
	   ⛔ MY FIRST DRAFT ASSIGNED THEM FROM `tx_p{0,1}_intraburst_alarm', which was wrong TWICE:
	     (a) stock reports 0 here, so any non-zero value we publish is a divergence; and
	     (b) the INTRABURST alarm is oracle bit **20**, whose own string is
	         "P0 Intraburst Alarm -> TX Disabled" and which has **NO ABI FIELD AT ALL** — so it
	         does not belong in this struct under any name.
	   ⭐ ONT vs ONU differ by one letter and sit at adjacent displacements (0x18/0x1c vs
	     0x20/0x24); that is exactly the confusion this note exists to stop recurring.
	   ⬜ `rogue_ont_p1` (bit 21) is ALSO never written by the oracle.  Its assignment above is
	     PRE-EXISTING in our tree (it was `param->rogue_p1`), so it is left alone rather than
	     silently changed inside a wire-layout patch — but it is a KNOWN ours-only publish and is
	     filed as such. */

	/*@ the four thresholds ARE written by the oracle, two-sided, by optic_check_rx_alarm
	   (bits 26/25) and optic_check_tx_alarm (bits 24/23) — patches 690 and 770 maintain them */
	param->rx_threshold_high = p_ctrl->state.interrupts.rx_threshold_high;
	param->rx_threshold_low = p_ctrl->state.interrupts.rx_threshold_low;
	param->tx_threshold_high = p_ctrl->state.interrupts.tx_threshold_high;
	param->tx_threshold_low = p_ctrl->state.interrupts.tx_threshold_low;

	return OPTIC_STATUS_OK;
}

/*@*
	Clear the BOSA's alarm status

   #FAITHFUL-PORT 7.5.1 bosa_alarm_status_clear @0xf2a8 (140 B), decoded in full.

   🔴 WHAT WAS HERE WAS THE 4.5.0 BODY — a bare tail-call to optic_ll_int_reset.  The oracle
     body is 140 B with FOUR callees; the two it adds are the point of this patch:
       (a) a TX-FAULT event-FIFO announce carrying payload 0, gated on BOTH pins
       (b) ⭐ optic_ll_int_all_set(ENABLE) — the interrupt RE-ARM.  Without it a userland
           FIO_BOSA_ALARM_STATUS_CLEAR clears the latched alarm bools and leaves every mask bit
           that optic_ll_int_bosa_handle disabled while servicing STILL DISABLED, because the
           handler re-arms nothing (it does mask &= ~serviced on the TX side and +0x8 &= ~0x1 on
           the RX side).  7.5.1's pma_tx/pma_rx sources are ONE-SHOT until an explicit re-arm,
           and the module has exactly THREE re-arm sites: optic_bosa_tx_enable (ported),
           optic_bosa_init (ported) and this one.  ⇒ this was the missing third.

   ⚠ THE GATE IS NOT THE SAME SHAPE AS optic_bosa_tx_enable's, and pattern-matching to that
     function — which is 30 lines above and does look similar — would be wrong.  There the two
     pins do DIFFERENT jobs (fault pin → FIFO; disable pin → a -4024 refusal).  Here BOTH pins
     gate the SAME FIFO write and there is NO error return at all — the only value this
     function can return is optic_alarm_state_reset's:
       0xf2c4 `beq $3,$2`  fault   pin == 0xFF → skip straight to the tail
       0xf2d0 `bne $4,$2`  disable pin != 0xFF → read the pin
       0xf300 `beqz $2`    gpio == 0           → DO write the FIFO
     i.e. announce fault-cleared unless the host is holding TX_DISABLE asserted, in which case a
     dark laser is expected and not a fault.  Inverting the 0xf300 test would announce a
     spurious TX-FAULT precisely when the host asked for the laser off.

   ⚠ PAYLOAD 0, and the value is PER-SITE: 0xf2bc `sw $zero,0x18($sp)` zeroes the word before
     the branch.  optic_isr_pma_tx writes 1 to the same FIFO id — so id 8 carries a set/clear
     edge flag and this site is the CLEAR.  Copying `txf_msg = 1` from that handler would tell
     userland the fault just APPEARED while we were clearing it.

   ⚠ THE RE-ARM IS CONDITIONAL on the reset succeeding (0xf310 `bnez $2` skips the call), and
     the returned value is captured in that branch's DELAY SLOT (0xf314 `move $16,$2`), so it is
     taken on BOTH arms.  optic_ll_int_all_set's result is DISCARDED: the oracle is a void leaf
     with no return value at all (spec §1.5 C1), so a caller must not test one.

   ⚠ optic_alarm_state_reset is called BY NAME, not optic_ll_int_reset, because that is the
     oracle's callee (0xf308 R_MIPS_26 optic_alarm_state_reset).  Ours is a one-line wrapper
     around optic_ll_int_reset, so the reset itself is unchanged — what changes is the name in
     the callee set and that the result is now PROPAGATED rather than tail-returned unexamined.

   ⬜ NOT BENCH-OBSERVABLE TODAY for (a): both pins are OPTIC_PIN_UNUSED until userland calls
     optic_pin_cfg_set (ported; not called by our bring-up), so the FIFO arm never fires on our bench.  (b) fires on every call.  Both arms
     are still EMITTED — the gate is a runtime read of a .bss field, not a constant GCC can fold
     (this is NOT the #110 synce_mode mistake).
     Full decode: port_scoping/OPTIC_INT_ALL_SET_ORACLE_SPEC_2026-08-18.md
*/
enum optic_errorcode bosa_alarm_status_clear ( struct optic_device *p_dev )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	enum optic_errorcode ret;
	uint32_t msg = 0;

	/*@ (a) oracle 0xf2c0-0xf2f4 — both pins gate ONE fifo write */
	if (p_ctrl->tx_fault_pin != OPTIC_PIN_UNUSED) {
		if ((p_ctrl->tx_disable_pin == OPTIC_PIN_UNUSED) ||
		    (optic_gpio_get ( p_ctrl->tx_disable_pin ) == 0))
			(void) optic_fifo_write ( &(p_ctrl->event_worker),
						  &(p_ctrl->fifo_worker),
						  OPTIC_FIFO_TX_FAULT,
						  (void *) &msg, sizeof(msg) );
	}

	/*@ oracle 0xf308 `jal optic_alarm_state_reset`, a0 = p_ctrl in the delay slot */
	ret = optic_alarm_state_reset ( p_ctrl );

	/*@ (b) oracle 0xf310 `bnez $2` / 0xf318 `jal optic_ll_int_all_set`, a0 = 1 in the slot */
	if (ret == OPTIC_STATUS_OK)
		(void) optic_ll_int_all_set ( OPTIC_ENABLE );

	return ret;
}

/**
	Read the integration coefficients
*/
enum optic_errorcode bosa_int_coeff_get ( struct optic_device *p_dev,
					  struct optic_int_coeff *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	uint8_t i;

	memset ( param, 0, sizeof(struct optic_int_coeff) );

	for (i=OPTIC_BIAS; i<=OPTIC_MOD; i++) {
		param->intcoeff[i] = p_ctrl->calibrate.intcoeff[i];
	}

	return OPTIC_STATUS_OK;
}

/**
	Read the stable check for bias and modulation.
*/
enum optic_errorcode bosa_stable_get ( struct optic_device *p_dev,
				       struct optic_stable *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	uint8_t i;

	memset ( param, 0, sizeof(struct optic_stable) );

	for (i=OPTIC_BIAS; i<=OPTIC_MOD; i++) {
		param->stable[i]  = p_ctrl->calibrate.stable[i];
		param->err_cnt[i] = p_ctrl->calibrate.err_cnt[i];
	}

	return OPTIC_STATUS_OK;
}

/* ----------------------------- NON IOCTL ---------------------------------- */

/**
	The bosa_init function is used to initialize the on-chip hardware for
	the receive and transmit path of the Bidirectional Optical Subassembly
	(BOSA).

	1. configure TX FIFO
	2. init CDR (RX) <- dead_zone_elimination
	3. set LOL thresholds
	4. set LOS threshold
	5. set RX overload threshold
	6. set LSB-MSB flip for RX: data lo & hi, falling & rising edge, monitor
	7. set LSB-MSB flip for TX: data path & bias path
	8. disable receive data signals to GTC
	9. disable receive DAC offset correction
        10. configure PI Ctrl (TX)
	11. MPD Calibration: optic_ll_mpd_calibrate()
	12. Ibias/Imod init + activation dualloop

*/
enum optic_errorcode optic_bosa_init ( struct optic_control *p_ctrl )
{
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	/*@ #FAITHFUL-730: the ORACLE's clamp-to-row-0 idiom, ported verbatim from
	   optic_bosa_init @0xf660-0xf6a8:
	       f690  addiu $4, $16, 0x610           ; &ctrl->config.range
	       f694  move  $5, $19                  ; the temperature
	       f698  addiu $6, $sp, 0x24            ; &out
	       f6a0  jal   optic_rangecheck_etemp_nom
	       f6a8  move  $4, $zero                ; <- RETURN VALUE DISCARDED, never tested
	   (The memset @0xf684 in the same span clears ctrl+0x91c, 0x18 B — the regulation scratch,
	   see the 999zzzzzzzzzzh0 note below — not this local; sp+0x24 has no store before the
	   rangecheck.)
	   ⭐ THE INDEX IS BOUNDED ON EVERY PATH, and that is what makes the discarded return
	   safe: optic_rangecheck_etemp_nom CLAMPS *temp_index on BOTH rejection arms — 0 at the
	   bottom (oracle `sh $zero,0x0($18)' @0x489c) and max_raw-min_raw, the LAST valid row, at
	   the top (@0x4930) — and ours has done the same since 999zzzb. In bounds, always.
	   🔴 THIS PARAGRAPH USED TO SAY THE OPPOSITE (#FAITHFUL-999zzzzzzzzzzd8, W241 §2.5): it
	   read "writes *temp_index ONLY when the temperature is in range, so an out-of-range
	   reading leaves the pre-zeroed local at 0". That described OUR pre-999zzzb code, not the
	   oracle, and it is why an over-range temperature was believed to select row 0 when both
	   binaries select the LAST row. The `= 0' initialiser guards nothing reachable: the
	   rangecheck's two early optic_shift_u32 exits cannot fire for a u16 bound (see
	   optic_rangecheck_etemp_corr), so every path writes the index. It is kept as belt and
	   braces.
	   ⛔ DO NOT "FIX" THE IGNORED RETURN. Checking it and bailing would be a
	   DIVERGENCE: the oracle deliberately proceeds with the clamped row. The `(void)` cast and
	   this comment exist so the next reader does not helpfully add error handling.

	   🔴 WHAT IT REPLACES, and why that was fatal. The 4.5.0 line was
	       uint16_t temp_index = config.temp_ref - range.tabletemp_extnom_min;
	   i.e. it used `config.temp_ref' as a ROW NUMBER instead of as a TEMPERATURE, with no
	   range check. On this unit tabletemp_extnom_min is 200, so with temp_ref still 0 it
	   gave temp_index = 0 - 200 = 65336 (uint16), and `table_temperature_corr[65336]' is
	   ~2.6 MB past a 40-byte-stride table:
	       r131 panic, BadVA c064a0d4, epc optic_bosa_init+0x444, `lhu $19, 0x14($2)`
	       (row+0x14 = ibiasimod.ibias[pl]).
	   🔴 AND THE REASON THIS PARAGRAPH GAVE FOR temp_ref BEING 0 WAS FALSE
	   (#FAITHFUL-999zzzzzzzzzzd8, W241 §2.6). It read: "`config.temp_ref' is a 4.5.0-only
	   field: the 7.5.1 goi_cfg_set ABI has FIFTEEN input parameters and temp_ref is not one
	   of them (oracle usage[]; stock `optic goicg' agrees), so NOTHING can ever write it and
	   it is permanently 0." The ABI half is true and the conclusion does not follow:
	   temp_ref has no WIRE writer and it DOES have an INTERNAL one — `optic_ctrl_reset'
	   @0x1f38/@0x1f3c `addiu $2,$zero,0x12c' / `sh $2,0x5e2($16)', i.e. 300 K, under the
	   first_start gate @0x1f30. Ours does the same (drv_optic_common.c, optic_ctrl_reset,
	   patch 850) — so temp_ref was 0 at r131 only because patch 850 had not landed yet.
	   An absent WIRE field is not an absent field.
	   This path had never executed before patch 710 opened the optic FSM's TABLE_INIT
	   gate, so the bug is as old as the port and was simply unreachable.
	   ⚠ Measured completeness: of the EIGHT readers of calibrate.temperature_ext /
	   temp_ref that index a temperature table, SIX already reach a rangecheck. The two
	   that did not are exactly the two sites that panicked — this one, and
	   optic_mpd_codeword_calc (guarded by patch 720). There is no third. */
	uint16_t temp_index = 0;
	/*@ #FAITHFUL-999zzzzzzzzzzd8: the oracle's bring-up row temperature — see the call. */
	uint16_t temp_bringup;
	enum optic_powerlevel pl = p_ctrl->calibrate.powerlevel;
	uint16_t ibias, imod;
	uint32_t lowsat;	/* 999zzzzzzzzzzl7: the oracle's 32-bit low-saturation temporary */
	/*@ #FAITHFUL-999zzzzzzzzzze4 (B13, task #345): the `ignore_error' local and its
	   run_mode load are GONE. The oracle has no run mode: every abort below is
	   unconditional, as it is at optic_omu_init's five -0xfa2 sites (@0xe9a4,
	   @0xe9cc, @0xea0c, @0xea4c, @0xea90 -- each reached by a plain `beqz $2'
	   on the callee rc with NO second test) and at optic_bosa_init @0xf648. */


	/*@ #FAITHFUL-999zzzzzzzzzzd8 (W241 §0.3, §2.2): THE BRING-UP CODEWORD ROW IS INDEXED BY
	   THE **CONFIGURED** REFERENCE TEMPERATURE, NOT BY THE MEASURED ONE. Ours passed
	   `calibrate.temperature_ext'. Oracle `optic_bosa_init', its very first data action:
	       f660  lhu   $19, 0x5e2($4)     ; config.temp_ref, WHOLE KELVIN  (not 0x578)
	       f674  sll   $19, $19, 0x4      ; << 4  — a PLAIN sll, no checked helper here
	       f67c  andi  $19, $19, 0xffff
	       f694  move  $5, $19            ; a1 of optic_rangecheck_etemp_nom @0xf6a0
	   and the index it produces is what @0xf8f0 later turns into the first laser codeword
	   (`sll $2,$2,0x5' = the 32-byte row, `lhu 0xc' bias / `lhu 0x12' mod).
	   ⚠ USE THE BARE SHIFT, NOT optic_shift_u32. Its sibling site `optic_mpd_loopmode'
	   @0xce8c DOES route the same expression through the checked helper; this one does not
	   (the only two `jal's between @0xf660 and @0xf6a0 are memset and the rangecheck). The
	   asymmetry is the oracle's — do not "tidy" the two sites into agreement.
	   ⭐ THIS IS WHAT MADE THE temperature_ext SEED REMOVABLE, AND IT IS REMOVED: when this
	   landed, goi_init_ctrl still seeded `calibrate.temperature_ext = config.temp_ref <<
	   OPTIC_FLOAT2INTSHIFT_TEMPERATURE' before calling us, so the two expressions were equal
	   at bring-up and this changed no laser codeword; this was the seed's last bring-up
	   consumer. The seed itself was then deleted (999zzzzzzzzzzd9, boot-confirmed r487,
	   DEVIATIONS B14 closed) and optic_ctrl_reset's clear replaced it; gate 2dy pins the three
	   carrying functions. */
	/*@ #FAITHFUL-999zzzzzzzzzzh0 (W329 O1-§9): the oracle's prologue, UNCONDITIONAL at every optic_bosa_init:
	     f66c  addiu $4, $16, 0x91c ; f670 addiu $6, $zero, 0x18 ; f684 jal memset
	     f688  addiu $17, $zero, 1  ; f69c sw $17, 0x918($16)      -> loop_restart = 1
	     f68c  addiu $2, $zero, -1  ; f6a4 sb $2, 0x714($16)       -> tia_gain_selector = 0xFF
	   The 24 bytes are the MPD regulation scratch (drv_optic_mpd.c) plus mod_sat_limit
	   (0x930, inside the span). Without this a GOI re-init resumed the bias/mod servo on
	   pre-init accumulators and sample counts, skipped no tick, and left the saturation
	   limiter believing its last programmed limit still stood. .bss is zero at a cold boot,
	   so only the re-init path and the 0xFF sentinel differed there. */
	optic_mpd_regulation_reset();
	p_ctrl->mod_sat_limit = 0;
	p_ctrl->loop_restart = 1;
	p_ctrl->config.debug.tia_gain_selector = 0xFF;

	temp_bringup = (uint16_t) (p_ctrl->config.temp_ref <<
				   OPTIC_FLOAT2INTSHIFT_TEMPERATURE);

	/*@ #FAITHFUL-730: oracle @0xf6a0, immediately before optic_ll_pll_laser_set(0)
	   @0xf6ac. Return DELIBERATELY discarded — see the temp_index comment above. */
	(void) optic_rangecheck_etemp_nom ( &(p_ctrl->config.range),
					    temp_bringup,
					    &temp_index );

	ret = optic_ll_pll_laser_set ( OPTIC_DISABLE );
	if (ret != OPTIC_STATUS_OK) {
	 	OPTIC_DEBUG_ERR("%s/optic_ll_pll_laser_set()=%d", __func__,
	 			ret);
		return OPTIC_STATUS_INIT_FAIL;
	}

	ret = optic_fcsi_predriver_update ( pl, &(p_ctrl->config.fcsi) );
	if (ret != OPTIC_STATUS_OK) {
	 	OPTIC_DEBUG_ERR("%s/optic_ll_fcsi_predriver_set()=%d", __func__,
	 			ret);
		return OPTIC_STATUS_INIT_FAIL;
		return ret;
	}

	/*@ ⭐⭐ 999zzzzz5 (W94 §5) — THE APD ENABLE GATE. 7.5.1 runs this WHOLE BLOCK ONLY WHEN
	   `ctrl->u32@0x644 == 1', and takes a real ELSE arm otherwise. We had NO gate, so on a unit
	   configured with the APD rail off we still initialised it and drove the high-voltage
	   converter — arming hardware against its own configuration.
	   THE TEST, oracle `optic_bosa_init + 0xe4`:
	       f72c  lw   $19, 0x644($16)     a 32-BIT field, not a byte
	       f730  bne  $19, $17, 0xf7bc    $17 = 1, set once at 0xf688 -> ELSE arm
	   ⚠ THE COMPARISON IS AGAINST **1 EXACTLY**, NOT "NON-ZERO". A value of 2 takes the ELSE
	     (disable) arm. That is safe for us because `config.dcdc_apd.enable' is already
	     NORMALISED to 0 or 1 by `dcdc_apd_cfg_set' — which is precisely why that normalisation
	     exists, and why this `== 1' must not be "hardened" into `!= 0'.
	   THE ELSE ARM, oracle @0xf7bc-0xf7e8:
	       f7bc  jal optic_ll_dcdc_apd_exit   delay slot `nop' => NO ARGUMENTS
	       f7c4  bnez $2, ...                 FAIL -> return -4002, SILENTLY (no print)
	       f7cc  sw   $zero, 0x5d8($16)       zero the APD shadow
	       f7d4  jal optic_dcdc_apd_set       a1 = 0 in the delay slot
	       f7dc  beqz $2, <join>              FAIL -> return -4002, SILENTLY
	   🔴 ORDERING IS LOAD-BEARING AND PRIOR ART HAD IT BACKWARDS. W91 §11 said the shadow is
	     zeroed "first"; W94 measured it at `0xf7cc`, i.e. AFTER `optic_ll_dcdc_apd_exit' has
	     returned AND after its error test at `0xf7c4`. ⇒ On the exit-failure path the oracle does
	     NOT zero the shadow. Sequence: exit -> test -> zero shadow -> apd_set(0). A port that
	     zeroed before the call would differ from stock on exactly that error path.
	   ⚠ Both oracle failure paths here are SILENT — no `optic_debug_print' — unlike the THEN
	     arm's `apd_init' failure, which does print at level 2. Do not add a print to match the
	     neighbours; the asymmetry is the oracle's.
	   ⚠ `optic_dcdc_apd_set(p_ctrl, OPTIC_DISABLE)` is the HIGH-level verb deliberately: it is
	     the one that carries the INVERTED shadow logic (`acts iff shadow == mode', then
	     `shadow := !mode'), which our drv_optic_dcdc_apd.c already implements faithfully.
	   ⬜ STILL OPEN, deliberately NOT in this patch: the THEN arm's COMPOSITION also differs —
	     the oracle runs `apd_init -> saturation_set(ctrl->u8@0x62e) -> voltage_set(4 args) ->
	     ctrl->u16@0x5ac = ctrl->u16@0x62a -> ctrl->u32@0x5d8 = 1 -> optic_dcdc_apd_set(ctrl,1)',
	     while ours runs `apd_init -> optic_dcdc_apd_update -> optic_ll_dcdc_apd_set(ENABLE)' and
	     so never touches the shadow on the enable path. That is the `OURS-EXTRA-CALLEE
	     optic_bosa_init' row and needs its own reconcile; adding the gate cannot make it worse
	     and is strictly closer to stock. */
	if (p_ctrl->config.dcdc_apd.enable == 1) {
		/* init APD DCDC */
		ret = optic_ll_dcdc_apd_init ();
		if (ret != OPTIC_STATUS_OK) {
		 	OPTIC_DEBUG_ERR("%s/optic_ll_apd_init()=%d", __func__, ret);
			return OPTIC_STATUS_INIT_FAIL;
		}

		/*@ ⭐⭐ 999zzzzzz9 (W94 §5.2 + W101) — THE APD BRING-UP IS FUSE-DRIVEN, NOT TABLE-DRIVEN,
		   AND IT STARTS AT THE CONFIGURED MINIMUM. We ran `optic_dcdc_apd_update' (a VAPD-TABLE
		   lookup, `tab->vapd.vref`/`tab->vapd.sat`) followed by the LOW-level
		   `optic_ll_dcdc_apd_set(ENABLE)'. 7.5.1 does neither here.
		   ORACLE, `optic_bosa_init' @0xf758-0xf78c, the THEN arm in full:
		       f758  jal optic_ll_dcdc_apd_saturation_set
		       f75c  lbu $4, 0x62e($16)   DELAY SLOT = the only argument   [rc DISCARDED]
		       f760  lhu $7, 0x62a($16)   a3
		       f764  lb  $4, 0x60e($16)   a0  <-- SIGNED load
		       f768  lbu $5, 0x60f($16)   a1
		       f76c  lhu $6, 0x648($16)   a2
		       f770  jal optic_ll_dcdc_apd_voltage_set                     [rc DISCARDED]
		       f774  sh  $7, 0x5ac($16)   DELAY SLOT is a STORE, not an arg
		       f778  sw  $19, 0x5d8($16)  the APD shadow := 1 (this arm's $19)
		       f780  jal optic_dcdc_apd_set  / f784 addiu $5,$zero,0x1
		       f788  bnez $2, …           FAIL -> -4002, SILENTLY (no print)
		   ⭐ ALL SIX FIELDS ARE `abi_string`-GRADE, NOT INFERRED (W101), which is the only reason
		     this was safe to write — a mis-identified field here programs a wrong bias onto an
		     avalanche photodiode. Names came from three EXACT wire tiles (`goi_range_cfg_get` 40 B,
		     `cal_fusing_get` 17 B, `dcdc_apd_status_get` 11 B), each string resolved through the
		     relocation's SYMBOL INDEX:
		       0x62e u8   = `sat_min`            -> config.p_ctrl->config.range.sat_min
		       0x60e int8 = `offset_dcdc_apd`    -> config.fuses.offset_dcdc_apd   (SIGNED both sides)
		       0x60f u8   = `gain_dcdc_apd`      -> config.fuses.gain_dcdc_apd     (6-bit, 0..63)
		       0x648 u16  = <NO NAME EXISTS>     -> config.dcdc_apd.ext_att
		       0x62a u16  = `vapd_min`           -> config.p_ctrl->config.range.vapd_min
		       0x5ac u16  = `target_voltage`     -> calibrate.vapd_target
		     Our `optic_ll_dcdc_apd_voltage_set' parameter names match one-for-one and so do the
		     widths and the signedness — checked, not assumed.
		   ⚠ `ctrl+0x648` IS DERIVED, NOT CONFIG. W101 proves no wire name exists for it and
		     `dcdc_apd_cfg_get`'s 16-byte payload skips it: it is
		     `round(((r_diff0 + r_diff1) << 9) / r_diff0)`, a Q9 divider ratio, and it is the
		     DIVISOR in the codeword chain. Our `ext_att` carries exactly that (its own header
		     comment says `ext_att = (r_diff[1] + r_diff[0]) / r_diff[0]`).
		   ⚠ THE ORACLE PASSES `vapd_min` AS THE DESIRED VOLTAGE. That is not a typo in the decode:
		     a3 is `lhu 0x62a` and the delay-slot store puts the SAME value into `target_voltage`.
		     Stock brings the rail up at its configured MINIMUM and lets the 10 ms adaptation loop
		     ramp it — and our loop is still wired (`optic_dcdc_apd_update' remains the timer's
		     callee), so what changes here is the INITIAL value, not the steady state. Starting an
		     APD low is also the conservative direction.
		   ⚠ BOTH LL RETURNS ARE DISCARDED, deliberately, because the oracle discards them — and
		     `optic_ll_dcdc_apd_voltage_set' CAN fail (it calls `optic_shift_u32'). Only
		     `optic_dcdc_apd_set' is checked, and its failure is SILENT: -4002 with no print,
		     unlike the `apd_init' failure just above which does print at level 2. Do not
		     regularise that asymmetry.
		   ⚠ Our `voltage_set' is OURS-WIDER (6 params against the oracle's 4): the extra
		     `vapd_min' and the `*vapd_actual' out-param are ours. `vapd_min` gets the same value
		     as `vapd_desired` here, which is what the oracle's single a3 means.
		   ✅ THE "r_diff[0] == 0 DIVIDES BY ZERO" HAZARD THIS COMMENT USED TO CLAIM IS REFUTED,
		     and the refutation is worth keeping because the claim was MINE and it was wrong in
		     the same way CLAUDE.md warns task records are wrong -- I stopped at the divide
		     instead of following it to the register write.
		     What actually happens with `r_diff[0] == 0`, measured 2026-08-26:
		       1. `dcdc_apd_cfg_set` does commit `enable = 1` and does leave `ext_att` unwritten
		          (0 if never programmed) -- that half was right.
		       2. `optic_div_round_u32` tests its divisor FIRST (oracle @0x42bc `bnez $5`), so it
		          sets -4701 and returns 0 WITHOUT executing a `divu`. There is no CPU trap and
		          no undefined behaviour anywhere on this path.
		       3. `optic_ll_dcdc_apd_voltage_set` divides by `ext_att` at drv_optic_ll_dcdc_apd.c
		          and PROPAGATES the -4701 immediately -- and that return is BEFORE the
		          `dcdc_apd_w8` register write further down the same function.
		     ⇒ The APD rail is simply left unprogrammed. No divide-by-zero, no garbage codeword
		       reaching the high-voltage supply. The checked-helper contract IS the guard, and it
		       is the ORACLE's own guard, not something we added.
		   ⛔ DO NOT "FIX" THIS by validating `r_diff[0]` in the cfg setter. That would be an
		     ours-only rejection stock does not make, buying no memory safety -- categorically
		     unlike the sanctioned `sfp_i2c bound` and `gainbank bound` deviations, which each
		     stopped a real attacker-reachable out-of-bounds access. The residual is stated, not
		     hidden: an unprogrammed `r_diff[0]` yields a silently unpowered APD on both stock
		     and ours, and `optic_bosa_init` discards the code that would have said so. */
		(void) optic_ll_dcdc_apd_saturation_set ( p_ctrl->config.range.sat_min );

		/*@ 🔴 #FAITHFUL-PORT(999zzzzzzzzz1 / F0b): 7.5.1 @0xf770 CALLS THE 4-ARGUMENT LEAF —
		   it programs the initial codeword UNCONDITIONALLY. We were calling the SW-ramp
		   state machine, which begins by MEASURING the rail and returns +4503 WITHOUT ANY
		   REGISTER ACCESS when `abs(regulation_error) >= 129`.
		   ⇒ At bring-up the converter has only just been initialised, so that is precisely
		   the moment the regulator is LEAST likely to read settled — and on such a boot
		   stock programs vapd_min and we programmed nothing at all.
		   ⚠ THE RC STAYS DISCARDED, deliberately: the oracle discards it (@0xf774 is a
		   STORE, not a test) even though the leaf can fail inside optic_shift_u32. Only
		   `optic_dcdc_apd_set` below is checked, and its failure is a silent -4002. Do not
		   regularise that asymmetry — it is stock's. */
		(void) optic_ll_dcdc_apd_voltage_set (
				p_ctrl->config.fuses.offset_dcdc_apd,	/*@ @0xf764 lb  0x60e */
				p_ctrl->config.fuses.gain_dcdc_apd,	/*@ @0xf768 lbu 0x60f */
				p_ctrl->config.dcdc_apd.ext_att,	/*@ @0xf76c lhu 0x648 */
				p_ctrl->config.range.vapd_min );	/*@ @0xf760 lhu 0x62a */

		/*@ @0xf774 — the delay-slot store: target := vapd_min */
		p_ctrl->calibrate.vapd_target = p_ctrl->config.range.vapd_min;

		/*@ @0xf778 — the shadow, then the HIGH-level enable (@0xf780, a1 = 1) */
		p_ctrl->dcdc_apd_shadow = 1;

		ret = optic_dcdc_apd_set ( p_ctrl, OPTIC_ENABLE );
		if (ret != OPTIC_STATUS_OK) {
			return OPTIC_STATUS_INIT_FAIL;	/*@ -4002, SILENT @0xf788 */
		}
	} else {
		/*@ oracle @0xf7bc — NO ARGUMENTS, and the failure is SILENT. */
		ret = optic_ll_dcdc_apd_exit ();
		if (ret != OPTIC_STATUS_OK) {
			return OPTIC_STATUS_INIT_FAIL;	/*@ -4002 @0xf7e8 */
		}

		/*@ @0xf7cc — AFTER the call and AFTER its error test. See the note above. */
		p_ctrl->dcdc_apd_shadow = 0;

		/*@ @0xf7d4 with a1 = 0 in the delay slot; failure SILENT. */
		ret = optic_dcdc_apd_set ( p_ctrl, OPTIC_DISABLE );
		if (ret != OPTIC_STATUS_OK) {
			return OPTIC_STATUS_INIT_FAIL;	/*@ -4002 @0xf7e8 */
		}
	}


	/*@ #FAITHFUL-PORT(473 bosa init thresh) — 999zzzzzzzzzzl7, W605 §0xf648 D1 / W601 §5, §13: three
	   ours-only calls stood here — optic_calc_thresh_current (LOS, OVL) and
	   optic_calc_offset_and_thresh — each aborting bring-up with -4002 on failure. 7.5.1 goes
	   from optic_dcdc_apd_set (@0xf780 / @0xf7d4) straight to optic_tx_init (@0xf7a4); both calc
	   functions have ZERO references in the oracle, and it computes no LOS/overload threshold at
	   all (the PMA threshold register keeps optic_ll_mm_init's 0xffff0000; the RX alarms compare
	   measured power in optic_check_rx_alarm). The comment that stood here said 7.5.1 "inlines"
	   the arithmetic at @0xf930-0xf988: those four calls are the bias low-saturation below. */

	ret = optic_tx_init (OPTIC_BOSA, p_ctrl->config.bosa.pi_control,
				    p_ctrl->config.delay_tx_enable,
				    p_ctrl->config.bias_polarity_regular,
				    p_ctrl->config.mod_polarity_regular);
	if (ret != OPTIC_STATUS_OK) {
	 	OPTIC_DEBUG_ERR("%s/optic_ll_tx_init()=%d", __func__,
	 			ret);
		return OPTIC_STATUS_INIT_FAIL;
	}

	ret = optic_rx_init ( OPTIC_BOSA,
				    p_ctrl->config.bosa.dead_zone_elimination,
				    p_ctrl->config.bosa.threshold_lol_clear,
				    p_ctrl->config.bosa.threshold_lol_set,
				    p_ctrl->config.rx_polarity_regular,
				    &(p_ctrl->calibrate.rx_offset) );
	if (ret != OPTIC_STATUS_OK) {
	 	OPTIC_DEBUG_ERR("%s/optic_ll_rx_init()=%d", __func__,
	 			ret);
		return OPTIC_STATUS_INIT_FAIL;
	}

	/*@ 999i / #198 — THE TWO ASSIGNMENTS THAT WERE HERE ARE DELETED, NOT MOVED.
	   They were:
	       p_ctrl->calibrate.ratio_p0 = p_ctrl->config.monitor.ratio_coarse_fine;
	       p_ctrl->calibrate.ratio_p1 = p_ctrl->config.monitor.ratio_coarse_fine;
	   and they wrote a PERMANENT ZERO into a DIVISOR.  config.monitor.ratio_coarse_fine
	   has NO WRITER ANYWHERE IN THIS TREE: its only references were the declaration
	   (drv_optic_common.h:875), these two reads, and comments -- one of which,
	   drv_optic_mpd.c:119, already stated the reason: "ratio_coarse_fine is no longer
	   configured: 7.5.1 MEASURES the coarse/fine ...".  7.5.1 dropped the field from the
	   wire config, so this is 4.5.0 scaffolding that survived the port.
	   ⭐ THE ORACLE DOES NOT DO THIS, proven two independent ways:
	     · ctx_access lists 13 accessors of optic_control+0x51a and +0x520
	       (optic_ctrl_reset, optic_proc_monitor_get, optic_calc_gain_correct,
	        optic_calc_mpd_current_variation, optic_mpd_cfr_calibration,
	        optic_mpd_p_calibration, optic_mpd_actual_levels, optic_mpd_codeword_set,
	        optic_target_level_find, optic_debug_switch, cal_cfratio_set, cal_cfratio_get,
	        cal_mpd_level_find) and optic_bosa_init is NOT one of them.
	     · STOCK ON OUR OWN SPARE, fiber-less, prints
	         P0 coarse/fine ratio:  19.78   20.00   20.00   0.00
	       where 20.00 is optic_ctrl_reset's seed (10240 at shift 9) SURVIVING bosa_init.
	       If stock did this assignment those columns could not read 20.00.
	   🔴 MEASURED CONSEQUENCE, r161: with these lines present the seed landed by 999h was
	     overwritten and /proc reported "P0/P1 gain c/f-ratio: 0.00", which is exactly the
	     0 that drv_optic_mpd.c:725 divides by.  The pre-registered probe FAILED on r161 and
	     that failure is what localised these two lines. */
	ret = optic_mpd_init ( p_ctrl );
	if (ret != OPTIC_STATUS_OK) {
		/*@ #FAITHFUL-999zzzzzzzzzzc6 ⚠ THE ORACLE'S OWN FORMAT IS `%d/', NOT `%s/' — $LC6 @0xf844 — and every
		   arm reaches the same shared tail @0xf714, which loads a2 = .rodata+0xc7c =
		   "optic_bosa_init".  So 7.5.1 prints the ADDRESS of its own __func__ as a
		   signed decimal here.  Reproduced with an explicit cast: the literal is the
		   thing being matched, and a bare pointer through `%d' is UB in the vararg
		   sense even where it happens to work on o32.  ⛔ Do NOT "fix" it to %s. */
	 	OPTIC_DEBUG_ERR("%d/optic_mpd_init()=%d", (int)(long)__func__, ret);
		return OPTIC_STATUS_INIT_FAIL;
	}

	/* init mpd and set  dual loop / open loop */
	ret = optic_mpd_loopmode ( p_ctrl );

	if (ret != OPTIC_STATUS_OK) {
	 	OPTIC_DEBUG_ERR("%s/optic_mpd_loopmode()=%d", __func__,
				ret);
		return OPTIC_STATUS_INIT_FAIL;
	}

	/*@ 999zzzzo: the oracle passes TWO arguments here — `ctrl+0x704` and `ctrl+0x5fc`, the
	   second in the jal's DELAY SLOT (@0xf878/0xf87c). They are
	   config.monitor.old_cal_fcsi_bfd_reg (wire `struct optic_mpd_config` offset 0x54) and
	   config.mode. Ours passed NONE, so the callee's whole second stage was unreachable.
	   ⚠ NOT an "A1.1 workaround": the oracle has no chip predicate on this path at all. That
	   comment was 4.5.0 provenance and is removed rather than left to mislead. */
	ret = optic_ll_fcsi_init_bosa_2nd (
			p_ctrl->config.monitor.old_cal_fcsi_bfd_reg,
			p_ctrl->config.mode );
	if (ret != OPTIC_STATUS_OK) {
	 	OPTIC_DEBUG_ERR("%s/optic_ll_fcsi_init_bosa_2nd()= %d", __func__, ret);
		return OPTIC_STATUS_INIT_FAIL;
	}

	ret = optic_powersave_set ( p_ctrl );
	if (ret !=  OPTIC_STATUS_OK)
		return OPTIC_STATUS_INIT_FAIL;

	/*@ ⭐⭐ 999zzzza2 (W94 §2 + W98) — THE TRANSIMPEDANCE GAIN THE OTA CALIBRATION RUNS AT. The
	   oracle programs the MPD's TIA gain in the instruction IMMEDIATELY BEFORE
	   optic_mpd_ota_calibration, and we did not — so our calibration ran at whatever
	   transimpedance happened to be left in the register.
	   ORACLE, `optic_bosa_init' rows 15 and 16 of its 28-call sequence:
	       f8a8  addu  $2, $16, $18        $16 = p_ctrl, $18 = lw 0x558($16)
	       f8ac  jal   optic_ll_mpd_gain_tia_set
	       f8b0  lbu   $4, 0x690($2)       DELAY SLOT — the whole argument, an 8-BIT load
	       f8b4  jal   optic_mpd_ota_calibration
	       f8b8  move  $4, $16             DELAY SLOT
	   ⇒ `optic_ll_mpd_gain_tia_set( ctrl->u8[0x690 + ctrl->u32@0x558] )', return DISCARDED (no
	     test at any of its five oracle call sites — and there is nothing to test: the callee
	     @0x16dc0 leaves the `pma' MMIO base in $2, not a status).
	   ⭐ BOTH OPERANDS ARE `abi_string'-GRADE, NOT INFERRED — this is what unblocked the port:
	     · `ctrl+0x690' is `uint8_t tia_gain_selector[3]', stride 1, values 0..3, the FIRST member
	       of a 16-field `mpd_cfg' block. Proof: `.rodata.str1.4+0x461c' (reached through the
	       `.rel.text' symbol index, not a `strings' guess) reads
	       `errorcode=%d tia_gain_selector="%u %u %u" cal_current="%u %u %u" …' with 16 named
	       groups, and `mpd_cfg_get' @0xa510 fills a 100-byte buffer that those 16 ranges TILE
	       EXACTLY, in order, with no gap or overlap — so the match cannot be off by one.
	     · `ctrl+0x558' is the POWER LEVEL: `bosa_powerlevel_get' @0xf014 returns it and dumps it
	       as `errorcode=%d powerlevel=%u %s'. 40 read sites, exactly TWO stores — `0x1ea4' (zero)
	       and `optic_bosa_powerlevel_set', whose prologue bound is `sltiu $2,$5,0x3'.
	   ⚠ SO THE INDEX IS A POWERLEVEL AND OUR ARRAY IS GAINBANK-DIMENSIONED, AND THAT IS FINE —
	     but only because of the bound. Ours is `[OPTIC_GAINBANK_MAX]' = 4 where the oracle's is
	     [3]; `calibrate.powerlevel' is provably in [0,2] (initialised 0, and its only other
	     writer is the `sltiu < 3'-bounded setter), so it can never reach our 4th element
	     (GAINBANK_GLOBAL). ⛔ Do NOT "correct" this to a gainbank index or route it through
	     `optic_powerlevel2gainbank': the oracle indexes the array DIRECTLY by power level, and
	     the two dimensions both being 3-ish is exactly the trap that kept this row open.
	   ⚠ The consumer writes bits **[2:0] only** of `pma+0x1e8` (W98 §, and our
	     `optic_ll_mpd_gain_tia_set' already does exactly that) — it is a narrow RMW, not a full
	     register write, so calling it cannot disturb the rest of that word. */
	optic_ll_mpd_gain_tia_set (
		p_ctrl->config.monitor.tia_gain_selector[p_ctrl->calibrate.powerlevel] );

/*@ #FAITHFUL-999zzzzf9 -- the oracle runs optic_mpd_ota_calibration here, @0xf8b4, and it is
	   UNCONDITIONAL: W78 SS16 row 12 / SS13 show no predicate on the call itself, only the requirement
	   that the whole preceding init chain returned 0 (optic_mpd_init, optic_mpd_loopmode,
	   optic_ll_fcsi_init_bosa_2nd, optic_powersave_set -- all four already checked above).
	   What we ran instead was a DIFFERENT algorithm, not a decomposition: our
	   optic_mpd_calibrate_level + optic_mpd_codeword_calc share ZERO callees with it and are both
	   ABSENT from the oracle (4.5.0 scaffolding). See 999zzzzf7's comment for the full census.

	   ⭐ THE TOLERANCE CONTRACT IS THE POINT OF THIS PATCH, and it makes us MORE permissive, i.e.
	   closer to 7.5.1 AND safer. The oracle classifies the return against an EXACT four-value set
	   and only then decides (W78 SS13, from the branch addresses 0xf8bc / 0xf8c8 / 0xf8d0+0xf8d4):
	       0 . +4313 . -4314 . -4315   -> TOLERATED: printed, then the value is DISCARDED
	                                      (the sp+0x20 return stash is overwritten at 0xf924, so the
	                                       caller sees 0 -- the code never escapes this function)
	       anything else               -> -4002, AND WITH NO PRINT (a jump straight to 0xf724,
	                                      bypassing the shared print block at 0xf714)
	   Before this patch ANY non-zero aborted init, so the three soft-failure codes that 7.5.1
	   tolerates would have failed the whole optic bring-up.

	   ✅ #FAITHFUL-999zzzzzzzzzze4 (B13, task #345): THE ignore_error GUARD IS GONE FROM
	   THIS SITE AND FROM THE OTHER 32. This paragraph used to say the guard was deliberately
	   left in place and that removing it "is precisely the r194->r198 brick". BOTH HALVES ARE
	   NOW STALE, and the second was already stale when written: patch 999a set run_mode to
	   OPTIC_RUNMODE_STANDARD, so `ignore_error' has evaluated FALSE ever since and this abort
	   has been UNCONDITIONAL on every build from that patch onward, r487 included. Deleting the
	   guard therefore changes NO runtime behaviour -- it deletes an always-true test. The r194
	   brick was the temperature_ext seed (DEVIATIONS B14, closed 2026-09-08 by 999zzzzzzzzzzd8
	   +d9), not this guard.
	   ⚠ THE RESIDUAL, STATED: the oracle's fatal arm here is a jump straight to 0xf724 and
	   returns -4002 with no print, exactly as the code below now does. If optic_mpd_ota_
	   calibration ever returns outside {0, +4313, -4314, -4315}, optic_bosa_init aborts and the
	   laser does not arm -- which is stock's behaviour, self-diagnosing through goi_init_ctrl's
	   `goi_init/optic_bosa_init: %d' print, and reported directly by ./laser_gate.sh.

	   ⚠ ON TIMING, because this admits four calibrations onto the BOOT path: the callee holds
	   IFXOS mutex ctrl+0x108 across sweeps that W59 SS10.1 bounds loosely at 'multi-minute' -- but
	   W59 SS12 item 2 explicitly disclaims that figure as not its own and not re-derived. The
	   structural argument is the reliable one: 7.5.1 makes this call unconditionally on its own
	   init path, so whatever the sweeps cost, stock pays it at every bring-up. Nothing here is
	   sourced from a bench reading. */
	ret = optic_mpd_ota_calibration ( p_ctrl );
	if ((ret != OPTIC_STATUS_OK) &&
	    (ret != OPTIC_STATUS_MPD_GAIN_CORR_IMPOSSIBLE) &&
	    (ret != OPTIC_STATUS_MPD_REF_LEVEL_NOT_FOUND) &&
	    (ret != OPTIC_STATUS_MPD_OFFSET_NOT_FOUND)) {
		/* the oracle's fatal arm is SILENT -- it jumps past the print block */
		return OPTIC_STATUS_INIT_FAIL;
	} else if (ret != OPTIC_STATUS_OK) {
		/* tolerated: the oracle prints at a0 = 1 (WRN) and then discards the code */
		/*@ $LC9 @0xf8dc has NO %s and its own jal @0xf8e8 at LEVEL 1 — it does not
		   go through the shared tail, so it carries no __func__ at all. */
		OPTIC_DEBUG_WRN("optic_mpd_ota_calibration: %d", ret);
		/*@ #FAITHFUL-PORT(473 bosa init rc) — 999zzzzzzzzzzl7, W605 D4: the code is KEPT. 7.5.1
		   stores it to its rc slot sp+0x20 (@0xf8c0) and only optic_mpd_bias_set /
		   optic_mpd_mod_set overwrite it (@0xf924 / @0xf9d8) before @0xf9f4 returns it — so with
		   a table row whose ibias and imod are both 0, optic_bosa_init returns +4313/-4314/-4315.
		   (The earlier note "overwritten at 0xf924, so the caller sees 0" holds only when ibias
		   is non-zero.) */
	}

#if (OPTIC_MPD_COARSE_FINE_RATIO_CALC == ACTIVE)
	ret = optic_ll_mpd_ratio_measure ( p_ctrl );
	if (ret != OPTIC_STATUS_OK)
		return ret;
#endif

	/*@ #FAITHFUL-DEVIATION(bosa init corr row bound), W404 CAL-01 / W418: temp_index is bounded by
	   optic_rangecheck_etemp_nom to the NOMINAL span (extnom_max - extnom_min), but indexes the
	   CORRECTED table, allocated with extcorr_max - extcorr_min + 1 rows (oracle @0xf8f0 `lhu
	   0x24($sp)' / `lw 0x784' / `sll 5', no compare against the corr span in 0xf648..0xfa14, no
	   NULL test). Clamp to the last corr row -- the same clamp-to-last-row the rangecheck itself
	   applies above its range -- and refuse a missing table with this function's own -4002. With
	   the vendor ranges (index 100 of 201 rows) nothing changes; the 323 K row stays (BUG-ORACLE). */
	if (p_ctrl->table_temperature_corr == NULL)
		return OPTIC_STATUS_INIT_FAIL;
	if (temp_index > (uint16_t)(p_ctrl->config.range.tabletemp_extcorr_max -
	                            p_ctrl->config.range.tabletemp_extcorr_min))
		temp_index = (uint16_t)(p_ctrl->config.range.tabletemp_extcorr_max -
		                        p_ctrl->config.range.tabletemp_extcorr_min);
	ibias = p_ctrl->table_temperature_corr[temp_index].ibiasimod.ibias[pl];
	imod = p_ctrl->table_temperature_corr[temp_index].ibiasimod.imod[pl];

	if (ibias != 0) {
		ret = optic_mpd_bias_set ( p_ctrl, ibias );
		if (ret != OPTIC_STATUS_OK) {
			/*@ $LC10 is SHARED by BOTH bias arms — @0xf920 `bnez $2,0xf9b4'
			   from optic_mpd_bias_set and the fall-through from
			   optic_mpd_biaslowsat_set @0xf9ac.  One literal, two arms. */
			OPTIC_DEBUG_ERR("%s/optic_ll_mpd_ibias_write: %d", __func__,
					ret);
			return OPTIC_STATUS_INIT_FAIL;
		}
		{
			/*@ configure the bias low saturation, 90% of the actual resetthreshold.
			   #FAITHFUL: oracle 0xf930-0xf988 is
			     mult_u32(ibias, resetthreshold) / div_round_u32(., 100)
			     mult_u32(., 90)                 / div_round_u32(., 100)
			   with `addiu $5,$zero,0x64` = 100 at 0xf948 and 0xf984 and
			   `addiu $5,$zero,0x5a` = 90 at 0xf968 -- so our formula was already exact and
			   only the call shapes differ.
			   ⚠ UNSIGNED, not signed: all four oracle calls are the `_u32` helpers. We used
			   `optic_int_div_rounded`, i.e. `_i32`, which has a -4702 `div sign loss` arm the
			   unsigned helper does not -- so the substitution changed which codes are
			   reachable, not the value (ibias is non-negative here).
			   ⚠ ERROR HANDLING IS AN IMMEDIATE RETURN, and that is measured, not assumed: the
			   oracle does `lw $2,0x20($sp)` / `bnez $2,0xf9fc` after EVERY one of the four
			   calls, with `lw $ra` in the delay slot, so 0xf9fc is an epilogue returning the
			   error in $2. Notably it does NOT route through anything like `ignore_error`
			   (which the oracle does not have at all -- #197). */
			/*@ #FAITHFUL-PORT(473 bosa init lowsat) — 999zzzzzzzzzzl7, W605 D2/D3: the products
			   stay 32-BIT; 7.5.1 masks to 16 bits only after the first divide (`andi 0xffff`
			   @0xf964) and at the call (@0xf9a8). Ours assigned every step to the uint16_t ibias,
			   truncating both products (ibias * resetthreshold > 65535 wrapped the limit), and ran
			   the block only when is_falcon_chip_a2x() — 7.5.1 loads no chip_version in
			   0xf648..0xfa14, so the gate is gone. */
			lowsat = optic_mult_u32 ( ibias,
					p_ctrl->config.bosa.resetthreshold[OPTIC_BIAS],
					&ret );
			if (ret != OPTIC_STATUS_OK)
				return ret;

			lowsat = optic_div_round_u32 ( lowsat, 100, &ret ) & 0xffff;	/*@ @0xf964 */
			if (ret != OPTIC_STATUS_OK)
				return ret;

			lowsat = optic_mult_u32 ( lowsat, 90, &ret );
			if (ret != OPTIC_STATUS_OK)
				return ret;

			lowsat = optic_div_round_u32 ( lowsat, 100, &ret );
			if (ret != OPTIC_STATUS_OK)
				return ret;

			ret = optic_mpd_biaslowsat_set ( p_ctrl, (uint16_t) lowsat );	/*@ @0xf9a8 */
			if (ret != OPTIC_STATUS_OK) {
				OPTIC_DEBUG_ERR("%s/optic_ll_mpd_ibias_write: %d", __func__,
						ret);
				return OPTIC_STATUS_INIT_FAIL;
			}
		}
	}

	if (imod != 0) {
		ret = optic_mpd_mod_set ( p_ctrl, imod );
		if (ret != OPTIC_STATUS_OK) {
			OPTIC_DEBUG_ERR("%s/optic_mpd_imod_set: %d", __func__,
					ret);
			return OPTIC_STATUS_INIT_FAIL;
		}
	}

	/* 🔴 999zzzzy — REMOVED: 7.5.1's optic_bosa_init DOES NOT ARM THE OPTICAL PREDRIVER, and
	   this call decided WHEN LIGHT CAN LEAVE THE MODULE. The deleted code was 4.5.0's, carrying
	   its own provenance in the comment ("GPONSW-1035 activate predriver via FCSI at the end of
	   init routine") — i.e. a vendor change that postdates or diverges from the 7.5.1 we clone.
	   ORACLE EVIDENCE (`./re_callees.py --ko mod_optic --callers optic_ll_fcsi_predriver_switch`,
	   the complete caller set, four entries and no others):
	       bosa_tx_disable          1x  [j TAIL]
	       optic_bosa_tx_disable    1x  [j TAIL]
	       optic_bosa_tx_enable     1x  [jal]
	       optic_state_set          1x  [jal]
	   `optic_bosa_init` is NOT among them. Its own oracle callee set contains
	   `optic_ll_fcsi_predriver_set` (the CONFIG verb) and `optic_ll_fcsi_init_bosa_2nd` — never
	   `_switch`. ⚠ The two names differ by one word and do opposite kinds of thing: `_set`
	   programs the predriver's parameters, `_switch` turns it ON.
	   ⭐ BOTH OF THE ORACLE'S ARMING PATHS ALREADY EXIST HERE, which is what makes the deletion
	   safe rather than a functional regression:
	     · `optic_bosa_tx_enable` -> drv_optic_bosa.c:574, a tail `return` of the same call;
	     · `optic_state_set` STATE_RUN arm -> added by 999zzzzn (r247), matching @0x…'s own
	       predriver arm.
	   ⇒ The laser is still armed, by the same two verbs stock uses, just no longer EARLIER than
	   stock arms it. The change can only move first light LATER, never earlier. */

#if (OPTIC_BOSA_IRQ == ACTIVE)
	/*@ enable interrupts — #FAITHFUL-PORT(473 bosa init rc) 999zzzzzzzzzzl7: 7.5.1 @0xf9ec
	   discards this rc (and has no literal for the ours-only print that stood here; our leaf
	   returns 0 for argument 1) and returns its rc slot, i.e. `ret` as the calls above left it. */
	(void) optic_ll_int_all_set ( OPTIC_ENABLE );
#else
	/* disable interrupts */
	ret = optic_ll_int_all_set ( OPTIC_DISABLE );
	if (ret != OPTIC_STATUS_OK) {
	 	OPTIC_DEBUG_ERR("optic_bosa_init/optic_ll_int_set: %d",
				ret);
		return ret;
	}
#endif
	return ret;
}

enum optic_errorcode optic_powerlevel_set ( const uint8_t powerlevel )
{
	enum optic_powerlevel pl;
	struct optic_control *p_ctrl = &(optic_ctrl[0]);

	pl = (enum optic_powerlevel) powerlevel;

	/*@ 🔴 #FAITHFUL-PORT(999zzzzzzzz6): STOCK CLEARS RSSI AUTOLEVEL HERE. WE LEFT IT ON.
	   The oracle writes `config.measurement.RSSI_autolevel := 0` — `sw $zero,0x67c($4)` — at
	   EXACTLY TWO addresses in the whole module, and both are power-level entry points:
	   `bosa_powerlevel_set+0x4` @0xfd90 and `optic_powerlevel_set+0x18` @0xfdbc (the latter in
	   the tail `j`'s DELAY SLOT, so it executes). Census method: a raw-byte scan over all 38,245
	   instructions, 100% of the AX bytes, agreeing site-for-site with llvm-objdump; 8 sites
	   touch +0x67c, exactly 2 are `sw $zero`. Positive control: `ctx_access` returns 4
	   ARG-PASSED for 0x1408 and 0 here, so the detector was live.
	   ⛔ ONCE A DEVICE IS OPEN THE CLEAR IS UNCONDITIONAL AND PRECEDES THE WORKER CALL, so even a
	   level the worker rejects with -4014 still leaves autolevel disabled. Keep that order.
	   (With NO device open 7.5.1 returns -1 before it — 999zzzzzzzzzzl91, below.)

	   WHAT THIS REPLACES: a GPONSW-998 block that saved the level into
	   `calibrate.auto_powerlevel` when autolevel was ON. **GPONSW-998 IS NOT IN 7.5.1**,
	   established from BEHAVIOUR rather than from a tag: the oracle's shadow field at +0x558 has
	   exactly two writers (`optic_bosa_powerlevel_set`, `optic_ctrl_reset`), neither entry point
	   contains ANY conditional, and its `optic_powerlevel_get` is 36 B / 9 instructions with ONE
	   branch (the NULL guard) where ours is 60 B with two. The three blocks are byte-identical
	   in the pristine 4.5.0 tree, trailing-space `powerlevel ;` typo included.
	   ⭐ AND THE FEATURE WAS UNREACHABLE ANYWAY, which is why deleting the producer is safe:
	   the shadow field's ONLY reader is inside `optic_powerlevel_get`, and NOTHING CALLS THAT
	   FUNCTION — 7.5.1's `mod_onu` imports `optic_powerlevel_set` and not `_get` (positive
	   control: 12+ other UND `optic_*`), ours matches, and zero `R_MIPS_26` target it in either
	   `mod_optic`. Its own comment said the value is "returned to PLOAM state machine during
	   powerlevel_get call"; that call never happens.
	   ⚠ LATENT, NOT ACTIVE, and said plainly: `RSSI_autolevel` defaults to "0" in stock's
	   `goi_defaults:144` and in our shipped copy, nothing in bring-up issues `mmcs`, so today
	   the oracle writes 0 over 0 and our branch never fires. This is a correctness fix; one
	   config edit springs it. What it then prevents: on an OLT Change_Power_Level, stock kills
	   the servo and we would leave it running, so the servo could override the OLT's commanded
	   TX level on the next tick and re-run `optic_mpd_ota_calibration`.
	   ⛔ `calibrate.auto_powerlevel` IS STILL DECLARED even though it is now dead: it sits at
	   +0x74c, before `calibrate.temperature_ext` at +0x75c. (The reason first written here —
	   that it guarded the load-bearing `goi_init` temperature_ext seed — expired when that seed
	   was removed, 999zzzzzzzzzzd8+d9, DEVIATIONS B14 closed.) Removing the 4 bytes is a
	   separate patch, to be decided on its own merits. */
	/*@ #FAITHFUL-PORT(473 powerlevel export gate) — 999zzzzzzzzzzl91, W606 §0xfda4: 7.5.1 first
	   loads optic_ctrl.p_dev_head and returns -1 when no /dev/optic handle is open (@0xfdac →
	   0xfdc4), BEFORE the clear below — so with no device open neither RSSI_autolevel nor the
	   power level changes. Ours had no gate. */
	if (p_ctrl->p_dev_head == NULL)
		return OPTIC_STATUS_ERR;

	p_ctrl->config.measurement.RSSI_autolevel = 0;

	return optic_bosa_powerlevel_set ( p_ctrl, pl );
}

enum optic_errorcode optic_powerlevel_get ( uint8_t *powerlevel )
{
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	enum optic_powerlevel pl;
	struct optic_control *p_ctrl = &(optic_ctrl[0]);

	/*@ #FAITHFUL-999zzzzd7 — THE GUARD WAS INVERTED.  It read `!= NULL', so every
	   legitimate caller got OPTIC_STATUS_INVAL and a NULL caller fell through to the
	   `*powerlevel' store below and dereferenced NULL.  The oracle @0xebf8 is
	   `beqz $4, 0xec14' -- it branches AWAY when the pointer IS null -- and its NULL
	   path returns `addiu $2,$zero,-0xfae' @0xec18 == -4014 == OPTIC_STATUS_INVAL, so
	   the error code was already right and only the condition was backwards.
	   ⚠ This symbol is EXPORT_SYMBOL'd (drv_optic_linux.c:2307).  Measured: mod_onu does
	   not import it today (0 hits), so nothing in-tree was crashing on it -- but it was
	   100% non-functional for every valid caller of an exported ABI entry point. */
	if (powerlevel == NULL)
		return OPTIC_STATUS_INVAL;

	ret = optic_bosa_powerlevel_get ( p_ctrl, &pl );
	*powerlevel = (uint8_t) pl;

	/*@ 🔴 #FAITHFUL-PORT(999zzzzzzzz6): THE AUTOLEVEL OVERRIDE IS DELETED — the oracle's
	   `optic_powerlevel_get` @0xebf8 is 36 B / 9 instructions with exactly ONE branch (its NULL
	   guard) and ONE field read. Ours was 60 B with two branches, the extra one being the
	   GPONSW-998 override that returned `calibrate.auto_powerlevel` instead of the real level.
	   ⇒ This is the CONSUMER of the producer removed at the two setters above, and it goes in
	   the SAME patch on purpose: a faithfulness fix that deletes a producer and leaves its
	   consumer reading a field nobody writes any more is the shape that cost four images when
	   the FCSI +300 uA injection was removed and `optic_mm_calibrate` kept computing from it.
	   ⚠ Nothing calls this function in either module, so the deletion is unobservable today —
	   that is a fact about reachability, not a reason to leave the divergence in. */


	return ret;
}

enum optic_errorcode optic_bosa_powerlevel_set ( struct optic_control *p_ctrl,
                                                 const enum optic_powerlevel
                                                 powerlevel )
{
	/*@ #FAITHFUL-999zzzzzzzzzze6 — THE WHOLE FUNCTION IS NOW THE ORACLE'S, BRANCH FOR BRANCH
	   (task #349, spec W260).  Oracle `optic_bosa_powerlevel_set' @0xfc74, 280 B, re-decoded
	   here instruction by instruction rather than taken from a spec:

	       fc78  sltiu $2, $5, 0x3        the argument, UNSIGNED < 3
	       fc90  beqz  $2, 0xfd68         out of range -> fd68 addiu $18,$zero,-0xfae = -4014
	       fca8  sw    $5, 0x558($16)     DELAY SLOT of the debug branch => UNCONDITIONAL store
	       fca4  beq   $3(=0x77c), 1, 0xfcc4
	       fcc4  jal   optic_debug_switch   with fcc8 addiu $5,$zero,0x1 in the DELAY SLOT
	       fccc  beqz  $2, 0xfcac         rc == 0 -> REJOIN; fcd0 move $18,$2 -> failure returned
	       fcac  lw    $3, 0x5fc($16)     config.mode
	       fcb4  bne   $3, 2, 0xfd6c      not BOSA -> return
	       fcb8  addiu $18, $zero, 0xfb1  DELAY SLOT: +4017, POSITIVE
	       fcc0  addu  $2, $16, $17       ctrl + powerlevel
	       fcdc  lbu   $4, 0x690($2)      tia_gain_selector[powerlevel], an 8-BIT load
	       fce4  jal   optic_ll_mpd_gain_tia_set     <-- OUTSIDE the mutex, see below
	       fce8  addiu $18, $zero, 0x1    DELAY SLOT: the MutexGet-failure return, +1
	       fce0  addiu $19, $16, 0x108    &access.dac_lock
	       fcec  jal   IFXOS_MutexGet
	       fcf4  bnez  $2, 0xfd70         failed -> return $18 = +1
	       fd00  jal   optic_mpd_tia_offset_set   (a1 = $17, the POWER LEVEL, fd04)
	       fd0c  jal   IFXOS_MutexRelease         released BEFORE the calibration
	       fd14  bnez  $18, 0xfd70        tia_offset_set rc propagated
	       fd1c  jal   optic_mpd_ota_calibration
	       fd24  bnez  $2, 0xfd6c         ANY non-zero aborts (fd28 move $18,$2)
	       fd30  jal   optic_mpd_biasmod_update (a1 = 0 = OPTIC_BIAS, fd34)
	       fd38  bnez  $2, 0xfd6c         ANY non-zero aborts
	       fd44  jal   optic_mpd_biasmod_update (a1 = 1 = OPTIC_MOD, fd48)
	       fd4c  bnez  $2, 0xfd6c         ANY non-zero aborts
	       fd54  addiu $4, $zero, 0x2     timer id 2
	       fd58  jal   optic_timer_start
	       fd5c  addiu $5, $zero, 0x3e8   DELAY SLOT: 1000 ms
	       fd70  move  $2, $18            the single return point

	   FIVE DIVERGENCES CLOSED HERE.  All five were filed and LEFT by W256 §2 (rows 8/10/11/12)
	   and W66 §10 residual 1; the user's ruling is that a divergence is not a resting place.

	   1. THE MODE GATE.  The oracle gates EVERYTHING from the gain_tia load onwards on
	      `config.mode == OPTIC_BOSA' (== 2, `ctrl+0x5fc'; ours 0x800 by ./struct_offset.py) and
	      otherwise returns the POSITIVE literal +4017 = OPTIC_STATUS_IGNORE.  Ours had no mode
	      test at all until 999zzzzzzzzzze2, which gated only the timer arm.  ⚠ THE GATE IS NOT
	      COSMETIC: in OMU / BOSA_2 mode stock programs no TIA gain, takes no dac_lock, runs no
	      OTA calibration and updates neither current — it records the level and leaves.
	   2. THE STORE IS UNCONDITIONAL.  There is no `changed?' compare anywhere in the 280-byte
	      span; ours wrapped the whole body in `if (cal->powerlevel != powerlevel)', so a repeat
	      SET of the SAME level — which is exactly what an OLT Change_Power_Level re-issue is —
	      did nothing where stock redoes the gain, the calibration and both currents.  The one
	      caller that DOES want the equality guard already has its own
	      (`optic_bosa_powerlevel_hysteresis', drv_optic_common.c, oracle anon@0xfdc8 @0xfdf8).
	   3. THE DEBUG ARM REJOINS.  `beqz $2, 0xfcac' — on SUCCESS the oracle continues into the
	      mode gate and the rest of the function.  Ours returned OPTIC_STATUS_OK there.
	   4. THE NARROW PRIMITIVE, AND IT IS OUTSIDE THE LOCK.  The oracle's callee set is
	      {debug_switch, ll_mpd_gain_tia_set, MutexGet, mpd_tia_offset_set, MutexRelease,
	      ota_calibration, biasmod_update x2, timer_start} — measured with
	      `./re_callees.py --ko port_scoping/oracle_751/ko/mod_optic.ko optic_bosa_powerlevel_set'.
	      Ours called `optic_powerlevel2gainbank', `optic_fcsi_predriver_update' and
	      `optic_mpd_gainctrl_set' and NOT `optic_ll_mpd_gain_tia_set' — the identical three-way
	      divergence W66 §3 rows 2/3/4 already adjudicated and fixed in `optic_debug_switch'
	      (999zzzzzz6).  `optic_mpd_gainctrl_set' additionally zeroes PMA gain_ctrl [4:3] via
	      bfd_calibration; `optic_fcsi_predriver_update' writes eight FCSI predriver registers.
	      The oracle writes gain_ctrl [2:0] and nothing else here.  ⚠ AND THE ORDER DIFFERS FROM
	      `optic_debug_switch': there the gain write is INSIDE the mutex (@0xfc18, after
	      MutexGet @0xfc04); here it is BEFORE MutexGet (@0xfce4 vs @0xfcec).  Reproduced as
	      measured — do not "harmonise" the two.
	   5. THE LADDER.  The oracle's three `bnez' abort on ANY non-zero, positive included; our
	      `== OK' / `>= OK' pair let a POSITIVE from biasmod_update(OPTIC_BIAS) — e.g.
	      OPTIC_STATUS_MPD_UPDATE_THRES_NOT_REACHED, which is +4305 — fall through into
	      biasmod_update(OPTIC_MOD).

	   ⚠ TWO POSITIVE RETURNS ARE INTENTIONAL AND ARE THE ORACLE'S OWN.  +4017 and +1 reach
	     userland verbatim (`drv_optic_devio.c': `p_exchange->error = table[nr].p_entry1(...)',
	     with the read-back copy unconditional) and are discarded by all three mod_onu callers
	     of `optic_powerlevel_set' (drv_onu_ploam.c:397/899/1548, none assigns the result).
	     `./ret_set.py --ours <ko> --fn optic_bosa_powerlevel_set --diff' listed `const:1' and
	     `const:4017' as ORACLE-ONLY before this patch.  ⛔ Do NOT "tidy" either into a negative:
	     the enum already carries 4004/4005/4011/4012/4017 as positive sentinels and
	     drv_optic_mm.c already returns OPTIC_STATUS_IGNORE.
	   ⚠ The bound is the oracle's UNSIGNED `sltiu $5,0x3', hoisted ABOVE the store exactly as
	     @0xfc78/@0xfc90 places it; the switch it replaces reached its `default' only after the
	     three good cases, which is the same outcome by a different route.  Its -4014 (999zzzza0)
	     is unchanged, and so is the lesson that came with it: `ret_set --diff --strong' had
	     classified that row **WEAK** and it was a real defect anyway — WEAK orders the queue and
	     exonerates nothing (TOOLS.md ret_set, `optic_gpio_init' is the other of the two).
	   ⚠ Indexing `tia_gain_selector' by the POWER LEVEL is deliberate and is the oracle's own
	     `lbu 0x690($2)'; `optic_bosa_init' does the same three hundred lines up.  ⛔ Do NOT route
	     it through `optic_powerlevel2gainbank': our array is [OPTIC_GAINBANK_MAX] = 4 and the
	     oracle's is [3], the index is provably in [0,2] because of the bound above, and the two
	     dimensions both being "3-ish" is the trap that kept this row open.
	   ⚠ THE RELEASE MUST PRECEDE optic_mpd_ota_calibration (@0xfd0c before @0xfd1c).  The callee
	     takes the SAME count-1 semaphore through optic_ll_set_calibration_mode, and
	     IFXOS_MutexGet is down() — an uninterruptible sleep — so holding it here self-deadlocks.
	   ⬜ NOT CHANGED: the timer arm itself (999zzzzzzzzzze2, gate 2ex) — id 2, 1000 ms, one-shot,
	     on the success path.  It is now reached only through the oracle's own mode gate instead
	     of a locally duplicated `config.mode == OPTIC_BOSA' test, so its ARM CONDITION is
	     unchanged in BOSA mode and the deferral to process context (FINISH_PLAN §0 row 7) is
	     untouched. */

	enum optic_errorcode ret;
	struct optic_calibrate *cal = &(p_ctrl->calibrate);
	struct optic_config_monitor *monitor = &(p_ctrl->config.monitor);

	if ((unsigned int) powerlevel >= (unsigned int) OPTIC_POWERLEVEL_MAX)
		return OPTIC_STATUS_INVAL;	/*@ -4014, oracle @0xfd68 */

	/*@ oracle @0xfca8, the delay slot of the debug branch: BOTH paths store */
	cal->powerlevel = powerlevel;

	if (p_ctrl->config.debug_mode == true) {
		ret = optic_debug_switch ( p_ctrl, 1 );
		if (ret != OPTIC_STATUS_OK)
			return ret;		/*@ VERBATIM, oracle @0xfcd0 */
		/*@ success REJOINS below, oracle @0xfccc */
	}

	if (p_ctrl->config.mode != OPTIC_BOSA)
		return OPTIC_STATUS_IGNORE;	/*@ +4017, oracle @0xfcb8 */

	/*@ the NARROW primitive — PMA gain_ctrl [2:0] only, and OUTSIDE the lock (oracle @0xfce4) */
	optic_ll_mpd_gain_tia_set ( monitor->tia_gain_selector[powerlevel] );

	if (IFXOS_MutexGet(&p_ctrl->access.dac_lock) != IFX_SUCCESS)
		return OPTIC_STATUS_WRN;	/*@ +1, oracle @0xfce8 */

	ret = optic_mpd_tia_offset_set ( p_ctrl,
					 (enum optic_gainbank) powerlevel );

	/*@ ⛔⛔ BEFORE the calibration — see the deadlock note above (oracle @0xfd0c). */
	IFXOS_MutexRelease(&p_ctrl->access.dac_lock);
	if (ret != OPTIC_STATUS_OK)
		return ret;

	ret = optic_mpd_ota_calibration ( p_ctrl );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	ret = optic_mpd_biasmod_update ( p_ctrl, OPTIC_BIAS );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	ret = optic_mpd_biasmod_update ( p_ctrl, OPTIC_MOD );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	optic_timer_start ( OPTIC_TIMER_ID_OTA_RECAL, 1000 );

	return ret;
}
/**
	Read the power level
*/
enum optic_errorcode optic_bosa_powerlevel_get ( struct optic_control *p_ctrl,
                                                 enum optic_powerlevel
                                                 *powerlevel )
{
	if (powerlevel != NULL)
		*powerlevel = p_ctrl->calibrate.powerlevel;

	return OPTIC_STATUS_OK;
}


/* ------------------------------------------------------------------------- */

/*@ #FAITHFUL-PORT 7.5.1 bosa_tx_power_get @0xf4e4 (24 B) — #192, patch 940.
   The ONLY caller of optic_calc_mpd_tx_power in the whole oracle, which is why porting
   it here is what makes that function (landed in patch 930) reachable at all.

   Oracle body, all five instructions:
       lw $4, 0x1460($4)   ; a0 = p_dev->p_ctrl
       sb $zero, 0x0($5)   ; \
       sb $zero, 0x1($5)   ;  | zero the 4-byte output first
       sb $zero, 0x2($5)   ;  |
       j  optic_calc_mpd_tx_power    ; TAIL CALL, a0=ctrl a1=p_out
       sb $zero, 0x3($5)   ; /  delay slot => UNCONDITIONAL, so all four bytes are zeroed
   ⚠ FOUR `sb` RATHER THAN ONE `sw` IS A CODEGEN DETAIL, NOT A SEMANTIC ONE. The oracle's
     own optic_calc_mpd_tx_power stores its result with an aligned `sw $2,0x0($17)`, so the
     pointer IS 4-aligned in practice; GCC simply could not prove it here. Writing
     `*power = 0` is equivalent and is what the C says.
   ⭐ The pre-zero is not redundant: optic_calc_mpd_tx_power returns early WITHOUT touching
     *power on each of its four error paths, so without this the caller would read stack
     garbage on any arithmetic error. */
enum optic_errorcode bosa_tx_power_get ( struct optic_device *p_dev,
					 uint32_t *power )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;

	*power = 0;

	return optic_calc_mpd_tx_power ( p_ctrl, power );
}

/*@ #FAITHFUL-PORT 7.5.1 bosa_tx_fault_pin_output @0xf33c (112 B) — #192, patch 940.
   Claim TX_FAULT as an output and drive it LOW.

   Oracle sequence:
       ctrl = p_dev->p_ctrl                       ; lw 0x1460($4)
       ret = 0                                    ; move $16,$zero -- DELAY SLOT of the
                                                  ;   beq, so it is UNCONDITIONAL
       if (ctrl->tx_fault_pin == 0xFF) goto out   ; lbu +0x778, beq against 0xFF
       optic_gpio_free ( pin )                    ; return ignored
       ret = optic_gpio_init ( pin, 0, NULL, "tx_fault" )
       if (ret != 0) goto out                     ; bnez $2, with `move $16,$2` in the
                                                  ;   delay slot => ret takes the init
                                                  ;   result on BOTH paths
       optic_gpio_set ( pin, 0 )                  ; return ignored
   out: return ret
   ⚠ `optic_gpio_init(pin, as_output = 0, ...)` IN A FUNCTION CALLED `_output` IS NOT A
     TRANSCRIPTION SLIP — the oracle really passes `move $5,$zero` @0xf370. The direction
     is set by the optic_gpio_set that follows: per patch 920, optic_gpio_set(pin, 0)
     takes the else-arm and calls gpio_direction_output(pin, 0), i.e. it ACTIVELY DRIVES
     THE PIN LOW (open-drain emulation, where dir==1 would release it to high-Z).
   ⚠ arg 3 is NULL here where optic_pin_cfg_set passes &ctrl->tx_disable_irq: this call
     site does not want an IRQ.
   ⭐ The label string is "tx_fault", resolved BY SYMBOL INDEX (sym#181 -> .rodata.str1.4
     + 0x2024) rather than by eye, because $LC names repeat once per translation unit.
     The same symbol backs the label in bosa_tx_fault_pin_input below.
   ⬜ NOT BENCH-OBSERVABLE: tx_fault_pin is 0xFF until optic_pin_cfg_set (CLI verb
     `opticpcs`; ⚠ an older note called it unported: optic_pin_cfg_set IS ported and IS live
     at event_function_table slot 3.  It is still not called by our BRING-UP) runs, so this early-returns
     and touches no GPIO. That is the same situation as onu_los_pin_value being -1. */
enum optic_errorcode bosa_tx_fault_pin_output ( struct optic_device *p_dev )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	enum optic_errorcode ret = OPTIC_STATUS_OK;

	if (p_ctrl->tx_fault_pin == OPTIC_PIN_UNUSED)
		return ret;

	optic_gpio_free ( p_ctrl->tx_fault_pin );

	ret = optic_gpio_init ( p_ctrl->tx_fault_pin, 0, NULL, "tx_fault" );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	optic_gpio_set ( p_ctrl->tx_fault_pin, 0 );

	return ret;
}

/*@ #FAITHFUL-PORT 7.5.1 bosa_tx_fault_pin_input @0xf3ac (76 B) — #192, patch 940.
   Release TX_FAULT to high-Z by re-claiming it as an input.

   Oracle sequence:
       if (ctrl->tx_fault_pin == 0xFF) goto out
       optic_gpio_free ( pin )
       optic_gpio_set_input ( pin, "tx_fault" )
   out: return 0
   🔴 IT RETURNS 0 UNCONDITIONALLY — `move $2,$zero` @0xf3ec sits on the single merged
      exit path, so optic_gpio_set_input's return is DISCARDED. That is an ASYMMETRY with
      _output above, which does propagate optic_gpio_init's error, and it is deliberate in
      the oracle rather than an accident of one path: the two functions were compiled from
      visibly different source. Do not "make them consistent". */
enum optic_errorcode bosa_tx_fault_pin_input ( struct optic_device *p_dev )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;

	if (p_ctrl->tx_fault_pin == OPTIC_PIN_UNUSED)
		return OPTIC_STATUS_OK;

	optic_gpio_free ( p_ctrl->tx_fault_pin );
	(void) optic_gpio_set_input ( p_ctrl->tx_fault_pin, "tx_fault" );

	return OPTIC_STATUS_OK;
}

/*@ #FAITHFUL-PORT 7.5.1 bosa_tx_fault_pin_free @0xebf0 (8 B) — #192, patch 940.
   🔴 THE WHOLE ORACLE BODY IS `jr $ra ; move $2,$zero`. It does not read p_dev, does not
      call optic_gpio_free, and has no callees at all (re_callees: empty set). The verb
      exists in the ABI and does nothing.
   ⇒ An empty body IS the faithful port. Adding the optic_gpio_free the name implies would
     be an invention, and it would free a pin the _input path may still be using. */
enum optic_errorcode bosa_tx_fault_pin_free ( struct optic_device *p_dev )
{
	(void) p_dev;

	return OPTIC_STATUS_OK;
}

const struct optic_entry bosa_function_table[OPTIC_BOSA_MAX] =
{
/*  0 */  TE1in  (FIO_BOSA_RX_CFG_SET,          sizeof(struct optic_bosa_rx_config),
						bosa_rx_cfg_set),
/*  1 */  TE1out (FIO_BOSA_RX_CFG_GET,          sizeof(struct optic_bosa_rx_config),
						bosa_rx_cfg_get),
/*  2 */  TE1in  (FIO_BOSA_TX_CFG_SET,          sizeof(struct optic_bosa_tx_config),
						bosa_tx_cfg_set),
/*  3 */  TE1out (FIO_BOSA_TX_CFG_GET,          sizeof(struct optic_bosa_tx_config),
                  				bosa_tx_cfg_get),
/*  4 */  TE0    (FIO_BOSA_RX_ENABLE,           bosa_rx_enable),
/*  5 */  TE0    (FIO_BOSA_RX_DISABLE,          bosa_rx_disable),
/*  6 */  TE0    (FIO_BOSA_TX_ENABLE,           bosa_tx_enable),
/*  7 */  TE0    (FIO_BOSA_TX_DISABLE,          bosa_tx_disable),
/*  8 */  TE1in  (FIO_BOSA_POWERLEVEL_SET,      sizeof(struct optic_bosa_powerlevel),
						bosa_powerlevel_set),
/*  9 */  TE1out (FIO_BOSA_POWERLEVEL_GET,      sizeof(struct optic_bosa_powerlevel),
						bosa_powerlevel_get),
/* 10 */  TE1in  (FIO_BOSA_LOOPMODE_SET,        sizeof(struct optic_bosa_loopmode),
                                                bosa_loopmode_set),
/* 11 */  TE1out (FIO_BOSA_LOOPMODE_GET,        sizeof(struct optic_bosa_loopmode),
                                                bosa_loopmode_get),
/* 12 */  TE1out (FIO_BOSA_RX_STATUS_GET,       sizeof(struct optic_bosa_rx_status),
						bosa_rx_status_get),
/* 13 */  TE1out (FIO_BOSA_TX_STATUS_GET,       sizeof(struct optic_bosa_tx_status),
						bosa_tx_status_get),
/* 14 */  TE1out (FIO_BOSA_ALARM_STATUS_GET,    sizeof(struct optic_bosa_alarm),
						bosa_alarm_status_get),
/* 15 */  TE0    (FIO_BOSA_ALARM_STATUS_CLEAR,  bosa_alarm_status_clear),
/* 16 */  TE1out (FIO_BOSA_INT_COEFF_GET,       sizeof(struct optic_int_coeff),
						bosa_int_coeff_get),
/* 17 */  TE1out (FIO_BOSA_STABLE_GET,          sizeof(struct optic_stable),
						bosa_stable_get),
/* 18 */  TE1out (FIO_BOSA_TX_POWER_GET,        sizeof(uint32_t),
						bosa_tx_power_get),
/* 19 */  TE0    (FIO_BOSA_TX_FAULT_PIN_OUTPUT, bosa_tx_fault_pin_output),
/* 20 */  TE0    (FIO_BOSA_TX_FAULT_PIN_INPUT,  bosa_tx_fault_pin_input),
/* 21 */  TE0    (FIO_BOSA_TX_FAULT_PIN_FREE,   bosa_tx_fault_pin_free),


};

/*! @} */

/*! @} */
