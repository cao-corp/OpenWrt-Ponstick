/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/
/**
   \file drv_optic_mpd.h
*/
#ifndef _drv_optic_mpd_h
#define _drv_optic_mpd_h

#include "drv_optic_std_defs.h"
#include "drv_optic_error.h"
/*@ #FAITHFUL-999zzzzd5: needed for `enum optic_dac_type' in optic_target_level_search's
   prototype below.  drv_optic_mpd.c includes THIS header before drv_optic_ll_mpd.h, so
   without the include the enum is incomplete here and gets a different identity from the
   one at the definition.  ll_mpd.h is guarded and does not include this file. */
#include "drv_optic_ll_mpd.h"

EXTERN_C_BEGIN

/** \addtogroup MAPI_REFERENCE_GOI_INTERNAL Optical Interface API Reference - Internal
   @{
*/

/** \addtogroup OPTIC_MPD_INTERNAL MPD Module - Internal
   @{
*/
enum optic_errorcode optic_mpd_init ( struct optic_control *p_ctrl );
/*@ #FAITHFUL-999zzzzzzzzzze7 (task #350): optic_mpd_level_search, optic_mpd_offset_cancel,
   optic_mpd_ratio_measure and optic_mpd_dac_level_search DELETED -- the 4.5.0 engine of the
   ours-only `calmcf' CLI verb. None has an oracle symbol; 7.5.1 measures the cfratios through
   optic_mpd_ota_calibration -> optic_mpd_cfr_calibration, which we already have.
   #FAITHFUL-999zzzzfc: optic_mpd_calibrate_level DELETED -- 4.5.0 scaffolding, no oracle
   counterpart, zero callers after the optic_mpd_ota_calibration fan-in. */
/*@ #FAITHFUL-999zzzzfc: optic_mpd_codeword_calc DELETED -- 4.5.0 scaffolding, no oracle
   counterpart, zero callers after the optic_mpd_ota_calibration fan-in. */
enum optic_errorcode optic_mpd_codeword_set ( struct optic_control *p_ctrl,
                                              bool p0 );
enum optic_errorcode optic_mpd_biasmod_average ( struct optic_control *p_ctrl,
					         const enum optic_current_type
					         type );
enum optic_errorcode optic_mpd_regulation_get ( struct optic_control *p_ctrl,
						const enum optic_current_type type,
						bool *update,
 						uint16_t *average);
enum optic_errorcode optic_mpd_stable_get ( struct optic_control *p_ctrl,
					    const enum optic_current_type type,
					    const uint16_t average,
					    bool *reset);
enum optic_errorcode optic_mpd_biasmod_update ( struct optic_control *p_ctrl,
						const enum optic_current_type
						type );
enum optic_errorcode optic_mpd_p0_correct ( struct optic_control *p_ctrl);
enum optic_errorcode optic_mpd_biasmod_learn ( struct optic_control *p_ctrl,
					       const enum optic_current_type
					       type,
					       bool *learn );
/*@* #FAITHFUL-999zzzzzzzzzzh0: clear the MPD regulation scratch (oracle memset(ctrl+0x91c, 0, 0x18)). */
void optic_mpd_regulation_reset(void);
/*@* 999u — calibrate the MPD OTA offset (oracle @0xad64, 480 B).  TWO arguments.
    ⛔ NEVER from atomic context (one or two level_find calls).
    ✅ SOLE WRITER of dac_offset_tia_c/f[] since #FAITHFUL-999zzzzzzzzzze7 deleted optic_mpd_offset_cancel
    (task #350) -- this note used to warn of a second writer and demand an ownership decision. */
enum optic_errorcode optic_mpd_mpd_calibration ( struct optic_control *p_ctrl,
                                                 const uint32_t offs_canc );

/*@* 999t — measure and store the three coarse/fine ratios, averaging 5 level samples and 4 MPD
    samples (oracle @0xa81c, 1352 B).  TWO arguments.
    ⛔ THE LONGEST-RUNNING FUNCTION IN THE DRIVER: ten cfratio finds, each itself minutes of
    busy-waiting.  NEVER from atomic context.  Takes no lock — its caller
    (optic_mpd_ota_calibration) holds the IFXOS mutex.
    ⚠ The first find on each channel may FAIL and is printed-and-dropped, by design. */
enum optic_errorcode optic_mpd_cfr_calibration ( struct optic_control *p_ctrl,
                                                 const uint32_t offs_canc );

/*@* #FAITHFUL-PORT 7.5.1 optic_mpd_p_calibration @0xaf44 (1648 B).  Calibrates one of the two
    P-level reference points.  ⛔ NEVER from atomic context: two multi-second level searches.
    ⚠ ITS RETURN SET IS ABI — optic_bosa_init aborts with -4002 for anything outside
    {0, +4313, -4314, -4315}, and a SOFT failure returns +4313 which is POSITIVE. */
enum optic_errorcode optic_mpd_p_calibration ( struct optic_control *p_ctrl,
                                               const int8_t idx,
                                               const uint32_t offs );

/*@* #FAITHFUL-PORT 7.5.1 optic_mpd_ota_calibration @0xb5b4 (224 B) — the OTA calibration
    orchestrator: brackets the whole cfr/mpd/P0/P1 sequence in ONE calibration-mode window.
    ⛔⛔ NEVER from atomic context, and this is the strongest such warning in the driver: the
    bracket holds an IFXOS mutex across FOUR multi-minute calibrations, and W60 proves this
    path is also reachable from a 1000 ms timer softirq.  The lock must be sleepable. */
