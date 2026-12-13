/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_pots.h — ME 53 PPTP POTS UNI (TASKS #375, coverage ledger: the last DEFERRED group). The class is registered by
 * omcid_me_pots.c; these are the entry points the daemon's existing plumbing calls: the alarm group's tick / deadline pair
 * (stock2's "pots_sd" thread, run as a deferred step of this loop) and the UNI-G update's POTS leg (omcid_me_uni.c). */
#ifndef OMCID_POTS_H
#define OMCID_POTS_H
#include "omcid.h"
#include "base/base.h"

#define OMCID_POTS_CLASS 53u

/* stock2 pots_shutdown_thread 0x4226d8 for every ME 53 whose Administrative state went to 2 (shutting down): the state
 * written to 1 (locked) through me_attr_write. Called from the alarm group's tick. */
void omcid_pots_tick(struct omci_ctx *ctx, u64 now_ms);
u64  omcid_pots_next_deadline(void);   /* 1 (= at once) while a shutdown is pending, else 0 */

#endif
