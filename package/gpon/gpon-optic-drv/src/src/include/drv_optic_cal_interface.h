/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/
/**
   \file drv_optic_cal_interface.h
   This is the GPON Optical Interface header file,
   used for the FALC(tm) ON GPON ONU driver, Calibration block.
*/
#ifndef _drv_optic_cal_interface_h_
#define _drv_optic_cal_interface_h_

#include "drv_optic_std_defs.h"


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

/** \defgroup GPON_CAL Calibration and Debug Interface

    This chapter describes the software interface to access the calibration
    functions for the GPON Optical Interface (GOI).
    Some debug functions are provided as well.
   @{
*/

/** This enumeration is used to indicate the quality of operational data. **/
enum optic_quality {
	/** The data values are based on a configuration pre-set. */
	OPTIC_QUALITY_CONFIG,
	/** The data quality is based on individual device characterization. */
	OPTIC_QUALITY_CALIBRATION
};

/** Debug mode control and status. used by \ref FIO_CAL_DEBUG_STATUS_GET. */
/*@ #FAITHFUL-999zzzg (cal slot 4) — WIDENED bool -> uint32_t. The oracle's
   FIO_CAL_DEBUG_STATUS_GET declares size_out 4 and we declared 1.
   Spec: port_scoping/a4_specs/W20_CAL_SLOTS_4_41_48_PAYLOADS.md.

   ⭐ IT IS ONE uint32_t BOOLEAN, NOT A BITFIELD, and that hypothesis was tested and REFUTED rather
      than assumed. `cal_debug_status_get` @0x105a0 stores the whole word with
      `0x105b0 swl $3,0x0($5)` + `0x105b8 swr $3,0x3($5)` (the swr is in the DELAY SLOT). A
      displacement opcode census over the source field found **76 `lw`, 3 `sw`, and nothing
      narrower** — so no sub-field can exist — and every reader branches with `beqz`/`bnez`. Five
      apparent bit-manipulation hits were triaged as false positives (the register is reloaded in
      between).
   ⭐ THE VALUE IS ONLY EVER 0 OR 1: `optic_debug_switch`'s store `sw $5,0x77c($4)` @0xfad4 is
      reached only when `$5 == 1` (`bne $5,$2` @0xfac8 with `$2 = 1` @0xfaac) and the other arm
      stores zero @0xfbb4; all five call sites pass a literal 0 or 1.
   ⚠ NO TRANSFORM on the getter. Returns are exactly {0 @0x105ac, -1 @0x105c0} — no -5, no -0xbc3,
      no -0xbc4 anywhere on this slot. */
struct optic_debug_status {
	/** Debug mode status.
	- 0: Debug mode is disabled
	- 1: Debug mode is enabled.
	⚠ 32-bit on the wire; the oracle stores the full word. Only 0 and 1 occur. */
	uint32_t debug_enable;
} __PACKED__;

/** Time stamp for laser age calculation. Used by \ref FIO_CAL_LASER_AGE_GET. */
struct optic_timestamp {
	/** Laser age [s]. */
	uint32_t seconds;
} __PACKED__;

/** Laser threshold current and slope efficiency (Ith/SE) set parameters.
    Used by \ref FIO_CAL_LASERREF_TABLE_SET
    and \ref FIO_CAL_LASERREF_TABLE_GET. */
struct optic_laserref_set {
	/** External temperature (corrected) in K. */
	uint16_t temperature;
	/** laser threshold current value in mA, integer data format
	    according to << \ref OPTIC_FLOAT2INTSHIFT_CURRENT. */
	uint16_t ith;
	/** Slope efficiency value in uW/mA, integer data format according to
	    << \ref OPTIC_FLOAT2INTSHIFT_SLOPEEFFICIENCY. */
	uint16_t se;
} __PACKED__;

/** Ith/SE input parameters.
    Used by \ref FIO_CAL_LASERREF_TABLE_SET. */
struct optic_laserref_get_in {
	/** External temperature (corrected) in K. */
	uint16_t temperature;
} __PACKED__;

/** Ith/SE output parameters.
    Used by \ref FIO_CAL_LASERREF_TABLE_GET.*/
struct optic_laserref_get_out {
	/** laser threshold value [mA], integer data format according to
	<< \ref OPTIC_FLOAT2INTSHIFT_CURRENT. */
	uint16_t ith;
	/** Slope efficiency value [uW/mA], integer data format according to
	<< \ref OPTIC_FLOAT2INTSHIFT_SLOPEEFFICIENCY. */
	uint16_t se;
	/** Timestamp [s]. */
	uint32_t age;
	/** Data quality flag. */
	enum optic_tableval_quality quality;
} __PACKED__;

/** Ith/SE get parameters. Used by
   \ref FIO_CAL_LASERREF_TABLE_SET and \ref FIO_CAL_LASERREF_TABLE_GET. */
union optic_laserref_get {
	/** Input value. */
	struct optic_laserref_get_in in;
	/** Output value. */
	struct optic_laserref_get_out out;
};

/** Bias and modulation current set parameters. Used by
   \ref FIO_CAL_IBIASIMOD_TABLE_SET and \ref FIO_CAL_IBIASIMOD_TABLE_GET. */
struct optic_ibiasimod_set {
	/** External temperature (corrected) in K. */
	uint16_t temperature;
	/** Power level (0 dB, -3 dB, -6 dB). */
	enum optic_powerlevel powerlevel;
	/** Bias current value [mA], integer data format according to
	<< \ref OPTIC_FLOAT2INTSHIFT_CURRENT. */
	uint16_t ibias;
	/** Modulation current value [mA], integer data format according to
	<< \ref OPTIC_FLOAT2INTSHIFT_CURRENT. */
	uint16_t imod;
} __PACKED__;

/** Bias and modulation current input parameters.
   Used by \ref FIO_CAL_IBIASIMOD_TABLE_SET. */
struct optic_ibiasimod_get_in {
	/** External temperature (corrected) in K. */
	uint16_t temperature;
	/** Power level (0 dB, -3 dB, -6 dB). */
	enum optic_powerlevel powerlevel;
} __PACKED__;

/** Bias and modulation current output parameters.
   Used by \ref FIO_CAL_IBIASIMOD_TABLE_GET.*/
struct optic_ibiasimod_get_out {
	/** Bias current value [mA], integer data format according to
	<< \ref OPTIC_FLOAT2INTSHIFT_CURRENT. */
	uint16_t ibias;
	/** Modulation current value [mA], integer data format according to
	<< \ref OPTIC_FLOAT2INTSHIFT_CURRENT. */
	uint16_t imod;
	/** Data quality flag. */
	enum optic_tableval_quality quality;
} __PACKED__;

/** Bias and modulation current get parameters. Used by
   \ref FIO_CAL_IBIASIMOD_TABLE_SET and \ref FIO_CAL_IBIASIMOD_TABLE_GET. */
union optic_ibiasimod_get {
	/** Input value. */
	struct optic_ibiasimod_get_in in;
	/** Output value. */
	struct optic_ibiasimod_get_out out;
};

/** APD voltage set parameters. Used by \ref FIO_CAL_VAPD_TABLE_SET. */
struct optic_vapd_set {
	/** External temperature (corrected) in K. */
	uint16_t temperature;
	/** APD voltage [V],
	    integer value shifted by \ref OPTIC_FLOAT2INTSHIFT_VOLTAGE. */
	uint16_t vref;
	/** APD duty cycle saturation maximum. */
	uint8_t sat;
} __PACKED__;

/** APD voltage get_in parameters. Used by \ref FIO_CAL_VAPD_TABLE_GET. */
struct optic_vapd_get_in {
	/** External temperature (corrected) in K. */
	uint16_t temperature;
} __PACKED__;

/** APD voltage get_out parameters. Used by \ref FIO_CAL_VAPD_TABLE_SET. */
struct optic_vapd_get_out {
	/** APD voltage [V],
       integer value shifted by  \ref OPTIC_FLOAT2INTSHIFT_VOLTAGE. */
	uint16_t vref;
	/** APD duty cycle saturation maximum */
	uint8_t sat;
	/** Data quality flag. */
	enum optic_tableval_quality quality;
} __PACKED__;

/** APD voltage get parameters. Used by \ref FIO_CAL_VAPD_TABLE_SET and
   \ref FIO_CAL_VAPD_TABLE_GET.*/
union optic_vapd_get {
	/** Input value. */
	struct optic_vapd_get_in in;
	/** Output value. */
	struct optic_vapd_get_out out;
};

/** Correction factor set parameters. Used by \ref FIO_CAL_CORR_TABLE_SET. */
struct optic_corr_set {
	/** Type of correction factor table. */
	enum optic_cfactor type;
	/** External temperature (corrected) in K. */
	uint16_t temperature;
	/** Correction factor, - [ <<  \ref OPTIC_FLOAT2INTSHIFT_CORRFACTOR]. */
	uint16_t corr_factor;
} __PACKED__;

/** Correction factor get_in parameters. Used by \ref FIO_CAL_CORR_TABLE_GET. */
struct optic_corr_get_in {
	/** Type of correction factor table. */
	enum optic_cfactor type;
	/** External temperature (corrected) in K. */
	uint16_t temperature;
} __PACKED__;

