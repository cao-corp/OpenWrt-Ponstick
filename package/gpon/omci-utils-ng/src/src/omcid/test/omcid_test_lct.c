/* SPDX-License-Identifier: GPL-2.0-only */
/* omcid_test_lct.c — ME 83 PPTP LCT UNI (omcid_me_lct.c): the create / update / destroy driver streams, the Set path, the
 * init's visibility rules and the OMCID-FIX(lct related 290 optional). Each test builds its own ctx + MIB on a small driver
 * model: GETs answer fixed non-zero words (so a SET built from the request instead of the reply is caught), METER_CREATE
 * answers meter 9, one request id can be made to fail. Expected values: omcid_me_lct.c's stock2 citations (DATA). */
#include "omcid_test.h"
#include "omcid_lct.h"
#include "omcid_qos.h"
#include "omcid_uni.h"
#include "base/base.h"
#include <string.h>

struct lev { u32 cmd, size; u32 w[8]; };
struct lrec {
	u32 n;
	struct lev ev[48];
	u32 fail_cmd;
	int fail_rc;
};

static int lct_issue(struct omci_ctx *ctx, u32 cmd, void *data, u32 size)
{
	struct lrec *r = (struct lrec *)ctx->dev_user;
	u32 *w = (u32 *)data;
	if (r->n < ARRAY_LEN(r->ev)) {
		struct lev *e = &r->ev[r->n++];
		e->cmd = cmd;
		e->size = size;
		memset(e->w, 0, sizeof e->w);
		memcpy(e->w, data, size < sizeof e->w ? size : sizeof e->w);
	}
	if (r->fail_cmd && cmd == r->fail_cmd)
		return r->fail_rc;
	if (cmd == OMCID_IOC_GPE_METER_CREATE) {
		w[0] = 9;
	} else if (cmd == OMCID_IOC_GPE_EXC_PROFILE_CFG_GET) {
		w[1] = 0x00000001u;              /* ingress (the profile word stays the request's) */
		w[2] = 0x00000002u;              /* egress */
	} else if (cmd == OMCID_IOC_GPE_LAN_EXC_CFG_GET) {
		w[1] = 5; w[2] = 7; w[3] = 1;    /* profile 5, meter 7, enabled */
	}
	return 0;
}

static void lct_ctx(struct omci_ctx *ctx, struct mib *mib, struct lrec *r)
{
	memset(ctx, 0, sizeof *ctx);
	memset(r, 0, sizeof *r);
	ctx->onu_fd = ctx->onu_fd_nfc = ctx->optic_fd = ctx->optic_fd_nfc = -1;
	ctx->mib = mib;
	ctx->dev_issue = lct_issue;
	ctx->dev_issue_optic = lct_issue;
	ctx->dev_user = r;
	omcid_run_defaults(ctx);
	omcid_omcc_set(ctx, 160);
	ctx->portmap.cnt_lport = 4;
	for (u8 i = 0; i < 4; i++)
		ctx->portmap.map[i] = i;
	(void)mib_init_ex(ctx, mib);           /* no template: the groups' singletons; lct 0xFF -> no ME 83 yet */
	ctx->run.lct_port = 1;
	r->n = 0;
}

static bool ev_is(const struct lrec *r, u32 i, u32 cmd, u32 size)
{
	return i < r->n && r->ev[i].cmd == cmd && r->ev[i].size == size;
}

static u8 set_admin(struct omci_ctx *ctx, struct mib *mib, u16 inst, u8 v, u16 *exec)
{
	static u8 rsp[OMCI_FRAME_MAX];
	struct omci_msg m;
	u8 c[3] = { 0x80, 0x00, v };
	if (xfer(ctx, mib, 0x77, OMCI_ACT_SET, 83, inst, c, 3, rsp, &m) != 0)
		return 0xff;
	*exec = get_be16(m.content + 3);
	return m.content[0];
}

