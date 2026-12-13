/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/

/** \file
   Device Driver, Calibration Interface - Implementation
*/

/** \addtogroup MAPI_REFERENCE_GOI_INTERNAL Optical Interface API Reference - Internal
   @{
*/

/** \defgroup OPTIC_CAL_INTERNAL Calibration and Debug Interface - Internal
   @{
*/


#include "drv_optic_api.h"
#include "drv_optic_common.h"
#if (OPTIC_OCAL_SUPPORT == ACTIVE)
#include "drv_optic_cal_interface.h"

#include "drv_optic_calc.h"
#include "drv_optic_fcsi.h"
#include "drv_optic_dcdc_apd.h"
#include "drv_optic_dcdc_core.h"
#include "drv_optic_dcdc_ddr.h"
#include "drv_optic_mpd.h"
#include "drv_optic_ll_mpd.h"
#include "drv_optic_ll_fcsi.h"
#include "drv_optic_ll_status.h"
#include "drv_optic_ll_tx.h"
#include "drv_optic_ll_rx.h"
#include "drv_optic_ll_mm.h"
#include "drv_optic_ll_dcdc_apd.h"
#include "drv_optic_ll_dcdc_core.h"
#include "drv_optic_ll_dcdc_ddr.h"
#include "ifxos_memory_alloc.h"

/**
	Activates debug mode. Now special debug setting is used instead of
	powerlevel depending configuration
*/
/*@*
	Enter or leave calibration DEBUG mode.

	#FAITHFUL-PORT 7.5.1 `optic_debug_switch` @0xfaa8 (460 B).  Decode:
	`port_scoping/OPTIC_DEBUG_SWITCH_ORACLE_SPEC_2026-08-12.md`; ours-side disposition,
	field map and the locking analysis: `port_scoping/a4_specs/W66_DEBUG_SWITCH_RESTRUCTURE_OURS.md`.

	⭐ THIS IS A BODY MOVE, NOT NEW BEHAVIOUR.  In 7.5.1 `cal_debug_enable`/`cal_debug_disable`
	are 36 B / 32 B THIN WRAPPERS whose only callee is this function; ours carried the whole
	body inline at 372 B / 204 B.  The two cal ioctl handlers keep their table rows and now
	delegate, exactly as stock does.

	⛔⛔ THE RELEASE MUST PRECEDE THE TAIL CALL.  On the DISABLE path this function ends by
	calling `optic_mpd_ota_calibration`, whose first act (via `optic_ll_set_calibration_mode`,
	drv_optic_ll_mpd.c:3330) is `IFXOS_MutexGet(&p_ctrl->access.dac_lock)` -- THE SAME count-1
	semaphore held here.  `IFXOS_MutexGet` is `down()`, an UNINTERRUPTIBLE sleep, so calling it
	while still holding the lock is a self-deadlock that no signal can break and that also
	wedges the measure thread and every other cal ioctl.  The oracle releases at 0xfc2c and only
	then tail-calls at 0xfc4c; its `optic_bosa_powerlevel_set` drops its own lock immediately
	before the same call for the same reason.  ⇒ Reproducing the oracle's ORDER is what keeps
	this safe.  "Tidying" the release to the end of the function is the bug.

	⚠ SEVEN DIVERGENCES FROM OUR OLD INLINE CODE, each adjudicated in W66 §3:
	1. THE `== 0` SEED GUARDS ARE GONE.  The oracle copies the four dcal/dref shadows
	   UNCONDITIONALLY (lh+sh pairs @0xfb08-0xfb1c, no test).  Seed-if-zero was a 4.5.0
	   divergence that could silently keep a stale shadow.
	2. `optic_mpd_gainctrl_set` IS GONE FROM THE ENABLE PATH.  The oracle's ENABLE callee set
	   is {MutexGet, mpd_tia_offset_set, MutexRelease} only -- ours was an extra PMA write, and
	   its error path leaked the mutex.
	3. ON DISABLE IT IS REPLACED BY THE NARROW PRIMITIVE `optic_ll_mpd_gain_tia_set(value)`
	   (oracle @0xfc18, a0 = lbu 0x690($2)).  `optic_mpd_gainctrl_set` additionally zeroes PMA
	   gain_ctrl bits [4:3] via bfd_calibration_set(0); the oracle writes bits [2:0] only.
	4. `optic_fcsi_predriver_update` IS GONE.  It wrote eight FCSI predriver registers the
	   oracle never touches here.
	5. THE rc TESTS ON `optic_mpd_tia_offset_set` ARE GONE: the oracle's `$2` is immediately
	   clobbered by the following `jal IFXOS_MutexRelease`, so the value is discarded -- and our
	   `return ret` on that path LEAKED `dac_lock`.
	6. THE MutexGet FAILURE PATH RETURNS OPTIC_STATUS_OK, matching the oracle's `move $2,$zero`
	   exit.  On the DISABLE side ours previously returned an UNINITIALISED `ret`.
	7. ALL 19 SHADOW PAIRS ARE NOW HANDLED IN BOTH DIRECTIONS.  Ours seeded 12 of 19 and cleared
	   11 of 19, with the two sets DIFFERENT: eight shadows were never cleared and seven never
	   seeded, and three of the never-seeded had ten consumers between them.  A comment in this
	   file claimed that asymmetry was "the oracle's"; the spec's own field census refutes it.

	🔴 ONE CLEAR IS 0xFF, NOT 0.  `debug->tia_gain_selector` is cleared to 0xFF (oracle
	`addiu $2,$zero,-0x1` @0xfbb0 + `sb $2,0x714($4)` @0xfbbc) -- the ONLY non-zero clear in the
	whole 20-field block.  With 0 it would read as a VALID TIA gain selector 0 and
	`optic_mpd_gainctrl_set`'s debug fork would program gain 0 into PMA gain_ctrl [2:0].

	#FAITHFUL-999zzzzzzzzzzg7 (#326, W289/W300): this block used to say "KEPT AS A DELIBERATE
	DEVIATION: optic_powerlevel2gainbank's bounds check ... W66 §3.1 recommends keeping it" --
	CONTRADICTED by 999zzzzzzzzzze9 twenty lines below, which REMOVED that call from this
	function because the oracle never makes it (callee set measured 2026-09-08) and carried no
	DEVIATIONS row. There is no deviation here any more: the per-bank arrays are indexed by the
	power level itself, as the oracle does, and optic_powerlevel2gainbank is the identity over
	0..2 (W260 §2 row 7), so the mixed `[gainbank_active]` / `[powerlevel]` spellings select
	the same slot.

	\param p_ctrl Pointer to the optic control structure
	\param mode   true = enter debug mode, false = leave it
	\return OPTIC_STATUS_OK, or a propagated error
*/
enum optic_errorcode optic_debug_switch ( struct optic_control *p_ctrl,
                                          const uint32_t mode )
{
	/*@ #FAITHFUL-PORT(473 debug_switch_mode_751) — 999zzzzzzzzzzl98, W600: 7.5.1 compares the
	   argument with 1 (`bne $5,$2`, $2 = 1, @0xfac8); only 1 enters the ENABLE arm, any other
	   value the DISABLE arm. Ours took a bool, so every non-zero value enabled. */
	const bool enable = (mode == 1);
	enum optic_powerlevel powerlevel = p_ctrl->calibrate.powerlevel;
	struct optic_config_debug *debug = &(p_ctrl->config.debug);
	struct optic_config_monitor *monitor = &(p_ctrl->config.monitor);
	struct optic_calibrate *cal = &(p_ctrl->calibrate);
	/*@ #FAITHFUL-999zzzzzzzzzze9 -- THE ORACLE INDEXES EVERY PER-BANK ARRAY HERE BY THE POWER LEVEL
	   ITSELF and never calls optic_powerlevel2gainbank from this function: its callee set is
	   {IFXOS_MutexGet x2, IFXOS_MutexRelease x2, optic_mpd_tia_offset_set x2,
	   optic_ll_mpd_gain_tia_set, optic_mpd_ota_calibration} (re_callees on the oracle, 2026-09-08),
	   and W260 §2 row 7 measured optic_powerlevel2gainbank to be the identity over 0..2
	   (drv_optic_calc.c:483). Our extra call added an ours-only range check with an early error
	   return the oracle does not have -- gate 2fb's negative control on this function surfaced it. */
	const enum optic_gainbank gainbank_active = (enum optic_gainbank) powerlevel;

	/*@ the oracle stores the argument (1) in the ENABLE arm (@0xfad4) and 0 in the DISABLE arm
	   (@0xfbb4) — i.e. the arm's own value */
	p_ctrl->config.debug_mode = enable;

	if (enable) {
		/* ---- ENABLE: seed all 19 shadows, unconditionally ---------------- */
		debug->tia_gain_selector = monitor->tia_gain_selector[gainbank_active];
		debug->cal_current       = (uint8_t) monitor->cal_current[gainbank_active];
		debug->scalefactor_mod   = monitor->scalefactor_mod[powerlevel];
		/*@ #FAITHFUL-999zzzzzzzzzzi2 (W381 item 4): THESE FOUR ARE 16-BIT IN 7.5.1 (ctrl+0x718/0x71a/0x71c/0x71e). The copies
		   are `lh' + `sh' pairs @0xfb08-0xfb24 from int16 arrays (lh 0x6be/0x6c4/0x6ca/0x6d0 +2pl), and
		   every reader of the shadows module-wide is `lh' (@0x32e4, 0x3310, 0x333c, 0x3368, 0x55dc,
		   0x55e8, 0xb544-0xb568). Ours are int32 on both sides of the copy, so the cast makes the stored
		   value the one stock's `lh' would read. In-range values are unchanged. The struct width is NOT
		   changed here: that would move every later optic_control member. Every other store in this
		   function already matches the oracle value for value (W381 item 4: the halfword at 0x780 is
		   GCC merging tia_gain_selector and cal_current, bytes 0x780/0x781 = oracle 0x714/0x715). */
		debug->dcal_ref_p0       = (int16_t) monitor->dcal_ref_p0[powerlevel];
		debug->dcal_ref_p1       = (int16_t) monitor->dcal_ref_p1[powerlevel];
		debug->dref_p0           = (int16_t) monitor->dref_p0[powerlevel];
		debug->dref_p1           = (int16_t) monitor->dref_p1[powerlevel];
		debug->mpd_xt            = monitor->mpd_xt[powerlevel];

		if (IFXOS_MutexGet(&p_ctrl->access.dac_lock) != IFX_SUCCESS)
			return OPTIC_STATUS_OK;

		/* GPONSW-818 */
		cal->dbg_dac_offset_tia_c      = cal->dac_offset_tia_c[gainbank_active];
		cal->dbg_dac_offset_tia_f      = cal->dac_offset_tia_f[gainbank_active];
		cal->dbg_dac_offset_delta_p0_c = cal->dac_offset_delta_p0_c[gainbank_active];
		cal->dbg_dac_offset_delta_p0_f = cal->dac_offset_delta_p0_f[gainbank_active];
		cal->dbg_dac_offset_delta_p1_c = cal->dac_offset_delta_p1_c[gainbank_active];
		cal->dbg_dac_offset_delta_p1_f = cal->dac_offset_delta_p1_f[gainbank_active];
		p_ctrl->dbg_coarse_fine_ratio_mpd =
					p_ctrl->coarse_fine_ratio_mpd[powerlevel];
		cal->dbg_ratio_p0              = cal->ratio_p0[powerlevel];
		cal->dbg_ratio_p1              = cal->ratio_p1[powerlevel];
		cal->dbg_gain_correct_p0       = cal->gain_correct_p0[powerlevel];
		cal->dbg_gain_correct_p1       = cal->gain_correct_p1[powerlevel];
		/* GPONSW-818 end */

		(void) optic_mpd_tia_offset_set ( p_ctrl, gainbank_active );

		IFXOS_MutexRelease(&p_ctrl->access.dac_lock);

		return OPTIC_STATUS_OK;
	}

	/* ---- DISABLE: clear all 19, and ONE of them is 0xFF ---------------------- */
	debug->tia_gain_selector       = 0xFF;	/* 0x714 — NOT 0, see the note above */
	debug->cal_current             = 0;	/* 0x715 */
	debug->scalefactor_mod         = 0;	/* 0x716 */
	debug->dcal_ref_p0             = 0;	/* 0x718 */
	debug->dcal_ref_p1             = 0;	/* 0x71a */
	debug->dref_p0                 = 0;	/* 0x71c */
	debug->dref_p1                 = 0;	/* 0x71e */
	debug->mpd_xt                  = 0;	/* 0x720 */

	cal->dbg_dac_offset_tia_c      = 0;	/* 0x532 */
	cal->dbg_dac_offset_tia_f      = 0;	/* 0x534 */
	cal->dbg_dac_offset_delta_p0_c = 0;	/* 0x536 */
	cal->dbg_dac_offset_delta_p0_f = 0;	/* 0x538 */
	cal->dbg_dac_offset_delta_p1_c = 0;	/* 0x53a */
	cal->dbg_dac_offset_delta_p1_f = 0;	/* 0x53c */
	p_ctrl->dbg_coarse_fine_ratio_mpd = 0;	/* 0x53e */
	cal->dbg_ratio_p0              = 0;	/* 0x540 */
	cal->dbg_ratio_p1              = 0;	/* 0x542 */
	cal->dbg_gain_correct_p0       = 0;	/* 0x544 */
	cal->dbg_gain_correct_p1       = 0;	/* 0x546 */

	if (IFXOS_MutexGet(&p_ctrl->access.dac_lock) != IFX_SUCCESS)
		return OPTIC_STATUS_OK;

	/*@ the NARROW primitive — PMA gain_ctrl [2:0] only (oracle @0xfc18) */
	optic_ll_mpd_gain_tia_set ( monitor->tia_gain_selector[gainbank_active] );

	(void) optic_mpd_tia_offset_set ( p_ctrl, gainbank_active );

	/* ⛔⛔ BEFORE the tail call — see the deadlock note above. */
	IFXOS_MutexRelease(&p_ctrl->access.dac_lock);

	return optic_mpd_ota_calibration ( p_ctrl );
}

enum optic_errorcode cal_debug_enable ( struct optic_device *p_dev )
{
	/*@ #FAITHFUL-PORT(473 cal debug gate) — 999zzzzzzzzzzl91, W606 §0x10b84: the oracle's 36 B
	   test debug_mode first (`lw 0x77c` / `beq $3,1` @0x10b90 → return 0). A second enable is a
	   no-op; ours re-ran the enable arm and re-seeded all 19 debug shadows, discarding what the
	   cal_dbg_* setters had written. (The note here used to call this a plain wrapper.) */
	if (((struct optic_control *) p_dev->p_ctrl)->config.debug_mode == true)
		return OPTIC_STATUS_OK;

	return optic_debug_switch ( p_dev->p_ctrl, true );
}

/**
	Deactivates debug mode. In normal mode power level depending
	configuration is used.
*/
enum optic_errorcode cal_debug_disable ( struct optic_device *p_dev )
{
	/*@ #FAITHFUL-PORT(473 cal debug gate) — 999zzzzzzzzzzl91, W606 §0x10ba8: `lw 0x77c` / `beqz`
	   @0x10bb0 → return 0 — with debug mode OFF 7.5.1 does nothing. Ours ran the disable arm
	   unconditionally: PMA TIA gain + MPD DAC writes and a full optic_mpd_ota_calibration (whose
	   optic_ll_mpd_* sweeps busy-wait), returning its code. */
	if (((struct optic_control *) p_dev->p_ctrl)->config.debug_mode == false)
		return OPTIC_STATUS_OK;

	return optic_debug_switch ( p_dev->p_ctrl, false );
}

/**
	Re-activates background measurement cycle
*/
enum optic_errorcode cal_mm_enable ( struct optic_device *p_dev )
{
#if (OPTIC_MM_MEASUREMENT_LOOP == ACTIVE)
	optic_timer_start ( OPTIC_TIMER_ID_MEASURE, 
		((struct optic_control *)p_dev->p_ctrl)->mm_interval);
	return OPTIC_STATUS_OK;
#else
	return OPTIC_STATUS_ERR;
#endif
}

/**
	Deactivates background measurement cycle
*/
enum optic_errorcode cal_mm_disable ( struct optic_device *p_dev )
{
	(void) p_dev;

	optic_timer_stop (OPTIC_TIMER_ID_MEASURE);
	return OPTIC_STATUS_OK;
}

/**
	Reads back, if debug mode was activated (true) or not (false).
*/
enum optic_errorcode cal_debug_status_get ( struct optic_device *p_dev,
					    struct optic_debug_status *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	param->debug_enable = p_ctrl->config.debug_mode;

	return OPTIC_STATUS_OK;
}

/**
	Reads back the laser age / system timestamp in seconds
*/
enum optic_errorcode cal_laser_age_get ( struct optic_device *p_dev,
				         struct optic_timestamp *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	memset ( param, 0, sizeof(struct optic_timestamp) );

	param->seconds = p_ctrl->calibrate.timestamp;

	return OPTIC_STATUS_OK;
}

/**
	Sets the Ibias/Imod tupel + timestamp for a specified corrected
	external temperature and the specified power level.

	Note: Ibias and Imod values are shiftet by OPTIC_FLOAT2INTSHIFT_CURRENT
	      and OPTIC_FLOAT2INTSHIFT_CURRENT to use integer format.
*/
enum optic_errorcode cal_ibiasimod_table_set ( struct optic_device *p_dev,
					       const struct optic_ibiasimod_set
					       *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	uint16_t temp;
	struct optic_table_temperature_corr *tab;
	struct optic_config_range *range = &(p_ctrl->config.range);
	uint8_t t = OPTIC_TABLETYPE_IBIASIMOD -
		    OPTIC_TABLETYPE_TEMP_CORR_MIN;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	if (param->powerlevel >= OPTIC_POWERLEVEL_MAX)
		return OPTIC_STATUS_POOR;

	if (p_ctrl->state.config_read[OPTIC_CONFIGTYPE_RANGE] == false)
	    	return OPTIC_STATUS_ERR;

	if ((param->temperature < range->tabletemp_extcorr_min) ||
	    (param->temperature > range->tabletemp_extcorr_max))
	    	return OPTIC_STATUS_POOR;

	if (param->ibias > range->ibias_max)
	    	return OPTIC_STATUS_POOR;

	if (param->imod > range->imod_max)
	    	return OPTIC_STATUS_POOR;

	if ((param->ibias + param->imod) > range->ibiasimod_max)
	    	return OPTIC_STATUS_POOR;

	temp = param->temperature - range->tabletemp_extcorr_min;

	if (p_ctrl->state.table_read[OPTIC_TABLETYPE_IBIASIMOD -
	    OPTIC_TABLETYPE_INTERN_MIN] == false)
	    	return OPTIC_STATUS_ERR;

	tab = &(p_ctrl->table_temperature_corr[temp]);
	tab->ibiasimod.ibias[param->powerlevel] = param->ibias;
	tab->ibiasimod.imod[param->powerlevel] = param->imod;
	tab->quality[t] = OPTIC_TABLEQUAL_FIXSET;

	return OPTIC_STATUS_OK;
}

/**
	Reads back the Ibias/Imod tupel + timestamp and quality flag of a
	specified corrected external temperature and the specified power level.

	Note: Ibias and Imod values are shiftet by OPTIC_FLOAT2INTSHIFT_CURRENT
	      and OPTIC_FLOAT2INTSHIFT_CURRENT to use integer format.
*/
enum optic_errorcode cal_ibiasimod_table_get ( struct optic_device *p_dev,
					       const struct
					       optic_ibiasimod_get_in
					       *param_in,
					       struct optic_ibiasimod_get_out
					       *param_out )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	uint16_t temp;
	uint8_t pl;
	struct optic_table_temperature_corr *tab;
	struct optic_config_range *range = &(p_ctrl->config.range);
	uint8_t t = OPTIC_TABLETYPE_IBIASIMOD -
		    OPTIC_TABLETYPE_TEMP_CORR_MIN;

	if ((param_in == NULL) || (param_out == NULL))
		return OPTIC_STATUS_ERR;

	if (param_in->powerlevel >= OPTIC_POWERLEVEL_MAX)
		return OPTIC_STATUS_POOR;

	if (p_ctrl->state.config_read[OPTIC_CONFIGTYPE_RANGE] == false)
	    	return OPTIC_STATUS_ERR;

	if ((param_in->temperature < range->tabletemp_extcorr_min) ||
	    (param_in->temperature > range->tabletemp_extcorr_max))
	    	return OPTIC_STATUS_POOR;

	temp = param_in->temperature - range->tabletemp_extcorr_min;
	pl = param_in->powerlevel;

	memset ( param_out, 0, sizeof(struct optic_ibiasimod_get_out) );

	if (p_ctrl->state.table_read[OPTIC_TABLETYPE_IBIASIMOD -
	    OPTIC_TABLETYPE_INTERN_MIN] == false)
	    	return OPTIC_STATUS_ERR;

	tab = &(p_ctrl->table_temperature_corr[temp]);

	param_out->ibias   = tab->ibiasimod.ibias[pl];
	param_out->imod    = tab->ibiasimod.imod[pl];
	param_out->quality = tab->quality[t];

	return OPTIC_STATUS_OK;
}

/**
	Sets the Ith/SE tupel + timestamp for a specified corrected
	external temperature.

	Note: Ibias and Imod values are shiftet by OPTIC_FLOAT2INTSHIFT_CURRENT
	      and OPTIC_FLOAT2INTSHIFT_SLOPEEFFICIENCY to use integer format.
*/
enum optic_errorcode cal_laserref_table_set ( struct optic_device *p_dev,
					      const struct optic_laserref_set
					      *param )
{
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	uint16_t temp;
	struct optic_table_temperature_corr *tab;
	struct optic_config_range *range = &(p_ctrl->config.range);
	uint8_t t = OPTIC_TABLETYPE_LASERREF -
		    OPTIC_TABLETYPE_TEMP_CORR_MIN;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	if (p_ctrl->state.config_read[OPTIC_CONFIGTYPE_RANGE] == false)
	    	return OPTIC_STATUS_ERR;

	if ((param->temperature < range->tabletemp_extcorr_min) ||
	    (param->temperature > range->tabletemp_extcorr_max))
	    	return OPTIC_STATUS_POOR;

	temp = param->temperature - range->tabletemp_extcorr_min;

	if (p_ctrl->state.table_read[OPTIC_TABLETYPE_LASERREF -
	    OPTIC_TABLETYPE_INTERN_MIN] == false)
	    	return OPTIC_STATUS_ERR;

	tab = &(p_ctrl->table_temperature_corr[temp]);

	tab->laserref.ith = param->ith;
	tab->laserref.se = param->se;
	tab->laserref.age = p_ctrl->calibrate.timestamp;
	tab->quality[t] = OPTIC_TABLEQUAL_FIXSET;

	/* synchronize Ibias/Imod tables (for all power levels)  */
	ret = optic_calc_ibiasimod ( p_ctrl );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	return ret;
}

