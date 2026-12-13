/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/
/**
   \file drv_optic_bert_interface.h
   This is the GPON Optical Interface header file,
   used for the FALC(tm) ON GPON ONU driver, BERT block.
*/
#ifndef _drv_optic_bert_interface_h_
#define _drv_optic_bert_interface_h_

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

/** \defgroup OPTIC_BERT BERT Interface

    This chapter describes the software interface to access and configure the
    GPON Optical Interface for BERT configuration.
   @{
*/

/** This enumeration defines the selectable test pattern types. */
enum optic_bert_modi {
	/** All-zero signal. */
	OPTIC_BERT_CONST_ZERO = 0,
	/** All-ones signal. */
	OPTIC_BERT_CONST_ONE = 1,
	/*@* Alternating 1-0-1-0 signal at the FULL bit rate (fixed pattern 0xAA), as opposed
	    to OPTIC_BERT_CLOCK's slower square wave.
	    🔴🔴 THIS MEMBER WAS MISSING AND ITS ABSENCE WAS A LIVE ABI DEFECT (#192, patch 999).
	      The value is not guessed: the ORACLE'S OWN CLI HELP enumerates the enum
	      field-by-field, and `strings -n 3 mod_optic.ko | grep -A13 'Long Form: bert_mode_set'`
	      prints `OPTIC_BERT_FAST_CLOCK = 2` between CONST_ONE and CLOCK. Our enum jumped
	      1 -> 3.
	    ⚠ IT IS NOT MERELY A MISSING NAME. bert_mode_set dispatches on a `switch (param->mode)`
	      whose `default:` returns OPTIC_STATUS_POOR (-4001), so stock userland issuing
	      `bert_mode_set 2` got -4001 from us where stock succeeds — and the mode is a 32-bit
	      wire field, so the value arrives whether or not we have a name for it.
	    ⭐ AND IT IS ON THE INIT PATH: the oracle's `goi_init_ctrl` calls
	      `optic_bert_mode_set(ctrl, 2)` at @0x839c (`addiu $5,$zero,0x2` in the delay slot)
	      and CHECKS the result (`bnez $2` -> the error exit @0x8444). So stock puts the BERT
	      generator into FAST_CLOCK during optic init. That call edge is still absent from ours
	      and needs a two-layer split first (see the note on bert_mode_set); this patch is the
	      DATA-FIRST half that makes it possible at all. */
	OPTIC_BERT_FAST_CLOCK = 2,
	/** Alternating 1-0-1-0- signal. */
	OPTIC_BERT_CLOCK = 3,
	/** PRBS signal with a polynomial length of 7 bit. */
	OPTIC_BERT_PRBS7 = 7,
	/** PRBS signal with a polynomial length of 11 bit. */
	OPTIC_BERT_PRBS11 = 11,
	/** PRBS signal with a polynomial length of 15 bit. */
	OPTIC_BERT_PRBS15 = 15,
	/** PRBS signal with a polynomial length of 18 bit. */
	OPTIC_BERT_PRBS18 = 18,
	/** PRBS signal with a polynomial length of 21 bit. */
	OPTIC_BERT_PRBS21 = 21,
	/** PRBS signal with a polynomial length of 23 bit. */
	OPTIC_BERT_PRBS23 = 23,
	/** PRBS signal with a polynomial length of 31 bit. */
	OPTIC_BERT_PRBS31 = 31
};

/** BERT configuration parameters.
   Used by \ref FIO_BERT_CFG_SET and \ref FIO_BERT_CFG_GET.
   The BERT operation mode is set by a combination of the given parameters.
   Depending on the selected mode, some of the parameters are not needed and
   ignored by the driver function. Invalid selections are checked and an error
   code is returned. */
