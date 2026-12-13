/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_powershed.h — ME 133 ONU power shedding's AC-power arms (TASKS #375, whole-binary coverage wave slice S1,
 * 2026-10-15): stock2 me/omci_onu_power_shedding.c — 0x420fb4 (AC power off), 0x420f14 (AC power on), their timeout
 * handlers 0x420e20 (enable data shedding) / 0x420c44 (disable shedding) and the PPTP walker 0x420d04. Reached from the
 * command pipe's acoff / acon (0x405120 / 0x405150) and from event_cb cases 8 / 7 (0x408b4c / 0x408b44), which nothing in
 * stock2 posts (slice S4's census). PURE tier; the timers ride on the alarm group's tick (omcid_alarm.c). */
#ifndef OMCID_POWERSHED_H
#define OMCID_POWERSHED_H
#include "omcid.h"
#include "base/base.h"

int  omcid_power_ac_off(struct omci_ctx *ctx);   /* 0x420fb4: 0, or the failing step's error (only logged by stock2) */
int  omcid_power_ac_on(struct omci_ctx *ctx);    /* 0x420f14 */
void omcid_powershed_tick(struct omci_ctx *ctx, u64 now_ms);
u64  omcid_powershed_next_deadline(void);        /* absolute ms of the next due timer, 0 = none */
void omcid_powershed_reset(void);                /* process start / tests: no timer pending */

#endif