/**
	Reads back the Ith/SE tupel + timestamp and quality flag of a
	specified corrected external temperature.

	Note: Ibias and Imod values are shiftet by OPTIC_FLOAT2INTSHIFT_CURRENT
	      and OPTIC_FLOAT2INTSHIFT_SLOPEEFFICIENCY to use integer format.
*/
enum optic_errorcode cal_laserref_table_get ( struct optic_device *p_dev,
					      const struct optic_laserref_get_in
					      *param_in,
					      struct optic_laserref_get_out
					      *param_out )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	uint16_t temp;
	struct optic_table_temperature_corr *tab;
	struct optic_config_range *range = &(p_ctrl->config.range);
	uint8_t t = OPTIC_TABLETYPE_LASERREF -
		    OPTIC_TABLETYPE_TEMP_CORR_MIN;

	if ((param_in == NULL) || (param_out == NULL))
		return OPTIC_STATUS_ERR;

	if (p_ctrl->state.config_read[OPTIC_CONFIGTYPE_RANGE] == false)
	    	return OPTIC_STATUS_ERR;

	if ((param_in->temperature < range->tabletemp_extcorr_min) ||
	    (param_in->temperature > range->tabletemp_extcorr_max))
	    	return OPTIC_STATUS_POOR;

	temp = param_in->temperature - range->tabletemp_extcorr_min;

	memset ( param_out, 0, sizeof(struct optic_laserref_get_out) );

	if (p_ctrl->state.table_read[OPTIC_TABLETYPE_LASERREF -
	    OPTIC_TABLETYPE_INTERN_MIN] == false)
	    	return OPTIC_STATUS_ERR;

	tab = &(p_ctrl->table_temperature_corr[temp]);

	param_out->ith  = tab->laserref.ith;
	param_out->se   = tab->laserref.se;
	param_out->age  = tab->laserref.age;
	param_out->quality = tab->quality[t];

	return OPTIC_STATUS_OK;
}

/**
	Sets the VAPD value for a specified corrected external temperature.

	Note: VAPD values are shiftet by OPTIC_TABLETYPE_VAPD to use
	      integer format.
*/
enum optic_errorcode cal_vapd_table_set ( struct optic_device *p_dev,
					  const struct optic_vapd_set *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	uint16_t temp;
	struct optic_table_temperature_corr *tab;
	struct optic_config_range *range = &(p_ctrl->config.range);
	uint8_t t = OPTIC_TABLETYPE_VAPD -
		    OPTIC_TABLETYPE_TEMP_CORR_MIN;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	/*@ ⭐ THE VAPD-ENABLED GATE, AND IT IS THE SECOND THING THE ORACLE DOES. Read from the bytes:
	     106dc beqz  $5,0x1079c        param == NULL -> the -1 return
	     106e0 lw    $3,0x1460($4)     DELAY SLOT: ctx = p_dev->p_ctrl
	     106e4 lw    $4,0x644($3)      the APD-enable flag
	     106e8 beqz  $4,0x107a0        flag clear -> RETURN, having stored NOTHING
	     106ec addiu $2,$zero,0x1199   DELAY SLOT: +4505, POSITIVE
	   So with the APD converter disabled, stock accepts the ioctl, writes no table entry, and
	   answers +4505. We wrote the entry and answered 0.
	   ⚠ ORDER: after the NULL check and BEFORE everything else -- in particular before the
	     config_read gate below, which is the oracle's own order (its 0x7d4 read is at 0x106f0,
	     after the flag). Two tests returning different codes cannot be reordered by GCC, so this
	     is semantics, not instruction selection.
	   ⚠ REACHABLE BY A REAL INPUT: the flag is config.dcdc_apd.enable, whose only writer is
	     dcdc_apd_cfg_set doing a not-equal-zero normalisation straight off the
	     FIO_DCDC_APD_CFG_SET payload -- and optic_ctrl is .bss, so it is ZERO until userland
	     enables the converter. The oracle's string for this condition is "VAPD not enabled". */
	if (p_ctrl->config.dcdc_apd.enable == 0)
		return OPTIC_STATUS_DCDC_APD_DISABLED;		/* +4505 */

	if (p_ctrl->state.config_read[OPTIC_CONFIGTYPE_RANGE] == false)
	    	return OPTIC_STATUS_ERR;

	if ((param->temperature < range->tabletemp_extcorr_min) ||
	    (param->temperature > range->tabletemp_extcorr_max))
	    	return OPTIC_STATUS_POOR;

	if ((param->vref < range->vapd_min) || (param->vref > range->vapd_max))
	    	return OPTIC_STATUS_POOR;

	temp = param->temperature - range->tabletemp_extcorr_min;

	if (p_ctrl->state.table_read[OPTIC_TABLETYPE_VAPD -
	    OPTIC_TABLETYPE_INTERN_MIN] == false)
	    	return OPTIC_STATUS_ERR;

	tab = &(p_ctrl->table_temperature_corr[temp]);
	tab->vapd.vref  = param->vref;
	tab->vapd.sat   = param->sat;
	tab->quality[t] = OPTIC_TABLEQUAL_FIXSET;

	return OPTIC_STATUS_OK;
}

/**
	Reads back the VAPD value of a specified corrected external temperature.

	Note: VAPD values are shiftet by OPTIC_TABLETYPE_VAPD to use
	      integer format.
*/
enum optic_errorcode cal_vapd_table_get ( struct optic_device *p_dev,
					  const struct optic_vapd_get_in
					  *param_in,
					  struct optic_vapd_get_out
					  *param_out )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	uint16_t temp;
	struct optic_table_temperature_corr *tab;
	struct optic_config_range *range = &(p_ctrl->config.range);
	uint8_t t = OPTIC_TABLETYPE_VAPD -
		    OPTIC_TABLETYPE_TEMP_CORR_MIN;

	if ((param_in == NULL) || (param_out == NULL))
		return OPTIC_STATUS_ERR;

	/*@ ⭐ THE SAME GATE, AND ON THIS SIDE IT ALSO WRITES A DEFINED SENTINEL PAYLOAD. Bytes:
	     10e24 lw    $3,0x644($2)      the APD-enable flag
	     10e28 bnez  $3,0x10e50        set -> the normal path
	     10e30 addiu $2,$zero,-0x1     $2 = -1  <-- THE SENTINEL SOURCE, NOT the return value
	     10e34 sb    $zero,0x0($6)     out[0] = 0
	     10e38 sb    $zero,0x1($6)     out[1] = 0
	     10e3c sb    $zero,0x2($6)     out[2] = 0
	     10e40 swl   $2,0x3($6)        out[3..6] = all ones
	     10e44 swr   $2,0x6($6)
	     10e48 jr    $ra
	     10e4c addiu $2,$zero,0x1199   DELAY SLOT: +4505  <-- THE RETURN VALUE
	   🔴 READ THAT DELAY SLOT BEFORE BELIEVING THE -1. `$2` is loaded with -1 purely to source the
	     all-ones store, then RELOADED with 0x1199 in the `jr`'s delay slot. Taking the 0x10e30
	     instruction for the return value is the natural misreading, and it is wrong: this path
	     returns +4505, exactly like the setter. An agent's own summary of this function reported
	     the payload correctly and still invited that misreading.
	   ⚠ THE PAYLOAD MAPS ONTO OUR PACKED STRUCT EXACTLY: optic_vapd_get_out is __PACKED__ as
	     uint16_t vref (bytes 0-1), uint8_t sat (byte 2), enum optic_tableval_quality quality
	     (bytes 3-6). So the three byte stores are vref=0 and sat=0, and the swl/swr pair is
	     quality = all ones. Dropping the sentinel would leave userland unable to tell "disabled"
	     from a genuine all-zero table row.
	   ⚠ `enum optic_tableval_quality` has NO all-ones enumerator (its members are 0..5), so the
	     cast is deliberate and is the honest way to express what the oracle stores. */
	if (p_ctrl->config.dcdc_apd.enable == 0) {
		param_out->vref = 0;
		param_out->sat = 0;
		param_out->quality = (enum optic_tableval_quality) -1;
		return OPTIC_STATUS_DCDC_APD_DISABLED;		/* +4505 */
	}

	if (p_ctrl->state.config_read[OPTIC_CONFIGTYPE_RANGE] == false)
	    	return OPTIC_STATUS_ERR;

	if ((param_in->temperature < range->tabletemp_extcorr_min) ||
	    (param_in->temperature > range->tabletemp_extcorr_max))
	    	return OPTIC_STATUS_POOR;

	temp = param_in->temperature - range->tabletemp_extcorr_min;

	memset ( param_out, 0, sizeof(struct optic_vapd_get_out) );

	if (p_ctrl->state.table_read[OPTIC_TABLETYPE_VAPD -
	    OPTIC_TABLETYPE_INTERN_MIN] == false)
	    	return OPTIC_STATUS_ERR;

	tab = &(p_ctrl->table_temperature_corr[temp]);

	param_out->vref    = tab->vapd.vref;
	param_out->sat     = tab->vapd.sat;
	param_out->quality = tab->quality[t];

	return OPTIC_STATUS_OK;
}

/**
	Sets the correction factor for a specified table and a corrected
	external temperature.

	Note: correction factors are shiftet by
	      OPTIC_FLOAT2INTSHIFT_CORRFACTOR to use integer format.
*/
enum optic_errorcode cal_corr_table_set ( struct optic_device *p_dev,
					  const struct optic_corr_set *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;

	return optic_cfactor_table_set ( p_ctrl, param->type,
					 param->temperature,
					 param->corr_factor );
}

/**
	Reads back the correction factor of a specified table and a corrected
	external temperature.

	Note: correction factors are shiftet by
	      OPTIC_FLOAT2INTSHIFT_CORRFACTOR to use integer format.
*/
enum optic_errorcode cal_corr_table_get ( struct optic_device *p_dev,
				          const struct optic_corr_get_in
					  *param_in,
					  struct optic_corr_get_out
					  *param_out )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	uint16_t temperature;
	enum optic_cfactor type;

	temperature = param_in->temperature;
	type = param_in->type;

	memset ( param_out, 0, sizeof(struct optic_corr_get_out) );

	return optic_cfactor_table_get ( p_ctrl, type, temperature,
					 &(param_out->corr_factor),
					 &(param_out->quality) );
}

/**
	Sets the corrected external temparature in the translation table
	for a specified nominal external temperature.

	Note: Temperatures are not shiftet to use integer format.
*/
enum optic_errorcode cal_tcorrext_table_set ( struct optic_device *p_dev,
					      const struct optic_tcorrext_set
					      *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	uint16_t temp;
	struct optic_table_temperature_nom *tab;
	struct optic_config_range *range = &(p_ctrl->config.range);
	uint8_t t = OPTIC_TABLETYPE_TEMPTRANS -
		    OPTIC_TABLETYPE_TEMP_NOM_MIN;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	if ((param->temperature < range->tabletemp_extnom_min) ||
	    (param->temperature > range->tabletemp_extnom_max))
	    	return OPTIC_STATUS_POOR;

	if ((param->temp_corr < range->tabletemp_extcorr_min) ||
	    (param->temp_corr > range->tabletemp_extnom_max))
	    	return OPTIC_STATUS_POOR;

	temp = param->temperature - range->tabletemp_extnom_min;
	/*@ #FAITHFUL-DEVIATION(temp table null), W412 CC-03: oracle @0x10808 stores through
	   `lw 0x788' with no test; before any range set 0..0 admits temperature 0. */
	if (p_ctrl->table_temperature_nom == NULL)
		return OPTIC_STATUS_ERR;
	tab = &(p_ctrl->table_temperature_nom[temp]);
	tab->temptrans.temp_corr = param->temp_corr;
	tab->quality[t] = OPTIC_TABLEQUAL_FIXSET;

	return OPTIC_STATUS_OK;
}

/**
	Reads back the corrected external temparature from the
	translation table of a specified nominal external temperature.

	Note: Temperatures are not shiftet to use integer format.
*/
enum optic_errorcode cal_tcorrext_table_get ( struct optic_device *p_dev,
					      const struct optic_tcorrext_get_in
					      *param_in,
					      struct optic_tcorrext_get_out
					      *param_out )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	uint16_t temp;
	struct optic_table_temperature_nom *tab;
	struct optic_config_range *range = &(p_ctrl->config.range);
	uint8_t t = OPTIC_TABLETYPE_TEMPTRANS -
		    OPTIC_TABLETYPE_TEMP_NOM_MIN;

	if ((param_in == NULL) || (param_out == NULL))
		return OPTIC_STATUS_ERR;

	if ((param_in->temperature < range->tabletemp_extnom_min) ||
	    (param_in->temperature > range->tabletemp_extnom_max))
	    	return OPTIC_STATUS_POOR;

	temp = param_in->temperature - range->tabletemp_extnom_min;

	memset ( param_out, 0, sizeof(struct optic_tcorrext_get_out) );

	/*@ #FAITHFUL-DEVIATION(temp table null), W412 CC-03: the getter twin (oracle @0x10ef4). */
	if (p_ctrl->table_temperature_nom == NULL)
		return OPTIC_STATUS_ERR;
	tab = &(p_ctrl->table_temperature_nom[temp]);

	param_out->temp_corr = tab->temptrans.temp_corr;
	param_out->quality = tab->quality[t];

	return OPTIC_STATUS_OK;
}

/**
	Writes the initial bias current directly into MPD module.

	Note: Ibias values are shiftet by OPTIC_FLOAT2INTSHIFT_CURRENT
	      to use integer format.
*/
enum optic_errorcode cal_init_bias_current_set ( struct optic_device *p_dev,
			 		         const struct optic_bias
			 		         *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	return optic_mpd_bias_set ( p_ctrl, param->bias_current );
}

/**
	Reads back the initial bias current directly from MPD module.

	Note: Ibias values are shiftet by OPTIC_FLOAT2INTSHIFT_CURRENT
	      to use integer format.
*/
enum optic_errorcode cal_init_bias_current_get ( struct optic_device *p_dev,
					         struct optic_bias *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	memset ( param, 0, sizeof(struct optic_bias) );

	/* read (init) bias current */
	return optic_mpd_bias_get ( p_ctrl, true, &(param->bias_current) );
}

/**
	Writes the initial modulation current directly into MPD module.

	Note: Ibias values are shiftet by OPTIC_FLOAT2INTSHIFT_CURRENT
	      to use integer format.
*/
enum optic_errorcode cal_init_mod_current_set ( struct optic_device *p_dev,
					        const struct optic_mod *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	return optic_mpd_mod_set ( p_ctrl, param->modulation_current );
}

/**
	Reads back the initial modulation current directly from MPD module.

	Note: Mod values are shiftet by OPTIC_FLOAT2INTSHIFT_CURRENT
	      to use integer format.
*/
enum optic_errorcode cal_init_mod_current_get ( struct optic_device *p_dev,
				    	        struct optic_mod *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	/*@ #FAITHFUL-999zzzzzzzzzzj1 (W392 §3): no reply memset — 7.5.1 @0x118b4 stores nothing before its tail
	   call (the sibling cal_init_bias_current_get DOES zero its reply, @0x11874, and keeps its memset). */

	/* read (init) modulation current */
	return optic_mpd_mod_get ( p_ctrl, true, &(param->modulation_current) );
}

/**
	Reads back the actual modulation current directly from MPD module.

	Note: Bias values are shiftet by OPTIC_FLOAT2INTSHIFT_CURRENT
	      to use integer format.
*/
enum optic_errorcode cal_actual_bias_current_get ( struct optic_device *p_dev,
					           struct optic_bias *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	enum optic_activation predrv = OPTIC_DISABLE;
	enum optic_errorcode ret;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	memset ( param, 0, sizeof(struct optic_bias) );

	/*@ #FAITHFUL-PORT THE PREDRIVER GATE, oracle @0x118e8 — ours read the DAC unconditionally.
	   7.5.1 asks optic_ll_fcsi_predriver_switch_get FIRST and reports ZERO unless the
	   predriver is on:
	     0x1190c  jal optic_ll_fcsi_predriver_switch_get(&local)
	     0x11914  bnez $2   -> `move $2,$zero'       ; a FAILED read reports OK, param zeroed
	     0x1191c  beqz $3   -> epilogue with $2 = 0  ; predriver OFF reports OK, param zeroed
	   ⇒ With the predriver off, stock hands userland 0 and we handed it a stale DAC reading.
	   That is a wrong VALUE on a `cal' getter, not a missing feature.
	   ⚠ BOTH early exits return OPTIC_STATUS_OK, not an error — the zeroed param IS the
	     answer.  A port that propagated the predriver read's failure code would make a normal
	     "laser off" look like a driver fault to userland.
	   ⚠ Addresses read off the disassembly, not computed by offset: my first draft guessed them
	     from the function start and every one was an instruction out. */
	ret = optic_ll_fcsi_predriver_switch_get ( &predrv );
	if (ret != OPTIC_STATUS_OK)
		return OPTIC_STATUS_OK;
	if (predrv == OPTIC_DISABLE)
		return OPTIC_STATUS_OK;

	/* read (actual) bias current */
	return optic_mpd_bias_get ( p_ctrl, false, &(param->bias_current) );
}

/**
	Reads back the actual modulation current directly from MPD module.

	Note: AMod values are shiftet by OPTIC_FLOAT2INTSHIFT_CURRENT
	      to use integer format.
*/
enum optic_errorcode cal_actual_mod_current_get ( struct optic_device *p_dev,
					          struct optic_mod *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	enum optic_activation predrv = OPTIC_DISABLE;
	enum optic_errorcode ret;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	/*@ #FAITHFUL-PORT(473 mod current reply) — 999zzzzzzzzzzl991, W607 §0x11954: NO memset. 7.5.1's
	   25 instructions contain no store to the reply before either early exit, so the ioctl copies
	   out whatever the previous ioctl on this fd left in its io_buf (per open, zeroed at open).
	   The text below used to say the early exits leave the reply "zeroed"; the binary refutes it. */

	/*@ #FAITHFUL-PORT THE PREDRIVER GATE, oracle @0x11954 — ours read the DAC unconditionally.
	   7.5.1 asks optic_ll_fcsi_predriver_switch_get FIRST and reads the DAC only if the
	   predriver is on:
	     0x11970  jal optic_ll_fcsi_predriver_switch_get(&local)
	     0x11978  bnez $2   -> `move $2,$zero'       ; a FAILED read reports OK, reply untouched
	     0x11980  beqz $3   -> epilogue with $2 = 0  ; predriver OFF reports OK, reply untouched
	   ⚠ BOTH early exits return OPTIC_STATUS_OK, not an error.  A port that propagated the predriver read's failure code would make a normal
	     "laser off" look like a driver fault to userland.
	   ⚠ Addresses read off the disassembly, not computed by offset: my first draft guessed them
	     from the function start and every one was an instruction out. */
	ret = optic_ll_fcsi_predriver_switch_get ( &predrv );
	if (ret != OPTIC_STATUS_OK)
		return OPTIC_STATUS_OK;
	if (predrv == OPTIC_DISABLE)
		return OPTIC_STATUS_OK;

	/* read (actual) modulation current */
	return optic_mpd_mod_get ( p_ctrl, false,
					   &(param->modulation_current) );
}


/**
	Configures the TIA gain selector for the specified power level
	or global setting.

	Note: Tia gain selector specifies one of 4 fcsi settings
*/
enum optic_errorcode cal_mpd_gain_set ( struct optic_device *p_dev,
				        const struct optic_gain_set
				        *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	enum optic_powerlevel powerlevel = p_ctrl->calibrate.powerlevel;
	struct optic_config_monitor *monitor = &p_ctrl->config.monitor;
	enum optic_gainbank gainbank;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	/*@ 999zzzzp gainbank_oob_bound — THREE IOCTL-REACHABLE OUT-OF-BOUNDS KERNEL WRITES. An
	   unprivileged `ioctl()` supplied `param->gainbank` and we indexed internal arrays with it
	   WITHOUT ANY BOUND. `enum optic_gainbank` is an int on the wire, so a caller can pass any
	   value; every array indexed here is `[OPTIC_GAINBANK_MAX]` = 4, so anything >= 4 writes past
	   the end of `optic_control`. Same class as the `optic_bosa_powerlevel_set` bound (r229).
	   THE THREE SITES, and the oracle does NOT treat them alike:
	     cal_mpd_gain_set        -> tia_gain_selector[], tia_gain_selector_quality[]   (2 arrays)
	     cal_mpd_cal_current_set -> cal_current[], cal_current_quality[]               (2 arrays)
	     cal_mpd_offset_set      -> dac_offset_tia_{c,f}, dac_offset_delta_p{0,1}_{c,f} (6 arrays)
	   ⭐ TWO OF THE THREE ARE PURE FAITHFULNESS RESTORATIONS — the oracle HAS the check and we
	   dropped it:
	     cal_mpd_gain_set        @0x119b8: `sltiu $2,$16,0x3' @0x119e4, `beqz' -> `addiu $17,$zero,
	                                       -0xfa1' @0x11a50  => gainbank >= 3 returns -4001
	     cal_mpd_cal_current_set @0x1083c: `sltiu $3,$2,0x3'  @0x1084c, same shape @0x10890
	   The bound is the ORACLE's own literal 3, expressed as OPTIC_MPD_WIRE_GAINBANKS (== 3), which
	   is TIGHTER than our 4-element arrays — so these two are faithful AND safe, with no deviation.
	   ⚠ They also close a second, quieter divergence: we ACCEPTED gainbank == 3
	   (OPTIC_GAINBANK_GLOBAL) where stock returns -4001. That is in bounds, so it never corrupted
	   anything — it silently let a value through that stock rejects.
	   🔴🔴 THE THIRD IS A SANCTIONED DEVIATION, because STOCK HAS THE BUG TOO.
	   `cal_mpd_offset_set` @0x11bf0 has NO bound at all: after the NULL test @0x11bf4 it loads the
	   gainbank (`lwl/lwr $3, 0x0/0x3($5)' @0x11bfc/0x11c08) and goes straight to
	   `sll $2,$3,0x1' / `addu $2,$4,$2' / `sh $6,0x4f0($2)' @0x11c14-0x11c1c — six u16 stores at
	   ctrl+0x4f0, 0x4f6, ... indexed by an UNCHECKED userland value. Verified across the whole
	   196-byte span: no `sltiu' anywhere between the load and the stores.
	   ⇒ Per the `#FAITHFUL-DEVIATION(sfp_i2c bound)' precedent — the only deviation class in this
	   port that exists to PREVENT memory corruption — we bound this handler to ITS OWN array
	   (`OPTIC_GAINBANK_MAX') and return the oracle's own -4001, the code its two siblings use.
	   ⛔ DO NOT "restore faithfulness" here: that reintroduces an attacker-reachable out-of-bounds
	   kernel write from an unprivileged ioctl. The residual is stated, not hidden: stock accepts a
	   gainbank of 4..N and corrupts memory; we reject it. In-range behaviour is identical.
	   ⚠ The deviation bound is 4, NOT 3, deliberately — the minimal change that stops the
	   corruption. Stock accepts gainbank == 3 in THIS function (it has no check), so rejecting 3
	   here would be a second, gratuitous divergence. */
	gainbank =  param->gainbank;

	/*@ FAITHFUL: oracle `sltiu $2,$16,0x3' @0x119e4 -> -0xfa1 @0x11a50 */
	if (gainbank >= OPTIC_MPD_WIRE_GAINBANKS)
		return OPTIC_STATUS_POOR;

	/*@ #FAITHFUL-PORT(999zzzzzzzzzzj8), W412 CC-02: no power-level conversion — the oracle compares the
	   raw calibrate.powerlevel with the gainbank (`bne $19,$16' @0x11a30) below. */
	if (param->tia_gain_selector > 3)
		return OPTIC_STATUS_POOR;

	monitor->tia_gain_selector[gainbank] = param->tia_gain_selector;
	monitor->tia_gain_selector_quality[gainbank]= OPTIC_QUALITY_CALIBRATION;

	/*@ 7.5.1 cal_mpd_gain_set @0x119b8: `jal optic_init_mpdcf` @0x11a1c with
	   `move $5,$16` in the delay slot, where $16 is the GAINBANK read from the payload
	   (`lwl/lwr $16, 0($5)` @0x119dc). #192, patch 998.
	   ⭐ SO THE MODE IS THE GAINBANK ITSELF, 0..2 -- the single-index arm of
	     optic_init_mpdcf, not the all-levels refresh. That distinction is the whole reason
	     the function takes a mode: this caller has just changed ONE bank's selector and only
	     that bank's ratio is stale.
	   🔴 IT MUST FOLLOW THE TWO STORES ABOVE. optic_init_mpdcf reads
	     monitor.tia_gain_selector[mode] to index the .rodata table, so calling it before the
	     store would recompute the ratio from the OLD selector -- a wrong value with no error
	     anywhere. The oracle stores at @0x11a0c/@0x11a18 and calls at @0x11a1c.
	   ⚠ rc DISCARDED, as at all three oracle sites. */
	(void) optic_init_mpdcf ( p_ctrl, (uint8_t) gainbank );
	/*@ #FAITHFUL-PORT(999zzzzzzzzzzj8), W412 CC-02: one write, the TIA gain only —
	   `jal optic_ll_mpd_gain_tia_set' @0x11a38 with `lbu $4,0x690($18)' (tia_gain_selector[gainbank])
	   in the delay slot, gated on debug_mode == 0 (@0x11a24) and powerlevel == gainbank (@0x11a30);
	   return 0. Until r551 ours went through optic_mpd_gainctrl_set, whose second read-modify-write
	   also cleared PMA gain_ctrl bits [4:3] (the calibration current). */
	if ((p_ctrl->config.debug_mode == false) &&
	    ((uint32_t) powerlevel == (uint32_t) gainbank))
		optic_ll_mpd_gain_tia_set ( monitor->tia_gain_selector[gainbank] );
	return OPTIC_STATUS_OK;
}

