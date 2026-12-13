
/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/
/**
   \file drv_optic_ll_mpd.h
*/
#ifndef _drv_optic_ll_mpd_h
#define _drv_optic_ll_mpd_h

#ifndef SYSTEM_SIMULATION
#include "drv_optic_api.h"
#include "drv_optic_common.h"
#else
#include "drv_optic_simu.h"
#endif


EXTERN_C_BEGIN

/** \addtogroup MAPI_REFERENCE_GOI_INTERNAL Optical Interface API Reference - Internal
   @{
*/

/** \addtogroup OPTIC_MPD_INTERNAL MPD Interface - Internal
   @{
*/

#define LOOP_REGULATION_BIAS_RESET          0x42002080
#define LOOP_REGULATION_MODULATION_RESET    0x42002080



enum optic_dac_type {
	OPTIC_DAC_TIA_OFFSET,
	OPTIC_DAC_P0_LEVEL,
	OPTIC_DAC_P1_LEVEL,
	OPTIC_DAC_MAX
};

/*@* 7.5.1 MPD DAC REGISTER-LAYOUT DESCRIPTOR — 12 words, passed BY VALUE in the
    oracle as arguments 3..14 of optic_ll_mpd_cf_code and 1..12 of
    optic_ll_mpd_level_search_fine.  Spec OPTIC_LL_MPD_CFRATIO_ORACLE_SPEC §0.3
    proves the grouping three independent ways; we pass a const pointer instead,
    which is behaviourally identical because no member is ever written.

    ⚠ THE MEMBER ORDER IS THE ORACLE'S ARGUMENT ORDER AND MUST NOT BE SORTED.
      When optic_ll_mpd_level_search_fine lands it forwards this block with a
      16-byte block copy; a reordered struct would silently permute it.

    The two concrete instances the oracle builds (m5 also depends on a1):
      member                     | DAC 2 (P0)          | DAC 3 (P1)
      code_reg        (m0)       | pma + 0x1ac         | pma + 0x1b0
      coarse_shift    (m1)       | 0                   | 0
      coarse_sign_bit (m2)       | 8                   | 8
      fine_shift      (m3)       | 9                   | 9
      fine_sign_bit   (m4)       | 0x11 (17)           | 0x11 (17)
      status_reg      (m5)       | pma+0x1ec if a1==1 else pma+0x1b4  (same rule)
      comp_mask       (m6)       | 0x1f                | 0xf8000
      comp_shift      (m7)       | 0                   | 0xf (15)
      change_mask     (m8)       | 0x7fe0              | 0x3ff00000
      change_shift    (m9)       | 5                   | 0x14 (20)
      cfr_sel         (m10)      | 1                   | 1
      invert          (m11)      | 1                   | 0
    ⭐ m0/m1..m4 land exactly on OUR OWN register header: pma+0x1ac is
      gpon_bfd_slice_pdi_p0level, pma+0x1b0 is p1level, pma+0x1b4 is
      comparator_status, and (m1,m2,m3,m4) = (0,8,9,17) is precisely the encoding
      optic_ll_mpd_dac_set already open-codes with PMA_P0LEVEL_LEVELCOARSE_OFFSET
      and PMA_P0LEVEL_LEVELFINE_OFFSET.  Two independent derivations agreeing.
    ⚠ name_source = inferred for every member.  The ROLES come from the USES in
      cf_code, anon@0x171d0 and anon@0x172d4 (spec §0.3, §7.1, §7.2); no string or
      symbol names them.  m10 is the weakest: nothing decoded reads it for control
      flow, its value is 1 at both oracle call sites, and its role is UNKNOWN.
    ⚠ code_reg / status_reg are typed `void *` because that is what
      optic_register_read/write take (drv_optic_common.h:1709-1711) and what
      `&pma->field` yields.  NOTHING IN THIS PATCH READS EITHER OF THEM —
      optic_ll_mpd_cf_code reads only m1..m4 — so if the sweep engine later wants
      a different form, changing them costs nothing. */
