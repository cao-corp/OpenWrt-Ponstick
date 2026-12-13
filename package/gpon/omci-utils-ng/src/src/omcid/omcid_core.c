/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_core.c — the receive side of stock2's core: the message FIFO between the receive path and the dispatch, the
 * processing switch, failsafe mode and the message-pool count (PURE tier, host + mips). TASKS #375, slice S2 2026-10-15.
 *
 * WHAT STOCK2 DOES (DATA, md5 5a40144b omcid, mips16_dis):
 *   receive   every OMCI frame — the OLT's (event_cb 0x408890) and the command pipe's `rmr` (0x4055e4) — enters
 *             omci_msg_recv 0x406f6c: len > 1976 -> -2; msg_pool_get (malloc, ctx+1800 = messages allocated;
 *             a failure -> -4); msg_fifo_put 0x40e7dc into the 256-element FIFO ctx+1828 (msg_fifo_init 0x40e75c: a
 *             1024-byte buffer of 4-byte elements; the IFXOS FIFO_Library init -> (1020 / 4) + 1 = 256) — full -> -15 and the
 *             message is freed; else the core thread's event is signalled; 0.
 *   core      omci_core_thread_main 0x409fcc: while ctx+1872 (processing enabled) is 0 it sleeps 1 ms and takes nothing
 *             (@0x409ffc-0x40a012); otherwise it takes the FIFO's oldest message, drops it while the action thread is busy
 *             (OMCID-FIX(no busy drop), omcid_main.c), answers a retransmission from the cache (0x409dc8) or runs
 *             service_action 0x409e50 -> the action thread: response header 0x409538, msg_handle 0x4095b8.
 *   failsafe  ctx+2414 (failsafe_enable 0x4080a0, `fe`; omci_init @0x408426 stores 0): when msg_handle returns non-zero,
 *             the action thread logs "... in failsafe mode" and re-builds the response header over the request
 *             (0x409538 @0x409a6a) — for a baseline request that memsets the whole response first, so the reply is
 *             result 0 with an all-zero content; its AK is the request's AR (@0x409a50-0x409a70).
 *   pool      ctx+1800 counts the messages allocated: a request lives until both threads put it, a response until it is
 *             sent — except the one the retransmission cache keeps per priority (0x409aaa-0x409acc: the old one put, the
 *             new one held). mib_reset's cache clear 0x40940c only marks both slots invalid (@0x409414-0x40941a): their
 *             messages stay held until the slot is next replaced. `mps` (0x4086b0) prints ctx+1800; `mng` (0x4081e0) the
 *             FIFO's fill (the FIFO_Library count, fifo +20).
 * OURS: one thread. A frame is handled at once while processing is enabled and nothing is queued; otherwise it waits in
 * this FIFO, in arrival order, and the daemon's loop drains it (omcid_core_drain) once processing is enabled again. */
#include "omcid.h"
#include "omcid_alarm.h"   /* omcid_notify_enabled: ctx+1872 is the alarm group's switch (AVCs read it too) */
#include "omcid_ubusapi.h" /*@ TASKS #632 N1.0: bump site B1 + the frame's events (omcid_api_frame_done) */
#include "omci_wire.h"     /*@ TASKS #632 N2.4: omio_injection_tci, the injection ids' one definition */
#include "omcid_asked.h"   /* an OLT retransmission counted in the ledger */ /*@ W1158 */
#include "omcid_olt.h"     /* the OLT's request read by the identification */ /*@ W1334 §5.4.1 */
#include "omcid_qos.h"     /*@ W1457 UC: the traffic descriptors' unit after an OLT-G Set */
#include "base/base.h"
#include <string.h>

#define RXQ_SLOTS 256u        /* stock2's FIFO elements (above) */
/*@ OMCID-FIX(rx queue bytes): stock2 mallocs each queued message (only the 256-element FIFO bounds them); ours keeps the
 * queued frames in one static ring of 128 KiB — 256 baseline frames take 12 KiB, so the bound is reached only by
 * extended frames while processing is disabled, and the answer there is stock2's own allocation failure, -4 */
#define RXQ_BYTES (128u * 1024u)