/**
	Reads back the TIA gain selector of the specified power level or
	global setting.

	Note: Tia gain selector specifies one of 4 fcsi settings
*/
enum optic_errorcode cal_mpd_gain_get ( struct optic_device *p_dev,
					const struct optic_gain_get_in
					*param_in,
					struct optic_gain_get_out
					*param_out )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	struct optic_config_monitor *monitor = &p_ctrl->config.monitor;
	enum optic_gainbank gainbank;

	if ((param_in == NULL) || (param_out == NULL))
		return OPTIC_STATUS_ERR;

	gainbank = param_in->gainbank;

	/* ⭐ THE BOUND WE WERE MISSING, AND IT IS AN OUT-OF-BOUNDS READ FROM AN IOCTL.
	   `gainbank` arrives as a RAW 32-bit wire value — the oracle reads it unaligned
	   (`lwl $2,0x0($5)` / `lwr $2,0x3($5)`) straight out of the payload — and we then used it to
	   index a 4-element array with no test at all. Every value from 4 upwards read past the end.
	   THREE WITNESSES ON THE CONSTANT, which is why it is `OPTIC_MPD_WIRE_GAINBANKS` and not
	   `OPTIC_GAINBANK_MAX`:
	     1. the oracle's own guard, read from the bytes in BOTH functions independently —
	        `1103c: 2c 44 00 03  sltiu $4,$2,0x3` in cal_mpd_cal_current_get and
	        `10fa8: 2c 44 00 03  sltiu $4,$2,0x3` in cal_mpd_gain_get, each with
	        `beqz $4` to the -0xfa1 (-4001) return;
	     2. `OPTIC_MPD_WIRE_GAINBANKS == 3` — the ioctl payload carries only three gainbanks,
	        one per power level;
	     3. the header comment already on that constant, which says exactly that and warns that
	        shrinking OPTIC_GAINBANK_MAX instead would silently resize unrelated internal arrays.
	   ⚠ SO THE FAITHFUL BOUND IS 3, NOT 4, and it is STRICTER than memory safety needs: stock also
	     refuses OPTIC_GAINBANK_GLOBAL (index 3) through these two verbs, even though our internal
	     arrays have a slot there. Bounding at 4 would be safe and UNFAITHFUL; 3 is both.
	   ⚠ AND THE TEST MUST STAY BEFORE THE memset. `optic_ll_copy` calls handlers as
	     `handler(base, base+8)`, so `param_in` and `param_out` ALIAS THE SAME BUFFER; the oracle
	     reads the index (0x11034/0x10fa0) before its four `sb $zero` stores zero the reply
	     (0x1104c.., 0x10fb4..). Hoisting the memset above the read would turn every request into
	     gainbank 0. Ours already had the right order — this note is here so it stays that way. */
	if (gainbank >= OPTIC_MPD_WIRE_GAINBANKS)
		return OPTIC_STATUS_POOR;		/*@ -4001, oracle @0x11088 / @0x10ff8 */

	memset ( param_out, 0, sizeof(struct optic_gain_get_out) );

	param_out->tia_gain_selector = monitor->tia_gain_selector[gainbank];
	param_out->quality = monitor->tia_gain_selector_quality[gainbank];

	return OPTIC_STATUS_OK;
}

/**
	Configures the TIA gain selector specially for the debug mode.
	Debug mode can be deaktivated for this.

	Note: Tia gain selector specifies one of 4 fcsi settings
*/
enum optic_errorcode cal_mpd_dbg_gain_set ( struct optic_device *p_dev,
					       const struct
					       optic_dbg_gain *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;

	if (param == NULL)
		return OPTIC_STATUS_ERR;			/*@ -1, oracle @0x11ac4 */

	/*@ 7.5.1 cal_mpd_dbg_gain_set @0x11a74 -- THE DEBUG GATE COMES FIRST AND IT RETURNS A
	   POSITIVE STATUS. #192, patch 998.
	       11a88: lw    $3, 0x77c($16)          ; the debug-mode flag
	       11a8c: beqz  $3, 0x11acc             ; not in debug mode -> straight to the exit
	       11a90: addiu $2, $zero, 0x12c1       ; DELAY SLOT, unconditional: $2 = +4801
	       11a94: lbu   $2, 0x0($5)             ; only the fall-through overwrites $2
	   ⭐ THIS IS THE CONSUMER OF THE +4801 MEMBER PATCH 997 ADDED, found while wiring the
	     call site rather than from the spec -- which had attributed +4801 only to
	     cal_dbg_cfratio_set / cal_dbg_scalefactor_set. The family is wider than recorded.
	   🔴 THREE DIVERGENCES WERE FIXED HERE, and the first two are userland-visible:
	     (1) WE RETURNED 0 WHERE STOCK RETURNS +4801. Stock omcid reads the numbers, so
	         "succeeded" and "ignored because debug mode is off" were indistinguishable.
	     (2) WE STORED THE SELECTOR ANYWAY. The oracle leaves config.debug.tia_gain_selector
	         UNTOUCHED when debug mode is off -- it exits before the store. Ours committed a
	         value that nothing would then apply.
	     (3) THE CHECK ORDER. The oracle tests debug mode BEFORE the range check, so a
	         garbage selector with debug off returns +4801, not -4001. Ours returned -4001.
	   ⚠ The ordering claim is the oracle's SEMANTICS, not its instruction selection: the two
	     tests return different codes, so GCC is not free to swap them and the order is a
	     real property. */
	if (p_ctrl->config.debug_mode == false)
		return OPTIC_STATUS_CAL_DEBUG_DISABLED;		/*@ +4801, @0x11a90 */

	if (param->tia_gain_selector > 3)
		return OPTIC_STATUS_POOR;			/*@ -4001, @0x11ac8 */

	p_ctrl->config.debug.tia_gain_selector = param->tia_gain_selector;

	/*@ 7.5.1: `jal optic_init_mpdcf` @0x11aa8 with `addiu $5,$zero,0xff` @0x11aa4 => MODE
	   255. That is > 3, which optic_init_mpdcf treats as "refresh ONLY the debug shadow"
	   and NOT as an error -- and this call site is precisely why that arm exists. A port
	   that added a range check to optic_init_mpdcf would break this caller.
	   ⚠ The selector store above must precede it (the oracle's store is in the jal's DELAY
	     SLOT @0x11aac, so it lands before the callee runs), because optic_init_mpdcf reads
	     config.debug.tia_gain_selector to index the table. */
	(void) optic_init_mpdcf ( p_ctrl, 0xFF );

	/*@ debug mode is guaranteed ON here, so this is unconditional -- the oracle reaches its
	   own tia-gain apply (@0x11ab0) with no further test. */
	/*@ #FAITHFUL-999zzza: THE ORACLE DISCARDS THIS CALLEE'S RETURN VALUE, and the proof is a
	   DELAY SLOT. We propagated it, so this verb could hand userland a code stock never
	   returns from here -- FINISH_PLAN §0 row 3, the row whose failure mode is an omcid
	   crash-loop rather than a wrong number.

	       11ab0  jal   optic_ll_mpd_gain_tia_set
	       11ab4  lbu   $4, 0x714($16)      ; DELAY SLOT: the argument
	       11ab8  j     0x11acc             ; to the shared epilogue
	       11abc  move  $2, $zero           ; DELAY SLOT: $2 = 0, OVERWRITING the callee's rc
	       11acc  lw $ra / lw $16 / jr $ra  ; and the jr's delay slot only adjusts $sp

	   The `move $2,$zero` executes on the way to the epilogue, so the success path returns
	   literal 0 whatever the callee reported. A4 saw this as ORACLE-ONLY `const:0` against
	   OURS-ONLY `prop:optic_mpd_gainctrl_set`, with 1 return point on their side and 2 on ours.

	   ⚠ THE `[DIVERGENCE]` TAG ON THIS FUNCTION IS ABOUT SOMETHING ELSE. A4 flagged the row as
	   already-adjudicated because our source carries a DIVERGENCE note here -- but that note is
	   the THREE debug-gate ordering fixes above, not this tail. The annotation column ROUTES,
	   it does not decide; read what the marker actually says before treating a row as closed.

	   #FAITHFUL-999zzzzzzzzzzh1 (W330 O2-§1): the callee IS the oracle's now. ORACLE cal_mpd_dbg_gain_set @0x11ab0
	   `jal optic_ll_mpd_gain_tia_set` with delay slot `lbu $4,0x714($16)` = the debug selector just
	   stored -- ONE read-modify-write of gain_ctrl bits[2:0]. Our optic_mpd_gainctrl_set wrapper did
	   that AND a second RMW that cleared bits[4:3], the BFD/MPD calibration current, which the
	   oracle leaves alone here (W90/W66 record the identical extra write on the siblings). A
	   debug-gain set therefore silently switched the calibration current OFF. */
	optic_ll_mpd_gain_tia_set ( p_ctrl->config.debug.tia_gain_selector );

	return OPTIC_STATUS_OK;
}

/**
	Reads back the TIA gain selector and the calibration current
	specially of the debug mode. Debug mode can be deaktivated for this.

	Note: Tia gain selector specifies one of 4 fcsi settings,
	      range of calibration current is limited to 2 (100uA) and 3 (1mA).
*/
enum optic_errorcode cal_mpd_dbg_gain_get ( struct optic_device *p_dev,
					    struct optic_dbg_gain *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	struct optic_config_debug *debug = &(p_ctrl->config.debug);

	if (param== NULL)
		return OPTIC_STATUS_ERR;

	memset ( param, 0, sizeof(struct optic_dbg_gain) );

	param->tia_gain_selector = debug->tia_gain_selector;

	return OPTIC_STATUS_OK;
}

/**
	Configures the calibration current for the specified power level
	or global setting.

	Note: range of calibration current is limited to 1 (open),
	      2 (100uA) and 3 (1mA).
*/
enum optic_errorcode cal_mpd_cal_current_set ( struct optic_device *p_dev,
				               const struct optic_cal_set
				               *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	enum optic_gainbank gainbank;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	gainbank =  param->gainbank;

	/*@ 999zzzzp FAITHFUL: oracle cal_mpd_cal_current_set @0x1083c bounds the gainbank with
	   `sltiu $3,$2,0x3' @0x1084c and returns -0xfa1 @0x10890. We indexed cal_current[] and
	   cal_current_quality[] (both [OPTIC_GAINBANK_MAX] = 4) with an unchecked ioctl value.
	   See the header on cal_mpd_gain_set above for the full three-site analysis. */
	if (gainbank >= OPTIC_MPD_WIRE_GAINBANKS)
		return OPTIC_STATUS_POOR;

	/*@ #FAITHFUL-999zzzzzzzzzzh1 (W330 O2-§6/§9): ORACLE `addiu $4,$3,-0x2` + `sltiu $4,$4,0x2` -> -0xfa1 (cal_mpd_cal_current_set
	   @0x1085c/0x10860/0x10894; cal_mpd_dbg_cal_current_set @0x108b0/0x108b4/0x108d4): the accepted set is
	   {2 = 100 uA, 3 = 1 mA}. Ours also accepted 0 (OFF) and 1 (OPEN) and STORED them, arming a
	   calibration current stock refuses with -4001. */
	if ((param->cal_current != OPTIC_CAL_100UA) &&
	    (param->cal_current != OPTIC_CAL_1MA))
		return OPTIC_STATUS_POOR;

	p_ctrl->config.monitor.cal_current[gainbank] = param->cal_current;
	p_ctrl->config.monitor.cal_current_quality[gainbank] =
						OPTIC_QUALITY_CALIBRATION;

	return OPTIC_STATUS_OK;
}


/**
	Reads back the calibration current of the specified power level
	or global setting.

	Note: range of calibration current is limited to 1 (open),
	      2 (100uA) and 3 (1mA).
*/
enum optic_errorcode cal_mpd_cal_current_get ( struct optic_device *p_dev,
				               const struct optic_cal_get_in
				               *param_in,
				               struct optic_cal_get_out
				               *param_out )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	enum optic_gainbank gainbank;

	if ((param_in == NULL) || (param_out == NULL))
		return OPTIC_STATUS_ERR;

	gainbank = param_in->gainbank;

	/* ⭐ THE BOUND WE WERE MISSING, AND IT IS AN OUT-OF-BOUNDS READ FROM AN IOCTL.
	   `gainbank` arrives as a RAW 32-bit wire value — the oracle reads it unaligned
	   (`lwl $2,0x0($5)` / `lwr $2,0x3($5)`) straight out of the payload — and we then used it to
	   index a 4-element array with no test at all. Every value from 4 upwards read past the end.
	   THREE WITNESSES ON THE CONSTANT, which is why it is `OPTIC_MPD_WIRE_GAINBANKS` and not
	   `OPTIC_GAINBANK_MAX`:
	     1. the oracle's own guard, read from the bytes in BOTH functions independently —
	        `1103c: 2c 44 00 03  sltiu $4,$2,0x3` in cal_mpd_cal_current_get and
	        `10fa8: 2c 44 00 03  sltiu $4,$2,0x3` in cal_mpd_gain_get, each with
	        `beqz $4` to the -0xfa1 (-4001) return;
	     2. `OPTIC_MPD_WIRE_GAINBANKS == 3` — the ioctl payload carries only three gainbanks,
	        one per power level;
	     3. the header comment already on that constant, which says exactly that and warns that
	        shrinking OPTIC_GAINBANK_MAX instead would silently resize unrelated internal arrays.
	   ⚠ SO THE FAITHFUL BOUND IS 3, NOT 4, and it is STRICTER than memory safety needs: stock also
	     refuses OPTIC_GAINBANK_GLOBAL (index 3) through these two verbs, even though our internal
	     arrays have a slot there. Bounding at 4 would be safe and UNFAITHFUL; 3 is both.
	   ⚠ AND THE TEST MUST STAY BEFORE THE memset. `optic_ll_copy` calls handlers as
	     `handler(base, base+8)`, so `param_in` and `param_out` ALIAS THE SAME BUFFER; the oracle
	     reads the index (0x11034/0x10fa0) before its four `sb $zero` stores zero the reply
	     (0x1104c.., 0x10fb4..). Hoisting the memset above the read would turn every request into
	     gainbank 0. Ours already had the right order — this note is here so it stays that way. */
	if (gainbank >= OPTIC_MPD_WIRE_GAINBANKS)
		return OPTIC_STATUS_POOR;		/*@ -4001, oracle @0x11088 / @0x10ff8 */

	memset ( param_out, 0, sizeof(struct optic_cal_get_out) );

	param_out->cal_current = p_ctrl->config.monitor.cal_current[gainbank];
	param_out->quality =
			p_ctrl->config.monitor.cal_current_quality[gainbank];

	return OPTIC_STATUS_OK;
}

/**
	Configures the calibration current specially for the debug mode.
	Debug mode can be deaktivated for this.

	Note: range of calibration current is limited to 1 (open),
	      2 (100uA) and 3 (1mA).
*/
enum optic_errorcode cal_mpd_dbg_cal_current_set ( struct optic_device *p_dev,
					           const struct optic_dbg_cal
					           *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	/*@ ⭐ THE DEBUG GATE — oracle cal_mpd_dbg_cal_current_set @0x10898 (72 B):
	     0x1089c lw    $5,0x1460($4)       ; ctx1 = p_dev->p_ctrl
	     0x108a0 lbu   $4,0x77c($5)        ; the cal-debug flag
	     0x108a4 beqz  $4,0x108d8          ; flag clear -> RETURN, no store
	     0x108a8 addiu $2,$zero,0x12c1     ; DELAY SLOT: +4801, POSITIVE
	   ⚠ ORDER IS THE ORACLE'S SEMANTICS, NOT ITS INSTRUCTION SELECTION: the debug test comes
	     BEFORE the range check, so a garbage cal_current with debug mode OFF returns +4801, not
	     -4001. The two tests return different codes, so GCC is not free to swap them.
	   ⚠ AND THE STORE MUST NOT HAPPEN. The oracle exits before touching
	     config.debug.cal_current; we committed a value nothing would then apply.
	   ⭐ THIS IS THE 7th AND 8th SITE OF AN IDIOM ALREADY PORTED AT SIX SIBLINGS
	     (cal_mpd_dbg_gain_set, cal_mpd_dbg_offset_set, cal_dbg_cfratio_set,
	      cal_dbg_gain_correction_set, cal_dbg_mpdxt_set, cal_dbg_scalefactor_set) — measured
	     8 sites in the oracle, all `cal_*_dbg_*_set`, and 6 of ours already had it. The flag
	     itself is {0,1}: zeroed by optic_ctrl_reset+0xac, set only by optic_debug_switch+0x2c
	     via FIO_CAL_DEBUG_ENABLE/_DISABLE, so **+4801 is the DEFAULT answer, not an edge case**.
	   ⚠ +4801 is a POSITIVE status and reaches userland as the reply's first word (the oracle's
	     dispatcher does `sw $2,0x0($17)` after each handler call), so "worked" and "ignored
	     because debug mode is off" are distinguishable to stock omcid only if we return it. */
	if (p_ctrl->config.debug_mode == false)
		return OPTIC_STATUS_CAL_DEBUG_DISABLED;		/*@ +4801, @0x108a8 */

	/*@ #FAITHFUL-999zzzzzzzzzzh1 (W330 O2-§6/§9): ORACLE `addiu $4,$3,-0x2` + `sltiu $4,$4,0x2` -> -0xfa1 (cal_mpd_cal_current_set
	   @0x1085c/0x10860/0x10894; cal_mpd_dbg_cal_current_set @0x108b0/0x108b4/0x108d4): the accepted set is
	   {2 = 100 uA, 3 = 1 mA}. Ours also accepted 0 (OFF) and 1 (OPEN) and STORED them, arming a
	   calibration current stock refuses with -4001. */
	if ((param->cal_current != OPTIC_CAL_100UA) &&
	    (param->cal_current != OPTIC_CAL_1MA))
		return OPTIC_STATUS_POOR;			/*@ -4001, @0x108d4 */

	p_ctrl->config.debug.cal_current = param->cal_current;

	return OPTIC_STATUS_OK;
}


/**
	Reads back the TIA gain selector and the calibration current
	specially of the debug mode. Debug mode can be deaktivated for this.

	Note: range of calibration current is limited to 2 (100uA) and 3 (1mA).
*/
enum optic_errorcode cal_mpd_dbg_cal_current_get ( struct optic_device *p_dev,
					           struct optic_dbg_cal *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	struct optic_config_debug *debug = &(p_ctrl->config.debug);

	if (param== NULL)
		return OPTIC_STATUS_ERR;

	memset ( param, 0, sizeof(struct optic_dbg_cal) );

	param->cal_current = debug->cal_current;

	return OPTIC_STATUS_OK;
}