struct optic_ll_mpd_dac_layout {
	/** m0 — the CODE register written by the sweep engine */
	void *code_reg;
	/** m1 — left shift applied to abs(coarse) */
	uint32_t coarse_shift;
	/** m2 — bit position of the coarse SIGN flag */
	uint32_t coarse_sign_bit;
	/** m3 — left shift applied to abs(fine) */
	uint32_t fine_shift;
	/** m4 — bit position of the fine SIGN flag */
	uint32_t fine_sign_bit;
	/** m5 — the STATUS register read/polled by the sweep engine */
	void *status_reg;
	/** m6 — mask of the 5-bit comparator field inside m5 */
	uint32_t comp_mask;
	/** m7 — right shift for m6 */
	uint32_t comp_shift;
	/** m8 — mask of the 10-bit change/sequence field inside m5 */
	uint32_t change_mask;
	/** m9 — right shift for m8 */
	uint32_t change_shift;
	/** m10 — forwarded to cf_code arg13; no decoded code reads it. Value 1. */
	uint32_t cfr_sel;
	/*@* m11 — 0 means bitwise-INVERT the measured byte (anon@0x172d4 `nor`) */
	uint32_t invert;
};

enum optic_p_type {
	OPTIC_P0,
	OPTIC_P1
};

enum optic_errorcode optic_ll_mpd_init ( const struct optic_config_monitor
					 *monitor,
					 const enum optic_bosa_loop_mode
					 loop_mode );
enum optic_errorcode optic_ll_mpd_exit ( const uint32_t dualloop_sel );	/* uncalled, as in 7.5.1 */
/*@ #FAITHFUL-999zzzzzzzzzze7 (task #350): optic_ll_mpd_level_set and optic_ll_mpd_level_find_bfd
   DELETED, and the `#if 0' optic_ll_mpd_level_get declaration with them (its `#if 0' body
   stays in the .c, where it has never compiled) -- 4.5.0 bodies with no oracle symbol, left with zero
   callers once the ours-only `calmcf' verb went. optic_ll_mpd_dac_set is now the only writer
   of the PMA p0level/p1level fields, which is what 7.5.1 does. */
enum optic_errorcode optic_ll_mpd_disable_powersave(void);
enum optic_errorcode optic_ll_mpd_loop_set ( const struct optic_config_monitor
					     *monitor,
					     enum optic_loop_mode *loopmode,
					     const enum optic_loop_mode
					     loopmode_p0,
					     const enum optic_loop_mode
					     loopmode_p1 );
enum optic_errorcode optic_ll_mpd_cint_set ( const enum optic_current_type
                                             type,
                                             const uint8_t intcoeff,
                                             const uint16_t saturation );
enum optic_errorcode optic_ll_mpd_dac_set ( enum optic_dac_type dac,
                                            const int16_t coarse,
					    const int16_t fine );

/*@ 7.5.1 MPD COARSE/FINE CONVERTER CORE.  cfratio is a uint16_t in Q9 (units of
   1/512) meaning "fine LSBs per coarse LSB" — four independent oracle sites agree
   on the scale and the direction (spec §0.4).
   ⛔ NEVER open-code these divisions.  optic_div_round_i32(p,512) is NOT p>>9 and
      optic_div_unround_i32(v,cfr) is not a shift at all: >> rounds toward -inf on
      negatives, the helpers round half-away-from-zero on the magnitude with the
      sign applied last, and substituting a shift also DELETES the -4701/-4702/
      -4703 reporting.  Both divisors being powers of two is exactly what makes
      the mistake compile cleanly. */
enum optic_errorcode optic_ll_mpd_cf_code ( const int16_t coarse,
                                            const int16_t fine,
                                            const struct optic_ll_mpd_dac_layout
                                            *layout,
                                            uint32_t *code );
enum optic_errorcode optic_ll_mpd_cf_to_level ( const int16_t coarse,
                                                const int16_t fine,
                                                const uint16_t cfratio,
                                                int16_t *level );
/*@* 999s — measure the coarse/fine ratio on the "P" path (oracle @0x18934, 1964 B).
    SEVEN arguments; `p_cfratio` is IN **and** OUT.  `skip_coarse` != 0 short-circuits to the
    three sweeps using the caller's (coarse, fine).
    ⛔ THE LONGEST BUSY-WAIT IN THE DRIVER (~4.5 min worst case): up to 10 level_find rounds plus
    3 sweeps.  NEVER from atomic context and never under our spinlock — stock holds an IFXOS
    mutex here, which is sleepable.  Bounded, so no cap is added: `retries` decrements
    unconditionally from 10. */
enum optic_errorcode optic_ll_mpd_cfratio_p_find ( struct optic_control *p_ctrl,
                                                   const uint32_t sel,
                                                   const uint32_t dac,
                                                   uint16_t *p_cfratio,
                                                   int16_t *p_coarse,
                                                   int16_t *p_fine,
                                                   const uint8_t skip_coarse );

/*@* 999r — measure the coarse/fine ratio on the MPD path (oracle @0x18454, 656 B).
    THREE arguments; `p_cfratio` is OUT only and is written even on the clamp path.
    ⛔ NEVER from atomic context — it runs optic_ll_mpd_level_find four times. */
