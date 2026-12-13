/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_alu.c — the Nokia ISAM's multicast tag as the G-010G-R follows it (omcid_alu.h: what the original does, where, and what
 * is not followed; W1462 part A1, TASKS #862). PURE tier: the MIB, the profile in force and the kept OLT are read; the programming
 * is msc_update's (omcid_me_mcast.c), run again through omci_mcast_msc_retag. */
#include "omcid_alu.h"
#include "omcid.h"
#include "omcid_mcast.h"    /* omci_mcast_msc_retag */
#include "omcid_olt.h"      /* omcid_olt_built */
#include "omcid_persona.h"
#include "omcid_profile.h"  /* omcid_profile_get: the family in force */
#include "omcid_table.h"    /* omci_tbl_attr, omci_attr_bit */
#include "str/str.h"
#include <string.h>

#define ALU_UNI_SM    65297u  /* Alu47UniSMV2: 3 MCVid (2 B), 4 MCPbit (1 B) */
#define ALU_DS_TAG    65305u  /* Alu40DsVlantagBehvSM1: 2 VlanTxModeTbl (6-byte rows) */
#define ALU_ENTRIES   5u      /*@ gAlu40DsRules: 5 entries of 0x104 bytes (the find loops @0x4b3dc4 / @0x4b7a28) */
#define ALU_SLOTS     32u     /*@ ... each a key and 32 slots {u32 tx mode, u16 VID} (the loops @0x4b3e64 / @0x4b7b78) */
#define ALU_FAMILY    "cig"   /* the OMCI software family whose daemon this is (engines.json `cig`: CIG's MecMgr) */
#define ALU_MCVID_ANY 0x1000u /*@ MCVid 4096 under tx mode 2: the downstream left as sent (@0x4b3ed0) */
#define ALU_PBIT_NONE 8u      /*@ MCPbit 8: no priority — the VID alone is replaced (@0x4b3ee8, @0x4b3f30) */

/* gAlu40DsRules as MEC_Alu40DsVlanModeSubtableAction keeps it, for one MIB build */
static struct {
	u32 gen;                  /* the MIB build the rows belong to (mib->gen); another build reads none */
	bool any;
	struct { u16 key; struct { u8 mode; u16 vid; } s[ALU_SLOTS]; } e[ALU_ENTRIES];
} g_r;

bool omcid_alu40(void)
{
	const struct omcid_profile *p = omcid_profile_get();
	const struct omcid_olt_id *k = omcid_olt_built();
	/*@ (DATA, MEC_AluSpecRegister @0x4624cc: `lh` of version bytes 4-5 == 2 and strcmp(vendor, "ALCL") == 0 @0x4626a4-0x4626e8) */
	return p && p->family && p->family->name && str_eq(p->family->name, ALU_FAMILY) && k && k->known &&
	       !memcmp(k->vendor, "ALCL", 4) && k->version[4] == 0x00 && k->version[5] == 0x02;
}

static bool rows_of(const struct mib *mib)
{
	return g_r.any && mib && g_r.gen == mib->gen;
}

/* the entry of key (the 65305 instance): the first whose key equals it — a free entry is key 0, as the original's — or -1 */
static int entry_of(u16 key)
{
	for (u32 i = 0; i < ALU_ENTRIES; i++)
		if (g_r.e[i].key == key)
			return (int)i;
	return -1;
}

/*@ MEC_Alu40DsVlanModeSubtableAction @0x4b7a0c on the row r of 65305 instance inst */
static void row_take(const struct mib *mib, u16 inst, const u8 *r)
{
	u8 flags = r[1];
	u16 vid = get_be16(r + 2);
	int ei;
	if (!rows_of(mib)) {
		memset(&g_r, 0, sizeof g_r);
		g_r.gen = mib->gen;
		g_r.any = true;
	}
	ei = entry_of(inst);
	if (!(flags & 0x80u)) {   /*@ clear: the VID's first slot emptied (@0x4b7aa0-0x4b7ad4); no entry -> nothing */
		for (u32 i = 0; ei >= 0 && i < ALU_SLOTS; i++)
			if (g_r.e[ei].s[i].vid == vid) {
				g_r.e[ei].s[i].mode = 0;
				g_r.e[ei].s[i].vid = 0;
				break;
			}
		return;
	}
	if (ei < 0) {             /*@ add with no entry: the first free one takes the key (@0x4b7b10-0x4b7b60) */
		ei = entry_of(0);
		if (ei < 0)
			return;       /* (the original writes through a NULL entry here: a sixth UNI — not copied) */
		g_r.e[ei].key = inst;
	}
	{
		/*@ the VID's slot takes the mode; else the free slot (VID 0, mode 0) the original's loop picks (@0x4b7b64-0x4b7bec): its
		 * candidate is the first free index past 0 when there is one, else 0 — and slot 0 when none is free */
		u32 cand = 0;
		for (u32 i = 0; i < ALU_SLOTS; i++) {
			u32 c = cand ? cand : i;
			if (g_r.e[ei].s[i].vid == vid) {
				g_r.e[ei].s[i].mode = flags & 3u;
				return;
			}
			if (g_r.e[ei].s[i].vid == 0 && g_r.e[ei].s[i].mode == 0)
				cand = c;
		}
		g_r.e[ei].s[cand].vid = vid;
		g_r.e[ei].s[cand].mode = flags & 3u;
	}
}