/**
	Sets the reference codewords Dref and Dcal_ref for P0 and P1 for
	the specified power level.

	Note: Reference codewords are shifted by OPTIC_FLOAT2INTSHIFT_DREF
	      to use integer format.
*/
enum optic_errorcode cal_mpd_ref_codeword_set ( struct optic_device *p_dev,
					        const struct
					        optic_refcw_set *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	enum optic_powerlevel powerlevel_set;
	enum optic_powerlevel powerlevel_act = p_ctrl->calibrate.powerlevel;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	powerlevel_set = param->powerlevel;

	/*@ #FAITHFUL-999zzzzf5 -- `>' was OFF BY ONE and it was an OUT-OF-BOUNDS KERNEL WRITE.
	   OPTIC_POWERLEVEL_MAX is the COUNT (the enum runs _0, _1, _2, MAX == 3), so valid
	   indices are 0..2 and `> MAX' accepted 3.  The five arrays indexed immediately below
	   are all declared [OPTIC_POWERLEVEL_MAX] = [3] (drv_optic_common.h:1056-1064:
	   dcal_ref_p0/p1, dref_p0/p1, dref_quality), so powerlevel 3 wrote one element past
	   the end of each -- reachable from an unprivileged ioctl.
	   THE ORACLE IS CORRECT HERE AND WE WERE NOT, so this is a faithfulness fix that also
	   removes the OOB: 7.5.1's guard on this verb is `(unsigned)a1[0] < 3', decoded in
	   port_scoping/a4_specs/W78_OTA_CALIBRATION_CALL_SITES.md SS16 row 6 as one of FOUR
	   conditions on its tail call (the other three -- a1 != NULL, ctrl+0x77c == 0 meaning
	   debug OFF, and ctrl+0x558 == a1[0] meaning the powerlevel is the ACTIVE one -- are
	   all already present in this function).
	   ⚠ THE REST OF THE TREE ALREADY GETS THIS RIGHT: drv_optic_mpd.c uses
	   `>= OPTIC_POWERLEVEL_MAX' at five sites (322, 3452, 3569, 3656, 3892).  This was the
	   ONLY `> OPTIC_POWERLEVEL_MAX' in the whole module, so it is a single-site slip and
	   not a convention.
	   ⚠ NOT the same thing as the slot-62/63 BENCH_DEVIATION documented further down this
	   file: there the ORACLE is unbounded and we add a bound it lacks.  Here the oracle IS
	   bounded and we were looser than it, so no deviation is being introduced -- this moves
	   us TOWARDS the oracle, and the return stays OPTIC_STATUS_ERR (-1), which is the
	   literal 7.5.1 returns on this path. */
	if (powerlevel_set >= OPTIC_POWERLEVEL_MAX)
		return OPTIC_STATUS_ERR;

	/*@ 999zzzzzzzzzzl8: 16-bit stores, oracle `sh` @0x11b0c-0x11b34 (W607 §0x11adc) */
	p_ctrl->config.monitor.dcal_ref_p0[powerlevel_set] = (int16_t) param->dcal_ref_p0;
	p_ctrl->config.monitor.dcal_ref_p1[powerlevel_set] = (int16_t) param->dcal_ref_p1;
	p_ctrl->config.monitor.dref_p0[powerlevel_set] =     (int16_t) param->dref_p0;
	p_ctrl->config.monitor.dref_p1[powerlevel_set] =     (int16_t) param->dref_p1;

	p_ctrl->config.monitor.dref_quality[powerlevel_set] =
						OPTIC_QUALITY_CALIBRATION;

	if ((p_ctrl->config.debug_mode == false) &&
	    (powerlevel_set == powerlevel_act)) {
		/*@ #FAITHFUL-999zzzzf7 -- same swap as the dbg twin above; see that comment for why our
		   two functions are a DIFFERENT algorithm and not a decomposition of this one.
		   W78 SS16 row 6 gives this site FOUR guards and all four are now present: `a1 != NULL'
		   and `(unsigned)a1[0] < 3' as early returns above (the range one was off by one until
		   999zzzzf5 -- it was an OOB write), and `ctrl+0x77c == 0' (debug OFF) plus
		   `ctrl+0x558 == a1[0]' (the requested level IS the active one) as THIS `if'.
		   ⚠ So unlike the dbg twin the condition is KEPT: there the two gates are early
		   returns, here they are the branch, and W78 SS16.1 warns that the five `mode'/gate
		   sites use three different failure conventions. Falling through returns 0, which is
		   what the oracle returns when either of these two gates fails. */
		return optic_mpd_ota_calibration ( p_ctrl );
	}

	return OPTIC_STATUS_OK;
}

/**
	Reads back the reference codewords Dref and Dcal_ref for P0 and P1 of
	the specified power level.

	Note: Reference codewords are shifted by OPTIC_FLOAT2INTSHIFT_DREF
	      to use integer format.
*/
enum optic_errorcode cal_mpd_ref_codeword_get ( struct optic_device *p_dev,
					        const struct optic_refcw_get_in
					        *param_in,
					        struct optic_refcw_get_out
					        *param_out )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	enum optic_powerlevel powerlevel;

	if ((param_in == NULL) || (param_out == NULL))
		return OPTIC_STATUS_ERR;

	powerlevel = param_in->powerlevel;

	/*@ 999zzzzv getter_index_bound — AN OUT-OF-BOUNDS *READ* FROM AN UNPRIVILEGED IOCTL, and the
	   READ-SIDE TWIN OF A DEFECT ALREADY FIXED ON THE WRITE SIDE. `param_in->powerlevel' comes
	   straight off the ioctl payload and indexed FOUR int32 arrays, each
	   [OPTIC_POWERLEVEL_MAX] = 3 (drv_optic_common.h:1083-1087), with no bound at all. An index
	   past the end leaks adjacent optic_control state back to userland.
	   ⭐ FAITHFUL RESTORATION, not a deviation — the ORACLE HAS THIS CHECK:
	     cal_mpd_ref_codeword_get @0x110b4, `lwl/lwr $17, 0x0/0x3($5)' @0x110d8-0x110dc reads the
	     powerlevel from the packed payload, then `sltiu $2, $17, 0x3' @0x110e0 rejects >= 3.
	   ⛔ HOW THIS WAS MISSED IN 999zzzzp, because the shape will recur: that patch bounded the
	   three SETTERS after a sweep whose pattern was `= *param->' — and this function's parameter
	   is named `param_in', so the sweep never saw it. I published "5 candidate sites, 3 unbounded"
	   as a bounded absence claim with a stated method, and the method was narrower than the
	   question. A re-sweep over `<local> = <anything>-><field>' found **14 candidates, 5 without a
	   visible bound**, of which two were real (this and cal_mpd_offset_get) and one was a false
	   positive (cal_ibiasimod_table_get bounds `param_in->powerlevel' directly rather than the
	   local, so a local-keyed scan cannot see it).
	   ⇒ I swept the WRITE side and never asked about the READ side. A getter leaks; a setter
	   corrupts; both are reachable from the same ioctl surface. */
	/*@ 🔴 999zzzzz1 — CORRECTION TO 999zzzzv, WHICH RETURNED -4001 HERE. THE ORACLE'S GETTERS
	   REJECT WITH -1, NOT -4001, AND THE ASYMMETRY IS THE ORACLE'S OWN:
	     · GETTER `cal_mpd_ref_codeword_get' @0x110b4 — `sltiu $2,$17,0x3' @0x110e0 then
	       `beqz $2, 0x11138', and 0x11138 is `addiu $2,$zero,-0x1' = **-1**. It is the SAME
	       epilogue both NULL checks branch to (`beqz $5' @0x110c8, `beqz $6' @0x110d0), i.e.
	       7.5.1 treats an out-of-range index exactly like a bad pointer in this verb.
	     · SETTER `cal_mpd_gain_set' @0x119b8 — its bound rejects with `addiu $17,$zero,-0xfa1'
	       @0x11a50 = **-4001**.
	   ⇒ Setters reject with -4001, getters with -1. 999zzzzv carried the setter convention over
	   to the getters because the setter trio was fixed first and -4001 was in hand.
	   ⭐⭐ HOW THIS WAS CAUGHT, and it is the reason the tooling work was worth it: `ret_set.py
	   --diff --strong', written the same day from the queued tool-fix note, classifies a row as
	   STRONG when the ORACLE's full return set is all-`const:' — nothing transitive can then
	   produce our constant. Both of these functions surfaced as STRONG within minutes of the
	   feature existing, reading `ours-only const:-4001 | oracle: const:-1, const:0'. The defect
	   was 40 minutes old and in code that had already passed a full gate run, because no gate
	   compares our REJECTION CODE against the oracle's for the same function.
	   ⚠ `cal_mpd_offset_set' (the SETTER, same file) keeps -4001 and must not be swept into this
	   correction — its siblings really do use -4001. */
	if (powerlevel >= OPTIC_POWERLEVEL_MAX)
		return OPTIC_STATUS_ERR;		/*@ -1, oracle @0x11138 */

	memset ( param_out, 0, sizeof(struct optic_refcw_get_out) );

	param_out->dcal_ref_p0 = p_ctrl->config.monitor.dcal_ref_p0[powerlevel];
	param_out->dcal_ref_p1 = p_ctrl->config.monitor.dcal_ref_p1[powerlevel];
	param_out->dref_p0 =     p_ctrl->config.monitor.dref_p0[powerlevel];
	param_out->dref_p1 =     p_ctrl->config.monitor.dref_p1[powerlevel];

	return OPTIC_STATUS_OK;
}

/**
	Sets the reference codewords Dref and Dcal_ref for P0 and P1
	specially for the debug mode. Debug mode can be deaktivated for this.

	Note: Reference codewords are shifted by OPTIC_FLOAT2INTSHIFT_DREF
	      to use integer format.
*/
enum optic_errorcode cal_mpd_dbg_ref_codeword_set ( struct optic_device *p_dev,
					            const struct optic_dbg_refcw
					            *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	/* ⭐ THE SAME DEBUG GATE, and here it changes MORE than the return code: the oracle exits
	   with +4801 BEFORE the four stores, so with debug mode off it leaves config.debug.dcal_ref_*
	   and dref_* untouched. We stored them and then skipped the work — leaving four committed
	   values that nothing applies, and returning 0 as if the request had taken effect.
	   Oracle cal_mpd_dbg_ref_codeword_set: the flag load / `beqz` / `addiu $2,$zero,0x12c1`
	   delay-slot triple is the identical idiom (8 sites module-wide, all `cal_*_dbg_*_set`).
	   ⚠ The `if (debug_mode == true)` below is now redundant on the true path but is KEPT: it
	   guards the two calibration CALLS, and collapsing it would change which of them run on a
	   path the oracle reaches differently. Faithfulness first; tidiness is not a reason to
	   restructure a control-flow shape that has already been matched. */
	if (p_ctrl->config.debug_mode == false)
		return OPTIC_STATUS_CAL_DEBUG_DISABLED;		/* +4801 */

	/*@ #FAITHFUL-999zzzzzzzzzzi2 (W381 item 4): 7.5.1 TRUNCATES THE WIRE WORDS TO 16 BITS HERE. Oracle
	   cal_mpd_dbg_ref_codeword_set @0x11b74 reads each field as a full 32-bit word (`lwl/lwr' at
	   +0x0/+0x4/+0x8/+0xc) and stores it with `sh' to 0x718/0x71a/0x71c/0x71e (@0x11b94, 0x11ba0,
	   0x11bac, and 0x11bbc in the tail-call delay slot); every later read is `lh'. The cast reproduces
	   that value in our int32 members: a wire value outside int16 now behaves as on stock. */
	p_ctrl->config.debug.dcal_ref_p0 = (int16_t) param->dcal_ref_p0;
	p_ctrl->config.debug.dcal_ref_p1 = (int16_t) param->dcal_ref_p1;
	p_ctrl->config.debug.dref_p0 =     (int16_t) param->dref_p0;
	p_ctrl->config.debug.dref_p1 =     (int16_t) param->dref_p1;

	/*@ #FAITHFUL-999zzzzf7 -- the oracle TAIL-CALLS optic_mpd_ota_calibration here, and it is
	   UNCONDITIONAL at this point.  W78 SS16 row 5: the only two guards are `a1 != NULL' and
	   `ctrl+0x77c != 0' (cal-debug ON), and BOTH are already enforced above as early returns
	   (-1 and +4801).  So the inner `if (debug_mode == true)' that used to wrap the calls was
	   redundant, and removing it moves us TOWARDS the oracle's shape, not away from it.
	   The four stores stay BEFORE the call, which is also what the oracle does (4x `sh' into
	   ctrl+0x718/71a/71c/71e from a1[0x00/04/08/0c], all pre-call).
	   🔴 WHAT WE USED TO RUN HERE IS A DIFFERENT ALGORITHM, NOT A DECOMPOSITION OF THIS ONE.
	   Measured with re_callees on both sides: optic_mpd_calibrate_level +
	   optic_mpd_codeword_calc share ZERO callees with optic_mpd_ota_calibration (ours:
	   gainctrl_set x3 / dac_level_search x2 / powerlevel2gainbank / offset_cancel /
	   rogue_int_set under its own dac_lock; the oracle's: set+reset_calibration_mode /
	   bfd_calibration_set x2 / cfr_calibration / mpd_calibration / p_calibration x2).
	   Neither of ours exists in the oracle at all (`readelf -sW' = ABSENT for both), so they
	   are 4.5.0 scaffolding and this is a genuine algorithm SWAP.
	   ⚠ IT IS SLOW BY DESIGN: the callee holds IFXOS mutex ctrl+0x108 across four
	   calibrations whose optic_ll_mpd_* sweeps busy-wait for minutes (W59 SS10.1).  That is
	   acceptable HERE because this is a user-initiated ioctl on a sleepable path, and it is
	   what stock does.  ⛔ It is NOT acceptable from the 1000 ms timer callback itself (softirq):
	   the timer site (timer 2) is wired through a workqueue instead — optic_timer_handler queues
	   optic_ota_recal_work_fn (drv_optic_linux.c, 999zzzzzzzzzze2). */
	return optic_mpd_ota_calibration ( p_ctrl );
}

/**
	Reads back the reference codewords Dref and Dcal_ref for P0 and P1
	specially of the debug mode. Debug mode can be deaktivated for this.

	Note: Reference codewords are shifted by OPTIC_FLOAT2INTSHIFT_DREF
	      to use integer format.
*/
enum optic_errorcode cal_mpd_dbg_ref_codeword_get ( struct optic_device *p_dev,
					            struct optic_dbg_refcw
					            *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	struct optic_config_debug *debug = &(p_ctrl->config.debug);

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	memset ( param, 0, sizeof(struct optic_dbg_refcw) );

	/*@ #FAITHFUL-PORT(473 int16 cells) — 999zzzzzzzzzzl8, W606 §0x11154: 7.5.1 reports the four
	   DEBUG cells unconditionally, sign-extended (`lh 0x718/0x71a/0x71c/0x71e` @0x11180-0x111a8);
	   its only branch is the NULL test. Ours fell back to the per-powerlevel monitor value
	   whenever a debug cell was 0 — i.e. always with debug mode off — a 4.5.0 residue. */
	param->dcal_ref_p0 = debug->dcal_ref_p0;
	param->dcal_ref_p1 = debug->dcal_ref_p1;
	param->dref_p0 =     debug->dref_p0;
	param->dref_p1 =     debug->dref_p1;

	return OPTIC_STATUS_OK;
}

/**
	Sets the TIA offset and P1 offset delta for the specified power level
	or the global setting (used for coarse/fine ratio calculation).
	Offsets can be measured by driver by offset cancellation.

	Note: Offset values are not shifted to use integer format.
*/
enum optic_errorcode cal_mpd_offset_set ( struct optic_device *p_dev,
					      const struct optic_tia_offset_set
					      *param )
{
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	struct optic_calibrate *cal = &(p_ctrl->calibrate);
	enum optic_powerlevel powerlevel = p_ctrl->calibrate.powerlevel;
	enum optic_gainbank gainbank, gainbank_active;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	gainbank =  param->gainbank;

	/*@ 🔴 999zzzzp #FAITHFUL-DEVIATION(gainbank bound) — THE ORACLE HAS NO CHECK HERE AND THAT IS
	   THE BUG. cal_mpd_offset_set @0x11bf0 loads the gainbank (`lwl/lwr' @0x11bfc/0x11c08) and
	   indexes six u16 arrays straight off it (`sll $2,$3,0x1' / `addu $2,$4,$2' /
	   `sh $6,0x4f0($2)' @0x11c14-0x11c1c); no `sltiu' exists anywhere in its 196-byte span. So an
	   unprivileged ioctl can walk past ctrl+0x4f0 in stock. We bound to OUR OWN array and return
	   the oracle's own -4001 — the code its two siblings use for exactly this rejection.
	   ⛔ Do NOT remove this to "match stock": that restores an attacker-reachable out-of-bounds
	   kernel write. ⚠ Bound is OPTIC_GAINBANK_MAX (4), not 3: stock accepts 3 here, so rejecting
	   it would be a second divergence rather than the minimal one. */
	if (gainbank >= OPTIC_GAINBANK_MAX)
		return OPTIC_STATUS_POOR;

	ret = optic_powerlevel2gainbank ( powerlevel, &gainbank_active );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	cal->dac_offset_tia_c[gainbank] =      param->mpd_offset_coarse;
	cal->dac_offset_tia_f[gainbank] =      param->mpd_offset_fine;
	/* 999o — the P0 delta.  THIS IS THE WRITER THAT MAKES THE READ IN
	   optic_mpd_codeword_set NON-VACUOUS; see the patch header. */
	cal->dac_offset_delta_p0_c[gainbank] = param->delta_offset_p0_coarse;
	cal->dac_offset_delta_p0_f[gainbank] = param->delta_offset_p0_fine;
	cal->dac_offset_delta_p1_c[gainbank] = param->delta_offset_p1_coarse;
	cal->dac_offset_delta_p1_f[gainbank] = param->delta_offset_p1_fine;

	if ((p_ctrl->config.debug_mode == false) &&
	    (gainbank == gainbank_active)) {
		ret = optic_mpd_tia_offset_set ( p_ctrl, gainbank );
		if (ret != OPTIC_STATUS_OK)
			return ret;
	}

	return OPTIC_STATUS_OK;
}

/**
	Reads back the TIA offset and P1 offset delta of the specified
	powerlevel or the global setting (used for coarse/fine ratio
	calculation).
	Offsets can be measured by driver by offset cancellation.

	Note: Offset values are not shifted to use integer format.
*/
enum optic_errorcode cal_mpd_offset_get ( struct optic_device *p_dev,
					      const struct
					      optic_tia_offset_get_in
					      *param_in,
					      struct optic_tia_offset_get_out
					      *param_out )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	struct optic_calibrate *cal = &(p_ctrl->calibrate);
	enum optic_gainbank gainbank;

	if ((param_in == NULL) || (param_out == NULL))
		return OPTIC_STATUS_ERR;

	gainbank = param_in->gainbank;

	/*@ 🔴 999zzzzv #FAITHFUL-DEVIATION(gainbank bound) — SECOND SITE. Same out-of-bounds READ
	   from an unprivileged ioctl: `param_in->gainbank' indexed SIX int16 arrays, each
	   [OPTIC_GAINBANK_MAX] = 4 (drv_optic_common.h:558), unbounded.
	   ⛔ AND THE ORACLE HAS NO CHECK HERE EITHER — `cal_mpd_offset_get' @0x111d0 (192 B) contains
	   **zero `sltiu' instructions** in its whole span, exactly like its setter twin
	   `cal_mpd_offset_set' @0x11bf0. So this is the same sanctioned deviation as 999zzzzp's third
	   site: bound to OUR OWN array. The setter returns -4001; this getter returns -1 (see the
	   999zzzzz1 note below) — DEVIATIONS A2.
	   ⚠ Contrast with its sibling `cal_mpd_ref_codeword_get' immediately above, where the oracle
	   DOES bound (`sltiu $2,$17,0x3' @0x110e0) — so 7.5.1 is inconsistent between two adjacent
	   getters in the same file, and the faithful answer differs per function. Do not generalise
	   either way from one of them.
	   ⛔ Do NOT remove this to "match stock": that restores an attacker-reachable out-of-bounds
	   read. In-range behaviour is identical.
	   ⚠ 999zzzzz1: the CODE changed from -4001 to -1 — see the note in cal_mpd_ref_codeword_get.
	   Stock has no bound here at all, so any code we return is ours-only; -1 is the one this
	   function's oracle copy actually emits (its set is {-1, 0}), so it is the minimal
	   divergence rather than introducing a value the verb never produces. */
	if (gainbank >= OPTIC_GAINBANK_MAX)
		return OPTIC_STATUS_ERR;		/* -1, the code this verb's oracle set contains */

	memset ( param_out, 0, sizeof(struct optic_tia_offset_get_out) );

	param_out->mpd_offset_coarse =    cal->dac_offset_tia_c[gainbank];
	param_out->mpd_offset_fine =      cal->dac_offset_tia_f[gainbank];
	param_out->delta_offset_p0_coarse = cal->dac_offset_delta_p0_c[gainbank];
	param_out->delta_offset_p0_fine =   cal->dac_offset_delta_p0_f[gainbank];
	param_out->delta_offset_p1_coarse = cal->dac_offset_delta_p1_c[gainbank];
	param_out->delta_offset_p1_fine =   cal->dac_offset_delta_p1_f[gainbank];

	return OPTIC_STATUS_OK;
}

/**
	Sets the TIA offset and P1 offset delta specially for the debug mode.
	Offsets can be measured by driver via offset cancellation.

	Note: Offset values are not shifted to use integer format.
*/
enum optic_errorcode cal_mpd_dbg_offset_set ( struct optic_device *p_dev,
					          const struct
					          optic_dbg_tia_offset *param )
{
	/*@ #FAITHFUL-FIX(unused locals): vestigial declarations nothing reads. An unused local is
	   already optimised away, so removing them is codegen-neutral. */
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	struct optic_calibrate *cal = &(p_ctrl->calibrate);

	if (param == NULL)
		return OPTIC_STATUS_ERR;		/*@ -1, oracle @0x11d50 */

	/*@ 999v — THE DEBUG GATE.  #FAITHFUL-PORT 7.5.1 cal_mpd_dbg_offset_set @0x11cb4 (168 B).
	   ⚠ IT MUST SIT BEFORE THE SIX STORES.  The oracle exits on !debug having written NOTHING:
	       11cc0: lw    $4, 0x77c($6)     ; config.debug_mode
	       11cc4: beqz  $4, 0x11d54       ; -> the shared `jr $ra`
	       11cc8: addiu $2, $zero, 0x12c1 ; +4801  <-- the beqz's DELAY SLOT
	     The 4801 load is UNCONDITIONAL (delay slot) and is harmlessly clobbered by the
	     `lbu $2,0x0($5)` at 0x11ccc on the fall-through, so the net semantics are exactly
	     `if (!debug) return +4801;`.  Do not "tidy" it into an if/else that skips the load.

	   🔴 TWO USERLAND-VISIBLE DIVERGENCES FIXED, BOTH REACHABLE IN THE NORMAL DEBUG-OFF STATE:
	     (1) we returned 0 where stock returns +4801, so "applied" and "ignored, debug is off"
	         were indistinguishable to stock omcid/ocal, which read the numbers;
	     (2) we wrote all six dbg_* shadows anyway.  The oracle leaves them UNTOUCHED.

	   ⭐ THIS IS THE SAME DEFECT ALREADY FIXED ON THE SIBLING VERB ABOVE
	     (cal_mpd_dbg_gain_set — see its comment).  That comment predicted this row:
	     *"the family is wider than recorded"*.  This verb is the second consumer of the +4801
	     member patch 997 added; nothing new had to be built. */
	if (p_ctrl->config.debug_mode == false)
		return OPTIC_STATUS_CAL_DEBUG_DISABLED;	/*@ +4801, oracle @0x11cc8 */

	cal->dbg_dac_offset_tia_c =      param->mpd_offset_coarse;
	cal->dbg_dac_offset_tia_f =      param->mpd_offset_fine;
	cal->dbg_dac_offset_delta_p0_c = param->delta_offset_p0_coarse;
	cal->dbg_dac_offset_delta_p0_f = param->delta_offset_p0_fine;
	cal->dbg_dac_offset_delta_p1_c = param->delta_offset_p1_coarse;
	cal->dbg_dac_offset_delta_p1_f = param->delta_offset_p1_fine;

	/*@ 999v — UNCONDITIONAL, AND A TAIL CALL.  The oracle's @0x11d48 is `j
	   optic_mpd_tia_offset_set` with the sixth store (`sh $2,0x53c($6)`) in its DELAY SLOT, so
	   the call is not guarded by anything and the callee's return value IS this function's.
	   The `if (debug_mode == true)` wrapper that used to be here was redundant the moment the
	   gate above existed, and it was never in the oracle.

	   ⚠⚠ OPTIC_GAINBANK_MAX (4) IS A ONE-PAST-THE-END INDEX AND THAT IS DELIBERATE — it is our
	     spelling of the oracle's `addiu $5,$zero,0xff` @0x11cec.  Neither value is ever used as
	     an index, because optic_mpd_tia_offset_set RE-TESTS config.debug_mode (drv_optic_mpd.c:3025)
	     and takes the dbg_* arm, which ignores the argument entirely.  With the gate above, the
	     flag is provably set here, so the `cal->dac_offset_tia_c[gainbank]` arm at :3029 is
	     unreachable from this call site.
	     ⛔ DO NOT "fix" the sentinel to a real gainbank, and DO NOT remove the callee's re-test —
	       that re-test is now the ONLY thing standing between this and an OOB read.  Same hazard
	       class as #171, where a verbatim port would have OOB-read a 6-element array. */
	return optic_mpd_tia_offset_set ( p_ctrl, OPTIC_GAINBANK_MAX );
}

