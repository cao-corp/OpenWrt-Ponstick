/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_test_settable.c — Set-table (action 29) on ME 49 and ME 301 (TASKS #375, coverage ledger §0 item 5). Both
 * stock2 records carry the generic set_table 0x42a380 in actions[29] (DATA); ours routes it through the table framework's
 * omci_tbl_set_table to the misc group's table legs (49: the MAC filter rows, 301: the default MD level rows). */
#include "omcid_test.h"
#include "omcid_misc.h"
#include "crc32/crc32.h"
#include <string.h>

static int mk_ext(u8 *buf, u16 tci, u8 action, u16 cls, u16 inst, const u8 *content, u32 clen)
{
	u32 crc;
	set_be16(buf, tci);
	buf[2] = (u8)(action | OMCI_MT_AR);
	buf[3] = OMCI_DEV_EXTENDED;
	set_be16(buf + 4, cls);
	set_be16(buf + 6, inst);
	set_be16(buf + 8, (u16)clen);
	if (clen)
		memcpy(buf + 10, content, clen);
	crc = crc32_aal5(buf, 10 + clen);
	buf[10 + clen] = (u8)(crc >> 24);
	buf[11 + clen] = (u8)(crc >> 16);
	buf[12 + clen] = (u8)(crc >> 8);
	buf[13 + clen] = (u8)crc;
	return (int)(14 + clen);
}

/* the result byte of an extended request, or -1 */
static int ext(struct omci_ctx *ctx, struct mib *mib, u16 tci, u8 action, u16 cls, u16 inst, const u8 *c, u32 clen)
{
	static u8 req[OMCI_FRAME_MAX], rsp[OMCI_FRAME_MAX];
	struct omci_msg r;
	int n = mk_ext(req, tci, action, cls, inst, c, clen);
	n = msg_handle(ctx, mib, req, (u32)n, rsp, OMCI_FRAME_MAX);
	if (n <= 0 || omci_parse(rsp, (u32)n, &r) != 0 || r.content_len < 1)
		return -1;
	return r.content[0];
}

static void row49(u8 *p, u8 idx, u8 fb, u8 last)
{
	p[0] = idx; p[1] = fb;
	p[2] = 0x00; p[3] = 0x11; p[4] = 0x22; p[5] = 0x33; p[6] = 0x44; p[7] = last;
}

static u32 adds(const struct cap *c, u8 *last_bytes)
{
	u32 n = 0;
	for (u32 i = 0; i < c->n; i++)
		if (c->ev[i].cmd == OMCID_IOC_GPE_MAC_FILTER_ADD)
			last_bytes[n++] = ((const struct gpe_mac_filter_io *)c->ev[i].buf)->mac[5];
	return n;
}

static void t_settable_49(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	static struct cap cap;
	u8 rsp[OMCI_FRAME_MAX], c[64], last[8];
	struct omci_msg r;

	mib_init(&mib);
	cap_ctx(&ctx, &mib, &cap);
	cap.fake = true;
	mk_gem_pair(&ctx, &mib, &cap, 5, 0x0140, 9);
	msbp_content(c, 1, 1, 0, 0, 0);
	(void)xfer(&ctx, &mib, 0x400, OMCI_ACT_CREATE, 45, 1, c, 17, rsp, &r);
	mbpcd_content(c, 1, 5, 5, 0);
	(void)xfer(&ctx, &mib, 0x401, OMCI_ACT_CREATE, 47, 0x0101, c, 14, rsp, &r);
	expect(mib_me_find(&mib, 49, 0x0101) != NULL, "settable: 49 exists (child of 47)");

	/* two add rows in one Set-table -> each through the MAC-filter leg, in order */
	set_be16(c, 0x8000);
	row49(c + 2, 0, 0x80, 0xa1);
	row49(c + 10, 1, 0x80, 0xa2);
	cap.n = cap.total = 0;
	expect(ext(&ctx, &mib, 0x402, OMCI_ACT_SET_TABLE, 49, 0x0101, c, 18) == OMCI_MR_OK,
	       "settable 49: two add rows -> result 0");
	expect(adds(&cap, last) == 2 && last[0] == 0xa1 && last[1] == 0xa2,
	       "settable 49: MAC_FILTER_ADD for row 0 then row 1 (the me_update @0x41ae7c table leg)");

	/* baseline -> 2 (0x42a3c2); a size not a multiple of 8 -> 1; not a table attribute / two attributes -> 3 */
	cap.n = cap.total = 0;
	expect(xfer(&ctx, &mib, 0x403, OMCI_ACT_SET_TABLE, 49, 0x0101, c, 18, rsp, &r) == 0 &&
	       r.content[0] == OMCI_MR_NOT_SUPPORTED && cap.total == 0, "settable 49: baseline -> result 2, no ioctl");
	expect(ext(&ctx, &mib, 0x404, OMCI_ACT_SET_TABLE, 49, 0x0101, c, 11) == OMCI_MR_PROC_ERR,
	       "settable 49: 9 value bytes (not a whole row) -> result 1");
	set_be16(c, 0xc000);
	expect(ext(&ctx, &mib, 0x405, OMCI_ACT_SET_TABLE, 49, 0x0101, c, 10) == OMCI_MR_PARAM_ERR,
	       "settable 49: two attributes in the mask -> result 3");

	/* a good row then a failing one (delete of an absent entry: "entry not found" -14) -> 3, the first row kept */
	set_be16(c, 0x8000);
	row49(c + 2, 2, 0x80, 0xa3);
	row49(c + 10, 7, 0x00, 0xa4);
	cap.n = cap.total = 0;
	expect(ext(&ctx, &mib, 0x406, OMCI_ACT_SET_TABLE, 49, 0x0101, c, 18) == OMCI_MR_PARAM_ERR &&
	       adds(&cap, last) == 1 && last[0] == 0xa3, "settable 49: the failing second row -> result 3, the first applied");
}
OMCID_UTEST(t_settable_49);

static void md_row(u8 *p, u16 key, u8 ctl, u8 lvl)
{
	memset(p, 0, 29);
	set_be16(p, key);
	p[2] = ctl; p[4] = lvl;
	p[28] = (u8)key;
}

static void t_settable_301(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	static struct cap cap;
	u8 rsp[OMCI_FRAME_MAX], c[96];
	struct omci_msg r;

	mib_init(&mib);
	cap_ctx(&ctx, &mib, &cap);
	{	/* an OLT Create of 301 fails stock2's default validate (attrs 3/4 = 0, ENUM) -> 1; the template path makes it */
		int err = 0;
		expect(mib_me_create_ex(&ctx, &mib, 301, 7, OMCID_MECREATE_ACTIVE, NULL, &err) != NULL && err == 0,
		       "settable 301: Create unchanged by the table wiring (no table leg at Create)");
	}
	set_be16(c, 0x0800);
	md_row(c + 2, 0x0010, 1, 3);
	md_row(c + 31, 0x0020, 1, 0xff);
	expect(ext(&ctx, &mib, 0x411, OMCI_ACT_SET_TABLE, 301, 7, c, 60) == OMCI_MR_OK, "settable 301: two add rows -> 0");
	set_be16(c, 0x0800);
	expect(xfer(&ctx, &mib, 0x412, OMCI_ACT_GET, 301, 7, c, 2, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
	       get_be16(r.content + 5) == 58, "settable 301: Get attr 5 -> 2 rows (58 B)");
	md_row(c + 2, 0x0030, 1, 8);   /* MD level 8 -> -14 */
	expect(ext(&ctx, &mib, 0x413, OMCI_ACT_SET_TABLE, 301, 7, c, 31) == OMCI_MR_PARAM_ERR,
	       "settable 301: a rejected row (MD level 8, @0x412704) -> result 3");
	set_be16(c, 0x4000);   /* attr 2 is not a table */
	expect(ext(&ctx, &mib, 0x414, OMCI_ACT_SET_TABLE, 301, 7, c, 3) == OMCI_MR_PARAM_ERR,
	       "settable 301: a non-table attribute -> result 3");
}
OMCID_UTEST(t_settable_301);