/** Correction factor get_out parameters. Used by \ref FIO_CAL_CORR_TABLE_GET. */
struct optic_corr_get_out {
	/** Correction factor, - [ <<  \ref OPTIC_FLOAT2INTSHIFT_CORRFACTOR]. */
	uint16_t corr_factor;
	/** Data quality flag. */
	enum optic_tableval_quality quality;
} __PACKED__;

/** Correction factor get parameters. Used by \ref FIO_CAL_CORR_TABLE_GET. */
union optic_corr_get {
	/** Input value. */
	struct optic_corr_get_in in;
	/** Output value. */
	struct optic_corr_get_out out;
};

/** External temperature correction set parameters.
    Used by \ref FIO_CAL_TCORREXT_TABLE_SET. */
struct optic_tcorrext_set {
	/** External temperature (corrected) in K. */
	uint16_t temperature;
	/** Corrected external temperature. */
	uint16_t temp_corr;
} __PACKED__;

/** External temperature correction get_in parameters. */
struct optic_tcorrext_get_in {
	/** External temperature (corrected) in K. */
	uint16_t temperature;
} __PACKED__;

/** External temperature correction get_out parameters. */
struct optic_tcorrext_get_out {
	/** Corrected external temperature [K].*/
	uint16_t temp_corr;
	/** Data quality flag. */
	enum optic_tableval_quality quality;
} __PACKED__;

/** External temperature correction get parameters. */
union optic_tcorrext_get {
	/** Input value. */
	struct optic_tcorrext_get_in in;
	/** Output value. */
	struct optic_tcorrext_get_out out;
};

/** Transmit laser bias current. Used by \ref FIO_CAL_INIT_BIAS_CURRENT_SET,
   \ref FIO_CAL_INIT_BIAS_CURRENT_GET, \ref FIO_CAL_ACT_BIAS_CURRENT_SET, and
   \ref FIO_CAL_ACT_BIAS_CURRENT_GET. */
struct optic_bias {
	/** Ibias value [mA], << \ref OPTIC_FLOAT2INTSHIFT_CURRENT */
	uint16_t bias_current;
} __PACKED__;

/** Transmit laser modulation current. Used by \ref FIO_CAL_INIT_MOD_CURRENT_SET,
   \ref FIO_CAL_INIT_MOD_CURRENT_GET, and
   \ref FIO_CAL_ACT_MOD_CURRENT_GET. */
struct optic_mod {
	/** Modulation current value [mA], integer value shifted by
	    << \ref OPTIC_FLOAT2INTSHIFT_CURRENT. */
	uint16_t modulation_current;
} __PACKED__;

/** MPD gain setting. Used by \ref FIO_CAL_MPD_GAIN_SET */
struct optic_gain_set {
	/** Gain bank selector: power level0..2 + global */
	enum optic_gainbank gainbank;
	/** TIA gain selector. */
	uint8_t tia_gain_selector;
} __PACKED__;

/** MPD gain input value. */
struct optic_gain_get_in {
	/** Gainbank: power level0..2 and global */
	enum optic_gainbank gainbank;
} __PACKED__;

/** MPD gain output value. */
struct optic_gain_get_out {
	/** TIA gain selector. */
	uint8_t tia_gain_selector;
	/** Data quality flag. */
	enum optic_quality quality;
} __PACKED__;

/** MPD gain setting. Used by \ref FIO_CAL_MPD_GAIN_GET */
union optic_gain_get {
	/** MPD gain input value. */
	struct optic_gain_get_in in;
	/** MPD gain output value. */
	struct optic_gain_get_out out;
};

/** MPD gain setting. Used by \ref FIO_CAL_MPD_DBG_GAIN_SET and
   \ref FIO_CAL_MPD_DBG_GAIN_GET. */
struct optic_dbg_gain {
	/** TIA gain selector. */
	uint8_t tia_gain_selector;
} __PACKED__;

/*@* 999z — Debug override of the MPD gain-correction factors.  Used by
   \ref FIO_CAL_DBG_GAIN_CORRECTION_SET and \ref FIO_CAL_DBG_GAIN_CORRECTION_GET
   (oracle cal slots 64/65).
   ⭐ ONE struct serves BOTH slots: the oracle's slot-64 IN layout and slot-65 OUT layout are
     byte-identical, and NEITHER carries a powerlevel — these are plain SCALARS at
     7.5.1 ctrl+0x544 / ctrl+0x546, not array cells.  Contrast slots 62/63 below. */
struct optic_gain_correction_dbg {
	/*@* P0 gain correction factor
	    (<< \ref OPTIC_FLOAT2INTSHIFT_CORRFACTOR).  7.5.1 ctrl+0x544. */
	uint16_t corrfactor_p0;
	/*@* P1 gain correction factor
	    (<< \ref OPTIC_FLOAT2INTSHIFT_CORRFACTOR).  7.5.1 ctrl+0x546. */
	uint16_t corrfactor_p1;
} __PACKED__;

/*@* 999z — MPD gain-correction setting.  Used by \ref FIO_CAL_GAIN_CORRECTION_SET (slot 62).
   🔴🔴 THE WIRE CARRIES THREE FIELDS AND THE ORACLE APPLIES ONLY TWO OF THEM.
     `corrfactor_p1` is declared, is part of the 8-byte payload, and is NEVER LOADED: the
     oracle's whole 64-byte body is 16 instructions with EXACTLY ONE `sh`, targeting
     ctrl + pl*2 + 0x526 (the p0 cell) only.  Wire bytes 6..7 are dead on this verb.
   ⇒ Declare three, store two, and say so at the store site — otherwise the next reader
     "completes" it.  Counting handler-touched fields gives 2 and is the WRONG number for
     the #207 sscanf/count triple, which must be 3. */
struct optic_gain_correction_set {
	/** Power level selector 0..2.  7.5.1: scales the ctrl offset by 2*pl. */
	enum optic_powerlevel pl;
	/*@* P0 gain correction factor
	    (<< \ref OPTIC_FLOAT2INTSHIFT_CORRFACTOR).  7.5.1 ctrl+0x526 + 2*pl. */
	uint16_t corrfactor_p0;
	/** P1 gain correction factor
	    (<< \ref OPTIC_FLOAT2INTSHIFT_CORRFACTOR).
	    ⚠⚠ ON THE WIRE AND DELIBERATELY NOT APPLIED — see the handler. */
	uint16_t corrfactor_p1;
} __PACKED__;

/** 999z — MPD gain-correction input value (slot 63 IN). */
struct optic_gain_correction_get_in {
	/** Power level selector 0..2.  7.5.1: scales the ctrl offset by 2*pl. */
	enum optic_powerlevel pl;
} __PACKED__;

/** 999z — MPD gain-correction output value (slot 63 OUT).  BOTH cells are published here,
   even though slot 62 can only write the p0 one. */
struct optic_gain_correction_get_out {
	/*@* P0 gain correction factor for the requested power level
	    (<< \ref OPTIC_FLOAT2INTSHIFT_CORRFACTOR).  7.5.1 ctrl+0x526 + 2*pl. */
	uint16_t corrfactor_p0;
	/*@* P1 gain correction factor for the requested power level
	    (<< \ref OPTIC_FLOAT2INTSHIFT_CORRFACTOR).  7.5.1 ctrl+0x52c + 2*pl. */
	uint16_t corrfactor_p1;
} __PACKED__;

/** 999z — MPD gain-correction read-back.  Used by \ref FIO_CAL_GAIN_CORRECTION_GET.
   🔴 THE TWO MEMBERS SHARE STORAGE AND THAT IS THE ABI, NOT A CONVENIENCE: optic_ll_copy
     passes ONE buffer as both `in` and `out` (drv_optic_linux.c:629), so the 4-byte output
     physically overwrites the 4-byte input.  sizeof(union) == 4 is the size the oracle's
     _IOWR id encodes.  See the handler's latch-before-memset note. */
union optic_gain_correction_get {
	/** MPD gain-correction input value. */
	struct optic_gain_correction_get_in in;
	/** MPD gain-correction output value. */
	struct optic_gain_correction_get_out out;
};

/*@* 999y — MPD crosstalk debug override.  Used by \ref FIO_CAL_DBG_MPDXT_SET and
   \ref FIO_CAL_DBG_MPDXT_GET (oracle cal slots 66/67).
   ⚠ SIGNED, with three independent confirmations: the oracle's own CLI help declares
     `int16_t mpd_xt`, both CLI formats are `%hd`, and both consumers of ctrl+0x720 load it
     with `lh`.  `uint16_t` would be wrong, and our config.monitor.mpd_xt[] is int16_t too. */
struct optic_dbg_mpdxt {
	/** MPD crosstalk compensation, debug override (SIGNED). */
	int16_t mpd_xt;
} __PACKED__;