struct optic_bert_cfg {
	/** Basic pattern mode selection:
		- 0: Use the BERT pattern generator
		- 1: Use the fixed pattern from a dedicated buffer

		The BERT pattern generator provides four pre-defined pattern
		types, one of which is selected through pattern_mode.

		The pattern is composed of four segments (slots), the pattern
		type and length is individually selectable for each pattern
		segment (see the pattern_type and pattern_length parameters).

		The pattern buffer can be used to define a fixed bit pattern
		(see the fixed_pattern parameter). The pattern length is
		programmable up to a size
		of 76 byte. */
	uint8_t pattern_mode;
	/** Pattern type definition
	    Four pattern types are defined, each of which can be set to:
		- 0: clock pattern (configurable frequency and duty cycle)
		- 1: PRBS pattern (multiple types)
		- 2: fixed pattern (32 bit)
		- 3: all-zero
	    This parameter is ignored, if pattern_mode == 1. */
      /* configured in BERT_CONTROL.mux_sel1...4 */
	uint8_t pattern_type[4];
	/** Pattern length definition.
	    If pattern_mode == 0, each of the four patterns is sent in a
	    dedicated time slot for a given number of:
		- nibbles at 1.244 Gbit/s (3.2 ns)
		- bytes at 2.488 Gbit/s (3.2 ns).
		If set to 0, no pattern is driven through the related time slot.
		The maximum slot time is 255 * 3.2 ns = 820 ns.

	    If pattern_mode == 0, pattern_length(0) defines the fixed
	    pattern length in number of bytes (up to 76). */
	uint8_t pattern_length[4];
	/** Fixed pattern definition. The pattern is shifted out t.b.d. first.
	   - If pattern_mode == 0, fixed_pattern(0) defines the 32-bit pattern,
	   fixed_pattern(1...19) are ignored.
	   - If pattern_mode == 1, fixed_pattern(0...19) defines the (up to)
	   76-byte pattern. pattern_length(0) defines the used
	   length of the pattern. */
	/* configure in BERT_PATTERN or GTCPMAIF */
	uint8_t fixed_pattern[78];
	/** Clock period definition, in multiples of 3.2 ns */
	/* configure in BERT_CLK */
	uint8_t clock_period;
	/** Clock-type pattern high phase definition, in multiples of 3.2 ns.
	    This parameter is ignored, if pattern_mode == 1. */
	/* configure in BERT_CLK */
	uint8_t clock_high;
	/** PRBS pattern type, valid selections are 7, 11, 15, 18, 21, 23,
	    and 31. Other selections are rejected and result in an error
	    message.
	    This parameter is ignored, if pattern_mode == 1. */
	/* configure in BERT_CONTROL.PRBS_SEL */
	uint8_t prbs_type;
	/** Transmit high data rate.
		- false: 1.244 Gbit/s
		- true: 2.488 Gbit/s
	    This parameter is ignored, if pattern_mode == 1. */
	/* configure in BERT_CONTROL */
	uint32_t datarate_tx_high;
	/** Receive high data rate.
		- false: 1.244 Gbit/s
		- true: 2.488 Gbit/s
	    This parameter is ignored, if pattern_mode == 1. */
	/* configure in BERT_CONTROL */
	uint32_t datarate_rx_high;
	/** Enable an electrical, serial loop from transmit to receive
	    direction. */
	uint32_t loop_enable;
} __PACKED__;

/** BERT status parameters.
   Used by \ref FIO_BERT_STATUS_GET. This function returns the number of
   received bits and the number of detected errors to calculate the Bit Error
   Rate (BER).
*/

struct optic_bert_status {
	/** BERT enable status, true if the BERT is enabled. */
	uint32_t bert_enable;
	/** Word count, number of 32-bit doublewords that have been received. */
	uint32_t word_cnt;
	/** Bit error count, number of single-bit errors that have been
	    received. */
	uint32_t error_cnt;
} __PACKED__;

/** BERT mode parameters.
   Used by \ref FIO_BERT_MODE_SET.
*/

struct optic_bert_mode {
	/** BERT mode selection. */
	enum optic_bert_modi mode;
} __PACKED__;

/* IOCTL Command Declaration - GOI BERT
   ==================================== */