static struct {
	u32 head, tail, used;      /* byte ring offsets / bytes in use (each entry: u16 length + the frame) */
	u32 n;                     /* frames queued */
	u8  ring[RXQ_BYTES];
	u32 ohead;                 /*@ TASKS #632 N1.0: org[] of the oldest queued frame */
	u8  org[RXQ_SLOTS];        /* each queued frame's origin (OMCID_ORIGIN_*: the OLT's FIFO, an rmr) for its drain */
} q;
static u8 g_qorigin;           /* the origin omcid_core_rx queues the next frame under */
static bool g_failsafe;        /* stock2 ctx+2414 */
static bool g_retx_held[2];    /* a cache slot that has ever held a response (the pool count's view, above) */
static omcid_core_held_fn g_held;    /*@ TASKS #632 N2.4: an rmr injection's answer, not transmitted (omcid.h) */

void omcid_core_set_held(omcid_core_held_fn fn) { g_held = fn; }

/* the injection ids (omio.h omio_injection_tci: 0xB3DD-0xB3DF vlan_injector's ME 171 template, 0xFE00-0xFEFF omci-utils-ng's) */
bool omcid_core_injection_tci(u16 tci)
{
	return omio_injection_tci(tci);
}

/*@ OMCID-FIX(rmr injection answers held): one upstream answer through tx, unless it answers an rmr frame (origin cli) with an
 * injection id — then not transmitted (0, "sent"), the bytes the driver would have got handed to the recording (g_held) */
static int core_send(struct omci_ctx *ctx, const struct mib *mib, const u8 *req, omcid_core_tx_fn tx, const u8 *rsp, u32 len)
{
	if (mib && mib->origin == OMCID_ORIGIN_CLI && omcid_core_injection_tci((u16)((u32)req[0] << 8 | req[1]))) {
		if (g_held)
			g_held(rsp, omci_tx_wire_len(rsp, len));
		return 0;
	}
	return tx ? tx(ctx, rsp, len) : 0;
}

void omcid_core_reset(void)
{
	q.head = q.tail = q.used = q.n = 0;
	q.ohead = 0;
	g_failsafe = false;
	g_retx_held[0] = g_retx_held[1] = false;
}

u32 omcid_core_queued(void) { return q.n; }

/* the in-process re-registration's step 4 — the ended session's frames still queued here (processing
 * disabled by `pe 0`) are dropped, as the ended session's FIFO frames are, and the pool count's cached-response slots start
 * empty: what a new process starts with. The failsafe switch is the operator's (kept, like `pe` itself). Returns how many
 * frames were dropped. */ /*@ TASKS #634 (W802) */
u32 omcid_core_session_drop(void)
{
	u32 n = q.n;
	q.head = q.tail = q.used = q.n = 0;
	g_retx_held[0] = g_retx_held[1] = false;
	return n;
}

/* stock2 0x4086b0 omci_msg_pool_size's value: the messages allocated — the queued frames and the responses the
 * retransmission cache holds (one per slot that ever held one, above) */
u32 omcid_core_pool_size(void) { return q.n + (u32)g_retx_held[0] + (u32)g_retx_held[1]; }

/* stock2 0x4080a0 omci_failsafe_enable: ctx+2414 = (enable != 0), under the context lock; 0 */
void omcid_core_failsafe_set(bool on) { g_failsafe = on; }
bool omcid_core_failsafe(void) { return g_failsafe; }

static void ring_put(const u8 *p, u32 n)
{
	for (u32 i = 0; i < n; i++) {
		q.ring[q.tail] = p[i];
		q.tail = (q.tail + 1u) % RXQ_BYTES;
	}
}

static void ring_get(u8 *p, u32 n)
{
	for (u32 i = 0; i < n; i++) {
		if (p)
			p[i] = q.ring[q.head];
		q.head = (q.head + 1u) % RXQ_BYTES;
	}
}

/*@ omci_msg_recv 0x406f6c's queueing half: 0, -2 (len > 1976 @0x406fa6), -4 (no room: OMCID-FIX(rx queue bytes)),
 * -15 (the FIFO's 256 elements full: msg_fifo_put @0x40e806) */
int omcid_core_queue(const u8 *frame, u32 len)
{
	u8 hdr[2];
	if (!frame || len > OMCID_CORE_MSG_MAX)
		return -2;
	if (q.n >= RXQ_SLOTS)
		return -15;
	if (q.used + 2u + len > RXQ_BYTES)
		return -4;
	hdr[0] = (u8)(len >> 8);
	hdr[1] = (u8)len;
	ring_put(hdr, 2);
	ring_put(frame, len);
	q.used += 2u + len;
	q.org[(q.ohead + q.n) % RXQ_SLOTS] = g_qorigin;
	q.n++;
	return 0;
}

