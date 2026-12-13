/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * omcid_test_sec.c — Unit tests for RFC 4493 AES-CMAC-128 and ITU-T G.988 §9.13.11
 * ME 332 (Enhanced security control) 3-step symmetric mutual authentication.
 */
#include "omcid_test.h"
#include "omcid_sec.h"
#include "omcid_alarm.h"
#include "omcid_table.h"
#include <stdlib.h>
#include <string.h>

static void t_sec_aes_cmac_rfc4493(void)
{
	/* Official RFC 4493 Section 4 test vectors */
	static const u8 key[16] = {
		0x2b,0x7e,0x15,0x16,0x28,0xae,0xd2,0xa6,
		0xab,0xf7,0x15,0x88,0x09,0xcf,0x4f,0x3c,
	};
	static const u8 msg[64] = {
		0x6b,0xc1,0xbe,0xe2,0x2e,0x40,0x9f,0x96,
		0xe9,0x3d,0x7e,0x11,0x73,0x93,0x17,0x2a,
		0xae,0x2d,0x8a,0x57,0x1e,0x03,0xac,0x9c,
		0x9e,0xb7,0x6f,0xac,0x45,0xaf,0x8e,0x51,
		0x30,0xc8,0x1c,0x46,0xa3,0x5c,0xe4,0x11,
		0xe5,0xfb,0xc1,0x19,0x1a,0x0a,0x52,0xef,
		0xf6,0x9f,0x24,0x45,0xdf,0x4f,0x9b,0x17,
		0xad,0x2b,0x41,0x7b,0xe6,0x6c,0x37,0x10,
	};
	static const u8 exp0[16] = {
		0xbb,0x1d,0x69,0x29,0xe9,0x59,0x37,0x28,
		0x7f,0xa3,0x7d,0x12,0x9b,0x75,0x67,0x46,
	};
	static const u8 exp16[16] = {
		0x07,0x0a,0x16,0xb4,0x6b,0x4d,0x41,0x44,
		0xf7,0x9b,0xdd,0x9d,0xd0,0x4a,0x28,0x7c,
	};
	static const u8 exp40[16] = {
		0xdf,0xa6,0x67,0x47,0xde,0x9a,0xe6,0x30,
		0x30,0xca,0x32,0x61,0x14,0x97,0xc8,0x27,
	};
	static const u8 exp64[16] = {
		0x51,0xf0,0xbe,0xbf,0x7e,0x3b,0x9d,0x92,
		0xfc,0x49,0x74,0x17,0x79,0x36,0x3c,0xfe,
	};
	u8 mac[16];

	omcid_aes_cmac128(key, msg, 0, mac);
	expect(memcmp(mac, exp0, 16) == 0, "RFC 4493 AES-CMAC-128: len=0");
	omcid_aes_cmac128(key, msg, 16, mac);
	expect(memcmp(mac, exp16, 16) == 0, "RFC 4493 AES-CMAC-128: len=16");
	omcid_aes_cmac128(key, msg, 40, mac);
	expect(memcmp(mac, exp40, 16) == 0, "RFC 4493 AES-CMAC-128: len=40");
	omcid_aes_cmac128(key, msg, 64, mac);
	expect(memcmp(mac, exp64, 16) == 0, "RFC 4493 AES-CMAC-128: len=64");
}
OMCID_UTEST(t_sec_aes_cmac_rfc4493);

static void test_rng_fixed(u8 *buf, u32 len)
{
	for (u32 i = 0; i < len; i++)
		buf[i] = (u8)(0xa0u + i);
}

static u16 g_avc_masks[8];
static u32 g_avc_cnt;

static int capture_notify(struct omci_ctx *ctx, const u8 *frame, u32 len)
{
	(void)ctx;
	if (len >= 10 && frame[2] == OMCID_MT_AVC && g_avc_cnt < ARRAY_LEN(g_avc_masks))
		g_avc_masks[g_avc_cnt++] = get_be16(frame + 8);
	return 0;
}

static enum omci_result send_req(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				 u8 action, const u8 *payload, u16 len, struct omci_rsp *rsp)
{
	struct omci_msg req;
	memset(&req, 0, sizeof req);
	req.class_id = 332u;
	req.instance = 0u;
	req.action = action;
	req.content = payload;
	req.content_len = len;
	memset(rsp, 0, sizeof *rsp);
	return me->cls->actions[action](ctx, mib, me, &req, rsp);
}

