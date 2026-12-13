/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/

/**
   \file drv_optic_goi.c
   \remarks This is the GPON Optical Interface program file, used for Lantiq's
            GPON Modem driver.
*/

#include "drv_optic_api.h"
#include "drv_optic_common.h"
#include "drv_optic_goi_interface.h"

#include "drv_optic_calc.h"
#include "drv_optic_mpd.h"
#include "drv_optic_mm.h"
#include "drv_optic_bosa.h"
#include "drv_optic_timer.h"
#include "drv_optic_ll_sys_gpon.h"
#include "drv_optic_ll_status.h"
#include "drv_optic_ll_pll.h"
#include "drv_optic_ll_fcsi.h"
#include "drv_optic_ll_mm.h"
#include "drv_optic_ll_rx.h"
#include "drv_optic_ll_tx.h"
#include "drv_optic_ll_pll.h"
#include "drv_optic_ll_mpd.h"
#include "drv_optic_ll_bert.h"
#include "drv_optic_ll_gpio.h"
#include "drv_optic_ll_int.h"
#include "drv_optic_ll_gtc.h"


/** \addtogroup MAPI_REFERENCE_GOI_INTERNAL Optical Interface API Reference - Internal
   @{
*/

/** \addtogroup OPTIC_GOI_INTERNAL Common GOI Interface - Internal

    This chapter describes the software interface to access and configure the
    GPON Optical Interface (PMA/PMD).
   @{
*/