static bool dequeue(u8 *buf, u32 cap, u32 *len)
{
	u8 hdr[2];
	u32 n;
	if (!q.n)
		return false;
	ring_get(hdr, 2);
	n = (u32)hdr[0] << 8 | hdr[1];
	if (n <= cap) {
		ring_get(buf, n);
		*len = n;
	} else {
		ring_get(NULL, n);   /* cannot happen: OMCID_CORE_MSG_MAX <= every caller's buffer */
		*len = 0;
	}
	q.used -= 2u + n;
	q.n--;
	q.ohead = (q.ohead + 1u) % RXQ_SLOTS;
	return true;
}

/*@ the failsafe response (stock2 0x409538 over the request after msg_handle failed, @0x409a6a): baseline -> the header
 * (TCI, type = the action with AK = the request's AR, device 0x0A, class, instance) and an all-zero content: result 0.
 * OMCID-FIX(failsafe stale buffer): for any other device id stock2 rewrites only the header of whatever the response
 * buffer held (malloc'd, never cleared: what msg_handle left, or nothing it wrote — stale heap bytes) and sends it with
 * that length; ours re-sends msg_handle's own response with the header rule applied when it built one, and nothing when
 * it built none. Returns the frame length, 0 = no reply. */
static int failsafe_rsp(const u8 *req, u32 len, u8 *rsp, int rc, u32 cap)
{
	u8 mt;
	if (len < 8)
		return 0;
	mt = (u8)((req[2] & OMCI_MT_ACTION) | ((req[2] & OMCI_MT_AR) ? OMCI_MT_AK : 0u));
	if (req[3] == OMCI_DEV_BASELINE) {
		if (cap < OMCI_BASELINE_LEN)
			return 0;
		return omci_frame_baseline(rsp, (u16)((u32)req[0] << 8 | req[1]), mt, (u16)((u32)req[4] << 8 | req[5]),
					   (u16)((u32)req[6] << 8 | req[7]), NULL, 0);
	}
	if (rc <= 0)
		return 0;
	rsp[2] = mt;
	return rc;
}

/* one frame through the core (stock2 core thread + service_action + action thread; the caller already decided it is
 * not to be queued): the retransmission cache, msg_handle, failsafe, the reply when its AK bit is set, the cache store */
