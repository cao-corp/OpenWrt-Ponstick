/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/
/**
   \file drv_optic_mpd_interface.h
   This is the GPON Optical Interface header file,
   used for the FALC(tm) ON GPON ONU driver, MPD block.
*/
#ifndef _drv_optic_mpd_interface_h_
#define _drv_optic_mpd_interface_h_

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

/** \defgroup OPTIC_MPD Monitor Photo Diode (MPD) Interface

    This chapter describes the software interface to access and configure the
    GPON Optical Interface for MPD configuration.
   @{
*/

/*@* Number of gain banks ON THE 7.5.1 WIRE.

    ⚠ This is deliberately NOT OPTIC_GAINBANK_MAX. 4.5.0's enum optic_gainbank
    has a 4th entry (OPTIC_GAINBANK_GLOBAL) and OPTIC_GAINBANK_MAX == 4, which
    also sizes internal driver state (drv_optic_common.h dac_offset_tia_*).
    The 7.5.1 ioctl payload carries only THREE (one per power level); shrinking
    OPTIC_GAINBANK_MAX instead would silently resize unrelated internal arrays.
    See port_scoping/OPTIC_MPD_CONFIG_ORACLE_SPEC.md. */
#define OPTIC_MPD_WIRE_GAINBANKS	3
/** Number of transmit power levels on the wire (== OPTIC_POWERLEVEL_MAX). */
#define OPTIC_MPD_WIRE_POWERLEVELS	3

/*@* MPD configuration parameters. Used by \ref FIO_MPD_CFG_SET and
   \ref FIO_MPD_CFG_GET.

   ⚠ 7.5.1 WIRE LAYOUT — 100 bytes exactly. Do not reorder, do not widen.
   Every offset below was read out of BOTH directions of the 7.5.1 oracle
   (mpd_cfg_set @0xc824, mpd_cfg_get @0xa510 -- they agree), the field NAMES
   come from the oracle's own "mpdcs"/"mpdcg" CLI help text, and the whole
   thing was then confirmed on the wire against a working stock unit:

     optic mpdcg -> tia_gain_selector="1 1 3" cal_current="3 3 2"
                    scalefactor_mod="2048 2048 2048" powersave=1
                    rogue_interburst=0 rogue_intraburst=0
                    old_cal_dualloop_reg=0 old_cal_offset_subst=0
                    old_gain_correction=0 old_cal_fcsi_bfd_reg=0
                    mpd_xt="644 776 2677" imodref="6558 3465 1711"

   The 4.5.0 shape was 78 bytes with a DIFFERENT tail (ratio_coarse_fine,
   cid_size_p*, cid_match_all_p*, cid_mask_p*) and [4]-wide head arrays. Reading
   a stock 100-byte payload through it made cal_current[2] alias the high byte of
   scalefactor_mod[0] (2048 = 0x0800 => 8), which failed the {OFF,OPEN,100UA,1MA}
   guard and returned OPTIC_STATUS_POOR (-4001) on every unit, every boot. That
   was the sole reason config_read[MPD] never got set and the optic state machine
   never left INIT. */
struct optic_mpd_config {
	/** TIA gain configuration, one per transmit power level:
	   - 0: Power level 0 (0 dB).
	   - 1: Power level 1 (-3 dB).
	   - 2: Power level 2 (-6 dB).
	   goi_config supplies exactly TiaGain_PL0..PL2 -- there is no 4th value. */
	uint8_t tia_gain_selector[OPTIC_MPD_WIRE_GAINBANKS];
	/** Calibration current definition, per gain bank selection
	    (100uA or 1mA), according to the tia_gain_selector settings.
	    goi_config: MPD_Calibration_PL0..PL2. */
	uint8_t cal_current[OPTIC_MPD_WIRE_GAINBANKS];

