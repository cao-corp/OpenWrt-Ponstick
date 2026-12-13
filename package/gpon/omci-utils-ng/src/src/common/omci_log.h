/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omci_log.h — OUR omcid's OMCI log: the recording, format 3 (TASKS #632 N2.6, DESIGN_N2_POLICY_STAGE.md §2.11 / §3.7).
 * PURE tier: no system call, so the host tests compile it as is. Every reader and the one writer share this file.
 *
 * WHAT IT IS. /var/run/omci-ng/omci.log (RAM: tmpfs) holds every OMCI message omcid exchanged with the OLT, in order, AS IT
 * WAS — credentials included (DECISIONS D38: nothing on the unit masks; the ONE place that strips is the export,
 * `omci_trace --mask`) — each with:
 *   · seq (1, 2, … for the life of the file: a new omcid continues the file it finds), the CLOCK_MONOTONIC time in s + ms,
 *     the direction, the OMIO_TRF_-valued flags (EXT, DROPPED, INTERNAL) and who made the message (origin);
 *   · the WHOLE message (up to OLOG_MSG_MAX bytes: an extended message is no longer cut at 48 bytes);
 *   · a before-image slot (`blen`): the message as omcid made it, before a rule rewrote it — written by no one since the
 *     policy stage went (TASKS #672); the readers skip it (W1353: omci_trace, the agent's events and mib.uc print none).
 * It replaces the version-2 ring (/var/run/omci-ng/trace: 1023 slots of 48 bytes, a 2-s clock, written by lib_hook's code and
 * created by omci_ngd). omci_trace reads both (a ring copied off an older image stays readable).
 *
 * THE FILE. A 64-byte header, then a BYTE RING of data_size bytes holding variable-length records. Native byte order (MIPS:
 * big-endian; a host test writes its own). ONE writer: omcid's main loop (src/omcid/omcid_sys_log.c), single-threaded —
 * nothing else writes the file, ever; omcid creates it (temp + rename) when it is missing or not a valid log, and a new omcid
 * keeps a valid one and continues it. ⚠ The omio.h rule holds: never truncate or rewrite the file in place (omcid maps it
 * shared: a page cut off under it is a SIGBUS at its next message); `rm` is safe (the next omcid start creates a new one).
 *
 * POSITIONS. wpos / tpos count bytes since the file was created, modulo 2^32 (the ring offset is pos % data_size; data_size
 * is far below 2^31, so every comparison is a difference). [tpos, wpos) holds the records still in the log, oldest first.
 * A record never wraps: when it does not fit before the end of the ring, the rest of the ring is skipped — by a PAD record
 * (seq 0, size = the rest) when at least OLOG_REC_HDR bytes remain, else implicitly (a reader at a ring offset with fewer than
 * OLOG_REC_HDR bytes left goes on at offset 0).
 *
 * THE PROTOCOL (one writer, any number of readers, no lock, no system call):
 *   writer: the bytes the new record (and its pad) will occupy are first RELEASED — tpos (and tseq) move past every old record
 *           they reach, then a release fence — and only then written; then a release fence, wpos past the record, head = the
 *           new seq (release: last).
 *   reader: head, tseq, tpos, wpos (acquire); copy [tpos, wpos) out; an acquire fence; tpos again. Everything below the second
 *           tpos may have been overwritten during the copy and is discarded; what is at or above it was not touched (the
 *           writer moves tpos before it writes) — so the copy from the second tpos on is a consistent snapshot. The walk then
 *           validates every record header (sizes, consecutive seqs) and stops at the first that does not hold.
 * Residuals: a writer that dies between moving tpos and publishing wpos leaves a gap of released bytes (no record lost that
 * was published; the next omcid writes from wpos); head and the clock wrap after 2^32 records / 136 years.
 *
 * SIZE (DESIGN_N2 §3.7, decided in W826 with the tester corpus and TASKS #636's /tmp budget): OLOG_FILE_BYTES = 128 KiB —
 * ~1,900 baseline messages (a baseline record is 64-68 bytes: 20 + 44 up / 48 down), i.e. the largest session in the tester
 * corpus (1,041 messages from the MIB reset to quiet) and ~800 more (the steady 67-99 an hour of a PM-polling OLT: ~9 h), for
 * 64 KiB more of /tmp than the version-2 ring it replaces. The size is in the header: a reader takes any size. */
#ifndef OMCI_LOG_H
#define OMCI_LOG_H

#include "base/base.h"
#include <string.h>

#define OLOG_PATH        "/var/run/omci-ng/omci.log"
#define OLOG_MAGIC       0x4F4D4C47u      /* 'OMLG' */
#define OLOG_VERSION     3u               /* the recording's format 3 (2 = the lib_hook ring, omio.h OMIO_TRACE_VERSION) */
#define OLOG_FILE_BYTES  131072u
#define OLOG_HDR_BYTES   64u
#define OLOG_REC_HDR     20u
#define OLOG_MSG_MAX     2040u            /* the longest message kept whole (an OMCI message: <= 1980 + its header) */
#define OLOG_REC_MAX     ((OLOG_REC_HDR + 2u * OLOG_MSG_MAX + 3u) & ~3u)
#define OLOG_DATA_MIN    (4u * OLOG_REC_MAX)   /* a log whose ring is smaller is not valid (a reader refuses it) */

/* the record flags: the version-2 ring's OMIO_TRF_* values (trace_dec.c asserts them equal) — TRUNC only when a message was
 * longer than OLOG_MSG_MAX (never an OMCI message) */
#define OLOG_F_TRUNC     0x01u
#define OLOG_F_EXT       0x04u
#define OLOG_F_DROPPED   0x10u            /* upstream, always with INTERNAL: not sent — held by omcid */
#define OLOG_F_INTERNAL  0x20u            /* upstream, with DROPPED: the answer to a frame the OLT did not send (an `rmr`
                                           * injection) */
#define OLOG_F_NOANSWER  0x40u            /* downstream, the refused log only: an OLT request that asked for an
                                           * answer (AR) and got none from omcid — not recognised (a bad frame, an action
                                           * outside the request set) or dropped */ /*@ TASKS #737 */
/* origin: who made the message (omcid.h OMCID_ORIGIN_* + 1; 0 = not known). Downstream: the OLT, always. */
#define OLOG_O_UNKNOWN   0u
#define OLOG_O_N         6u
static inline const char *olog_origin_name(u32 o)
{
	static const char *const n[OLOG_O_N] = { NULL, "onu", "template", "olt", "pipe", "policy" };
	return o < OLOG_O_N ? n[o] : NULL;
}

struct olog_hdr {
	u32 magic;        /* OLOG_MAGIC */
	u32 version;      /* OLOG_VERSION */
	u32 bytes;        /* the file's size */
	u32 data_off;     /* OLOG_HDR_BYTES */
	u32 data_size;    /* bytes - data_off, a multiple of 4, >= OLOG_DATA_MIN */
	u32 head;         /* records written since the file was created = the newest record's seq */
	u32 wpos;         /* position one past the newest record */
	u32 tpos;         /* position of the oldest record still whole */
	u32 tseq;         /* the seq of the record at tpos (head + 1 when the log is empty) */
	u32 created_s;    /* CLOCK_MONOTONIC s when the file was created */
	u32 enabled;      /* 1 = record (gpon.onu.omci_record, default 1); 0 = nothing is written; omcid's own word */
	u32 starts;       /* omcid processes that have written to this file (1 = the one that created it) */
	/*@ TASKS #737 (W1157): a KEPT log's four words (src/common/omci_keep.h); 0 in the recording itself (the ring), and in every
	 * log written before #737 (these were reserved, always 0) */
	u32 kind;         /* OLOG_KIND_*: 0 the recording (a ring); else a kept log, which never wraps (it fills, then keeps no more) */
	u32 state;        /* a provisioning pin: 0 still open, else OLOG_END_* (why it ended); the refused log: 0 */
	u32 opened_s;     /* a pin: the CLOCK_MONOTONIC s of the OLT's MIB reset that opened it; the refused log: 0 */
	u32 not_kept;     /* records (a pin) / requests (the refused log) that did not fit: the log was full */
};
#define OLOG_KIND_RING     0u
#define OLOG_KIND_FIRST    1u     /* the first provisioning since the boot (omci_first.log) — never replaced */
#define OLOG_KIND_LATEST   2u     /* the latest re-provisioning (omci_latest.log) — replaced by the next one */
#define OLOG_KIND_REFUSED  3u     /* every distinct OLT request omcid refused or did not answer, with its answer (omci_refused.log) */
#define OLOG_KIND_N        4u
#define OLOG_END_OPEN      0u
#define OLOG_END_QUIET     1u     /* OLOG_KEEP_QUIET_S with no OLT message */
#define OLOG_END_CAP       2u     /* OLOG_KEEP_CAP_S after the MIB reset that opened it, the OLT still talking */
#define OLOG_END_FULL      3u     /* full, and the OLT's next MIB reset began the next pin */
#define OLOG_END_GAP       4u     /* the recording's numbering jumped (omci.log made anew): what follows is not this burst's */
#define OLOG_END_N         5u
static inline const char *olog_kind_name(u32 k)
{
	static const char *const n[OLOG_KIND_N] = { "recording", "first", "latest", "refused" };
	return k < OLOG_KIND_N ? n[k] : NULL;
}
static inline const char *olog_end_name(u32 e)
{
	static const char *const n[OLOG_END_N] = { NULL, "quiet", "cap", "full", "gap" };
	return e < OLOG_END_N ? n[e] : NULL;
}
struct olog_rec {
	u32 seq;          /* 1, 2, …; 0 = a PAD record (the rest of the ring is skipped) */
	u32 sec;          /* CLOCK_MONOTONIC */
	u16 ms;           /* 0..999 */
	u16 size;         /* this record's bytes: OLOG_REC_HDR + len + blen, rounded up to 4 (a pad: the rest of the ring) */
	u16 len;          /* the message's bytes (it follows this header) */
	u16 blen;         /* the before-image's bytes (after the message), else 0 — omcid writes 0 (see the header) */
	u8 dir;           /* 0 OLT -> ONU (the event FIFO), 1 ONU -> OLT (a send, or a message omcid held) */
	u8 flags;         /* OLOG_F_* */
	u8 origin;        /* OLOG_O_* */
	u8 reserved;
};
_Static_assert(sizeof(struct olog_hdr) == OLOG_HDR_BYTES, "olog_hdr size");
_Static_assert(sizeof(struct olog_rec) == OLOG_REC_HDR, "olog_rec size");
_Static_assert(OLOG_FILE_BYTES - OLOG_HDR_BYTES >= OLOG_DATA_MIN, "the default log holds its minimum");
_Static_assert(OLOG_HDR_BYTES % 8u == 0u && OLOG_REC_HDR % 4u == 0u, "a record's header is word-aligned in an aligned map");

static inline u32 olog_align4(u32 n) { return (n + 3u) & ~3u; }

/* ------------------------------------------------------------------------------------------------------------- writer */
/* a new, empty log in map (bytes = the mapping's / file's size, a multiple of 4) */
static inline void olog_init(void *map, u32 bytes, u32 created_s, u32 enabled)
{
	struct olog_hdr *h = (struct olog_hdr *)map;
	memset(map, 0, bytes);
	h->magic = OLOG_MAGIC;
	h->version = OLOG_VERSION;
	h->bytes = bytes;
	h->data_off = OLOG_HDR_BYTES;
	h->data_size = (bytes - OLOG_HDR_BYTES) & ~3u;
	h->tseq = 1u;
	h->created_s = created_s;
	h->enabled = enabled ? 1u : 0u;
}

/* 0 = map (size bytes) holds a valid format-3 log; -1 too small, -2 not a log (magic), -3 another version, -4 a layout
 * that does not hold (sizes, positions) */
static inline int olog_check(const void *map, u64 size)
{
	const struct olog_hdr *h = (const struct olog_hdr *)map;
	u32 w, t;
	if (!map || size < OLOG_HDR_BYTES) return -1;
	if (h->magic != OLOG_MAGIC) return -2;
	if (h->version != OLOG_VERSION) return -3;
	if (h->bytes > size || h->data_off != OLOG_HDR_BYTES || h->data_size < OLOG_DATA_MIN || (h->data_size & 3u) ||
	    h->data_size > h->bytes - h->data_off)
		return -4;
	w = __atomic_load_n(&h->wpos, __ATOMIC_ACQUIRE);
	t = __atomic_load_n(&h->tpos, __ATOMIC_ACQUIRE);
	if ((u32)(w - t) > h->data_size) return -4;
	return 0;
}

/* the bytes of the record (or the skip) that starts at position p of the ring data (the writer's walk over the oldest
 * records it releases; the writer's own bytes, so they hold). The WRITER's map is aligned (a page from mmap, or a test's
 * aligned buffer) and every record starts on 4: its header is read and written in place, word by word */
static inline u32 olog_size_at(const u8 *data, u32 D, u32 p, u32 *seq)
{
	u32 o = p % D, sz;
	const struct olog_rec *r;
	if (D - o < OLOG_REC_HDR) { *seq = 0; return D - o; }          /* the implicit skip at the end of the ring */
	r = (const struct olog_rec *)(const void *)(data + o);
	*seq = r->seq;
	sz = r->size;
	if (sz < OLOG_REC_HDR || (sz & 3u) || sz > D - o) return D - o;   /* (never: the writer wrote it) */
	return sz;
}

/* a new, empty log in a map whose bytes are ALL ZERO already (a file just sized by ftruncate): only the header is
 * written, so a kept log costs the memory of what it holds (tmpfs gives a page only when it is written), never its size */ /*@ TASKS #737 */
static inline void olog_init_fresh(void *map, u32 bytes, u32 created_s, u32 kind)
{
	struct olog_hdr *h = (struct olog_hdr *)map;
	memset(map, 0, OLOG_HDR_BYTES);
	h->magic = OLOG_MAGIC;
	h->version = OLOG_VERSION;
	h->bytes = bytes;
	h->data_off = OLOG_HDR_BYTES;
	h->data_size = (bytes - OLOG_HDR_BYTES) & ~3u;
	h->tseq = 1u;
	h->created_s = created_s;
	h->enabled = 1u;
	h->kind = kind;
}

/* 1 when a message of len bytes fits in a KEPT log without releasing anything (it never wraps: [0, wpos) is every
 * record it holds, oldest first, and a record that does not fit is not written) */ /*@ TASKS #737 */
static inline u32 olog_room(const void *map, u32 len)
{
	const struct olog_hdr *h = (const struct olog_hdr *)map;
	u32 need = olog_align4(OLOG_REC_HDR + (len > OLOG_MSG_MAX ? OLOG_MSG_MAX : len));
	return h->tpos == 0u && h->wpos <= h->data_size && need <= h->data_size - h->wpos;
}

/* one message into the log as record number seq (seq != 0; the recording passes head + 1 — olog_put). A kept pin passes the
 * RECORDING's number, so its records read as the same #seq as in omci.log; the first record of an empty log sets tseq (the
 * readers then see [seq, head] held, nothing skipped). Otherwise as olog_put. */
static inline u32 olog_put_seq(void *map, u32 seq, u32 dir, u32 flags, u32 origin, u32 sec, u32 ms, const u8 *m, u32 len,
			       const u8 *b, u32 blen);
/* one message into the log: dir, flags (OLOG_F_*), origin (OLOG_O_*), the time, the message m[0..len) and a before-image
 * b[0..blen) (NULL / 0: omcid's only call; the readers' tests write one). Returns the record's seq, or 0 when nothing was
 * written (recording off, not a valid log). ONE writer (see the header). */
static inline u32 olog_put(void *map, u32 dir, u32 flags, u32 origin, u32 sec, u32 ms, const u8 *m, u32 len, const u8 *b,
			   u32 blen)
{
	u32 seq = ((const struct olog_hdr *)map)->head + 1u;
	if (!seq) seq = 1u;                                               /* (2^32 records: 0 means a pad) */
	return olog_put_seq(map, seq, dir, flags, origin, sec, ms, m, len, b, blen);
}
static inline u32 olog_put_seq(void *map, u32 seq, u32 dir, u32 flags, u32 origin, u32 sec, u32 ms, const u8 *m, u32 len,
			       const u8 *b, u32 blen)
{
	struct olog_hdr *h = (struct olog_hdr *)map;
	u8 *data = (u8 *)map + OLOG_HDR_BYTES;
	u32 D = h->data_size, w = h->wpos, t = h->tpos, ts = h->tseq, need, pad, off, s, sq;
	struct olog_rec *r;
	if (!__atomic_load_n(&h->enabled, __ATOMIC_RELAXED) || !m || !seq)
		return 0;
	if (w == t && !h->head)                                           /* the log's first record: the oldest is this one */
		__atomic_store_n(&h->tseq, ts = seq, __ATOMIC_RELAXED);
	if (len > OLOG_MSG_MAX) { len = OLOG_MSG_MAX; flags |= OLOG_F_TRUNC; }
	if (!b) blen = 0;
	if (blen > OLOG_MSG_MAX) blen = OLOG_MSG_MAX;
	need = olog_align4(OLOG_REC_HDR + len + blen);
	off = w % D;
	pad = D - off < need ? D - off : 0u;
	/* release the oldest records the new bytes (the pad and the record) reach */
	while ((u32)(w + pad + need - t) > D) {
		s = olog_size_at(data, D, t, &sq);
		t += s;
		if (sq) ts = sq + 1u;
	}
	if (t != h->tpos) {                                               /* (all released: ts = the seq written next) */
		__atomic_store_n(&h->tseq, ts, __ATOMIC_RELAXED);
		__atomic_store_n(&h->tpos, t, __ATOMIC_RELAXED);
		__atomic_thread_fence(__ATOMIC_RELEASE);
	}
	if (pad) {
		if (pad >= OLOG_REC_HDR) {
			r = (struct olog_rec *)(void *)(data + off);
			r->seq = 0;
			r->size = (u16)(pad > 0xfffcu ? 0xfffcu : pad);      /* (pad < OLOG_REC_MAX: it fits) */
		}
		w += pad;
		off = 0;
	}
	r = (struct olog_rec *)(void *)(data + off);
	r->seq = seq;
	r->sec = sec;
	r->ms = (u16)(ms < 1000u ? ms : 999u);
	r->size = (u16)need;
	r->len = (u16)len;
	r->blen = (u16)blen;
	r->dir = (u8)(dir & 1u);
	r->flags = (u8)flags;
	r->origin = (u8)(origin < OLOG_O_N ? origin : 0u);
	r->reserved = 0;
	memcpy(data + off + OLOG_REC_HDR, m, len);
	if (blen) memcpy(data + off + OLOG_REC_HDR + len, b, blen);
	for (s = OLOG_REC_HDR + len + blen; s < need; s++) data[off + s] = 0;
	__atomic_thread_fence(__ATOMIC_RELEASE);
	__atomic_store_n(&h->wpos, w + need, __ATOMIC_RELAXED);
	__atomic_store_n(&h->head, seq, __ATOMIC_RELEASE);               /* last: a reader that sees it sees the record */
	return seq;
}

/* ------------------------------------------------------------------------------------------------------------- reader */
/* TEST ONLY: trace_test.c defines it to play the writer between the copy and the second tpos read */
#ifndef OLOG_AFTER_COPY
#define OLOG_AFTER_COPY() ((void)0)
#endif

/* a snapshot: the records [pos0, pos0 + len) copied into buf (linear: buf[i] is ring position pos0 + i) */
struct olog_view {
	const u8 *buf;
	u32 len, pos0, D;
	u32 head;         /* records written (as read at the start) */
	u32 tseq;         /* the oldest record's seq at the start of the copy */
	u32 created_s, enabled, starts, bytes;
	u32 lost;         /* records released by the writer while the copy ran (then not in the view) */
};
/* one record of a view */
struct olog_entry {
	u32 seq, sec, ms, len, blen, dir, flags, origin;
	const u8 *msg, *before;
};

/* copy a consistent snapshot of the log at map (size bytes) into buf (cap >= the log's data_size). 0 or olog_check's code. */
static inline int olog_snapshot(const void *map, u64 size, u8 *buf, u32 cap, struct olog_view *v)
{
	const struct olog_hdr *h = (const struct olog_hdr *)map;
	const u8 *data = (const u8 *)map + OLOG_HDR_BYTES;
	u32 D, s1, t1, t2, w, n, o, k;
	int r = olog_check(map, size);
	memset(v, 0, sizeof *v);
	if (r) return r;
	D = h->data_size;
	if (cap < D) return -4;
	v->head = __atomic_load_n(&h->head, __ATOMIC_ACQUIRE);           /* first: wpos then covers record `head` */
	s1 = __atomic_load_n(&h->tseq, __ATOMIC_ACQUIRE);
	t1 = __atomic_load_n(&h->tpos, __ATOMIC_ACQUIRE);
	w = __atomic_load_n(&h->wpos, __ATOMIC_ACQUIRE);
	if ((u32)(w - t1) > D) return -4;
	n = w - t1;
	o = t1 % D;
	k = D - o < n ? D - o : n;
	memcpy(buf, data + o, k);
	if (n > k) memcpy(buf + k, data, n - k);
	OLOG_AFTER_COPY();
	__atomic_thread_fence(__ATOMIC_ACQUIRE);
	t2 = __atomic_load_n(&h->tpos, __ATOMIC_ACQUIRE);
	if ((u32)(t2 - t1) > n) t2 = w;                                       /* lapped during the copy: nothing holds */
	v->buf = buf + (t2 - t1);
	v->len = w - t2;
	v->pos0 = t2;
	v->D = D;
	v->tseq = s1;
	v->created_s = h->created_s;
	v->enabled = __atomic_load_n(&h->enabled, __ATOMIC_RELAXED);
	v->starts = h->starts;
	v->bytes = h->bytes;
	return 0;
}

/* the next record of v at *cur (a byte offset into v->buf; start at 0): 1 = *e filled, 0 = the end, -1 = a header that does
 * not hold (the walk stops there). Pads and the implicit end skip are passed over. */
static inline int olog_next(const struct olog_view *v, u32 *cur, struct olog_entry *e)
{
	struct olog_rec r;
	for (;;) {
		u32 c = *cur, o, rest;
		if (c >= v->len) return 0;
		o = (v->pos0 + c) % v->D;
		rest = v->len - c;
		if (v->D - o < OLOG_REC_HDR) {                                    /* the implicit skip */
			*cur = c + (v->D - o);
			continue;
		}
		if (rest < OLOG_REC_HDR) return -1;
		memcpy(&r, v->buf + c, sizeof r);
		if (r.size < OLOG_REC_HDR || (r.size & 3u) || r.size > rest || r.size > v->D - o) return -1;
		if (!r.seq) {                                                     /* a pad: the rest of the ring */
			*cur = c + r.size;
			continue;
		}
		if (olog_align4(OLOG_REC_HDR + (u32)r.len + r.blen) != r.size || r.len > OLOG_MSG_MAX || r.blen > OLOG_MSG_MAX)
			return -1;
		e->seq = r.seq;
		e->sec = r.sec;
		e->ms = r.ms;
		e->len = r.len;
		e->blen = r.blen;
		e->dir = r.dir;
		e->flags = r.flags;
		e->origin = r.origin;
		e->msg = v->buf + c + OLOG_REC_HDR;
		e->before = r.blen ? e->msg + r.len : NULL;
		*cur = c + r.size;
		return 1;
	}
}

#endif