/**
   Read general configuration data into the context.
*/
enum optic_errorcode goi_cfg_set ( struct optic_device *p_dev,
                                   const struct optic_goi_config *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	struct optic_config *config = &(p_ctrl->config);

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	/*@ read config parameters -- 7.5.1 wire names (patch 820, #186) */
	config->temperature_check_time =    param->temp_monitor_interval;
	config->temperature_thres_mpdcorr = param->temp_monitor_thres_mpd_corr;

	config->update_laser_age =          param->laser_age_store_cycle;
	p_ctrl->calibrate.timestamp =       param->laser_age;

	config->delay_tx_enable =           param->tx_enable_delay;

	/*@ #FAITHFUL-PORT(473 chip leftovers) 999zzzzzzzzzzl997, W605: 4.5.0's GPONSW-924 chip branch
	   (size_tx_fifo/delay_tx_disable = 2048/0 on A2x, 436/40 otherwise) is gone. 7.5.1's goi_cfg_set
	   @0x70cc stores neither field and tests no chip version, and optic_tx_init has taken the
	   oracle's constants since 999zzzzzzzzzzl3, so both members are now unwritten and unread. */
	/* NOTE: `temp_ref` is NOT a 7.5.1 wire field (the oracle's goi_cfg_set usage[] has 15
	   inputs and temp_ref is not one of them), so there is nothing to read here. It keeps
	   its zero-initialised value -- see the wire struct's comment for why that is the
	   ANSWER to the r131 "temp_ref has no writer" note rather than a symptom. */

	/*@ #FAITHFUL-999zzzzzzzzzzg6 (#380, W309 §2): PLAIN ASSIGNMENT, not `? true : false'.
	   The oracle stores the raw 32-bit wire word — `sw $3,0x5e4/0x5e8/0x5ec($4)`
	   @0x7134/0x7140/0x714c, fed by `lwl/lwr` at wire 0x12/0x16/0x1a — and hands it straight
	   back out of goi_cfg_get (`lw` @0x7268/0x7274/0x7280). Normalising here is what made
	   `optic goicg` report polarity_rx=1 where stock reports the 2 the caller wrote. The
	   members are `uint32_t` as of this patch, so the ternary is now also redundant. */
	config->rx_polarity_regular =       param->polarity_rx;
	config->bias_polarity_regular =     param->polarity_bias;
	config->mod_polarity_regular =      param->polarity_mod;

	config->temp_alarm_red_set =        param->temp_alarm_red_set;
	config->temp_alarm_red_clear =      param->temp_alarm_red_clear;
	config->temp_alarm_yellow_set =     param->temp_alarm_yellow_set;
	config->temp_alarm_yellow_clear =   param->temp_alarm_yellow_clear;

	config->tx_level_check_interval =   param->tx_level_check_interval;
	config->rogue_onu_threshold_p0 =    param->rogue_onu_threshold_p0;
	config->rogue_onu_threshold_p1 =    param->rogue_onu_threshold_p1;

	/* ready to read tables & read configs */
	p_ctrl->state.config_read[OPTIC_CONFIGTYPE_GOI] = true;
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
	   ORACLE goi_cfg_set @0x70cc: reads 0x78c @0x7158; `0x71c8 bne $2,$6,0x71e4' with $6 = 1 set @0x70e4.
	   ⚠ THE FLAG IS SET UNCONDITIONALLY AND THAT ASYMMETRY IS DELIBERATE. In all four
	   guarded oracle handlers the `config_read[]' store lands BEFORE or IN the branch --
	   `goi_cfg_set' stores at 0x71c4 immediately before the `bne' at 0x71c8, and
	   `goi_range_cfg_set' stores at 0x77e0 in the **DELAY SLOT** of the `bne' at 0x77dc, so
	   it executes on both arms. Moving the flag inside the `if' would be a real behaviour
	   change: the table/config readers gate on these flags, and a config that arrived but
	   did not trigger a transition must still be marked as read. */
	if (p_ctrl->state.current_state == OPTIC_STATE_INIT)
		optic_state_set ( p_ctrl, OPTIC_STATE_CONFIG );

	/*@ ⬜ NO "range check" HERE, AND THE ONE THAT USED TO BE IS GONE FOR TWO REASONS (#250 / 999zzv).
	   It read:
	       if (is_falcon_chip_a1x()) {
	               if (config->delay_tx_disable < 28) {
	                       config->delay_tx_disable = 28;
	                       return OPTIC_STATUS_POOR;      (that is -4001)
	               }
	       }

	   1. ⛔ THE ORACLE HAS NO SUCH REJECT. `goi_cfg_set` @0x70cc (300 B) returns exactly `{0, -1}`:
	      the -1 is a NULL check and there is NO `-0xfa1` anywhere in the span (byte scan for `f0 5f`
	      over all 300 bytes = 0, which covers every destination register). It performs **zero field
	      validation** — a straight-line unpack of all 50 payload bytes — and it returns 0 even when
	      `optic_state_set` fails (`0x71e8 move $2,$16` discards that rc, which ours also does).
	      ⇒ we were rejecting a configuration 7.5.1 accepts.

	   2. ⭐ AND IT WAS UNREACHABLE ANYWAY — it tested a value this function then ASSIGNED ITSELF (the
	      GPONSW-924 chip branch, removed by 999zzzzzzzzzzl997), never the payload. Exhaustively, with `is_falcon_chip_a1x()` =
	      `chip_version <= OPTIC_CHIP_A12` and `is_falcon_chip_a2x()` = `chip_version >= OPTIC_CHIP_A21`:
	        · a2x TRUE  -> `delay_tx_disable = 0`, and a1x cannot also be true -> the check is SKIPPED;
	        · a2x FALSE -> `delay_tx_disable = 40`, so if a1x is true `40 < 28` is FALSE, and if a1x is
	          also false the check is skipped.
	      There is no chip_version for which the body runs. GCC cannot fold it away (chip_version is a
	      runtime global), which is exactly why it was still EMITTED and why A4 saw the constant.
	      ⇒ The `config->delay_tx_disable = 28;` inside it was a write that could never happen.

	   ⚠ THIS IS NOT "REMOVING A SAFETY CHECK". It validated a constant we had just assigned, not an
	     input, and 28/40 is a hardware burst-timing parameter rather than an index — nothing was
	     being bounded. The genuine input-validation gaps found in the same A4 wave went the OTHER
	     way and were ADDED (999zzt, 999zzu). */
	return OPTIC_STATUS_OK;
}

/**
   Returns general configuration.
*/
enum optic_errorcode goi_cfg_get ( struct optic_device *p_dev,
				   struct optic_goi_config *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	struct optic_config *config = &(p_ctrl->config);

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	memset ( param, 0, sizeof(struct optic_goi_config) );

	param->temp_monitor_interval =      config->temperature_check_time;
	param->temp_monitor_thres_mpd_corr = config->temperature_thres_mpdcorr;

	param->laser_age_store_cycle =     config->update_laser_age;
	param->laser_age =                 p_ctrl->calibrate.timestamp;

	param->tx_enable_delay =           config->delay_tx_enable;

	/* delay_tx_disable / size_tx_fifo / temp_ref are INTERNAL-ONLY on 7.5.1 -- they are
	   absent from the oracle's goi_cfg_get output list, so reporting them here would put
	   4 extra bytes each on the wire and shift every following field. */

	param->polarity_rx =               config->rx_polarity_regular;
	param->polarity_bias =             config->bias_polarity_regular;
	param->polarity_mod =              config->mod_polarity_regular;

	param->temp_alarm_red_set =        config->temp_alarm_red_set;
	param->temp_alarm_red_clear =      config->temp_alarm_red_clear;
	param->temp_alarm_yellow_set =     config->temp_alarm_yellow_set;
	param->temp_alarm_yellow_clear =   config->temp_alarm_yellow_clear;

	param->tx_level_check_interval =   config->tx_level_check_interval;
	param->rogue_onu_threshold_p0 =    config->rogue_onu_threshold_p0;
	param->rogue_onu_threshold_p1 =    config->rogue_onu_threshold_p1;

	return OPTIC_STATUS_OK;
}

enum optic_errorcode goi_range_cfg_set ( struct optic_device *p_dev,
                                         const struct optic_range_config
                                     	 *param )
{
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	struct optic_config_range *range = &(p_ctrl->config.range);
	uint32_t memsize;
	uint16_t temp_diff, extcorr_min_old, extcorr_max_old,
	         extnom_min_old, extnom_max_old;
	uint8_t i;
	/*@ #FAITHFUL-FIX(999zzzzzzzzzzj9), W404 CAL-03: the new tables are built before anything is published */
	struct optic_table_temperature_corr *corr_new = NULL, *corr_old = NULL;
	struct optic_table_temperature_nom *nom_new = NULL, *nom_old = NULL;


	if (param == NULL)
		return OPTIC_STATUS_ERR;

	if ((param->tabletemp_extcorr_min == 0) ||
	    (param->tabletemp_extcorr_max == 0) ||
	    (param->tabletemp_extcorr_min >= param->tabletemp_extcorr_max))
		return OPTIC_STATUS_POOR;

	if ((param->tabletemp_extnom_min == 0) ||
	    (param->tabletemp_extnom_max == 0) ||
	    (param->tabletemp_extnom_min >= param->tabletemp_extnom_max))
		return OPTIC_STATUS_POOR;

	if ((param->tabletemp_intcorr_min == 0) ||
	    (param->tabletemp_intcorr_max == 0) ||
	    (param->tabletemp_intcorr_min >= param->tabletemp_intcorr_max))
		return OPTIC_STATUS_POOR;

	if ((param->tabletemp_intnom_min == 0) ||
	    (param->tabletemp_intnom_max == 0) ||
	    (param->tabletemp_intnom_min >= param->tabletemp_intnom_max))
		return OPTIC_STATUS_POOR;

	extcorr_min_old = range->tabletemp_extcorr_min;
	extcorr_max_old = range->tabletemp_extcorr_max;

	extnom_min_old = range->tabletemp_extnom_min;
	extnom_max_old = range->tabletemp_extnom_max;

	/*@ #FAITHFUL-FIX(999zzzzzzzzzzj9), W404 CAL-03 / W405 OR-04b / W418. The oracle publishes the new range
	   (sh 0x610..0x616 @0x75a0-0x75e8), THEN frees the old table (IFXOS_MemFree @0x776c/@0x7800) and
	   allocates the new one (IFXOS_MemAlloc @0x7774/@0x7808 = vmalloc, may sleep): across that sleep
	   om/0, ow/0 and the OTA worker index freed memory with the new range, and the timer-1 softirq
	   (optic_search_apd_saturation) can do so at any instant; a failed allocation leaves NULL behind
	   for ~100 unguarded readers. Here: allocate first (same sizes, same conditions: `old != new' is
	   `range != param' before the stores), fail with the oracle's -4003 having changed NOTHING, then
	   publish + swap + re-init with softirqs excluded (no sleep in that span: stores and the leaf
	   optic_init_temptable), and free the old tables last. Successful calls end in the same state. */
	if ((extcorr_min_old != param->tabletemp_extcorr_min) ||
	    (extcorr_max_old != param->tabletemp_extcorr_max) ||
	    (p_ctrl->table_temperature_corr == NULL)) {
		temp_diff = param->tabletemp_extcorr_max -
			    param->tabletemp_extcorr_min + 1;
		memsize = sizeof(struct optic_table_temperature_corr) *
		          temp_diff;
#ifdef OPTIC_LIBRARY
		corr_new = optic_malloc(memsize, MEM_TBL_TEMP_CORR);
#else
		corr_new = IFXOS_MemAlloc(memsize);
#endif
		if (corr_new == NULL)
			return OPTIC_STATUS_ALLOC_ERR;
	}
	if ((extnom_min_old != param->tabletemp_extnom_min) ||
	    (extnom_max_old != param->tabletemp_extnom_max) ||
	    (p_ctrl->table_temperature_nom == NULL)) {
		temp_diff = param->tabletemp_extnom_max -
			    param->tabletemp_extnom_min + 1;
		memsize = sizeof(struct optic_table_temperature_nom) *
			  temp_diff;
#ifdef OPTIC_LIBRARY
		nom_new = optic_malloc(memsize, MEM_TBL_TEMP_NOM);
#else
		nom_new = IFXOS_MemAlloc(memsize);
#endif
		if (nom_new == NULL) {
#ifndef OPTIC_LIBRARY
			if (corr_new != NULL)
				IFXOS_MemFree(corr_new);
#endif
			return OPTIC_STATUS_ALLOC_ERR;
		}
	}

#ifdef __KERNEL__
	local_bh_disable ();
#endif
	range->tabletemp_extcorr_min = param->tabletemp_extcorr_min;
	range->tabletemp_extcorr_max = param->tabletemp_extcorr_max;
	range->tabletemp_extnom_min  = param->tabletemp_extnom_min;
	range->tabletemp_extnom_max  = param->tabletemp_extnom_max;
	range->tabletemp_intcorr_min = param->tabletemp_intcorr_min;
	range->tabletemp_intcorr_max = param->tabletemp_intcorr_max;
	range->tabletemp_intnom_min  = param->tabletemp_intnom_min;
	range->tabletemp_intnom_max  = param->tabletemp_intnom_max;

	range->ibias_max             = param->ibias_max;
	range->imod_max              = param->imod_max;
	/*@ 999j: the oracle seeds the mod-saturation shadow from the SAME wire field,
	   here: `lbu $8,0x12($5)` / `lbu $9,0x13($5)` / `sll`+`or` / `sh $8,0x930($16)`
	   @0x7678-0x7688 -- wire offset 0x12 IS imod_max, assembled big-endian by hand.
	   We copy the already-decoded field rather than re-assembling the bytes. */
	p_ctrl->mod_sat_limit        = param->imod_max;
	range->iavg_max              = param->iavg_max;
	range->ibiasimod_max         = param->ibiasimod_max;
	for (i=OPTIC_BIAS; i<=OPTIC_MOD; i++)
		range->intcoeff_max[i] = param->intcoeff_max[i];

	range->vapd_min              = param->vapd_min;
	range->vapd_max              = param->vapd_max;
	range->sat_min               = param->sat_min;
	range->sat_max               = param->sat_max;
	/*@ #FAITHFUL-800: vcore and vddr min/max are not on the 7.5.1 wire; they keep whatever the
	   internal struct holds (0) and are still read by optic_calc_* -- see the note in
	   drv_optic_goi_interface.h. */
	range->power_report_min      = param->power_report_min;

	/* this block is configured and needed in monitor since
		confiugred in MPD */
	p_ctrl->config.monitor.oc_ibias_thr = param->oc_ibias_thr;
	p_ctrl->config.monitor.oc_imod_thr = param->oc_imod_thr;
	p_ctrl->config.monitor.oc_ibias_imod_thr = param->oc_ibias_imod_thr;
	/*@ #FAITHFUL-FIX(999zzzzzzzzzzj9), W404 CAL-03: swap in the tables built above (still softirq-excluded).
	   optic_init_temptable is a leaf that fails only for a type outside its switch; the loops keep
	   the oracle's order (corr types, then nom types) and stop at the first error as before. */
	if (corr_new != NULL) {
		corr_old = p_ctrl->table_temperature_corr;
		p_ctrl->table_temperature_corr = corr_new;
		/* init tables (reset quality flag) */
		for (i=OPTIC_TABLETYPE_TEMP_CORR_MIN;
		     i<=OPTIC_TABLETYPE_TEMP_CORR_MAX; i++) {
			ret = optic_init_temptable ( p_ctrl, i );
			if (ret != OPTIC_STATUS_OK)
				break;
		}
	}

	if ((ret == OPTIC_STATUS_OK) && (nom_new != NULL)) {
		nom_old = p_ctrl->table_temperature_nom;
		p_ctrl->table_temperature_nom = nom_new;
		nom_new = NULL;
		/* init tables (reset quality flag) */
		for (i=OPTIC_TABLETYPE_TEMP_NOM_MIN;
		     i<=OPTIC_TABLETYPE_TEMP_NOM_MAX; i++) {
			ret = optic_init_temptable ( p_ctrl, i );
			if (ret != OPTIC_STATUS_OK)
				break;
		}
	}
#ifdef __KERNEL__
	local_bh_enable ();
#endif
#ifndef OPTIC_LIBRARY
	if (corr_old != NULL)
		IFXOS_MemFree(corr_old);
	if (nom_old != NULL)
		IFXOS_MemFree(nom_old);
	if (nom_new != NULL)	/* built but not installed: a corr init failed first */
		IFXOS_MemFree(nom_new);
#endif
	if (ret != OPTIC_STATUS_OK)
		return ret;

	/* ready to read tables & read configs */
	p_ctrl->state.config_read[OPTIC_CONFIGTYPE_RANGE] = true;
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
	   ORACLE goi_range_cfg_set @0x7498: reads 0x78c @0x77d4; `0x77dc bne $3,$2,0x7844' with $2 = 1 @0x77d8.
	   ⚠ THE FLAG IS SET UNCONDITIONALLY AND THAT ASYMMETRY IS DELIBERATE. In all four
	   guarded oracle handlers the `config_read[]' store lands BEFORE or IN the branch --
	   `goi_cfg_set' stores at 0x71c4 immediately before the `bne' at 0x71c8, and
	   `goi_range_cfg_set' stores at 0x77e0 in the **DELAY SLOT** of the `bne' at 0x77dc, so
	   it executes on both arms. Moving the flag inside the `if' would be a real behaviour
	   change: the table/config readers gate on these flags, and a config that arrived but
	   did not trigger a transition must still be marked as read. */
	if (p_ctrl->state.current_state == OPTIC_STATE_INIT) {
		optic_state_set ( p_ctrl, OPTIC_STATE_CONFIG );
		return ret;
	}

	/*@ 999zzzzg range_cfg_mpd_reinit -- THE MISSING TAIL CALL. A range-config change taken
	   OUTSIDE state INIT must RE-INITIALISE THE MPD, and we never did it.
	   ORACLE goi_range_cfg_set, re-derived from the disassembly (every line below is DATA):
	     77dc  bne  $3, $2, 0x7844   ; $3 = ctrl[0x78c] = FSM state, $2 = 1 = INIT
	     77e0  sw   $2, 0x7d4($16)   ; DELAY SLOT -- config_read[] = 1 on BOTH arms
	     77e4  j    0x7834           ; the `== INIT' arm
	     7834  jal  optic_state_set  ; a1 = 2 (CONFIG), set in the delay slot @0x7838
	     7840  move $2, $zero        ; ...and returns 0, DISCARDING state_set's own rc
	     7844  ...epilogue restores $ra/$16-$20...
	     7860  j    optic_mpd_init   ; the `!= INIT' arm: TAIL CALL, a0 = ctrl set @0x7858
	   `optic_mpd_init' has exactly THREE callers in the oracle (re_callees.py --callers):
	   `optic_bosa_init' (jal), `mpd_cfg_set' (tail) and this one (tail). We had the first two
	   and not this one -- which is precisely the ko_audit MISSING-CALLEE row.
	   ⚠ 0x7860 is a `j', not a `jal', so `optic_mpd_init's rc IS this handler's rc and reaches
	   userland unmodified. Same shape `mpd_cfg_set' already uses at drv_optic_mpd.c:173.
	   WHY IT MATTERS: the temperature tables this handler just freed, re-allocated and re-filled
	   ARE the MPD's working set. Stock re-programs the MPD from the new range; we returned OK and
	   left it running on thresholds derived from the range that was just replaced.
	   ⛔ NOT unconditional. On the INIT arm the oracle only advances the FSM, because the normal
	   CONFIG->TABLE_INIT->TABLE_CALC->CALIBRATE walk reaches `optic_mpd_init' anyway through
	   `optic_bosa_init'. Calling it here too would double-init the MPD during initial config.
	   ⚠ `ret' is provably OPTIC_STATUS_OK on the INIT arm (every earlier error path returns
	   early), so returning it here matches the oracle's literal `move $2,$zero'. */
	return optic_mpd_init ( p_ctrl );
}

