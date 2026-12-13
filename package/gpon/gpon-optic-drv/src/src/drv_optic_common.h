/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/
#ifndef _drv_optic_common_h
#define _drv_optic_common_h

#ifdef HAVE_CONFIG_H
#include "drv_optic_config.h"
#endif

#ifdef OPTIC_SIMULATION
#  include "drv_optic_devio.h"
#endif

#include "ifxos_mutex.h"
#include "ifx_fifo.h"
/** \todo remove from common, or create ll_common.h.
Only needed for event type for upper layer */
#include "ifxos_event.h"
/** \todo move to upper layer header file.
part of optic_control uses threads, but not needed for ll files */
#include "ifxos_thread.h"
#include "ifxos_select.h"

#include "drv_optic_std_defs.h"

#include "drv_optic_timer.h"
#include "drv_optic_interface.h"

#include "drv_optic_event_interface.h"
#include "drv_optic_goi_interface.h"
#include "drv_optic_fcsi_interface.h"
#include "drv_optic_mm_interface.h"
#include "drv_optic_mpd_interface.h"
#include "drv_optic_bert_interface.h"
#include "drv_optic_omu_interface.h"
#include "drv_optic_bosa_interface.h"
#include "drv_optic_cal_interface.h"
#include "drv_optic_dcdc_apd_interface.h"
#include "drv_optic_dcdc_core_interface.h"
#include "drv_optic_dcdc_ddr_interface.h"
#include "drv_optic_ldo_interface.h"

/** \defgroup OPTIC_COMMON_INTERNAL Optic Common Driver Interface - Internal
   This chapter provides definitions common to the optical interface driver.
   This part is for internal use only.
   @{
*/

#ifndef ARRAY_SIZE
#   define ARRAY_SIZE(arr) (sizeof(arr) / sizeof((arr)[0]))
#endif

/** maximum instances of this driver (GPON hardware) */
#ifndef OPTIC_INSTANCES_MAX
#  define OPTIC_INSTANCES_MAX            1
#endif

/** worker thread stack size */
#define OPTIC_WORKER_THREAD_STACK_SIZE   512
/* worker thread priority */
#define OPTIC_WORKER_THREAD_PRIO          64
/** max element size of the notification FIFO */
#define OPTIC_FIFO_ELEM_SIZE              64

/** timer thread stack size */
#define OPTIC_MEASURE_THREAD_STACK_SIZE 1024
/** timer thread priority */
#define OPTIC_MEASURE_THREAD_PRIO         32

#define OPTIC_GAIN_SELECTOR_MAX            6
/* fix setting for gain selector - if internal temperature is measured */
#define OPTIC_GAIN_SELECTOR_TEMP_INT       2
/* initial setting for gain selector - for voltage measurement, needed for power */
#define OPTIC_GAIN_SELECTOR_POWER_INIT     5

/* number of measurement values to build first average value (for filter) */
#define OPTIC_MM_INIT_AVERAGE_DEPTH       20

/*@ 🔴🔴 #FAITHFUL-790 / #182 WAS A MISREADING, AND IT IS CORRECTED HERE (999zzzs).
   THE DEPTH IS 20 ON BOTH ARMS. The old block quoted `$7 = 5` / `$7 = 1` from the
   sample-store path and called them "FIVE samples" / "ONE sample". It never looked at `$6`.
   Both call sites, read again in full:
       9290  sltiu $8, $2, 0xc          ; type < 12 ?
       929c  addiu $6, $zero, 0x14      ; a2 = DEPTH  = 20   <-- arm A (type >= 12)
       92a4  addiu $7, $zero, 0x5       ; a3 = WEIGHT =  5      (delay slot)
       92cc  addiu $6, $zero, 0x14      ; a2 = DEPTH  = 20   <-- arm B (type <  12)
       92d4  addiu $7, $zero, 0x1       ; a3 = WEIGHT =  1      (delay slot)
   `$6` is the fill-phase depth and it is 0x14 on BOTH arms; `$7` is an EWMA PERCENT WEIGHT,
   used only as `average = (value*w + average*(100 - w)) / 100` inside the helper. We already
   carry those two numbers correctly as OPTIC_MM_FILTER_FACTOR_MEASURE / _GAIN_OFFS, so the
   old macro was the SAME two values doing a second, wrong job.

   ⚠⚠ AND THE OLD BLOCK'S OWN REASONING NAMES THE REAL DEFECT, so read it before "fixing" this
   back. It said the temperature types sit at the END of a ~380-tick walk and "with the FSM
   re-driving its config sequence (the measured 2->3->4->8 cycle) the walk is restarted long
   before it ever reaches them". THE ORACLE PAYS THE SAME 380 TICKS AND DOES NOT HAVE THE
   SYMPTOM. ⇒ shortening the depth was a WORKAROUND for the FSM restart, mislabelled #FAITHFUL,
   and it MASKED the actual defect. Removing it makes that defect measurable again, which is the
   point. If temperature_int/_ext read 0 after this patch, the cause is the FSM cycle and it is
   now the thing to fix — do NOT re-shorten the window.
   ⚠ Bounds are unaffected and this was checked, not assumed: mm_prepare_avg is only called
   under `measure_index[type] < OPTIC_MM_AVG_DEPTH(type)` (drv_optic_mm.c:554), so the store
   index is at most depth-1 = 19 and measure_history[][]'s second dimension is already 20.
   Spec: port_scoping/a4_specs/W31_MM_PREPARE_ARITY_AND_DDMI_LANDING.md ITEM 3. */
#define OPTIC_MM_AVG_DEPTH(type)		OPTIC_MM_INIT_AVERAGE_DEPTH
/* filter factor (weight of current measurement value) */
#define OPTIC_MM_FILTER_FACTOR_MEASURE     5
#define OPTIC_MM_FILTER_FACTOR_GAIN_OFFS   1
#define OPTIC_MM_FILTER_FACTOR_TEMP_INT    6
#define OPTIC_MM_FILTER_FACTOR_TEMP_EXT    6

/* DCDC APD change delay for steps: 10 ms */
#define OPTIC_TIMER_DCDCAPD_RAMP          10
#define OPTIC_TIMER_DCDCAPD_REG_CYCLE_MAX  10
/* measurement cycletime (in ms) for internal MM read:
   200-20 (never below 10ms  - hardware refresh cycle) */
#define OPTIC_TIMER_MEASURE_CALIBRATION   50
#define OPTIC_TIMER_MEASURE               50
/* measurement cycletime (in ms) for laser-age calculation !have to be < 27s! */
#define OPTIC_LASERAGE_UPDATE          10000
/* number of abias/amod values which are used for average calculation -
   to detect change = not stable */
#define OPTIC_DUALLOOP_STABLE_DEPTH       10
/* p0DAC fine steps when ibias is detected to be too low */
#define OPTIC_DUALLOOP_ZERO_P0INC         4
/* number of cycles for MPD calibration (coarse dac) */
#define OPTIC_MPD_CAL_CYCLE_COARSE         1
/* number of cycles for MPD calibration (fine dac) */
/*
#define OPTIC_MPD_CAL_CYCLE_FINE           4
*/
#define OPTIC_MPD_CAL_CYCLE_FINE           1

/* level search / RX dac (offset search) defines */
/*@ 999zzzzzzzzzzl992, W608 §0x1590c + V1 item 2: 7.5.1's RX-offset convergence filter is
   `v >= 41` (`slti 0x29` @0x15b8c) → v = ((v + 40·d) · 471) >> 9 (@0x15b94-0x15bc0), i.e. 40
   (471 = 511 - 40). Its only user is optic_ll_rx_offset_cancel. It was 5. */
#define OPTIC_GAIN_COEFF                   40
#define OPTIC_LEVEL_BITS                   9

/* mpd update criteria: for A11/A12 multiple "no-update" detections */
#define OPTIC_NOUPDATE_MAX               100

/** number of internal temperature measurements while no range check is done */
#define OPTIC_MIN_TEMP_MEASURES 10

#define ACTIVE 1
#define INACTIVE 0

#define OPTIC_AUTOSTART_INIT                  ACTIVE
#define OPTIC_CHECK_ADDRESSES                 INACTIVE
#define OPTIC_GPIO                            ACTIVE
#define OPTIC_FCSI_PREDRIVER_RANGECHECK       INACTIVE
#define OPTIC_MPD_COARSE_FINE_RATIO_CALC      INACTIVE
#define OPTIC_MPD_OFFSET_CANCEL_UPDATE        ACTIVE
#define OPTIC_MPD_P1_DELTA_OFFSET             ACTIVE
#define OPTIC_MPD_LEARNING                    ACTIVE

#define OPTIC_MPD_CALIBRATE_OFFSET	true
#define OPTIC_MPD_CALIBRATE_P0		false
#define OPTIC_MPD_CALIBRATE_P1		false
/** enables direct laserref table update (by control application)
    without waiting via goi_config:LaserAgeStoreCycle */
#define OPTIC_DIRECT_TABLE_UPDATE             ACTIVE
#define OPTIC_MM_MEASUREMENT_LOOP             ACTIVE
#define OPTIC_MM_CALIBRATION_UPDATE           ACTIVE
#define OPTIC_MM_GAIN_CORRECTION              ACTIVE
#define OPTIC_AVERAGE_NOM_TEMP_INT            ACTIVE
#define OPTIC_AVERAGE_NOM_TEMP_EXT            ACTIVE
/* 🔴🔴 996 — WAS `INACTIVE`, SO THE WHOLE CHECK WAS DEAD CODE.
   optic_check_temperature_alarm is COMPILED IN (420 B, present in the .ko) but had ZERO CALLERS:
   its single call site in optic_thread_measure sits behind `#if (OPTIC_TEMPERATURE_ALARM ==
   ACTIVE)`. The oracle calls its counterpart UNCONDITIONALLY on that path.
   ⚠ SO r140's RESTORED THRESHOLDS WERE NEVER COMPARED AGAINST ANYTHING. CLAUDE.md records that
     temp_alarm_yellow/red_set/clear went from 0/0/1/0 to the stock 358/353/468/463 and concluded
     the safety loop now "has real limits to compare against". It had the limits; it had no
     comparison. On this axis the loop was not merely unproven, it was NOT WIRED.
   ⚠ ENABLING IT IS SAFE TO PREDICT, and the prediction is pre-registered rather than discovered:
     the alarms are EDGE-TRIGGERED by construction (`if (flag == false && temp >= set)` sets the
     flag; the next pass sees it true and does not re-fire), so an alarm STORM is structurally
     impossible — unlike the -4008/-4009 floods, this cannot repeat per tick.
     r150 measured the laser sensor at 355 K (`optic mmltg`) against a yellow set point of 358 K,
     so the expected outcome is NO alarm with ~3 K of margin. A yellow at boot would therefore be
     a real finding about the sensor or the thresholds, not a surprise.
   ⚠ It must land WITH the sensor fix in drv_optic_calc.c, never alone: enabling the call while
     the body still read the DIE temperature would wire a comparator to the wrong input, which is
     worse than leaving it dead. */
#define OPTIC_TEMPERATURE_ALARM               ACTIVE
#define OPTIC_INT_TEMP_REACTION               ACTIVE
#define OPTIC_EXT_TEMP_REACTION               ACTIVE
#define OPTIC_DCDC_APD_UPDATE                 ACTIVE
#define OPTIC_BOSA_IRQ                        ACTIVE
/* OPTIC_BOSA_IRQ_THRESHOLD_CHECK is GONE: its one consumer was the
   optic_ll_int_poll call in optic_thread_measure, and the oracle has no poll. */ /*@ #249 */
#define OPTIC_BOSA_LOS_DISABLE_RX             INACTIVE
#define OPTIC_CAL_RSSI1490_USE_ALL_CHANNELS   ACTIVE
#define OPTIC_PERIODIC_RSSI                   ACTIVE
#define OPTIC_DCDCAPD_REGULATION_ERROR        ACTIVE
#define OPTIC_DYING_GASP_SHUTDOWN             ACTIVE
#define OPTIC_USE_DCDC_DEADZONE               INACTIVE
#define OPTIC_APD_DEBUG               		  INACTIVE

#ifdef OPTIC_LIBRARY
#define OPTIC_OCAL_SUPPORT                    INACTIVE
#endif

#ifndef OPTIC_OCAL_SUPPORT
#define OPTIC_OCAL_SUPPORT                    ACTIVE
#endif

/** debug stuff */
#ifndef OPTIC_DEBUG
#define OPTIC_DEBUG                     ACTIVE
#endif

#define OPTIC_DEBUG_PRINTOUT_DUMP       INACTIVE
#define OPTIC_DEBUG_PRINTOUT_DUMP_PLL   INACTIVE
#define OPTIC_DEBUG_PRINTOUT_DUMP_RX    INACTIVE
#define OPTIC_DEBUG_PRINTOUT_DUMP_TX    INACTIVE
#define OPTIC_DEBUG_PRINTOUT_DUMP_MPD   INACTIVE
#define OPTIC_DEBUG_PRINTOUT_DUMP_DCDC  INACTIVE
#define OPTIC_DEBUG_PRINTOUT_FCSI       INACTIVE
#define OPTIC_DEBUG_PRINTOUT_REG_R      INACTIVE
#define OPTIC_DEBUG_PRINTOUT_REG_W      INACTIVE
#define OPTIC_DEBUG_PRINTOUT_MMSTACK    INACTIVE
#define OPTIC_DEBUG_PRINTOUT_MMTIME     INACTIVE
#define OPTIC_DEBUG_PRINTOUT_MPD_OFFSET INACTIVE
#define OPTIC_DEBUG_PRINTOUT_RX_OFFSET  INACTIVE

/*@ #FAITHFUL-999zzzzzzzzzze4 (B13, task #345) — THE RUN-MODE IS GONE, NOT MERELY SEEDED.
   THIS BLOCK USED TO DEFINE `OPTIC_RUNMODE' AND ARGUE THAT KEEPING 34 `if (! ignore_error)'
   GUARDS WITH THE MODE SEEDED TO 0 WAS EQUIVALENT TO DELETING THEM. It was equivalent, and
   the guards are now deleted anyway, because #345 rules that a divergence from the oracle is
   not a resting place even when it is behaviourally inert.
   ⛔ THE ORACLE HAS NO SUCH MODE AT ALL, re-verified from the binary for this patch:
     · `strings mod_optic.ko | grep -icE "run_?mode|ignore"` = 0.
     · optic_omu_init @0xe970 (320 B) has no run_mode load, no `andi', no `ext'; its five
       -0xfa2 (= OPTIC_STATUS_INIT_FAIL) returns @0xe9a4, @0xe9cc, @0xea0c, @0xea4c and
       @0xea90 are each reached by ONE `beqz $2' on the callee's rc, then a debug print,
       then `j 0xeaa0' with the constant in the delay slot. No second branch exists.
   WHAT CHANGED IN THE EMISSION (this is a real change, and it is toward the oracle): our
   omu_init @0x10558 (r487, 364 B) carried `lw $17,0x9d8($4)' @0x10568 +
   `ext $17,$17,0x1,0x1' @0x10578 — 0x9d8 is optic_control.config.run_mode in OUR DWARF —
   and FIVE branches on $17 (@0x10594, @0x105bc, @0x10660, @0x10694, @0x106b4). All of that
   goes; the abort count stays at five, matching the oracle.
   ⚠ `enum optic_run_mode' and `optic_config.run_mode' STAY. Deleting the field would shift
     every later optic_control offset (DEVIATIONS B11) and re-base every struct_offset gate
     for zero behavioural gain. The field is written once, in optic_ctrl_reset, and read
     nowhere — which is what `grep -c ignore_error` over src/ == 0 now pins. */

/*@* 999z — 7.5.1 cal_target_level_find's sentinel predicate, @0x12514-0x12544.  A level is
    VALID unless it is exactly +32767 or -32768; both are "not found" sentinels.
    ⭐ Written in the ORACLE'S OWN ARITHMETIC FORM, which is also why no OPTIC_INT16_MAX is
      needed — that macro does not exist in this tree, only OPTIC_INT16_MIN.  The emitted
      predicate is `(uint16_t)(v + 0x7fff) < 0xfffe` (`ori $3,$zero,0xfffe` @0x12514,
      `addiu …,0x7fff` @0x1251c/@0x12538, `movn $4,$zero,$2` @0x12544), which rejects
      EXACTLY {-32768, +32767} and accepts every other int16. */
/*@* 7.5.1 cal_mpd_level_find's CORRECTION-RANGE predicate, @0x11f70-0x11f7c and
    @0x11fbc-0x11fc8: `addiu $2,$2,0x7fbb` / `andi 0xffff` / `ori $4,$zero,0xff77` /
    `sltu`. Accepts v in [-32699, +32699] and rejects all four "not found" sentinels
    (±32700, +32767, -32768). Boundaries walked: 32699 -> 65398 < 65399 accept ·
    32700 -> 65399 reject · -32699 -> 0 accept · -32700 -> 65535 reject.
    ⛔ A SIGNED |v| <= 32699 IS NOT THE SAME FUNCTION at the wrap points. */
#define OPTIC_LEVEL_IN_CORRECTION_RANGE(v) \
	((uint16_t)((uint16_t)(v) + 0x7fbb) < 0xff77)

#define OPTIC_LEVEL_IS_VALID(v) \
	((uint16_t)((uint16_t)(v) + 0x7fff) < 0xfffe)

#define OPTIC_INT16_MIN           (-32768)

/** macro for security checks, to be deactivated for code size optimizations.
    returns with the given return code if the expression is NOT true */
#define OPTIC_ASSERT_RETURN(exp,ret) \
	if (!(exp)) \
		return ret

enum optic_chip {
	OPTIC_CHIP_UNKNOWN = 0,
	OPTIC_CHIP_A11 = 0xA11,
	OPTIC_CHIP_A12 = 0xA12,
	OPTIC_CHIP_A21 = 0xA21,
	/*@* #FAITHFUL-999zzzzzzzzzzh0 (W329 O1-§5): the oracle's chip_get table stores 0xA22 for BOTH the
	    A2.2 and A2.3 steppings (idx17/18 -> 0x14a74); is_falcon_chip_a2x() (>= A21) is
	    unaffected. Nothing in either module branches on the exact value except the
	    userland report through goi_ext_status_get. */
	OPTIC_CHIP_A22 = 0xA22,
};

enum optic_run_mode {
	OPTIC_RUNMODE_STANDARD,
	OPTIC_RUNMODE_ERROR_IGNORE
};

/*@ #FAITHFUL-999zzzzzzzzzze4 (B13): the `optic_runmode_must_stay_standard' compile-time
   assert is DELETED with the macro it asserted. It existed because no occurrence count
   could see the defect it guarded — the emitted -0xfa2 sites numbered five before and
   after patch 999a while the BEHAVIOUR was opposite — so the seed was the only assertable
   artefact. With the guards gone there is no seed to protect: the property is now
   directly assertable as "no `ignore_error' in the source and no run_mode load in the
   three init functions", which is what the gate clause below asserts. */

