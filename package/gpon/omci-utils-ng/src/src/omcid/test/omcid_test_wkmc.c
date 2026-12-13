/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_test_wkmc.c — the bridge's well-known multicast forwarding entries (TASKS #375, coverage ledger §0 item 1).
 *
 * stock2 omci_api_bridge_init @0x4445c0 deletes 16 IPv4 + 12 IPv6 + 6 MAC entries after writing the bridge row
 * (0x444608-0x44475c), and omci_api_bridge_flooding_modify @0x444314 adds the same 34 for the slot it just enabled
 * (0x44445e-0x444572). The expected request images below are built from stock2's OWN store offsets (the sb / sh / sw
 * displacements cited in omcid_api_bridge.c), independently of our structs: on MIPS (big-endian, the target) every
 * request is compared BYTE FOR BYTE with that image; on the host the same fields are compared through native reads.
 */
#include "omcid_test.h"
#include "base/base.h"
#include <string.h>

#define IOC_SFWD_DEL   0x80540511u
#define IOC_LFWD_DEL   0x8030050eu
#define IOC_IPV4_MOD   0x801c052eu
#define IOC_IPV6_MOD   0x80240538u
#define IOC_MAC_MOD    0x801a0528u

/* stock2 .rodata, re-read here from the same VAs (the test does not share the daemon's tables) */
static const u8 x_ipv4[16][5] = {
	{ 224, 0, 0, 1, 1 }, { 224, 0, 0, 2, 2 }, { 224, 0, 0, 22, 1 }, { 224, 0, 0, 22, 2 },
	{ 224, 0, 0, 4, 1 }, { 224, 0, 0, 4, 2 }, { 224, 0, 0, 5, 1 }, { 224, 0, 0, 5, 2 },
	{ 224, 0, 0, 6, 1 }, { 224, 0, 0, 6, 2 }, { 224, 0, 0, 9, 1 }, { 224, 0, 0, 9, 2 },
	{ 224, 0, 0, 13, 1 }, { 224, 0, 0, 13, 2 }, { 224, 0, 1, 1, 1 }, { 224, 0, 1, 1, 2 },
};
static const u8 x_ipv6_last[12] = { 0x01, 0x02, 0x05, 0x05, 0x06, 0x06, 0x09, 0x09, 0x0a, 0x0a, 0x16, 0x16 };
static const u8 x_ipv6_dir[12]  = { 1, 2, 0, 0, 0, 0, 0, 0, 0, 0, 2, 1 };
static const u8 x_mac[6][6] = {
	{ 0x01, 0x80, 0xc2, 0, 0, 0x00 }, { 0x01, 0x80, 0xc2, 0, 0, 0x03 }, { 0x01, 0x80, 0xc2, 0, 0, 0x0e },
	{ 0x03, 0x00, 0x00, 0, 0, 0x01 }, { 0x09, 0x00, 0x1b, 0xff, 0xff, 0xff }, { 0x09, 0x00, 0x4e, 0, 0, 0x02 },
};

#if !defined(__mips__)
static u32 nat32(const u8 *p) { u32 v; memcpy(&v, p, 4); return v; }
#endif

/* compare one captured request with stock2's byte image: on MIPS the raw bytes, on the host the 32-bit words read
 * natively against the image's big-endian words (byte runs — addresses, MACs — compared raw on both) */
static int same(const struct cap_ev *e, u32 cmd, const u8 *img, u32 len, u32 raw_from)
{
	if (e->cmd != cmd || e->size != len)
		return 0;
#if defined(__mips__)
	(void)raw_from;
	return memcmp(e->buf, img, len) == 0;
#else
	for (u32 o = 0; o < len; o += 4) {
		if (o >= raw_from) {
			if (memcmp(e->buf + o, img + o, len - o) != 0)
				return 0;
			break;
		}
		if (nat32(e->buf + o) != ((u32)img[o] << 24 | (u32)img[o + 1] << 16 | (u32)img[o + 2] << 8 | img[o + 3]))
			return 0;
	}
	return 1;
#endif
}

