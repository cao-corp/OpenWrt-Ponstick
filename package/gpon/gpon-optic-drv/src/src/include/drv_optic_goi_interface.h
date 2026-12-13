/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/
/**
   \file drv_optic_goi_interface.h
   This is the GPON Optical Interface header file,
   used for the FALC(tm) ON GPON Optical Interface (GOI) driver.
*/
#ifndef _drv_optic_goi_interface_h_
#define _drv_optic_goi_interface_h_

#include "drv_optic_std_defs.h"
/*
#include "drv_optic_resource.h"
*/
#include "drv_optic_interface.h"


#ifndef __PACKED__
#  if defined (__GNUC__) || defined (__GNUG__)
   /* GNU C or C++ compiler */
#    define __PACKED__ __attribute__ ((packed))
#  else
   /* Byte alignment adjustment */
#    pragma pack(1)
#    if !defined (_PACKED_)
#      define __PACKED__        /* nothing */
#    endif
#  endif
#  define __PACKED_DEFINED__
#endif

EXTERN_C_BEGIN

/** \addtogroup MAPI_REFERENCE_GOI Optical Interface API Reference
   @{
*/

/** \defgroup OPTIC_GOI Optical Interface Global Functions

    This chapter describes the software interface to access and configure the
    GPON Optical Interface (GOI PMA/PMD).
   @{
*/


/*@ #FAITHFUL-620: these are the ON-THE-WIRE widths inside `struct optic_ext_status`
   (goi_ext_status_get / CLI `goiesg`), and they are SEPARATE macros from the driver's
   internal OPTIC_CONFIGTYPE_MAX / table_read sizing -- changing one without the other
   silently produces an out-of-bounds copy in goi_ext_status_get().

   Oracle goi_ext_status_get @0x7c6c: `memset(p_out, 0, 0x5c)` (li $6,0x5c @0x7c8c) and
   the goi_function_table entry @.rodata+0x5ac says cmd 0x405cc90f, size_in 0,
   size_out 0x5c = 92 bytes. Byte-packed layout, with the fill loops proving the counts:
       +0x00 u16 chip
       +0x02 u8  fuse_format
       +0x03 u8  state_history[10]
       +0x0d u8  table_read[5]    <- loop @0x7d10-0x7d20, `li $7,5`   (was 9 here)
       +0x12 u8  config_read[8]   <- loop @0x7cec-0x7cfc, `li $7,8`   (was 11 here)
       +0x1a u8  mode  +0x1c s16 rx_offset  +0x1e u16 mod_max  +0x20 u16 bias_max ...
   The oracle's own CLI autogen strings (.rodata 0x2c12a-0x2c15e) independently declare
   `uint8_t state_history[10] / table_read[5] / config_read[8]`, and the field list sums
   to exactly 0x5c.
   With 9/11 every field from +0x0d onward was SHIFTED, so `goiesg` returned garbage to
   the stock 7.5.1 `optic`/`ocal` binaries. Our field ORDER already matches the oracle;
   only these two counts were wrong. */
#define OPTIC_CONFIGREAD_MAX   8
#define OPTIC_TABLEREAD_MAX    5


/* Enumeration Type Definitions - GOI (GPON Optical Interface)
   =========================================================== */



/* Table Definitions - GOI (GPON Optical Interface)
   ========================================================= */

/** Transfer table: Pth, MPD responsivity, Rssi 1490, Rssi 1550, Rf 1550 */
struct optic_tt_factor {
	/** Laser temperature in K. */
	uint16_t temp;
	/** Correction factor, shift by OPTIC_FLOAT2INTSHIFT_CORRFACTOR */
	uint16_t corr_factor;
	/** Data quality, coded as given by \ref optic_tableval_quality. */
	uint8_t quality;
};

/** Transfer table: Ith/SE */
struct optic_tt_laserref {
	/** Laser temperature in K. */
	uint16_t temp;
	/** Laser Threshold (Ith in uA),
	    shift by OPTIC_FLOAT2INTSHIFT_CURRENT */
	uint16_t ith;
	/** Laser Slope Efficiency (SE in uW/mA),
	    shift by OPTIC_FLOAT2INTSHIFT_SLOPEEFFICIENCY */
	uint16_t se;
	/** Laser operating time, in seconds. */
	uint32_t age;
	/** Data quality, coded as given by \ref optic_tableval_quality. */
	uint8_t quality;
};

/** Transfer table: Ibias/Imod */
struct optic_tt_ibiasimod {
	/** Laser temperature in K. */
	uint16_t temp;
	/** Bias current (Ibias in mA),
	    shift by OPTIC_FLOAT2INTSHIFT_CURRENT. */
	uint16_t ibias[3];
	/** Modulation current (Imod in mA),
	    shift by OPTIC_FLOAT2INTSHIFT_CURRENT. */
	uint16_t imod[3];
	/** Laser operating time, in seconds. */
	uint32_t age;
	/** Data quality, coded as given by \ref optic_tableval_quality. */
	uint8_t quality;
};

