/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/
/**
   \file drv_optic_ll_pll.h
*/
#ifndef _drv_optic_ll_pll_h
#define _drv_optic_ll_pll_h

#include "drv_optic_std_defs.h"
#include "drv_optic_error.h"
#include "drv_optic_common.h"


EXTERN_C_BEGIN

/** \addtogroup MAPI_REFERENCE_GOI_INTERNAL Optical Interface API Reference - Internal
   @{
*/

/** \addtogroup OPTIC_PLL_INTERNAL PLL Module - Internal
   @{
*/

enum optic_pll_module
{
	OPTIC_PLL_RX,
	OPTIC_PLL_TX,
};

enum optic_errorcode optic_ll_pll_calibrate ( void );
enum optic_errorcode optic_ll_pll_vco_set ( void );
enum optic_errorcode optic_ll_pll_check ( void );
enum optic_errorcode optic_ll_pll_start ( const enum optic_manage_mode mode );
/*@ #FAITHFUL-999zzzzzzzzzze8: `uint32_t', not `bool' — oracle @0x14f54 takes the raw word
   and reduces it itself with `sltu $4,$zero,$4' @0x14f60. */
enum optic_errorcode optic_ll_pll_laser_set ( const uint32_t single_ended );
enum optic_errorcode optic_ll_pll_module_set ( const enum optic_pll_module
					       module,
					       const enum optic_activation mode );
enum optic_errorcode optic_ll_pll_module_get ( const enum optic_pll_module
					       module,
                                               enum optic_activation *mode );
enum optic_errorcode optic_ll_pll_rogue (void);

/*@ 7.5.1 DLL power-down / reset control, PMA gpon_pll_slice_pdi_pmd_resetcontrol
   (+0x280). ⚠ THE TWO HAVE OPPOSITE POLARITY IN THE ORACLE — see the bodies.
   Oracle: optic_ll_pll_dll_pd_enable   @0x15238 (48 B)
           optic_ll_pll_dll_rstn_enable @0x15268 (48 B) */
enum optic_errorcode optic_ll_pll_dll_pd_enable ( const uint32_t enable );
enum optic_errorcode optic_ll_pll_dll_rstn_enable ( const uint32_t enable );

/*@ 7.5.1 optic_ll_pll_read_dsm @0x1506c (460 B): average the CDR3 DSM word, map it through the 2001-point
   table and hand the result to the ctrl+0x908 callback. Returns 0, 1 (average outside the table) or the
   optic_div_round_i32 error. Caller must have checked p_ctrl->sgmii_clk_set != NULL (the oracle's caller
   does, @0x558; this function does not). */
int32_t optic_ll_pll_read_dsm ( struct optic_control *p_ctrl );

/*! @} */

/*! @} */

EXTERN_C_END

#endif
