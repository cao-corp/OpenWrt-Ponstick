/* SPDX-License-Identifier: GPL-2.0-only */
/*@ pol_det.h — TASKS #632 N2.7 (DESIGN_N2_POLICY_STAGE.md §2.9, §3.8; W828): THE ENGINE'S DETECTORS INSIDE OUR omcid. PURE tier
 * (host ASan + MIPS): no syscall, no file, no clock — every input is a call with its time, every output a return value.
 *
 * WHAT MOVED: until N2.7 omci_ngd decided, at its 2-s tick and from the hook's stats page, when something happened that can change
 * the compatibility engine's diagnosis (src/omci_ngd/ngd_pure.c ngd_eng_page: the refusal ring's signatures, the downstream
 * silence, the O5 silence, the provisioning tracker). Those DETECTIONS are omcid's now — taken where the facts are, on omcid's own
 * frames, in milliseconds — and published as low-rate events on the `omcid` object (omcid_ubusapi.h omcid_api_ev_*): omci_ngd
 * subscribes to them and keeps only the SCHEDULING of the engine (the burst's quiet time, ATTENTIVE, the bring-up fold, the
 * debounce / gap / hourly fuse, the spawn). The rules are ngd_eng_page's, one for one:
 *   · omci.provisioned — after the OLT's MIB reset (P0: ME 2 action 15, AR, baseline or extended), the provider's set-up (the
 *     downstream Create / Delete / Set / Set table / MIB upload / upload next / MIB reset messages) quiet for the rules'
 *     mib-quiet once the MIB upload began (the upload request of ME 2, or a downstream upload next): ONCE per cycle
 *     (ngd_fb_* — the provisioning tracker below, armed at the frame instead of at the 2-s look);
 *   · omci.refused — every refused UPSTREAM answer (AK, an action whose answer starts with a result, result 1..15 but 6 busy:
 *     what the stats page's error ring held, omio.c omio_count) with `fresh` = its (class, action, result) is not in this
 *     cycle's set of POL_DET_SIG_N signatures (a full set: every one is fresh — cannot tell, as the ring's overrun was). The set
 *     is forgotten at the OLT's MIB reset and with the process (a new omcid). The ring's other "cannot tell" cases (an overrun
 *     between two looks, a record being written) are gone: every answer is seen when it is sent;
 *   · omci.stall — the provider sent something and then nothing for POL_DET_STALL_MS (once per silence), `routine` = it had
 *     created a set-up: a downstream Create since its last MIB upload / upload next / reset AND a GEM port / bridge port Create
 *     (ME 268, 47, 266) since omcid started (eng_nothing_made, negated; until N2.7 the second count was the stats page's, kept
 *     across omcid restarts); and kind "o5" — O5 entered (the driver's PLOAM state event omcid receives) with no downstream
 *     message for POL_DET_STALL_MS after it (once per entry; leaving O5 or any downstream message ends the check).
 * omci_ngd decides from them exactly what ngd_eng_page decided (ngd.h "the engine"): a refusal burst triggers when it held a
 * fresh refusal, a watched match, or while the engine is attentive; a silence triggers when it is not routine or while
 * attentive; an O5 silence always. */
#ifndef POL_DET_H
#define POL_DET_H

#include "base/base.h"
#include "omci_wire.h"     /*@ OMIO_DEV_* / OMIO_MT_* / OMIO_ACT_* (ngd.h carried it until W978) */
#include "str/str.h"


/*@ ---- the provisioning tracker (the recipe's fallback run's until TASKS #672 deleted the recipe, W975; the names kept): the
 * downstream Create / Delete / Set / Set table / MIB upload / MIB upload next / MIB reset messages counted ----
 * act = those messages (a wrapping sum: only its changes matter), up = the MIB upload requests, next = the downstream MIB
 * upload next messages. */
/*@ the detectors' limits (W978: moved here from omci_ngd's ngd.h, where the compatibility engine they were tuned for lived — E5,
 * W685; the engine is deleted, TASKS #672). STALL_MS: a downstream silence that long is a stall (> the assistant's
 * OMCI_SILENT_S, 60 s); SIG_N: refusal signatures remembered per MIB-reset cycle. omci_ngd's sandbox build shortened STALL_MS
 * to 5 s; no omcid build ever had that (omcid never defined NGD_SANDBOX). */