/** Transfer table: VAPD */
struct optic_tt_vapd {
	/** Laser temperature in K. */
	uint16_t temp;
	/** APD supply voltage (Vapd in V),
	    shift by OPTIC_FLOAT2INTSHIFT_VOLTAGE. */
	uint16_t vref;
	/** APD duty cycle saturation maximum. */
	uint8_t sat;
	/** Data quality, coded as given by \ref optic_tableval_quality. */
	uint8_t quality;
};

/** Transfer table: Temperature translation */
struct optic_tt_temptrans {
	/** Laser temperature in K. */
	uint16_t temp;
	/** Corrected laser temperature in K. */
	uint16_t temp_corr;
	/** Data quality, coded as given by \ref optic_tableval_quality. */
	uint8_t quality;
};

/*@* GOI configuration and operation parameters.

   ⭐ 7.5.1 WIRE LAYOUT — MEASURED, DO NOT "TIDY" (patch 820, #186).
   The oracle's `goi_cfg_get` @.text+0x71f8 does `memset(param, 0, 0x32)`
   (`addiu $6,$zero,0x32` @0x7218) and then stores every field below; the offsets are
   read off those stores and the ORDER + TYPES off the oracle's own `usage[]` help text
   (`strings mod_optic.ko | grep -A17 'Long Form: goi_cfg_set'`). 15 fields, 50 bytes:

     0x00 uint32_t temp_monitor_interval          0x1e uint16_t temp_alarm_yellow_set
     0x04 uint32_t temp_monitor_thres_mpd_corr    0x20 uint16_t temp_alarm_yellow_clear
     0x08 uint32_t laser_age_store_cycle          0x22 uint16_t temp_alarm_red_set
     0x0c uint32_t laser_age                      0x24 uint16_t temp_alarm_red_clear
     0x10 uint16_t tx_enable_delay                0x26 uint32_t tx_level_check_interval
     0x12 uint32_t polarity_rx      <-- UNALIGNED 0x2a  int32_t rogue_onu_threshold_p0
     0x16 uint32_t polarity_bias                  0x2e  int32_t rogue_onu_threshold_p1
     0x1a uint32_t polarity_mod                   0x32 = end

   🔴 THE STRUCT IS FULLY PACKED — there is NO pad at 0x12. That is not a guess: it is why
   the oracle emits `swl`/`swr` PAIRS for every 32-bit field instead of a single `sw`. An
   aligned layout would be 52 bytes and would shift every field from `polarity_rx` on.
   ⚠ Store ADDRESS order is not field order (the oracle writes 0x22,0x24 before 0x1e,0x20 —
   GCC reordering). Map by the usage[] field order, never by store sequence.

   🔴🔴 WHY THE OLD LAYOUT WAS NOT MERELY A REPORTING BUG. It declared field 0 as
   `uint16_t`, and we are BIG-ENDIAN: stock userland writes temp_monitor_interval = 1000
   (0x000003E8) as `00 00 03 E8`, and a u16 read at offset 0x00 takes the HIGH half = 0.
   `optic_measure_thread` then computed `cnt_temp = (0 / mm_interval) - 1` = 255 in a
   uint8_t, so `cnt_temp < (check_time / mm_interval)` was `255 < 0` = FALSE on every tick
   and `optic_mm_control()` was NEVER CALLED. See patch 820's header for the measured
   confirmation (the -4008 storm's period is one measure tick, not twenty).
   ⚠ PAST TENSE SINCE #FAITHFUL-999zzzzzzzzzzh2: the cadence is now the oracle's latched periodA/periodB pair
   (drv_optic_common.c, W329 O1-§15) and `cnt_temp` no longer exists. The LAYOUT lesson above
   stands unchanged — a u16 read of this field still takes the high half — and a zero period
   now falls back to the oracle's own 50/100 defaults instead of wedging the thread.

   The three fields 4.5.0 carried here (`delay_tx_disable`, `size_tx_fifo`, `temp_ref`) are
   NOT on the 7.5.1 wire. They survive as INTERNAL `struct optic_config` members:
   the first two have been unwritten and unread since 999zzzzzzzzzzl997 (7.5.1 has neither), and
   `temp_ref` has no 7.5.1 writer at all — which is the whole explanation for it reading 0, not a defect. */
struct optic_goi_config {
	/** Time interval to check for a temperature change, in ms. */
	uint32_t temp_monitor_interval;
	/** Threshold to force MPD offset cancelation and gain correction. */
	uint32_t temp_monitor_thres_mpd_corr;

	/** Laser age update cycle [seconds]. */
	uint32_t laser_age_store_cycle;
	/** Laser age offset [seconds]. */
	uint32_t laser_age;

	/** Transmit FIFO delay enable. */
	uint16_t tx_enable_delay;