enum optic_measure_type {
	OPTIC_MEASURE_GAIN_GS0,
	OPTIC_MEASURE_GAIN_GS1,
	OPTIC_MEASURE_GAIN_GS2,
	OPTIC_MEASURE_GAIN_GS3,
	OPTIC_MEASURE_GAIN_GS4,
	OPTIC_MEASURE_GAIN_GS5,
	OPTIC_MEASURE_OFFSET_GS0,
	OPTIC_MEASURE_OFFSET_GS1,
	OPTIC_MEASURE_OFFSET_GS2,
	OPTIC_MEASURE_OFFSET_GS3,
	OPTIC_MEASURE_OFFSET_GS4,
	OPTIC_MEASURE_OFFSET_GS5,
	OPTIC_MEASURE_VDD_HALF,
	OPTIC_MEASURE_VBE1,
	OPTIC_MEASURE_VBE2,
	OPTIC_MEASURE_VOLTAGE_PN,
	/*@ #FAITHFUL-W57 §1 -- THE ORACLE'S TAIL NUMBERING, and it is not ours.
	   Measured off mod_optic.ko two independent ways that agree:
	     (a) the value-selector (anon fn @0x93b8) maps type -> destination
	         field, and each index lands on exactly the matching member --
	         16 -> ctrl+0x582 meas_voltage_ddmi, 17 -> 0x57e _1550_rf,
	         18 -> 0x580 _1550_rssi, 19 -> 0x57a _1490_rssi;
	     (b) optic_ll_mm_prepare's 20-entry jump table (.rodata+0x5940):
	         our RSSI_1490 arm's own register pair (mode ? 0xc00 : 0x1400)
	         IS table entry 19, while our RF_1550/RSSI_1550 arms are 17/18.
	   ⇒ landing oracle type 16 moves EXACTLY ONE of our members
	   (POWER_RSSI_1490, 16 -> 19); 17 and 18 keep their values. It is not a
	   cascade, and the ioctl table is a DIFFERENT numbering space that does
	   not move at all (mm slot 10 is a plain append).
	   ⛔ THE REORDER AND THE SWEEP FIX IN drv_optic_mm.c ARE ONE PATCH ON
	   PURPOSE -- see the #FAITHFUL-W57 §0 comment there. Reordering alone
	   parks RSSI_1490 at MAX-1, where our old straight-line skip would hand
	   MAX to optic_mm_prepare and never set mode = CALIBRATE: the optic FSM
	   stalls and no instrument that counts symbols or table slots sees it. */
	OPTIC_MEASURE_VOLTAGE_DDMI,
	OPTIC_MEASURE_POWER_RF_1550,
	OPTIC_MEASURE_POWER_RSSI_1550,
	OPTIC_MEASURE_POWER_RSSI_1490,
	OPTIC_MEASURE_MAX,
	OPTIC_MEASURE_NONE
};

enum optic_search_type {
	OPTIC_SEARCH_OFFSET_COARSE,
	OPTIC_SEARCH_OFFSET_FINE,
	OPTIC_SEARCH_P0_COARSE,
	OPTIC_SEARCH_P0_FINE,
	OPTIC_SEARCH_P1_COARSE,
	OPTIC_SEARCH_P1_FINE
};

enum measure_mode {
	OPTIC_MEASUREMODE_INIT,
	OPTIC_MEASUREMODE_PARALLEL,
	OPTIC_MEASUREMODE_CALIBRATE,
	OPTIC_MEASUREMODE_OCAL,
	OPTIC_MEASUREMODE_RSSI,
	/*@ 7.5.1 mode 5 = NO measurement mode selected. DATA: the oracle's mode space is exactly
	   0..5, proven three ways -- `sltiu $2,$2,0x6'; a SIX-entry R_MIPS_32 table at
	   .rodata+0x6d0 that provably ends at +0x6e4 (because +0x6e8 is the ASCII
	   "optic_mm_temp_ext_get"); and two independent stores of 5. Table entry 5 -> .text+0x9c98
	   = "return OPTIC_STATUS_OK, do nothing". So 5 is IN-BAND and DISPATCHED, not out-of-band.
	   ⚠ The NAME is ours -- the oracle carries no string for it. The VALUE and the BEHAVIOUR
	   are measured.
	   ⛔ MUST STAY LAST: our 0..4 are ABI-IDENTICAL to the oracle's arms 0..4, corroborated by
	   five independent field offsets. This appends a 6th value; it does NOT renumber. (That
	   corrects W24 §1.4(a), which inferred our numbering "is NOT ours" -- it is.) */
	OPTIC_MEASUREMODE_NONE,
};

enum optic_loop_mode {
	OPTIC_LOOPMODE_INTRABURST,
	OPTIC_LOOPMODE_INTERBURST,
	OPTIC_LOOPMODE_DUALLOOP
};

struct optic_access {
	/** lock for DAC access handling */
	IFXOS_mutex_t dac_lock;
	/** lock for table access handling */
	IFXOS_mutex_t table_lock;
};

struct optic_factor {
	/** correction factor, - [ << OPTIC_FLOAT2INTSHIFT_CORRFACTOR] */
	uint16_t corr_factor;
};

struct optic_laserref {
	/** laser threshold [mA], - [ << OPTIC_FLOAT2INTSHIFT_CURRENT] */
	uint16_t ith;
	/** Slope efficiency,
	    internal units [ << OPTIC_FLOAT2INTSHIFT_SLOPEEFFICIENCY] */
	uint16_t se;
	/** laser operating seconds */
	uint32_t age;
};

struct optic_ibiasimod {
	/** Bias current, internal units [ << OPTIC_FLOAT2INTSHIFT_CURRENT] */
	uint16_t ibias[OPTIC_POWERLEVEL_MAX];
	/** Modulation current,
	    internal units [ << OPTIC_FLOAT2INTSHIFT_CURRENT] */
	uint16_t imod[OPTIC_POWERLEVEL_MAX];
};

struct optic_vapd {
	/** vapd ref, V [ << OPTIC_FLOAT2INTSHIFT_VOLTAGE] */
	uint16_t vref;
	/** APD duty cycle saturation maximum */
	uint8_t sat;
};

struct optic_temptrans {
	/** corrected temperature */
	uint16_t temp_corr;
};

struct optic_table_temperature_corr {
	/** correction factors */
	struct optic_factor factor[OPTIC_CFACTOR_MAX];
	/** laserref */
	struct optic_laserref laserref;
	/** Ibias Imod value for each TX power level */
	struct optic_ibiasimod ibiasimod;
	/** Vapd values */
	struct optic_vapd vapd;

	/** Data quality: /ref OPTIC_TABLEVAL_QUALITY_t */
	uint8_t quality[OPTIC_TABLETYPE_TEMP_CORR_MAX + 1
			- OPTIC_TABLETYPE_TEMP_CORR_MIN];
};

struct optic_table_temperature_nom {
	struct optic_temptrans temptrans;

	/** Data quality: /ref OPTIC_TABLEVAL_QUALITY_t */
	uint8_t quality[OPTIC_TABLETYPE_TEMP_NOM_MAX + 1
			- OPTIC_TABLETYPE_TEMP_NOM_MIN];
};

struct optic_table_mm_gain {
	/** gain factor shifted by 2 bits to the left */
	uint8_t factor;
	/** runtime measured/calculated offset */
	int16_t offset;
	/** runtime measured/calculated gain correction */
	int16_t correction;
};

/** \todo move to ocal header file */
struct optic_ocal {
#ifndef OPTIC_LIBRARY
	/** measurement wakeup event */
	IFXOS_event_t event_measure;
#endif

	uint8_t measure_number;
	uint8_t measure_index;
	uint16_t *measure_buffer;
};

struct optic_measurement {
	/** channel -> measurement type assignment */
	uint8_t measure_type[10];
	/** measurement type -> channel assignment */
	uint8_t channel[OPTIC_MEASURE_MAX];

	/** mm offset/gain/gain_correction table */
	struct optic_table_mm_gain gain[OPTIC_GAIN_SELECTOR_MAX];

	/** gain selector -> optic_table_mm_gain[] */
	uint8_t gain_selector_cal_index;
	uint8_t gain_selector_pn;
	uint8_t gain_selector_1490rx;
	uint8_t gain_selector_1550rf;
	/*@ #FAITHFUL-W57 §2 -- the gain selector for oracle type 16, at
	   ctrl+0x16e. Established WITHOUT any macro or bit name, which is what
	   makes it checkable: the selector reads ctrl+0x16d for type 17 and
	   ctrl+0x16f for type 18, and those two are our _1550rf and _1550rx.
	   There is exactly ONE byte between them, and type 16 reads it. */
	uint8_t gain_selector_ddmi;
	uint8_t gain_selector_1550rx;

	/** voltage offset for pn junction measurement */
	uint16_t voltage_offset_pn;

	enum measure_mode mode;

	int16_t measure_history[OPTIC_MEASURE_MAX][OPTIC_MM_INIT_AVERAGE_DEPTH];
	uint8_t measure_index[OPTIC_MEASURE_MAX];
	int16_t average[OPTIC_MEASURE_MAX];

	/** special measurement mode */
	struct optic_ocal ocal;

	/** variables for internal RSSI control */
	uint8_t rssi1490;
	uint8_t intermediate_rssi1490;
	/*@* DDMI post-init settling countdown -- oracle ctrl+0x4ee, which is meas+0x3c6, i.e.
	    IMMEDIATELY after intermediate_rssi1490. Before this patch that byte was our
	    struct's TAIL PADDING (last named member ended at 0x3c6, sizeof was 0x3c8), which
	    is how the field stayed missing while every size check passed.
	    Seeded 150 by optic_mm_init (oracle 0x968c: `addiu $2,$zero,-0x6a' stored with an
	    8-bit `sb', so the byte is 0x96 == 150 -- NOT -106; the negative immediate is a
	    sign/width trap, and reading it as signed gives the wrong seed).
	    Decremented once per rotating-measurement tick while non-zero (oracle
	    0x9a74-0x9a84), saturating at 0.
	    ⛔ ATOMIC WITH ITS DECREMENT: see the patch header truth table. A seeded counter
	    that never decrements freezes at 150, and once the F4 consumers land that means
	    -4802 forever out of optic_mm_power_get -- which would take out three power fields
	    that work today. */
	uint8_t ddmi_settle;
};

struct optic_calibrate {
	struct optic_measurement measurement;

	/* normal mode */
	/** coarse offset (offset DAC) */
	int16_t dac_offset_tia_c[OPTIC_GAINBANK_MAX];
	/** fine offset (offset DAC) */
	int16_t dac_offset_tia_f[OPTIC_GAINBANK_MAX];
	/** coarse offset (level 1 DAC delta) */
	/*@* 999o / #204 — the P0 level-DAC delta, coarse.  7.5.1 ctrl+0x4fc, an int16_t[3]
	    indexed by POWERLEVEL (stride 6 = 3 x 2 B, proven from cal_mpd_offset_set's
	    `sll $2,$3,0x1` + `addu $2,$4,$2` destination arithmetic).
	    ⚠ DECLARED [OPTIC_GAINBANK_MAX] = 4 to match its P1 twin below, not [3].  That is
	      SAFE and deliberate: OPTIC_GAINBANK_{PL0,PL1,PL2} are numerically 0,1,2 — the same
	      values as OPTIC_POWERLEVEL_{0,1,2} — so a powerlevel index and a gainbank index
	      coincide over the whole range the oracle uses.  The 4th slot (GAINBANK_GLOBAL) is a
	      4.5.0 addition the oracle has no counterpart for; nothing here writes it.
	    ⭐ THIS RESOLVES THE "different index spaces" WORRY FILED IN #204 — they are not
	      different over 0..2.  The remaining asymmetry is only that our cal_* handlers reach
	      the GLOBAL slot and the oracle cannot. */
	int16_t dac_offset_delta_p0_c[OPTIC_GAINBANK_MAX];
	/*@* 999o — the P0 level-DAC delta, fine.  7.5.1 ctrl+0x502. */
	int16_t dac_offset_delta_p0_f[OPTIC_GAINBANK_MAX];
	int16_t dac_offset_delta_p1_c[OPTIC_GAINBANK_MAX];
	/** fine offset (level 1 DAC delta) */
	int16_t dac_offset_delta_p1_f[OPTIC_GAINBANK_MAX];

	/** RX offset cancellation (only BOSA mode) */
	int32_t rx_offset;

	/* debug mode */
	/** coarse offset (offset DAC) */
	int16_t dbg_dac_offset_tia_c;
	/** fine offset (offset DAC) */
	int16_t dbg_dac_offset_tia_f;
	/** coarse offset (level 1 DAC delta) */
	/*@* 999o / #204 — the P0 delta DEBUG shadow, coarse.  7.5.1 ctrl+0x536.
	    ⭐ THE ORACLE'S DEBUG BLOCK IS A CONTIGUOUS int16_t[6] AT ctrl+0x532..0x53d, and its
	      order fixes where these two belong: 0x532 coarse · 0x534 fine · 0x536 P0 coarse ·
	      0x538 P0 fine · 0x53a P1 coarse · 0x53c P1 fine (CAL_TABLE_34_67_WIRE_LAYOUT slots
	      36/37).  So the P0 pair sits BETWEEN the plain offsets and the P1 pair — inserting
	      it anywhere else would still compile and would silently mis-order the payload. */
	int16_t dbg_dac_offset_delta_p0_c;
	/*@* 999o — the P0 delta DEBUG shadow, fine.  7.5.1 ctrl+0x538. */
	int16_t dbg_dac_offset_delta_p0_f;
	int16_t dbg_dac_offset_delta_p1_c;
	/** fine offset (level 1 DAC delta) */
	int16_t dbg_dac_offset_delta_p1_f;

	/*@* 999p / #192 — the DEBUG cfratio override for P0.  7.5.1 ctrl+0x540.
	    ⭐ THIS IS THE FIELD STOCK'S /proc PRINTS AS THE 4th COLUMN of " P0 coarse/fine
	      ratio:", NOT a 4th array slot — the oracle's print loop runs exactly THREE
	      iterations over ctrl+0x51a and then does a SEPARATE `lhu $4,0x540($16)` @0x355c.
	      Stock reads 0.00 there because nothing sets it unless cal_dbg_cfratio_set is called.
	    Written by cal_dbg_cfratio_set (absent, one of the cal 42..67 verbs); read by
	    optic_mpd_actual_levels when config.debug_mode is set. */
	uint16_t dbg_ratio_p0;
	/*@* 999p — the DEBUG cfratio override for P1.  7.5.1 ctrl+0x542. */
	uint16_t dbg_ratio_p1;
	/*@* 999w — the DEBUG override for the P0 gain-correction factor.  7.5.1 ctrl+0x544.
	    ⭐⭐ THESE TWO COMPLETE AN ELEVEN-CELL ROW, AND THE ROW IS PROVEN CONTIGUOUS BY THE
	      ORACLE'S OWN TEARDOWN: optic_debug_switch's disable half emits ELEVEN consecutive
	      `sh $zero` over 0x532/0x534/0x536/0x538/0x53a/0x53c/0x53e/0x540/0x542/0x544/0x546
	      (@0xfbd8-0xfc00, no gaps, stride 2).  We had nine of the eleven; these are the two
	      that were missing, so the DECLARATION ORDER HERE IS LOAD-BEARING — keep them last.
	    Seeded from gain_correct_p0[powerlevel] on debug-enable (oracle @0xfb88 `lhu 0x526($17)`
	    -> @0xfb8c `sh 0x544($16)`); zeroed on debug-disable (@0xfbfc).
	    Read by cal_mpd_level_get's debug arm (@0x114dc) and by slots 64/65 when they land. */
	uint16_t dbg_gain_correct_p0;
	/*@* 999w — the DEBUG override for the P1 gain-correction factor.  7.5.1 ctrl+0x546.
	    Seeded from gain_correct_p1[powerlevel] (@0xfb90 -> @0xfb98); zeroed @0xfc00;
	    read @0x11544. */
	uint16_t dbg_gain_correct_p1;
	/*@* 999p — MPD settle rounds, forwarded verbatim as optic_ll_mpd_level_find's `settle`.
	    7.5.1 ctrl+0x90d: the LOW byte of the u16 cell at ctrl+0x90c, read with `lbu'.
	    #FAITHFUL-999zzzzzzzzzzi1 (W380 C6c1): WRITTEN, NOT DEAD.  The note that stood here measured `0x90d(' (16
	    `lbu', zero stores) and concluded no writer exists; the writers are the two HALFWORD stores at
	    0x90c, which on big-endian cover 0x90d: mpd_param_set (`sh' @0xa504, the wire comp_reads) and
	    optic_mpd_init (`sh $zero' @0xc6f4).  Ours mirrors both.  In a stock bring-up nothing issues
	    mpd_param_set, so settle is 0 and optic_ll_mpd_level_search_fine takes its 32-round default --
	    the old conclusion about the runtime value was right; its reason was not. */
	uint8_t mpd_settle;
	/*@* coarse/fine ratio for P0 << OPTIC_FLOAT2INTSHIFT_COARSEFINERATIO, ONE PER POWER
	    LEVEL.  7.5.1 ctrl+0x51a + 2*powerlevel, stride 2, seeded by a 3-iteration loop.
	    ⚠⚠ TWO DIFFERENT POWERLEVELS INDEX THIS ARRAY AND THEY ARE NOT INTERCHANGEABLE.
	      There are 35 CODE references (measured with a comment SCANNER, not a line-prefix
	      regex — see the note in 999x's header):
	      · 31 of them correctly use the ACTIVE power level, ctrl+0x558
	        (`calibrate.powerlevel`) — named by optic_powerlevel_get AND bosa_powerlevel_get,
	        see ./ctx_access.py 0x558 --optic.
	      · the remaining 4 — both fields in each of `cal_cfratio_set`/`cal_cfratio_get`
	        (ours: cal_mpd_cfratio_set/get) — SHOULD take the power level FROM THE WIRE:
	        oracle @0x108e8 `lwl $2,0x0($5)` / @0x108f4 `lwr $2,0x3($5)`, an unaligned 32-bit
	        load of wire bytes 0..3, then `sll $3,$2,1` / `addu $3,$4,$3`.  NO bounds check on
	        it, on either side.  They use the ACTIVE level today — 999y, commented at each site.
	    🔴 THAT SPLIT IS WHY THERE IS DELIBERATELY NO ACCESSOR MACRO HERE.  A
	      `OPTIC_RATIO_P0(ctrl)` that folded in `calibrate.powerlevel` would be correct at 36
	      sites and SILENTLY WRONG at the two ABI-visible ones — the hardest kind of wrong to
	      notice.  Every site spells out which index it uses, on purpose.
	    ⬜ #206 part 2 (999y): our wire payload has no powerlevel field at all, so those two
	      verbs still use the ACTIVE level.  Behaviour is identical while powerlevel == 0. */
	uint16_t ratio_p0[OPTIC_POWERLEVEL_MAX];
	/*@* coarse/fine ratio for P1 << OPTIC_FLOAT2INTSHIFT_COARSEFINERATIO, per power level.
	    7.5.1 ctrl+0x520 + 2*powerlevel. */
	uint16_t ratio_p1[OPTIC_POWERLEVEL_MAX];

	/** Bias/Modulation integration coefficient (current value) */
	uint8_t intcoeff[2];

	/** system laser age / timestamp */
	uint32_t timestamp;
	/** current power level */
	enum optic_powerlevel powerlevel;
	/** automatic power level */
	enum optic_powerlevel auto_powerlevel;

	/** hardware loop mode */
	enum optic_loop_mode loopmode[2];

	/** measured internal temperature << OPTIC_FLOAT2INTSHIFT_TEMPERATURE */
	uint16_t temperature_int;
	/*@* #FAITHFUL-W59/RECONCILE_BOSA — the die-temperature SNAPSHOT taken at the end of an
	    OTA calibration.  Oracle `ctrl+0x576`, and its POSITION is the oracle's: it sits
	    BETWEEN temperature_int (0x574) and temperature_ext (0x578), which were adjacent
	    here until now.  ⭐ Two specs decoded from OPPOSITE ENDS agree on this one field:
	    RECONCILE_BOSA_2026-08-12.md §1.4 filed it as the hard blocker for
	    bosa_dualloop_ctrl/bosa_singleloop_ctrl (its only readers, @0xff40 and @0x1024c),
	    while W59 §3.2 ends optic_mpd_ota_calibration with exactly the store that fills it
	    (`lhu 0x574` -> `sh 0x576`).  Its other two writers are optic_ctrl_reset and
	    optic_mm_init, both zeroing.
	    ⚠ NOT written on the early-abort path of optic_mpd_ota_calibration — see there. */
	uint16_t temperature_int_ota;
	/** corrected external temperature << OPTIC_FLOAT2INTSHIFT_TEMPERATURE */
	uint16_t temperature_ext;
	/*@* NOMINAL external temperature, the EMA accumulator.
	    #FAITHFUL (W40 D3): 7.5.1 keeps this in the CONTROL STRUCT at ctrl+0x572, right beside
	    temperature_ext at ctrl+0x578, and stores it with `sh $6, 0x572($16)' @0x9fd0. Ours was a
	    function-local `static uint16_t' inside optic_mm_temp_ext_get, which is not merely untidy:
	    a file-static accumulator is invisible to ctrl-offset tooling and survives a re-init that
	    the oracle clears: individual `sh $zero` stores in optic_mm_init (@0x9574) and
	    optic_ctrl_reset (@0x1ee0), not a memset (#FAITHFUL-999zzzzzzzzzzh9, W359 §2 -- both now ported).
	    Its internal twin (0x570) is temperature_int_nom, at the end of this struct. */
	uint16_t temperature_ext_nom;

