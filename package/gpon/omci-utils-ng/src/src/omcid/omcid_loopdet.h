/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_loopdet.h — ME 65528 ONU loop detection (TASKS #375, coverage ledger §0 item 6): the class itself is registered by
 * omcid_me_loopdet.c; these are the three entry points the daemon's existing plumbing calls (the alarm group's tick /
 * deadline pair, which the event loop already drives, and its driver-event switch for event 21). */
#ifndef OMCID_LOOPDET_H
#define OMCID_LOOPDET_H
#include "omcid.h"
#include "base/base.h"

/*@ FIO_LAN_PORT_LOOP_DETECTION_CFG_SET (abi751 LAN nr 0x27, _IOW 12 B) — stock2 literal @0x4437ac; dev_ctl length 12
 * (`li v0,12` @0x44374a): {u32 lan port, u32 enable != 0, u32 auto shutdown != 0} (stores @0x443734-0x443748) */
#define OMCID_IOC_LAN_LOOP_DETECTION_CFG_SET   0x800c0727u
/*@ FIO_LAN_PORT_LOOP_DETECTION_PACKET_SEND (abi751 LAN nr 0x29, _IOW 8 B) — stock2 literal @0x4438e0; length 8
 * (`li v0,8` @0x44387e): {u32 lan port, u16 svlan, u16 cvlan} (stores @0x443874-0x44387c) */
#define OMCID_IOC_LAN_LOOP_DETECTION_PKT_SEND  0x80080729u
/*@ the exception ethertype table (PE table 79), row 1 = 0xFFFA (stock2 @0x446850, called by the api create @0x443650) */
#define OMCID_GPE_TBL_EXC_ETHERTYPE            79u
#define OMCID_LOOPDET_ETHERTYPE                0xfffau

/* the per-row timers (stock2's timeout facility 0x41045c / 0x410544, one-shot: every handler re-arms itself) — the alarm
 * group's tick and next-deadline call these */
void omcid_loopdet_tick(struct omci_ctx *ctx, u64 now_ms);
u64  omcid_loopdet_next_deadline(void);   /* absolute ms of the next due timer, 0 = none */
/*@ stock2 @0x428318 (event_cb type 10 @0x408b54, posted by the ONU event thread for driver event 21 per matching UNI,
 * @0x434030-0x4340fe): a loop on the UNI with this PPTP Ethernet UNI ME id. 0 or a negative error. */
int  omcid_loopdet_event(struct omci_ctx *ctx, u16 instance, u16 uni_me_id);

#endif