	/** Receive path pin polarity (BO_RXDP, BO_RXDN).
	- true: Use the polarity as described in the hardware pin description.
	- false: Exchange the functionality of BO_RXDP and BO_RXDN. */
	uint32_t polarity_rx;
	/** Transmit bias path pin polarity (BO_BIAS, BO_CBIAS).
	- true: Use the polarity as described in the hardware pin description.
	- false: Exchange the functionality of BO_BIAS and BO_CBIAS. */
	uint32_t polarity_bias;
	/** Transmit modulation path pin polarity (BO_MOD, BO_CMOD).
	- true: Use the polarity as described in the hardware pin description.
	- false: Exchange the functionality of BO_MOD and BO_CMOD. */
	uint32_t polarity_mod;

	/** Alarm temperature threshold to set a yellow alarm, in K. */
	uint16_t temp_alarm_yellow_set;
	/** Alarm temperature threshold to clear a yellow alarm, in K. */
	uint16_t temp_alarm_yellow_clear;
	/** Alarm temperature threshold to set a red alarm, in K. */
	uint16_t temp_alarm_red_set;
	/** Alarm temperature threshold to clear a red alarm, in K. */
	uint16_t temp_alarm_red_clear;

	/** Time interval to check the transmit power level, in ms. */
	uint32_t tx_level_check_interval;
	/** Rogue-ONU detection threshold, power level 0 [dBm, signed]. */
	int32_t rogue_onu_threshold_p0;
	/** Rogue-ONU detection threshold, power level 1 [dBm, signed]. */
	int32_t rogue_onu_threshold_p1;

} __PACKED__;

/*@* Compile-time proof that the 7.5.1 goi_cfg wire payload is 50 bytes (patch 820, #186).
   ⭐ THIS IS THE POINT OF THE ASSERT: adding, widening or aligning any field above silently
   changes what `cp()` copies out of a stock-userland ioctl buffer, and a wrong size does not
   fail — it reads the neighbouring field's bytes and reports a plausible number. Breaking the
   build is the only way that stays visible. */
typedef char optic820_goi_config_is_50[
	(sizeof(struct optic_goi_config) == 50) ? 1 : -1];

/** Optical interface range definition for
    temperatures, currents, and voltages. */
struct optic_range_config {
	/** Minimum temperature covered by the temperature tables, in K */
	uint16_t tabletemp_extcorr_min;
	/** Maximum temperature covered by the temperature tables, in K */
	uint16_t tabletemp_extcorr_max;
	/** Minimum temperature covered by the temperature translation
	    table, in K */
	uint16_t tabletemp_extnom_min;
	/** Maximum temperature covered by the temperature translation
	    table, in K */
	uint16_t tabletemp_extnom_max;
	/** Minimum corrected internal temperature, in K */
	uint16_t tabletemp_intcorr_min;
	/** Maximum corrected internal temperature, in K */
	uint16_t tabletemp_intcorr_max;
	/** Minimum nominal internal temperature, in K */
	uint16_t tabletemp_intnom_min;
	/** Maximum nominal internal temperature, in K */
	uint16_t tabletemp_intnom_max;

	/** Maximum Ibias, <<OPTIC_FLOAT2INTSHIFT_CURRENT, in mA */
	uint16_t ibias_max;
	/** Maximum Imod, <<OPTIC_FLOAT2INTSHIFT_CURRENT, in mA */
	uint16_t imod_max;
	/*@* Maximum average current, <<OPTIC_FLOAT2INTSHIFT_CURRENT, in mA.
	    #FAITHFUL-800: NEW in the 7.5.1 wire layout, at payload offset 0x14 -- BETWEEN
	    imod_max and ibiasimod_max. Its absence is what shifted every later field,
	    including both over-current thresholds. */
	uint16_t iavg_max;
	/** Maximum Ibias+Imod, <<OPTIC_FLOAT2INTSHIFT_CURRENT, in mA */
	uint16_t ibiasimod_max;
	/** Bias/Modulation integration coefficient maximum value */
	uint8_t intcoeff_max[2];

	/** Minimum APD voltage, <<OPTIC_FLOAT2INTSHIFT_VOLTAGE, in V */
	uint16_t vapd_min;
	/** Maximum APD voltage, <<OPTIC_FLOAT2INTSHIFT_VOLTAGE, in V */
	uint16_t vapd_max;
	/** Minimum duty cycle saturation */
	uint8_t sat_min;
	/** Maximum duty cycle saturation */
	uint8_t sat_max;
	/*@ #FAITHFUL-800: vcore_min/max and vddr_min/max are NOT on the 7.5.1 wire and have
	   been REMOVED from this payload. They remain in the INTERNAL struct optic_config_range
	   because drv_optic_calc.c:196-197 still reads vcore_min/max -- they simply have no
	   wire source any more, exactly as in stock. Do not re-add them here: they sat between
	   sat_max and oc_imod_thr and are precisely what pushed the over-current thresholds
	   6 bytes past where stock writes them. */
	/** Modulation overcurrent threshold */
	uint16_t oc_imod_thr;
	/** Bias overcurrent threshold */
	uint16_t oc_ibias_thr;
	/** Bias and Imod sum overcurrent threshold */
	uint16_t oc_ibias_imod_thr;
	/*@* Minimum reportable optical power. #FAITHFUL-800: NEW in 7.5.1, payload 0x26. */
	uint16_t power_report_min;
} __PACKED__;