#define POL_DET_STALL_MS 70000u
#define POL_DET_SIG_N 32u
#define NGD_MIB_QUIET_MS 15000u     /* the set-up's quiet time once the upload began (vlan_injector's mib-quiet default, kept) */
struct ngd_prov { u32 act, up, next; };
/* one MIB-reset cycle's provisioning */
struct ngd_fb {
	bool armed;         /* a MIB reset of this omcid instance was seen */
	bool upload;        /* the OLT started the MIB upload after it (MIB upload or MIB upload next counted) */
	u8 pad_[2];
	u32 up0, next0;     /* the MIB upload requests and the downstream MIB-upload-next count at the reset */
	u32 act;            /* the provisioning count last seen */
	u64 since_ms;       /* when it last moved: the quiet time runs from here */
};
/* A MIB reset at now_ms on the counts c: the cycle starts; nothing seen yet. */
void ngd_fb_arm_c(struct ngd_fb *f, const struct ngd_prov *c, u64 now_ms);
/* Follow the counts c at now_ms; true once the upload was seen and the provisioning has been quiet for quiet_ms (c NULL: false). */
bool ngd_fb_quiet_c(struct ngd_fb *f, const struct ngd_prov *c, u64 now_ms, u32 quiet_ms);

/* what pol_det_rx / pol_det_tick report (bits) */
#define POL_DET_RESET       0x01u   /* rx: the OLT's MIB reset (the cycle starts) */
#define POL_DET_PROVISIONED 0x02u   /* tick: omci.provisioned */
#define POL_DET_STALL       0x04u   /* tick: omci.stall kind "silence" (routine in *routine) */
#define POL_DET_STALL_O5    0x08u   /* tick: omci.stall kind "o5" */

struct pol_det {
	/* the cycle: the OLT's MIB resets and the provisioning tracker (the fallback's machine, ngd_fb_*) */
	u32 cycles;                     /* OLT MIB resets seen */
	u64 reset_ms;                   /* the newest (0 = none since omcid started) */
	struct ngd_prov cnt;            /* P0's counts as the stats page kept them (ngd_prov_of_page's three) */
	struct ngd_fb prov;
	bool prov_fired;                /* omci.provisioned was published for this cycle */
	/* the refusal signatures of this cycle: class << 16 | action << 8 | result */
	u32 nsig;
	u32 sig[POL_DET_SIG_N];
	/* the downstream silence */
	bool down_seen;                 /* the provider sent something since omcid started */
	bool stall_fired;               /* omci.stall was published for the current silence */
	u64 down_ms;                    /* the newest downstream message */
	u32 marks;                      /* downstream MIB upload + upload next + MIB reset messages */
	u32 creates;                    /* downstream Create messages */
	u32 cr_base;                    /* creates at the newest mark */
	u32 svc;                        /* downstream Create REQUESTS of ME 268 / 47 / 266 (GEM port, bridge port) */
	/* the O5 silence */
	bool o5_armed;
	u64 o5_ms;
	/* counters (omcid's status `detect`, the tests) */
	u32 n_provisioned, n_refused, n_fresh, n_stall, n_routine, n_o5;
};

/* one refused answer as pol_det_tx found it */
struct pol_det_refusal {
	u16 cls, inst;
	u8 action, result;
	bool fresh;
};

void pol_det_init(struct pol_det *d);
/* one OMCI message the OLT sent (the frame as the ONU FIFO delivered it), at now: the counts, the silence's clock, the cycle.
 * Returns POL_DET_RESET when it is the OLT's MIB reset */
u32  pol_det_rx(struct pol_det *d, const u8 *m, u32 len, u64 now);
/* one upstream message as the driver accepted it (the policy stage's rewrites included): true = a refused answer, *r filled */
bool pol_det_tx(struct pol_det *d, const u8 *m, u32 len, struct pol_det_refusal *r);
/*@ TASKS #632 N2.7: what the stats page saw BEFORE this omcid (the page lives for the boot; omci_ngd's first look at it took the
 * same until N2.7): down_before = a downstream message ever (the silence then counts from now, as omci_ngd's did from its first
 * look), svc_before = the provider's GEM / bridge port / interworking TP Creates. Once, when the page is first available; a
 * message counted since raises nothing twice (svc is the larger of the two, the page's including this omcid's) */
void pol_det_seed(struct pol_det *d, bool down_before, u32 svc_before, u64 now);
/* the driver's PLOAM state event {cur, prev} at now: an entry into O5 arms the O5 silence check, leaving O5 ends it */
void pol_det_ploam(struct pol_det *d, u32 cur, u32 prev, u64 now);
/* at a tick: POL_DET_PROVISIONED / POL_DET_STALL / POL_DET_STALL_O5 found (each once); *routine for POL_DET_STALL.
 * quiet_ms = the set-up's quiet time (NGD_MIB_QUIET_MS) */
u32  pol_det_tick(struct pol_det *d, u64 now, u32 quiet_ms, bool *routine);
/* the next time pol_det_tick has something to decide (0 = nothing pending) */
u64  pol_det_next(const struct pol_det *d, u32 quiet_ms);
/*@ (omcid.json / status `detect` is rendered by omcid_facts.c omcid_detect_render from this state — TASKS #658, W906 F10 / W907:
 *  pol_det_json, its text twin, is gone) */

#endif