/*@* 999y — Imod scale-factor debug override.  Used by \ref FIO_CAL_DBG_SCALEFACTOR_SET and
   \ref FIO_CAL_DBG_SCALEFACTOR_GET (oracle cal slots 58/59).
   ⚠ UNSIGNED — all five oracle readers use `lhu`, never `lh`.
   ⚠ THE FIELD NAME IS `inferred`, not `abi_string`: this pair has no usage[] block, no
     registered CLI name and no format string anywhere in the oracle.  Offset 0, width 2 and
     the unsignedness ARE verified; the NAME rests on the /proc label " scale factor Imod:".
     Our tree spelling the ARRAY the same way is a coincidence, not corroboration.
   ⛔ NO SHIFT ON THE WIRE.  The cell is Q11 and the /proc printer applies
     optic_float2int(v, 11, 1000), but the ioctl carries the RAW stored uint16_t.  Adding a
     `<< OPTIC_FLOAT2INTSHIFT_CORRFACTOR` here is exactly the trap #186's sibling fell into. */
struct optic_dbg_scalefactor {
	/** Scale factor for the Imod<->Dmod translation, debug override,
	    << OPTIC_FLOAT2INTSHIFT_CORRFACTOR (Q11: 2048 == 1.0). */
	uint16_t scalefactor_mod;
} __PACKED__;

/*@* 999y — MPD trimming flags.  Used by \ref FIO_CAL_MPD_TRIMMING_SET and
   \ref FIO_CAL_MPD_TRIMMING_GET (oracle cal slots 52/53).
   ⚠⚠ FIVE INDIVIDUALLY NAMED WORDS, **NOT** `uint32_t[5]`.  The oracle's ctrl destinations
     are 0x5b8, 0x5bc, 0x5c0, 0x5c8, 0x5cc — note the JUMP from 0x5c0 to 0x5c8, a 4-byte hole
     at 0x5c4 that the wire does not carry.  An array here would compile, would be the right
     SIZE, and would silently put p0_mpdxt_cal one word early on the ctrl side.
   ⚠ ctrl+0x5c4 deliberately gets NO field: one writer, zero readers, no ioctl exposure.
     static_audit (6f) would flag it and GCC would delete it.
   ⚠ uint32_t and not bool/enum even though at least three are read as booleans
     (`beqz` @0xb534, @0xae14, @0x5728): the wire is 4 bytes per field and the reset default
     is 1, not `true`.  A bool would be 1 byte and break the 20.
   ⭐ The FIELD NAMES here are `abi_string` — they come from the oracle's own CLI sprintf
     format, which is stronger provenance than optic_dbg_scalefactor's inferred name.
   ⚠ The ctrl offsets are written bare, without a leading asterisk, on purpose: an asterisk
     immediately before a slash CLOSES a C comment early — the typo that broke
     drv_optic_mpd_interface.h's first build. */
struct optic_mpd_trimming {
	/*@* Use the old P0 gain-calibration behaviour.    7.5.1 ctrl+0x5b8. */
	uint32_t p0_gain_cal;		/* wire +0  */
	/*@* Use the old P1 gain-calibration behaviour.    7.5.1 ctrl+0x5bc. */
	uint32_t p1_gain_cal;		/* wire +4  */
	/*@* Use the old TIA-offset calibration behaviour. 7.5.1 ctrl+0x5c0. */
	uint32_t tia_offset_cal;	/* wire +8  */
	/*@* Use the old P1 delta-offset behaviour.        7.5.1 ctrl+0x5c8. */
	uint32_t p1_delta_offset;	/* wire +12 */
	/*@* Use the old P0 MPD-crosstalk behaviour.       7.5.1 ctrl+0x5cc. */
	uint32_t p0_mpdxt_cal;		/* wire +16 */
} __PACKED__;

/** MPD calibration current value. Used by \ref FIO_CAL_MPD_CAL_CURRENT_SET */
struct optic_cal_set {
	/** Gain bank selector: power level0..2 and global */
	enum optic_gainbank gainbank;
	/** Calibration current selector (off/open/100uA/1mA) */
	uint8_t cal_current;
} __PACKED__;

/** MPD calibration input value. */
struct optic_cal_get_in {
	/** Gain bank selector: power level0..2 + global */
	enum optic_gainbank gainbank;
} __PACKED__;

/** MPD calibration output value. */
struct optic_cal_get_out {
	/** Calibration current selector (100uA/1mA. */
	uint8_t cal_current;
	/** Data quality flag. */
	enum optic_quality quality;
} __PACKED__;

/** MPD calibration current value. Used by \ref FIO_CAL_MPD_CAL_GET. */
union optic_cal_get {
   /** MPD calibration input value. */
	struct optic_cal_get_in in;
	/** MPD calibration output value. */
	struct optic_cal_get_out out;
};

/** MPD calibration current value. Used by \ref FIO_CAL_MPD_DBG_CAL_CURRENT_SET
   and \ref FIO_CAL_MPD_DBG_CAL_CURRENT_GET. */
struct optic_dbg_cal {
	/** Calibration current selector, use values as defined by
	\ref optic_cal_current (off/open/100uA/1mA). */
	uint8_t cal_current;
} __PACKED__;


/** Laser monitor diode reference codeword set.
    Used by \ref FIO_CAL_MPD_REF_CODEWORD_SET and
    \ref FIO_CAL_MPD_REF_CODEWORD_GET.

   These values are used to compensate the high/low level comparator thresholds
   for the internal temperature dependence of the internal monitor path.

   The initial values are evaluated during calibration at a single temperature.
   During operation, the values are continuously re-calibrated
   (update related to the calibrated dcal_ref_p0/1) to compensate for
   temperature dependencies of the monitoring path (MPD/BFD) (uses dref_p0/1).

   Legend:
   - d: This is a digital codeword, not a physical value.
   - p0: Selects the logical low level.
   - p1: Selects the logical high level.
   - ref: This is related to the reference temperature
          (at factory calibration).
   - cal: This is related to the calibration current.
*/
struct optic_refcw_set {
	/** Transmit power level.
	    Selects to which of the power levels the data values shall
	    correspond. */
	enum optic_powerlevel powerlevel;
	/** Digital code word, measured with the internal calibration current
	    applied (1 mA or 100 uA), for a logical low level. */
	int32_t dcal_ref_p0;
	/** Digital code word, measured with the internal calibration current
	    applied (1 mA or 100 uA), for a logical high level. */
	int32_t dcal_ref_p1;
	/** Digital code word for a logical high level. */
	int32_t dref_p0;
	/** Digital code word for a logical low level. */
	int32_t dref_p1;
} __PACKED__;

/** Laser reference codeword get_in. */
struct optic_refcw_get_in {
	/** Transmit power level. */
	enum optic_powerlevel powerlevel;
} __PACKED__;

/** Laser reference codeword get_out. */
struct optic_refcw_get_out {
	/** DcalrefP0 at Tref */
	int32_t dcal_ref_p0;
	/** DcalrefP1 at Tref */
	int32_t dcal_ref_p1;
	/** DrefP0 */
	int32_t dref_p0;
	/** DrefP1 */
	int32_t dref_p1;
	/** Data quality flag. */
	enum optic_quality quality;
} __PACKED__;

/** Laser reference codeword get. */
union optic_refcw_get {
	/** Input value. */
	struct optic_refcw_get_in in;
	/** Output value. */
	struct optic_refcw_get_out out;
};

/** Laser reference codeword for debug. */
struct optic_dbg_refcw {
	/** DcalrefP0 at Tref */
	int32_t dcal_ref_p0;
	/** DcalrefP1 at Tref */
	int32_t dcal_ref_p1;
	/** DrefP0 */
	int32_t dref_p0;
	/** DrefP1 */
	int32_t dref_p1;
} __PACKED__;

/** MPD TIA offset value. Used by \ref FIO_CAL_MPD_DBG_TIA_OFFSET_SET */
struct optic_tia_offset_set {
	/** Gainbank: power level0..2 + global */
	enum optic_gainbank gainbank;
	/** Coarse offset (offset DAC) */
	int16_t mpd_offset_coarse;
	/** Fine offset (offset DAC) */
	int16_t mpd_offset_fine;
	/*@* 999o / #204 — +0x08 the P0 level-DAC delta pair.  ⚠ THESE TWO WERE ABSENT AND THE
	    PAYLOAD WAS 12 BYTES WHERE THE ORACLE DECLARES 16, so this ioctl's _IOC_SIZE differed
	    from stock's and there was NO WAY for userland to deliver a P0 delta at all.
	    The oracle's field order is coarse · fine · P0coarse · P0fine · P1coarse · P1fine,
	    so the pair goes HERE — before the P1 pair, not appended.
	    Evidence: CAL_TABLE_34_67_WIRE_LAYOUT_2026-08-13.md slot 34. */
	int16_t delta_offset_p0_coarse;
	int16_t delta_offset_p0_fine;
	/** Coarse offset (level 1 DAC delta) */
	int16_t delta_offset_p1_coarse;
	/** Fine offset (level 1 DAC delta) */
	int16_t delta_offset_p1_fine;
} __PACKED__;

/** MPD TIA gain input value. */
struct optic_tia_offset_get_in {
	/** Gainbank: power level0..2 + global */
	enum optic_gainbank gainbank;
} __PACKED__;