/*@ #FAITHFUL-800: pin the 7.5.1 payload geometry. The oracle's usage[] block for
   goi_range_cfg_set lists 21 fields ending in power_report_min; summing their widths gives
   0x28 = 40 bytes. Ours was 44 (no iavg_max, four extra vcore/vddr). */
typedef char optic800_range_config_is_40[
	(sizeof(struct optic_range_config) == 40) ? 1 : -1];


/** Table transfer parameters.
    Used to copy tables between driver and application. */
struct optic_transfer_table_set {
	/** Type of table to transfer. */
	enum optic_tabletype table_type;
	/** Number of table entries to transfer. */
	uint16_t table_depth;
	/** Pointer to memory where the table is stored. */
	void *p_data;
} __PACKED__;

/** Table transfer control. */
struct optic_transfer_table_get_in {
	/** Type of table to transfer. */
	enum optic_tabletype table_type;
	/** Quality of entries to read back:
	    typically  (>=) OPTIC_TABLEQUAL_MEAS. */
	uint8_t quality;
	/** Number of table entries, for which memory is allocated. */
	uint16_t table_depth;
	/** Pointer to memory where table is stored. */
	void *p_data;
} __PACKED__;

/** Table transfer result. */
struct optic_transfer_table_get_out {
	/** Number of table entries that have been written. */
	uint16_t table_depth;
} __PACKED__;

/** GPON optical layer table transfer from driver to application.
    Used by \ref FIO_GOI_TABLE_GET.
    The tables should be configured at initialization time and read back by the
    application periodically. */
union optic_transfer_table_get {
	/** Input value. */
	struct optic_transfer_table_get_in in;
	/** Output value. */
	struct optic_transfer_table_get_out out;
};

/** Optical interface status history. Used by \ref FIO_GOI_STATUS_GET. */
struct optic_status {
	/** Optical interface ready to be used */
	uint8_t goi_ready;
	/** Basic operation mode matching to the external optical
	    components (OMU or BOSA). */
	uint8_t mode;
	/** Receiver enable,
	    indicates if the optical receiver has been enabled either by
	    \ref FIO_GOI_OMU_RX_ENABLE or \ref FIO_BOSA_RX_ENABLE.
	    This status information is also
	    available in \ref FIO_OMU_RX_STATUS_GET and
	    \ref FIO_BOSA_RX_STATUS_GET. */
	uint32_t rx_enable;
	/** Transmitter enable,
	    indicates if the optical transmitter has been enabled either by
	    \ref FIO_OMU_TX_ENABLE or \ref FIO_BOSA_TX_ENABLE.
	    This status information is also available in
	    \ref FIO_OMU_TX_STATUS_GET and \ref FIO_BOSA_TX_STATUS_GET. */
	uint32_t tx_enable;
	/** Loss of signal,
	    the optical signal level is insufficient, indicated by the optical
	    module's "signal detect" line.
	    - false: The receive signal level is ok.
	    - true: The receive signal has been lost
		    (insufficient power level). */
	uint32_t loss_of_signal;
}/* __PACKED__*/;

/** Optical interface status history. Used by \ref FIO_GOI_EXT_STATUS_GET. */
/*@ #FAITHFUL-999zzzh — REBUILT to the oracle's 92-byte wire layout (was 62).
   Spec: port_scoping/a4_specs/W21_EXT_STATUS_LAYOUT_CLOSEOUT.md §4 (26 members, every one with a
   proving store instruction AND the CLI printer's load width as a second witness), which also closed
   the two residuals W19 §2 left open.

   ⭐ 92 IS RECONCILED FROM FIVE INDEPENDENTLY-READ PLACES: _IOC_SIZE from the raw id bytes at
      .rodata+0x5ac (40 5c c9 0f -> dir READ, size 0x5c, type 0xc9, nr 0x0f == the slot), the table's
      own size_out word at .rodata+0x5b8, the handler's memset a2 (0x7c8c addiu $6,$zero,0x5c), the
      printer's last load (0x21314 lw $3,0x120($sp)), and the usage[] member list.

   ⛔⛔ THIS STRUCT MUST NOT BE PACKED — AND ITS SIBLING optic_bosa_rx_status MUST BE. Two status
      payloads in one driver with opposite declarations, and it is ABI-relevant, not cosmetic:
      over this same 26-member list `packed` yields 87 bytes and MISPLACES 20 OF 26 MEMBERS. The
      decisive single offset is rx_offset — packed puts it at 0x1b, natural alignment at 0x1c, and the
      oracle stores `sh $2,0x1c($16)` @0x7d40 with size 92 in five places. So packed is refuted
      outright, both of its predictions wrong. The three pad bytes at 0x1b, 0x22-0x23 and 0x3a-0x3b
      arise AUTOMATICALLY from natural alignment of the order below; do not insert explicit padding
      and do not re-add __PACKED__.

   ⚠ ORDER IS PART OF THE ABI AND OURS WAS WRONG. The voltage/current group (0x30..0x38) precedes the
      power group (0x3c..0x44) in the oracle; we had the powers first, which misplaced everything from
      0x30 onward even where the widths were right. ⚠⚠ AND ADDRESS ORDER IS NOT FIELD ORDER: the
      oracle's store sequence runs 0x00, 0x02, 0x03.., 0x12.., 0x0d.., 0x1a, 0x20, 0x1c, 0x1e, 0x4c,
      0x28, 0x24, 0x2c, ... — note +0x20 before +0x1c and config_read before table_read. The field
      order below comes from the OFFSETS, never from the disassembly listing.

   WHAT CHANGED: 7 bool -> uint32_t (rx_enable, tx_enable, pll_lock_status, loss_of_signal,
   loss_of_lock, temp_alarm_yellow, temp_alarm_red) · 3 uint16_t -> uint32_t (the three meas_power_*,
   whose shadows at optic_ctrl+0x584/0x588/0x58c are all lw/sw) · the ours-only
   meas_current_1490_rssi_is_positive DELETED · meas_voltage_ddmi ADDED · the voltage group moved
   ahead of the power group.
   87 member bytes + 5 pad = 92, and both the write scan and the read scan produce that same
   5-byte complement independently.

   ⚠ errorcode is in the oracle's usage[] but occupies ZERO payload bytes — it is the handler's return
     value, first in the printed format and absent from the struct. */