/**
	Reads back the TIA offset and P1 offset delta specially of
	the debug mode.
	Offsets can be measured by driver via offset cancellation.

	Note: Offset values are not shifted to use integer format.
*/
enum optic_errorcode cal_mpd_dbg_offset_get ( struct optic_device *p_dev,
					          struct optic_dbg_tia_offset
					          *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	struct optic_calibrate *cal = &(p_ctrl->calibrate);

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	memset ( param, 0, sizeof(struct optic_dbg_tia_offset) );

	param->mpd_offset_coarse =    cal->dbg_dac_offset_tia_c;
	param->mpd_offset_fine =      cal->dbg_dac_offset_tia_f;
	param->delta_offset_p0_coarse = cal->dbg_dac_offset_delta_p0_c;
	param->delta_offset_p0_fine =   cal->dbg_dac_offset_delta_p0_f;
	param->delta_offset_p1_coarse = cal->dbg_dac_offset_delta_p1_c;
	param->delta_offset_p1_fine =   cal->dbg_dac_offset_delta_p1_f;

	return OPTIC_STATUS_OK;
}

/**
	Starts the offset cancellation.
	In case of debug mode: TIA offset and P1 offset delta are measured
	for corresponding debug TIA gain / calibration current.
	In case of normal mode: TIA offset and P1 offset delta are measured
	for all 3 power level and the global TIA gain / calibration current
	(global offset is used for coarse/fineratio calculation)

	Note: In normal mode offset cancellation is always followed by
	      new DAC level configuration, so offset cancellation don't
	      care about recovering level DAC.
	      Therefore calibration/debug start of offset cancellation have
	      to recover DAC level setting.
	Note: All MPD DAC accessing routines have to block access via dac_lock!
*/
enum optic_errorcode cal_mpd_offset_find ( struct optic_device *p_dev )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;

	/*@ #FAITHFUL-999zzzzf8 -- 7.5.1's cal_mpd_offset_find is FRAMELESS WITH ONE CALLEE TOTAL:
	   a single mode gate and then a TAIL CALL into optic_mpd_ota_calibration, whose value is
	   propagated. Measured both sides with re_callees:
	       oracle: { optic_mpd_ota_calibration x1 }               (W78 SS16 row 1)
	       ours:   { optic_mpd_offset_cancel, optic_ll_mpd_rogue_int_set x2, optic_debug_print }
	   => the whole body was 4.5.0 scaffolding. optic_mpd_offset_cancel is NOT the oracle's
	   offset-find algorithm -- the OTA sequence IS the offset find, which is why the oracle's
	   verb of this name simply calls it.

	   THE ROGUE-INTERRUPT BRACKET IS NOT LOST, IT MOVES TO WHERE THE ORACLE KEEPS IT, and this
	   was checked on BOTH sides before deleting it (the producer/consumer rule):
	     oracle optic_ll_set_calibration_mode   -> optic_ll_mpd_rogue_int_set   (mask)
	     oracle optic_ll_reset_calibration_mode -> optic_ll_mpd_rogue_int_set   (restore)
	     OURS   optic_ll_set_calibration_mode   -> optic_ll_mpd_rogue_int_set   (mask)
	     OURS   optic_ll_reset_calibration_mode -> optic_ll_mpd_rogue_int_set   (restore)
	   Both brackets are the balanced pair W59 SS9.5 decoded (IRQ 56), and optic_mpd_ota_calibration
	   takes exactly that bracket. So the masking becomes automatic at ALL of the callee's sites
	   instead of hand-rolled at this one. It is NOT inside the three sub-calibrations
	   (cfr/mpd/p all report 0 calls) -- it is in the bracket, one level further down.

	   THE MODE GATE IS TIGHTENED, same class as 999zzzzf5's off-by-one: the oracle tests
	   ctrl+0x5fc == 2, which is EXACTLY OPTIC_BOSA, while ours tested == OPTIC_OMU and so also
	   admitted OPTIC_NOMODE (0) and OPTIC_BOSA_2 (3). enum optic_manage_mode is
	   { OPTIC_NOMODE=0, OPTIC_OMU=1, OPTIC_BOSA=2, OPTIC_BOSA_2=3 }.
	   The OPTIC_DEBUG_ERR on the reject path is DELETED because the oracle has ONE callee total
	   and no print; the arm already returns -1, so the print was print-only (debug_print_arm's
	   inert class), not an input validation being dropped.
	   This is an ioctl (cal slot 38), i.e. a sleepable user-initiated path, which is what makes it
	   safe to admit the callee's multi-minute mutex-held sweeps here. The TIMER site runs the same
	   callee from a workqueue (optic_ota_recal_work_fn, drv_optic_linux.c), never in softirq. */
	if (p_ctrl->config.mode != OPTIC_BOSA)
		return OPTIC_STATUS_ERR;		/* -1, the oracle's guard-fail literal */

	return optic_mpd_ota_calibration ( p_ctrl );
}
/**
	Sets the level DAC codeword for P0 or P1 level DAC.
	Level DAC codewords can be measured by driver via MPD calibration.

	Note: codewords are shifted by OPTIC_FLOAT2INTSHIFT_DREF
	      to use integer format.
	Note: All MPD DAC accessing routines have to block access via dac_lock!
*/
enum optic_errorcode cal_mpd_level_set ( struct optic_device *p_dev,
					 const struct optic_level_set *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	enum optic_errorcode ret;
	bool p0;

	/*@ #FAITHFUL-PORT 7.5.1 cal_mpd_level_set (slot 39). The oracle narrows the 32-bit wire
	   value to 16 bits on the way in — `sh $2,0x5b0($16)` / `sh $2,0x5b2($16)` — so
	   ctrl+0x5b0/0x5b2 hold only the low half.
	   Our backing store is int32_t (gate 2gj/C4 pins the optic_control layout after it), and
	   it always holds the SIGN-EXTENDED 16-bit value: every writer narrows — this one, the
	   `+4` accumulator in optic_mpd_p0_correct (999zzzzzzzzzzl9992), optic_mpd_p_calibration,
	   the optic_mpd_init seed, the reset — and every reader narrows too. */
	/* 999zzzzzzzzzzl8: the store narrows to 16 bits here, as the oracle's `sh`
	   does, so optic_mpd_codeword_set sees the sign-extended low half the oracle's
	   `lh 0x5b0/0x5b2` sees. */ /*@ W607 §0x11d5c */
	switch (param->level_select) {
	case 0:
		p_ctrl->calibrate.digit_codeword_p0 = (int16_t) param->mpd_target;
		p0 = true;
		break;
	case 1:
		p_ctrl->calibrate.digit_codeword_p1 = (int16_t) param->mpd_target;
		p0 = false;
		break;
	default:
		return OPTIC_STATUS_POOR;
	}

	if (IFXOS_MutexGet(&p_ctrl->access.dac_lock) != IFX_SUCCESS)
		return OPTIC_STATUS_ERR;

	ret = optic_mpd_codeword_set ( p_ctrl, p0 );

	IFXOS_MutexRelease(&p_ctrl->access.dac_lock);

	return ret;
}

/**
	Reads back the level DAC codeword of P0 or P1 level DAC.
	Level DAC codewords can be measured by driver via MPD calibration.

	Note: codewords are shifted by OPTIC_FLOAT2INTSHIFT_DREF
	      to use integer format.
*/
enum optic_errorcode cal_mpd_level_get ( struct optic_device *p_dev,
					 const struct optic_level_get_in
					 *param_in,
					 struct optic_level_get_out
					 *param_out )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	uint8_t level_select;
	/*@ 999w — the gain-correction cells are powerlevel-indexed now.  The oracle loads the
	   same field into $4 at @0x11478, in the NULL check's delay slot. */
	uint8_t pl = p_ctrl->calibrate.powerlevel;

	/*@ 999w — THIS TESTED `param_in` TWICE.  param_out was never checked and is memset two
	   lines below, so a NULL param_out was a kernel NULL deref, not an error return.  The
	   oracle checks BOTH: `beqz $5,0x115a0` @0x11474 then `beqz $6,0x115a0` @0x1147c. */
	if ((param_in == NULL) || (param_out == NULL))
		return OPTIC_STATUS_ERR;

	level_select = param_in->level_select;

	memset ( param_out, 0, sizeof(struct optic_level_get_out) );

	/*@ #FAITHFUL-PORT 7.5.1 cal_mpd_level_get (slot 40), all FOUR output fields.
	   ⚠ The oracle reads mpd_target/mpd_actual with `lh` = SIGN-EXTENDED from 16-bit ctrl
	   storage and widens to int32 on the wire. The (int16_t) cast below reproduces exactly
	   that: it truncates our still-32-bit accumulator to the 16 bits the oracle keeps, then
	   the assignment to int32_t sign-extends. Dropping the cast would report values stock
	   cannot produce.
	   ⚠ mpd_actual and variation are ALWAYS 0 — their only oracle writer is ORACLE-DEAD
	   (see drv_optic_common.h). Reporting 0 is stock parity, confirmed on the bench.
	   ⭐ 999w — THE DEBUG ARM IS NOW PRESENT.  It was previously omitted with the note
	   "matching our existing behaviour"; the two shadow cells it needs (ctrl+0x544/0x546)
	   simply did not exist until this patch.  Oracle, verified in the .ko:
	       114d0: lw   $2, 0x77c($3)     ; config.debug_mode
	       114d4: beqz $2, 0x114f0       ; -> the non-debug arm
	       114dc: lhu  $2, 0x544($3)     ; the DEBUG shadow, a plain scalar
	   and the non-debug arm @0x114f0-0x114f8 reads `0x6($4)` after `sll $4,$4,1` /
	   `addu $4,$3,$4` with $4 biased by 0x290 in the beqz's delay slot @0x114d8
	   ⇒ ctrl + 0x520 + 0x6 + 2*pl = ctrl+0x526 + 2*pl = gain_correct_p0[pl].
	   ⚠ CAL_TABLE_34_67_WIRE_LAYOUT §slot 40 records this read as ctrl+0x524, which cannot
	     be a gain-correction source and had a recheck owed against it.  Resolved here: the
	     spec dropped the `lhu`'s +0x6 displacement.  0x526 is correct. */
	switch (level_select) {
	case 0:
		param_out->gain_correction = (p_ctrl->config.debug_mode == true)
			? p_ctrl->calibrate.dbg_gain_correct_p0
			: p_ctrl->calibrate.gain_correct_p0[pl];
		param_out->mpd_target =
			(int16_t) p_ctrl->calibrate.digit_codeword_p0;
		param_out->mpd_actual = p_ctrl->calibrate.mpd_actual_p0;
		param_out->variation  = p_ctrl->calibrate.variation_p0;
		break;
	case 1:
		param_out->gain_correction = (p_ctrl->config.debug_mode == true)
			? p_ctrl->calibrate.dbg_gain_correct_p1
			: p_ctrl->calibrate.gain_correct_p1[pl];
		param_out->mpd_target =
			(int16_t) p_ctrl->calibrate.digit_codeword_p1;
		param_out->mpd_actual = p_ctrl->calibrate.mpd_actual_p1;
		param_out->variation  = p_ctrl->calibrate.variation_p1;
		break;
	default:
		return OPTIC_STATUS_POOR;
	}

	return OPTIC_STATUS_OK;
}

/**
	Starts the MPD calibration to calculate and set P0 and P1 level DAC
	codewords.
	Starting with offset cancelation (like in internal flow) is optional.

	Note: All MPD DAC accessing routines have to block access via dac_lock!
	      This is covered by internal routine optic_ll_mpd_calibrate()
*/
enum optic_errorcode cal_mpd_level_find ( struct optic_device *p_dev,
				          const struct optic_level_find_in
					  *param_in,
					  struct optic_level_find_out
					  *param_out )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	enum optic_errorcode ret;
	uint32_t offset_cancellation, tia_input, burst;
	int16_t p0_coarse = 0, p0_fine = 0, p1_coarse = 0, p1_fine = 0;
	int16_t d_p0_c, d_p0_f, d_p1_c, d_p1_f;
	uint16_t cfr_p0, cfr_p1, corr;
	uint8_t pl = p_ctrl->calibrate.powerlevel;

	/*@ #FAITHFUL 999zzzk — SLOT 41 IS A DIFFERENT FUNCTION IN 7.5.1, not a smaller one.
	   Table row, read from .rodata+0x137c with its relocations:
	     id 0xc00cd029 · size_in 0x0c · size_out 0x04 · handler cal_mpd_level_find
	   IN  = { uint32_t offset_cancellation, uint32_t tia_input, uint32_t burst }
	   OUT = { int16_t level_p0, int16_t level_p1 }
	   We carried the 4.5.0 { bool, bool calibrate_p0, bool calibrate_p1 } = 3 bytes, and
	   the two callee sets have an EMPTY intersection. On BIG-ENDIAN our three bools read
	   the HIGH bytes of the single 32-bit offset_cancellation, so a stock {1,0,2} call
	   arrived as {0,0,0} — a plausible no-op, silently.

	   THE CORRECTION TRIPLES ARE READ BEFORE THE MODE GATE, as the oracle does
	   (@0x11e38-0x11ea0, both arms, ahead of the `lw $3,0x5fc($16)` @0x11ea4). */
	if (p_ctrl->config.debug_mode == true) {
		d_p0_c = p_ctrl->calibrate.dbg_dac_offset_delta_p0_c;
		d_p0_f = p_ctrl->calibrate.dbg_dac_offset_delta_p0_f;
		cfr_p0 = p_ctrl->calibrate.dbg_ratio_p0;
		d_p1_c = p_ctrl->calibrate.dbg_dac_offset_delta_p1_c;
		d_p1_f = p_ctrl->calibrate.dbg_dac_offset_delta_p1_f;
		cfr_p1 = p_ctrl->calibrate.dbg_ratio_p1;
	} else {
		d_p0_c = p_ctrl->calibrate.dac_offset_delta_p0_c[pl];
		d_p0_f = p_ctrl->calibrate.dac_offset_delta_p0_f[pl];
		cfr_p0 = p_ctrl->calibrate.ratio_p0[pl];
		d_p1_c = p_ctrl->calibrate.dac_offset_delta_p1_c[pl];
		d_p1_f = p_ctrl->calibrate.dac_offset_delta_p1_f[pl];
		cfr_p1 = p_ctrl->calibrate.ratio_p1[pl];
	}

	/*@ THE MODE GATE, and it precedes every wire access. Oracle @0x11ea4-0x11eb0:
	   `lw $3,0x5fc($16)` / `bne $3,$2(=2)` -> 0x11ffc with `addiu $2,$zero,-1` in the
	   DELAY SLOT, so the return is the literal -1. We had no gate at all. */
	if (p_ctrl->config.mode != OPTIC_BOSA)
		return OPTIC_STATUS_ERR;

	/*@ 🔴 LATCH ALL THREE INPUTS BEFORE THE memset. param_in == param_out on the IOCTL
	   path — optic_ll_copy @0x1aad0-0x1aae4 passes p_dev->io_buf as BOTH — and the
	   4-byte clear of the output lands exactly on offset_cancellation. The oracle issues
	   its three lwl/lwr pairs @0x11eb4-0x11ec8 ahead of its four `sb $zero`
	   @0x11ecc-0x11edc, i.e. IT ALIASES TOO and survives by latching first.
	   ⛔ The CLI path passes two DISTINCT buffers, so a regression here PASSES via
	     `calmlf` and breaks only the ioctl. Do not reorder these three lines, and do NOT
	     "fix" the dispatcher — the aliasing is the oracle's own contract. */
	offset_cancellation = param_in->offset_cancellation;
	tia_input           = param_in->tia_input;
	burst               = param_in->burst;

	memset ( param_out, 0, sizeof(struct optic_level_find_out) );

	/*@ ✅ THE OFFSET-CANCELLATION PRE-STEP IS PORTED AND WIRED — corrected 2026-09-02.
	   This block used to read "NOT PORTED YET … optic_mpd_ota_calibration (oracle @0xb5b4,
	   224 B) and its callee optic_mpd_p_calibration (@0xaf44, 1648 B) are both ABSENT with
	   written PORT-PENDING verdicts".  Measured: both are DEFINED in our build, and
	   `re_callees` gives this function the IDENTICAL 4-name callee multiset on both sides
	   ({optic_ll_mpd_cf_to_level x2, optic_mpd_ota_calibration, optic_mpd_actual_levels,
	   optic_debug_print}), so the call below is present and the verdicts it cited are gone.
	   ⭐ The oracle PRINTS and SWALLOWS its result (@0x11ee8 `beqz`, and the print arm falls
	   through to 0x11f00), so no caller can observe the callee's code in `ret`.
	   ⛔ NEVER from atomic context: it holds a mutex across cfr_calibration's
	     minutes-long sweeps. */
	/*@ #FAITHFUL-999zzzzf6 -- ACTIVATED.  optic_mpd_ota_calibration has landed (264 B, all eight items of
	   W59 SS11.4 including the ctrl+0x576 <- ctrl+0x574 snapshot on the success path).
	   W78 SS16 row 11 confirms BOTH guards and the return handling:
	     guard  = `ctrl+0x5fc == 2' AND `in[0x00] != 0'
	   -- the mode half is already enforced above (`!= OPTIC_BOSA' -> -1, added earlier),
	   and `in[0x00]' IS offset_cancellation, so this block supplies the second half.
	   🔴 THE RETURN IS PRINTED AND DISCARDED, AND THAT IS DELIBERATE.  The oracle does
	   `beqz $2' then optic_debug_print(2, "MPD OTA calibration failed! (%d)", ret) and
	   FALLS THROUGH -- $2 is dead at 0x11f00 and execution continues into
	   optic_mpd_actual_levels.  W78 SS16.2: only two of the twelve callers destroy the
	   callee's code this way, and making this one propagate would ADD an error path
	   7.5.1 does not have.  So `ret' is deliberately overwritten by the next call.
	   ⛔ NEVER FROM ATOMIC CONTEXT: the callee holds IFXOS mutex ctrl+0x108 across
	   cfr_calibration's minutes-long sweeps (W59 SS10.1).  This is an ioctl path, which
	   is sleepable; the TIMER path runs the callee from a workqueue (optic_ota_recal_work_fn). */
	if (offset_cancellation != 0) {
		ret = optic_mpd_ota_calibration ( p_ctrl );
		if (ret != OPTIC_STATUS_OK)
			OPTIC_DEBUG_ERR("MPD OTA calibration failed! (%d)", ret);
	}

	ret = optic_mpd_actual_levels ( p_ctrl, tia_input, burst,
					&p0_coarse, &p0_fine,
					&(param_out->level_p0),
					&p1_coarse, &p1_fine,
					&(param_out->level_p1) );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	/*@ SENTINEL PAIR TEST — -4317 only when NEITHER level was found. Oracle
	   @0x11f40-0x11f6c, where `addiu $3,$zero,-0x10dd` seeds -4317 and `movn $3,$zero,$4`
	   clears it as soon as either channel is valid. */
	ret = OPTIC_STATUS_OK;
	if (!OPTIC_LEVEL_IS_VALID(param_out->level_p0) &&
	    !OPTIC_LEVEL_IS_VALID(param_out->level_p1))
		ret = OPTIC_STATUS_MPD_LEVEL_NOT_FOUND;

	/*@ RANGE TEST + CORRECTION, per channel. See OPTIC_LEVEL_IN_CORRECTION_RANGE.
	   ⚠ The `ret` bookkeeping below LOOKS like it can lose -4317 and cannot: -4317
	   requires BOTH levels to be sentinels, and a sentinel always FAILS the range test,
	   so neither correction block runs on that path. That is the oracle's own reasoning
	   for letting cf_to_level's 0 overwrite $3 @0x11f98/@0x11fb8. */
	if (OPTIC_LEVEL_IN_CORRECTION_RANGE(param_out->level_p0)) {
		enum optic_errorcode c;
		int16_t lvl = 0;
		c = optic_ll_mpd_cf_to_level ( d_p0_c, d_p0_f, cfr_p0, &lvl );
		if (c != OPTIC_STATUS_OK)
			return c;
		corr = (uint16_t) lvl;
		param_out->level_p0 =
			(int16_t)((uint16_t)param_out->level_p0 - corr);
	}
	if (OPTIC_LEVEL_IN_CORRECTION_RANGE(param_out->level_p1)) {
		enum optic_errorcode c;
		int16_t lvl = 0;
		c = optic_ll_mpd_cf_to_level ( d_p1_c, d_p1_f, cfr_p1, &lvl );
		if (c != OPTIC_STATUS_OK)
			return c;
		corr = (uint16_t) lvl;
		param_out->level_p1 =
			(int16_t)((uint16_t)param_out->level_p1 - corr);
	}

	return ret;
}