static void t_sec_me332_handshake(void)
{
	static const u8 pi_const[8] = { 0x31, 0x41, 0x59, 0x26, 0x53, 0x58, 0x97, 0x93 };
	static const u8 psk_raw[16] = {
		0x55,0x55,0x55,0x55,0x55,0x55,0x55,0x55,
		0x31,0x30,0x30,0x30,0x31,0x32,0x33,0x34,
	};
	u8 psk_check[16];
	omcid_sec_fill_psk((const u8 *)"10001234", 8, psk_check);
	expect(memcmp(psk_check, psk_raw, 16) == 0, "ME 332 PSK 0x55 left-pad");

	omcid_sec_psk_set("10001234");
	omcid_sec_rng_set(test_rng_fixed);

	struct mib *mib = calloc(1, sizeof *mib);
	expect(mib != NULL, "ME 332 test: mib alloc");
	struct omci_ctx ctx;
	memset(&ctx, 0, sizeof ctx);
	ctx.mib = mib;
	mib_init_ex(&ctx, mib);

	struct me *me = mib_me_find(mib, OMCID_ME_ENHANCED_SEC_CTRL, 0);
	expect(me != NULL, "ME 332 instance 0 auto-created");

	struct me *onug = mib_me_find(mib, 256, 0);
	g_avc_cnt = 0;
	omcid_notify_hook_set(capture_notify);
	omcid_notify_enable(true);

	u8 buf[32];
	struct omci_rsp rsp;

	/* Step 1: OLT Set Attr 1 (AES-CMAC-128 = 0x80) */
	memset(buf, 0, sizeof buf);
	set_be16(buf, 0x8000u);
	buf[2] = 0x80u;
	expect(send_req(&ctx, mib, me, OMCI_ACT_SET, buf, 18, &rsp) == OMCI_MR_OK, "ME 332 Set Attr 1");

	/* OLT Set Attr 2 row 1 (16B challenge) */
	u8 olt_chal[16];
	for (u32 i = 0; i < 16; i++)
		olt_chal[i] = (u8)(0x10u + i);
	memset(buf, 0, sizeof buf);
	set_be16(buf, 0x4000u);
	buf[2] = 1u;
	memcpy(buf + 3, olt_chal, 16);
	expect(send_req(&ctx, mib, me, OMCI_ACT_SET, buf, 19, &rsp) == OMCI_MR_OK, "ME 332 Set Attr 2");

	/* OLT Set Attr 3 = 1 (trigger ONU step 2) */
	memset(buf, 0, sizeof buf);
	set_be16(buf, 0x2000u);
	buf[2] = 1u;
	expect(send_req(&ctx, mib, me, OMCI_ACT_SET, buf, 3, &rsp) == OMCI_MR_OK, "ME 332 Set Attr 3=1");
	expect(g_avc_cnt == 3 && g_avc_masks[0] == 0x0800u && g_avc_masks[1] == 0x0400u && g_avc_masks[2] == 0x0080u,
	       "ME 332 step 2 emits AVCs for Attr 5, 6, 9");

	/* Verify Attr 6 via Get + Get Next */
	u8 onu_chal[16];
	test_rng_fixed(onu_chal, 16);
	u8 onu_res_in[1 + 16 + 16 + 8];
	onu_res_in[0] = 1u;
	memcpy(onu_res_in + 1, olt_chal, 16);
	memcpy(onu_res_in + 17, onu_chal, 16);
	memset(onu_res_in + 33, 0, 8);
	u8 exp_onu_res[16];
	omcid_aes_cmac128(psk_raw, onu_res_in, sizeof onu_res_in, exp_onu_res);

	set_be16(buf, 0x0400u); /* Attr 6 */
	expect(send_req(&ctx, mib, me, OMCI_ACT_GET, buf, 2, &rsp) == OMCI_MR_OK, "ME 332 Get Attr 6 size");
	expect(get_be32(rsp.content + 3) == 16u, "ME 332 Attr 6 size == 16");

	set_be16(buf, 0x0400u);
	set_be16(buf + 2, 0u);
	expect(send_req(&ctx, mib, me, OMCI_ACT_GET_NEXT, buf, 4, &rsp) == OMCI_MR_OK, "ME 332 GetNext Attr 6");
	expect(memcmp(rsp.content + 3, exp_onu_res, 16) == 0, "ME 332 ONU_result matches AES-CMAC-128");

	/* Step 3: OLT computes OLT_result and sends Attr 7 + Attr 8 = 1 */
	u8 actual_sn[8] = { 0 };
	if (onug)
		(void)omcid_me_attr_get(&ctx, mib, onug, 3u, actual_sn, 8u);
	u8 olt_res_in[1 + 16 + 16 + 8];
	olt_res_in[0] = 1u;
	memcpy(olt_res_in + 1, onu_chal, 16);
	memcpy(olt_res_in + 17, olt_chal, 16);
	memcpy(olt_res_in + 33, actual_sn, 8);
	u8 olt_res[16];
	omcid_aes_cmac128(psk_raw, olt_res_in, sizeof olt_res_in, olt_res);

	memset(buf, 0, sizeof buf);
	set_be16(buf, 0x0200u); /* Attr 7 */
	buf[2] = 1u;
	memcpy(buf + 3, olt_res, 16);
	expect(send_req(&ctx, mib, me, OMCI_ACT_SET, buf, 19, &rsp) == OMCI_MR_OK, "ME 332 Set Attr 7");

	g_avc_cnt = 0;
	set_be16(buf, 0x0100u); /* Attr 8 = 1 */
	buf[2] = 1u;
	expect(send_req(&ctx, mib, me, OMCI_ACT_SET, buf, 3, &rsp) == OMCI_MR_OK, "ME 332 Set Attr 8=1");
	expect(g_avc_cnt == 1 && g_avc_masks[0] == 0x0080u, "ME 332 step 3 emits AVC for Attr 9");

	/* Check Attr 9 == 3 (authenticated) and Attr 10 (MSK_name) */
	u8 auth_st = 0, msk_name[16], msk[16], exp_msk[16], exp_msk_name[16];
	expect(omcid_me_attr_get(&ctx, mib, me, 9u, &auth_st, 1u) == 0 && auth_st == 3u,
	       "ME 332 Attr 9 == 3 (authenticated)");
	expect(omcid_me_attr_get(&ctx, mib, me, 10u, msk_name, 16u) == 0, "ME 332 Get Attr 10");

	u8 msk_in[16 + 16 + 8];
	memcpy(msk_in, olt_chal, 16);
	memcpy(msk_in + 16, onu_chal, 16);
	omcid_aes_cmac128(psk_raw, msk_in, 32, exp_msk);
	memcpy(msk_in + 32, pi_const, 8);
	omcid_aes_cmac128(psk_raw, msk_in, 40, exp_msk_name);

	expect(omcid_sec_msk_get(msk) && memcmp(msk, exp_msk, 16) == 0, "ME 332 derived MSK matches");
	expect(memcmp(msk_name, exp_msk_name, 16) == 0, "ME 332 MSK_name matches");

	/* Negative test: corrupt OLT_result -> Attr 9 == 4 (failed) */
	olt_res[0] ^= 0xffu;
	memset(buf, 0, sizeof buf);
	set_be16(buf, 0x0200u);
	buf[2] = 1u;
	memcpy(buf + 3, olt_res, 16);
	expect(send_req(&ctx, mib, me, OMCI_ACT_SET, buf, 19, &rsp) == OMCI_MR_OK, "ME 332 Set bad Attr 7");

	set_be16(buf, 0x0100u);
	buf[2] = 1u;
	expect(send_req(&ctx, mib, me, OMCI_ACT_SET, buf, 3, &rsp) == OMCI_MR_OK, "ME 332 Set Attr 8=1 (bad)");
	expect(omcid_me_attr_get(&ctx, mib, me, 9u, &auth_st, 1u) == 0 && auth_st == 4u,
	       "ME 332 bad OLT_result -> Attr 9 == 4 (failed)");
	expect(!omcid_sec_msk_get(msk), "ME 332 bad OLT_result clears MSK");

	omcid_notify_hook_set(NULL);
	omcid_sec_rng_set(NULL);
	omcid_sec_psk_set(NULL);
	mib_free(mib);
	free(mib);
}
OMCID_UTEST(t_sec_me332_handshake);
