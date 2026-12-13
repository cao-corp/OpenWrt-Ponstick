/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_table.h — the TABLE-ATTRIBUTE framework of our own omcid (TASKS #375; first user the VLAN group, ME 171; next the
 * multicast group, ME 281/309/310/65531): Get on a table attribute (its size + a latched copy), Get-Next (the copy in
 * chunks, baseline and extended), Set-table (29, extended only: each row through the class's own update), and the stock
 * Set core every class with a mask-aware update can wire in.
 *
 * Decoded from STOCK2's omcid (md5 5a40144b, MIPS16e, `port_scoping/scripts/mips16_dis.py`); the stock2 VA is cited at each
 * site in omcid_table.c. Tagging: DATA = read from the binary (VA given); INFERENCE = our design or a conclusion.
 *
 * HOW A CLASS USES IT (the interface for the multicast group):
 *   1. a `static const struct omci_tbl_class` with tbl_mask (its table attributes, the model's 'T' property), copy (stock
 *      me_class +0x610 tbl_copy), update (stock +0x60c me_update: gets the STAGED data and the attribute mask, BEFORE the
 *      commit), and ops (stock +0x614 tbl_ops — the MCC's iterator; NULL until the multicast group defines it);
 *   2. `.tbl = &that` in its me_class (the member appended to struct me_class in omcid.h);
 *   3. actions: [GET] = omci_tbl_get, [GET_NEXT] = omci_tbl_get_next, [SET] = omci_tbl_set, [SET_TABLE] = omci_tbl_set_table
 *      (stock2 wires the same four generic handlers into every table class: ME 171 record 0x45ce88 actions[9] 0x42a44d,
 *      [26] 0x42a6f1, [8] 0x42a155, [29] 0x42a381 — DATA).
 *   Add / delete-by-key / clear semantics are the CLASS's: a Set (8) or each Set-table (29) row reaches tbl->update with the
 *   row in the staged data at the table attribute's offset and the table bit in the mask — exactly what stock does
 *   (ME 171 me_update @0x416768 parses its own delete pattern; 4.5.0 likewise).
 */
#ifndef OMCID_TABLE_H
#define OMCID_TABLE_H
#include "omcid.h"
#include "base/base.h"

#define OMCID_TBL_COPY_NUM         5u     /*@ DATA (W878): stock2's ONE copy store, 5 entries of 28 B from ctx+1348, walked to
                                             `cmpi v0,5` by empty_get 0x409b94 (x 3) and find 0x409cdc; every table class shares
                                             it (all 18 stock2 classes with a table attribute: Get 0x42a44d) — ours too, the
                                             misc group's 49 / 50 / 158 / 301 / 303-305 included since W878 */
#define OMCID_TBL_COPY_MAX         4096u  /*@ INFERENCE: our static buffer per copy (stock mallocs data_size). A class that says
                                             what its copy needs (`need` below) gets a mapping of that size when it is larger
                                             (omcid_rows.h, under the memory floor — TASKS #648 (2), W871); another class's
                                             table that does not fit fails the Get as a failed copy does: result 9 */
#define OMCID_TBL_COPY_TIMEOUT_MS  60000u /*@ DATA: `li a2,60000` @0x4298e0 (Get) and @0x429a16 (Get-Next) */
#define OMCID_TBL_NEXT_BASELINE    29u    /*@ DATA: Get-Next value budget, baseline (`li a0,29` @0x42a748) */
#define OMCID_TBL_NEXT_EXTENDED    1963u  /*@ DATA: Get-Next value budget, extended (`li a0,1963` @0x42a7ae) */
#define OMCID_TBL_SET_TABLE_MAX    1966u  /* DATA: 0x409d50 caps the Set-table payload at min(len - 2, 1966) */

struct omci_tbl_class {
	u16 tbl_mask;   /* the class's table attributes (bit 0x8000 >> (n-1)) */
	/*@ snapshot table attribute `attr` of `me` into buf (cap bytes), *size = bytes; OMCI_MR_OK or a failure (the Get then
	 * answers ATTR_FAILED for that attribute — stock Get @0x4298a4) */
	enum omci_result (*copy)(struct omci_ctx *ctx, struct mib *mib, struct me *me, u8 attr, u8 *buf, u32 cap,
				 u32 *size);
	/*@ the class's me_update: new_data = the staged attributes (me->data is still the OLD data), mask = the attributes set.
	 * 0 = success; any other value = failure (the Set answers PARAM_ERR with the whole mask, MIB unchanged — stock
	 * @0x42a032) */
	int (*update)(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *new_data, u16 mask);
	/* stock me_class +0x614 tbl_ops (the MCC iterator of 281/309/310/65531 — DATA: their records carry it, 171 does not).
	 * The multicast group owns its shape; NULL here. */
	const void *(*ops)(struct omci_ctx *ctx, struct me *me, u8 attr);
	/*@ optional (TASKS #648 (2)): the bytes copy() will write for `attr` now; above OMCID_TBL_COPY_MAX the Get hands copy() a
	 * mapped buffer of that size (stock2's tbl_copy mallocs the size it computes: 309 rows x 24 @0x41d1b4). NULL / 0 = the
	 * static buffer. */
	u32 (*need)(struct omci_ctx *ctx, const struct me *me, u8 attr);   /* + ctx (311's AGL asks the MCC) */ /*@ W874 */
};

/* the copy timeout's clock (monotonic ms). NULL (the default, and the unit test's unless it sets one) = copies never expire
 * by time — they are still replaced/evicted exactly as stock does. The daemon wires mono_ms (see README). */
void omci_tbl_clock_set(u64 (*now_ms)(void));
/*@ the table attribute a Get with this mask answers through the table path (0 = the non-table core) — W874 */
u8 omci_tbl_get_attr(struct mib *mib, const struct me *me, u16 mask);
void omci_tbl_copy_reset(void);   /* drop every latched copy (process start / tests) */

/* the four generic action handlers (stock2: Get 0x42a44c, Get-Next 0x42a6f0, Set 0x42a154, Set-table 0x42a380) */
enum omci_result omci_tbl_get(struct omci_ctx *ctx, struct mib *mib, struct me *me,
			      const struct omci_msg *req, struct omci_rsp *rsp);
enum omci_result omci_tbl_get_next(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				   const struct omci_msg *req, struct omci_rsp *rsp);
enum omci_result omci_tbl_set(struct omci_ctx *ctx, struct mib *mib, struct me *me,
			      const struct omci_msg *req, struct omci_rsp *rsp);
enum omci_result omci_tbl_set_table(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				    const struct omci_msg *req, struct omci_rsp *rsp);

/* helpers shared with the class code */
const struct me_attr *omci_tbl_attr(const struct me_class *cls, u8 number);   /* NULL if the class lacks it */
static inline u16 omci_attr_bit(u8 n) { return (u16)(0x8000u >> (n - 1u)); }

#endif