/* the -g1 build on one visible PPTP: ME 83 made, the 8 driver calls of stock2's rows 398-405 in order, maps 28/29 */
static void t_lct_create_stream(void)
{
	static struct mib m;
	static struct omci_ctx ctx;
	static struct lrec r;
	struct me *lct;
	u32 v = 0;
	lct_ctx(&ctx, &m, &r);
	expect(mib_me_create(&m, 11, 0x0101, NULL) != NULL, "lct: a visible PPTP 0x0101");
	r.n = 0;
	expect(mib_lct_create(&ctx, &m) == 0, "lct: mib_lct_create -g1 succeeds");
	lct = mib_me_find(&m, 83, 0x0101);
	expect(lct != NULL && lct->data[0] == 0 && (lct->flags & OMCI_ME_F_INITIALIZED) &&
	       !(lct->flags & OMCID_ME_F_ADMIN_LOCKED), "lct: ME 83 0x0101, unlocked, initialised");
	expect(r.n == 8, "lct: create + init update = 8 driver calls (stock2 rows 398-405)");
	expect(ev_is(&r, 0, OMCID_IOC_GPE_METER_CREATE, 4), "lct #0 METER_CREATE");
	expect(ev_is(&r, 1, OMCID_IOC_GPE_METER_CFG_SET, 28) && r.ev[1].w[0] == 9 && r.ev[1].w[1] == 0x7a1200 &&
	       r.ev[1].w[2] == 0x7a1200 && r.ev[1].w[3] == 0x3a980 && r.ev[1].w[4] == 0x3a980 && r.ev[1].w[5] == 0 &&
	       r.ev[1].w[6] == 2, "lct #1 METER_CFG_SET {9, 8e6, 8e6, 240000, 240000, 0, 2}");
	expect(ev_is(&r, 2, OMCID_IOC_GPE_LAN_EXC_CFG_GET, 16) && r.ev[2].w[0] == 0, "lct #2 LAN_EXCEPTION_CFG_GET {lport 0}");
	expect(ev_is(&r, 3, OMCID_IOC_GPE_LAN_EXC_CFG_SET, 16) && r.ev[3].w[0] == 0 && r.ev[3].w[1] == 5 &&
	       r.ev[3].w[2] == 9 && r.ev[3].w[3] == 1, "lct #3 LAN_EXCEPTION_CFG_SET {0, profile as read, meter 9, enable 1}");
	expect(ev_is(&r, 4, OMCID_IOC_GPE_EXC_PROFILE_CFG_GET, 12) && r.ev[4].w[0] == 1, "lct #4 EXC_PROFILE_GET {1}");
	expect(ev_is(&r, 5, OMCID_IOC_GPE_EXC_PROFILE_CFG_SET, 12) && r.ev[5].w[0] == 1 &&
	       r.ev[5].w[1] == (0x1u | 0x10488000u) && r.ev[5].w[2] == 2,
	       "lct #5 EXC_PROFILE_SET: unlocked -> ingress |= 0x10488000, egress as read");
	expect(ev_is(&r, 6, OMCID_IOC_GPE_LAN_EXC_CFG_GET, 16) && r.ev[6].w[0] == 0, "lct #6 LAN_EXCEPTION_CFG_GET {0}");
	expect(ev_is(&r, 7, OMCID_IOC_GPE_LAN_EXC_CFG_SET, 16) && r.ev[7].w[0] == 0 && r.ev[7].w[1] == 1 &&
	       r.ev[7].w[2] == 7 && r.ev[7].w[3] == 1, "lct #7 LAN_EXCEPTION_CFG_SET {0, profile 1, meter + enable as read}");
	expect(omcid_uni_map_index_get(OMCID_UNI_MAP_LCT, 0x0101, &v) == 0 && v == 0, "lct: map 28 0x0101 -> lport 0");
	expect(omcid_uni_map_index_get(OMCID_UNI_MAP_LCT_METER, 0x0101, &v) == 0 && v == 9, "lct: map 29 0x0101 -> meter 9");
	expect(!(mib_me_find(&m, 11, 0x0101)->flags & OMCID_ME_F_HIDDEN), "lct: one visible PPTP -> it stays visible");
}

/* Set: locked -> the exception bits cleared + flag; unchanged -> no driver call; admin 2 -> attribute 1 fails validate;
 * an update failure -> result 3 with the Set mask, data not committed; Delete -> meter off, meter deleted, bits cleared,
 * both maps emptied */
