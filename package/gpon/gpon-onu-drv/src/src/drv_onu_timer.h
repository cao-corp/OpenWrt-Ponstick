/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/
#ifndef _drv_onu_timer_h
#define _drv_onu_timer_h

#include "drv_onu_std_defs.h"

/** \addtogroup ONU_MAPI_REFERENCE_INTERNAL
   @{
*/

/** \defgroup ONU_TIMER_INTERNAL Timer Interface
   @{
*/

EXTERN_C_BEGIN

/*@ #FAITHFUL-999zzzzv5 (W376 §1): THESE ARE THE ORACLE'S TIMER IDS, IN THE ORACLE'S ORDER, AND THERE ARE EIGHT.
   7.5.1 mod_onu dispatches its timer slots from .rodata+0x1d064 (stride 8, one R_MIPS_32 per slot):
   0 TO0, 1 TO1, 2 TO2, 3 COUNTER, 4 AGING_TRIG, 5 STUCK_WD, 6 LAN_PORT_POLL, 7 PSM; onu_init builds exactly
   eight (`addiu $2,$zero,0x8' @.init.text+0x398, stride 0x30), names each kthread "timer/onu-%d" by its id
   (@0x364/0x368) and the /proc status reader prints "timer %d" by the same id. Until this patch ours
   carried 4.5.0's LAN_POLL at 4 -- never started, no onu_timer_exec arm, one idle kthread -- and shifted
   AGING_TRIG/STUCK_WD/LAN_PORT_POLL/PSM to 6/7/5/8, so timer/onu-4..6 named DIFFERENT timers on stock and
   on the clone. Every user in the tree names a macro (no numeric id in code), so the renumber changes no
   period and no callback. drv_onu_linux.c _Static_asserts the eight values. */
/** dummy timer to ensure the state tranistion in state O1 */
#define ONU_TIMER_TO0			0x00

/** PLOAM TO1 timer

   The event is generated when the activation procedure is not completed within
   a certain time period. This event generates a state transition to Standby
   state (O2).  The value of T01 is 10s. */
#define ONU_TIMER_TO1			0x01
/** PLOAM TO2 timer

   The event is generated when the POPUP message is not received in the
   POPUP-state within a certain time period.  This event generates a state
   transition to Initial-state (01). The proposed value of TO2 is 100 ms. */
#define ONU_TIMER_TO2			0x02
/** Counter Update */
#define ONU_TIMER_COUNTER		0x03
/** Aging process trigger -- oracle id 4 (onu_timer_exec_AGING_TRIG) */
#define ONU_TIMER_AGING_TRIG		0x04
/** Data stuck watchdog -- oracle id 5 (onu_timer_exec_STUCK_WD) */
#define ONU_TIMER_STUCK_WD		0x05
/** Poll the lan port status -- oracle id 6 (onu_timer_exec_LAN_PORT_POLL) */
#define ONU_TIMER_LAN_PORT_POLL		0x06
/*@* #FAITHFUL-PORT(999zzzzb3): the PSM FSM timer -- the oracle's dispatch-table entry 7, its only
    inline (softirq) slot. 999zzzzb3 appended it as 8 behind our LAN_POLL; since #FAITHFUL-999zzzzv5 it IS 7,
    the oracle's literal (`addiu $4,$zero,0x7' before `jal onu_timer_start' @0x3f9c4/0x3f9c8, and in the
    delay slot of `jal onu_timer_stop' @0x3fb00/0x3fb04). */
#define ONU_TIMER_PSM			0x07
/*@* Maximum of used timers -- the oracle's 8 (also the DS-IRQ thread's sentinel a1 = 8 @0x4ab34) */
#define ONU_MAX_TIMER			0x08
/** Default PLOAM TO1 timeout value */
#define ONU_DEFAULT_TIMER_TO1_VALUE    (11*1000)
/** Default PLOAM TO2 timeout value */
#define ONU_DEFAULT_TIMER_TO2_VALUE    (100)
/** PLOAM kick in timer */
#define ONU_TIMER_COUNTER_VALUE        (1000)
/** lan port timer */
#define ONU_TIMER_LAN_PORT_POLL_VALUE  (500)
/** sync poll timer */
#define ONU_TIMER_SYNC_VALUE           (1000)
/** Data stuck watchdog timer */
#define ONU_TIMER_STUCK_WD_VALUE	(1000)
void onu_timer_start(const uint32_t timer_no, uint32_t timeout);
void onu_timer_stop(const uint32_t timer_no);

/*! @} */
/*! @} */

EXTERN_C_END
#endif