/**
	Sets the coarse/fine ratio of the MPD OTA offset DAC and the P0/P1 level DAC, for
	the transmit power level given in the payload.

	Note: codewords are shifted by OPTIC_FLOAT2INTSHIFT_COARSEFINERATIO
	      to use integer format.
*/
enum optic_errorcode cal_cfratio_set ( struct optic_device *p_dev,
				       const struct optic_cfratio_set
				       *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	uint32_t pl;

	/*@ 999x — THE ORACLE GUARDS THIS.  cal_cfratio_set @0x108e0 opens with
	   `beqz $5, 0x1093c` and returns -1 (`addiu $2,$zero,-0x1` @0x10940).
	   ⚠ Its NEIGHBOUR cal_mpd_powersave_set has NO such guard and we correctly do not
	     add one there.  Two adjacent verbs, two conventions — do not normalise them. */
	if (param == NULL)
		return OPTIC_STATUS_ERR;		/*@ -1, oracle @0x10940 */

	/*@ ⚠⚠ THE POWER LEVEL COMES FROM THE WIRE, NOT FROM calibrate.powerlevel.
	     @0x108e8 `lwl $2,0x0($5)` + @0x108f4 `lwr $2,0x3($5)` is an unaligned 32-bit
	     load of wire bytes 0..3; @0x10900 `sll $3,$2,0x1` / @0x10904 `addu $3,$4,$3`
	     then forms ctrl + 2*pl, and all three stores use that $3.
	   🔴 THIS IS 2 OF ONLY 4 SITES IN THE WHOLE DRIVER THAT INDEX 0x514/0x51a/0x520 BY
	     ANYTHING OTHER THAN THE ACTIVE LEVEL (the other 2 are cal_cfratio_get).  The 31
	     remaining references use ctrl+0x558 = calibrate.powerlevel — which is also why
	     there is deliberately no accessor macro for these arrays: one that folded in
	     calibrate.powerlevel would be correct at 31 sites and SILENTLY WRONG at these 4. */
	pl = (uint32_t) param->pl;

	/*@ 🔴 BENCH_DEVIATION — NOT ORACLE-FAITHFUL, and consistent with 999z's slots 62/63.
	   The oracle applies NO bound (verified absence across 3 sites in this family) and
	   writes out of bounds for pl > 2.  `pl` is a full 32-bit wire value, so ctrl + 2*pl
	   reaches anywhere in the 4 GB space — an arbitrary kernel WRITE primitive from an
	   ioctl.  We reject instead.
	   COST, stated: stock returns 0 for pl > 2 (having mis-stored); we return -4001.
	   RE-EVAL TRIGGER: any stock userland capture issuing FIO_CAL_CFRATIO_SET with
	   pl > 2 and depending on the 0.
	   ⭐ The literal is this family's OWN: OPTIC_STATUS_POOR = -4001 is exactly the
	     -0xfa1 that the sibling range check cal_mpd_dbg_cal_current_set @0x108b0
	     returns.  ⛔ NOT -5 / VALUE_RANGE_ERR — that enum is mod_onu's and does not
	     exist in drv_optic_error.h. */
	if (pl >= OPTIC_POWERLEVEL_MAX)
		return OPTIC_STATUS_POOR;		/* -4001 */

	/* ⚠⚠ THE OWNER TRAP: coarse_fine_ratio_mpd is a DIRECT struct optic_control member
	     while ratio_p0/ratio_p1 live under .calibrate.  Store order is the oracle's:
	     0x514, then 0x51a, then 0x520.
	   🔴 The FIRST store is NEW — our 4.5.0 ancestor never touched 0x514 at all, so a
	     userland-supplied MPD ratio had no path into the driver. */
	p_ctrl->coarse_fine_ratio_mpd[pl] = param->coarse_fine_ratio_mpd;	/* 0x514[pl] */
	p_ctrl->calibrate.ratio_p0[pl]    = param->coarse_fine_ratio_p0;	/* 0x51a[pl] */
	p_ctrl->calibrate.ratio_p1[pl]    = param->coarse_fine_ratio_p1;	/* 0x520[pl] */

	/* ⛔ NO config.debug_mode gate — verified absence.  The oracle's complete 100-byte
	   body is 25 instructions and its ONLY conditional branch is the NULL test.  Slot 54
	   is the LIVE calibration path; slot 56 is its debug shadow and only that one is
	   gated.  Do not copy the gate across because the names look alike. */
	return OPTIC_STATUS_OK;				/*@ 0, oracle @0x10914 */
}

/**
	Reads back the coarse/fine ratio of the MPD OTA offset DAC and the P0/P1 level DAC,
	for the transmit power level given in the payload.

	Note: codewords are shifted by OPTIC_FLOAT2INTSHIFT_COARSEFINERATIO
	      to use integer format.
*/
enum optic_errorcode cal_cfratio_get ( struct optic_device *p_dev,
				       const struct optic_cfratio_get_in
				       *param_in,
				       struct optic_cfratio *param_out )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	uint32_t pl;

	/* Both pointers are checked and both branch to the SAME -1 epilogue:
	     11338: beqz $5, 0x113a8   (in  == NULL)
	     11340: beqz $6, 0x113a8   (out == NULL)
	     113ac: addiu $2,$zero,-0x1 */
	if ((param_in == NULL) || (param_out == NULL))
		return OPTIC_STATUS_ERR;		/*@ -1, oracle @0x113ac */

	/*@ ⛔⛔ LATCH THE POWER LEVEL *BEFORE* THE memset.  THIS LINE ORDER IS LOAD-BEARING.
	   param_in and param_out ARE THE SAME POINTER on every ioctl path we have:
	     drv_optic_linux.c, optic_ll_copy   p_entry2(p_dev, p_dev->io_buf, p_dev->io_buf)
	     drv_optic_linux.c, optic_ioctl     ditto, the goi and cal (RSSI-1490) special cases
	     drv_optic_devio.c                  ditto (compiled out: #ifdef OPTIC_SIMULATION)
	   — exactly like the oracle's optic_ll_copy (`move $6,$5` in the jalr delay slot
	   @0x1aae4).  So the 6-byte clear below overwrites all 4 bytes of the input, and
	   reading pl afterwards yields 0: every request would silently answer for
	   OPTIC_POWERLEVEL_0.
	   ⭐ THE ORACLE ORDERS IT THIS WAY ON PURPOSE: `lwl $4,0x0($5)` @0x11348 and
	     `lwr $4,0x3($5)` @0x11350 both PRECEDE the first `sb $zero,0x0($6)` @0x11354,
	     and `sll $3,$4,0x1` @0x1135c consumes the REGISTER copy, not memory.
	     cal_gain_correction_get @0x11610 has the identical ordering — 2 sites.
	   ⚠ The CLI path uses two DISTINCT stack buffers and therefore HIDES this bug
	     completely.  `optic calcg` returning sane numbers is NOT evidence the order is
	     right; the source order is the only guarantee, and ./te2_alias_check.py is the
	     check. */
	pl = (uint32_t) param_in->pl;

	/*@ 7.5.1 @0x11354-0x1136c: six `sb $zero` over out+0..out+5. */
	memset ( param_out, 0, sizeof(struct optic_cfratio) );

	/* 🔴 BENCH_DEVIATION, same call and same reasoning as cal_cfratio_set above — this
	   direction is an out-of-bounds READ rather than a write.  See that comment for the
	   cost and the re-eval trigger. */
	/*@ 🔴 999zzzzz6 — THE REJECT CODE IS `-1` HERE, NOT `-4001`, AND THIS IS THE SAME SLIP
	   999zzzzz1 FIXED TWO FUNCTIONS AGO. 7.5.1 is ASYMMETRIC and the convention is per-verb:
	     · GETTERS reject a range with **-1**. Evidence: `cal_mpd_ref_codeword_get` @0x110b4 is
	       the one getter in this family that HAS a bound — `sltiu $2,$17,0x3` @0x110e0 — and it
	       branches to `0x11138`, which is `addiu $2,$zero,-0x1`. That is the SAME epilogue its
	       two NULL checks (`beqz $5` @0x110c8, `beqz $6` @0x110d0) branch to, i.e. this verb
	       treats an out-of-range index exactly like a bad pointer.
	     · SETTERS reject with **-4001**. Evidence: `cal_mpd_gain_set` @0x119b8 rejects with
	       `addiu $17,$zero,-0xfa1` @0x11a50.
	   ⚠ THE COMMENT ABOVE CITED THE RIGHT PRECEDENT FOR THE WRONG VERB. It justified -4001 by
	     `cal_mpd_dbg_cal_current_set @0x108b0` — which is a **SETTER**. That argument is sound
	     and still stands for `cal_cfratio_set` / `cal_gain_correction_set`, which KEEP -4001 and
	     are deliberately NOT touched by this patch. Applying a setter's precedent to a getter is
	     exactly what 999zzzzv did and 999zzzzz1 undid.
	   ⚠ Why it matters even though the bound itself is a sanctioned deviation: stock has no
	     bound here at all, so ANY code we return is ours-only — which makes the choice a free
	     one, and the minimal divergence is the code this verb's own oracle copy already emits.
	     Its full oracle return set is {-1, 0}; -4001 appears nowhere in it.
	   ⭐ Found by `ret_set.py --diff --strong`, which classifies a row STRONG only when the
	     ORACLE's whole set is `const:` so nothing transitive could produce our value. */
	if (pl >= OPTIC_POWERLEVEL_MAX)
		return OPTIC_STATUS_ERR;		/*@ -1, oracle @0x11138 */

	/* ⚠⚠ THE OWNER TRAP again, and the WIRE power level rather than the active one.
	   🔴 The _mpd word is NEW on this side too: our ancestor returned only the two
	     .calibrate arrays, so the oracle's FIRST output word had no producer. */
	param_out->coarse_fine_ratio_mpd = p_ctrl->coarse_fine_ratio_mpd[pl];	/* 0x514[pl] */
	param_out->coarse_fine_ratio_p0  = p_ctrl->calibrate.ratio_p0[pl];	/* 0x51a[pl] */
	param_out->coarse_fine_ratio_p1  = p_ctrl->calibrate.ratio_p1[pl];	/* 0x520[pl] */

	return OPTIC_STATUS_OK;				/*@ 0, oracle @0x1134c */
}

/**
	Sets the DEBUG coarse/fine ratio shadows for the MPD OTA offset DAC and the P0/P1
	level DACs. Debug mode has to be activated for this.

	Note: ratios are shifted by OPTIC_FLOAT2INTSHIFT_COARSEFINERATIO to use integer
	      format.
*/
enum optic_errorcode cal_dbg_cfratio_set ( struct optic_device *p_dev,
					   const struct optic_cfratio
					   *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;

	/*@ ⚠⚠ THE ORDER OF THESE TWO TESTS IS ABI-VISIBLE AND IT IS NULL-FIRST.
	     7.5.1 cal_dbg_cfratio_set @0x10944:
	       10944: beqz  $5, 0x1099c          ; param == NULL  -> the -1 epilogue
	       10948: lw    $3, 0x1460($4)       ; DELAY SLOT: ctrl
	       1094c: lw    $4, 0x77c($3)        ; the debug-mode flag
	       10950: beqz  $4, 0x109a0          ; !debug -> return the 4801 already in $2
	       10954: addiu $2, $zero, 0x12c1    ; DELAY SLOT (unconditional): $2 = +4801
	   ⇒ with param NULL *and* debug OFF the oracle returns -1, NOT +4801.  Swapping the
	     two tests changes what stock userland reads in exactly that case. */
	if (param == NULL)
		return OPTIC_STATUS_ERR;		/*@ -1, oracle @0x1099c */

	/* 🔴 POSITIVE STATUS, AND THE STORES ARE SKIPPED.  Gate polarity: the error is
	   returned when the flag is ZERO, i.e. calibration debug mode must be ENABLED
	   (FIO_CAL_DEBUG_ENABLE) before this setter does anything.  The oracle exits BEFORE
	   its three `sh`, so config state is left untouched — do not store and then report.
	   All 8 module sites of the +4801 literal are SETTERS. */
	if (p_ctrl->config.debug_mode == false)
		return OPTIC_STATUS_CAL_DEBUG_DISABLED;	/*@ +4801, oracle @0x10954 */

	/* ⚠⚠ THE OWNER TRAP: dbg_coarse_fine_ratio_mpd is a DIRECT optic_control member,
	     the two _p cells are under .calibrate.
	   ⚠ NO range check on any of the three values — the oracle has none.  There is no
	     index here either: these are SCALARS, not the [pl] arrays above. */
	p_ctrl->dbg_coarse_fine_ratio_mpd = param->coarse_fine_ratio_mpd;	/* 0x53e */
	p_ctrl->calibrate.dbg_ratio_p0    = param->coarse_fine_ratio_p0;	/* 0x540 */
	p_ctrl->calibrate.dbg_ratio_p1    = param->coarse_fine_ratio_p1;	/* 0x542 */

	return OPTIC_STATUS_OK;				/*@ 0, oracle @0x10960 */
}

/**
	Reads back the DEBUG coarse/fine ratio shadows for the MPD OTA offset DAC and the
	P0/P1 level DACs.

	Note: ratios are shifted by OPTIC_FLOAT2INTSHIFT_COARSEFINERATIO to use integer
	      format.
*/
enum optic_errorcode cal_dbg_cfratio_get ( struct optic_device *p_dev,
					   struct optic_cfratio *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;

	if (param == NULL)
		return OPTIC_STATUS_ERR;		/*@ -1, oracle @0x1140c */

	/*@ 7.5.1 @0x113b8-0x113cc: six `sb $zero` over out+0..out+5.  Behaviourally dead —
	   all six bytes are written below — but it IS emitted, so keep it.
	   ⚠ And it is NOT actually dead from the CLI: cli_cal_dbg_cfratio_get passes an
	     UNINITIALISED stack struct, so deleting this as "dead" would expose stack
	     garbage through the console. */
	memset ( param, 0, sizeof(struct optic_cfratio) );

	/* ⚠⚠ THE OWNER TRAP: the _mpd cell is a DIRECT struct optic_control member while
	     the two _p cells live under .calibrate.  Grepping the field name finds them; it
	     does not tell you the owner. */
	param->coarse_fine_ratio_mpd = p_ctrl->dbg_coarse_fine_ratio_mpd;	/* 0x53e */
	param->coarse_fine_ratio_p0  = p_ctrl->calibrate.dbg_ratio_p0;		/* 0x540 */
	param->coarse_fine_ratio_p1  = p_ctrl->calibrate.dbg_ratio_p1;		/* 0x542 */

	/*@ ⛔ NO config.debug_mode GATE HERE, and that is not an omission.  The oracle's
	   96-byte body contains no `lw $x,0x77c` and its only branch is the NULL test
	   @0x113b0.  The getter is readable with debug mode OFF — the same asymmetry as
	   slot 37.  ⇒ Do NOT "normalise" this against its own setter twin above. */
	return OPTIC_STATUS_OK;				/*@ 0, oracle @0x113d4 */
}

/*@ #FAITHFUL-999zzzzzzzzzze7 (W261, task #350): `cal_mpd_cfratio_find' DELETED. It was the API entry of the
   ours-only `calmcf' CLI verb and nothing else: no `cal_function_table' slot, no FIO_ macro,
   and exactly one R_MIPS_26 referrer in our own module (cli_cal_mpd_cfratio_find). The
   oracle has no such symbol and no such verb. */

enum optic_errorcode cal_mpd_powersave_set ( struct optic_device *p_dev,
					     const struct optic_powersave
					     *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;

	p_ctrl->config.monitor.powersave = param->powersave;

	return optic_powersave_set ( p_ctrl );
}

enum optic_errorcode cal_mpd_powersave_get ( struct optic_device *p_dev,
					     struct optic_powersave *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	enum optic_activation powerdown;
	enum optic_errorcode ret;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	memset ( param, 0, sizeof(struct optic_powersave) );

	param->powersave = p_ctrl->config.monitor.powersave;

	ret = optic_ll_mpd_powersave_get ( &powerdown );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	if (p_ctrl->config.monitor.powersave != powerdown)
		return OPTIC_STATUS_ERR;

	return OPTIC_STATUS_OK;
}


enum optic_errorcode cal_dcdc_apd_voltage_set ( struct optic_device *p_dev,
					        const struct optic_voltage
					        *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	uint16_t vapd = param->voltage_val;

	/*@ #FAITHFUL-PORT(473 apd target store) — 999zzzzzzzzzzl92, W607 §0x120b0: 7.5.1 range-checks
	   the voltage (optic_rangecheck_apd_dcdc: level-2 "APD voltage range %d < %d < %d", -4504),
	   stores it as the target UNCONDITIONALLY (`sh $17,0x5ac` @0x120e8) and tail-calls the ramp.
	   Ours pre-searched the saturation — -4603 with no APD table, -4602 for a voltage it could
	   not interpolate, before the range test — and stored the target only with VAPD enabled.
	   The saturation is searched by the ramp itself on every tick (999zzzzzzzz8/F2), so the
	   `sat` argument below is only the prologue's bookkeeping, which the target store makes a
	   no-op. (The oracle's own function references no string; the print is its callee's.) */
	if ((vapd < p_ctrl->config.range.vapd_min) ||
	    (vapd > p_ctrl->config.range.vapd_max)) {
		OPTIC_DEBUG_ERR("APD voltage range %d < %d < %d",
				p_ctrl->config.range.vapd_min, vapd,
				p_ctrl->config.range.vapd_max);
		return OPTIC_STATUS_DCDC_APD_RANGE;			/* -4504 */
	}
	/*@ #FAITHFUL-FIX(999zzzzzzzzzzj9), W405 OR-04: timer 1 (TIMER_SOFTIRQ) runs the same ramp over the
	   same calibrate/strike state and pdi_dig_ref; its whole closure is softirq-legal (it runs
	   there on stock), so excluding the softirq here cannot sleep. No write changes. */
#ifdef __KERNEL__
	local_bh_disable ();
#endif
	p_ctrl->calibrate.vapd_target = vapd;				/*@ oracle @0x120e8 */
	ret = optic_dcdc_apd_voltage_set ( p_ctrl, vapd, p_ctrl->calibrate.sat_target );
#ifdef __KERNEL__
	local_bh_enable ();
#endif
	if (ret != OPTIC_STATUS_OK)
		return ret;

	return ret;
}

enum optic_errorcode cal_dcdc_apd_voltage_get ( struct optic_device *p_dev,
					        struct optic_voltage *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	uint16_t voltage;
	int16_t reg_error;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	memset ( param, 0, sizeof(struct optic_voltage) );

	ret = optic_dcdc_apd_voltage_get ( p_ctrl, &voltage, &reg_error );

	/*@ #FAITHFUL-PORT(999zzzzzzzzzzj8), W412 CC-01: the oracle tests rc FIRST (`bnez $2' @0x12140)
	   and stores the voltage only on success; on an error the reply keeps the zeros above. Until
	   r551 ours stored first — uninitialised stack on every error path.
	   do not consider reg_error as it is only a single
	   point of measure inside the regulation loop */
	if (ret != OPTIC_STATUS_OK)
		return ret;

	param->voltage_val = voltage;
	return ret;
}

enum optic_errorcode cal_fusing_get ( struct optic_device *p_dev,
				      struct optic_fusing *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	memset ( param, 0, sizeof(struct optic_fusing) );

	/*@ 7.5.1 cal_fusing_get @0x12198 calls optic_ll_fuse_format_get and stores
	   the result with `sb $2,0x0($16)`; it does NOT read a cached fuses.format
	   (the oracle's optic_ll_status_fuses_get never stores the format at all —
	   its five `sb`s land on +0x0..+0x3 and +0x4..+0x9). */
	param->format           = optic_ll_fuse_format_get ();

	param->vcal_mm20        = p_ctrl->config.fuses.vcal_mm20;
	param->vcal_mm100       = p_ctrl->config.fuses.vcal_mm100;
	param->vcal_mm400       = p_ctrl->config.fuses.vcal_mm400;
	param->rcal_mm          = p_ctrl->config.fuses.rcal_mm;
	param->temp_mm          = p_ctrl->config.fuses.temp_mm;
	param->tbgp             = p_ctrl->config.fuses.tbgp;
	param->vbgp             = p_ctrl->config.fuses.vbgp;
	param->irefbgp          = p_ctrl->config.fuses.irefbgp;
	param->gain_dac_drive   = p_ctrl->config.fuses.gain_dac_drive;
	param->gain_dac_bias    = p_ctrl->config.fuses.gain_dac_bias;
	param->offset_dcdc_ddr  = p_ctrl->config.fuses.offset_dcdc_ddr;
	param->gain_dcdc_ddr    = p_ctrl->config.fuses.gain_dcdc_ddr;
	param->offset_dcdc_core = p_ctrl->config.fuses.offset_dcdc_core;
	param->gain_dcdc_core   = p_ctrl->config.fuses.gain_dcdc_core;
	param->offset_dcdc_apd  = p_ctrl->config.fuses.offset_dcdc_apd;
	param->gain_dcdc_apd    = p_ctrl->config.fuses.gain_dcdc_apd;

	return OPTIC_STATUS_OK;
}

enum optic_errorcode cal_measure_rssi_1490_get ( struct optic_device *p_dev,
	const struct optic_measure_rssi_1490_get_in *param_in,
	struct optic_measure_rssi_1490_get_out *param_out )

{
	uint8_t i;
	uint16_t rssi1490_current;
	int32_t sum = 0;
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	struct optic_calibrate *cal = &(p_ctrl->calibrate);
	struct optic_config_measurement *meas = &(p_ctrl->config.measurement);
	struct optic_ocal *ocal = &(p_ctrl->calibrate.measurement.ocal);
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	/*@ #FAITHFUL-FIX(rssi sweep rc) — W412 CC-05, user D9 2026-09-24.  Oracle @0x1231c/@0x12364 keep
	   the sweep's rc in sp+0x20 and @0x123b4 pass the same slot to optic_div_round_u32, which writes 0 there
	   for a zero sum (@0x42f0), so a timed-out or signal-interrupted sweep (the 10 s EventWait arm; always
	   when number > 208, CC-04) returned OK with average 0, and a sample the converter rejected returned OK
	   with a partial average.  The rc before the divide is kept here and returned; the timeout arm reports
	   OPTIC_STATUS_ERR unless optic_state_set already failed.  The average and every store are unchanged.
	   DEVIATIONS §C `rssi sweep rc`. */
	enum optic_errorcode sweep_ret;

	if (param_in->number == 0)
		return OPTIC_STATUS_INVAL;
	if (p_ctrl->state.buffer[p_ctrl->state.index_buffer] != OPTIC_STATE_RUN)
		return OPTIC_STATUS_WRONG_STATE;
#ifndef OPTIC_LIBRARY
	if (IFXOS_EventInit ( &(ocal->event_measure) ) != IFX_SUCCESS )
		return OPTIC_STATUS_INIT_FAIL;
	ocal->measure_buffer = (uint16_t*) IFXOS_MemAlloc( sizeof(uint16_t) *
							   param_in->number );
	if (ocal->measure_buffer == NULL) {
		IFXOS_EventDelete ( &(ocal->event_measure) );
		return OPTIC_STATUS_ALLOC_ERR;
	}
#endif

	ocal->measure_number = param_in->number;
	ocal->measure_index = 0;
	p_ctrl->calibrate.measurement.mode = OPTIC_MEASUREMODE_OCAL;

#ifndef OPTIC_LIBRARY
	/* wait for Activating */
	if (IFXOS_EventWait ( &(ocal->event_measure), 10000, NULL )
		!= IFX_SUCCESS) {

		ret = optic_state_set ( p_ctrl, OPTIC_STATE_RUN );
		p_ctrl->calibrate.measurement.mode = OPTIC_MEASUREMODE_INIT;
		/*@ #FAITHFUL-FIX(rssi sweep rc): no samples arrived — an error, not OK (see the declaration) */
		if ((int32_t) ret >= 0)
			ret = OPTIC_STATUS_ERR;

		goto RSSI_1490_GET_END;
	}
#endif