int omcid_core_handle(struct omci_ctx *ctx, struct mib *mib, const u8 *frame, u32 len, omcid_core_tx_fn tx,
		      omcid_core_log_fn log)
{
	static u8 rsp[OMCI_FRAME_MAX];
	struct omci_msg m;
	const u8 *again;
	u32 again_len;
	int rc;
	bool parsed = omci_parse(frame, len, &m) == 0;
	if (ctx && parsed && m.mic_bad)
		ctx->run.mic_bad++;   /* (the extended-format latch is msg_handle's: omcid_notify_rx) */
	/*@ a retransmission (the TCI of the last answered request of its priority): the cached response again, NOT executed
	 * (stock2 service_retransmission 0x409dc8, before the dispatch @0x40a074; omcid.h) */
	if (omcid_retx_lookup(frame, len, &again, &again_len)) {
		int t;
		if (mib && mib->origin == OMCID_ORIGIN_OLT)
			omcid_asked_retx((u16)((u32)frame[0] << 8 | frame[1]));   /* the OLT asked the same again (omcid_asked.h) */ /*@ W1158 */
		if (log)
			log("OMCI - retransmit tid 0x%04x", (int)((u32)frame[0] << 8 | frame[1]));
		t = core_send(ctx, mib, frame, tx, again, again_len);
		if (t != 0 && log)
			log("service_retransmission - omci_msg_send failed", 0);
		return 0;
	}
	/*@ stock2 0x409e50 service_action (the core thread, @0x40a07e): hands the frame to the action thread (msg_handle) and
	 * waits up to action_timeout ms (ctx+4404, 900 at init, `ats` sets it) for its "handled" event; then sends the
	 * response when its AK bit is set and drops it otherwise ("Drop message with Ak == 0").
	 * OMCID-FIX(no action timeout): when the wait times out stock2 sends NOTHING — the late response is cached for a
	 * retransmission (@0x409ac2) and freed by the next service_action ("synchronizing action handled event required"),
	 * so the OLT gets it only by retransmitting. Ours has one thread and no wait to bound: the response goes out when
	 * msg_handle returns, however long it took (omci_simulate raises the timeout to 10000 for its replays for the same
	 * reason) */
	rc = msg_handle(ctx, mib, frame, len, rsp, sizeof rsp);
	if (g_failsafe && omcid_msg_handle_failed()) {
		if (log)
			log("ActionThread - Got the %d error from msg_handle in failsafe mode", rc);
		rc = failsafe_rsp(frame, len, rsp, rc, sizeof rsp);
	}
	if (rc > 0 && omci_rsp_wants_reply(rsp, (u32)rc)) {
		int t = core_send(ctx, mib, frame, tx, rsp, (u32)rc);
		if (t && log)
			log("service_action - Got the %d error from omci_msg_send", t);
		omcid_retx_store(frame, len, rsp, (u32)rc);   /*@ the action thread's store @0x409a84-0x409acc */
		g_retx_held[(frame[0] >> 7) & 1u] = true;
	} else if (rc < 0 && log) {
		log("msg_handle: %d", rc);
	}
	/* THE IDENTIFICATION reads the OLT's request once it is answered — its MIB reset opens one, a rule of
	 * the walk's `identify` list identifies (omcid_olt.h; nothing without a persona stating modes). A retransmission above is
	 * no new request */ /*@ W1334 §5.4.1 (part I1) */
	if (parsed)
		omcid_olt_request(mib, &m);
	/*@ W1457 UC: an OLT-G Set may name the OLT — the traffic descriptors' unit is decided again (omcid_qos.h; a Huawei OLT sends
	 * its OLT-G before every descriptor in every recording we hold, so this only matters for an OLT that names itself late) */
	if (parsed && !m.ak && m.action == OMCI_ACT_SET && m.class_id == 131 && mib && mib->origin == OMCID_ORIGIN_OLT)
		omcid_td_unit_refresh(ctx, mib);
	omcid_api_frame_done(ctx, mib, frame, len, rsp, rc);   /*@ TASKS #632 N1.0: B1 + the frame's events */
	return 0;
}

/*@ a received frame (stock2 omci_msg_recv 0x406f6c -> the core thread): handled now when processing is enabled and no
 * earlier frame waits, else queued in arrival order. Returns omci_msg_recv's code: 0, -2, -4 or -15.
 * OMCID-FIX(pe at once): stock2's core thread tests ctx+1872 only at the top of its loop (@0x409ffc); a frame that
 * arrives while it still waits on the message event (1000 ms, @0x40a030) is taken whatever `pe` says — so `pe 0` holds
 * frames only from the moment that wait next times out (cli_xdiff: an rmr 0.6 s after `pe 0` was handled at once). Ours
 * holds every frame from `pe 0` on. */
int omcid_core_rx(struct omci_ctx *ctx, struct mib *mib, const u8 *frame, u32 len, omcid_core_tx_fn tx,
		  omcid_core_log_fn log)
{
	if (len > OMCID_CORE_MSG_MAX)
		return -2;
	g_qorigin = mib ? mib->origin : 0;
	if (!omcid_notify_enabled() || q.n)
		return omcid_core_queue(frame, len);
	return omcid_core_handle(ctx, mib, frame, len, tx, log);
}

/* the core thread's loop (0x409fcc): while processing is enabled, the queued frames in order. Returns how many ran. */
u32 omcid_core_drain(struct omci_ctx *ctx, struct mib *mib, omcid_core_tx_fn tx, omcid_core_log_fn log)
{
	static u8 buf[OMCID_CORE_MSG_MAX];
	u32 n = 0, len;
	while (omcid_notify_enabled() && q.n) {
		u8 org = q.org[q.ohead], prev = mib ? mib->origin : 0;
		(void)dequeue(buf, sizeof buf, &len);
		if (mib)
			mib->origin = org;               /*@ TASKS #632 N1.0: the origin it was queued under */
		if (len)
			(void)omcid_core_handle(ctx, mib, buf, len, tx, log);
		if (mib)
			mib->origin = prev;
		n++;
	}
	return n;
}