	/** measured RSSI 1490 voltage -> for receive power calculation [V]
	    << OPTIC_FLOAT2INTSHIFT_VOLTAGE_FINE */
	uint16_t meas_voltage_1490_rssi;
	/** measured RSSI 1490 current -> for receive power calculation [mA]
	    << OPTIC_FLOAT2INTSHIFT_CURRENT_FINE */
	uint16_t meas_current_1490_rssi;
	/*@ #FAITHFUL-PORT(446) W455: `bool meas_current_1490_rssi_is_positive` is DELETED. 7.5.1 has no sign flag:
	   optic_calc_current_1490 @0x671c takes SEVEN arguments (frame 0x28; stack args read at sp+0x38/0x3c/0x40,
	   none at 0x44) and saturates a below-offset current at 0 (`sh $zero` @0x67ac). Since 999zzzzzzzzzzk3 the
	   member was written and never read. Not a wire field (no ioctl payload carries it). */
	/** measured RF 1550 voltage -> for receive power calculation [V]
	    << OPTIC_FLOAT2INTSHIFT_VOLTAGE_FINE */
	uint16_t meas_voltage_1550_rf;
	/** measured RSSI 1550 voltage -> for receive power calculation [V]
	    << OPTIC_FLOAT2INTSHIFT_VOLTAGE_FINE */
	uint16_t meas_voltage_1550_rssi;
	/*@ #FAITHFUL-999zzzh: the DDMI voltage shadow, at the oracle's own position in this run --
	   optic_ctrl+0x57a/0x57c/0x57e/0x580 are the four above, and 0x582 is this one.
	   ⬜ NOTHING WRITES IT YET, and that is the honest state: our port has no DDMI measurement at
	   all (the oracle's mm slot 10 FIO_MM_DDMI_ELECTRICAL_VOLTAGE_GET is an ABSENT SLOT here).
	   ⭐ IT EXISTS SO THE GETTER CAN ASSIGN IT. Without the shadow, goi_ext_status_get leaves the
	   wire field at its memset zero and gate 6o correctly calls that a REPORTING defect -- which
	   getter_field_check's own docstring names as this project's single most expensive bug class,
	   because a zero then cannot be told apart from a real measurement of zero. With the shadow the
	   gap is relocated to where it actually is: an unwritten field, i.e. a MEASUREMENT gap, which is
	   dead_config_check's question and is accurate. Trading a misdiagnosis for a true diagnosis. */
	uint16_t meas_voltage_ddmi;

	/*@ 999zzzzj power_fields_u32 -- ALL THREE MEASURED-POWER FIELDS ARE 32-BIT IN 7.5.1 AND WERE
	   16-BIT HERE, SO EVERY READING ABOVE 65535 WRAPPED SILENTLY.
	   The value is round(meas_voltage * scal_ref / 256) with both inputs uint16_t, so the domain
	   reaches (65535*65535)/256 ~= 16.7 MILLION. A uint16_t holds 1/256th of that.
	   ORACLE EVIDENCE, three independent ways (all DATA):
	     1. optic_calc_power @0x6824 stores its result with `sw $2,0x0($16)` -- a WORD.
	     2. optic_calc_power_rssi1490 @0x6874 stores through its out-pointer with `sw` TWICE:
	        the dark-current early-out `sw $zero,0x0($18)' @0x68d0 and the real result @0x6a1c.
	     3. THE CALLER'S POINTER SPACING. optic_mm_power_get passes `$16+0x588' @0xa218 and
	        `$16+0x58c' @0xa23c -- FOUR BYTES APART, so the two 1550 members cannot be 2 bytes.
	        The 1490 member is ctrl+0x584 (`sw $zero,0x584($16)' @0xa208), i.e. also 4 wide, and
	        drv_optic_common.c's own field map already recorded ctrl+0x584 for it.
	   ⭐ AND THE NARROWING WAS ALREADY VISIBLE IN OUR OWN OFFSETS: struct_offset gave
	   0x76c / 0x76e / 0x770 against the oracle's 0x584 / 0x588 / 0x58c, so the ours-minus-oracle
	   delta SHRANK 0x1e8 -> 0x1e6 -> 0x1e4 across three adjacent members. A per-member delta that
	   changes by exactly 2 each step IS the 16-vs-32 signature; a single row would have shown
	   nothing (W65: never compute ours = oracle + K from one row).
	   ⚠ THIS WAS A FILED-AND-DEFERRED ROW, NOT A NEW ONE, and the reason it was deferred no longer
	   holds. include/drv_optic_interface.h warned that widening 'cascades into struct
	   optic_bosa_rx_status, which is itself a payload'. Measured now: ALL FOUR wire members are
	   ALREADY uint32_t (drv_optic_bosa_interface.h:221 and goi_interface.h:475/477/479), so
	   widening the internal members changes NO payload layout -- it only stops the copy
	   internal->wire from truncating. The cascade was fixed by an earlier patch and nothing
	   revisited this half.
	   ⚠ The zero-extending casts at the read sites (drv_optic_common.c's hysteresis helper,
	   drv_optic_calc.c's two power readers) stay correct and become no-ops; their 'for every value
	   our field can hold' caveat is what is being removed here. */
	/** Measured RSSI 1490 receive power ->  [mW]
	    << OPTIC_FLOAT2INTSHIFT_POWER */
	uint32_t meas_power_1490_rssi;
	/** Measured RSSI 1550 receive power ->  [mW]
	    << OPTIC_FLOAT2INTSHIFT_POWER */
	uint32_t meas_power_1550_rssi;
	/** Measured RF 1550 receive power ->  [mW]
	    << OPTIC_FLOAT2INTSHIFT_POWER */
	uint32_t meas_power_1550_rf;

	uint16_t abias_average;
	uint16_t amod_average;

	/*@* Previous PUBLISHED bias / modulation average -- the DIVISOR of
	    optic_mpd_stable_get's second division.  7.5.1 keeps this pair in
	    optic_control (+0x592 / +0x596, u16 each), immediately ahead of stable[]
	    and err_cnt[], and optic_mm_init is the only function that clears it.
	    #FAITHFUL-999zzzzzzzzzzg8 -- THESE WERE FILE-STATICS INSIDE
	    optic_mpd_stable_get, WHICH NOTHING COULD CLEAR AND WHICH NOTHING
	    SEEDED.  A file-static starts at 0 and, because the divide-by-zero
	    return happens BEFORE the store, stayed 0 for the life of the module.
	    (Six .bss touch sites, all inside optic_mpd_stable_get, in r517.)
	    ⚠ DO NOT MERGE WITH optic_mpd_regulation_get's OWN
	    abias_average_old / amod_average_old.  That is a DIFFERENT storage --
	    7.5.1 keeps it at optic_control+0x91e / +0x920 -- and sharing one pair
	    between the averaging stage and the stability stage would couple two
	    things stock keeps independent.  Two declarations of a similar name is
	    the faithful arrangement, not state duplication.
	    ⚠ ZERO IS THE "no previous average yet" SENTINEL and is
	    load-bearing: optic_mpd_stable_get tests it before dividing. */
	uint16_t abias_average_prev;
	uint16_t amod_average_prev;

	/** bias/mod value changed? -> false */
	uint32_t stable[2];
	/*@* Bias/Modulation instability event counter -- optic_control+0x5a0 / +0x5a4.
	    A LIFETIME counter: optic_ctrl_reset zeroes stable[] (oracle 0x1ea8/0x1eac) and
	    deliberately does NOT touch these, so do not clear them on a control reset.
	    Incremented ONLY on each channel's RESET arm -- see optic_mpd_stable_get. */
	uint32_t err_cnt[2];
	/** register value for ibias configuration */
	uint16_t dbias;
	/** register value for imod configuration */
	uint16_t dmod;

	/** target DCDC APD voltage [V], << OPTIC_FLOAT2INTSHIFT_VOLTAGE */
	uint16_t vapd_target;
	/** target Saturation value  */
	uint16_t sat_target;

	/** Offset current [mA] << OPTIC_FLOAT2INTSHIFT_CURRENT_FINE */
	uint16_t current_offset;

	/** threshold voltage, << OPTIC_FLOAT2INTSHIFT_VOLTAGE_FINE */
	uint16_t thresh_voltage_los;
	/** threshold voltage, << OPTIC_FLOAT2INTSHIFT_VOLTAGE_FINE */
	uint16_t thresh_voltage_ovl;
	/** threshold current, << OPTIC_FLOAT2INTSHIFT_CURRENT_FINE */
	uint16_t thresh_current_los;
	/** threshold current, << OPTIC_FLOAT2INTSHIFT_CURRENT_FINE */
	uint16_t thresh_current_ovl;
	/** threshold codeword */
	uint16_t thresh_codeword_los;
	/** threshold codeword */
	uint16_t thresh_codeword_ovl;

	/*@* 999w — P0 gain correction factor (<< OPTIC_FLOAT2INTSHIFT_CORRFACTOR), ONE PER
	    POWER LEVEL.  7.5.1 ctrl+0x526 + 2*powerlevel.
	    ⭐ THE INDEX IS `powerlevel`, NOT `gainbank`, AND THAT IS MEASURED, NOT INFERRED:
	      optic_debug_switch @0xfacc does `lw $18,0x558($4)` and then addresses this array as
	      `0x526($17)` with `$17 = ctrl + 2*$18`, and ctrl+0x558 is named by BOTH
	      optic_powerlevel_get AND bosa_powerlevel_get (./ctx_access.py 0x558 --optic).
	      cal_mpd_level_get @0x11478 loads the same field into $4 in a DELAY SLOT and reads
	      `0x6($4)` after `sll $4,$4,1` / `addu $4,$3,$4` with $4 pre-biased by 0x290 @0x114d8
	      ⇒ ctrl + 0x520 + 0x6 + 2*pl = ctrl+0x526+2*pl.  Two independent sites, one index.
	    ⚠ THE ARRAY IS [OPTIC_POWERLEVEL_MAX] = 3, AND enum optic_gainbank HAS FOUR VALUES.
	      A RAW gainbank must never index it — `OPTIC_GAINBANK_GLOBAL` is 3 and there is no
	      slot 3.  (drv_optic_mpd.c:861 legitimately passes GLOBAL to optic_mpd_tia_offset_set,
	      whose arrays ARE [OPTIC_GAINBANK_MAX]; these are not those arrays.)
	    ⭐ `gainbank_active` is SAFE here and is NOT the hazard: optic_powerlevel2gainbank
	      (drv_optic_calc.c:461) is the exact identity over 0..2 and errors on anything else, and
	      the enum is named for the power levels (GAINBANK_PL0/PL1/PL2), so gainbank_active and
	      powerlevel are the SAME NUMBER by construction.  An earlier draft of this comment said
	      copying the neighbouring `[gainbank_active]` idiom would be a one-past-the-end write;
	      that was overstated — measured and corrected, see #210. */
	uint16_t gain_correct_p0[OPTIC_POWERLEVEL_MAX];
	/*@* 999w — P1 gain correction factor.  7.5.1 ctrl+0x52c + 2*powerlevel.
	    (The comment on this member used to read "P0" — a copy-paste, corrected here.) */
	uint16_t gain_correct_p1[OPTIC_POWERLEVEL_MAX];

	/*@* digital codeword for P0 << OPTIC_FLOAT2INTSHIFT_DREF.  7.5.1 ctrl+0x5b0/0x5b2: int16, halfword
	    accesses only.  Ours is int32_t for layout (gate 2gj/C4) and ALWAYS holds the sign-extended
	    int16 — every writer narrows (999zzzzzzzzzzl9992 closed the last, optic_mpd_p0_correct). */
	int32_t digit_codeword_p0;
	/** digital codeword for P1 << OPTIC_FLOAT2INTSHIFT_DREF */
	int32_t digit_codeword_p1;
	/*@ ── 7.5.1 ctrl+0x5b4/0x5b6 and +0x548/0x54a (#192, patch 930) ─────────────────
	   ⚠⚠ THESE ARE DELIBERATELY WRITE-DEAD, AND THAT IS FAITHFUL, NOT AN OMISSION.
	   `./ctx_access.py 0x5b4 --optic` (and 0x5b6/0x548/0x54a) enumerates EVERY accessor
	   in the oracle, and the picture is the same for all four:
	     optic_ctrl_reset                  zeroes it
	     optic_calc_mpd_current_variation  WRITES it   <-- and this function is ORACLE-DEAD
	     optic_calc_mpd_tx_power           reads it
	     cal_mpd_level_get                 reads it
	   `optic_calc_mpd_current_variation` has **ZERO relocations naming it anywhere in
	   mod_optic** (verified twice; positive control optic_calc_mpd_tx_power returns 1), so
	   it is verdicted ORACLE-DEAD in port_scoping/coverage_ledger_optic.txt.
	   ⇒ In the ORACLE ITSELF these four values are zeroed at reset and never updated. The
	     vendor left the READERS wired and the WRITER unreachable.
	   ⇒ So `cal_mpd_level_get` reports mpd_actual=0 / variation=0 on STOCK, and
	     `optic_calc_mpd_tx_power` computes 0 on STOCK. Confirmed on the bench: both the
	     r147 clone and stock report `meas_power_1490_rssi=0`.
	   ⛔ DO NOT "complete" this by inventing a writer, and do not delete the fields as
	     dead: slot 40's 12-byte payload requires them, and reading 0 IS the stock
	     behaviour. Porting optic_calc_mpd_current_variation would make us DIVERGE. */
	/*@* 7.5.1 ctrl+0x5b4/0x5b6 — measured MPD level, `lh` SIGN-EXTENDED on the wire. */
	int16_t mpd_actual_p0;
	int16_t mpd_actual_p1;
	/*@* 7.5.1 ctrl+0x548/0x54a — MPD current variation. Dump format is `%hd` ⇒ SIGNED. */
	int16_t variation_p0;
	int16_t variation_p1;

	/*@* 999y — THE FIVE MPD TRIMMING FLAGS.  7.5.1 ctrl+0x5b8/0x5bc/0x5c0/0x5c8/0x5cc.
	    Wire payload of cal slots 52/53 (`struct optic_mpd_trimming`, 20 bytes).
	    ⚠⚠ NOTE THE HOLE: 0x5c0 -> 0x5c8 skips 0x5c4, which gets no field here (one writer,
	      zero readers, no ioctl exposure — static_audit would flag it and GCC would delete
	      it).  That is why these are five NAMED members and not a uint32_t[5]: an array
	      would be the right size and would place p0_mpdxt_cal one word early.
	    ⛔⛔ ALL FIVE ARE SEEDED `= 1` IN optic_ctrl_reset AND THAT IS MANDATORY, NOT
	      TIDINESS: three of them are read as BOOLEANS in the oracle (`beqz` @0xb534 for
	      0x5b8, @0xae14 for 0x5c8, @0x5728 for 0x5cc), so a 0 default INVERTS three live
	      gates.  uint32_t, not bool — the wire is 4 bytes each and the default is 1, not
	      `true`. */
	uint32_t p0_gain_cal;
	uint32_t p1_gain_cal;
	uint32_t tia_offset_cal;
	uint32_t p1_delta_offset;
	uint32_t p0_mpdxt_cal;

	/** flag for current dualloop control: 0: P0, 1: P1
					       (in these cases toggling)
					       2: P0 & P1 (always both) */
	uint8_t dualloop_control;
	/*@* #FAITHFUL-999zzzzzzzzzzh9 (W359 §4, W365 §1) -- NOMINAL internal temperature, the EWMA accumulator.
	    7.5.1 ctrl+0x570, u16 (`lhu`/`sh` only): optic_mm_temp_int_get seeds it with the raw sample
	    when it reads 0 (@0x9de0) and otherwise blends (old*94 + t*6)/100 (@0x9de8..0x9e24), stores it
	    @0x9e40 and publishes it through optic_fusecorrect_temp into temperature_int (0x574).  Zeroed by
	    optic_mm_init (@0x9570) and optic_ctrl_reset (@0x1edc) -- ZERO IS THE RE-SEED SENTINEL.
	    It was a function-static (t_nom_average) that neither reset could reach, the W40 D3 defect
	    temperature_ext_nom (0x572) had.
	    ⚠ PLACED LAST ON PURPOSE: it occupies the tail padding after dualloop_control, so
	      sizeof(struct optic_calibrate) and every following optic_control offset (gate 2gj/C4 pins
	      config.*) are unchanged.  Our layout is not offset-faithful here anyway (temperature_int is
	      optic_control+0x55c against the oracle's 0x574), so position carries no oracle meaning. */
	uint16_t temperature_int_nom;
};

/** OPTIC fuse parameters */
struct optic_fuses {
	/** internal fusing structure format */
	uint8_t format;

	/** FBS0.STATUS.FUSE_SPARE0.VCALMM20, 6 bit */
	uint8_t vcal_mm20;
	/** FBS0.STATUS.FUSE_SPARE0.VCALMM100, 6 bit */
	uint8_t vcal_mm100;
	/** FBS0.STATUS.FUSE_SPARE0.VCALMM400, 6 bit */
	uint8_t vcal_mm400;
	/** FBS0.STATUS.FUSE_SPARE0.RCALMM, 8 bit */
	uint8_t rcal_mm;
	/** FBS0.STATUS.ANALOG.TEMPMM, 6 bit */
	uint8_t temp_mm;
	/** FBS0.STATUS.ANALOG.TBGP, 3 bit */
	uint8_t tbgp;
	/** FBS0.STATUS.ANALOG.VBGP, 3 bit */
	uint8_t vbgp;
	/** FBS0.STATUS.ANALOG.IREFBGP, 4 bit */
	uint8_t irefbgp;
	/** FBS0.STATUS.ANALOG.GAINDRIVEDAC, 4 bit */
	uint8_t gain_dac_drive;
	/** FBS0.STATUS.ANALOG.GAINBIASDAC, 4 bit */
	uint8_t gain_dac_bias;
	/** FBS0.STATUS.FUSE1.OFFSETDDRDCDC, 4 bit */
	uint8_t offset_dcdc_ddr;
	/** FBS0.STATUS.FUSE1.GAINDDRDCDC, 6 bit */
	uint8_t gain_dcdc_ddr;
	/** FBS0.STATUS.FUSE1.OFFSET1V0DCDC, 5 bit */
	int8_t offset_dcdc_core;
	/** FBS0.STATUS.FUSE1.GAIN1V0DCDC, 6 bit */
	uint8_t gain_dcdc_core;
	/** FBS0.STATUS.FUSE1.OFFSETAPDDCDC, 5 bit */
	int8_t offset_dcdc_apd;
	/** FBS0.STATUS.FUSE1.GAINAPDDCDC, 6 bit */
	uint8_t gain_dcdc_apd;
};