	for (i=0; i<ocal->measure_number; i++) {
		ret = optic_calc_current_1490 ( meas->rssi_1490_mode,
						ocal->measure_buffer[i],
						p_ctrl->config.dcdc_apd.ext_att,
						meas->rssi_1490_shunt_res,
	                    cal->current_offset,
	                    &(p_ctrl->config.fuses),
						&rssi1490_current );
		/*@ #FAITHFUL-PORT(446) W455: the sum is UNCONDITIONAL, as oracle @0x1236c (`addu $20,$20,$4` of the
		   lhu'd current, no sign test). The deleted sign flag was true on every path that set the current,
		   but it was NOT set on the error returns, so the old `sum -= ...` arm read an uninitialised local. */
		sum += rssi1490_current;

		if (param_in->p_data != NULL)
			param_in->p_data[i] = rssi1490_current;

		if (ret != OPTIC_STATUS_OK)
			break;
	}

#ifndef OPTIC_LIBRARY
RSSI_1490_GET_END:
	/*@ #FAITHFUL-FIX(999zzzzzzzzzzj8), W412 CC-04: clear the pointer BEFORE the free, so the measure
	   thread's `measure_buffer == NULL' guard stops its store if the RUN-state commit failed. The
	   oracle frees without clearing (@0x12310-0x123a4). DEVIATIONS §C `rssi sweep buffer lifetime`. */
	{
		uint16_t *buf = ocal->measure_buffer;

		ocal->measure_buffer = NULL;
		IFXOS_MemFree (buf);
	}
	IFXOS_EventDelete ( &(ocal->event_measure) );
#endif
	/*@ #FAITHFUL (checked-arith CONVERT-SAFE, checked_arith_sweep.py): the oracle calls
	   optic_div_round_u32 DIRECTLY here and propagates its error; we reached it through the
	   4.5.0 wrapper optic_uint_div_rounded, which discards the out-param. Verdict CONVERT-SAFE
	   means our EFFECTIVE helper sequence already matches the oracle's, so only the report
	   was missing -- no reordering. Oracle sequence: div_round_u32. */
	sweep_ret = ret;	/*@ #FAITHFUL-FIX(rssi sweep rc): the divide below overwrites ret */
	param_out->average = (uint16_t) optic_div_round_u32 ( abs(sum),
						      ocal->measure_number,
						      &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;
	/*@ #FAITHFUL-999zzzzf4: the two `is_positive' stores are DELETED with the member.  The LOCAL that
	   remained as optic_calc_current_1490's out-param is gone too (#FAITHFUL-PORT(446)): 7.5.1 passes no
	   sign flag and adds every sample (see the loop). */

	return (sweep_ret != OPTIC_STATUS_OK) ? sweep_ret : ret;	/*@ #FAITHFUL-FIX(rssi sweep rc) */
}

enum optic_errorcode cal_current_offset_get( struct optic_device *p_dev,
				             struct optic_current_fine *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	memset ( param, 0, sizeof(struct optic_current_fine) );

	param->current_fine_val = p_ctrl->calibrate.current_offset;

	return OPTIC_STATUS_OK;
}

enum optic_errorcode cal_rx_offset_set ( struct optic_device *p_dev,
					 const struct optic_rx_offset *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	p_ctrl->calibrate.rx_offset = param->rx_offset;

	return OPTIC_STATUS_OK;
}

enum optic_errorcode cal_rx_offset_get ( struct optic_device *p_dev,
					 struct optic_rx_offset *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	memset ( param, 0, sizeof(struct optic_rx_offset) );

	param->rx_offset = p_ctrl->calibrate.rx_offset;

	return OPTIC_STATUS_OK;
}

enum optic_errorcode cal_rx_offset_find ( struct optic_device *p_dev )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	enum optic_errorcode ret;

	switch (p_ctrl->config.mode) {
	case OPTIC_OMU:
		ret = optic_ll_rx_offset_cancel ( OPTIC_RX_DATA_HIGH,
						  &(p_ctrl->calibrate.
								   rx_offset) );
		break;
	case OPTIC_BOSA:
		ret = optic_ll_rx_offset_cancel ( OPTIC_RX_DATA_LOW,
						  &(p_ctrl->calibrate.
								   rx_offset) );
		break;
	default:
		return OPTIC_STATUS_POOR;
	}

	if (ret != OPTIC_STATUS_OK) {
		OPTIC_DEBUG_ERR("optic_ll_rx_offset_cancel: %d", ret);
		return ret;
	}

	return ret;
}


/* ------------------------------------------------------------------------- */

/*@ ⭐⭐ COMPILE-TIME SIZE ASSERTS for the two slot-39/40 payloads (#192, patch 930).
   These are STRONGER than a build_verify gate clause and they belong here rather than there,
   because the cal table's declared size_in/size_out come from `sizeof` via the TE1in/TE2
   macros — so if a sizeof drifts, the ioctl declares the wrong length and stock userland
   reads short. Pinning the sizeof pins the wire.
   🔴 AND THEY GUARD THE EXACT THING THAT WOULD SILENTLY BREAK: `__PACKED__`. Slot 40 is 12
   bytes ONLY packed (unpacked it is 16 and three of four fields move); slot 39 is 5 bytes
   ONLY packed (unpacked, 8). A future tidy-up that drops the attribute compiles fine and
   produces a wrong ABI — this turns that into a build failure.
   The project already uses this idiom; ten such asserts are live in drv_onu_gpe.c. */
typedef char optic_level_set_is_5[(sizeof (struct optic_level_set) == 5) ? 1 : -1];
typedef char optic_level_get_out_is_12[
	(sizeof (struct optic_level_get_out) == 12) ? 1 : -1];
/*@ ══════════════════════════════════════════════════════════════════════════════════════
   999z — FIVE 7.5.1 CAL HANDLERS: the gain-correction / target-level group.
   #FAITHFUL-PORT oracle cal slots 61, 62, 63, 64, 65.
   Spec: port_scoping/IMPL_CAL_GAIN_TARGET_2026-08-13.md
   Dispatched: cal_function_table slots 61-65 (wired by 999za, #209).

   ⚠⚠ TWO DIFFERENT POWER LEVELS INDEX THE gain_correct ARRAYS, AND THESE VERBS ARE ON THE
     RARE SIDE OF THAT SPLIT.  Slots 62 and 63 take `pl` FROM THE WIRE; 31 of the 35 internal
     sites use ctrl+0x558 (calibrate.powerlevel), the ACTIVE level.  Substituting the active
     level here compiles, passes every gate, and is SILENTLY WRONG for any powerlevel but 0 —
     which is 0 on our bench, so it would also test clean.  See drv_optic_common.h's note on
     gain_correct_p0 for why there is deliberately no accessor macro.
     Slots 64/65 use NO index at all (plain scalars).

   ⚠ BENCH_DEVIATION, applied to slots 62 and 63 and stated once here: THE ORACLE DOES NOT
     BOUND `pl`.  It arrives as a raw 32-bit wire word and indexes a 3-element array
     (OPTIC_POWERLEVEL_MAX == 3).  On the GETTER that is an out-of-bounds READ; on the SETTER
     it is a WILD KERNEL STORE, which is a strictly worse class than the oracle's own bounded
     aliasing, so we bound both for symmetry.  The SETTER's literal is OPTIC_STATUS_POOR (-4001),
     the oracle's own -0xfa1 used for range refusals elsewhere — NOT -5, which does not exist
     in include/drv_optic_error.h at all (that is mod_onu's enum). The GETTER returns
     OPTIC_STATUS_ERR (-1), the only error code in its oracle return set (999zzzzz6) — DEVIATIONS A17.
     RE-EVAL TRIGGER: delete the bound and reproduce the raw aliasing if a stock capture is
     ever observed issuing pl >= 3.
   ══════════════════════════════════════════════════════════════════════════════════════ */

/*@*
	Reads back the debug override of the P0/P1 gain correction factors.

	Note: These are the DEBUG shadows (7.5.1 ctrl+0x544/0x546), not the live
	      per-powerlevel arrays that cal_gain_correction_get publishes.
*/
enum optic_errorcode cal_dbg_gain_correction_get ( struct optic_device *p_dev,
						   struct optic_gain_correction_dbg
						   *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;

	if (param == NULL)
		return OPTIC_STATUS_ERR;		/*@ -1, oracle @0x116b4 */

	/* The oracle pre-clears the 4 output bytes with 4 x `sb $zero`; keep the memset even
	   though both fields are assigned below — it is what is emitted.
	   ⚠ NO DEBUG GATE ON THIS SIDE: the oracle's returns are exactly -1 and 0.  Reading
	     the shadows with debug mode off is legal and yields whatever cal_debug_disable
	     left there, i.e. 0.  Both reads are `lhu` = UNSIGNED; no cast. */
	memset ( param, 0, sizeof(struct optic_gain_correction_dbg) );

	param->corrfactor_p0 = p_ctrl->calibrate.dbg_gain_correct_p0;	/* 0x544 */
	param->corrfactor_p1 = p_ctrl->calibrate.dbg_gain_correct_p1;	/* 0x546 */

	return OPTIC_STATUS_OK;				/*@ 0, oracle @0x1168c */
}

/**
	Configures the P0/P1 gain correction factors specially for the debug mode.
	Debug mode has to be activated for this.
*/
enum optic_errorcode cal_dbg_gain_correction_set ( struct optic_device *p_dev,
						   const struct
						   optic_gain_correction_dbg
						   *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;

	if (param == NULL)
		return OPTIC_STATUS_ERR;		/*@ -1, oracle @0x10b78 */

	/*@ The gate comes FIRST and returns a POSITIVE status, emitted BEFORE either store, so
	   with debug mode off NOTHING is written.  Oracle @0x10b44. */
	if (p_ctrl->config.debug_mode == false)
		return OPTIC_STATUS_CAL_DEBUG_DISABLED;	/*@ +4801, oracle @0x10b44 */

	/*@ 🔴 BOTH STORES ARE ON THE SUCCESS PATH AND THE SECOND IS UNCONDITIONAL: the oracle
	   puts `sh $4,0x546($3)` in the DELAY SLOT of its `jr $ra` (@0x10b74), so p1 is written
	   whenever p0 was.  A port that stored p0 then early-returned on any condition would
	   diverge.  No range check on either value. */
	p_ctrl->calibrate.dbg_gain_correct_p0 = param->corrfactor_p0;	/* 0x544 */
	p_ctrl->calibrate.dbg_gain_correct_p1 = param->corrfactor_p1;	/* 0x546 */

	return OPTIC_STATUS_OK;				/*@ 0, oracle @0x10b50 */
}

/**
	Configures the P0 gain correction factor of the specified power level.

	Note: The wire payload also carries corrfactor_p1, which 7.5.1 does NOT apply.
*/
enum optic_errorcode cal_gain_correction_set ( struct optic_device *p_dev,
					       const struct
					       optic_gain_correction_set
					       *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	enum optic_powerlevel pl;

	if (param == NULL)
		return OPTIC_STATUS_ERR;		/*@ -1, oracle @0x10b30 */

	/*@ WIRE powerlevel, not calibrate.powerlevel — the oracle builds
	   $3 = ctrl + (pl + 0x1fc)*2 from the lwl/lwr pair @0x10afc/@0x10b08 and stores with
	   `sh $4,0x12e($3)` @0x10b20  =>  ctrl + pl*2 + 0x526. */
	pl = param->pl;

	if (pl >= OPTIC_POWERLEVEL_MAX)			/* BENCH_DEVIATION, see the block above */
		return OPTIC_STATUS_POOR;		/* -4001 */

	/* 🔴🔴 EXACTLY ONE STORE, AND THE ASYMMETRY IS THE ORACLE'S — DO NOT "COMPLETE" IT.
	   The oracle's 64-byte body is 16 instructions with a SINGLE `sh`, targeting the p0
	   cell only; wire bytes 6..7 (param->corrfactor_p1) are never loaded, and there is no
	   GCC clone anywhere in mod_optic that could hold a second store.  Meanwhile
	   cal_gain_correction_get publishes BOTH cells, so gain_correct_p1 is live storage with
	   NO wire writer at all — its only writers are optic_ctrl_reset and
	   optic_mpd_codeword_calc. */
	p_ctrl->calibrate.gain_correct_p0[pl] = param->corrfactor_p0;	/* 0x526 + 2*pl */

	return OPTIC_STATUS_OK;				/*@ 0, oracle @0x10b1c */
}

/**
	Reads back the P0/P1 gain correction factors of the specified power level.
*/
enum optic_errorcode cal_gain_correction_get ( struct optic_device *p_dev,
					       const struct
					       optic_gain_correction_get_in
					       *param_in,
					       struct
					       optic_gain_correction_get_out
					       *param_out )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	enum optic_powerlevel pl;

	if ((param_in == NULL) || (param_out == NULL))
		return OPTIC_STATUS_ERR;		/*@ -1, oracle @0x1166c */

	/*@ ⛔⛔ LATCH `pl` BEFORE THE memset.  THIS LINE ORDER IS LOAD-BEARING.
	   param_in and param_out ARE THE SAME POINTER — optic_ll_copy passes p_dev->io_buf
	   twice (drv_optic_linux.c) — so the 4-byte clear below destroys the 4-byte input
	   and every request would silently answer for OPTIC_POWERLEVEL_0.
	   The oracle reads the wire pl @0x11620/@0x11628 BEFORE its 4 x `sb $zero`
	   @0x1162c-0x1163c, for exactly this reason.
	   ⚠ The CLI path uses two DISTINCT buffers and HIDES this, so a bench probe via the
	     console cannot detect a reversed order.  ./te2_alias_check.py is what checks it. */
	pl = param_in->pl;

	/* 999zzzzz6 — `-1', not `-4001': the getter convention. Full rationale in
	   cal_cfratio_get above; the two SETTERS in this family correctly keep -4001. */
	if (pl >= OPTIC_POWERLEVEL_MAX)			/* BENCH_DEVIATION, see the block above */
		return OPTIC_STATUS_ERR;		/*@ -1, oracle @0x1166c */

	memset ( param_out, 0, sizeof(struct optic_gain_correction_get_out) );

	/*@ WIRE powerlevel again.  Both reads are `lhu` = UNSIGNED (@0x11644/@0x11654); our
	   storage is uint16_t so there is no cast on this path.  The one SIGNED (`lh`) reader
	   of these cells is optic_target_level_find. */
	param_out->corrfactor_p0 = p_ctrl->calibrate.gain_correct_p0[pl];	/* 0x526+2pl */
	param_out->corrfactor_p1 = p_ctrl->calibrate.gain_correct_p1[pl];	/* 0x52c+2pl */

	return OPTIC_STATUS_OK;				/*@ 0, oracle @0x11624 */
}

/**
	Starts the MPD target-level calibration for the P0 and P1 levels from a given
	bias/modulation current and target pair.

	Note: This is a LONG operation -- see the safety note in the body.
*/
enum optic_errorcode cal_target_level_find ( struct optic_device *p_dev,
					     const struct
					     optic_target_level_find_in
					     *param_in,
					     struct optic_level_find_out
					     *param_out )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	enum optic_errorcode ret;
	uint16_t bias_current, mod_current, bias_target, mod_target;

	/* ⚠ NO NULL CHECK ON EITHER POINTER, AND THAT IS THE ORACLE.  Every neighbouring cal
	   handler DOES check, so this reads like an omission and will attract a "fix".  It is
	   not one: the only caller is our own optic_ll_copy, which always passes p_dev->io_buf
	   twice, so neither can be NULL by construction. */

	/*@ THE MODE GATE COMES FIRST, BEFORE ANY WIRE ACCESS.  Oracle `lw $2,0x5fc($4)` @0x124a4
	   / `bne $2,$3(=2),0x12550` @0x124a8; ctrl+0x5fc is config.mode and 2 is OPTIC_BOSA. */
	if (p_ctrl->config.mode != OPTIC_BOSA)
		return OPTIC_STATUS_ERR;		/*@ -1, oracle @0x12550 */

	/*@ 🔴 READ ALL FOUR INPUTS BEFORE TOUCHING THE OUTPUT — param_in and param_out are THE
	   SAME POINTER, so the memset destroys bias_current and mod_current.  The oracle issues
	   all eight `lbu` @0x124b0-0x124cc BEFORE its four `sb $zero`. */
	bias_current = param_in->bias_current;
	mod_current  = param_in->mod_current;
	bias_target  = param_in->bias_target;
	mod_target   = param_in->mod_target;

	memset ( param_out, 0, sizeof(struct optic_level_find_out) );

	/*@ ✅ WIRED 2026-09-02 (999zzzzzzzzz4). THE BLOCKER THIS BLOCK USED TO STATE WAS REFUTED
	   BY MEASUREMENT, AND THE FUNCTION IT NAMED HAD BEEN PORTED FOR SOME TIME.
	   It used to read: "THE CALIBRATION ITSELF IS NOT PORTED YET — TASK #212 … whose own
	   callee optic_target_level_search (892 B, called x4) is ABSENT from our tree and needs a
	   Stage-B oracle-RE pass first".  Measured:
	     · `optic_target_level_find` is DEFINED in our build, 2972 B, and
	       `re_callees --ko <ours> --callers optic_target_level_search` reports
	       `optic_target_level_find 4x [jal]` — the SAME 4 call sites as the oracle.  The
	       named blocker was not absent; it was present and fully wired UNDERNEATH us.
	     · The only thing missing was THIS ONE CALL.  `--callers optic_target_level_find`
	       read `NONE` on our side against the oracle's `cal_target_level_find 1x`: a
	       2972-byte ported function that nothing reached, sitting behind a stub that
	       returned "not found" unconditionally.  Same shape as gpe_tod_init (r310) — the
	       body landed, the call site never did — and INVISIBLE to coverage_ledger, which
	       asks only whether we HAVE the name.

	   #FAITHFUL-PORT oracle @0x12508 `jal optic_target_level_find`, args:
	     $4 = ctrl (`lw $4,0x1460($4)` @0x12498)      $5 = be16(in[0..1]) = bias_current
	     $6 = be16(in[2..3]) = mod_current            $7 = be16(in[4..5]) = bias_target
	     sp+0x10 = be16(in[6..7]) = mod_target
	     sp+0x14 = &out->level_p0                     sp+0x18 = &out->level_p1 (out+2)
	   ⚠ The oracle reassembles each u16 from two `lbu` because the wire struct is __PACKED__;
	     on big-endian that IS the u16 load, so the field reads above are equivalent.  The
	     ARGUMENT ORDER, not the byte shuffling, is the thing to keep faithful.

	   ⛔ THE LOCK QUESTION WAS ASKED BEFORE WIRING THIS, because this block used to warn
	     ">= 1.605 s WITH THE LOCK HELD … Ours is spin_lock_irqsave where the oracle's is
	     not."  THAT WARNING IS STALE AND ITS PREMISE IS FALSE.  Measured on every path that
	     reaches the delay chain (the MDIO lesson: a lock's class is a property of every
	     path, not of the function you are porting):
	       · our optic_target_level_find takes `IFXOS_MutexGet(&p_ctrl->access.dac_lock)`,
	         and IFXOS_MutexGet is `down(&mutexId->object)` — a SLEEPING semaphore, the same
	         class as the oracle's IFXOS_MutexGet.  NOT a spinlock.
	       · `lock_audit.py mod_optic.ko` -> "onu_spin_lock_get not present in mod_optic.ko".
	       · the two entry paths hold nothing: optic_ioctl -> optic_ll_copy (0 spin_lock /
	         irqsave in either body) and the CLI wrapper cli_cal_target_level_find, both
	         process context.
	     ⇒ The >= 1.6 s busy-wait is REAL and it is stock's own: 4 x optic_target_level_search,
	       each >= 401.2 ms of optic_udelay, all four inside the one mutex region.  Under a
	       sleeping lock in process context that is faithful, not a hazard.  Give this ioctl
	       no watchdog budget. */
	ret = optic_target_level_find ( p_ctrl, bias_current, mod_current,
					bias_target, mod_target,
					&param_out->level_p0,
					&param_out->level_p1 );

	/*@ Oracle @0x12510 `bnez $2,0x12554`: ANY non-zero propagates VERBATIM, and it is tested
	   BEFORE the sentinels — so a failed search never reports "not found". */
	if (ret != OPTIC_STATUS_OK)
		return ret;

	/*@ Oracle @0x12518-0x12548.  0 if EITHER level is valid, -4317 only when NEITHER is.
	   OPTIC_LEVEL_IS_VALID is `(uint16_t)((uint16_t)(v)+0x7fff) < 0xfffe`, which is the
	   oracle's own `addiu 0x7fff` / `andi 0xffff` / `sltu $3(=0xfffe)` verbatim — it rejects
	   exactly the two sentinels 0x7FFF and 0x8000, and ⛔ a signed |v| test is NOT the same
	   function at the wrap points. */
	if (OPTIC_LEVEL_IS_VALID(param_out->level_p0))
		return OPTIC_STATUS_OK;
	if (OPTIC_LEVEL_IS_VALID(param_out->level_p1))
		return OPTIC_STATUS_OK;

	return OPTIC_STATUS_MPD_LEVEL_NOT_FOUND;	/*@ -4317, oracle @0x12534 */
}

/*@ ══════════════════════════════════════════════════════════════════════════════════════
   999y — SEVEN 7.5.1 CAL HANDLERS: the trimming / mpdxt / scalefactor / laser-age group.
   #FAITHFUL-PORT oracle cal slots 52, 53, 58, 59, 60, 66, 67.
   Spec: port_scoping/IMPL_CAL_TRIMMING_MPDXT_2026-08-13.md
   Dispatched: cal_function_table slots 52, 53, 58, 59, 60, 66, 67 (wired by patch 999za, #209's
     atomic renumber, which kept the slots contiguous: `optic_ioctl` asserts `_IOC_NR(id) == index`,
     so a hole would make every cal ioctl above it return -EINVAL). Each also keeps its CLI wrapper.
   ⭐ THE GATE PATTERN, uniform across the three setters that have one: the oracle returns
     **+4801** (a POSITIVE status, OPTIC_STATUS_CAL_DEBUG_DISABLED) and exits BEFORE its
     store when config.debug_mode is false.  The getters have NO gate — verified absence, not
     an omission, and adding one would return an error where stock returns zeros.
   ══════════════════════════════════════════════════════════════════════════════════════ */

/**
	Reads back the MPD crosstalk debug override.
*/
enum optic_errorcode cal_dbg_mpdxt_get ( struct optic_device *p_dev,
					 struct optic_dbg_mpdxt *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;

	if (param == NULL)
		return OPTIC_STATUS_ERR;		/*@ -1, oracle @0x1146c */

	/* The oracle pre-clears with 2 x `sb $zero` before writing the two payload bytes. */
	memset ( param, 0, sizeof(struct optic_dbg_mpdxt) );

	param->mpd_xt = p_ctrl->config.debug.mpd_xt;		/* 0x720 */

	/* ⛔ NO debug gate on the GET side.  Verified absence; all 8 module sites of the +4801
	   literal are SETTERS.  Do not "normalise" this against its setter twin. */
	return OPTIC_STATUS_OK;				/*@ 0, oracle @0x11454 */
}