static void t_lct_set_delete(void)
{
	static struct mib m;
	static struct omci_ctx ctx;
	static struct lrec r;
	struct me *lct;
	u16 exec = 0;
	u32 v = 0;
	lct_ctx(&ctx, &m, &r);
	(void)mib_me_create(&m, 11, 0x0101, NULL);
	(void)mib_lct_create(&ctx, &m);
	lct = mib_me_find(&m, 83, 0x0101);
	r.n = 0;
	expect(set_admin(&ctx, &m, 0x0101, 1, &exec) == OMCI_MR_OK && lct && lct->data[0] == 1 &&
	       (lct->flags & OMCID_ME_F_ADMIN_LOCKED), "lct Set 1: OK, stored, locked flag");
	expect(r.n == 4 && ev_is(&r, 1, OMCID_IOC_GPE_EXC_PROFILE_CFG_SET, 12) &&
	       r.ev[1].w[1] == (0x1u | 0x10488000u) &&
	       ev_is(&r, 3, OMCID_IOC_GPE_LAN_EXC_CFG_SET, 16) && r.ev[3].w[1] == 1,
	       "lct Set 1: profile ingress keeps 0x10488000 (decoupled from OLT lock), LAN port on profile 1");
	r.n = 0;
	expect(set_admin(&ctx, &m, 0x0101, 1, &exec) == OMCI_MR_OK && r.n == 0, "lct Set of the same value: no driver call");
	expect(set_admin(&ctx, &m, 0x0101, 2, &exec) == OMCI_MR_PARAM_ERR && exec == 0x8000 && lct->data[0] == 1 && r.n == 0,
	       "lct Set 2: validate (UINT max 1) refuses attribute 1, nothing applied");
	r.fail_cmd = OMCID_IOC_GPE_EXC_PROFILE_CFG_SET;
	r.fail_rc = -5;
	expect(set_admin(&ctx, &m, 0x0101, 0, &exec) == OMCI_MR_PARAM_ERR && exec == 0x8000 && lct->data[0] == 1 &&
	       !(lct->flags & OMCID_ME_F_ADMIN_LOCKED),
	       "lct Set 0 with a failing driver: result 3 + the Set mask, data not committed, the flag already changed (stock2)");
	r.fail_cmd = 0;
	r.n = 0;
	expect(mib_me_delete_ex(&ctx, &m, 83, 0x0101) == OMCI_MR_OK && !mib_me_find(&m, 83, 0x0101), "lct Delete");
	/* OMCID-FIX(lct punt kept), W1035: stock2's 7 calls end with the locked update (EXC_PROFILE GET / SET clearing
	 * 0x10488000, LAN_EXCEPTION GET / SET): ours stops after the meter — the management punt stays */
	expect(r.n == 3 && ev_is(&r, 0, OMCID_IOC_GPE_LAN_EXC_CFG_GET, 16) &&
	       ev_is(&r, 1, OMCID_IOC_GPE_LAN_EXC_CFG_SET, 16) && r.ev[1].w[2] == 9 && r.ev[1].w[3] == 0 &&
	       ev_is(&r, 2, OMCID_IOC_GPE_METER_DELETE, 4) && r.ev[2].w[0] == 9,
	       "lct punt kept: the destroy turns the exception meter off and deletes it (stock2's), nothing more");
	{
		bool cleared = false;
		for (u32 i = 0; i < r.n; i++)
			cleared = cleared || r.ev[i].cmd == OMCID_IOC_GPE_EXC_PROFILE_CFG_SET;
		expect(!cleared, "lct punt kept: no exception profile write at the teardown (the bits that punt lct0 stay set)");
	}
	expect(omcid_uni_map_index_get(OMCID_UNI_MAP_LCT, 0x0101, &v) == OMCI_API_NOT_FOUND &&
	       omcid_uni_map_index_get(OMCID_UNI_MAP_LCT_METER, 0x0101, &v) == OMCI_API_NOT_FOUND, "lct destroy: maps 28/29 empty");
	/* the rebuild (an in-process MIB reset / re-registration): a new meter, bound; the init's update ORs the bits again */
	r.n = 0;
	expect(mib_lct_create(&ctx, &m) == 0 && r.n == 8 && ev_is(&r, 0, OMCID_IOC_GPE_METER_CREATE, 4) &&
	       ev_is(&r, 5, OMCID_IOC_GPE_EXC_PROFILE_CFG_SET, 12) && (r.ev[5].w[1] & 0x10488000u) == 0x10488000u,
	       "lct punt kept: the rebuild makes its meter and sets the bits as stock2's start does");
}

