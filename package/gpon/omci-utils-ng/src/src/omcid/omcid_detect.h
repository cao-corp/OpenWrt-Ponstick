/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_detect.h — TASKS #632 N2.7 (DESIGN_N2_POLICY_STAGE §2.9, §3.8; W828): THE ENGINE'S DETECTORS INSIDE OUR omcid, the SYS
 * half (omcid_sys_detect.c, MIPS: the daemon and the exec-diff build). The rules are the PURE machine's (src/omcid/pol/pol_det.h);
 * this file feeds it from omcid's own frames and publishes what it finds as events on the `omcid` object (omcid_ubusapi.h
 * omcid_api_ev_provisioned / _refused / _stall), which omci_ngd subscribes to:
 *   · every downstream OMCI frame omcid's loop takes from the ONU FIFO (omcid_main.c, right before frame_in): the counts, the
 *     silence's clock, the OLT's MIB reset — at the drain's time (omcid_trig_clock's: no clock read per frame);
 *   · every upstream message the driver accepted (omcid_api.c omci_tx): a refused answer -> omci.refused;
 *   · the driver's PLOAM state event (omcid_ubusapi.c omcid_api_ev_session -> env.session): the O5 silence check;
 *   · the loop's tick: omci.provisioned / omci.stall; the next due time joins the loop's deadline.
 * Also the refused answers' tally and the counters' document (omcid_stats.h) are told of every refusal and MIB reset here. */
#ifndef OMCID_DETECT_H
#define OMCID_DETECT_H

#include "omcid.h"
#include "str/str.h"
#include "sysglue/omcid_rb.h"

void omcid_det_init(void);
/* one downstream OMCI frame (msg = the frame, len its length) taken at now (the drain's time) */
void omcid_det_rx(const u8 *msg, u32 len, u64 now);
/* one upstream message as sent (the driver accepted it) */
void omcid_det_tx(const u8 *msg, u32 len);
/* the driver's PLOAM state event (env.session) */
void omcid_det_session(u32 cur, u32 prev);
/* the loop's tick: the detections that are due published; returns the next due time (0: nothing pending) */
u64  omcid_det_tick(u64 now);
/* omcid.json / status's `detect` members (env.facts_detect; omcid_facts.c renders them) */
void omcid_det_facts(const struct omcid_rb_ops *rb);

#endif