/*@ stock2 @0x4445c0 IPv4 delete: memset 84, sw ip @+16, sb (b&7)|0x40 @+20, sb 0x81 @+27; length 32 */
static int is_v4_del(const struct cap_ev *e, u32 b, const u8 *ip)
{
	u8 img[32] = { 0 };
	memcpy(img + 16, ip, 4);
	img[20] = (u8)((b & 7u) | 0x40u);
	img[27] = 0x81;
	return same(e, IOC_SFWD_DEL, img, 32, 32);
}
/* IPv6 delete: memset 48, sw bridge(zeb) @+4, memcpy addr @+32; length 48 */
static int is_v6_del(const struct cap_ev *e, u32 b, u32 i)
{
	u8 img[48] = { 0 };
	set_be32(img + 4, b & 0xffu);
	img[32] = 0xff; img[33] = 0x02; img[47] = x_ipv6_last[i];
	return same(e, IOC_LFWD_DEL, img, 48, 32);
}
/*@ @0x443f8c MAC delete: sh mac0..1 @+22, sw mac2..5 @+16, sb b&7 @+20, sb 0x81 @+27, sb |0x20 @+25; length 32 */
static int is_mac_del(const struct cap_ev *e, u32 b, const u8 *mac)
{
	u8 img[32] = { 0 };
	memcpy(img + 16, mac + 2, 4);
	img[20] = (u8)(b & 7u);
	img[22] = mac[0]; img[23] = mac[1];
	img[25] = 0x20;
	img[27] = 0x81;
	return same(e, IOC_SFWD_DEL, img, 32, 32);
}
/*@ @0x444278 IPv4 add: {dir, bridge, slot, port_add 1, fid 0, igmp 0, ip}; length 28 */
static int is_v4_add(const struct cap_ev *e, u32 b, u32 slot, const u8 *ent)
{
	u8 img[28] = { 0 };
	set_be32(img, ent[4]); set_be32(img + 4, b); set_be32(img + 8, slot); set_be32(img + 12, 1);
	memcpy(img + 24, ent, 4);
	return same(e, IOC_IPV4_MOD, img, 28, 24);
}
/* 0x444492-0x4444c4 IPv6 add: {dir, bridge, slot, 0, 0, addr}; length 36 */
static int is_v6_add(const struct cap_ev *e, u32 b, u32 slot, u32 i)
{
	u8 img[36] = { 0 };
	set_be32(img, x_ipv6_dir[i]); set_be32(img + 4, b); set_be32(img + 8, slot);
	img[20] = 0xff; img[21] = 0x02; img[35] = x_ipv6_last[i];
	return same(e, IOC_IPV6_MOD, img, 36, 20);
}
/*@ @0x444238 MAC add: {bridge, slot, port_add 1, fid 0, igmp 0, mac}; length 26 */
static int is_mac_add(const struct cap_ev *e, u32 b, u32 slot, const u8 *mac)
{
	u8 img[26] = { 0 };
	set_be32(img, b); set_be32(img + 4, slot); set_be32(img + 8, 1);
	memcpy(img + 20, mac, 6);
	return same(e, IOC_MAC_MOD, img, 26, 20);
}

/* the 34 deletes starting at ev[k] */
static int deletes_at(const struct cap *c, u32 k, u32 b)
{
	for (u32 i = 0; i < 16; i++)
		if (!is_v4_del(&c->ev[k + i], b, x_ipv4[i]))
			return 0;
	for (u32 i = 0; i < 12; i++)
		if (!is_v6_del(&c->ev[k + 16 + i], b, i))
			return 0;
	for (u32 i = 0; i < 6; i++)
		if (!is_mac_del(&c->ev[k + 28 + i], b, x_mac[i]))
			return 0;
	return 1;
}
static int adds_at(const struct cap *c, u32 k, u32 b, u32 slot)
{
	for (u32 i = 0; i < 16; i++)
		if (!is_v4_add(&c->ev[k + i], b, slot, x_ipv4[i]))
			return 0;
	for (u32 i = 0; i < 12; i++)
		if (!is_v6_add(&c->ev[k + 16 + i], b, slot, i))
			return 0;
	for (u32 i = 0; i < 6; i++)
		if (!is_mac_add(&c->ev[k + 28 + i], b, slot, x_mac[i]))
			return 0;
	return 1;
}
static u32 count_cmd(const struct cap *c, u32 cmd)
{
	u32 n = 0;
	for (u32 i = 0; i < c->n; i++)
		n += c->ev[i].cmd == cmd;
	return n;
}

/* a failing bridge-row read (the fake answers every other ioctl) */
static int fail_bridge_read(struct omci_ctx *ctx, u32 cmd, void *data, u32 size)
{
	int rc = cap_issue(ctx, cmd, data, size);
	if (cmd == OMCID_IOC_GPE_TABLE_ENTRY_GET && ((struct gpe_table_entry *)data)->id == OMCID_GPE_TBL_BRIDGE)
		return -5;
	return rc;
}

