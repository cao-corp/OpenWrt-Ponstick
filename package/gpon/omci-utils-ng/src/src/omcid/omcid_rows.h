/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_rows.h — GROWABLE storage for the tables an OLT sizes (PURE tier, host + mips) — TASKS #648 (2), W871
 * (port_scoping/a4_specs/W871_mop_rows.md).
 *
 * WHY: stock2's omcid mallocs one node per table row (ME 309 acl_tbl_entry_set @0x41d3a0: IFXOS_MemAlloc(20) per row key
 * @0x41d6ba + IFXOS_MemAlloc(24) per row part @0x41d5ca / @0x41d696 / @0x41d6aa; ME 65531 @0x41e3de: 128 B per row key) and
 * mallocs a table copy of rows x 24 B for a Get (@0x41d1b4) — with NO count limit anywhere (DATA, W871 §1). Ours held a static
 * pool of 64 nodes per ACL table (OMCID_MOP_NODE_MAX, an arbitrary choice: sudo's CIG / Nokia OLT sent 446 DACL rows, 382 were
 * refused — TASKS #648 (2)) and a 4,096-byte copy per table Get. This store replaces both bounds with what the unit can hold.
 *
 * HOW: one anonymous private mapping per table (no heap: the tools' convention — lib/arena/arena.h); a table that needs more
 * gets a mapping of max(need, 2 x the old size) rounded up to a page, the rows copied over, the old one unmapped. Untouched
 * pages of a mapping are never resident. A table cleared or deleted gives its mapping back at once (stock2 frees its nodes).
 *
 * THE MEMORY RULE (src/common/omng_mem.h, the unit's one budget): a growth of G bytes is ADMITTED only while MemAvailable >=
 * OMNG_MEM_FLOOR_KB + G (the floor under which the image's elastic writers give memory back — the unit is where every failing
 * burst round was). Refused = -4, stock2's answer to a failed malloc (OMCI_ERROR_MEMORY; a Set then answers 3, as the 65th row
 * did before). MemAvailable is read through the hook the daemon installs (omcid_main.c: omcid_sys_swdl.c's /proc/meminfo
 * reader); no hook, or an unreadable value, ADMITS (stock2's malloc does not ask either; the growth itself is bounded by the
 * table's row-key space, below). Each refusal writes one syslog line per table until a growth of that table succeeds again.
 *
 * WHAT BOUNDS A TABLE NOW (INFERENCE from the row formats; omcid_me_mcast.c dedupes by key, so a new node needs a new key):
 * ME 309 non-extended 14-bit row keys = 16,384 nodes; extended (OMCC 0x300) 10-bit keys = 1,024; ME 65531 9-bit keys = 512.
 */
#ifndef OMCID_ROWS_H
#define OMCID_ROWS_H
#include "base/base.h"

#define OMCID_ROWS_ERR_MEM (-4)   /* OMCI_ERROR_MEMORY: stock2's "Memory allocation error" code */

struct omcid_rows {
	void *p;        /* the mapping, NULL = none */
	u32 bytes;      /* its size (a whole number of pages), 0 = none */
	bool warned;    /* a refusal of this table was logged; cleared by its next successful growth */
};

/* r->bytes >= need afterwards (the contents kept, r->p possibly moved) -> 0; refused by the memory rule or by mmap -> -4,
 * r unchanged. what = the table's name for the refusal's log line ("ME 309 0x0101 DACL"). */
int  omcid_rows_fit(struct omcid_rows *r, u32 need, const char *what);
void omcid_rows_free(struct omcid_rows *r);   /* the mapping given back; r empty (NULL-safe, idempotent) */

/* the MemAvailable reader (kB, < 0 = unknown); NULL = none (every growth admitted) */
void omcid_rows_mem_set(long (*mem_kb)(void *user), void *user);

/* the store's totals (the tests; the state audit): bytes mapped now, growths refused since the start */
u64  omcid_rows_mapped(void);
u32  omcid_rows_refused(void);

#endif