/** MPD TIA offset output value. */
struct optic_tia_offset_get_out {
	/** Coarse offset (offset DAC) */
	int16_t mpd_offset_coarse;
	/** Fine offset (offset DAC) */
	int16_t mpd_offset_fine;
	/*@* 999o / #204 — +0x04 the P0 level-DAC delta pair.  ⚠ THESE TWO WERE ABSENT AND THE
	    PAYLOAD WAS 8 BYTES WHERE THE ORACLE DECLARES 12, so this ioctl's _IOC_SIZE differed
	    from stock's and there was NO WAY for userland to deliver a P0 delta at all.
	    The oracle's field order is coarse · fine · P0coarse · P0fine · P1coarse · P1fine,
	    so the pair goes HERE — before the P1 pair, not appended.
	    Evidence: CAL_TABLE_34_67_WIRE_LAYOUT_2026-08-13.md slot 35. */
	int16_t delta_offset_p0_coarse;
	int16_t delta_offset_p0_fine;
	/** Coarse offset (level 1 DAC delta) */
	int16_t delta_offset_p1_coarse;
	/** Fine offset (level 1 DAC delta) */
	int16_t delta_offset_p1_fine;
} __PACKED__;

/** MPD TIA offset value. Used by \ref FIO_CAL_MPD_DBG_TIA_OFFSET_GET */
union optic_tia_offset_get {
   /** MPD TIA offset input value. */
	struct optic_tia_offset_get_in in;
   /** MPD TIA offset output value. */
	struct optic_tia_offset_get_out out;
};

/** MPD TIA offset value. Used by \ref FIO_CAL_MPD_DBG_TIA_OFFSET_SET,
   \ref FIO_CAL_MPD_DBG_TIA_OFFSET_GET */
struct optic_dbg_tia_offset {
	/** Coarse offset (offset DAC) */
	int16_t mpd_offset_coarse;
	/** Fine offset (offset DAC) */
	int16_t mpd_offset_fine;
	/*@* 999o / #204 — +0x04 the P0 level-DAC delta pair.  ⚠ THESE TWO WERE ABSENT AND THE
	    PAYLOAD WAS 8 BYTES WHERE THE ORACLE DECLARES 12, so this ioctl's _IOC_SIZE differed
	    from stock's and there was NO WAY for userland to deliver a P0 delta at all.
	    The oracle's field order is coarse · fine · P0coarse · P0fine · P1coarse · P1fine,
	    so the pair goes HERE — before the P1 pair, not appended.
	    Evidence: CAL_TABLE_34_67_WIRE_LAYOUT_2026-08-13.md slot 36 and 37 (one struct serves both). */
	int16_t delta_offset_p0_coarse;
	int16_t delta_offset_p0_fine;
	/** Coarse offset (level 1 DAC delta) */
	int16_t delta_offset_p1_coarse;
	/** Fine offset (level 1 DAC delta) */
	int16_t delta_offset_p1_fine;
} __PACKED__;


/** MPD "zero" or "one" level. Used by \ref FIO_CAL_MPD_LEVEL_SET */
struct optic_level_set {
	/** MPD level selection.
	    - 0: "zero" level.
	    - 1: "one" level. */
	uint8_t level_select;
	/*@* +0x01 codeword P0/P1 target, << OPTIC_FLOAT2INTSHIFT_DREF. Renamed from 4.5.0's
	    `level_value` to the 7.5.1 name (#192, patch 930).
	    ⚠ The struct is 5 bytes and that is ONLY possible PACKED — natural alignment would
	    put this at +4 and make sizeof 8. It is the cleanest single proof that this header
	    uses packed payload structs, so do not "tidy" the __PACKED__ away.
	    ⚠ Only the LOW 16 BITS reach ctrl: the oracle stores `sh $2,0x5b0($16)` (level 0,
	    in a delay slot ⇒ unconditional) / `sh $2,0x5b2($16)` (level 1). Our backing store
	    is still int32_t — see the note in cal_mpd_level_set. */
	int32_t mpd_target;
} __PACKED__;

/** MPD level input value. */
struct optic_level_get_in {
	/** MPD level selection.
	    - 0: "zero" level.
	    - 1: "one" level. */
	uint8_t level_select;
} __PACKED__;

/** MPD level output value. */
/*@* 7.5.1 FIO_CAL_MPD_LEVEL_GET output — slot 40, size_out **12** (#192, patch 930).
    🔴 OURS WAS 6 BYTES. The oracle declares 12 and writes all 12, so stock userland reading
    this verb got the first 6 bytes and garbage/short data for the rest — a real wire-ABI
    defect of the #186 class, and `optic_wire_check` has been reporting it as
    "cal_function_table[40] ours 1/6 vs ORACLE 1/12" the whole time.
    ⚠⚠ `__PACKED__` IS LOAD-BEARING HERE, NOT COSMETIC. 12 bytes is ONLY achievable packed;
    unpacked this struct is 16 and THREE OF FOUR FIELDS MOVE. The oracle proves the packed
    offsets directly: it stores mpd_target with `swl $4,0x2($6)` + `swr $4,0x5($6)` and
    mpd_actual with `swl 0x6` + `swr 0x9` — a compiler that believed the field 4-aligned
    would have emitted a plain `sw`. Independently confirmed by the CLI wrapper's read-back
    (`lhu 0x20` / `lwl 0x22`+`lwr 0x25` / `lwl 0x26`+`lwr 0x29` / `lh 0x2a`).
    ⚠ mpd_target and mpd_actual are 32-bit ON THE WIRE but 16-bit IN ctrl, SIGN-EXTENDED on
    the way out (`lh`, not `lhu`). Zero-extending turns a negative target into +65xxx.
    ⭐ The signedness of all four is fixed independently of the loads by the oracle's own dump
    format `errorcode=%d gain_correction=%hu mpd_target=%d mpd_actual=%d variation=%hd`. */
struct optic_level_get_out {
	/** +0x00 P0/P1 gain correction factor (<< OPTIC_FLOAT2INTSHIFT_CORRFACTOR), `%hu` */
	uint16_t gain_correction;
	/*@* +0x02 codeword P0/P1 target, << OPTIC_FLOAT2INTSHIFT_DREF. `%d`, sign-extended
	    from the 16-bit ctrl+0x5b0/0x5b2. Renamed from 4.5.0's `level_value`. */
	int32_t mpd_target;
	/*@* +0x06 measured MPD level, `%d`, sign-extended from ctrl+0x5b4/0x5b6.
	    ⚠ Always 0 — its only oracle writer is ORACLE-DEAD; see drv_optic_common.h. */
	int32_t mpd_actual;
	/*@* +0x0a MPD current variation, `%hd`, from ctrl+0x548/0x54a.
	    ⚠ Always 0, same reason. */
	int16_t variation;
} __PACKED__;

/** MPD "zero" or "one" level. Used by \ref FIO_CAL_MPD_LEVEL_GET */
union optic_level_get {
	/** MPD level input value. */
	struct optic_level_get_in in;
	/** MPD level output value. */
	struct optic_level_get_out out;
};

/** MPD level finding with or without offset cancelation.
    Used by \ref FIO_CAL_MPD_LEVEL_FIND */
struct optic_level_find_in {
	/*@* Run optic_mpd_ota_calibration() first.  BOOLEAN, but FOUR BYTES on the wire
	    (7.5.1 `lwl $2,0x0($5)` / `lwr $2,0x3($5)` @0x11eb4/0x11ec0, tested with
	    `beqz $2,0x11ed8`). */
	uint32_t offset_cancellation;
	/** TIA input select, forwarded to optic_mpd_actual_levels' arg2.  7.5.1 names the
	    values in its own usage[] text: OPTIC_TIA_MPD = 0, OPTIC_TIA_OPEN = 1,
	    OPTIC_TIA_100UA = 2, OPTIC_TIA_1MA = 3, OPTIC_TIA_CONFIG = 0xFF.
	    ⚠ 0xFF IS DOCUMENTED BUT NOT IMPLEMENTED on this path — it is truncated to the
	      2-bit hardware mux by optic_ll_mpd_bfd_calibration_set (`sll 3` + `andi 0x18`).
	      Do NOT add a 0xFF case; that would be a divergence, not a completion. */
	uint32_t tia_input;
	/** Burst/loop mode, forwarded to optic_mpd_actual_levels' arg3 and validated THERE
	    by optic_ll_set_calibration_mode: {0,1,2} accepted, anything else -> -4001.
	    ⚠ 7.5.1 declares an enum here but enumerates NO value names anywhere in its
	      .rodata — do not invent them. */
	uint32_t burst;
} __PACKED__;

/** MPD level finding with or without offset cancelation.
    Used by \ref FIO_CAL_MPD_LEVEL_FIND */
struct optic_level_find_out {
	/** P0, coarse level * c/f-ratio + fine level.
	    If the P0 level was not selected for calibration
	    (calibrate_p0 = false), a value of 0x8000 is returned in this
	    variable, indicating this to be invalid. */
	int16_t level_p0;
	/** P1, coarse level * c/f-ratio + fine level.
	    If the P1 level was not selected for calibration
	    (calibrate_p1 = false), a value of 0x8000 is returned in this
	    variable, indicating this to be invalid. */
	int16_t level_p1;
} __PACKED__;

/** MPD "zero" or "one" level. Used by \ref FIO_CAL_MPD_LEVEL_FIND */
union optic_level_find {
	/** MPD level input value. */
	struct optic_level_find_in in;
	/** MPD level output value. */
	struct optic_level_find_out out;
};