static void t_wkmc_bridge_init(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	static struct cap cap;
	u8 rsp[OMCI_FRAME_MAX], c[32];
	struct omci_msg r;

	mib_init(&mib);
	cap_ctx(&ctx, &mib, &cap);
	cap.fake = true;
	msbp_content(c, 0, 0, 0x8000, 0, 0);
	expect(xfer(&ctx, &mib, 0x101, OMCI_ACT_CREATE, 45, 1, c, 17, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK,
	       "wkmc: 45 Create (bridge 0) -> result 0");
	expect(cap.ev[1].cmd == OMCID_IOC_GPE_TABLE_ENTRY_SET && ev_tbl(&cap, 1)->id == OMCID_GPE_TBL_BRIDGE,
	       "wkmc: the bridge row is written BEFORE the deletes (stock2 table_write @0x444600)");
	expect(deletes_at(&cap, 2, 0), "wkmc: bridge 0 — 16 IPv4 / 12 IPv6 / 6 MAC deletes, stock2's request bytes and order");

	/* a second bridge (index 1): the bridge index rides in every key */
	cap.n = cap.total = 0;
	expect(xfer(&ctx, &mib, 0x102, OMCI_ACT_CREATE, 45, 2, c, 17, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
	       deletes_at(&cap, 2, 1), "wkmc: bridge 1 — the 34 deletes carry bridge index 1");
	/* the reserved 0x8000 bridge (index 7) */
	cap.n = cap.total = 0;
	expect(xfer(&ctx, &mib, 0x103, OMCI_ACT_CREATE, 45, 0x8000, c, 17, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
	       deletes_at(&cap, 2, 7), "wkmc: bridge 7 (0x8000) — key byte (7 & 7) | 0x40 = 0x47");

	/* the bridge-row read fails -> stock2 returns -1 before the write and the deletes (0x4445da) */
	{
		struct mib m2;
		static struct cap c2;
		mib_init(&m2);
		cap_ctx(&ctx, &m2, &c2);
		c2.fake = true;
		ctx.dev_issue = fail_bridge_read;
		(void)xfer(&ctx, &m2, 0x104, OMCI_ACT_CREATE, 45, 1, c, 17, rsp, &r);
		expect(count_cmd(&c2, IOC_SFWD_DEL) == 0 && count_cmd(&c2, IOC_LFWD_DEL) == 0,
		       "wkmc: bridge-row read fails -> no delete issued");
	}
}
OMCID_UTEST(t_wkmc_bridge_init);

static void t_wkmc_flooding(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	static struct cap cap;
	u8 rsp[OMCI_FRAME_MAX], c[32];
	struct omci_msg r;
	u32 k = 0;

	mib_init(&mib);
	cap_ctx(&ctx, &mib, &cap);
	cap.fake = true;
	mk_gem_pair(&ctx, &mib, &cap, 5, 0x0140, 9);
	msbp_content(c, 1, 1, 0, 0x10, 0);
	(void)xfer(&ctx, &mib, 0x110, OMCI_ACT_CREATE, 45, 1, c, 17, rsp, &r);
	(void)xfer(&ctx, &mib, 0x111, OMCI_ACT_CREATE, 45, 2, c, 17, rsp, &r);   /* bridge index 1 */

	mbpcd_content(c, 2, 5, 5, 8);   /* on bridge 1, GEM IWTP 5 */
	cap.n = cap.total = 0;
	expect(xfer(&ctx, &mib, 0x112, OMCI_ACT_CREATE, 47, 0x0101, c, 14, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK,
	       "wkmc: 47 (GEM IWTP) on bridge 1 -> result 0");
	while (k < cap.n && cap.ev[k].cmd != IOC_IPV4_MOD)
		k++;
	expect(k > 0 && k + 34 <= cap.n && cap.ev[k - 1].cmd == OMCID_IOC_GPE_TABLE_ENTRY_SET &&
	       ev_tbl(&cap, k - 1)->id == OMCID_GPE_TBL_BRIDGE && ev_tbl(&cap, k - 1)->index == 1 &&
	       (gte_get(ev_tbl(&cap, k - 1), BR_FLOODING_EN) & 0x10u),
	       "wkmc: the adds follow the bridge row's write that enabled slot 4 (stock2 @0x444456)");
	expect(k + 34 <= cap.n && adds_at(&cap, k, 1, 4),
	       "wkmc: slot 4 of bridge 1 — 16 IPv4 / 12 IPv6 / 6 MAC adds, stock2's request bytes and order");
	expect(count_cmd(&cap, IOC_IPV4_MOD) == 16 && count_cmd(&cap, IOC_IPV6_MOD) == 12 &&
	       count_cmd(&cap, IOC_MAC_MOD) == 6, "wkmc: exactly one set of adds per 47 Create");

	/* a second port takes slot 5 */
	mbpcd_content(c, 2, 5, 5, 8);
	cap.n = cap.total = 0;
	(void)xfer(&ctx, &mib, 0x113, OMCI_ACT_CREATE, 47, 0x0102, c, 14, rsp, &r);
	for (k = 0; k < cap.n && cap.ev[k].cmd != IOC_IPV4_MOD; k++)
		;
	expect(k + 34 <= cap.n && adds_at(&cap, k, 1, 5), "wkmc: the second port's adds name slot 5");

	/* the port already listed (a refresh re-runs the 47's update and flooding_modify): stock2 returns 0 before the
	 * write, no adds (0x4443b0) */
	cap.n = cap.total = 0;
	{
		struct me *me = mib_me_find(&mib, 47, 0x0101);
		u32 brd = 0;
		expect(me != NULL && omcid_me_refresh(&ctx, &mib, me) == 0, "wkmc: 47 refresh -> 0");
		for (u32 i = 0; i < cap.n; i++)
			brd += cap.ev[i].cmd == OMCID_IOC_GPE_TABLE_ENTRY_GET && ev_tbl(&cap, i)->id == OMCID_GPE_TBL_BRIDGE;
		expect(brd >= 1 && count_cmd(&cap, IOC_IPV4_MOD) == 0 && count_cmd(&cap, IOC_IPV6_MOD) == 0 &&
		       count_cmd(&cap, IOC_MAC_MOD) == 0, "wkmc: a port already in a slot -> the bridge row read, no adds");
	}
}
OMCID_UTEST(t_wkmc_flooding);