enum optic_errorcode optic_ll_mpd_cfratio_mpd_find ( struct optic_control *p_ctrl,
                                                     const uint32_t sel,
                                                     uint16_t *p_cfratio );

/** 999p — THE CHANNEL NUMBERS optic_ll_mpd_level_find TAKES.
    🔴🔴 THESE ARE **NOT** `enum optic_dac_type`, AND CONFUSING THE TWO SILENTLY SWAPS P0 AND P1.
      Two different numberings coexist in this driver:
        · optic_ll_mpd_dac_get / _dac_set take `enum optic_dac_type`:
              OPTIC_DAC_TIA_OFFSET = 0 · OPTIC_DAC_P0_LEVEL = 1 · OPTIC_DAC_P1_LEVEL = 2
        · optic_ll_mpd_level_find takes the ORACLE's raw channel id:
              0 and 1 = the two halves of the TIA-offset DAC · 2 = P0 level · 3 = P1 level
      So the oracle's `dac_get(2, …)` means P0 while our enum's 2 means P1.  The oracle can use
      one number for both because its dac_get switches on `ch<2 / ==2 / ==3`; ours switches on a
      symbolic enum.  ⇒ ALWAYS use these macros for level_find and the enum for dac_get/dac_set,
      never a bare literal for either. */
#define OPTIC_LL_LEVEL_FIND_CH_P0 2
#define OPTIC_LL_LEVEL_FIND_CH_P1 3
/*@* 999u — channels 0 and 1, the two halves of the TIA-OFFSET DAC's status word.  Both use code
    register pma+0x1a8; 0 reads the LOW comparator/sequence half and 1 the HIGH half.
    The spec names them after the TIA input they measure: 0 = MPD, 1 = OPEN.
    ⚠ These are the SAME two numbers `enum optic_dac_type` uses for TIA_OFFSET(0) and P0_LEVEL(1),
      and they mean different things.  That collision is exactly why every one of these call sites
      goes through a macro. */
#define OPTIC_LL_LEVEL_FIND_CH_TIA_MPD  0
#define OPTIC_LL_LEVEL_FIND_CH_TIA_OPEN 1

/** 999n — the bisection iteration cap.  See the SAFETY DEVIATION note on
    optic_ll_mpd_level_find: the oracle's boundary re-check blocks can spin forever, so the
    loop is bounded.  512 is far above any legitimate path (a converging golden section needs
    ~8 rounds, boundary expansion at most ~2*max_level/steps ~= 83 per side, stagnation 4), so
    this cannot truncate a real search — it turns a hang into a reported failure. */
#define OPTIC_LL_LEVEL_FIND_MAX_ROUNDS 512

/*@* 999n — the 7.5.1 MPD threshold-level search (oracle @0x17770, 3300 B).
    ⛔ NEVER from atomic context: worst case ~28 minutes of busy-waiting.  Takes no lock;
    serialisation belongs to the caller (in stock, an IFXOS mutex held by
    optic_mpd_actual_levels).  ⚠ It used to share its name with a 4.5.0 BFD binary search;
    that one is DELETED (#FAITHFUL-999zzzzzzzzzze7, task #350), so the name is now unambiguous. */
enum optic_errorcode optic_ll_mpd_level_find ( const uint32_t sel,
                                               const uint32_t ch,
                                               const uint32_t cfratio,
                                               const uint32_t steps,
                                               const uint8_t settle,
                                               const uint32_t quiet,
                                               int16_t *level );

/** 999l — the fine-index sweep.  ⛔ NEVER under a spinlock: it busy-waits for tens
    of seconds in the worst case (see the body comment).  The two static helpers it
    drives, optic_ll_mpd_cfratio_code and optic_ll_mpd_duty_measure, stay file-local
    exactly as the oracle keeps them name-stripped. */
enum optic_errorcode optic_ll_mpd_level_search_fine ( const struct
                                                      optic_ll_mpd_dac_layout
                                                      *layout,
                                                      const uint32_t cfratio_sel,
                                                      const int16_t coarse,
                                                      const uint16_t weight,
                                                      const int16_t max_index,
                                                      const int16_t start_index,
                                                      const uint8_t settle,
                                                      int16_t *out_index );
enum optic_errorcode optic_ll_mpd_level_to_cf ( const int16_t level,
                                                const uint16_t cfratio,
                                                int16_t *coarse,
                                                int16_t *fine );