/**
	Configures the MPD crosstalk override for the debug mode.
	Debug mode has to be activated for this.
*/
enum optic_errorcode cal_dbg_mpdxt_set ( struct optic_device *p_dev,
					 const struct optic_dbg_mpdxt *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;

	if (param == NULL)
		return OPTIC_STATUS_ERR;		/*@ -1, oracle @0x10a14 */

	/*@ THE GATE COMES FIRST AND RETURNS A POSITIVE STATUS.  Oracle @0x109e4: `beqz` on
	   ctrl+0x77c with `addiu $2,$zero,0x12c1` @0x109f4 in the DELAY SLOT, exiting BEFORE
	   the store (`sh $4,0x720($3)` @0x10a10) => NO STORE on the reject path. */
	if (p_ctrl->config.debug_mode == false)
		return OPTIC_STATUS_CAL_DEBUG_DISABLED;	/*@ +4801, oracle @0x109f4 */

	p_ctrl->config.debug.mpd_xt = param->mpd_xt;		/* 0x720 */

	/* ⚠ NO RANGE CHECK: the oracle's exit list is exactly {-0x1, 0x12c1, 0}.  Its sibling
	     cal_mpd_dbg_gain_set DOES have a range arm — do not copy that line across.
	   ⚠ NO trailing apply call.  cal_mpd_dbg_gain_set ends in optic_init_mpdcf +
	     optic_mpd_gainctrl_set; slot 66 has none, and a gratuitous apply would re-enter the
	     MPD path from an ioctl the oracle keeps inert. */
	return OPTIC_STATUS_OK;				/*@ 0, oracle @0x10a00 */
}

/**
	Reads back the Imod scale-factor debug override.
*/
enum optic_errorcode cal_dbg_scalefactor_get ( struct optic_device *p_dev,
					       struct optic_dbg_scalefactor *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;

	if (param == NULL)
		return OPTIC_STATUS_ERR;		/*@ -1, oracle @0x1143c */

	memset ( param, 0, sizeof(struct optic_dbg_scalefactor) );

	/* ⛔ RAW, NOT SHIFTED.  The cell is Q11 but the ioctl carries the stored uint16_t; the
	   /proc printer is where optic_float2int(v, 11, 1000) belongs. */
	param->scalefactor_mod = p_ctrl->config.debug.scalefactor_mod;	/* 0x716 */

	return OPTIC_STATUS_OK;				/*@ 0, oracle @0x11424 */
}

/**
	Configures the Imod scale factor specially for the debug mode.
	Debug mode has to be activated for this.
*/
enum optic_errorcode cal_dbg_scalefactor_set ( struct optic_device *p_dev,
					       const struct optic_dbg_scalefactor
					       *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;

	if (param == NULL)
		return OPTIC_STATUS_ERR;		/*@ -1, oracle @0x109d8 */

	/*@ Oracle @0x109a8: `beqz` on ctrl+0x77c, `addiu $2,$zero,0x12c1` @0x109b8 in the DELAY
	   SLOT, exiting BEFORE `sh $4,0x716($3)` @0x109d4.  ⭐ THIS is the verb the +4801 enum
	   member was originally added for. */
	if (p_ctrl->config.debug_mode == false)
		return OPTIC_STATUS_CAL_DEBUG_DISABLED;	/*@ +4801, oracle @0x109b8 */

	p_ctrl->config.debug.scalefactor_mod = param->scalefactor_mod;	/* 0x716 */

	/* ⚠ NO RANGE CHECK AND NO ZERO CHECK.  Exit list is exactly {-0x1, 0x12c1, 0}.
	   ⛔ Do NOT add `if (scalefactor_mod == 0) return ...` "for safety" — that returns a
	     code stock never returns.  The zero is handled where the oracle handles it, in
	     optic_calc_mod2reg/reg2mod, and reaching it requires debug mode ON anyway. */
	return OPTIC_STATUS_OK;				/*@ 0, oracle @0x109c4 */
}

/**
	Sets the laser age (system timestamp) and notifies the application.
*/
enum optic_errorcode cal_laser_age_set ( struct optic_device *p_dev,
					 const struct optic_timestamp *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	struct optic_calibrate *cal = &(p_ctrl->calibrate);

	if (param == NULL)
		return OPTIC_STATUS_ERR;		/*@ -1, oracle @0x11704 */

	cal->timestamp = param->seconds;		/*@ sw @0x116e0, $7 = ctrl+0x554 */

	/*@ The oracle posts the event UNCONDITIONALLY and DISCARDS the return; its own return is
	   a hard-coded 0 (`move $2,$zero` @0x116f0).  Call site @0x116b8:
	     a0 = ctrl+0x18   -> &event_worker
	     a1 = ctrl+0x68   -> &fifo_worker
	     a2 = 5           -> OPTIC_FIFO_TIMESTAMP
	     a3 = ctrl+0x554  -> &cal->timestamp   (THE STORED CELL, not the user buffer)
	     arg5 = 4         -> sizeof, set in the jal's DELAY SLOT
	   ⚠⚠ a3 IS THE CTRL CELL.  Posting &param->seconds would publish a pointer into the
	     ioctl kbuf, which optic_ll_copy REUSES across calls.
	   ⚠⚠ BOTH EXISTING POSTS IN THIS TREE ARE CONDITIONAL AND THIS ONE IS NOT
	     (drv_optic_common.c:1306 fires only on an update_laser_age boundary, :2064 only on
	     the learning path behind two compile-time switches).  Copying either shape would add
	     a guard the oracle does not have.
	   ⚠ The #ifndef is required, not stylistic: optic_fifo_write is declared under it. */
#ifndef OPTIC_LIBRARY
	(void) optic_fifo_write ( &(p_ctrl->event_worker),
				  &p_ctrl->fifo_worker,
				  OPTIC_FIFO_TIMESTAMP,
				  (void*) &(cal->timestamp),
				  sizeof(cal->timestamp) );
#endif

	return OPTIC_STATUS_OK;				/*@ 0, oracle @0x116f0 */
}

/**
	Reads back the MPD trimming flags.
*/
enum optic_errorcode cal_mpd_trimming_get ( struct optic_device *p_dev,
					    struct optic_mpd_trimming *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	struct optic_calibrate *cal = &(p_ctrl->calibrate);

	if (param == NULL)
		return OPTIC_STATUS_ERR;		/*@ -1, oracle @0x10af0 */

	/*@ ⚠ NO PRE-CLEAR, deliberately: the oracle @0x10aa0 is an exact mirror of the setter and
	   every one of the 20 bytes is written below.  The sibling getters that DO pre-clear
	   (slots 57/59/65/67) all have the `sb $zero` run in their disassembly; this one does
	   not.  A memset would be harmless and would not be what stock does. */
	param->p0_gain_cal     = cal->p0_gain_cal;	/* 0x5b8 */
	param->p1_gain_cal     = cal->p1_gain_cal;	/* 0x5bc */
	param->tia_offset_cal  = cal->tia_offset_cal;	/* 0x5c0 */
	param->p1_delta_offset = cal->p1_delta_offset;	/* 0x5c8 -- note the hole at 0x5c4 */
	param->p0_mpdxt_cal    = cal->p0_mpdxt_cal;	/* 0x5cc */

	return OPTIC_STATUS_OK;				/*@ 0, oracle @0x10aac */
}

/**
	Configures the MPD trimming flags.
*/
enum optic_errorcode cal_mpd_trimming_set ( struct optic_device *p_dev,
					    const struct optic_mpd_trimming
					    *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	struct optic_calibrate *cal = &(p_ctrl->calibrate);

	if (param == NULL)
		return OPTIC_STATUS_ERR;		/*@ -1, oracle @0x10a9c */

	/*@ Five plain `sw`, NO transform on any of them (0x5b8 @0x10a60, 0x5bc @0x10a6c,
	   0x5c0 @0x10a78, 0x5c8 @0x10a84, 0x5cc @0x10a94).
	   ⚠ p1_delta_offset IS STORED RAW HERE while the mpd_cfg path stores the INVERSE into
	     the SAME cell (@0xc974).  That asymmetry is the oracle's, not a transcription slip.
	   ⚠ NO debug gate, NO range check, NO apply call — exit list is exactly {-1, 0}. */
	cal->p0_gain_cal     = param->p0_gain_cal;
	cal->p1_gain_cal     = param->p1_gain_cal;
	cal->tia_offset_cal  = param->tia_offset_cal;
	cal->p1_delta_offset = param->p1_delta_offset;
	cal->p0_mpdxt_cal    = param->p0_mpdxt_cal;

	return OPTIC_STATUS_OK;				/*@ 0, oracle @0x10a58 */
}

/* 999y — the four payload sizes the oracle's cal slots 52/53/58/59/60/66/67 encode.  Each is
   only reachable with __PACKED__ and no padding; a tidy-up that drops the attribute compiles
   fine and produces a wrong ABI, which these turn into a build failure. */
typedef char optic_dbg_mpdxt_is_2[(sizeof (struct optic_dbg_mpdxt) == 2) ? 1 : -1];
typedef char optic_dbg_scalefactor_is_2[
	(sizeof (struct optic_dbg_scalefactor) == 2) ? 1 : -1];
typedef char optic_mpd_trimming_is_20[(sizeof (struct optic_mpd_trimming) == 20) ? 1 : -1];
typedef char optic_timestamp_is_4[(sizeof (struct optic_timestamp) == 4) ? 1 : -1];
/* 999z — the gain-correction / target-level payload sizes.  The two UNION asserts matter as
   much as the struct ones: the _IOWR ids for slots 61 and 63 encode max(in,out), so a union
   that drifts produces an id stock userland will not match. */
typedef char optic751_gain_correction_dbg_is_4[
	(sizeof (struct optic_gain_correction_dbg) == 4) ? 1 : -1];
typedef char optic751_gain_correction_set_is_8[
	(sizeof (struct optic_gain_correction_set) == 8) ? 1 : -1];
typedef char optic751_gain_correction_get_in_is_4[
	(sizeof (struct optic_gain_correction_get_in) == 4) ? 1 : -1];
typedef char optic751_gain_correction_get_out_is_4[
	(sizeof (struct optic_gain_correction_get_out) == 4) ? 1 : -1];
typedef char optic751_gain_correction_get_is_4[
	(sizeof (union optic_gain_correction_get) == 4) ? 1 : -1];
typedef char optic751_target_level_find_in_is_8[
	(sizeof (struct optic_target_level_find_in) == 8) ? 1 : -1];
typedef char optic751_target_level_find_union_is_8[
	(sizeof (union optic_target_level_find) == 8) ? 1 : -1];
/* 999za — the cfratio payload sizes.  struct optic_cfratio serves THREE slots (55 OUT,
   56 IN, 57 OUT) and its ids 0xc006d037 / 0x8006d038 / 0x4006d039 all encode 6 in the 13
   size bits at bit 16, so a drift here is a wire-ABI break at three verbs at once.
   ⭐ optic_cfratio_set == 10 is only reachable with NO padding: naturally aligned that
     struct would be 12, so this assert is what makes __PACKED__ load-bearing rather than
     decorative. */
typedef char optic751_cfratio_is_6[(sizeof (struct optic_cfratio) == 6) ? 1 : -1];
typedef char optic751_cfratio_set_is_10[
	(sizeof (struct optic_cfratio_set) == 10) ? 1 : -1];
typedef char optic751_cfratio_get_in_is_4[
	(sizeof (struct optic_cfratio_get_in) == 4) ? 1 : -1];
typedef char optic751_cfratio_get_is_6[
	(sizeof (union optic_cfratio_get) == 6) ? 1 : -1];

const struct optic_entry cal_function_table[OPTIC_CAL_MAX] =
{
/*  0 */  TE0    (FIO_CAL_DEBUG_ENABLE,                 cal_debug_enable),
/*  1 */  TE0    (FIO_CAL_DEBUG_DISABLE,                cal_debug_disable),
/*  2 */  TE0    (FIO_CAL_MM_ENABLE,                    cal_mm_enable),
/*  3 */  TE0    (FIO_CAL_MM_DISABLE,                   cal_mm_disable),
/*  4 */  TE1out (FIO_CAL_DEBUG_STATUS_GET,             sizeof(struct optic_debug_status),
							cal_debug_status_get),
/*  5 */  TE1out (FIO_CAL_LASER_AGE_GET,                sizeof(struct optic_timestamp),
                                        	        cal_laser_age_get),
/*  6 */  TE1in  (FIO_CAL_LASERREF_TABLE_SET,           sizeof(struct optic_laserref_set),
                                        		cal_laserref_table_set),
/*  7 */  TE2    (FIO_CAL_LASERREF_TABLE_GET,           sizeof(struct optic_laserref_get_in),
						        sizeof(struct optic_laserref_get_out),
							cal_laserref_table_get),
/*  8 */  TE1in  (FIO_CAL_IBIASIMOD_TABLE_SET,          sizeof(struct optic_ibiasimod_set),
                                        		cal_ibiasimod_table_set),
/*  9 */  TE2    (FIO_CAL_IBIASIMOD_TABLE_GET,          sizeof(struct optic_ibiasimod_get_in),
						        sizeof(struct optic_ibiasimod_get_out),
							cal_ibiasimod_table_get),
/* 10 */  TE1in  (FIO_CAL_VAPD_TABLE_SET,               sizeof(struct optic_vapd_set),
                                        		cal_vapd_table_set),
/* 11 */  TE2    (FIO_CAL_VAPD_TABLE_GET,               sizeof(struct optic_vapd_get_in),
						        sizeof(struct optic_vapd_get_out),
							cal_vapd_table_get),
/* 12 */  TE1in  (FIO_CAL_CORR_TABLE_SET,               sizeof(struct optic_corr_set),
                                        		cal_corr_table_set),
/* 13 */  TE2    (FIO_CAL_CORR_TABLE_GET,               sizeof(struct optic_corr_get_in),
						        sizeof(struct optic_corr_get_out),
							cal_corr_table_get),
/* 14 */  TE1in  (FIO_CAL_TCORREXT_TABLE_SET,           sizeof(struct optic_tcorrext_set),
                                        		cal_tcorrext_table_set),
/* 15 */  TE2    (FIO_CAL_TCORREXT_TABLE_GET,           sizeof(struct optic_tcorrext_get_in),
						        sizeof(struct optic_tcorrext_get_out),
							cal_tcorrext_table_get),
/* 16 */  TE1in  (FIO_CAL_INIT_BIAS_CURRENT_SET,        sizeof(struct optic_bias),
                                        		cal_init_bias_current_set),
/* 17 */  TE1out (FIO_CAL_INIT_BIAS_CURRENT_GET,        sizeof(struct optic_bias),
                                        		cal_init_bias_current_get),
/* 18 */  TE1in  (FIO_CAL_INIT_MOD_CURRENT_SET,         sizeof(struct optic_mod),
                                        		cal_init_mod_current_set),
/* 19 */  TE1out (FIO_CAL_INIT_MOD_CURRENT_GET,         sizeof(struct optic_mod),
                                        	        cal_init_mod_current_get),
/* 20 */  TE1out (FIO_CAL_ACT_BIAS_CURRENT_GET,         sizeof(struct optic_bias),
                                        		cal_actual_bias_current_get),
/* 21 */  TE1out (FIO_CAL_ACT_MOD_CURRENT_GET,          sizeof(struct optic_mod),
                                        	        cal_actual_mod_current_get),
/* 22 */  TE1in  (FIO_CAL_MPD_GAIN_SET,                 sizeof(struct optic_gain_set),
                                        		cal_mpd_gain_set),
/* 23 */  TE2    (FIO_CAL_MPD_GAIN_GET,                 sizeof(struct optic_gain_get_in),
						        sizeof(struct optic_gain_get_out),
                                        		cal_mpd_gain_get),
/* 24 */  TE1in  (FIO_CAL_MPD_DBG_GAIN_SET,             sizeof(struct optic_dbg_gain),
                                        		cal_mpd_dbg_gain_set),
/* 25 */  TE1out (FIO_CAL_MPD_DBG_GAIN_GET,             sizeof(struct optic_dbg_gain),
							cal_mpd_dbg_gain_get),
/* 26 */  TE1in  (FIO_CAL_MPD_CAL_CURRENT_SET,          sizeof(struct optic_cal_set),
                                        		cal_mpd_cal_current_set),
/* 27 */  TE2    (FIO_CAL_MPD_CAL_CURRENT_GET,          sizeof(struct optic_cal_get_in),
						        sizeof(struct optic_cal_get_out),
                                        		cal_mpd_cal_current_get),
/* 28 */  TE1in  (FIO_CAL_MPD_DBG_CAL_CURRENT_SET,      sizeof(struct optic_dbg_cal),
                                        		cal_mpd_dbg_cal_current_set),
/* 29 */  TE1out (FIO_CAL_MPD_DBG_CAL_CURRENT_GET,      sizeof(struct optic_dbg_cal),
							cal_mpd_dbg_cal_current_get),
/* 30 */  TE1in  (FIO_CAL_MPD_REF_CODEWORD_SET,         sizeof(struct optic_refcw_set),
                                        		cal_mpd_ref_codeword_set),
/* 31 */  TE2    (FIO_CAL_MPD_REF_CODEWORD_GET,         sizeof(struct optic_refcw_get_in),
						        sizeof(struct optic_refcw_get_out),
							cal_mpd_ref_codeword_get),
/* 32 */  TE1in  (FIO_CAL_MPD_DBG_REF_CODEWORD_SET,     sizeof(struct optic_dbg_refcw),
                                        		cal_mpd_dbg_ref_codeword_set),
/* 33 */  TE1out (FIO_CAL_MPD_DBG_REF_CODEWORD_GET,     sizeof(struct optic_dbg_refcw),
							cal_mpd_dbg_ref_codeword_get),
/* 34 */  TE1in  (FIO_CAL_MPD_OFFSET_SET,               sizeof(struct optic_tia_offset_set),
							cal_mpd_offset_set),
/* 35 */  TE2    (FIO_CAL_MPD_OFFSET_GET,               sizeof(struct optic_tia_offset_get_in),
							sizeof(struct optic_tia_offset_get_out),
							cal_mpd_offset_get),
/* 36 */  TE1in  (FIO_CAL_MPD_DBG_OFFSET_SET,           sizeof(struct optic_dbg_tia_offset),
							cal_mpd_dbg_offset_set),
/* 37 */  TE1out (FIO_CAL_MPD_DBG_OFFSET_GET,           sizeof(struct optic_dbg_tia_offset),
							cal_mpd_dbg_offset_get),
/* 38 */  TE0    (FIO_CAL_MPD_OFFSET_FIND,              cal_mpd_offset_find),
/* 39 */  TE1in  (FIO_CAL_MPD_LEVEL_SET,                sizeof(struct optic_level_set),
							cal_mpd_level_set),
/* 40 */  TE2    (FIO_CAL_MPD_LEVEL_GET,                sizeof(struct optic_level_get_in),
							sizeof(struct optic_level_get_out),
							cal_mpd_level_get),
/* 41 */  TE2    (FIO_CAL_MPD_LEVEL_FIND,               sizeof(struct optic_level_find_in),
							sizeof(struct optic_level_find_out),
							cal_mpd_level_find),
/* 42 */  TE1in  (FIO_CAL_MPD_POWERSAVE_SET,            sizeof(struct optic_powersave),
							cal_mpd_powersave_set),
/* 43 */  TE1out (FIO_CAL_MPD_POWERSAVE_GET,            sizeof(struct optic_powersave),
							cal_mpd_powersave_get),
/* 44 */  TE1in  (FIO_CAL_DCDC_APD_VOLTAGE_SET,         sizeof(struct optic_voltage),
							cal_dcdc_apd_voltage_set),
/* 45 */  TE1out (FIO_CAL_DCDC_APD_VOLTAGE_GET,         sizeof(struct optic_voltage),
							cal_dcdc_apd_voltage_get),
/* 46 */  TE1out (FIO_CAL_FUSES_GET,                    sizeof(struct optic_fusing),
							cal_fusing_get),
/* 47 */  TE2    (FIO_CAL_MEASURE_RSSI_1490_GET,        sizeof(struct optic_measure_rssi_1490_get_in),
							sizeof(struct optic_measure_rssi_1490_get_out),
							cal_measure_rssi_1490_get),
/* 48 */  TE1out (FIO_CAL_CURRENT_OFFSET_GET,           sizeof(struct optic_current_fine),
							cal_current_offset_get),
/* 49 */  TE1in  (FIO_CAL_RX_OFFSET_SET,                sizeof(struct optic_rx_offset),
							cal_rx_offset_set),
/* 50 */  TE1out (FIO_CAL_RX_OFFSET_GET,                sizeof(struct optic_rx_offset),
							cal_rx_offset_get),
/* 51 */  TE0    (FIO_CAL_RX_OFFSET_FIND,               cal_rx_offset_find),
/* 52 */  TE1in  (FIO_CAL_MPD_TRIMMING_SET,             sizeof(struct optic_mpd_trimming),
							cal_mpd_trimming_set),
/* 53 */  TE1out (FIO_CAL_MPD_TRIMMING_GET,             sizeof(struct optic_mpd_trimming),
							cal_mpd_trimming_get),
/* 54 */  TE1in  (FIO_CAL_CFRATIO_SET,                  sizeof(struct optic_cfratio_set),
							cal_cfratio_set),
/* 55 */  TE2    (FIO_CAL_CFRATIO_GET,                  sizeof(struct optic_cfratio_get_in),
							sizeof(struct optic_cfratio),
							cal_cfratio_get),
/* 56 */  TE1in  (FIO_CAL_DBG_CFRATIO_SET,              sizeof(struct optic_cfratio),
							cal_dbg_cfratio_set),
/* 57 */  TE1out (FIO_CAL_DBG_CFRATIO_GET,              sizeof(struct optic_cfratio),
							cal_dbg_cfratio_get),
/* 58 */  TE1in  (FIO_CAL_DBG_SCALEFACTOR_SET,          sizeof(struct optic_dbg_scalefactor),
							cal_dbg_scalefactor_set),
/* 59 */  TE1out (FIO_CAL_DBG_SCALEFACTOR_GET,          sizeof(struct optic_dbg_scalefactor),
							cal_dbg_scalefactor_get),
/* 60 */  TE1in  (FIO_CAL_LASER_AGE_SET,                sizeof(struct optic_timestamp),
							cal_laser_age_set),
/* 61 */  TE2    (FIO_CAL_TARGET_LEVEL_FIND,            sizeof(struct optic_target_level_find_in),
							sizeof(struct optic_level_find_out),
							cal_target_level_find),
/* 62 */  TE1in  (FIO_CAL_GAIN_CORRECTION_SET,          sizeof(struct optic_gain_correction_set),
							cal_gain_correction_set),
/* 63 */  TE2    (FIO_CAL_GAIN_CORRECTION_GET,          sizeof(struct optic_gain_correction_get_in),
							sizeof(struct optic_gain_correction_get_out),
							cal_gain_correction_get),
/* 64 */  TE1in  (FIO_CAL_DBG_GAIN_CORRECTION_SET,      sizeof(struct optic_gain_correction_dbg),
							cal_dbg_gain_correction_set),
/* 65 */  TE1out (FIO_CAL_DBG_GAIN_CORRECTION_GET,      sizeof(struct optic_gain_correction_dbg),
							cal_dbg_gain_correction_get),
/* 66 */  TE1in  (FIO_CAL_DBG_MPDXT_SET,                sizeof(struct optic_dbg_mpdxt),
							cal_dbg_mpdxt_set),
/* 67 */  TE1out (FIO_CAL_DBG_MPDXT_GET,                sizeof(struct optic_dbg_mpdxt),
							cal_dbg_mpdxt_get),


};

#endif

/*! @} */

/*! @} */
