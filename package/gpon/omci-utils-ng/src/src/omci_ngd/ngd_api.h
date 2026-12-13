/* SPDX-License-Identifier: GPL-2.0-only */
/*@ ngd_api.h — TASKS #657 C1 + C3 (W895, port_scoping/a4_specs/W895_omci_ngd_ubus_object.md; W886 §4.2-§4.3): the PURE half
 * of omci_ngd's ubus object `omci_ngd` — the documents' versions and the material-change events. The libubus half is
 * ngd_ubus.c (the object, the reply / event builder struct ngd_ub_rb); the methods' answers are omci_ngd.c's (status, events,
 * publish) and ngd_live_sys.c's (live, inventory). Compiles for the x86_64 host tests (ngd_test t_api).
 *
 * VERSIONS (R1). A document method hands out the text its file holds (R2) with `seq` = ngd_api_seq of that text: an OPAQUE
 * 53-bit number, never 0, equal ⇔ the same bytes (FNV-1a 64 folded to 53 bits — what ucode / JSON carry exactly; the same
 * contract as omcid's document methods, STATUS_SCHEMA §26), so a version survives a daemon restart only if the text did.
 *
 * EVENTS (R6). Each new entry of events.json's rings, in time order across them: the PLOAM timeline -> `ploam.state`, the
 * alarms -> `alarm`, the link ring's `link` entries -> `link` (its other kinds — TCAs, interval end, GTC status — are not
 * evented), the optic states -> `optic.state`; and a new inv_seq -> `inventory`. Every event carries `ev`: +1 per event the
 * object MEANT to send while it had a subscriber (omcid's rule: nothing is built or counted without one), so a gap = something
 * was not delivered — dropped for want of send headroom (ngd_ubus.h), or entries a ring overwrote before they were announced
 * (their numbers are skipped, `lost`) — and the subscriber re-reads `events`. The first call only takes the rings' marks:
 * what happened before the object existed is events.json's, not an event. */
#ifndef NGD_API_H
#define NGD_API_H

#include "base/base.h"
#include "ngd_ev.h"
#include "ngd_ubus.h"

/* the version of a document text (a, then b: the body and its envelope tail) */
u64 ngd_api_seq(const char *a, u32 an, const char *b, u32 bn);

/* where the announcer sends: the libubus side (ngd_ubus.h ngd_ub_ev_*), or the host test's recorder */
struct ngd_api_evsink {
	void *u;
	bool (*subscribed)(void *u);
	const struct ngd_ub_rb *(*begin)(void *u);
	int (*send)(void *u, const char *type);          /* 0 sent, < 0 not delivered */
};

struct ngd_api_ann {
	bool primed;
	u32 tl_n, al_n, lk_n, os_n;          /* the rings' pushed counts announced up to */
	u32 inv_seq;
	u32 ev;                              /* the last `ev` number used */
	u32 sent, undelivered, lost;         /* events sent / not delivered / ring entries overwritten before their turn */
};

/* Announce what changed since the last call (see the head). inv_seq: the live sampler's current one. */
void ngd_api_announce(struct ngd_api_ann *a, const struct ngd_ev *m, u32 inv_seq, const struct ngd_api_evsink *s);

#endif