/** range config parameters */
struct optic_config_range {
	/** Minimum temperature covered by the temperature tables, in K */
	uint16_t tabletemp_extcorr_min;
	/** Maximum temperature covered by the temperature tables, in K */
	uint16_t tabletemp_extcorr_max;
	/** Minimum temperature covered by the temperature translation table,
	    in K */
	uint16_t tabletemp_extnom_min;
	/** Maximum temperature covered by the temperature translation table,
	    in K */
	uint16_t tabletemp_extnom_max;
	/** Minimum corrected internal temperature, in K */
	uint16_t tabletemp_intcorr_min;
	/** Maximum corrected internal temperature, in K */
	uint16_t tabletemp_intcorr_max;
	/** Minimum nominal internal temperature, in K */
	uint16_t tabletemp_intnom_min;
	/** Maximum nominal internal temperature, in K */
	uint16_t tabletemp_intnom_max;

	/** Maximum Ibias, <<OPTIC_FLOAT2INTSHIFT_CURRENT */
	uint16_t ibias_max;
	/** Maximum Imod, <<OPTIC_FLOAT2INTSHIFT_CURRENT */
	uint16_t imod_max;
	/*@* Maximum average current, <<OPTIC_FLOAT2INTSHIFT_CURRENT.
	    #FAITHFUL-800: 7.5.1 wire field at payload 0x14, between imod_max and
	    ibiasimod_max. Mirrored here in wire order so the two stay easy to compare. */
	uint16_t iavg_max;
	/** Maximum Ibias+Imod, <<OPTIC_FLOAT2INTSHIFT_CURRENT */
	uint16_t ibiasimod_max;
	/** Bias/Modulation integration coefficient maximum value */
	uint8_t intcoeff_max[2];
	/*@* Minimum reportable optical power. #FAITHFUL-800: 7.5.1 wire field, payload 0x26. */
	uint16_t power_report_min;

	/** Minimum VAPD voltage, <<OPTIC_FLOAT2INTSHIFT_VOLTAGE */
	uint16_t vapd_min;
	/** Maximum VAPD voltage, <<OPTIC_FLOAT2INTSHIFT_VOLTAGE */
	uint16_t vapd_max;
	/** Minimum duty cycle saturation */
	uint8_t sat_min;
	/** Maximum duty cycle saturation */
	uint8_t sat_max;
	/** Minimum Vcore voltage, <<OPTIC_FLOAT2INTSHIFT_VOLTAGE */
	uint16_t vcore_min;
	/** Maximum Vcore voltage, <<OPTIC_FLOAT2INTSHIFT_VOLTAGE */
	uint16_t vcore_max;
	/** Minimum Vcore voltage, <<OPTIC_FLOAT2INTSHIFT_VOLTAGE */
	uint16_t vddr_min;
	/** Maximum Vcore voltage, <<OPTIC_FLOAT2INTSHIFT_VOLTAGE */
	uint16_t vddr_max;
};

/** fcsi config parameters */
struct optic_config_fcsi {
	/** init value for FCSI register GVS */
	uint16_t gvs;
	/** power level dependent DDC0, DDC1, BDC0, BDC1 settings */
	uint8_t dd_loadn[OPTIC_POWERLEVEL_MAX];
	uint8_t dd_bias_en[OPTIC_POWERLEVEL_MAX];
	uint8_t dd_loadp[OPTIC_POWERLEVEL_MAX];
	uint8_t dd_cm_load[OPTIC_POWERLEVEL_MAX];
	uint8_t bd_loadn[OPTIC_POWERLEVEL_MAX];
	uint8_t bd_bias_en[OPTIC_POWERLEVEL_MAX];
	uint8_t bd_loadp[OPTIC_POWERLEVEL_MAX];
	uint8_t bd_cm_load[OPTIC_POWERLEVEL_MAX];
};

/** dcdc apd config parameters */
struct optic_config_dcdc_apd {
	/*@* DC/DC APD enabled, NORMALISED to exactly 0 or 1 (oracle ctrl+0x644).
	    Read by optic_mm_calculate's `enable == 1` gate; measured on the spare's own
	    stock firmware as 1 (`optic dcdcacg` -> enable=1, r_diff="10000 294000",
	    v_ext=1689), so the gate does not disable the block on this unit. */
	uint32_t enable;
	/** external attenuation <<OPTIC_FLOAT2INTSHIFT_EXTATT */
	uint16_t ext_att;
	/** voltage divider, ext_att = (r_diff[1] + r_diff[0]) / r_diff[0] */
	uint32_t r_diff[2];
	/** external supply voltage */
	uint32_t v_ext;
};

/** dcdc core, DDR config parameters */
struct optic_config_dcdc {
	/** v_min = Rmin * Imin [V] <<OPTIC_FLOAT2INTSHIFT_VOLTAGE */
	uint16_t v_min;
	/** v_max = Rmax * Imax [V] <<OPTIC_FLOAT2INTSHIFT_VOLTAGE */
	uint16_t v_max;
	/** input voltage tolerance [%] */
	uint8_t v_tolerance_input;
	/** target voltage tolerance [%] */
	uint8_t v_tolerance_target;
	/** PMOS transistor switch-on delay after NMOS transistor switch-off. */
	uint32_t pmos_on_delay;
	/** NMOS transistor switch-on delay after PMOS transistor switch-off. */
	uint32_t nmos_on_delay;
};

/** measurement config parameters */
struct optic_config_measurement {
	/** tscal_ref << OPTIC_FLOAT2INTSHIFT_TSCALREF */
	uint16_t tscal_ref;
	/** pnR << OPTIC_FLOAT2INTSHIFT_RESISTOR_FINE */
	uint16_t pn_r;
	/** iref definition for external measurements */
	enum optic_iref pn_iref;
	/** RSSI 1490 measurement method */
	enum optic_rssi_1490_mode rssi_1490_mode;
	/** correction factor, << OPTIC_FLOAT2INTSHIFT_CORRFACTOR */
	uint16_t rssi_1490_dark_corr;
	/** RSSI 1490 shunt resistor, << 0 */
	uint16_t rssi_1490_shunt_res;
	/** RSSI 1550 Vref (1/2/3) = 0.5V 1.0V 1.5V */
	enum optic_vref rssi_1550_vref;
	/** RF 1550 Vref (1/2/3) = 0.5V 1.0V 1.5V */
	enum optic_vref rf_1550_vref;
	/** RSSI 1490 scal ref, << OPTIC_FLOAT2INTSHIFT_PSCALREF */
	uint16_t rssi_1490_scal_ref;
	/** RSSI 1550 scal ref, << OPTIC_FLOAT2INTSHIFT_PSCALREF */
	uint16_t rssi_1550_scal_ref;
	/** RF 1550 scal ref, << OPTIC_FLOAT2INTSHIFT_PSCALREF */
	uint16_t rf_1550_scal_ref;
	/*@* RF 1490 parabolic ref, << OPTIC_FLOAT2INTSHIFT_PSCALREF.
	   ⚠ SIGNED on the 7.5.1 wire (patch 830) -- a negative reference used to read ~65000. */
	int16_t rssi_1490_parabolic_ref;
	/** measured RSSI 1490 dark current curing calibration */
	uint16_t meas_dark_current_1490_rssi;
	/*@* RSSI_autolevel switch for automatic power leveling.
	   🔴 uint32_t, NOT bool: it is 32 bits on the wire and a 1-byte read of a big-endian u32
	   takes the HIGH byte, so this read FALSE unconditionally before patch 830. The three
	   `== true` comparisons against it (drv_optic_bosa.c, drv_optic_common.c) are unchanged
	   and still correct -- C compares the promoted value, and stock sends 0 or 1. */
	uint32_t RSSI_autolevel;
	/** RSSI1490 low threshold for automatic power leveling */
	uint32_t RSSI_1490threshold_low;
	/** RSSI1490 high threshold for automatic power leveling */
	uint32_t RSSI_1490threshold_high;
	/*@* Temperature source select (7.5.1 wire, patch 830).
	   ⭐ These three arrive from stock's `optic config_apply` and our struct simply had
	   nowhere to put them, so they were dropped. They are the TEMPERATURE-SENSOR
	   references, i.e. exactly the inputs the measurement loop needs -- which makes them
	   relevant to the temperature half of #106/#182 rather than to RSSI. No consumer in our
	   tree yet: STORED and REPORTED so `optic mmcg` matches stock and so whoever ports the
	   temperature-source selection finds the configuration already in the context. */
	uint32_t t_src;
	/*@* VDD scaling reference for the temperature sensor (7.5.1 wire, patch 830). */
	uint16_t vdd_scal;
	/*@* V(0K) reference temperature for the temperature sensor (7.5.1 wire, patch 830). */
	uint16_t v0k_tref;
};

/** monitor config parameters */
struct optic_config_monitor {
	/** TIA gain selector */
	uint8_t tia_gain_selector[OPTIC_GAINBANK_MAX];
	/** calibration selector (100uA/1mA) */
	enum optic_cal_current cal_current[OPTIC_GAINBANK_MAX];
	/** Data quality flag tia_gain_selector */
	/*@ #FAITHFUL-FIX(quality field type): these three were declared
	   `enum optic_tableval_quality` (9 values, UNKNOWN..MEAS) but ONLY EVER hold
	   `enum optic_quality` values (2: CONFIG=0, CALIBRATION=1) and are only ever read back
	   into an `enum optic_quality`. Every reference was enumerated: 3 writes
	   (cal.c OPTIC_QUALITY_CALIBRATION, mpd.c OPTIC_QUALITY_CONFIG x2 ...) and reads into
	   param_out->quality. Nothing interprets them as a TABLE quality, so 0/1 meant
	   "UNKNOWN"/"INITIAL" in the declared domain — a type mislabelling, not a value bug.
	   ⚠ SIZE IS UNCHANGED (both enums are int; measured 16 B between the first two arrays =
	   4 banks x 4 B), so no offset in optic_control moves. Asserted with struct_offset.py. */
	enum optic_quality tia_gain_selector_quality[OPTIC_GAINBANK_MAX];
	/** Data quality flag cal_current */
	enum optic_quality cal_current_quality[OPTIC_GAINBANK_MAX];

	/** scale factor for translation between Imod and Dmod per transmit
	    power level, ~1	<<OPTIC_FLOAT2INTSHIFT_CORRFACTOR */
	uint16_t scalefactor_mod[3];

	/*@ #FAITHFUL-PORT(473 int16 cells) — 999zzzzzzzzzzl8, W603/W604/W606/W607: 7.5.1 keeps these
	   four arrays as int16 (0x6be/0x6c4/0x6ca/0x6d0 + 2pl): every writer is `sh` (mpd_cfg_set
	   @0xc8c8.., cal_mpd_ref_codeword_set @0x11b0c..) and every reader `lh`. Ours were int32 and
	   kept an out-of-int16 wire value whole. The WIRE structs stay int32 (optic_mpd_config,
	   optic_refcw) — only this control-block storage narrows. */
	/** DcalrefP0 at Tref */
	int16_t dcal_ref_p0[OPTIC_POWERLEVEL_MAX];
	/** DcalrefP1 at Tref */
	int16_t dcal_ref_p1[OPTIC_POWERLEVEL_MAX];
	/** DrefP0 */
	int16_t dref_p0[OPTIC_POWERLEVEL_MAX];
	/** DrefP1 */
	int16_t dref_p1[OPTIC_POWERLEVEL_MAX];
	/** Data quality flag dref settings */
	enum optic_quality dref_quality[OPTIC_POWERLEVEL_MAX];

	/** MPD crosstalk compensation per transmit power level (7.5.1 wire field,
	    goi_config MPDxt_PL0..2) */
	int16_t mpd_xt[OPTIC_POWERLEVEL_MAX];
	/** Imod reference per transmit power level (7.5.1 wire field,
	    goi_config Imodref_PL0..2) */
	int16_t imodref[OPTIC_POWERLEVEL_MAX];

	/** 7.5.1 backwards-compatibility flags, sent by ocal according to the OCAL
	    version that produced the calibration. A current (7.5.1) calibration
	    leaves all four OFF; a stock unit reports 0 0 0 0. */
	enum optic_activation old_cal_dualloop_reg;
	enum optic_activation old_cal_offset_subst;
	enum optic_activation old_gain_correction;
	enum optic_activation old_cal_fcsi_bfd_reg;

	/*@* coarse/fine ratio for P0/P1 << OPTIC_FLOAT2INTSHIFT_COARSEFINERATIO.
	    ⚠ 7.5.1 dropped this from the wire and MEASURES it instead. Stays 0 until the
	    calibration path fills it in.
	    🔴 THE OLD TEXT HERE CITED "oracle ctrl+0x77c" AND THAT WAS WRONG -- corrected
	      by patch 997. ctrl+0x77c is the calibration DEBUG-MODE ENABLE FLAG (a uint32_t
	      boolean on our side; see config.debug_mode), not a ratio: optic_ctrl_reset
	      stores $zero there @0x1ea0, optic_debug_switch writes it @0xfad4 and clears it
	      @0xfbb4, and 40+ sites read it with `lw` -- every use in optic_init_mpdcf is a
	      plain `beqz` boolean test. Enumerate them with `./ctx_access.py 0x77c --optic`.
	      The MEASURED coarse/fine ratios live at ctrl+0x514/0x51a/0x520 as three
	      uint16_t[3] arrays, and the _mpd one is optic_control::coarse_fine_ratio_mpd.
	    ⚠ It was also a WIDTH error (uint16_t against a field the oracle reads with `lw`
	      at every site) -- the #186 shape, which is why both halves are named here. */
	uint16_t ratio_coarse_fine;
	/** power-save mode */
	enum optic_activation powersave;

	/** number of CID bits for P0 detection.
	    ⚠ Not on the 7.5.1 wire any more -- seeded from the oracle's DUAL_LOOP
	    register constants (MIN_BITS == 8) in mpd_cfg_set. */
	uint8_t cid_size_p0;
	/** number of CID bits for P1 detection */
	uint8_t cid_size_p1;
	/** select, if any (false) or all (true) bits of p0 CID mask
	    have to be set */
	bool cid_match_all_p0;
	/** select, if any (false) or all (true) bits of p1 CID mask
	    have to be set */
	bool cid_match_all_p1;
	/** CID mask for P0 detection */
	uint16_t cid_mask_p0;
	/** CID mask for P1 detection */
	uint16_t cid_mask_p1;

	/*@* flexible mod/bias maximum definition [mA].  #FAITHFUL-999zzzzzzzzzzi1 (W380 C6b): NO writer and NO
	    reader any more -- the oracle stores 78/95 nowhere and every consumer passes
	    OPTIC_CALC_BIASMAX/MODMAX.  Kept only so that no following member moves. */
	uint8_t mod_max;
	uint8_t bias_max;
	/** Modulation overcurrent threshold */
	uint16_t oc_imod_thr;
	/** Bias overcurrent threshold */
	uint16_t oc_ibias_thr;
	/** Bias and Imod sum overcurrent threshold */
	uint16_t oc_ibias_imod_thr;
	/*@ #FAITHFUL-PORT(473 rogue flag width) — 999zzzzzzzzzzl1, W543 §1.4: both flags are the 32-bit WIRE
	   WORD, as 7.5.1's ctrl+0x6f0/+0x6f4 are (14 accesses, every one `lw`/`sw`). mpd_cfg_set stores the
	   interburst word unchanged (@0xc93c) and forces intraburst to 0 (@0xc938); mpd_cfg_get returns
	   both unchanged; the five readers test != 0 and hand the raw word to optic_ll_mpd_rogue_int_set,
	   which arms only on == 1 — so a value >= 2 DISARMS, as on stock. They were `bool` here, which
	   normalised 2..N to 1: armed where stock disarms, and `mpdcg` echoed 1. Appending 4 bytes at the
	   end of optic_config_monitor moves the members after it in optic_control; nothing reads them by
	   a fixed offset.
	   Select rogue interburst alarms.
	   - false: disable interburst alarms
  	   - true: enable interburst alarms */
	uint32_t rogue_interburst;
	/* Select rogue intraburst alarms.
	   - false: disable intraburst alarms
  	   - true: enable intraburst alarms */
	uint32_t rogue_intraburst;
};

/** calibration / debug mode specific parameters */
struct optic_config_debug {
	/** TIA gain selector */
	uint8_t tia_gain_selector;
	/** calibration selector (100uA/1mA) */
	uint8_t cal_current;
	/*@* 999y — Imod scale-factor debug override.  7.5.1 ctrl+0x716.
	    Written by cal_dbg_scalefactor_set (slot 58), read by cal_dbg_scalefactor_get (59).
	    ⚠ NO optic_ctrl_reset seed, and that is faithful: the oracle has no store to 0x716
	      in its reset, so the .bss zero IS the default.  Do not "helpfully" seed it to
	      2048 — that would make debug mode start from a different scale than stock. */
	uint16_t scalefactor_mod;

	/*@ #FAITHFUL-PORT(473 int16 cells) — 999zzzzzzzzzzl8: the debug twins are int16 in 7.5.1
	   (0x718/0x71a/0x71c/0x71e, `sh` in cal_mpd_dbg_ref_codeword_set and optic_debug_switch, `lh` in
	   every reader). */
	/** DcalrefP0 at Tref */
	int16_t dcal_ref_p0;
	/** DcalrefP1 at Tref */
	int16_t dcal_ref_p1;
	/** DrefP0 */
	int16_t dref_p0;
	/** DrefP1 */
	int16_t dref_p1;
	/*@* 999y — MPD crosstalk debug override.  7.5.1 ctrl+0x720, and it is the LAST cell of
	    the oracle's debug block, which is why it goes last here.
	    Written by cal_dbg_mpdxt_set (slot 66), read by cal_dbg_mpdxt_get (67).
	    ⚠ SIGNED (both oracle readers use `lh`).  ⚠ No reset seed — .bss 0 is faithful. */
	int16_t mpd_xt;
};

/** OMU config parameters */
struct optic_config_omu {
	/*@* #FAITHFUL-999zzzzzzzzzze8 (W261, task #351(b)).  BOTH `bool' MEMBERS OF THIS STRUCT
	    ARE `uint32_t' IN 7.5.1, AND THE WIDENING MAKES THE WHOLE STRUCT ORACLE-SHAPED.
	    Measured on port_scoping/oracle_751/ko/mod_optic.ko, every access to the two words
	    (grep over the FULL disassembly for the displacement: 9 hits on 0x724, 3 on 0x72c,
	    ALL of them `lw'/`sw', ZERO `lbu'/`sb'):
	      ctrl+0x724 u32 signal_detect_avail        omu_cfg_set  @0xe810 `sw'
	                                                omu_cfg_get  @0xe8a0 `lw'
	                                                optic_omu_init @0xea50 `lw' / @0xea88 `sw $zero'
	                                                optic_context_init @0x2608 `sw' (seed)
	      ctrl+0x728 u8  signal_detect_port         @0xe818 `sb' / @0xea5c `lbu'
	      ctrl+0x729 u8  signal_detect_irq          @0xea64 `addiu $6,$16,0x729' (out-param)
	      ctrl+0x72a u8  threshold_lol_set          @0xe83c `sb'
	      ctrl+0x72b u8  threshold_lol_clear        @0xe848 `sb'
	      ctrl+0x72c u32 laser_enable_single_ended  @0xe858 `sw' / @0xe8c8 `lw'
	                                                optic_omu_init @0xe984 `lw' (the arg to
	                                                optic_ll_pll_laser_set, in its delay slot)
	    4+1+1+1+1+4 = 12 bytes, 0x724..0x72f, no padding — and with these two members widened
	    OUR member offsets become 0/4/5/6/7/8, i.e. the oracle's layout member for member.
	    Before this patch ours was SIX bytes and every member after the first was misplaced
	    relative to 7.5.1.
	    ⚠ THE WIRE STRUCT WAS ALREADY RIGHT and is NOT touched: `struct optic_omu_config'
	    (include/drv_optic_omu_interface.h) is `u32,u8,u8,u8,u32' __PACKED__ = 11 bytes, which
	    is exactly what the oracle's omu_cfg_set reads — `lwl/lwr 0x0/0x3', `lbu 0x4', `lbu
	    0x5', `lbu 0x6', `lwl/lwr 0x7/0xa'.  So _IOC_SIZE does not move and gates 6p/6z/6y
	    stay put; the divergence was only in the CONTROL-block shadow.
	    ⚠ AND IT WAS NOT ONLY A LAYOUT FACT: with a 1-byte `bool' shadow, omu_cfg_set(avail=2)
	    followed by omu_cfg_get returned 1, where 7.5.1 returns the 2 it stored. The oracle
	    normalises at the CONSUMER (`sltu $4,$zero,$4' inside optic_ll_pll_laser_set @0x14f60,
	    `beqz' at every signal_detect_avail test), never at the store. */
	/** Indicate if the "signal detect" status signal is available. */
	uint32_t signal_detect_avail;
	/** GPIO port used as "signal detect" input
	\todo Define the GPIO numbering scheme.*/
	uint8_t signal_detect_port;
	/** GPIO interrupt number */
	uint8_t signal_detect_irq;
	/** loss of lock threshold "set" in % */
	uint8_t threshold_lol_set;
	/** loss of lock threshold "clear" in % */
	uint8_t threshold_lol_clear;
	/*@* Laser enable signal mode selection. The control signal can be
	single-ended (CMOS) or differential (PECL).
	- true: single-ended laser enable signal
	- false: differential laser enable signal
	#FAITHFUL-999zzzzzzzzzze8: oracle ctrl+0x72c, a 32-bit word — see the banner above. */
	uint32_t laser_enable_single_ended;
};