enum optic_errorcode goi_range_cfg_get ( struct optic_device *p_dev,
                                         struct optic_range_config *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	struct optic_config_range *range = &(p_ctrl->config.range);
	uint8_t i;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	memset ( param, 0, sizeof(struct optic_range_config) );

	param->tabletemp_extcorr_min = range->tabletemp_extcorr_min;
	param->tabletemp_extcorr_max = range->tabletemp_extcorr_max;
	param->tabletemp_extnom_min  = range->tabletemp_extnom_min;
	param->tabletemp_extnom_max  = range->tabletemp_extnom_max;
	param->tabletemp_intcorr_min = range->tabletemp_intcorr_min;
	param->tabletemp_intcorr_max = range->tabletemp_intcorr_max;
	param->tabletemp_intnom_min  = range->tabletemp_intnom_min;
	param->tabletemp_intnom_max  = range->tabletemp_intnom_max;

	param->ibias_max             = range->ibias_max;
	param->imod_max              = range->imod_max;
	param->iavg_max              = range->iavg_max;
	param->ibiasimod_max         = range->ibiasimod_max;
	for (i=OPTIC_BIAS; i<=OPTIC_MOD; i++)
		param->intcoeff_max[i] = range->intcoeff_max[i];

	param->vapd_min              = range->vapd_min;
	param->vapd_max              = range->vapd_max;
	param->sat_min               = range->sat_min;
	param->sat_max               = range->sat_max;
	/*@ #FAITHFUL-800: vcore/vddr left the wire; power_report_min and iavg_max joined it. */
	param->power_report_min      = range->power_report_min;

	/*@ #FAITHFUL-810: the three over-current thresholds are OUTPUT parameters of this verb in
	   the oracle's own usage[] block (payload 0x20/0x22/0x24), and this getter never assigned
	   them -- so `optic goircg` returned the memset ZERO for all three while
	   goi_range_cfg_set (:218-220) had been storing them correctly the whole time.
	   ⚠ They live in config.MONITOR, not config.range: the setter puts them there because MPD
	   is what consumes them (see its comment at :216). Read them back from the SAME place, or
	   this getter reports a different variable than the setter wrote.
	   🔴 This was a BROKEN INSTRUMENT, not a missing value: the zero it printed was read for
	   a whole session as evidence that the config path never supplied the thresholds, and a fix
	   was nearly written into the overlay for a defect that was never there. A probe that
	   cannot distinguish "not configured" from "not reported" must never render a verdict. */
	param->oc_imod_thr           = p_ctrl->config.monitor.oc_imod_thr;
	param->oc_ibias_thr          = p_ctrl->config.monitor.oc_ibias_thr;
	param->oc_ibias_imod_thr     = p_ctrl->config.monitor.oc_ibias_imod_thr;

	return OPTIC_STATUS_OK;
}

enum optic_errorcode goi_table_set ( struct optic_device *p_dev,
                                     const struct optic_transfer_table_set
                                     *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	enum optic_errorcode ret;
	uint16_t temp_min, temp_max;
	uint8_t t = param->table_type - OPTIC_TABLETYPE_INTERN_MIN;
	bool complete = true;

	if (param->table_type > OPTIC_TABLETYPE_INTERN_MAX)
		return OPTIC_STATUS_POOR;

	if (p_ctrl->state.config_read[OPTIC_CONFIGTYPE_GOI] == false) {
		OPTIC_DEBUG_ERR("call goi_cfg_set() first");
		return OPTIC_STATUS_ERR;
	}

	/* don't init table (in config phase) few times.. */
	if ((p_ctrl->state.current_state == OPTIC_STATE_CONFIG)
	    && (p_ctrl->state.table_read[t] == true)) {
		return OPTIC_STATUS_OK;
	}

	if (IFXOS_MutexGet(&p_ctrl->access.table_lock) != IFX_SUCCESS)
		return OPTIC_STATUS_ERR;

	ret = optic_write_temptable ( p_ctrl, param->table_type,
				      param->table_depth, param->p_data,
				      &temp_min, &temp_max, &complete);
	if (ret != OPTIC_STATUS_OK) {
		IFXOS_MutexRelease(&p_ctrl->access.table_lock);
		return ret;
	}

	/* table complete or gaps -> interpolation? */
	if (complete == false) {
   		ret = optic_complete_table ( p_ctrl, param->table_type,
					     temp_min, temp_max );
		IFXOS_MutexRelease(&p_ctrl->access.table_lock);

		if (ret != OPTIC_STATUS_OK)
			return ret;
	} else
		IFXOS_MutexRelease(&p_ctrl->access.table_lock);

	/* mark table as read */
	p_ctrl->state.table_read[t] = true;

	/* don't init table (in config phase) few times.. */
	if (p_ctrl->state.current_state == OPTIC_STATE_CONFIG)
		optic_state_set ( p_ctrl, OPTIC_STATE_TABLE_INIT );

	return ret;
}

enum optic_errorcode goi_table_get ( struct optic_device *p_dev,
                                     const struct optic_transfer_table_get_in
				     *param_in,
				     struct optic_transfer_table_get_out
				     *param_out )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	enum optic_errorcode ret;
	uint8_t t = param_in->table_type - OPTIC_TABLETYPE_INTERN_MIN;

	param_out->table_depth = 0;

	if (param_in->table_type > OPTIC_TABLETYPE_INTERN_MAX)
		return OPTIC_STATUS_POOR;

	if (p_ctrl->state.table_read[t] == false)
		return OPTIC_STATUS_TABLE_UNINIT;

	if (IFXOS_MutexGet(&p_ctrl->access.table_lock) != IFX_SUCCESS)
		return OPTIC_STATUS_ERR;

	ret = optic_read_temptable ( p_ctrl,
					   param_in->table_type,
					   param_in->table_depth,
					   param_in->p_data,
					   param_in->quality,
					   &(param_out->table_depth));

	IFXOS_MutexRelease(&p_ctrl->access.table_lock);

	return ret;
}

/** The goi_init function is called upon GPON system startup to provide initial
    settings for the GPON Optical Interface hardware module.

    Fused calibration values (from chip production) are read and stored in
    hardware registers and software variables.

    Configuration settings and calibration parameters (from system production,
    system = SoC + PCB + BOSA/OMU) are read from an external non-volatile memory
    and stored in internal tables and variables.
*/
enum optic_errorcode goi_init ( struct optic_device *p_dev )
{
	return goi_init_ctrl (p_dev->p_ctrl);
}

/** The GOI_StatusGet function provides a summary of status information
    that is available for the GPON Optical Interface hardware module.
*/
/*  Hardware Programming Details
     The status information is read from the following hardware registers:
     -
*/
enum optic_errorcode goi_status_get ( struct optic_device *p_dev,
			              struct optic_status *param)
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	struct optic_config_omu *omu = &(p_ctrl->config.omu);
	struct optic_interrupts *irq = &(p_ctrl->state.interrupts);
	enum optic_errorcode ret;
	uint32_t lol, los;
	enum optic_activation mode, predrv_mode;

	memset(param, 0x00, sizeof(struct optic_status));
	
	param->mode = p_ctrl->config.mode;
	switch (p_ctrl->state.current_state) {
		case OPTIC_STATE_PLL_ERROR:
			param->goi_ready = 255;
			break;
		case OPTIC_STATE_RUN:
		case OPTIC_STATE_MEASURE:
			param->goi_ready = 1;
			break;
		default:
			param->goi_ready = 0;
			break;
	}

	/*@ rx/tx enable
	   ⭐⭐ 999zzzzzzz3 — THE MODE GUARD IS {OMU, BOSA} ONLY, AND THE BOSA TX SOURCE IS THE
	     PREDRIVER **ALONE**. Both decoded from the oracle `goi_status_get' @0x7b28 (324 B).
	   (A) THE GUARD EXCLUDES OPTIC_BOSA_2. @0x7b80-0x7b8c:
	         7b80  lw    $2, 0x5fc($17)     config.mode
	         7b84  addiu $3, $2, -0x1       mode - 1
	         7b88  sltiu $3, $3, 0x2        (unsigned)(mode-1) < 2  ==  mode in {1,2}
	         7b8c  beqz  $3, 0x7c08         mode NOT in {1,2} -> skip the whole PLL block
	       With NOMODE=0, OMU=1, BOSA=2, BOSA_2=3, that admits exactly OMU and BOSA. We also
	       admitted BOSA_2 and therefore performed two PLL reads 7.5.1 never performs in that
	       mode, reporting rx/tx enable where stock reports both false.
	       ⇒ THIRD OCCURRENCE of "OPTIC_BOSA_2 is not OPTIC_BOSA" in this driver (999zzzzz8 was
	         the same mistake in goi_ext_status_get's extended-status arm). The oracle
	         consistently treats mode 3 as unsupported rather than as a BOSA variant.
	   (B) FOR BOSA THE PREDRIVER READ *REPLACES* THE SECOND PLL READ -- it is an ALTERNATIVE,
	       not a modifier. @0x7bc4:
	         7bc4  bne   $3, $2, 0x7bdc     $3 = config.mode reloaded, $2 = 2
	         7bc8  addiu $4, $zero, 0x1     DELAY SLOT -- runs on BOTH arms
	         7bcc  jal   optic_ll_fcsi_predriver_switch_get     (mode == 2)
	         7bd0  addiu $4, $sp, 0x18      DELAY SLOT -- REDEFINES $4 to &tmp
	         7bdc  jal   optic_ll_pll_module_get                (mode != 2, i.e. OMU)
	         7be0  addiu $5, $sp, 0x18      DELAY SLOT -- $4 is still the 1 from 0x7bc8
	       So OMU reads PLL module 1 and BOSA reads the predriver; neither reads both. We read
	       PLL_TX unconditionally and then ANDed the predriver into it, which can report
	       tx_enable false where stock reports true (PLL_TX disabled but predriver enabled).
	       ⚠ The two delay slots are why this is easy to misread: the `$4 = 1' at 0x7bc8 looks
	         like it feeds the predriver call, but 0x7bd0 overwrites $4 with &tmp on exactly
	         that path -- the 1 is the module index for the OTHER arm.
	       ⇒ SAME DEFECT AS 999zzzzz4, which removed a PLL term ANDed into
	         bosa_tx_status_get's tx_enable. Fixed there, missed here.
	   (C) THE PREDRIVER STATUS IS PROPAGATED, NOT SWALLOWED. The single error test at
	       @0x7be4 `bnez $2, 0x7c5c' sits AFTER the join of both arms, so it covers the
	       predriver call as well as the PLL call. We wrote `if (ret == OPTIC_STATUS_OK && ...)',
	       which treats a failed predriver read as "leave tx_enable alone" and returns OK --
	       handing userland a fabricated status instead of the error stock returns.
	   ⚠ `optic_ll_pll_module_get(OPTIC_PLL_RX, ...)' stays FIRST and feeds rx_enable: the
	     oracle's module 0 is our OPTIC_PLL_RX (first in `enum optic_pll_module') and its
	     result lands in the out struct at +0x4, which is where our rx_enable sits -- verified
	     by comparing store offsets in both binaries rather than by header arithmetic, since
	     `optic_status' is a wire struct with no complete DWARF. */
	if ((p_ctrl->config.mode == OPTIC_OMU) ||
	    (p_ctrl->config.mode == OPTIC_BOSA)) {

		/*@ read rx state -- oracle module 0 @0x7b98 */
		ret = optic_ll_pll_module_get ( OPTIC_PLL_RX, &mode );
		if (ret != OPTIC_STATUS_OK)
			return ret;

		param->rx_enable = (mode == OPTIC_ENABLE) ? true : false;

		/*@ read tx state -- ONE source, selected by mode (@0x7bc4) */
		if (p_ctrl->config.mode == OPTIC_BOSA) {
			ret = optic_ll_fcsi_predriver_switch_get ( &predrv_mode );
			if (ret != OPTIC_STATUS_OK)
				return ret;
			mode = predrv_mode;
		} else {
			ret = optic_ll_pll_module_get ( OPTIC_PLL_TX, &mode );
			if (ret != OPTIC_STATUS_OK)
				return ret;
		}

		param->tx_enable = (mode == OPTIC_ENABLE) ? true : false;
	} else {
		param->rx_enable = false;
		param->tx_enable = false;
	}

	switch (p_ctrl->config.mode) {
	case OPTIC_OMU:
		/* don't use packed structure-element directly */
		ret = optic_ll_int_omu_get ( omu->signal_detect_avail,
					     irq, &los, &lol );
		if (ret != OPTIC_STATUS_OK)
			return ret;

		param->loss_of_signal = los;
		break;
	/*@ ⭐ (D) OPTIC_BOSA_2 BELONGS IN THE DEFAULT ARM HERE TOO. The oracle's three-way at
	     @0x7c08 tests only the two literals and lets everything else fall through:
	       7c00  lw    $2, 0x5fc($17)      config.mode  (RELOADED -- 0x7c08 is a JOIN)
	       7c04  addiu $3, $zero, 0x1
	       7c08  beq   $2, $3, 0x7c20      mode == 1 -> optic_omu_alarms_get
	       7c0c  addiu $4, $zero, 0x2      DELAY SLOT
	       7c10  beq   $2, $4, 0x7c44      mode == 2 -> ext bit 29 of ctrl+0x8f4
	       7c14  move  $2, $zero
	       7c18  j     0x7c54              else ...
	       7c1c  sw    $3, 0xc($16)        DELAY SLOT: loss_of_signal = 1  ($3 still 1)
	     So NOMODE(0) AND BOSA_2(3) both report loss_of_signal = TRUE, where we reported
	     bit 29 for BOSA_2 -- i.e. a real alarm value in a mode stock considers unsupported.
	   ⚠ 0x7c08 IS REACHED TWO WAYS and the second is a FALL-THROUGH from 0x7c00, which is why
	     the mode is reloaded there. A `grep' for the branch target finds ONE reference and
	     makes the block look single-entry; on that reading both `beq's are provably not-taken
	     and `optic_omu_alarms_get' looks like dead code. It is not -- a fall-through has no
	     textual reference to find. Reachability is not a grep question. */
	case OPTIC_BOSA:
		param->loss_of_signal = irq->signal_lost;
		break;
	default:
		param->loss_of_signal = true;
		break;
	}

	return OPTIC_STATUS_OK;
}


