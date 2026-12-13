/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_test_gemloop.c — ME 266 GEM interworking TP: the tail of its update (TASKS #375, coverage ledger §0 items 3 + 4).
 *   item 4 — stock2 omci_api_gem_interworking_tp_update @0x43b0b0's legs after the bind: the GEM loop (@0x444fcc,
 *            FIO_GPE_GEM_LOOP_CFG_SET 0x80100534), the bridge-port walk for a bidirectional GEM port, the bridge direction
 *            set; and the update @0x4172bc's ME 47 walks + its "CTP ptr 0 -> nothing" rule.
 *   item 3 — attribute 6 (Operational state) read live by its get handler @0x4170f0 on every Get and in me_attr_get.
 * The fake driver: cap_issue's table store + GEM_PORT_GET answering gpix and a scripted data_direction. */
#include "omcid_test.h"
#include "omcid_uni.h"   /* the LAN-port table fields */
#include "base/base.h"
#include <string.h>
#include <sys/socket.h>

#define IOC_LOOP 0x80100534u

static u32 g_dir;   /* the data_direction GEM_PORT_GET answers */

static int t_issue(struct omci_ctx *ctx, u32 cmd, void *data, u32 size)
{
	int rc = cap_issue(ctx, cmd, data, size);
	if (cmd == OMCID_IOC_GPE_GEM_PORT_GET)
		((struct gpe_gem_port *)data)->data_direction = g_dir;
	return rc;
}

/* 268 (port id, T-CONT 1, bidirectional) + its QoS context, then a 266 with the given option / service profile */
static int mk_iwtp(struct omci_ctx *ctx, struct mib *mib, struct cap *cap, u16 inst, u16 port_id, u32 gpix, u16 ctp,
		   u8 iw, u16 svc)
{
	u8 rsp[OMCI_FRAME_MAX], c[16];
	struct omci_msg r;
	struct me *m;
	(void)mib_me_create(mib, 262, 1, NULL);
	if ((m = mib_me_create(mib, 278, 0xff00, NULL)) != NULL)
		m->data[1] = 1;
	for (u16 q = 0; q < 8; q++)
		if ((m = mib_me_create(mib, 277, (u16)(0x8000 + q), NULL)) != NULL) {
			m->data[13] = 0xff; m->data[14] = 0x00;
		}
	cap->bind[cap->nbind].gem_port_id = port_id;
	cap->bind[cap->nbind].gpix = gpix;
	cap->nbind++;
	set_be16(c, port_id); set_be16(c + 2, 1); c[4] = 3;
	set_be16(c + 5, 0xffff); set_be16(c + 7, 0xffff); set_be16(c + 9, 0xffff); set_be16(c + 11, 0xffff);
	(void)xfer(ctx, mib, 0x300, OMCI_ACT_CREATE, 268, inst, c, 13, rsp, &r);
	set_be16(c, ctp); c[2] = iw; set_be16(c + 3, svc); set_be16(c + 5, 0); set_be16(c + 7, 0);
	cap->n = cap->total = 0;
	if (xfer(ctx, mib, 0x301, OMCI_ACT_CREATE, 266, inst, c, 9, rsp, &r) != 0)
		return -1;
	return r.content[0];
}

static int set_loopback(struct omci_ctx *ctx, struct mib *mib, struct cap *cap, u16 inst, u8 v)
{
	u8 rsp[OMCI_FRAME_MAX], c[3];
	struct omci_msg r;
	set_be16(c, 0x0100); c[2] = v;   /* attr 8 GAL loopback configuration */
	cap->n = cap->total = 0;
	if (xfer(ctx, mib, 0x302, OMCI_ACT_SET, 266, inst, c, 3, rsp, &r) != 0)
		return -1;
	return r.content[0];
}

static int find(const struct cap *c, u32 cmd)
{
	for (u32 i = 0; i < c->n; i++)
		if (c->ev[i].cmd == cmd)
			return (int)i;
	return -1;
}