/** BOSA config parameters */
struct optic_config_bosa {
	/** configured BOSA loop mode */
	enum optic_bosa_loop_mode loop_mode;
	/*@* CDR dead zone elimination mode (0 = off, non-zero = on).
	    999zzzzzzzzzzl96, W605 §0xec1c: 7.5.1 keeps the RAW wire word (ctrl+0x734, `sw` @0xec58,
	    read back by bosa_rx_cfg_get `lw` @0xed14); ours was a bool, so the getter echoed 1. */
	uint32_t dead_zone_elimination;
	/** Loss of lock alarm threshold 1 (set alarm), in % */
	uint8_t threshold_lol_set;
	/** Loss of lock alarm threshold 2 (clear alarm), in % */
	uint8_t threshold_lol_clear;
	/*@* Loss of signal ASSERT threshold [mW] << OPTIC_FLOAT2INTSHIFT_POWER.
	    ⚠ RENAMED from `threshold_los` by patch 680: 7.5.1 has a SET/CLEAR pair (oracle
	    ctrl+0x740 / +0x744) where 4.5.0 had one value. The old single-threshold consumer
	    (optic_calc_thresh_current, the HARDWARE comparator path) keeps reading this one --
	    that is the ASSERT threshold, so the mapping is behaviour-preserving whenever a
	    config supplies set == clear, which is what a 4.5.0-shaped config effectively did. */
	uint16_t los_threshold_set;
	/*@* Loss of signal DEASSERT threshold (oracle ctrl+0x744). NEW in the 7.5.1 layout.
	    Read by optic_check_rx_alarm, which IS ported (456 B) and IS reached every
	    measurement tick.  ⚠ This line used to say "not ported yet (#108 item 2), so today
	    this is carried faithfully across the wire and not yet consumed" — stale since the
	    function landed, and a reader acting on it would have re-ported live code.
	    ⭐ The caller differs from the oracle's and that is OUR factoring, not a defect:
	    7.5.1 goes optic_thread_measure -> optic_mm_calculate -> optic_check_rx_alarm, and
	    we have merged optic_mm_calculate's body INTO optic_thread_measure (see the
	    "post-power tail of optic_mm_calculate" blocks in drv_optic_common.c), so ours
	    reads optic_thread_measure -> optic_check_rx_alarm directly. */
	uint16_t los_threshold_clear;
	/*@* Receiver overload threshold [mW] << OPTIC_FLOAT2INTSHIFT_POWER.
	    ⚠ WIDENED 16 -> 32 bits by patch 680 to match the 7.5.1 wire layout. */
	uint32_t rx_overload_threshold;
	/*@* RX power upper alarm threshold (oracle ctrl+0x74c) -> alarm code 10. NEW; consumer
	    (optic_check_rx_alarm) IS ported and IS wired — see los_threshold_clear above. */
	uint32_t power_threshold_high;
	/*@* RX power lower alarm threshold (oracle ctrl+0x750) -> alarm code 11. NEW; same. */
	uint32_t power_threshold_low;

	/** Bias/Modulation integration coefficient (initial value) */
	uint8_t intcoeff_init[2];
	/** threshold for update current bias/modulation in [%] */
	uint8_t updatethreshold[2];
	/** threshold for learning current bias/modulation in [%] */
	uint8_t learnthreshold[2];
	/** threshold for stable current bias/modulation in
	   [% difference from average codeword] */
	uint8_t stablethreshold[2];
	/** threshold for reset bias/modulation in
	   [% difference from initialization codeword] */
	uint8_t resetthreshold[2];
	/** Phase interpolator setting */
	uint32_t pi_control;
	/** low power level at reference [-3dB, -6dB] transmit power [uW] */
	int16_t p0[3];
	/** high power level at reference [-3dB, -6dB] transmit power [uW] */
	int16_t p1[3];
	/*@* optical transmit power at laser threshold [uW].
	    ⚠ #FAITHFUL-760 LEFT THE WIRE: 7.5.1 has no `pth` anywhere -- the string does
	    not occur in ANY of the oracle's usage[] blocks, and bosa_tx_cfg_set's 34-byte
	    payload ends with the two current thresholds instead. The field is KEPT because
	    optic_calc_ith_se still reads it (drv_optic_calc.c:884, :1020), but nothing
	    writes it any more, so it stays 0.
	    That is NOT a regression: our 32-byte ioctl id (0x8020cf02) never matched the
	    0x8022cf02 stock userland sends, so bosa_tx_cfg_set has never once run from
	    stock and pth was already 0 -- see DRIVER_DEBT_LEDGER.md.
	    Where 7.5.1 sources the laser-threshold power is UNRESOLVED, filed under #108.
	    It cannot affect the measure loop: it is a CALIBRATION-time input, and the
	    oracle's own optic_calc_ith_se @0x52c4 has ZERO direct callers (no R_MIPS_26
	    targets it), while the runtime path reads the precomputed temperature-correction
	    table through optic_bosa_ith_se_get. */
	int16_t pth;
	/*@* TX current alarm thresholds (oracle ctrl+0x754 / +0x758), NEW on the 7.5.1
	    wire. Consumed by optic_check_tx_alarm -> alarm codes 8 and 9. */
	uint16_t current_threshold_high;
	uint16_t current_threshold_low;
};

/*@* OPTIC config parameters

   ⚠ INTERNAL names are 4.5.0's and are DELIBERATELY not renamed to the 7.5.1 wire names
   (patch 820 changed only the wire struct, to keep the blast radius at the ABI edge).
   The mapping, from `goi_cfg_set`:
     temperature_check_time    <- temp_monitor_interval        (ms)
     temperature_thres_mpdcorr <- temp_monitor_thres_mpd_corr
     update_laser_age          <- laser_age_store_cycle        (s)
     delay_tx_enable           <- tx_enable_delay
     rx/bias/mod_polarity_regular <- polarity_rx/bias/mod
     temp_alarm_*              <- temp_alarm_*                 (same names)
   ⭐ delay_tx_disable / size_tx_fifo have NO writer and NO reader: 7.5.1 has neither (goi_cfg_set
   @0x70cc stores no such field; optic_tx_init passes constants, 999zzzzzzzzzzl3), and the 4.5.0
   chip-version branch that wrote them went with 999zzzzzzzzzzl997. They stay only so the
   optic_control layout does not shift. temp_ref is internal-only AND has no 7.5.1
   writer, so it stays 0 by construction — see the wire struct's comment. */
struct optic_config {
	/*@* time interval to check for a temperature change in ms.
	   🔴 THE WIRE IS 32 BITS, THE STORAGE IS 16 (999zzzzzzzzzzg5, task #378, W308 §1).
	   These are two different fields and this comment used to conflate them, which is why
	   the member sat four bytes wide for three months. The 7.5.1 WIRE field
	   (`optic_goi_config.temp_monitor_interval`, payload 0x00) IS `uint32_t` and MUST STAY
	   `uint32_t` — that is what patch 820 fixed and nothing here touches it. The oracle's
	   STORAGE is half that width and it truncates on the way in:
	     goi_cfg_set @.text+0x70e0/0x70ec `lwl/lwr $2,0x0/0x3($5)` reads the full 32-bit wire
	                 @0x70f0            `sh   $2,0x5d0($4)`      ← 16-BIT STORE
	     goi_cfg_get @0x7224            `lhu  $3,0x5d0($17)`     ← 16-bit load, widened back
	   ⚠ THE BIG-ENDIAN HAZARD THIS COMMENT WARNED ABOUT DOES NOT APPLY TO A NARROW MEMBER.
	   Patch 820's defect was a u16 field OVERLAID ON the wire buffer: reading offset 0x00 of
	   a big-endian u32 1000 takes the HIGH half = 0. Here the copy is a C SCALAR ASSIGNMENT
	   (`config->temperature_check_time = param->temp_monitor_interval;`), and a C narrowing
	   conversion keeps the LOW bits on every endianness — which is exactly what `sh` does.
	   1000 still arrives as 1000; only ≥ 65536 truncates, and truncating is stock's behaviour.
	   ⭐ OBSERVABLE: `optic goics 70000 …` then `optic goicg` reports 4464 on 7.5.1
	   (70000 & 0xffff) and reported 70000 here. It is not only a reporting difference —
	   optic_thread_measure's limiter divides by this field (oracle @0x470-0x47c:
	   `lhu $3,0x5d0($16)` / `addiu $4,$zero,0x2710` / `div $zero,$4,$3`), so 70000 gave
	   divisor 0 on ours where stock gets 10000/4464. */
	uint16_t temperature_check_time;
	/*@* threshold to force MPD offset cancelation and gain correction.
	   🔴 ONE BYTE (999zzzzzzzzzzg5, #378): goi_cfg_set @0x70fc `sb $2,0x5d2($4)`,
	   goi_cfg_get @0x7234 `lbu $3,0x5d2($17)`, and BOTH servo workers load it as a byte and
	   shift it left 4 — bosa_dualloop_ctrl @0xff48 and bosa_singleloop_ctrl @0x10250, each
	   `lbu $4,0x5d2($16)` then `sll $4,$4,0x4`. A value ≥ 256 therefore selects a DIFFERENT
	   drift threshold on ours than on stock, which changes when optic_mpd_ota_calibration
	   runs. The two use sites used to carry a compensating `& 0xFF`; they no longer need one
	   and it has been removed with this change. */
	uint8_t temperature_thres_mpdcorr;

	/*@* laser age update cycle [seconds].
	   🔴 TWO BYTES (999zzzzzzzzzzg5, #378): goi_cfg_set @0x7108 `sh $2,0x5d4($4)`,
	   goi_cfg_get @0x7240 `lhu $3,0x5d4($17)`, and it is a DIVISOR in
	   optic_thread_measure @0x4b4-0x4c8 (`lhu $2,0x5d4($16)` feeding two `divu`s of
	   calibrate.timestamp), so the truncated value is what decides when the laser-age
	   FIFO event is posted. Every reader in the module is `lhu`; nothing anywhere sees
	   more than 16 bits, on either machine. */
	uint16_t update_laser_age;

	/*@* time interval to check the transmit power level in ms.
	   🔴 THE WIRE IS 32 BITS, THE STORAGE IS 16 (999zzzzzzzzzzg6, task #380, W309 §1).
	   Same class as the three members at the top of this struct: the 7.5.1 WIRE field
	   (`optic_goi_config.tx_level_check_interval`, payload 0x26) IS `uint32_t` and STAYS
	   `uint32_t`; only the STORAGE narrows, and the oracle truncates on the way in:
	     goi_cfg_set @.text+0x71a4/0x71a8 `lwl/lwr $3,0x26/0x29($5)` reads the full 32-bit wire
	                 @0x71ac            `sh   $3,0x5f8($4)`      ← 16-BIT STORE
	     goi_cfg_get @0x72cc            `lhu  $3,0x5f8($17)`     ← 16-bit load, widened back
	   and the module's ONLY other reader is narrow too: optic_thread_measure @0x404
	   `lhu $4,0x5f8($16)` → optic_div_round_i32(field, ctrl+0x8f8, &err) → `andi $2,$2,0xffff`
	   @0x418 → `sh` to .bss+0x93a. Census method in W309 §1.3: THREE hits on displacement
	   0x5f8 module-wide, and no `lw`/`sw`/`addiu` at it anywhere ⇒ nothing on 7.5.1 ever
	   sees more than 16 bits of this field.
	   ⚠ The narrowing is a C SCALAR ASSIGNMENT, which keeps the LOW bits on every endianness
	   — exactly what `sh` does. It is NOT patch 820's overlay hazard; that argument is spelled
	   out in full at temperature_check_time above and applies here unchanged.
	   ⭐ OBSERVABLE: `optic goics … 70000 …` then `optic goicg` reports 4464 on 7.5.1
	   (70000 & 0xffff) and reported 70000 here. Reporting-only on OUR side TODAY (our only readers are
	   consumer beyond goi_cfg_set/goi_cfg_get and the CLI) and behavioural the moment the
	   tx-level check is ported — the same argument as rogue_onu_threshold_p0/p1 above, and the
	   reason to fix it now rather than let that port inherit a wrong divisor. */
	uint16_t tx_level_check_interval;
	/*@* rogue-ONU detection thresholds, power levels 0/1 [dBm, signed].
	   🔴 #187, patch 890 -- ONE SIGNED BYTE EACH, NOT int32_t. The oracle keeps these at
	   optic_control+0x5fa / +0x5fb and moves them with BYTE instructions in BOTH directions:
	     goi_cfg_set @0x71b8  `sb $3, 0x5fa($4)`   <- TRUNCATES the 32-bit wire field at 0x2a
	     goi_cfg_get @0x72d8  `lb $3, 0x5fa($17)`  <- **signed** load, sign-extends it back
	   `lb` and not `lbu` is the finding. The same function uses `lbu` at 0x5dc/0x5dd two
	   fields earlier, so the signed spelling here is deliberate, not codegen noise.
	   ⭐ This is why `optic goicg` reported 1000 where stock reports -24, and the arithmetic
	   closes with nothing left over: 1000 = 0x3E8, low byte 0xE8, and 0xE8 read as a SIGNED
	   byte is exactly -24. BOTH machines receive the same wire value 1000 from the same
	   byte-identical stock userland -- the oracle narrows it to a byte and widens it back
	   signed, we kept all 32 bits. -24 dBm is also the physically sensible threshold, which
	   is the tell that the byte is the intended storage and 1000 the raw encoding.
	   ⚠ int8_t, NOT char: char's signedness is implementation-defined and the signedness is
	   the entire point here. With int8_t plain assignment reproduces both instructions for
	   free -- truncating on store like `sb`, sign-extending on load like `lb`.
	   ⚠ The WIRE struct stays int32_t at 0x2a/0x2e and was already correct
	   (`./wire_layout_check.py --verb goi_cfg_get` = OK, 15 fields, 50B, packed; and
	   0x2e+4 = 0x32 = the getter's own memset length @0x7218). Only INTERNAL storage changes.
	   ⚠ `./ctx_access.py 0x5fa --optic` and `0x5fb --optic` each find EXACTLY the two
	   accessors above in the oracle and nothing else -- no internal seed, no consumer. So this
	   is reporting-only TODAY and becomes behavioural the moment rogue-ONU detection is
	   ported; fixing it now means that port inherits a correct threshold, not one 40x too
	   large. */
	int8_t rogue_onu_threshold_p0;
	int8_t rogue_onu_threshold_p1;

	/** TX FiFo configuration: enable delay */
	int16_t delay_tx_enable;
	/** TX FiFo configuration: disable delay */
	uint16_t delay_tx_disable;
	/** TX FiFo configuration: buffer size */
	uint16_t size_tx_fifo;

	/** start Temp = Tref [K] */
	uint16_t temp_ref;

	/*@* Pin polarity for the receive path (BO_RXDP/BO_RXDN), the transmit bias path
	    (BO_BIAS/BO_CBIAS) and the transmit modulation path (BO_MOD/BO_CMOD).
	- non-zero: use the polarity as described in the hardware pin description.
	- zero:     exchange the functionality of the two pins.

	   🔴 uint32_t, NOT bool (999zzzzzzzzzzg6, task #380, W309 §2) — the OPPOSITE direction
	   from the three narrowings at the top of this struct, and the third instance of the
	   820/830 `RSSI_autolevel` shape that struct_offset.py's own docstring names. 7.5.1 stores
	   the RAW 32-BIT WIRE WORD and normalises NOTHING:
	     goi_cfg_set @0x7134/0x7140/0x714c `sw $3,0x5e4/0x5e8/0x5ec($4)`, each fed by a full
	                 `lwl/lwr` pair off wire 0x12/0x16/0x1a
	     goi_cfg_get @0x7268/0x7274/0x7280 `lw $3,0x5e4/0x5e8/0x5ec($17)` straight back out
	   ⭐ OBSERVABLE: `optic goics … 2 2 2 …` then `optic goicg` reports 2 2 2 on 7.5.1 and
	   reported 1 1 1 here, because `_Bool` normalises every non-zero to 1 AT THE STORE, so the
	   value the caller wrote is unrecoverable. Same unprivileged round-trip as #378.
	   ⚠ EVERY INTERNAL USE STAYS CORRECT ON THE WIDER TYPE — re-read one by one (W309 §2.2),
	   not assumed:
	     · drv_optic_goi.c goi_cfg_set/goi_cfg_get — plain assignment both ways now, which is
	       the oracle's `sw`/`lw`;
	     · drv_optic_omu.c:266/267/277 and drv_optic_bosa.c:1409/1410/1421 hand the member to
	       optic_tx_init/optic_rx_init, whose parameters are `bool`, so the normalisation happens
	       at the call — which is precisely what the oracle's callees do internally with
	       `sltiu $x,$x,0x1` (optic_tx_init @0xe48c/@0xe490, optic_rx_init @0xe634);
	     · drv_optic_bert.c:391/400/402/504 use `!x` or assign into a `bool invert`;
	     · drv_optic_rx.c:56/:71 test `rx_polarity_regular == true` — SAFE ONLY BECAUSE THAT IS
	       THE `bool` PARAMETER AND NOT THIS MEMBER. ⛔ If that parameter is ever widened, the
	       `== true` becomes `== 1` and takes the wrong arm for any other non-zero value; spell
	       it `!= 0` there, as #FAITHFUL-999zzzzzzzzzze8 already does for omu.signal_detect_avail.
	   ⚠ The ONE place the oracle passes the raw word onward un-negated is bert_start's non-OMU
	   arm: `lw $5,0x5ec($16)` @0xe270 sits in the DELAY SLOT of `bne $3,$2` @0xe26c, so on the
	   taken branch $5 keeps the whole word. Its callees test it for non-zero only —
	   optic_ll_tx_path_activate @0x15f6c `beqz $5` @0x15f90/@0x15fbc, optic_ll_tx_path_init
	   @0x15ef4 `movn $2,$8,$5` @0x15f10 and `beqz $6` @0x15f20 — so our `bool invert` delivers
	   the identical bit and no widening is needed there. Checked in the binary, not assumed. */
	uint32_t rx_polarity_regular;
	uint32_t bias_polarity_regular;
	uint32_t mod_polarity_regular;

	/** alarm temperature ranges */
	uint16_t temp_alarm_yellow_set;
	uint16_t temp_alarm_yellow_clear;
	uint16_t temp_alarm_red_set;
	uint16_t temp_alarm_red_clear;

	/** OMU od BOSA mode */
	enum optic_manage_mode mode;