/** The GOI_StatusGet function provides a summary of status information
    that is available for the GPON Optical Interface hardware module.
*/
/*  Hardware Programming Details
     The status information is read from the following hardware registers:
     -
*/
enum optic_errorcode goi_ext_status_get ( struct optic_device *p_dev,
			              struct optic_ext_status *param)
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	struct optic_config_omu *omu = &(p_ctrl->config.omu);
	struct optic_interrupts *irq = &(p_ctrl->state.interrupts);
	enum optic_errorcode ret;
	enum optic_statetype state[OPTIC_STATE_HISTORY_DEPTH];
	uint8_t i, max;
	uint16_t cur;
	uint32_t lol, los;
	struct optic_calibrate *cal = &(p_ctrl->calibrate);

	memset(param, 0x00, sizeof(struct optic_ext_status));

	param->chip = chip_version;
	/*@ 7.5.1 reads the fuse LIVE here rather than using the cached copy:
	   goi_ext_status_get @0x7ca4 does `jal optic_ll_fuse_format_get` and stores
	   the result with `sb $2,0x2($16)`.  (The `sh $2,0x0($16)` at 0x7ca8 is that
	   jal's DELAY SLOT, so it stores the PRE-call $2 = chip_version — reading it
	   as a second fuse_format store is the delay-slot trap, and it is also why the
	   `param->chip` assignment above is the oracle's own neighbour here.)
	   Fuses are OTP, so live-vs-cached cannot differ; the call is what makes the
	   callee reachable and retires the MISSING-CALLEE debt row. */
	param->fuse_format = optic_ll_fuse_format_get ();

	ret = optic_state_get ( p_ctrl, state );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	for (i=0; i<OPTIC_STATE_HISTORY_DEPTH; i++)
		param->state_history[i] = state[i];

	max = sizeof(param->config_read) / sizeof(param->config_read[0]);
	for (i=0; i<max; i++)
		param->config_read[i] = p_ctrl->state.config_read[i];

	max = sizeof(param->table_read) / sizeof(param->table_read[0]);
	for (i=0; i<max; i++)
		param->table_read[i] = p_ctrl->state.table_read[i];

	param->mode = p_ctrl->config.mode;
	param->rx_offset = p_ctrl->calibrate.rx_offset;
	/*@ #FAITHFUL-999zzzzzzzzzzh1 (W329 O1-§13): ORACLE goi_ext_status_get @0x7d2c/0x7d3c and @0x7d44/0x7d4c emits the
	   LITERALS 78<<8 = 0x4e00 (payload +0x20) and 95<<8 = 0x5f00 (+0x1e); it never reads
	   monitor.bias_max/mod_max. Ours read the monitor fields, which are .bss-zero until the first
	   optic_mpd_init -- so `optic goies` reported mod_max=0 bias_max=0 for the whole insmod-to-bring-up
	   window and for as long as the GOI sat in INIT. Same treatment goi_ranges_get already uses. */
	param->bias_max = OPTIC_CALC_BIASMAX << OPTIC_FLOAT2INTSHIFT_CURRENT;
	param->mod_max = OPTIC_CALC_MODMAX << OPTIC_FLOAT2INTSHIFT_CURRENT;

	/*@ 🔴🔴 #FAITHFUL-PORT(999zzzzzzzzzz5) — W173 GAP 2 — A STALE COPY OF goi_status_get, AND
	   THE ORACLE DOES NOT OPEN-CODE THIS AT ALL.
	   7.5.1's `goi_ext_status_get` CALLS `goi_status_get` and copies three words out of its
	   reply (inner+0x04 -> out+0x24, inner+0x08 -> out+0x28, inner+0x0c -> out+0x4c); its
	   callee list contains NEITHER `optic_ll_pll_module_get` NOR
	   `optic_ll_fcsi_predriver_switch_get`, so both calls below were ours-only. We inherited the
	   PRE-999zzzzzzz3 shape here and that patch fixed only the sibling, leaving FOUR divergences
	   live in this copy. All four are corrected below, in the form the sibling `goi_status_get`
	   in this same file already uses — read its comment for the disassembly.
	     (1) THE GUARD ADMITTED OPTIC_BOSA_2. The oracle's inner is
	         `(unsigned)(mode - 1) < 2` = {OMU, BOSA} only, so in mode 3 stock reports rx/tx
	         BOTH FALSE and we reported live PLL state. Fourth occurrence of "OPTIC_BOSA_2 is
	         not OPTIC_BOSA" in this driver.
	     (2) THE TX SOURCE IS ONE OR THE OTHER, NOT BOTH. We read PLL_TX unconditionally and
	         then ANDed the predriver in; the oracle SELECTS by mode — OMU reads PLL module 1,
	         BOSA reads the predriver, neither reads both. Ours could report tx_enable false
	         where stock reports true (PLL_TX down but predriver up).
	     (3) A FAILED PREDRIVER READ WAS SWALLOWED. `ret == OPTIC_STATUS_OK && ...` treated it
	         as "leave tx_enable alone" and returned OK, handing userland a fabricated status
	         where the oracle's error test sits after the join and PROPAGATES.
	   ⚠ (4) IS THE ONE WITH NO SIBLING PRECEDENT, AND IT IS A CONTROL DEPENDENCY RATHER THAN A
	     VALUE: the oracle's `beqz $2,0x7da4` @0x7d64 tests the inner reply's tx_enable word and
	     SKIPS `optic_mpd_bias_get`/`optic_mpd_mod_get` entirely when TX reads disabled, leaving
	     out+0x2c/out+0x2e at their memset-0. We called both unconditionally and reported LIVE
	     bias/modulation where stock reports ZERO. Safe to reproduce here precisely because this
	     function already does `memset(param, 0, sizeof(...))` at entry — so skipping the two
	     reads yields the oracle's zeros rather than garbage. */
	/*@ #FAITHFUL-999zzzzzzzzzzj1 C6 (W388/W394): 7.5.1 CALLS goi_status_get (@0x7d48) and DISCARDS its rc,
	   copying inner +0x4/+0x8/+0xc (rx_enable / tx_enable / loss_of_signal) to out +0x24/+0x28/+0x4c
	   (@0x7d50-0x7d68). The copy above used to return goi_status_get's error itself: on an FCSI predriver
	   timeout (-0x1005) stock replies tx=0, los=0 and returns 0, ours returned -0x1005. The four fixes the
	   open-coded copy carried are goi_status_get's own (its comment has the disassembly). */
	{
		struct optic_status inner;

		(void) goi_status_get ( p_dev, &inner );
		param->rx_enable = inner.rx_enable;
		param->tx_enable = inner.tx_enable;
		param->loss_of_signal = inner.loss_of_signal;
	}

	/** read abias/amod (not "init" value)
	    ⚠ GATED ON tx_enable — divergence (4) above. The oracle skips both reads when TX is
	    disabled and leaves the two fields at memset-0; do NOT hoist these out of the `if`. */
	if (param->tx_enable) {
		/* don't use packed structure-element directly */
		ret = optic_mpd_bias_get ( p_ctrl, false, &cur);
		if (ret != OPTIC_STATUS_OK)
				return ret;

		param->bias_current = cur;

		/* don't use packed structure-element directly */
		ret = optic_mpd_mod_get ( p_ctrl, false, &cur );
		if (ret != OPTIC_STATUS_OK)
				return ret;

		param->modulation_current = cur;
	}

	param->meas_power_1490_rssi   = cal->meas_power_1490_rssi;
	param->meas_power_1550_rssi   = cal->meas_power_1550_rssi;
	param->meas_power_1550_rf     = cal->meas_power_1550_rf;

	param->meas_voltage_1490_rssi = cal->meas_voltage_1490_rssi;
	param->meas_current_1490_rssi = cal->meas_current_1490_rssi;
	/*@ #FAITHFUL-999zzzh: is_positive is GONE from this payload — the oracle has no such member and
	   ours displaced every field after it. (The internal calibrate sign flag is deleted too -- #446.)
	   🔴🔴 BOTH PREMISES OF THE COMMENT BELOW WERE TRUE AND ARE NOW FALSE — REWRITTEN 999zzzzzz7.
	   It used to read: "⬜ AND meas_voltage_ddmi IS DELIBERATELY LEFT AT ITS memset ZERO: the
	   oracle reads optic_ctrl+0x582 (or an optic_float_init fallback), and our port computes no
	   DDMI value at all — the oracle's own mm slot 10 FIO_MM_DDMI_ELECTRICAL_VOLTAGE_GET is an
	   ABSENT SLOT here. Do not invent a source; port the measurement first."
	   Both halves held when written and stopped holding on 2026-08-22, when the DDMI cluster
	   landed (999zzzzc4..c9): slot 10 is LIVE at id 0x4004cb0a and drv_optic_mm.c:896 writes
	   `calibrate.meas_voltage_ddmi'. Nothing rewrote the comment, so it kept adjudicating a gap
	   that had already been unblocked — the "a fix does not update its own ticket" shape.
	   ⭐ THE ORACLE HAS TWO ARMS HERE, NOT AN UNCONDITIONAL COPY, gated on `ctrl+0x688` — which is
	   our `config.measurement.t_src` (decoded independently by W19:215 and W21 §0 item 1, and
	   re-confirmed by W96 §3.5 from the store side):
	       7ddc  lw    $2, 0x688($17)      the temperature-source selector, 32-bit
	       7de0  bnez  $2, 0x7dfc          NON-ZERO -> the measured arm (lhu ctrl+0x582)
	       7de4  addiu $4, $zero, 0x21     DELAY SLOT, so 33 loads on BOTH arms
	       7de8  addiu $5, $zero, 0xa
	       7df0  addiu $6, $zero, 0xe      -> optic_float_init(33, 10, 14) = 54067
	   ⚠ THE TEST IS `!= 0', NOT `== 1'. W96 measured this explicitly and flagged that other
	     readers of `ctrl+0x688' in the module DO test `== 1' — the predicate is site-specific, so
	     do not normalise it to match its neighbours.
	   ⚠ AND THE FIELD IS A VOLTAGE, NOT A TEMPERATURE. The oracle's own `usage[]` and its printf
	     both name `OUT+0x38` `meas_voltage_ddmi`; `t_src` only SELECTS which source feeds it.
	     W96 refuted the "temperature" reading of this gate.
	   ⭐ 54067 = (33 << 14) / 10 = 3.3 V in Q14 units, and our tree already spells it exactly this
	     way at drv_optic_mm.c:503 for `voltage_fine_val` — so the fallback is the SAME constant
	     produced by the SAME call, not a new magic number. */
	if (p_ctrl->config.measurement.t_src != 0)
		param->meas_voltage_ddmi = cal->meas_voltage_ddmi;
	else
		param->meas_voltage_ddmi =
			(uint16_t) optic_float_init ( 33, 10, 14 );
	param->meas_voltage_1550_rssi = cal->meas_voltage_1550_rssi;
	param->meas_voltage_1550_rf   = cal->meas_voltage_1550_rf;

	/** \todo: lol (bosa) feedback */
	/*@ #FAITHFUL-999zzzzzzzzzzj1 C6: this switch sets loss_of_lock ONLY (out+0x50); loss_of_signal came
	   from goi_status_get above. OMU: optic_omu_alarms_get's lol with its rc unread (@0x7e30/0x7e40 —
	   the oracle's lol stack slot is not initialised; ours is 0 so an error can never publish stack). */
	switch (p_ctrl->config.mode) {
	case OPTIC_OMU:
		lol = 0;
		/* don't use packed structure-element directly */
		(void) optic_ll_int_omu_get ( omu->signal_detect_avail,
					      irq, &los, &lol );
		param->loss_of_lock = lol;
		break;
	/*@ 🔴 999zzzzz8 (W96 §3.5) — BOSA_2 BELONGS IN THE DEFAULT ARM, NOT WITH BOSA. The oracle's
	   switch tests the mode against **1 and 2 ONLY**, so mode 3 falls through to the default:
	       7e04  lw    $2, 0x5fc($17)        the mode, a 32-bit field
	       7e08  addiu $3, $zero, 0x1
	       7e0c  beq   $2, $3, 0x7e24        == 1 (OMU)  -> optic_omu_alarms_get
	       7e10  addiu $4, $zero, 0x2        DELAY SLOT
	       7e14  beq   $2, $4, 0x7e44        == 2 (BOSA) -> ext(ctrl->[0x8f4], 28, 1)
	       7e1c  j     0x7e50
	       7e20  sw    $3, 0x50($16)         DEFAULT: the literal 1, in the `j' DELAY SLOT
	   ⚠ `$3` still holds the 1 loaded at 0x7e08, and the store is in the delay slot — read at
	     address order alone this looks like it belongs to the `== 1` arm. It does not.
	   ⇒ `enum optic_manage_mode` is NOMODE=0, OMU=1, BOSA=2, **BOSA_2=3**, so in BOSA_2 stock
	     reports `loss_of_lock`/`loss_of_signal` as a HARD 1, while we were reporting the live IRQ
	     bits. Grouping BOSA_2 with BOSA is the 4.5.0 habit — most of our tree treats the two
	     together and is right to — but THIS site is one where 7.5.1 does not.
	   ⚠ Both fields move together because both are set in this one switch, but their oracle
	     sources DIFFER and neither is the other's bit: `loss_of_lock` (OUT+0x50) is
	     `ext(ctrl->[0x8f4], 0x1c, 1)` = **bit 28** at 0x7e48, while `loss_of_signal` (OUT+0x4c)
	     comes from `goi_status_get`'s own three-way on the same mode word, whose BOSA arm is
	     **bit 29** (W96 §7). Do not "unify" them onto one bit.
	   ✅ SETTLED 2026-09-01 (999zzzzzzzz5), and the answer is YES — this used to read "⬜ NOT
	     settled here … whether our `irq->rx_lock_lost` and `irq->signal_lost` really are bits 28
	     and 29 of the same word the oracle reads." They are, on TWO independent witnesses in the
	     oracle: `optic_ll_int_omu_handle` @0x1a0b0, whose raw `ins` words decode to bit 28
	     (`0x7c62e704`) and bit 29 (`0x7c02ef44`), and `optic_omu_alarms_get` @0xeadc/@0xeb04,
	     which `ext`s the same two positions out of the same word.
	   ⭐ AND THE WORD IS `optic_control + 0x8F4` — a file-static in .bss, NOT MMIO and NOT a wire
	     struct (`optic_isr_gpio_sd` @0x1a7b8 takes its address with `addiu $5,$5,0x8f4` in a jal
	     delay slot). A whole-.text sweep of 46,251 lines finds 60 `lw`, 20 `sw`, 4 `sb`, 5
	     address-taking sites and ZERO memcpy, and every one of those 60 loads feeds a single-bit
	     `ext`/`srl 31`/`ins`. It never leaves the driver as a word.
	   ⇒ SO THE LAYOUT DIFFERENCE IS NOT OBSERVABLE AND NO CHANGE IS WARRANTED, which is the part
	     worth writing down: the ORACLE packs these as BITFIELDS 30/29/28 of one u32 and OURS uses
	     17 separate `bool`s at bytes +0..+16. The complete bit census is 15 bits written
	     {31,30,29,28,27,26,25,24,23,22,20,16,15,14,13} and our 17 bools cover all 15 one-to-one.
	     ⚠ This is NOT the big-endian narrow-field class this project fears — that needs SHARED
	     storage read at two widths, and here neither side ever reads the other's. Converting to
	     bitfields would change nothing visible and would make three translation sites depend on
	     GCC's allocation order. */
	case OPTIC_BOSA:
		param->loss_of_lock = irq->rx_lock_lost;
		break;
	default:
		/*@ NOMODE, BOSA_2, and any future mode — oracle @0x7e1c/@0x7e20 stores ONLY out+0x50. */
		param->loss_of_lock = true;
		break;
	}

	/* get PLL lock status */
	ret = optic_ll_pll_check ( );
	if (ret == OPTIC_STATUS_PLL_LOCKED)
		param->pll_lock_status = true;
	else if (ret == OPTIC_STATUS_PLL_NOTLOCKED)
		param->pll_lock_status = false;
	else
		return ret;

	param->temp_alarm_yellow = p_ctrl->state.interrupts.temp_alarm_yellow;
	param->temp_alarm_red = p_ctrl->state.interrupts.temp_alarm_red;

	return OPTIC_STATUS_OK;
}

