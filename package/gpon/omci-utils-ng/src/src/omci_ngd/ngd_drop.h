/* SPDX-License-Identifier: GPL-2.0-only */
/*@ ngd_drop.h — THE DROP RECORDER of omci_ngd: one frozen record per exit from O5 (and per drop of the host link), kept apart
 * from every ring (TASKS #701, W1097, 2026-11-04).
 *
 * WHY. Two investigations of the live unit's 2026-11-03 drops (W1093 over ssh, W1094 through the agent API) found the evidence
 * gone within hours: the logger's 5-s ticks keep ~10 min, the PLOAM kept ring had already dropped the Deactivate_ONU-ID that
 * started the 13:28 event, omcid's OMCI log reaches ~4.5 h back, upstream PLOAMs were in no ring the API serves, and no answer
 * carried a wall-clock time. Both proposed this record independently.
 *
 * WHAT. A record OPENS at the trigger T — a timeline entry leaving O5 (previous 5, state not 5), or a host-link change from up to
 * down (ONU_EVENT_LINK_STATE_CHANGE new == 0: the driver's own up test is `new != 0`, W222 §2 DATA) — with a copy of everything
 * the rings still hold from T - NGD_DROP_BEFORE_MS on, and from then on every new ring entry is copied the moment the daemon
 * sees it (the scan after each drain), until T + NGD_DROP_AFTER_MS. A further trigger inside the window extends it (at most to
 * T + NGD_DROP_MAX_MS) — so the 13:28 event's two exits 11 s apart are ONE record. Then it CLOSES and never changes again.
 *   · the O-state timeline; PLOAM messages BOTH ways (downstream and the ONU's own upstream ones), each with its count and last
 *     time, its decode (`info`: for an Assign_ONU-ID / Serial_Number_Mask / Disable_Serial_Number also target=self|other, i.e.
 *     whether the serial was this ONU's — another module named by its pseudonym, neighbour=A …, TASKS #786) and its MAKER
 *     CODE (the serial's 4-letter vendor id, ours or a neighbour's: diagnostic, D40) — never a serial, an ident, another
 *     module's ONU-ID, or a credential byte: a Password / Encryption_Key entry keeps its name and `secret: true`, nothing of
 *     its content;
 *   · alarms (ONU and optic), link / LAN events, optic FSM states;
 *   · the OMCI messages of the window from omcid's log (omci.log): one entry per message — time, direction, TCI, action, AR/AK,
 *     class, instance, result (an answer), attribute mask (a Get / Set) and who made it — the CONTENTS are not frozen (they can
 *     carry credentials and personal values; omcid's log and the logger's omci_trace.log keep them); a stream of "next"
 *     messages (MIB upload next, Get all alarms next, Get next, Download section) is one entry with a count;
 *   · the 5-s samples (light, error counters, the host link's traffic: NGD_DROP_COLS) of a dedicated 5-s read that always runs
 *     (ngd_live_sys.c: its own previous values, so the live sampler's rates are not touched) and the minute samples of the same
 *     columns (the live sampler's SLOW samples).
 * Every entry is on the CLOCK_MONOTONIC ms axis (mono_ms, = uptime); the document adds the wall-clock time of each from the
 * offset (CLOCK_REALTIME - CLOCK_MONOTONIC) when the document is written — so a record frozen before the clock was set reads
 * right once it is — and each record keeps the offset it saw at its last update (`wall_off_ms`), so a reader sees a clock that
 * moved since.
 *
 * BOUNDS. NGD_DROP_N records, the oldest replaced; every list in a record has a fixed cap and counts what did not fit (`lost`).
 * The store is ONE fixed-size block (struct ngd_drop_store, POD): omci_ngd maps it from /var/run/omci-ng/drops.bin (MAP_SHARED:
 * one copy, and a daemon restart keeps the records — a record open across a restart says `restarted`). Nothing in it grows, so
 * no traffic can evict a record: only a newer record replaces the oldest one. The document (drops.json) is rendered only when a
 * record changed, and not while MemAvailable is under OMNG_MEM_FLOOR_KB (the record stays in the store; published once memory is
 * back) — omng_mem.h's floor rule for a writer of /tmp.
 *
 * PURE tier (no syscalls): the host tests compile it. The reads (the 5-s sampler, omci.log's mapping, the clocks) are the
 * daemon's (omci_ngd.c, ngd_live_sys.c). Schema: STATUS_SCHEMA.md §40 (tool `drops`).
 */