struct optic_ext_status {
	/** Chip version. */
	uint16_t chip;
	/** Internal fusing structure version tag. */
	uint8_t fuse_format;
	/** The last OPTIC_STATE_HISTORY_DEPTH states, newest first.
	    ⚠ each entry is a u32 internally, TRUNCATED to u8 by the oracle's `sb`. */
	uint8_t state_history[OPTIC_STATE_HISTORY_DEPTH];
	/** Per-table read counters, (u8)optic_ctrl[0x7bc + 4i]. */
	uint8_t table_read[OPTIC_TABLEREAD_MAX];
	/** Per-config read counters, (u8)optic_ctrl[0x7d0 + 4i]. */
	uint8_t config_read[OPTIC_CONFIGREAD_MAX];
	/** Which optical components are fitted (OMU or BOSA). */
	uint8_t mode;
	/* --- 1 pad byte at 0x1b, from natural alignment. RU-4 closed: it is PADDING, not a field.
	   Verified three ways — a write-side scan over the whole handler (0x7c6c..0x7eaf, 34 stores, the
	   three computed-base loops bounded from their own counters) with a known-answer control that DOES
	   find the lone u8 fields at +0x02 and +0x1a; a read-side scan of the printer yielding the same
	   5-byte complement; and usage[]'s 26 members, whose natural alignment predicts pads at exactly
	   (0x1b,1) (0x22,2) (0x3a,2). ⚠ The memset(out,0,92) does NOT count as a write to it — that is
	   only why the byte is deterministically zero. --- */
	/** RX offset, signed — int16_t in usage[], %hd in the format, `lh` in the printer. */
	int16_t rx_offset;
	/*@* Modulation-current maximum. ⚠ HARDCODED 0x5f00 in the oracle (0x7d44), stored in the DELAY
	    SLOT of `jal goi_status_get` @0x7d48, which is why $2 still holds the literal. */
	uint16_t mod_max;
	/*@* Bias-current maximum. ⚠ HARDCODED 0x4e00 in the oracle (0x7d2c).
	    ⚠⚠ BOTH LITERALS ARE N<<8 WITH A ZERO LOW BYTE, i.e. the "78 reports as 19968" trap BAKED
	    INTO THE ORACLE: big-endian byte +0x20 reads 0x4e = 78 while the uint16 reads 19968 (and +0x1e
	    reads 0x5f = 95 vs 24320). Whether Lantiq meant a high-byte-significant scale is not decidable
	    from this module — that absence is itself the result. Do NOT "fix" the scaling. */
	uint16_t bias_max;
	/* --- 2 pad bytes at 0x22..0x23, from natural alignment --- */
	/** Optical receiver enabled. goi_status[+0x04]. */
	uint32_t rx_enable;
	/** Optical transmitter enabled. goi_status[+0x08]. */
	uint32_t tx_enable;
	/*@* Bias current. ⚠ its store sits in the DELAY SLOT of `jal optic_mpd_mod_get` @0x7d8c, which is
	    the ONLY reason the oracle's shared sp+0x50 scratch slot is safe. */
	uint16_t bias_current;
	/** Modulation current. */
	uint16_t modulation_current;
	/*@* RSSI 1490 voltage, optic_ctrl+0x57a. */
	uint16_t meas_voltage_1490_rssi;
	/*@* RSSI 1490 current, optic_ctrl+0x57c. */
	uint16_t meas_current_1490_rssi;
	/*@* RF 1550 voltage, optic_ctrl+0x57e. */
	uint16_t meas_voltage_1550_rf;
	/*@* RSSI 1550 voltage, optic_ctrl+0x580. */
	uint16_t meas_voltage_1550_rssi;
	/*@* DDMI voltage, optic_ctrl+0x582 when optic_ctrl[0x688] != 0, else an optic_float_init(0x21,0xa,
	    0xe) fallback stored in a `j` delay slot.
	    ⬜ ADDED FOR LAYOUT; WE REPORT 0. Our port has no DDMI value anywhere — grep for "ddmi" over
	    our headers returns nothing, and the oracle's mm slot 10 FIO_MM_DDMI_ELECTRICAL_VOLTAGE_GET is
	    an ABSENT SLOT on our side, so the whole feature is unported. ⭐ Adding the field with a zero
	    value is still a large net improvement: without it every member from 0x3c onward sat at the
	    wrong offset. One wrong VALUE replaces fifteen wrong OFFSETS. Filed, not hidden. */
	uint16_t meas_voltage_ddmi;
	/* --- 2 pad bytes at 0x3a..0x3b, from natural alignment --- */
	/*@* RSSI 1490 receive power, optic_ctrl+0x584 — a BARE COPY, no transform.
	    ⚠ 32-bit on the wire and 32-bit in the oracle's shadow (9 readers, all lw; unsigned per eight
	    sltu sites).
	    ✅ CLOSED by 999zzzzj (r243): the internal shadow in `struct optic_calibrate` is now
	    `uint32_t` too, so the 65535 ceiling is gone. This note used to end "Our internal shadow is
	    still uint16_t, so we cannot report above 65535" and was left standing when the widening
	    landed.
	    🔴 THE LESSON, because it is about the fix and not the field: r244 was a comment-only patch
	    whose whole job was rewriting the stale notes for r243, and it rewrote TWO of them and MISSED
	    THIS THIRD. It fixed the notes it already knew about instead of grepping for every note that
	    mentioned the width. ⇒ When closing a documented residual, grep for the CLAIM (here
	    `uint16_t` near `meas_power`), not for the notes you remember. Found by the W89 wire-layout
	    reconcile, which hit this comment while checking the truncation class and correctly grepped
	    the declaration rather than believing it. */
	uint32_t meas_power_1490_rssi;
	/*@* RSSI 1550 receive power, optic_ctrl+0x588. */
	uint32_t meas_power_1550_rssi;
	/*@* RF 1550 receive power, optic_ctrl+0x58c. */
	uint32_t meas_power_1550_rf;
	/** PLL lock status = (optic_ll_pll_check() == 0x106a). */
	uint32_t pll_lock_status;
	/** Loss of signal. goi_status[+0x0c]. */
	uint32_t loss_of_signal;
	/*@* Loss of lock — three arms on optic_ctrl[0x5fc]: mode 1 via optic_omu_alarms_get, mode 2 from
	    bit 28 of optic_ctrl+0x8f4, else the literal 1. */
	uint32_t loss_of_lock;
	/*@* Temperature alarm, yellow — bit 14 of optic_ctrl+0x8f4. */
	uint32_t temp_alarm_yellow;
	/*@* Temperature alarm, red — bit 13 of optic_ctrl+0x8f4. */
	uint32_t temp_alarm_red;
}/* NOT __PACKED__ — see the ⛔⛔ above; packing this struct misplaces 20 of its 26 members. */;