	/** fusing information list */
	struct optic_fuses fuses;
	struct optic_config_range range;
	struct optic_config_fcsi fcsi;
	struct optic_config_dcdc_apd dcdc_apd;
	struct optic_config_dcdc dcdc_core;
	struct optic_config_dcdc dcdc_ddr;
	struct optic_config_measurement measurement;
	struct optic_config_monitor monitor;
	struct optic_config_debug debug;
	struct optic_config_omu omu;
	struct optic_config_bosa bosa;

	/** debug mode (active/inactive) */
	bool debug_mode;
	/** OPTIC_RUNMODE_STANDARD or bits enabled for debug handling */
	uint32_t run_mode;

	/*@* Interrupt Service Callback Routine — #FAITHFUL-PORT(646 write-only removed), TASKS #646: UNUSED. Its setter
	    (optic_isr_register), its reset clear and every reader are gone; the member is KEPT only
	    so optic_control keeps its layout (everything after `config` would move 4 bytes, and the
	    layout-keyed instruments with it). Never written, never read. */
	optic_isr callback_isr;

	/*@* enable Laser Training Sequence — the RAW wire word (999zzzzzzzzzzl97, W602 §0x7eb0: 7.5.1
	    `sw` @0x7ec8 / `lw 0x780` in the getter; ours was a bool, so the getter echoed 1). */
	uint32_t lts_enable;
};

struct optic_interrupts {
	bool signal_overload;
	bool signal_valid;
	bool signal_lost;

	bool rx_lock_lost;

	bool tx_overcurrent;
	bool tx_p0_interburst_alarm;
	bool tx_p1_interburst_alarm;
	bool tx_p0_intraburst_alarm;
	bool tx_p1_intraburst_alarm;
	bool tx_bias_limit;
	bool tx_mod_limit;

	bool temp_alarm_yellow;
	bool temp_alarm_red;

	/*@ patch 690 — oracle ctrl+0x8f4 bits 26/25, exported by bosa_alarm_status_get as
	   rx_threshold_high / rx_threshold_low. Maintained ONLY by optic_check_rx_alarm. */
	bool rx_threshold_high;
	bool rx_threshold_low;

	/*@ patch 770 — oracle ctrl+0x8f4 bits 24/23 -> alarm codes 8 and 9. Maintained ONLY
	   by optic_check_tx_alarm. Bit<->code binding is from optic_alarm_state_reset's
	   12-entry (bit,code) table AND from optic_check_tx_alarm's own ext/ins pairs
	   (`ext $3,$2,0x18,0x1` + `optic_alarm(...,8,..)` @0x138c0-0x138dc;
	   `ext $2,$2,0x17,0x1` + `optic_alarm(...,9,..)` @0x13920-0x13940) — two
	   independent witnesses, which is the standard this project holds bit maps to. */
	bool tx_threshold_high;
	bool tx_threshold_low;
};

struct optic_temperatures {
	uint32_t timestamp;
	uint16_t temp_int;
	uint16_t temp_ext;
};

struct optic_state {
	enum optic_statetype current_state;
	enum optic_statetype buffer[OPTIC_STATE_HISTORY_DEPTH];
	uint8_t index_buffer;

	/* order of initialisation regarding goi_config.sh
	2 - OPTIC_TABLETYPE_PTH,
	3 - OPTIC_TABLETYPE_LASERREF,
	4 - OPTIC_TABLETYPE_VAPD,
	5 - OPTIC_TABLETYPE_MPDRESP,
	6 - OPTIC_TABLETYPE_RSSI1490,
	7 - OPTIC_TABLETYPE_RSSI1550,
	8 - OPTIC_TABLETYPE_RF1550,
	9 - OPTIC_TABLETYPE_TEMPTRANS
	1 - OPTIC_TABLETYPE_IBIASIMOD <- calculated
*/

	bool table_read[OPTIC_TABLETYPE_INTERN_MAX + 1
	                - OPTIC_TABLETYPE_INTERN_MIN];
	/* -> enum optic_configtype for numeric interpretation */
	bool config_read[OPTIC_CONFIGTYPE_MAX];

	struct optic_temperatures temperatures[OPTIC_TEMPERATURE_HISTORY_DEPTH];
	uint8_t index_temperature;

	struct optic_interrupts interrupts;
};

/** FIFO management entity */
struct optic_fifo {
#ifdef __KERNEL__
	/** FIFO lock */
	spinlock_t lock;
#else
	/** FIFO lock */
	IFXOS_mutex_t lock;
#endif
	/** True if FIFO should be used */
	bool enable;
#ifndef OPTIC_LIBRARY
	/** FIFO overhead */
	IFX_VFIFO data;
	/*@* FIFO buffer by itself.
	    #FAITHFUL-PORT(999zzzzzzzzzzg3) 7.5.1 keeps a HEAP POINTER here, not an inline
	    array: `optic_fifo_init' @.text+0x12f8c calls IFXOS_MemAlloc(size + 4) and stores
	    the result with `sw $2,0x24($16)' @0x12f98, and `optic_fifo_delete' @0x13004 frees
	    it with `IFXOS_MemFree(p_fifo->buf)' (`lw $4,0x24($4)' in the jal's delay slot
	    @0x13018).  The oracle's struct is therefore 0x4c bytes with `lost' at +0x28 and
	    `name' at +0x2c; ours was 0x248 with everything after +0x24 displaced by +508.
	    DEVIATIONS B11. */
	uint8_t *buf;
	/** Number of lost elements */
	uint32_t lost;
	/** FIFO name */
	char name[32];
#endif
};

/** instance related data */
/** Saved PMA state for the MPD calibration-mode window.  See the calib_shadow
    member of struct optic_control for the ctrl-offset-to-register mapping and
    for why the member order is neither the save nor the restore order. */
struct optic_calibration_shadow {
	/*@* shadow of PMA+0x1b8 gpon_bfd_slice_pdi_p0_dual_loop  (ctrl+0x55c) */
	uint32_t p0_dual_loop;
	/*@* shadow of PMA+0x1c0 gpon_bfd_slice_pdi_p1_dual_loop  (ctrl+0x560) */
	uint32_t p1_dual_loop;
	/*@* shadow of PMA+0x1bc gpon_bfd_slice_pdi_p0_datapath   (ctrl+0x564) */
	uint32_t p0_datapath;
	/*@* shadow of PMA+0x1a0 loop_regulation_bias             (ctrl+0x568) */
	uint32_t loop_regulation_bias;
	/*@* shadow of PMA+0x1a4 loop_regulation_modulation       (ctrl+0x56c) */
	uint32_t loop_regulation_modulation;
};

struct optic_control {
	/** lock for device list handling */
	IFXOS_mutex_t list_lock;
	/** device list */
	struct optic_device *p_dev_head;
	/*@* run flag for the worker thread */
	bool worker_run;
	/** worker wakeup event */
	IFXOS_event_t event_worker;
#ifndef OPTIC_LIBRARY
	/** worker thread context */
	IFXOS_ThreadCtrl_t thread_ctx_worker;
	/** FIFO to inform applications about status changes messages */
	struct optic_fifo fifo_worker;
	/** run flag for the measurement thread */
	bool measure_run;
	/** measurement thread context */
	IFXOS_ThreadCtrl_t thread_ctx_measure;
	/** measurement wakeup event */
	IFXOS_event_t event_measure;
	/** access control */
	struct optic_access access;
#endif
	/** calibration parameters */
	struct optic_calibrate calibrate;
	/** configuration parameter list */
	struct optic_config config;
	/** temperature table (based on corrected external temperature */
	struct optic_table_temperature_corr *table_temperature_corr;
	/** temperature table (based on uncorrected external temperature */
	struct optic_table_temperature_nom *table_temperature_nom;

	/** state structure */
	struct optic_state state;
	/*@* LOS-pin update callback (oracle ctrl+0x904), registered from mod_onu via
	    optic_register_los_pin_update. Read ONLY by optic_check_rx_alarm, which is why the
	    export looked like a "missing import" until now: its single consumer was unported. */
	void (*los_pin_update)(uint32_t los);
	/*@* Laser-age update callback (oracle ctrl+0x900), registered from mod_onu via
	    optic_register_laser_age_update. ⭐ THE OCTRLG REGISTER BLOCK BELONGS TO mod_onu on
	    7.5.1, so mod_optic does not read the laser-age counter itself — it calls UP into
	    mod_onu. Read by optic_thread_measure's age arm (oracle `lw $2,0x900($16)` @.text+0x49c,
	    `beqz`, `jalr` with a0 = &a 4-byte stack slot at sp+0x18, result consumed by
	    `lw $3,0x18($sp)` @0x4b8).
	    🔴 THE OUT-PARAMETER IS uint32_t, NOT uint8_t. 4.5.0's optic-local LL took a `uint8_t *`
	    and optic_increase_age passed `&sec` on a `uint8_t sec`; handing that same address to
	    this callback would write FOUR bytes into a ONE-byte stack slot. The oracle's own
	    `lw $3,0x18($sp)` read-back is what proves the width. */
	void (*laser_age_update)(uint32_t *seconds);
	/*@* #FAITHFUL-PORT(473 sgmii clk callback) 999zzzzzzzzzzl9994 — 7.5.1 ctrl+0x908, the callback
	    optic_sgmii_clk_set_register (@0x0, EXPORTED) stores (`sw $4,0x908` @0x8, its only writer
	    besides optic_init's memset). optic_thread_measure calls optic_ll_pll_read_dsm only while it
	    is non-NULL (`beqz` @0x558), and that function calls it (`jalr` @0x15214) with a0 = &a 4-byte
	    stack word holding the table's DSM word. No module of the shipped set registers one, on
	    stock or here, so it stays NULL unless an out-of-tree module imports the setter. */
	void (*sgmii_clk_set)(int32_t *word);
	/** measurement interval time */
	/*@ #FAITHFUL-PORT(473 mm interval u16) — 999zzzzzzzzzzl91, W600 §0x23ec / W606: 7.5.1 ctrl+0x8f8
	   is a HALFWORD (writers `sh` @0x24a4 / @0x70c0, readers `lhu` @0x3d4/0x408/0x2428/0x10bdc), so
	   a wire interval >= 65536 is truncated at the store, not rejected. */
	uint16_t mm_interval;
	/*@* 7.5.1 ctrl+0x90c — the MPD comparator read count, written by mpd_param_set (slot 3) and
	    zeroed by optic_mpd_init.  Its HIGH byte has no reader; its LOW byte (0x90d) is
	    calibrate.mpd_settle, which both writers therefore also set (#FAITHFUL-999zzzzzzzzzzi1, W380 C6c1).
	    Placed here rather than in a config sub-struct because the oracle's own offset sits outside
	    every config block. */
	uint16_t mpd_comp_reads;
	/*@* number of internal temperature measurements to allow a 
	    range check only if stable.
	    #FAITHFUL-999zzzzzzzzzzh9 (W359 §6): 7.5.1 ctrl+0x8fc, u32.  optic_mm_temp_int_get counts successful samples up
	    to 10 and skips optic_rangecheck_itemp_nom until then (@0x9e5c..0x9e70), which keeps
	    optic_mm_calculate's over/under-temperature APD-off arm quiet while a re-seeded EWMA settles.
	    Zeroed by optic_mm_init ONLY (@0x9550) -- optic_ctrl_reset does NOT touch it (W359 §2.2
	    absence proof over its full 832-byte span), so do not add it there. */
	uint32_t temp_measure;
	/*@* 7.5.1 ctrl+0x778 — the TX_FAULT GPIO number, or OPTIC_PIN_UNUSED.
	    ⚠ ONE BYTE, and that is the oracle's own narrowing, not ours: the
	      optic_pin_cfg_set wire payload is `{uint32_t tx_disable_pin; uint32_t
	      tx_fault_pin;}` (read with lwl/lwr, so the payload is unaligned/packed) and
	      the handler stores `andi $18,$17,0xff` — `sb` to +0x778, `lbu` back. Every
	      one of the 17 accessors ctx_access finds uses lbu/sb.
	    ⚠ THE DEFAULT IS 0xFF, NOT 0. optic_ctrl_reset @0x1f28 does
	      `sb $3,0x778($16)` with $3 = -1 from `addiu $3,$zero,-0x1` @0x1e9c, and
	      0x1e9c..0x1f28 is straight-line (zero branches). Getting this wrong would
	      make every reader try to claim GPIO 0. */
	uint8_t tx_fault_pin;
	/*@* 7.5.1 ctrl+0x779 — the TX_DISABLE GPIO number, or OPTIC_PIN_UNUSED. Same
	    width and same 0xFF default; written by optic_pin_cfg_set, cleared by a DEEP reset. */
	uint8_t tx_disable_pin;
	/*@* 7.5.1 ctrl+0x77a — the IRQ number optic_gpio_init returns for TX_DISABLE.
	    ⚠ It is an OUTPUT of optic_gpio_init, not an input: optic_pin_cfg_set passes
	      `addiu $6,$16,0x77a` as arg 3 and then feeds the stored value to
	      optic_irq_tx_disable_init(irq, enable). Both are ported (#192); a DEEP
	      optic_ctrl_reset stores 0xFF here and a shallow one keeps it (999zzzzzzzzzzl993,
	      DEVIATIONS §C). The three bytes stay together: they are one config unit, and
	      splitting them would invite a second, divergent home for the pair. */
	uint8_t tx_disable_irq;
	/*@* 7.5.1 ctrl+0x914 — the LAST-SET BERT MODE, `enum optic_bert_modi` widened to 32 bits.
	    ⚠ EVERY access in the oracle is `lw`/`sw`, verified by ctx_access across all EIGHT
	      accessors, and a deliberate search for a narrow access at 0x914..0x917 found none.
	      So this is a full word, not a byte in disguise — the #186 shape, checked for.
	    ⭐ IT IS ONE FIELD WITH TWO WRITERS THAT AGREE, which is why it needs no union:
	      optic_bert_mode_set stores the mode directly (@0xe1d4), and optic_bert_config_set
	      stores 0 when fixed_pattern[0] == 0x00 (@0xde5c) and 1 when it is 0xFF (@0xde74) —
	      and OPTIC_BERT_CONST_ZERO is 0 and OPTIC_BERT_CONST_ONE is 1, so config_set is
	      INFERRING the same enum from the pattern rather than overloading the word.
	    🔴 IT IS NOT JUST A GETTER'S BACKING STORE. Two functions read it —
	      optic_mpd_actual_levels (@0xb73c, @0xb880) and optic_target_level_find (@0xd00c).
	      ✅ BOTH ARE NOW PORTED (924 B and 2972 B) and both are wired, so the DATA-FIRST bet
	      this field was landed on has paid out.  ⚠ This block used to say "Two functions we
	      have not ported yet read it", which was stale in the direction that matters: it
	      described the field as speculative when it had become load-bearing. */
	uint32_t bert_mode;
	/*@* 7.5.1 ctrl+0x5d8 — the DCDC-APD change-detection shadow, 32-bit (`lw`/`sw` at all
	    seven accessors; ctx_access 0x5d8 --optic).
	    🔴🔴 IT STORES THE **INVERSE** OF THE HARDWARE STATE, and that is the whole mechanism:
	      it holds "the value that must next be REQUESTED in order to cause a change".
	        optic_dcdc_apd_set runs the LL setter **iff shadow == arg**, then stores **!arg**
	        optic_dcdc_apd_get returns **-1 when shadow == the hardware readback** (i.e. the
	          shadow is INCONSISTENT — it is supposed to be the inverse)
	      Reading it as "the current state" inverts both, which turns every enable into a
	      silent no-op and every consistency check into a permanent failure.
	    ⚠ THE INITIAL VALUE IS LOAD-BEARING AND IT COMES FROM optic_ctrl_reset, NOT FROM AN
	      INITIALISER. The struct is .bss, so the shadow starts 0; optic_ctrl_reset calls
	      optic_dcdc_apd_set(ctrl, 0) (oracle @0x1e68, `move $5,$zero` in the delay slot),
	      which matches (0 == 0), drives the hardware DISABLED, and leaves the shadow at 1 —
	      which is exactly what makes the FIRST enable reach the hardware. Remove that call
	      and dcdc_apd_enable becomes a no-op that returns success.
	    ⚠ `name_source = none`. The MECHANISM is verified at seven sites; the name is a
	      description of what it does, not a recovered vendor identifier. */
	uint32_t dcdc_apd_shadow;
	/*@* 7.5.1 ctrl+0x514[3] -- THE MEASURED MPD COARSE/FINE RATIO, one per transmit power
	    level, in Q11 (OPTIC_FLOAT2INTSHIFT_COARSEFINERATIO == 11).
	    ⭐ THE ARRAY-NESS IS PROVEN BY THE RESET LOOP, not assumed: optic_ctrl_reset
	      @0x1fe0-0x2000 is a 3-iteration loop ($4 = 3, `addiu $4,$4,-0x1`, `bnez`) with
	      $3 advancing by 2 each pass and FIVE stores in the body -- 0x514, 0x51a, 0x520
	      (all the same computed seed) plus 0x526, 0x52c (both 0x800). That is five
	      uint16_t[3] arrays laid out consecutively, which is also why 0x51a and 0x520 are
	      the _p0/_p1 siblings.
	    ✅ ALL THREE ARE REAL ARRAYS SINCE 999x.  calibrate.ratio_p0 / ratio_p1 are the
	      0x51a/0x520 siblings and are now uint16_t[OPTIC_POWERLEVEL_MAX] like this one, so
	      the asymmetry this note used to describe is gone.  They are still SEPARATE state and
	      must NOT be folded into this array: optic_init_mpdcf writes ONLY the _mpd family.
	    ⚠ cal_cfratio_set / cal_cfratio_get index 0x514/0x51a/0x520 by power level with NO
	      bounds check in the oracle -- and MEASURED 2026-08-13, that power level comes FROM
	      THE WIRE, not from ctrl+0x558: @0x108e8 `lwl $2,0x0($5)` + @0x108f4 `lwr $2,0x3($5)`
	      is an unaligned 32-bit load of wire bytes 0..3, then `sll $3,$2,1`/`addu $3,$4,$3`.
	      So the oracle's payload is { u32 powerlevel; u16 cfratio_mpd; u16 ratio_p0;
	      u16 ratio_p1 } = 10 bytes in, 6 out, each u16 assembled from two `lbu`+`sll 8`+`or`.
	      🔴 OURS CARRIES NO POWERLEVEL FIELD AND WRITES ONLY TWO OF THE THREE ARRAYS -- it
	        never touches coarse_fine_ratio_mpd.  That is a LIVE payload divergence, filed as
	        #206 part 2 / 999y, and the bound belongs there with the cal 34-67 rebuild -- not
	        here, or the two will disagree. */
	uint16_t coarse_fine_ratio_mpd[OPTIC_POWERLEVEL_MAX];
	/*@* 7.5.1 ctrl+0x930 -- the MODULATION-SATURATION SHADOW: the mod limit most
	    recently programmed via optic_mpd_saturation_set.  Its ONLY writers in the
	    oracle are goi_range_cfg_set (seeding it from the wire's imod_max) and
	    bosa_avg_current_limit; ctx_access finds exactly 3 accesses of 0x930 and no
	    others, so this is a private cache and not part of any payload.
	    ⚠ It exists so the limiter can SKIP a redundant reprogram: the oracle returns
	      early when the freshly computed limit equals this value.  Seeding it wrong
	      does not corrupt the laser -- it only makes us reprogram once more or once
	      less than stock -- but seeding it from imod_max is what stock does. */
	uint16_t mod_sat_limit;
	/*@* #FAITHFUL-PORT W67 A2 — the one-shot "loop reconfigured, restart the servo" latch.
	    Oracle `ctrl+0x918`, u32, READ-AND-CLEAR.  All three `bosa_*_ctrl` open with the same
	    4-instruction test (`lw 0x918` / `beqz` / `j` / `sw $zero,0x918` IN THE DELAY SLOT of the
	    `j`, so the clear happens only on the taken path), and taking it SKIPS the whole servo
	    body for that tick.  Verified in all three: openloop @0x10130-0x10140,
	    singleloop @0x101bc-0x101ec, dualloop @0xfe84-0xfec0.
	    WRITERS: `bosa_loopmode_set` @0xf264 and `optic_ctrl_reset` @0x1e88 — both unconditional
	    on their path.
	    ⭐ IT REPLACES our file-static `loop_mode_old`, which signalled the same thing OUT OF BAND
	    by posting a DIFFERENT fifo id (6 instead of 3).  7.5.1 posts one id and latches here.
	    ⬜ RESIDUAL, filed not fixed (W67 §4.4): both oracle writers also `memset(ctrl+0x91c, 0,
	    0x18)` — 24 bytes that in OUR tree are `optic_mpd_regulation_get`'s file-statics, not
	    struct members, so the clear has no single site to port to. */
	uint32_t loop_restart;
	/*@* 7.5.1 ctrl+0x53e -- the DEBUG shadow of coarse_fine_ratio_mpd. A SCALAR, not an
	    array: the debug path uses config.debug.tia_gain_selector and ignores the power
	    level entirely (optic_init_mpdcf @0x22e4-0x22ec).
	    ⚠ NOT seeded by optic_ctrl_reset -- ctx_access 0x53e lists ten accessors and
	      ctrl_reset is not among them, so .bss zero IS the faithful initial value. Do not
	      "complete" the reset by adding it.
	    ⭐ ctx_access does not see optic_init_mpdcf's write either, and that is the
	      documented ARGUMENT-ALIASING blind spot rather than a contradiction: the store
	      happens inside optic_tiagain_to_cfratio, which receives `ctrl+0x53e` as an
	      argument (`addiu $5,$16,0x53e`), so no ctrl-based displacement exists at the
	      write. A field reached only that way reads as "never written" to a displacement
	      scan. */
	uint16_t dbg_coarse_fine_ratio_mpd;
	/*@* 7.5.1 ctrl+0x55c..0x56c — the five PMA registers that
	    optic_ll_set_calibration_mode snapshots and
	    optic_ll_reset_calibration_mode restores.  All five are 32-bit (`lw`/`sw`
	    at every accessor) and each has exactly ONE writer (the setter) and ONE
	    reader (the resetter).
	    ⚠ THE ORACLE'S OFFSET ORDER IS NOT THE SAVE ORDER AND NOT THE RESTORE
	      ORDER — it is neither, so do not read the member order below as either
	      sequence.  The mapping is:
	        ctrl+0x55c <- PMA+0x1b8  p0_dual_loop
	        ctrl+0x560 <- PMA+0x1c0  p1_dual_loop
	        ctrl+0x564 <- PMA+0x1bc  p0_datapath
	        ctrl+0x568 <- PMA+0x1a0  loop_regulation_bias
	        ctrl+0x56c <- PMA+0x1a4  loop_regulation_modulation
	      Save order is 0x1a0, 0x1a4, 0x1b8, 0x1c0, 0x1bc; restore order is
	      0x1bc, 0x1b8, 0x1c0, 0x1a0, 0x1a4.  Both are asserted by gate clauses,
	      not by this declaration.
	    ⚠ ctrl+0x564 is written in a DELAY SLOT (`sw $7,0x564($16)` @0x19198,
	      delay of the 0x19194 `bne $17,2`), so the p0_datapath snapshot is taken
	      UNCONDITIONALLY on every mode — including the mode that later returns
	      -4001.  A port that put it inside the mode==2 arm would leave the
	      shadow stale and the resetter would restore garbage.
	    ⚠ name_source = none.  The member names come from OUR register header
	      (drv_optic_reg_pma.h) for the register each word shadows; no vendor
	      identifier for these five ctrl words is recoverable from the binary. */
	struct optic_calibration_shadow calib_shadow;

