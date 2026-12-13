/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/
/**
   \file drv_optic_ll_mm.h
*/
#ifndef _drv_optic_ll_mm_h
#define _drv_optic_ll_mm_h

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

/** \addtogroup OPTIC_MM_INTERNAL Measurement Module - Internal
   @{
*/

#define OPTIC_MM_ADC_RESET              0x004C9262
#define OPTIC_MM_M_SET_RESET            0x00000000

#define OPTIC_MM_CFG_MM_DECCFG_INIT              4
#define OPTIC_MM_CFG_MM_CLKCFG_INIT           0xF2
#define OPTIC_M_TIME_CONFIG_MEAS_TIME_INIT   62000

#define OPTIC_MM_CHANNELS   10
/* parallel mode */
/* "channel"-value > 10 means: channel = { 0 ... (value-10) } <- multiple
   measurement via several channels */
#define OPTIC_CHANNEL_MEASURE_GAIN              12
#define OPTIC_CHANNEL_MEASURE_OFFSET            12
#define OPTIC_CHANNEL_MEASURE_VDD_HALF           3
#define OPTIC_CHANNEL_MEASURE_VBE1               4
#define OPTIC_CHANNEL_MEASURE_VBE2               5
#define OPTIC_CHANNEL_MEASURE_VOLTAGE_PN         6
#define OPTIC_CHANNEL_MEASURE_POWER_RSSI_1550    7
#define OPTIC_CHANNEL_MEASURE_POWER_RF_1550      8
/*@ ⭐ 19, NOT 9, AND THIS IS A LIVE DIVERGENCE BEING CLOSED -- verified in the oracle's own
   optic_mm_init: `addiu $2,$zero,0x13' @0x95d8 then `sb $2,0x145($18)' @0x95dc, and 0x145 is
   channel[19] (channel[] base = meas+0x0a = ctrl+0x132, and 7.5.1 numbers RSSI_1490 as 19).
   Positive controls in the same store block: channel[15] = 6 (VOLTAGE_PN) and channel[18] = 7
   (RSSI_1550), both of which match the macros above unchanged.
   Under this file's own ">10" encoding (see the comment at the top) 19 means channels
   { 0 ... 9 }, i.e. ALL TEN -- the 1490-RSSI parallel path -- whereas 9 meant the single
   channel 9. ⛔ ORDERING RULE from W46 §4.5: this change (site D) may land BEFORE the
   `mode != OPTIC_MEASUREMODE_RSSI' drop (site H), but H may NEVER land before D -- with the
   mode term still present, 19 is only reached outside RSSI mode where it yields the same
   0..9, so D alone is safe; H alone would average ten channels over one channel's M_SET. */
#define OPTIC_CHANNEL_MEASURE_POWER_RSSI_1490   19
/*@ oracle channel[16] = 9: `addiu $2,$zero,0x9' @0x95e8 / `sb $2,0x142($18)' @0x95ec.
   A single-channel read on channel 9, unlike RSSI_1490's ten-channel sweep above. */
#define OPTIC_CHANNEL_MEASURE_VOLTAGE_DDMI       9
/*@ oracle 0x968c seed for calibrate.measurement.ddmi_settle (see drv_optic_common.h). */
#define OPTIC_MM_DDMI_SETTLE_INIT              150


#define OPTIC_CHANNEL_MEASURE_UPDATE_CYCLE      10
#define OPTIC_CHANNEL_MEASURE_RSSI_UPDATE_CYCLE 4



enum optic_errorcode optic_ll_mm_init ( void );
enum optic_errorcode optic_ll_mm_prepare ( const enum optic_measure_type type,
					   const uint8_t gain_selector,
					   const uint32_t mode,
					   const enum optic_vref vref,
					   const uint8_t start,
					   const uint8_t end ) ;
enum optic_errorcode optic_ll_mm_measure ( const uint8_t *measure_type,
					   int16_t *read );
enum optic_errorcode optic_ll_mm_thresh_reg_set ( const uint16_t ovl_cw,
					          const uint16_t los_cw );

/*! @} */

/*! @} */

EXTERN_C_END

#endif