enum optic_errorcode optic_ll_mpd_dac_get ( enum optic_dac_type dac,
                                            int16_t *off_c,
					    int16_t *off_f );
enum optic_errorcode optic_ll_mpd_trace_get ( uint16_t *correlator_trace_p0,
					      uint16_t *correlator_trace_p1,
					      uint16_t *trace_pattern_p0,
					      uint16_t *trace_pattern_p1 );
enum optic_errorcode optic_ll_mpd_update_get ( const enum optic_current_type
					       type,
					       const uint8_t int_coeff,
					       bool *update );
enum optic_errorcode optic_ll_mpd_saturation_write ( const uint16_t bias_sat,
					             const uint16_t mod_sat );
enum optic_errorcode optic_ll_mpd_saturation_read ( uint16_t *bias_sat,
					            uint16_t *mod_sat );
enum optic_errorcode optic_ll_mpd_bias_write ( const uint16_t dbias );
enum optic_errorcode optic_ll_mpd_biaslowsat_write ( const uint16_t dbias );
enum optic_errorcode optic_ll_mpd_bias_read ( uint16_t *dbias );
#if 0
enum optic_errorcode optic_ll_mpd_gain_toggle (void);
#endif
enum optic_errorcode optic_ll_mpd_bias_check ( bool *update );
enum optic_errorcode optic_ll_mpd_mod_write ( const uint16_t dmod );
enum optic_errorcode optic_ll_mpd_mod_read ( uint16_t *dmod );
enum optic_errorcode optic_ll_mpd_mod_check ( bool *update );
enum optic_errorcode optic_ll_mpd_powersave_set ( const enum optic_activation
                                                  powerdown );
enum optic_errorcode optic_ll_mpd_powersave_get ( enum optic_activation
						  *powerdown );
/* 980 — oracle register primitives. gain_tia_set/bfd_calibration_set/
   thresholds_set are VOID in the oracle (they leave the PMA base in $2);
   force_dac_transfer always returns 0. */
void optic_ll_mpd_gain_tia_set ( const uint32_t tia_gain_selector );
void optic_ll_mpd_bfd_calibration_set ( const uint32_t calibration_current );
void optic_ll_mpd_thresholds_set ( const uint16_t bias_thr,
                                   const uint16_t modulation_thr,
                                   const uint32_t sum_thr );
enum optic_errorcode optic_ll_mpd_force_dac_transfer ( const uint32_t
                                                       channel );
void optic_ll_mpd_az_delay_set (uint8_t p0_az, uint8_t p1_az);
enum optic_errorcode optic_ll_mpd_az_delay_get (uint8_t *p0_az,
	uint8_t *p1_az);
void optic_ll_mpd_rogue_int_set ( const enum optic_activation iba_mode,
	const enum optic_activation ba_mode);
/*@ #FAITHFUL-PORT(443) W455: optic_ll_mpd_ib_handle / optic_ll_mpd_p0cnt_get deleted (0 callers, no oracle
   counterpart) -- see drv_optic_ll_mpd.c. */

/*@ 7.5.1 MPD CALIBRATION-MODE WINDOW — a CROSS-FUNCTION LOCK PAIR.
   optic_ll_set_calibration_mode   @0x190e0, 352 B: takes p_ctrl->access.dac_lock
     and does NOT release it, on ANY exit path.
   optic_ll_reset_calibration_mode @0x19240, 152 B: the ONLY release site.
   ⛔ Never call the setter twice without a reset between them — an IFXOS mutex is
      a Linux semaphore (down()/up()), not recursive, so it self-deadlocks.
   ⛔ Never call the setter from a context that already holds dac_lock.  The
      oracle's own callers do not: neither optic_mpd_ota_calibration nor
      optic_mpd_actual_levels contains a ctrl+0x108 site (measured).
   ⚠ On a setter error the CALLER releases: optic_mpd_ota_calibration @0xb5e0
     tests the return and calls the resetter before propagating.  Reproduce that
     shape at every new call site. */
enum optic_errorcode optic_ll_set_calibration_mode ( struct optic_control
                                                     *p_ctrl,
                                                     const uint32_t mode,
                                                     uint32_t *state );
enum optic_errorcode optic_ll_reset_calibration_mode ( struct optic_control
                                                       *p_ctrl );

#if ((OPTIC_DEBUG == ACTIVE) && (OPTIC_DEBUG_PRINTOUT_DUMP_MPD == ACTIVE))
enum optic_errorcode optic_ll_mpd_dump ( void );
#endif

/*! @} */

/*! @} */

EXTERN_C_END

#endif