enum optic_errorcode goi_lts_cfg_set ( struct optic_device *p_dev,
				       const struct optic_lts_config *param )
{
	uint8_t i;
	uint32_t pattern[20];
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	struct optic_config *config = &(p_ctrl->config);

	config->lts_enable = param->enable;	/*@ raw u32, oracle @0x7ec8 */

	for (i=0; i<(param->pattern_length+3)/4; i++) {
		/*@ #FAITHFUL-DEVIATION(lts pattern bound) — DEVIATIONS A63 (999zzzzzzzzzzl97 names it).
		   #FAITHFUL-999zzz -- DELIBERATE NON-FAITHFULNESS, bounded and stated, in the
		   same class as the #110 DS-PLOAM drain bound and level_find's 512-round cap.
		   ⛔ DO NOT REMOVE IT TO "MATCH THE ORACLE": THE ORACLE IS EXPLOITABLE HERE.

		   7.5.1 goi_lts_cfg_set @0x7eb0 (0x90 B, all 36 instructions decoded) has NO
		   bound of any kind: trip = (pattern_length + 3) >> 2 with pattern_length an
		   UNVALIDATED uint8_t straight off the wire, and the store goes to buf + 4*i
		   with buf an 80-byte stack array. Measured consequence in the ORACLE:
		     len 1..80    trip 1..20   fills the buffer exactly        -- in bounds
		     len 81..84   trip 21      writes 4 stack pad bytes        -- harmless
		     len 85..255  trip 22..64  OVERWRITES THE SAVED $ra at $sp+0x64 and up to
		                              164 B into the CALLER's frame
		   At len >= 85 the saved return address becomes BE32(pattern[21..24]) and
		   0x7f34 `lw $ra,0x64($sp)` reloads it AFTER the callee returns, so 0x7f38
		   `jr $ra` jumps to a payload-controlled address. The decode ruled out an
		   upstream bound too: the dispatcher copy_from_user's the raw payload with no
		   field validation, and the CLI parses the byte with no range check.

		   ⇒ We bound the DESTINATION index and nothing else. For every length the
		   oracle handles safely (0..80) this loop does byte-for-byte what the oracle
		   does; for 81..84 we truncate where the oracle scribbles on 4 pad bytes it
		   never reads; for 85..255 we truncate where the oracle corrupts its stack.
		   No input that was already valid changes behaviour, which is the test the
		   other two deliberate deviations are held to.

		   ⚠ NOT A REJECT, ON PURPOSE. The oracle's return set here is exactly
		   {0, callee-rc} with no error literal anywhere in the span, so returning a
		   code would be an OURS-ONLY return value -- the very class A4 exists to
		   find. Truncating keeps the return set identical.

		   ⛔⛔ AND THE INDEX ARITHMETIC BELOW IS ORACLE-FAITHFUL -- DO NOT "FIX" IT TO
		   4*i. It looks like a bug and it is not ours: the oracle's SETTER really is a
		   SLIDING WINDOW that advances the source cursor ONE byte per word while the
		   destination advances four (0x7f18 `addu $3,$5,$2` with no shift on the
		   counter, against 0x7f0c `sll $7,$2,0x2` for the destination), so consecutive
		   words share 3 of their 4 source bytes. Its GETTER uses 4n. The two are
		   ASYMMETRIC in stock: a set-then-get does not round-trip for
		   pattern_length > 4. That asymmetry is the ABI, and the agent that decoded it
		   hand-verified the raw machine words specifically because it looks wrong. */
		if (i >= ARRAY_SIZE(pattern))
			break;

		pattern[i] = (param->pattern[i+0] << 24) |
			     (param->pattern[i+1] << 16) |
			     (param->pattern[i+2] << 8) |
			     (param->pattern[i+3]);
	}

	return optic_ll_gtc_pattern_config_set ( OPTIC_PATTERNMODE_LTS,
					         pattern,
						 param->pattern_length );
}