/* OMCID-FIX(lct punt kept) through the whole MIB: a teardown of everything (mib_destroy_ex: a stop, a MIB reset, a
 * re-registration) leaves the exception profile's management bits set — measured on a driver model that keeps profile 1 */
static u32 g_prof1;
static int lct_keep_issue(struct omci_ctx *ctx, u32 cmd, void *data, u32 size)
{
	u32 *w = (u32 *)data;
	if (cmd == OMCID_IOC_GPE_EXC_PROFILE_CFG_SET && w[0] == OMCID_LCT_EXC_PROFILE)
		g_prof1 = w[1];
	if (cmd == OMCID_IOC_GPE_EXC_PROFILE_CFG_GET && w[0] == OMCID_LCT_EXC_PROFILE) {
		(void)lct_issue(ctx, cmd, data, size);
		w[1] = g_prof1;
		return 0;
	}
	return lct_issue(ctx, cmd, data, size);
}

static void t_lct_punt_kept(void)
{
	static struct mib m;
	static struct omci_ctx ctx;
	static struct lrec r;
	u16 exec = 0;
	lct_ctx(&ctx, &m, &r);
	ctx.dev_issue = lct_keep_issue;
	g_prof1 = 0;
	(void)mib_me_create(&m, 11, 0x0101, NULL);
	expect(mib_lct_create(&ctx, &m) == 0 && g_prof1 == 0x10488000u, "lct punt kept: the start sets profile 1's bits");
	(void)mib_destroy_ex(&ctx, &m);
	expect(!mib_me_find(&m, 83, 0x0101) && g_prof1 == 0x10488000u,
	       "lct punt kept: after the teardown of the whole MIB profile 1 still punts management (stock2: 0)");
	(void)mib_init_ex(&ctx, &m);
	ctx.run.lct_port = 1;
	(void)mib_me_create(&m, 11, 0x0101, NULL);
	expect(mib_lct_create(&ctx, &m) == 0 && g_prof1 == 0x10488000u, "lct punt kept: the rebuild keeps them set");
	expect(set_admin(&ctx, &m, 0x0101, 1, &exec) == OMCI_MR_OK && g_prof1 == 0x10488000u,
	       "lct punt kept: an admin LOCK preserves profile 1 punt bits (decoupled from OLT lock)");
}

/* the init's visibility rules: two visible PPTPs -> this port's PPTP + UNI-G + 802.1X package hidden (the 290 is
 * optional: OMCID-FIX(lct related 290 optional)), un-hidden by the shutdown; a hidden PPTP needs a VEIP of the instance;
 * a template image byte 1 starts locked; a driver failure in create leaves no ME and empty maps */
static void t_lct_init_rules(void)
{
	static struct mib m;
	static struct omci_ctx ctx;
	static struct lrec r;
	struct me *p1, *p2, *g1;
	u32 v = 0;
	lct_ctx(&ctx, &m, &r);
	p1 = mib_me_create(&m, 11, 0x0101, NULL);
	p2 = mib_me_create(&m, 11, 0x0102, NULL);
	g1 = mib_me_create(&m, 264, 0x0101, NULL);
	expect(p1 && p2 && g1 && mib_lct_create(&ctx, &m) == 0 && mib_me_find(&m, 83, 0x0101),
	       "lct: two visible PPTPs and no ME 290 -> ME 83 still made (stock2 fails here: the fix)");
	expect((p1->flags & OMCID_ME_F_HIDDEN) && (g1->flags & OMCID_ME_F_HIDDEN) && !(p2->flags & OMCID_ME_F_HIDDEN),
	       "lct: the LCT port's PPTP and UNI-G hidden, the other PPTP not");
	(void)mib_me_delete_ex(&ctx, &m, 83, 0x0101);
	expect(!(p1->flags & OMCID_ME_F_HIDDEN) && !(g1->flags & OMCID_ME_F_HIDDEN), "lct shutdown: un-hidden again");

	/* a hidden PPTP and no VEIP: -16, nothing issued, nothing left */
	p1->flags |= OMCID_ME_F_HIDDEN;
	r.n = 0;
	expect(mib_lct_create(&ctx, &m) != 0 && !mib_me_find(&m, 83, 0x0101) && r.n == 0 &&
	       omcid_uni_map_index_get(OMCID_UNI_MAP_LCT, 0x0101, &v) == OMCI_API_NOT_FOUND,
	       "lct: PPTP hidden, no VEIP 0x0101 -> no ME 83, no driver call");
	/* with the VEIP: the VEIPs are counted (one) -> nothing more hidden */
	expect(mib_me_create(&m, 329, 0x0101, NULL) != NULL && mib_lct_create(&ctx, &m) == 0 &&
	       mib_me_find(&m, 83, 0x0101) && !(mib_me_find(&m, 329, 0x0101)->flags & OMCID_ME_F_HIDDEN),
	       "lct: PPTP hidden + one VEIP -> ME 83, the VEIP stays visible");
	(void)mib_me_delete_ex(&ctx, &m, 83, 0x0101);
	expect((p1->flags & OMCID_ME_F_HIDDEN) != 0,
	       "lct shutdown (VEIP case): related_prop_set works on the VEIP when one exists — the hidden PPTP stays hidden");
}