/* the 16-B {gem_port_index, aux_index, gem_port_loop_en, mac_swap} */
static int loop_is(const struct cap *c, int k, u32 gpix, u32 aux, u32 en)
{
	const u32 *w;
	if (k < 0 || (u32)k >= c->n)
		return 0;
	w = (const u32 *)c->ev[k].buf;
	return c->ev[k].size == 16 && w[0] == gpix && w[1] == aux && w[2] == en && w[3] == en;
}

static void t_gemloop(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	static struct cap cap;
	struct fake_row *ds, *us;
	int k;

	mib_init(&mib);
	cap_ctx(&ctx, &mib, &cap);
	cap.fake = true;
	ctx.dev_issue = t_issue;
	g_dir = 0;
	ds = fake_row(&cap, OMCID_GPE_TBL_DS_GEM_PORT, 9, true);
	ds->data[0] = 0x12;                 /* bridge_port_index0 = 0x12 */
	ds->data[3] = 1u << 31;             /* DSG_VALID */
	us = fake_row(&cap, OMCID_GPE_TBL_US_GEM_PORT, 9, true);
	us->data[0] = 0x33;                 /* egress_queue_index */
	us->data[1] = 1u << 31;             /* USG_VALID */

	/* Create, loopback 0: GEM_PORT_GET, the DS row read (size 16), LOOP {9, DS bridge port 0x12, 0, 0} */
	expect(mk_iwtp(&ctx, &mib, &cap, 5, 0x0140, 9, 5, 1, 2) == OMCI_MR_OK, "gemloop: 266 Create -> 0");
	k = find(&cap, IOC_LOOP);
	expect(k == 2 && cap.ev[0].cmd == OMCID_IOC_GPE_GEM_PORT_GET && cap.ev[1].cmd == OMCID_IOC_GPE_TABLE_ENTRY_GET &&
	       ev_tbl(&cap, 1)->id == OMCID_GPE_TBL_DS_GEM_PORT && ev_tbl(&cap, 1)->index == 9 &&
	       cap.ev[1].size == 16u + OMCID_GPE_SZ_DS_GEM_PORT && loop_is(&cap, k, 9, 0x12, 0) && cap.n == 3,
	       "gemloop: Create (loopback 0) -> GEM_PORT_GET, DS row 9 read, LOOP_CFG_SET {9, 0x12, 0, 0} (16 B), nothing else");

	/* Set loopback 1: DS + US rows (US size 8), LOOP {9, US egress queue 0x33, 1, 1}; the DS bridge port is saved (the
	 * 268 Create rewrote the US row: its fields are set again here) */
	us = fake_row(&cap, OMCID_GPE_TBL_US_GEM_PORT, 9, true);
	us->data[0] = (us->data[0] & ~0xffu) | 0x33u;
	us->data[1] |= 1u << 31;
	expect(set_loopback(&ctx, &mib, &cap, 5, 1) == OMCI_MR_OK, "gemloop: Set loopback 1 -> 0");
	k = find(&cap, IOC_LOOP);
	expect(k >= 2 && cap.ev[k - 1].cmd == OMCID_IOC_GPE_TABLE_ENTRY_GET && ev_tbl(&cap, (u32)k - 1)->id ==
	       OMCID_GPE_TBL_US_GEM_PORT && cap.ev[k - 1].size == 16u + OMCID_GPE_SZ_US_GEM_PORT && loop_is(&cap, k, 9, 0x33, 1),
	       "gemloop: loopback 1 -> US row read, LOOP_CFG_SET {9, 0x33 (US egress queue), 1, 1}");

	/* the DS row's bridge port changes; loopback 0 restores the SAVED one (0x12), not the current (0x20) */
	ds->data[0] = 0x20;
	(void)set_loopback(&ctx, &mib, &cap, 5, 0);
	k = find(&cap, IOC_LOOP);
	expect(loop_is(&cap, k, 9, 0x12, 0), "gemloop: loopback 0 -> the saved bridge port 0x12 (@0x4450ce), not the row's 0x20");

	/* loop on with the US row invalid -> -1 before the ioctl (no LOOP_CFG_SET) */
	us->data[1] = 0;
	(void)set_loopback(&ctx, &mib, &cap, 5, 1);
	expect(find(&cap, IOC_LOOP) < 0, "gemloop: loopback 1 with the US row invalid -> no LOOP_CFG_SET");

	/* interworking option 6 (downstream broadcast) -> no loop leg */
	expect(mk_iwtp(&ctx, &mib, &cap, 6, 0x0141, 10, 6, 6, 2) == OMCI_MR_OK && find(&cap, IOC_LOOP) < 0,
	       "gemloop: interworking option 6 -> no loop leg (@0x43b1f0)");

	/*@ GEM port network CTP ptr 0 with no CTP 0: stock2's validate (0x41740c) flags attribute 1 -> the Create answers 3,
	 * nothing driven (its update's own CTP-ptr-0 return @0x4172f4 is never reached from a Create) */
	expect(mk_iwtp(&ctx, &mib, &cap, 7, 0x0142, 11, 0, 1, 2) == OMCI_MR_PARAM_ERR && cap.total == 0,
	       "gemloop: CTP ptr 0 -> Create 3 (validate), no ioctl");
}
OMCID_UTEST(t_gemloop);