	/** Scaling factor for the translation between Imod and Dmod per transmit
	    power level, ~1	<<OPTIC_FLOAT2INTSHIFT_CORRFACTOR
	    (ocal: monitor.ImodScalCorr_PL%d; defaults to 2048 = 1<<11) */
	uint16_t scalefactor_mod[OPTIC_MPD_WIRE_POWERLEVELS];

	/** DcalrefP0 at Tref, individual values per transmit power level. */
	int32_t dcal_ref_p0[OPTIC_MPD_WIRE_POWERLEVELS];
	/** DcalrefP1 at Tref, individual values per transmit power level. */
	int32_t dcal_ref_p1[OPTIC_MPD_WIRE_POWERLEVELS];
	/** DrefP0, individual values per transmit power level. */
	int32_t dref_p0[OPTIC_MPD_WIRE_POWERLEVELS];
	/** DrefP1, individual values per transmit power level. */
	int32_t dref_p1[OPTIC_MPD_WIRE_POWERLEVELS];

	/** Power-save mode (ocal: monitor.PowerSave) */
	enum optic_activation powersave;
	/** Rogue-ONU interburst alarm enable (ocal: monitor.rogue_onu_interburst).
	    Widened from 4.5.0's bool to uint32_t by 7.5.1. */
	uint32_t rogue_interburst;
	/*@* Rogue-ONU intraburst alarm enable.
	    ⚠ There is no monitor.rogue_onu_intraburst in ocal's uci namespace and
	    the oracle's mpd_cfg_set FORCES this to 0 (sw $zero,0x6f4 @0xc938) while
	    mpd_cfg_get returns it (@0xa60c). Kept on the wire, ignored on SET. */
	uint32_t rogue_intraburst;

	/*@* Backwards-compatibility flags. ocal derives these from the OCAL version
	    recorded in the calibration ("calibration was done with OCAL V %d.%d.%d"
	    -> "no backwards compatibility mode used"); a current 7.5.1 calibration
	    leaves all four OFF, which is what a stock unit reports.

	    old_cal_dualloop_reg selects which DUAL_LOOP register preset
	    optic_ll_mpd_init programs (oracle @0x16588):
	      ON  (1) -> 0x001E31DA  (MIN_AZ 15, MIN_DET_BITS 1, CAPTURE_WIDTH 7,
	                              AZ_DELAY 1) == 4.5.0's DEFAULT_DUAL_LOOP_*
	      OFF (0) -> 0x000270DE  (MIN_AZ  1, MIN_DET_BITS 3, CAPTURE_WIDTH 3,
	                              AZ_DELAY 3)
	    In both presets MIN_BITS is 8, MATCH_ALL is clear and TRACEREG_EN is
	    CLEAR -- i.e. 7.5.1 dropped cid_size_p0/p1 and cid_match_all_p0/p1 from
	    the wire and hard-coded them.
	    ⚠ DO NOT write "p*" followed by a slash anywhere in a C comment: the
	    resulting "*" + "/" closes the comment early. That exact typo broke this
	    file's first build. */
	enum optic_activation old_cal_dualloop_reg;
	/*@* Use the old offset-substitution calibration behaviour.
	    The oracle stores the INVERSE at ctrl+0x5c8 (ctrl+0x5c8 = (wire != 1)),
	    which gates optic_mpd_mpd_calibration / optic_mpd_p_calibration /
	    cal_mpd_trimming_*. */
	enum optic_activation old_cal_offset_subst;
	/** Use the old gain-correction behaviour (read by optic_mpd_p_calibration). */
	enum optic_activation old_gain_correction;
	/** Use the old FCSI/BFD register behaviour (read by optic_bosa_init). */
	enum optic_activation old_cal_fcsi_bfd_reg;