/* a template image (byte 1 = locked); create failures; the "meter already mapped" short-cut; a UNI id with low byte 0 */
static void t_lct_create_paths(void)
{
	static struct mib m;
	static struct omci_ctx ctx;
	static struct lrec r;
	struct me *lct;
	int err = 0;
	u32 v = 0;
	const u8 locked[1] = { 1 };
	lct_ctx(&ctx, &m, &r);
	(void)mib_me_create(&m, 11, 0x0101, NULL);
	lct = mib_me_create_ex(&ctx, &m, 83, 0x0101, OMCID_MECREATE_ACTIVE, locked, &err);
	expect(lct && err == 0 && lct->data[0] == 1 && (lct->flags & OMCID_ME_F_ADMIN_LOCKED) && r.n == 8 &&
	       r.ev[5].w[1] == (0x1u | 0x10488000u), "lct: image byte 1 -> created locked, init update keeps punt bits");
	(void)mib_me_delete_ex(&ctx, &m, 83, 0x0101);

	r.n = 0;
	r.fail_cmd = OMCID_IOC_GPE_METER_CREATE;
	r.fail_rc = -1;
	expect(mib_lct_create(&ctx, &m) != 0 && !mib_me_find(&m, 83, 0x0101), "lct: METER_CREATE fails -> no ME 83");
	expect(r.n == 1 && omcid_uni_map_index_get(OMCID_UNI_MAP_LCT, 0x0101, &v) == OMCI_API_NOT_FOUND,
	       "lct: the failed init's shutdown runs destroy (no meter: map 28 removed, the punt left as it was — lct punt kept)");
	r.fail_cmd = 0;

	expect(omcid_uni_map_explicit(OMCID_UNI_MAP_LCT_METER, 0x0101, 3) == 0, "lct: a meter pre-mapped to 0x0101");
	r.n = 0;
	expect(omci_api_pptp_lct_uni_create(&ctx, 0x0101) == 0 && r.n == 0 &&
	       omcid_uni_map_index_get(OMCID_UNI_MAP_LCT, 0x0101, &v) == 0,
	       "lct create: map 29 already holds the id -> 0, no driver call (map 28 still made)");
	expect(omci_api_pptp_lct_uni_create(&ctx, 0x0101) != 0, "lct create twice: map 28 refuses the second pin");
	expect(omci_api_pptp_lct_uni_create(&ctx, 0x0100) != 0, "lct create: UNI id low byte 0 -> uni2lan error");
	r.n = 0;
	expect(omci_api_lan_exception_setup(&ctx, OMCID_LAN_EXC_NO_PORT, 4, 0, 0, 0, 0) == 0 && r.n == 2,
	       "lan exception setup on port 0xFF: the profile only (no LAN-port leg)");
}

OMCID_UTEST(t_lct_create_stream);
OMCID_UTEST(t_lct_set_delete);
OMCID_UTEST(t_lct_init_rules);
OMCID_UTEST(t_lct_create_paths);
OMCID_UTEST(t_lct_punt_kept);