	/*@* 7.5.1 `ctrl+0x90e` — the DC/DC APD REGULATION STRIKE COUNTER: how many consecutive
	    10 ms adaptation ticks have found the regulator unsettled. Census is COMPLETE, not
	    sampled: `0x90e(` appears exactly FIVE times in the whole oracle `.text` —
	    `optic_ctrl_reset` @0x1f20 (`sh $zero`), plus read/increment/store and two zeroing
	    stores inside `optic_dcdc_apd_voltage_set` (@0x127e8, @0x127fc, @0x1292c, @0x12960).
	    ⭐ IT IS A STRUCT MEMBER AND NOT A FUNCTION STATIC FOR ONE REASON: `optic_ctrl_reset`
	      must be able to clear it. Ours was `static uint16_t vapd_actual_cnt` in
	      drv_optic_dcdc_apd.c, which nothing outside that function could touch — so a strike
	      count SURVIVED A CONTROL RESET and the next bring-up started part-way to its own
	      escape hatch.
	    ⚠ THE OFFSET IS NOT EXPECTED TO MATCH. `optic_control` is kernel-private and ours runs
	      higher than the oracle's throughout; the invariant is the field's EXISTENCE and its
	      four writers, never a displacement. Resolve it with `struct_offset.py` if needed.
	    ⚠ name_source = none. */
	uint16_t vapd_regulation_strikes;
	/*@* 7.5.1 `ctrl+0x910` — optic_dcdc_apd_update's LAST temperature row (`lhu`/`sh` @0x12c08/0x12c20),
	    cleared by optic_ctrl_reset @0x1f24 on every reset. #FAITHFUL-PORT(473 apd last row) —
	    999zzzzzzzzzzl92, W607 §0x12bb0: ours was a function static nothing could reset, so after a
	    runtime ctrl reset (goi_init, mode set) the row's APD target was not re-applied until the
	    temperature moved to another row. Same reason as vapd_regulation_strikes above. */
	uint16_t apd_temp_index_old;
};
/*@ 🔴🔴 THE CALIBRATION DEBUG-MODE FLAG (7.5.1 ctrl+0x77c) LIVES AT `config.debug_mode`, AND
   PATCH 998 DELETED THE SECOND COPY PATCH 997 HAD JUST ADDED HERE.
   997 introduced `uint32_t cal_debug_mode` believing ctrl+0x77c had no counterpart and no writer
   on our side. Both halves of that were FALSE, and one command each would have said so:
     · `config.debug_mode` (bool, above in struct optic_config) is read at 31 sites across 7 files
     · it has THREE real writers -- drv_optic_cal.c:58 (= true) and :111 (= false), which are our
       port of the oracle's optic_debug_switch pair (@0xfad4 set / @0xfbb4 clear -- exactly two
       sites, matching ours 1:1), plus optic_ctrl_reset (= false), matching the oracle's
       unconditional `sw $zero, 0x77c` @0x1ea0. The placement was ALREADY right: our store sits
       above the first_start test, exactly as @0x1ea0 sits above @0x1f30.
   ⇒ So the port was COMPLETE and correctly wired before 997 touched it. The duplicate would have
     been strictly worse than nothing: optic_init_mpdcf would have read a field with no writer,
     taken the debug-OFF branch forever, and silently skipped the debug shadow whenever debug mode
     was actually enabled -- while the real flag sat one struct away holding the answer.
   ⭐⭐ THE LESSON IS THE ONE THIS TREE ALREADY RECORDS FOR THE GPIO FAMILY: before adding a field
     for an oracle offset, GREP OUR OWN TREE FOR THE SEMANTIC, not just for the offset. A ctx_access
     run tells you what the ORACLE does; it cannot tell you we already had it under another name.
     `grep -rn 'debug_mode' over src` was the whole check.
   ⚠ The width differs deliberately: ours is `bool`, the oracle's a 32-bit word. That is NOT the
     #186 hazard -- #186 is about a NARROW READ OF A WIDE WIRE FIELD, where the high half yields a
     plausible zero on big-endian. This is an internal flag with our own writers, only ever tested
     for zero/non-zero, and every one of the oracle's uses is a bare `beqz`. Two sources of truth
     for one flag is the real hazard, and that is what was removed. */
/* driver context */

/** Device related data. */
struct optic_device {
#ifndef OPTIC_LIBRARY
	/** Support for select() */
	IFXOS_drvSelectQueue_t select_queue;
	/** Buffer for ioctl operation */
	/*@ #FAITHFUL-KEEP(io_buf align), TASKS #535: aligned(8) DECLARED, not inherited. On an SMP kernel spinlock_t is 4
	   bytes (0 on UP), so select_queue (a wait_queue_head_t) grows 8 -> 12 and io_buf would land at +12: the
	   _Static_assert below caught it on the first SMP build (2026-10-07). The oracle's 3.10 UP layout had it at +8. */
	uint8_t io_buf[OPTIC_IO_BUF_SIZE] __attribute__((aligned(8)));
	/** Notification FIFO */
	struct optic_fifo fifo_nfc;
	/** */
	bool nfc_need_wakeup;
#endif
	/** Next device */
	struct optic_device *p_prev;
	/** Next device */
	struct optic_device *p_next;
	/** Control structure */
	void *p_ctrl;
	/** Helper pointer for CLI */
	char *help_out;
	/** Helper variable for CLI */
	int32_t help_out_len;
	/** Helper variable for CLI */
	int32_t help_max_len;
};
#ifndef OPTIC_LIBRARY
/*@ #FAITHFUL-KEEP(io_buf align): every ioctl handler gets its PACKED wire struct at io_buf+0, and the census of
   -Waddress-of-packed-member sites (W628, TASKS #525) proves ~60 of them aligned only because io_buf is 8-aligned
   (vmalloc'd device struct, io_buf at +0x8). A member placed in front of io_buf must keep that. gate_525.py re-runs
   the census; this is the half a compiler can enforce. */
_Static_assert(__builtin_offsetof(struct optic_device, io_buf) % 8 == 0,
	       "optic_device.io_buf must stay 8-aligned: packed ioctl structs are accessed in place (W628, #525)");
#endif
/* device context */

/** control structures */
extern struct optic_control optic_ctrl[OPTIC_INSTANCES_MAX];

/** what string */
extern const char optic_whatversion[];

/** chip version */
extern enum optic_chip chip_version;

#if !defined(CONFIG_WITH_FALCON_A1X) && !defined(CONFIG_WITH_FALCON_A2X)
/* support for all version as default */
#define CONFIG_WITH_FALCON_A1X
#define CONFIG_WITH_FALCON_A2X
#endif

#if defined(CONFIG_WITH_FALCON_A1X) && defined(CONFIG_WITH_FALCON_A2X)
static inline bool is_falcon_chip_a11(void)
{
	return (chip_version == OPTIC_CHIP_A11);
}
static inline bool is_falcon_chip_a12(void)
{
	return (chip_version == OPTIC_CHIP_A12);
}
static inline bool is_falcon_chip_a1x(void)
{
	return (chip_version <= OPTIC_CHIP_A12);
}
static inline bool is_falcon_chip_a2x(void)
{
	return (chip_version >= OPTIC_CHIP_A21);
}
#else
#ifdef CONFIG_WITH_FALCON_A2X
static inline bool is_falcon_chip_a11(void) { return false; }
static inline bool is_falcon_chip_a12(void) { return false; }
static inline bool is_falcon_chip_a1x(void) { return false; }
static inline bool is_falcon_chip_a2x(void) { return true; }
#else
static inline bool is_falcon_chip_a11(void)
{
	return (chip_version == OPTIC_CHIP_A11);
}
static inline bool is_falcon_chip_a12(void)
{
	return (chip_version == OPTIC_CHIP_A12);
}
static inline bool is_falcon_chip_a1x(void) { return true; }
static inline bool is_falcon_chip_a2x(void) { return false; }
#endif
#endif

/**
   Initializes the corresponding driver instance

   \param p_ctrl device control
   \param p_dev     private device data

   \return
   - OPTIC_STATUS_OK           Success
   - OPTIC_STATUS_ERR          in case of error
   - OPTIC_STATUS_ALLOC_ERR    in case of memory allocation error
*/
enum optic_errorcode optic_device_open ( struct optic_control *p_ctrl,
					 struct optic_device *p_dev );
/** device close function */
enum optic_errorcode optic_device_close ( struct optic_device *p_dev );
void optic_irq_omu_init ( const uint8_t signal_detect_irq );
/** Register (enable == 1) or free (any other value) the TX_DISABLE GPIO interrupt.
    ⚠ The enable test is `== 1` EXACTLY in the oracle, not "non-zero" — see the body.
    ⚠ `irq` is the value optic_gpio_init wrote into p_ctrl->tx_disable_irq, already truncated to
      8 bits by that function (`gpio_to_irq(pin) & 0xff`). */
void optic_irq_tx_disable_init ( const uint8_t irq, const int enable );
void optic_irq_set ( enum optic_manage_mode mode,
		     enum optic_activation act );
void optic_udelay ( uint32_t u_sec );
#ifdef OPTIC_STATE_HOTPLUG_EVENT
void optic_hotplug_state ( const enum optic_statetype state );
#endif
void optic_hotplug_timestamp (const uint32_t timestamp );
int optic_signal_pending(void *sig);

/** execute Command Line instruction */
enum optic_errorcode optic_cli ( struct optic_device *p_dev,
				 char *param );
/** initialization of overhead resources (lock) */
enum optic_errorcode optic_fifo_init ( struct optic_fifo *p_fifo,
				       const char *pName,
				       const uint32_t size );
/** delete / free of overhead resources (lock) */
enum optic_errorcode optic_fifo_delete ( struct optic_fifo *p_fifo);
/** add data to FIFO */
enum optic_errorcode optic_fifo_write ( IFXOS_event_t *wakeup_event,
					struct optic_fifo *p_fifo,
					const uint32_t control,
					const void *buf,
					const uint32_t len);
/** add data to FIFO */
enum optic_errorcode optic_fifo_writevalue ( IFXOS_event_t *wakeup_event,
					     struct optic_fifo *p_fifo,
					     const uint32_t control,
					     const uint32_t value );
/** read data from FIFO */
enum optic_errorcode optic_fifo_read ( struct optic_fifo *p_fifo,
				       void *buf,
				       uint32_t *len );
/*@ 7.5.1 ALARM ID SPACE — the `code` argument of optic_alarm(), MEASURED from the oracle's own
   call sites, NOT derived from any 4.5.0 enum. Full map + method:
   port_scoping/OPTIC_ALARM_ABI_FINDING_2026-08-09.md
   ⚠ This is NOT `enum optic_irq`: there 5 is OPTIC_IRQ_OV and temperature lives at 12-15.
   7.5.1 reordered the id space AND folded the four temperature entries (yellow/red x set/clear)
   into TWO codes plus a separate edge flag -- which is why the FIFO record is 8 bytes, not 4.
   Only these two are PROVEN (by their emitting function, optic_temperature_alarm_check @0x134c0);
   codes 1,3,7 (bosa_tx_isr), 8,9 (check_tx_alarm) and 10,11,12 (check_rx_alarm) are measured but
   their MEANINGS stay `inferred` until we port those functions. Add them then, not before. */
#define OPTIC_ALARM_TEMP_YELLOW		5
#define OPTIC_ALARM_TEMP_RED		6
/*@ Landed with patch 670 (optic_bosa_tx_isr). The bit<->field binding is VERIFIED by TWO
   independent sites -- our own bosa_alarm_status_get and the oracle's, which agree field for
   field -- plus a third from optic_alarm_state_reset's 12-entry (bit,code) table:
       oracle bit 16 `bias_overload`  = code 7 = our tx_bias_limit
       oracle bit 22 `rogue_ont_p0`   = code 3 = our tx_p0_interburst_alarm
       oracle bit 20 (unexported)     = code 1 = our tx_p0_intraburst_alarm   [by elimination]
   ⚠ ROGUE_ONT_P0 and TX_P0_INTRA are RISING-EDGE ONLY: the oracle never emits val=0 for them,
     they are cleared only en masse by optic_alarm_state_reset. BIAS_OVERLOAD announces BOTH
     edges. Do not "regularise" the three into one shape. */
/*@ RX side, landed with patch 690 (optic_check_rx_alarm). Bit<->code from the oracle's
   optic_alarm_state_reset table, cross-checked against bosa_alarm_status_get's field order:
     bit 29 loss_of_signal    = code 12   bit 26 rx_threshold_high = code 10
     bit 25 rx_threshold_low  = code 11
   ⚠ 12 announces BOTH edges; 10 and 11 are if/else arms that each announce both edges too. */
/*@ The SFP RX_LOS pin. HARDCODED in the oracle (optic_init @0x14c passes literal 3) — it does
   NOT come from optic_pin_cfg_set, which manages only tx_disable/tx_fault. */
#define OPTIC_GPIO_PIN_RX_LOS		3
/*@ 🔴 #FAITHFUL-DEVIATION(user: lan-link-mode) #369 999zzzzzzzzzzf6 — THE HOST-FACING RX_LOS
   PIN IS POLICY, SELECTABLE AT RUNTIME, AND DEFAULTS TO "NEVER ASSERT".
   USER DECISION 2026-09-09: "make it so it defaults to lan enabled regardless of fiber
   status and implement a solution that allows one to select the behaviour (lan always
   enabled, lan only enabled when fiber up) from luci ... preferably ... without rebooting
   the gpon, and binary patching a driver seems very hacky".
   THE ORACLE (port_scoping/oracle_751/ko/mod_optic.ko), all three sites:
     optic_init          .init.text+0x14c..0x15c  optic_gpio_init(3, 1, NULL, "RX_LOS")
                         => gpio_direction_output(3, 1): pin driven HIGH from insmod
     optic_check_rx_alarm .text+0x136b0 addiu $4,$zero,0x3
                          .text+0x136b4 addiu $5,$zero,0x1
                          .text+0x136b8 jal optic_gpio_set  (R_MIPS_26), latch
                          `sw $3,0x980($2)` in the delay slot
                         => gpio_direction_input(3) = released to high-Z = ASSERTED
     optic_check_rx_alarm .text+0x13708/0x1370c/0x13710  optic_gpio_set(3, 0)
                         => gpio_direction_output(3, 0) = driven LOW = "light present"
   ⭐ THIS IS STOCK'S OWN SWITCH. files/opt/lantiq/bin/config_onu.sh disable_rx_los_status()
   implements the vendor UCI key gpon.onu.disable_rx_los_status=1 by writing one 0x00 byte
   into mod_optic.ko at FILE offset 79607; .text sits at file offset 0x40 (readelf -SW), so
   79607 = 0x136f7 = .text+0x136b7 = the low immediate byte of that `addiu $5,$zero,0x1`.
   The vendor's supported way to disable RX_LOS is to turn optic_gpio_set(3, 1) into
   optic_gpio_set(3, 0) BY PATCHING THE BINARY. We do the same thing as a policy variable,
   so it can be flipped from LuCI with no reboot and no writable .ko.
   ⇒ VALUES ARE THE VENDOR'S, NOT INVERTED, ON PURPOSE: 1 == disable == "LAN always
     enabled" == gpon.onu.disable_rx_los_status=1. Every inversion in this project has cost
     a defect (movn/movz, beqz-branches-away), so the driver, the UCI key and the LuCI flag
     all carry the same polarity and the same name-shape. */
#define OPTIC_RX_LOS_HOST_ENABLED	0	/* 7.5.1 behaviour: LOS follows the fibre */
#define OPTIC_RX_LOS_HOST_DISABLED	1	/* pin never asserted (DEFAULT) */
#define OPTIC_ALARM_RX_THRESH_HIGH	10
#define OPTIC_ALARM_RX_THRESH_LOW	11
#define OPTIC_ALARM_LOS			12
#define OPTIC_ALARM_TX_P0_INTRA		1
#define OPTIC_ALARM_ROGUE_ONT_P0	3
#define OPTIC_ALARM_BIAS_OVERLOAD	7
/*@* announce ONE alarm on the worker FIFO (7.5.1 oracle optic_alarm @0x132f4) */
/*@* set a GPIO direction (7.5.1 optic_gpio_set @0x14d70, 32 B) */
void optic_gpio_set ( const uint8_t pin, const uint8_t dir );