/** Laser Training Sequence (LTS) configuration parameters.
	 Used by \ref FIO_GOI_LTS_CFG_SET and \ref FIO_GOI_LTS_CFG_GET. */
struct optic_lts_config {
	/*@* Activation flag for Laser Training Sequence .
	- 0: trigger is not allowed
	- non-zero: LTS can be triggered

	#FAITHFUL-999zzzd -- WIDENED bool -> uint32_t. This is an ABI fix, not a style change.

	🔴 CORRECTED 2026-08-19: MY HEADLINE MECHANISM HERE WAS WRONG. I wrote that sizeof is
	   baked into the ioctl NUMBER, so an 80-byte struct meant "we were not answering the
	   command at all". optic_ioctl matches on _IOC_TYPE + _IOC_NR ONLY and never compares
	   _IOC_SIZE against the table id -- so it WAS dispatched. The real defect is the next
	   paragraph: the table's size_in/size_out come from this same sizeof. See the header.

	⚠ 83 IS MEASURED FIVE INDEPENDENT WAYS, not derived from 4+1+78 arithmetic:
	   _IOC_SIZE of the oracle's own SET id (.rodata+0x4e8 = 0x8053c908) and of its GET
	   id (.rodata+0x504 = 0x4053c909); the table's size_in (.rodata+0x4f0) and size_out
	   (.rodata+0x510), which are the actual copy_{from,to}_user lengths and are read
	   from a different place than _IOC_SIZE; and the getter's own
	   `memset(param, 0, 83)` -- `7f60 jal memset` with `addiu $6,$zero,0x53` in its
	   DELAY SLOT. Spec: port_scoping/a4_specs/W15_LTS_CONFIG_LAYOUT.md.

	⚠ AND IT IS A WHOLE-WORD TEST, not a byte in disguise. The only consumer,
	   goi_lts_trigger, does `819c lw $2,0x780($2)` then `81a0 beqz $2` -- 32 bits. There
	   is no `lbu` at +0x0 or +0x3 and no narrowing mask anywhere in the three functions,
	   so this is not the #186 "narrow field read at the wrong half" shape; it is a
	   genuinely 32-bit field. On BIG-ENDIAN our 1-byte read landed on the MOST
	   significant byte, so stock's enable=1 arrived as 0 and every later field was
	   shifted by three.

	✅ The internal shadow `optic_config.lts_enable` is a 32-bit word since 999zzzzzzzzzzl97,
	   like the oracle's optic_ctrl+0x780, so set(enable=5); get() reports 5 on both. (This
	   note used to say optic_config was an ioctl payload; it is not — it is a member of
	   optic_control that no ioctl copies, and lts_enable is its last member.) */
	uint32_t enable;
	/** Pattern length for LTS, given in number of bytes, up to 78 is
	    allowed. */
	uint8_t pattern_length;
	/** Pattern definition for Plsu. */
	uint8_t pattern[78];
} __PACKED__;