/* a bidirectional GEM port bridged (option 1) to a bridge with an IP-host port (TP 4): LAN 4 bound to that port (base
 * queue 160), made valid, its 802.1x state 0; the bridge's direction |= 3 */
static void t_gemloop_walk(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	static struct cap cap;
	u8 rsp[OMCI_FRAME_MAX], c[32];
	struct omci_msg r;
	u32 bp = 99;

	mib_init(&mib);
	cap_ctx(&ctx, &mib, &cap);
	cap.fake = true;
	ctx.dev_issue = t_issue;
	g_dir = 1;   /* the 47's own update: not bidirectional */
	msbp_content(c, 0, 0, 0, 0, 0);
	(void)xfer(&ctx, &mib, 0x310, OMCI_ACT_CREATE, 45, 1, c, 17, rsp, &r);
	mbpcd_content(c, 1, 4, 1, 0);
	(void)xfer(&ctx, &mib, 0x311, OMCI_ACT_CREATE, 47, 0x0301, c, 14, rsp, &r);
	expect(omci_map_index_get(&ctx, OMCI_MAP_MACBRIDGEPORT, 0x0301, &bp) == OMCI_API_SUCCESS,
	       "gemloop walk: the TP 4 port has a bridge-port index");
	/* clear the LAN 4 row the 47 create may have touched */
	{
		struct fake_row *lp = fake_row(&cap, OMCID_GPE_TBL_LAN_PORT, 4, true);
		memset(lp->data, 0, sizeof lp->data);
	}
	ctx.api.bridge[0].direction = 0;
	g_dir = 3;
	expect(mk_iwtp(&ctx, &mib, &cap, 5, 0x0140, 9, 5, 1, 1) == OMCI_MR_OK, "gemloop walk: 266 (option 1, bridge 1) -> 0");
	expect(rowget(&cap, OMCID_GPE_TBL_LAN_PORT, 4, LP_BASE_QUEUE) == 160 &&
	       rowget(&cap, OMCID_GPE_TBL_LAN_PORT, 4, LP_IW_OPTION) == 0 &&
	       rowget(&cap, OMCID_GPE_TBL_LAN_PORT, 4, LP_IW_INDEX) == bp &&
	       rowget(&cap, OMCID_GPE_TBL_LAN_PORT, 4, LP_VALID) == 1 &&
	       rowget(&cap, OMCID_GPE_TBL_LAN_PORT, 4, LP_DOT1X_STATE) == 1,
	       "gemloop walk: LAN 4 -> base queue 160, option 0, index = the port, valid, 802.1x state 0 (@0x43b2b8-0x43b2cc)");
	expect(ctx.api.bridge[0].direction == 3, "gemloop walk: option 1 -> the bridge's direction |= 3 (@0x43b2f2)");

	/* not bidirectional: no LAN-port write, the direction still ORed with the GEM port's */
	{
		struct fake_row *lp = fake_row(&cap, OMCID_GPE_TBL_LAN_PORT, 4, true);
		memset(lp->data, 0, sizeof lp->data);
	}
	ctx.api.bridge[0].direction = 0;
	g_dir = 2;
	(void)mk_iwtp(&ctx, &mib, &cap, 6, 0x0141, 10, 6, 1, 1);
	expect(rowget(&cap, OMCID_GPE_TBL_LAN_PORT, 4, LP_BASE_QUEUE) == 0 && ctx.api.bridge[0].direction == 2,
	       "gemloop walk: data_direction 2 -> no port walk, direction |= 2");
}
OMCID_UTEST(t_gemloop_walk);

