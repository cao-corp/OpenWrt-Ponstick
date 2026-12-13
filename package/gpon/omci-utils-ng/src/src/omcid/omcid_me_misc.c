/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_me_misc.c — the "misc" handler group (TASKS #375): every model class no other group owns that needs code.
 *
 * Triage of all 41 classes + the decodes: port_scoping/omcid_build/SPEC_misc_classes.md. Registered here:
 *   48 Bridge port designation data · 49 Bridge port filter table data · 50 Bridge port table data · 79 Bridge port filter
 *   preassign table  (ME 47's four children: created / torn down by omcid_misc_bp_children_create/_teardown, called from
 *   the bridge group's ME 47 Create / Delete)
 *   158 ONU remote debug (accepted, NEVER executed, logged — TASKS #622 / D35; its Set: omcid_me_rdebug.c) · 290 Dot1X port extension · 298 Dot1 rate limiter · 301 Dot1ag default MD
 *   level · 302 Dot1ag MEP (+ its children 303 / 304) · 303 MEP status · 304 MEP CCM DB · 305 CFM stack · 349 PoE control ·
 *   65530 LOID.
 * The STORE-ONLY classes (138, 148, 160, 240, 241-255, 297, 299, 300, 306, 65529) are NOT registered: the framework's
 * generated store-only fallback serves them (SPEC §1). The classes SPEC §3 once listed as deferred have their own groups:
 * 53 omcid_me_pots.c, 83 omcid_me_lct.c, 65282 + 65531 the multicast group (omcid_me_mcast.c), 65528 omcid_me_loopdet.c.
 *
 * Attribute tables: DATA from src/omcid/me_desc/omcid751_me.json (stock2 md5 5a40144b) {number, size, R/W}, offset =
 * cumulative size, set-by-create 'S' -> sbc_mask; every data_size equals the record's +0x624 halfword. A TABLE attribute
 * (model fmt TBL) is readable as in the model (prop R, every one of them — W878: the Get pre-check 0x429630 flags an
 * unreadable attribute); the class's `.tbl` names it, so the MIB upload skips it (omcid_mib.c) and the Get takes the table
 * framework's path (omcid_table.c).
 * The record layout (actions +0x588, init +0x600, shutdown +0x604, validate +0x608, update +0x60c, tbl_copy +0x610) and
 * each handler's stock2 VA are in the SPEC; DATA vs INFERENCE is tagged at each site.
 */
#include "omcid_misc.h"
#include "omcid_config.h"  /* the LOID pair from the configuration */ /*@ D37 */
#include "omcid_table.h"  /* Set-table (29) on 49 / 301 through the generic framework */
#include "omcid_pool.h"     /* the tables past the static parts */ /*@ W874 */
#include "omcid_oltreq.h"   /* the OLT's LOID verdict, recorded and said */ /*@ TASKS #656 */
#include "omcid_persona.h"  /* the model's bytes in the module's own companions (79 / 48 / 49 / 50, 303 / 304) */ /*@ W1334 part M3b */
#include "base/base.h"
#include <string.h>
#include <sys/socket.h>


/*@ ==================================================================== the table attributes: omcid_table.c's store ==
 * DATA (W878, TASKS #652): every record here with a table attribute — 49 0x464f08, 50 0x463170, 158 0x46be58, 301 0x456c70,
 * 303 0x457a70, 304 0x4580e0, 305 0x458750 — carries the generic Get 0x42a44d (actions[9]) and, where it has one, the generic
 * Get-Next 0x42a6f1 (actions[26]; 303 / 304 have none), the handlers of all 18 stock2 classes with a table attribute. They
 * copy through the ONE framework store (5 slots, me_tbl_copy_empty_get 0x409b94, the 60-s timeout @0x4298e0 / @0x429a16) with
 * the class's tbl_copy (record +0x610: 49 0x41ad2c, 50 0x419b38, 158 0x4211cc, 301 0x41262c, 303 0x412e7c, 304 0x412f8c,
 * 305 0x41309c). Ours: each class's `.tbl` (copy + need) and omci_tbl_get / omci_tbl_get_next — the store ME 171 / 281 / 309 /
 * 310 / 65531 / 287-289 / 65528 use. Until W878 this group answered from its own 4 snapshots (oldest evicted, no timeout,
 * dropped at a Delete and a MIB reset, a failed copy freed), which stock2 has nowhere. misc_cls keeps the get hooks of the
 * non-table attributes and the table Set legs. */
struct misc_cls {
	u16 class_id;
	void (*hook)(struct mib *mib, const struct me *me, u8 *data);   /* constant / computed get hooks, applied to a copy */
	/* a table attribute's Set (49 attr 1, 301 attr 5); OMCI_MR_OK or the Set's failure result */
	enum omci_result (*tbl_set)(struct omci_ctx *ctx, struct mib *mib, struct me *me, u8 attr, const u8 *val);
};
static const struct misc_cls *misc_cls_of(u16 class_id);

static u16 tbl_mask_of(const struct me *me) { return me->cls && me->cls->tbl ? me->cls->tbl->tbl_mask : 0; }

/* Get (stock2 0x42a44c): the pre-check's first valid, readable table attribute takes the table arm (0x429808: the copy into
 * the shared store, no getter runs — omci_tbl_get); otherwise the non-table core with this group's get hooks */
/*@ THE GROUP'S ONE GET-HOOK SITE: the class's constant / computed get hooks over data (a copy: the hooks answer the get buffer,
 * never the stored data — DATA: a get hook writes the response value, 4.5.0 me_attr_get), then the model's bytes of a
 * module-made companion laid after them, as the accessor lays them after a class's getters (W1334 parts M3b, M6: omcid_persona.c
 * THE MODULE'S OWN COMPANIONS) — an OLT's Get (misc_get) and the owner's read-out (omcid_misc_read_hook) both read through it.
 * false = the class keeps no get hook */
static bool misc_hook_read(struct mib *mib, const struct me *me, u8 *data)
{
	const struct misc_cls *mc = misc_cls_of(me->class_id);
	if (!mc || !mc->hook)
		return false;
	mc->hook(mib, me, data);
	omcid_persona_companion_present(mib, me, data);   /* persona-mutant:inst_module_hook */
	return true;
}

static enum omci_result misc_get(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				 const struct omci_msg *req, struct omci_rsp *rsp)
{
	struct me tmp;
	if (req->content_len >= 2 && omci_tbl_get_attr(mib, me, get_be16(req->content)))
		return omci_tbl_get(ctx, mib, me, req, rsp);
	tmp = *me;
	if (misc_hook_read(mib, me, tmp.data))
		return omci_generic_get(ctx, mib, &tmp, req, rsp);
	return omci_generic_get(ctx, mib, me, req, rsp);
}

/*@ Set with table attributes (49, 301) = stock2's ONE Set (DATA: actions[8] = set_action_handle 0x42a155 in all 94 records
 * that have a Set, 49's 0x464f08 and 301's 0x456c70 included; core 0x429e24), in dp_set's order: the shared front (length,
 * permissions -> 9, the fetch -> 1), nothing changed -> 0 (a table attribute always counts as changed, @0x40af90), the
 * class validate (record +0x608 = the default 0x42a980 for both: rc -> 1, a flagged requested attribute -> 3), then the
 * class's me_update (record +0x60c: 49 0x41ae7c, 301 0x4126c4) — its table leg (49 @0x41ae9a, 301 @0x4126de) runs only
 * with the table bit in the mask — BEFORE anything is stored, so a rejected row applies nothing.
 * TASKS #630: ANY non-zero me_update return answers result 3 with the WHOLE Set mask as the execution mask and the MIB
 * unchanged (`lw v1,432(sp)` / `li v0,3; sb` / `sh s1` @0x42a032-0x42a03e, s1 = the request mask, a2 of 0x429e24 from
 * 0x42a19e) — e.g. 49's "entry not found" -14 (@0x41af72-0x41af8e, a delete of an absent row: filter byte & 0xbf == 0) or
 * its "invalid filter_byte" -14 (@0x41af08-0x41af1a). This answered 1 + exec 0 until #630 (r605 replay k347/k405). */
static enum omci_result misc_set_tbl(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				     const struct omci_msg *req, struct omci_rsp *rsp)
{
	const struct misc_cls *mc = misc_cls_of(me->class_id);
	u8 stage[OMCID_ME_DATA_MAX];
	u16 mask;
	enum omci_result result = OMCI_MR_OK;
	if (!mc) {
		omci_rsp_put_u8(rsp, (u8)OMCI_MR_PARAM_ERR);
		omci_rsp_put_be16(rsp, 0);
		omci_rsp_put_be16(rsp, 0);
		return OMCI_MR_PARAM_ERR;
	}
	if (!omcid_set_front(mib, me, req, rsp, &mask, stage, &result))
		return result;
	if (omcid_me_changed(me, stage, mask) == 0) {        /* is_data_updated false: 0, no validate, no update */
		omcid_set_rsp(rsp, OMCI_MR_OK, 0, 0);
		mib_data_sync_bump(mib);
		return OMCI_MR_OK;
	}
	if (omcid_class_validate(me->cls)) {                 /*@ the Set core @0x429f62-0x429fca (dp_set's rule) */
		u16 v = 0;
		if (omcid_class_validate(me->cls)(mib, me, stage, &v) != OMCI_MR_OK) {
			omcid_set_rsp(rsp, OMCI_MR_PROC_ERR, 0, 0);
			return OMCI_MR_PROC_ERR;
		}
		if (v & mask) {
			omcid_set_rsp(rsp, OMCI_MR_PARAM_ERR, (u16)(~v & omcid_me_nsup_mask(mib, me->cls)), (u16)(v & mask));
			return OMCI_MR_PARAM_ERR;
		}
	}
	for (u8 i = 0; i < me->cls->nattr; i++) {               /* me_update's table leg(s), from the staged image */
		const struct me_attr *at = &me->cls->attrs[i];
		u16 bit = (u16)(0x8000u >> (at->number - 1));
		if ((mask & bit & tbl_mask_of(me)) && mc->tbl_set &&
		    mc->tbl_set(ctx, mib, me, at->number, stage + at->offset) != OMCI_MR_OK) {
			omcid_set_rsp(rsp, OMCI_MR_PARAM_ERR, 0, mask);   /*@ @0x42a032-0x42a03e: 3 + the whole mask */
			return OMCI_MR_PARAM_ERR;
		}
	}
	memcpy(me->data, stage, sizeof stage);
	omcid_set_rsp(rsp, OMCI_MR_OK, 0, 0);
	mib_data_sync_bump(mib);
	return OMCI_MR_OK;
}

/*@ Set-table (action 29) on 49 / 301 (DATA: both records' actions[29] = the generic set_table 0x42a380, the handler
 * ME 171 / 281 / 309 / 310 also carry): the table framework's omci_tbl_set_table — extended only (baseline -> 2), exactly
 * one table attribute (else 3), rows of the attribute's size (else 1), each row through me_attr_write -> the class's
 * me_update (49 @0x41ae7c, 301 @0x4126c4) with the table bit, i.e. its table leg = the tbl_set Set uses (misc_set_tbl);
 * a failing row -> 3, the earlier rows kept. The leg runs ONLY inside action 29 (g_in_set_table): the same me_update
 * also sits behind Create / refresh, where these classes have never run a table leg here (ME 301's Create-time call
 * with every attribute in the mask is not decoded — INFERENCE kept from the misc group: no table leg at Create). */
static bool g_in_set_table;

static int misc_tbl_update(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *new_data, u16 mask)
{
	const struct misc_cls *mc = misc_cls_of(me->class_id);
	if (!g_in_set_table || !mc || !mc->tbl_set)
		return 0;
	for (u8 i = 0; i < me->cls->nattr; i++) {
		const struct me_attr *at = &me->cls->attrs[i];
		u16 bit = (u16)(0x8000u >> (at->number - 1));
		if ((mask & bit & tbl_mask_of(me)) && mc->tbl_set(ctx, mib, me, at->number, new_data + at->offset) != OMCI_MR_OK)
			return -1;
	}
	return 0;
}

static enum omci_result misc_set_table(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				       const struct omci_msg *req, struct omci_rsp *rsp)
{
	enum omci_result r;
	g_in_set_table = true;
	r = omci_tbl_set_table(ctx, mib, me, req, rsp);
	g_in_set_table = false;
	return r;
}


/* Delete = the generic delete_action_handle 0x42a929 (every Delete-capable class here): the ME's shutdown hook runs inside
 * mib_me_delete; the response is the result byte. */
static enum omci_result misc_delete(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				    const struct omci_msg *req, struct omci_rsp *rsp)
{
	(void)ctx; (void)req;
	return dp_delete_common(mib, me, rsp);
}

/* ============================================================= 48 MAC bridge port designation data (Get only) == */
static const struct me_attr bpdd_attrs[] = {
	{ .number = 1, .size = 24, .offset = 0,  .readable = 1, .writable = 0, .name = "Bridge root cost port" },
	{ .number = 2, .size = 1,  .offset = 24, .readable = 1, .writable = 0, .name = "Port state" },
};
/*@ attr 2 Port state: the get hook @0x41a874 asserts size 1, writes nothing and returns 0 — the answer is the zeroed
 * response buffer (DATA); init @0x41a834 writes nothing either, so attr 1 reads its zero store. */
static void bpdd_hook(struct mib *mib, const struct me *me, u8 *d)
{
	(void)mib; (void)me;
	d[24] = 0;
}

/* ====================================================== 49 MAC bridge port filter table data (the MAC filter) == */
static const struct me_attr bpft_attrs[] = {
	{ .number = 1, .size = 8, .offset = 0, .readable = 1, .writable = 1, .name = "MAC filter table" },   /* TBL */
};

/*@ the per-instance state = stock2's 36-B internal data (@0x41adc8: SA count +16, SA list id +20 (-1), DA count +24, DA list
 * id +28 (-1), bridge-ME-id cache +32 (-1)) and its entry list, as two static pools (INFERENCE — ours: no heap). A full
 * pool fails like stock's malloc failure (-4: the Set fails). */
/*@ W874: both are a STATIC part, then omcid_pool.h chunks under the memory floor — stock2 mallocs the 36-B internal per ME and a
 * 16-B node per row (@0x41afa0, NULL -> -4) with no count limit (DATA: the only compare in the update 0x41ae7c-0x41b0c4 is a
 * boolean `sltiu v0,1` @0x41b01e). What bounds a table: its 8-bit row index (256 rows per instance — a Set of a present index
 * replaces it) and the driver's MAC filter lists (an add the driver refuses answers -13). Until W874 the 256 rows were shared by
 * every instance. OMCID-FIX(misc tables under the memory floor) */
#define MF_STATES 128u   /* >= the 126 bridge ports */
#define MF_ROWS   256u
static struct mf_state {
	bool used;
	u16 instance;
	u32 sa_count, sa_id, da_count, da_id, bridge;
} mf_state_base[MF_STATES];
static struct mf_row {
	bool used;
	u16 instance;
	u32 seq;           /*@ list order (stock appends at the tail, @0x41b072-0x41b07e) */
	u8 e[8];           /* {index, filter byte, mac[6]} */
} mf_row_base[MF_ROWS];
static struct omcid_pool mf_states = OMCID_POOL_OVER(mf_state_base, struct mf_state, used, "ME 49: an instance");
static struct omcid_pool mf_rows = OMCID_POOL_OVER(mf_row_base, struct mf_row, used, "ME 49: a MAC filter row");
#define MFS(i) ((struct mf_state *)omcid_pool_at(&mf_states, (i)))
#define MFR(i) ((struct mf_row *)omcid_pool_at(&mf_rows, (i)))
static u32 mf_seq;

static struct mf_state *mf_state_of(u16 instance, bool create)
{
	struct mf_state *free_st;
	for (u32 i = 0; i < omcid_pool_cap(&mf_states); i++)
		if (MFS(i)->used && MFS(i)->instance == instance)
			return MFS(i);
	if (!create || !(free_st = omcid_pool_take(&mf_states, NULL)))
		return NULL;
	memset(free_st, 0, sizeof *free_st);
	free_st->used = true;
	free_st->instance = instance;
	free_st->sa_id = free_st->da_id = free_st->bridge = 0xffffffffu;
	return free_st;
}

static void mf_forget(u16 instance)
{
	struct mf_state *st = mf_state_of(instance, false);
	if (st)
		st->used = false;
	for (u32 i = 0; i < omcid_pool_cap(&mf_rows); i++)
		if (MFR(i)->used && MFR(i)->instance == instance)
			MFR(i)->used = false;
}

/* the instance's rows in list order: the first row after seq `after` (0 = from the head) */
static struct mf_row *mf_next(u16 instance, u32 after)
{
	struct mf_row *best = NULL;
	for (u32 i = 0; i < omcid_pool_cap(&mf_rows); i++)
		if (MFR(i)->used && MFR(i)->instance == instance && MFR(i)->seq > after &&
		    (!best || MFR(i)->seq < best->seq))
			best = MFR(i);
	return best;
}

/*@ step R, stock2 @0x41abc8: entry_remove on the list of the row's type (SA = filter byte bit 1); a changed list id is
 * re-assigned to the bridge port — the list gone (-1) -> pointer 0 / mode 0 (`li v0,0; move a3,v0` @0x41ac1c), else the
 * new id with mode 2 + forward (2 = filter, 3 = forward; `sltiu v0,1` on fb & 1 @0x41ac14); count--, id = the new id;
 * the row unlinked. Any error -> -13 (both legs, @0x41ac00 / @0x41ac4c). */
static int mf_remove(struct omci_ctx *ctx, struct mf_state *st, struct mf_row *r)
{
	u8 sa = (u8)((r->e[1] >> 1) & 1u);
	u32 cur = sa ? st->sa_id : st->da_id, nid = 0;
	if (omci_api_mac_bridge_port_filter_table_entry_remove(ctx, st->instance, cur, r->e + 2, &nid) != 0)
		return -13;
	if (nid != cur) {
		bool gone = nid == 0xffffffffu;
		u8 mode = gone ? 0 : (u8)(2u + ((r->e[1] & 1u) == 0));
		if (omci_api_mac_bridge_port_filter_assign(ctx, st->instance, (u16)st->bridge, gone ? 0 : nid, sa, mode) != 0)
			return -13;
	}
	if (sa) {
		st->sa_count--;
		st->sa_id = nid;
	} else {
		st->da_count--;
		st->da_id = nid;
	}
	r->used = false;
	return 0;
}

/*@ stock2 @0x41ac88: remove every row in list order; the first error stops the walk and is returned. */
static int mf_clear_all(struct omci_ctx *ctx, struct mf_state *st)
{
	for (struct mf_row *r = mf_next(st->instance, 0); r; r = mf_next(st->instance, 0)) {
		int rc = mf_remove(ctx, st, r);
		if (rc != 0)
			return rc;
	}
	return 0;
}

/*@ `mac_filter_table_entry_set`, inlined in stock2's me_update @0x41ae7c (SPEC §2.2): every failure fails the Set. */
static enum omci_result bpft_tbl_set(struct omci_ctx *ctx, struct mib *mib, struct me *me, u8 attr, const u8 *e)
{
	struct mf_state *st = mf_state_of(me->instance, true);
	struct mf_row *r = NULL, *nr = NULL;
	u8 fb = e[1], sa;
	u32 cur, nid = 0;
	(void)attr;
	if (!st)
		return OMCI_MR_PROC_ERR;                         /* no state slot = stock's malloc failure (-4) */
	if (st->bridge == 0xffffffffu) {                         /*@ @0x41aea0-0x41aef2: once, from ME 47 attr 1 */
		struct me *bp = mib_me_find(mib, 47, me->instance);
		if (!bp)
			return OMCI_MR_PROC_ERR;
		st->bridge = get_be16(bp->data);
	}
	if ((fb & 0x80u) && (fb & 0x40u))                        /*@ "invalid filter_byte" -14 @0x41af12 */
		return OMCI_MR_PROC_ERR;
	if (fb & 0x40u)                                          /*@ clear all @0x41af24 */
		return mf_clear_all(ctx, st) == 0 ? OMCI_MR_OK : OMCI_MR_PROC_ERR;
	for (u32 i = 0; i < omcid_pool_cap(&mf_rows) && !r; i++)
		if (MFR(i)->used && MFR(i)->instance == me->instance && MFR(i)->e[0] == e[0])
			r = MFR(i);
	if (r) {
		if (mf_remove(ctx, st, r) != 0)                  /*@ @0x41af54 -> -13 */
			return OMCI_MR_PROC_ERR;
	} else if ((fb & 0xc0u) == 0) {
		/*@ "entry not found" -14: an absent index without the add bit (`li v0,64; neg v0; and a2,v0` = fb & 0xC0 @0x41af72-
		 * 0x41af76, a2 = the filter byte since 0x41af06; bit 6 left at 0x41af24) — a delete AND a forward / filter-only byte
		 * (fb 0x01, 0x02 …) alike. TASKS #630 (the hand_table_set.txt replay): this tested fb & 0xBF, so an fb-0x01 row on an
		 * absent index answered 0 where stock2 answers 3 + 0x8000 */
		return OMCI_MR_PROC_ERR;
	}
	if (!(fb & 0x80u))                                       /*@ a delete: done @0x41af94 */
		return OMCI_MR_OK;
	nr = omcid_pool_take(&mf_rows, NULL);                    /*@ malloc(16) @0x41afa0 -> -4 (W874: grown under the floor) */
	if (!nr)
		return OMCI_MR_PROC_ERR;
	sa = (u8)((fb >> 1) & 1u);
	cur = sa ? (st->sa_count ? st->sa_id : 0xffffffffu) : (st->da_count ? st->da_id : 0xffffffffu);   /*@ @0x41afc4-0x41afe8 */
	if (omci_api_mac_bridge_port_filter_table_entry_add(ctx, me->instance, cur, e + 2, &nid) != 0)
		return OMCI_MR_PROC_ERR;                         /*@ "Can't add table entry" -13 @0x41b002 */
	if (nid != cur &&
	    omci_api_mac_bridge_port_filter_assign(ctx, me->instance, (u16)st->bridge, nid, sa,
						   (u8)(2u + ((fb & 1u) == 0))) != 0)
		return OMCI_MR_PROC_ERR;                         /*@ "Can't assign MAC filter" -13 @0x41b03e */
	if (sa) {
		st->sa_count++;
		st->sa_id = nid;
	} else {
		st->da_count++;
		st->da_id = nid;
	}
	nr->used = true;
	nr->instance = me->instance;
	nr->seq = ++mf_seq;
	memcpy(nr->e, e, 8);
	return OMCI_MR_OK;
}

/*@ tbl_copy @0x41ad2c: attr 1 -> (SA + DA count) rows x 8 B in list order; else -7 (any failure: the Get's result 9) */
static u32 bpft_want(const struct me *me)
{
	const struct mf_state *st = mf_state_of(me->instance, false);
	return st ? (st->sa_count + st->da_count) * 8u : 0;
}

/*@ the copy's size, for the store's buffer (W878: stock2 mallocs exactly this; 256 rows x 8 B fit the static part, so this only
 * ever asks for a mapping if the counts said more) */
static u32 bpft_need(struct omci_ctx *ctx, const struct me *me, u8 attr)
{
	(void)ctx;
	return attr == 1 ? bpft_want(me) : 0;
}

static enum omci_result bpft_copy(struct omci_ctx *ctx, struct mib *mib, struct me *me, u8 attr, u8 *out, u32 cap, u32 *len)
{
	u32 n = 0, want, seq = 0;
	(void)ctx; (void)mib;
	*len = 0;
	if (attr != 1)
		return OMCI_MR_PROC_ERR;
	want = bpft_want(me);
	if (want > cap)
		return OMCI_MR_PROC_ERR;   /* never: bpft_need sized it */
	for (struct mf_row *r = mf_next(me->instance, 0); r && n + 8u <= want; r = mf_next(me->instance, seq)) {
		memcpy(out + n, r->e, 8);
		n += 8;
		seq = r->seq;
	}
	*len = n;
	return OMCI_MR_OK;
}
static const struct omci_tbl_class bpft_tbl = {
	.tbl_mask = 0x8000, .copy = bpft_copy, .update = misc_tbl_update, .ops = NULL, .need = bpft_need,
};

/*@ init @0x41adc8 allocates the empty state (no ioctl); ours drops any stale state of the same instance (state is made on
 * first use). shutdown @0x41ae34 runs the clear-all (WITH the driver) — omcid_misc_bp_children_teardown does that leg with
 * a ctx; this ctx-less hook only forgets the state (any deletion path). */
static void bpft_init(struct mib *mib, struct me *me)
{
	(void)mib;
	mf_forget(me->instance);
}

static void bpft_shutdown(struct mib *mib, struct me *me)
{
	(void)mib;
	mf_forget(me->instance);
}

/* ============================================================= 50 MAC bridge port bridge table data ========== */
static const struct me_attr bptd_attrs[] = {
	{ .number = 1, .size = 8, .offset = 0, .readable = 1, .writable = 0, .name = "Bridge table" },   /* TBL */
};

/*@ tbl_copy @0x419b38: ME 47 attr 1 = the bridge (`mib_me_find(47)` @0x419b5a; missing -> its error), attr != 1 -> -7,
 * the walk (omcid_api_misc.c) -> count x 8 B; a driver error -> -13 (@0x419bba). */
static enum omci_result bptd_copy(struct omci_ctx *ctx, struct mib *mib, struct me *me, u8 attr, u8 *out, u32 cap, u32 *len)
{
	struct me *bp = mib_me_find(mib, 47, me->instance);
	u32 count = 0;
	*len = 0;
	if (!bp || attr != 1)
		return OMCI_MR_PROC_ERR;   /* stock: the ME 47 lookup's error / -7 */
	if (omci_api_mac_bridge_port_bridge_table_data_bridge_table_get(ctx, me->instance, get_be16(bp->data), out, cap,
									&count) != 0)
		return OMCI_MR_PROC_ERR;   /* -13 */
	*len = count * 8u;
	return OMCI_MR_OK;
}

/*@ the walk's whole buffer (W878): the count is known only after the walk, which keeps at most OMCID_BRIDGE_TABLE_ROWS rows
 * (stock2's 8-KB row buffer @0x43c024, then malloc(count x 8) @0x419be4) — over the store's static part, so a mapping */
static u32 bptd_need(struct omci_ctx *ctx, const struct me *me, u8 attr)
{
	(void)ctx; (void)me;
	return attr == 1 ? OMCID_BRIDGE_TABLE_ROWS * 8u : 0;
}
static const struct omci_tbl_class bptd_tbl = {
	.tbl_mask = 0x8000, .copy = bptd_copy, .update = NULL, .ops = NULL, .need = bptd_need,
};

/* ====================================================== 79 MAC bridge port filter preassign table =========== */
static const struct me_attr bpfp_attrs[] = {
	{ .number = 1,  .size = 1, .offset = 0, .readable = 1, .writable = 1, .name = "IPv4 multicast filtering" },
	{ .number = 2,  .size = 1, .offset = 1, .readable = 1, .writable = 1, .name = "IPv6 multicast filtering" },
	{ .number = 3,  .size = 1, .offset = 2, .readable = 1, .writable = 1, .name = "IPv4 broadcast filtering" },
	{ .number = 4,  .size = 1, .offset = 3, .readable = 1, .writable = 1, .name = "RARP filtering" },
	{ .number = 5,  .size = 1, .offset = 4, .readable = 1, .writable = 1, .name = "IPX filtering" },
	{ .number = 6,  .size = 1, .offset = 5, .readable = 1, .writable = 1, .name = "NetBEUI filtering" },
	{ .number = 7,  .size = 1, .offset = 6, .readable = 1, .writable = 1, .name = "AppleTalk filtering" },
	{ .number = 8,  .size = 1, .offset = 7, .readable = 1, .writable = 1, .name = "Bridge MI filtering" },
	{ .number = 9,  .size = 1, .offset = 8, .readable = 1, .writable = 1, .name = "ARP filtering" },
	{ .number = 10, .size = 1, .offset = 9, .readable = 1, .writable = 1, .name = "PPPoE filtering" },
};

/*@ init = default_me_init (record 0x464788 +0x600 = 0x42ade1): zeroed data, me_data_write -> me_update, which returns 0
 * before any call while `me+28` (is_initialized) is 0 (@0x41aa0e). The ME becomes initialized when its init completes, so
 * every later Set drives the driver: INITIALIZED is set here. */
static void bpfp_init(struct mib *mib, struct me *me)
{
	(void)mib;
	me->flags |= OMCI_ME_F_INITIALIZED;
}

/*@ me_update @0x41a9f4: omci_api_..._update(me_id, attrs 1-10) — a failure is -13. */
static enum omci_result bpfp_update(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	(void)mib;
	if (!(me->flags & OMCI_ME_F_INITIALIZED))
		return OMCI_MR_OK;
	return omci_api_mac_bridge_port_filter_preassign_table_update(ctx, me->instance, me->data) == 0
		? OMCI_MR_OK : OMCI_MR_PROC_ERR;
}

/*@ ================================================== ME 47's children: create + teardown (granted leg, §2.0) == */
/*@ stock2 ME 47 init @0x41a40c: after the store + update, mib_me_create 79 / 48 / 49 / 50 (same instance, no init data);
 * a failure deletes the ones already made in reverse (@0x41a4ec-0x41a502) — the 79's delete runs its shutdown (the
 * preassign destroy), so ours takes the ctx. Returns OMCI_MR_OK or the create's failure. */
enum omci_result omcid_misc_bp_children_create(struct omci_ctx *ctx, struct mib *mib, u16 bp_me_id)
{
	static const u16 order[4] = { 79, 48, 49, 50 };
	for (u32 k = 0; k < ARRAY_LEN(order); k++) {
		enum omci_result why = OMCI_MR_OK;
		struct me *c = mib_me_create(mib, order[k], bp_me_id, &why);
		if (c) {
			/* the model's bytes in the module's own companion (omcid_persona.c THE MODULE'S OWN COMPANIONS) */ /*@ W1334 part M3b */
			omcid_persona_companion_lay(mib, c, c->data);   /* persona-mutant:inst_module_children */
			continue;
		}
		while (k-- > 0) {
			if (order[k] == 79)
				(void)omci_api_mac_bridge_port_filter_preassign_table_destroy(ctx, bp_me_id);
			(void)mib_me_delete(mib, order[k], bp_me_id);
		}
		/* the outer create maps it (4.5.0 create_action_handle l.866-880): out of memory -> DEVICE_BUSY, else
		 * CMD_ERROR (an existing child included) */
		return why == OMCI_MR_DEVICE_BUSY ? OMCI_MR_DEVICE_BUSY : OMCI_MR_PROC_ERR;
	}
	return OMCI_MR_OK;
}

/*@ stock2 ME 47 shutdown @0x41a664: find + delete 79, 48, 49, 50 (each only if present) BEFORE the port's own destroy;
 * each child's shutdown runs on the way out: 79 @0x41aa78 = the preassign destroy (update with zeros), 49 @0x41ae34 = the
 * MAC-filter clear-all, 50 @0x419ca8 = the bridge-table destroy (a print, 0), 48 none. A child's shutdown error is only
 * logged (4.5.0 mib_me_delete), so ours ignores it too. */
void omcid_misc_bp_children_teardown(struct omci_ctx *ctx, struct mib *mib, u16 bp_me_id)
{
	if (mib_me_find(mib, 79, bp_me_id)) {
		(void)omci_api_mac_bridge_port_filter_preassign_table_destroy(ctx, bp_me_id);
		(void)mib_me_delete(mib, 79, bp_me_id);
	}
	if (mib_me_find(mib, 48, bp_me_id))
		(void)mib_me_delete(mib, 48, bp_me_id);
	if (mib_me_find(mib, 49, bp_me_id)) {
		struct mf_state *st = mf_state_of(bp_me_id, false);
		if (st)
			(void)mf_clear_all(ctx, st);
		(void)mib_me_delete(mib, 49, bp_me_id);
	}
	if (mib_me_find(mib, 50, bp_me_id)) {
		(void)omci_api_mac_bridge_port_bridge_table_data_destroy(ctx, bp_me_id);
		(void)mib_me_delete(mib, 50, bp_me_id);
	}
}

/* =========================================== 158 ONU remote debug — accepted, NEVER executed, logged ====== */ /*@ D35 */
static const struct me_attr ord_attrs[] = {
	{ .number = 1, .size = 1,  .offset = 0,  .readable = 1, .writable = 0, .name = "Command format" },
	{ .number = 2, .size = 25, .offset = 1,  .readable = 0, .writable = 1, .name = "Command" },
	{ .number = 3, .size = 1,  .offset = 26, .readable = 1, .writable = 0, .name = "Reply table" },   /* TBL */
};

/*@ ⛔ OMCID-FIX(remote debug no exec) — DECISIONS D35 (TASKS #622, 2026-10-15; it supersedes #600's switch), DEVIATIONS §G
 * "olt_remote_debug": stock2's me_update @0x42133d runs the Command (attr 2) through the driver CLIs or `popen` as root
 * and keeps the output for the reply table (tbl_copy @0x4211cc). Ours stores the Set (omcid_rdebug_set, in its own
 * poisoned file omcid_me_rdebug.c, which also LOGS it) and executes NOTHING; the reply table is always empty (Get size 0;
 * Get-Next PARAM_ERR, as stock's for an empty reply). The OLT sees a successful Set. There is no switch to run it. */
static enum omci_result ord_copy(struct omci_ctx *ctx, struct mib *mib, struct me *me, u8 attr, u8 *out, u32 cap, u32 *len)
{
	(void)ctx; (void)mib; (void)me; (void)out; (void)cap;
	*len = 0;
	if (attr != 3)
		return OMCI_MR_PROC_ERR;   /*@ stock: `cmpi s0,3` @0x4211e6 -> -7 */
	return OMCI_MR_OK;
}
static const struct omci_tbl_class ord_tbl = { .tbl_mask = 0x2000, .copy = ord_copy, .update = NULL, .ops = NULL };

/*@ me_init @0x421248 (DATA, mips16_dis): no image -> -3; an instance other than 0 -> -12 (the ME is not made); else the
 * stored image keeps attribute 1 and attribute 2 (Command, data + 1, 25 bytes) is ZEROED — the shipped templates' line
 * `158 0 0 "<25 blanks>"` leaves no blanks in it (DATA: stock2's `meg 158 0`, test/fixtures/cli/stock2_cli_parse.txt).
 * Attribute 2 is write-only (never uploaded): only the command pipe's meg / mda show it. The CLI prints the framework's
 * -1 for stock2's -12 / -3 (`mec 158 1`; no consumer — OMCID-FIX(cli create codes) covers the create codes). */
static enum omci_result ord_init_ex(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *init_data)
{
	u8 img[OMCID_ME_DATA_MAX];
	if (!init_data || me->instance != 0)
		return OMCI_MR_PROC_ERR;
	memset(img, 0, sizeof img);
	memcpy(img, init_data, me->cls->data_size);
	memset(img + 1, 0, 25);
	return mib_me_default_init(ctx, mib, me, img);
}

/* ====================================================== 290 Dot1X port extension package =================== */
static const struct me_attr dot1x_attrs[] = {
	{ .number = 1,  .size = 1, .offset = 0,  .readable = 1, .writable = 1, .name = "Dot1x enable" },
	{ .number = 2,  .size = 1, .offset = 1,  .readable = 0, .writable = 1, .name = "Action register" },
	{ .number = 3,  .size = 1, .offset = 2,  .readable = 1, .writable = 0, .name = "Auth PAE state" },
	{ .number = 4,  .size = 1, .offset = 3,  .readable = 1, .writable = 0, .name = "Backend auth state" },
	{ .number = 5,  .size = 1, .offset = 4,  .readable = 1, .writable = 1, .name = "Admin ctrled dirs" },
	{ .number = 6,  .size = 1, .offset = 5,  .readable = 1, .writable = 0, .name = "Oper ctrled dirs" },
	{ .number = 7,  .size = 1, .offset = 6,  .readable = 1, .writable = 0, .name = "Auth ctrled port status" },
	{ .number = 8,  .size = 2, .offset = 7,  .readable = 1, .writable = 1, .name = "Quiet period" },
	{ .number = 9,  .size = 2, .offset = 9,  .readable = 1, .writable = 1, .name = "Server timeout period" },
	{ .number = 10, .size = 2, .offset = 11, .readable = 1, .writable = 0, .name = "Re-auth period" },
	{ .number = 11, .size = 1, .offset = 13, .readable = 1, .writable = 0, .name = "Re-auth enabled" },
	{ .number = 12, .size = 1, .offset = 14, .readable = 1, .writable = 1, .name = "Key Tx enabled" },
};

/*@ me_update @0x42793c: omci_api_dotx_..._update(me_id, enable = attr 1 != 0 (`neg; srl 31` @0x42796a), action = attr 2,
 * admin dirs = attr 5, quiet = attr 8, server timeout = attr 9); failure -13. The init @0x4279bc stores the Create's data
 * (an OLT Create carries none — no set-by-create attribute — so the zeroed block; the action-register default 3 applies
 * only to an init with no data) and runs this update, so a Create drives the driver. */
/*@ the template-path init (DATA, stock2 me_init @0x4279bc, 2026-10-14): no init data -> the image zeroed with attr 2 (the
 * action register) = 3 (@0x4279e6-0x4279f8), else the 15 bytes copied; then me_data_write over every valid attribute,
 * whose default_me_validate refuses an action register outside {1, 2, 3}: the OLT's Create (attr 2 is write-only, not
 * set-by-create, so 0) fails in stock2 (DATA: the difffuzz replay, Create 290 -> 1) */
static enum omci_result dot1x_init_ex(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *init_data)
{
	u8 img[OMCID_ME_DATA_MAX];
	memset(img, 0, sizeof img);
	if (init_data)
		memcpy(img, init_data, me->cls->data_size);
	else
		img[1] = 3;
	return mib_me_default_init(ctx, mib, me, img);
}

static enum omci_result dot1x_update(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	const u8 *d = me->data;
	(void)mib;
	return omci_api_dotx_port_ext_pkg_pptp_eth_uni_update(ctx, me->instance, d[0] != 0, d[1], d[4], get_be16(d + 7),
							      get_be16(d + 9)) == 0 ? OMCI_MR_OK : OMCI_MR_PROC_ERR;
}

/*@ attr 7 hook @0x42782c: enable 0 -> 2; else 2 - (action register == 3) */
static void dot1x_hook(struct mib *mib, const struct me *me, u8 *d)
{
	(void)mib;
	d[6] = me->data[0] == 0 ? 2 : (u8)(2 - (me->data[1] == 3));
}

/* ========================================================================= 298 Dot1 rate limiter ========== */
static const struct me_attr d1rl_attrs[] = {
	{ .number = 1, .size = 2, .offset = 0, .readable = 1, .writable = 1, .name = "Parent ME ptr" },
	{ .number = 2, .size = 1, .offset = 2, .readable = 1, .writable = 1, .name = "TP type" },
	{ .number = 3, .size = 2, .offset = 3, .readable = 1, .writable = 1, .name = "US unicast flood ptr" },
	{ .number = 4, .size = 2, .offset = 5, .readable = 1, .writable = 1, .name = "US broadcast rate ptr" },
	{ .number = 5, .size = 2, .offset = 7, .readable = 1, .writable = 1, .name = "US multicast payload ptr" },
};

/*@ validate @0x412098 (after default_me_validate): TP type 1 -> ME 46 (MAC bridge config data) at the parent pointer, 2 ->
 * ME 130 (802.1p mapper); not found or any other type -> attrs 1 + 2 fail (`li v0,16384; neg` = 0xC000 @0x4120fa). The
 * TP type is a model ENUM: its code points are default_me_validate's — INFERENCE: the type check below subsumes them. */
static enum omci_result d1rl_validate(struct mib *mib, const struct me *me, const u8 *d, u16 *exec_mask)
{
	u16 parent = get_be16(d);
	bool ok;
	(void)me;
	switch (d[2]) {
	case 1:  ok = mib_me_find(mib, 46, parent) != NULL; break;
	case 2:  ok = mib_me_find(mib, 130, parent) != NULL; break;
	default: ok = false; break;
	}
	if (!ok)
		*exec_mask |= 0xC000u;
	return OMCI_MR_OK;
}

/*@ update @0x412014 -> omci_api_dot1_rate_limiter_update @0x436700 (`return 0`, no driver) */
static enum omci_result d1rl_update(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	(void)mib;
	return omci_api_dot1_rate_limiter_update(ctx, me->instance) == 0 ? OMCI_MR_OK : OMCI_MR_PROC_ERR;
}

/* ============================================================ 301 Dot1ag default MD level (the table) ======= */
static const struct me_attr ddml_attrs[] = {
	{ .number = 1, .size = 1,  .offset = 0, .readable = 1, .writable = 0, .name = "L2 type" },
	{ .number = 2, .size = 1,  .offset = 1, .readable = 1, .writable = 1, .name = "CH level" },
	{ .number = 3, .size = 1,  .offset = 2, .readable = 1, .writable = 1, .name = "CH MHF creation" },
	{ .number = 4, .size = 1,  .offset = 3, .readable = 1, .writable = 1, .name = "CH Snd ID perm" },
	{ .number = 5, .size = 29, .offset = 4, .readable = 1, .writable = 1, .name = "Def MD lvl table" },   /* TBL */
};

/*@ MD_ROWS_PER_ME is stock2's own bound (DATA: `sltiu a3,256` on the row count @0x412754 -> "Default MD Level Table is full" -1);
 * MD_ROWS was ours, shared by every instance — W874: a static part, then chunks under the memory floor (stock2 mallocs each
 * 40-B node @0x412770, NULL -> -4). OMCID-FIX(misc tables under the memory floor) */
#define MD_ROWS        512u
#define MD_ROWS_PER_ME 256u
static struct md_row {
	bool used;
	u16 instance;
	u32 seq;
	u8 e[29];
} md_row_base[MD_ROWS];
static struct omcid_pool md_rows = OMCID_POOL_OVER(md_row_base, struct md_row, used, "ME 301: a row");
#define MDR(i) ((struct md_row *)omcid_pool_at(&md_rows, (i)))
static u32 md_seq;

static void md_forget(u16 instance)
{
	for (u32 i = 0; i < omcid_pool_cap(&md_rows); i++)
		if (MDR(i)->used && MDR(i)->instance == instance)
			MDR(i)->used = false;
}

static struct md_row *md_next(u16 instance, u32 after)
{
	struct md_row *best = NULL;
	for (u32 i = 0; i < omcid_pool_cap(&md_rows); i++)
		if (MDR(i)->used && MDR(i)->instance == instance && MDR(i)->seq > after &&
		    (!best || MDR(i)->seq < best->seq))
			best = MDR(i);
	return best;
}

/*@ `tbl_entry_set` in me_update @0x4126c4 (mask bit 0x0800): row ctl byte 2 — 1 add/overwrite (row[4] MD level in
 * {0..7, 255}, row[5] < 5, row[6] < 6, else -14; the same key (BE16 row[0..1]) overwritten in place; >= 256 rows ->
 * "Default MD Level Table is full" -1), 2 delete by key (absent -> -16), 3 clear all, anything else -14. */
static enum omci_result ddml_tbl_set(struct omci_ctx *ctx, struct mib *mib, struct me *me, u8 attr, const u8 *e)
{
	u16 key = get_be16(e);
	u32 count = 0;
	struct md_row *hit = NULL, *fr = NULL;
	(void)ctx; (void)mib; (void)attr;
	for (u32 i = 0; i < omcid_pool_cap(&md_rows); i++) {
		if (!MDR(i)->used) {
			if (!fr)
				fr = MDR(i);
			continue;
		}
		if (MDR(i)->instance != me->instance)
			continue;
		count++;
		if (!hit && get_be16(MDR(i)->e) == key)
			hit = MDR(i);
	}
	switch (e[2]) {
	case 1:
		if (((u8)(e[4] - 8u) < 247u) || e[5] >= 5 || e[6] >= 6)   /*@ @0x412704-0x412726 */
			return OMCI_MR_PROC_ERR;
		if (hit) {
			memcpy(hit->e, e, 29);
			return OMCI_MR_OK;
		}
		if (count >= MD_ROWS_PER_ME)          /* full (-1, stock2's bound) */
			return OMCI_MR_PROC_ERR;
		if (!fr && !(fr = omcid_pool_take(&md_rows, NULL)))
			return OMCI_MR_PROC_ERR;          /* the floor refused a chunk (stock: malloc -4) */
		fr->used = true;
		fr->instance = me->instance;
		fr->seq = ++md_seq;
		memcpy(fr->e, e, 29);
		return OMCI_MR_OK;
	case 2:
		if (!hit)
			return OMCI_MR_PROC_ERR;          /*@ -16 @0x4127fe */
		hit->used = false;
		return OMCI_MR_OK;
	case 3:
		md_forget(me->instance);
		return OMCI_MR_OK;
	default:
		return OMCI_MR_PROC_ERR;                  /*@ -14 @0x412830 */
	}
}

/* the copy's size: the instance's rows x 29 B — at most MD_ROWS_PER_ME (256 x 29 = 7,424 B, past the store's static
 * part: a mapping), what stock2's tbl_copy mallocs */ /*@ W878 */
static u32 ddml_need(struct omci_ctx *ctx, const struct me *me, u8 attr)
{
	u32 n = 0;
	(void)ctx;
	if (attr != 5)
		return 0;
	for (u32 i = 0; i < omcid_pool_cap(&md_rows); i++)
		n += MDR(i)->used && MDR(i)->instance == me->instance;
	return n * 29u;
}

/*@ tbl_copy @0x41262c: attr 5 -> count x 29 B in list order; else -7 (any failure: the Get's result 9) */
static enum omci_result ddml_copy(struct omci_ctx *ctx, struct mib *mib, struct me *me, u8 attr, u8 *out, u32 cap, u32 *len)
{
	u32 n = 0, seq = 0;
	(void)mib;
	*len = 0;
	if (attr != 5 || ddml_need(ctx, me, attr) > cap)
		return OMCI_MR_PROC_ERR;   /* (the second: never, ddml_need sized it) */
	for (struct md_row *r = md_next(me->instance, 0); r; r = md_next(me->instance, seq)) {
		memcpy(out + n, r->e, 29);
		n += 29;
		seq = r->seq;
	}
	*len = n;
	return OMCI_MR_OK;
}
static const struct omci_tbl_class ddml_tbl = {
	.tbl_mask = 0x0800, .copy = ddml_copy, .update = misc_tbl_update, .ops = NULL, .need = ddml_need,
};

/*@ init @0x4128c4: an empty list (+ attr 3 / 4 = 1 only when there is no init data — never for an OLT Create, whose init
 * data is the zeroed block, 4.5.0 create_action_handle l.777-779: the defaults are not reproduced); shutdown @0x412870
 * frees every row. */
/*@ the template-path init (DATA, stock2 me_init @0x4128c4, mips16_dis 2026-10-14): the internal data; no init data -> the
 * image zeroed with attrs 3 / 4 (MHF creation, sender id permission) = 1 (@0x41291c-0x41292c), else the 33 bytes copied;
 * then me_data_write over every valid attribute but the table (mask ~(invalid | 0x0800), @0x412936-0x41294e), whose
 * default_me_validate refuses a 0 in attrs 3 / 4 (ENUM {1,2,3} / {1..4}) -> -7. So the OLT's Create (init data = the
 * parsed set-by-create image, attrs 3 / 4 = 0) fails in stock2 (DATA: the difffuzz replay, Create 301 -> 1) while a
 * template line without values gets the defaults. */
static enum omci_result ddml_init_ex(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *init_data)
{
	u8 img[OMCID_ME_DATA_MAX];
	md_forget(me->instance);
	memset(img, 0, sizeof img);
	if (init_data) {
		memcpy(img, init_data, me->cls->data_size);
	} else {
		img[2] = 1;
		img[3] = 1;
	}
	return mib_me_default_init(ctx, mib, me, img);
}

static void ddml_init(struct mib *mib, struct me *me)
{
	(void)mib;
	md_forget(me->instance);
}

static void ddml_shutdown(struct mib *mib, struct me *me)
{
	(void)mib;
	md_forget(me->instance);
}

/* ================================================ 302 Dot1ag MEP (+ its children 303 / 304) ================= */
static const struct me_attr mep_attrs[] = {
	{ .number = 1,  .size = 2,  .offset = 0,  .readable = 1, .writable = 1, .name = "L2 pointer" },
	{ .number = 2,  .size = 1,  .offset = 2,  .readable = 1, .writable = 1, .name = "Layer 2 type" },
	{ .number = 3,  .size = 2,  .offset = 3,  .readable = 1, .writable = 1, .name = "MA pointer" },
	{ .number = 4,  .size = 2,  .offset = 5,  .readable = 1, .writable = 1, .name = "MEP ID" },
	{ .number = 5,  .size = 1,  .offset = 7,  .readable = 1, .writable = 1, .name = "MEP control" },
	{ .number = 6,  .size = 2,  .offset = 8,  .readable = 1, .writable = 1, .name = "Primary VLAN" },
	{ .number = 7,  .size = 1,  .offset = 10, .readable = 1, .writable = 1, .name = "Administrative state" },
	{ .number = 8,  .size = 1,  .offset = 11, .readable = 1, .writable = 1, .name = "CCM & LTM prio" },
	{ .number = 9,  .size = 8,  .offset = 12, .readable = 1, .writable = 1, .name = "Egr ID" },
	{ .number = 10, .size = 24, .offset = 20, .readable = 1, .writable = 1, .name = "Peer MEP IDs" },
	{ .number = 11, .size = 1,  .offset = 44, .readable = 1, .writable = 1, .name = "ETH AIS control" },
	{ .number = 12, .size = 1,  .offset = 45, .readable = 1, .writable = 1, .name = "Fault alarm thr" },
	{ .number = 13, .size = 2,  .offset = 46, .readable = 1, .writable = 1, .name = "Alarm decl time" },
	{ .number = 14, .size = 2,  .offset = 48, .readable = 1, .writable = 1, .name = "Alarm clear time" },
};

/*@ Create = init @0x412b28 (+ the create handler's store): the set-by-create data, then admin state (attr 7) = 1, alarm
 * declaration soak (attr 13) = 0x00FA, alarm clear soak (attr 14) = 0x00FA (@0x412b62-0x412b78), me_data_write (update =
 * trace only), then mib_me_create(303) and (304) of the same instance (@0x412bb6 / @0x412bd8). A failure: stock's init
 * returns it and mib_me_create runs the shutdown (deletes the children found) — ours the same through the shutdown hook. */
static enum omci_result mep_create(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				   const struct omci_msg *req, struct omci_rsp *rsp)
{
	enum omci_result why = OMCI_MR_OK;
	struct me *st = NULL, *db = NULL;
	(void)ctx;
	dp_sbc_parse(me->cls, req, me->data);
	me->data[10] = 1;
	set_be16(me->data + 46, 0x00FA);
	set_be16(me->data + 48, 0x00FA);
	if (!(st = mib_me_create(mib, 303, me->instance, &why)) || !(db = mib_me_create(mib, 304, me->instance, &why))) {
		(void)mib_me_delete(mib, me->class_id, me->instance);   /* the shutdown hook removes 303 if it was made */
		dp_create_rsp(rsp, OMCI_MR_PROC_ERR, 0);
		return OMCI_MR_PROC_ERR;
	}
	/* the model's bytes in the module's own companions (omcid_persona.c THE MODULE'S OWN COMPANIONS) */ /*@ W1334 part M3b */
	omcid_persona_companion_lay(mib, st, st->data);   /* persona-mutant:inst_module_mep */
	omcid_persona_companion_lay(mib, db, db->data);
	dp_create_rsp(rsp, OMCI_MR_OK, 0);
	mib_data_sync_bump(mib);
	return OMCI_MR_OK;
}

/*@ shutdown @0x412ad0: delete 303 and 304 of the same instance when found */
static void mep_shutdown(struct mib *mib, struct me *me)
{
	if (mib_me_find(mib, 303, me->instance))
		(void)mib_me_delete(mib, 303, me->instance);
	if (mib_me_find(mib, 304, me->instance))
		(void)mib_me_delete(mib, 304, me->instance);
}

static const struct me_attr meps_attrs[] = {
	{ .number = 1,  .size = 6, .offset = 0,  .readable = 1, .writable = 0, .name = "MEP MAC addr" },
	{ .number = 2,  .size = 1, .offset = 6,  .readable = 1, .writable = 0, .name = "Fault state" },
	{ .number = 3,  .size = 1, .offset = 7,  .readable = 1, .writable = 0, .name = "HP Defect observed" },
	{ .number = 4,  .size = 1, .offset = 8,  .readable = 1, .writable = 0, .name = "Current defects" },
	{ .number = 5,  .size = 1, .offset = 9,  .readable = 1, .writable = 0, .name = "Err CCM table" },    /* TBL */
	{ .number = 6,  .size = 1, .offset = 10, .readable = 1, .writable = 0, .name = "Xcon CCM table" },   /* TBL */
	{ .number = 7,  .size = 4, .offset = 11, .readable = 1, .writable = 0, .name = "CCM OOS cnt" },
	{ .number = 8,  .size = 4, .offset = 15, .readable = 1, .writable = 0, .name = "CCM Tx cnt" },
	{ .number = 9,  .size = 4, .offset = 19, .readable = 1, .writable = 0, .name = "Unexp LTRs cnt" },
	{ .number = 10, .size = 4, .offset = 23, .readable = 1, .writable = 0, .name = "LBRs Tx cnt" },
	{ .number = 11, .size = 4, .offset = 27, .readable = 1, .writable = 0, .name = "Next lb TXS ID" },
	{ .number = 12, .size = 4, .offset = 31, .readable = 1, .writable = 0, .name = "Next lt TXS ID" },
};
/*@ 303 get hooks @0x412c10..0x412d98: every one writes zeros except attr 2 Fault state = 1 (@0x412daa `li v0,1`) */
static void meps_hook(struct mib *mib, const struct me *me, u8 *d)
{
	(void)mib; (void)me;
	memset(d, 0, 35);
	d[6] = 1;
}

/*@ the always-empty tables: 303 attrs 5-6 (@0x412e7c), 304 attrs 1-12 (@0x412f8c), 305 attrs 2-3 (@0x41309c); any other
 * attribute -7 */
static enum omci_result empty_copy(struct omci_ctx *ctx, struct mib *mib, struct me *me, u8 attr, u8 *out, u32 cap, u32 *len)
{
	(void)ctx; (void)mib; (void)out; (void)cap;
	*len = 0;
	if (attr < 1 || attr > 16 || !(tbl_mask_of(me) & omci_attr_bit(attr)))
		return OMCI_MR_PROC_ERR;
	return OMCI_MR_OK;
}
static const struct omci_tbl_class meps_tbl = { .tbl_mask = 0x0C00, .copy = empty_copy, .update = NULL, .ops = NULL };
static const struct omci_tbl_class ccmdb_tbl = { .tbl_mask = 0xFFF0, .copy = empty_copy, .update = NULL, .ops = NULL };
static const struct omci_tbl_class cfms_tbl = { .tbl_mask = 0x6000, .copy = empty_copy, .update = NULL, .ops = NULL };

static const struct me_attr ccmdb_attrs[] = {
	{ .number = 1,  .size = 17, .offset = 0,   .readable = 1, .writable = 0, .name = "RMEP 1 db table" },    /* TBL */
	{ .number = 2,  .size = 17, .offset = 17,  .readable = 1, .writable = 0, .name = "RMEP 2 db table" },    /* TBL */
	{ .number = 3,  .size = 17, .offset = 34,  .readable = 1, .writable = 0, .name = "RMEP 3 db table" },    /* TBL */
	{ .number = 4,  .size = 17, .offset = 51,  .readable = 1, .writable = 0, .name = "RMEP 4 db table" },    /* TBL */
	{ .number = 5,  .size = 17, .offset = 68,  .readable = 1, .writable = 0, .name = "RMEP 5 db table" },    /* TBL */
	{ .number = 6,  .size = 17, .offset = 85,  .readable = 1, .writable = 0, .name = "RMEP 6 db table" },    /* TBL */
	{ .number = 7,  .size = 17, .offset = 102, .readable = 1, .writable = 0, .name = "RMEP 7 db table" },    /* TBL */
	{ .number = 8,  .size = 17, .offset = 119, .readable = 1, .writable = 0, .name = "RMEP 8 db table" },    /* TBL */
	{ .number = 9,  .size = 17, .offset = 136, .readable = 1, .writable = 0, .name = "RMEP 9 db table" },    /* TBL */
	{ .number = 10, .size = 17, .offset = 153, .readable = 1, .writable = 0, .name = "RMEP 10 db table" },   /* TBL */
	{ .number = 11, .size = 17, .offset = 170, .readable = 1, .writable = 0, .name = "RMEP 11 db table" },   /* TBL */
	{ .number = 12, .size = 17, .offset = 187, .readable = 1, .writable = 0, .name = "RMEP 12 db table" },   /* TBL */
};

static const struct me_attr cfms_attrs[] = {
	{ .number = 1, .size = 1,  .offset = 0,  .readable = 1, .writable = 0, .name = "L2 type" },
	{ .number = 2, .size = 18, .offset = 1,  .readable = 1, .writable = 0, .name = "MP status table" },      /* TBL */
	{ .number = 3, .size = 5,  .offset = 19, .readable = 1, .writable = 0, .name = "Cfg err list table" },   /* TBL */
};

/* ============================================================================= 349 PoE control ============== */
static const struct me_attr poe_attrs[] = {
	{ .number = 1,  .size = 2, .offset = 0,  .readable = 1, .writable = 0, .name = "PoE capabilities" },
	{ .number = 2,  .size = 1, .offset = 2,  .readable = 1, .writable = 1, .name = "Power pair pinout ctrl" },
	{ .number = 3,  .size = 1, .offset = 3,  .readable = 1, .writable = 0, .name = "Operational state" },
	{ .number = 4,  .size = 1, .offset = 4,  .readable = 1, .writable = 0, .name = "Power detection status" },
	{ .number = 5,  .size = 1, .offset = 5,  .readable = 1, .writable = 0, .name = "Power class. status" },
	{ .number = 6,  .size = 1, .offset = 6,  .readable = 1, .writable = 1, .name = "Power priority" },
	{ .number = 7,  .size = 2, .offset = 7,  .readable = 1, .writable = 0, .name = "Invalid signature counter" },
	{ .number = 8,  .size = 2, .offset = 9,  .readable = 1, .writable = 0, .name = "Power denied counter" },
	{ .number = 9,  .size = 2, .offset = 11, .readable = 1, .writable = 0, .name = "Overload counter" },
	{ .number = 10, .size = 2, .offset = 13, .readable = 1, .writable = 0, .name = "Short counter" },
	{ .number = 11, .size = 2, .offset = 15, .readable = 1, .writable = 0, .name = "MPS absent cnt." },
	{ .number = 12, .size = 1, .offset = 17, .readable = 1, .writable = 1, .name = "PsE class ctrl" },
};
/*@ attr 3 Operational state hook @0x428800: writes 1 */
static void poe_hook(struct mib *mib, const struct me *me, u8 *d)
{
	(void)mib; (void)me;
	d[3] = 1;
}

/* ================================================================================= 65530 LOID =============== */
static const struct me_attr loid_attrs[] = {
	{ .number = 1, .size = 4,  .offset = 0,  .readable = 1, .writable = 1, .name = "Operator ID" },
	{ .number = 2, .size = 24, .offset = 4,  .readable = 1, .writable = 0, .name = "Logical ONU ID" },
	{ .number = 3, .size = 12, .offset = 28, .readable = 1, .writable = 0, .name = "Logical password" },
	{ .number = 4, .size = 1,  .offset = 40, .readable = 1, .writable = 1, .name = "Credentials status" },
};

static omcid_uboot_get_fn misc_uboot_get;
static u8 misc_cred_status;                 /*@ stock2 ctx+0x1551 */
/*@ ours: an init the class could not complete (the Create answers it). (merge 2026-10-14: was 0x100 = OMCI_ME_F_NO_UPLOAD /
 * OMCID_ME_F_HIDDEN, which also hid the ME from the MIB upload; now a bit no other flag uses) */
#define MISC_ME_F_INIT_FAILED 0x00040000u

void omcid_misc_set_uboot_get(omcid_uboot_get_fn fn) { misc_uboot_get = fn; }
u8 omcid_misc_credentials_status(void) { return misc_cred_status; }

/*@ ⛔ OMCID-FIX(loid from uci): the configured LOID / LOID password first (DECISIONS D37; omcid_me_equip.c env_strncpy) */
static int misc_env(const char *name, char *buf, u32 cap)
{
	memset(buf, 0, cap);
	if (omcid_ident_cred_read(name, buf, cap))
		return 0;
	return misc_uboot_get ? misc_uboot_get(name, buf, cap - 1u) : -16;
}

/*@ omci_cfg_logical_onu_id_get @0x40a4ac / _password_get @0x40a504: 0 -> strncpy(dst, value, len) (NUL-padded, 0x402e50);
 * -16 -> 0 with dst untouched; other -> returned */
static int loid_cfg_get(const char *name, u8 *dst, u32 len)
{
	char buf[256];
	int rc = misc_env(name, buf, sizeof buf);
	if (rc == -16)
		return 0;
	if (rc != 0)
		return rc;
	for (u32 i = 0, z = 0; i < len; i++) {
		if (!buf[i])
			z = 1;
		dst[i] = z ? 0 : (u8)buf[i];
	}
	return 0;
}

/*@ init @0x427554: image[40] = ctx+0x1551 (@0x427586); the probe @0x40a55c (both variables; a failure other than -16 fails
 * the init); the LOID into image[4..27] (failure fails the init); the password into image[28..39] (result ignored,
 * @0x4275ba); then me_data_write (update below). */
static void loid_init(struct mib *mib, struct me *me)
{
	char scratch[256];
	int rc;
	(void)mib;
	me->data[40] = misc_cred_status;
	rc = misc_env("omci_loid", scratch, sizeof scratch);
	if (rc == 0 || rc == -16) {
		rc = misc_env("omci_lpwd", scratch, sizeof scratch);
		if (rc == -16)
			rc = 0;
	}
	if (rc == 0)
		rc = loid_cfg_get("omci_loid", me->data + 4, 24);
	if (rc != 0) {
		me->flags |= MISC_ME_F_INIT_FAILED;
		return;
	}
	(void)loid_cfg_get("omci_lpwd", me->data + 28, 12);
}

/*@ the template path (mib_me_create_ex, the template line "65530 0 CTC ..."): stock2's init 0x427554 copies the template
 * image (41 bytes, @0x427572-0x42757a; zeros without one), patches it as loid_init does, and returns the probe / LOID
 * failure BEFORE me_data_write (@0x4275a8); else me_data_write with every attribute (@0x4275d4). (framework, 2026-10-14:
 * the template path ran only the default init, so the LOID was never read at MIB build.) */
static enum omci_result loid_init_ex(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *init_data)
{
	if (init_data)
		memcpy(me->data, init_data, 41);
	loid_init(mib, me);
	if (me->flags & MISC_ME_F_INIT_FAILED)
		return OMCI_MR_PROC_ERR;
	return mib_me_default_init(ctx, mib, me, me->data);
}

/*@ update @0x4274f4: attr 4 -> ctx+0x1551. Ours also records an OLT write of it (TASKS #656: the OLT's LOID verdict reaches the
 * syslog and olt_requests.json; stock2 kept it in ctx+0x1551 and showed it nowhere) — origin OLT only, never the init's copy,
 * and only when attribute 4 itself moved: the hook runs for the whole Set (dp_set skips it only when NO requested attribute
 * changed), so an OLT Set of attribute 1 alone, or an OLT Create (attr 4 = the init's copy of ctx+0x1551), is no verdict
 * (W992). ctx+0x1551 is the stored attribute's mirror: the init copies it in, this hook copies it out. */
static enum omci_result loid_update(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	u8 was = misc_cred_status;
	(void)ctx;
	misc_cred_status = me->data[40];
	if (mib && mib->origin == OMCID_ORIGIN_OLT && me->data[40] != was)
		omcid_oltreq_loid(me->data[40]);
	return OMCI_MR_OK;
}

/* Create (generic create 0x42a851 -> init): an init that failed drops the ME (PROC_ERR); else the set-by-create parse (none
 * — no 'S' attribute) + update, as dp_create. */
static enum omci_result loid_create(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				    const struct omci_msg *req, struct omci_rsp *rsp)
{
	if (me->flags & MISC_ME_F_INIT_FAILED) {
		(void)mib_me_delete(mib, me->class_id, me->instance);
		dp_create_rsp(rsp, OMCI_MR_PROC_ERR, 0);
		return OMCI_MR_PROC_ERR;
	}
	return dp_create(ctx, mib, me, req, rsp);
}

/* ================================================================================== the class tables ======= */
static const struct me_class me_bpdd = {
	.class_id = 48, .name = "Bridge port design data",
	.attrs = bpdd_attrs, .nattr = (u8)ARRAY_LEN(bpdd_attrs), .data_size = 25,
	.actions = { [OMCI_ACT_GET] = misc_get },   /* record 0x4640f8: Get only */
};
static const struct me_class me_bpft = {
	.class_id = 49, .name = "Bridge port filter table",
	.attrs = bpft_attrs, .nattr = (u8)ARRAY_LEN(bpft_attrs), .data_size = 8,
	.init = bpft_init, .shutdown = bpft_shutdown,
	.tbl = &bpft_tbl,
	.actions = {   /* record 0x464f08: Set, Get, Get-Next, Set-Table */
		[OMCI_ACT_SET] = misc_set_tbl, [OMCI_ACT_GET] = misc_get, [OMCI_ACT_GET_NEXT] = omci_tbl_get_next,
		[OMCI_ACT_SET_TABLE] = misc_set_table,
	},
};
static const struct me_class me_bptd = {
	.class_id = 50, .name = "Bridge port table data",
	.attrs = bptd_attrs, .nattr = (u8)ARRAY_LEN(bptd_attrs), .data_size = 8,
	.tbl = &bptd_tbl,
	.actions = {   /* record 0x463170: Set, Get, Get-Next (the only attribute is read-only: a Set is ATTR_FAILED) */
		[OMCI_ACT_SET] = dp_set, [OMCI_ACT_GET] = misc_get, [OMCI_ACT_GET_NEXT] = omci_tbl_get_next,
	},
};
static const struct me_class me_bpfp = {
	.class_id = 79, .name = "Bridge port filter pre",
	.attrs = bpfp_attrs, .nattr = (u8)ARRAY_LEN(bpfp_attrs), .data_size = 10,
	.init = bpfp_init, .update = bpfp_update,
	.actions = { [OMCI_ACT_SET] = dp_set, [OMCI_ACT_GET] = omci_generic_get },   /* record 0x464788: Set, Get */
};
static const struct me_class me_ord = {
	.class_id = 158, .name = "ONU remote debug",
	.attrs = ord_attrs, .nattr = (u8)ARRAY_LEN(ord_attrs), .data_size = 27,
	.init_ex = ord_init_ex,
	.tbl = &ord_tbl,
	.actions = {   /* record 0x46be58: Set, Get, Get-Next — the Set records the command, runs nothing */ /*@ D35 */
		[OMCI_ACT_SET] = omcid_rdebug_set, [OMCI_ACT_GET] = misc_get, [OMCI_ACT_GET_NEXT] = omci_tbl_get_next,
	},
};
static const struct me_class me_dot1x = {
	.class_id = 290, .name = "Dot1X port ext pkg",
	.attrs = dot1x_attrs, .nattr = (u8)ARRAY_LEN(dot1x_attrs), .data_size = 15,
	.init_ex = dot1x_init_ex,
	.update = dot1x_update,
	.actions = {
		[OMCI_ACT_CREATE] = dp_create, [OMCI_ACT_DELETE] = misc_delete, [OMCI_ACT_SET] = dp_set,
		[OMCI_ACT_GET] = misc_get,
	},
};
static const struct me_class me_d1rl = {
	.class_id = 298, .name = "Dot1 rate limiter",
	.attrs = d1rl_attrs, .nattr = (u8)ARRAY_LEN(d1rl_attrs), .data_size = 9,
	.sbc_mask = 0xF800,   /* attrs 1-5 (model prop 'S') */
	.validate = d1rl_validate, .update = d1rl_update,
	.actions = {
		[OMCI_ACT_CREATE] = dp_create, [OMCI_ACT_DELETE] = misc_delete, [OMCI_ACT_SET] = dp_set,
		[OMCI_ACT_GET] = omci_generic_get,
	},
};
static const struct me_class me_ddml = {
	.class_id = 301, .name = "Dot1ag def MD level",
	.attrs = ddml_attrs, .nattr = (u8)ARRAY_LEN(ddml_attrs), .data_size = 33,
	.init = ddml_init, .init_ex = ddml_init_ex, .shutdown = ddml_shutdown,
	.tbl = &ddml_tbl,
	.actions = {   /* record 0x456c70: Create, Delete, Set, Get, Get-Next, Set-Table */
		[OMCI_ACT_CREATE] = dp_create, [OMCI_ACT_DELETE] = misc_delete, [OMCI_ACT_SET] = misc_set_tbl,
		[OMCI_ACT_GET] = misc_get, [OMCI_ACT_GET_NEXT] = omci_tbl_get_next, [OMCI_ACT_SET_TABLE] = misc_set_table,
	},
};
static const struct me_class me_mep = {
	.class_id = 302, .name = "Dot1ag MEP",
	.attrs = mep_attrs, .nattr = (u8)ARRAY_LEN(mep_attrs), .data_size = 50,
	.sbc_mask = 0xFDB0,   /* attrs 1-6, 8, 9, 11, 12 (model prop 'S') */
	.shutdown = mep_shutdown,
	.actions = {
		[OMCI_ACT_CREATE] = mep_create, [OMCI_ACT_DELETE] = misc_delete, [OMCI_ACT_SET] = dp_set,
		[OMCI_ACT_GET] = omci_generic_get,
	},
};
static const struct me_class me_meps = {
	.class_id = 303, .name = "Dot1ag MEP Status",
	.attrs = meps_attrs, .nattr = (u8)ARRAY_LEN(meps_attrs), .data_size = 35,
	.tbl = &meps_tbl,
	.actions = {   /* record 0x457a70: Create, Delete, Set, Get (no Get-Next) */
		[OMCI_ACT_CREATE] = dp_create, [OMCI_ACT_DELETE] = misc_delete, [OMCI_ACT_SET] = dp_set,
		[OMCI_ACT_GET] = misc_get,
	},
};
static const struct me_class me_ccmdb = {
	.class_id = 304, .name = "Dot1ag MEP CCM DB",
	.attrs = ccmdb_attrs, .nattr = (u8)ARRAY_LEN(ccmdb_attrs), .data_size = 204,
	.tbl = &ccmdb_tbl,
	.actions = {   /* record 0x4580e0: Create, Delete, Set, Get (no Get-Next) */
		[OMCI_ACT_CREATE] = dp_create, [OMCI_ACT_DELETE] = misc_delete, [OMCI_ACT_SET] = dp_set,
		[OMCI_ACT_GET] = misc_get,
	},
};
static const struct me_class me_cfms = {
	.class_id = 305, .name = "Dot1ag CFM stack",
	.attrs = cfms_attrs, .nattr = (u8)ARRAY_LEN(cfms_attrs), .data_size = 24,
	.tbl = &cfms_tbl,
	.actions = {   /* record 0x458750: Create, Delete, Set, Get, Get-Next */
		[OMCI_ACT_CREATE] = dp_create, [OMCI_ACT_DELETE] = misc_delete, [OMCI_ACT_SET] = dp_set,
		[OMCI_ACT_GET] = misc_get,
		[OMCI_ACT_GET_NEXT] = omci_tbl_get_next,
	},
};
static const struct me_class me_poe = {
	.class_id = 349, .name = "PoE Control",
	.attrs = poe_attrs, .nattr = (u8)ARRAY_LEN(poe_attrs), .data_size = 18,
	.actions = {
		[OMCI_ACT_CREATE] = dp_create, [OMCI_ACT_DELETE] = misc_delete, [OMCI_ACT_SET] = dp_set,
		[OMCI_ACT_GET] = misc_get,
	},
};
static const struct me_class me_loid = {
	.class_id = 65530, .name = "LOID",
	.attrs = loid_attrs, .nattr = (u8)ARRAY_LEN(loid_attrs), .data_size = 41,
	.init = loid_init, .update = loid_update, .init_ex = loid_init_ex,
	.actions = {
		[OMCI_ACT_CREATE] = loid_create, [OMCI_ACT_DELETE] = misc_delete, [OMCI_ACT_SET] = dp_set,
		[OMCI_ACT_GET] = omci_generic_get,
	},
};

/* the classes' get hooks and table Set legs (misc_get / misc_set_tbl); their table copies are each class's `.tbl` */
static const struct misc_cls misc_classes[] = {
	{ .class_id = 48,  .hook = bpdd_hook },
	{ .class_id = 49,  .tbl_set = bpft_tbl_set },
	{ .class_id = 290, .hook = dot1x_hook },
	{ .class_id = 301, .tbl_set = ddml_tbl_set },
	{ .class_id = 303, .hook = meps_hook },
	{ .class_id = 349, .hook = poe_hook },
};

static const struct misc_cls *misc_cls_of(u16 class_id)
{
	for (u32 i = 0; i < ARRAY_LEN(misc_classes); i++)
		if (misc_classes[i].class_id == class_id)
			return &misc_classes[i];
	return NULL;
}

/*@ the command pipe's dumps (omcid_cli.c meg / mda / meadg — stock2 0x4044c8 reads every ME through its getters and its
 * table copies, as the OLT's Get does): this group keeps its get hooks in misc_classes[], outside the me_class; this answers
 * them (the table copies are each class's `.tbl`, which the dump calls itself — W878). 2026-10-14, the external-interfaces
 * work. */
bool omcid_misc_read_hook(struct mib *mib, const struct me *me, u8 *data)
{
	return misc_hook_read(mib, me, data);
}

static const struct me_class *const misc_group_classes[] = {
	&me_bpdd, &me_bpft, &me_bptd, &me_bpfp, &me_ord, &me_dot1x, &me_d1rl, &me_ddml, &me_mep, &me_meps, &me_ccmdb,
	&me_cfms, &me_poe, &me_loid,
};

/*@ the group's private state belongs to the MEs a MIB build / MIB-Reset drops; the credentials-status byte is ctx state
 * in stock2 (ctx+0x1551) and survives a MIB-Reset: only a MIB build (ctx NULL) clears it. The table copies are the shared
 * store's (omcid_table.c), which a MIB-Reset leaves, as stock2's (W878). */
static void misc_reset(struct omci_ctx *ctx)
{
	memset(mf_row_base, 0, sizeof mf_row_base);
	memset(md_row_base, 0, sizeof md_row_base);
	memset(mf_state_base, 0, sizeof mf_state_base);
	omcid_pool_release(&mf_rows);   /* the grown chunks given back */ /*@ W874 */
	omcid_pool_release(&md_rows);
	omcid_pool_release(&mf_states);
	if (!ctx)
		misc_cred_status = 0;
}

static const struct omcid_group misc_group = {
	"misc", misc_group_classes, (u32)ARRAY_LEN(misc_group_classes), NULL, 0, misc_reset
};
OMCID_GROUP(misc_group);