enum optic_errorcode goi_lts_cfg_get ( struct optic_device *p_dev,
				       struct optic_lts_config *param )
{
	enum optic_errorcode ret;
	uint8_t i;
	uint32_t pattern[20];
	enum optic_patternmode gtc_mode;
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	struct optic_config *config = &(p_ctrl->config);

	memset ( param, 0x00, sizeof(struct optic_lts_config) );

	ret =  optic_ll_gtc_pattern_config_get ( &gtc_mode,
						 pattern,
						 &(param->pattern_length) );

	if (ret != OPTIC_STATUS_OK)
		return ret;

	if (gtc_mode != OPTIC_PATTERNMODE_LTS)
		return OPTIC_STATUS_ERR;

	param->enable = config->lts_enable;

	for (i=0; i<(param->pattern_length+3)/4; i++) {

		if (i >= sizeof(pattern))
			break;

		if ((i*4 +3) >= ((uint8_t) sizeof(param->pattern)))
			break;

		param->pattern[i*4 +0] = (pattern[i] >> 24) & 0xFF;
		param->pattern[i*4 +1] = (pattern[i] >> 16) & 0xFF;
		param->pattern[i*4 +2] = (pattern[i] >> 8) & 0xFF;
		param->pattern[i*4 +3] = (pattern[i]) & 0xFF;
	}

	return ret;
}

enum optic_errorcode goi_lts_trigger ( void )
{
	struct optic_control *p_ctrl = &(optic_ctrl[0]);
	struct optic_config *config = &(p_ctrl->config);
	if(config->lts_enable)
		return optic_ll_gtc_set ( OPTIC_ENABLE );
	else
		return OPTIC_STATUS_OK;
}

enum optic_errorcode goi_video_cfg_set ( struct optic_device *p_dev,
				         const struct optic_video_config
				         *param )
{
	(void) p_dev;

	return optic_ll_fcsi_video_cfg_set ( param->video_word,
					     param->video_range_low );

}

enum optic_errorcode goi_video_cfg_get ( struct optic_device *p_dev,
				         struct optic_video_config *param )
{
	(void) p_dev;

	memset(param, 0x00, sizeof(struct optic_video_config));

	return optic_ll_fcsi_video_cfg_get ( &(param->video_word),
					     &(param->video_range_low) );
}

enum optic_errorcode goi_video_enable ( struct optic_device *p_dev )
{
	(void) p_dev;

	return optic_ll_fcsi_video_set ( OPTIC_ENABLE );
}

enum optic_errorcode goi_video_disable ( struct optic_device *p_dev )
{
	(void) p_dev;

	return optic_ll_fcsi_video_set ( OPTIC_DISABLE );
}

enum optic_errorcode goi_video_status_get ( struct optic_device *p_dev,
				            struct optic_video_status *param )
{
	enum optic_errorcode ret;
	enum optic_activation mode;

	(void) p_dev;

	memset(param, 0x00, sizeof(struct optic_video_status));

	ret =  optic_ll_fcsi_video_get ( &mode );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	param->video_enable = (mode == OPTIC_ENABLE)? true : false;

	return ret;
}

/*@ #FAITHFUL-751 THE `#ifdef INCLUDE_DEBUG_SUPPORT` THAT USED TO WRAP THIS FUNCTION AND ITS
   TABLE ROW IS GONE, AND THAT IS A PRECONDITION OF THE goi SLOT 17 APPEND BELOW, not a
   tidy-up.  #192, patch 999f.

   🔴 THE HAZARD IT REMOVES: `optic_ioctl` asserts `_IOC_NR(id) == index`, so the table
     initialiser must be CONTIGUOUS from row 0.  `OPTIC_GOI_MAX` is an unconditional
     constant, so with INCLUDE_DEBUG_SUPPORT off the list was one element SHORT -- harmless
     while the missing row was the LAST one (nothing dispatches a trailing hole), but slot 17
     turns it into an INTERIOR hole: FIO_GOI_RANGES_GET (NR 17) would land at index 16 and
     EVERY goi ioctl from 16 up would return -EINVAL.  Placing the new row outside the
     `#ifdef` does not help -- the hole is below it.
   ⭐ NOTHING IS BEING WEAKENED, because every declaration this body needs is ALREADY
     unconditional: the prototype (drv_optic_api.h), `struct optic_mm_interval_config`,
     FIO_GOI_MM_INTERVAL_SET, `OPTIC_GOI_MAX` itself and `optic_control.mm_interval`.  Only
     the body and the table row were guarded, and they are the two things that must not be.
   ⚠ THE CLI SIDE IS DELIBERATELY LEFT GUARDED.  `cli_goi_mm_interval_cfg_set` and its
     `optic_cli_command_add("goimics", ...)` stay under `#if defined(INCLUDE_DEBUG_SUPPORT)`
     because the CLI is a NAME lookup with no index/contiguity constraint -- a missing verb
     is just a missing verb.  The hazard is specific to the ioctl table.
   ⚠ AND ONE CLAIM THAT WAS DRAFTED HERE AND IS FALSE, recorded so it is not re-derived: a
     macro-off build did NOT previously fail to link.  The CLI wrapper is guarded too (both
     it and its registration sit inside `#if defined(INCLUDE_DEBUG_SUPPORT)`), so the
     conditional set was internally consistent.  The first probe said otherwise because an
     `awk` range scan was cut off exactly ON the closing `#endif` line -- an off-by-one that
     reported the enclosing guard as absent.  The interior-hole argument above stands on its
     own and does not need that claim.
   ⚠ It also matches the oracle, whose built goi_function_table carries all 18 rows with
     slot 16 = FIO_GOI_MM_INTERVAL_SET present (`./optic_table_dump.py --table goi`). */
enum optic_errorcode goi_mm_interval_cfg_set ( struct optic_device *p_dev,
	const struct optic_mm_interval_config *param )
{
	if (param->measure_interval < 10)
		return OPTIC_STATUS_INVAL;
	/*@ 999zzzzzzzzzzl91: 16-bit store, oracle `sh $3,0x8f8($4)` @0x70c0 */
	((struct optic_control *)p_dev->p_ctrl)->mm_interval =
					(uint16_t) param->measure_interval;

	return OPTIC_STATUS_OK;
}

/*@ #FAITHFUL-PORT 7.5.1 `goi_ranges_get` @.text 0x80b8, size 0xe0 (224 B) -- goi slot 17,
   #192, patch 999f.  Spec: port_scoping/OPTIC_FUSES_ORACLE_SPEC_2026-08-12.md.

   🔴 THREE THINGS HERE ARE COUNTER-INTUITIVE AND ALL THREE ARE MEASURED.

   (1) THE HELPERS' ERROR CODES ARE DISCARDED ON PURPOSE.  `$2` is clobbered at 0x8138
       (`lw $2,0x10($sp)`) and again at 0x8164 (`move $2,$zero`), and there is no
       `beqz $2`/`bnez $2` anywhere in the 0xe0-byte span after either `jal`.  Both
       converters can fail (-1 on a NULL out, or -4704..-4707 arithmetically) and every one
       of those codes is dropped.  Because both store their PARTIAL result before returning
       an error, a failed conversion still yields a plausible-looking payload.  A port that
       propagates the helper's code is a DEVIATION, not a fix -- stock userland is calibrated
       against a verb that always succeeds.
       => so this function has exactly TWO exits: 0, and -4001 for a NULL payload.

   (2) `ibias_max`/`imod_max` ARE NOT FUSE-DERIVED, and the field that sounds like them is a
       different one with a different value.  They come from `config.range` (oracle
       ctrl+0x620/0x622), written by `goi_range_cfg_set` from ITS OWN payload, and on the
       bench they read 15360 / 20480 (= 60 mA / 80 mA in Q8).  `monitor.bias_max` is a
       uint8_t holding 78 -- the converter's engineering maximum, an unrelated quantity that
       `goi_ext_status_get` reports shifted as 19968.  Confusing the two is the single
       easiest mistake available in this function.

   (3) WE PASS THE `OPTIC_CALC_*MAX` MACROS, NOT `monitor->bias_max`/`monitor->mod_max`.
       The oracle HARDCODES 78 (`addiu $5,$zero,0x4e` @0x5eec) and 95 (`addiu $5,$zero,0x5f`
       @0x6104) inside the converters; ours still take them as a parameter (patch 991
       retired that argument from bias2reg/mod2reg and not from the reverse pair).  And
       (#FAITHFUL-999zzzzzzzzzzi1, W380 C6b: optic_mpd_biasmod_max_set is deleted and monitor->bias_max/mod_max have no
       writer at all -- the oracle stores 78/95 nowhere -- and optic_mpd_bias_get/mod_get pass these
       macros too.)  The macros are documented in drv_optic_calc.h as
       the one source of truth for exactly this reason.

   ⭐ AND ONE THING THAT LOOKS LIKE A BUG AND IS NOT: the oracle reads each converter's
     result back as `lw $2,0x10($sp)` then takes bits [31:16] (`srl $3,$2,0x18` +
     `ext $2,$2,0x10,0x8`).  That is not a 32-bit value being narrowed -- the converter
     stored a `uint16_t` with `sh` at sp+0x10, and on BIG-ENDIAN the high half of the word
     at sp+0x10 IS that uint16.  So `uint16_t v; f(..., &v); param->x = v;` is byte-exact,
     and transcribing the shifts literally from a uint32_t local would be WRONG.

   The arithmetic, for the record:
     ibias_min = div_round( div_round(code * 78, 8) * 80, gain_dac_bias + 64 ) + 653
   with code = 1: 78/8 rounds to 10, NOT 9 (round-half-away-from-zero, not truncation),
   10*80 = 800, and 800/(fuse+64) = 10 for every plausible fuse -> ibias_min = 663, which is
   what stock reports on the spare.  Truncating that first divide gives 9 and the whole
   chain lands on 653.  This is why the port calls the rounding helpers instead of shifting:
   a rounded divide by 8 is NOT `p >> 3`.
   ⚠ reg2bias does *78 then DIVIDE by 8; reg2mod does *95 then SHIFT LEFT by 8.  Same
     immediate, opposite operation, different helper -- a factor of 64 apart.  Our two
     converter bodies already encode that difference correctly; do not "unify" them.

   ⚠ NO BOUNDS CHECK, and that is faithful: the oracle indexes the divisor array with
     ctrl->u32[0x558] and the whole 0xe0-byte span contains no `sltiu`/`sltu` on it.  Ours
     indexes `scalefactor_mod[3]` with `calibrate.powerlevel`, whose enum has exactly the
     three valid values plus OPTIC_POWERLEVEL_MAX.  The existing optic_mpd_mod_get call site
     (drv_optic_mpd.c) carries the identical exposure, so this adds no new risk -- but it is
     the shape that produced #171, so it is named rather than left implicit. */
