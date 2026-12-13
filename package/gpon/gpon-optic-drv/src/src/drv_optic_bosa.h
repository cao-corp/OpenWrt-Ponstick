/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/
/**
   \file drv_optic_bosa.h
*/
#ifndef _drv_optic_bosa_h
#define _drv_optic_bosa_h

#include "drv_optic_std_defs.h"
#include "drv_optic_error.h"

EXTERN_C_BEGIN

/** \addtogroup MAPI_REFERENCE_GOI_INTERNAL Optical Interface API Reference - Internal
   @{
*/

/** \addtogroup OPTIC_BOSA_INTERNAL BOSA Module - Internal
   @{
*/


enum optic_errorcode optic_bosa_init ( struct optic_control *p_ctrl );
/* 7.5.1 body behind the 8-byte bosa_tx_enable wrapper — see drv_optic_bosa.c for the
   TX_DISABLE interlock and the +0x778/+0x779 field mapping. */
enum optic_errorcode optic_bosa_tx_enable ( struct optic_control *p_ctrl );
/*@* #FAITHFUL-PORT 7.5.1 optic_bosa_tx_disable @0xf640 (8 B) — the internal TX-off path:
    a bare tail-call to optic_ll_fcsi_predriver_switch(OPTIC_DISABLE).
    ⚠ Its body is BYTE-IDENTICAL to the oracle's own `bosa_tx_disable` @0xf334 (which we
    already have as the ioctl-facing verb). 7.5.1 keeps BOTH symbols, so this is not a
    duplicate we are inventing — it is the ctrl-taking twin the event path calls. */
enum optic_errorcode optic_bosa_tx_disable ( struct optic_control *p_ctrl );
/*@* #FAITHFUL-PORT the three loop-mode servos — 7.5.1 `bosa_openloop_ctrl` @0x10120 (136 B),
    `bosa_singleloop_ctrl` @0x101a8 (500 B), `bosa_dualloop_ctrl` @0xfe58 (712 B).  Dispatched
    from optic_thread_worker's fifo-id-3 arm on config.bosa.loop_mode (oracle ctrl+0x730).
    ⚠ All three return void in the oracle (every caller discards $2) and none takes a lock. */
void bosa_openloop_ctrl ( struct optic_control *p_ctrl );
void bosa_singleloop_ctrl ( struct optic_control *p_ctrl );
void bosa_dualloop_ctrl ( struct optic_control *p_ctrl );
/*@* #FAITHFUL-PORT 7.5.1 optic_event_tx_disable @0x14c0 (24 B) — the OPTIC_FIFO_TX_DISABLE
    event handler.  Routes on the sampled PIN LEVEL: non-zero disables TX, zero enables it. */
enum optic_errorcode optic_event_tx_disable ( struct optic_control *p_ctrl,
                                              const uint32_t pin_level );
/** read the temperature-corrected laser threshold current / slope efficiency
    (7.5.1 optic_bosa_ith_se_get). Both out-pointers are optional. */
void optic_bosa_ith_se_get ( struct optic_control *p_ctrl,
			     uint16_t *ith,
			     uint16_t *se );
enum optic_errorcode optic_powerlevel_set ( const uint8_t powerlevel );
enum optic_errorcode optic_powerlevel_get ( uint8_t *powerlevel );
enum optic_errorcode optic_bosa_powerlevel_set ( struct optic_control *p_ctrl,
                                                 const enum optic_powerlevel
                                                 powerlevel );
enum optic_errorcode optic_bosa_powerlevel_get ( struct optic_control *p_ctrl,
                                                 enum optic_powerlevel
                                                 *powerlevel );


/*! @} */

/*! @} */

EXTERN_C_END

enum optic_errorcode bosa_avg_current_limit ( struct optic_control *p_ctrl );

#endif
