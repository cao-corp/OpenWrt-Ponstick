/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_ubusapi.h — OUR omcid's ubus API, our side (TASKS #632 N1.0; port_scoping/omcid_build/DESIGN_N1_UBUS_API.md §2-§3).
 * PURE tier (host + mips): the methods' work and their renderer, the events, and the MIB's generation pair. The libubus side
 * (the object "omcid" + "omcid.omci", the blobmsg policies, the deferral, the reply / notify send, R1's send-headroom check)
 * is sysglue/ubus_glue.c; the daemon wires the two in omcid_sys_ubus.c. Nothing here links libubus: the replies and events
 * are built through struct omcid_rb_ops (sysglue/omcid_rb.h), which the glue backs with a blob_buf and the host unit test
 * with JSON text (test/omcid_test_api.c).
 *
 * THE GENERATION PAIR (struct mib gen / seq, omcid.h): omcid_mib_built at every MIB build (gen + 1, seq 0, the mib.reset
 * event), omcid_mib_touch at every operation that may store (seq + 1, the mib.change event). The bump sites (DESIGN_N1 §3.3,
 * R2) — each one the ONLY cover of the path it names, so a mutant deleting it is caught (api_xdiff.py --mutants):
 *   B1 omcid_core.c   omcid_core_handle: a frame (the OLT's, an rmr) whose action may write — every action but Get,
 *                     Get next, Get current data, MIB upload (next), Get all alarms (next)
 *   B2 omcid_mib.c    mib_reset_ex: the rebuild (omcid_mib_built)
 *   B3 omcid_cli.c    the shared write cores, where no update runs: B3s meads of an INACTIVE ('*') ME, B3c mec (an
 *                     inactive ME is made without an update), B3d med
 *   B4 omcid_alarm.c  omcid_attr_write: the ONU's own status-attribute stores (op state, config ind, ARC)
 *   B5 omcid_mib.c    omcid_me_update: every successful update — the write cores' sets on an active ME, the ifup listener,
 *                     power shedding, a POTS / multicast internal update (inside a frame it repeats B1: harmless)
 *   B6 omcid_cli.c    swiu: the software-image actions the pipe runs on ME 7 without a frame
 * A site another one always covers would let its own mutant survive (api_xdiff.py --mutants): that is why B3 is not
 * at the active set (B5 is) and B1 stays at the frame (a Delete frame runs no update).
 */
#ifndef OMCID_UBUSAPI_H
#define OMCID_UBUSAPI_H
#include "omcid.h"
#include "sysglue/omcid_rb.h"
#include "str/str.h"
#include <sys/socket.h>

/* ---------------------------------------------------------------------------------------------- the generation pair */
enum { OMCID_CHG_NONE = 0, OMCID_CHG_CREATE, OMCID_CHG_DELETE, OMCID_CHG_SET, OMCID_CHG_TABLE, OMCID_CHG_OTHER };
void omcid_mib_touch(struct mib *m, int op, u16 cls, u16 inst, u16 mask);   /* seq + 1; op != NONE: mib.change */
void omcid_mib_event(struct mib *m, int op, u16 cls, u16 inst, u16 mask);   /* mib.change only (seq already moved) */
void omcid_mib_built(struct mib *m);                                         /* gen + 1, seq 0, mib.reset */
void omcid_mib_reset_kept(struct mib *m);   /* N2.7: mib.reset {rebuilt: false} — a reset ran, the MIB kept (gen unchanged) */
void omcid_mib_reset_noted(struct mib *m, u64 now_ms);                       /* every MIB reset, rebuilt or not */
u8   omcid_mib_origin(struct mib *m, u8 origin);                             /* set; returns the previous */
const char *omcid_origin_name(u8 origin);
const char *omcid_reset_by_name(u8 by);
/* after msg_handle answered one frame (omcid_core.c): B1 and the frame's events (mib.change of an OLT write, mib.upload,
 * olt.identity). rsp / rlen: the answer it built (rlen <= 0: none) */
void omcid_api_frame_done(struct omci_ctx *ctx, struct mib *mib, const u8 *req, u32 len, const u8 *rsp, int rlen);

/*@ ------------------------------------------------------- N1.1: the facts omcid.json publishes (DESIGN_N1 §2.5) */
/*@ "session":{…},"mib_state":{…},"olt":{…},"omci":{…},"detect":{…} as members of the omcid section, after
 * omcid_cfg_render's (STATUS_SCHEMA §24): omcid.json's section and `status` from this one renderer (W906, W901 F10) */
void omcid_api_facts_render(const struct omcid_rb_ops *rb, const struct mib *mib);
/* the same members as JSON text (no braces): the daemon's "did the facts change since the file was written" test */
void omcid_api_facts_text(strbuf *sb, const struct mib *mib);
/*@ TASKS #632 step 3 (W830): the facts' `omci` member — every OMCI message the in-process hook passes (dir 0 down, as received,
 * before omcid's handler; 1 up, as the driver took it) and every send the driver refused */
void omcid_api_omci_count(u32 dir, const u8 *m, u32 len);
void omcid_api_omci_send_failed(void);

/* ------------------------------------------------------------------------------------ what the daemon wires in */
struct omcid_api_env {
	/* the omcid section of omcid.json, its members (omcid_cfg_render + omcid_api_facts_render): `status` renders them into its
	 * reply with the renderer that writes the file */ /*@ W906 */
	void (*status)(const struct omcid_rb_ops *rb);
	/* `profile_export` — the applied configuration's profile as an export, its members into rb; false = it cannot
	 * be exported, why says so (nothing was written into rb) */ /*@ W1189 */
	bool (*profile_export)(const struct omcid_rb_ops *rb, char *why, u32 cap);
	/* `profile_resolve` — the draft (JSON text, n bytes) resolved over the saved configuration, its answer's members into
	 * rb (omcid_profile.h omcid_profile_draft_render); false = refused, why says so (nothing was written into rb) */ /*@ W1230 */
	bool (*profile_resolve)(const struct omcid_rb_ops *rb, const char *draft, u32 n, char *why, u32 cap);
	void (*ev_counts)(struct omcid_ev_counts out[OMCID_EV_OBJ_N]);   /* the glue's per-object notify counters */
	u64  (*now_ms)(void);
	omcid_core_log_fn log;
	/*@ TASKS #632 N2.7 (W828): the engine's detectors (omcid_sys_detect.c) — session = the driver's PLOAM state event as
	 * omcid_api_ev_session received it (the O5 silence check); facts_detect = the MEMBERS of omcid.json's and status's `detect`
	 * table. NULL = not wired (the host unit test) */
	void (*session)(u32 cur, u32 prev);
	void (*facts_detect)(const struct omcid_rb_ops *rb);
};
void omcid_api_set_env(const struct omcid_api_env *env);
/*@ TASKS #632 N2.7 (W828; DESIGN_N2 §2.9): THE ENGINE'S DETECTORS as low-rate events on `omcid` (src/omcid/pol/pol_det.h has the
 * rules; omcid_sys_detect.c feeds them) — omci_ngd subscribes and schedules the engine's ticks from them:
 *   omci.provisioned {cycle, quiet_ms, reset_mono_ms, mono_ms}            the cycle's set-up quiet once the upload began (once)
 *   omci.refused {class, instance, action, result, fresh, mono_ms}   a refused upstream answer
 *   omci.stall {kind: "silence" | "o5", routine, silent_ms, mono_ms}        the provider went silent (after O5: kind o5)
 * Counts and names only (D12: diagnostic). Built only while somebody subscribed (ev_begin), sent through R1's headroom check:
 * omcid's loop never waits for a subscriber. */
void omcid_api_ev_provisioned(u32 cycle, u32 quiet_ms, u64 reset_ms);
void omcid_api_ev_refused(u16 cls, u16 inst, u8 action, u8 result, bool fresh);
void omcid_api_ev_stall(const char *kind, bool routine, u32 silent_ms);
/* the event sink (the glue): has_subs = somebody subscribed to the object; begin = a fresh event builder for it (false:
 * nothing to build); send = R1's headroom check, then ubus_notify (the counters are the glue's) */
struct omcid_ev_sink {
	bool (*has_subs)(int obj);
	const struct omcid_rb_ops *(*begin)(int obj);
	void (*send)(int obj, const char *type);
};
void omcid_api_set_sink(const struct omcid_ev_sink *sink);

/* ------------------------------------------------------------------------------------------------- the methods */
/* one request: the reply into rb (its root table) */
void omcid_api_run(struct omci_ctx *ctx, struct mib *mib, const struct omcid_api_req *r, const struct omcid_rb_ops *rb);
/* the queue was full: {"ok": false, "error": "busy"} */
void omcid_api_busy(const struct omcid_rb_ops *rb);
/* `cli` keeps the rest of ONE long reply (src/common/omci_cli.h); the loop frees it when its time is up: due = that
 * absolute ms (0 = nothing kept), tick = free it when now is past it */ /*@ W914 */
u64  omcid_api_cli_due(void);
void omcid_api_cli_tick(u64 now);
/* status's "api" block: what the loop spent on API requests */
void omcid_api_served(int kind, u32 ms);

/* --------------------------------------------------------------------------------------------------- the events */
void omcid_api_ev_session(u32 cur, u32 prev);                 /* the driver's PLOAM state event (omcid_alarm.c) */
void omcid_api_ev_notify(const u8 *frame, u32 len);           /* an alarm / AVC the ONU sends (the daemon's notify TX) */
/* a reload / re-registration answered (omcid_main.c): config.applied {keys, reregistered}; session.reregister */
void omcid_api_ev_applied(const char *const *keys, u32 nkeys, bool reregistered, const char *by, const char *result);
void omcid_api_ev_rereg(const char *phase, const char *by, const char *result);   /* result NULL: not in the event */
/* omcid.omci: one message of the OMCI recording's record points (the in-process hook, omio_entry.c — omio_hook.h
 * omio_inproc_tap); m = the message as it was, credentials included */ /*@ D38, W815 */
bool omcid_api_omci_wanted(void);
void omcid_api_omci_event(u32 dir, const u8 *m, u32 len, u32 flags, s32 ring_n);


/* ------------------------------------------------------------------------------------------- test seams (host) */
const char *omcid_api_errname(int code);
void omcid_api_reset_state(void);                             /* the module's counters back to zero (tests) */

#endif