/*@ #FAITHFUL-DEVIATION(user: lan-link-mode) #369 999zzzzzzzzzzf6 — the RX_LOS host-pin
   policy layer. Defined in drv_optic_ll_gpio.c beside optic_gpio_set, which is the layer
   that owns <linux/gpio.h>. All three take the same mutex, so the pin is always a pure
   function of (policy, what the oracle last asked for) and a LuCI toggle cannot interleave
   with a fibre edge. Written from process context only: optic_check_rx_alarm runs in the
   optic_thread_measure kernel thread (its ONLY caller, drv_optic_common.c:1824) and the
   parameter setter runs from a sysfs write, so a MUTEX is legal here and a spinlock would
   not be — gpiod_direction_*() on 6.12 walks a blocking notifier chain. */
/** the policy itself. OPTIC_RX_LOS_HOST_DISABLED by default; runtime-writable through
    /sys/module/mod_optic/parameters/rx_los_host_disable (drv_optic_linux.c). */
extern uint8_t optic_rx_los_host_disable;
/** the oracle's own two call sites in optic_check_rx_alarm funnel through here.
    assert == 1 is 7.5.1's `optic_gpio_set(3, 1)`, assert == 0 its `optic_gpio_set(3, 0)`. */
void optic_rx_los_host_pin_set ( const uint8_t assert );
/** optic_init calls this once pin 3 has actually been gpio_request()ed. */
void optic_rx_los_host_pin_claimed ( void );
void optic_rx_los_host_pin_release ( void );
/** apply a new policy AND re-drive the pin from the current latch, immediately. */
enum optic_errorcode optic_rx_los_host_disable_set ( const uint8_t disable );

/*@ ── THE 7.5.1 GPIO LAYER (#192, patch 920) ────────────────────────────────────────────
   ⭐ THIS IS A LAYER RESTRUCTURE, NOT FOUR MISSING FUNCTIONS, and measuring that first is
   what stopped it becoming a duplicate abstraction. The oracle has FIVE optic_gpio_*
   functions and ZERO optic_ll_gpio_* — method:
       readelf -sW mod_optic.ko | awk '$8 ~ /gpio/'
   lists optic_gpio_{init,free,set,set_input,get} + optic_isr_gpio_sd and nothing else.
   Our 4.5.0 tree has the exact inverse: optic_gpio_set plus a four-function
   optic_ll_gpio_* layer the oracle does not have. So "add the 4 absent optic_gpio_*"
   would have left TWO parallel GPIO abstractions in one driver.
   ⬜ The 4.5.0 layer is deliberately LEFT IN PLACE here and its four call sites
   (drv_optic_omu.c x1, drv_optic_common.c x2, drv_optic_ll_int.c x1) are untouched, so this
   patch cannot change the behaviour of anything that works today. Retiring it is a later
   patch and the mapping is already established: the oracle's optic_omu_init calls
       optic_gpio_init(ctrl[0x728], as_output=0, &ctrl[0x729], "OPTIC SignalDetectAlarm")
   and that label is BYTE-IDENTICAL to the one our optic_ll_gpio_init already passes to
   gpio_request — the string survived the 4.5.0 -> 7.5.1 refactor unchanged, which is what
   makes the correspondence certain rather than plausible. */

/** "no pin configured" sentinel for tx_fault_pin / tx_disable_pin / tx_disable_irq.
    ⚠ 0xFF, and it is load-bearing in FIVE oracle functions: optic_ctrl_reset seeds it,
      optic_pin_cfg_set tests it before freeing/claiming, and
      bosa_tx_fault_pin_output/input plus optic_bosa_tx_enable early-return on it.
    ⚠ It is NOT the same shape as probe_assert's zero-vacuity rule: a 0xFF here
      means "not configured" and a 0 means "GPIO 0", so a probe that treats 0 as absent
      would read this field exactly backwards. */ /*@ #163 */
#define OPTIC_PIN_UNUSED 0xFF

/*@* fixed-point "float" constructor (7.5.1 optic_float_init @0x424c, 108 B).
    Computes `(a << s) / b` with the CHECKED helpers, i.e. `optic_shift_i32` then
    `optic_div_round_i32`.
    ⚠⚠ IT RETURNS EITHER THE VALUE OR A NEGATIVE ERROR CODE IN THE SAME int32_t, and that
      is the oracle's design, not a porting shortcut: @0x428c returns `err` directly when
      the shift fails, and @0x42a0 `movn $2,$3,$3` overwrites the quotient with `err` when
      the divide fails. Callers therefore must treat a negative result as an error.
    ⚠ `s` is an int8_t — @0x4264 `seb $5,$6` sits in the branch DELAY SLOT of the a!=0
      test, so it is executed unconditionally.
    ⚠ `a == 0` SKIPS THE SHIFT ENTIRELY and divides 0 by b (not a no-op: the divide can
      still report division-by-zero, which the oracle propagates). */
int32_t optic_float_init ( const int32_t a, const int32_t b, const int8_t s );
/*@* Stop the BERT unit on instance 0, reaching optic_ctrl through the global (patch 999). */
enum optic_errorcode optic_bert_disable ( void );
/*@* TIA gain code -> coarse/fine ratio, via a 16-entry .rodata lookup (patch 997). */
enum optic_errorcode optic_tiagain_to_cfratio ( const uint8_t gain,
						uint16_t *cfratio );
/*@* (re)compute the MPD coarse/fine ratios from the FCSI gain-value selector (patch 997). */
enum optic_errorcode optic_init_mpdcf ( struct optic_control *p_ctrl,
					const uint8_t mode );

/*@* claim a GPIO (7.5.1 optic_gpio_init @0x14c00, 260 B). */
enum optic_errorcode optic_gpio_init ( const uint8_t pin, const uint8_t as_output,
				       uint8_t *p_irq, const char *label );
/*@* release a GPIO (7.5.1 optic_gpio_free @0x14d04, 8 B — a bare tail call to gpio_free).
    ⚠ Linux gpio_free() returns void, so the oracle's $2 is UNDEFINED on return and both of
    its callers ignore it. Declared void here so nobody can test a garbage value. */
void optic_gpio_free ( const uint8_t pin );
/*@* claim a GPIO as an INPUT (7.5.1 optic_gpio_set_input @0x14d2c, 68 B).
    ⚠ gpio_direction_input()'s return is DISCARDED by the oracle — only gpio_request can
    fail this function. Dropping it is the faithful choice, not an omission. */
enum optic_errorcode optic_gpio_set_input ( const uint8_t pin, const char *label );
/*@* read a GPIO, NORMALISED to 0/1 (7.5.1 optic_gpio_get @0x14d0c, 32 B: the raw
    __gpio_get_value result is squashed by `sltu $2,$zero,$2`). */
int optic_gpio_get ( const uint8_t pin );

/** TX optical power from the MPD readings (7.5.1 optic_calc_mpd_tx_power, 328 B).
    ⚠ Returns 0 on stock AND on ours — both mpd_actual inputs are written only by an
    ORACLE-DEAD function. Confirmed on the bench (`meas_power_1490_rssi=0` on both images).
    ⭐ 100% 32-bit: a grep of the FULL .text for maddu/dmultu/ddiv/__div64_32/__udivdi3
    returns ZERO hits, so a 32-bit port is CORRECT here. */
enum optic_errorcode optic_calc_mpd_tx_power ( struct optic_control *p_ctrl,
					       uint32_t *power );
/** register the LOS-pin update callback (7.5.1 optic_register_los_pin_update) */
void optic_register_los_pin_update ( void (*cb)(uint32_t los) );
/*@* register the laser-age update callback (7.5.1 optic_register_laser_age_update @0x12da0) */
void optic_register_laser_age_update ( void (*cb)(uint32_t *seconds) );
/*@* register the SGMII-clock callback fed by optic_ll_pll_read_dsm (7.5.1 optic_sgmii_clk_set_register @0x0) */
void optic_sgmii_clk_set_register ( void (*cb)(int32_t *word) );
/*@* Announce one alarm transition to userland.
    #FAITHFUL-PORT 7.5.1 `optic_alarm` @0x132f4 (116 B) RETURNS A STATUS, and it is not cosmetic:
    the function is straight-line with ONE exit and ZERO return literals, so `$2` at `jr $ra` is
    `optic_fifo_write`'s value passed through verbatim — the set is exactly {0, -1}, with -1
    meaning the event ring was full.  `optic_alarm_state_reset` BRANCHES on it and skips its own
    32-bit bitmap clear when it is non-zero, so a `void` return makes that conditional
    inexpressible.  (W73 §8, decoded instruction by instruction.) */
enum optic_errorcode optic_alarm ( struct optic_control *p_ctrl,
				   const uint32_t code,
				   const uint8_t val );
/** add device to internal list */
enum optic_errorcode optic_devicelist_add ( struct optic_control *p_ctrl,
					    struct optic_device *p_dev );
/** remove device from internal list */
enum optic_errorcode optic_devicelist_delete ( struct optic_control *p_ctrl,
					       struct optic_device *p_dev );

#ifdef __KERNEL__
#define optic_lock spinlock_t
#else
#define optic_lock IFXOS_mutex_t
#endif
int32_t optic_spinlock_init ( optic_lock *id, const char *name );
int32_t optic_spinlock_delete ( optic_lock *id );
int32_t optic_spinlock_get ( optic_lock *id, ulong_t *flags );
int32_t optic_spinlock_release ( optic_lock *id, ulong_t flags );

enum optic_errorcode optic_temptrans_size_get ( const enum optic_tabletype
						type,
						uint8_t *size );
enum optic_errorcode optic_init_temptable ( struct optic_control *p_ctrl,
					    const enum optic_tabletype type );

enum optic_errorcode optic_write_temptable ( struct optic_control *p_ctrl,
					     const enum optic_tabletype type,
					     const uint16_t tabledepth,
					     const void *p_transfertable,
					     uint16_t *valuetemp_min,
					     uint16_t *valuetemp_max,
					     bool *complete );
enum optic_errorcode optic_read_temptable ( struct optic_control *p_ctrl,
					    const enum optic_tabletype type,
					    const uint16_t tabledepth_max,
					    void *p_transfertable,
					    enum optic_tableval_quality quality,
					    uint16_t *tabledepth );
enum optic_errorcode optic_complete_table ( struct optic_control *p_ctrl,
					    const enum optic_tabletype type,
					    const uint16_t valuetemp_min,
					    const uint16_t valuetemp_max );
enum optic_errorcode optic_cfactor_table_set ( struct optic_control *p_ctrl,
					       const enum optic_cfactor type,
					       const uint16_t temperature,
					       const uint16_t corr_factor );
enum optic_errorcode optic_cfactor_table_get ( struct optic_control *p_ctrl,
					       const enum optic_cfactor type,
					       const uint16_t temperature,
					       uint16_t *corr_factor,
					       enum optic_tableval_quality
					       *quality );
enum optic_errorcode optic_powersave_set ( struct optic_control *p_ctrl );

/** measurement timer handler */
void optic_timer_measure (struct optic_control *p_ctrl);
/** OPTIC worker thread */
int32_t optic_thread_worker ( IFXOS_ThreadParams_t *param );
/** OPTIC measurement thread */
int32_t optic_thread_measure ( IFXOS_ThreadParams_t *param );
enum optic_errorcode optic_temperature_store ( struct optic_control *p_ctrl );

int optic_context_init ( void *ctrl, uint8_t nr );
int optic_context_free ( void *ctrl);

uint32_t optic_register_read ( uint32_t form, void *reg);
enum optic_errorcode optic_register_write ( uint32_t form,
					    void *reg,
					    uint32_t value );

enum optic_errorcode optic_state_set ( struct optic_control *p_ctrl,
				       const enum optic_statetype state );
enum optic_errorcode optic_state_get ( struct optic_control *p_ctrl,
				       enum optic_statetype
				       state[OPTIC_STATE_HISTORY_DEPTH] );
/*@ 999zzzzzzzzzzl993: 7.5.1's three arguments (@0x1df4): deep, and the NEW mode, which the
   function commits to config.mode itself (@0x20cc). */
enum optic_errorcode optic_ctrl_reset ( struct optic_control *p_ctrl,
					const bool init,
					const enum optic_manage_mode new_mode );

#ifdef OPTIC_LIBRARY
enum OPTIC_MEM_ID {
	MEM_TBL_TEMP_CORR,
	MEM_TBL_TEMP_NOM
};

extern void* optic_malloc (size_t size, uint32_t id);
#endif

typedef enum optic_errorcode (*optic_function0) (struct optic_device *p_dev);
typedef enum optic_errorcode (*optic_function1) (struct optic_device *p_dev,
						 void *);
typedef enum optic_errorcode (*optic_function2) (struct optic_device *p_dev,
						 const void *, void *);

struct optic_entry {
	uint32_t id;
#ifdef INCLUDE_DEBUG_SUPPORT
	const char *name;
#endif
	uint32_t size_in;
	uint32_t size_out;
	optic_function0 p_entry0;
	optic_function1 p_entry1;
	optic_function2 p_entry2;
};

#ifdef INCLUDE_DEBUG_SUPPORT
#	define TE0(id, f0) \
   {id, #id, 0, 0, (optic_function0) f0, NULL, NULL}
#	define TE1in(id, in_size, f1) \
   {id, #id, in_size, 0, NULL, (optic_function1) f1, NULL}
#	define TE1out(id, out_size, f1) \
   {id, #id, 0, out_size, NULL, (optic_function1) f1, NULL}
#	define TE2(id, in_size, out_size, f2) \
   {id, #id, in_size, out_size, NULL, NULL, (optic_function2) f2}
/*@ A row whose verb is serviced BEFORE the table is consulted: id (and name) only, every
   handler pointer NULL, both sizes 0. ⚠ NOT a stub and NOT a hole — the oracle's
   event_function_table rows 0/1/2 are exactly this shape (all three function-pointer words
   are unrelocated zeros and both sizes are 0 even though the ids encode 16/4/4), because
   optic_ioctl handles FIO_OPTIC_EVENT_FIFO/_SET/_GET inline and never reaches the generic
   dispatcher for them. Ours does the same, in drv_optic_devio.c.
   🔴 A NULL SLOT SILENTLY SUCCEEDS ON **BOTH** SIDES — the dispatch chain simply falls through
     to the copy-out, leaving the caller's own errorcode in place and setting length 0 for a
     write-only verb.
   ⚠⚠ THIS PARAGRAPH USED TO CLAIM THE OPPOSITE ABOUT OUR SIDE: "OUR optic_ll_copy has an
     explicit else (patch 770 / task #130) that REJECTS it, which is why using this macro is
     safe here and would not have been in stock." **MEASURED 2026-09-05: THERE IS NO SUCH ELSE.**
     drv_optic_linux.c carries exactly ONE definition of optic_ll_copy (grep for the signature),
     its body is an `if (p_entry0) / else if (p_entry1) / else if (p_entry2)` chain with NO
     trailing else, and optic_ioctl guards the call on `type`, `nr < *_MAX` and
     `nr == _IOC_NR(table[nr].id)` only — there is no p_entry NULL check anywhere on the path.
   ⇒ The macro is still SAFE to use, but for the opposite reason to the one stated: it is safe
     BECAUSE it reproduces the oracle's fall-through, not because we reject what stock accepts.
   ⭐ WHY THIS MATTERED ENOUGH TO CORRECT: patch 999zzzzzzzzzzb6 turned optic_function_table[8]
     into a NULL-handler row to match 7.5.1 (which carries FIO_OPTIC_UNITTEST there with all
     three handler words NULL, against our ours-only FIO_OPTIC_ISR_REGISTER). Had this comment
     been true, that patch would have made slot 8 REJECT where stock succeeds. The claim had to
     be checked rather than read, and it did not survive. A design comment is an INTENT, not a
     measurement — CLAUDE.md records the same shape for the mdio_lock comment that described the
     oracle while our code did none of it. */
#	define TEinline(id) \
   {id, #id, 0, 0, NULL, NULL, NULL}
#else
#	define TE0(id, f0) \
   {id, 0, 0, (optic_function0) f0, NULL, NULL}
#	define TE1in(id, in_size, f1) \
   {id, in_size, 0, NULL, (optic_function1) f1, NULL}
#	define TE1out(id, out_size, f1) \
   {id, 0, out_size, NULL, (optic_function1) f1, NULL}
#	define TEinline(id) \
   {id, 0, 0, NULL, NULL, NULL}
#	define TE2(id, in_size, out_size, f2) \
   {id, in_size, out_size, NULL, NULL, (optic_function2) f2}
#endif

extern const struct optic_entry optic_function_table[OPTIC_MAX];
extern const struct optic_entry goi_function_table[OPTIC_GOI_MAX];
extern const struct optic_entry fcsi_function_table[OPTIC_FCSI_MAX];
extern const struct optic_entry mm_function_table[OPTIC_MM_MAX];
extern const struct optic_entry mpd_function_table[OPTIC_MPD_MAX];
extern const struct optic_entry bert_function_table[OPTIC_BERT_MAX];
extern const struct optic_entry omu_function_table[OPTIC_OMU_MAX];
extern const struct optic_entry bosa_function_table[OPTIC_BOSA_MAX];
extern const struct optic_entry cal_function_table[OPTIC_CAL_MAX];
extern const struct optic_entry dcdc_apd_function_table[OPTIC_DCDC_APD_MAX];
extern const struct optic_entry ldo_function_table[OPTIC_LDO_MAX];
extern const struct optic_entry event_function_table[OPTIC_EVENT_MAX];
/*@ #FAITHFUL-999zzzzzzzzzzd4 the oracle's seven-entry part-name table
   (.rodata+0x200, seven R_MIPS_32 entries). Read by optic_version_get and by
   optic_proc_version_get's 'ONU Device Type' line. */
extern const char * const optic_chip_name[7];
/*@ 999zzzzzzzzzzl94: 7.5.1's part-type selector (anon@0x12c) — the optic_chip_name[] index,
   0..6. Defined in drv_optic_ll_status.c. */
uint8_t optic_ll_status_part_type_get ( void );

/*@ 7.5.1 NTR / DLL cross-module API — EXPORT_SYMBOL'd in drv_optic_linux.c and called
   only from mod_onu (task #108). Oracle offsets in mod_optic.ko:
     optic_ntr_enable @0x40 · optic_ntr8k_enable @0x20 · optic_ntr_freq_set @0x60 ·
     optic_dll_enable @0x84.  Bodies + evidence: drv_optic_common.c. */
enum optic_errorcode optic_ntr_enable ( const uint32_t enable );
enum optic_errorcode optic_ntr8k_enable ( const uint32_t enable );
enum optic_errorcode optic_ntr_freq_set ( const uint32_t freq );
enum optic_errorcode optic_dll_enable ( const uint32_t enable );

/*! @} */

/*@ #OPTIC-STATIC(999zzzzzzzzzzb4): optic_probe gets a PROTOTYPE and deliberately STAYS
   GLOBAL, unlike the ten functions this patch makes static. It was in the static batch
   first and that BLINDED OUR REGISTER-ATTRIBUTION INSTRUMENT: reg_effect.py keys base
   discovery on the literal symbol (MAPPING_FNS at reg_effect.py:191 lists "optic_probe"
   alongside ioremap) and hunts the pattern documented at reg_effect.py:1070 --
     lui $4, 0xbdf0 ; jal optic_probe ; ... ; sw $2, %lo(SYM)($3)
   Making it static let GCC inline it, so there was no `jal optic_probe` left to find,
   EVERY register address resolved to `?`, and five gates failed at once: reg_effect's own
   selftest, 6t-b (ORACLE-ONLY UNSAFE 3 -> 194, "the tool went BLINDER, not cleaner"),
   2ee, 2eg and caller_diff.
   ⚠ THE ORACLE DOES BIND IT LOCAL, so this is a KNOWN, BOUNDED deviation taken to keep an
   instrument working -- not an oversight. Reverse it only together with teaching
   reg_effect to follow an inlined mapping call. */
void * optic_probe(const unsigned long addr, const unsigned long size, const char *name);
EXTERN_C_END

#endif