enum optic_errorcode optic_mpd_ota_calibration ( struct optic_control *p_ctrl );
/*@* #FAITHFUL-PORT 7.5.1 optic_mpd_integration @0xdad8 — one integration step for one channel,
    called by BOTH bosa_dualloop_ctrl and bosa_singleloop_ctrl. */
enum optic_errorcode optic_mpd_integration ( struct optic_control *p_ctrl,
					     const enum optic_current_type type,
					     bool *learn );

/** The current-measurement callback handed to optic_target_level_search.
    ⚠ THREE parameters, not the oracle's two: ours carry the 4.5.0 `init' flag, which
    selects a debug-shadow read. The typedef is WIDENED rather than wrapped in two 2-arg
    adapters, deliberately: it keeps our function count equal to the oracle's and makes the
    scaffolding argument visible at the call site instead of hiding a future `true'. */ /*@ #182 */
typedef enum optic_errorcode (*optic_current_measure_fn) ( struct optic_control *p_ctrl,
                                                           const bool init,
                                                           uint16_t *p_current );

/*@* #FAITHFUL-PORT 7.5.1 optic_target_level_search @0xba18 (892 B).  Drives one DAC channel until
    the measured current reaches `target', then reports the midpoint of the two crossing bounds.
    ⛔ NEVER from atomic context: up to 51 x 20 us + 2001 x 200 us of optic_udelay ~= 0.4 s per
    call, and the oracle bounds BOTH loops itself — add no cap.
    ⚠ ITS "NOT FOUND" PATHS RETURN 0 and signal ONLY through `*p_level' = -32768 or (pinned at the DAC's
    full scale, #FAITHFUL-FIX(target level bounds)) ±0x7fbc — all outside OPTIC_TLF_IN_RANGE. */
/*@* #FAITHFUL-PORT 7.5.1 optic_target_level_find @0xcf28 (2944 B) — the P0/P1 MPD
    target-level calibration engine.  NINE phases; see the body.
    ⛔⛔ MUST run in process context: it busy-waits >= 1.6 s, and >= 1.6 s of that is UNDER a
    sleeping mutex.  ⚠ Its "not found" answer is *p_level_* == -32768 with rc 0. */
enum optic_errorcode optic_target_level_find ( struct optic_control *p_ctrl,
                                               const uint16_t bias_current,
                                               const uint16_t mod_current,
                                               const uint16_t bias_target,
                                               const uint16_t mod_target,
                                               int16_t *p_level_p0,
                                               int16_t *p_level_p1 );
enum optic_errorcode optic_target_level_search ( struct optic_control *p_ctrl,
                                                 const uint16_t target,
                                                 const enum optic_current_type which,
                                                 optic_current_measure_fn measure,
                                                 const int32_t scale,
                                                 const uint16_t corrfactor,
                                                 const enum optic_dac_type dac_sel,
                                                 int16_t *p_level );

/** 999p — measure the actual P0/P1 MPD levels, restoring the DACs afterwards.
    ⛔ NEVER from atomic context: holds an IFXOS mutex across two multi-second level searches.
    ⚠ A FAILED SEARCH RETURNS 0 and signals only through a SENTINEL written to all three of that
      channel's outputs (±32700 / +32767 / -32768), and +32767 is ambiguous between
      "comparator silent" and "channel deselected".  See the body comment before consuming it. */
enum optic_errorcode optic_mpd_actual_levels ( struct optic_control *p_ctrl,
                                               const uint32_t bfd_current,
                                               const uint32_t cal_mode,
                                               int16_t *p0_coarse,
                                               int16_t *p0_fine,
                                               int16_t *p0_level,
                                               int16_t *p1_coarse,
                                               int16_t *p1_fine,
                                               int16_t *p1_level );
enum optic_errorcode optic_mpd_saturation_set ( struct optic_control *p_ctrl,
				                const uint16_t bias_sat,
				                const uint16_t mod_sat );
enum optic_errorcode optic_mpd_bias_set ( struct optic_control *p_ctrl,
					  const uint16_t ibias );
enum optic_errorcode optic_mpd_biaslowsat_set ( struct optic_control *p_ctrl,
					  const uint16_t ibias );
enum optic_errorcode optic_mpd_biaslowsat_update ( struct optic_control *p_ctrl );
enum optic_errorcode optic_mpd_bias_get ( struct optic_control *p_ctrl,
					  const bool init,
					  uint16_t *bias );
enum optic_errorcode optic_mpd_mod_set ( struct optic_control *p_ctrl,
                                         const uint16_t imod );
enum optic_errorcode optic_mpd_mod_get ( struct optic_control *p_ctrl,
					 const bool init,
					 uint16_t *mod );
enum optic_errorcode optic_mpd_cint_set ( struct optic_control *p_ctrl,
					  const enum optic_current_type type,
                                          const uint8_t intcoeff );
enum optic_errorcode optic_mpd_loopmode ( struct optic_control *p_ctrl );
enum optic_errorcode optic_mpd_tia_offset_set ( struct optic_control *p_ctrl,
						const enum optic_gainbank
						gainbank );

/*! @} */

/*! @} */

EXTERN_C_END

#endif
