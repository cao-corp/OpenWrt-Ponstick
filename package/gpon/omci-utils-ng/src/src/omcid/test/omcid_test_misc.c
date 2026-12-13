/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_test_misc.c — the misc group's tests (TASKS #375): ME 47's children 48/49/50/79, 158, 290, 298, 301, 302-305,
 * 349, 65530 (port_scoping/omcid_build/SPEC_misc_classes.md). Each test builds its own ctx + MIB; the driver is the
 * shared capture shim (omcid_test.c cap_issue: records every ioctl's REQUEST bytes, keeps GPE table rows when cap.fake)
 * wrapped by misc_issue below, which also answers the ioctls only this group issues (MAC filter ADD/DELETE replies, the
 * short-forward MAC table READ, AGE_GET) and can fail a chosen ioctl. */
#include "omcid_config.h"
#include "omcid_test.h"
#include "omcid_oltreq.h"
#include "omcid_misc.h"
#include "omcid_table.h"   /* the shared copy store (omci_tbl_copy_reset / omci_tbl_clock_set) */ /*@ W878 */
#include "crc32/crc32.h"   /* an extended request's MIC */ /*@ W878 */
#include "str/str.h"
#include <string.h>

/* ------------------------------------------------------------------------------------------------- the shim -- */
static struct misc_shim {
	u32 next_list;            /* MAC_FILTER_ADD with index -1 answers this, then ++ */
	u32 del_reply;            /* MAC_FILTER_DELETE answers this ... */
	bool del_echo;            /* ... or echoes its input index */
	u32 fail_cmd;             /* fail this ioctl (0 = none) ... */
	u32 fail_skip;            /* ... after letting this many through ... */
	int fail_rc;              /* ... with this code */
	struct sfm { bool used; u32 data[8]; u32 age; } sfm[OMCID_BRIDGE_TABLE_ROWS];
	u32 reads, ages;
} shim;

static void shim_reset(void)
{
	memset(&shim, 0, sizeof shim);
	shim.next_list = 7;
	shim.del_echo = true;
}

static int misc_issue(struct omci_ctx *ctx, u32 cmd, void *data, u32 size)
{
	int rc = cap_issue(ctx, cmd, data, size);
	if (shim.fail_cmd && cmd == shim.fail_cmd) {
		if (!shim.fail_skip)
			return shim.fail_rc;
		shim.fail_skip--;
	}
	if (cmd == OMCID_IOC_GPE_MAC_FILTER_ADD) {
		struct gpe_mac_filter_io *io = (struct gpe_mac_filter_io *)data;
		if (io->index == 0xffffffffu)
			io->index = shim.next_list++;
	} else if (cmd == OMCID_IOC_GPE_MAC_FILTER_DELETE) {
		struct gpe_mac_filter_io *io = (struct gpe_mac_filter_io *)data;
		if (!shim.del_echo)
			io->index = shim.del_reply;
	} else if (cmd == OMCID_IOC_GPE_TABLE_ENTRY_READ) {
		struct gpe_table_entry *e = (struct gpe_table_entry *)data;
		shim.reads++;
		if (e->index < OMCID_BRIDGE_TABLE_ROWS && shim.sfm[e->index].used)
			memcpy(e->data, shim.sfm[e->index].data, sizeof e->data);
		else
			memset(e->data, 0, sizeof e->data);
	} else if (cmd == OMCID_IOC_GPE_AGE_GET) {
		struct gpe_table_entry *e = (struct gpe_table_entry *)data;
		u32 i = e->index;
		shim.ages++;
		e->id = 0;                                                   /* ticks */
		e->instance = i < OMCID_BRIDGE_TABLE_ROWS ? shim.sfm[i].age : 0;   /* age */
	}
	return rc;
}

/* a short-forward MAC row (table 10) the READ answers */
static void sfm_row(u32 i, u32 bridge, u32 bp, bool valid, u32 key, bool dyn, const u8 mac[6], u32 age)
{
	struct gpe_table_entry e;
	memset(&e, 0, sizeof e);
	gte_set(&e, SFM_MAC_LOW, (u32)mac[2] << 24 | (u32)mac[3] << 16 | (u32)mac[4] << 8 | mac[5]);
	gte_set(&e, SFM_MAC_HIGH, (u32)mac[0] << 8 | mac[1]);
	gte_set(&e, SFM_BRIDGE_INDEX, bridge);
	gte_set(&e, SFM_KEY_CODE, key);
	gte_set(&e, SFM_BRIDGE_PORT_INDEX, bp);
	gte_set(&e, SFM_DYNAMIC_EN, dyn);
	gte_set(&e, SFM_VALID, valid);
	shim.sfm[i].used = true;
	memcpy(shim.sfm[i].data, e.data, sizeof e.data);
	shim.sfm[i].age = age;
}

/* 45 bridge 1 + GEM IWTP 5 (gpix 9) + 47 0x0101 on it (bridge port 0, flooding slot 4) */
static void misc_port(struct omci_ctx *ctx, struct mib *mib, struct cap *cap)
{
	u8 rsp[OMCI_FRAME_MAX], c[32];
	struct omci_msg r;
	mib_init(mib);
	cap_ctx(ctx, mib, cap);
	cap->fake = true;
	ctx->dev_issue = misc_issue;
	shim_reset();
	mk_gem_pair(ctx, mib, cap, 5, 0x0140, 9);
	msbp_content(c, 1, 1, 0, 0, 0);
	xfer(ctx, mib, 0x900, OMCI_ACT_CREATE, 45, 1, c, 17, rsp, &r);
	mbpcd_content(c, 1, 5, 5, 0);
	xfer(ctx, mib, 0x901, OMCI_ACT_CREATE, 47, 0x0101, c, 14, rsp, &r);
}

static u32 count_cmd(const struct cap *c, u32 cmd)
{
	u32 n = 0;
	for (u32 i = 0; i < c->n; i++)
		n += c->ev[i].cmd == cmd;
	return n;
}

/* Get of one attribute mask */
static int get(struct omci_ctx *ctx, struct mib *mib, u16 cls, u16 inst, u16 mask, u8 *rsp, struct omci_msg *r)
{
	u8 c[2];
	set_be16(c, mask);
	return xfer(ctx, mib, 0x77, OMCI_ACT_GET, cls, inst, c, 2, rsp, r);
}

static int get_next(struct omci_ctx *ctx, struct mib *mib, u16 cls, u16 inst, u16 mask, u16 seq, u8 *rsp,
		    struct omci_msg *r)
{
	u8 c[4];
	set_be16(c, mask);
	set_be16(c + 2, seq);
	return xfer(ctx, mib, 0x78, OMCI_ACT_GET_NEXT, cls, inst, c, 4, rsp, r);
}


/* ======================================================================================== the registry ====== */
static void t_misc_registry(void)
{
	static const u16 mine[] = { 48, 49, 50, 79, 158, 290, 298, 301, 302, 303, 304, 305, 349, 65530 };
	static struct mib m;
	for (u32 i = 0; i < ARRAY_LEN(mine); i++)
		expect(omci_me_class_find(mine[i]) != NULL, "misc registry: a misc class resolves");
	mib_init(&m);
	for (u32 i = 0; i < ARRAY_LEN(mine); i++) {
		const struct me_class *c = mib_class_lookup(&m, mine[i]);
		u32 sum = 0;
		for (u8 a = 0; c && a < c->nattr; a++) {
			sum += c->attrs[a].size;
			expect(c->attrs[a].number == a + 1 && (a == 0 || c->attrs[a].offset == c->attrs[a - 1].offset +
								  c->attrs[a - 1].size),
			       "misc registry: attributes numbered 1.. with cumulative offsets");
		}
		expect(c && sum == c->data_size, "misc registry: attribute sizes sum to the record's data_size");
	}
	expect(mib_me_find(&m, 158, 0) == NULL && mib_me_find(&m, 65530, 0) == NULL,
	       "misc registry: no default instance (the MIB template creates 158 / 65530)");
}

/* ============================================================== ME 47's children: create + the Delete teardown == */
static void t_misc_bp_children(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	static struct cap cap;
	u8 rsp[OMCI_FRAME_MAX], c[32];
	struct omci_msg r;
	const struct gpe_mac_mc_port_modify *m;
	u8 ds0;

	misc_port(&ctx, &mib, &cap);
	expect(mib_me_find(&mib, 47, 0x0101) && mib_me_find(&mib, 79, 0x0101) && mib_me_find(&mib, 48, 0x0101) &&
	       mib_me_find(&mib, 49, 0x0101) && mib_me_find(&mib, 50, 0x0101),
	       "47 Create made its four children 79/48/49/50 (stock2 @0x41a49a-0x41a4e2)");
	/* the create added no ioctl: the same 56 as the bridge group's t_bridge_47_gem (22 + flooding_modify's 34 well-known
	 * multicast adds, stock2 0x44445e-0x444572) */
	mbpcd_content(c, 1, 5, 5, 0);
	cap.n = cap.total = 0;
	ds0 = mib_data_sync_get(&mib);
	expect(xfer(&ctx, &mib, 0x902, OMCI_ACT_CREATE, 47, 0x0102, c, 14, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
	       cap.total == 56 && mib_me_find(&mib, 79, 0x0102), "a second 47 Create: still 56 ioctls (children are ioctl-free)");
	expect(mib_data_sync_get(&mib) == (u8)(ds0 + 1), "the 47 Create bumped the data-sync once (the children do not)");

	/* the MIB upload carries the children, without their table attributes */
	{
		u32 n = mib_copy_latch(&mib), hit49 = 0;
		for (u32 i = 0; i < n; i++) {
			const struct mib_copy_entry *e = mib_copy_at(&mib, i);
			if (e->class_id == 49 || e->class_id == 50)
				hit49 += e->attr_mask == 0 && e->nvalues == 0;
		}
		expect(hit49 == 4, "MIB upload: 49 / 50 (x2 ports) listed with no attribute (table attributes not uploaded)");
	}

	/* a child that already exists fails the 47 Create, which rolls back what it made */
	expect(mib_me_create(&mib, 49, 0x0103, NULL) != NULL, "test: a stray 49 0x0103");
	mbpcd_content(c, 1, 5, 5, 0);
	expect(xfer(&ctx, &mib, 0x903, OMCI_ACT_CREATE, 47, 0x0103, c, 14, rsp, &r) == 0 &&
	       r.content[0] != OMCI_MR_OK && !mib_me_find(&mib, 47, 0x0103) && !mib_me_find(&mib, 79, 0x0103) &&
	       !mib_me_find(&mib, 48, 0x0103), "47 Create with a child already present -> fails, 79/48 rolled back");
	(void)mib_me_delete(&mib, 49, 0x0103);

	/* Delete 47 0x0101: the children go first — 79's destroy = update(all 0) through the driver, then the port's own */
	cap.n = cap.total = 0;
	expect(xfer(&ctx, &mib, 0x904, OMCI_ACT_DELETE, 47, 0x0101, NULL, 0, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK,
	       "47 Delete -> result 0");
	expect(!mib_me_find(&mib, 79, 0x0101) && !mib_me_find(&mib, 48, 0x0101) && !mib_me_find(&mib, 49, 0x0101) &&
	       !mib_me_find(&mib, 50, 0x0101), "47 Delete removed 79/48/49/50");
	expect(cap.total == 10, "47 Delete: 5 ioctls for 79's destroy + the port's 5");
	expect(cap.ev[0].cmd == OMCID_IOC_GPE_TABLE_ENTRY_GET && ev_tbl(&cap, 0)->id == OMCID_GPE_TBL_BRIDGE_PORT &&
	       ev_tbl(&cap, 0)->index == 0, "79 destroy: [0] the bridge-port row (its bridge, @0x444934)");
	expect(cap.ev[1].cmd == OMCID_IOC_GPE_TABLE_ENTRY_GET && ev_tbl(&cap, 1)->id == OMCID_GPE_TBL_BRIDGE,
	       "79 destroy: [1] the bridge row (bridge_get)");
	m = (const struct gpe_mac_mc_port_modify *)cap.ev[2].buf;
	expect(cap.ev[2].cmd == OMCID_IOC_GPE_SHORT_FWD_MAC_MC_PORT_MODIFY && cap.ev[2].size == 26 &&
	       m->bridge_index == 0 && m->port_map_index == 4 && m->port_add == 1 && m->fid == 0 && m->igmp == 0 &&
	       m->mc_mac[0] == 3 && m->mc_mac[5] == 1 && m->mc_mac[1] == 0,
	       "79 destroy: [2] MC_PORT_MODIFY {bridge 0, slot 4, port_add 1 (NetBEUI 0), fid 0, igmp 0, 03:00:00:00:00:01}");
	expect(cap.ev[3].cmd == OMCID_IOC_GPE_TABLE_ENTRY_GET && cap.ev[4].cmd == OMCID_IOC_GPE_TABLE_ENTRY_SET &&
	       gte_get(ev_tbl(&cap, 4), BP_EGRESS_FILTER_MASK) == 0, "79 destroy: [3,4] egress filter mask RMW to 0");
	expect(cap.ev[9].cmd == OMCID_IOC_GPE_TABLE_ENTRY_SET && rowget(&cap, OMCID_GPE_TBL_BRIDGE_PORT, 0, BP_VALID) == 0,
	       "then the bridge group's destroy (row zeroed last)");
}

/* ======================================================================= 79 filter preassign table ========= */
static void t_misc_79(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	static struct cap cap;
	u8 rsp[OMCI_FRAME_MAX], c[32];
	struct omci_msg r;
	struct fake_row *row;
	const struct gpe_mac_mc_port_modify *m;
	u32 idx;

	misc_port(&ctx, &mib, &cap);
	row = fake_row(&cap, OMCID_GPE_TBL_BRIDGE_PORT, 0, false);
	expect(row != NULL, "test: the bridge-port row exists");
	row->data[1] |= 0x3ffu << 16 | 5u << 26;   /* egress_filter_mask all on, dscp_table_pointer 5 */

	/* Set attr 1 (IPv4 MC) + attr 6 (NetBEUI) = filter */
	set_be16(c, 0x8400); c[2] = 1; c[3] = 1;
	cap.n = cap.total = 0;
	expect(xfer(&ctx, &mib, 0x910, OMCI_ACT_SET, 79, 0x0101, c, 4, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK,
	       "79 Set -> result 0");
	expect(cap.total == 5, "79 Set: bp row, bridge row, MC modify, bp row RMW");
	m = (const struct gpe_mac_mc_port_modify *)cap.ev[2].buf;
	expect(cap.ev[2].cmd == OMCID_IOC_GPE_SHORT_FWD_MAC_MC_PORT_MODIFY && m->port_add == 0 && m->port_map_index == 4,
	       "NetBEUI filtering 1 -> port_add 0 (the port leaves the NetBIOS entry)");
	expect(rowget(&cap, OMCID_GPE_TBL_BRIDGE_PORT, 0, BP_EGRESS_FILTER_MASK) == 0x102u,
	       "egress mask: bit 1 (IPv4 MC) + bit 8 (NetBEUI) set, the other 8 cleared");
	expect(rowget(&cap, OMCID_GPE_TBL_BRIDGE_PORT, 0, 1, 26, 0x7u) == 5, "the 6 bits above the mask kept (dscp ptr 5)");

	/*@ every attribute -> its bit (@0x48d840) */
	set_be16(c, 0xffc0);
	for (u32 i = 0; i < 10; i++)
		c[2 + i] = 1;
	xfer(&ctx, &mib, 0x911, OMCI_ACT_SET, 79, 0x0101, c, 12, rsp, &r);
	expect(rowget(&cap, OMCID_GPE_TBL_BRIDGE_PORT, 0, BP_EGRESS_FILTER_MASK) == 0x3ffu, "all ten filter -> mask 0x3ff");
	set_be16(c, 0x1000); c[2] = 0;   /* attr 4 RARP forward -> bit 7 cleared */
	xfer(&ctx, &mib, 0x912, OMCI_ACT_SET, 79, 0x0101, c, 3, rsp, &r);
	expect(rowget(&cap, OMCID_GPE_TBL_BRIDGE_PORT, 0, BP_EGRESS_FILTER_MASK) == 0x37fu, "RARP forward -> bit 7 cleared");
	set_be16(c, 0x0040); c[2] = 0;   /* attr 10 PPPoE -> bit 3 */
	xfer(&ctx, &mib, 0x913, OMCI_ACT_SET, 79, 0x0101, c, 3, rsp, &r);
	expect(rowget(&cap, OMCID_GPE_TBL_BRIDGE_PORT, 0, BP_EGRESS_FILTER_MASK) == 0x377u, "PPPoE forward -> bit 3 cleared");

	/* the port not in any flooding slot: no MC modify, the mask still written */
	{
		struct fake_row *br = fake_row(&cap, OMCID_GPE_TBL_BRIDGE, 0, false);
		br->data[6] &= ~(0xffffu << 16);   /* flooding off everywhere */
	}
	set_be16(c, 0x0400); c[2] = 0;
	cap.n = cap.total = 0;
	expect(xfer(&ctx, &mib, 0x914, OMCI_ACT_SET, 79, 0x0101, c, 3, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
	       cap.total == 4 && count_cmd(&cap, OMCID_IOC_GPE_SHORT_FWD_MAC_MC_PORT_MODIFY) == 0 &&
	       rowget(&cap, OMCID_GPE_TBL_BRIDGE_PORT, 0, BP_EGRESS_FILTER_MASK) == 0x277u,
	       "no flooding slot: no MC modify (debug only), the mask leg still runs");

	/* an MC modify failure is returned and the mask leg skipped */
	{
		struct fake_row *br = fake_row(&cap, OMCID_GPE_TBL_BRIDGE, 0, false);
		br->data[6] |= 1u << (16 + 4);
	}
	shim.fail_cmd = OMCID_IOC_GPE_SHORT_FWD_MAC_MC_PORT_MODIFY;
	shim.fail_rc = -5;
	set_be16(c, 0x8000); c[2] = 0;
	cap.n = cap.total = 0;
	/* a failed update: stock2's Set core answers 3 with the whole Set mask and leaves the MIB unchanged (0x42a03a-0x42a04a) */
	expect(xfer(&ctx, &mib, 0x915, OMCI_ACT_SET, 79, 0x0101, c, 3, rsp, &r) == 0 && r.content[0] == OMCI_MR_PARAM_ERR &&
	       get_be16(r.content + 3) == 0x8000 &&
	       cap.total == 3 && rowget(&cap, OMCID_GPE_TBL_BRIDGE_PORT, 0, BP_EGRESS_FILTER_MASK) == 0x277u,
	       "MC modify fails -> 3 + exec 0x8000, the mask untouched");
	shim.fail_cmd = 0;

	/* the port unmapped: -1 before any ioctl */
	expect(omci_map_index_get(&ctx, OMCI_MAP_MACBRIDGEPORT, 0x0101, &idx) == 0 &&
	       omci_map_id_remove(&ctx, OMCI_MAP_MACBRIDGEPORT, 0x0101) == 0, "test: unmap the port");
	cap.n = cap.total = 0;
	expect(xfer(&ctx, &mib, 0x916, OMCI_ACT_SET, 79, 0x0101, c, 3, rsp, &r) == 0 && r.content[0] == OMCI_MR_PARAM_ERR &&
	       cap.total == 0, "79 Set on an unmapped port -> 3 (failed update), no ioctl");
	/*@ Get answers the stored attributes — the two FAILED Sets of attr 1 (0x915, 0x916) stored nothing: stock2's
	 * me_data_write stores the image only after a successful update (DATA: the update's error returns @0x40b0ec, before the
	 * memcpy @0x40b10c; 2026-10-14, the command pipe's harness found a refused write left behind), so attr 1 is still 1 */
	expect(get(&ctx, &mib, 79, 0x0101, 0xffc0, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK && r.content[3] == 1 &&
	       r.content[3 + 5] == 0 && r.content[3 + 9] == 0, "79 Get: the stored filters (a failed Set stored nothing)");
}

/* =========================================================================== 49 MAC filter table data ====== */
static void mf_entry(u8 *c, u8 idx, u8 fb, u8 last)
{
	set_be16(c, 0x8000);
	c[2] = idx; c[3] = fb;
	c[4] = 0x00; c[5] = 0x11; c[6] = 0x22; c[7] = 0x33; c[8] = 0x44; c[9] = last;
}

static void t_misc_49(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	static struct cap cap;
	u8 rsp[OMCI_FRAME_MAX], c[32];
	struct omci_msg r;
	const struct gpe_mac_filter_io *io;

	misc_port(&ctx, &mib, &cap);
	/* add a DA forward entry: a new list (-1) -> 7, assigned DA pointer 7 mode 3 */
	mf_entry(c, 1, 0x80, 0x01);
	cap.n = cap.total = 0;
	expect(xfer(&ctx, &mib, 0x920, OMCI_ACT_SET, 49, 0x0101, c, 10, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK,
	       "49 Set add (DA, forward) -> result 0");
	io = (const struct gpe_mac_filter_io *)cap.ev[0].buf;
	expect(cap.total == 3 && cap.ev[0].cmd == OMCID_IOC_GPE_MAC_FILTER_ADD && cap.ev[0].size == 10 &&
	       io->index == 0xffffffffu && io->mac[0] == 0x00 && io->mac[1] == 0x11 && io->mac[5] == 0x01,
	       "MAC_FILTER_ADD {-1, mac} (data_sz 10)");
	expect(rowget(&cap, OMCID_GPE_TBL_BRIDGE_PORT, 0, BP_DA_FILTER_POINTER) == 7 &&
	       rowget(&cap, OMCID_GPE_TBL_BRIDGE_PORT, 0, BP_DA_FILTER_MODE) == 3 &&
	       rowget(&cap, OMCID_GPE_TBL_BRIDGE_PORT, 0, BP_SA_FILTER_MODE) == 0, "assign: DA pointer 7, mode 3 (forward)");
	/* a second DA entry joins list 7: no assign */
	mf_entry(c, 2, 0x81, 0x02);
	cap.n = cap.total = 0;
	expect(xfer(&ctx, &mib, 0x921, OMCI_ACT_SET, 49, 0x0101, c, 10, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
	       cap.total == 1 && ((const struct gpe_mac_filter_io *)cap.ev[0].buf)->index == 7,
	       "second DA entry: ADD {7, mac}, the list id unchanged -> no assign");
	/* an SA filter entry: list -1 -> 8, SA pointer 8 mode 2 */
	mf_entry(c, 3, 0x83, 0x03);
	xfer(&ctx, &mib, 0x922, OMCI_ACT_SET, 49, 0x0101, c, 10, rsp, &r);
	expect(r.content[0] == OMCI_MR_OK && rowget(&cap, OMCID_GPE_TBL_BRIDGE_PORT, 0, BP_SA_FILTER_POINTER) == 8 &&
	       rowget(&cap, OMCID_GPE_TBL_BRIDGE_PORT, 0, BP_SA_FILTER_MODE) == 2, "SA filter entry: SA pointer 8, mode 2");
	/* Get: size 24; Get-Next: the three rows in insertion order */
	expect(get(&ctx, &mib, 49, 0x0101, 0x8000, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
	       get_be16(r.content + 1) == 0x8000 && get_be32(r.content + 3) == 24, "49 Get: table size 24");
	expect(get_next(&ctx, &mib, 49, 0x0101, 0x8000, 0, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
	       get_be16(r.content + 1) == 0x8000 && r.content[3] == 1 && r.content[4] == 0x80 && r.content[10] == 0x01 &&
	       r.content[11] == 2 && r.content[12] == 0x81 && r.content[19] == 3 && r.content[20] == 0x83 &&
	       r.content[26] == 0x03 && r.content[27] == 0, "49 Get-Next 0: rows 1, 2, 3 (8 B each) then zero padding");
	expect(get_next(&ctx, &mib, 49, 0x0101, 0x8000, 1, rsp, &r) == 0 && r.content[0] == OMCI_MR_PARAM_ERR,
	       "49 Get-Next past the end -> PARAM_ERR");
	expect(get_next(&ctx, &mib, 49, 0x0101, 0xC000, 0, rsp, &r) == 0 && r.content[0] == OMCI_MR_PARAM_ERR,
	       "49 Get-Next with two attributes -> PARAM_ERR");
	/* overwrite index 1 (same index): DELETE from list 7, then ADD */
	mf_entry(c, 1, 0x80, 0x09);
	cap.n = cap.total = 0;
	xfer(&ctx, &mib, 0x923, OMCI_ACT_SET, 49, 0x0101, c, 10, rsp, &r);
	io = (const struct gpe_mac_filter_io *)cap.ev[0].buf;
	expect(r.content[0] == OMCI_MR_OK && cap.ev[0].cmd == OMCID_IOC_GPE_MAC_FILTER_DELETE && io->index == 7 &&
	       io->mac[5] == 0x01 && cap.ev[1].cmd == OMCID_IOC_GPE_MAC_FILTER_ADD &&
	       ((const struct gpe_mac_filter_io *)cap.ev[1].buf)->index == 7,
	       "same index: the old row DELETEd {7, old mac}, the new one ADDed to list 7");
	get(&ctx, &mib, 49, 0x0101, 0x8000, rsp, &r);
	get_next(&ctx, &mib, 49, 0x0101, 0x8000, 0, rsp, &r);
	expect(r.content[3] == 2 && r.content[11] == 3 && r.content[19] == 1 && r.content[26] == 0x09,
	       "the overwritten row moved to the list tail (stock removes + appends)");
	/* delete index 2 (fb 0): DELETE {7}; the driver says the list is gone -> pointer 0 mode 0 */
	shim.del_echo = false;
	shim.del_reply = 0xffffffffu;
	mf_entry(c, 2, 0x00, 0x02);
	xfer(&ctx, &mib, 0x924, OMCI_ACT_SET, 49, 0x0101, c, 10, rsp, &r);
	expect(r.content[0] == OMCI_MR_OK && rowget(&cap, OMCID_GPE_TBL_BRIDGE_PORT, 0, BP_DA_FILTER_POINTER) == 0 &&
	       rowget(&cap, OMCID_GPE_TBL_BRIDGE_PORT, 0, BP_DA_FILTER_MODE) == 0,
	       "delete, list gone (-1) -> DA pointer 0, mode 0");
	shim.del_echo = true;
	/* errors: invalid filter byte, a delete of a missing index, a forward/filter-only byte (no add bit) on a missing index */
	mf_entry(c, 9, 0xC0, 0);
	/*@ every me_update error answers 3 + the WHOLE Set mask as the execution mask (TASKS #630, stock2's Set core
	 * @0x42a032-0x42a03e); until #630 these answered 1 + exec 0 */
	expect(xfer(&ctx, &mib, 0x925, OMCI_ACT_SET, 49, 0x0101, c, 10, rsp, &r) == 0 && r.content[0] == OMCI_MR_PARAM_ERR &&
	       get_be16(r.content + 1) == 0 && get_be16(r.content + 3) == 0x8000,
	       "filter byte 0xC0 (add + clear) -> 3 + exec 0x8000 (stock -14 @0x41af1a)");
	mf_entry(c, 9, 0x00, 0);
	expect(xfer(&ctx, &mib, 0x926, OMCI_ACT_SET, 49, 0x0101, c, 10, rsp, &r) == 0 && r.content[0] == OMCI_MR_PARAM_ERR &&
	       get_be16(r.content + 3) == 0x8000, "delete of a missing index -> 3 + exec 0x8000 (\"entry not found\" -14)");
	/* the r605 frame (k347/k405): an all-zero row = a delete of index 0, which does not exist */
	memset(c, 0, sizeof c);
	set_be16(c, 0x8000);
	expect(xfer(&ctx, &mib, 0x930, OMCI_ACT_SET, 49, 0x0101, c, 10, rsp, &r) == 0 && r.content[0] == OMCI_MR_PARAM_ERR &&
	       get_be16(r.content + 1) == 0 && get_be16(r.content + 3) == 0x8000,
	       "all-zero row (delete of absent index 0) -> 3 + exec 0x8000 (TASKS #630, r605 k347/k405)");
	mf_entry(c, 9, 0x01, 0);
	cap.n = cap.total = 0;
	expect(xfer(&ctx, &mib, 0x927, OMCI_ACT_SET, 49, 0x0101, c, 10, rsp, &r) == 0 && r.content[0] == OMCI_MR_PARAM_ERR &&
	       get_be16(r.content + 3) == 0x8000 && cap.total == 0,
	       "fb 0x01 on a missing index -> 3 + exec 0x8000, no ioctl (stock2 tests fb & 0xC0 @0x41af72, TASKS #630)");
	/* a driver failure on ADD -> 3 + exec 0x8000, nothing added */
	shim.fail_cmd = OMCID_IOC_GPE_MAC_FILTER_ADD;
	shim.fail_rc = -1;
	mf_entry(c, 5, 0x80, 0x05);
	expect(xfer(&ctx, &mib, 0x928, OMCI_ACT_SET, 49, 0x0101, c, 10, rsp, &r) == 0 && r.content[0] == OMCI_MR_PARAM_ERR &&
	       get_be16(r.content + 3) == 0x8000, "ADD fails -> 3 + exec 0x8000 (stock -13 \"Can't add table entry\")");
	shim.fail_cmd = 0;
	get(&ctx, &mib, 49, 0x0101, 0x8000, rsp, &r);
	expect(get_be32(r.content + 3) == 16, "after it: two rows (3 and 1)");
	/* clear all (fb 0x40): each row DELETEd in list order */
	mf_entry(c, 0, 0x40, 0);
	cap.n = cap.total = 0;
	xfer(&ctx, &mib, 0x929, OMCI_ACT_SET, 49, 0x0101, c, 10, rsp, &r);
	expect(r.content[0] == OMCI_MR_OK && count_cmd(&cap, OMCID_IOC_GPE_MAC_FILTER_DELETE) == 2 &&
	       ((const struct gpe_mac_filter_io *)cap.ev[0].buf)->index == 8, "clear all: both rows DELETEd, SA row first");
	get(&ctx, &mib, 49, 0x0101, 0x8000, rsp, &r);
	expect(get_be32(r.content + 3) == 0, "after clear all: empty");
	/* 47 Delete with a row left: the teardown clears it through the driver */
	mf_entry(c, 4, 0x80, 0x04);
	xfer(&ctx, &mib, 0x92a, OMCI_ACT_SET, 49, 0x0101, c, 10, rsp, &r);
	cap.n = cap.total = 0;
	xfer(&ctx, &mib, 0x92b, OMCI_ACT_DELETE, 47, 0x0101, NULL, 0, rsp, &r);
	expect(r.content[0] == OMCI_MR_OK && count_cmd(&cap, OMCID_IOC_GPE_MAC_FILTER_DELETE) == 1,
	       "47 Delete: 49's leftover row DELETEd (49 shutdown = clear all)");
	/* a 49 with no ME 47 (stock reads the bridge from it) -> the Set fails */
	expect(mib_me_create(&mib, 49, 0x0555, NULL) != NULL, "test: a lone 49");
	mf_entry(c, 1, 0x80, 0x01);
	expect(xfer(&ctx, &mib, 0x92c, OMCI_ACT_SET, 49, 0x0555, c, 10, rsp, &r) == 0 && r.content[0] == OMCI_MR_PARAM_ERR &&
	       get_be16(r.content + 3) == 0x8000, "49 Set without its ME 47 -> 3 + exec 0x8000 (mib_me_find's error)");
}

/* ========================================================================== 50 bridge table data ============ */
static void t_misc_50(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	static struct cap cap;
	u8 rsp[OMCI_FRAME_MAX];
	struct omci_msg r;
	static const u8 mac_a[6] = { 0x00, 0x11, 0x22, 0x33, 0x44, 0x55 };
	static const u8 mac_b[6] = { 0x02, 0xaa, 0xbb, 0xcc, 0xdd, 0xee };
	static const u8 stp[6] = { 0x01, 0x80, 0xc2, 0x00, 0x00, 0x00 };

	misc_port(&ctx, &mib, &cap);
	sfm_row(3, 0, 0, true, 0, true, mac_a, 77);      /* kept: dynamic, age 77 */
	sfm_row(5, 1, 0, true, 0, true, mac_b, 1);       /* another bridge */
	sfm_row(6, 0, 1, true, 0, true, mac_b, 1);       /* another port */
	sfm_row(7, 0, 0, true, 0, true, stp, 1);         /* a well-known MAC */
	sfm_row(8, 0, 0, false, 0, true, mac_b, 1);      /* not valid */
	sfm_row(9, 0, 0, true, 4, true, mac_b, 1);       /* key code 4 */
	sfm_row(10, 0, 0, true, 6, true, mac_b, 1);      /* key code 6: (6 & 0xd) == 4 */
	sfm_row(11, 0, 0, true, 2, false, mac_b, 5000);  /* kept: static, age capped 4095 */
	cap.n = cap.total = 0;
	expect(get(&ctx, &mib, 50, 0x0101, 0x8000, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
	       get_be32(r.content + 3) == 16, "50 Get: two rows kept -> size 16");
	expect(shim.reads == 1024 && shim.ages == 2, "the walk: 1024 READs, an AGE_GET per kept row");
	expect(cap.ev[0].cmd == OMCID_IOC_GPE_TABLE_ENTRY_READ && ev_tbl(&cap, 0)->id == OMCID_GPE_TBL_SHORT_FWD_MAC &&
	       ev_tbl(&cap, 0)->instance == 1 && ev_tbl(&cap, 0)->index == 0, "READ {id 10, instance 1, index 0}");
	{
		bool lens = true;
		for (u32 i = 0; i < cap.n; i++)
			lens &= cap.ev[i].cmd != OMCID_IOC_GPE_TABLE_ENTRY_READ || cap.ev[i].size == 32u;
		for (u32 i = 0; i < cap.n; i++)
			lens &= cap.ev[i].cmd != OMCID_IOC_GPE_AGE_GET || cap.ev[i].size == 84u;
		expect(lens, "w878 copies: the walk's READ exchanges 32 B (stock2 `li v0,32` @0x43c04c), AGE_GET 84 (@0x43c18e)");
	}
	expect(get_next(&ctx, &mib, 50, 0x0101, 0x8000, 0, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
	       get_be16(r.content + 3) == (77u << 4 | 4u) && memcmp(r.content + 5, mac_a, 6) == 0 &&
	       get_be16(r.content + 11) == (4095u << 4) && memcmp(r.content + 13, mac_b, 6) == 0,
	       "rows: {age 77 << 4 | dynamic 4, mac A}, {4095 << 4 | static, mac B}");
	expect((get_be16(r.content + 3) & 0xbu) == 0 && (get_be16(r.content + 11) & 0xbu) == 0,
	       "OMCID-FIX(bridge table info bits): bits 0, 1, 3 are 0 (stock2 leaves 1 and 3 as heap bytes)");
	/* a READ failure mid-walk -> ATTR_FAILED, exec mask = the attribute (content bytes 30-31) */
	shim.fail_cmd = OMCID_IOC_GPE_TABLE_ENTRY_READ;
	shim.fail_skip = 2;
	shim.fail_rc = -3;
	expect(get(&ctx, &mib, 50, 0x0101, 0x8000, rsp, &r) == 0 && r.content[0] == OMCI_MR_ATTR_FAILED &&
	       get_be16(r.content + 1) == 0 && get_be16(r.content + 30) == 0x8000, "a READ failure -> ATTR_FAILED, exec 0x8000");
	expect(get_next(&ctx, &mib, 50, 0x0101, 0x8000, 0, rsp, &r) == 0 && r.content[0] == OMCI_MR_PARAM_ERR,
	       "... and no snapshot is left for Get-Next");
	shim.fail_cmd = 0;
	/* 50's only attribute is read-only */
	{
		u8 c[10];
		set_be16(c, 0x8000);
		memset(c + 2, 0, 8);
		expect(xfer(&ctx, &mib, 0x930, OMCI_ACT_SET, 50, 0x0101, c, 10, rsp, &r) == 0 &&
		       r.content[0] == OMCI_MR_ATTR_FAILED, "50 Set -> ATTR_FAILED");
	}
	/* no ME 47 for the instance -> the copy fails */
	expect(mib_me_create(&mib, 50, 0x0777, NULL) != NULL && get(&ctx, &mib, 50, 0x0777, 0x8000, rsp, &r) == 0 &&
	       r.content[0] == OMCI_MR_ATTR_FAILED, "50 Get without its ME 47 -> ATTR_FAILED");
}

/* ==================================================================================== 290 Dot1X ============ */
static void t_misc_290(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	static struct cap cap;
	u8 rsp[OMCI_FRAME_MAX], c[8];
	struct omci_msg r;
	const struct lan_port_802_1x_auth_cfg *a;

	mib_init(&mib);
	cap_ctx(&ctx, &mib, &cap);
	/* no Ethernet UNI mapped: the Create's update fails -> no instance */
	expect(xfer(&ctx, &mib, 0x940, OMCI_ACT_CREATE, 290, 0x0101, NULL, 0, rsp, &r) == 0 &&
	       r.content[0] == OMCI_MR_PROC_ERR && !mib_me_find(&mib, 290, 0x0101) && cap.total == 0,
	       "290 Create with no UNI mapped -> PROC_ERR, no instance, no ioctl");
	expect(omci_map_explicit(&ctx, OMCI_MAP_PPTPETHUNI, 0x0101, 2) == 0, "test: UNI 0x0101 -> LAN 2");
	/*@ the OLT's Create leaves attr 2 (action register: write-only, not set-by-create) at 0, which default_me_validate refuses
	 * inside the init's me_data_write (ENUM {1,2,3}) -> 1 (DATA: the difffuzz replay of stock2, 2026-10-14) */
	cap.n = cap.total = 0;
	expect(xfer(&ctx, &mib, 0x941, OMCI_ACT_CREATE, 290, 0x0101, NULL, 0, rsp, &r) == 0 && r.content[0] == OMCI_MR_PROC_ERR &&
	       !mib_me_find(&mib, 290, 0x0101) && cap.total == 0, "290 OLT Create (attr 2 = 0) -> 1, no instance, no ioctl");
	{
		int err = 0;   /*@ the template path: no init data -> attr 2 = 3 (init @0x4279e6), then the update */
		expect(mib_me_create_ex(&ctx, &mib, 290, 0x0101, OMCID_MECREATE_ACTIVE, NULL, &err) != NULL && err == 0,
		       "290 Create -> result 0");
	}
	a = (const struct lan_port_802_1x_auth_cfg *)cap.ev[0].buf;
	expect(cap.total == 1 && cap.ev[0].cmd == OMCID_IOC_LAN_PORT_802_1X_AUTH_CFG_SET && cap.ev[0].size == 8 &&
	       a->lport == 2 && a->state == 0, "802_1X_AUTH_CFG_SET {lan 2, state 0} (data_sz 8)");
	/* enable + action 3 -> still state 0 (stock2 writes the literal 0 on every path) */
	set_be16(c, 0xC000); c[2] = 1; c[3] = 3;
	cap.n = cap.total = 0;
	expect(xfer(&ctx, &mib, 0x942, OMCI_ACT_SET, 290, 0x0101, c, 4, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
	       cap.total == 1 && ((const struct lan_port_802_1x_auth_cfg *)cap.ev[0].buf)->state == 0,
	       "enable + action 3 -> {lan, 0}");
	expect(get(&ctx, &mib, 290, 0x0101, 0x0200, rsp, &r) == 0 && r.content[3] == 1,
	       "attr 7 (auth controlled port status) = 2 - (action == 3) = 1");
	/* enable + action 0 -> -1, no ioctl */
	set_be16(c, 0x4000); c[2] = 0;
	cap.n = cap.total = 0;
	expect(xfer(&ctx, &mib, 0x943, OMCI_ACT_SET, 290, 0x0101, c, 3, rsp, &r) == 0 && r.content[0] == OMCI_MR_PARAM_ERR &&
	       get_be16(r.content + 3) == 0x4000 && cap.total == 0,
	       "enable + action 0 -> the update fails: 3 + exec 0x4000 (stock2 Set core 0x42a03a), no ioctl");
	set_be16(c, 0x4000); c[2] = 2;
	cap.n = cap.total = 0;
	expect(xfer(&ctx, &mib, 0x944, OMCI_ACT_SET, 290, 0x0101, c, 3, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
	       cap.total == 1, "enable + action 2 -> the ioctl");
	expect(get(&ctx, &mib, 290, 0x0101, 0x0200, rsp, &r) == 0 && r.content[3] == 2, "attr 7 = 2 (action != 3)");
	set_be16(c, 0x8000); c[2] = 0;
	xfer(&ctx, &mib, 0x945, OMCI_ACT_SET, 290, 0x0101, c, 3, rsp, &r);
	expect(get(&ctx, &mib, 290, 0x0101, 0x0200, rsp, &r) == 0 && r.content[3] == 2, "attr 7 = 2 (disabled)");
	expect(get(&ctx, &mib, 290, 0x0101, 0x4000, rsp, &r) == 0 && r.content[0] == OMCI_MR_ATTR_FAILED,
	       "attr 2 (action register) is write-only");
	{
		struct me *me = mib_me_find(&mib, 290, 0x0101);
		expect(me && me->data[6] == 0, "the attr 7 hook answers the Get, the store stays 0");
	}
	expect(xfer(&ctx, &mib, 0x946, OMCI_ACT_DELETE, 290, 0x0101, NULL, 0, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
	       !mib_me_find(&mib, 290, 0x0101), "290 Delete");
}

/* ========================================================================== 298 Dot1 rate limiter ========== */
static void t_misc_298(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	static struct cap cap;
	u8 rsp[OMCI_FRAME_MAX], c[48];
	struct omci_msg r;

	mib_init(&mib);
	cap_ctx(&ctx, &mib, &cap);
	cap.fake = true;
	set_be16(c, 0x0001); c[2] = 1; set_be16(c + 3, 0xffff); set_be16(c + 5, 0xffff); set_be16(c + 7, 0xffff);
	expect(xfer(&ctx, &mib, 0x950, OMCI_ACT_CREATE, 298, 1, c, 9, rsp, &r) == 0 && r.content[0] == OMCI_MR_PARAM_ERR &&
	       get_be16(r.content + 1) == 0xC000 && !mib_me_find(&mib, 298, 1),
	       "298 TP type 1 without ME 46 0x0001 -> PARAM_ERR, exec 0xC000");
	msbp_content(c + 16, 0, 0, 0, 0, 0);
	xfer(&ctx, &mib, 0x951, OMCI_ACT_CREATE, 45, 1, c + 16, 17, rsp, &r);
	cap.n = cap.total = 0;
	expect(xfer(&ctx, &mib, 0x952, OMCI_ACT_CREATE, 298, 1, c, 9, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
	       cap.total == 0, "298 TP type 1 with the bridge's 46 -> created, no ioctl (update is `return 0`)");
	c[2] = 2;
	expect(xfer(&ctx, &mib, 0x953, OMCI_ACT_CREATE, 298, 2, c, 9, rsp, &r) == 0 && r.content[0] == OMCI_MR_PARAM_ERR,
	       "TP type 2 needs ME 130 0x0001 -> PARAM_ERR");
	c[2] = 3;
	expect(xfer(&ctx, &mib, 0x954, OMCI_ACT_CREATE, 298, 3, c, 9, rsp, &r) == 0 && r.content[0] == OMCI_MR_PARAM_ERR &&
	       get_be16(r.content + 1) == 0xC000, "TP type 3 -> PARAM_ERR 0xC000");
	set_be16(c, 0x2000); c[2] = 9;   /* Set attr 3 */
	expect(xfer(&ctx, &mib, 0x955, OMCI_ACT_SET, 298, 1, c, 4, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK,
	       "298 Set attr 3 -> result 0");
	expect(xfer(&ctx, &mib, 0x956, OMCI_ACT_DELETE, 298, 1, NULL, 0, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
	       cap.total == 0, "298 Delete, no ioctl");
}

/* =========================================================================== 301 default MD level ========== */
static void md_set(u8 *c, u16 key, u8 ctl, u8 lvl, u8 mhf, u8 sid)
{
	set_be16(c, 0x0800);
	memset(c + 2, 0, 29);
	set_be16(c + 2, key);
	c[4] = ctl; c[6] = lvl; c[7] = mhf; c[8] = sid;
	c[30] = (u8)key;   /* a marker in the last row byte */
}

static void t_misc_301(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	static struct cap cap;
	u8 rsp[OMCI_FRAME_MAX], c[40];
	struct omci_msg r;
	bool all = true;

	mib_init(&mib);
	cap_ctx(&ctx, &mib, &cap);
	/*@ an OLT Create keeps attrs 3/4 (not set-by-create) at 0, which default_me_validate refuses inside the init's
	 * me_data_write (ENUM {1,2,3} / {1..4}) -> -7 -> 1 (DATA: the difffuzz replay of stock2, 2026-10-14: Create 301 -> 1) */
	expect(xfer(&ctx, &mib, 0x960, OMCI_ACT_CREATE, 301, 1, NULL, 0, rsp, &r) == 0 && r.content[0] == OMCI_MR_PROC_ERR &&
	       !mib_me_find(&mib, 301, 1), "301 OLT Create (attrs 3/4 = 0) -> 1, no ME");
	{
		int err = 0;   /*@ the template path: no init data -> the 1 defaults for attrs 3/4 (init @0x412924) */
		expect(mib_me_create_ex(&ctx, &mib, 301, 1, OMCID_MECREATE_ACTIVE, NULL, &err) != NULL && err == 0 &&
		       mib_me_find(&mib, 301, 1)->data[2] == 1 && mib_me_find(&mib, 301, 1)->data[3] == 1,
		       "301 made without init data: attrs 3/4 = 1");
	}
	md_set(c, 0x0010, 1, 3, 1, 2);
	expect(xfer(&ctx, &mib, 0x961, OMCI_ACT_SET, 301, 1, c, 31, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK,
	       "301 add row 0x0010");
	md_set(c, 0x0020, 1, 0xff, 4, 5);
	expect(xfer(&ctx, &mib, 0x962, OMCI_ACT_SET, 301, 1, c, 31, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK,
	       "301 add row 0x0020 (MD level 255 allowed)");
	md_set(c, 0x0030, 1, 8, 0, 0);
	expect(xfer(&ctx, &mib, 0x963, OMCI_ACT_SET, 301, 1, c, 31, rsp, &r) == 0 && r.content[0] == OMCI_MR_PARAM_ERR &&
	       get_be16(r.content + 3) == 0x0800,
	       "MD level 8 -> 3 + exec (stock -14)");
	md_set(c, 0x0030, 1, 0, 5, 0);
	expect(xfer(&ctx, &mib, 0x964, OMCI_ACT_SET, 301, 1, c, 31, rsp, &r) == 0 && r.content[0] == OMCI_MR_PARAM_ERR &&
	       get_be16(r.content + 3) == 0x0800,
	       "MHF creation 5 -> 3 + exec");
	md_set(c, 0x0030, 1, 0, 0, 6);
	expect(xfer(&ctx, &mib, 0x965, OMCI_ACT_SET, 301, 1, c, 31, rsp, &r) == 0 && r.content[0] == OMCI_MR_PARAM_ERR &&
	       get_be16(r.content + 3) == 0x0800,
	       "sender id permission 6 -> 3 + exec");
	md_set(c, 0x0030, 4, 0, 0, 0);
	expect(xfer(&ctx, &mib, 0x966, OMCI_ACT_SET, 301, 1, c, 31, rsp, &r) == 0 && r.content[0] == OMCI_MR_PARAM_ERR &&
	       get_be16(r.content + 3) == 0x0800,
	       "control 4 -> 3 + exec");
	md_set(c, 0x0010, 1, 7, 2, 3);   /* overwrite in place */
	xfer(&ctx, &mib, 0x967, OMCI_ACT_SET, 301, 1, c, 31, rsp, &r);
	expect(get(&ctx, &mib, 301, 1, 0x0800, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK && get_be32(r.content + 3) == 58,
	       "301 Get: 2 rows -> 58");
	expect(get_next(&ctx, &mib, 301, 1, 0x0800, 0, rsp, &r) == 0 && get_be16(r.content + 3) == 0x0010 &&
	       r.content[3 + 4] == 7 && r.content[3 + 28] == 0x10, "Get-Next 0: the overwritten row 0x0010 first, in place");
	expect(get_next(&ctx, &mib, 301, 1, 0x0800, 1, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
	       get_be16(r.content + 3) == 0x0020, "Get-Next 1: row 0x0020");
	md_set(c, 0x0099, 2, 0, 0, 0);
	expect(xfer(&ctx, &mib, 0x968, OMCI_ACT_SET, 301, 1, c, 31, rsp, &r) == 0 && r.content[0] == OMCI_MR_PARAM_ERR &&
	       get_be16(r.content + 3) == 0x0800,
	       "delete a missing key -> 3 + exec (stock -16)");
	md_set(c, 0x0010, 2, 0, 0, 0);
	xfer(&ctx, &mib, 0x969, OMCI_ACT_SET, 301, 1, c, 31, rsp, &r);
	expect(get(&ctx, &mib, 301, 1, 0x0800, rsp, &r) == 0 && get_be32(r.content + 3) == 29, "delete 0x0010 -> 1 row");
	/* a non-table attribute in the same Set is stored only when the row is accepted */
	md_set(c + 1, 0x0040, 1, 9, 0, 0);   /* the row at c[3..31] (MD level 9: rejected) */
	set_be16(c, 0x4800); c[2] = 5;       /* attr 2 CH level = 5 first, then attr 5 */
	expect(xfer(&ctx, &mib, 0x96a, OMCI_ACT_SET, 301, 1, c, 32, rsp, &r) == 0 && r.content[0] == OMCI_MR_PARAM_ERR &&
	       get_be16(r.content + 3) == 0x4800 &&
	       mib_me_find(&mib, 301, 1)->data[1] == 0, "a rejected row applies nothing (CH level not stored)");
	md_set(c, 0, 3, 0, 0, 0);
	xfer(&ctx, &mib, 0x96b, OMCI_ACT_SET, 301, 1, c, 31, rsp, &r);
	expect(get(&ctx, &mib, 301, 1, 0x0800, rsp, &r) == 0 && get_be32(r.content + 3) == 0, "clear all -> empty");
	/* 256 rows max per instance */
	for (u32 k = 0; k < 256; k++) {
		md_set(c, (u16)(0x100 + k), 1, 1, 1, 1);
		xfer(&ctx, &mib, 0x96c, OMCI_ACT_SET, 301, 1, c, 31, rsp, &r);
		all = all && r.content[0] == OMCI_MR_OK;
	}
	expect(all, "256 rows accepted");
	md_set(c, 0x0fff, 1, 1, 1, 1);
	expect(xfer(&ctx, &mib, 0x96d, OMCI_ACT_SET, 301, 1, c, 31, rsp, &r) == 0 && r.content[0] == OMCI_MR_PARAM_ERR &&
	       get_be16(r.content + 3) == 0x0800,
	       "the 257th row -> 3 + exec (\"Default MD Level Table is full\")");
	expect(xfer(&ctx, &mib, 0x96e, OMCI_ACT_DELETE, 301, 1, NULL, 0, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK,
	       "301 Delete");
	{
		int err = 0;
		expect(mib_me_create_ex(&ctx, &mib, 301, 1, OMCID_MECREATE_ACTIVE, NULL, &err) != NULL && err == 0 &&
		       get(&ctx, &mib, 301, 1, 0x0800, rsp, &r) == 0 && get_be32(r.content + 3) == 0,
		       "re-created 301: the rows went with the deleted ME");
	}
}

/* ===================================================== 302 MEP + 303/304/305 + 349 (the constant answers) == */
static void t_misc_302(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	static struct cap cap;
	u8 rsp[OMCI_FRAME_MAX], c[32];
	struct omci_msg r;
	struct me *me;

	mib_init(&mib);
	cap_ctx(&ctx, &mib, &cap);
	memset(c, 0x11, sizeof c);
	expect(xfer(&ctx, &mib, 0x970, OMCI_ACT_CREATE, 302, 4, c, 21, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK,
	       "302 Create");
	me = mib_me_find(&mib, 302, 4);
	expect(me && me->data[10] == 1 && get_be16(me->data + 46) == 0x00FA && get_be16(me->data + 48) == 0x00FA &&
	       me->data[0] == 0x11 && me->data[45] == 0x11, "302: sbc stored, admin 1, alarm decl/clear 0x00FA (@0x412b62)");
	expect(mib_me_find(&mib, 303, 4) && mib_me_find(&mib, 304, 4), "302 Create made 303 + 304 (same instance)");
	expect(get(&ctx, &mib, 303, 4, 0x4000, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK && r.content[3] == 1,
	       "303 attr 2 Fault state = 1 (get hook @0x412d98)");
	expect(get(&ctx, &mib, 303, 4, 0x8000, rsp, &r) == 0 && r.content[3] == 0 && r.content[8] == 0,
	       "303 attr 1 MEP MAC = zeros");
	expect(get(&ctx, &mib, 303, 4, 0x0800, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK && get_be32(r.content + 3) == 0,
	       "303 attr 5 table: empty");
	expect(get(&ctx, &mib, 304, 4, 0x0010, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
	       get_be16(r.content + 1) == 0x0010 && get_be32(r.content + 3) == 0, "304 attr 12 table: empty");
	expect(xfer(&ctx, &mib, 0x971, OMCI_ACT_DELETE, 302, 4, NULL, 0, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
	       !mib_me_find(&mib, 303, 4) && !mib_me_find(&mib, 304, 4), "302 Delete removed 303 + 304");
	/* a child already present fails the Create, nothing left */
	expect(mib_me_create(&mib, 304, 5, NULL) != NULL, "test: a stray 304 5");
	expect(xfer(&ctx, &mib, 0x972, OMCI_ACT_CREATE, 302, 5, c, 21, rsp, &r) == 0 && r.content[0] == OMCI_MR_PROC_ERR &&
	       !mib_me_find(&mib, 302, 5) && !mib_me_find(&mib, 303, 5), "302 Create with 304 present -> PROC_ERR");
	/* 305 */
	expect(xfer(&ctx, &mib, 0x973, OMCI_ACT_CREATE, 305, 1, NULL, 0, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
	       get(&ctx, &mib, 305, 1, 0x4000, rsp, &r) == 0 && get_be32(r.content + 3) == 0 &&
	       get_next(&ctx, &mib, 305, 1, 0x4000, 0, rsp, &r) == 0 && r.content[0] == OMCI_MR_PARAM_ERR,
	       "305 attr 2 table: empty, Get-Next -> PARAM_ERR");
	/*@ 349: an OLT Create leaves attr 6 (not set-by-create; limits 1..3) at 0 -> default_me_validate in the init's
	 * me_data_write -> 1 (DATA: the difffuzz replay of stock2, 2026-10-14: Create 349 -> 1); the ME made by the template path */
	expect(xfer(&ctx, &mib, 0x974, OMCI_ACT_CREATE, 349, 1, NULL, 0, rsp, &r) == 0 && r.content[0] == OMCI_MR_PROC_ERR &&
	       !mib_me_find(&mib, 349, 1), "349 OLT Create (attr 6 = 0) -> 1, no ME");
	expect(mib_me_create(&mib, 349, 1, NULL) != NULL &&
	       get(&ctx, &mib, 349, 1, 0x2000, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK && r.content[3] == 1 &&
	       mib_me_find(&mib, 349, 1)->data[3] == 0, "349 attr 3 Operational state = 1 (hook @0x428800), store 0");
	/* 48 */
	expect(get(&ctx, &mib, 48, 9, 0x4000, rsp, &r) == 0 && r.content[0] == OMCI_MR_UNKNOWN_ME_INST,
	       "48 without an instance -> UNKNOWN_ME_INST");
	expect(mib_me_create(&mib, 48, 9, NULL) && get(&ctx, &mib, 48, 9, 0xC000, rsp, &r) == 0 &&
	       r.content[0] == OMCI_MR_OK && r.content[3] == 0 && r.content[3 + 24] == 0,
	       "48 Get attrs 1+2: 24 + 1 zero bytes (attr 2's hook @0x41a874 writes nothing)");
}

/* ======================================================================= 158 remote debug: no exec ========== */
/* the record's hooks, as recorders — every ME 158 Set must log one line and publish the document */ /*@ TASKS #622 (D35) */
static struct { u32 nlog, npub; int prio; char last[256]; char doc[OMCID_OLTREQ_DOC]; u32 doclen; } RD;
static void rd_log(void *u, int prio, const char *line) { (void)u; RD.prio = prio; RD.nlog++; strlcpy(RD.last, line, sizeof RD.last); }
static void rd_pub(void *u, const char *doc, u32 len)
{
	(void)u;
	RD.npub++;
	RD.doclen = len < sizeof RD.doc ? len : (u32)sizeof RD.doc - 1u;
	memcpy(RD.doc, doc, RD.doclen);
	RD.doc[RD.doclen] = 0;
}

static void t_misc_158(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	static struct cap cap;
	u8 rsp[OMCI_FRAME_MAX], c[32];
	struct omci_msg r;
	struct omcid_oltreq_hooks oh;

	omcid_oltreq_reset();
	memset(&RD, 0, sizeof RD);
	memset(&oh, 0, sizeof oh);
	oh.log = rd_log;
	oh.publish = rd_pub;
	omcid_oltreq_hooks_set(&oh);
	mib_init(&mib);
	cap_ctx(&ctx, &mib, &cap);
	expect(xfer(&ctx, &mib, 0x980, OMCI_ACT_CREATE, 158, 0, NULL, 0, rsp, &r) == 0 && r.content[0] == OMCI_MR_NOT_SUPPORTED,
	       "158 is not OLT-creatable (record 0x46be58: Set/Get/Get-Next)");
	expect(mib_me_create(&mib, 158, 0, NULL) != NULL, "test: the MIB template's 158 0");
	set_be16(c, 0x4000);
	memcpy(c + 2, "echo a ; true ; echo xxxxxxxxx", 25);   /* a harmless command: tools/test_payload_check.py */
	expect(xfer(&ctx, &mib, 0x981, OMCI_ACT_SET, 158, 0, c, 27, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
	       cap.total == 0, "OMCID-FIX(remote debug no exec): the Command Set succeeds, nothing is executed");
	expect(get(&ctx, &mib, 158, 0, 0x2000, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK && get_be32(r.content + 3) == 0,
	       "the reply table is empty");
	expect(get_next(&ctx, &mib, 158, 0, 0x2000, 0, rsp, &r) == 0 && r.content[0] == OMCI_MR_PARAM_ERR,
	       "Get-Next of the empty reply -> PARAM_ERR");
	expect(get(&ctx, &mib, 158, 0, 0x8000, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK && r.content[3] == 0,
	       "attr 1 command format readable");
	expect(get(&ctx, &mib, 158, 0, 0x4000, rsp, &r) == 0 && r.content[0] == OMCI_MR_ATTR_FAILED,
	       "attr 2 (Command) is write-only");
	/* the Set above was LOGGED — one syslog line naming the command, one ring entry, the document published */ /*@ D35 */
	{
		struct omcid_oltreq_counts cn;
		const struct omcid_oltreq_ent *e = omcid_oltreq_recent(0);
		omcid_oltreq_counts(&cn);
		expect(RD.nlog == 1 && strstr(RD.last, "command \"echo a ; true ; echo xxxx\"") &&
		       strstr(RD.last, "NOT executed"), "158 log: one syslog line, the command printable, NOT executed");
		expect(cn.rdebug_sets == 1 && cn.rdebug_commands == 1 && e && e->kind == OMCID_OLTREQ_RDEBUG && e->cls == 158 &&
		       e->inst == 0 && e->result == 0 && e->mask == 0x4000 && e->fmt == 0xff &&
		       str_eq(e->text, "echo a ; true ; echo xxxx"), "158 record: counts + the ring entry (format not set)");
		expect(RD.npub == 1 && strstr(RD.doc, "\"tool\":\"olt_requests\"") &&
		       strstr(RD.doc, "\"executed\":false") && strstr(RD.doc, "\"command\":\"echo a ; true ; echo xxxx\""),
		       "158 document: published once, executed false, the command");
	}
	/* a command with bytes a shell would act on: control bytes, a quote, a backslash — escaped in the record, never run */
	{
		static const u8 evil[25] = { 'r', 'e', 'b', 'o', 'o', 't', ';', '\n', '"', '\\', 0x01, 0xff, 'x' };
		const struct omcid_oltreq_ent *e;
		u32 nlog = RD.nlog;
		set_be16(c, 0x4000);
		memcpy(c + 2, evil, 25);
		expect(xfer(&ctx, &mib, 0x982, OMCI_ACT_SET, 158, 0, c, 27, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
		       cap.total == 0, "158 Set of a shell-active command: success, NO driver call");
		e = omcid_oltreq_recent(0);
		expect(e && e->fmt == 0xff && str_eq(e->text, "reboot;\\x0a\"\\\\\\x01\\xffx"),
		       "158 record: control bytes as \\xHH, a backslash doubled, trailing NULs trimmed");
		expect(RD.nlog == nlog + 1 && strstr(RD.last, "(format 0)") != NULL, "158 log: the stored format named");
		expect(memcmp(mib_me_find(&mib, 158, 0)->data + 1, evil, 25) == 0,
		       "158: the Set is stored exactly as stock2's generic Set stores it");
	}
	/* structural: nothing in class 158 can run anything — no update, no validate, no init but the template copy; its Set is
	 * omcid_rdebug_set (the poisoned file omcid_me_rdebug.c) */
	{
		const struct me_class *k = omci_me_class_find(158);
		expect(k && k->update == NULL && k->validate == NULL && k->init == NULL && k->actions[OMCI_ACT_SET] == omcid_rdebug_set &&
		       k->actions[OMCI_ACT_CREATE] == NULL && k->actions[OMCI_ACT_DELETE] == NULL,
		       "158 class: no update / validate / init, Set = omcid_rdebug_set, no Create / Delete (D35: nothing can execute)");
	}
	/* attribute 1 (Command format) is read-only (the model, G.988 9.1.12): an OLT Set of it fails as stock2's generic Set
	 * does — still recorded, with its answer and without a command */
	{
		const struct omcid_oltreq_ent *e;
		set_be16(c, 0x8000);
		c[2] = 1;
		expect(xfer(&ctx, &mib, 0x983, OMCI_ACT_SET, 158, 0, c, 3, rsp, &r) == 0 && r.content[0] == OMCI_MR_ATTR_FAILED,
		       "158 Set of the read-only format: ATTR_FAILED (as before)");
		e = omcid_oltreq_recent(0);
		expect(e && e->mask == 0x8000 && e->result == OMCI_MR_ATTR_FAILED && e->fmt == 0 &&
		       strstr(RD.last, "a Set without a command") != NULL, "158 record: a Set without a command logged with its answer");
	}
	omcid_oltreq_reset();
}

/* ====================================================================== the remote-control writes ============ */ /*@ #600 */
/*@ TASKS #632 N2.3: the record omci_ngd kept as ngd.json olt_remote (re-hosts ngd_test's t_rc): omcid_oltreq_rc records the
 * OLT's Create / Delete / Set on ME 245 / 65437 in olt_requests.json remote_control, whatever the rules say */
static u64 rc_clock;
static bool rc_mono(void *u, u64 *s) { (void)u; *s = rc_clock; return true; }

static void t_misc_rc(void)
{
	struct omcid_oltreq_hooks oh;
	static const u8 hw[4] = { 'H', 'W', 'T', 'C' }, odd[4] = { '"', '\\', 0x01, 0 };
	omcid_oltreq_reset();
	memset(&RD, 0, sizeof RD);
	memset(&oh, 0, sizeof oh);
	oh.log = rd_log;
	oh.publish = rd_pub;
	oh.mono_s = rc_mono;
	omcid_oltreq_hooks_set(&oh);
	rc_clock = 100;
	expect(omcid_oltreq_rc_class(245) && omcid_oltreq_rc_class(65437) && !omcid_oltreq_rc_class(158) &&
	       !omcid_oltreq_rc_class(171) && !omcid_oltreq_rc_class(0) && !omcid_oltreq_rc_class(65437u + 65536u),
	       "rc classes: 245 and 65437 only (158 is the remote-debug record's)");
	expect(!omcid_oltreq_rc(158, 0, OMCI_ACT_SET, hw) && !omcid_oltreq_rc(171, 1, OMCI_ACT_CREATE, hw) && RD.nlog == 0 &&
	       RD.npub == 0, "rc: another class is not recorded, not logged, not published");
	expect(strstr(RD.doc, "remote_control") == NULL, "rc: nothing published yet");
	expect(omcid_oltreq_rc(65437, 1, OMCI_ACT_SET, hw) && RD.nlog == 1 && RD.npub == 1 &&
	       strstr(RD.last, "ME 65437 (instance 1, action 8)") && strstr(RD.last, "Huawei's remote command line"),
	       "rc: the first write of a triple is fresh, one log line naming it, the document published");
	rc_clock = 130;
	expect(!omcid_oltreq_rc(65437, 1, OMCI_ACT_SET, hw) && RD.nlog == 1 && RD.npub == 2,
	       "rc: the same triple again: not fresh, no second log line, published again");
	expect(strstr(RD.doc, "\"remote_control\":{\"watching\":true,\"dropped\":0,\"items\":[{\"class\":65437,\"instance\":1,"
			  "\"action\":8,\"n\":2,\"first_s\":100,\"last_s\":130,\"olt\":\"HWTC\"}]}") != NULL,
	       "rc document: counts, first and newest time, the OLT's vendor id");
	expect(omcid_oltreq_rc(245, 0, OMCI_ACT_CREATE, odd) && strstr(RD.last, "factory reset on HSGQ"),
	       "rc: ME 245 is the HSGQ factory reset");
	expect(strstr(RD.doc, "\"class\":245,\"instance\":0,\"action\":4,\"n\":1,\"first_s\":130,\"last_s\":130,"
			  "\"olt\":\"\\\"\\\\x5c\\\\x01\"}") != NULL,
	       "rc document: the vendor id escaped as ngd.json did (a backslash and a control byte as \\xNN, trailing NUL dropped)");
	expect(omcid_oltreq_rc(245, 0, OMCI_ACT_DELETE, NULL) && strstr(RD.doc, "\"action\":6,\"n\":1,\"first_s\":130,"
									       "\"last_s\":130,\"olt\":null}"),
	       "rc: another action is another triple; no OLT known -> olt null");
	for (u16 i = 1; i < 6; i++)
		(void)omcid_oltreq_rc(245, i, OMCI_ACT_SET, hw);
	expect(!omcid_oltreq_rc(245, 99, OMCI_ACT_SET, hw) && strstr(RD.doc, "\"dropped\":1,") &&
	       strstr(RD.doc, "\"instance\":99") == NULL, "rc: a full table counts the new triple as dropped");
	expect(!omcid_oltreq_rc(65437, 1, OMCI_ACT_SET, NULL) && strstr(RD.doc, "\"n\":3,\"first_s\":100,\"last_s\":130,\"olt\":null"),
	       "rc: a known triple still counts with the table full");
	omcid_oltreq_reset();                                 /* (clears the hooks too) */
	memset(&RD, 0, sizeof RD);
	omcid_oltreq_hooks_set(&oh);
	omcid_oltreq_publish();
	expect(RD.npub == 1 && strstr(RD.doc, "\"remote_control\":{\"watching\":true,\"dropped\":0,\"items\":[]}") != NULL,
	       "rc: reset empties the record");
	omcid_oltreq_hooks_set(NULL);
	omcid_oltreq_reset();
}

/* ================================================================================= 65530 LOID ============== */
static int env_rc_loid, env_rc_lpwd;
static const char *env_loid = "LOID-0123456789abcdefghijXYZ";   /* 28 chars: cut at 24 */
static const char *env_lpwd = "pw";
static int test_uboot_get(const char *name, char *out, u32 len)
{
	const char *v;
	int rc;
	if (str_eq(name, "omci_loid")) {
		v = env_loid;
		rc = env_rc_loid;
	} else {
		v = env_lpwd;
		rc = env_rc_lpwd;
	}
	if (rc)
		return rc;
	strlcpy(out, v, len);
	return 0;
}

static void t_misc_65530(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	static struct cap cap;
	u8 rsp[OMCI_FRAME_MAX], c[32];
	struct omci_msg r;
	struct me *me;

	mib_init(&mib);
	cap_ctx(&ctx, &mib, &cap);
	omcid_misc_set_uboot_get(NULL);
	expect(xfer(&ctx, &mib, 0x990, OMCI_ACT_CREATE, 65530, 0, NULL, 0, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
	       (me = mib_me_find(&mib, 65530, 0)) != NULL && me->data[4] == 0, "no env reader: every read -16, zeros kept");
	xfer(&ctx, &mib, 0x991, OMCI_ACT_DELETE, 65530, 0, NULL, 0, rsp, &r);

	omcid_misc_set_uboot_get(test_uboot_get);
	env_rc_loid = env_rc_lpwd = 0;
	expect(xfer(&ctx, &mib, 0x992, OMCI_ACT_CREATE, 65530, 0, NULL, 0, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK,
	       "65530 Create with the env set");
	me = mib_me_find(&mib, 65530, 0);
	expect(me && memcmp(me->data + 4, "LOID-0123456789abcdefghi", 24) == 0 && me->data[28] == 'p' &&
	       me->data[29] == 'w' && me->data[30] == 0 && me->data[39] == 0,
	       "attr 2 = the first 24 bytes of omci_loid, attr 3 = omci_lpwd NUL-padded to 12");
	expect(get(&ctx, &mib, 65530, 0, 0x4000, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK && r.content[3] == 'L' &&
	       r.content[3 + 23] == 'i', "Get attr 2 serves it");
	/* attr 4 -> the credentials-status byte; it survives a MIB-Reset and seeds the next 65530 */
	set_be16(c, 0x1000); c[2] = 3;
	expect(xfer(&ctx, &mib, 0x993, OMCI_ACT_SET, 65530, 0, c, 3, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
	       omcid_misc_credentials_status() == 3, "Set attr 4 -> credentials status 3 (stock2 ctx+0x1551)");
	{
		u8 req[OMCI_BASELINE_LEN];
		mk_req(req, 0x994, OMCI_ACT_MIB_RESET, 2, 0, NULL, 0);
		(void)msg_handle(&ctx, &mib, req, OMCI_BASELINE_LEN, rsp, OMCI_FRAME_MAX);
	}
	expect(omcid_misc_credentials_status() == 3 && !mib_me_find(&mib, 65530, 0), "MIB-Reset keeps the status byte");
	env_rc_loid = -16;
	expect(xfer(&ctx, &mib, 0x995, OMCI_ACT_CREATE, 65530, 0, NULL, 0, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
	       (me = mib_me_find(&mib, 65530, 0)) != NULL && me->data[40] == 3 && me->data[4] == 0 && me->data[28] == 'p',
	       "re-created: attr 4 = 3 from the status byte; omci_loid absent (-16) leaves attr 2 as it was");
	xfer(&ctx, &mib, 0x996, OMCI_ACT_DELETE, 65530, 0, NULL, 0, rsp, &r);
	/* a reader failure other than -16 fails the init -> the Create */
	env_rc_loid = 0;
	env_rc_lpwd = -1;
	expect(xfer(&ctx, &mib, 0x997, OMCI_ACT_CREATE, 65530, 0, NULL, 0, rsp, &r) == 0 &&
	       r.content[0] == OMCI_MR_PROC_ERR && !mib_me_find(&mib, 65530, 0),
	       "the probe's omci_lpwd read fails (-1) -> Create PROC_ERR, no instance");
	env_rc_lpwd = 0;
	{
		/* a configured LOID / password replaces the env read (the probe included: a configured name is read) */ /*@ D37 (W804) */
		static struct omcid_ident id;
		memset(&id, 0, sizeof id);
		id.on = true;
		id.tm = -1;
		id.cred_src[0] = id.cred_src[1] = OMCID_CRED_CONFIG;
		strlcpy(id.cred[0], "CFG-LOID-0001", sizeof id.cred[0]);
		strlcpy(id.cred[1], "cfgpw", sizeof id.cred[1]);
		omcid_ident_set(&id);
		env_rc_loid = env_rc_lpwd = -1;           /* the env unreadable: not consulted for a configured name */
		expect(xfer(&ctx, &mib, 0x998, OMCI_ACT_CREATE, 65530, 0, NULL, 0, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
		       (me = mib_me_find(&mib, 65530, 0)) != NULL && !memcmp(me->data + 4, "CFG-LOID-0001\0", 14) &&
		       me->data[27] == 0 && !memcmp(me->data + 28, "cfgpw\0", 6) && me->data[39] == 0,
		       "65530: the configured LOID / password (D37), the env not read");
		xfer(&ctx, &mib, 0x999, OMCI_ACT_DELETE, 65530, 0, NULL, 0, rsp, &r);
		id.cred_src[1] = OMCID_CRED_ENV;
		env_rc_lpwd = 0;
		expect(xfer(&ctx, &mib, 0x99a, OMCI_ACT_CREATE, 65530, 0, NULL, 0, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
		       (me = mib_me_find(&mib, 65530, 0)) != NULL && !memcmp(me->data + 4, "CFG-LOID-0001\0", 14) &&
		       !memcmp(me->data + 28, "pw\0", 3), "65530: an absent password option -> the env's (stock2's source)");
		xfer(&ctx, &mib, 0x99b, OMCI_ACT_DELETE, 65530, 0, NULL, 0, rsp, &r);
		omcid_ident_set(NULL);
		env_rc_loid = env_rc_lpwd = 0;
	}
	{
		/* an OLT write of attr 4 is the OLT's LOID verdict — recorded in olt_requests.json logical_id_check and said once
		 * per change; the init's copy (origin not OLT) and the CLI's are not the OLT's */ /*@ TASKS #656 */
		struct omcid_oltreq_hooks oh;
		omcid_oltreq_reset();
		memset(&RD, 0, sizeof RD);
		memset(&oh, 0, sizeof oh);
		oh.log = rd_log;
		oh.publish = rd_pub;
		oh.mono_s = rc_mono;
		omcid_oltreq_hooks_set(&oh);
		rc_clock = 500;
		env_rc_loid = env_rc_lpwd = 0;
		expect(xfer(&ctx, &mib, 0x9a0, OMCI_ACT_CREATE, 65530, 0, NULL, 0, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
		       RD.nlog == 0, "loid verdict: the Create's init copy is not the OLT's (no line)");
		set_be16(c, 0x1000); c[2] = 1;
		expect(xfer(&ctx, &mib, 0x9a1, OMCI_ACT_SET, 65530, 0, c, 3, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK && RD.nlog == 0,
		       "loid verdict: a Set that is not the OLT's (origin ONU) records nothing");
		mib.origin = OMCID_ORIGIN_OLT;
		c[2] = 2;
		expect(xfer(&ctx, &mib, 0x9a2, OMCI_ACT_SET, 65530, 0, c, 3, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
		       RD.nlog == 1 && strstr(RD.last, "The OLT checked the LOID: the OLT does not know this LOID (status 2)") &&
		       strstr(RD.last, "GPON > ONU Configuration"), "loid verdict 2: one line, plain words, where to enter it");
		expect(strstr(RD.doc, "\"logical_id_check\":{\"status\":2,\"meaning\":\"the OLT does not know this LOID\",\"n\":1,"
				  "\"first_s\":500,\"last_s\":500}") != NULL, "loid verdict: the document carries it");
		rc_clock = 510;
		expect(xfer(&ctx, &mib, 0x9a3, OMCI_ACT_SET, 65530, 0, c, 3, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
		       RD.nlog == 1 && strstr(RD.doc, "\"n\":1,\"first_s\":500,\"last_s\":500") != NULL,
		       "loid verdict: the same value again (each re-registration) changes nothing: no line, not a new verdict");
		rc_clock = 520;
		c[2] = 1;
		expect(xfer(&ctx, &mib, 0x9a4, OMCI_ACT_SET, 65530, 0, c, 3, rsp, &r) == 0 && RD.nlog == 2 &&
		       strstr(RD.last, "The OLT checked the LOID: accepted (status 1)") && !strstr(RD.last, "enter the LOID") &&
		       strstr(RD.doc, "\"status\":1,\"meaning\":\"accepted\",\"n\":2,\"first_s\":500,\"last_s\":520") != NULL,
		       "loid verdict 1: a change is said and counted, accepted asks nothing");
		expect(RD.prio == OMCID_LOG_NOTICE, "loid verdict 1: a notice, not a warning");
		/* every value through the OLT's own Set — the line, its level and the document */ /*@ W992 */
		rc_clock = 530;
		c[2] = 3;
		expect(xfer(&ctx, &mib, 0x9a6, OMCI_ACT_SET, 65530, 0, c, 3, rsp, &r) == 0 && RD.nlog == 3 && RD.prio == OMCID_LOG_WARNING &&
		       strstr(RD.last, "The OLT checked the LOID: the LOID password is wrong (status 3)") &&
		       strstr(RD.last, "enter the LOID and LOID password the operator assigned") &&
		       strstr(RD.doc, "\"logical_id_check\":{\"status\":3,\"meaning\":\"the LOID password is wrong\",\"n\":3,") != NULL,
		       "loid verdict 3: a warning naming the password, the document's meaning");
		c[2] = 4;
		expect(xfer(&ctx, &mib, 0x9a7, OMCI_ACT_SET, 65530, 0, c, 3, rsp, &r) == 0 && RD.nlog == 4 && RD.prio == OMCID_LOG_WARNING &&
		       strstr(RD.last, "The OLT checked the LOID: this LOID is already in use by another ONU (status 4)") &&
		       strstr(RD.last, "another ONU on this fibre uses the same LOID") && !strstr(RD.last, "enter the LOID") &&
		       strstr(RD.doc, "\"status\":4,\"meaning\":\"this LOID is already in use by another ONU\",\"n\":4,") != NULL,
		       "loid verdict 4: a warning naming the clash, nothing to enter");
		c[2] = 0;
		expect(xfer(&ctx, &mib, 0x9a8, OMCI_ACT_SET, 65530, 0, c, 3, rsp, &r) == 0 && RD.nlog == 5 && RD.prio == OMCID_LOG_NOTICE &&
		       strstr(RD.last, "The OLT checked the LOID: not checked yet (status 0)") && !strstr(RD.last, " - ") &&
		       strstr(RD.doc, "\"status\":0,\"meaning\":\"not checked yet\",\"n\":5,") != NULL,
		       "loid verdict 0: the OLT's reset of its verdict is said, a notice, nothing asked");
		c[2] = 9;
		/*@ (the class refuses it with 3; the default policy answers the OLT done and HOLDS the value, never applied —
		 * TASKS #689, omcid_accept.c) */
		expect(xfer(&ctx, &mib, 0x9a9, OMCI_ACT_SET, 65530, 0, c, 3, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
		       RD.nlog == 5 && omcid_misc_credentials_status() == 0 &&
		       strstr(RD.doc, "\"status\":0,\"meaning\":\"not checked yet\",\"n\":5,") != NULL,
		       "loid verdict 9: outside stock2's code points 0-4 the class refuses the value and no verdict is recorded");
		/* an OLT Set of attribute 1 alone runs the update hook (the ME changed) but is no verdict */
		set_be16(c, 0x8000); c[2] = 'C'; c[3] = 'T'; c[4] = 'C'; c[5] = 0;
		expect(xfer(&ctx, &mib, 0x9aa, OMCI_ACT_SET, 65530, 0, c, 6, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK && RD.nlog == 5 &&
		       strstr(RD.doc, "\"status\":0,\"meaning\":\"not checked yet\",\"n\":5,") != NULL,
		       "loid verdict: an OLT Set of attribute 1 alone records no verdict");
		/* an OLT Create: attr 4 is the init's copy of the status byte, not the OLT's word */
		xfer(&ctx, &mib, 0x9ab, OMCI_ACT_DELETE, 65530, 0, NULL, 0, rsp, &r);
		expect(xfer(&ctx, &mib, 0x9ac, OMCI_ACT_CREATE, 65530, 0, NULL, 0, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
		       RD.nlog == 5 && strstr(RD.doc, "\"n\":5,") != NULL, "loid verdict: an OLT Create records no verdict");
		/*@ a MIB build clears the status byte (stock2's ctx+0x1551 is not the document's): the OLT's same verdict again is
		 * counted, not said again */
		set_be16(c, 0x1000); c[2] = 2;
		expect(xfer(&ctx, &mib, 0x9b1, OMCI_ACT_SET, 65530, 0, c, 3, rsp, &r) == 0 && RD.nlog == 6 &&
		       strstr(RD.doc, "\"status\":2,\"meaning\":\"the OLT does not know this LOID\",\"n\":6,") != NULL,
		       "loid verdict 2 again after 0: said again");
		mib.origin = OMCID_ORIGIN_ONU;
		xfer(&ctx, &mib, 0x9ad, OMCI_ACT_DELETE, 65530, 0, NULL, 0, rsp, &r);
		mib_init(&mib);
		expect(xfer(&ctx, &mib, 0x9ae, OMCI_ACT_CREATE, 65530, 0, NULL, 0, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
		       (me = mib_me_find(&mib, 65530, 0)) != NULL && me->data[40] == 0, "loid verdict: rebuilt, attr 4 = 0");
		mib.origin = OMCID_ORIGIN_OLT;
		rc_clock = 540;
		set_be16(c, 0x1000); c[2] = 2;
		expect(xfer(&ctx, &mib, 0x9af, OMCI_ACT_SET, 65530, 0, c, 3, rsp, &r) == 0 && RD.nlog == 6 &&
		       strstr(RD.doc, "\"status\":2,\"meaning\":\"the OLT does not know this LOID\",\"n\":7,\"first_s\":500,\"last_s\":540") != NULL,
		       "loid verdict: after a MIB build the same verdict is counted, no second line");
		expect(!strcmp(omcid_oltreq_loid_meaning(2), "the OLT does not know this LOID") &&
		       !strcmp(omcid_oltreq_loid_meaning(3), "the LOID password is wrong") &&
		       !strcmp(omcid_oltreq_loid_meaning(4), "this LOID is already in use by another ONU") &&
		       !strcmp(omcid_oltreq_loid_meaning(5), "an unknown value") &&
		       !strcmp(omcid_oltreq_loid_meaning(255), "an unknown value"), "loid verdict: the meanings");
		mib.origin = OMCID_ORIGIN_ONU;
		xfer(&ctx, &mib, 0x9b0, OMCI_ACT_DELETE, 65530, 0, NULL, 0, rsp, &r);
		omcid_oltreq_reset();
	}
	omcid_misc_set_uboot_get(NULL);
	mib_init(&mib);
	expect(omcid_misc_credentials_status() == 0, "a MIB build clears the status byte");
}

OMCID_UTEST(t_misc_registry);
OMCID_UTEST(t_misc_bp_children);
OMCID_UTEST(t_misc_79);
OMCID_UTEST(t_misc_49);
OMCID_UTEST(t_misc_50);
OMCID_UTEST(t_misc_290);
OMCID_UTEST(t_misc_298);
OMCID_UTEST(t_misc_301);
OMCID_UTEST(t_misc_302);
OMCID_UTEST(t_misc_158);
OMCID_UTEST(t_misc_rc);
OMCID_UTEST(t_misc_65530);

/*@ W874: ME 49 / 301 tables past their shared static pools — stock2 mallocs each ME 49 row (16 B @0x41afa0) and ME 301 row (40 B
 * @0x412770) with no count limit (301: its own 256 rows per instance, `sltiu a3,256` @0x412754). Checks named "w874 misc". */
static void t_w874_misc(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	static struct cap cap;
	u8 rsp[OMCI_FRAME_MAX], c[40];
	struct omci_msg r;
	u32 ok = 0;
	misc_port(&ctx, &mib, &cap);
	mbpcd_content(c, 1, 5, 5, 0);
	xfer(&ctx, &mib, 0x902, OMCI_ACT_CREATE, 47, 0x0102, c, 14, rsp, &r);
	/* ME 49: 200 rows on each of two bridge ports = 400 (the old pool held 256 for every instance together) */
	for (u32 k = 0; k < 200; k++)
		for (u16 inst = 0x0101; inst <= 0x0102; inst++) {
			mf_entry(c, (u8)k, 0x80, (u8)k);
			ok += xfer(&ctx, &mib, (u16)(0xa00 + k), OMCI_ACT_SET, 49, inst, c, 10, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK;
		}
	expect(ok == 400, "w874 misc: 400 ME 49 rows on two bridge ports (row 257 past the old shared pool)");
	expect(get(&ctx, &mib, 49, 0x0102, 0x8000, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK && get_be32(r.content + 3) == 1600,
	       "w874 misc: ME 49 0x0102 Get -> 200 x 8 = 1,600 B");
	/* ME 301: 200 rows on each of three instances = 600 (the old pool held 512); the 257th of one instance is stock2's "full" */
	ok = 0;
	for (u16 inst = 1; inst <= 3; inst++) {
		int err = 0;
		(void)mib_me_create_ex(&ctx, &mib, 301, inst, OMCID_MECREATE_ACTIVE, NULL, &err);
	}
	for (u32 k = 0; k < 200; k++)
		for (u16 inst = 1; inst <= 3; inst++) {
			md_set(c, (u16)(0x100 + k), 1, 3, 1, 2);
			ok += xfer(&ctx, &mib, (u16)(0xb00 + k), OMCI_ACT_SET, 301, inst, c, 31, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK;
		}
	expect(ok == 600, "w874 misc: 600 ME 301 rows on three instances (row 513 past the old shared pool)");
	for (u32 k = 200; k < 256; k++) {
		md_set(c, (u16)(0x100 + k), 1, 3, 1, 2);
		(void)xfer(&ctx, &mib, (u16)(0xc00 + k), OMCI_ACT_SET, 301, 1, c, 31, rsp, &r);
	}
	expect(get(&ctx, &mib, 301, 1, 0x0800, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK && get_be32(r.content + 3) == 256u * 29u,
	       "w874 misc: ME 301 instance 1 holds 256 rows");
	md_set(c, 0x0400, 1, 3, 1, 2);
	expect(xfer(&ctx, &mib, 0xd00, OMCI_ACT_SET, 301, 1, c, 31, rsp, &r) == 0 && r.content[0] == OMCI_MR_PARAM_ERR,
	       "w874 misc: its 257th row is refused (stock2's own 256-row bound, \"Default MD Level Table is full\")");
	mib_init(&mib);
}
OMCID_UTEST(t_w874_misc);

/*@ W878 (TASKS #652): the misc group's table copies ride the ONE store of the table framework (omcid_table.c) — stock2's 5 slots
 * shared by every table class (me_tbl_copy_empty_get 0x409b94: the keyed slot, else the first invalid, else the FIRST valid one
 * evicted), each expiring 60 s after its last use (`li a2,60000` @0x4298e0 / @0x429a16), a failed copy's slot left valid with
 * no timeout of its own (@0x4298a4-0x4298bc), and nothing but empty_get / find touching the store (a Delete leaves it). Until
 * W878 this group kept 4 snapshots of its own: the least recently used evicted, no timeout, dropped at a Delete. Checks
 * named "w878 copies". */
static u64 w878_now;
static u64 w878_clock(void) { return w878_now; }

struct w878_key { u16 cls, inst, mask; };
static const struct w878_key W_A = { 49, 0x0101, 0x8000 };   /* 2 MAC filter rows: 16 B */
static const struct w878_key W_B = { 50, 0x0101, 0x8000 };   /* 600 bridge-table rows: 4,800 B (past the 4,096-B static part) */
static const struct w878_key W_C = { 281, 0x0501, 0x0080 };  /* 2 IPv4 address rows: 24 B — the multicast group, not misc */
static const struct w878_key W_D = { 301, 1, 0x0800 };       /* 3 default MD level rows: 87 B */
static const struct w878_key W_E = { 305, 1, 0x4000 };       /* empty */
static const struct w878_key W_F = { 158, 0, 0x2000 };       /* empty (the remote-debug reply table) */
static const struct w878_key W_G = { 305, 1, 0x2000 };       /* empty */
static const struct w878_key W_X = { 50, 0x0777, 0x8000 };   /* no ME 47: the copy fails (result 9) */

/* Get: the result; *size = the answered table size */
static u8 w878_get(struct omci_ctx *ctx, struct mib *mib, struct w878_key k, u32 *size)
{
	u8 rsp[OMCI_FRAME_MAX];
	struct omci_msg r;
	if (get(ctx, mib, k.cls, k.inst, k.mask, rsp, &r) != 0)
		return 0xff;
	if (size)
		*size = get_be32(r.content + 3);
	return r.content[0];
}

/* Get-Next seq: the result; data = the chunk's first byte(s) when wanted */
static u8 w878_next(struct omci_ctx *ctx, struct mib *mib, struct w878_key k, u16 seq, u8 *data, u32 n)
{
	u8 rsp[OMCI_FRAME_MAX];
	struct omci_msg r;
	if (get_next(ctx, mib, k.cls, k.inst, k.mask, seq, rsp, &r) != 0)
		return 0xff;
	if (data)
		memcpy(data, r.content + 3, n);
	return r.content[0];
}

/* an extended (0x0B) request through the whole handler; the response parsed */
static int w878_xfer_ext(struct omci_ctx *ctx, struct mib *mib, u16 tci, u8 action, u16 cls, u16 inst, const u8 *content,
			 u16 clen, u8 *rsp, struct omci_msg *r)
{
	static u8 q[OMCI_FRAME_MAX];
	u32 crc;
	int n;
	set_be16(q, tci);
	q[2] = (u8)(action | OMCI_MT_AR);
	q[3] = OMCI_DEV_EXTENDED;
	set_be16(q + 4, cls);
	set_be16(q + 6, inst);
	set_be16(q + 8, clen);
	memcpy(q + 10, content, clen);
	crc = crc32_aal5(q, 10u + clen);
	q[10 + clen] = (u8)(crc >> 24); q[11 + clen] = (u8)(crc >> 16); q[12 + clen] = (u8)(crc >> 8); q[13 + clen] = (u8)crc;
	n = msg_handle(ctx, mib, q, 14u + clen, rsp, OMCI_FRAME_MAX);
	return n <= 0 ? -1 : omci_parse(rsp, (u32)n, r);
}

static void w878_mib(struct omci_ctx *ctx, struct mib *mib, struct cap *cap)
{
	u8 rsp[OMCI_FRAME_MAX], c[40];
	struct omci_msg r;
	struct me *ctp;
	int err = 0;
	misc_port(ctx, mib, cap);
	mf_entry(c, 1, 0x80, 0x01);
	(void)xfer(ctx, mib, 0xe00, OMCI_ACT_SET, 49, 0x0101, c, 10, rsp, &r);
	mf_entry(c, 2, 0x80, 0x02);
	(void)xfer(ctx, mib, 0xe01, OMCI_ACT_SET, 49, 0x0101, c, 10, rsp, &r);
	for (u32 i = 0; i < 600; i++) {
		const u8 mac[6] = { 0x02, 0x00, 0x00, 0x00, (u8)(i >> 8), (u8)i };
		sfm_row(i, 0, 0, true, 0, true, mac, 1);
	}
	ctp = mib_me_create(mib, 268, 0x0201, NULL);
	if (ctp)
		set_be16(ctp->data, 0x0fa0);
	memset(c, 0, sizeof c);
	set_be16(c, 0x0201);
	(void)xfer(ctx, mib, 0xe02, OMCI_ACT_CREATE, 281, 0x0501, c, 11, rsp, &r);
	for (u16 k = 0; k < 2; k++) {
		memset(c, 0, sizeof c);
		set_be16(c, 0x0080); set_be16(c + 2, 0x0fa0); set_be16(c + 4, k);
		c[6] = 239; c[7] = 1; c[8] = (u8)k; c[9] = 0; c[10] = 239; c[11] = 1; c[12] = (u8)k; c[13] = 255;
		(void)xfer(ctx, mib, (u16)(0xe03 + k), OMCI_ACT_SET, 281, 0x0501, c, 14, rsp, &r);
	}
	(void)mib_me_create_ex(ctx, mib, 301, 1, OMCID_MECREATE_ACTIVE, NULL, &err);
	for (u16 k = 0; k < 3; k++) {
		md_set(c, (u16)(0x100 + k), 1, 3, 1, 2);
		(void)xfer(ctx, mib, (u16)(0xe05 + k), OMCI_ACT_SET, 301, 1, c, 31, rsp, &r);
	}
	(void)xfer(ctx, mib, 0xe08, OMCI_ACT_CREATE, 305, 1, NULL, 0, rsp, &r);
	(void)mib_me_create(mib, 158, 0, NULL);
	(void)mib_me_create(mib, 50, 0x0777, NULL);
}

static void t_w878_copies(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	static struct cap cap;
	u8 rsp[OMCI_FRAME_MAX], c[4], d[29];
	struct omci_msg r;
	u32 sz[5] = { 0 }, s = 0;
	bool ok;

	w878_mib(&ctx, &mib, &cap);
	omci_tbl_clock_set(NULL);
	omci_tbl_copy_reset();
	/* ---- five copies of four classes fill the store; a sixth evicts the FIRST valid slot, not the oldest copy */
	ok = w878_get(&ctx, &mib, W_A, &sz[0]) == 0 && w878_get(&ctx, &mib, W_B, &sz[1]) == 0 &&
	     w878_get(&ctx, &mib, W_C, &sz[2]) == 0 && w878_get(&ctx, &mib, W_D, &sz[3]) == 0 &&
	     w878_get(&ctx, &mib, W_E, &sz[4]) == 0;
	expect(ok && sz[0] == 16 && sz[1] == 4800 && sz[2] == 24 && sz[3] == 87 && sz[4] == 0,
	       "w878 copies: the five copies (49 16 B, 50 4,800 B, 281 24 B, 301 87 B, 305 0 B)");
	expect(w878_get(&ctx, &mib, W_A, &s) == 0 && s == 16, "w878 copies: A re-read takes its own (keyed) slot 0");
	expect(w878_get(&ctx, &mib, W_F, &s) == 0 && s == 0, "w878 copies: a sixth copy (158) is made");
	expect(w878_next(&ctx, &mib, W_A, 0, NULL, 0) == OMCI_MR_PARAM_ERR,
	       "w878 copies: the sixth evicted slot 0 = A, the copy read LAST (stock2 0x409c5c: the first valid, not the oldest)");
	expect(w878_next(&ctx, &mib, W_B, 0, d, 8) == OMCI_MR_OK && d[2] == 0x02 && d[7] == 0x00,
	       "w878 copies: B, the oldest copy, is kept");
	expect(w878_next(&ctx, &mib, W_C, 0, d, 12) == OMCI_MR_OK && get_be16(d) == 0x0fa0 && d[4] == 239,
	       "w878 copies: ME 281's copy shares the store with the misc classes and is kept");
	expect(w878_next(&ctx, &mib, W_D, 2, d, 29) == OMCI_MR_OK && get_be16(d) == 0x0102,
	       "w878 copies: ME 301's third row");
	expect(w878_get(&ctx, &mib, W_G, &s) == 0 && w878_next(&ctx, &mib, W_B, 165, d, 15) == OMCI_MR_OK && d[13] == 0x02 && d[14] == 0x57,
	       "w878 copies: a seventh (305 attr 3) evicts slot 0 again; B's last chunk (row 599) is intact past 4,096 B");
	expect(w878_next(&ctx, &mib, W_B, 166, NULL, 0) == OMCI_MR_PARAM_ERR, "w878 copies: past B's end -> 3");
	/*@ the extended Get / Get-Next of a misc table: length 11 / 3 + the copy (the framework's layout, stock2 @0x42a6a6) */
	set_be16(c, 0x8000);
	expect(w878_xfer_ext(&ctx, &mib, 0xe10, OMCI_ACT_GET, 49, 0x0101, c, 2, rsp, &r) == 0 && r.content_len == 11 &&
	       r.content[0] == OMCI_MR_OK && get_be16(r.content + 1) == 0x8000 && get_be16(r.content + 9) == 16,
	       "w878 copies: an extended Get of ME 49 -> length 11, size 16");
	set_be16(c + 2, 0);
	expect(w878_xfer_ext(&ctx, &mib, 0xe11, OMCI_ACT_GET_NEXT, 49, 0x0101, c, 4, rsp, &r) == 0 && r.content_len == 19 &&
	       r.content[0] == OMCI_MR_OK && r.content[3] == 1 && r.content[11] == 2,
	       "w878 copies: an extended Get-Next of ME 49 -> 3 + both rows");

	/* ---- the 60-s timeout, re-armed by each Get-Next, per copy */
	omci_tbl_copy_reset();
	omci_tbl_clock_set(w878_clock);
	w878_now = 1000;
	(void)w878_get(&ctx, &mib, W_B, NULL);
	(void)w878_get(&ctx, &mib, W_C, NULL);
	w878_now = 1000 + 59999;
	expect(w878_next(&ctx, &mib, W_B, 0, NULL, 0) == OMCI_MR_OK, "w878 copies: B live at 59.999 s");
	w878_now += 59999;
	expect(w878_next(&ctx, &mib, W_B, 0, NULL, 0) == OMCI_MR_OK, "w878 copies: B re-armed by its Get-Next");
	expect(w878_next(&ctx, &mib, W_C, 0, NULL, 0) == OMCI_MR_PARAM_ERR,
	       "w878 copies: ME 281's copy, untouched, expired 60 s after its Get -> 3");
	w878_now += 60000;
	expect(w878_next(&ctx, &mib, W_B, 0, NULL, 0) == OMCI_MR_PARAM_ERR, "w878 copies: B expired 60 s after its last Get-Next");
	/*@ an expired copy keeps its key (@0x429ac2-0x429aca): a new Get of C takes C's own slot 1, not the first invalid slot 0 —
	 * so four new copies fill slots 0, 2, 3, 4 and a fifth evicts slot 0, not C */
	ok = w878_get(&ctx, &mib, W_C, NULL) == 0 && w878_get(&ctx, &mib, W_A, NULL) == 0 && w878_get(&ctx, &mib, W_D, NULL) == 0 &&
	     w878_get(&ctx, &mib, W_E, NULL) == 0 && w878_get(&ctx, &mib, W_F, NULL) == 0 && w878_get(&ctx, &mib, W_G, NULL) == 0;
	expect(ok && w878_next(&ctx, &mib, W_C, 0, NULL, 0) == OMCI_MR_OK && w878_next(&ctx, &mib, W_A, 0, NULL, 0) == OMCI_MR_PARAM_ERR,
	       "w878 copies: an expired copy's key is reused by its next Get (C kept; A, in slot 0, evicted)");

	/*@ ---- a failed copy evicts a slot, stays valid and has no timeout (@0x4298a4: no remove, no add on that arm): after the
	 * others expired it is the one valid slot, so the next copies take the expired slots and a later one evicts IT */
	omci_tbl_copy_reset();
	w878_now = 1000;
	ok = w878_get(&ctx, &mib, W_B, NULL) == 0 && w878_get(&ctx, &mib, W_C, NULL) == 0 && w878_get(&ctx, &mib, W_D, NULL) == 0 &&
	     w878_get(&ctx, &mib, W_E, NULL) == 0 && w878_get(&ctx, &mib, W_A, NULL) == 0;
	expect(ok && w878_get(&ctx, &mib, W_X, NULL) == OMCI_MR_ATTR_FAILED,
	       "w878 copies: ME 50 without its ME 47 -> 9 (it evicts slot 0, B)");
	expect(w878_next(&ctx, &mib, W_X, 0, NULL, 0) == OMCI_MR_PARAM_ERR, "w878 copies: the failed copy's Get-Next -> 3 (size 0)");
	w878_now = 62000;   /* B..A expired at 61,000; the failed copy has no timeout */
	ok = w878_get(&ctx, &mib, W_F, NULL) == 0 && w878_get(&ctx, &mib, W_G, NULL) == 0 && w878_get(&ctx, &mib, W_B, NULL) == 0 &&
	     w878_get(&ctx, &mib, W_C, NULL) == 0 && w878_get(&ctx, &mib, W_D, NULL) == 0 && w878_get(&ctx, &mib, W_A, NULL) == 0;
	expect(ok && w878_next(&ctx, &mib, W_B, 0, NULL, 0) == OMCI_MR_OK && w878_next(&ctx, &mib, W_C, 0, NULL, 0) == OMCI_MR_OK,
	       "w878 copies: after the expiry the new copies fill the expired slots (B and C kept)");
	expect(w878_next(&ctx, &mib, W_D, 0, NULL, 0) == OMCI_MR_PARAM_ERR,
	       "w878 copies: the failed copy stayed valid (no timeout), so D evicted it and A then evicted D");
	omci_tbl_clock_set(NULL);

	/* ---- a Delete leaves the copy: stock2's store is touched by empty_get / find only */ /*@ W878 §1 */
	omci_tbl_copy_reset();
	expect(w878_get(&ctx, &mib, W_D, &s) == 0 && s == 87, "w878 copies: D copied (3 rows)");
	{
		int err = 0;
		expect(xfer(&ctx, &mib, 0xe20, OMCI_ACT_DELETE, 301, 1, NULL, 0, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
		       mib_me_create_ex(&ctx, &mib, 301, 1, OMCID_MECREATE_ACTIVE, NULL, &err) != NULL,
		       "w878 copies: ME 301 1 deleted and made again (no rows)");
	}
	expect(w878_next(&ctx, &mib, W_D, 1, d, 29) == OMCI_MR_OK && get_be16(d) == 0x0101,
	       "w878 copies: the Delete left the copy — a Get-Next without a new Get hands out the old rows, as stock2's");
	expect(w878_get(&ctx, &mib, W_D, &s) == 0 && s == 0, "w878 copies: a new Get copies the new (empty) table");
	omci_tbl_copy_reset();
	mib_init(&mib);
}
OMCID_UTEST(t_w878_copies);
