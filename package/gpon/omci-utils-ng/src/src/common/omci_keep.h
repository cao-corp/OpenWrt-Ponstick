/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omci_keep.h — the KEPT logs of OUR omcid's OMCI recording (TASKS #737, W1157, 2026-11-08). PURE tier: no system call; the
 * writer's file half is src/omcid/omcid_sys_keep.c, the host tests drive this machine directly (src/trace/test/trace_test.c) and
 * trace_mkring replays a tester's recording through it (`keep`).
 *
 * WHY. omci.log is a 128 KiB ring (~1,900 baseline messages, ~9 h of a PM-polling OLT): Micallan's 40-hour report
 * (port_scoping/tester_logs/2026-11-07_r677_micallan) kept the last 1,984 of 20,826 records — the OLT's provisioning, the
 * questions it asked before it, and every one-off refusal were gone — and the logger, started 40 h after the boot, never saw them.
 * Personas are built from exactly that conversation, so omcid itself keeps it, apart from the ring, for the whole boot:
 *   · omci_first.log  (OLOG_KIND_FIRST) — the FIRST provisioning since the boot; never replaced;
 *   · omci_latest.log (OLOG_KIND_LATEST) — the LATEST re-provisioning (a burst opened by a later MIB reset); each new one
 *     replaces it (a new file, renamed into place);
 *   · omci_refused.log (OLOG_KIND_REFUSED) — every DISTINCT OLT request omcid refused (an answer with a non-zero result) or did
 *     not answer (OLOG_F_NOANSWER: not recognised — a bad frame, an action outside the request set — or dropped), each the first
 *     time it came, with omcid's answer right after it: the WHOLE bytes, so a reader sees what the decoder does not show (a Test
 *     request's test-select byte). "Distinct": the bytes but the TCI (and a baseline message's trailer: CPCS-UU, CPI, length,
 *     CRC / MIC, which follow the TCI), the same answer result, the same kind. How OFTEN a request came is not here (TASKS #738's
 *     ledger counts per class / action / answer).
 * All three are format-3 logs (omci_log.h) that never wrap: `omci_trace --file PATH` reads each like omci.log, and its header's
 * kind / state / opened_s / not_kept say what it is. Nothing in them is masked (D38: the export masks — omci_trace --mask).
 *
 * WHAT A PROVISIONING BURST IS (DATA, W1157: every tester recording in port_scoping/tester_logs that holds an OLT MIB reset, 2026-10-02
 * .. 11-07 — 101 resets over 47 reports, decided per reset from the downstream messages' clock). A burst OPENS at the OLT's MIB reset
 * (class 2, action 15, AR) when no pin is open, and first takes the PRE-ROLL: the records omci.log still holds from the
 * OLOG_KEEP_QUIET_S before the reset (at most OLOG_KEEP_PREROLL of them) — the OLT's identification questions (Get ONU-G / ONU2-G /
 * software image, vendor probes such as Huawei's 350 / 373, CTC's LOID check) come 0-36 s before its reset in those reports. The
 * main body is 450-1,460 records within 0-10 s of the reset; a few requests follow 15-53 s later (Wacke's OLT: 12-15 records 27-53 s
 * after). With "60 s without an OLT message" every one of those bursts ends within 76 s of its reset; with 30 s some lose their tail
 * (jpatriarca's 10-28 OLT: 58 more records at 39-76 s). So a burst ENDS (state OLOG_END_*):
 *   · QUIET — OLOG_KEEP_QUIET_S (60 s) without an OLT message (judged at the next message, before it is kept: the record that
 *     comes after the silence is not the burst's);
 *   · CAP — OLOG_KEEP_CAP_S (600 s) after its MIB reset, the OLT still talking (no tester burst came near: an OLT that polls more
 *     often than every 60 s would otherwise hold the pin open for ever);
 *   · FULL — it filled (OLOG_KEEP_PIN_BYTES; what did not fit is counted in not_kept) and the OLT's next MIB reset began the next
 *     burst (a reset LOOP: the newest pass becomes the latest pin);
 *   · GAP — the recording's numbering jumped (omci.log removed and made anew under omcid): what follows is not this burst's.
 * A MIB reset that comes while a pin is open (and not full) is part of that burst — a reset loop's first passes stay together.
 *
 * SIZES. OLOG_KEEP_PIN_BYTES = 128 KiB per pin: the largest tester burst (sudo's Nokia OLT, 1,471 records, ~97 KB) with its
 * pre-roll fits, as in omci.log. The refused log is 64 KiB (~480 baseline request + answer pairs). A kept log's file is sized,
 * but only its header is written at creation (olog_init_fresh) and tmpfs gives a page only when it is written, so each costs what
 * it holds, rounded up to the page (16 KiB on the unit): measured in W1157 (trace_mkring keep over the tester recordings).
 *
 * THE REFUSAL'S PAIRING. omcid answers an OLT request while it handles it, before it reads the next frame, so its answer is the
 * next upstream record with the request's TCI. Each downstream request that asks for an answer (AR) is remembered by its TCI and
 * its place in omci.log (OKEEP_PEND of them); the upstream answer with that TCI takes it back. An answer whose action carries a
 * result (omci_wire.h OMIO_RESULT_ACTIONS) and whose result is not 0 is a refusal; a request still unanswered when OKEEP_PEND later
 * requests arrived — or when the OLT sends its TCI again — had no answer. Residual: omcid's `pe 0` (the CLI's hold of every
 * frame) answers later than OKEEP_PEND requests: its held requests read as unanswered.
 *
 * ONE WRITER: omcid's main loop (omcid_sys_log.c omio_record calls okeep_record after each record written to omci.log). */
#ifndef OMCI_KEEP_H
#define OMCI_KEEP_H

#include "omci_log.h"
#include "omci_wire.h"

#define OKEEP_DIR            "/var/run/omci-ng"
#define OKEEP_FIRST_PATH     OKEEP_DIR "/omci_first.log"
#define OKEEP_LATEST_PATH    OKEEP_DIR "/omci_latest.log"
#define OKEEP_REFUSED_PATH   OKEEP_DIR "/omci_refused.log"
#define OLOG_KEEP_QUIET_S    60u
#define OLOG_KEEP_CAP_S      600u
#define OLOG_KEEP_PREROLL    256u
#define OLOG_KEEP_PIN_BYTES  131072u
#define OLOG_KEEP_REFUSED_BYTES 65536u
#define OKEEP_PEND           8u

enum { OKEEP_FIRST, OKEEP_LATEST, OKEEP_REFUSED, OKEEP_N };
_Static_assert(OKEEP_FIRST + 1 == OLOG_KIND_FIRST && OKEEP_LATEST + 1 == OLOG_KIND_LATEST && OKEEP_REFUSED + 1 == OLOG_KIND_REFUSED,
	       "a kept log's kind is its index + 1");
_Static_assert(OLOG_KEEP_PIN_BYTES - OLOG_HDR_BYTES >= OLOG_DATA_MIN && OLOG_KEEP_REFUSED_BYTES - OLOG_HDR_BYTES >= OLOG_DATA_MIN,
	       "a kept log is a valid log (its readers refuse a smaller one)");

static inline const char *okeep_path(u32 which)
{
	static const char *const p[OKEEP_N] = { OKEEP_FIRST_PATH, OKEEP_LATEST_PATH, OKEEP_REFUSED_PATH };
	return which < OKEEP_N ? p[which] : NULL;
}
static inline u32 okeep_bytes(u32 which)
{
	return which == OKEEP_REFUSED ? OLOG_KEEP_REFUSED_BYTES : OLOG_KEEP_PIN_BYTES;
}

struct okeep_pend {
	u32 seq;          /* the request's record in omci.log (0 = a free slot) */
	u32 pos;          /* its position there */
	u32 age;          /* the order it came in (the oldest goes first) */
	u16 tci;
};
struct okeep {
	void *map[OKEEP_N];     /* the kept logs (NULL: none yet) */
	/* a NEW kept log for `which` (OKEEP_*), sized okeep_bytes(which) and initialised (olog_init_fresh, kind which + 1),
	 * replacing the old one — the callee unmaps what map[which] held; NULL when it cannot be made (nothing is kept then) */
	void *(*fresh)(void *u, u32 which, u32 now_s);
	void *u;
	u32 open;               /* the pin open now: OKEEP_FIRST + 1 or OKEEP_LATEST + 1; 0 = none */
	u32 last_down_s;        /* the open pin's newest OLT message */
	u32 ages;
	struct okeep_pend pend[OKEEP_PEND];
};

static inline u16 okeep_be16(const u8 *p) { return (u16)((u32)p[0] << 8 | p[1]); }

/* the record at ring position p of a log (NULL: a pad or the implicit skip); *size = the bytes to the next position */
static inline const struct olog_rec *okeep_rec_at(const void *map, u32 p, u32 *size)
{
	const struct olog_hdr *h = (const struct olog_hdr *)map;
	const u8 *data = (const u8 *)map + OLOG_HDR_BYTES;
	u32 sq;
	*size = olog_size_at(data, h->data_size, p, &sq);
	return sq ? (const struct olog_rec *)(const void *)(data + p % h->data_size) : NULL;
}
static inline const u8 *okeep_msg(const struct olog_rec *r) { return (const u8 *)(const void *)r + OLOG_REC_HDR; }

/* an OMCI message of either format: 1 = AR set and AK clear (a request that asks for an answer) etc. */
static inline u32 okeep_omci(const u8 *m, u32 len) { return len >= 8u && (m[3] == OMIO_DEV_BASE || m[3] == OMIO_DEV_EXT); }
static inline u32 okeep_is_request(const u8 *m, u32 len)
{
	return okeep_omci(m, len) && (m[2] & (OMIO_MT_AR | OMIO_MT_AK)) == OMIO_MT_AR;
}
static inline u32 okeep_is_reset(const u8 *m, u32 len)
{
	return okeep_is_request(m, len) && (m[2] & OMIO_MT_ACTION) == OMIO_ACT_RESET && okeep_be16(m + 4) == OMIO_CLASS_DATA;
}
/* an answer's result (0..255), or -1 when it carries none (not an answer, or an action whose answer starts with no result) */
static inline s32 okeep_result(const u8 *m, u32 len)
{
	u32 act, rpos;
	if (!okeep_omci(m, len) || (m[2] & (OMIO_MT_AR | OMIO_MT_AK)) != OMIO_MT_AK) return -1;
	act = m[2] & OMIO_MT_ACTION;
	if (!((OMIO_RESULT_ACTIONS >> act) & 1u)) return -1;
	rpos = m[3] == OMIO_DEV_EXT ? 10u : 8u;
	return len > rpos ? (s32)(m[rpos] & 15u) : -1;
}
/* the end of what makes a request distinct: a baseline message's content (bytes 8..40: the trailer follows the TCI); an
 * extended one's header + length + content */
static inline u32 okeep_key_end(const u8 *m, u32 len)
{
	u32 e;
	if (m[3] != OMIO_DEV_EXT) return len < 40u ? len : 40u;
	e = len >= 10u ? 10u + okeep_be16(m + 8) : len;
	return e < len ? e : len;
}

/* ---------------------------------------------------------------------------------------------------- the pins */
static inline void okeep_end(struct okeep *k, u32 reason)
{
	struct olog_hdr *h;
	if (!k->open) return;
	h = (struct olog_hdr *)k->map[k->open - 1u];
	__atomic_store_n(&h->state, reason, __ATOMIC_RELEASE);
	k->open = 0;
}

/* one record into the open pin (its numbering = the recording's: a record that does not follow the pin's newest ends it) */
static inline void okeep_pin_put(struct okeep *k, u32 seq, u32 dir, u32 flags, u32 origin, u32 sec, u32 ms, const u8 *m, u32 len)
{
	struct olog_hdr *h = (struct olog_hdr *)k->map[k->open - 1u];
	if (h->head && seq != h->head + 1u) { okeep_end(k, OLOG_END_GAP); return; }
	if (h->not_kept || !olog_room(h, len)) {                   /* full: nothing more (the numbering stays whole) */
		__atomic_store_n(&h->not_kept, h->not_kept + 1u, __ATOMIC_RELAXED);
		__atomic_store_n(&h->head, seq, __ATOMIC_RELEASE);  /* (the records the burst had: head - tseq + 1) */
		return;
	}
	(void)olog_put_seq(h, seq, dir, flags, origin, sec, ms, m, len, NULL, 0);
}

/* the pre-roll: the records omci.log holds from OLOG_KEEP_QUIET_S before the reset (record `seq` at `sec`), at most
 * OLOG_KEEP_PREROLL, in order. omci.log's clock never goes back, so they are its newest records before the reset. */
static inline void okeep_preroll(struct okeep *k, const void *main, u32 seq, u32 sec)
{
	const struct olog_hdr *mh = (const struct olog_hdr *)main;
	u32 p = mh->tpos, w = mh->wpos, sz;
	while (p != w && (u32)(w - p) <= mh->data_size) {
		const struct olog_rec *r = okeep_rec_at(main, p, &sz);
		if (!sz) break;
		p += sz;
		if (!r || r->seq >= seq || (u32)(seq - r->seq) > OLOG_KEEP_PREROLL || (u32)(sec - r->sec) > OLOG_KEEP_QUIET_S)
			continue;
		okeep_pin_put(k, r->seq, r->dir, r->flags, r->origin, r->sec, r->ms, okeep_msg(r), r->len);
		if (!k->open) return;
	}
}

/* ---------------------------------------------------------------------------------------------------- the refusals */
/* is the request q (with its answer's result, or -1 when it had none) in the refused log already? */
static inline u32 okeep_seen(const void *R, const u8 *q, u32 qlen, u32 noanswer, s32 result)
{
	const struct olog_hdr *h = (const struct olog_hdr *)R;
	u32 p = 0, sz, qe = okeep_key_end(q, qlen);
	const struct olog_rec *r, *prev = NULL;
	while (p < h->wpos) {
		r = okeep_rec_at(R, p, &sz);
		if (!sz) break;
		p += sz;
		if (!r) continue;
		if (prev && r->dir == OMIO_DIR_UP) {                       /* the answer of the request just before */
			if (result >= 0 && okeep_result(okeep_msg(r), r->len) == result) return 1;
			prev = NULL;
			continue;
		}
		prev = NULL;
		if (r->dir != OMIO_DIR_DOWN || ((r->flags & OLOG_F_NOANSWER) != 0) != (noanswer != 0)) continue;
		if (okeep_key_end(okeep_msg(r), r->len) != qe || memcmp(okeep_msg(r) + 2, q + 2, qe > 2u ? qe - 2u : 0u)) continue;
		if (noanswer) return 1;
		prev = r;
	}
	return 0;
}

/* a refused (a = the answer) or unanswered (a NULL) request: its record in omci.log at e->pos, if the ring still holds it */
static inline void okeep_refused(struct okeep *k, const void *main, const struct okeep_pend *e, const u8 *a, u32 alen, u32 aflags,
				 u32 aorigin, u32 asec, u32 ams)
{
	const struct olog_hdr *mh = (const struct olog_hdr *)main;
	struct olog_hdr *h;
	const struct olog_rec *r;
	u32 sz, need;
	s32 res = a ? okeep_result(a, alen) : -1;
	if ((u32)(mh->wpos - e->pos) > (u32)(mh->wpos - mh->tpos) || mh->wpos == e->pos) return;   /* released since */
	r = okeep_rec_at(main, e->pos, &sz);
	if (!r || r->seq != e->seq) return;
	if (!k->map[OKEEP_REFUSED] && !(k->map[OKEEP_REFUSED] = k->fresh(k->u, OKEEP_REFUSED, r->sec))) return;
	h = (struct olog_hdr *)k->map[OKEEP_REFUSED];
	if (okeep_seen(h, okeep_msg(r), r->len, !a, res)) return;
	need = olog_align4(OLOG_REC_HDR + r->len) + (a ? olog_align4(OLOG_REC_HDR + (alen > OLOG_MSG_MAX ? OLOG_MSG_MAX : alen)) : 0u);
	if (h->tpos || h->wpos > h->data_size || need > h->data_size - h->wpos) {          /* the pair, or nothing */
		__atomic_store_n(&h->not_kept, h->not_kept + 1u, __ATOMIC_RELAXED);
		return;
	}
	(void)olog_put(h, OMIO_DIR_DOWN, (r->flags & ~OLOG_F_NOANSWER) | (a ? 0u : OLOG_F_NOANSWER), r->origin, r->sec, r->ms,
		       okeep_msg(r), r->len, NULL, 0);
	if (a)
		(void)olog_put(h, OMIO_DIR_UP, aflags, aorigin, asec, ams, a, alen, NULL, 0);
}

static inline void okeep_unanswered(struct okeep *k, const void *main, struct okeep_pend *e)
{
	if (e->seq) okeep_refused(k, main, e, NULL, 0, 0, 0, 0, 0);
	e->seq = 0;
}

/* --------------------------------------------------------------------------------------------------- the entries */
/* after the kept logs were mapped (map[] from the files omcid found): which pin is still open, and its newest OLT message */
static inline void okeep_attach(struct okeep *k)
{
	const struct olog_hdr *f = (const struct olog_hdr *)k->map[OKEEP_FIRST], *l = (const struct olog_hdr *)k->map[OKEEP_LATEST];
	u32 fo = f && f->state == OLOG_END_OPEN, lo = l && l->state == OLOG_END_OPEN, p, sz;
	if (fo && lo) { k->open = OKEEP_FIRST + 1u; okeep_end(k, OLOG_END_GAP); }   /* (one writer opens one at a time: never) */
	k->open = lo ? OKEEP_LATEST + 1u : fo ? OKEEP_FIRST + 1u : 0u;
	if (k->open) {
		const void *P = k->map[k->open - 1u];
		const struct olog_hdr *h = (const struct olog_hdr *)P;
		k->last_down_s = h->opened_s;
		for (p = 0; p < h->wpos; p += sz) {
			const struct olog_rec *r = okeep_rec_at(P, p, &sz);
			if (!sz) break;
			if (r && r->dir == OMIO_DIR_DOWN) k->last_down_s = r->sec;
		}
	}
}

/* every record omcid wrote to omci.log (main: its map; seq: the record's number, 0 = not written), as written. */
static inline void okeep_record(struct okeep *k, const void *main, u32 seq, u32 dir, u32 flags, u32 origin, u32 sec, u32 ms,
				const u8 *m, u32 len)
{
	const struct olog_hdr *mh = (const struct olog_hdr *)main;
	u32 i;
	if (!k || !main || !seq || !m)
		return;
	/* the pins */
	if (k->open) {
		const struct olog_hdr *h = (const struct olog_hdr *)k->map[k->open - 1u];
		if ((u32)(sec - k->last_down_s) >= OLOG_KEEP_QUIET_S) okeep_end(k, OLOG_END_QUIET);
		else if ((u32)(sec - h->opened_s) >= OLOG_KEEP_CAP_S) okeep_end(k, OLOG_END_CAP);
		else if (h->head && seq != h->head + 1u) okeep_end(k, OLOG_END_GAP);
	}
	if (dir == OMIO_DIR_DOWN && okeep_is_reset(m, len)) {
		if (k->open && ((const struct olog_hdr *)k->map[k->open - 1u])->not_kept) okeep_end(k, OLOG_END_FULL);
		if (!k->open) {
			u32 which = k->map[OKEEP_FIRST] ? OKEEP_LATEST : OKEEP_FIRST;
			void *P = k->fresh(k->u, which, sec);              /* (NULL: the old file stays, nothing is kept) */
			if (P) {
				k->map[which] = P;
				((struct olog_hdr *)P)->opened_s = sec;
				k->open = which + 1u;
				k->last_down_s = sec;
				okeep_preroll(k, main, seq, sec);
			}
		}
	}
	if (k->open) {
		okeep_pin_put(k, seq, dir, flags, origin, sec, ms, m, len);
		if (k->open && dir == OMIO_DIR_DOWN) k->last_down_s = sec;
	}
	/* the refusals: a request remembered, an answer matched to it */
	if (dir == OMIO_DIR_DOWN && okeep_is_request(m, len)) {
		struct okeep_pend *e = NULL, *old = NULL;
		u16 tci = okeep_be16(m);
		u32 l = len > OLOG_MSG_MAX ? OLOG_MSG_MAX : len;
		if (seq != mh->head || mh->wpos - mh->tpos < olog_align4(OLOG_REC_HDR + l))
			return;                                          /* (not the recording's newest: never) */
		for (i = 0; i < OKEEP_PEND; i++) {
			struct okeep_pend *q = &k->pend[i];
			if (q->seq && (q->tci == tci || k->ages + 1u - q->age >= OKEEP_PEND))   /* sent again / this is the OKEEP_PEND-th later one */
				okeep_unanswered(k, main, q);
			if (!q->seq) { if (!e) e = q; }
			else if (!old || q->age < old->age) old = q;
		}
		if (!e) { okeep_unanswered(k, main, old); e = old; }
		e->seq = seq;
		e->pos = mh->wpos - olog_align4(OLOG_REC_HDR + l);
		e->age = ++k->ages;
		e->tci = tci;
	} else if (dir == OMIO_DIR_UP && !(flags & OLOG_F_INTERNAL) && okeep_omci(m, len) && (m[2] & OMIO_MT_AK)) {
		struct okeep_pend *e = NULL;
		u16 tci = okeep_be16(m);
		s32 res;
		for (i = 0; i < OKEEP_PEND; i++)
			if (k->pend[i].seq && k->pend[i].tci == tci && (!e || k->pend[i].age > e->age)) e = &k->pend[i];
		if (!e) return;
		res = okeep_result(m, len);
		if (res > 0) okeep_refused(k, main, e, m, len, flags, origin, sec, ms);
		e->seq = 0;
	}
}

#endif
