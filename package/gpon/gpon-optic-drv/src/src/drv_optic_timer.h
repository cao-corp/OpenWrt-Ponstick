/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/
#ifndef _drv_optic_timer_h
#define _drv_optic_timer_h

#include "drv_optic_std_defs.h"
/** \addtogroup MAPI_REFERENCE_GOI_INTERNAL Optical Interface API Reference - Internal
   @{
*/

/** \defgroup OPTIC_TIMER_INTERNAL Timer Interface - Internal
   @{
*/

EXTERN_C_BEGIN

#define OPTIC_TIMER_ID_MEASURE 0
#define OPTIC_TIMER_ID_APD_ADAPT 1
/*@ #FAITHFUL-999zzzzzzzzzze2 — 7.5.1 HAS THREE TIMERS, NOT TWO, AND THE THIRD IS THE
   POST-POWER-LEVEL OTA RE-CALIBRATION.  Oracle DATA, re-verified here against
   port_scoping/oracle_751/ko/mod_optic.ko:
     · `optic_timer' is .bss+0x9f0, 84 bytes = 3 x 0x1c (`readelf -sW');
     · optic_init's registration loop is bounded by `addiu $18,$zero,0x3'
       (.init.text+0x260) and writes `.data' = 0/1/2 at .init.text+0x294;
     · .exit.text carries THREE `del_timer' calls, on optic_timer+0x0/+0x1c/+0x38;
     · id 2 is STARTED at exactly one of the module's twelve optic_timer_start/_stop
       sites — `optic_timer_start(2, 1000)' in optic_bosa_powerlevel_set, a0 =
       `addiu $4,$zero,0x2' @0xfd54, `jal' @0xfd58, a1 = `addiu $5,$zero,0x3e8' in the
       DELAY SLOT @0xfd5c — and STOPPED at none, i.e. it is ONE-SHOT;
     · optic_timer_handler @0x1a70c dispatches id 2 to optic_mpd_ota_calibration
       (`j' TAIL, a0 = &optic_ctrl via HI16/LO16 @0x1a738/@0x1a740).
   ⚠ THE NAME IS OURS, THE VALUE IS THE ORACLE'S.  The oracle has no symbol for the id;
   only the literal 2 and the count 3 are DATA.  Do not renumber: the id indexes
   optic_timer[] directly, and W251 §2.3 shows the handler's `id >= 3' arm is a
   silent no-op — a wrong id is not an error, it is nothing happening. */
#define OPTIC_TIMER_ID_OTA_RECAL 2
/** Maximum of used timers */
#define OPTIC_TIMER_GLOBAL_MAX  3

extern void optic_timer_start ( const uint32_t timer_no, uint32_t timeout);
extern void optic_timer_stop ( const uint32_t timer_no);

/*! @} */
/*! @} */

EXTERN_C_END

#endif