/** DAC1550 (Video DAC) configuration parameters.
	 Used by \ref FIO_GOI_VIDEO_CFG_SET and \ref FIO_GOI_VIDEO_CFG_GET. */
struct optic_video_config {
	/** 9-bit word to program the R2R video DAC. */
	uint32_t video_word;
	/** Output range
	- true: Range is low = 0.2 V - 1.4 V.
	- false: Range is high = 0.5 V - 2.8 V. */
	uint32_t video_range_low;
} __PACKED__;

/** Video DAC status.
	 Used by \ref FIO_GOI_VIDEO_STATUS_GET. */
struct optic_video_status {
	/** Activation flag for the video DAC.
	- false: Disabled.
	- true: Enabled. */
	uint32_t video_enable;
} __PACKED__;

/** Set the optic measurement interval
	 Used by \ref FIO_GOI_MM_INTERVAL_SET. */
struct optic_mm_interval_config {
	/** measurement interval */
	uint32_t measure_interval;
} __PACKED__;

/* IOCTL Command Declaration - GOI
   =============================== */
/* magic number: see drv_optic_interface.h */

/**
   Initialize the GPON optical interface layer hardware.
   This function provides a basic initialization of the GOI hardware modules
   and leaves all settings in a defined state. This functions must be called
   even after a hardware reset before any other GOI function is executed.

   \param optic_init Pointer to \ref optic_init.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_GOI_INIT _IO(OPTIC_GOI_MAGIC, 0)

/**
   Set GOI global configurations and prepare internal tables.

   \param optic_goi_config Pointer to \ref optic_goi_config.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_GOI_CFG_SET _IOW(OPTIC_GOI_MAGIC, 1, struct optic_goi_config)

/**
   Returns configuration settings which were configured by
   \ref FIO_GOI_CFG_SET

   \param optic_goi_config Pointer to \ref optic_goi_config.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_GOI_CFG_GET _IOR(OPTIC_GOI_MAGIC, 2, struct optic_goi_config)

/**
   Set global range configurations.

   \param optic_range_config Pointer to \ref optic_range_config.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_GOI_RANGE_CFG_SET _IOW(OPTIC_GOI_MAGIC, 3, struct optic_range_config)

/**
   Returns global range configurations.

   \param optic_range_config Pointer to \ref optic_range_config.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_GOI_RANGE_CFG_GET _IOR(OPTIC_GOI_MAGIC, 4, struct optic_range_config)

/**
   Configure a specifies table.

   \param optic_transfer_table_set Pointer to \ref optic_transfer_table_set.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_GOI_TABLE_SET _IOW(OPTIC_GOI_MAGIC, 5, struct optic_transfer_table_set)

/**
   Read a specified table from driver.

   \param optic_transfer_table_get Pointer to \ref optic_transfer_table_get.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_GOI_TABLE_GET _IOWR(OPTIC_GOI_MAGIC, 6, union optic_transfer_table_get)

/**
   Retrieve global optical interface status information.
   This functions provides information that is related to the overall GOI module.
   A part (but not all) of this information is also contained in the specific
   sub-module status functions.
   For more information see
   - \ref FIO_OMU_RX_STATUS_GET,
   - \ref FIO_OMU_TX_STATUS_GET,
   - \ref FIO_BOSA_RX_STATUS_GET,
   - \ref FIO_BOSA_TX_STATUS_GET, and
   - \ref FIO_BERT_STATUS_GET.

   \param optic_status Pointer to \ref optic_status.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_GOI_STATUS_GET _IOR(OPTIC_GOI_MAGIC, 7, struct optic_status)

/**
   Set the configuration for the LTS buffer (Laser Training Sequence).
   This defines a pattern that can be used for transmit laser training.

   \param optic_lts_config Pointer to \ref optic_lts_config.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_GOI_LTS_CFG_SET _IOW(OPTIC_GOI_MAGIC, 8, struct optic_lts_config)

/**
   Read back the configuration for the LTS buffer (Laser Training Sequence).
   This reads back a pattern that can be used for transmit laser training.

   \param optic_lts_config Pointer to \ref optic_lts_config.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_GOI_LTS_CFG_GET _IOR(OPTIC_GOI_MAGIC, 9, struct optic_lts_config)

/**
   Set the configuration for the Video DAC.

   \param optic_video_config Pointer to \ref optic_video_config.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_GOI_VIDEO_CFG_SET _IOW(OPTIC_GOI_MAGIC, 10, struct optic_video_config)

/**
   Read back the configuration for Video DAC.

   \param optic_lts_config Pointer to \ref optic_video_config.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_GOI_VIDEO_CFG_GET _IOR(OPTIC_GOI_MAGIC, 11, struct optic_video_config)

/**
   Activate the Video DAC (DAC 1550).

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_GOI_VIDEO_ENABLE _IO(OPTIC_GOI_MAGIC, 12)

/**
   Deactivate the Video DAC (DAC 1550).

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_GOI_VIDEO_DISABLE _IO(OPTIC_GOI_MAGIC, 13)

/**
   Read back activation status of the Video DAC (dac 1550).

   \param optic_video_status Pointer to \ref optic_video_status.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_GOI_VIDEO_STATUS_GET _IOR(OPTIC_GOI_MAGIC, 14, \
	struct optic_video_status)

/**
   Retrieve global optical interface extended status information.
   This functions provides information that is related to the overall
   GOI module. A part (but not all) of this information is also contained in
   the specific sub-module status functions.
   For more information see
   - \ref FIO_OMU_RX_STATUS_GET,
   - \ref FIO_OMU_TX_STATUS_GET,
   - \ref FIO_BOSA_RX_STATUS_GET,
   - \ref FIO_BOSA_TX_STATUS_GET, and
   - \ref FIO_BERT_STATUS_GET.

   \param optic_status Pointer to \ref optic_ext_status.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_GOI_EXT_STATUS_GET _IOR(OPTIC_GOI_MAGIC, 15, \
	struct optic_ext_status)

#define FIO_GOI_MM_INTERVAL_SET _IOW(OPTIC_GOI_MAGIC, 16, struct optic_mm_interval_config)

/*@* Bias and modulation current range limits.
	 Used by \ref FIO_GOI_RANGES_GET.

	 #FAITHFUL-751 goi slot 17, payload 8 bytes = 4 x uint16_t in exactly this order.
	 The oracle's own CLI usage[] (short form `goirg`) lists `enum optic_errorcode
	 errorcode` FIRST and then these four -- and `errorcode` is NOT part of the payload:
	 the table row says size_out = 8 = 4 x uint16.  The same convention is independently
	 confirmed by cal_fusing_get, whose CLI lists errorcode + 17 fields while its
	 size_out AND its memset length are both 0x11 = 17.
	 ⭐ The oracle stores each field as two `sb`s (high byte then low byte).  We are
	 BIG-ENDIAN, so a plain uint16_t store emits those same two bytes in that same
	 order -- do NOT hand-roll byte stores here, they would only add a way to get the
	 order wrong. */