	/** MPD crosstalk compensation per transmit power level.
	    7.5.1-only; goi_config: MPDxt_PL0..PL2 (ocal: monitor.MPDxt_PL%d). */
	int16_t mpd_xt[OPTIC_MPD_WIRE_POWERLEVELS];
	/** Imod reference per transmit power level.
	    7.5.1-only; goi_config: Imodref_PL0..PL2 (ocal: monitor.Imodref_PL%d). */
	int16_t imodref[OPTIC_MPD_WIRE_POWERLEVELS];
} __PACKED__;

/** MPD trace buffer contents. Used by \ref FIO_MPD_TRACE_GET. */
struct optic_mpd_trace {
	/** 16-bit trace pattern P0. */
	uint16_t trace_pattern_p0;
	/** 16-bit trace pattern P1. */
	uint16_t trace_pattern_p1;
	/** 16-bit tx data P0. */
	uint16_t correlator_trace_p0;
	/** 16-bit tx data P1. */
	uint16_t correlator_trace_p1;
} __PACKED__;


/**
   Set the configuration for the Monitor Photo Diode (MPD).

   \param optic_mpd_config Pointer to \ref optic_mpd_config.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_MPD_CFG_SET _IOW(OPTIC_MPD_MAGIC, 0, struct optic_mpd_config)

/**
   Read back the Monitor Photo Diode (MPD) configuration.

   \param optic_mpd_config Pointer to \ref optic_mpd_config.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_MPD_CFG_GET _IOR(OPTIC_MPD_MAGIC, 1, struct optic_mpd_config)

/**
   Read back the MPD trace buffer information (16-bit pattern).

   \param optic_mpd_trace Pointer to \ref optic_mpd_trace.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_MPD_TRACE_GET _IOR(OPTIC_MPD_MAGIC, 2, struct optic_mpd_trace)

/*@* 7.5.1 mpd table slot 3 payload (#192, patch 920).
    ORACLE: id 0x8002cc03 = _IOW(0xcc, 3, 2), size_in 2 / size_out 0, handler in the
    optic_entry `+0x14` slot. Width sum 2 == size_in 2, no disagreement.
    ⚠ `errorcode` is NOT a wire field. It is word 0 of the SEPARATE 12-byte ioctl control
    block {u32 errorcode; u32 size; void *payload;}. The oracle's CLI help lists it because
    the CLI prints it; putting it in the payload would make every field 4 bytes late. This
    was confirmed independently by two oracle-RE passes, three ways each, and it is the
    single easiest way to get a 7.5.1 payload struct wrong.
    ⚠ __PACKED__ is not decoration: the handler assembles the value BYTE-WISE
    (lbu +0 ; lbu +1 ; sll 8 ; or), i.e. GCC treated the payload as unaligned. */
struct optic_mpd_param {
	/** number of comparator reads per MPD sample, CLI format "%u" */
	uint16_t comp_reads;
} __PACKED__;

/** Set the MPD comparator read count.
   ⚠ The oracle performs NO NULL check and NO range check and returns literal 0
   unconditionally (`move $2,$zero` in the `jr $ra` delay slot). Reproduced deliberately —
   adding a check would change the user-visible errorcode.
   \return OPTIC_STATUS_OK, always. */
#define FIO_MPD_PARAM_SET _IOW(OPTIC_MPD_MAGIC, 3, struct optic_mpd_param)

/*@ 3 -> 4: patch 920 appends 7.5.1 slot 3 (FIO_MPD_PARAM_SET).
   ⚠ ALL THREE uses of this constant mean "number of table slots" — the array bound,
   the `nr < MAX` ioctl dispatch guard (3 sites) and optic_table_check's argument — so
   widening it has NO second meaning. Grepped before changing, because the r123
   regression was exactly a constant with two meanings: widening
   ONU_NET_MAX_NETDEV_PORT 6->8 for callback slots ALSO made onu_netdev_probe create
   two phantom netdevs, and lct0 never existed. No gate caught it. */
#define OPTIC_MPD_MAX 4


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
#endif                          /* _drv_optic_mpd_interface_h_ */