enum optic_errorcode goi_ranges_get ( struct optic_device *p_dev,
				      struct optic_ranges *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	struct optic_fuses *fuses = &(p_ctrl->config.fuses);
	struct optic_config_monitor *monitor = &(p_ctrl->config.monitor);
	struct optic_config_range *range = &(p_ctrl->config.range);
	enum optic_powerlevel level = p_ctrl->calibrate.powerlevel;
	uint16_t v;

	/*@ Oracle: `addiu $2,$zero,-0xfa1` @0x817c.  Per-function literal -- other optic slots
	   return -1 for the same condition.  Do not unify them. */
	if (param == NULL)
		return OPTIC_STATUS_POOR;

	/*@ Oracle zeroes all EIGHT payload bytes at entry (`sb $zero,0x0..0x7($5)`
	   @0x80dc-0x80f8) and then rewrites all eight. */
	memset(param, 0x00, sizeof(struct optic_ranges));

	param->ibias_max = range->ibias_max;
	param->imod_max  = range->imod_max;

	/* Return codes discarded -- see (1) in the block comment above.  `v` is pre-set so a
	   converter that declines to store (ours returns early on a zero divisor, where the
	   oracle's div_round reports -4701 and stores the partial value) still leaves a
	   defined payload rather than stack contents. */
	v = 0;
	(void) optic_calc_reg2bias ( fuses->gain_dac_bias, OPTIC_CALC_BIASMAX,
				     1, &v );
	param->ibias_min = v;

	/*@ 999zzzzzzzzzzl97, W602 §0x80b8: NO re-zero here. 7.5.1 hands both converters the SAME
	   stack slot (sp+0x10, @0x8130 and @0x8158); reg2mod stores nothing on a zero divisor
	   (scalefactor_mod[powerlevel] == 0), so stock's imod_min then carries ibias_min. The
	   `v = 0` that stood here reported 0 instead. */
	(void) optic_calc_reg2mod ( fuses->gain_dac_drive,
				    monitor->scalefactor_mod[level],
				    OPTIC_CALC_MODMAX, 1, &v );
	param->imod_min = v;

	return OPTIC_STATUS_OK;
}

/* ----------------------------- NON IOCTL ---------------------------------- */

/**
	Start system.

	- set PLL, wait for lock
	- PLL: set OMU/BOSA mode (rx/tx clock source))
	- FCSI initialisation: optic_ll_fcsi_init(Omu/Bosa)
	- enable clock to GOI before writing to registers
	  (SBS2.SYS_GPON.CLKEN.PMATX; ACT.PMATX)
	- APD DCDC initialisation: optic_ll_apd_init()
	- fuse information is read from hardware register FBS0.STATUS:
	  optic_ll_status_fuses_get()
	- store fusing values fuses.tbgp, fuses.vbgp, fuses.irefbgp in FCSI.CBIAS.CTRL1
	  optic_ll_fcsi_fuses_set()
	- measurement path initialization: optic_ll_mm_init()
	  + MM offset/gain correction calibration: optic_ll_mm_calibrate()
	  (called by optic_ll_mm_init() !)
	- MPD initialisation: optic_ll_mpd_init()
	- Evaluate the Coarse DAC to Fine DAC ratio: optic_ll_mpd_ratio_measure()
	  (offset cancelation is part of this function)
	  \note: coarse/fine ratio calculation only needen for BOSA,
	  anyway at the moment initialized in each case (for later switch)
	- measure internal temperature: optic_ll_mm_measure_temp_int
	- measure external temperature (needed for MPD calibration):
	  optic_ll_mm_measure_temp_ext()
	  \note: coarse/fine ratio calculation only needen for BOSA,
	  anyway at the moment initialized in each case (for later switch)
	- BOSA mode:
	  - init bosa: optic_bosa_init()
	  - calibrate MPD gain setting: optic_ll_mpd_calibrate()
	    (called by optic_bosa_init())
	- OMU mode:
	  - init bosa: optic_omu_init()
	- start temperature measurement timer

    \todo Production-test specific initialization to be checked, controlled by bProductionEnable.
*/
enum optic_errorcode goi_init_ctrl ( struct optic_control *p_ctrl )
{
/*	struct optic_device *p_dev = p_ctrl->p_dev_head;*/
	enum optic_errorcode ret;
	/*@ #FAITHFUL-999zzzzzzzzzze4 (B13, task #345): unconditional aborts, like the
	   oracle's goi_init_ctrl @0x81b8 (668 B), which carries no run-mode load. */


	switch (p_ctrl->state.current_state) {
	case OPTIC_STATE_NOMODE:
		OPTIC_DEBUG_ERR("call optic_mode_set() first !");
		return OPTIC_STATUS_INIT_FAIL;
	case OPTIC_STATE_INIT:
		OPTIC_DEBUG_ERR("call *_cfg_set() first !");
		return OPTIC_STATUS_INIT_FAIL;
	case OPTIC_STATE_CONFIG:
		OPTIC_DEBUG_ERR("configure tables via goi_table_set() first !");
		return OPTIC_STATUS_INIT_FAIL;
	case OPTIC_STATE_CALIBRATE:
	case OPTIC_STATE_RUN:
		/*@ oracle @0x823c: (ctrl, 0, config.mode) — 999zzzzzzzzzzl993 */
		ret = optic_ctrl_reset ( p_ctrl, false, p_ctrl->config.mode );
		if (ret != OPTIC_STATUS_OK) {
	 		OPTIC_DEBUG_ERR("goi_init/optic_ctrl_reset: %d",
	 				ret);
			return OPTIC_STATUS_INIT_FAIL;
		}
		break;
	case OPTIC_STATE_TABLE_CALC:
	case OPTIC_STATE_MODECHANGE:
		if (p_ctrl->config.mode == OPTIC_NOMODE) {
			optic_state_set ( p_ctrl, OPTIC_STATE_NOMODE );
			return OPTIC_STATUS_INIT_FAIL;
		}
		break;
	case OPTIC_STATE_RESET:
		break;
	default:
		OPTIC_DEBUG_ERR("internal mode = %d",
				p_ctrl->state.current_state);
		return OPTIC_STATUS_INIT_FAIL;
	}
#if (OPTIC_MM_MEASUREMENT_LOOP == ACTIVE)
	optic_timer_stop (OPTIC_TIMER_ID_MEASURE);
#endif

	/*@ ✅ THE `calibrate.temperature_ext' SEED THAT SAT HERE IS GONE (task #322 / DEVIATIONS
	   B14), AND THE ONLY REASON IT WAS SAFE TO REMOVE IS THAT ITS LAST CONSUMER MOVED FIRST.
	   READ THIS BEFORE RE-ADDING IT -- deleting it once already bricked the optic half.
	   WHAT WAS HERE:  p_ctrl->calibrate.temperature_ext =
	                       p_ctrl->config.temp_ref << OPTIC_FLOAT2INTSHIFT_TEMPERATURE;
	   WHY IT WAS HERE (measured r194 -> r198 -> r199): with the field at 0 the bring-up laser
	   codeword path refused the extcorr table read, that POOR propagated into optic_bosa_init
	   as -4002, goi_init aborted, the FSM never reached RUN, so the measurement thread never
	   ran and NOTHING ever wrote the field -- a closed loop. Observables of the bricked state,
	   kept because they are the signature to look for if it ever returns:
	     state_history "4 3 2 4 3 2 4 3 2 1" instead of reaching 9 · every meas_* field 0 ·
	     bias_current 653 instead of 2263 · `optic mmltg' -4006 · three -4002 lines at
	     t=74.1/89.2/90.0 (three retries, not three symptoms).
	   WHY IT IS GONE NOW (W241 §0.3/§2.2, W246):
	     1. 7.5.1 HAS NO SUCH SEED -- three independent writer censuses of ctrl+0x578 agree the
	        oracle's only writers are two zeroing stores (optic_ctrl_reset @0x1ee4, optic_mm_init
	        @0x9578) and the measurement path.
	     2. IT WAS COMPENSATING FOR A WRONG INPUT SELECTION, not for a missing value. The oracle
	        indexes the bring-up codeword row from `config.temp_ref << 4' (optic_bosa_init
	        @0xf660/@0xf674), and reads the MEASURED field only at optic_mpd_loopmode @0xce80,
	        behind `state == 9' -- unreachable during init. Our optic_mpd_loopmode already had
	        that selector; our optic_bosa_init did not, and got it in the preceding patch.
	     3. WITH THAT LANDED THE SEED HAS ZERO BRING-UP CONSUMERS. Measured on our own built
	        module: a callee-closure BFS from goi_init_ctrl (172 functions, `re_callees.py --ko
	        <ours>') finds exactly TWO readers of calibrate.temperature_ext reachable from here,
	        optic_bosa_init and optic_mpd_loopmode, and after that patch neither reads it pre-RUN.
	     4. AND THE FIELD IS NOW INITIALISED THE WAY THE ORACLE INITIALISES IT: 0, from
	        optic_ctrl_reset (this patch's other half) and from .bss at module load. Zero is the
	        oracle's "not measured yet" SENTINEL -- bosa_dualloop_ctrl @0xff7c tests it with
	        `beqz' and skips the servo -- so seeding it to 4800 was also suppressing that test.
	   ⛔ IF THE BRICK SIGNATURE ABOVE EVER RETURNS, THE FIX IS NOT TO PUT THIS STORE BACK. It is
	   to find which codeword site read the measured field instead of config.temp_ref, because
	   that is what the seed was hiding. #FAITHFUL-999zzzzzzzzzzd9 */

	/*@ config FCSI bfd (init FCSI already done) — 7.5.1 does this with
	   optic_ll_fcsi_tia_gain_set(tia_gain) (same single FCSI write, W602 §0x81b8), which is why
	   the failure text below names that function (999zzzzzzzzzzl97: the five ERR literals of
	   this function are 7.5.1's $LC6..$LC10). */
	ret = optic_ll_fcsi_bfd_cfg ( &(p_ctrl->config.fcsi) );
	if (ret != OPTIC_STATUS_OK) {
	 	OPTIC_DEBUG_ERR("goi_init_ctrl/optic_ll_fcsi_tia_gain_set: %d",
	 			ret);
		return OPTIC_STATUS_INIT_FAIL;
	}


	/* read fusing info */
	ret = optic_ll_status_fuses_get ( &p_ctrl->config.fuses );
	if (ret != OPTIC_STATUS_OK) {
	 	OPTIC_DEBUG_ERR("goi_init_ctrl/optic_ll_status_fuses_get: %d",
	 			ret);
		return OPTIC_STATUS_INIT_FAIL;
	}

	/* update fcsi fusing values */
	ret = optic_ll_fcsi_fuses_set ( p_ctrl->config.fuses.tbgp,
					      p_ctrl->config.fuses.vbgp,
					      p_ctrl->config.fuses.irefbgp );
	if (ret != OPTIC_STATUS_OK) {
	 	OPTIC_DEBUG_ERR("goi_init_ctrl/optic_ll_status_fuses_set: %d",
	 			ret);
		return OPTIC_STATUS_INIT_FAIL;
	}

#if (OPTIC_MM_MEASUREMENT_LOOP == ACTIVE)
	/* init MM path */
	ret = optic_mm_init ( p_ctrl );
	if (ret != OPTIC_STATUS_OK) {
	 	OPTIC_DEBUG_ERR("goi_init_ctrl/optic_mm_init: %d", ret);
		return OPTIC_STATUS_INIT_FAIL;
	}
#endif