#ifndef NGD_DROP_H
#define NGD_DROP_H

#include "base/base.h"
#include "str/str.h"
#include "ngd_ev.h"

#define NGD_DROP_TOOL "drops"
#define NGD_DROP_PATH "/var/run/omci-ng/drops.json"
#define NGD_DROP_BIN "/var/run/omci-ng/drops.bin"

#define NGD_DROP_N 4u                  /* records kept (the oldest replaced) */
#ifdef NGD_SANDBOX
/* tests only (events_sbx.py ev_drops): the same rules on a scale the sandbox can wait for */
#define NGD_DROP_BEFORE_MS 6000u
#define NGD_DROP_AFTER_MS 4000u
#define NGD_DROP_MAX_MS 20000u
#define NGD_DROP_S5_MS 500u
#else
#define NGD_DROP_BEFORE_MS 60000u      /* the window opens this long before the trigger */
#define NGD_DROP_AFTER_MS 120000u      /* and closes this long after the trigger (or the last trigger inside it) */
#define NGD_DROP_MAX_MS 600000u        /* ... but never later than this after the first trigger */
#define NGD_DROP_S5_MS 5000u           /* the 5-s read's period */
#endif
/* the lists of one record (entries; what does not fit is counted in lost.*) */
#define NGD_DROP_TL_N 24u
#define NGD_DROP_PL_N 96u              /*@ the 2026-11-03 13:28 event: ~75 PLOAM entries in 22 s (W1094: 48 held + 27 lost) */
#define NGD_DROP_AL_N 24u
#define NGD_DROP_LK_N 24u
#define NGD_DROP_OS_N 8u
#define NGD_DROP_OM_N 96u
#define NGD_DROP_S5_N 48u              /* 5-s samples: the plain window holds 36 */
#define NGD_DROP_SM_N 6u               /* minute samples: the plain window holds 3-4 */
#define NGD_DROP_PRE_N 16u             /* the 5-s samples kept before any trigger (80 s) */
#define NGD_DROP_PRE_M 2u              /* the minute samples kept before any trigger */
#define NGD_DROP_OMCI_PULL_MS 2000u    /* omci.log is read at most this often while a record is open (and at its close) */

/* the sampled columns (registry ids of ngd_live_rows, in this order; ngd_live_sys.c resolves them) */
#define NGD_DROP_COLS 16u
extern const char *const ngd_drop_cols[NGD_DROP_COLS];
#define NGD_DROP_COL_MEM 15u           /* mem.avail_kb: the floor rule reads it */

enum { NGD_DROP_EMPTY = 0, NGD_DROP_OPEN = 1, NGD_DROP_CLOSED = 2 };
enum { NGD_DROP_T_O5 = 1, NGD_DROP_T_LINK = 2 };

