/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_test_xparity.c — the provisioning-parity fixes found by the omcid exec-diff harness, phase 3 (#375, 2026-10-14):
 * each test pins one stock2 behaviour the harness showed ours lacked (its stock2 VA in the test's comment). The tests of
 * fixes that changed an existing handler's pinned sequence live beside that test (t_gal, t_gemctp in omcid_test.c; the
 * 268 option-2 test in omcid_test_qos.c). */
#include "omcid_test.h"
#include "omcid_validate.h"
#include "crc32/crc32.h"
#include <string.h>
#include <sys/socket.h>

/* a dev_issue hook answering FIO_GPE_GEM_PORT_GET like the 7.5.1 driver for a mapped port (gpe_gem_port_get 0x260ac:
 * {id, gpix, is_omci, is_mc, direction, 1, encryption}) with a settable direction; every call recorded through cap_issue */
static u32 xp_dir = 3, xp_gpix = 2;
static int xp_issue(struct omci_ctx *ctx, u32 cmd, void *data, u32 size)
{
	int rc = cap_issue(ctx, cmd, data, size);
	if (cmd == OMCID_IOC_GPE_GEM_PORT_GET && size == sizeof(struct gpe_gem_port)) {
		struct gpe_gem_port *g = (struct gpe_gem_port *)data;
		g->gem_port_index = xp_gpix;
		g->data_direction = xp_dir;
		g->gem_port_enable = 1;
	}
	return rc;
}

/* ME 266 on a MAC bridge ORs its GEM port's direction into the bridge's (stock2 omci_api_gem_interworking_tp_update
 * 0x43b2dc-0x43b2f6: iw_option 1, map type 10 of the service profile pointer, direction_set 0x43dc60) — the byte a UNI
 * bridge port's interworking write depends on (bp_uni_core 0x43c2ca: direction == 3). */
static void t_xp_gemiwtp_bridge_direction(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	static struct cap cap;
	mib_init(&mib);
	cap_ctx(&ctx, &mib, &cap);
	ctx.dev_issue = xp_issue;
	expect(omci_map_explicit(&ctx, OMCI_MAP_MACBRIDGE, 1, 0) == OMCI_API_SUCCESS, "xp: bridge ME 1 -> index 0");
	expect(ctx.api.bridge[0].direction == 0, "xp: a fresh bridge's direction is 0");

	xp_dir = 1;
	xp_gpix = 2;
	expect(omci_api_gem_interworking_tp_update(&ctx, 0x0105, 0x0105, 5, 1, 0xffff, 0, NULL) == 0 &&
	       ctx.api.bridge[0].direction == 0, "xp: iw_option 5 (802.1p mapper) leaves the bridge direction alone");
	xp_gpix = 3;   /* each IWTP its own gpix: the GEMITP -> GPIX explicit map refuses a taken one */
	expect(omci_api_gem_interworking_tp_update(&ctx, 0x0106, 0x0106, 1, 2, 0xffff, 0, NULL) == 0 &&
	       ctx.api.bridge[0].direction == 0, "xp: iw_option 1 on an UNMAPPED service profile: nothing");
	xp_gpix = 4;
	expect(omci_api_gem_interworking_tp_update(&ctx, 0x0107, 0x0107, 1, 1, 0xffff, 0, NULL) == 0 &&
	       ctx.api.bridge[0].direction == 1, "xp: iw_option 1, an upstream GEM port: bridge direction |= 1");
	xp_dir = 2;
	xp_gpix = 5;
	expect(omci_api_gem_interworking_tp_update(&ctx, 0x0108, 0x0108, 1, 1, 0xffff, 0, NULL) == 0 &&
	       ctx.api.bridge[0].direction == 3, "xp: a downstream GEM port on the same bridge: direction 3 (OR, never cleared)");
	xp_dir = 3;
	xp_gpix = 2;
}
OMCID_UTEST(t_xp_gemiwtp_bridge_direction);

/*@ a Set whose every requested attribute equals the stored value answers 0 and drives NOTHING (stock2 me_data_write
 * 0x40afd8: is_data_updated 0x40af44 false -> return 0 at 0x40b04c-0x40b056, no validate, no update); a changed one does.
 * dp_set's classes (ME 272 here: its update is the GPE_CFG_GET that ends at stock2's `beqz v0` @0x43b076) */
static void t_xp_set_unchanged(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	static struct cap cap;
	u8 rsp[OMCI_FRAME_MAX], c[4];
	struct omci_msg r;
	mib_init(&mib);
	cap_ctx(&ctx, &mib, &cap);
	c[0] = 0x06; c[1] = 0x40;                                  /* attr 1 = 1600 */
	expect(xfer(&ctx, &mib, 0x50, OMCI_ACT_CREATE, 272, 1, c, 2, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK,
	       "xp: GAL Create 1600 -> 0");
	set_be16(c, 0x8000); c[2] = 0x06; c[3] = 0x40;             /* Set attr 1 = 1600 again */
	cap.total = 0;
	expect(xfer(&ctx, &mib, 0x51, OMCI_ACT_SET, 272, 1, c, 4, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
	       cap.total == 0, "xp: a Set of the stored value -> 0, no ioctl (0x40b04c)");
	c[3] = 0x41;                                               /* 1601: changed */
	cap.total = 0;
	expect(xfer(&ctx, &mib, 0x52, OMCI_ACT_SET, 272, 1, c, 4, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
	       cap.total == 1, "xp: a Set of a new value -> the update (its CFG_GET; stock2 0x43b076 sets nothing)");
}
OMCID_UTEST(t_xp_set_unchanged);

/*@ the generic Get core (stock2 Get 0x42a44c: pre-check 0x429630 + get_handle_helper 0x429aec, budget 25 baseline):
 * an attribute past the budget ends the walk unreported -> result 0, the response mask = the attributes read; a write-only
 * one -> 9 with mask 0 and its bit in the execution mask (@38); one the class lacks -> stock2 1 with every mask 0, ours by the
 * stock ONT's rule (TASKS #686, omcid_get_result: no persona -> G.988's 9 with the attribute in the optional-attribute mask) */
static void t_xp_get_budget(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	static struct cap cap;
	u8 rsp[OMCI_FRAME_MAX], c[2];
	struct omci_msg r;
	mib_init(&mib);
	cap_ctx(&ctx, &mib, &cap);
	set_be16(c, 0xE000);                     /* ONU-G vendor id (4) + version (14) + serial number (8) = 26 > 25 */
	expect(xfer(&ctx, &mib, 0x60, OMCI_ACT_GET, 256, 0, c, 2, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
	       get_be16(r.content + 1) == 0xC000 && get_be16(r.content + 28) == 0 && get_be16(r.content + 30) == 0,
	       "xp: Get over the 25-byte budget -> 0, mask 0xC000 (serial number not read, not reported: 0x429b50)");
	set_be16(c, 0x6000);                     /* version (14) + serial (8) = 22: fits */
	expect(xfer(&ctx, &mib, 0x61, OMCI_ACT_GET, 256, 0, c, 2, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
	       get_be16(r.content + 1) == 0x6000, "xp: a Get that fits -> 0 with the requested mask");
	(void)mib_me_create(&mib, 45, 0x0201, NULL);   /* a MAC bridge service profile: attributes 1..10 exist */
	set_be16(c, 0x8010);                     /* attr 1 + attr 12 (absent) */
	expect(xfer(&ctx, &mib, 0x62, OMCI_ACT_GET, 45, 0x0201, c, 2, rsp, &r) == 0 && r.content[0] == OMCI_MR_ATTR_FAILED &&
	       get_be16(r.content + 1) == 0 && get_be16(r.content + 28) == 0x0010 && get_be16(r.content + 30) == 0,
	       "xp: an attribute the class lacks -> 9, optional mask = it (stock2's invalid mask 0x429ba2-0x429bc0 answers 1)");
}
OMCID_UTEST(t_xp_get_budget);

/* the retransmission cache (stock2 service_retransmission 0x409dc8 + the store 0x409a84-0x409acc + mib_reset's clear
 * 0x40c704): one slot per priority keyed by the FULL TCI; only a sent (AK) response is kept; a MIB reset empties both */
static void t_xp_retx(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	static struct cap cap;
	u8 req[OMCI_FRAME_MAX], rsp[OMCI_FRAME_MAX], hi[OMCI_FRAME_MAX], c[2];
	const u8 *out = NULL;
	u32 out_len = 0;
	int n, rn, hn;
	mib_init(&mib);
	cap_ctx(&ctx, &mib, &cap);
	omcid_retx_clear();
	set_be16(c, 0x8000);
	n = mk_req(req, 0x0123, OMCI_ACT_GET, 256, 0, c, 2);
	rn = msg_handle(&ctx, &mib, req, (u32)n, rsp, sizeof rsp);
	expect(rn > 0 && omci_rsp_wants_reply(rsp, (u32)rn), "xp retx: the Get is answered (AK)");
	expect(!omcid_retx_lookup(req, (u32)n, &out, &out_len), "xp retx: nothing cached before a response was sent");
	omcid_retx_store(req, (u32)n, rsp, (u32)rn);
	expect(omcid_retx_lookup(req, (u32)n, &out, &out_len) && out_len == (u32)rn && memcmp(out, rsp, (u32)rn) == 0,
	       "xp retx: the same TCI again -> the cached response, byte for byte (not executed)");
	n = mk_req(req, 0x0124, OMCI_ACT_GET, 256, 0, c, 2);
	expect(!omcid_retx_lookup(req, (u32)n, &out, &out_len), "xp retx: another TCI -> executed");
	/* the high-priority slot (TCI bit 15) is its own: storing there keeps the low one */
	hn = mk_req(hi, 0x8123, OMCI_ACT_GET, 256, 0, c, 2);
	rn = msg_handle(&ctx, &mib, hi, (u32)hn, rsp, sizeof rsp);
	omcid_retx_store(hi, (u32)hn, rsp, (u32)rn);
	n = mk_req(req, 0x0123, OMCI_ACT_GET, 256, 0, c, 2);
	expect(omcid_retx_lookup(hi, (u32)hn, &out, &out_len) && omcid_retx_lookup(req, (u32)n, &out, &out_len),
	       "xp retx: one slot per priority (0x8123 and 0x0123 both cached)");
	/* a newer answered request of the same priority replaces the slot */
	n = mk_req(req, 0x0125, OMCI_ACT_GET, 256, 0, c, 2);
	rn = msg_handle(&ctx, &mib, req, (u32)n, rsp, sizeof rsp);
	omcid_retx_store(req, (u32)n, rsp, (u32)rn);
	n = mk_req(req, 0x0123, OMCI_ACT_GET, 256, 0, c, 2);
	expect(!omcid_retx_lookup(req, (u32)n, &out, &out_len), "xp retx: 0x0123 is gone once 0x0125 was answered");
	/* a response without AK (an AR=0 request is not answered) is not kept */
	rsp[2] &= (u8)~OMCI_MT_AK;
	n = mk_req(req, 0x0126, OMCI_ACT_GET, 256, 0, c, 2);
	omcid_retx_store(req, (u32)n, rsp, (u32)rn);
	expect(!omcid_retx_lookup(req, (u32)n, &out, &out_len), "xp retx: a response without AK is never cached");
	/* a MIB reset empties both slots (0x40c704, before the rebuild decision) */
	(void)mib_reset_ex(&ctx, &mib, false);
	n = mk_req(req, 0x0125, OMCI_ACT_GET, 256, 0, c, 2);
	expect(!omcid_retx_lookup(req, (u32)n, &out, &out_len) && !omcid_retx_lookup(hi, (u32)hn, &out, &out_len),
	       "xp retx: a MIB reset clears both slots");
}
OMCID_UTEST(t_xp_retx);

/*@ an OLT Set of ONU data's MIB data sync is stored and then counted (stock2's action thread @0x409a72-0x409a7e: every
 * successful Create / Delete / Set -> seq inc 0x40c3c8, 255 -> 1): Set 5 reads 6, Set 0 reads 1, Set 255 reads 1 */
static void t_xp_datasync_set(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	static struct cap cap;
	u8 rsp[OMCI_FRAME_MAX], c[3];
	struct omci_msg r;
	static const u8 in[3] = { 5, 0, 255 }, out[3] = { 6, 1, 1 };
	mib_init(&mib);
	cap_ctx(&ctx, &mib, &cap);
	for (u32 i = 0; i < 3; i++) {
		set_be16(c, 0x8000);
		c[2] = in[i];
		expect(xfer(&ctx, &mib, (u16)(0x70 + i), OMCI_ACT_SET, 2, 0, c, 3, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK,
		       "xp datasync: the Set is answered 0");
		set_be16(c, 0x8000);
		expect(xfer(&ctx, &mib, (u16)(0x78 + i), OMCI_ACT_GET, 2, 0, c, 2, rsp, &r) == 0 && r.content[3] == out[i],
		       "xp datasync: the Set value + 1 (wrap 255 -> 1) reads back");
	}
}
OMCID_UTEST(t_xp_datasync_set);

/*@ every creatable class with a stock2 shutdown handler has stock2's generic Delete (0x42a928) and a shutdown hook: the
 * teardown lives in the hook, so a Delete, a failed init and mib_destroy (MIB reset / SIGTERM) run the same code (#375,
 * 2026-10-14: 45/47/130/266/272/78/84/171/281/309/310/65531 and the PM classes tore down on a Delete only) */
static void t_xp_generic_delete(void)
{
	static const u16 cls_ids[] = { 45, 47, 130, 266, 268, 272, 78, 84, 171, 281, 309, 310, 311, 65531, 280, 24, 267, 321, 322 };
	static struct mib mib;
	mib_init(&mib);
	for (u32 i = 0; i < ARRAY_LEN(cls_ids); i++) {
		const struct me_class *cls = mib_class_lookup(&mib, cls_ids[i]);
		bool gen = cls && (cls->actions[OMCI_ACT_DELETE] == omcid_generic_delete ||
				   cls->actions[OMCI_ACT_DELETE] == NULL);
		expect(gen, "xp delete: the class's Delete is the generic one");
		if (cls_ids[i] != 311)   /*@ 311's shutdown @0x41f444 only logs */
			expect(cls && (cls->shutdown_ex || cls->shutdown), "xp delete: the class carries its shutdown hook");
	}
}
OMCID_UTEST(t_xp_generic_delete);

/* every class stock2 validates with default_me_validate ALONE (record slot +0x608 = 0x42a981) runs omcid_default_validate,
 * whatever hook of ours it carries; a hand-written hook for such a class must flag exactly what the default flags (random
 * data images, the class's whole layout) — the hand transcriptions of the first groups vs the generated table */
static void t_xp_validate_kind1(void)
{
	static struct mib mib;
	u32 seed = 0x375u, diffs = 0, checked = 0;
	mib_init(&mib);
	for (u32 i = 0; i < omcid_vd_nclasses; i++) {
		const struct omcid_vd_class *vc = &omcid_vd_classes[i];
		const struct me_class *cls = omci_me_class_find(vc->class_id);
		struct me me;
		if (!cls || vc->kind != 1)
			continue;
		expect(omcid_class_validate(cls) == omcid_default_validate, "xp validate: a kind-1 class runs the default alone");
		if (!cls->validate)
			continue;
		memset(&me, 0, sizeof me);
		me.class_id = vc->class_id;
		me.cls = cls;
		for (u32 n = 0; n < 4000; n++) {
			u8 img[OMCID_ME_DATA_MAX];
			u16 a = 0, b = 0;
			for (u32 k = 0; k < sizeof img; k++) {
				seed = seed * 1103515245u + 12345u;
				img[k] = (u8)(seed >> 16);
				if ((seed >> 8 & 3) == 0)
					img[k] = (u8)(seed >> 24 & 3);   /* small values hit the ENUM code points */
			}
			(void)omcid_default_validate(&mib, &me, img, &a);
			(void)cls->validate(&mib, &me, img, &b);
			checked++;
			if (a != b && diffs++ < 12)
				SAY("    xp validate kind1: class %u default 0x%04x hook 0x%04x\n", vc->class_id, a, b);
		}
	}
	SAY("    xp validate kind1: %u images, %u differ\n", checked, diffs);
	expect(checked > 0, "xp validate: some kind-1 class carries a hook of ours");
	expect(diffs == 0, "xp validate: each such hook flags exactly what the generated default flags");
}
OMCID_UTEST(t_xp_validate_kind1);

/* the generated default validate locates each attribute through OUR class layout and skips one our class lacks or sizes
 * differently — so every checked attribute of every class we register must exist with stock2's size, or a check is lost */
static void t_xp_validate_layout(void)
{
	u32 checked = 0, lost = 0;
	for (u32 i = 0; i < omcid_vd_nclasses; i++) {
		const struct omcid_vd_class *vc = &omcid_vd_classes[i];
		const struct me_class *cls = omci_me_class_find(vc->class_id);
		if (!cls || vc->kind == 0)
			continue;
		for (u8 k = 0; k < vc->nattr; k++) {
			const struct omcid_vd_attr *a = &vc->attrs[k];
			const struct me_attr *ma = NULL;
			if (!(a->fmt == 2 || a->fmt == 3 || a->fmt == 4 || a->fmt == 6) || (a->prop & 0x100u))
				continue;   /* PTR / STR / TBL / not supported: nothing checked */
			checked++;
			for (u8 j = 0; j < cls->nattr; j++)
				if (cls->attrs[j].number == a->n)
					ma = &cls->attrs[j];
			if (!ma || ma->size != a->size) {
				if (lost++ < 12)
					SAY("    xp validate layout: class %u attr %u size %u, ours %s %u\n", vc->class_id, a->n, a->size,
					    ma ? "size" : "absent", ma ? ma->size : 0u);
			}
		}
	}
	SAY("    xp validate layout: %u checked attributes, %u lost\n", checked, lost);
	expect(checked > 0 && lost == 0, "xp validate: every checked attribute exists in our class with stock2's size");
}
OMCID_UTEST(t_xp_validate_layout);

/* an extended request through the dispatcher (the mcast group's mk_ext shape) */
static int xp_ext(struct omci_ctx *ctx, struct mib *mib, u16 tci, u8 action, u16 cls, u16 inst, const u8 *content,
		  u32 clen, u8 *rsp, struct omci_msg *r)
{
	static u8 req[OMCI_FRAME_MAX];
	u32 crc;
	int n;
	set_be16(req, tci);
	req[2] = (u8)(action | OMCI_MT_AR);
	req[3] = OMCI_DEV_EXTENDED;
	set_be16(req + 4, cls);
	set_be16(req + 6, inst);
	set_be16(req + 8, (u16)clen);
	if (clen)
		memcpy(req + 10, content, clen);
	crc = crc32_aal5(req, 10 + clen);
	req[10 + clen] = (u8)(crc >> 24);
	req[11 + clen] = (u8)(crc >> 16);
	req[12 + clen] = (u8)(crc >> 8);
	req[13 + clen] = (u8)crc;
	n = msg_handle(ctx, mib, req, 14u + clen, rsp, OMCI_FRAME_MAX);
	return n <= 0 ? -1 : omci_parse(rsp, (u32)n, r);
}

/* the front of stock2's ONE Set (0x42a154 -> core 0x429e24, omcid_set_front) on every Set handler: an attribute the class
 * lacks / does not support / cannot write -> 9, exec = the whole mask, opt = ~mask & the not-supported mask; a short
 * extended Set -> 1 (the fetch); an extended Set under 2 bytes -> 1, length 1. The differential fuzzer's Set_131 0xd758
 * (stock2 9 / 0 / 0xd758, ours 3), Set_277 ext s1 (stock2 1, ours 3) and s9 (stock2 9 / 0 / 0xf94b, ours 3). */
static void t_xp_set_front(void)
{
	static struct mib mib;
	struct omci_ctx ctx;
	static struct cap cap;
	u8 rsp[OMCI_FRAME_MAX], c[32];
	struct omci_msg r;
	mib_init(&mib);
	cap_ctx(&ctx, &mib, &cap);
	(void)mib_me_create(&mib, 131, 0, NULL);
	memset(c, 0, sizeof c);
	set_be16(c, 0xd758);
	expect(xfer(&ctx, &mib, 0x90, OMCI_ACT_SET, 131, 0, c, 32, rsp, &r) == 0 && r.content[0] == OMCI_MR_ATTR_FAILED &&
	       get_be16(r.content + 1) == 0 && get_be16(r.content + 3) == 0xd758, "xp set: OLT-G attrs past 4 -> 9, opt 0, exec = the mask");
	/* 268: attributes 6 and 8 are N (not supported) — a Set naming attribute 16 answers opt = ~mask & 0x0500 */
	{
		struct me *ctp = mib_me_create(&mib, 268, 0x0100, NULL);
		expect(ctp != NULL, "xp set: a 268 to Set");
		set_be16(c, 0x0001);
		expect(xfer(&ctx, &mib, 0x91, OMCI_ACT_SET, 268, 0x0100, c, 32, rsp, &r) == 0 &&
		       r.content[0] == OMCI_MR_ATTR_FAILED && get_be16(r.content + 1) == 0x0500 && get_be16(r.content + 3) == 0x0001,
		       "xp set: 268 attr 16 -> 9, opt = ~mask & not-supported (attrs 6, 8: 0x0500), exec 0x0001");
		set_be16(c, 0x0400);
		expect(xfer(&ctx, &mib, 0x92, OMCI_ACT_SET, 268, 0x0100, c, 32, rsp, &r) == 0 &&
		       r.content[0] == OMCI_MR_ATTR_FAILED && get_be16(r.content + 1) == 0x0100 && get_be16(r.content + 3) == 0x0400,
		       "xp set: 268 attr 6 (not supported) -> 9, opt 0x0100 (attr 8), exec 0x0400");
	}
	/* 277 extended: attrs 4, 7, 8, 9, 11, 14 need 11 value bytes; 10 given -> the fetch fails -> 1, both masks 0 */
	(void)mib_me_create(&mib, 277, 0x8031, NULL);
	memset(c, 0, sizeof c);
	set_be16(c, 0x13a4);
	cap.total = 0;
	expect(xp_ext(&ctx, &mib, 0x93, OMCI_ACT_SET, 277, 0x8031, c, 12, rsp, &r) == 0 && r.content_len == 5 &&
	       r.content[0] == OMCI_MR_PROC_ERR && get_be16(r.content + 1) == 0 && get_be16(r.content + 3) == 0 && cap.total == 0,
	       "xp set: a short extended Set -> 1, masks 0, nothing driven");
	set_be16(c, 0xf94b);   /* attr 1 is read-only */
	expect(xp_ext(&ctx, &mib, 0x94, OMCI_ACT_SET, 277, 0x8031, c, 13, rsp, &r) == 0 && r.content[0] == OMCI_MR_ATTR_FAILED &&
	       get_be16(r.content + 3) == 0xf94b, "xp set: 277 with a read-only attribute -> 9, exec = the mask");
	expect(xp_ext(&ctx, &mib, 0x95, OMCI_ACT_SET, 277, 0x8031, c, 1, rsp, &r) == 0 && r.content_len == 1 &&
	       r.content[0] == OMCI_MR_PROC_ERR, "xp set: an extended Set under 2 bytes -> 1, length 1 (@0x42a1ea)");
}
OMCID_UTEST(t_xp_set_front);

/* the Get pre-check (0x429630) covers EVERY requested attribute before the budgeted read: Get 297 mask 0xffff (attrs 10-16
 * do not exist) -> stock2 1, all masks 0, though attribute 3 already ends the 25-byte read (the fuzzer's Get_297: ours 0 +
 * 0xc000); ours with no persona: 9 with attrs 10-16 in the optional-attribute mask */ /*@ TASKS #686 */
static void t_xp_get_precheck(void)
{
	static struct mib mib;
	struct omci_ctx ctx;
	static struct cap cap;
	u8 rsp[OMCI_FRAME_MAX], c[2];
	struct omci_msg r;
	mib_init(&mib);
	cap_ctx(&ctx, &mib, &cap);
	(void)mib_me_create(&mib, 297, 0, NULL);
	set_be16(c, 0xffff);
	expect(xfer(&ctx, &mib, 0xa0, OMCI_ACT_GET, 297, 0, c, 2, rsp, &r) == 0 && r.content[0] == OMCI_MR_ATTR_FAILED &&
	       get_be16(r.content + 1) == 0 && get_be16(r.content + 28) == 0x007f,
	       "xp get: an undefined attribute past the budget still answers 9, mask 0, optional 0x007f");
	/* a not-supported attribute (prop 0x100; 268 attrs 6 and 8) is flagged by the validity getter 0x40ac94 but is not in
	 * the class's invalid mask: 9, attribute mask 0, execution 0x0500 (the live MIB's Get 268 1-9) */
	(void)mib_me_create(&mib, 268, 1, NULL);
	set_be16(c, 0xff80);
	expect(xfer(&ctx, &mib, 0xa1, OMCI_ACT_GET, 268, 1, c, 2, rsp, &r) == 0 && r.content[0] == OMCI_MR_ATTR_FAILED &&
	       get_be16(r.content + 1) == 0 && get_be16(r.content + 28) == 0 && get_be16(r.content + 30) == 0x0500,
	       "xp get: 268 attrs 1-9 -> 9, mask 0, opt 0, exec 0x0500 (the N attributes)");
	/*@ an extended Get answers result · mask · optional mask · execution mask · values (stock2 @0x42a6a6-0x42a6c8; the
	 * differential fuzzer's F2: ours had result · mask · values) — ONU data's sync included */
	set_be16(c, 0x8000);
	expect(xp_ext(&ctx, &mib, 0xa4, OMCI_ACT_GET, 2, 0, c, 2, rsp, &r) == 0 && r.content_len == 8 &&
	       r.content[0] == OMCI_MR_OK && get_be16(r.content + 1) == 0x8000 && get_be16(r.content + 3) == 0 &&
	       get_be16(r.content + 5) == 0 && r.content[7] == mib_data_sync_get(&mib),
	       "xp get: extended layout result, mask, opt, exec, value");
	/* an extended Get of an undefined attribute (ONU data has one) carries G.988's masks in the extended places —
	 * result 9, attribute mask 0, optional-attribute mask = it, execution mask 0, no value */ /*@ TASKS #686 */
	set_be16(c, 0x4000);
	expect(xp_ext(&ctx, &mib, 0xa5, OMCI_ACT_GET, 2, 0, c, 2, rsp, &r) == 0 && r.content_len == 7 &&
	       r.content[0] == OMCI_MR_ATTR_FAILED && get_be16(r.content + 1) == 0 && get_be16(r.content + 3) == 0x4000 &&
	       get_be16(r.content + 5) == 0, "xp get: extended, an undefined attribute -> 9, mask 0, optional 0x4000, exec 0");
	/*@ an extended Get under 2 content bytes -> 1, length 1 (@0x42a5bc) — the generic core and the PM Get alike */
	expect(xp_ext(&ctx, &mib, 0xa2, OMCI_ACT_GET, 268, 1, c, 1, rsp, &r) == 0 && r.content_len == 1 &&
	       r.content[0] == OMCI_MR_PROC_ERR, "xp get: a 1-byte extended Get -> 1, length 1");
	/*@ a table attribute outside the session's OMCC version is invalid like an absent one: 310 attr 7 (mask 0x300) at the
	 * launch default (bit 0x80) -> 1 (attr 6, stock2's own example, is valid at every version since W1060 —
	 * OMCID-FIX(me310 a6 at any omcc), omcid_test_mcast.c t_mc_310) */
	{
		(void)mib_me_create(&mib, 310, 0x0102, NULL);
		set_be16(c, 0x0200);
		expect(xfer(&ctx, &mib, 0xa3, OMCI_ACT_GET, 310, 0x0102, c, 2, rsp, &r) == 0 && r.content[0] == OMCI_MR_ATTR_FAILED &&
		       get_be16(r.content + 28) == 0x0200,
		       "xp get: 310 attr 7 at OMCC 0xA0 -> 9, optional 0x0200 (OMCC-gated table attribute; stock2 1)");
	}
}
OMCID_UTEST(t_xp_get_precheck);

/* the composite validate (omcid_class_validate): stock2's own validates but 45/47/329 run default_me_validate first.
 * Create 268 with port id 0x8080 (max 0xfff) and direction 0x80 (ENUM 1..3) -> 3 + 0xa000 (the fuzzer's Create_268_0xf:
 * ours answered 1); Create 266 naming a missing CTP with interworking option 3 -> 3 + 0xc000 (0x41740c: the CTP lookup;
 * Create_266_0x7a57, ours 1) */
static void t_xp_validate_composite(void)
{
	static struct mib mib;
	struct omci_ctx ctx;
	static struct cap cap;
	u8 rsp[OMCI_FRAME_MAX], c[32];
	struct omci_msg r;
	static const u8 c268[] = { 0x80, 0x80, 0x00, 0x00, 0x80, 0x80, 0x3e, 0xff, 0xff, 0x80, 0x38, 0x38, 0x25 };
	static const u8 c266[] = { 0x00, 0xff, 0x03, 0x80, 0x27, 0x06, 0x83, 0x00, 0x00 };
	mib_init(&mib);
	cap_ctx(&ctx, &mib, &cap);
	expect(xfer(&ctx, &mib, 0xb0, OMCI_ACT_CREATE, 268, 0x000f, c268, sizeof c268, rsp, &r) == 0 &&
	       r.content[0] == OMCI_MR_PARAM_ERR && get_be16(r.content + 1) == 0xa000 && !mib_me_find(&mib, 268, 0x000f),
	       "xp validate: Create 268 port 0x8080 / direction 0x80 -> 3 + 0xa000");
	memset(c, 0, sizeof c);
	memcpy(c, c266, sizeof c266);
	cap.total = 0;
	expect(xfer(&ctx, &mib, 0xb1, OMCI_ACT_CREATE, 266, 0x7a57, c, sizeof c266, rsp, &r) == 0 &&
	       r.content[0] == OMCI_MR_PARAM_ERR && get_be16(r.content + 1) == 0xc000 && cap.total == 0,
	       "xp validate: Create 266 on a missing CTP, option 3 -> 3 + 0xc000, nothing driven");
}
OMCID_UTEST(t_xp_validate_composite);

/*@ a GEM port PMHD whose CTP is missing: the Create fails in the init (mib_me_find -11 -> 3) and its shutdown still runs
 * stock2's cnt_reset 0x43ba40 — the GTC reset; the GEM reset only with a GEM port (OMCID-FIX(gem pmhd reset index)) */
static void t_xp_gem_pmhd_failed_create(void)
{
	static struct mib mib;
	struct omci_ctx ctx;
	static struct cap cap;
	u8 rsp[OMCI_FRAME_MAX], c[2] = { 0x80, 0x03 };
	struct omci_msg r;
	mib_init(&mib);
	cap_ctx(&ctx, &mib, &cap);
	mib.ctx = &ctx;
	cap.n = cap.total = 0;
	expect(xfer(&ctx, &mib, 0xc0, OMCI_ACT_CREATE, 267, 0xb36d, c, 2, rsp, &r) == 0 && r.content[0] == OMCI_MR_PARAM_ERR &&
	       !mib_me_find(&mib, 267, 0xb36d), "xp pm: Create 267 without its CTP -> 3");
	expect(cap.n == 1 && cap.ev[0].cmd == 0x80080312u, "xp pm: the failed Create's shutdown: GTC_COUNTER_RESET only");
}
OMCID_UTEST(t_xp_gem_pmhd_failed_create);

/*@ an accepted extended Test answers content length 1 + result 0 (OMCID-FIX(test ext len); stock2 length 0) */
static void t_xp_test_ext_len(void)
{
	static struct mib mib;
	struct omci_ctx ctx;
	static struct cap cap;
	u8 rsp[OMCI_FRAME_MAX], c[1] = { 7 };
	struct omci_msg r;
	mib_init(&mib);
	cap_ctx(&ctx, &mib, &cap);
	(void)mib_me_create(&mib, 263, 0x8001, NULL);
	expect(xp_ext(&ctx, &mib, 0xd0, OMCI_ACT_TEST, 263, 0x8001, c, 1, rsp, &r) == 0 && r.content_len == 1,
	       "xp test: an extended Test response carries its result byte");
}
OMCID_UTEST(t_xp_test_ext_len);

/* 46's Get reads the whole ME (attr 5's 128-row walk) once per requested attribute that fits: attrs 1-8 = 27 bytes, attr 8
 * past the 25-byte budget -> 7 walks (the fuzzer's me45_create_delete_cycle k2: stock2 896 reads, ours 128) */
static void t_xp_mbcd_get_reads(void)
{
	static struct mib mib;
	struct omci_ctx ctx;
	static struct cap cap;
	u8 rsp[OMCI_FRAME_MAX], c[2];
	struct omci_msg r;
	u8 c45[17];
	mib_init(&mib);
	cap_ctx(&ctx, &mib, &cap);
	msbp_content(c45, 0, 0, 0x8000, 0, 0);
	(void)xfer(&ctx, &mib, 0xdf, OMCI_ACT_CREATE, 45, 0x0107, c45, 17, rsp, &r);   /* makes its 46 */
	set_be16(c, 0xff00);
	cap.n = cap.total = 0;
	expect(xfer(&ctx, &mib, 0xe0, OMCI_ACT_GET, 46, 0x0107, c, 2, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
	       get_be16(r.content + 1) == 0xfe00 && cap.total == 7u * 128u, "xp get: 46 attrs 1-8 -> 7 whole-ME reads, mask 0xfe00");
}
OMCID_UTEST(t_xp_mbcd_get_reads);