/** 999z — MPD target-level calibration input.  Used by \ref FIO_CAL_TARGET_LEVEL_FIND
   (oracle cal slot 61).  All four fields are UNSIGNED (`%hu`). */
struct optic_target_level_find_in {
	/** Bias current [mA] << \ref OPTIC_FLOAT2INTSHIFT_CURRENT. */
	uint16_t bias_current;
	/** Modulation current [mA] << \ref OPTIC_FLOAT2INTSHIFT_CURRENT. */
	uint16_t mod_current;
	/** Bias target level. */
	uint16_t bias_target;
	/** Modulation target level. */
	uint16_t mod_target;
} __PACKED__;

/** 999z — MPD target-level calibration.  Used by \ref FIO_CAL_TARGET_LEVEL_FIND.
   ⭐ The OUT half is `struct optic_level_find_out`, shared VERBATIM with
     \ref FIO_CAL_MPD_LEVEL_FIND (slot 41): same 4 bytes, same "0x8000 is invalid" contract.
     Both OUT fields are SIGNED int16_t while all four IN fields are unsigned.
   ⚠ THIS IS WHY THE DECLARATION SITS HERE and not with the gain-correction types: it embeds
     optic_level_find_out, so it must come after it.
   ⚠ The union is 8 bytes = max(8, 4), which is what slot 61's _IOWR id encodes — the macro
     MUST take the UNION, not the out-struct, or the id encodes 4 and stock will not match. */
union optic_target_level_find {
	/** input value. */
	struct optic_target_level_find_in in;
	/** output value. */
	struct optic_level_find_out out;
};

/** MPD coarse/fine-ratio triple, one ioctl payload shared by three verbs.
    Used as the OUTPUT of \ref FIO_CAL_CFRATIO_GET (slot 55) and
    \ref FIO_CAL_DBG_CFRATIO_GET (slot 57), and as the INPUT of
    \ref FIO_CAL_DBG_CFRATIO_SET (slot 56).
    999za — WIDENED 4 B -> 6 B and the two old members RENAMED. Ours was the 4.5.0
      ancestor {ratio_p0, ratio_p1}: two fields where the oracle has three, and at the
      WRONG wire offsets (the oracle's p0/p1 sit at +2/+4, not +0/+2), so even the two
      we already had were misplaced on the wire.
    ⭐ ONE declaration on purpose: the oracle shares a single sprintf format string
      ($LC25,.rodata.str1.4+0x3bc4) between slots 55 and 57, which is its own evidence
      that one struct backs all three. Three identical declarations is how a payload
      drifts apart later.
    ⚠ `errorcode` is NOT a member — it is the handler's return value at arg+0 of the
      12-byte ioctl header and is not counted in size_in/size_out. */ /*@ #186 */
struct optic_cfratio {
	/** MPD OTA offset DAC coarse/fine ratio
	    << \ref OPTIC_FLOAT2INTSHIFT_COARSEFINERATIO */
	uint16_t coarse_fine_ratio_mpd;
	/** Coarse/fine ratio for
	    P0 << \ref OPTIC_FLOAT2INTSHIFT_COARSEFINERATIO */
	uint16_t coarse_fine_ratio_p0;
	/** Coarse/fine ratio for
	    P1 << \ref OPTIC_FLOAT2INTSHIFT_COARSEFINERATIO */
	uint16_t coarse_fine_ratio_p1;
} __PACKED__;

/*@* MPD coarse/fine-ratio, per transmit power level. Used by \ref FIO_CAL_CFRATIO_SET.
    ⚠ The power level is taken FROM THE WIRE, not from calibrate.powerlevel: the oracle
      loads wire bytes 0..3 as an unaligned uint32_t (@0x108e8 `lwl $2,0x0($5)` +
      @0x108f4 `lwr $2,0x3($5)`) and indexes ctrl+0x514 / 0x51a / 0x520 with
      `sll $3,$2,1` / `addu $3,$4,$3`.
    ⭐ The member is named `pl`, MEASURED from the oracle's own usage[] text
      ("- enum optic_powerlevel pl"), not inferred — and it matches 999z's
      struct optic_gain_correction_set.pl. */
struct optic_cfratio_set {
	/** Transmit power level to program (OPTIC_POWERLEVEL_0/1/2). */
	enum optic_powerlevel pl;
	/** MPD OTA offset DAC coarse/fine ratio
	    << \ref OPTIC_FLOAT2INTSHIFT_COARSEFINERATIO */
	uint16_t coarse_fine_ratio_mpd;
	/** Coarse/fine ratio for
	    P0 << \ref OPTIC_FLOAT2INTSHIFT_COARSEFINERATIO */
	uint16_t coarse_fine_ratio_p0;
	/** Coarse/fine ratio for
	    P1 << \ref OPTIC_FLOAT2INTSHIFT_COARSEFINERATIO */
	uint16_t coarse_fine_ratio_p1;
} __PACKED__;

/** Transmit power level selector. Used by \ref FIO_CAL_CFRATIO_GET. */
struct optic_cfratio_get_in {
	/** Transmit power level to read back (OPTIC_POWERLEVEL_0/1/2). */
	enum optic_powerlevel pl;
} __PACKED__;

/*@* MPD coarse/fine-ratio read-back. Used by \ref FIO_CAL_CFRATIO_GET.
    🔴 THE TWO MEMBERS SHARE STORAGE, AND THAT IS NOT A CONVENIENCE — IT IS THE ABI.
      optic_ll_copy passes ONE buffer as both `in` and `out` (drv_optic_linux.c:629), so
      the handler's 6-byte output physically overwrites its own 4-byte input.  The union
      states that in the type system, and sizeof(union) == max(4,6) == 6 is exactly the
      size the oracle's _IOWR id 0xc006d037 encodes.
    ⚠ MUST be declared AFTER struct optic_cfratio — a union member has to be a COMPLETE
      type at its point of use, and a forward declaration is not enough. */
union optic_cfratio_get {
	/** power level input value. */
	struct optic_cfratio_get_in in;
	/** coarse/fine ratio output value. */
	struct optic_cfratio out;
};

/** Pre-driver settings. Used by \ref FIO_CAL_FCSI_PREDRIVER_SET and
   \ref FIO_CAL_FCSI_PREDRIVER_GET*/
struct optic_fcsi_predriver {
	/** DDC0, DDC1, BDC0, BDC1 settings
	for the currently active transmit power level */
	uint8_t dd_loadn;
	/** dd_bias_en */
	uint8_t dd_bias_en;
	/** dd_loadp */
	uint8_t dd_loadp;
	/** dd_cm_load */
	uint8_t dd_cm_load;
	/** bd_loadn */
	uint8_t bd_loadn;
	/** bd_bias_en */
	uint8_t bd_bias_en;
	/** bd_loadp */
	uint8_t bd_loadp;
	/** bd_cm_load */
	uint8_t bd_cm_load;
} __PACKED__;

/** Bit delay of the laser. Used by \ref FIO_CAL_LASERDELAY_SET and
   \ref FIO_CAL_LASERDELAY_GET */
struct optic_laserdelay {
   /** Laser minor delay. */
	uint8_t bitdelay;
} __PACKED__;

/** Dark correction factor. Used by \ref FIO_CAL_MM_DARK_CORR_SET and
    \ref FIO_CAL_MM_DARK_CORR_GET. */
struct optic_rssi_1490_dark {
	/** Correction factor, - [ <<  \ref OPTIC_FLOAT2INTSHIFT_CORRFACTOR]. */
	uint16_t corr_factor;
} __PACKED__;

/** OPTIC fuse parameters */
struct optic_fusing {
	/** Internal fusing structure format identification. */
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
	/** FBS0.STATUS.FUSE1.OFFSET1V0DCDC, 4 bit */
	int8_t offset_dcdc_core;
	/** FBS0.STATUS.FUSE1.GAIN1V0DCDC, 6 bit */
	uint8_t gain_dcdc_core;
	/** FBS0.STATUS.FUSE1.OFFSETAPDDCDC, 4 bit */
	int8_t offset_dcdc_apd;
	/** FBS0.STATUS.FUSE1.GAINAPDDCDC, 6 bit */
	uint8_t gain_dcdc_apd;
} __PACKED__;

/** Power save mode activation */
struct optic_powersave {
   /** Activation status. */
	enum optic_activation powersave;
} __PACKED__;

/** Tscal_ref factor. Used by \ref FIO_CAL_TSCALREF_SET and
    \ref FIO_CAL_TSCALREF_GET. */
struct optic_tscalref {
	/** tscal_ref << OPTIC_FLOAT2INTSHIFT_TSCALREF */

	uint16_t tscal_ref; /** @test \ref test SWIG */
} __PACKED__;

/** RSSI 1490 nm measuring input data. */
struct optic_measure_rssi_1490_get_in {
   /** Number. */
	uint8_t number;
   /** Data. */
	uint16_t *p_data;
} __PACKED__;