struct ngd_drop_tl { u64 t_ms; u32 state, prev; };
struct ngd_drop_pl {
	u64 t_ms, last_ms;
	u32 count;
	u32 seq;                           /* its push index in the event model (pl_n after the push): refreshed while in the ring */
	u8 dir, id, onu_id, has_onu, secret, has_maker, pad_[2];
	u8 maker[4];
	char info[NGD_EV_INFO];
};
struct ngd_drop_al { u64 t_ms; u32 code; u8 source, kind, set, pad_; };
struct ngd_drop_lk { u64 t_ms; u32 port, index, old, nw, speed, duplex; u8 kind, has, pad_[2]; };
struct ngd_drop_os { u64 t_ms; u32 state; };
struct ngd_drop_om {
	u64 t_ms, last_ms;
	u32 seq, count;                    /* omci.log's seq of the first message; messages in this entry */
	u16 tid, cls, inst, mask, len;
	u8 dir, mt, result, has_result, has_mask, origin, flags, pad_;
};
struct ngd_drop_smp { u64 t_ms; s32 v[NGD_DROP_COLS]; };

struct ngd_drop_rec {
	u32 id;                            /* 1, 2, … in the order the records opened (this boot); 0 = an empty slot */
	u8 state, trigger;                 /* NGD_DROP_OPEN / _CLOSED; NGD_DROP_T_* (the first trigger) */
	u8 restarted;                      /* the daemon restarted while it was open: entries of that gap are missing */
	u8 pad_;
	u32 from, to;                      /* the first trigger: O-states (5 -> to) or the link word (old -> new) */
	u32 port;                          /* a host-link trigger's port */
	u32 exits, link_drops;             /* the triggers inside this record */
	u64 t_ms;                          /* the first trigger */
	u64 last_trigger_ms;
	u64 start_ms, end_ms;              /* the window: t_ms - BEFORE .. the close (moved by every later trigger, capped) */
	u64 closed_ms;                     /* when it closed (0 while open) */
	s64 wall_off_ms;                   /* CLOCK_REALTIME - CLOCK_MONOTONIC (ms) at its last update */
	u32 omci_seq;                      /* the newest omci.log seq looked at */
	u32 omci_skipped;                  /* omci.log records of the window that were gone (released) or unreadable */
	u32 n_tl, n_pl, n_al, n_lk, n_os, n_om, n_s5, n_sm;
	u32 lost_tl, lost_pl, lost_al, lost_lk, lost_os, lost_om, lost_s5, lost_sm;
	struct ngd_drop_tl tl[NGD_DROP_TL_N];
	struct ngd_drop_pl pl[NGD_DROP_PL_N];
	struct ngd_drop_al al[NGD_DROP_AL_N];
	struct ngd_drop_lk lk[NGD_DROP_LK_N];
	struct ngd_drop_os os[NGD_DROP_OS_N];
	struct ngd_drop_om om[NGD_DROP_OM_N];
	struct ngd_drop_smp s5[NGD_DROP_S5_N];
	struct ngd_drop_smp sm[NGD_DROP_SM_N];
};

#define NGD_DROP_MAGIC 0x4F4D4452u     /* 'OMDR' */
#define NGD_DROP_VERSION 1u
/* the persistent block (drops.bin): a header, then the records */
struct ngd_drop_store {
	u32 magic, version, size, ncols;   /* size = sizeof(struct ngd_drop_store); ncols = NGD_DROP_COLS */
	u32 recorded;                      /* records opened since the store was made (this boot) */
	u32 open;                          /* the open record's slot + 1; 0 = none */
	u32 attached;                      /* daemon starts that attached this store (1 = the one that made it) */
	u32 pad_;
	u64 made_ms;
	struct ngd_drop_rec rec[NGD_DROP_N];
};

/* the daemon's view of the store: the store itself (a mapping, or memory a test owns) and what is not persisted */
struct ngd_drop {
	struct ngd_drop_store *s;
	/* how far the event model's rings were scanned (their push counts) */
	u32 tl_seen, pl_seen, al_seen, lk_seen, os_seen;
	/* the samples before any trigger */
	struct ngd_drop_smp pre5[NGD_DROP_PRE_N], prem[NGD_DROP_PRE_M];
	u32 pre5_n, prem_n;                /* pushed so far */
	u64 omci_next_ms;                  /* the next omci.log pull while a record is open */
	bool changed;                      /* a record changed since the last rendering */
	bool mem_low;                      /* the latest 5-s sample's MemAvailable is under the floor (publication waits) */
	u32 s5_reads;                      /* 5-s samples taken (this daemon) */
};