/**
   Set the configuration for the diagnostics receiver and transmitter (Bit
   Error Rate Tester, BERT).
   This function defines the bit patterns and data rate for testing of the
   optical interface in upstream and/or downstream direction. Using the BERT
   function is intended for system tests or calibration.
   The BERT operation mode is set by a combination of the given parameters.
   Depending on the selected mode, some of the parameters are not needed and
   ignored by the driver function. Invalid selections are checked and an error
   code is returned.

   The parameters can be read back through the \ref FIO_BERT_CFG_GET function.

   \attention
   The BERT function must not be used in a running system that is connected to
   an OLT through an ODN. This would disturb the traffic of all other ONUs that
   are connected to the same ODN.

   \param optic_bert_cfg Pointer to \ref optic_bert_cfg.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_BERT_CFG_SET _IOW(OPTIC_BERT_MAGIC, 0, struct optic_bert_cfg )

/**
   Read back the BERT configuration. This returns the parameters that have been
   set by the \ref FIO_BERT_CFG_SET function.

   \param optic_bert_cfg Pointer to \ref optic_bert_cfg.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_BERT_CFG_GET _IOR(OPTIC_BERT_MAGIC, 1, struct optic_bert_cfg )

/**
   Enable the diagnostics receiver and transmitter (BERT).

   \remarks This function shall never be used in a life system that is running
   traffic between an OLT and multiple ONUs.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_BERT_ENABLE _IO(OPTIC_BERT_MAGIC, 2)

/**
   Disable the diagnostics receiver and transmitter (BERT).

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_BERT_DISABLE _IO(OPTIC_BERT_MAGIC, 3)

/**
   Synchronize the received PRBS or fixed 32-bit pattern to the internal
   pattern generator of the BERT module.
   Before valid bit error rate measurements can be made, the received data
   pattern must be synchronized with the on-chip pattern generator by running
   this function. Bit errors can not be detected if the received pattern is
   different from the pattern selected through the \ref FIO_BERT_CFG_SET
   function.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_BERT_SYNC _IO(OPTIC_BERT_MAGIC, 4)

/**
   Read back the BERT status (enabled or disabled) as well as the number of
   received bits and detected bit errors. This can be used to calculate the Bit
   Error Rate (BER).

   \param optic_bert_status Pointer to \ref optic_bert_status.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_BERT_STATUS_GET _IOR(OPTIC_BERT_MAGIC, 5, struct optic_bert_status )

/**
   Set the configuration for the diagnostics receiver and transmitter (Bit
   Error Rate Tester, BERT).
   This function simply differs between basic modes constant zero, constant one
   and PRBS.

   The detailed configuration can be read back through the
   \ref FIO_BERT_CFG_GET function.

   \attention
   The BERT function must not be used in a running system that is connected to
   an OLT through an ODN. This would disturb the traffic of all other ONUs that
   are connected to the same ODN.

   \param optic_bert_mode Pointer to \ref optic_bert_mode.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_BERT_MODE_SET _IOW(OPTIC_BERT_MAGIC, 6, struct optic_bert_mode )

/**
   Resets the BERT counters.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
/*@*
   Read back the BERT mode last programmed.

   \param optic_bert_mode Pointer to \ref optic_bert_mode.

   \remarks 7.5.1 slot 7, oracle id 0x4004cd07 => _IOR, 4 bytes out. Payload is
            `enum optic_bert_modi mode`, confirmed by the oracle's own usage[] text for
            `bert_mode_get` / short form `bertmg`, so it is the SAME struct slot 6 takes.
*/
#define FIO_BERT_MODE_GET _IOR(OPTIC_BERT_MAGIC, 7, struct optic_bert_mode )

/*@ 🔴 RENUMBERED 7 -> 8. This was a LIVE ABI DEFECT: 7.5.1 has FIO_BERT_MODE_GET at slot 7
   and FIO_BERT_CNT_RESET at slot 8, and we had CNT_RESET at 7 with no slot 8 at all. ioctl
   numbers are POSITIONAL, so stock asking for bert ioctl 7 (read the mode) reached our
   COUNTER RESET — a getter that silently performs a state change. Same class as the mm slot-4
   shift fixed in patch 950, and as #143. */
#define FIO_BERT_CNT_RESET _IO(OPTIC_BERT_MAGIC, 8)

/*@*
   Enable the BERT unit WITHOUT running the OTA calibration first.

   Oracle slot 9, `bert_enable_wo_calib` @0xe308 — an 8-byte pure TAIL CALL into `bert_start`
   with `a0 = p_dev->p_ctrl` set in the delay slot. size_in/size_out are both 0.
   The difference from \ref FIO_BERT_ENABLE is exactly one conditional call: FIO_BERT_ENABLE
   runs `optic_mpd_ota_calibration` when `config.mode == OPTIC_BOSA`, this one never does.
*/
#define FIO_BERT_ENABLE_WITHOUT_CALIBRATION _IO(OPTIC_BERT_MAGIC, 9)

/*@*
   Disable the BERT unit, counterpart of \ref FIO_BERT_ENABLE_WITHOUT_CALIBRATION.

   Oracle slot 10, `bert_disable_wo_calib` @0xe3c0 — 8 bytes, pure tail call into `bert_stop`.
*/
#define FIO_BERT_DISABLE_WITHOUT_CALIBRATION _IO(OPTIC_BERT_MAGIC, 10)

/** Number of BERT FIO functions. */
#define OPTIC_BERT_MAX                              11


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
#endif                          /* _drv_optic_bert_interface_h_ */