/** RSSI 1490 nm measuring output data. */
struct optic_measure_rssi_1490_get_out {
	/** Average value. */
	uint16_t average;
	/** sign flag */
/*@ #FAITHFUL-999zzzzf4 -- the ours-only `is_positive' byte is DELETED, taking this payload
   from 3 bytes to the oracle's 2.  cal_function_table[47] declares size_out = sizeof(this
   struct) and optic_ll_copy copies exactly that many bytes, so the extra byte was a 1-byte
   OVER-write into stock userland's 2-byte buffer.
   THE ORACLE'S OWN usage[] BLOCK IS THE WHOLE ARGUMENT, quoted verbatim from .rodata:
     'Long Form: cal_measure_rssi_1490_get\nShort Form: calmr1490\n\nInput Parameter\n
      - uint8_t number\n\nOutput Parameter\n- enum optic_errorcode errorcode\n
      - uint16_t measure_buffer\n\n'
   One output member, `uint16_t measure_buffer', 2 bytes.  `errorcode' is NOT a payload field
   -- it is delivered in the 12-byte exchange header at arg+0x00 (W76 SS6.2), so it reserves
   no space here.  W77 SS8 independently decodes the store as a big-endian u16 at +0x00,
   written as two `sb's, with NOTHING at +0x02.
   FOURTH INSTANCE OF THE SAME 4.5.0 INVENTION: `is_positive' was already deleted from three
   other payloads by 999zzzf / 999zzzg / 999zzzh, and in one of those the store was writing
   OUT OF BOUNDS (see drv_optic_mm.c's #FAITHFUL-999zzzg note).  The oracle has no such member
   anywhere: a whole-module string sweep finds zero occurrences of `is_positive'.
   WHERE THE SIGN GOES: nowhere, and that is stock's behaviour too -- `average' is computed
   from abs(sum), so 7.5.1 reports the MAGNITUDE and drops the sign.  Unlike the three earlier
   deletions there is no internal twin to keep here, because the oracle keeps none; adding one
   would be storage 7.5.1 does not have.  The per-sample values still reach the caller
   unchanged through param_in->p_data[].
   NAMING, noted and deliberately NOT changed: the oracle calls this member `measure_buffer'
   and we call it `average'.  The ABI is the LAYOUT, not the identifier, and renaming it would
   touch consumers for zero behavioural gain. */
} __PACKED__;

/** MPD "zero" or "one" level. Used by \ref FIO_CAL_MPD_LEVEL_GET */
union optic_measure_rssi_1490_get {
   /** MPD level input value. */
	struct optic_measure_rssi_1490_get_in in;
   /** MPD level output value. */
	struct optic_measure_rssi_1490_get_out out;
};

/** RX offset, Used by \ref FIO_CAL_RX_OFFSET_SET and
    \ref FIO_CAL_RX_OFFSET_GET */
struct optic_rx_offset {
	uint16_t rx_offset;
} __PACKED__;