/* item 3: attribute 6 read live. A Get of attr 6 runs the getter once (GEM_PORT_GET of the CTP's port id); a Get of two
 * attributes runs it twice (once per requested attribute) even without attr 6; the stored byte never changes */
static void t_gemiwtp_opstate(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	static struct cap cap;
	struct fake_row *ds;
	u8 rsp[OMCI_FRAME_MAX], c[2];
	struct omci_msg r;
	struct me *me;
	u32 gets = 0;
	u8 v = 0x55;

	mib_init(&mib);
	cap_ctx(&ctx, &mib, &cap);
	cap.fake = true;
	ctx.dev_issue = t_issue;
	g_dir = 2;   /* downstream only: the DS row decides */
	ds = fake_row(&cap, OMCID_GPE_TBL_DS_GEM_PORT, 9, true);
	ds->data[3] = 0;   /* DS row invalid -> disabled (1) */
	(void)mk_iwtp(&ctx, &mib, &cap, 5, 0x0140, 9, 5, 1, 2);
	me = mib_me_find(&mib, 266, 5);
	expect(me != NULL, "opstate: 266 created");
	if (!me)
		return;
	me->data[8] = 0x77;   /* a stored byte the getter must never overwrite */

	set_be16(c, 0x0400);   /* attr 6 */
	cap.n = cap.total = 0;
	expect(xfer(&ctx, &mib, 0x320, OMCI_ACT_GET, 266, 5, c, 2, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
	       r.content[3] == 1, "opstate: Get attr 6 -> 1 (disabled: the DS row is invalid)");
	expect(cap.n == 2 && cap.ev[0].cmd == OMCID_IOC_GPE_GEM_PORT_GET &&
	       ((const struct gpe_gem_port *)cap.ev[0].buf)->gem_port_id == 0x0140 &&
	       cap.ev[1].cmd == OMCID_IOC_GPE_TABLE_ENTRY_GET && ev_tbl(&cap, 1)->id == OMCID_GPE_TBL_DS_GEM_PORT,
	       "opstate: GEM_PORT_GET {the CTP's port id 0x0140}, then the DS row (op_state_get @0x43b378)");
	ds->data[3] = 1u << 31;
	expect(xfer(&ctx, &mib, 0x321, OMCI_ACT_GET, 266, 5, c, 2, rsp, &r) == 0 && r.content[3] == 0,
	       "opstate: DS row valid -> 0 (enabled)");
	expect(me->data[8] == 0x77, "opstate: the stored attribute 6 is untouched");

	set_be16(c, 0xc000);   /* attrs 1 + 2, no attr 6 */
	cap.n = cap.total = 0;
	(void)xfer(&ctx, &mib, 0x322, OMCI_ACT_GET, 266, 5, c, 2, rsp, &r);
	for (u32 i = 0; i < cap.n; i++)
		gets += cap.ev[i].cmd == OMCID_IOC_GPE_GEM_PORT_GET;
	expect(gets == 2, "opstate: Get of attrs 1+2 runs the getter twice (once per requested attribute, 0x429aec)");

	cap.n = cap.total = 0;
	expect(omcid_me_attr_get(&ctx, &mib, me, 6, &v, 1) == 0 && v == 0 && cap.n == 2,
	       "opstate: me_attr_get (and the MIB-upload snapshot) reads it live through data_read");
}
OMCID_UTEST(t_gemiwtp_opstate);