u8 omcid_alu_tx_mode(const struct mib *mib, u16 inst, u16 vid)
{
	int ei = rows_of(mib) ? entry_of(inst) : -1;
	if (ei < 0 || vid == 0)   /*@ (MCVid 0 never matches: @0x4b3e58) */
		return 0;
	for (u32 i = 0; i < ALU_SLOTS; i++)
		if (g_r.e[ei].s[i].vid == vid)
			return g_r.e[ei].s[i].mode;
	return 0;
}

static bool attr_u16(const struct me *m, u8 n, u16 *v)
{
	const struct me_attr *a = m && m->cls ? omci_tbl_attr(m->cls, n) : NULL;
	if (!a || a->size < 2u)
		return false;
	*v = get_be16(m->data + a->offset);
	return true;
}

static bool attr_u8(const struct me *m, u8 n, u8 *v)
{
	const struct me_attr *a = m && m->cls ? omci_tbl_attr(m->cls, n) : NULL;
	if (!a || a->size < 1u)
		return false;
	*v = m->data[a->offset];
	return true;
}

u8 omcid_alu_mc_tags(struct mib *mib, u16 sub, u8 *us_ctrl, u8 *ds_ctrl, u16 *ds_tci, u16 *us_inst, u16 *ds_inst)
{
	struct me *bp, *uni;
	u16 tp, mcvid;
	u8 pbit, tx;
	if (!mib || !omcid_alu40())
		return 0;
	/*@ the subscriber's bridge port (ME 47 of its instance, @0x4b3d44) -> its TP pointer -> the UNI's 65297 (@0x4b3da0) */
	if (!(bp = mib_me_find(mib, 47, sub)) || !attr_u16(bp, 4, &tp) || !(uni = mib_me_find(mib, ALU_UNI_SM, tp)) ||
	    !attr_u16(uni, 3, &mcvid) || !attr_u8(uni, 4, &pbit))
		return 0;
	*us_ctrl = 0;             /*@ (@0x4b3ea8: the upstream mode 0 — 309.5's "pass" code, table 0x5354f8[0]) */
	if (us_inst)
		*us_inst = tp;
	tx = omcid_alu_tx_mode(mib, tp, mcvid);
	switch (tx) {
	case 1:                   /*@ strip: mode 3, 309.16 control 1 (@0x4b3eb4); the TCI as it was */
		*ds_ctrl = 1;
		break;
	case 2:
		if (mcvid == ALU_MCVID_ANY) {
			*ds_ctrl = 0;     /*@ mode 7: 309.16 control 0's code (@0x4b3edc; 309's own @0x429ffc); the TCI as it was */
		} else if (pbit == ALU_PBIT_NONE) {
			*ds_ctrl = 4;     /*@ mode 5, the VID MCVid: 309.16 control 4 (@0x4b3ef4) */
			*ds_tci = mcvid;
		} else {
			*ds_ctrl = 3;     /*@ mode 4, the TCI (MCPbit << 13) + MCVid stored in 16 bits: 309.16 control 3 (@0x4b3f08) */
			*ds_tci = (u16)(((u32)pbit << 13) + mcvid);
		}
		break;
	case 3:
		*ds_ctrl = pbit == ALU_PBIT_NONE ? 4u : 3u;   /*@ mode 5 with VID 0 (@0x4b3f3c), else mode 4, the TCI MCPbit << 13 */
		*ds_tci = pbit == ALU_PBIT_NONE ? 0u : (u16)((u32)pbit << 13);
		break;
	default:                  /*@ no row for MCVid: 309.16's downstream stands (@0x4b3f24) */
		return OMCID_ALU_US;
	}
	if (ds_inst)
		*ds_inst = tp;
	return OMCID_ALU_US | OMCID_ALU_DS;
}

void omcid_alu_olt_set(struct omci_ctx *ctx, struct mib *mib, const struct me *me, u16 mask)
{
	if (!mib || !me || (me->class_id != ALU_UNI_SM && me->class_id != ALU_DS_TAG) || !omcid_alu40())
		return;
	if (me->class_id == ALU_DS_TAG) {
		const struct me_attr *a = me->cls ? omci_tbl_attr(me->cls, 2) : NULL;
		/* (attribute 1 alone: the original re-applies on a change of it, and nothing of the multicast record reads it) */
		if (!(mask & omci_attr_bit(2)) || !a || a->size < 4u)
			return;
		row_take(mib, me->instance, me->data + a->offset);   /* (the row the table framework's Set left in the image) */
	}
	for (struct me *m = mib_me_next(mib, 310, NULL); m; m = mib_me_next(mib, 310, m))
		(void)omci_mcast_msc_retag(ctx, mib, m->instance);
}