/**
   Enable debug mode. Automatic recalibration is stopped.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_CAL_DEBUG_ENABLE _IO(OPTIC_CAL_MAGIC, 0)

/**
   Disable the debug mode. Automatic recalibration is activated, calibration
   values are restored, according to the selected transmit power level.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_CAL_DEBUG_DISABLE _IO(OPTIC_CAL_MAGIC, 1)

/**
   Enable the Measurement Module (MM) background cycle.
   The Measurement Module performs continuous cyclic
   measurements on the configured measurement channels.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_CAL_MM_ENABLE _IO(OPTIC_CAL_MAGIC, 2)

/**
   Disable the Measurement Module (MM) background cycle.
   Continuous cyclic measurement is stopped.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_CAL_MM_DISABLE _IO(OPTIC_CAL_MAGIC, 3)

/**
   Returns the selected debug mode setting.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_CAL_DEBUG_STATUS_GET _IOR(OPTIC_CAL_MAGIC, 4, struct optic_debug_status )

/**
   Read the laser's age time (in seconds) from the transmission counter
   (laser active sending time).

   \param optic_timestamp Pointer to \ref optic_timestamp.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_CAL_LASER_AGE_GET _IOR(OPTIC_CAL_MAGIC, 5, struct optic_timestamp )

/**
   Set a Ith/SE tupel for a specified temperature
   (laser threshold current and laser slope efficiency).

   \param optic_laserref_set Pointer to \ref optic_laserref_set.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_CAL_LASERREF_TABLE_SET _IOW(OPTIC_CAL_MAGIC, 6, struct optic_laserref_set )

/**
   Read back the Ith/SE tupel of a specified temperature
   (laser threshold current and laser slope efficiency).

   \param optic_laserref_get Pointer to \ref optic_laserref_get.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_CAL_LASERREF_TABLE_GET _IOWR(OPTIC_CAL_MAGIC, 7, union optic_laserref_get )

/**
   Set a Ibias/Imod tupel for a specified temperature and for active power level
   (laser bias and modulation currents).

   \param optic_ibiasimod_set Pointer to \ref optic_ibiasimod_set.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_CAL_IBIASIMOD_TABLE_SET _IOW(OPTIC_CAL_MAGIC, 8, struct optic_ibiasimod_set )

/**
   Read back the Ibias/Imod tupel of a specified temperature and
   the active transmit power level (laser bias and modulation currents).

   \param optic_ibiasimod_get Pointer to \ref optic_ibiasimod_get.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_CAL_IBIASIMOD_TABLE_GET _IOWR(OPTIC_CAL_MAGIC, 9, union optic_ibiasimod_get )

/**
   Set an APD voltage value (Vapd) for a specified temperature.

   \param optic_vapd_set Pointer to \ref optic_vapd_set.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_CAL_VAPD_TABLE_SET _IOW(OPTIC_CAL_MAGIC, 10, struct optic_vapd_set )

/**
   Read back the APD voltage value (Vapd) of a specified temperature.

   \param optic_vapd_get Pointer to \ref optic_vapd_get.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_CAL_VAPD_TABLE_GET _IOWR(OPTIC_CAL_MAGIC, 11, union optic_vapd_get )

/**
   Set a correction factor for a specified temperature in specified table.

   \param optic_corr_set Pointer to \ref optic_corr_set.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_CAL_CORR_TABLE_SET _IOW(OPTIC_CAL_MAGIC, 12, struct optic_corr_set )

/**
   Read back the correction factor of a specified table and a
   specified temperature.

   \param optic_corr_get Pointer to \ref optic_corr_get.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_CAL_CORR_TABLE_GET _IOWR(OPTIC_CAL_MAGIC, 13, union optic_corr_get )

/**
   Set a corrected temperature for a specified nominal (measured) temperature.

   \param optic_tcorrext_set Pointer to \ref optic_tcorrext_set.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_CAL_TCORREXT_TABLE_SET _IOW(OPTIC_CAL_MAGIC, 14, struct optic_tcorrext_set )

/**
   Read back the corrected temperature of a specified nominal (measured)
   temperature.

   \param optic_tcorrext_get Pointer to \ref optic_tcorrext_get.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_CAL_TCORREXT_TABLE_GET _IOWR(OPTIC_CAL_MAGIC, 15, union optic_tcorrext_get )

/**
   Set the laser bias current value (Ibias) directly to hardware.

   \param optic_bias Pointer to \ref optic_bias.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_CAL_INIT_BIAS_CURRENT_SET _IOW(OPTIC_CAL_MAGIC, 16, struct optic_bias )

/**
   Read the laser bias current value (Ibias) directly from hardware.

   \param optic_bias Pointer to \ref optic_bias.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_CAL_INIT_BIAS_CURRENT_GET _IOR(OPTIC_CAL_MAGIC, 17, struct optic_bias )

/**
   Set the laser modulation current value (Imod) directly to hardware.

   \param optic_mod Pointer to \ref optic_mod.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_CAL_INIT_MOD_CURRENT_SET _IOW(OPTIC_CAL_MAGIC, 18, struct optic_mod )

/**
   Read the laser modulation current value (Imod) directly from hardware.

   \param optic_mod Pointer to \ref optic_mod.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_CAL_INIT_MOD_CURRENT_GET _IOR(OPTIC_CAL_MAGIC, 19, struct optic_mod )

/**
   Read the "abias" value directly from hardware.

   \param optic_bias Pointer to \ref optic_bias.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_CAL_ACT_BIAS_CURRENT_GET _IOR(OPTIC_CAL_MAGIC, 20, struct optic_bias )

/**
   Read the "amod" value directly from hardware.

   \param optic_mod Pointer to \ref optic_mod.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_CAL_ACT_MOD_CURRENT_GET _IOR(OPTIC_CAL_MAGIC, 21, struct optic_mod )

/**
   Set the TIA gain for the specified power level or globally.

   \param optic_gain_set Pointer to \ref optic_gain_set.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_CAL_MPD_GAIN_SET _IOW(OPTIC_CAL_MAGIC, 22, struct optic_gain_set )

/**
   Reads TIA gain of the specified power level or the globally used value.

   \param optic_gain_get Pointer to \ref optic_gain_get.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_CAL_MPD_GAIN_GET _IOWR(OPTIC_CAL_MAGIC, 23, union optic_gain_get )

/**
   Set the TIA gain for the debug mode.

   \param optic_dbg_gain Pointer to \ref optic_dbg_gain.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_CAL_MPD_DBG_GAIN_SET _IOW(OPTIC_CAL_MAGIC, 24, struct optic_dbg_gain )

/**
   Read the TIA gain of the debug mode.

   \param optic_dbg_gain Pointer to \ref optic_dbg_gain.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_CAL_MPD_DBG_GAIN_GET _IOR(OPTIC_CAL_MAGIC, 25, struct optic_dbg_gain )

/**
   Set the calibration current for the specified power level or globally.

   \param optic_cal_set Pointer to \ref optic_cal_set.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_CAL_MPD_CAL_CURRENT_SET _IOW(OPTIC_CAL_MAGIC, 26, struct optic_cal_set )

/**
   Read the calibration current of the specified power level or the globally
   used value.

   \param optic_cal_get Pointer to \ref optic_cal_get.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_CAL_MPD_CAL_CURRENT_GET _IOWR(OPTIC_CAL_MAGIC, 27, union optic_cal_get )

/**
   Set the calibration current for the debug mode.

   \param optic_dbg_cal Pointer to \ref optic_dbg_cal.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_CAL_MPD_DBG_CAL_CURRENT_SET _IOW(OPTIC_CAL_MAGIC, 28, struct optic_dbg_cal )

/**
   Read the calibration current of the debug mode.

   \param optic_dbg_cal Pointer to \ref optic_dbg_cal.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_CAL_MPD_DBG_CAL_CURRENT_GET _IOR(OPTIC_CAL_MAGIC, 29, struct optic_dbg_cal )

/**
   Set Dref P0 & P1 and Dcalref P0 & P1 for the specified power level.

   \param optic_refcw_set Pointer to \ref optic_refcw_set.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_CAL_MPD_REF_CODEWORD_SET _IOW(OPTIC_CAL_MAGIC, 30, struct optic_refcw_set )

/**
   Read Dref P0 & P1 and Dcalref P0 & P1 of the specified power level.

   \param optic_refcw_set Pointer to \ref optic_refcw_set.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_CAL_MPD_REF_CODEWORD_GET _IOWR(OPTIC_CAL_MAGIC, 31, union optic_refcw_get )

/**
   Set Dref P0 & P1 and Dcalref P0 & P1 for the debug mode.

   \param optic_dbg_refcw Pointer to \ref optic_dbg_refcw.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_CAL_MPD_DBG_REF_CODEWORD_SET _IOW(OPTIC_CAL_MAGIC, 32, struct optic_dbg_refcw )

/**
   Read Dref P0 & P1 and Dcalref P0 & P1 of the debug mode.

   \param optic_dbg_refcw Pointer to \ref optic_dbg_refcw.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_CAL_MPD_DBG_REF_CODEWORD_GET _IOR(OPTIC_CAL_MAGIC, 33, struct optic_dbg_refcw )

/**
   Set the TIA offset and p1 level delta offset for the specified
   power level / globally.

   \param optic_tia_offset_set Pointer to \ref optic_tia_offset_set.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_CAL_MPD_TIA_OFFSET_SET _IOW(OPTIC_CAL_MAGIC, 86, struct optic_tia_offset_set)

/**
   Read back the TIA offset and p1 level delta offset of the specified
   power level / globally.

   \param optic_tia_offset_get Pointer to \ref optic_tia_offset_get.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_CAL_MPD_TIA_OFFSET_GET _IOWR(OPTIC_CAL_MAGIC, 85, union optic_tia_offset_get)

/**
   Set the TIA offset and p1 level delta offset for the debug mode.

   \param optic_dbg_tia_offset Pointer to \ref optic_dbg_tia_offset.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_CAL_MPD_DBG_TIA_OFFSET_SET _IOW(OPTIC_CAL_MAGIC, 83, struct optic_dbg_tia_offset )

/**
   Read the TIA offset and p1 level delta offset of the debug mode.

   \param optic_dbg_tia_offset Pointer to \ref optic_dbg_tia_offset.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_CAL_MPD_DBG_TIA_OFFSET_GET _IOR(OPTIC_CAL_MAGIC, 82, struct optic_dbg_tia_offset )

/**
   Start the internal driver offset cancellation, which measure TIA offset
   and p1 level delta offset for all power levels - or the debug mode
   configuration, if debug mode is activated.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_CAL_MPD_TIA_OFFSET_FIND _IO(OPTIC_CAL_MAGIC, 84 )

/**
   Set the digital codeword into P0 or P1 level DAC.

   \param optic_level_set Pointer to \ref optic_level_set.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_CAL_MPD_LEVEL_SET _IOW(OPTIC_CAL_MAGIC, 39, struct optic_level_set )

/**
   Read back the digital codeword from P0 or P1 level DAC.

   \param optic_level_get_in Pointer to \ref optic_level_get_in as input parameter.
   \param optic_level_get_out Pointer to \ref optic_level_get_out as output parameter.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_CAL_MPD_LEVEL_GET _IOWR(OPTIC_CAL_MAGIC, 40, union optic_level_get )

/**
   Start the internal driver MPD calibration, which calculates P0 or P1
   level DAC codewords. If the driver runs the MPD calibration, offset
   cancellation is always done first. Using this function, initializing offset
   cancellation is optional.

   \param optic_level_find Pointer to \ref optic_level_find.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_CAL_MPD_LEVEL_FIND _IOWR(OPTIC_CAL_MAGIC, 41, union optic_level_find )

/**
   Sets the coarse/fine ratio of the P0 and P1 level DAC.

   \param optic_cfratio Pointer to \ref optic_cfratio.
   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_CAL_MPD_CFRATIO_SET _IOW(OPTIC_CAL_MAGIC, 81, struct optic_cfratio )

/**
   Read back the coarse/fine ratio of the P0 and P1 level DAC.

   \param optic_cfratio Pointer to \ref optic_cfratio.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_CAL_MPD_CFRATIO_GET _IOR(OPTIC_CAL_MAGIC, 80, struct optic_cfratio )

/**
   Start the internal driver coarse/fine ratio calculation for P0 and P1.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_CAL_MPD_CFRATIO_FIND _IO(OPTIC_CAL_MAGIC, 79 )

/**
   Set the powersave mode.

   \param optic_powersave Pointer to \ref optic_powersave.
   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_CAL_MPD_POWERSAVE_SET _IOW(OPTIC_CAL_MAGIC, 42, struct optic_powersave )

/**
   Reads back the powersave mode.

   \param optic_powersave Pointer to \ref optic_powersave.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_CAL_MPD_POWERSAVE_GET _IOR(OPTIC_CAL_MAGIC, 43, struct optic_powersave )

/**
   Sets the fcsi predriver setting directly into hardware.

   \param optic_fcsi_predriver Pointer to \ref optic_fcsi_predriver.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_CAL_FCSI_PREDRIVER_SET _IOW(OPTIC_CAL_MAGIC, 73, struct optic_fcsi_predriver )

/**
   Reads back the fcsi predriver setting directly from hardware.

   \param optic_fcsi_predriver Pointer to \ref optic_fcsi_predriver.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_CAL_FCSI_PREDRIVER_GET _IOR(OPTIC_CAL_MAGIC, 72, struct optic_fcsi_predriver )

/**
   Sets the DCDC APD voltage. Duty Cycle Saturation is calculated automatically.

   \param optic_voltage Pointer to \ref optic_voltage.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_CAL_DCDC_APD_VOLTAGE_SET _IOW(OPTIC_CAL_MAGIC, 44, struct optic_voltage )

/**
   Reads back the DCDC APD voltage.

   \param optic_voltage Pointer to \ref optic_voltage.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_CAL_DCDC_APD_VOLTAGE_GET _IOR(OPTIC_CAL_MAGIC, 45, struct optic_voltage )

/**
   Sets the DCDC CORE voltage. Duty Cycle Saturation is calculated automatically.

   \param optic_voltage Pointer to \ref optic_voltage.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_CAL_DCDC_CORE_VOLTAGE_SET _IOW(OPTIC_CAL_MAGIC, 69, struct optic_voltage )

/**
   Reads back the DCDC CORE voltage.

   \param optic_voltage Pointer to \ref optic_voltage.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_CAL_DCDC_CORE_VOLTAGE_GET _IOR(OPTIC_CAL_MAGIC, 68, struct optic_voltage )

/**
   Sets the DCDC DDR voltage. Duty Cycle Saturation is calculated automatically.

   \param optic_voltage Pointer to \ref optic_voltage.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_CAL_DCDC_DDR_VOLTAGE_SET _IOW(OPTIC_CAL_MAGIC, 71, struct optic_voltage )

/**
   Reads back the DCDC DDR voltage.

   \param optic_voltage Pointer to \ref optic_voltage.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_CAL_DCDC_DDR_VOLTAGE_GET _IOR(OPTIC_CAL_MAGIC, 70, struct optic_voltage )

/**
   Set the bit delay for the laser transmission signal.

   \param optic_laserdelay Pointer to \ref optic_laserdelay.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_CAL_LASERDELAY_SET _IOW(OPTIC_CAL_MAGIC, 75, struct optic_laserdelay )

/**
   Read the bit delay for the laser transmission signal.

   \param optic_laserdelay Pointer to \ref optic_laserdelay.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_CAL_LASERDELAY_GET _IOR(OPTIC_CAL_MAGIC, 74, struct optic_laserdelay )

/**
   Set the RSSI 1490 dark correction factor.

   \param optic_rssi_1490_dark Pointer to \ref optic_rssi_1490_dark.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_CAL_MM_DARK_CORR_SET _IOW(OPTIC_CAL_MAGIC, 78, struct optic_rssi_1490_dark )

/**
   Read the RSSI 1490 dark correction factor.

   \param optic_rssi_1490_dark Pointer to \ref optic_rssi_1490_dark.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_CAL_MM_DARK_CORR_GET _IOR(OPTIC_CAL_MAGIC, 77, struct optic_rssi_1490_dark )

/**
   (Re)calculate the RSSI 1490 dark correction factor.


   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_CAL_MM_DARK_CORR_FIND _IO(OPTIC_CAL_MAGIC, 76 )

/**
   Read fusing informations.

   \param optic_fusing Pointer to \ref optic_fusing.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_CAL_FUSES_GET _IOR(OPTIC_CAL_MAGIC, 46, struct optic_fusing)

/**
   Write Tscal ref value.

   \param optic_tscalref Pointer to \ref optic_tscalref.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_CAL_TSCALREF_SET _IOW(OPTIC_CAL_MAGIC, 88, struct optic_tscalref)

/**
   Read Tscal ref value.

   \param optic_tscalref Pointer to \ref optic_tscalref.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_CAL_TSCALREF_GET _IOR(OPTIC_CAL_MAGIC, 87, struct optic_tscalref)

/**
   Read measurement values for RSSI 1490 in a exclusive mode.

   \param optic_measure_rssi Pointer to \ref optic_measure_rssi.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_CAL_MEASURE_RSSI_1490_GET _IOWR(OPTIC_CAL_MAGIC, 47, union optic_measure_rssi_1490_get)

/**
   Read current offset.

   \param optic_current_fine Pointer to \ref optic_current_fine.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_CAL_CURRENT_OFFSET_GET _IOR(OPTIC_CAL_MAGIC, 48, struct optic_current_fine)

/**
   Set RX offset.

   \param optic_rx_offset Pointer to \ref optic_rx_offset.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_CAL_RX_OFFSET_SET _IOW(OPTIC_CAL_MAGIC, 49, struct optic_rx_offset)

/**
   Reads RX offset.

   \param optic_rx_offset Pointer to \ref optic_rx_offset.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_CAL_RX_OFFSET_GET _IOR(OPTIC_CAL_MAGIC, 50, struct optic_rx_offset)

/**
   Starts RX offset cancellation.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_CAL_RX_OFFSET_FIND _IO(OPTIC_CAL_MAGIC, 51)

/*@ ─────────────────────────────────────────────────────────────────────────────────────
   999za / #209 — THE 21 ids THE ORACLE HAS AT 34-38 AND 52-67 AND WE DID NOT.

   ⭐ Seven of the 21 are RENAMES, not new verbs: 34-38 are the tia_offset -> offset
     family with payloads UNCHANGED, and 54/55 are cfratio with a NEW payload and (for
     55) a NEW arity.  The seven old names are parked above at NR 80-86.
   ⭐ Every `_IOWR` slot takes the UNION so the encoded size is max(size_in, size_out)
     with no hand-written number anywhere.
   ⚠ The names are the oracle's own, MEASURED from its usage[] strings — not guessed.
   ───────────────────────────────────────────────────────────────────────────────────── */