	/* activate data/bias path for bert */
	ret = optic_ll_tx_path_bert_set (OPTIC_DISABLE );
	if (ret != OPTIC_STATUS_OK) {
	 	OPTIC_DEBUG_ERR("goi_init_ctrl/optic_ll_tx_path_bert_set: %d",
	 			ret);
		return OPTIC_STATUS_INIT_FAIL;
	}

	/* init BERT */
	ret = optic_ll_bert_init ( );
	if (ret != OPTIC_STATUS_OK) {
	 	OPTIC_DEBUG_ERR("goi_init/optic_ll_bert_init: %d",
	 			ret);
		return OPTIC_STATUS_INIT_FAIL;
	}

	/*@ ⭐⭐ 999zzzzzz5 (a) — STEP 8 OF THE ORACLE'S ORDERED GOI-INIT SEQUENCE, AND IT WAS MISSING.
	   `goi_init_ctrl' @0x839c calls `optic_bert_mode_set(p_ctrl, 2)' with a1 = 2
	   (`OPTIC_BERT_FAST_CLOCK') set in the `jal''s DELAY SLOT @0x83a0. This is #199 / W49 §2.3
	   step 8; every other one of W49's twelve steps is present in ours AND in the right order,
	   which is what makes the insertion point unambiguous — immediately after `optic_ll_bert_init'.
	   The BODY was never the gap: RECONCILE_BERT_2026-08-12.md §2 verdicted it MERGED and said in
	   terms that the missing thing is this CALL EDGE.
	   🔴 TWO THINGS A TRANSCRIPTION MUST NOT DO, both from W49:
	     · ⛔ Do NOT wrap it in the neighbouring `OPTIC_DEBUG_ERR' + `if (!ignore_error) return
	       OPTIC_STATUS_INIT_FAIL' ladder. This is the ONLY step of the twelve whose callee code is
	       returned **VERBATIM** — the oracle's `bnez $2' @0x83a4 goes straight to the error exit
	       carrying the callee's own rc. Remapping it to -4002 would invent an ours-only return
	       surface on a userland-reachable init path, which is FINISH_PLAN §0 row 3's failure mode.
	     · ⛔ Do NOT reorder it relative to `optic_ll_bert_init': the oracle initialises the BERT
	       block first and only then selects the mode.
	   ⚠ `OPTIC_BERT_FAST_CLOCK` is 2 in our enum too — verified, not assumed
	   (`drv_optic_bert_interface.h:71`), and its own comment records that the oracle's `usage[]`
	   prints `OPTIC_BERT_FAST_CLOCK = 2` between CONST_ONE and CLOCK. */
	ret = optic_bert_mode_set ( p_ctrl, OPTIC_BERT_FAST_CLOCK );
	if (ret != OPTIC_STATUS_OK)
		return ret;			/*@ VERBATIM, oracle @0x83a4 */

	/*@ 🔴 999zzzzzz5 (b) — REMOVED `optic_ll_int_reset(&state.interrupts)'. IT IS OURS-ONLY, AND
	   IT MADE US LESS STICKY THAN STOCK. That call sets twelve members of `state.interrupts' to
	   false, and `state.interrupts` IS the oracle's `ctrl+0x8f4' alarm shadow (this tree's own
	   `drv_optic_ll_int.c' header records bits 26/25/24/23 as the four threshold alarms, with
	   dual-witness evidence from patches 690 and 770).
	   TWO INDEPENDENT ORACLE CENSUSES PUT `goi_init_ctrl' OUTSIDE THE WRITER SET:
	     · W73's writer census of `ctrl+0x8f4' names exactly EIGHT writers —
	       optic_temperature_alarm_check, optic_check_rx_alarm, optic_check_tx_alarm,
	       optic_bosa_tx_isr, optic_omu_alarms_get, optic_ll_int_omu_handle,
	       optic_ll_int_bosa_handle, optic_alarm_state_reset — and states no bit is set by any
	       other instruction form;
	     · W82's caller table gives `optic_alarm_state_reset' exactly THREE callers
	       (optic_state_set @0x18b0, bosa_alarm_status_clear @0xf308, optic_bosa_tx_enable @0xf5c8).
	   `goi_init_ctrl' is in neither list ⇒ 7.5.1 does NOT clear the alarm shadow during GOI init.
	   ⭐ NO REGISTER IS TOUCHED — this is a software shadow, so the only effect is stickiness: an
	   alarm latched before a re-init SURVIVES on 7.5.1 and was being wiped on ours, which can hide
	   a condition stock would still be reporting through `bosa_alarm_status_get'.
	   ⚠ Self-contained: the same helper stays wired to `FIO_BOSA_ALARM_STATUS_CLEAR' and to
	   `optic_alarm_state_reset', so nothing else loses its reset path.
	   ⚠ Do NOT read the long comment above `optic_ll_int_reset' in drv_optic_ll_int.c as
	   adjudicating THIS call site — it adjudicates the FUNCTION, not this caller. */

	switch (p_ctrl->config.mode) {
	case OPTIC_OMU:
		/* init omu module */
		ret = omu_init ( p_ctrl );
		if (ret != OPTIC_STATUS_OK) {
			OPTIC_DEBUG_ERR("goi_init/omu_init: %d", ret);
			return OPTIC_STATUS_INIT_FAIL;
		}
		break;
	case OPTIC_BOSA:
	case OPTIC_BOSA_2:
		/* init bosa module */
		ret = optic_bosa_init ( p_ctrl );
		if (ret != OPTIC_STATUS_OK) {
			OPTIC_DEBUG_ERR("goi_init/optic_bosa_init: %d", ret);
			return OPTIC_STATUS_INIT_FAIL;
		}
		break;
	default:
		return OPTIC_STATUS_POOR;
	}
#if (OPTIC_MM_MEASUREMENT_LOOP == ACTIVE)
	optic_state_set ( p_ctrl, OPTIC_STATE_CALIBRATE );
	optic_timer_start ( OPTIC_TIMER_ID_MEASURE,
			    OPTIC_TIMER_MEASURE_CALIBRATION);
#else
	optic_state_set ( p_ctrl, OPTIC_STATE_RUN );
#endif

	optic_irq_set ( p_ctrl->config.mode, OPTIC_ENABLE );

	return ret;
}

/*@ #FAITHFUL-PORT(473 tx enable status) — 999zzzzzzzzzzl5, W563 §12: 7.5.1's optic_tx_enable @0xe3e0 ends in four TAIL
   jumps (omu_tx_enable @0xe400, omu_tx_disable @0xe408, bosa_tx_enable @0xe418, bosa_tx_disable @0xe420), so its return
   value is the backend's status (optic_ll_pll_module_set / optic_bosa_tx_enable / optic_ll_fcsi_predriver_switch).
   mod_onu's PSM handlers test it and print "PSM failed to disable/enable Tx" (@0x40afc/0x40b98/0x40764/0x40810);
   gtc_tx_control_optic discards it (W538 E4). Ours was `void`, so neither the status nor the prints existed. */
int optic_tx_enable (bool enable)
{
	struct optic_control *p_ctrl = (struct optic_control *) &optic_ctrl[0];
	struct optic_device *p_dev = p_ctrl->p_dev_head;

	if (p_ctrl->config.mode == OPTIC_OMU) {
		if (enable == true)
			return omu_tx_enable(p_dev);
		else
			return omu_tx_disable (p_dev);
	}
	else {
		if (enable == true)
			/*@ #FAITHFUL-DEVIATION(optic export no device), W418 (OR-02 sibling): the oracle's
			   `j bosa_tx_enable' @0xe418 with a0 = ctrl->p_dev_head, and bosa_tx_enable @0xf638 is
			   `j optic_bosa_tx_enable' with a0 = `lw 0x1460($4)' (p_dev->p_ctrl) -- a NULL deref with
			   no /dev/optic0 open. With a device open the oracle's call is kept as is; without one
			   we make the call bosa_tx_enable would have made (p_dev->p_ctrl is always &optic_ctrl[0]). */
			if (p_dev != NULL)
				return bosa_tx_enable (p_dev);
			else
				return optic_bosa_tx_enable (p_ctrl);
		else
			return bosa_tx_disable (p_dev);
	}
}


/* ------------------------------------------------------------------------- */

const struct optic_entry goi_function_table[OPTIC_GOI_MAX] = {

/*  0 */  TE0    (FIO_GOI_INIT,                 goi_init),
/*  1 */  TE1in  (FIO_GOI_CFG_SET,              sizeof(struct optic_goi_config),
						goi_cfg_set),
/*  2 */  TE1out (FIO_GOI_CFG_GET,              sizeof(struct optic_goi_config),
						goi_cfg_get),
/*  3 */  TE1in  (FIO_GOI_RANGE_CFG_SET,        sizeof(struct optic_range_config),
						goi_range_cfg_set),
/*  4 */  TE1out (FIO_GOI_RANGE_CFG_GET,        sizeof(struct optic_range_config),
						goi_range_cfg_get),
/*  5 */  TE1in  (FIO_GOI_TABLE_SET,            sizeof(struct optic_transfer_table_set),
						goi_table_set),
/*  6 */  TE2    (FIO_GOI_TABLE_GET,            sizeof(struct optic_transfer_table_get_in),
                                                sizeof(struct optic_transfer_table_get_out),
                                                goi_table_get),
/*  7 */  TE1out (FIO_GOI_STATUS_GET,           sizeof(struct optic_status),
						goi_status_get),
/*  8 */  TE1in  (FIO_GOI_LTS_CFG_SET,          sizeof(struct optic_lts_config),
                                                goi_lts_cfg_set),
/*  9 */  TE1out (FIO_GOI_LTS_CFG_GET,          sizeof(struct optic_lts_config),
                                                goi_lts_cfg_get),
/* 10 */  TE1in  (FIO_GOI_VIDEO_CFG_SET,        sizeof(struct optic_video_config),
                                                goi_video_cfg_set),
/* 11 */  TE1out (FIO_GOI_VIDEO_CFG_GET,        sizeof(struct optic_video_config),
                                                goi_video_cfg_get),
/* 12 */  TE0    (FIO_GOI_VIDEO_ENABLE,         goi_video_enable),
/* 13 */  TE0    (FIO_GOI_VIDEO_DISABLE,        goi_video_disable),
/* 14 */  TE1out (FIO_GOI_VIDEO_STATUS_GET,     sizeof(struct optic_video_status),
                                                goi_video_status_get),
/* 15 */  TE1out (FIO_GOI_EXT_STATUS_GET,       sizeof(struct optic_ext_status),
						goi_ext_status_get),
/* 16 */  TE1in  (FIO_GOI_MM_INTERVAL_SET,      sizeof(struct optic_mm_interval_config),
                                                goi_mm_interval_cfg_set),
/* 17 */  TE1out (FIO_GOI_RANGES_GET,           sizeof(struct optic_ranges),
                                                goi_ranges_get),
};

/*! @} */

/*! @} */