struct optic_ranges {
	/*@* Maximum bias current [mA], <<OPTIC_FLOAT2INTSHIFT_CURRENT.
	    Source: config.range.ibias_max (oracle ctrl+0x620), written by goi_range_cfg_set
	    from ITS payload -- NOT fuse-derived and NOT monitor.bias_max. */
	uint16_t ibias_max;
	/*@* Maximum modulation current [mA], <<OPTIC_FLOAT2INTSHIFT_CURRENT.
	    Source: config.range.imod_max (oracle ctrl+0x622). */
	uint16_t imod_max;
	/** Minimum bias current [mA], <<OPTIC_FLOAT2INTSHIFT_CURRENT.
	    COMPUTED from the GAINBIASDAC fuse at register code 1. */
	uint16_t ibias_min;
	/** Minimum modulation current [mA], <<OPTIC_FLOAT2INTSHIFT_CURRENT.
	    COMPUTED from the GAINDRIVEDAC fuse at register code 1. */
	uint16_t imod_min;
} __PACKED__;

/** Compile-time proof that the goi slot 17 payload is 8 bytes.  The oracle's table row
    carries size_out = 8 and its ioctl id 0x4008C911 encodes 8 in the 13 size bits at 16
    (MIPS: NONE=1 READ=2 WRITE=4, 3 dir bits at 29) -- three quantities that must agree
    or stock userland reads the wrong number of bytes. */
typedef char optic751_ranges_is_8[(sizeof(struct optic_ranges) == 8) ? 1 : -1];

/**
   Read back the bias and modulation current ranges.

   \param optic_ranges Pointer to \ref optic_ranges.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_GOI_RANGES_GET _IOR(OPTIC_GOI_MAGIC, 17, struct optic_ranges)

#define OPTIC_GOI_MAX  18

/*! @} */

/*! @} */

EXTERN_C_END

#ifdef __PACKED_DEFINED__
#  if !defined (__GNUC__) && !defined (__GNUG__)
#    pragma pack()
#  endif
#  undef __PACKED_DEFINED__
#  undef __PACKED__
#endif
#endif                          /* _drv_optic_goi_interface_h_ */