/** Set the MPD OTA offset DAC coarse/fine offsets for one gain bank.  Oracle slot 34.  16/0. */
#define FIO_CAL_MPD_OFFSET_SET _IOW(OPTIC_CAL_MAGIC, 34, struct optic_tia_offset_set)
/** Read back the MPD OTA offset DAC offsets for one gain bank.  Oracle slot 35.  4/12. */
#define FIO_CAL_MPD_OFFSET_GET _IOWR(OPTIC_CAL_MAGIC, 35, union optic_tia_offset_get)
/** Set the DEBUG MPD offset shadows.  Oracle slot 36.  12/0. */
#define FIO_CAL_MPD_DBG_OFFSET_SET _IOW(OPTIC_CAL_MAGIC, 36, struct optic_dbg_tia_offset )
/** Read back the DEBUG MPD offset shadows.  Oracle slot 37.  0/12. */
#define FIO_CAL_MPD_DBG_OFFSET_GET _IOR(OPTIC_CAL_MAGIC, 37, struct optic_dbg_tia_offset )
/** Start the internal MPD offset search.  Oracle slot 38.  0/0. */
#define FIO_CAL_MPD_OFFSET_FIND _IO(OPTIC_CAL_MAGIC, 38 )
/** Set the five MPD trimming values.  Oracle slot 52.  20/0. */
#define FIO_CAL_MPD_TRIMMING_SET _IOW(OPTIC_CAL_MAGIC, 52, struct optic_mpd_trimming )
/** Read back the five MPD trimming values.  Oracle slot 53.  0/20. */
#define FIO_CAL_MPD_TRIMMING_GET _IOR(OPTIC_CAL_MAGIC, 53, struct optic_mpd_trimming )
/** Set the coarse/fine ratio triple for one transmit power level.  Oracle slot 54.  10/0.
    id 0x800ad036 = 4<<29 | 10<<16 | 0xd0<<8 | 54. */
#define FIO_CAL_CFRATIO_SET _IOW(OPTIC_CAL_MAGIC, 54, struct optic_cfratio_set )
/** Read back the coarse/fine ratio triple for one transmit power level.  Oracle slot 55.
    4/6, id 0xc006d037 = 6<<29 | 6<<16 | 0xd0<<8 | 55.
    ⚠ _IOWR, not _IOR: the 4-byte power-level input is only copied in from userland
      because _IOC_DIR carries _IOC_WRITE (drv_optic_linux.c:620-621).  Get this wrong and
      `pl` never arrives at all. */
#define FIO_CAL_CFRATIO_GET _IOWR(OPTIC_CAL_MAGIC, 55, union optic_cfratio_get )
/** Set the DEBUG coarse/fine ratio shadows.  Oracle slot 56.  6/0, id 0x8006d038. */
#define FIO_CAL_DBG_CFRATIO_SET _IOW(OPTIC_CAL_MAGIC, 56, struct optic_cfratio )
/** Read back the DEBUG coarse/fine ratio shadows.  Oracle slot 57.  0/6, id 0x4006d039. */
#define FIO_CAL_DBG_CFRATIO_GET _IOR(OPTIC_CAL_MAGIC, 57, struct optic_cfratio )
/** Set the DEBUG MPD scale factor.  Oracle slot 58.  2/0. */
#define FIO_CAL_DBG_SCALEFACTOR_SET _IOW(OPTIC_CAL_MAGIC, 58, struct optic_dbg_scalefactor )
/** Read back the DEBUG MPD scale factor.  Oracle slot 59.  0/2. */
#define FIO_CAL_DBG_SCALEFACTOR_GET _IOR(OPTIC_CAL_MAGIC, 59, struct optic_dbg_scalefactor )
/** Set the accumulated laser age.  Oracle slot 60.  4/0. */
#define FIO_CAL_LASER_AGE_SET _IOW(OPTIC_CAL_MAGIC, 60, struct optic_timestamp )
/** Run the target-level search.  Oracle slot 61.  8/4.
    ⚠ The payload is the UNION (8 B = max(8,4)), never struct optic_level_find_out (4 B):
      the id encodes the size and stock will not match a 4. */
#define FIO_CAL_TARGET_LEVEL_FIND _IOWR(OPTIC_CAL_MAGIC, 61, union optic_target_level_find )
/** Set the gain-correction factors for one power level.  Oracle slot 62.  8/0. */
#define FIO_CAL_GAIN_CORRECTION_SET _IOW(OPTIC_CAL_MAGIC, 62, struct optic_gain_correction_set )
/** Read back the gain-correction factors for one power level.  Oracle slot 63.  4/4. */
#define FIO_CAL_GAIN_CORRECTION_GET _IOWR(OPTIC_CAL_MAGIC, 63, union optic_gain_correction_get )
/** Set the DEBUG gain-correction shadows.  Oracle slot 64.  4/0. */
#define FIO_CAL_DBG_GAIN_CORRECTION_SET _IOW(OPTIC_CAL_MAGIC, 64, struct optic_gain_correction_dbg )
/** Read back the DEBUG gain-correction shadows.  Oracle slot 65.  0/4. */
#define FIO_CAL_DBG_GAIN_CORRECTION_GET _IOR(OPTIC_CAL_MAGIC, 65, struct optic_gain_correction_dbg )
/** Set the DEBUG MPD cross-talk value.  Oracle slot 66.  2/0. */
#define FIO_CAL_DBG_MPDXT_SET _IOW(OPTIC_CAL_MAGIC, 66, struct optic_dbg_mpdxt )
/** Read back the DEBUG MPD cross-talk value.  Oracle slot 67.  0/2. */
#define FIO_CAL_DBG_MPDXT_GET _IOR(OPTIC_CAL_MAGIC, 67, struct optic_dbg_mpdxt )



#define OPTIC_CAL_MAX                              68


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
#endif                          /* _drv_optic_cal_interface_h_ */
