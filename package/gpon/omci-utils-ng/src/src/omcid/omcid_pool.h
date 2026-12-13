/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_pool.h — a GROWABLE pool of fixed-size elements that NEVER MOVE (PURE tier, host + mips) — W874 (TASKS #648 (4) and
 * the omcid-wide census, port_scoping/a4_specs/W874_omcid_bounds.md).
 *
 * WHY: stock2's omcid mallocs one object per ME, per MIB-upload entry, per multicast / VLAN / PM / MCC object (DATA, W874 §2:
 * mib_me_create @0x40bf00 malloc 64 + data @0x40bf86, the PM context @0x40f928, the MCC's flw / grp / clt @0x42c1a6 /
 * @0x42c232 / @0x42c2da, every ME class's internal data …) with no count limit; ours kept a static pool of each, sized by
 * hand (512 MEs, 128 PM MEs, 64 MCC flows, 8 multicast instances per class …). Those pools hold POINTERS to their elements
 * across calls (the MIB's struct me, the MCC's linked lists), so the growth must never move an element: omcid_rows.h's one
 * mapping per table does not fit them.
 *
 * HOW: the static array the pool had (its BASE — every provisioning that fitted before still fits in the same memory, never
 * asks the memory floor, and cannot be refused at the start's template build) + CHUNKS of `per` elements, each its own
 * anonymous mapping (omcid_rows.h: admitted only while MemAvailable >= OMNG_MEM_FLOOR_KB + its size; refused = -4, stock2's
 * failed-malloc code), never moved once made. The chunk directory (an array of omcid_rows) does move when it grows — only this
 * file reads it. A grown chunk whose every element is unused is given back by omcid_pool_trim (trailing chunks only, so an
 * index never changes meaning) — the owner calls it where its elements are freed.
 *
 * ELEMENT CONTRACT: each element has a `bool` at used_off that is true while the element is held; a fresh chunk is all zero
 * (every element unused). The pool never sets or clears it — the owner does.
 */
#ifndef OMCID_POOL_H
#define OMCID_POOL_H
#include "omcid_rows.h"
#include "base/base.h"
#include <stddef.h>

struct omcid_pool {
	void *base;              /* the static first part (nbase elements), NULL = none */
	u32 nbase;
	u32 esize;               /* element size in bytes */
	u32 per;                 /* elements per grown chunk; 0 = 16 KiB worth (at least 4) */
	u32 used_off;            /* offset of the element's `bool used` */
	const char *what;        /* the name in the refusal's log line */
	struct omcid_rows dir;   /* the grown chunks: struct omcid_rows[nchunk] */
	u32 nchunk;
};

/* a pool over a file-static array ARR of TYPE whose held flag is USED */
#define OMCID_POOL_OVER(arr, type, used, name) \
	{ .base = (arr), .nbase = (u32)(sizeof (arr) / sizeof (arr)[0]), .esize = (u32)sizeof(type), .per = 0, \
	  .used_off = (u32)offsetof(type, used), .what = (name) }
/* a pool with no base (the owner keeps its own first part, e.g. inside a struct) */
#define OMCID_POOL_CHUNKS(type, used, name) \
	{ .base = NULL, .nbase = 0, .esize = (u32)sizeof(type), .per = 0, .used_off = (u32)offsetof(type, used), .what = (name) }

u32   omcid_pool_cap(const struct omcid_pool *p);                 /* elements addressable now: nbase + nchunk * per */
void *omcid_pool_at(const struct omcid_pool *p, u32 i);           /* element i, NULL when i >= cap */
int   omcid_pool_grow(struct omcid_pool *p);                      /* one more chunk (all unused): 0, or -4 (refused) */
/* the first unused element (the pool grown by one chunk when none is): NOT marked used — the caller does. *idx (may be NULL)
 * receives its index. NULL = refused (-4 territory: stock2's failed malloc). */
void *omcid_pool_take(struct omcid_pool *p, u32 *idx);
int   omcid_pool_index(const struct omcid_pool *p, const void *e);  /* the index of an element pointer, -1 = not one */
void  omcid_pool_trim(struct omcid_pool *p);                      /* trailing grown chunks with no used element given back */
void  omcid_pool_release(struct omcid_pool *p);                   /* every grown chunk given back (the base is untouched) */
u32   omcid_pool_chunks(const struct omcid_pool *p);              /* grown chunks held now (tests, the state audit) */

static inline bool omcid_pool_used(const struct omcid_pool *p, const void *e)
{
	return *(const bool *)(const void *)((const u8 *)e + p->used_off);
}

#endif