/* A fresh, empty store in s. */
void ngd_drop_format(struct ngd_drop_store *s, u64 now_ms);
/* Attach to s (a store a previous daemon of THIS boot left, or one ngd_drop_format just made): true when it is valid — magic,
 * version, size, ncols, every count within its cap and every time at or before now_ms (uptime only grows: a store of another
 * boot holds later times or is gone with tmpfs anyway). An open record is marked `restarted`. The scan cursors start at the
 * model's current counts (a model starts empty in a new daemon). false: nothing changed, format it. */
bool ngd_drop_attach(struct ngd_drop *d, struct ngd_drop_store *s, const struct ngd_ev *m, u64 now_ms);

/* After every drain of the event model: the new ring entries since the last scan — triggers open or extend a record, and every
 * new entry is copied into the open record; the open record's PLOAM copies still in the model's ring take their newest count
 * and last time (a run / chatter entry grows in place). wall_off = CLOCK_REALTIME - CLOCK_MONOTONIC in ms now. Returns true
 * when a record OPENED (the caller pulls omci.log for its window at once). */
bool ngd_drop_scan(struct ngd_drop *d, const struct ngd_ev *m, u64 now_ms, s64 wall_off);
/* The open record's close is due (now >= its end) — the caller pulls omci.log one last time, then ngd_drop_close. */
bool ngd_drop_close_due(const struct ngd_drop *d, u64 now_ms);
void ngd_drop_close(struct ngd_drop *d, u64 now_ms, s64 wall_off);
/* The next monotonic ms the daemon must wake for the recorder (the open record's end; ~0 = none). */
u64 ngd_drop_next(const struct ngd_drop *d);
/* the open record (NULL = none) */
struct ngd_drop_rec *ngd_drop_open_rec(struct ngd_drop *d);

/* A sample: kind 5 = the 5-s read, 60 = a minute (SLOW) sample; v in ngd_drop_cols order (NGD_LIVE_NULL = null). Kept in
 * the pre-trigger ring and, when a record is open and t_ms is inside its window, in the record. */
void ngd_drop_sample(struct ngd_drop *d, u32 kind, u64 t_ms, const s32 v[NGD_DROP_COLS]);

/* omci.log (src/common/omci_log.h, format 3) mapped read-only at map (size bytes): the open record takes every message of its
 * window it has not seen (seq > omci_seq). The walk follows the log's reader protocol without copying the log: each record's
 * header and first bytes are copied, then tpos is read again — a record the writer released meanwhile is discarded and counted
 * (omci_skipped). Returns the messages taken, or -1 when map is not a valid log (nothing changed). */
int ngd_drop_omci(struct ngd_drop *d, const void *map, u64 size);
/* one message into the open record (the walk's step; the tests feed it directly): dir 0 OLT -> ONU, 1 ONU -> OLT */
void ngd_drop_omci_msg(struct ngd_drop *d, u32 seq, u64 t_ms, u32 dir, u32 flags, u32 origin, const u8 *msg, u32 len);

/* The drops.json BODY (the envelope head and the "drops" section; omng_env_close / omng_publish add the tail). now_ms and
 * wall_off: the clocks at the rendering (wall times = mono + wall_off). */
void ngd_drop_json_body(strbuf *sb, const struct ngd_drop *d, const char *version, s32 pid, u64 now_ms, s64 wall_off);
/* the worst-case document fits this (ngd_drop_test t_size measures it) */
#define NGD_DROP_JSON_CAP (320u * 1024u)
/* "2026-11-03T13:28:47.212Z" for a wall-clock ms (UTC; a negative or absurd value renders "") — 25 bytes with the NUL */
void ngd_drop_iso(s64 wall_ms, char out[32]);

#endif
