/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/
/**
   \file drv_optic_ll_sys_gpon.h
*/
#ifndef _drv_optic_ll_sys_gpon_h
#define _drv_optic_ll_sys_gpon_h

#include "drv_optic_std_defs.h"
#include "drv_optic_error.h"



EXTERN_C_BEGIN

/** \addtogroup MAPI_REFERENCE_GOI_INTERNAL Optical Interface API Reference - Internal
   @{
*/

/** \addtogroup OPTIC_SYS_GPON_INTERNAL SYS_GPON Module - Internal
   @{
*/


enum optic_errorcode optic_ll_sys_gpon_clockenable ( void );
enum optic_errorcode optic_ll_sys_gpon_gtc_rx_reset ( void );
enum optic_errorcode optic_ll_sys_gpon_dump ( void );

/*@ 7.5.1 NTR (Network Timing Reference) clock-output control. All three write the
   SYS_GPON Voice Clock Control register (vcc, +0xBC), whose header comment in
   drv_optic_reg_sys_gpon.h already states it "Controls the clock outputs NTR and
   SIF_CLK" — an independent confirmation of the register the oracle picked.
   Oracle: optic_ll_sys_gpon_ntr_output_enable   @0x14b20 (48 B)
           optic_ll_sys_gpon_ntr8k_output_enable @0x14af0 (48 B)
           optic_ll_sys_gpon_ntr_freq_set        @0x14b50 (56 B) */
enum optic_errorcode optic_ll_sys_gpon_ntr_output_enable ( const uint32_t enable );
enum optic_errorcode optic_ll_sys_gpon_ntr8k_output_enable ( const uint32_t enable );
enum optic_errorcode optic_ll_sys_gpon_ntr_freq_set ( const uint32_t freq );


/*! @} */

/*! @} */

EXTERN_C_END

#endif
