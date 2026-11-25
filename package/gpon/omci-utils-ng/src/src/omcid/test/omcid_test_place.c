/* SPDX-License-Identifier: GPL-2.0-only */
/* omcid_test_place.c — TASKS #672 Part 1 (W970 §1.1, W973): the placement compiler (omcid_place.c), the overlay store and the
 * OLT's view of it (omcid_overlay.c, msg_handle, the MIB upload), the Service Map's tick and document (omcid_svc.c).
 *
 * Every test builds its own ctx + MIB (cap_ctx + mib_init, the shared fake GPE table store) and provisions it with real OMCI
 * frames under origin OLT — as msg_handle sees the OLT's. The router point is seeded as the template would: a PPTP UNI 0x0101
 * (ME 11, PPTP map -> LAN 0) or a VEIP 0x0e01 (ME 329, VEIP map -> LAN 0). Every rule has a positive case and a MUTANT (the
 * same MIB one fact different, or the compile not run) that must come out the other way. The expected rows are vi_core.c's,
 * re-derived from its own format strings below (vi_row_*), never from the code under test.
 */
#include "omcid_test.h"
#include "omcid_persona.h"
#include "omcid_svc.h"
#include "omcid_place.h"
#include "omcid_overlay.h"
#include "omcid_uni.h"
#include "omcid_equip.h"
#include "omcid_table.h"
#include "omcid_ubusapi.h"
#include "omcid_vlan.h"   /* the ext-VLAN entry sizes the fake driver keeps */
#include "omcid_mcast.h"  /* W995: the ANI exception meter a ME 309 create needs */
#include "omcid_pm.h"     /* TASKS #696: the GEM port counters the hysteresis reads */
#include "omcid_qos.h"    /* W1090: the exception profile requests (the fake keeps their masks) */
#include "omcid_untag.h"  /* W1090: the router-frame observer */
#include "omcid_lct.h"    /* W1112: the LAN port exception binding the fake keeps */
#include "omcid_tv.h"     /* W1150: the TV document */
#include "omcid_rbjson.h" /* W1150: the ubus method answered as JSON text */
#include "omcid_mcc.h"    /* W1150: the joins it shows */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static struct omci_ctx C;
static struct mib M;
static struct cap K;
static u16 g_tci = 0x4000;

/* the fake driver's ext-VLAN entries and tagging filters (as omcid_test_vlan.c's vlan_issue): GET answers what SET stored,
 * a filter CREATE hands out the next index; the rest is the shared capture shim's table store */
static u8 g_ev[OMCID_EXT_VLAN_ENTRIES][OMCID_EXT_VLAN_BUF];
static u32 g_tf_next;
static bool g_fail_tf;    /* W1035: the driver refuses every tagging filter create (a refused ME 84 write) */
static u32 g_issued;      /* every request this fake answered */
static u32 g_gem_tx;      /* TASKS #696: the frames every GEM port counter answers sent (the hysteresis' traffic) */
static u32 g_gem_reads;   /* ... and how many GEM counter reads were made */
static u64 g_bp_good, g_bp_disc;   /* TASKS #727: what every bridge-port TOTAL read answers (ibp_good, ibp_discard) */
static u32 g_bp_reads;
static bool g_bp_refused;
static u64 g_gem_rx_f, g_gem_rx_b, g_lan_mc;   /* W1150: what the GEM / LAN TOTAL reads answer (the TV document's traffic) */
static u64 g_gem_tx_f;                          /* W1180: ... and the GEM total's sent frames (a placed-nowhere service's) */
static u32 g_gemt_reads, g_lant_reads;
static bool g_tot_refused;
static u32 g_exc_in[8], g_exc_eg[8];   /* W1090: the exception profiles' masks (GET answers what SET stored) */
/* W1112: the redirection table's rows (queue, snooping_enable; 7.5.1 gpe_exception_queue_cfg_get: index >= 32 refused), each
 * LAN port's and GEM port's exception profile (GET answers what SET stored; the driver's init: every port on profile 0) */
static u32 g_row_q[32], g_row_snoop[32];
static u32 g_lan_prof[4], g_ani_ds[256], g_ani_us[256];
static u32 g_exc_sets;       /* exception profile writes */
static bool g_row_refused;   /* the driver refuses the row read */
static u32 g_row_reads;      /* row reads answered */
static void obs_rows(u32 queue, u32 snoop)
{
	static const u8 r[3] = { OMCID_UT_EXC_PPPOE_BC, OMCID_UT_EXC_DHCP, OMCID_UT_EXC_PPPOE };
	for (u32 i = 0; i < 3; i++) {
		g_row_q[r[i]] = queue;
		g_row_snoop[r[i]] = snoop;
	}
}
static int pl_issue(struct omci_ctx *ctx, u32 cmd, void *data, u32 size)
{
	u32 *w = (u32 *)data;
	g_issued++;
	switch (cmd) {
	case OMCID_IOC_GPE_EXCEPTION_QUEUE_CFG_GET:
		g_row_reads++;
		if (g_row_refused || size < 20 || w[0] >= 32)
			return -5;
		w[1] = g_row_q[w[0]];
		w[2] = g_row_snoop[w[0]];
		w[3] = w[4] = 0;
		return 0;
	case OMCID_IOC_GPE_LAN_EXC_CFG_GET:
		if (size >= 16 && w[0] < 4)
			w[1] = g_lan_prof[w[0]];
		return 0;
	case OMCID_IOC_GPE_LAN_EXC_CFG_SET:
		if (size >= 16 && w[0] < 4)
			g_lan_prof[w[0]] = w[1];
		return 0;
	case OMCID_IOC_GPE_ANI_EXC_CFG_GET:
		if (size >= 12 && w[0] < 256) {
			w[1] = g_ani_ds[w[0]];
			w[2] = g_ani_us[w[0]];
		}
		return 0;
	case OMCID_IOC_GPE_ANI_EXC_CFG_SET:
		if (size >= 12 && w[0] < 256) {
			g_ani_ds[w[0]] = w[1];
			g_ani_us[w[0]] = w[2];
		}
		return 0;
	case OMCID_IOC_GPE_EXC_PROFILE_CFG_GET:
		if (size >= 12 && w[0] < 8) {
			w[1] = g_exc_in[w[0]];
			w[2] = g_exc_eg[w[0]];
		}
		return 0;
	case OMCID_IOC_GPE_EXC_PROFILE_CFG_SET:
		g_exc_sets++;
		if (size >= 12 && w[0] < 8) {
			g_exc_in[w[0]] = w[1];
			g_exc_eg[w[0]] = w[2];
		}
		return 0;
	case PM_IOC_BP_TOTAL_COUNTER_GET:   /* TASKS #727: {index} in; {index, learning, ibp_good, ibp_discard, ...} (u64 at +4) */
		g_bp_reads++;
		if (g_bp_refused || size < 11u * 4u)
			return -1;
		memset(w + 1, 0, 10u * 4u);
		w[1 + BPC_IBP_GOOD / 4u] = (u32)(g_bp_good >> 32);
		w[2 + BPC_IBP_GOOD / 4u] = (u32)g_bp_good;
		w[1 + BPC_IBP_DISCARD / 4u] = (u32)(g_bp_disc >> 32);
		w[2 + BPC_IBP_DISCARD / 4u] = (u32)g_bp_disc;
		return 0;
	case PM_IOC_GEM_TOTAL_COUNTER_GET:   /* W1150: {gpix} in; the totals (u64, hi first) at word 1 on */
		g_gemt_reads++;
		if (g_tot_refused || size < 9u * 4u)
			return -1;
		memset(w + 1, 0, 8u * 4u);
		w[1 + GEM_RX_FRAMES / 4u] = (u32)(g_gem_rx_f >> 32);
		w[2 + GEM_RX_FRAMES / 4u] = (u32)g_gem_rx_f;
		w[1 + GEM_TX_FRAMES / 4u] = (u32)(g_gem_tx_f >> 32);
		w[2 + GEM_TX_FRAMES / 4u] = (u32)g_gem_tx_f;
		w[1 + GEM_RX_BYTES / 4u] = (u32)(g_gem_rx_b >> 32);
		w[2 + GEM_RX_BYTES / 4u] = (u32)g_gem_rx_b;
		return 0;
	case PM_IOC_LAN_TOTAL_COUNTER_GET:   /* W1150: {lan} in; the lan_cnt_val at word 1 */
		g_lant_reads++;
		if (g_tot_refused || size < PM_LAN_THR_WORDS * 4u)
			return -1;
		memset(w + 1, 0, (PM_LAN_THR_WORDS - 1u) * 4u);
		w[1 + LAN_SCE_TX_MC / 4u] = (u32)(g_lan_mc >> 32);
		w[2 + LAN_SCE_TX_MC / 4u] = (u32)g_lan_mc;
		return 0;
	case PM_IOC_GEM_COUNTER_GET:   /* {gpix, reset, curr} in; the counters at word 3 on (omci_api_gem_port_pmhd_cnt_get) */
		g_gem_reads++;
		if (size >= 11u * 4u) {
			memset(w + 3, 0, 8u * 4u);
			w[3 + GEM_TX_FRAMES / 4u + 1u] = g_gem_tx;
		}
		return 0;
	case OMCID_IOC_GPE_EXT_VLAN_GET:
		if (w[0] < OMCID_EXT_VLAN_ENTRIES) {
			u32 idx = w[0];
			memcpy(data, g_ev[idx], 1042);
			w[0] = idx;
		}
		return 0;
	case OMCID_IOC_GPE_EXT_VLAN_SET:
		if (w[0] < OMCID_EXT_VLAN_ENTRIES)
			memcpy(g_ev[w[0]], data, 1042);
		return 0;
	case OMCID_IOC_GPE_TAGGING_FILTER_CREATE:
		if (g_fail_tf)
			return -1;
		w[0] = g_tf_next++;
		return 0;
	case OMCID_IOC_GPE_TAGGING_FILTER_DELETE:
	case OMCID_IOC_GPE_EXT_VLAN_CUSTOM_GET:
	case OMCID_IOC_GPE_EXT_VLAN_CUSTOM_SET:
	case OMCID_IOC_GPE_PARSER_CFG_GET:
	case OMCID_IOC_GPE_PARSER_CFG_SET:
	case OMCID_IOC_GPE_SCE_CONSTANTS_GET:
	case OMCID_IOC_GPE_SCE_CONSTANTS_SET:
		if ((cmd >> 29) & 2u)
			memset(data, 0, size);
		return 0;
	default:
		return cap_issue(ctx, cmd, data, size);
	}
}

static void fix(bool veip)
{
	static const u8 zero4[4];
	mib_init(&M);
	cap_ctx(&C, &M, &K);
	K.fake = true;
	memset(g_ev, 0, sizeof g_ev);
	memset(g_exc_in, 0, sizeof g_exc_in);
	memset(g_exc_eg, 0, sizeof g_exc_eg);
	/* the driver's own init (gpe_redirection_table_init: queue 0xff, snooping 0; every port on profile 0) — and then the three
	 * observer rows COPYING to the exc netdev's first queue, the state the observer needs (W1112: t_untag_unavailable takes the
	 * driver's init and the bench's state instead) */
	for (u32 i = 0; i < 32; i++) {
		g_row_q[i] = 0xff;
		g_row_snoop[i] = 0;
	}
	obs_rows(OMCID_UT_EXC_QUEUE_LO, 1);
	memset(g_lan_prof, 0, sizeof g_lan_prof);
	memset(g_ani_ds, 0, sizeof g_ani_ds);
	memset(g_ani_us, 0, sizeof g_ani_us);
	g_row_refused = false;
	g_row_reads = g_exc_sets = 0;
	g_tf_next = 3;
	g_fail_tf = false;
	g_gem_tx = g_gem_reads = 0;
	C.dev_issue = pl_issue;
	omcid_olt_vendor_set(zero4);
	omcid_omcc_version_set(0xa0);
	omci_tbl_clock_set(NULL);
	omcid_svc_doc_at(NULL);
	omcid_svc_init(&C);
	(void)omcid_mib_origin(&M, OMCID_ORIGIN_OLT);
	if (veip) {
		(void)mib_me_create(&M, 329, 0x0e01, NULL);
		(void)omcid_uni_map_explicit(OMCID_UNI_MAP_VEIP, 0x0e01, 0);
	} else {
		(void)mib_me_create(&M, 11, 0x0101, NULL);
		(void)omci_map_explicit(&C, OMCI_MAP_PPTPETHUNI, 0x0101, 0);
	}
	(void)mib_me_create(&M, 134, 0, NULL);
}

/* one OLT frame: the answer's result byte (0xff = no answer) */
static u8 olt(u8 action, u16 cls, u16 inst, const u8 *c, u32 n)
{
	u8 rsp[OMCI_FRAME_MAX];
	struct omci_msg r;
	u8 prev = omcid_mib_origin(&M, OMCID_ORIGIN_OLT);
	int rc = xfer(&C, &M, g_tci++, action, cls, inst, c, n, rsp, &r);
	omcid_mib_origin(&M, prev);
	return rc == 0 && r.content_len ? r.content[0] : 0xff;
}

/* an OLT Get of one attribute: the answer's value bytes (after result + mask) into out */
static u8 olt_get(u16 cls, u16 inst, u8 attr, u8 *out, u32 n)
{
	u8 rsp[OMCI_FRAME_MAX], c[2];
	struct omci_msg r;
	u8 prev = omcid_mib_origin(&M, OMCID_ORIGIN_OLT);
	int rc;
	set_be16(c, (u16)(0x8000u >> (attr - 1u)));
	rc = xfer(&C, &M, g_tci++, OMCI_ACT_GET, cls, inst, c, 2, rsp, &r);
	omcid_mib_origin(&M, prev);
	if (rc != 0 || !r.content_len)
		return 0xff;
	if (out && r.content_len >= 3u + n)
		memcpy(out, r.content + 3, n);
	return r.content[0];
}

static void bridge(u16 inst)
{
	u8 c[17];
	msbp_content(c, 1, 0, 0x8000, 0, 300);
	expect(olt(OMCI_ACT_CREATE, 45, inst, c, 17) == 0, "place: OLT Create ME 45");
}

static u8 port(u16 inst, u16 br, u8 pn, u8 tp, u16 ptr)
{
	u8 c[14];
	mbpcd_content(c, br, tp, ptr, 0);
	c[2] = pn;
	return olt(OMCI_ACT_CREATE, 47, inst, c, 14);
}

static u8 ev171(u16 inst, u8 assoc, u16 ptr)
{
	u8 c[3] = { assoc, (u8)(ptr >> 8), (u8)ptr };
	return olt(OMCI_ACT_CREATE, 171, inst, c, 3);
}

static u8 ev_row(u16 inst, const u8 *row)
{
	u8 c[18];
	set_be16(c, 0x0400);
	memcpy(c + 2, row, 16);
	return olt(OMCI_ACT_SET, 171, inst, c, 18);
}

static u8 filter84(u16 inst, const u16 *vid, u8 n, u8 op)
{
	u8 c[26];
	memset(c, 0, sizeof c);
	for (u8 i = 0; i < n; i++)
		set_be16(c + 2 * i, vid[i]);
	c[24] = op;
	c[25] = n;
	return olt(OMCI_ACT_CREATE, 84, inst, c, 26);
}

static int compile(const struct omcid_intent *in)
{
	return omcid_place_compile(&C, in, 1000);
}

/* W1090: how many overlay entries in force a rule holds */
static u32 ov_rule_n(u8 rule)
{
	u32 n = 0;
	for (u32 i = 0; i < omcid_overlay_count(); i++)
		n += omcid_overlay_at(i)->rule == rule;
	return n;
}

static const struct omcid_ov *ov_find(u8 op, u16 cls, u16 inst, u8 attr)
{
	for (u32 i = 0; i < omcid_overlay_count(); i++) {
		const struct omcid_ov *e = omcid_overlay_at(i);
		if (e->op == op && e->cls == cls && e->inst == inst && (op != OMCID_OV_ATTR || e->attr == attr))
			return e;
	}
	return NULL;
}

/* ====================================================================== the rows: vi_core.c's own format strings */
static void hexrow(const char *txt, u8 row[16])
{
	unsigned b[16];
	memset(row, 0, 16);
	if (sscanf(txt, "%x %x %x %x %x %x %x %x %x %x %x %x %x %x %x %x", &b[0], &b[1], &b[2], &b[3], &b[4], &b[5], &b[6],
		   &b[7], &b[8], &b[9], &b[10], &b[11], &b[12], &b[13], &b[14], &b[15]) == 16)
		for (u32 i = 0; i < 16; i++)
			row[i] = (u8)b[i];
}

/* vi_core.c uvlan_set (N) / ip_host_port's rule */
static void vi_row_untag(int uv, u8 row[16])
{
	char m[128];
	int t = uv * 8 + 4;
	snprintf(m, sizeof m, "f8 00 00 00 f8 00 00 00 00 0f 80 00 00 00 %02x %02x", (t >> 8) & 0xFF, t & 0xFF);
	hexrow(m, row);
}

/* vi_core.c vt_row */
static void vi_row_tvlan(int ia, int pa, int ib, int pb, u8 row[16])
{
	char set[128];
	int val_a = ia * 8, val_b = ib >= 0 ? ib * 8 : 0, b_prio = ib >= 0 ? pb : 0xf;
	snprintf(set, sizeof set, "f8 00 00 00 %x%01x %02x %x0 00 40 0f 00 00 00 0%x %02x %02x", pa, (val_a >> 12) & 0xF,
		 (val_a >> 4) & 0xFF, val_a & 0xF, b_prio, ib >= 0 ? (val_b >> 8) & 0xFF : 0, ib >= 0 ? val_b & 0xFF : 0);
	hexrow(set, row);
}

static void t_place_intent_parse(void)
{
	struct omcid_intent in;
	u8 row[16], want[16];
	expect(omcid_svc_intent_parse("2007", NULL, NULL, &in) == 0 && in.has_untag && in.untag.to_vid == 2007 &&
	       in.untag.to_pcp == 0, "intent: uvlan 2007");
	expect(omcid_place_row_untag(&in.untag, row), "intent: uvlan 2007 has a row");
	vi_row_untag(2007, want);
	expect(!memcmp(row, want, 16), "intent: uvlan 2007's row = vi_core.c's (Daniil's recorded ...3e bc)");
	hexrow("f8 00 00 00 f8 00 00 00 00 0f 80 00 00 00 3e bc", want);
	expect(!memcmp(row, want, 16), "intent: uvlan 2007's row = the recorded recipe write");
	expect(omcid_svc_intent_parse(" u ", NULL, NULL, &in) == 0 && in.has_untag && in.untag.to_pcp == 15 &&
	       omcid_place_row_untag(&in.untag, row), "intent: uvlan u");
	hexrow("f8 00 00 00 f8 00 00 00 00 0f 00 00 00 0f 00 00", want);
	expect(!memcmp(row, want, 16), "intent: uvlan u = vi_core.c's untagged pass row");
	expect(omcid_svc_intent_parse("2u", NULL, NULL, &in) < 0 && !in.has_untag, "intent: uvlan '2u' refused");
	expect(omcid_svc_intent_parse("4095", NULL, NULL, &in) < 0 && !in.has_untag, "intent: uvlan 4095 refused");
	expect(omcid_svc_intent_parse(NULL, "6:47", NULL, &in) == 0 && in.n_tr == 1 && in.tr[0].from_vid == 6 &&
	       in.tr[0].to_vid == 47 && in.tr[0].from_pcp == -1 && in.tr[0].to_pcp == -1, "intent: tvlan 6:47");
	expect(omcid_place_row_tvlan(&in.tr[0], row), "intent: tvlan 6:47 has a row");
	hexrow("f8 00 00 00 80 03 00 00 40 0f 00 00 00 08 01 78", want);
	expect(!memcmp(row, want, 16), "intent: tvlan 6:47's row = Wacke's recorded recipe write");
	expect(omcid_svc_intent_parse(NULL, "307:307,3987:3987,3988:3988", NULL, &in) == 0 && in.n_tr == 3,
	       "intent: Micallan's three groups");
	{
		static const int v[3] = { 307, 3987, 3988 };
		bool all = true;
		for (u32 i = 0; i < 3; i++) {
			vi_row_tvlan(v[i], 8, v[i], 8, want);
			all = all && omcid_place_row_tvlan(&in.tr[i], row) && !memcmp(row, want, 16);
		}
		expect(all, "intent: 307 / 3987 / 3988 rows = vi_core.c vt_row's");
		hexrow("f8 00 00 00 80 99 80 00 40 0f 00 00 00 08 09 98", want);
		expect(omcid_place_row_tvlan(&in.tr[0], row) && !memcmp(row, want, 16),
		       "intent: 307:307 = Micallan's unit read-back row f800000080998000400f000000080998");
	}
	expect(omcid_svc_intent_parse(NULL, "10@3:20@5, 30:u", NULL, &in) == 0 && in.n_tr == 2 && in.tr[0].from_pcp == 3 &&
	       in.tr[0].to_pcp == 5 && in.tr[1].to_pcp == 15, "intent: priorities and an untag");
	vi_row_tvlan(10, 3, 20, 5, want);
	expect(omcid_place_row_tvlan(&in.tr[0], row) && !memcmp(row, want, 16), "intent: 10@3:20@5 = vi_core.c's");
	vi_row_tvlan(30, 8, -1, 8, want);
	expect(omcid_place_row_tvlan(&in.tr[1], row) && !memcmp(row, want, 16), "intent: 30:u = vi_core.c's");
	expect(omcid_svc_intent_parse(NULL, "5000:1,7:8", NULL, &in) < 0 && in.n_tr == 1 && in.tr[0].from_vid == 7,
	       "intent: a bad group refused, the others kept");
	expect(omcid_svc_intent_parse(NULL, NULL, "4015", &in) == 0 && in.mgmt_vid == 4015, "intent: mgmt_vlan 4015");
	{
		struct omcid_vid_map m = { 0, 4015, -1, 0 };
		hexrow("f8 00 00 00 f8 00 00 00 00 0f 80 00 00 00 7d 7c", want);
		expect(omcid_place_row_untag(&m, row) && !memcmp(row, want, 16), "intent: mgmt 4015's row = Wacke's recorded");
	}
	expect(omcid_svc_intent_parse(NULL, NULL, "0", &in) < 0 && !in.mgmt_vid, "intent: mgmt_vlan 0 refused");
	expect(omcid_svc_intent_parse(NULL, NULL, NULL, &in) == 0 && !in.has_untag && !in.n_tr && !in.mgmt_vid,
	       "intent: nothing set = the empty intent");
	/* gpon.onu.mcast_vlan (user 2026-11-11: the 19.07 firmware's mvlan / mvlansource in tvlan's form, router side first) */
	(void)omcid_svc_intent_parse(NULL, NULL, NULL, &in);
	expect(omcid_intent_mcast_parse("45", &in) == 0 && in.mc_router_vid == 45 && in.mc_router_pcp == -1 && !in.mc_olt_vid,
	       "intent: mcast_vlan 45 = every multicast VID as 45");
	expect(omcid_intent_mcast_parse(" 45 : 4000 ", &in) == 0 && in.mc_router_vid == 45 && in.mc_router_pcp == -1 &&
	       in.mc_olt_vid == 4000, "intent: mcast_vlan ' 45 : 4000 ' = the operator's 4000 as 45");
	expect(omcid_intent_mcast_parse("4094:1", &in) == 0 && in.mc_router_vid == 4094 && in.mc_olt_vid == 1,
	       "intent: mcast_vlan 4094:1 (the bounds)");
	expect(omcid_intent_mcast_parse("43@5", &in) == 0 && in.mc_router_vid == 43 && in.mc_router_pcp == 5 && !in.mc_olt_vid,
	       "intent: mcast_vlan 43@5 = router VID 43 with PCP 5");
	expect(omcid_intent_mcast_parse("43@7:40", &in) == 0 && in.mc_router_vid == 43 && in.mc_router_pcp == 7 &&
	       in.mc_olt_vid == 40, "intent: mcast_vlan 43@7:40 = router VID 43 PCP 7 from operator VID 40");
	expect(omcid_intent_mcast_parse("45@0:4000", &in) == 0 && in.mc_router_vid == 45 && in.mc_router_pcp == 0 &&
	       in.mc_olt_vid == 4000, "intent: mcast_vlan 45@0:4000 = PCP 0 bound");
	{
		static const char *const bad[] = {
			"0", "4095", "45:0", "45:4095", "abc", "45:", ":45", "45:40:1", "u",
			"45@8", "45@", "45@a", "45:40@3", "43@5:0", "45@3@4", "-1"
		};
		for (u32 i = 0; i < sizeof bad / sizeof bad[0]; i++) {
			char what[64];
			(void)omcid_svc_intent_parse(NULL, NULL, NULL, &in);
			snprintf(what, sizeof what, "intent: mcast_vlan '%s' refused, said", bad[i]);
			expect(omcid_intent_mcast_parse(bad[i], &in) < 0 && !in.mc_router_vid &&
			       in.mc_router_pcp == -1 && !in.mc_olt_vid && in.n_ref == 1 &&
			       !strcmp(in.ref[0].opt, "mcast_vlan"), what);
		}
	}
	expect(omcid_intent_mcast_parse("", &in) == 0 && !in.mc_router_vid && in.mc_router_pcp == -1 &&
	       omcid_intent_mcast_parse(NULL, &in) == 0 && !in.mc_router_vid && in.mc_router_pcp == -1,
	       "intent: mcast_vlan unset = the OLT's multicast VLAN");
	expect(omcid_intent_igmp_parse("", &in) == 0 && in.mc_igmp_ver == 0 &&
	       omcid_intent_igmp_parse(NULL, &in) == 0 && in.mc_igmp_ver == 0 &&
	       omcid_intent_igmp_parse("1", &in) == 0 && in.mc_igmp_ver == 1 &&
	       omcid_intent_igmp_parse("2", &in) == 0 && in.mc_igmp_ver == 2 &&
	       omcid_intent_igmp_parse("3", &in) == 0 && in.mc_igmp_ver == 3,
	       "intent: igmp_version accepts empty or 1..3");
	{
		static const char *const bad_igmp[] = { "0", "4", "12", "v2" };
		for (u32 i = 0; i < sizeof bad_igmp / sizeof bad_igmp[0]; i++) {
			(void)omcid_svc_intent_parse(NULL, NULL, NULL, &in);
			expect(omcid_intent_igmp_parse(bad_igmp[i], &in) < 0 && !in.mc_igmp_ver && in.n_ref == 1 &&
			       !strcmp(in.ref[0].opt, "igmp_version"), "intent: bad igmp_version refused");
		}
	}
	expect(omcid_svc_intent_parse("2007", "6:47", "4015", &in) == 0 && omcid_intent_mcast_parse("45:4000", &in) == 0 &&
	       in.has_untag && in.n_tr == 1 && in.mgmt_vid == 4015 && in.mc_router_vid == 45,
	       "intent: mcast_vlan beside the other three, each kept");
}
OMCID_UTEST(t_place_intent_parse);

/* R1: only the bridge port whose TP is P binds LAN 0 */
static void t_place_r1(void)
{
	u32 lw0, lw1;
	fix(true);
	bridge(0x0101);
	bridge(0x0e01);
	expect(port(0x0e01, 0x0e01, 1, 11, 0x0e01) == 0, "r1: the VEIP bridge's port at P");
	expect(omcid_place_lan_owner(&C, 0x0e01), "r1: the port at P owns the LAN");
	(void)omci_map_explicit(&C, OMCI_MAP_PPTPETHUNI, 0x0101, 0);
	expect(port(0x0101, 0x0101, 1, 1, 0x0101) == 0, "r1: the UNI-1 bridge's port on PPTP 0x0101 (also LAN 0)");
	expect(!omcid_place_lan_owner(&C, 0x0101), "r1: the port on another UNI does not");
	lw0 = rowget(&K, OMCID_GPE_TBL_LAN_PORT, 0, 0, 0, 0xffffffffu);
	lw1 = rowget(&K, OMCID_GPE_TBL_LAN_PORT, 0, 1, 0, 0xffffffffu);
	{
		u8 c[3] = { 0x00, 0x08, 4 };   /* a Set of attr 13 (learning depth): the port's update runs again */
		expect(olt(OMCI_ACT_SET, 47, 0x0101, c, 3) == 0, "r1: an OLT write to the other port later");
	}
	expect(rowget(&K, OMCID_GPE_TBL_LAN_PORT, 0, 0, 0, 0xffffffffu) == lw0 &&
	       rowget(&K, OMCID_GPE_TBL_LAN_PORT, 0, 1, 0, 0xffffffffu) == lw1,
	       "r1: ... leaves the LAN port's row as the port at P wrote it");
	/* mutant: no router point -> stock2's last writer wins */
	fix(false);
	(void)mib_me_delete(&M, 11, 0x0101);
	expect(omcid_place_lan_owner(&C, 0x0101), "r1 mutant: no ME 11 / 329 in the MIB -> every port binds (stock2)");
}
OMCID_UTEST(t_place_r1);

/* R2: no port at P -> the first UNI-side port is realised at P; the OLT still reads its own values */
static void t_place_r2(void)
{
	struct omcid_intent none;
	struct me *bp;
	u8 v[2];
	u8 ds0;
	memset(&none, 0, sizeof none);
	fix(true);
	bridge(1);
	(void)omci_map_explicit(&C, OMCI_MAP_PPTPETHUNI, 0x0101, 1);   /* TASKS #696: a second UNI (LAN 1) */
	(void)mib_me_create(&M, 11, 0x0101, NULL);
	expect(port(0x5901, 1, 1, 1, 0x0101) == 0, "r2: the OLT's port on PPTP 0x0101 (P is the VEIP)");
	ds0 = mib_data_sync_get(&M);
	expect(compile(&none) > 0, "r2: compiled");
	bp = mib_me_find(&M, 47, 0x5901);
	expect(bp && bp->data[3] == 11 && get_be16(bp->data + 4) == 0x0e01, "r2: the handlers see the port at P (tp 11, 0x0e01)");
	expect(ov_find(OMCID_OV_ATTR, 47, 0x5901, 3) && ov_find(OMCID_OV_ATTR, 47, 0x5901, 4), "r2: two overrides in force");
	expect(omcid_place_lan_owner(&C, 0x5901), "r2: the realised port owns the LAN");
	expect(olt_get(47, 0x5901, 3, v, 1) == 0 && v[0] == 1, "r2: the OLT's Get of attr 3 answers its own TP type 1");
	expect(olt_get(47, 0x5901, 4, v, 2) == 0 && get_be16(v) == 0x0101, "r2: ... and its own pointer 0x0101");
	expect(mib_data_sync_get(&M) == ds0, "r2: the MIB data sync did not move");
	expect(compile(&none) >= 0 && omcid_overlay_count() == 2, "r2: compiling again changes nothing");
	expect(omcid_place_map()->lan_rule == 2 && omcid_place_map()->lan_port == 0x5901, "r2: the map names R2's port");
	/* the OLT re-points it itself: its value is the new shadow, the next compile re-applies R2 */
	{
		u8 c[5];
		set_be16(c, 0x3000);
		c[2] = 1;
		set_be16(c + 3, 0x0101);
		expect(olt(OMCI_ACT_SET, 47, 0x5901, c, 5) == 0, "r2: the OLT Sets attrs 3 / 4");
	}
	bp = mib_me_find(&M, 47, 0x5901);
	expect(bp->data[3] == 1, "r2: the OLT's write is in force until the compile");
	expect(compile(&none) >= 0 && bp->data[3] == 11, "r2: the compile re-applies");
	expect(olt_get(47, 0x5901, 3, v, 1) == 0 && v[0] == 1, "r2: ... and the OLT still reads the value it wrote");
	/* mutant: the port is on a PPTP the module lacks and its bridge has no service -> not re-pointed, and the OLT made a
	 * UNI-side port, so no LOCAL one either (it is building the line its own way; with a service it is R5's: t_place_route) */
	fix(true);
	bridge(1);
	expect(port(0x0101, 1, 1, 1, 0x0101) == 0 && compile(&none) >= 0 && omcid_overlay_count() == 0 &&
	       !omcid_place_map()->has_lan, "r2 mutant: a port on an absent PPTP, no service -> nothing placed (no R2, R3, R5)");
	/* mutant: the port IS at P -> no override */
	fix(true);
	bridge(1);
	expect(port(0x5901, 1, 1, 11, 0x0e01) == 0 && compile(&none) >= 0 && omcid_overlay_count() == 0 &&
	       omcid_place_map()->lan_rule == 1, "r2 mutant: a port at P -> R1, no overlay");
}
OMCID_UTEST(t_place_r2);

/* R3: no UNI-side port at all -> a LOCAL ME 47 at P in the ANI ports' bridge, invisible to the OLT */
static void t_place_r3(void)
{
	struct omcid_intent none;
	u16 id;
	u8 ds0;
	memset(&none, 0, sizeof none);
	fix(true);
	bridge(1);
	mk_gem_pair(&C, &M, &K, 0x0105, 0x105, 3);
	expect(port(0x0101, 1, 1, 5, 0x0105) == 0, "r3: the OLT's only port, on a GEM IW TP");
	ds0 = mib_data_sync_get(&M);
	expect(compile(&none) > 0, "r3: compiled");
	id = omcid_place_map()->lan_port;
	expect(omcid_place_map()->lan_rule == 3 && id >= OMCID_OV_LOCAL_LO && id <= OMCID_OV_LOCAL_HI,
	       "r3: the LAN port is a LOCAL one in the local range");
	expect(mib_me_find(&M, 47, id) && mib_me_find(&M, 47, id)->data[3] == 11 && omcid_overlay_is_local(47, id) &&
	       omcid_overlay_is_local(79, id), "r3: a ME 47 at P exists; it and its ME 79 child are LOCAL");
	{
		u8 tp = 0xff;
		/* W1079: an instance the OLT never created is answered as present with defaults — never with OUR values */
		expect(olt_get(47, id, 3, &tp, 1) == OMCI_MR_OK && tp == 0,
		       "r3: the OLT's Get of it answers as a never-created ME (0, defaults), not with our port's type 11");
	}
	expect(mib_data_sync_get(&M) == ds0, "r3: the MIB data sync did not move");
	{
		bool seen = false;
		(void)mib_copy_ex(&C, &M);
		for (u32 i = 0; mib_copy_at(&M, i); i++)
			seen = seen || (mib_copy_at(&M, i)->instance == id && (mib_copy_at(&M, i)->class_id == 47 ||
									      mib_copy_at(&M, i)->class_id == 79));
		expect(!seen, "r3: the MIB upload holds neither the LOCAL port nor its children");
	}
	/* the OLT creates its own port at P: the next compile drops ours */
	expect(port(0x0e01, 1, 2, 11, 0x0e01) == 0 && compile(&none) >= 0 && !mib_me_find(&M, 47, id) &&
	       omcid_place_map()->lan_rule == 1, "r3: an OLT port at P replaces the LOCAL one");
	/* the OLT creates an instance a LOCAL holds: ours yields, the Create succeeds */
	fix(true);
	bridge(1);
	mk_gem_pair(&C, &M, &K, 0x0105, 0x105, 3);
	(void)port(0x0101, 1, 1, 5, 0x0105);
	(void)compile(&none);
	id = omcid_place_map()->lan_port;
	expect(port(id, 1, 7, 5, 0x0105) == 0 && !omcid_overlay_is_local(47, id), "r3: the OLT's Create of the LOCAL id wins");
	/* mutant: no ANI port -> no bridge to put P in */
	fix(true);
	bridge(1);
	expect(compile(&none) >= 0 && !omcid_place_map()->has_lan && omcid_overlay_count() == 0,
	       "r3 mutant: no ANI port in any bridge -> nothing placed");
}
OMCID_UTEST(t_place_r3);

/* R4 + R7 rows: P's ext-VLAN realised at P, the intent's rows on it, the OLT reads its own rows */
static void t_place_r4_r7(void)
{
	struct omcid_intent in;
	u8 row[16], olt_row[16], v[2];
	struct me *ev;
	fix(true);
	bridge(1);
	(void)mib_me_create(&M, 11, 0x0101, NULL);
	(void)omci_map_explicit(&C, OMCI_MAP_PPTPETHUNI, 0x0101, 1);   /* (LAN 1: R4 re-points it) */
	expect(port(0x5901, 1, 1, 11, 0x0e01) == 0, "r4: the OLT's port at P");
	expect(ev171(0x5901, 2, 0x0101) == 0, "r4: the OLT's ME 171 on PPTP 0x0101 (not P, the VEIP)");
	(void)omcid_svc_intent_parse("2007", NULL, NULL, &in);
	expect(compile(&in) > 0, "r4: compiled");
	ev = mib_me_find(&M, 171, 0x5901);
	expect(ov_find(OMCID_OV_ATTR, 171, 0x5901, 1) && ov_find(OMCID_OV_ATTR, 171, 0x5901, 7), "r4: two overrides");
	expect(ev && ev->data[0] == 10 && get_be16(ev->data + 24) == 0x0e01, "r4: the handlers see association 10 -> P");
	expect(olt_get(171, 0x5901, 1, v, 1) == 0 && v[0] == 2, "r4: the OLT reads its own association 2");
	vi_row_untag(2007, row);
	expect(ov_find(OMCID_OV_ROW, 171, 0x5901, 6) && !memcmp(ov_find(OMCID_OV_ROW, 171, 0x5901, 6)->val, row, 16),
	       "r7: the uvlan row in force on P's ME 171");
	{
		u8 rows[8][16];
		u32 n = omcid_ev_olt_rows(0x5901, rows, 8);
		bool hidden = true;
		for (u32 i = 0; i < n; i++)
			hidden = hidden && memcmp(rows[i], row, 16) != 0;
		expect(n == 3 && hidden, "r7: the OLT's view of the table: its 3 default rows, not ours");
	}
	/* the OLT writes a row with the uvlan row's filter: it is the OLT's now, the compile puts ours back over it */
	hexrow("f8 00 00 00 f8 00 00 00 00 0f 80 00 00 00 00 0c", olt_row);
	expect(ev_row(0x5901, olt_row) == 0, "r7: the OLT's own untagged row arrives");
	{
		struct omcid_ev_rowinfo ri;
		expect(omcid_ev_row_find(0x5901, row, &ri) && !ri.ours && !memcmp(ri.data, olt_row, 16),
		       "r7: ... and is in force until the compile");
		(void)compile(&in);
		expect(omcid_ev_row_find(0x5901, row, &ri) && ri.ours && ri.has_olt && !memcmp(ri.olt, olt_row, 16) &&
		       !memcmp(ri.data, row, 16), "r7: the compile puts ours back, the OLT's row kept as its shadow");
	}
	/* the intent goes: the OLT's row comes back */
	memset(&in, 0, sizeof in);
	(void)compile(&in);
	{
		struct omcid_ev_rowinfo ri;
		expect(omcid_ev_row_find(0x5901, row, &ri) && !ri.ours && !memcmp(ri.data, olt_row, 16),
		       "r7: uvlan unset -> the OLT's row is back");
	}
	/* mutant: the OLT's own row equal to ours -> nothing written */
	fix(true);
	bridge(1);
	(void)port(0x5901, 1, 1, 11, 0x0e01);
	(void)ev171(0x5901, 10, 0x0e01);
	vi_row_untag(2007, row);
	(void)ev_row(0x5901, row);
	(void)omcid_svc_intent_parse("2007", NULL, NULL, &in);
	expect(compile(&in) == 0 && omcid_overlay_count() == 0, "r7 mutant: the OLT's row is already uvlan's -> no overlay");
}
OMCID_UTEST(t_place_r4_r7);

/* R7 without an OLT ME 171 at P: a LOCAL one from vi_core.c's template; mgmt_vlan's IP-host port */
static void t_place_r7_local(void)
{
	struct omcid_intent in;
	const struct omcid_ov *loc;
	u8 row[16];
	fix(false);
	bridge(1);
	expect(port(0x2081, 1, 0x21, 1, 0x0101) == 0, "r7: Wacke's port at P");
	(void)omcid_svc_intent_parse(NULL, "6:47", "4015", &in);
	expect(compile(&in) > 0, "r7: compiled");
	loc = ov_find(OMCID_OV_LOCAL, 171, OMCID_OV_LOCAL_LO, 0);
	expect(loc && mib_me_find(&M, 171, OMCID_OV_LOCAL_LO) && mib_me_find(&M, 171, OMCID_OV_LOCAL_LO)->data[0] == 2,
	       "r7: a LOCAL ME 171 at P (association 2 -> PPTP 0x0101)");
	{
		struct omcid_ev_rowinfo ri;
		u8 dis[16];
		/* OMCID-FIX(local ext-vlan untagged default), W1010: no PVID set -> the untagged default row stays G.988 9.3.13's
		 * (no treatment: frames pass), where vi_core.c's template wrote a DISCARD over it */
		hexrow("f8 00 00 00 f8 00 00 00 00 0f 00 00 00 0f 00 00", row);
		omcid_place_row_discard_untagged(dis);
		expect(omcid_ev_row_find(OMCID_OV_LOCAL_LO, row, &ri) && !memcmp(ri.data, row, 16) && memcmp(ri.data, dis, 16),
		       "r7: its untagged row passes untagged frames (the default; no PVID set)");
		vi_row_tvlan(6, 8, 47, 8, row);
		expect(omcid_ev_row_find(OMCID_OV_LOCAL_LO, row, &ri) && !memcmp(ri.data, row, 16), "r7: the tvlan row on it");
	}
	expect(omcid_place_map()->mgmt_placed && mib_me_find(&M, 47, OMCID_OV_LOCAL_LO + 1u) &&
	       mib_me_find(&M, 47, OMCID_OV_LOCAL_LO + 1u)->data[3] == 4 && mib_me_find(&M, 84, OMCID_OV_LOCAL_LO + 1u) &&
	       mib_me_find(&M, 171, OMCID_OV_LOCAL_LO + 1u) && mib_me_find(&M, 171, OMCID_OV_LOCAL_LO + 1u)->data[0] == 3,
	       "r7: mgmt_vlan: the IP host's LOCAL port (TP 4), its ME 84 and its ME 171 (association 3)");
	{
		struct me *f = mib_me_find(&M, 84, OMCID_OV_LOCAL_LO + 1u);
		struct me *b = mib_me_find(&M, 79, OMCID_OV_LOCAL_LO + 1u);
		expect(f && get_be16(f->data) == 4015 && f->data[24] == 0x16 && f->data[25] == 1,
		       "r7: mgmt's ME 84: {4015}, forward operation 0x16, one entry (vi_core.c's writes)");
		expect(b && omcid_overlay_is_local(79, OMCID_OV_LOCAL_LO + 1u), "r7: mgmt's ME 79 is LOCAL with its port");
		vi_row_untag(4015, row);
		{
			struct omcid_ev_rowinfo ri;
			expect(omcid_ev_row_find(OMCID_OV_LOCAL_LO + 1u, row, &ri) && !memcmp(ri.data, row, 16),
			       "r7: mgmt's row untagged <-> 4015 (vi_core.c's)");
		}
	}
	/* mutant: no tvlan, no mgmt -> nothing created */
	fix(false);
	bridge(1);
	(void)port(0x2081, 1, 0x21, 1, 0x0101);
	memset(&in, 0, sizeof in);
	expect(compile(&in) == 0 && omcid_overlay_count() == 0 && !mib_me_find(&M, 171, OMCID_OV_LOCAL_LO),
	       "r7 mutant: no intent -> no LOCAL ME 171 (the OLT's provisioning stands)");
	/* mutant: an OLT IP-host port -> mgmt_vlan is not placed, said */
	(void)port(0x0400, 1, 0x30, 4, 0);
	(void)omcid_svc_intent_parse(NULL, NULL, "4015", &in);
	expect(compile(&in) >= 0 && !omcid_place_map()->mgmt_placed && omcid_place_map()->nconf >= 1,
	       "r7 mutant: the OLT's own IP host port -> mgmt_vlan not placed, a conflict said");
}
OMCID_UTEST(t_place_r7_local);

/* R6: P's row whose padding names an ANI mapper port: kept at P, translated per GEM, the port's filter admits the VID */
/* MEO's shape: two mapper ports of P's bridge whose filters both take the OLT's 724; P's row VID 10 -> 724 names port `pad`.
 * second = 724 in the second port's filter too (false: VID 12 — the anime4000 shape, where the filters steer it already) */
static void r6_line(u8 pad, bool second)
{
	u16 itp[8], f724 = 724, f12 = 12;
	u8 c[21], row[16];
	fix(false);
	{
		static const u8 alcl[4] = { 'A', 'L', 'C', 'L' };
		omcid_olt_vendor_set(alcl);
	}
	bridge(0x0101);
	expect(port(0x0101, 0x0101, 1, 1, 0x0101) == 0, "r6: the UNI port at P");
	mk_gem_pair(&C, &M, &K, 0x8001, 312, 6);
	mk_gem_pair(&C, &M, &K, 0x8005, 316, 7);
	memset(c, 0, sizeof c);
	for (u32 i = 0; i < 8; i++)
		itp[i] = 0x8001;
	d1pm_content(c, 0xffff, itp, 0, 0, 0);
	expect(olt(OMCI_ACT_CREATE, 130, 0x1102, c, 21) == 0, "r6: mapper 0x1102 -> GEM IW TP 0x8001");
	for (u32 i = 0; i < 8; i++)
		itp[i] = 0x8005;
	d1pm_content(c, 0xffff, itp, 0, 0, 0);
	expect(olt(OMCI_ACT_CREATE, 130, 0x1103, c, 21) == 0, "r6: mapper 0x1103 -> GEM IW TP 0x8005");
	expect(port(0x1102, 0x0101, 2, 3, 0x1102) == 0, "r6: bridge port 0x1102, port number 2, on mapper 0x1102");
	expect(port(0x1103, 0x0101, 3, 3, 0x1103) == 0, "r6: bridge port 0x1103, port number 3, on mapper 0x1103");
	expect(filter84(0x1102, &f724, 1, 0x10) == 0, "r6: its filter {724}");
	expect(filter84(0x1103, second ? &f724 : &f12, 1, 0x10) == 0, "r6: the other port's filter");
	expect(ev171(0x0101, 2, 0x0101) == 0, "r6: P's ME 171");
	hexrow("f8 00 00 00 80 05 50 00 40 2f 00 00 00 08 16 a2", row);   /* MEO's VID 10 -> 724 row, padding 2 */
	row[8] = (u8)(0x40 | ((pad >> 4) & 0x3f));
	row[9] = (u8)(((pad & 0xf) << 4) | 0x0f);
	expect(ev_row(0x0101, row) == 0, "r6: P's row VID 10 -> 724 with its padding");
}

static void t_place_r6(void)
{
	struct omcid_intent none;
	struct omcid_ev_rowinfo ri;
	u8 key[16], kept[16];
	struct me *f;
	memset(&none, 0, sizeof none);
	r6_line(2, true);
	expect(compile(&none) > 0, "r6: compiled");
	hexrow("f8 00 00 00 80 05 50 00 00 0f 00 00 00 0f 00 00", kept);
	memcpy(key, kept, 16);
	expect(omcid_ev_row_find(0x0101, key, &ri) && ri.ours && !memcmp(ri.data, kept, 16),
	       "r6: P's row keeps VID 10 (pure pass: the OLT's treatment copies the priority) — W966 casea's");
	expect(mib_me_find(&M, 171, 0xF010) && mib_me_find(&M, 171, 0xF010)->data[0] == 1 &&
	       get_be16(mib_me_find(&M, 171, 0xF010)->data + 24) == 0x1102 && omcid_overlay_is_local(171, 0xF010),
	       "r6: a LOCAL ME 171, association 1 on mapper 0x1102");
	{
		u8 dis[16];
		hexrow("f8 00 00 00 f8 00 00 00 c0 0f 00 00 00 0f 00 00", dis);
		expect(omcid_ev_row_find(0xF010, dis, &ri) && !memcmp(ri.data, dis, 16), "r6: ... its untagged default discards");
		hexrow("f8 00 00 00 80 05 50 00 40 2f 00 00 00 08 16 a2", dis);
		expect(omcid_ev_row_find(0xF010, dis, &ri) && !memcmp(ri.data, dis, 16), "r6: ... and translates 10 -> 724");
	}
	f = mib_me_find(&M, 84, 0x1102);
	expect(f && f->data[25] == 2 && get_be16(f->data) == 10 && get_be16(f->data + 2) == 724,
	       "r6: the port's filter is {10, 724} (the egress filter tests the TREATED VID: W966 Q1a)");
	{
		u8 v[24];
		expect(olt_get(84, 0x1102, 1, v, 24) == 0 && get_be16(v) == 724 && get_be16(v + 2) == 0,
		       "r6: the OLT reads its own filter {724}");
	}
	expect(!strcmp(omcid_place_map()->svc[0].delivered, "yes") || omcid_place_map()->nsvc >= 1, "r6: a service in the map");
	/* mutant: the OLT's filters steer 724 already (one port takes it) -> nothing placed, the OLT's provisioning stands */
	r6_line(2, false);
	/* (W1090: R9 gives the router's untagged frames the other port's VLAN 12 — the one VLAN no row sends the OLT) */
	expect(compile(&none) >= 0 && ov_rule_n(6) == 0, "r6 mutant: 724 reaches one port only -> no R6 entry");
	/* mutant: padding 0 (G.988's value) -> no R6 */
	r6_line(0, true);
	expect(compile(&none) == 0 && omcid_overlay_count() == 0, "r6 mutant: padding 0 -> nothing placed");
	/* mutant: padding naming no port -> unknown, not placed */
	r6_line(9, true);
	expect(compile(&none) == 0 && omcid_place_map()->nunk == 1, "r6 mutant: padding 9 names no port -> unknown[]");
}
OMCID_UTEST(t_place_r6);

/* W986: an R6 row that strips the tag (padding 2, VID 10, one tag removed, none added) is reported, not realised — and its
 * service's OLT side is UNTAGGED: the Service Map writes olt_vid "untagged" (omcid_svc.c vid_json), which STATUS_SCHEMA §39
 * types int | "untagged" | null. The producer's own document for status_check.py: service_map.untagged_olt.json. */
static void t_svc_untagged_olt(void)
{
	struct omcid_intent none;
	static char doc[49152];
	const char *d;
	u8 row[16];
	memset(&none, 0, sizeof none);
	r6_line(2, true);
	hexrow("f8 00 00 00 80 05 50 00 40 2f 00 00 00 0f 00 00", row);   /* VID 10 -> untagged, padding 2 */
	expect(ev_row(0x0101, row) == 0, "svc untagged olt: P's row VID 10 -> untagged, padding 2");
	(void)compile(&none);
	d = omcid_svc_doc(doc, sizeof doc) ? doc : "";
	expect(strstr(d, "\"us\":[{\"router_vid\":10,\"olt_vid\":\"untagged\"") != NULL &&
	       strstr(d, "\"ds\":[{\"olt_vid\":\"untagged\",\"router_vid\":10}") != NULL,
	       "svc untagged olt: the service's us / ds read router 10 <-> OLT untagged");
	expect(omcid_place_map()->nconf >= 1 && omcid_place_map()->conf[0].rule == 6,
	       "svc untagged olt: the row is reported (R6), not realised");
#if !defined(__mips__)
	{
		const char *dir = getenv("OMCID_STATUS_JSON");
		if (dir && *dir) {
			char path[512];
			FILE *f;
			snprintf(path, sizeof path, "%s/service_map", dir);
			(void)mkdir(path, 0755);
			snprintf(path, sizeof path, "%s/service_map/service_map.untagged_olt.json", dir);
			f = fopen(path, "wb");
			expect(f && fputs(d, f) >= 0, "svc untagged olt: document written for status_check.py");
			if (f)
				fclose(f);
		}
	}
#endif
}
OMCID_UTEST(t_svc_untagged_olt);

/* the OLT-visible stream (upload, Get, MIB data sync, AVC / notifications) is byte-equal with and without the overlay */
static u8 g_up[2][64][32];
static u32 g_nup[2];
static void snap(int k, bool with)
{
	struct omcid_intent in;
	(void)omcid_svc_intent_parse("2007", "6:47", "4015", &in);
	fix(true);
	bridge(1);
	(void)omci_map_explicit(&C, OMCI_MAP_PPTPETHUNI, 0x0101, 1);   /* (LAN 1: R2 / R4 re-point) */
	(void)mib_me_create(&M, 11, 0x0101, NULL);
	(void)port(0x5901, 1, 1, 1, 0x0101);
	(void)ev171(0x5901, 2, 0x0101);
	if (with)
		(void)compile(&in);
	(void)mib_copy_ex(&C, &M);
	g_nup[k] = 0;
	for (u32 i = 0; mib_copy_at(&M, i) && g_nup[k] < 64; i++)
		memcpy(g_up[k][g_nup[k]++], mib_copy_at(&M, i), 32);
}

static void t_place_olt_view(void)
{
	u8 a[2][4][24], ds[2], n1[2];
	memset(a, 0, sizeof a);
	for (int k = 0; k < 2; k++) {
		u32 tx0;
		snap(k, k == 1);
		tx0 = K.total;
		(void)olt_get(47, 0x5901, 3, a[k][0], 1);
		(void)olt_get(47, 0x5901, 4, a[k][1], 2);
		(void)olt_get(171, 0x5901, 1, a[k][2], 1);
		(void)olt_get(171, 0x5901, 7, a[k][3], 2);
		ds[k] = mib_data_sync_get(&M);
		n1[k] = (u8)omcid_overlay_count();
		(void)tx0;
	}
	expect(n1[0] == 0 && n1[1] > 5, "view: the overlay is empty without the compile and full with it");
	expect(g_nup[0] == g_nup[1] && !memcmp(g_up[0], g_up[1], sizeof g_up[0]), "view: the MIB upload is byte-equal");
	for (u32 i = 0; i < g_nup[0] && i < g_nup[1]; i++)
		if (memcmp(g_up[0][i], g_up[1][i], 32)) {
			const struct mib_copy_entry *x = (const void *)g_up[0][i], *y = (const void *)g_up[1][i];
			SAY("  view: upload entry %u differs: %u:%04x mask %04x n %u / %u:%04x mask %04x n %u\n", (unsigned)i,
			    x->class_id, x->instance, x->attr_mask, x->nvalues, y->class_id, y->instance, y->attr_mask, y->nvalues);
			break;
		}
	expect(!memcmp(a[0], a[1], sizeof a[0]), "view: every Get of an overridden attribute answers the same bytes");
	expect(ds[0] == ds[1], "view: the MIB data sync is equal");
	/* mutant: the upload without the OLT's view (an override leaks) differs */
	{
		struct me *bp = mib_me_find(&M, 47, 0x5901);
		u8 save = bp->data[3];
		bool leak = false;
		bp->data[3] = 11;   /* effective = the override; the copy reads the OLT's view through omcid_overlay_olt_image */
		(void)mib_copy_ex(&C, &M);
		for (u32 i = 0; mib_copy_at(&M, i); i++)
			if (mib_copy_at(&M, i)->class_id == 47 && mib_copy_at(&M, i)->instance == 0x5901)
				leak = mib_copy_at(&M, i)->values[3] != 1;
		bp->data[3] = save;
		expect(!leak, "view: the upload reads the shadow, not me->data");
	}
}
OMCID_UTEST(t_place_olt_view);

/* the 802.1p mapper written before its GEM IW TPs exist: the compile re-runs its update once they do */
static void t_place_mapper_forward(void)
{
	u16 itp[8];
	u8 c[21];
	struct omcid_intent none;
	u32 pm = 0;
	memset(&none, 0, sizeof none);
	for (int mutant = 0; mutant < 2; mutant++) {
		fix(false);
		bridge(1);
		for (u32 i = 0; i < 8; i++)
			itp[i] = 0x8001;
		memset(c, 0, sizeof c);
		d1pm_content(c, 0xffff, itp, 0, 0, 0);
		expect(olt(OMCI_ACT_CREATE, 130, 0x1102, c, 21) == 0, "mapper: created first, pointing at 0x8001");
		mk_gem_pair(&C, &M, &K, 0x8001, 312, 6);
		(void)omci_map_index_get(&C, OMCI_MAP_DOT1PMAPPER, 0x1102, &pm);
		expect(rowget(&K, OMCID_GPE_TBL_PMAPPER, pm, 0, 0, 0xffu) != 6, "mapper: its row has no GEM yet (as stock2)");
		if (!mutant)
			(void)compile(&none);
		if (!mutant)
			expect(rowget(&K, OMCID_GPE_TBL_PMAPPER, pm, 0, 0, 0xffu) == 6 ||
			       rowget(&K, OMCID_GPE_TBL_PMAPPER, pm, 0, 8, 0xffu) == 6 ||
			       rowget(&K, OMCID_GPE_TBL_PMAPPER, pm, 1, 0, 0xffu) == 6,
			       "mapper: the compile re-ran its update: gpix 6 in the row");
		else
			expect(rowget(&K, OMCID_GPE_TBL_PMAPPER, pm, 0, 0, 0xffu) != 6,
			       "mapper mutant: without the compile the row stays empty");
	}
}
OMCID_UTEST(t_place_mapper_forward);

/* the tick: a placement write, then 1 s of quiet, compiles; frames meanwhile push it back; intent_set compiles at once */
static void t_svc_tick(void)
{
	struct omcid_intent none;
	memset(&none, 0, sizeof none);
	fix(true);
	omcid_svc_tick(&C, 100);
	expect(!omcid_place_map()->compiled, "tick: nothing written by the OLT yet: no compile");
	bridge(1);   /* a write to class 45 */
	omcid_svc_tick(&C, 200);
	omcid_svc_tick(&C, 1100);
	expect(!omcid_place_map()->compiled, "tick: 0.9 s after the OLT's write: no compile yet");
	(void)olt_get(47, 1, 3, NULL, 1);   /* any OLT frame pushes it back */
	omcid_svc_tick(&C, 1150);
	omcid_svc_tick(&C, 2100);
	expect(!omcid_place_map()->compiled, "tick: a frame at 1.15 s restarts the second");
	omcid_svc_tick(&C, 2200);
	expect(omcid_place_map()->compiled && omcid_place_map()->compiled_ms == 2200, "tick: 1 s of quiet -> one compile");
	omcid_svc_tick(&C, 9000);
	expect(omcid_place_map()->compiled_ms == 2200, "tick: never on a timer");
	(void)olt_get(47, 1, 3, NULL, 1);
	omcid_svc_tick(&C, 9100);
	omcid_svc_tick(&C, 11000);
	expect(omcid_place_map()->compiled_ms == 2200, "tick: a read alone compiles nothing");
	expect(omcid_svc_intent_set(&C, &none) == 0 && omcid_place_map()->compiled_ms == 0,
	       "tick: intent_set compiles at once (no clock in the test: compiled_ms 0)");
	{
		static char doc[16384];
		expect(omcid_svc_doc(doc, sizeof doc) > 0 && strstr(doc, "\"tool\":\"service_map\"") &&
		       strstr(doc, "\"router_point\":{\"class\":329,\"inst\":3585,\"source\":"), "tick: the document names P");
	}
	{
		/* W1007: the header — updated_s (the compile's monotonic second) LAST, a number once compiled; pid from the daemon */
		static char doc[16384];
		u32 n;
		omcid_svc_set_pid(4321);
		n = omcid_svc_doc(doc, sizeof doc);
		expect(n > 0 && strstr(doc, "{\"tool\":\"service_map\",\"v\":1,\"pid\":4321,") && strstr(doc, ",\"updated_s\":") &&
		       !strstr(doc, "\"updated_s\":null") && doc[n - 2] == '}' && strstr(doc, "\"updated_s\":") > strstr(doc, "\"unknown\":"),
		       "header: pid as set, updated_s a number and the last member once compiled");
		omcid_svc_set_pid(0);
	}
}
OMCID_UTEST(t_svc_tick);

/* the local ids: the range no corpus MIB uses (port_scoping/tester_logs, every mib.json: W973 scan — the max OLT ids per class
 * are below 0xe200 or at 0xfffe / 0xffff); the roles' ids inside it */
static void t_place_local_ids(void)
{
	expect(OMCID_OV_LOCAL_LO == 0xF000u && OMCID_OV_LOCAL_HI == 0xF0FFu, "local ids: [0xF000, 0xF0FF]");
	expect(OMCID_OV_LOCAL_HI < 0xfffd && OMCID_OV_LOCAL_LO > 0xe10b, "local ids: clear of every id the corpus OLTs use");
}
OMCID_UTEST(t_place_local_ids);

/* R4 / TASKS #665: an ext-VLAN ME naming a VEIP the module lacks binds to its only VEIP — while none is bound by its own pointer */
static void t_place_veip_fallback(void)
{
	u8 v[2];
	fix(true);   /* the module's VEIP is 0x0e01 */
	bridge(0x0e01);
	(void)port(0x0e01, 0x0e01, 1, 11, 0x0e01);
	expect(ev171(0x0101, 10, 0x0101) == 0, "veip fallback: association 10 -> VEIP 0x0101 (absent) accepted");
	expect(rowget(&K, OMCID_GPE_TBL_LAN_PORT, 0, 3, 0, 0xffffffffu) != 0 ||
	       rowget(&K, OMCID_GPE_TBL_LAN_PORT, 0, 2, 0, 0xffffffffu) != 0, "veip fallback: the LAN port got its ext-VLAN");
	expect(olt_get(171, 0x0101, 7, v, 2) == 0 && get_be16(v) == 0x0101, "veip fallback: the OLT reads its own pointer");
	/* mutant: an exact binding first -> the second is refused (stock2's answer) */
	fix(true);
	bridge(0x0e01);
	(void)port(0x0e01, 0x0e01, 1, 11, 0x0e01);
	expect(ev171(0x0e01, 10, 0x0e01) == 0, "veip fallback mutant: the exact one first");
	/* (stock2's answer 3 — the default policy answers it done and STORES it: TASKS #689, omcid_accept.c; nothing driven) */
	expect(ev171(0x0101, 10, 0x0101) == OMCI_MR_OK && !mib_me_find(&M, 171, 0x0101) &&
	       omcid_accept_kind(171, 0x0101, NULL) == 1, "veip fallback mutant: then the one naming 0x0101 is not bound (stored only)");
	/* mutant: two VEIPs -> no guess */
	fix(true);
	(void)mib_me_create(&M, 329, 0x0e02, NULL);
	expect(ev171(0x0101, 10, 0x0101) == OMCI_MR_OK && !mib_me_find(&M, 171, 0x0101) &&
	       omcid_accept_kind(171, 0x0101, NULL) == 1, "veip fallback mutant: two VEIPs -> not bound (stored only)");
}
OMCID_UTEST(t_place_veip_fallback);

/* R5 (not built, W970 D5): its condition is said in the map's conflicts */
static bool r5_said(u16 other_vid)
{
	struct omcid_intent none;
	u16 v500 = 500;
	memset(&none, 0, sizeof none);
	fix(true);
	(void)mib_me_create(&M, 11, 0x0101, NULL);
	(void)omci_map_explicit(&C, OMCI_MAP_PPTPETHUNI, 0x0101, 0);
	bridge(0x0e01);
	bridge(0x0101);
	(void)port(0x0e01, 0x0e01, 1, 11, 0x0e01);
	mk_gem_pair(&C, &M, &K, 0x0107, 0x107, 3);
	(void)port(0xe102, 0x0e01, 2, 5, 0x0107);
	(void)filter84(0xe102, &v500, 1, 0x10);
	(void)port(0x0101, 0x0101, 1, 1, 0x0101);
	mk_gem_pair(&C, &M, &K, 0x0108, 0x108, 4);
	(void)port(0x1102, 0x0101, 2, 5, 0x0108);
	(void)filter84(0x1102, &other_vid, 1, 0x10);
	(void)compile(&none);
	for (u32 i = 0; i < omcid_place_map()->nconf; i++)
		if (omcid_place_map()->conf[i].rule == 5)
			return true;
	return false;
}

static void t_place_r5(void)
{
	expect(r5_said(400), "r5: the UNI-1 bridge carries VID 400 the VEIP bridge lacks -> said (not built)");
	expect(!r5_said(500), "r5 mutant: the other bridge's VIDs are all in P's -> nothing said");
}
OMCID_UTEST(t_place_r5);

/* R7 on a Huawei OLT that makes no ME 171 (Micallan 10-28: bridge 0, port 4 on PPTP 0x0101, tvlan 307:307,3987:3987,3988:3988):
 * the LOCAL ME 171 at P carries the three rows (his unit's own read-back, made by the assistant's rule file, held them) */
static void t_place_r7_hwtc(void)
{
	struct omcid_intent in;
	u8 row[16];
	struct omcid_ev_rowinfo ri;
	static const u8 hwtc[4] = { 'H', 'W', 'T', 'C' };
	fix(false);
	omcid_olt_vendor_set(hwtc);
	omcid_omcc_version_set(0x86);   /* his omcc_version 134 */
	bridge(0);
	expect(port(4, 0, 4, 1, 0x0101) == 0, "r7 hwtc: the port at P in bridge 0");
	(void)omcid_svc_intent_parse(NULL, "307:307,3987:3987,3988:3988", NULL, &in);
	expect(compile(&in) > 0, "r7 hwtc: compiled");
	for (u32 i = 0; i < omcid_place_map()->nconf; i++)
		SAY("  r7 hwtc conflict: %s\n", omcid_place_map()->conf[i].text);
	vi_row_tvlan(3988, 8, 3988, 8, row);
	expect(mib_me_find(&M, 171, OMCID_OV_LOCAL_LO) && omcid_ev_row_find(OMCID_OV_LOCAL_LO, row, &ri) &&
	       !memcmp(ri.data, row, 16), "r7 hwtc: the LOCAL ME 171 at P holds 3988:3988");
	/* ...but his OLT sets the PPTP's VLAN operation with ME 78 (association 10 -> PPTP 0x0101): its rows stand */
	fix(false);
	omcid_olt_vendor_set(hwtc);
	bridge(0);
	(void)port(4, 0, 4, 1, 0x0101);
	{
		u8 c[7] = { 0, 0, 0, 0, 10, 0x01, 0x01 };   /* US mode 0, TCI 0, DS mode 0, association 10, PPTP 0x0101 */
		expect(olt(OMCI_ACT_CREATE, 78, 0x0101, c, 7) == 0, "r7 me78: the OLT's ME 78 on the PPTP");
	}
	(void)compile(&in);
	/* TASKS #730 (2): its table takes the three pairs (one table: the OLT's operation + the owner's rows), no ME 171 beside it */
	{
		u32 nr = 0;
		int rc = -1;
		expect(!mib_me_find(&M, 171, OMCID_OV_LOCAL_LO) && omcid_overlay_count() == 0 && omcid_me78_merged(0x0101, &nr, &rc) &&
		       rc == 0 && nr == 3 && omcid_place_map()->tr_placed == 7u,
		       "r7 me78: no LOCAL ME 171 beside the OLT's ME 78; its own table holds the three pairs, in force");
	}
}
OMCID_UTEST(t_place_r7_hwtc);

/* ====================================================================== W979: what the OLT provisioned per GEM port */
/* attribute n of an ME's store (big-endian, the class's own layout) — a template-style record, as mk_gem_pair makes its QoS */
static void me_set(u16 cls, u16 inst, u8 n, u32 v)
{
	struct me *me = mib_me_find(&M, cls, inst);
	if (!me)
		me = mib_me_create(&M, cls, inst, NULL);
	for (u8 i = 0; me && me->cls && i < me->cls->nattr; i++)
		if (me->cls->attrs[i].number == n)
			for (u8 k = 0; k < me->cls->attrs[i].size; k++)
				me->data[me->cls->attrs[i].offset + k] = (u8)(v >> (8u * (me->cls->attrs[i].size - 1u - k)));
}

/* a mapper service whose p-bits 0-3 select GEM 312 (CTP 0x8001) and 4-7 GEM 313 (CTP 0x8002), both on T-CONT 1 (Alloc-ID
 * 1024); GEM 312 upstream through queue 0x8003 (priority 3, on the weighted scheduler 0xff00) with a 10 / 20 Mbit/s descriptor;
 * T-CONT 2 has an Alloc-ID (1025) and no service; T-CONT 3 has none */
static void qos_line(void)
{
	u16 itp[8];
	u8 c[21];
	fix(false);
	bridge(0x0101);
	(void)port(0x0101, 0x0101, 1, 1, 0x0101);
	mk_gem_pair(&C, &M, &K, 0x8001, 312, 6);
	mk_gem_pair(&C, &M, &K, 0x8002, 313, 7);
	for (u32 i = 0; i < 8; i++)
		itp[i] = i < 4 ? 0x8001 : 0x8002;
	memset(c, 0, sizeof c);
	d1pm_content(c, 0xffff, itp, 0, 0, 0);
	expect(olt(OMCI_ACT_CREATE, 130, 0x1102, c, 21) == 0, "svc qos: mapper 0x1102");
	expect(port(0x1102, 0x0101, 2, 3, 0x1102) == 0, "svc qos: bridge port 0x1102 on the mapper");
	mk_gem_pair(&C, &M, &K, 0x8004, 400, 8);
	expect(port(0x1104, 0x0101, 4, 5, 0x8004) == 0, "svc qos: bridge port 0x1104 on GEM IW TP 0x8004 (no mapper)");
	me_set(256, 0, 4, 0);   /* priority controlled: ME 268 attr 4 names a queue (the test base's ONU-G says 1) */
	me_set(262, 1, 1, 1024);
	me_set(262, 2, 1, 1025);
	me_set(262, 3, 1, 0x00ff);
	me_set(278, 0xff00, 3, 2);
	me_set(277, 0x8003, 6, 0x00010003);
	me_set(277, 0x8003, 8, 7);
	me_set(280, 5, 1, 1250000);
	me_set(280, 5, 2, 2500000);
	me_set(268, 0x8001, 4, 0x8003);
	me_set(268, 0x8001, 5, 5);
}

static const char *qos_doc(void)
{
	static char doc[49152];
	struct omcid_intent none;
	memset(&none, 0, sizeof none);
	memset(doc, 0, sizeof doc);
	(void)compile(&none);
	return omcid_svc_doc(doc, sizeof doc) ? doc : "";
}

static void t_svc_qos(void)
{
	const char *d;
	qos_line();
	d = qos_doc();
	if (getenv("SVC_QOS_SHOW"))
		SAY("%s\n", d);
	expect(strstr(d, "\"gems\":[312,313],\"gem_ports\":[{\"id\":312,\"ctp\":32769,\"direction\":\"both\","
			 "\"tcont\":{\"inst\":1,\"alloc_id\":1024},\"pbits\":[0,1,2,3],"
			 "\"queue\":{\"inst\":32771,\"priority\":3,\"weight\":7,\"policy\":\"weighted\"},"
			 "\"rate_up\":{\"cir\":1250000,\"pir\":2500000},\"rate_down\":null}") != NULL,
	       "svc qos: GEM 312 — its T-CONT, p-bits, queue and upstream rates");
	expect(strstr(d, "{\"id\":313,\"ctp\":32770,\"direction\":\"both\",\"tcont\":{\"inst\":1,\"alloc_id\":1024},"
			 "\"pbits\":[4,5,6,7],\"queue\":null,\"rate_up\":null,\"rate_down\":null}") != NULL,
	       "svc qos: GEM 313 — no queue / descriptor named: null");
	expect(strstr(d, "\"gems\":[400],\"gem_ports\":[{\"id\":400,\"ctp\":32772,\"direction\":\"both\","
			 "\"tcont\":{\"inst\":1,\"alloc_id\":1024},\"pbits\":[],\"queue\":null,") != NULL,
	       "svc qos: a service on a GEM IW TP: its GEM port, p-bits [] (no mapper)");
	expect(strstr(d, "\"tconts\":[{\"inst\":2,\"alloc_id\":1025,\"gems\":[]}]") != NULL,
	       "svc qos: tconts[] = the Alloc-ID'd T-CONT no service uses (not T-CONT 1, not the unassigned 3)");
#if !defined(__mips__)
	{
		/* the producer's own document for status_check.py (make test-status-json, STATUS_SCHEMA §39): this line with a local
		 * intent too, so `local` carries every member */
		const char *dir = getenv("OMCID_STATUS_JSON");
		if (dir && *dir) {
			static char doc[49152];
			struct omcid_intent in;
			char path[512];
			FILE *f;
			(void)omcid_svc_intent_parse("2007", "6@3:47,30:u", "4015", &in);
			(void)compile(&in);
			d = omcid_svc_doc(doc, sizeof doc) ? doc : "";
			expect(strstr(d, "\"untag\":{") && strstr(d, "\"tvlan\":[{") && strstr(d, "\"gem_ports\":[{"),
			       "svc qos: the status-json document carries the intent and the GEM ports");
			snprintf(path, sizeof path, "%s/service_map", dir);
			(void)mkdir(path, 0755);
			snprintf(path, sizeof path, "%s/service_map/service_map.json", dir);
			f = fopen(path, "wb");
			expect(f && fputs(d, f) >= 0, "svc qos: document written for status_check.py");
			if (f)
				fclose(f);
			snprintf(path, sizeof path, "%s/service_map/service_map.canaries", dir);
			if ((f = fopen(path, "wb")) != NULL) {
				fputs("CANARY-SERVICE-MAP-W979\n", f);   /* nothing secret is in the map: a value that must never appear */
				fclose(f);
			}
		}
	}
#endif
	/* mutant: traffic management option 1 (rate controlled) -> ME 268 attr 4 names a T-CONT, not a queue */
	qos_line();
	me_set(256, 0, 4, 1);
	expect(strstr(qos_doc(), "\"pbits\":[0,1,2,3],\"queue\":null,\"rate_up\":{") != NULL,
	       "svc qos mutant: rate-controlled -> GEM 312 has no queue");
	/* mutant: T-CONT 1 loses its Alloc-ID -> alloc_id null, and it is not listed apart (it has no Alloc-ID) */
	qos_line();
	me_set(262, 1, 1, 0xffff);
	d = qos_doc();
	expect(strstr(d, "\"tcont\":{\"inst\":1,\"alloc_id\":null}") && strstr(d, "\"tconts\":[{\"inst\":2,"),
	       "svc qos mutant: no Alloc-ID on T-CONT 1 -> alloc_id null");
	/* mutant: a GEM port on T-CONT 2 outside every service; p-bit 7 names no GEM IW TP */
	qos_line();
	me_set(268, 0x8009, 1, 401);
	me_set(268, 0x8009, 2, 2);
	me_set(130, 0x1102, 9, 0x7777);   /* p-bit 7: a GEM IW TP the MIB lacks */
	d = qos_doc();
	expect(strstr(d, "\"tconts\":[{\"inst\":2,\"alloc_id\":1025,\"gems\":[401]}]") != NULL,
	       "svc qos mutant: a GEM port outside every service is listed on its T-CONT");
	expect(strstr(d, "\"pbits\":[4,5,6]") != NULL, "svc qos mutant: p-bit 7 names nothing -> GEM 313 has p-bits 4-6");
	/* mutant: before the compile the document lists no T-CONT */
	fix(false);
	{
		static char doc[4096];
		expect(omcid_svc_doc(doc, sizeof doc) && strstr(doc, "\"tconts\":[]"), "svc qos: before the compile, tconts []");
	}
}
OMCID_UTEST(t_svc_qos);

/* ====================================================================== W995: the Service Map's measured gaps (W991) */
static const char *svc_doc_now(void)
{
	static char doc[49152];
	memset(doc, 0, sizeof doc);
	return omcid_svc_doc(doc, sizeof doc) ? doc : "";
}

static const struct omcid_pl_svc *svc_by(u16 me47)
{
	for (u32 i = 0; i < omcid_place_map()->nsvc; i++)
		if (!omcid_place_map()->svc[i].unbridged && omcid_place_map()->svc[i].me47 == me47)
			return &omcid_place_map()->svc[i];
	return NULL;
}

static void svc_doc_write(const char *name, const char *d)
{
#if !defined(__mips__)
	const char *dir = getenv("OMCID_STATUS_JSON");
	if (dir && *dir) {
		char path[512];
		FILE *f;
		snprintf(path, sizeof path, "%s/service_map", dir);
		(void)mkdir(path, 0755);
		snprintf(path, sizeof path, "%s/service_map/%s", dir, name);
		f = fopen(path, "wb");
		expect(f && fputs(d, f) >= 0, "svc: document written for status_check.py");
		if (f)
			fclose(f);
	}
#else
	(void)name; (void)d;
#endif
}

/* a PPTP router point in bridge 0x0101 (its port 0x0101, port number 1) and a mapper port 0x1102 (port number 2) on GEM 312
 * whose filter lists `vids` (n 0 = no ME 84); P's ME 171 0x0101 with `row` (NULL = none) */
static void w995_line(const u16 *vids, u8 n, const u8 *row)
{
	u16 itp[8];
	u8 c[21];
	fix(false);
	bridge(0x0101);
	expect(port(0x0101, 0x0101, 1, 1, 0x0101) == 0, "w995: the UNI port at P");
	mk_gem_pair(&C, &M, &K, 0x8001, 312, 6);
	for (u32 i = 0; i < 8; i++)
		itp[i] = 0x8001;
	memset(c, 0, sizeof c);
	d1pm_content(c, 0xffff, itp, 0, 0, 0);
	expect(olt(OMCI_ACT_CREATE, 130, 0x1102, c, 21) == 0, "w995: mapper 0x1102");
	expect(port(0x1102, 0x0101, 2, 3, 0x1102) == 0, "w995: bridge port 0x1102 on the mapper");
	if (n)
		expect(filter84(0x1102, vids, n, 0x10) == 0, "w995: its filter");
	if (row) {
		expect(ev171(0x0101, 2, 0x0101) == 0, "w995: P's ME 171");
		expect(ev_row(0x0101, row) == 0, "w995: P's row");
	}
}

/* G4: R6 runs its single-port test BEFORE its row-shape test. sudo CIG's row: untagged frames of ethertype 4 get VID 100
 * (priority from DSCP), padding 2 = the only unicast port, whose filter carries 100 -> delivered as the OLT made it, no
 * conflict. Mutant: a second unicast port takes 100 too -> the shape test runs and reports it (not a single-tag translation) */
static void t_place_r6_single_port_first(void)
{
	struct omcid_intent none;
	u16 v100 = 100;
	u8 row[16];
	memset(&none, 0, sizeof none);
	hexrow("f8 00 00 00 f0 32 50 04 00 2f 00 00 00 0a 03 22", row);   /* sudo_cig, its 10-24 recording #7480 burst */
	w995_line(&v100, 1, row);
	(void)compile(&none);
	expect(omcid_place_map()->nconf == 0 && omcid_overlay_count() == 0,
	       "g4: an untagged-by-ethertype row naming the only port that carries its VID -> no conflict, nothing placed");
	expect(svc_by(0x1102) && !strcmp(svc_by(0x1102)->delivered, "yes") && svc_by(0x1102)->nus == 2 &&
	       svc_by(0x1102)->us[0].router_vid == OMCID_PL_VID_UNTAGGED && svc_by(0x1102)->us[0].olt_vid == 100 &&
	       svc_by(0x1102)->us[1].router_vid == 100 && svc_by(0x1102)->us[1].olt_vid == 100 && svc_by(0x1102)->nds == 1,
	       "g4: ... its service carries untagged <-> 100 (and, W998 G7, tagged 100 upstream through P's default rule)");
	/* mutant: a second mapper port that takes 100 */
	w995_line(&v100, 1, row);
	{
		u16 itp[8];
		u8 c[21];
		mk_gem_pair(&C, &M, &K, 0x8005, 316, 7);
		for (u32 i = 0; i < 8; i++)
			itp[i] = 0x8005;
		memset(c, 0, sizeof c);
		d1pm_content(c, 0xffff, itp, 0, 0, 0);
		(void)olt(OMCI_ACT_CREATE, 130, 0x1103, c, 21);
		(void)port(0x1103, 0x0101, 3, 3, 0x1103);
		(void)filter84(0x1103, &v100, 1, 0x10);
	}
	(void)compile(&none);
	expect(omcid_place_map()->nconf == 1 && omcid_place_map()->conf[0].rule == 6 && omcid_overlay_count() == 0,
	       "g4 mutant: 100 reaches two ports -> the shape test reports the row (R6, not realised)");
}
OMCID_UTEST(t_place_r6_single_port_first);

/* G3: a bridge whose only UNI-side port is on a PPTP the module lacks (anime4000's UNI-1 bridge on a VEIP layout): its service
 * is `no` with absent_uni; mutant: the module has that PPTP -> the plain "no port at the router point" */
static void absent_line(bool have_pptp)
{
	u16 v400 = 400;
	fix(true);
	if (have_pptp)
		(void)mib_me_create(&M, 11, 0x0101, NULL);
	bridge(0x0e01);
	bridge(0x0101);
	(void)port(0x0e01, 0x0e01, 1, 11, 0x0e01);
	mk_gem_pair(&C, &M, &K, 0x0107, 0x107, 3);
	(void)port(0xe102, 0x0e01, 2, 5, 0x0107);
	(void)port(0x0101, 0x0101, 1, 1, 0x0101);
	mk_gem_pair(&C, &M, &K, 0x0108, 0x108, 4);
	(void)port(0x1102, 0x0101, 2, 5, 0x0108);
	(void)filter84(0x1102, &v400, 1, 0x10);
}

static void t_svc_absent_uni(void)
{
	struct omcid_intent none;
	const struct omcid_pl_svc *s;
	memset(&none, 0, sizeof none);
	absent_line(false);
	(void)compile(&none);
	s = svc_by(0x1102);
	expect(s && s->absent_uni && !strcmp(s->delivered, "no") && strstr(s->why, "UNI 0x0101, which this module does not have"),
	       "g3: the service of UNI 0x0101 (no such PPTP) -> no, absent_uni, said");
	expect(svc_by(0xe102) && !svc_by(0xe102)->absent_uni, "g3: the router point's own service is not absent_uni");
	expect(strstr(svc_doc_now(), "\"absent_uni\":true") != NULL, "g3: the document carries absent_uni");
	absent_line(true);
	(void)compile(&none);
	s = svc_by(0x1102);
	expect(s && !s->absent_uni && !strcmp(s->delivered, "no") && strstr(s->why, "holds no port at the router point"),
	       "g3 mutant: the module has PPTP 0x0101 -> not absent_uni, the plain why");
}
OMCID_UTEST(t_svc_absent_uni);

/* how many services of the document carry a `traffic` object */
static u32 traffic_objects(const char *d)
{
	u32 n = 0;
	for (const char *p = d; (p = strstr(p, "\"traffic\":{")) != NULL; p++)
		n++;
	return n;
}

/* W1180 (TASKS #754): a service placed nowhere (absent_uni, not delivered) — `traffic` counts the frames on its GEM ports since
 * the first read of the generation, read by the tick every 10 s. anime4000's r679 shape first (GEMs 263 / 284: 0 frames both ways
 * over 51 min, gpegtcg) -> not_seen 0 / 0, whatever the index counted before; mutants: one frame down -> seen (latched), one frame
 * up -> seen, totals that went down -> a new baseline (seen stays), a refused read -> read_failed, every read refused -> unknown,
 * the module having the PPTP (not absent_uni) -> null and no read; the delivered service beside it -> null */
static void t_svc_un_traffic(void)
{
	const char *d;
	u32 t = 1000;
	absent_line(false);
	g_gem_rx_f = 17734140ull;   /* the totals before the first read (the index's earlier life: not this map's) */
	g_gem_tx_f = 29487182ull;
	g_gemt_reads = 0;
	g_tot_refused = false;
	omcid_svc_tick(&C, t);
	omcid_svc_tick(&C, t += 1100);
	expect(omcid_place_map()->compiled && svc_by(0x1102) && svc_by(0x1102)->absent_uni && svc_by(0xe102) &&
	       !strcmp(svc_by(0xe102)->delivered, "yes"), "un traffic: compiled, 0x1102 placed nowhere, 0xe102 delivered");
	d = svc_doc_now();
	expect(g_gemt_reads == 0 && strstr(d, "\"traffic\":{\"state\":\"unknown\",\"reason\":\"not_read\",\"forwarded\":null,"
					  "\"arrived\":null,\"sent\":null,\"since_s\":null"),
	       "un traffic: before the first read -> unknown, not_read");
	omcid_svc_tick(&C, t += 100);
	d = svc_doc_now();
	expect(g_gemt_reads == 1 && strstr(d, "\"traffic\":{\"state\":\"not_seen\",\"reason\":null,\"forwarded\":null,\"arrived\":0,"
					  "\"sent\":0,\"since_s\":") && traffic_objects(d) == 1,
	       "un traffic: the first read (at once after the compile) is the baseline -> not_seen 0 / 0; the delivered one null");
	omcid_svc_tick(&C, t += 5000);
	expect(g_gemt_reads == 1, "un traffic: no read before 10 s");
	omcid_svc_tick(&C, t += 5000);
	d = svc_doc_now();
	expect(g_gemt_reads == 2 && strstr(d, "\"state\":\"not_seen\",\"reason\":null,\"forwarded\":null,\"arrived\":0,\"sent\":0"),
	       "un traffic (anime4000 r679): nothing on its GEM port both ways -> not_seen");
	svc_doc_write("service_map.absent_not_seen.json", d);
	/* mutant: one frame arrives from the OLT on its GEM port -> seen */
	g_gem_rx_f += 1;
	omcid_svc_tick(&C, t += 10000);
	d = svc_doc_now();
	expect(strstr(d, "\"state\":\"seen\",\"reason\":null,\"forwarded\":null,\"arrived\":1,\"sent\":0") != NULL,
	       "un traffic mutant: one frame down -> seen");
	svc_doc_write("service_map.absent_seen.json", d);
	/* the totals went DOWN (the GEM port made again inside the generation): a new baseline, seen stays */
	g_gem_rx_f = 5;
	g_gem_tx_f = 5;
	omcid_svc_tick(&C, t += 10000);
	expect(strstr(svc_doc_now(), "\"state\":\"seen\",\"reason\":null,\"forwarded\":null,\"arrived\":0,\"sent\":0") != NULL,
	       "un traffic: totals that went down are a new baseline; seen is latched");
	/* the read refused: seen stays, the reason says the counts are old */
	g_tot_refused = true;
	omcid_svc_tick(&C, t += 10000);
	expect(strstr(svc_doc_now(), "\"state\":\"seen\",\"reason\":\"read_failed\",\"forwarded\":null,\"arrived\":0") != NULL,
	       "un traffic mutant: a refused read after seen -> seen, read_failed, the last counts");
	/* every read refused -> unknown, read_failed (never "not seen") */
	absent_line(false);
	t = 1000;
	omcid_svc_tick(&C, t);
	omcid_svc_tick(&C, t += 1100);
	omcid_svc_tick(&C, t += 100);
	expect(strstr(svc_doc_now(), "\"traffic\":{\"state\":\"unknown\",\"reason\":\"read_failed\",\"forwarded\":null,"
				    "\"arrived\":null") != NULL,
	       "un traffic mutant: every read refused -> unknown, read_failed");
	/* one frame SENT on its GEM port -> seen */
	g_tot_refused = false;
	g_gem_rx_f = g_gem_tx_f = 0;
	absent_line(false);
	t = 1000;
	omcid_svc_tick(&C, t);
	omcid_svc_tick(&C, t += 1100);
	omcid_svc_tick(&C, t += 100);
	g_gem_tx_f += 1;
	omcid_svc_tick(&C, t += 10000);
	expect(strstr(svc_doc_now(), "\"state\":\"seen\",\"reason\":null,\"forwarded\":null,\"arrived\":0,\"sent\":1") != NULL,
	       "un traffic mutant: one frame up -> seen");
	/* the module has PPTP 0x0101: the service is not absent_uni -> null, no read */
	absent_line(true);
	g_gemt_reads = 0;
	t = 1000;
	omcid_svc_tick(&C, t);
	omcid_svc_tick(&C, t += 1100);
	omcid_svc_tick(&C, t += 100);
	omcid_svc_tick(&C, t += 10000);
	d = svc_doc_now();
	expect(g_gemt_reads == 0 && traffic_objects(d) == 0, "un traffic: a service on a UNI the module has -> null, no read");
	g_gem_rx_f = g_gem_tx_f = 0;
}
OMCID_UTEST(t_svc_un_traffic);

/* G2: a downstream broadcast GEM port (GEM IW TP interworking option 6): no upstream; downstream the row VIDs its filter
 * admits. Mutant: its filter admits none of them -> no */
static void bcast_line(const u16 *bvid, u8 bn, bool no_row)
{
	u16 v100 = 100;
	u8 row[16];
	struct omcid_vid_map tv;
	memset(&tv, 0, sizeof tv);
	tv.from_vid = 100;
	tv.from_pcp = -1;
	tv.to_vid = 100;
	tv.to_pcp = -1;
	(void)omcid_place_row_tvlan(&tv, row);   /* VID 100 <-> 100, the priority copied */
	w995_line(&v100, 1, no_row ? NULL : row);
	if (no_row)   /* sudo's scrubbed reports: P's ME 171 with its default rows only (W998: no ME 171 at all is G6's case) */
		expect(ev171(0x0101, 2, 0x0101) == 0, "g2: P's ME 171, no OLT row");
	/* W998: P's single-tagged default discards (as most OLTs set it): what reaches the port is P's rows only (G7 is
	 * t_svc_default's) */
	hexrow("f8 00 00 00 e8 00 00 00 c0 0f 00 00 00 0f 00 00", row);
	expect(ev_row(0x0101, row) == 0, "g2: P's single-tagged default discards");
	mk_gem_pair(&C, &M, &K, 0x8009, 4094, 9);
	me_set(266, 0x8009, 2, 6);               /* interworking option 6: downstream broadcast */
	expect(port(0x110b, 0x0101, 11, 5, 0x8009) == 0, "g2: bridge port 0x110b on the broadcast GEM IW TP");
	if (bn)
		(void)filter84(0x110b, bvid, bn, 0x10);
}

static void t_svc_broadcast(void)
{
	struct omcid_intent none;
	const struct omcid_pl_svc *s;
	u16 v200 = 200;
	memset(&none, 0, sizeof none);
	bcast_line(NULL, 0, false);
	(void)compile(&none);
	s = svc_by(0x110b);
	if (getenv("W995_SHOW"))
		SAY("%s\n", svc_doc_now());
	expect(s && !strcmp(s->role, "broadcast") && s->nus == 0 && s->nds == 1 && s->ds[0].olt_vid == 100 &&
	       s->ds[0].router_vid == 100 && !strcmp(s->delivered, "yes"),
	       "g2: the broadcast port: us [], ds 100 -> 100, yes (judged downstream only)");
	expect(svc_by(0x1102) && svc_by(0x1102)->nus == 1 && !strcmp(svc_by(0x1102)->delivered, "yes") &&
	       strstr(svc_doc_now(), "\"absent_uni\":false,\"igmp\":null"),
	       "g2: the unicast service is unchanged (its igmp null)");
	bcast_line(&v200, 1, false);
	(void)compile(&none);
	s = svc_by(0x110b);
	expect(s && s->nus == 0 && s->nds == 0 && !strcmp(s->delivered, "no") && strstr(s->why, "admits none"),
	       "g2 mutant: its filter {200} admits none of P's VLANs -> no");
	/* (the management VLAN is 100 here, so R8 does not pass it either and P keeps no row) */
	bcast_line(NULL, 0, true);
	{
		struct omcid_intent mg;
		(void)omcid_svc_intent_parse(NULL, NULL, "100", &mg);
		(void)compile(&mg);
	}
	s = svc_by(0x110b);
	expect(s && s->nds == 0 && !strcmp(s->delivered, "unknown") && ov_rule_n(8) == 0 && ov_rule_n(9) == 0,
	       "g2 mutant: P has no VLAN row (sudo's scrubbed reports) -> unknown, never no");
	/* ... and without it R8 passes 100 as it is (W1131: no row is invented for the router's untagged frames): the broadcast
	 * port is judged by R8's row */
	bcast_line(NULL, 0, true);
	(void)compile(&none);
	s = svc_by(0x110b);
	expect(s && omcid_place_map()->ut.source == OMCID_PL_UT_OLT && ov_rule_n(9) == 0 && ov_rule_n(8) >= 1 && s->nds >= 1 &&
	       !strcmp(s->delivered, "yes"), "g2 (R8): no row at P -> 100 passes as it is, the broadcast port yes; no untagged row");
}
OMCID_UTEST(t_svc_broadcast);

/* G1: multicast. ME 309 `prof` (IGMPv2, upstream control us, downstream control ds / TCI), its dynamic ACL one row on `acl_vid`
 * (< 0 = none), ME 310 on the router's bridge port 0x0101 (unless no_sub) naming `sub_prof`; the multicast GEM IW TP 0x0001 on
 * GEM 4095, on bridge port 0x01ff (port number 31) unless unbridged; the multicast port's filter `mvid` (0 = none) */
static void mc_add(u8 us, u8 ds, u16 ds_tci, int acl_vid, bool no_sub, u16 sub_prof, bool unbridged, u16 mvid);
static void r6_line(u8 pad, bool second);
static void mc_line(u8 us, u8 ds, u16 ds_tci, int acl_vid, bool no_sub, u16 sub_prof, bool unbridged, u16 mvid)
{
	fix(false);
	bridge(0x0101);
	expect(port(0x0101, 0x0101, 1, 1, 0x0101) == 0, "mc: the UNI port at P");
	mc_add(us, ds, ds_tci, acl_vid, no_sub, sub_prof, unbridged, mvid);
}

/* ... the multicast half of it, on a line already made (bridge 0x0101, P's port 0x0101) */
static void mc_add(u8 us, u8 ds, u16 ds_tci, int acl_vid, bool no_sub, u16 sub_prof, bool unbridged, u16 mvid)
{
	u8 c[32];
	mk_gem_pair(&C, &M, &K, 0x8010, 4095, 10);
	memset(c, 0, sizeof c);
	set_be16(c, 0x8010);                  /* 281: GEM port network CTP 0x8010, interworking option 0 */
	expect(olt(OMCI_ACT_CREATE, 281, 0x0001, c, 11) == 0, "mc: the multicast GEM IW TP 0x0001");
	if (!unbridged)
		expect(port(0x01ff, 0x0101, 31, 6, 0x0001) == 0, "mc: bridge port 0x01ff on it (TP type 6)");
	if (mvid)
		(void)filter84(0x01ff, &mvid, 1, 0x10);
	(void)omci_api_ani_exception_meter_create(&C);
	memset(c, 0, sizeof c);               /* 309 Create: attrs 1-6, 10-13, 16 in number order (26 B) */
	c[0] = 2;
	set_be16(c + 3, 0x0064);
	c[5] = us;
	c[10] = 2;
	c[23] = ds;
	set_be16(c + 24, ds_tci);
	expect(olt(OMCI_ACT_CREATE, 309, 0x0001, c, 26) == 0, "mc: ME 309 0x0001");
	if (acl_vid >= 0) {
		u8 r[26];
		memset(r, 0, sizeof r);
		set_be16(r, 0x8000 >> 6);           /* attr 7 (dynamic ACL) */
		r[2] = 0x40; r[3] = 1;              /* write, key 1 */
		set_be16(r + 4, 4095);
		set_be16(r + 6, (u16)acl_vid);
		set_be32(r + 12, 0xe0000001u);
		set_be32(r + 16, 0xefffffffu);
		expect(olt(OMCI_ACT_SET, 309, 0x0001, r, 26) == 0, "mc: one dynamic ACL row");
	}
	if (!no_sub) {
		memset(c, 0, sizeof c);           /* 310 Create: attrs 1-5 (10 B) */
		set_be16(c + 1, sub_prof);
		expect(olt(OMCI_ACT_CREATE, 310, 0x0101, c, 10) == 0, "mc: ME 310 on the router's bridge port");
	}
}

static const struct omcid_pl_svc *svc_mc(void)
{
	for (u32 i = 0; i < omcid_place_map()->nsvc; i++)
		if (omcid_place_map()->svc[i].mc)
			return &omcid_place_map()->svc[i];
	return NULL;
}

static void t_svc_multicast(void)
{
	struct omcid_intent none;
	const struct omcid_pl_svc *s;
	const char *d;
	memset(&none, 0, sizeof none);
	/* the household / CIG shape: downstream control 1 (strip), one ACL row on VID 99 */
	mc_line(0, 1, 0, 99, false, 1, false, 0);
	(void)compile(&none);
	s = svc_mc();
	expect(s && !strcmp(s->delivered, "yes") && s->igmp.has_sub && s->igmp.sub == 0x0101 && s->igmp.has_prof &&
	       s->igmp.prof_cls == 309 && s->igmp.prof_inst == 1 && s->igmp.version == 2 && s->igmp.groups == 1,
	       "g1: a subscriber on the router's port with its profile -> yes, igmp described");
	expect(s && s->nds == 1 && s->ds[0].olt_vid == 99 && s->ds[0].router_vid == OMCID_PL_VID_UNTAGGED && s->nus == 1 &&
	       s->us[0].router_vid == OMCID_PL_VID_ANY && s->us[0].olt_vid == OMCID_PL_VID_ANY,
	       "g1: downstream OLT 99 -> untagged (control 1); joins as sent (control 0)");
	d = svc_doc_now();
	if (getenv("W995_SHOW"))
		SAY("%s\n", d);
	expect(strstr(d, "\"igmp\":{\"subscriber\":257,\"profile\":{\"class\":309,\"inst\":1},\"version\":2,\"us_ctrl\":0,"
			 "\"ds_ctrl\":1,\"groups\":1}") && strstr(d, "\"ds\":[{\"olt_vid\":99,\"router_vid\":\"untagged\"}]") &&
	       strstr(d, "\"us\":[{\"router_vid\":\"any\",\"olt_vid\":\"any\",\"pcp\":null}]"),
	       "g1: the document: igmp{}, ds, us");
	svc_doc_write("service_map.multicast.json", d);
	/* the MEO shape: control 3 (replace TCI: PCP 5 VID 12), ACL VID 0 (untagged flow), the multicast port's filter {724} */
	mc_line(0, 3, 0xa00c, 0, false, 1, false, 724);
	(void)compile(&none);
	s = svc_mc();
	expect(s && !strcmp(s->delivered, "yes") && s->nds == 2 && s->ds[0].olt_vid == OMCID_PL_VID_UNTAGGED &&
	       s->ds[0].router_vid == 12 && s->ds[1].olt_vid == 724 && s->ds[1].router_vid == 12,
	       "g1 meo: downstream untagged and 724 -> router VID 12 (control 3)");
	/* the joins tagged: upstream control 1 adds the TCI 0x0064 (VID 100, PCP 0) */
	mc_line(1, 0, 0, -1, false, 1, false, 0);
	(void)compile(&none);
	s = svc_mc();
	expect(s && s->nus == 1 && s->us[0].olt_vid == 100 && s->us[0].pcp == 0 && s->nds == 1 &&
	       s->ds[0].olt_vid == OMCID_PL_VID_ANY && s->ds[0].router_vid == OMCID_PL_VID_ANY,
	       "g1: upstream control 1 -> joins to VID 100; no ACL row, no filter -> downstream any -> any");
	/* G1b: control 6 is realised as control 3 — the map says what omcid does */
	mc_line(0, 6, 0x0020, 99, false, 1, false, 0);
	(void)compile(&none);
	s = svc_mc();
	expect(s && s->ds[0].router_vid == 32 && strstr(s->why, "control 6, realised as control 3"),
	       "g1b: downstream control 6 -> VID 32 as control 3, and said");
	/* no subscriber: the OLT set up no IGMP for this module (the ZTE / Daniil / CTC shape). TASKS #693: ONE rule with the
	 * multicast core — no ME 310 = the router's joins are not restricted (omcid_mcc.c rec_process; the core's own test:
	 * omcid_test_mcast.c "IGMPv2 join (no ME 310): processed and re-injected unchanged") -> delivered, said; downstream the
	 * frames leave as the OLT sends them (no profile sets a control) */
	mc_line(0, 1, 0, 99, true, 1, false, 0);
	(void)compile(&none);
	s = svc_mc();
	expect(s && !strcmp(s->delivered, "yes") && !s->igmp.has_sub && strstr(s->why, "no multicast subscriber (ME 310)") &&
	       strstr(s->why, "does not restrict") && s->nds >= 1 && s->ds[0].router_vid == s->ds[0].olt_vid &&
	       !strcmp(s->purpose, "tv") && !strcmp(s->decision, "passed"),
	       "g1 (TASKS #693): no ME 310 on the router's port -> yes as the multicast core: joins not restricted, said");
	expect(strstr(svc_doc_now(), "\"igmp\":{\"subscriber\":null,\"profile\":null,\"version\":null,\"us_ctrl\":null,"
				     "\"ds_ctrl\":null,\"groups\":0}") != NULL, "g1 mutant: igmp members null");
	/* a subscriber naming a profile that does not exist */
	mc_line(0, 1, 0, 99, false, 7, false, 0);
	(void)compile(&none);
	s = svc_mc();
	expect(s && !strcmp(s->delivered, "no") && s->igmp.has_sub && !s->igmp.has_prof &&
	       strstr(s->why, "names no multicast operations profile"), "g1 mutant: its profile 7 does not exist -> no");
	/* W1060 (sudo r674, ALCL ISAM 6.2, OMCC 0xA0): the OLT Gets attribute 6, nulls attribute 2 and names the profile in a
	 * service package row (G.988 9.3.28) — the row Set must be accepted at 0xA0 and the row's profile is the subscriber's
	 * (OMCID-FIX(me310 a6 at any omcc)); r674 refused it with 9 and the service read "names no multicast operations profile" */
	mc_line(0, 1, 0, 99, false, 1, false, 0);
	{
		u8 r[22];
		memset(r, 0, sizeof r);
		set_be16(r, 0x4000);              /* attr 2 := null */
		expect(olt(OMCI_ACT_SET, 310, 0x0101, r, 4) == 0, "g1 alcl: attribute 2 set to null");
		/* his three rows as his agent captured the frames (seq 560 / 562 / 564, TCIs 0x3f13-0x3f15 = the trace's): keys 0-2,
		 * VID UNI 100 / 0 (priority-tagged) / 4096 (untagged), max groups 0, max bandwidth 0, the profile */
		static const u16 vid[3] = { 100, 0, 4096 };
		for (u8 k = 0; k < 3; k++) {
			memset(r, 0, sizeof r);
			set_be16(r, 0x0400);      /* attr 6: one service package row */
			r[2] = 0x40; r[3] = k;    /* write, key k */
			set_be16(r + 4, vid[k]);  /* VID UNI */
			set_be16(r + 12, 0x0001); /* the profile (ME 309 0x0001) */
			expect(olt(OMCI_ACT_SET, 310, 0x0101, r, 22) == 0, "g1 alcl: a service package row at OMCC 0xA0 -> 0 (r674: 9)");
		}
		expect(omci_mcast_msc(0x0101) && omci_mcast_msc(0x0101)->n == 3, "g1 alcl: his three rows kept");
	}
	(void)compile(&none);
	s = svc_mc();
	expect(s && !strcmp(s->delivered, "yes") && s->igmp.has_prof && s->igmp.prof_cls == 309 && s->igmp.prof_inst == 1,
	       "g1 alcl: attribute 2 null, the row names profile 1 -> yes");
	/* a ZTE ME 65282 of the profile's id: the downstream tags are its */
	mc_line(0, 1, 0, 99, false, 1, false, 0);
	(void)mib_me_create(&M, 65282, 0x0001, NULL);
	(void)compile(&none);
	s = svc_mc();
	expect(s && s->igmp.zte && s->igmp.ds_ctrl == 0 && s->ds[0].router_vid == OMCID_PL_VID_NULL && strstr(s->why, "65282"),
	       "g1: a ZTE ME 65282 of the profile's id sets the downstream tags (router VID not established)");
	/* the ALCL shape: the multicast GEM IW TP on no bridge port -> its own service mc:0x0001, unknown */
	mc_line(0, 1, 0, 99, false, 1, true, 0);
	(void)compile(&none);
	s = svc_mc();
	d = svc_doc_now();
	expect(s && s->unbridged && s->tp_inst == 1 && !strcmp(s->delivered, "unknown") && s->ngem == 1 && s->gem[0].id == 4095 &&
	       strstr(d, "{\"id\":\"mc:0x0001\",\"bridge\":null,\"ani\":{\"me47\":null,\"port_num\":null,\"class\":281,\"inst\":1}"),
	       "g1: a multicast GEM port on no bridge -> service mc:0x0001, unknown");
	svc_doc_write("service_map.mc_unbridged.json", d);
}
OMCID_UTEST(t_svc_multicast);

/* TASKS #727 (W1136): a multicast service's `traffic` — the frames its bridge port passed toward the router since the first read,
 * read by the tick every 10 s. sudo's r677 shape first: frames ARRIVE (28.8 M) and the port discards all but one -> not_seen
 * whatever the structural `delivered` says; mutants: 1000 passed -> seen (latched), the read refused -> unknown, a unicast
 * service -> null, the next MIB generation starts over */
static void t_svc_mc_traffic(void)
{
	const char *d;
	u32 t = 1000;
	mc_line(0, 1, 0, 99, false, 1, false, 0);
	g_bp_good = 28798642ull;   /* the totals before the first read (the port's earlier life: not this map's) */
	g_bp_disc = 28798000ull;
	g_bp_reads = 0;
	g_bp_refused = false;
	omcid_svc_tick(&C, t);
	omcid_svc_tick(&C, t += 1100);
	expect(omcid_place_map()->compiled && svc_mc() && !strcmp(svc_mc()->delivered, "yes"), "mc traffic: compiled, delivered yes");
	expect(g_bp_reads == 0 && strstr(svc_doc_now(), "\"traffic\":{\"state\":\"unknown\",\"reason\":\"not_read\",\"forwarded\":null"),
	       "mc traffic: before the first read -> unknown, not_read");
	omcid_svc_tick(&C, t += 100);
	expect(g_bp_reads == 1 && strstr(svc_doc_now(), "\"traffic\":{\"state\":\"not_seen\",\"reason\":null,\"forwarded\":0,\"arrived\":0"),
	       "mc traffic: the first read is the baseline -> not_seen, 0 / 0");
	omcid_svc_tick(&C, t += 5000);
	expect(g_bp_reads == 1, "mc traffic: no read before 10 s");
	/* sudo: 3398 more arrive, 3397 are discarded */
	g_bp_good += 3398;
	g_bp_disc += 3397;
	omcid_svc_tick(&C, t += 5000);
	d = svc_doc_now();
	expect(g_bp_reads == 2 && strstr(d, "\"traffic\":{\"state\":\"not_seen\",\"reason\":null,\"forwarded\":1,\"arrived\":3398"),
	       "mc traffic (sudo r677): frames arrive, the port discards them -> not_seen, forwarded 1 of 3398");
	svc_doc_write("service_map.mc_not_seen.json", d);
	/* a channel plays: 1000 frames pass */
	g_bp_good += 1000;
	omcid_svc_tick(&C, t += 10000);
	d = svc_doc_now();
	expect(strstr(d, "\"traffic\":{\"state\":\"seen\",\"reason\":null,\"forwarded\":1001,\"arrived\":4398") != NULL,
	       "mc traffic: 1000 frames passed toward the router -> seen");
	svc_doc_write("service_map.mc_seen.json", d);
	/* the channel stops, every later frame discarded: seen stays (it reached the router in this generation) */
	g_bp_good += 50;
	g_bp_disc += 50;
	omcid_svc_tick(&C, t += 10000);
	expect(strstr(svc_doc_now(), "\"state\":\"seen\",\"reason\":null,\"forwarded\":1001,\"arrived\":4448") != NULL,
	       "mc traffic: seen is latched for the generation");
	/* the totals went DOWN (the port made again inside the generation): a new baseline, seen stays */
	g_bp_good = 10;
	g_bp_disc = 0;
	omcid_svc_tick(&C, t += 10000);
	expect(strstr(svc_doc_now(), "\"state\":\"seen\",\"reason\":null,\"forwarded\":0,\"arrived\":0") != NULL,
	       "mc traffic: totals that went down are a new baseline; seen stays");
	/* the read refused: seen stays, the reason says the counts are old */
	g_bp_refused = true;
	omcid_svc_tick(&C, t += 10000);
	expect(strstr(svc_doc_now(), "\"state\":\"seen\",\"reason\":\"read_failed\",\"forwarded\":0,\"arrived\":0") != NULL,
	       "mc traffic mutant: a refused read after seen -> seen, read_failed, the last counts");
	/* a unicast service carries null */
	expect(strstr(svc_doc_now(), "\"role\":\"unicast\"") == NULL || strstr(svc_doc_now(), "\"traffic\":null") != NULL,
	       "mc traffic: a unicast service -> null");
	/* never read successfully -> unknown, read_failed */
	mc_line(0, 1, 0, 99, false, 1, false, 0);
	g_bp_refused = true;
	t = 1000;
	omcid_svc_tick(&C, t);
	omcid_svc_tick(&C, t += 1100);
	omcid_svc_tick(&C, t += 100);
	expect(strstr(svc_doc_now(), "\"traffic\":{\"state\":\"unknown\",\"reason\":\"read_failed\",\"forwarded\":null") != NULL,
	       "mc traffic mutant: every read refused -> unknown, read_failed");
	/* below the threshold: 999 passed -> not_seen */
	g_bp_refused = false;
	omcid_svc_tick(&C, t += 10000);
	g_bp_good += 999;
	omcid_svc_tick(&C, t += 10000);
	expect(strstr(svc_doc_now(), "\"state\":\"not_seen\",\"reason\":null,\"forwarded\":999") != NULL,
	       "mc traffic mutant: 999 frames (under 1000) -> not_seen");
	/* an `mc:` service (no bridge port): unknown, no_bridge_port, never read */
	mc_line(0, 1, 0, 99, true, 1, true, 0);
	g_bp_reads = 0;
	t = 1000;
	omcid_svc_tick(&C, t);
	omcid_svc_tick(&C, t += 1100);
	omcid_svc_tick(&C, t += 100);
	expect(g_bp_reads == 0 && strstr(svc_doc_now(), "\"traffic\":{\"state\":\"unknown\",\"reason\":\"no_bridge_port\"") != NULL,
	       "mc traffic: an mc: service -> unknown, no_bridge_port, no read");
	g_bp_refused = false;
	g_bp_good = g_bp_disc = 0;
}
OMCID_UTEST(t_svc_mc_traffic);

/* ================================================================== W1150: the TV / multicast overview (omcid_tv.h) */
static const char *tv_doc_now(void)
{
	static char doc[OMCID_TV_DOC_CAP];
	memset(doc, 0, sizeof doc);
	return omcid_tv_doc(doc, sizeof doc) ? doc : "";
}

/* the producer's own document for `make test-status-json` (status_check.py tool `tv`) */
static void tv_doc_write(const char *name, const char *d)
{
#if !defined(__mips__)
	const char *dir = getenv("OMCID_STATUS_JSON");
	if (dir && *dir) {
		char path[512];
		FILE *f;
		snprintf(path, sizeof path, "%s/tv", dir);
		(void)mkdir(path, 0755);
		snprintf(path, sizeof path, "%s/tv/%s", dir, name);
		f = fopen(path, "wb");
		if (f) {
			fputs(d, f);
			fclose(f);
		}
		/* the tool's main document (status_check --all): the richest — the router's channels — with its canaries (nothing in
		 * the document is secret: a value that must never appear) */
		if (!strcmp(name, "tv.watching.json")) {
			snprintf(path, sizeof path, "%s/tv/tv.json", dir);
			if ((f = fopen(path, "wb")) != NULL) {
				fputs(d, f);
				fclose(f);
			}
			snprintf(path, sizeof path, "%s/tv/tv.canaries", dir);
			if ((f = fopen(path, "wb")) != NULL) {
				fputs("CANARY-TV-W1150\n", f);
				fclose(f);
			}
		}
	}
#else
	(void)name; (void)d;
#endif
	if (getenv("TV_SHOW"))
		SAY("%s: %s\n", name, d);
}

static u64 g_tv_now;
static u64 tv_now(void *user) { (void)user; return g_tv_now; }

/* the TV document's own start, over a fixture's compiled map: the multicast core up on a fake clock, the counters zero */
static void tv_start(void)
{
	struct omci_mcc_io io = { NULL, NULL, tv_now };
	g_tv_now = 500000;   /* (500 s: a join's since_s reads 500) */
	(void)omci_mcc_init(&C, &io);
	omci_mcc_stats_reset();
	omcid_tv_doc_at(NULL);
	omcid_tv_init(&C);
	g_gem_rx_f = g_gem_rx_b = g_lan_mc = 0;
	g_gemt_reads = g_lant_reads = 0;
	g_tot_refused = false;
}

/* a line with no multicast at all: present false, said plainly, nothing listed — and NO driver read, ever (a quiet line costs
 * nothing). Mutant: a multicast service -> present true */
static void t_tv_none(void)
{
	struct omcid_intent none;
	const char *d;
	u32 t = 1000;
	memset(&none, 0, sizeof none);
	qos_line();
	(void)compile(&none);
	tv_start();
	d = tv_doc_now();
	expect(strstr(d, "\"tool\":\"tv\",\"v\":1,\"pid\":null,") && strstr(d, "\"services\":[],\"services_total\":0"),
	       "tv none: the document's header, no service");
	expect(omcid_place_map()->compiled && strstr(d, "\"present\":false,\"why\":\"the OLT set up no multicast service on this line\""),
	       "tv none: present false, said in plain words");
	expect(strstr(d, "\"watching\":{\"source\":\"router\",\"groups\":[],\"total\":0,\"channels\":0}") != NULL, "tv none: no channel");
	for (u32 i = 0; i < 20; i++)
		omcid_tv_tick(&C, t += 30000);
	expect(g_gemt_reads == 0 && g_lant_reads == 0, "tv none: 10 minutes of ticks read no driver counter");
	tv_doc_write("tv.none.json", tv_doc_now());
	/* before the first compile: present null */
	mib_init(&M);
	omcid_place_reset();
	omcid_place_forget();
	expect(strstr(tv_doc_now(), "\"mib_gen\":null,\"present\":null,\"why\":\"the OLT's set-up has not been read yet\"") != NULL,
	       "tv none: before the first compile -> present null, said");
}
OMCID_UTEST(t_tv_none);

/* the household / CIG shape (mc_line): ME 309 IGMPv2 snooping, downstream control 1, one dynamic ACL row on VID 99 over
 * 224.0.0.1-239.255.255.255 on GEM 4095, ME 310 on the router's port. The OLT's set-up as the document words it */
static void t_tv_setup(void)
{
	struct omcid_intent none;
	const char *d;
	memset(&none, 0, sizeof none);
	mc_line(0, 1, 0, 99, false, 1, false, 0);
	(void)compile(&none);
	tv_start();
	d = tv_doc_now();
	expect(strstr(d, "\"present\":true,\"why\":\"the OLT set up 1 multicast service\"") != NULL, "tv setup: present, said");
	expect(strstr(d, "{\"service\":\"bp:0x01ff\",\"source\":\"olt\",\"gems\":[4095],\"profile\":{") != NULL &&
	       strstr(d, "\"delivered\"") == NULL && strstr(d, "\"ds\":[") == NULL,
	       "tv setup: the service by its Service Map id, from the OLT, GEM 4095 — the map's delivery / VLAN pairs not repeated");
	expect(strstr(d, "\"profile\":{\"class\":309,\"inst\":1,\"version\":2,\"protocol\":\"IGMPv2\",\"function\":\"snooping\","
			 "\"immediate_leave\":false,") != NULL, "tv setup: the profile — IGMPv2 snooping");
	expect(strstr(d, "\"unauth_join\":\"drop\",\"up\":{\"ctrl\":0,\"action\":\"as_sent\",\"tci\":100,\"vid\":null,\"pcp\":null,"
			 "\"rate_pps\":null},\"down\":{\"ctrl\":1,\"action\":\"strip_tag\",\"realised\":null,\"tci\":0,"
			 "\"vid\":null,\"pcp\":null}}") != NULL, "tv setup: joins as sent, the TV's tag stripped toward the router");
	expect(strstr(d, "\"acl\":[{\"list\":\"dynamic\",\"gem\":4095,\"vid\":99,\"source\":null,\"first\":\"224.0.0.1\","
			 "\"last\":\"239.255.255.255\",\"imputed_bw\":0}],\"acl_total\":1") != NULL,
	       "tv setup: the ACL row — GEM, VID, any source, the range");
	expect(strstr(d, "\"subscriber\":{\"inst\":257,\"max_groups\":null,\"max_bw\":null,\"enforce\":false,") != NULL,
	       "tv setup: the subscriber, no limits");
	expect(strstr(d, "\"traffic\":{\"source\":\"measured\",\"gem_rx_packets\":null") != NULL &&
	       strstr(d, "\"arrived\"") == NULL, "tv setup: traffic measured, not read yet; the map's evidence not repeated");
	tv_doc_write("tv.setup.json", d);
	/* the MEO shape: downstream control 3 (replace the tag: VID 12 PCP 5), the multicast port's filter {724} */
	mc_line(0, 3, 0xa00c, 0, false, 1, false, 724);
	(void)compile(&none);
	d = tv_doc_now();
	expect(strstr(d, "\"down\":{\"ctrl\":3,\"action\":\"replace_tag\",\"realised\":null,\"tci\":40972,\"vid\":12,\"pcp\":5}") != NULL,
	       "tv setup meo: replace the tag -> VID 12 PCP 5");
	/* G1b: control 6 is realised as replace_tag — said */
	mc_line(0, 6, 0x0020, 99, false, 1, false, 0);
	(void)compile(&none);
	expect(strstr(tv_doc_now(), "\"action\":\"replace_tag_uni_vid\",\"realised\":\"replace_tag\"") != NULL,
	       "tv setup: downstream control 6 -> what omcid realises said beside it");
	/* the joins tagged: upstream control 1 adds TCI 0x0064 */
	mc_line(1, 0, 0, -1, false, 1, false, 0);
	(void)compile(&none);
	d = tv_doc_now();
	expect(strstr(d, "\"up\":{\"ctrl\":1,\"action\":\"add_tag\",\"tci\":100,\"vid\":100,\"pcp\":0,") &&
	       strstr(d, "\"acl\":[],\"acl_total\":0"), "tv setup: upstream add_tag VID 100; no ACL row -> []");
	/* no subscriber (the ZTE / CTC shape): profile null, subscriber null, still present */
	mc_line(0, 1, 0, 99, true, 1, false, 0);
	(void)compile(&none);
	d = tv_doc_now();
	expect(strstr(d, "\"present\":true") && strstr(d, "\"profile\":null,\"acl\":[],\"acl_total\":0") &&
	       strstr(d, "\"subscriber\":null,\"monitor\":null"), "tv setup: no ME 310 -> no profile, no subscriber, present");
	/* an `mc:` service (no bridge port): listed by its ME 281 id */
	mc_line(0, 1, 0, 99, false, 1, true, 0);
	(void)compile(&none);
	expect(strstr(tv_doc_now(), "{\"service\":\"mc:0x0001\",\"source\":\"olt\",\"gems\":[4095]") != NULL,
	       "tv setup: an mc: service by its ME 281 id");
}
OMCID_UTEST(t_tv_setup);

#define TV_IP4(a, b, c, d) ((u32)(a) << 24 | (u32)(b) << 16 | (u32)(c) << 8 | (u32)(d))

/* TASKS #740 (W1160): the owner's TV delivery, gpon.onu.mc_vlan — R7's TV arm (omcid_place.c place_tv / tv_realise, msc_update's
 * omcid_place_mc_tags). Expected controls re-derived from G.988 9.3.27's control table (attrs 5 / 16), never from the code under
 * test: downstream to untagged = 1 (strip), to VID T = 4 (replace the VID); upstream back to the OLT's join tag J = 0 / 1 add /
 * 2 replace the TCI / 3 replace the VID / 4 ours (strip). Each case has a mutant (another line, or the choice unset) */
static void tv_in(struct omcid_intent *in, const char *mc)
{
	(void)omcid_svc_intent_parse(NULL, NULL, NULL, in);
	(void)omcid_svc_intent_parse_mc(mc, in);
}

/* byte k of 8-B word pair w2 of a stored ext-VLAN entry (the native-word model of omcid_api_mcast.c evb_set) */
static u8 ev_byte(const u8 *e, u32 off, u32 k)
{
	u32 w;
	memcpy(&w, e + off + (k >> 2) * 4u, 4);
	return (u8)(w >> ((3u - (k & 3u)) * 8u));
}

static bool tv_ctl(u8 us, u16 utci, u8 ds, u16 dtci)
{
	const struct omci_msc_inst *mi = omci_mcast_msc(0x0101);
	const struct omcid_pl_map *m = omcid_place_map();
	return mi && mi->tags && mi->owner && mi->rc == 0 && mi->us_ctrl == us && mi->us_tci == utci && mi->ds_ctrl == ds &&
	       mi->ds_tci == dtci && m->tv_placed && m->tv_us_ctrl == us && m->tv_ds_ctrl == ds;
}

static void t_svc_tv(void)
{
	struct omcid_intent none, in;
	const struct omcid_pl_svc *s;
	const struct omci_msc_inst *mi;
	const char *d;
	u32 idx;
	memset(&none, 0, sizeof none);
	/* the household's shape (r605's recording): downstream control 1 (strip), joins as sent, no ACL VID — the router gets the
	 * TV untagged and joins untagged. Untagged = what the OLT already does: in force, the profile's controls realised as ours */
	mc_line(0, 1, 0, -1, false, 1, false, 0);
	tv_in(&in, "u");
	(void)compile(&in);
	expect(tv_ctl(OMCID_MC_US_STRIP, 0, 1, 0) && omcid_place_map()->tv_join == OMCID_PL_VID_UNTAGGED &&
	       !strcmp(omcid_place_map()->tv_st.reason, OMCID_PL_R_IN_FORCE),
	       "tv household: untagged -> both multicast sets on: strip up (a no-op on an untagged join) / strip down, in force");
	/* ... VLAN 100: downstream replace the VID (4, VID 100, priority 0 — the OLT names none), upstream the tag taken off
	 * (ours, 4: the OLT expects them untagged) — the US set holds the strip template (priority 15 = no tag) */
	tv_in(&in, "100");
	(void)compile(&in);
	expect(tv_ctl(OMCID_MC_US_STRIP, 0, 4, 100), "tv household: VLAN 100 -> downstream 4 (VID 100), upstream strip");
	expect(omci_api_ext_vlan_idx_get(&C, 0x01350000u | 0x0101u, 0, &idx) == 0 && idx < OMCID_EXT_VLAN_ENTRIES &&
	       (ev_byte(g_ev[idx], 16u + 512u, 3) & 0x0fu) == 0x0fu, "tv household: the upstream set's treatment adds no tag (strip)");
	expect(omci_api_ext_vlan_idx_get(&C, 0x01350000u | 0x0101u, 1, &idx) == 0 && idx < OMCID_EXT_VLAN_ENTRIES &&
	       ev_byte(g_ev[idx], 16u + 512u + 8u, 2) == (100u >> 4) && (ev_byte(g_ev[idx], 16u + 512u + 8u, 3) >> 4) == (100u & 15u),
	       "tv household: the downstream set's tagged-frame treatment carries VID 100");
	s = svc_mc();
	expect(s && s->nds == 1 && s->ds[0].router_vid == 100 && s->nus == 1 && s->us[0].router_vid == 100 &&
	       s->us[0].olt_vid == OMCID_PL_VID_UNTAGGED && !strcmp(s->decision, "owner_override") && !strcmp(s->d_by, "owner") &&
	       !strcmp(s->d_choice, "vlan"), "tv household: the map — TV on 100, joins 100 -> untagged, the owner's choice");
	{
		const u8 *pd = mib_me_find(&M, 309, 1)->data;
		expect(pd[MOP_D_US_CTRL] == 0 && pd[MOP_D_DS_TCI] == 1, "tv household: the profile keeps the OLT's controls (its view)");
	}
	d = svc_doc_now();
	expect(strstr(d, "\"tv\":{\"router_vid\":100,\"placed\":true,\"join_vid\":\"untagged\",\"why\":\"in force: the router gets "
			 "the TV on VLAN 100; its channel requests leave the module untagged, as the OLT expects them\","
			 "\"reason\":\"in_force\",\"carried\":null}") != NULL, "tv household: local.tv in the document");
	svc_doc_write("service_map.tv_choice.json", d);
	tv_start();
	d = tv_doc_now();
	expect(strstr(d, "\"choice\":{\"source\":\"owner\",\"router_vid\":100,\"in_force\":true,\"reason\":\"in_force\",") != NULL &&
	       strstr(d, "\"up\":{\"ctrl\":4,\"action\":\"strip_tag\",\"tci\":0,\"vid\":null,\"pcp\":null},\"down\":{\"ctrl\":4,"
			 "\"action\":\"replace_vid\",\"tci\":100,\"vid\":100,\"pcp\":0}}") != NULL &&
	       strstr(d, "\"realised\":\"replace_vid\"") != NULL, "tv household: tv.json says the choice and what it realises");
	tv_doc_write("tv.choice.json", d);
	/* the choice taken away: the profile's own controls come back, the documents lose the member */
	(void)compile(&none);
	mi = omci_mcast_msc(0x0101);
	expect(mi && mi->tags && !mi->owner && mi->us_ctrl == 0 && mi->ds_ctrl == 1 && !omcid_place_map()->tv_placed &&
	       strstr(svc_doc_now(), "\"tv\":") == NULL && strstr(tv_doc_now(), "\"choice\":null,") != NULL,
	       "tv household mutant: unset -> the OLT's controls 0 / 1 back, no local.tv, no choice");
	/* a tagged TV: ACL VID 724, the OLT passes both ways (0 / 0) — R = J = 724 */
	mc_line(0, 0, 0, 724, false, 1, false, 0);
	tv_in(&in, "u");
	(void)compile(&in);
	expect(tv_ctl(1, 724, 1, 0), "tv 724: untagged -> downstream strip, upstream add 724 (priority 0)");
	tv_in(&in, "50");
	(void)compile(&in);
	expect(tv_ctl(3, 724, 4, 50), "tv 724: VLAN 50 -> downstream VID 50, upstream the VID back to 724 (the router's priority)");
	tv_in(&in, "724");
	(void)compile(&in);
	expect(tv_ctl(3, 724, 4, 724), "tv 724: VLAN 724 = as the operator sends it -> the VID kept both ways, the sets on");
	/* the MEO shape: downstream 3 (VID 12 PCP 5) over untagged + 724, upstream 2 (TCI PCP 5 VID 100) — J = 100 @5 */
	mc_line(2, 3, 0xa00c, 0, false, 1, false, 724);
	{
		u8 c[6];
		set_be16(c, 0x1800);          /* attrs 4 + 5: the upstream TCI 0xa064, control 2 */
		set_be16(c + 2, 0xa064);
		c[4] = 2;
		expect(olt(OMCI_ACT_SET, 309, 0x0001, c, 5) == 0, "tv meo: upstream control 2, TCI 0xa064");
	}
	tv_in(&in, "u");
	(void)compile(&in);
	expect(tv_ctl(1, 0xa064, 1, 0), "tv meo: untagged -> strip down; add 100 @5 up");
	tv_in(&in, "12");
	(void)compile(&in);
	expect(tv_ctl(2, 0xa064, 4, 0xa00c), "tv meo: VLAN 12 -> VID 12 (the OLT's priority 5) down; the OLT's TCI up");
	/* the plain path (MEO's own shape at its upstream side, W1160 corpus walk): no IGMP tag control (0 / 0), the TV on 724, and
	 * P's ME 171 row router 12 -> operator 724 — the OLT's design has the router get 12 (the inverse) and join on 12, which P's
	 * row sends as 724: J = 724, not 12 */
	mc_line(0, 0, 0, 724, false, 1, false, 0);
	{
		u8 row[16];
		expect(ev171(0x0101, 2, 0x0101) == 0, "tv plain: P's ME 171");
		vi_row_tvlan(12, 8, 724, 8, row);
		expect(ev_row(0x0101, row) == 0, "tv plain: P's row 12 -> 724");
		hexrow("f8 00 00 00 e8 00 00 00 c0 0f 00 00 00 0f 00 00", row);   /* (MEO's: the single-tagged default discards) */
		expect(ev_row(0x0101, row) == 0, "tv plain: P's single-tagged default discards");
	}
	tv_in(&in, "u");
	(void)compile(&in);
	expect(tv_ctl(1, 724, 1, 0) && omcid_place_map()->tv_join == 724, "tv plain: untagged -> the joins leave on 724, as P's row sent 12");
	tv_in(&in, "50");
	(void)compile(&in);
	expect(tv_ctl(3, 724, 4, 50), "tv plain: VLAN 50 -> the VID back to 724 up, 50 down");
	/* ... and R6's shape (MEO's line as realised, r6_line): P's row 10 -> 724 whose padding names mapper port 2, a second
	 * unicast port, so R6 keeps 10 at P and the mapper's own per-GEM rule sends 724; the TV reaches the router on 10 (control
	 * 3) — a join tagged 10 leaves P's plain set as 10 (the rows R6 left), not 724 */
	r6_line(2, true);
	mc_add(0, 3, 0xa00a, 724, false, 1, false, 0);
	tv_in(&in, "u");
	(void)compile(&in);
	expect(ov_rule_n(6) >= 1 && tv_ctl(1, 10, 1, 0) && omcid_place_map()->tv_join == 10,
	       "tv r6: R6 keeps 10 at P -> the joins leave P on 10 (the mapper sends 724), not 724");
	/* REFUSED, each with its code; nothing realised (the profile's controls stand) */
	mc_line(1, 0, 0, 724, false, 1, false, 0);   /* the OLT adds a tag over the router's 724: two tags */
	tv_in(&in, "u");
	(void)compile(&in);
	mi = omci_mcast_msc(0x0101);
	expect(!omcid_place_map()->tv_placed && !strcmp(omcid_place_map()->tv_st.reason, OMCID_PL_R_TWO_TAGS) && mi && !mi->owner,
	       "tv refused: joins with two tags -> two_tags, not in force");
	mc_line(0, 0, 0, -1, false, 1, false, 0);    /* passes both ways, no VLAN named: J unknown */
	(void)compile(&in);
	expect(!omcid_place_map()->tv_placed && !strcmp(omcid_place_map()->tv_st.reason, OMCID_PL_R_JOIN_VLAN_UNKNOWN),
	       "tv refused: no VLAN named and joins as sent -> join_vlan_unknown");
	mc_line(0, 1, 0, 99, true, 1, false, 0);     /* no ME 310 (Wacke's / Daniil's shape) */
	(void)compile(&in);
	d = svc_doc_now();
	expect(!omcid_place_map()->tv_placed && !strcmp(omcid_place_map()->tv_st.reason, OMCID_PL_R_NO_MC_PROFILE) &&
	       strstr(d, "\"tv\":{\"router_vid\":\"untagged\",\"placed\":false,\"join_vid\":null,") != NULL,
	       "tv refused: no multicast subscriber -> no_mc_profile, said in the document");
	mc_line(0, 1, 0, 99, false, 7, false, 0);    /* the subscriber's profile does not exist */
	(void)compile(&in);
	expect(!strcmp(omcid_place_map()->tv_st.reason, OMCID_PL_R_NO_MC_PROFILE), "tv refused: no profile -> no_mc_profile");
	mc_line(0, 1, 0, 99, false, 1, true, 0);     /* the multicast port on no bridge (anime4000's ALCL shape) */
	(void)compile(&in);
	expect(!strcmp(omcid_place_map()->tv_st.reason, OMCID_PL_R_NO_TV), "tv refused: no TV at the router's port -> no_tv");
	mc_line(0, 1, 0, 99, false, 1, false, 0);
	(void)mib_me_create(&M, 65282, 0x0001, NULL);
	(void)compile(&in);
	expect(!strcmp(omcid_place_map()->tv_st.reason, OMCID_PL_R_ZTE_TAGS), "tv refused: a ZTE ME 65282 -> zte_tags");
}
OMCID_UTEST(t_svc_tv);

/* TASKS #740 follow-up (W1160): the DRY evaluation (tv.json `choosable`) — with NO choice set it must say what a choice WOULD
 * meet: ok exactly where a choice is then in force, else the very reason the choice is refused with; `now` = what the router gets
 * as the OLT set it. Every shape of t_svc_tv's, plus no bridge yet. Mutants: the checks run only with a choice; ok inverted */
static void tv_dry_line(int k)
{
	switch (k) {
	case 0: mc_line(0, 1, 0, -1, false, 1, false, 0); break;      /* household: in force, now untagged */
	case 1: mc_line(0, 0, 0, 724, false, 1, false, 0); break;     /* a tagged TV: in force, now 724 */
	case 2: mc_line(0, 3, 0xa00c, 0, false, 1, false, 724); break;/* MEO's: in force, now 12 */
	case 3: mc_line(1, 0, 0, 724, false, 1, false, 0); break;     /* two_tags */
	case 4: mc_line(0, 0, 0, -1, false, 1, false, 0); break;      /* join_vlan_unknown */
	case 5: mc_line(0, 1, 0, 99, true, 1, false, 0); break;       /* no_mc_profile (no ME 310) */
	case 6: mc_line(0, 1, 0, 99, false, 7, false, 0); break;      /* no_mc_profile (no profile) */
	case 7: mc_line(0, 1, 0, 99, false, 1, true, 0); break;       /* no_tv */
	case 8: mc_line(0, 1, 0, 99, false, 1, false, 0); (void)mib_me_create(&M, 65282, 0x0001, NULL); break;   /* zte_tags */
	default: fix(false); break;                                   /* no_bridge */
	}
}

static void t_svc_tv_dry(void)
{
	static const char *const want[10] = { NULL, NULL, NULL, OMCID_PL_R_TWO_TAGS, OMCID_PL_R_JOIN_VLAN_UNKNOWN,
					      OMCID_PL_R_NO_MC_PROFILE, OMCID_PL_R_NO_MC_PROFILE, OMCID_PL_R_NO_TV, OMCID_PL_R_ZTE_TAGS,
					      OMCID_PL_R_NO_BRIDGE };
	static const s32 now[3] = { OMCID_PL_VID_UNTAGGED, 724, 12 };
	struct omcid_intent none, in;
	const struct omcid_pl_map *m = omcid_place_map();
	memset(&none, 0, sizeof none);
	tv_in(&in, "u");
	for (int k = 0; k < 10; k++) {
		bool ok;
		const char *r;
		char lab[48];
		tv_dry_line(k);
		(void)compile(&none);
		ok = m->tv_can_ok;
		r = m->tv_can.reason;
		snprintf(lab, sizeof lab, "tv dry %d", k);
		expect(ok == !want[k] && (want[k] ? r && !strcmp(r, want[k]) : !r) && m->tv_can.why[0],
		       "tv dry: no choice set -> ok / the reason a choice would meet");
		if (k < 3)
			expect(m->tv_now == now[k], "tv dry: now = what the router gets as the OLT set it");
		if (!getenv("TV_SHOW"))
			(void)lab;
		else
			SAY("%s: ok %d reason %s now %d why %s\n", lab, ok, r ? r : "-", m->tv_now, m->tv_can.why);
		/* ... and a choice on the same line agrees: in force exactly where ok, else refused with that reason */
		tv_dry_line(k);
		(void)compile(&in);
		expect(m->tv_placed == ok && (ok ? !strcmp(m->tv_st.reason, OMCID_PL_R_IN_FORCE) : !strcmp(m->tv_st.reason, r)),
		       "tv dry: the choice set on the same line agrees with the dry evaluation");
	}
	/* the document: always present, the same state */
	tv_dry_line(2);
	(void)compile(&none);
	tv_start();
	expect(strstr(tv_doc_now(), "\"choice\":null,\"choosable\":{\"ok\":true,\"reason\":null,\"why\":\"the module can deliver "
				    "the TV untagged or on a VLAN of the owner's choice, its channel requests going back as the OLT "
				    "expects them\",\"now\":{\"untagged\":false,\"vid\":12}}") != NULL,
	       "tv dry: tv.json choosable — ok, now VID 12 (MEO's shape)");
	tv_doc_write("tv.choosable.json", tv_doc_now());
	tv_dry_line(5);
	(void)compile(&none);
	expect(strstr(tv_doc_now(), "\"choosable\":{\"ok\":false,\"reason\":\"no_mc_profile\",\"why\":\"the OLT set up no multicast "
				    "profile for the router's port") != NULL && strstr(tv_doc_now(), "\"now\":null}") != NULL,
	       "tv dry: tv.json choosable — no ME 310 -> no_mc_profile, now null");
	/* before any compile: null */
	mib_init(&M);
	omcid_place_reset();
	omcid_place_forget();
	expect(strstr(tv_doc_now(), "\"choosable\":null") != NULL, "tv dry: before the first compile -> choosable null");
}
OMCID_UTEST(t_svc_tv_dry);

/* TASKS #740: the joins' client VID mapped back to the OLT's (a service package row on VID UNI 724, the TV on 724): with the
 * owner's untagged choice an untagged join is matched as 724 and taken; mutant — the choice unset — the same join matches no
 * row and is not taken */
static void t_svc_tv_cvid(void)
{
	struct omcid_intent none, in;
	static u8 f[2048];
	u8 r[22], v2[8] = { 0x16, 100, 0, 0, 0, 0, 0, 0 };
	u32 n;
	memset(&none, 0, sizeof none);
	for (int pass = 0; pass < 2; pass++) {
		mc_line(0, 0, 0, 724, false, 1, false, 0);
		memset(r, 0, sizeof r);
		set_be16(r, 0x0400);          /* attr 6: one service package row, VID UNI 724, profile 1 */
		r[2] = 0x40; r[3] = 0;
		set_be16(r + 4, 724);
		set_be16(r + 12, 0x0001);
		expect(olt(OMCI_ACT_SET, 310, 0x0101, r, 22) == 0, "tv cvid: the package row on VID UNI 724");
		tv_in(&in, "u");
		(void)compile(pass ? &none : &in);
		tv_start();
		set_be32(v2 + 4, TV_IP4(239, 10, 0, 5));
		n = omcid_test_igmp_frame(f, 0, true, 0, 0, TV_IP4(192, 168, 1, 20), TV_IP4(239, 10, 0, 5), v2, 8);
		(void)omci_mcc_rx(&C, f, n);
		if (!pass)
			expect(strstr(tv_doc_now(), "\"group\":\"239.10.0.5\"") != NULL,
			       "tv cvid: the owner's untagged join matched as 724 -> the channel taken");
		else
			expect(strstr(tv_doc_now(), "\"group\":\"239.10.0.5\"") == NULL,
			       "tv cvid mutant: no choice -> the untagged join matches no package row, not taken");
	}
}
OMCID_UTEST(t_svc_tv_cvid);


/* the measured half: the GEM port's received totals and the LAN port's multicast frames, read at the first tick, then every
 * 60 s — every 10 s while a reader asked (`ubus call omcid tv`) in the last 60 s; rates from two reads. Mutants: a refused
 * read -> null, not 0; a total that went down -> no rate */
static void t_tv_traffic(void)
{
	struct omcid_intent none;
	const char *d;
	u32 t = 1000;
	memset(&none, 0, sizeof none);
	mc_line(0, 1, 0, 99, false, 1, false, 0);
	(void)compile(&none);
	tv_start();
	g_gem_rx_f = 1105525ull;          /* the live unit's GEM 4095 (W1149 §0.1): 1,105,525 frames, 1,449,568,952 bytes */
	g_gem_rx_b = 1449568952ull;
	g_lan_mc = 2;
	omcid_tv_tick(&C, t);
	expect(g_gemt_reads == 1 && g_lant_reads == 1, "tv traffic: the first tick reads the GEM total and the LAN total once");
	d = tv_doc_now();
	expect(strstr(d, "\"gem_rx_packets\":1105525,\"gem_rx_bytes\":1449568952,\"rx_kbps\":null,\"rx_pps\":null,\"lan\":0,"
			 "\"to_router_packets\":2,\"to_router_pps\":null,\"window_s\":null,") != NULL,
	       "tv traffic: the totals after one read, no rate yet");
	omcid_tv_tick(&C, t += 30000);
	expect(g_gemt_reads == 1, "tv traffic: nobody watching -> no read before 60 s");
	g_gem_rx_f += 23040;              /* 60 s of ~3 Mbit/s: 384 frames/s of 1,316 B */
	g_gem_rx_b += 30320640ull;
	g_lan_mc += 23040;
	omcid_tv_tick(&C, t += 30000);
	d = tv_doc_now();
	expect(g_gemt_reads == 2 && strstr(d, "\"rx_kbps\":4042,\"rx_pps\":384,\"lan\":0,\"to_router_packets\":23042,"
						  "\"to_router_pps\":384,\"window_s\":60,") != NULL,
	       "tv traffic: two reads 60 s apart -> 4042 kbit/s, 384 frames/s, to the router 384/s");
	tv_doc_write("tv.traffic.json", d);
	/* a reader: the next read 10 s after the last */
	{
		static char ub[OMCID_TV_DOC_CAP];
		strbuf sb;
		struct omcid_rbjson j;
		sb_init(&sb, ub, sizeof ub);
		sb_putc(&sb, '{');
		omcid_tv_ubus(omcid_rbjson_init(&j, &sb, false));
		sb_puts(&sb, "}\n");
		expect(!sb.overflow && strstr(ub, "\"tool\":\"tv\"") != NULL, "tv traffic: the ubus method answers the document");
	}
	omcid_tv_tick(&C, t += 5000);
	expect(g_gemt_reads == 2, "tv traffic: watched -> still no read 5 s after the last");
	omcid_tv_tick(&C, t += 5000);
	expect(g_gemt_reads == 3, "tv traffic: watched -> a read 10 s after the last");
	/* 60 s after the reader's call (at t = 61 s) the cadence falls back to 60 s: reads at 81, 91, 101, 111 s, none at 121 */
	for (u32 i = 0; i < 6; i++)
		omcid_tv_tick(&C, t += 10000);
	expect(g_gemt_reads == 7, "tv traffic: watched -> a read every 10 s until a minute after the call (4 more)");
	omcid_tv_tick(&C, t += 10000);
	omcid_tv_tick(&C, t += 10000);
	expect(g_gemt_reads == 7, "tv traffic: the reader gone -> back to one read a minute");
	omcid_tv_tick(&C, t += 30000);
	expect(g_gemt_reads == 8, "tv traffic: ... the next 60 s after the last");
	/* a total that went down (the GEM port made again): no rate from that pair */
	g_gem_rx_f = 10;
	g_gem_rx_b = 13000;
	omcid_tv_tick(&C, t += 60000);
	expect(strstr(tv_doc_now(), "\"gem_rx_packets\":10,\"gem_rx_bytes\":13000,\"rx_kbps\":null,\"rx_pps\":null") != NULL,
	       "tv traffic mutant: totals that went down -> the new totals, no rate");
	/* the read refused: null, never 0 */
	g_tot_refused = true;
	omcid_tv_tick(&C, t += 60000);
	expect(strstr(tv_doc_now(), "\"gem_rx_packets\":null,\"gem_rx_bytes\":null,\"rx_kbps\":null,\"rx_pps\":null,\"lan\":null,"
				    "\"to_router_packets\":null") != NULL, "tv traffic mutant: a refused read -> null");
	g_tot_refused = false;
}
OMCID_UTEST(t_tv_traffic);

/* the router's channels: an IGMPv3 INCLUDE {2 sources} join and an IGMPv2 join from the router on LAN 0, then a leave; the
 * frame counts; a join changes the document at once (the change counter). Mutants: a leave removes the channel; a report
 * from the OLT's side (blocked) is not counted as a report */
static void t_tv_watching(void)
{
	struct omcid_intent none;
	static u8 f[2048];
	u8 ig[24];
	const char *d;
	u32 n, t = 1000, chg;
	memset(&none, 0, sizeof none);
	mc_line(0, 1, 0, 99, true, 1, false, 0);   /* (no ME 310: the router's joins unrestricted — the core's rule) */
	(void)compile(&none);
	tv_start();
	omcid_tv_tick(&C, t);
	chg = omci_mcc_change();
	memset(ig, 0, sizeof ig);
	ig[0] = 0x22; set_be16(ig + 6, 1);
	ig[8] = 1; set_be16(ig + 10, 2);          /* MODE_IS_INCLUDE {S1, S2} */
	set_be32(ig + 12, TV_IP4(232, 1, 1, 1)); set_be32(ig + 16, TV_IP4(10, 1, 1, 1)); set_be32(ig + 20, TV_IP4(10, 1, 1, 2));
	n = omcid_test_igmp_frame(f, 0, true, 0, 0, TV_IP4(192, 168, 1, 20), TV_IP4(224, 0, 0, 22), ig, 24);
	expect(omci_mcc_rx(&C, f, n) == 1, "tv watching: an IGMPv3 INCLUDE {2 sources} join taken");
	g_tv_now += 2000;
	{
		u8 v2[8] = { 0x16, 100, 0, 0, 0, 0, 0, 0 };
		set_be32(v2 + 4, TV_IP4(239, 10, 0, 5));
		n = omcid_test_igmp_frame(f, 0, true, 0, 0, TV_IP4(192, 168, 1, 20), TV_IP4(239, 10, 0, 5), v2, 8);
		expect(omci_mcc_rx(&C, f, n) == 1, "tv watching: an IGMPv2 join taken");
	}
	expect(omci_mcc_change() != chg, "tv watching: the joins moved the change counter");
	g_tv_now += 2000;   /* the router's next report of the IGMPv3 channel: report_s moves, since_s does not */
	n = omcid_test_igmp_frame(f, 0, true, 0, 0, TV_IP4(192, 168, 1, 20), TV_IP4(224, 0, 0, 22), ig, 24);
	expect(omci_mcc_rx(&C, f, n) == 1, "tv watching: the IGMPv3 channel reported again");
	d = tv_doc_now();
	expect(strstr(d, "{\"port\":0,\"vid\":null,\"group\":\"232.1.1.1\",\"tv\":true,\"not_tv\":null,\"mode\":\"include\",\"sources\":[\"10.1.1.1\",\"10.1.1.2\"],"
			 "\"sources_total\":2,\"clients\":[\"192.168.1.20\"],\"clients_total\":1,\"imputed_bw\":null,"
			 "\"since_s\":500,\"report_s\":504,\"expires_s\":null,\"static\":false}") != NULL,
	       "tv watching: the IGMPv3 channel — group, its two sources, the router, since the join, the last report");
	expect(strstr(d, "{\"port\":0,\"vid\":null,\"group\":\"239.10.0.5\",\"tv\":true,\"not_tv\":null,\"mode\":\"exclude\",\"sources\":[],\"sources_total\":0,"
			 "\"clients\":[\"192.168.1.20\"],\"clients_total\":1,\"imputed_bw\":null,\"since_s\":502,\"report_s\":502") != NULL &&
	       strstr(d, "\"total\":2,\"channels\":2}") != NULL,
	       "tv watching: the IGMPv2 channel — any source (exclude {}), since 502; two channels");
	expect(strstr(d, "\"igmp\":{\"source\":\"module\",\"reports\":3,\"leaves\":0,\"queries\":0,\"rate_dropped\":0,\"refused\":0,"
			 "\"malformed\":0,\"malformed_why\":{\"exception\":0,\"tagging\":0,\"checksum\":0,\"not_igmp\":0,\"short\":0,\"type\":0,\"direction\":0},\"malformed_type\":null,\"own\":0,\"failed\":0,"
			 "\"failed_why\":{\"subscriber\":0,\"list\":0,\"bridge\":0,\"table\":0,\"memory\":0,\"forward\":0,\"query\":0},\"outside_table\":0}") != NULL,
	       "tv watching: three reports counted");
	tv_doc_write("tv.watching.json", d);
	/* the document follows at once (the next tick, a second after the last write) */
	omcid_tv_tick(&C, t += 1000);
	/* a leave of the IGMPv2 channel */
	{
		u8 lv[8] = { 0x17, 0, 0, 0, 0, 0, 0, 0 };
		set_be32(lv + 4, TV_IP4(239, 10, 0, 5));
		n = omcid_test_igmp_frame(f, 0, true, 0, 0, TV_IP4(192, 168, 1, 20), TV_IP4(224, 0, 0, 2), lv, 8);
		(void)omci_mcc_rx(&C, f, n);
	}
	d = tv_doc_now();
	expect(strstr(d, "\"group\":\"239.10.0.5\"") == NULL && strstr(d, "\"total\":1,\"channels\":1}") &&
	       strstr(d, "\"reports\":4,\"leaves\":1,"),
	       "tv watching: the leave removed the channel and was counted");
	/* a malformed frame (a bad IPv4 checksum) */
	n = omcid_test_igmp_frame(f, 0, true, 0, 0, TV_IP4(192, 168, 1, 20), TV_IP4(224, 0, 0, 22), ig, 24);
	f[8 + 14 + 10] ^= 0xff;
	expect(omci_mcc_rx(&C, f, n) == 0 && strstr(tv_doc_now(), "\"malformed\":1,\"malformed_why\":{\"exception\":0,\"tagging\":0,"
							   "\"checksum\":1,") != NULL,
	       "tv watching mutant: a frame with a bad checksum -> malformed 1 (a checksum), nothing joined");
	/* TASKS #759: the OLT's ME 281 address table (one row 239.1.0.0-239.1.0.255 on GEM port 4095) — a join outside it is sent on
	 * and never held (stock2's "no MC table match"), counted as outside_table; one inside it is held */
	{
		u8 r[16], v2[8] = { 0x16, 100, 0, 0, 0, 0, 0, 0 };
		memset(r, 0, sizeof r);
		set_be16(r, 0x8000 >> 8);
		set_be16(r + 2, 4095);
		set_be32(r + 6, TV_IP4(239, 1, 0, 0));
		set_be32(r + 10, TV_IP4(239, 1, 0, 255));
		expect(olt(OMCI_ACT_SET, 281, 0x0001, r, 14) == 0, "tv watching: the OLT's address row 239.1.0.0-239.1.0.255");
		set_be32(v2 + 4, TV_IP4(239, 10, 0, 7));
		n = omcid_test_igmp_frame(f, 0, true, 0, 0, TV_IP4(192, 168, 1, 20), TV_IP4(239, 10, 0, 7), v2, 8);
		expect(omci_mcc_rx(&C, f, n) == 1, "tv watching: a join outside the OLT's address table still sent on");
		d = tv_doc_now();
		expect(strstr(d, "\"group\":\"239.10.0.7\"") == NULL && strstr(d, "\"failed\":0,") != NULL &&
		       strstr(d, "\"outside_table\":1}") != NULL,
		       "tv watching: the join outside the table not held, counted as outside_table 1, not as failed");
		set_be32(v2 + 4, TV_IP4(239, 1, 0, 1));
		n = omcid_test_igmp_frame(f, 0, true, 0, 0, TV_IP4(192, 168, 1, 20), TV_IP4(239, 1, 0, 1), v2, 8);
		expect(omci_mcc_rx(&C, f, n) == 1 && strstr(tv_doc_now(), "\"group\":\"239.1.0.1\"") != NULL &&
		       strstr(tv_doc_now(), "\"outside_table\":1}") != NULL,
		       "tv watching: a join inside the table held; outside_table unchanged");
		/* a second multicast bridge port whose ME 281 does not exist: the chain breaks (-11) on a join the first port's table
		 * does not match -> failed, at the table step */
		expect(port(0x01fe, 0x0101, 30, 6, 0x0099) == 0, "tv watching: bridge port 0x01fe, TP type 6 -> a missing ME 281");
		set_be32(v2 + 4, TV_IP4(239, 10, 0, 8));
		n = omcid_test_igmp_frame(f, 0, true, 0, 0, TV_IP4(192, 168, 1, 20), TV_IP4(239, 10, 0, 8), v2, 8);
		expect(omci_mcc_rx(&C, f, n) == 0 && strstr(tv_doc_now(), "\"failed\":1,\"failed_why\":{\"subscriber\":0,\"list\":0,"
							   "\"bridge\":0,\"table\":1,") != NULL,
		       "tv watching: a broken chain to ME 281 -> failed 1, at the table step");
	}
}
OMCID_UTEST(t_tv_watching);

/* TASKS #750: which groups the core holds are TV channels (omcid_tv_not_tv). Expected classes from the address registries, never
 * from the code under test: RFC 5771 §3 (224.0.0.0/24 the Local Network Control Block) / §4 (224.0.1.0/24 the Internetwork
 * Control Block, IANA's protocol groups) / §5 (224.0.2.0-224.0.255.255 AD-HOC block I: sudo's operator's 224.0.39.N
 * channels), 239.255.255.250 (IANA: SSDP), 232/8 (RFC 4607 SSM); RFC 4291 §2.7 (IPv6: flags T bit 0x10 of byte 1, scope its low
 * nibble — 1 interface-local, 2 link-local, 5 site-local, e global). Then with the OLT's list: a row 224.0.39.1-224.0.39.2.
 * Mutants: each rule off (cli_mutants tv_*) */
static void t_tv_not_tv(void)
{
	static const struct { u8 a[16]; const char *want; const char *what; } C4[] = {
		{ { 224, 0, 0, 22 }, "link_local", "224.0.0.22 (IGMPv3 reports)" },
		{ { 224, 0, 0, 251 }, "link_local", "224.0.0.251 (mDNS)" },
		{ { 224, 0, 0, 252 }, "link_local", "224.0.0.252 (LLMNR)" },
		{ { 224, 0, 1, 1 }, "protocol", "224.0.1.1 (NTP)" },
		{ { 239, 255, 255, 250 }, "protocol", "239.255.255.250 (SSDP)" },
		{ { 224, 0, 39, 1 }, NULL, "224.0.39.1 (AD-HOC block I: sudo's channel)" },
		{ { 224, 0, 2, 0 }, NULL, "224.0.2.0 (the first AD-HOC address)" },
		{ { 232, 1, 1, 1 }, NULL, "232.1.1.1 (SSM)" },
		{ { 239, 255, 255, 249 }, NULL, "239.255.255.249 (beside SSDP)" },
		{ { 239, 1, 2, 3 }, NULL, "239.1.2.3 (administratively scoped)" },
	};
	static const struct { u8 a[16]; const char *want; const char *what; } C6[] = {
		{ { 0xff, 0x02, [15] = 0x02 }, "link_local", "ff02::2" },
		{ { 0xff, 0x02, [15] = 0x16 }, "link_local", "ff02::16" },
		{ { 0xff, 0x02, [11] = 0x01, [12] = 0xff, [13] = 0x12, [14] = 0x34, [15] = 0x56 }, "link_local", "ff02::1:ff12:3456" },
		{ { 0xff, 0x01, [15] = 0x01 }, "link_local", "ff01::1 (interface-local)" },
		{ { 0xff, 0x12, [15] = 0x42 }, "link_local", "ff12::42 (transient, link-local)" },
		{ { 0xff, 0x05, [15] = 0x02 }, "protocol", "ff05::2 (site-local routers)" },
		{ { 0xff, 0x05, [13] = 0x01, [15] = 0x03 }, "protocol", "ff05::1:3 (DHCP servers)" },
		{ { 0xff, 0x0e, [14] = 0x01, [15] = 0x01 }, "protocol", "ff0e::101 (NTP)" },
		{ { 0xff, 0x3e, [12] = 0x80, [15] = 0x01 }, NULL, "ff3e::8000:1 (SSM, global)" },
		{ { 0xff, 0x15, [15] = 0x42 }, NULL, "ff15::42 (transient, site-local)" },
		{ { 0xff, 0x1e, [15] = 0x42 }, NULL, "ff1e::42 (transient, global)" },
	};
	struct omcid_intent none;
	u8 r[26];
	char lab[96];
	memset(&none, 0, sizeof none);
	for (u32 i = 0; i < sizeof C4 / sizeof C4[0]; i++) {
		const char *got = omcid_tv_not_tv(NULL, C4[i].a);
		snprintf(lab, sizeof lab, "tv not_tv (no list): %s -> %s", C4[i].what, C4[i].want ? C4[i].want : "a channel");
		expect(C4[i].want ? got && !strcmp(got, C4[i].want) : !got, lab);
	}
	for (u32 i = 0; i < sizeof C6 / sizeof C6[0]; i++) {
		const char *got = omcid_tv_not_tv(NULL, C6[i].a);
		snprintf(lab, sizeof lab, "tv not_tv (no list): %s -> %s", C6[i].what, C6[i].want ? C6[i].want : "a channel");
		expect(C6[i].want ? got && !strcmp(got, C6[i].want) : !got, lab);
	}
	/* the OLT's list: ME 310 on the router's port, its profile's one dynamic row 224.0.39.1-224.0.39.2 */
	mc_line(0, 1, 0, -1, false, 1, false, 0);
	memset(r, 0, sizeof r);
	set_be16(r, 0x8000 >> 6);
	r[2] = 0x40; r[3] = 1;
	set_be16(r + 4, 4095);
	set_be16(r + 6, 99);
	set_be32(r + 12, TV_IP4(224, 0, 39, 1));
	set_be32(r + 16, TV_IP4(224, 0, 39, 2));
	set_be32(r + 20, 6630000u);
	expect(olt(OMCI_ACT_SET, 309, 0x0001, r, 26) == 0, "tv not_tv: the OLT's one ACL row");
	memset(r, 0, sizeof r);              /* ... and one STATIC row (attr 8): 224.0.40.1 */
	set_be16(r, 0x8000 >> 7);
	r[2] = 0x40; r[3] = 2;
	set_be16(r + 4, 4095);
	set_be16(r + 6, 99);
	set_be32(r + 12, TV_IP4(224, 0, 40, 1));
	set_be32(r + 16, TV_IP4(224, 0, 40, 1));
	expect(olt(OMCI_ACT_SET, 309, 0x0001, r, 26) == 0, "tv not_tv: the OLT's one static ACL row");
	(void)compile(&none);
	{
		static const u8 in[16] = { 224, 0, 39, 2 }, out[16] = { 224, 0, 39, 3 }, ssdp[16] = { 239, 255, 255, 250 },
				 v6[16] = { 0xff, 0x3e, [12] = 0x80, [15] = 0x01 }, ll[16] = { 0xff, 0x02, [15] = 0x02 };
		const char *g;
		static const u8 sacl[16] = { 224, 0, 40, 1 };
		expect(!omcid_tv_not_tv(&M, in), "tv not_tv (a list): 224.0.39.2, inside the row -> a channel");
		expect(!omcid_tv_not_tv(&M, sacl), "tv not_tv (a list): 224.0.40.1, the static row -> a channel");
		g = omcid_tv_not_tv(&M, out);
		expect(g && !strcmp(g, "outside_list"), "tv not_tv (a list): 224.0.39.3, outside every row -> outside_list");
		g = omcid_tv_not_tv(&M, v6);
		expect(g && !strcmp(g, "outside_list"), "tv not_tv (a list): an IPv6 channel, the rows IPv4 -> outside_list");
		g = omcid_tv_not_tv(&M, ssdp);
		expect(g && !strcmp(g, "protocol"), "tv not_tv (a list): SSDP -> protocol (the address class first)");
		g = omcid_tv_not_tv(&M, ll);
		expect(g && !strcmp(g, "link_local"), "tv not_tv (a list): ff02::2 -> link_local");
		/* the same row, its profile reached only through a service package (attr 6, VID 100, profile 1) */
		(void)olt(OMCI_ACT_DELETE, 310, 0x0101, NULL, 0);
		{
			u8 c[10];
			memset(c, 0, sizeof c);
			set_be16(c + 1, 7);   /* (attr 2: a profile that does not exist — only the package names the real one) */
			expect(olt(OMCI_ACT_CREATE, 310, 0x0101, c, 10) == 0, "tv not_tv: ME 310 again, its default profile absent");
		}
		memset(r, 0, sizeof r);
		set_be16(r, 0x0400);
		r[2] = 0x40; r[3] = 0;
		set_be16(r + 4, 100);
		set_be16(r + 12, 0x0001);
		expect(olt(OMCI_ACT_SET, 310, 0x0101, r, 22) == 0, "tv not_tv: a service package naming profile 1");
		/* a SECOND package on VID 200 naming a second profile (ME 309 0x0002) whose one row is 224.0.41.1: the place map
		 * takes the first package's profile as the service's, so only the package walk sees this list */
		{
			u8 c[32];
			memset(c, 0, sizeof c);
			c[0] = 3;
			set_be16(c + 3, 0x0064);
			c[10] = 2;
			c[23] = 1;
			expect(olt(OMCI_ACT_CREATE, 309, 0x0002, c, 26) == 0, "tv not_tv: a second ME 309");
		}
		memset(r, 0, sizeof r);
		set_be16(r, 0x8000 >> 6);
		r[2] = 0x40; r[3] = 1;
		set_be16(r + 4, 4095);
		set_be16(r + 6, 200);
		set_be32(r + 12, TV_IP4(224, 0, 41, 1));
		set_be32(r + 16, TV_IP4(224, 0, 41, 1));
		expect(olt(OMCI_ACT_SET, 309, 0x0002, r, 26) == 0, "tv not_tv: the second profile's row");
		memset(r, 0, sizeof r);
		set_be16(r, 0x0400);
		r[2] = 0x40; r[3] = 1;
		set_be16(r + 4, 200);
		set_be16(r + 12, 0x0002);
		expect(olt(OMCI_ACT_SET, 310, 0x0101, r, 22) == 0, "tv not_tv: a second service package naming profile 2");
		(void)compile(&none);
		g = omcid_tv_not_tv(&M, out);
		expect(!omcid_tv_not_tv(&M, in) && g && !strcmp(g, "outside_list"),
		       "tv not_tv (a package's list): 224.0.39.2 a channel, 224.0.39.3 outside_list");
		{
			static const u8 pk2[16] = { 224, 0, 41, 1 };
			expect(omcid_place_map()->nsvc && !omcid_tv_not_tv(&M, pk2),
			       "tv not_tv (the second package's list): 224.0.41.1 -> a channel");
		}
	}
}
OMCID_UTEST(t_tv_not_tv);

/* an IGMPv3 report of nrec records, each TO_EXCLUDE {} (a plain join — Linux's IP_ADD_MEMBERSHIP) of grp[k] */
static u32 tv_igmp3_join(u8 *f, u16 tag, u32 client, const u32 *grp, u32 nrec)
{
	u8 ig[8 + 8 * 4];
	memset(ig, 0, sizeof ig);
	ig[0] = 0x22;
	set_be16(ig + 6, (u16)nrec);
	for (u32 k = 0; k < nrec && k < 4; k++) {
		ig[8 + 8 * k] = 4;
		set_be32(ig + 8 + 8 * k + 4, grp[k]);
	}
	return omcid_test_igmp_frame(f, 0, true, 0, tag, client, TV_IP4(224, 0, 0, 22), ig, 8 + 8 * nrec);
}

/* an MLDv2 report of nrec records, each CHANGE_TO_EXCLUDE {} of grp[k] (the router's own IPv6 groups) */
static u32 tv_mld2_join(u8 *f, const u8 (*grp)[16], u32 nrec, bool unspecified)
{
	static const u8 dst[16] = { 0xff, 0x02, [15] = 0x16 };
	u8 m[8 + 20 * 8];
	u32 n;
	memset(m, 0, sizeof m);
	m[0] = 143;
	set_be16(m + 6, (u16)nrec);
	for (u32 k = 0; k < nrec && k < 8; k++) {
		m[8 + 20 * k] = 4;
		memcpy(m + 8 + 20 * k + 4, grp[k], 16);
	}
	n = omcid_test_mld_frame(f, 0, true, dst, m, 8 + 20 * nrec);
	if (unspecified)
		memset(f + 8 + 14 + 8, 0, 16);   /* (the source ::, a report sent during duplicate address detection, RFC 3810 §5.2.13) */
	return n;
}

/* TASKS #750, Laz's r678 line (Huawei OLT; tester_logs/2026-11-08_r678_laz): ONE multicast service on GEM 4095 with no ME 310
 * (profile null, no list), unbridged (`mc:0x0001`); the router joined ff02::2 (an MLDv2 report from ::) and 239.255.255.250
 * (SSDP, two clients). His tv.json listed both as "channels" (total 2) and the Connection page said "the router asked for 2
 * channels, but no TV is passing to it yet". Now: both held (the core is stock2's), listed as groups that are NOT TV, with the
 * reason; 0 channels. Mutant: without the address rules both are channels again */
static void t_tv_laz(void)
{
	struct omcid_intent none;
	static u8 f[2048];
	static const u8 ll[1][16] = { { 0xff, 0x02, [15] = 0x02 } };
	const u32 ssdp = TV_IP4(239, 255, 255, 250);
	const char *d;
	u32 n;
	memset(&none, 0, sizeof none);
	mc_line(0, 1, 0, -1, true, 1, true, 0);
	(void)compile(&none);
	tv_start();
	n = tv_mld2_join(f, ll, 1, true);
	expect(omci_mcc_rx(&C, f, n) == 1, "tv laz: the router's MLDv2 report for ff02::2 (from ::) taken, as stock2");
	g_tv_now += 14000;
	n = tv_igmp3_join(f, 0, TV_IP4(198, 51, 100, 7), &ssdp, 1);
	expect(omci_mcc_rx(&C, f, n) == 1, "tv laz: an SSDP join taken, as stock2");
	g_tv_now += 6000;
	n = tv_igmp3_join(f, 0, TV_IP4(192, 168, 1, 2), &ssdp, 1);
	expect(omci_mcc_rx(&C, f, n) == 1, "tv laz: the same SSDP join from a second client");
	d = tv_doc_now();
	expect(strstr(d, "\"group\":\"ff02::2\",\"tv\":false,\"not_tv\":\"link_local\",\"mode\":\"exclude\",\"sources\":[],"
			 "\"sources_total\":0,\"clients\":[\"::\"],\"clients_total\":1,") != NULL,
	       "tv laz: ff02::2 held, NOT a TV channel — link_local");
	expect(strstr(d, "\"group\":\"239.255.255.250\",\"tv\":false,\"not_tv\":\"protocol\",\"mode\":\"exclude\",\"sources\":[],"
			 "\"sources_total\":0,\"clients\":[\"198.51.100.7\",\"192.168.1.2\"],\"clients_total\":2,") != NULL,
	       "tv laz: 239.255.255.250 held, NOT a TV channel — protocol (SSDP), its two clients");
	expect(strstr(d, "\"total\":2,\"channels\":0}") != NULL, "tv laz: two groups the router joined, no TV channel");
	expect(strstr(d, "\"reports\":3,\"leaves\":0,\"queries\":0,\"rate_dropped\":0,\"refused\":0,\"malformed\":0,") != NULL,
	       "tv laz: three reports, none malformed");
	/* the module's own frames on the interface (Laz's exc: 2 sent before any exception arrived, igmp.malformed 2) */
	omci_mcc_own_frame();
	omci_mcc_own_frame();
	d = tv_doc_now();
	expect(strstr(d, "\"malformed\":0,") && strstr(d, "\"own\":2,"), "tv laz: the module's own 2 frames -> own 2, not malformed");
	tv_doc_write("tv.laz.json", d);
}
OMCID_UTEST(t_tv_laz);

/* TASKS #750, sudo's r678 line (Nokia ISAM; tester_logs/2026-11-08_r678_sudo_tv §1): ME 310 + an IGMPv3 profile whose dynamic ACL
 * lists the channels one per row (224.0.39.N, 6,630,000 B/s each), the router's joins on VLAN 100. BEFORE any channel: the
 * router's own IPv6 groups — ff02::16, ff02::2, three ff02::1:ffXX:XXXX, ff05::2 (one MLDv2 report of six records; this OMCC
 * version carries no MLD restriction, so the core takes them unrestricted, as stock2) — were six "channels", and mc.tv warned
 * "the module holds 6 channels for the router, yet none passes" (the Service Map's traffic.channels 6). Now 0. Then his test's
 * join: 224.0.39.1 in ONE IGMPv3 report with an SSDP record (a multi-record report — his question: none lands in malformed);
 * the ACL refuses SSDP (not held), takes 224.0.39.1: 1 channel. Then what malformed counts, reason by reason. Mutant: the
 * Service Map counts every group again */
static void t_tv_sudo(void)
{
	struct omcid_intent none;
	static u8 f[2048];
	static const u8 own6[6][16] = {
		{ 0xff, 0x02, [15] = 0x16 }, { 0xff, 0x02, [15] = 0x02 },
		{ 0xff, 0x02, [11] = 0x01, [12] = 0xff, [13] = 0x00, [14] = 0x00, [15] = 0x01 },
		{ 0xff, 0x02, [11] = 0x01, [12] = 0xff, [13] = 0x00, [14] = 0x00, [15] = 0x02 },
		{ 0xff, 0x02, [11] = 0x01, [12] = 0xff, [13] = 0x00, [14] = 0x00, [15] = 0xfe },
		{ 0xff, 0x05, [15] = 0x02 },
	};
	const u32 join[2] = { TV_IP4(224, 0, 39, 1), TV_IP4(239, 255, 255, 250) };
	u8 r[26];
	const char *d;
	u32 n, t = 1000;
	memset(&none, 0, sizeof none);
	mc_line(0, 1, 0, -1, false, 1, false, 0);
	memset(r, 0, 2);
	set_be16(r, 0x8000);                 /* attr 1: IGMPv3 */
	r[2] = 3;
	expect(olt(OMCI_ACT_SET, 309, 0x0001, r, 3) == 0, "tv sudo: the profile IGMPv3");
	for (u32 k = 1; k <= 2; k++) {       /* the dynamic ACL: one channel per row */
		memset(r, 0, sizeof r);
		set_be16(r, 0x8000 >> 6);
		r[2] = 0x40; r[3] = (u8)k;
		set_be16(r + 4, 4095);
		set_be16(r + 6, 99);
		set_be32(r + 12, TV_IP4(224, 0, 39, k));
		set_be32(r + 16, TV_IP4(224, 0, 39, k));
		set_be32(r + 20, 6630000u);
		expect(olt(OMCI_ACT_SET, 309, 0x0001, r, 26) == 0, "tv sudo: an ACL row (one channel)");
	}
	(void)compile(&none);
	tv_start();
	omcid_svc_tick(&C, t);
	omcid_svc_tick(&C, t += 1100);
	n = tv_mld2_join(f, own6, 6, false);
	expect(omci_mcc_rx(&C, f, n) == 1, "tv sudo: the router's MLDv2 report of its six own groups taken (unrestricted, as stock2)");
	omcid_svc_tick(&C, t += 10000);
	d = tv_doc_now();
	expect(strstr(d, "\"total\":6,\"channels\":0}") != NULL && strstr(d, "\"tv\":true") == NULL,
	       "tv sudo: before any join — six groups held, none a TV channel");
	expect(strstr(d, "\"group\":\"ff05::2\",\"tv\":false,\"not_tv\":\"protocol\"") != NULL &&
	       strstr(d, "\"group\":\"ff02::1:ff00:fe\",\"tv\":false,\"not_tv\":\"link_local\"") != NULL,
	       "tv sudo: ff05::2 a protocol's group, ff02::1:ff00:fe link-local");
	expect(strstr(svc_doc_now(), "\"checked_s\":") && strstr(svc_doc_now(), "\"channels\":0}") != NULL,
	       "tv sudo: the Service Map's traffic.channels 0 (mc.tv: no channel held -> no warning)");
	tv_doc_write("tv.sudo_before.json", d);
	/* his test: one IGMPv3 report, two records — the channel and SSDP */
	g_tv_now += 140000;
	n = tv_igmp3_join(f, 100, TV_IP4(192, 168, 1, 254), join, 2);
	expect(omci_mcc_rx(&C, f, n) == 1, "tv sudo: the IGMPv3 report of two records taken (one record allowed: sent on)");
	omcid_svc_tick(&C, t += 10000);
	d = tv_doc_now();
	expect(strstr(d, "{\"port\":0,\"vid\":100,\"group\":\"224.0.39.1\",\"tv\":true,\"not_tv\":null,\"mode\":\"exclude\",\"sources\":[],"
			 "\"sources_total\":0,\"clients\":[\"192.168.1.254\"],\"clients_total\":1,\"imputed_bw\":6630000,") != NULL,
	       "tv sudo: 224.0.39.1 — a TV channel, the router its client, 6,630,000 B/s");
	expect(strstr(d, "239.255.255.250") == NULL && strstr(d, "\"total\":7,\"channels\":1}") != NULL,
	       "tv sudo: SSDP refused by the ACL (not held); seven groups, one TV channel");
	expect(strstr(d, "\"reports\":2,\"leaves\":0,\"queries\":0,\"rate_dropped\":0,\"refused\":0,\"malformed\":0,") != NULL,
	       "tv sudo: the multi-record IGMPv3 report and the MLDv2 report counted as reports, none malformed");
	expect(strstr(svc_doc_now(), "\"channels\":1}") != NULL, "tv sudo: the Service Map's traffic.channels 1");
	tv_doc_write("tv.sudo_watching.json", d);
	/* what malformed counts: one frame per reason the router's side can send */
	{
		u8 q[8] = { 0x11, 100, 0, 0, 0, 0, 0, 0 }, rs[8] = { 133, 0, 0, 0, 0, 0, 0, 0 };
		static const u8 all_routers[16] = { 0xff, 0x02, [15] = 0x02 };
		n = omcid_test_igmp_frame(f, 0, true, 0, 0, TV_IP4(192, 168, 1, 254), TV_IP4(224, 0, 0, 1), q, 8);
		expect(omci_mcc_rx(&C, f, n) == 0, "tv sudo: an IGMP query from the router's side not taken");
		n = omcid_test_mld_frame(f, 0, true, all_routers, rs, 8);
		expect(omci_mcc_rx(&C, f, n) == 0, "tv sudo: an ICMPv6 Router Solicitation not taken");
		f[3] = (u8)(f[3] & ~31u);   /* (exception index 0: no IGMP / MLD exception) */
		expect(omci_mcc_rx(&C, f, n) == 0, "tv sudo: a frame without the IGMP exception header not taken");
		omci_mcc_own_frame();
	}
	d = tv_doc_now();
	expect(strstr(d, "\"malformed\":3,\"malformed_why\":{\"exception\":1,\"tagging\":0,\"checksum\":0,\"not_igmp\":0,\"short\":0,"
			 "\"type\":1,\"direction\":1},\"malformed_type\":133,\"own\":1,\"failed\":0,") != NULL,
	       "tv sudo: malformed 3 by reason (a query the wrong way, an RS = type 133, no exception header); own frames apart");
}
OMCID_UTEST(t_tv_sudo);

/* the document's bound: one multicast service with every list past its bound (40 ACL rows of the longest IPv4 text, 20 IPv6
 * address rows on the ME 281, 10 service packages) and 65 MLDv2 channels of 8 sources from 4 clients (the longest IPv6
 * texts) — each list cut at its bound with its total beside it, and the document with FOUR such services (OMCID_TV_SVC_MAX)
 * fits OMCID_TV_DOC_CAP. Mutant: a bound past the buffer is caught (the four-service size is computed, not assumed) */
static void t_tv_doc_bound(void)
{
	struct omcid_intent none;
	static u8 f[2048];
	u8 r[32], m[160];
	const char *d, *a, *b;
	u32 len, svc;
	memset(&none, 0, sizeof none);
	mc_line(0, 1, 0, 99, false, 1, false, 0);
	for (u32 k = 2; k < 41; k++) {   /* + 39 dynamic ACL rows (mc_line made key 1) */
		memset(r, 0, sizeof r);
		set_be16(r, 0x8000 >> 6);
		r[2] = (u8)(0x40 | (k >> 8)); r[3] = (u8)k;
		set_be16(r + 4, 4095);
		set_be16(r + 6, 4095);
		set_be32(r + 8, 0xffffff00u | k);
		set_be32(r + 12, 0xefff0000u | k);
		set_be32(r + 16, 0xefffff00u | k);
		set_be32(r + 20, 0xffffffffu);
		expect(olt(OMCI_ACT_SET, 309, 0x0001, r, 26) == 0, "tv bound: an ACL row");
	}
	for (u32 k = 0; k < 20; k++) {   /* ME 281 attribute 9: IPv4 address rows (IPv6 rows ride the extended set only) */
		memset(r, 0, sizeof r);
		set_be16(r, 0x8000 >> 8);
		set_be16(r + 2, 4095);
		set_be16(r + 4, (u16)k);
		set_be32(r + 6, 0xefff0000u | k);
		set_be32(r + 10, 0xefffff00u | k);
		expect(olt(OMCI_ACT_SET, 281, 0x0001, r, 14) == 0, "tv bound: an address row");
	}
	for (u32 k = 0; k < 10; k++) {   /* ME 310 attribute 6: service packages */
		memset(r, 0, sizeof r);
		set_be16(r, 0x0400);
		r[2] = 0x40; r[3] = (u8)k;
		set_be16(r + 4, (u16)(4000 + k));
		set_be16(r + 6, 65535);
		set_be32(r + 8, 0xffffffffu);
		set_be16(r + 12, 0x0001);
		expect(olt(OMCI_ACT_SET, 310, 0x0101, r, 22) == 0, "tv bound: a service package row");
	}
	(void)compile(&none);
	tv_start();
	for (u32 g = 0; g < 65; g++)
		for (u32 c = 0; c < 4; c++) {
			static const u8 dst[16] = { 0xff, 0x02, [15] = 0x16 };
			u32 n;
			memset(m, 0, sizeof m);
			m[0] = 143; set_be16(m + 6, 1);
			m[8] = 1; set_be16(m + 10, 8);       /* MODE_IS_INCLUDE, 8 sources */
			memset(m + 12, 0xfd, 16);
			m[12] = 0xff; m[13] = 0x3e; m[26] = (u8)(g >> 8); m[27] = (u8)(g + 1u);
			for (u32 k = 0; k < 8; k++) {
				memset(m + 28 + 16 * k, 0xfc, 16);
				m[28 + 16 * k + 15] = (u8)(k + 1);
			}
			n = omcid_test_mld_frame(f, 0, true, dst, m, 28 + 128);
			memset(f + 8 + 14 + 8, 0xfb, 16);   /* the client: a long IPv6 source */
			f[8 + 14 + 8 + 15] = (u8)(c + 1);
			if (omci_mcc_rx(&C, f, n) != 1) {
				expect(false, "tv bound: an MLDv2 join taken");
				g = 65;
				break;
			}
		}
	d = tv_doc_now();
	len = (u32)strlen(d);
	tv_doc_write("tv.bound.json", d);
	expect(strstr(d, "\"acl_total\":40") && strstr(d, "\"ranges_total\":20") && strstr(d, "\"packages_total\":10") &&
	       strstr(d, "\"total\":65,\"channels\":0}"), "tv bound: every list's total past its bound (IPv6 groups, IPv4 rows: no channel)");
	{
		u32 nacl = 0, nrange = 0, nchan = 0;
		for (a = strstr(d, "\"list\":\"dynamic\""); a; a = strstr(a + 1, "\"list\":\"dynamic\""))
			nacl++;
		for (a = strstr(d, "\"ranges\":["); a && (a = strstr(a, "{\"gem\":4095,\"first\":")); a++)
			nrange++;
		for (a = strstr(d, "{\"port\":0,"); a; a = strstr(a + 1, "{\"port\":0,"))
			nchan++;
		expect(nacl == OMCID_TV_ACL_MAX && nrange == OMCID_TV_RANGE_MAX && nchan == OMCID_TV_CHAN_MAX,
		       "tv bound: each list cut at its bound (32 ACL rows, 16 ranges, 64 channels)");
		expect(strstr(d, "\"sources_total\":8,\"clients\":[") && strstr(d, "\"clients_total\":4,"),
		       "tv bound: a channel's 8 sources and 4 clients");
	}
	a = strstr(d, "\"services\":[");
	b = a ? strstr(a, "],\"services_total\":") : NULL;
	svc = a && b ? (u32)(b - a) : 0;
	if (getenv("TV_SHOW"))
		SAY("tv bound: document %u B, one service %u B, four services %u B of %u\n", (unsigned)len, (unsigned)svc,
		    (unsigned)(len + 3u * svc), (unsigned)OMCID_TV_DOC_CAP);
	/* (the rows here are IPv4: an IPv6 ACL row or ME 281 row prints up to 24 more characters per address — 3 per ACL row, 2
	 * per range — so the four-service size adds that for every row shown) */
	expect(len > 0 && svc > 1000 &&
	       len + 3u * svc + 4u * (OMCID_TV_ACL_MAX * 3u * 24u + OMCID_TV_RANGE_MAX * 2u * 24u) + 64u < OMCID_TV_DOC_CAP,
	       "tv bound: the document with four such services (IPv6 rows) fits OMCID_TV_DOC_CAP");
}
OMCID_UTEST(t_tv_doc_bound);

/* G8: a placed management VLAN is delivered only when an ANI port of P's bridge carries it. Mutants: the filter lists it ->
 * true; no ME 134 (not placed) -> null */
static void t_place_mgmt_delivered(void)
{
	struct omcid_intent in;
	u16 f[2] = { 47, 4015 };
	(void)omcid_svc_intent_parse(NULL, NULL, "4015", &in);
	w995_line(f, 1, NULL);
	(void)compile(&in);
	expect(omcid_place_map()->mgmt_placed && omcid_place_map()->mgmt_delivered == 0 &&
	       strstr(svc_doc_now(), "\"mgmt_vid\":4015,\"mgmt_delivered\":false"),
	       "g8: placed, but the only ANI port's filter {47} lacks 4015 -> mgmt_delivered false");
	w995_line(f, 2, NULL);
	(void)compile(&in);
	expect(omcid_place_map()->mgmt_delivered == 1, "g8 mutant: the filter {47, 4015} carries it -> true");
	w995_line(f, 0, NULL);
	(void)compile(&in);
	expect(omcid_place_map()->mgmt_delivered == 1, "g8 mutant: no filter (every VID) -> true");
	w995_line(f, 1, NULL);
	(void)mib_me_delete(&M, 134, 0);
	(void)compile(&in);
	expect(!omcid_place_map()->mgmt_placed && omcid_place_map()->mgmt_delivered == -1 &&
	       strstr(svc_doc_now(), "\"mgmt_delivered\":null"), "g8 mutant: not placed (no ME 134) -> null (conflicts[] says why)");
}
OMCID_UTEST(t_place_mgmt_delivered);

/* G9: a write of a class only the GEM ports' description reads (T-CONT 262, traffic descriptor 280, …) compiles again;
 * mutant: a class the compile does not read (ONU data 2) does not */
static void t_svc_trigger_classes(void)
{
	u8 c[4];
	static const u16 cls[] = { 256, 262, 277, 278, 280, 65282, 65531 };
	fix(false);
	bridge(0x0101);
	omcid_svc_tick(&C, 100);
	omcid_svc_tick(&C, 1200);
	expect(omcid_place_map()->compiled && omcid_place_map()->compiled_ms == 1200, "g9: the first compile");
	set_be16(c, 0x8000);
	set_be16(c + 2, 1025);
	(void)olt(OMCI_ACT_SET, 262, 1, c, 4);   /* T-CONT 1's Alloc-ID */
	omcid_svc_tick(&C, 1300);
	omcid_svc_tick(&C, 2400);
	expect(omcid_place_map()->compiled_ms == 2400, "g9: an OLT Set of ME 262 -> a compile after 1 s of quiet");
	c[2] = 1;
	(void)olt(OMCI_ACT_SET, 2, 0, c, 3);      /* ONU data: MIB data sync */
	omcid_svc_tick(&C, 2500);
	omcid_svc_tick(&C, 3600);
	expect(omcid_place_map()->compiled_ms == 2400, "g9 mutant: a Set of ME 2 compiles nothing");
	for (u32 i = 0; i < ARRAY_LEN(cls); i++) {
		u32 t = 4000u + 2000u * i;
		omcid_svc_olt_frame(cls[i], OMCI_ACT_SET);
		omcid_svc_tick(&C, t);
		omcid_svc_tick(&C, t + 1100);
		expect(omcid_place_map()->compiled_ms == t + 1100, "g9: every class the description reads is a trigger");
	}
}
OMCID_UTEST(t_svc_trigger_classes);

/* ======================================================================================= W998: W991 G6 G7 G11 G5 G10 */
/* Micallan-stable's shape (its Huawei OLT, 10-28): a PPTP router point whose bridge port 0x0004 (port number 4) filters
 * `lan` (n 0 = no ME 84), three GEM IW TP ports 0x0001-0x0003 (GEM 397 / 909 / 1165) each filtering its own VID of `ani`
 * (nani 0 = no ME 84 on them), forward operation `op`; no ME 171 */
static void open_line(const u16 *lan, u8 nlan, const u16 *ani, u8 nani, u8 op)
{
	static const u16 gem[3] = { 397, 909, 1165 };
	fix(false);
	bridge(0x0000);
	for (u16 i = 0; i < 3; i++) {
		mk_gem_pair(&C, &M, &K, (u16)(i + 1u), gem[i], 20u + i);
		expect(port((u16)(i + 1u), 0x0000, (u8)(i + 1u), 5, (u16)(i + 1u)) == 0, "w998: a GEM IW TP bridge port");
		if (i < nani)
			(void)filter84((u16)(i + 1u), &ani[i], 1, op);
	}
	expect(port(0x0004, 0x0000, 4, 1, 0x0101) == 0, "w998: the router point's bridge port");
	if (nlan)
		(void)filter84(0x0004, lan, nlan, op);
}

/* G6: no VLAN operation at the router point (no ME 171, no ME 78: LAN 0's ext-VLAN slot free) -> frames cross P unchanged:
 * each port's VID that P's own bridge port also admits, {v -> v}, yes. Mutants: P's port admits none of a port's VID -> no;
 * nothing filters -> "any" and untagged both ways; two unfiltered ports -> a duplicate upstream, no; a ME 171 at P with no
 * row for the VID -> the rows decide again (unknown) */
static void t_svc_open(void)
{
	static const u16 three[3] = { 307, 3987, 3988 };
	struct omcid_intent none;
	const struct omcid_pl_svc *s;
	memset(&none, 0, sizeof none);
	open_line(three, 3, three, 3, 4);
	(void)compile(&none);
	if (getenv("W998_SHOW"))
		SAY("%s\n", svc_doc_now());
	for (u16 i = 0; i < 3; i++) {
		s = svc_by((u16)(i + 1u));
		expect(s && !strcmp(s->delivered, "yes") && s->nus == 1 && s->us[0].router_vid == three[i] &&
		       s->us[0].olt_vid == three[i] && s->nds == 1 && s->ds[0].olt_vid == three[i] && s->ds[0].router_vid == three[i] &&
		       strstr(s->why, "no VLAN operation at the router point"),
		       "g6: a transparent router point: each port's own VID both ways, yes");
	}
	expect(omcid_place_map()->nconf == 0 && omcid_overlay_count() == 0, "g6: nothing placed, no conflict");
	/* mutant: P's port admits only 307 */
	open_line(three, 1, three, 3, 4);
	(void)compile(&none);
	s = svc_by(0x0002);
	/* 3987 stays out: P's own port admits none of its VLANs (W1131: and the router's untagged frames are given no VLAN — the
	 * OLT set no VLAN operation at P, so they cross unchanged) */
	expect(s && !strcmp(s->delivered, "no") && s->nus == 0 && strstr(s->why, "no VLAN passes both its filter") &&
	       s->reason && !strcmp(s->reason, "no_vlan_match") && s->decision && !strcmp(s->decision, "not_delivered"),
	       "g6 mutant: P's port does not admit 3987 -> port 0x0002 no (reason no_vlan_match)");
	expect(omcid_place_map()->ut.source == OMCID_PL_UT_OLT && omcid_place_map()->ut.vid == OMCID_PL_VID_UNTAGGED &&
	       omcid_overlay_count() == 0, "g6 mutant: no VLAN operation at P -> untagged frames cross unchanged, nothing placed (W1131)");
	expect(svc_by(0x0001) && !strcmp(svc_by(0x0001)->delivered, "yes"), "g6 mutant: ... 307 still yes");
	/* mutant: no filter anywhere, one GEM port only (the other two filtered on VIDs nobody sends... none: remove them) */
	open_line(NULL, 0, three, 0, 4);
	(void)compile(&none);
	s = svc_by(0x0001);
	expect(s && !strcmp(s->delivered, "no") && strstr(s->why, "duplicate upstream"),
	       "g6 mutant: three unfiltered ports -> every VLAN reaches them all: a duplicate upstream, no");
	open_line(NULL, 0, three + 1, 0, 4);
	(void)mib_me_delete(&M, 47, 0x0002);
	(void)mib_me_delete(&M, 47, 0x0003);
	(void)compile(&none);
	s = svc_by(0x0001);
	expect(s && !strcmp(s->delivered, "yes") && s->nus == 2 && s->us[0].router_vid == OMCID_PL_VID_ANY &&
	       s->us[0].olt_vid == OMCID_PL_VID_ANY && s->us[1].router_vid == OMCID_PL_VID_UNTAGGED &&
	       s->us[1].olt_vid == OMCID_PL_VID_UNTAGGED && strstr(svc_doc_now(), "\"router_vid\":\"any\""),
	       "g6 mutant: one port and no filter -> any and untagged, yes");
	/* mutant: an OLT ME 171 at P (its default rows only) -> the rows decide: no row reaches the port */
	open_line(three, 3, three, 3, 4);
	expect(ev171(0x0101, 2, 0x0101) == 0, "g6 mutant: P's ME 171");
	(void)compile(&none);
	s = svc_by(0x0001);
	expect(s && !strstr(s->why, "no VLAN operation") && strstr(s->why, "default rule") && s->nus == 1 &&
	       s->us[0].router_vid == 307 && s->us[0].olt_vid == 307,
	       "g6 mutant: a ME 171 at P -> not transparent: its default rule decides (G7)");
}
OMCID_UTEST(t_svc_open);

/* G7: P's default rule for single-tagged frames PASSES them (tester2 / Daniil's row f8000000e8000000000f0000000f0000, which
 * the OLT writes before its untagged -> 2007 row): a router frame tagged with a VID no other row takes crosses P unchanged.
 * Daniil's shape: the mapper port 0x1102 filters {2007, 300}, a second mapper port 0x1103 filters {300}; P's rows untagged ->
 * 2007 and the pass default. Upstream: u > 2007 and (G7) 2007 > 2007 — 300 left out (it reaches 0x1103 too); downstream only
 * 2007 > untagged (the untagged row's inverse takes 2007 back). Mutants: the default discards -> no G7 pair; the second port
 * gone -> 300 too; nothing filters -> "any"; an R6-bound port -> none behind its LOCAL ME 171; a broadcast port -> ds */
static void dflt_line(bool discard, bool second, bool nofilter)
{
	u16 f[2] = { 2007, 300 }, itp[8];
	u8 row[16], c[21];
	w995_line(f, nofilter ? 0 : 2, NULL);
	if (second) {
		mk_gem_pair(&C, &M, &K, 0x8005, 316, 7);
		for (u32 i = 0; i < 8; i++)
			itp[i] = 0x8005;
		memset(c, 0, sizeof c);
		d1pm_content(c, 0xffff, itp, 0, 0, 0);
		(void)olt(OMCI_ACT_CREATE, 130, 0x1103, c, 21);
		(void)port(0x1103, 0x0101, 3, 3, 0x1103);
		(void)filter84(0x1103, f + 1, 1, 0x10);
	}
	expect(ev171(0x0101, 2, 0x0101) == 0, "g7: P's ME 171");
	hexrow(discard ? "f8 00 00 00 e8 00 00 00 c0 0f 00 00 00 0f 00 00" : "f8 00 00 00 e8 00 00 00 00 0f 00 00 00 0f 00 00", row);
	expect(ev_row(0x0101, row) == 0, "g7: P's single-tagged default");
	hexrow("f8 00 00 00 f8 00 00 00 00 0f 00 00 00 00 3e bc", row);   /* Daniil 10-15 #504: untagged -> 2007, priority 0 */
	expect(ev_row(0x0101, row) == 0, "g7: P's untagged -> 2007");
}

static void t_svc_default(void)
{
	struct omcid_intent none;
	const struct omcid_pl_svc *s;
	memset(&none, 0, sizeof none);
	dflt_line(false, true, false);
	(void)compile(&none);
	if (getenv("W998_SHOW"))
		SAY("G7 %s\n", svc_doc_now());
	s = svc_by(0x1102);
	expect(s && !strcmp(s->delivered, "yes") && s->nus == 2 && s->us[0].router_vid == OMCID_PL_VID_UNTAGGED &&
	       s->us[0].olt_vid == 2007 && s->us[1].router_vid == 2007 && s->us[1].olt_vid == 2007 && s->nds == 1 &&
	       s->ds[0].olt_vid == 2007 && s->ds[0].router_vid == OMCID_PL_VID_UNTAGGED,
	       "g7: u > 2007 and 2007 > 2007 upstream (300 is ambiguous), 2007 > untagged downstream");
	expect(svc_by(0x1103) && svc_by(0x1103)->nus == 0, "g7: 300 reaches two ports -> neither gets it from the default");
	dflt_line(true, true, false);
	(void)compile(&none);
	s = svc_by(0x1102);
	expect(s && s->nus == 1 && s->us[0].router_vid == OMCID_PL_VID_UNTAGGED, "g7 mutant: the default discards -> u > 2007 only");
	dflt_line(false, false, false);
	(void)compile(&none);
	s = svc_by(0x1102);
	expect(s && s->nus == 3 && s->us[2].router_vid == 300 && s->us[2].olt_vid == 300 && s->nds == 2,
	       "g7 mutant: one port -> 300 > 300 too, both ways");
	dflt_line(false, false, true);
	(void)compile(&none);
	s = svc_by(0x1102);
	expect(s && s->nus == 2 && s->us[1].router_vid == OMCID_PL_VID_ANY && s->us[1].olt_vid == OMCID_PL_VID_ANY &&
	       !strcmp(s->delivered, "yes"), "g7 mutant: nothing filters -> any > any (the bridge's one unicast port)");
	/* a broadcast port beside it, no filter: downstream every tagged VID the rows do not take back */
	dflt_line(false, false, false);
	mk_gem_pair(&C, &M, &K, 0x8009, 4094, 9);
	me_set(266, 0x8009, 2, 6);
	(void)port(0x110b, 0x0101, 11, 5, 0x8009);
	(void)compile(&none);
	s = svc_by(0x110b);
	expect(s && s->nus == 0 && s->nds == 2 && s->ds[0].olt_vid == 2007 && s->ds[0].router_vid == OMCID_PL_VID_UNTAGGED &&
	       s->ds[1].olt_vid == OMCID_PL_VID_ANY && s->ds[1].router_vid == OMCID_PL_VID_ANY && !strcmp(s->delivered, "yes"),
	       "g7: a broadcast port with no filter -> ds 2007 > untagged (the row) and any > any (the default), yes");
	/* R6: the port R6 binds (its LOCAL ME 171 discards every other frame) gets nothing from P's default */
	{
		u16 f2[2] = { 724, 99 };
		u8 c[27];
		r6_line(2, true);
		memset(c, 0, sizeof c);
		set_be16(c, 0xa000);
		for (u32 i = 0; i < 2; i++)
			set_be16(c + 2 + 2 * i, f2[i]);
		c[2 + 24] = 2;
		(void)olt(OMCI_ACT_SET, 84, 0x1102, c, 2 + 24 + 1);
		(void)compile(&none);
		s = svc_by(0x1102);
		expect(s && (s->rules & (1u << 5)) && s->nus == 1 && s->us[0].router_vid == 10,
		       "g7: the R6-bound port's own VID 99 is not passed by P's default (its LOCAL ME 171 drops it)");
	}
}
OMCID_UTEST(t_svc_default);

/* G11 (a) + (b): a ME 78 holds the router point's VLAN operation (Micallan-stable: the replay's body is all zero — DATA,
 * corpus run ioctl.log `be85440a004e0101` + zeros; the OLT's own body is unrecorded, G11 (c) stays open). Modes decoded as
 * its handler realises them; P's own bridge port and the GEM port see the TREATED frame (G.988 9.3.12: tagging farther from
 * the bridge than filtering) */
static u8 me78(u16 inst, u8 us, u16 tci, u8 ds, u8 assoc, u16 ptr)
{
	u8 c[7] = { us, (u8)(tci >> 8), (u8)tci, ds, assoc, (u8)(ptr >> 8), (u8)ptr };
	return olt(OMCI_ACT_CREATE, 78, inst, c, 7);
}

static void t_svc_me78(void)
{
	static const u16 three[3] = { 307, 3987, 3988 };
	struct omcid_intent none;
	const struct omcid_pl_svc *s;
	memset(&none, 0, sizeof none);
	/* the replay's zero body: association 0 (the PPTP of its own id, 0x0101 = P), both modes "as is" */
	open_line(three, 3, three, 3, 4);
	expect(me78(0x0101, 0, 0, 0, 0, 0) == 0, "g11: ME 78 0x0101 (the replay's zero body) accepted");
	(void)compile(&none);
	if (getenv("W998_SHOW"))
		SAY("G11 %s\n", svc_doc_now());
	for (u16 i = 0; i < 3; i++) {
		s = svc_by((u16)(i + 1u));
		expect(s && !strcmp(s->delivered, "yes") && s->nus == 1 && s->us[0].router_vid == three[i] &&
		       s->us[0].olt_vid == three[i] && s->nds == 1 && s->ds[0].router_vid == three[i] &&
		       strstr(s->why, "ME 78 0x0101") && strstr(s->why, "frames pass as sent"),
		       "g11: modes 0 / 0 -> each port's own VID unchanged both ways, yes, the why names ME 78");
	}
	expect(omcid_place_map()->nconf == 0, "g11: no conflict (no local intent)");
	/* upstream 1 (tag / overwrite with VID 3987, priority 5), downstream 1 (strip): only the 3987 port carries it */
	open_line(three, 3, three, 3, 4);
	expect(me78(0x0101, 1, (u16)(5u << 13 | 3987u), 1, 10, 0x0101) == 0, "g11: ME 78 tagging with 3987");
	(void)compile(&none);
	s = svc_by(0x0002);
	expect(s && !strcmp(s->delivered, "yes") && s->nus == 2 && s->us[0].router_vid == OMCID_PL_VID_UNTAGGED &&
	       s->us[0].olt_vid == 3987 && s->us[0].pcp == 5 && s->us[1].router_vid == OMCID_PL_VID_ANY && s->us[1].olt_vid == 3987 &&
	       s->nds == 1 && s->ds[0].olt_vid == 3987 && s->ds[0].router_vid == OMCID_PL_VID_UNTAGGED &&
	       strstr(s->why, "tagged with VID 3987") && strstr(s->why, "outer tag removed"),
	       "g11: mode 1 / 1 -> untagged and any > 3987 (priority 5) up, 3987 > untagged down");
	s = svc_by(0x0001);
	expect(s && !strcmp(s->delivered, "no") && s->nus == 0 && strstr(s->why, "leaves no VLAN"),
	       "g11: ... the 307 port gets nothing: no");
	/* upstream 2 (add VID 307), downstream 0 */
	open_line(three, 3, three, 3, 4);
	expect(me78(0x0101, 2, 307, 0, 10, 0x0101) == 0, "g11: ME 78 adding 307");
	(void)compile(&none);
	s = svc_by(0x0001);
	expect(s && !strcmp(s->delivered, "yes") && s->nus == 1 && s->us[0].router_vid == OMCID_PL_VID_UNTAGGED &&
	       s->us[0].olt_vid == 307 && s->nds == 1 && s->ds[0].router_vid == 307 && strstr(s->why, "second tag"),
	       "g11: mode 2 / 0 -> untagged > 307 (a tagged frame double-tagged: said), 307 > 307 down");
	/* (b) P's own bridge port does not admit the treated VID -> no */
	open_line(three, 2, three, 3, 4);
	expect(me78(0x0101, 1, 3988, 1, 10, 0x0101) == 0, "g11 mutant: ME 78 tagging with 3988");
	(void)compile(&none);
	s = svc_by(0x0003);
	expect(s && !strcmp(s->delivered, "no"), "g11 mutant: P's bridge port {307, 3987} does not admit 3988 -> no");
	/* a ME 78 its handler binds elsewhere (association 10 by its OWN id 0x0102, no such PPTP: omcid's update misses the map
	 * and the Create is refused) -> P's slot is free: transparent (G6) */
	open_line(three, 3, three, 3, 4);
	/* (the class refuses it; the default policy answers it done, stored only — TASKS #689) */
	expect(me78(0x0102, 1, 3987, 1, 10, 0x0101) == 0 && !mib_me_find(&M, 78, 0x0102),
	       "g11 mutant: ME 78 0x0102 (association 10 -> 0x0101) not made (stored only)");
	(void)compile(&none);
	s = svc_by(0x0001);
	expect(s && !strcmp(s->delivered, "yes") && strstr(s->why, "no VLAN operation"), "g11 mutant: ... P stays transparent");
}
OMCID_UTEST(t_svc_me78);

/* G5: the placement reader honours ME 84's forward operation from the driver path's own table (omcid_tf_op_mask). The table
 * words are re-read here from stock2's .rodata as omcid_api_vlan.c cites it (@0x48fc24 for OMCC versions with bit 0x380,
 * @0x48fcac for the others), not from the code under test */
static u8 set84_op(u16 inst, u8 op)
{
	u8 c[3] = { 0x40, 0x00, op };
	return olt(OMCI_ACT_SET, 84, inst, c, 3);
}

static void t_place_tf_op(void)
{
	struct omcid_intent none;
	static const u16 three[3] = { 307, 3987, 3988 };
	const struct omcid_pl_svc *s;
	u8 fl;
	memset(&none, 0, sizeof none);
	expect(omcid_tf_op_mask(0x10, 0x80, &fl) == 0x0fff && fl == 0x38 && omcid_tf_op_mask(0x10, 0x01, &fl) == 0x0fff && fl == 0x30,
	       "g5: op 0x10 -> mask 0x0fff, flags 0x38 (bit 0x380 set) / 0x30 (not)");
	expect(omcid_tf_op_mask(0x07, 0x80, &fl) == 0xe000 && fl == 0x3c && omcid_tf_op_mask(0x01, 0x80, &fl) == 0 && fl == 0x5c &&
	       omcid_tf_op_mask(0x00, 0x80, &fl) == 0 && fl == 0xa4 && omcid_tf_op_mask(40, 0x80, NULL) == 0,
	       "g5: op 0x07 -> priority only; 0x01 -> mask 0, tagged dropped; 0x00 -> mask 0, everything passes; op 40 -> as op 0");
	/* R6's takers: MEO's two mapper ports both list 724 — but the second's op 0x01 drops tagged frames -> 724 reaches one
	 * port: nothing placed (before G5 the list alone made it two: R6 placed) */
	r6_line(2, true);
	expect(set84_op(0x1103, 0x01) == 0, "g5: port 0x1103's forward operation 0x01");
	expect(compile(&none) == 0 && omcid_overlay_count() == 0, "g5: op 0x01 drops 724 at 0x1103 -> one taker, R6 not placed");
	r6_line(2, true);
	expect(set84_op(0x1103, 0x10) == 0, "g5 control: op 0x10");
	expect(compile(&none) > 0 && omcid_overlay_count() > 0, "g5 control: op 0x10 -> two takers, R6 placed");
	/* a priority-only op (0x07) takes every VID: the anime4000 shape (the second port lists 12, not 724) becomes two takers */
	r6_line(2, false);
	expect(compile(&none) >= 0 && ov_rule_n(6) == 0, "g5: 12 at 0x1103 under op 0x10 -> one taker, no R6 entry");
	r6_line(2, false);
	expect(set84_op(0x1103, 0x07) == 0, "g5: port 0x1103's forward operation 0x07 (priority only)");
	expect(compile(&none) > 0 && omcid_overlay_count() > 0, "g5: op 0x07 -> 0x1103 takes every VID -> two takers, R6 placed");
	/* ... and with priority entries only (VID 0, priority 5: G.988's user-priority filtering) the list names no VID at all */
	r6_line(2, false);
	{
		u8 c[27];
		memset(c, 0, sizeof c);
		set_be16(c, 0xa000);
		set_be16(c + 2, 0xa000);   /* TCI: priority 5, VID 0 */
		c[26] = 1;
		expect(olt(OMCI_ACT_SET, 84, 0x1103, c, 27) == 0 && set84_op(0x1103, 0x07) == 0,
		       "g5: port 0x1103 lists priority 5 only, op 0x07");
	}
	expect(compile(&none) > 0 && omcid_overlay_count() > 0, "g5: a priority-only filter takes every VID -> R6 placed");
	/* negative filtering (op 0x05: a listed VID is discarded, the others pass): the second port listing 724 does NOT take it */
	r6_line(2, true);
	expect(set84_op(0x1103, 0x05) == 0, "g5: port 0x1103's forward operation 0x05 (negative filtering)");
	expect(compile(&none) == 0 && omcid_overlay_count() == 0, "g5: op 0x05 discards 724 at 0x1103 -> one taker, nothing placed");
	/* untagged frames: flag 2. Op 0x03 (positive VID filtering, untagged frames forwarded) on every port of Micallan's shape
	 * with no VLAN operation -> each service carries untagged both ways too; op 0x04 (untagged discarded) does not */
	open_line(three, 3, three, 3, 0x03);
	(void)compile(&none);
	s = svc_by(0x0001);
	expect(s && s->nus == 2 && s->us[1].router_vid == OMCID_PL_VID_UNTAGGED && !strcmp(s->delivered, "no") &&
	       strstr(s->why, "untagged frames also reach"),
	       "g5: op 0x03 passes untagged frames on all three ports -> untagged both ways, a duplicate upstream: no");
	open_line(three, 3, three, 3, 0x04);
	(void)compile(&none);
	s = svc_by(0x0001);
	expect(s && s->nus == 1 && !strcmp(s->delivered, "yes"), "g5 control: op 0x04 discards untagged frames -> 307 only, yes");
}
OMCID_UTEST(t_place_tf_op);

/* G10: rows that filter on an Ethertype (sudo CIG 10-24: untagged IPoE / PPPoE / ARP / IPv6 frames each get VID 100, priority
 * from DSCP) are one entry each, `ethertype` naming the filter; an entry whose row does not filter on one has no member.
 * TASKS #703: + an EAPOL (code 5, G.988 3/2020) row, named `eapol`. Mutant: one Ethertype row only -> one such entry */
static void t_svc_ethertype(void)
{
	static const char *const nm[5] = { "\"ethertype\":\"ipv4\"", "\"ethertype\":\"pppoe\"", "\"ethertype\":\"arp\"",
					   "\"ethertype\":\"ipv6\"", "\"ethertype\":\"eapol\"" };
	struct omcid_intent none;
	const struct omcid_pl_svc *s;
	const char *doc;
	u16 v100 = 100;
	u8 row[16];
	memset(&none, 0, sizeof none);
	hexrow("f8 00 00 00 f0 32 50 01 00 2f 00 00 00 0a 03 22", row);
	w995_line(&v100, 1, row);
	for (u8 e = 2; e <= 5; e++) {
		row[7] = e;
		expect(ev_row(0x0101, row) == 0, "g10: P's Ethertype row");
	}
	(void)compile(&none);
	doc = svc_doc_now();
	if (getenv("W998_SHOW"))
		SAY("G10 %s\n", doc);
	s = svc_by(0x1102);
	{
		u8 n = 0;
		for (u8 k = 0; s && k < s->nus; k++)
			if (s->us[k].router_vid == OMCID_PL_VID_UNTAGGED && s->us[k].olt_vid == 100 && s->us[k].ety >= 1 && s->us[k].ety <= 5)
				n++;
		expect(s && n == 5 && !strcmp(s->delivered, "yes"), "g10: five entries untagged > 100, one per Ethertype, yes");
	}
	for (u32 i = 0; i < 5; i++)
		expect(strstr(doc, nm[i]) != NULL, "g10: the document names each Ethertype");
	expect(strstr(doc, "{\"router_vid\":100,\"olt_vid\":100,\"pcp\":null}") != NULL,
	       "g10: an entry whose row filters on no Ethertype carries no member");
	svc_doc_write("service_map.ethertype.json", doc);   /* status_check.py validates the member (test-status-json) */
	hexrow("f8 00 00 00 f0 32 50 02 00 2f 00 00 00 0a 03 22", row);
	w995_line(&v100, 1, row);
	(void)compile(&none);
	s = svc_by(0x1102);
	expect(s && s->us[0].ety == 2 && strstr(svc_doc_now(), nm[1]) && !strstr(svc_doc_now(), nm[0]),
	       "g10 mutant: one PPPoE row -> one pppoe entry");
}
OMCID_UTEST(t_svc_ethertype);

/* W1010: where each local setting stands — `placed` = IN FORCE (the handler's row), its `why`, and `carried` (a service of
 * the OLT passes the VID it sends); the LOCAL ME 171's untagged default with and without a PVID; the parse's refusals */
static void t_place_local_state(void)
{
	struct omcid_intent in;
	struct omcid_ev_rowinfo ri;
	u8 row[16], pass[16];
	const struct omcid_pl_map *m;
	u16 f47[1] = { 47 }, f472007[2] = { 47, 2007 }, f474015[2] = { 47, 4015 };
	char many[200];
	hexrow("f8 00 00 00 f8 00 00 00 00 0f 00 00 00 0f 00 00", pass);
	/* A: tvlan alone where the OLT made no ME 171 at P: a LOCAL one, its untagged default PASSES (G.988 9.3.13), the pair in
	 * force and carried by the mapper port whose filter takes 47 */
	w995_line(f47, 1, NULL);
	(void)omcid_svc_intent_parse(NULL, "6:47", NULL, &in);
	(void)compile(&in);
	m = omcid_place_map();
	expect(omcid_ev_row_find(OMCID_OV_LOCAL_LO, pass, &ri) && !memcmp(ri.data, pass, 16),
	       "local: tvlan alone -> the LOCAL ME 171's untagged row passes (no PVID: untagged frames cross as before)");
	expect((m->tr_placed & 1u) && m->tr_st[0].carried == 1 && strstr(m->tr_st[0].why, "bp:0x1102") &&
	       strstr(svc_doc_now(), "\"placed\":true,\"why\":\"in force; service bp:0x1102 carries VLAN 47 to the OLT\","
				     "\"reason\":\"in_force\",\"carried\":\"yes\""),
	       "local: tvlan 6:47 in force, carried by bp:0x1102 (its filter takes 47), reason in_force");
	expect(strstr(svc_doc_now(), "\"mgmt_placed\":null,\"mgmt_why\":null,\"mgmt_reason\":null,\"refused\":[]") != NULL,
	       "local: no management VLAN -> mgmt_placed / mgmt_why / mgmt_reason null, nothing refused");
	/* a second compile with the same intent (an OLT burst, a reload): still in force — the module's own LOCAL ME 171 of the
	 * first compile holds the LAN's VLAN slot and must not read as the OLT's */
	(void)compile(&in);
	expect((m->tr_placed & 1u) && m->tr_st[0].carried == 1 && m->nconf == 0 &&
	       omcid_ev_row_find(OMCID_OV_LOCAL_LO, pass, &ri) && !memcmp(ri.data, pass, 16),
	       "local: compiled again -> still in force, no conflict (its own LOCAL ME 171 holds the slot)");
	(void)compile(&in);
	expect((m->tr_placed & 1u) && m->nconf == 0, "local: and a third time");
	/* mutant: the filter lacks 47 -> in force, carried no */
	w995_line(f472007 + 1, 1, NULL);
	(void)compile(&in);
	expect((m->tr_placed & 1u) && m->tr_st[0].carried == 0 && strstr(m->tr_st[0].why, "no service of the OLT carries VLAN 47") &&
	       strstr(svc_doc_now(), "\"reason\":\"not_carried\",\"carried\":\"no\""),
	       "local mutant: the only ANI filter {2007} lacks 47 -> carried no, reason not_carried");
	/* B: a PVID too -> its row replaces the untagged default (the PVID rule applies), and is judged on its own VID */
	w995_line(f47, 1, NULL);
	(void)omcid_svc_intent_parse("2007", "6:47", NULL, &in);
	(void)compile(&in);
	vi_row_untag(2007, row);
	expect(omcid_ev_row_find(OMCID_OV_LOCAL_LO, pass, &ri) && !memcmp(ri.data, row, 16),
	       "local: PVID 2007 set -> the untagged row is the PVID's (tag 2007)");
	expect(m->untag_placed && m->untag_st.carried == 0 && (m->tr_placed & 1u) && m->tr_st[0].carried == 1,
	       "local: PVID 2007 in force but no filter takes 2007 (carried no); tvlan 6:47 carried");
	w995_line(f472007, 2, NULL);
	(void)compile(&in);
	expect(m->untag_placed && m->untag_st.carried == 1, "local mutant: the filter {47, 2007} -> the PVID carried");
	/* C: two pairs with the same router VLAN: the later one is in force, the earlier one says so */
	w995_line(f472007, 2, NULL);
	(void)omcid_svc_intent_parse(NULL, "6:47,6:2007", NULL, &in);
	(void)compile(&in);
	expect(!(m->tr_placed & 1u) && (m->tr_placed & 2u) && m->tr_st[0].carried == -1 && strstr(m->tr_st[0].why, "pair 2") &&
	       m->tr_st[1].carried == 1 && m->tr_st[0].reason && !strcmp(m->tr_st[0].reason, OMCID_PL_R_PAIR_REPLACED),
	       "local: 6:47 then 6:2007 -> pair 1 not in force (pair 2 replaces it, reason pair_replaced), pair 2 carried");
	/* D: the OLT runs P's VLAN operation with ME 78 -> TASKS #730 (2): both merged into its table, in force, judged as any */
	w995_line(f47, 1, NULL);
	expect(me78(0x0101, 0, 0, 0, 10, 0x0101) == 0, "local: ME 78 at P (association 10 -> PPTP 0x0101)");
	(void)omcid_svc_intent_parse("2007", "6:47", NULL, &in);
	(void)compile(&in);
	expect(m->untag_placed && (m->tr_placed & 1u) && m->untag_st.carried == 0 && m->tr_st[0].carried == 1 &&
	       !strcmp(m->tr_st[0].reason, OMCID_PL_R_IN_FORCE) && !strcmp(m->untag_st.reason, OMCID_PL_R_NOT_CARRIED),
	       "local: ME 78 at P -> PVID and pair merged into its table: in force, 6:47 carried, 2007 not (no filter takes it)");
	expect(rowget(&K, OMCID_GPE_TBL_LAN_PORT, 0, LP_EXT_VLAN_ENABLE_EGRESS) == 1 &&
	       rowget(&K, OMCID_GPE_TBL_LAN_PORT, 0, LP_EXT_VLAN_ENABLE_INGRESS) == 1,
	       "local: the ME 78's modes are 0 / 0 (it programs no set): the LAN port's sets enabled for the owner's rows");
	/* E: no bridge yet -> waiting */
	fix(false);
	(void)omcid_svc_intent_parse(NULL, "6:47", "4015", &in);
	(void)compile(&in);
	expect(!(m->tr_placed & 1u) && strstr(m->tr_st[0].why, "waiting") && !m->mgmt_placed && strstr(m->mgmt_st.why, "waiting") &&
	       strstr(svc_doc_now(), "\"mgmt_placed\":false,\"mgmt_why\":\"waiting:") &&
	       strstr(svc_doc_now(), "\"reason\":\"no_bridge\"") && strstr(svc_doc_now(), "\"mgmt_reason\":\"no_bridge\""),
	       "local: no bridge -> both waiting, said, reason no_bridge");
	/* F: the management VLAN placed: carried / not carried in plain words */
	w995_line(f47, 1, NULL);
	(void)omcid_svc_intent_parse(NULL, NULL, "4015", &in);
	(void)compile(&in);
	expect(m->mgmt_placed && m->mgmt_delivered == 0 && strstr(m->mgmt_st.why, "no service of the OLT carries VLAN 4015"),
	       "local: mgmt 4015 in force, the filter {47} lacks it -> why says so");
	expect(strstr(svc_doc_now(), "\"mgmt_reason\":\"not_carried\"") != NULL, "local: ... mgmt_reason not_carried");
	w995_line(f474015, 2, NULL);
	(void)compile(&in);
	expect(m->mgmt_placed && m->mgmt_delivered == 1 && strstr(m->mgmt_st.why, "in force; a port towards the OLT") &&
	       strstr(svc_doc_now(), "\"mgmt_placed\":true,\"mgmt_why\":\"in force;") &&
	       strstr(svc_doc_now(), "\"mgmt_reason\":\"in_force\""), "local mutant: {47, 4015} -> carried, said, mgmt_reason in_force");
	/* G: the parse's refusals reach the document: a 17th pair (the first 16 kept), a bad PVID, a bad management VLAN */
	many[0] = 0;
	for (u32 i = 1; i <= 17; i++)
		snprintf(many + strlen(many), sizeof many - strlen(many), "%s%u:%u", i > 1 ? "," : "", (unsigned)i, (unsigned)(i + 100u));
	expect(omcid_svc_intent_parse("x1", many, "0", &in) < 0 && in.n_tr == 16 && in.n_ref == 3 &&
	       !strcmp(in.ref[1].opt, "tvlan") && !strcmp(in.ref[1].text, "17:117") && strstr(in.ref[1].why, "more than 16") &&
	       !strcmp(in.ref[0].opt, "uvlan") && !strcmp(in.ref[2].opt, "mgmt_vlan"),
	       "local: 17 pairs -> 16 kept, the 17th refused and said; PVID 'x1' and management VLAN 0 refused and said");
	w995_line(f47, 1, NULL);
	(void)compile(&in);
	expect(strstr(svc_doc_now(), "\"refused\":[{\"option\":\"uvlan\",\"text\":\"x1\"") &&
	       strstr(svc_doc_now(), "{\"option\":\"tvlan\",\"text\":\"17:117\",\"why\":\"more than 16 pairs"),
	       "local: refused[] in the document");
	(void)omcid_svc_intent_parse(NULL, "6:47", NULL, &in);
	(void)compile(&in);
	svc_doc_write("local_state.json", svc_doc_now());
}
OMCID_UTEST(t_place_local_state);

/* TASKS #730 (W1147): the Huawei OLTs' ME 78 — DATA: Laz's r677 consent report (tester_logs/2026-11-06_r677_laz
 * run-omci_trace:730-735) Create ME 78 0x0101 US mode 15, TCI 1, DS mode 15, association 0, pointer 0; Micallan's r674 and Laz's
 * r674 recordings the same bytes; thaad's r674 Create masked, answered 3 (parameter error) there. Modes G.988 9.3.12 does not
 * define: the class refuses it (attribute 1 in 0..2, 3 in 0..1, stock2's value table), the default policy answers it done and
 * STORES it (the OLT reads back what it set), the driver hears nothing — the router port's VLAN handling slot stays free and the
 * owner's PVID and pair are placed. A G.988-valid ME 78 at the same point (the corpus replay's zero body: modes "as is",
 * association 0 = the PPTP of its own id) IS realised and holds the slot: the owner's settings stay not in force,
 * reason lan_slot_held — today's behaviour, unchanged (the owner over a real ME 78 is TASKS #730's open design) */
static void t_place_me78_undefined_modes(void)
{
	struct omcid_intent in;
	const struct omcid_pl_map *m = omcid_place_map();
	u16 f47[1] = { 47 }, f472007[2] = { 47, 2007 };
	u8 v[2];
	u32 n0, key = 0;
	w995_line(f472007, 2, NULL);
	n0 = g_issued;
	expect(me78(0x0101, 15, 1, 15, 0, 0) == 0, "me78 undefined: the Huawei OLT's ME 78 (modes 15 / 15) answered done");
	expect(g_issued == n0 && !mib_me_find(&M, 78, 0x0101) && omcid_accept_kind(78, 0x0101, NULL) == 1,
	       "me78 undefined: stored only — not in the MIB, no driver request");
	expect(olt_get(78, 0x0101, 1, v, 1) == 0 && v[0] == 15 && olt_get(78, 0x0101, 3, v, 1) == 0 && v[0] == 15 &&
	       olt_get(78, 0x0101, 2, v, 2) == 0 && v[0] == 0 && v[1] == 1,
	       "me78 undefined: the OLT reads back what it set (US 15, TCI 1, DS 15)");
	expect(!omcid_ev_lan_held(0, &key), "me78 undefined: LAN 0's VLAN handling slot is free");
	(void)omcid_svc_intent_parse("2007", "6:47", NULL, &in);
	(void)compile(&in);
	expect(m->untag_placed && (m->tr_placed & 1u) && m->untag_st.carried == 1 && m->tr_st[0].carried == 1 &&
	       !strcmp(m->untag_st.reason, OMCID_PL_R_IN_FORCE) && !strcmp(m->tr_st[0].reason, OMCID_PL_R_IN_FORCE) &&
	       omcid_ev_lan_held(0, &key) && key / 65536u == 171u && omcid_overlay_is_local(171, (u16)(key % 65536u)),
	       "me78 undefined: uvlan 2007 + tvlan 6:47 placed and carried; the slot is the module's own LOCAL ME 171's");
	(void)compile(&in);
	expect(m->untag_placed && (m->tr_placed & 1u) && m->nconf == 0, "me78 undefined: compiled again -> still in force");
	/* the same point with a G.988-valid ME 78: realised, it holds the slot -> TASKS #730 (2): the owner's settings join its
	 * table (association 0, G.988's implicit one: the slot it holds says it runs P) */
	w995_line(f47, 1, NULL);
	n0 = g_issued;
	expect(me78(0x0101, 0, 0, 0, 0, 0) == 0 && mib_me_find(&M, 78, 0x0101) && g_issued > n0 &&
	       omcid_ev_lan_held(0, &key) && key / 65536u == 78u,
	       "me78 valid: the zero body (modes as is, association 0) made and realised: it holds LAN 0's slot");
	(void)compile(&in);
	expect(m->untag_placed && (m->tr_placed & 1u) && omcid_ev_lan_held(0, &key) && key / 65536u == 78u &&
	       !strcmp(m->tr_st[0].reason, OMCID_PL_R_IN_FORCE), "me78 valid: uvlan / tvlan merged into its table, in force");
	/* a slot key whose ME is no longer in the MIB (a refused ME 78 of the OLT's leaves its key: Micallan 10-28) -> no table to
	 * merge into: not in force, reason lan_slot_held */
	expect(olt(OMCI_ACT_DELETE, 78, 0x0101, NULL, 0) == 0, "me78 valid: the OLT deletes it");
	expect(omci_api_vlan_tagging_operation_conf_data_update(&C, 0x0303, 0, 0, 0, 3, 0x0101) == 0 && omcid_ev_lan_held(0, &key) &&
	       key == 0x004e0303u && !mib_me_find(&M, 78, 0x0303), "me78 valid: LAN 0's slot held by the key of a ME 78 the MIB lacks");
	(void)compile(&in);
	expect(!m->untag_placed && !(m->tr_placed & 1u) && !strcmp(m->untag_st.reason, OMCID_PL_R_LAN_SLOT_HELD) &&
	       !strcmp(m->tr_st[0].reason, OMCID_PL_R_LAN_SLOT_HELD) && strstr(m->untag_st.why, "already taken by ME 78 0x0303") &&
	       strstr(svc_doc_now(), "\"placed\":false,\"why\":\"not in force: the VLAN handling of the router's port (LAN 0) is "
				     "already taken by ME 78 0x0303 of the OLT's\",\"reason\":\"lan_slot_held\",\"carried\":null"),
	       "me78 valid: its key left without its ME -> uvlan / tvlan not in force, reason lan_slot_held");
}
OMCID_UTEST(t_place_me78_undefined_modes);

/* TASKS #730 (2) (W1160) OMCID-FIX(me78 merge): ONE table for a router port the OLT runs with a real ME 78 (US mode 1 TCI 100 =
 * every frame tagged 100, DS mode 1 = the tag stripped). Properties, not encodings: the merged sets END with the ME 78's own
 * rules byte for byte (as its handler makes them alone), the owner's rules come FIRST (tvlan 6:47's router VID 6 in a head rule's
 * outer filter), the LAN port's sets are those entries; an OLT Set of the ME 78 rebuilds the same table (the owner's rows off
 * and back: never ORed into by stock2's builders); the choice taken away leaves the ME 78's rules alone. Mutants: no merge
 * named -> the ME 78 alone (cli_mutants me78_merge_*) */
static void ev_rules(u32 idx, u16 *num, u32 rule[][2], u32 treat[][2])
{
	u32 w[2];
	memcpy(num, g_ev[idx] + 16u + 1024u, 2);
	for (u32 i = 0; i < OMCID_EXT_VLAN_RULES; i++) {
		memcpy(w, g_ev[idx] + 16u + i * 8u, 8);
		rule[i][0] = w[0];
		rule[i][1] = w[1];
		memcpy(w, g_ev[idx] + 16u + 512u + i * 8u, 8);
		treat[i][0] = w[0];
		treat[i][1] = w[1];
	}
}

static void t_place_me78_merge(void)
{
	struct omcid_intent none, in;
	const struct omcid_pl_map *m = omcid_place_map();
	u16 f47[2] = { 47, 100 };
	static u32 r0[64][2], t0[64][2], r1[64][2], t1[64][2], d0r[64][2], d0t[64][2];
	u16 n0, n1, d0;
	u32 us = 0, ds = 0, nr = 0;
	int rc = -1;
	bool head6 = false;
	memset(&none, 0, sizeof none);
	w995_line(f47, 2, NULL);
	expect(me78(0x0101, 1, 100, 1, 10, 0x0101) == 0, "me78 merge: the OLT's ME 78 (tag 100 up, strip down) on P");
	(void)compile(&none);
	expect(omci_api_ext_vlan_idx_get(&C, 0x004e0101u, 0, &us) == 0 && omci_api_ext_vlan_idx_get(&C, 0x004e0101u, 1, &ds) == 0,
	       "me78 merge: its US and DS sets");
	ev_rules(us, &n0, r0, t0);
	ev_rules(ds, &d0, d0r, d0t);
	expect(n0 == 1 && d0 == 3 && !omcid_me78_merged(0x0101, &nr, &rc), "me78 merge: alone, its own 1 / 3 rules, no merge");
	(void)omcid_svc_intent_parse("2007", "6:47", NULL, &in);
	(void)compile(&in);
	ev_rules(us, &n1, r1, t1);
	expect(omcid_me78_merged(0x0101, &nr, &rc) && rc == 0 && nr == 2 && n1 > n0 &&
	       !memcmp(r1[n1 - n0], r0[0], 8) && !memcmp(t1[n1 - n0], t0[0], 8),
	       "me78 merge: the US set ends with the ME 78's own rule, byte for byte, the owner's rules before it");
	for (u32 i = 0; i < (u32)(n1 - n0); i++)
		head6 |= ((r1[i][0] >> 13) & 0xfffu) == 6u && ((r1[i][0] >> 12) & 1u);
	expect(head6, "me78 merge: a head rule filters the router's VLAN 6 (tvlan 6:47)");
	{
		u16 dn;
		static u32 dr[64][2], dt[64][2];
		ev_rules(ds, &dn, dr, dt);
		expect(dn > d0 && !memcmp(dr[dn - d0], d0r[0], 8 * 3) && !memcmp(dt[dn - d0], d0t[0], 8 * 3),
		       "me78 merge: the DS set ends with the ME 78's three strip rules, the owner's inverse rows before them");
	}
	expect(m->untag_placed && (m->tr_placed & 1u) && !mib_me_find(&M, 171, OMCID_OV_LOCAL_LO),
	       "me78 merge: uvlan and tvlan in force, no ME 171 of the module's");
	{
		const struct omcid_pl_svc *s = svc_by(0x1102);
		bool p6 = false;
		for (u8 k = 0; s && k < s->nus; k++)
			p6 |= s->us[k].router_vid == 6 && s->us[k].olt_vid == 47;
		expect(s && p6 && !strcmp(s->decision, "owner_override"), "me78 merge: the service's pair 6 -> 47, the owner's");
	}
	/* an OLT Set of the ME 78 (its TCI 100 -> 200): the owner's head rules as they were, the ME 78's own rule rebuilt (stock2's
	 * builders OR into rules 0..n-1: the owner's rows must be off the head while they run) */
	{
		u8 c[4] = { 0x40, 0, 0, 200 };   /* attr 2 := TCI 200 */
		u16 n2;
		static u32 r2[64][2], t2[64][2];
		expect(olt(OMCI_ACT_SET, 78, 0x0101, c, 4) == 0, "me78 merge: the OLT sets its ME 78's TCI to 200");
		ev_rules(us, &n2, r2, t2);
		expect(n2 == n1 && !memcmp(r2, r1, 8u * (u32)(n1 - n0)) && !memcmp(t2, t1, 8u * (u32)(n1 - n0)) &&
		       ((t2[n1 - n0][1] >> 4) & 0xfffu) == 200u && !memcmp(r2[n1 - n0], r0[0], 8),
		       "me78 merge: after the OLT's Set the owner's rules are as they were, the ME 78's rule tags 200");
	}
	/* the choice taken away: the ME 78's rules alone again */
	(void)compile(&none);
	{
		u16 n3;
		static u32 r3[64][2], t3[64][2];
		ev_rules(us, &n3, r3, t3);
		expect(n3 == n0 && ((t3[0][1] >> 4) & 0xfffu) == 200u && !omcid_me78_merged(0x0101, &nr, &rc),
		       "me78 merge mutant: unset -> the ME 78's own rule alone, no merge");
	}
}
OMCID_UTEST(t_place_me78_merge);

/* ============================================================ W1035: the r671 review of the overlay (W1030 F1-F4, F6) */
/* one of P's rows on MEO's R6 line: VID `vid` (inner priority 8, TPID 5) -> 724 with priority from the inner tag, padding pad */
static void r6_row_vid(u16 vid, u8 pad, u8 row[16])
{
	u32 w = 0x80000000u | ((u32)vid << 15) | (5u << 12);
	hexrow("f8 00 00 00 80 05 50 00 40 2f 00 00 00 08 16 a2", row);
	row[4] = (u8)(w >> 24);
	row[5] = (u8)(w >> 16);
	row[6] = (u8)(w >> 8);
	row[7] = (u8)w;
	row[8] = (u8)(0x40 | ((pad >> 4) & 0x3f));
	row[9] = (u8)(((pad & 0xf) << 4) | 0x0f);
}

static bool f84_has(u16 inst, u16 vid)
{
	const struct me *f = mib_me_find(&M, 84, inst);
	for (u8 i = 0; f && i < f->data[25] && i < 12; i++)
		if ((get_be16(f->data + 2 * i) & 0x0fff) == vid)
			return true;
	return false;
}

/* the LOCAL ME 171s with association 1 on mapper `pm`: how many, the first one's id in *id */
static u32 r6_locals_on(u16 pm, u16 *id)
{
	u32 n = 0;
	for (u32 i = 0; i < omcid_overlay_count(); i++) {
		const struct omcid_ov *e = omcid_overlay_at(i);
		const struct me *ev = e->op == OMCID_OV_LOCAL && e->cls == 171 ? mib_me_find(&M, 171, e->inst) : NULL;
		if (ev && ev->data[0] == 1 && get_be16(ev->data + 24) == pm) {
			if (!n && id)
				*id = e->inst;
			n++;
		}
	}
	return n;
}

/* F1: two of P's rows name ONE port (VID 10 -> 724 and VID 11 -> 724, padding 2): the port's filter admits both kept VIDs and
 * ONE LOCAL ME 171 on its mapper translates both; a second compile writes nothing. Before the fix the filter list was built from
 * the OLT's alone for each row (the port admitted VID 11 only) and each row had its own LOCAL ME 171 on the mapper (the GEM
 * ports bound to the second, whose DISCARD defaults dropped VID 10) */
static void t_place_r6_one_port(void)
{
	struct omcid_intent none;
	struct omcid_ev_rowinfo ri;
	u8 row10[16], row11[16], v[24];
	u16 id = 0;
	u32 n0;
	memset(&none, 0, sizeof none);
	r6_line(2, true);
	r6_row_vid(11, 2, row11);
	expect(ev_row(0x0101, row11) == 0, "w1035 r6: P's second row, VID 11 -> 724, padding 2");
	expect(compile(&none) > 0, "w1035 r6: compiled");
	expect(f84_has(0x1102, 10) && f84_has(0x1102, 11) && f84_has(0x1102, 724) && mib_me_find(&M, 84, 0x1102)->data[25] == 3,
	       "w1035 r6: the port's filter admits 10, 11 and the OLT's 724 (count 3)");
	expect(r6_locals_on(0x1102, &id) == 1, "w1035 r6: ONE LOCAL ME 171 on the port's mapper");
	expect(ov_find(OMCID_OV_LOCAL, 171, id, 0) &&
	       !strcmp(ov_find(OMCID_OV_LOCAL, 171, id, 0)->note, "association 1 on p-mapper 0x1102: 2 translations, DISCARD defaults"),
	       "w1035 r6: ... its note counts both translations");
	r6_row_vid(10, 2, row10);
	expect(omcid_ev_row_find(id, row10, &ri) && !memcmp(ri.data, row10, 16) && omcid_ev_row_find(id, row11, &ri) &&
	       !memcmp(ri.data, row11, 16), "w1035 r6: ... translating both rows");
	expect(olt_get(84, 0x1102, 1, v, 24) == 0 && get_be16(v) == 724 && get_be16(v + 2) == 0,
	       "w1035 r6: the OLT reads its own filter {724}");
	n0 = g_issued;
	expect(compile(&none) > 0 && g_issued == n0, "w1035 r6: compiling again issues no driver request");
	/* mutant: the two rows on different ports (MEO's own shape) -> one LOCAL per mapper, each filter its row's VID */
	r6_line(2, true);
	r6_row_vid(11, 3, row11);
	(void)ev_row(0x0101, row11);
	(void)compile(&none);
	expect(r6_locals_on(0x1102, NULL) == 1 && r6_locals_on(0x1103, NULL) == 1 && f84_has(0x1102, 10) && !f84_has(0x1102, 11) &&
	       f84_has(0x1103, 11) && !f84_has(0x1103, 10), "w1035 r6 mutant: rows on two ports -> a LOCAL and a VID each");
}
OMCID_UTEST(t_place_r6_one_port);

/* the identity of a LOCAL instance: the OLT adds a row that sorts before P's R6 rows (their indices move up): each LOCAL ME 171
 * keeps its id and its mapper — the id came from the row's index, so a row's LOCAL took the id of the next row's (bound to the
 * other mapper: its create skipped, the translation landed on the wrong GEM ports) */
static void t_place_r6_ids_follow_mapper(void)
{
	struct omcid_intent none;
	u8 row[16];
	u16 a = 0, b = 0, a2 = 0, b2 = 0;
	memset(&none, 0, sizeof none);
	r6_line(2, true);
	r6_row_vid(12, 3, row);
	expect(ev_row(0x0101, row) == 0, "w1035 ids: P's row VID 12 -> 724 on port 3");
	(void)compile(&none);
	expect(r6_locals_on(0x1102, &a) == 1 && r6_locals_on(0x1103, &b) == 1 && a != b, "w1035 ids: a LOCAL per mapper");
	r6_row_vid(5, 0, row);   /* VID 5: sorts before both; padding 0 (not R6's) */
	expect(ev_row(0x0101, row) == 0, "w1035 ids: the OLT adds a row VID 5 (no padding)");
	(void)compile(&none);
	expect(r6_locals_on(0x1102, &a2) == 1 && r6_locals_on(0x1103, &b2) == 1, "w1035 ids: still one LOCAL on each mapper");
	expect(a2 == a && b2 == b, "w1035 ids: ... each with the id it had");
	{
		struct omcid_ev_rowinfo ri;
		u8 r10[16], r12[16];
		r6_row_vid(10, 2, r10);
		r6_row_vid(12, 3, r12);
		expect(omcid_ev_row_find(a2, r10, &ri) && !omcid_ev_row_find(a2, r12, &ri) && omcid_ev_row_find(b2, r12, &ri) &&
		       !omcid_ev_row_find(b2, r10, &ri), "w1035 ids: each mapper's LOCAL translates its own port's row only");
		/* the OLT deletes port 2's row: port 3's LOCAL keeps its id and its mapper, port 2's goes */
		{
			static const u8 d8[8] = { 0xc0, 0x0f, 0xff, 0xff, 0x00, 0x0f, 0xff, 0xff };
			u8 del[16];
			memcpy(del, r10, 8);
			memcpy(del + 8, d8, 8);
			expect(ev_row(0x0101, del) == 0, "w1035 ids: the OLT deletes its VID 10 row");
			(void)compile(&none);
			expect(r6_locals_on(0x1102, NULL) == 0 && r6_locals_on(0x1103, &b2) == 1 && b2 == b &&
			       omcid_ev_row_find(b2, r12, &ri), "w1035 ids: port 3's LOCAL stays itself, port 2's is gone");
		}
	}
}
OMCID_UTEST(t_place_r6_ids_follow_mapper);


/* F2: the driver refuses a re-write of attributes in force (the OLT moved P's row from VID 10 to 12; the filter write fails):
 * what the OLT reads stays its own (Get, upload, the next compile's view) and the entries stay in force with what me->data
 * holds, so the next compile writes again; the same for a refused undo. Before the fix the refused entries were dropped with
 * their shadows: the OLT read {10, 724} with count 1, and after the next compile {10, 724, 0} for good */
static void t_place_overlay_refused(void)
{
	static const u8 d8[8] = { 0xc0, 0x0f, 0xff, 0xff, 0x00, 0x0f, 0xff, 0xff };
	struct omcid_intent none;
	u8 row[16], del[16], v[24], n = 0;
	const struct omcid_ov *e;
	memset(&none, 0, sizeof none);
	r6_line(2, true);
	expect(compile(&none) > 0 && f84_has(0x1102, 10), "w1035 refused: R6 in force, the port admits {10, 724}");
	r6_row_vid(10, 2, row);
	memcpy(del, row, 8);
	memcpy(del + 8, d8, 8);
	expect(ev_row(0x0101, del) == 0, "w1035 refused: the OLT deletes its VID 10 row");
	r6_row_vid(12, 2, row);
	expect(ev_row(0x0101, row) == 0, "w1035 refused: ... and adds VID 12 -> 724 (ME 84 untouched)");
	g_fail_tf = true;
	expect(compile(&none) < 0, "w1035 refused: the compile's filter write is refused");
	expect(olt_get(84, 0x1102, 1, v, 24) == 0 && get_be16(v) == 724 && get_be16(v + 2) == 0,
	       "w1035 refused: the OLT's Get of the list answers its own {724}");
	expect(olt_get(84, 0x1102, 3, &n, 1) == 0 && n == 1, "w1035 refused: ... and its own count 1");
	e = ov_find(OMCID_OV_ATTR, 84, 0x1102, 1);
	expect(e && get_be16(e->val) == 10 && f84_has(0x1102, 10), "w1035 refused: the list in force ({10, 724}) is listed");
	{
		bool leak = false;
		(void)mib_copy_ex(&C, &M);
		for (u32 i = 0; mib_copy_at(&M, i); i++)
			if (mib_copy_at(&M, i)->class_id == 84 && mib_copy_at(&M, i)->instance == 0x1102)
				leak = leak || get_be16(mib_copy_at(&M, i)->values) != 724;
		expect(!leak, "w1035 refused: the MIB upload carries the OLT's list");
	}
	g_fail_tf = false;
	expect(compile(&none) > 0 && f84_has(0x1102, 12) && !f84_has(0x1102, 10), "w1035 refused: the next compile writes {12, 724}");
	expect(olt_get(84, 0x1102, 1, v, 24) == 0 && get_be16(v) == 724 && get_be16(v + 2) == 0,
	       "w1035 refused: the OLT still reads {724}");
	/* a refused UNDO: the OLT deletes its VID 12 row (R6 no longer needed); the shadow write back is refused */
	memcpy(del, row, 8);
	(void)ev_row(0x0101, del);
	g_fail_tf = true;
	(void)compile(&none);
	expect(olt_get(84, 0x1102, 1, v, 24) == 0 && get_be16(v) == 724 && get_be16(v + 2) == 0 && f84_has(0x1102, 12),
	       "w1035 refused undo: me->data keeps {12, 724}, the OLT reads {724}");
	expect(ov_find(OMCID_OV_ATTR, 84, 0x1102, 1) != NULL, "w1035 refused undo: the entry stays in force");
	g_fail_tf = false;
	(void)compile(&none);
	expect(!ov_find(OMCID_OV_ATTR, 84, 0x1102, 1) && !f84_has(0x1102, 12) && f84_has(0x1102, 724),
	       "w1035 refused undo: the next compile undoes it");
}
OMCID_UTEST(t_place_overlay_refused);

/* F3: the OLT creates the id of the LOCAL management port: ours goes with its ME 84 (they share the id), the OLT's own ME 84 of
 * that id is created, and the next compile puts the management port at another id. A ME 84 Create at the id of the LOCAL port
 * at P (R3, no ME 84 of ours) answers as stock2's with no such port (3); a Create of a class the OLT cannot create leaves ours */
static void t_place_yield_family(void)
{
	struct omcid_intent in;
	u16 f100 = 100, id;
	u8 v[24];
	fix(false);
	bridge(1);
	expect(port(0x2081, 1, 0x21, 1, 0x0101) == 0, "w1035 yield: the port at P");
	mk_gem_pair(&C, &M, &K, 0x0105, 0x105, 3);
	(void)omcid_svc_intent_parse(NULL, NULL, "4015", &in);
	expect(compile(&in) > 0 && omcid_overlay_is_local(47, 0xF001) && omcid_overlay_is_local(84, 0xF001),
	       "w1035 yield: mgmt_vlan's LOCAL port 0xF001 and its ME 84");
	expect(olt(OMCI_ACT_CREATE, 79, 0xF001, NULL, 0) != OMCI_MR_OK && mib_me_find(&M, 47, 0xF001) &&
	       omcid_overlay_is_local(47, 0xF001), "w1035 yield: a Create of ME 79 (not the OLT's to create) leaves ours");
	expect(port(0xF001, 1, 7, 5, 0x0105) == 0, "w1035 yield: the OLT's Create of ME 47 0xF001");
	expect(!mib_me_find(&M, 84, 0xF001) && !omcid_overlay_is_local(84, 0xF001), "w1035 yield: our ME 84 went with our port");
	memset(v, 0xff, 24);
	expect(olt_get(84, 0xF001, 1, v, 24) == OMCI_MR_OK && v[0] == 0 && v[1] == 0,
	       "w1035 yield: the OLT's Get of ME 84 0xF001: none of ours (W1079: answered as a never-created one, no VID)");
	expect(filter84(0xF001, &f100, 1, 0x10) == 0 && f84_has(0xF001, 100), "w1035 yield: the OLT's own ME 84 0xF001 is created");
	(void)compile(&in);
	expect(omcid_place_map()->mgmt_placed && !omcid_overlay_is_local(47, 0xF001) && mib_me_find(&M, 47, 0xF002) &&
	       omcid_overlay_is_local(84, 0xF002) && f84_has(0xF001, 100) && get_be16(mib_me_find(&M, 84, 0xF002)->data) == 4015,
	       "w1035 yield: the next compile puts the management port at 0xF002; the OLT's ME 84 0xF001 is its own");
	/* R3's LOCAL port at P (no ME 84 of ours): the OLT's ME 84 Create at its id answers as with no such port */
	fix(true);
	bridge(1);
	mk_gem_pair(&C, &M, &K, 0x0105, 0x105, 3);
	(void)port(0x0101, 1, 1, 5, 0x0105);
	memset(&in, 0, sizeof in);
	(void)compile(&in);
	id = omcid_place_map()->lan_port;
	expect(omcid_place_map()->lan_rule == 3 && omcid_overlay_is_local(47, id), "w1035 yield: R3's LOCAL port");
	/* (stock2's answer 3, no ME 47 — the default policy answers it done and stores it, TASKS #689: nothing is made) */
	expect(filter84(id, &f100, 1, 0x10) == OMCI_MR_OK && !mib_me_find(&M, 84, id) && !mib_me_find(&M, 47, id) &&
	       omcid_accept_kind(84, id, NULL) == 1,
	       "w1035 yield: the OLT's ME 84 Create at its id: ours went, the class refuses it (no ME 47), stored only");
}
OMCID_UTEST(t_place_yield_family);

/* F3 (the same compile): with the OLT holding a LOCAL role's id, the next free id goes to ONE role — the router point's ext-VLAN
 * and the management one each get their own ME 171 (both took 0xF001), R3's port and the management port their own ME 47 (the
 * management VLAN was refused for "no free LOCAL id") */
static void t_place_local_id_unique(void)
{
	struct omcid_intent in;
	const struct me *p171, *m171;
	fix(false);
	bridge(1);
	expect(port(0x2081, 1, 0x21, 1, 0x0101) == 0, "w1035 ids: the port at P");
	mk_gem_pair(&C, &M, &K, 0x0105, 0x105, 3);
	expect(port(0x1102, 1, 2, 5, 0x0105) == 0, "w1035 ids: an ANI port");
	expect(ev171(0xF000, 0, 0x1102) == 0, "w1035 ids: the OLT's ME 171 0xF000 on the ANI port");
	(void)omcid_svc_intent_parse(NULL, "6:47", "4015", &in);
	(void)compile(&in);
	p171 = mib_me_find(&M, 171, 0xF001);
	m171 = mib_me_find(&M, 171, 0xF002);
	expect(p171 && omcid_overlay_is_local(171, 0xF001) && p171->data[0] == 2 && get_be16(p171->data + 24) == 0x0101,
	       "w1035 ids: the router point's LOCAL ME 171 at 0xF001 (association 2 -> PPTP 0x0101)");
	expect(m171 && omcid_overlay_is_local(171, 0xF002) && m171->data[0] == 3, "w1035 ids: the management one at 0xF002 (3)");
	expect(omcid_place_map()->mgmt_placed && (omcid_place_map()->tr_placed & 1u), "w1035 ids: both in force");
	/* the translation cleared: the management ext-VLAN keeps its id (the router point's goes) */
	(void)omcid_svc_intent_parse(NULL, NULL, "4015", &in);
	(void)compile(&in);
	expect(!mib_me_find(&M, 171, 0xF001) && mib_me_find(&M, 171, 0xF002) && mib_me_find(&M, 171, 0xF002)->data[0] == 3,
	       "w1035 ids: tvlan cleared -> the management ME 171 stays at 0xF002, the router point's is gone");
	/* ME 47: the OLT's ANI port at 0xF000, no UNI-side port -> R3 at 0xF001, the management port at 0xF002 */
	fix(true);
	bridge(1);
	mk_gem_pair(&C, &M, &K, 0x0105, 0x105, 3);
	expect(port(0xF000, 1, 1, 5, 0x0105) == 0, "w1035 ids: the OLT's only port, at 0xF000");
	(void)omcid_svc_intent_parse(NULL, NULL, "4015", &in);
	(void)compile(&in);
	expect(omcid_place_map()->lan_rule == 3 && omcid_place_map()->lan_port == 0xF001 && omcid_place_map()->mgmt_placed &&
	       mib_me_find(&M, 47, 0xF002) && mib_me_find(&M, 47, 0xF002)->data[3] == 4,
	       "w1035 ids: R3's port at 0xF001, the management port (TP 4) at 0xF002");
}
OMCID_UTEST(t_place_local_id_unique);

/* F4: on a Huawei OLT (REPLACE: its own rows to the head) uvlan over the OLT's untagged default row, then cleared: the OLT's
 * table reads back as it wrote it while uvlan is in force and after (the overlay row takes the default's place and flag), and
 * an OLT delete of the untagged key still leaves the default (a default row is never deleted, stock2 @0x415aee). Before the
 * fix the overlay row went to the head as a non-default and its undo put the default back there, no longer a default */
static void t_place_hwtc_rows(void)
{
	static const u8 hwtc[4] = { 'H', 'W', 'T', 'C' };
	static const u8 d8[8] = { 0xc0, 0x0f, 0xff, 0xff, 0x00, 0x0f, 0xff, 0xff };
	struct omcid_intent in;
	u8 row[16], del[16], before[8][16], now[8][16];
	u32 nb, nn;
	fix(true);
	omcid_olt_vendor_set(hwtc);
	bridge(1);
	expect(port(0x5901, 1, 1, 11, 0x0e01) == 0 && ev171(0x5901, 10, 0x0e01) == 0, "w1035 hwtc: the OLT's port and ME 171 at P");
	hexrow("f8 00 00 00 f8 00 00 01 00 0f 80 00 00 00 03 20", row);   /* untagged IPv4 -> VID 100 */
	expect(ev_row(0x5901, row) == 0, "w1035 hwtc: the OLT's untagged-IPv4 row (at the head)");
	nb = omcid_ev_olt_rows(0x5901, before, 8);
	expect(nb == 4 && !memcmp(before[0], row, 16), "w1035 hwtc: 4 rows, the OLT's first, its 3 defaults after");
	(void)omcid_svc_intent_parse("2007", NULL, NULL, &in);
	expect(compile(&in) > 0, "w1035 hwtc: uvlan in force");
	nn = omcid_ev_olt_rows(0x5901, now, 8);
	expect(nn == nb && !memcmp(now, before, nb * 16u), "w1035 hwtc: the OLT reads its table in its order while uvlan is in force");
	memset(&in, 0, sizeof in);
	(void)compile(&in);
	nn = omcid_ev_olt_rows(0x5901, now, 8);
	expect(nn == nb && !memcmp(now, before, nb * 16u) && omcid_overlay_count() == 0, "w1035 hwtc: uvlan cleared: the table as before");
	memcpy(del, "\xf8\0\0\0\xf8\0\0\0", 8);
	memcpy(del + 8, d8, 8);
	(void)ev_row(0x5901, del);
	expect(omcid_ev_olt_rows(0x5901, now, 8) == 4, "w1035 hwtc: the OLT's delete of the untagged key leaves its default row");
}
OMCID_UTEST(t_place_hwtc_rows);

/* F6: an OLT Set naming an attribute the overlay overrides runs on the OLT's image (R2's port re-pointed to the VEIP; the OLT
 * re-sends attr 4 alone, its own PPTP pointer: stock2 answers 0 — ours refused it, the update seeing the overlay's TP type 11
 * with the OLT's pointer); the overrides wait for the compile. A Set naming none runs on the effective image (the port stays at P) */
static void t_place_set_olt_view(void)
{
	struct omcid_intent none;
	struct me *bp;
	u8 c[5], v[2];
	memset(&none, 0, sizeof none);
	fix(true);
	bridge(1);
	(void)omci_map_explicit(&C, OMCI_MAP_PPTPETHUNI, 0x0101, 1);   /* (LAN 1: R2 re-points it) */
	(void)mib_me_create(&M, 11, 0x0101, NULL);
	expect(port(0x5901, 1, 1, 1, 0x0101) == 0 && compile(&none) > 0, "w1035 set: R2 in force (port at P)");
	bp = mib_me_find(&M, 47, 0x5901);
	expect(bp && bp->data[3] == 11, "w1035 set: the handlers see TP type 11");
	set_be16(c, 0x0008);
	c[2] = 4;
	expect(olt(OMCI_ACT_SET, 47, 0x5901, c, 3) == 0 && bp->data[3] == 11 && get_be16(bp->data + 4) == 0x0e01,
	       "w1035 set: a Set of attr 13 (not overridden) runs on the effective image: the port stays at P");
	set_be16(c, 0x1000);
	set_be16(c + 2, 0x0101);
	expect(olt(OMCI_ACT_SET, 47, 0x5901, c, 4) == 0, "w1035 set: the OLT re-sends attr 4 alone (its own pointer): 0, as stock2");
	expect(bp->data[3] == 1 && get_be16(bp->data + 4) == 0x0101, "w1035 set: ... the OLT's values in force until the compile");
	expect(olt_get(47, 0x5901, 3, v, 1) == 0 && v[0] == 1, "w1035 set: the OLT reads its TP type 1");
	expect(compile(&none) >= 0 && bp->data[3] == 11 && get_be16(bp->data + 4) == 0x0e01, "w1035 set: the compile re-applies R2");
	expect(olt_get(47, 0x5901, 4, v, 2) == 0 && get_be16(v) == 0x0101, "w1035 set: ... and the OLT reads its own pointer");
}
OMCID_UTEST(t_place_set_olt_view);

/* F6: R4's candidate is R2's: a ME 171 on a bridge port whose PPTP the module lacks stays where the OLT put it. Mutant: the
 * module has that PPTP -> re-pointed to P */
static void t_place_r4_absent_uni(void)
{
	struct omcid_intent none;
	memset(&none, 0, sizeof none);
	for (int have = 0; have < 2; have++) {
		fix(true);
		bridge(1);
		if (have) {
			(void)mib_me_create(&M, 11, 0x0102, NULL);
			(void)omci_map_explicit(&C, OMCI_MAP_PPTPETHUNI, 0x0102, 1);
		}
		expect(port(0x0102, 1, 1, 1, 0x0102) == 0, "w1035 r4: a port on PPTP 0x0102");
		expect(ev171(0x0102, 0, 0x0102) == 0, "w1035 r4: the OLT's ME 171 on it (association 0)");
		(void)compile(&none);
		if (!have)
			expect(!ov_find(OMCID_OV_ATTR, 171, 0x0102, 1) && !ov_find(OMCID_OV_ATTR, 171, 0x0102, 7),
			       "w1035 r4: PPTP 0x0102 absent -> the ME 171 is not re-pointed");
		else
			expect(ov_find(OMCID_OV_ATTR, 171, 0x0102, 1) && ov_find(OMCID_OV_ATTR, 171, 0x0102, 7),
			       "w1035 r4 mutant: the module has PPTP 0x0102 -> re-pointed to P");
	}
}
OMCID_UTEST(t_place_r4_absent_uni);

/* F6: the Service Map's document with every bound of the model filled (24 services of 8 GEM ports, 8 VIDs each way, every text
 * at its length, 16 T-CONTs, 8 conflicts / unknowns, 16 translation pairs, a full overlay store) fits the daemon's buffer: the
 * 48 KiB one did not — a map that large was silently not written, its predecessor left standing */
static void t_svc_doc_bound(void)
{
	static char doc[OMCID_SVC_DOC_CAP + 1];
	struct omcid_pl_map *m;
	char note[OMCID_OV_NOTE], one[256];
	u32 n, ov;
	fix(true);
	m = (struct omcid_pl_map *)(uintptr_t)omcid_place_map();   /* the model the compile fills, filled to its bounds */
	memset(m, 0, sizeof *m);
	m->compiled = m->has_p = m->has_lan = true;
	m->mib_gen = m->compiled_ms = 0xffffffffu;
	m->p_cls = m->p_inst = m->lan_bridge = m->lan_port = 0xffff;
	m->lan_rule = 255;
	m->p_src = OMCID_PL_SRC_ROUTED;   /* TASKS #696: the router point's why and its plan, at their bounds */
	memset(m->p_why, 'x', sizeof m->p_why - 1u);
	m->nplan = OMCID_PL_PLAN_MAX;
	for (u32 i = 0; i < OMCID_PL_PLAN_MAX; i++) {
		m->plan[i].port = m->plan[i].bridge = m->plan[i].cls = m->plan[i].inst = 0xffff;
		m->plan[i].services = 255;
	}
	m->nsvc = OMCID_PL_SVC_MAX;
	for (u32 i = 0; i < OMCID_PL_SVC_MAX; i++) {
		struct omcid_pl_svc *s = &m->svc[i];
		s->me47 = s->bridge = s->tp_cls = s->tp_inst = 0xffff;
		s->port_num = 255;
		s->ngem = OMCID_PL_GEMS;
		s->nus = s->nds = OMCID_PL_VIDS;
		s->mc = s->absent_uni = true;
		s->igmp.has_sub = s->igmp.has_prof = true;
		s->igmp.sub = s->igmp.prof_cls = s->igmp.prof_inst = 0xffff;
		s->igmp.version = s->igmp.us_ctrl = s->igmp.ds_ctrl = 255;
		s->igmp.groups = 0xffffffffu;
		for (u32 k = 0; k < OMCID_PL_GEMS; k++) {
			struct omcid_pl_gem *g = &s->gem[k];
			g->id = g->ctp = g->tcont = g->alloc = g->queue = g->q_prio = 0xffff;
			g->dir = 3;
			g->pbits = 0xff;
			g->has_pbits = g->has_tcont = g->has_alloc = g->has_queue = g->has_up = g->has_down = true;
			g->q_weight = 255;
			g->q_policy = 2;
			g->up.cir = g->up.pir = g->down.cir = g->down.pir = 0xffffffffu;
		}
		for (u32 k = 0; k < OMCID_PL_VIDS; k++) {
			s->us[k].router_vid = s->us[k].olt_vid = s->ds[k].router_vid = s->ds[k].olt_vid = 4095;
			s->us[k].pcp = 7;
			s->us[k].ety = 255;
		}
		s->role = "broadcast";
		s->delivered = "unknown";
		memset(s->why, 'x', sizeof s->why - 1u);
		s->rules = 0x1ff;
		/* W1090 (TASKS #700): the three columns at their widest — every us entry keyed on a router priority, the plan's VIDs
		 * and the OLT's pairs full, the longest codes */
		for (u32 k = 0; k < OMCID_PL_VIDS; k++)
			s->us[k].rpcp = 7;
		s->plan.has_point = s->plan.point_present = true;
		s->plan.point_cls = s->plan.point_inst = 0xffff;
		s->plan.nvids = 12;
		for (u32 k = 0; k < 12; k++)
			s->plan.vids[k] = 4095;
		s->plan.nolt = OMCID_PL_VIDS;
		for (u32 k = 0; k < OMCID_PL_VIDS; k++)
			s->plan.olt[k].router_vid = s->plan.olt[k].olt_vid = 4095;
		s->decision = "owner_override";
		s->reason = "duplicate_upstream";
		s->purpose = "management";
		s->purpose_src = "only_service";
		s->r_vid = 4095;
		s->r_pcp = 7;
	}
	m->ut.source = OMCID_PL_UT_OWNER;   /* W1090: the untagged member at its widest */
	m->ut.vid = 4095;
	m->ut.pcp = 7;
	memset(m->ut.why, 'x', sizeof m->ut.why - 1u);
	omcid_ut_reset();
	omcid_ut_check_arm(0);   /* (an armed check) */
	m->untag_placed = m->mgmt_placed = true;
	m->tr_placed = 0xffff;
	m->mgmt_delivered = 1;
	m->intent.has_untag = 1;
	m->intent.untag.to_vid = 4094;
	m->intent.n_tr = OMCID_INTENT_TR_MAX;
	for (u32 i = 0; i < OMCID_INTENT_TR_MAX; i++) {
		m->intent.tr[i].from_vid = m->intent.tr[i].to_vid = 4094;
		m->intent.tr[i].from_pcp = m->intent.tr[i].to_pcp = 7;
		memset(m->tr_st[i].why, 'x', sizeof m->tr_st[i].why - 1u);
		m->tr_st[i].carried = 2;
	}
	memset(m->untag_st.why, 'x', sizeof m->untag_st.why - 1u);
	memset(m->mgmt_st.why, 'x', sizeof m->mgmt_st.why - 1u);
	m->untag_st.carried = m->mgmt_st.carried = 2;
	m->intent.mgmt_vid = 4094;
	m->intent.n_ref = OMCID_INTENT_REF_MAX;
	for (u32 i = 0; i < OMCID_INTENT_REF_MAX; i++) {
		memset(m->intent.ref[i].opt, 'x', sizeof m->intent.ref[i].opt - 1u);
		memset(m->intent.ref[i].text, 'x', sizeof m->intent.ref[i].text - 1u);
		memset(m->intent.ref[i].why, 'x', sizeof m->intent.ref[i].why - 1u);
	}
	m->nconf = OMCID_PL_CONF_MAX;
	for (u32 i = 0; i < OMCID_PL_CONF_MAX; i++) {
		m->conf[i].rule = 255;
		memset(m->conf[i].text, 'x', sizeof m->conf[i].text - 1u);
	}
	m->nunk = OMCID_PL_UNK_MAX;
	for (u32 i = 0; i < OMCID_PL_UNK_MAX; i++) {
		m->unk[i].cls = m->unk[i].inst = 0xffff;
		m->unk[i].raw = 0xffffffffu;
		memset(m->unk[i].field, 'x', sizeof m->unk[i].field - 1u);
	}
	m->ntc = OMCID_PL_TC_MAX;
	for (u32 i = 0; i < OMCID_PL_TC_MAX; i++) {
		m->tc[i].inst = m->tc[i].alloc = 0xffff;
		m->tc[i].ngem = OMCID_PL_GEMS;
		for (u32 k = 0; k < OMCID_PL_GEMS; k++)
			m->tc[i].gems[k] = 0xffff;
	}
	omcid_svc_set_pid(0xffffffffu);
	n = omcid_svc_doc(doc, sizeof doc);
	/* the overlay store's entries, each at its widest (the renderer's members: op, class, inst, attr, rule "R%u" in 4 B, note) */
	memset(note, 'x', sizeof note - 1u);
	note[sizeof note - 1u] = 0;
	ov = (u32)snprintf(one, sizeof one, "{\"op\":\"local\",\"class\":65535,\"inst\":65535,\"attr\":null,\"rule\":\"R25\",\"note\":\"%s\"},",
			   note) * OMCID_OV_MAX;
	/* TASKS #727: each service's traffic member with every count at its widest (the model above renders it before any read:
	 * nulls), counted in full on top — an over-estimate */
	ov += (u32)snprintf(one, sizeof one, "\"traffic\":{\"state\":\"not_seen\",\"reason\":\"no_bridge_port\",\"forwarded\":%llu,"
			    "\"arrived\":%llu,\"since_s\":%u,\"checked_s\":%u,\"channels\":%u},", ~0ull, ~0ull, ~0u, ~0u, ~0u) *
	      OMCID_PL_SVC_MAX;
	SAY("  svc doc bound: the model at its bounds %u B + the overlay and the traffic members at their bounds %u B, buffer %u B\n",
	    (unsigned)n, (unsigned)ov, (unsigned)OMCID_SVC_DOC_CAP);
	expect(n > 0 && n + ov <= OMCID_SVC_DOC_CAP, "w1035 svc doc: the model with every bound filled fits the daemon's buffer");
	expect(n > 49152u, "w1035 svc doc: ... which the 48 KiB buffer did not hold");
	omcid_svc_set_pid(0);
	omcid_place_reset();
}
OMCID_UTEST(t_svc_doc_bound);

/* F6: an OLT that never leaves 1 s of quiet: its reads alone (a frame every 0.5 s) hold the compile back 10 s after its last
 * placement write at most — it waited for good; writes that keep coming (the OLT still provisioning) still hold it back */
static void t_svc_tick_max(void)
{
	u32 t = 100;
	fix(true);
	bridge(1);   /* a write to class 45 */
	omcid_svc_tick(&C, t);
	for (t = 600; t < 30000; t += 500) {   /* the OLT keeps writing: a Set of ME 45 every 0.5 s */
		omcid_svc_olt_frame(45, OMCI_ACT_SET);
		omcid_svc_tick(&C, t);
	}
	expect(!omcid_place_map()->compiled, "w1035 tick: writes every 0.5 s for 30 s: no compile (still provisioning)");
	for (; t < 39500; t += 500) {
		omcid_svc_olt_frame(256, OMCI_ACT_GET);
		omcid_svc_tick(&C, t);
	}
	expect(!omcid_place_map()->compiled, "w1035 tick: then reads every 0.5 s: no compile within 10 s of the last write");
	for (; t <= 41000 && !omcid_place_map()->compiled; t += 500) {
		omcid_svc_olt_frame(256, OMCI_ACT_GET);
		omcid_svc_tick(&C, t);
	}
	expect(omcid_place_map()->compiled && omcid_place_map()->compiled_ms >= 39500 && omcid_place_map()->compiled_ms <= 40000,
	       "w1035 tick: ... the compile runs 10 s after the last write, the reads going on");
	{
		u32 c0 = omcid_place_map()->compiled_ms;
		for (t += 500; t < 80000; t += 500) {
			omcid_svc_olt_frame(256, OMCI_ACT_GET);
			omcid_svc_tick(&C, t);
		}
		expect(omcid_place_map()->compiled_ms == c0, "w1035 tick: reads alone, however many, compile nothing more");
	}
}
OMCID_UTEST(t_svc_tick_max);

/* ======================================================= TASKS #696: the router point from the OLT's own plan (W1089) */
/* one unicast service on bridge br: a GEM IW TP port (ME 47 inst, TP 5) whose GEM port is CTP ctp (GEM id gid, gpix), VID vid */
static void svc_on(u16 br, u16 inst, u8 pn, u16 ctp, u16 gid, u32 gpix, u16 vid)
{
	mk_gem_pair(&C, &M, &K, ctp, gid, gpix);
	expect(port(inst, br, pn, 5, ctp) == 0, "plan: an ANI port on a GEM IW TP");
	expect(filter84(inst, &vid, 1, 0x10) == 0, "plan: its VID filter");
}

static const struct omcid_pl_plan *plan_of(u16 port47)
{
	for (u32 i = 0; i < omcid_place_map()->nplan; i++)
		if (omcid_place_map()->plan[i].port == port47)
			return &omcid_place_map()->plan[i];
	return NULL;
}

/* P follows the OLT's services: two of the module's points (a VEIP template's VEIP 0x0e01 and its PPTP 0x0101, both on LAN 0),
 * one bridge each — the bridge with more unicast services holds the LAN, whatever the template's order. Mutants: the other
 * bridge with more -> the other point; a tie -> the module's own point P0 (the VEIP) */
static void plan_two(u8 on_pptp, u8 on_veip)
{
	fix(true);
	(void)mib_me_create(&M, 11, 0x0101, NULL);
	(void)omci_map_explicit(&C, OMCI_MAP_PPTPETHUNI, 0x0101, 0);
	bridge(0x0101);
	bridge(0x0e01);
	expect(port(0x0101, 0x0101, 1, 1, 0x0101) == 0, "plan: the UNI-1 bridge's port on PPTP 0x0101");
	expect(port(0x0e01, 0x0e01, 1, 11, 0x0e01) == 0, "plan: the VEIP bridge's port");
	for (u8 i = 0; i < on_pptp; i++)
		svc_on(0x0101, (u16)(0x1102 + i), (u8)(2 + i), (u16)(0x0107 + i), (u16)(0x107 + i), 3u + i, (u16)(500 + i));
	for (u8 i = 0; i < on_veip; i++)
		svc_on(0x0e01, (u16)(0xe102 + i), (u8)(2 + i), (u16)(0x0207 + i), (u16)(0x207 + i), 13u + i, (u16)(600 + i));
}

static void t_place_plan_point(void)
{
	struct omcid_intent none;
	const struct omcid_pl_map *m = omcid_place_map();
	memset(&none, 0, sizeof none);
	plan_two(2, 1);
	expect(compile(&none) >= 0 && m->p_cls == 11 && m->p_inst == 0x0101 && m->lan_port == 0x0101 && m->lan_rule == 1,
	       "plan: 2 services on the PPTP's bridge, 1 on the VEIP's -> P = PPTP 0x0101, its port, R1");
	expect(m->p_src == OMCID_PL_SRC_PLAN && !m->p_held && omcid_overlay_count() == 0, "plan: source plan, no overlay");
	expect(plan_of(0x0101) && plan_of(0x0101)->services == 2 && plan_of(0x0101)->present &&
	       plan_of(0x0e01) && plan_of(0x0e01)->services == 1, "plan: the map lists both points with their services");
	expect(omcid_place_lan_owner(&C, 0x0101) && !omcid_place_lan_owner(&C, 0x0e01), "plan: only the chosen port owns the LAN");
	expect(strstr(svc_doc_now(), "\"source\":\"plan\"") != NULL, "plan: the document says how P was chosen");
	plan_two(1, 2);
	expect(compile(&none) >= 0 && m->p_cls == 329 && m->p_inst == 0x0e01 && m->lan_port == 0x0e01,
	       "plan mutant: more services on the VEIP's bridge -> P = the VEIP");
	plan_two(1, 1);
	expect(compile(&none) >= 0 && m->p_cls == 329 && m->lan_port == 0x0e01, "plan mutant: a tie -> the module's own point");
	fix(true);
	expect(compile(&none) >= 0 && m->p_src == OMCID_PL_SRC_MODULE && !m->has_lan && m->p_why[0],
	       "plan: no bridge yet -> source module, said why");
}
OMCID_UTEST(t_place_plan_point);

/* R1 names ONE port: the LAN port's own row is the chosen one's, whichever port the OLT wrote last — the compile re-runs the
 * chosen port's update when another holds the LAN, and a later write of the other port does not take it back */
static void t_place_plan_owner(void)
{
	struct omcid_intent none;
	u32 n1, n2, n3;
	u8 c[3] = { 0x00, 0x08, 4 };   /* a Set of attr 13: the port's update runs again */
	memset(&none, 0, sizeof none);
	fix(false);
	bridge(0x0001);
	bridge(0x0002);
	expect(port(0x0001, 0x0001, 1, 1, 0x0101) == 0, "owner: port A on P (bridge 1)");
	svc_on(0x0001, 0x1101, 2, 0x0107, 0x107, 3, 500);
	svc_on(0x0001, 0x1102, 3, 0x0108, 0x108, 4, 501);
	expect(port(0x0002, 0x0002, 1, 1, 0x0101) == 0, "owner: port B on P too (bridge 2), written last");
	svc_on(0x0002, 0x1201, 2, 0x0109, 0x109, 5, 600);
	expect(omcid_place_lan_owner(&C, 0x0001) && omcid_place_lan_owner(&C, 0x0002),
	       "owner: before a compile every port at P may take the LAN (the last one written holds it)");
	n1 = g_issued;
	expect(compile(&none) >= 0 && omcid_place_map()->lan_port == 0x0001, "owner: the compile names A (2 services)");
	n1 = g_issued - n1;
	n2 = g_issued;
	(void)compile(&none);
	n2 = g_issued - n2;
	expect(n1 > n2, "owner: the first compile re-ran A's update (B held the LAN), the second did not (A holds it)");
	expect(omcid_place_lan_owner(&C, 0x0001) && !omcid_place_lan_owner(&C, 0x0002), "owner: after it, A alone");
	expect(olt(OMCI_ACT_SET, 47, 0x0002, c, 3) == 0, "owner: a later OLT write of B (its update runs again)");
	n3 = g_issued;
	(void)compile(&none);
	n3 = g_issued - n3;
	expect(n3 == n2 && omcid_place_map()->lan_port == 0x0001, "owner: ... did not take the LAN from A (nothing to re-run)");
}
OMCID_UTEST(t_place_plan_owner);

/* R5: the OLT's services on a point the module lacks (a PPTP-template module, the OLT's plan built on a VEIP: Daniil's and
 * tester2's VEIP lines replayed with the identity only) reach the router — a LOCAL port at P in that bridge and a LOCAL copy of
 * the VLAN operation the OLT made for that point (the default policy stored it: its Create named an absent VEIP), its later
 * row of the same filter replacing the earlier one and a delete row removing one. The OLT reads nothing of ours. Mutants: no
 * ME 171 for the point -> the port only; no service in its bridge -> nothing */
static void route_line(bool with_ev)
{
	u8 row[16];
	fix(false);   /* PPTP 0x0101, LAN 0 */
	bridge(1);
	expect(port(0x5e01, 1, 1, 11, 0x0e01) == 0, "route: the OLT's port on VEIP 0x0e01 (the module has none)");
	svc_on(1, 0x1801, 2, 0x0107, 0x107, 3, 2007);
	if (!with_ev)
		return;
	expect(ev171(0x5e01, 10, 0x0e01) == OMCI_MR_OK && !mib_me_find(&M, 171, 0x5e01) && omcid_accept_kind(171, 0x5e01, NULL) == 1,
	       "route: its ME 171 on that VEIP: answered done, stored (not in the MIB)");
	vi_row_untag(2006, row);
	expect(ev_row(0x5e01, row) == OMCI_MR_OK, "route: a row (untagged -> 2006)");
	vi_row_untag(2007, row);
	expect(ev_row(0x5e01, row) == OMCI_MR_OK, "route: the same filter again (untagged -> 2007): the later one stands");
	vi_row_tvlan(10, 8, 20, 8, row);
	expect(ev_row(0x5e01, row) == OMCI_MR_OK, "route: a translation 10 -> 20");
	memset(row + 8, 0xff, 8);
	row[8] = 0xc0; row[9] = 0x0f; row[12] = 0x00; row[13] = 0x0f;
	expect(ev_row(0x5e01, row) == OMCI_MR_OK, "route: ... deleted again");
}

static void t_place_route(void)
{
	struct omcid_intent none;
	const struct omcid_pl_map *m = omcid_place_map();
	const struct omcid_pl_svc *s;
	struct omcid_ev_rowinfo ri;
	u8 row[16], ds0;
	u16 p47, p171 = 0;
	memset(&none, 0, sizeof none);
	route_line(true);
	ds0 = mib_data_sync_get(&M);
	expect(compile(&none) > 0 && m->has_lan && m->lan_rule == 5 && m->lan_bridge == 1 && m->p_cls == 11 && m->p_inst == 0x0101,
	       "route: compiled — R5, the LAN in bridge 1, P = the module's PPTP");
	p47 = m->lan_port;
	expect(omcid_overlay_is_local(47, p47) && mib_me_find(&M, 47, p47) && mib_me_find(&M, 47, p47)->data[3] == 1,
	       "route: the LAN port is a LOCAL one at P");
	expect(m->p_src == OMCID_PL_SRC_ROUTED && strstr(m->p_why, "VEIP 0x0e01, which this module does not have"),
	       "route: source routed, the why names the VEIP");
	expect(plan_of(0x5e01) && !plan_of(0x5e01)->present && plan_of(0x5e01)->services == 1, "route: the plan lists it, absent");
	for (u32 i = 0; i < omcid_overlay_count(); i++)
		if (omcid_overlay_at(i)->op == OMCID_OV_LOCAL && omcid_overlay_at(i)->cls == 171)
			p171 = omcid_overlay_at(i)->inst;
	expect(p171 && mib_me_find(&M, 171, p171) && mib_me_find(&M, 171, p171)->data[0] == 2 &&
	       get_be16(mib_me_find(&M, 171, p171)->data + 24) == 0x0101, "route: a LOCAL ME 171 at P (association 2 -> 0x0101)");
	vi_row_untag(2007, row);
	expect(p171 && omcid_ev_row_find(p171, row, &ri) && !memcmp(ri.data, row, 16),
	       "route: ... with the stored row (untagged -> 2007)");
	vi_row_tvlan(10, 8, 20, 8, row);
	expect(p171 && !omcid_ev_row_find(p171, row, &ri), "route: ... and not the row the OLT deleted");
	s = svc_by(0x1801);
	if (s && strcmp(s->delivered, "yes"))
		SAY("  route: bp:0x1801 delivered %s: %s\n", s->delivered, s->why);
	expect(s && !s->absent_uni && !strcmp(s->delivered, "yes"), "route: the service is delivered (not absent_uni)");
	expect(mib_data_sync_get(&M) == ds0, "route: the MIB data sync did not move");
	{
		/* W970 rule 2 under W1079's rule: our LOCAL port answers exactly as an id nobody created (present, defaults) — never
		 * with our values (TP type 1, pointer 0x0101), and never otherwise than its neighbour id that holds nothing */
		u8 a[3] = { 0xff, 0xff, 0xff }, b[3] = { 0xee, 0xee, 0xee };
		u8 ra = olt_get(47, p47, 3, a, 1), rb = olt_get(47, 0xF0FEu, 3, b, 1);
		u8 pa = olt_get(47, p47, 4, a + 1, 2), pb = olt_get(47, 0xF0FEu, 4, b + 1, 2);
		expect(!mib_me_find(&M, 47, 0xF0FEu) && ra == rb && pa == pb && !memcmp(a, b, 3) && a[0] != 1 && get_be16(a + 1) != 0x0101,
		       "route: the OLT's Get of our port answers as an id nobody created, not with our port's values");
	}
	expect(compile(&none) >= 0 && m->lan_port == p47 && omcid_overlay_count() > 0, "route: compiling again keeps it");
	/* a row the OLT adds later to the STORED ME 171 is a write to a placement class: it asks for a compile, which copies it */
	omcid_svc_tick(&C, 100);
	omcid_svc_tick(&C, 2000);
	vi_row_tvlan(30, 8, 40, 8, row);
	expect(ev_row(0x5e01, row) == OMCI_MR_OK, "route: the OLT adds a row (30 -> 40) to its stored ME 171");
	omcid_svc_tick(&C, 3000);
	omcid_svc_tick(&C, 4100);
	expect(m->compiled_ms == 4100 && p171 && omcid_ev_row_find(p171, row, &ri) && !memcmp(ri.data, row, 16),
	       "route: ... the tick compiled 1 s later and the copy holds it");
	/* mutants */
	route_line(false);
	p171 = 0;
	expect(compile(&none) > 0 && m->lan_rule == 5, "route mutant: no ME 171 for the point -> still routed");
	for (u32 i = 0; i < omcid_overlay_count(); i++)
		if (omcid_overlay_at(i)->op == OMCID_OV_LOCAL && omcid_overlay_at(i)->cls == 171)
			p171 = omcid_overlay_at(i)->inst;
	/* W1131: no VLAN operation of the OLT's for the point — no R5 copy (the OLT made no operation to copy), and the module
	 * invents no row for the router's untagged frames either: they cross unchanged */
	expect(!p171 && ov_rule_n(9) == 0 && m->ut.source == OMCID_PL_UT_OLT && m->ut.vid == OMCID_PL_VID_UNTAGGED,
	       "route mutant: ... no copy and no invented row: no LOCAL ME 171, untagged frames unchanged");
	fix(false);
	bridge(1);
	expect(port(0x5e01, 1, 1, 11, 0x0e01) == 0 && compile(&none) >= 0 && !m->has_lan && omcid_overlay_count() == 0,
	       "route mutant: the point's bridge has no service -> nothing placed");
}
OMCID_UTEST(t_place_route);

/* W1030 F6's class, with R5: the OLT provisions a UNI the module lacks first (anime4000's UNI-1 bridge on PPTP 0x0101, the
 * module a prx126 VEIP 0x0e01), a compile runs between its bursts and routes it; then the OLT builds the VEIP bridge and makes
 * its own ME 171 on the VEIP — the LOCAL copy holding the LAN's ext-VLAN slot gives it up, the OLT's Create is carried out, and
 * the next compile puts the LAN on the OLT's own port at P (the bridge with more services) */
static void t_place_route_then_own(void)
{
	struct omcid_intent none;
	const struct omcid_pl_map *m = omcid_place_map();
	u8 row[16];
	u32 key = 0;
	memset(&none, 0, sizeof none);
	fix(true);   /* VEIP 0x0e01, LAN 0 */
	bridge(0x0101);
	expect(port(0x0101, 0x0101, 1, 1, 0x0101) == 0, "then-own: UNI-1's port on PPTP 0x0101 (absent)");
	svc_on(0x0101, 0x1102, 2, 0x0107, 0x107, 3, 500);
	expect(ev171(0x0101, 2, 0x0101) == OMCI_MR_OK && omcid_accept_kind(171, 0x0101, NULL) == 1, "then-own: its ME 171 (stored)");
	vi_row_untag(500, row);
	(void)ev_row(0x0101, row);
	expect(compile(&none) > 0 && m->lan_rule == 5 && m->lan_bridge == 0x0101, "then-own: burst 1 compiled: UNI-1 routed (R5)");
	expect(omcid_ev_lan_held(0, &key) && omcid_overlay_is_local((u16)(key >> 16), (u16)key), "then-own: our copy holds LAN 0");
	/* burst 2: the VEIP bridge */
	bridge(0x0e01);
	expect(port(0x0e01, 0x0e01, 1, 11, 0x0e01) == 0, "then-own: the VEIP bridge's port");
	svc_on(0x0e01, 0xe102, 2, 0x0207, 0x207, 13, 500);
	svc_on(0x0e01, 0xe103, 3, 0x0208, 0x208, 14, 400);
	expect(ev171(0x0e01, 10, 0x0e01) == OMCI_MR_OK && mib_me_find(&M, 171, 0x0e01), "then-own: the OLT's ME 171 on the VEIP");
	expect(omcid_ev_lan_held(0, &key) && key == (171u << 16 | 0x0e01u), "then-own: ... it holds LAN 0's slot (ours yielded)");
	expect(compile(&none) >= 0 && m->lan_rule == 1 && m->lan_port == 0x0e01 && m->p_cls == 329 && m->p_src == OMCID_PL_SRC_PLAN,
	       "then-own: the next compile: R1 on the VEIP's own port");
	for (u32 i = 0; i < omcid_overlay_count(); i++)
		expect(omcid_overlay_at(i)->op != OMCID_OV_LOCAL, "then-own: no LOCAL instance is left");
	expect(m->has_lan && m->lan_bridge == 0x0e01 && svc_by(0xe103) && !strcmp(svc_by(0xe103)->delivered, "yes"),
	       "then-own: the VEIP bridge's services are the router's");
}
OMCID_UTEST(t_place_route_then_own);

/* the services decide over presence (anime4000 10-16 replayed with the identity only: its UNI-1 bridge on the module's PPTP with
 * 2 services, its VEIP bridge — a VEIP the module lacks — with 3, the line's internet among them): the VEIP's bridge is routed
 * to P. Mutant: an OLT VLAN operation on P (its ME 171 on the PPTP) holds P's slot -> the module's own point (UNI-1) instead,
 * said in conflicts */
static void two_points(bool own_ev)
{
	fix(false);   /* PPTP 0x0101, LAN 0 */
	bridge(0x0101);
	bridge(0x0e01);
	expect(port(0x0101, 0x0101, 1, 1, 0x0101) == 0, "two points: UNI-1's port on the module's PPTP");
	svc_on(0x0101, 0x1102, 2, 0x0107, 0x107, 3, 500);
	svc_on(0x0101, 0x1103, 3, 0x0108, 0x108, 4, 209);
	if (own_ev)
		expect(ev171(0x0101, 2, 0x0101) == 0, "two points: UNI-1's ME 171 on the PPTP (P's slot)");
	expect(port(0x0e01, 0x0e01, 1, 11, 0x0e01) == 0, "two points: the VEIP bridge's port (the module has no VEIP)");
	svc_on(0x0e01, 0xe102, 2, 0x0207, 0x207, 13, 500);
	svc_on(0x0e01, 0xe103, 3, 0x0208, 0x208, 14, 400);
	svc_on(0x0e01, 0xe104, 4, 0x0209, 0x209, 15, 209);
}

static void t_place_route_most(void)
{
	struct omcid_intent none;
	const struct omcid_pl_map *m = omcid_place_map();
	memset(&none, 0, sizeof none);
	two_points(false);
	expect(compile(&none) > 0 && m->lan_rule == 5 && m->lan_bridge == 0x0e01 && m->p_src == OMCID_PL_SRC_ROUTED,
	       "two points: 3 services on the VEIP the module lacks, 2 on its PPTP -> the VEIP's bridge routed (R5)");
	expect(svc_by(0xe103) && !strcmp(svc_by(0xe103)->delivered, "yes") && !omcid_place_lan_owner(&C, 0x0101),
	       "two points: its VLAN 400 service delivered, UNI-1's port does not own the LAN");
	two_points(true);
	expect(compile(&none) >= 0 && m->lan_rule == 1 && m->lan_port == 0x0101, "two points mutant: P's slot is the OLT's -> UNI-1 (R1)");
	{
		bool said = false;
		for (u32 i = 0; i < m->nconf; i++)
			said = said || (m->conf[i].rule == 5 && strstr(m->conf[i].text, "not routed"));
		expect(said, "two points mutant: ... and the routing it did not do is said");
	}
}
OMCID_UTEST(t_place_route_most);

/* the hysteresis: once traffic has passed on the chosen bridge's services, a later plan that puts more services on another
 * bridge does not move the LAN (the map says held); with no traffic it moves; the choice goes when its bridge loses them */
static void held_line(u32 tx)
{
	struct omcid_intent none;
	memset(&none, 0, sizeof none);
	fix(false);
	bridge(0x0001);
	expect(port(0x0001, 0x0001, 1, 1, 0x0101) == 0, "held: port A on P");
	svc_on(0x0001, 0x1101, 2, 0x0107, 0x107, 3, 500);
	expect(compile(&none) >= 0 && omcid_place_map()->lan_port == 0x0001 && !omcid_place_map()->p_held && !g_gem_reads,
	       "held: A chosen, no counter read for a first choice");
	g_gem_tx = tx;
	bridge(0x0002);
	expect(port(0x0002, 0x0002, 1, 1, 0x0101) == 0, "held: the OLT adds port B on P");
	svc_on(0x0002, 0x1201, 2, 0x0109, 0x109, 5, 600);
	svc_on(0x0002, 0x1202, 3, 0x010a, 0x10a, 6, 601);
	(void)compile(&none);
}

static void t_place_plan_held(void)
{
	struct omcid_intent none;
	const struct omcid_pl_map *m = omcid_place_map();
	memset(&none, 0, sizeof none);
	held_line(25);
	expect(m->lan_port == 0x0001 && m->p_held && g_gem_reads && strstr(m->p_why, "traffic has passed"),
	       "held: B has more services, traffic passed on A -> A kept, held, said");
	expect(strstr(svc_doc_now(), "\"held\":true") != NULL, "held: the document says held");
	expect(olt(OMCI_ACT_DELETE, 47, 0x1101, NULL, 0) == 0 && compile(&none) >= 0 && m->lan_port == 0x0002 && !m->p_held,
	       "held: A's bridge loses its service -> the choice moves");
	held_line(0);
	expect(m->lan_port == 0x0002 && !m->p_held && g_gem_reads, "held mutant: no traffic on A -> B (the counters were read)");
}
OMCID_UTEST(t_place_plan_held);

/* ============================================================================== W1090 (TASKS #692 / #693 / #700) */
/* the router's frames as the "exc" socket delivers them: the 8-byte exception header (byte 3: bit 5 = an 8-byte header, bits
 * 4..0 the exception index, bits 7..6 the direction — 0 from the UNI, 1 from the ANI; byte 7 the Ethertype's offset in the
 * Ethernet frame), then the frame. DATA (the formats): RFC 2516 §5 (PPPoE discovery), RFC 2131 §2-§3 (DHCP), the multicast
 * core's own parse of the header (omcid_mcc.c pkt_parse). No capture of a router's LAN side exists in the corpus (the reports
 * carry OMCI and counters only): these are built to the RFCs, as a router sends them (INFERENCE about a given router) */
static const u8 R_MAC[6] = { 0x02, 0x11, 0x22, 0x33, 0x44, 0x55 }, BNG_MAC[6] = { 0x00, 0xe0, 0xfc, 0x01, 0x02, 0x03 };
static u32 fr_eth(u8 *b, u8 idx, bool up, const u8 *dst, const u8 *src, s32 vid, u16 et)
{
	u32 n = 8;
	memset(b, 0, 8);
	b[3] = (u8)(0x20u | idx | (up ? 0u : 0x40u));
	b[7] = vid >= 0 ? 16 : 12;
	memcpy(b + n, dst, 6);
	memcpy(b + n + 6, src, 6);
	n += 12;
	if (vid >= 0) {
		set_be16(b + n, 0x8100);
		set_be16(b + n + 2, (u16)vid);
		n += 4;
	}
	set_be16(b + n, et);
	return n + 2;
}

/* a PPPoE discovery frame: code (0x09 PADI, 0x07 PADO, 0x19 PADR, 0x65 PADS), the Service-Name tag */
static u32 fr_pppoe(u8 *b, bool up, u8 code, s32 vid)
{
	static const u8 bc[6] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff };
	static const u8 body[10] = { 0x11, 0, 0, 0, 0, 4, 0x01, 0x01, 0, 0 };
	u8 idx = up && code == 0x09 ? 13 : 26;   /* PADI is broadcast: the PPPoE-discovery broadcast exception */
	u32 n = fr_eth(b, idx, up, up ? (code == 0x09 ? bc : BNG_MAC) : R_MAC, up ? R_MAC : BNG_MAC, vid, 0x8863);
	memcpy(b + n, body, sizeof body);
	b[n + 1] = code;
	return n + (u32)sizeof body;
}

/* a DHCP message (type 1 DISCOVER, 2 OFFER, 3 REQUEST, 5 ACK): IPv4 / UDP 68 -> 67 (or back), BOOTP with the router's chaddr,
 * the cookie, option 53. An OFFER to a broadcast-flag client goes to ff:..:ff (its chaddr names the router) */
static u32 fr_dhcp(u8 *b, bool up, u8 type, s32 vid, bool bcast)
{
	static const u8 bc[6] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff };
	u32 n = fr_eth(b, 20, up, up || bcast ? bc : R_MAC, up ? R_MAC : BNG_MAC, vid, 0x0800);
	u8 *ip = b + n, *u = ip + 20, *bt = u + 8;
	memset(ip, 0, 20 + 8 + 244);
	ip[0] = 0x45;
	ip[9] = 17;
	set_be16(ip + 2, 20 + 8 + 244);
	set_be16(u, up ? 68 : 67);
	set_be16(u + 2, up ? 67 : 68);
	bt[0] = up ? 1 : 2;
	memcpy(bt + 28, R_MAC, 6);
	bt[236] = 99;
	bt[237] = 130;
	bt[238] = 83;
	bt[239] = 99;
	bt[240] = 53;
	bt[241] = 1;
	bt[242] = type;
	bt[243] = 255;
	return n + 20 + 8 + 244;
}

static void feed(const u8 *b, u32 n, u32 now)
{
	struct omcid_ut_frame f;
	if (omcid_ut_parse(b, n, &f) == 0)
		omcid_ut_observe(&f, now);
}

/* the classifier on each kind, and what it must refuse */
static void t_untag_parse(void)
{
	u8 b[400];
	struct omcid_ut_frame f;
	u32 n;
	n = fr_pppoe(b, true, 0x09, -1);
	expect(omcid_ut_index(b, n) && omcid_ut_parse(b, n, &f) == 0 && f.up && f.vid == -1 && f.kind == OMCID_UT_K_REQUEST &&
	       f.proto == OMCID_UT_P_PPPOE && !memcmp(f.client, R_MAC, 6), "untag: an untagged PADI from the router = a request");
	n = fr_pppoe(b, false, 0x07, 47);
	expect(omcid_ut_parse(b, n, &f) == 0 && !f.up && f.vid == 47 && f.kind == OMCID_UT_K_ANSWER && !memcmp(f.client, R_MAC, 6),
	       "untag: a PADO on VLAN 47 to the router = an answer");
	n = fr_dhcp(b, true, 1, -1, false);
	expect(omcid_ut_parse(b, n, &f) == 0 && f.kind == OMCID_UT_K_REQUEST && f.proto == OMCID_UT_P_DHCP && f.msg == 1,
	       "untag: a DHCP DISCOVER = a request");
	n = fr_dhcp(b, false, 2, 2007, true);
	expect(omcid_ut_parse(b, n, &f) == 0 && f.kind == OMCID_UT_K_ANSWER && f.vid == 2007 && !memcmp(f.client, R_MAC, 6),
	       "untag: a broadcast DHCP OFFER names the router by its chaddr");
	n = fr_dhcp(b, true, 2, -1, false);
	expect(omcid_ut_parse(b, n, &f) < 0, "untag: an OFFER from the router's side is neither");
	n = fr_pppoe(b, true, 0x09, -1);
	b[3] = (u8)(0x20u | 23u);
	expect(!omcid_ut_index(b, n) && omcid_ut_parse(b, n, &f) < 0, "untag: an IGMP exception (index 23) is the multicast core's");
	n = fr_dhcp(b, true, 1, -1, false);
	{
		bool refused = true;
		/* each cut before the message type's byte (the last byte is the end option, not needed) in a buffer of exactly its
		 * size (ASan: no read past what arrived) */
		for (u32 cut = 1; cut < n - 1u; cut++) {
			u8 *h = malloc(cut);
			if (!h)
				break;
			memcpy(h, b, cut);
			refused = refused && omcid_ut_parse(h, cut, &f) < 0;
			free(h);
		}
		expect(refused, "untag: a DHCP DISCOVER cut short anywhere is refused, with no read past its end");
	}
}
OMCID_UTEST(t_untag_parse);

/* the CU line (W1068, 2026-11-03_r674_daniil_friend_cu): one bridge, the UNI port, four mappers filtered on 887 / 45 / 47 / 46,
 * P's ME 171 discards every tagged frame and adds VID 1 (in no filter) to untagged ones */
static void cu_line(void)
{
	static const u16 vid[4] = { 887, 45, 47, 46 };
	u16 itp[8];
	u8 c[21], row[16];
	fix(false);
	bridge(1);
	expect(port(0x0001, 1, 1, 1, 0x0101) == 0, "cu: the UNI port at P");
	for (u16 k = 0; k < 4; k++) {
		mk_gem_pair(&C, &M, &K, (u16)(0x8001 + k), (u16)(131 + 256 * k), (u32)(6 + k));
		for (u32 i = 0; i < 8; i++)
			itp[i] = (u16)(0x8001 + k);
		memset(c, 0, sizeof c);
		d1pm_content(c, 0xffff, itp, 0, 0, 0);
		(void)olt(OMCI_ACT_CREATE, 130, (u16)(1 + k), c, 21);
		(void)port((u16)(2 + k), 1, (u8)(2 + k), 3, (u16)(1 + k));
		(void)filter84((u16)(2 + k), &vid[k], 1, 0x10);
	}
	expect(ev171(0x0001, 2, 0x0101) == 0, "cu: P's ME 171");
	hexrow("f8 00 00 00 e8 00 00 00 c0 0f 00 00 00 0f 00 00", row);
	(void)ev_row(0x0001, row);
	hexrow("e8 00 00 00 e8 00 00 00 c0 0f 00 00 00 0f 00 00", row);
	(void)ev_row(0x0001, row);
	hexrow("f8 00 00 00 f8 00 00 00 00 0f 80 00 00 00 00 0c", row);   /* trace #647: untagged -> VID 1 */
	(void)ev_row(0x0001, row);
}

/* is V's identity row (R8: vi_core.c vt_row V:V) at P? */
static bool pass_row(u16 inst, u16 v)
{
	struct omcid_ev_rowinfo ri;
	u8 row[16];
	vi_row_tvlan(v, 8, v, 8, row);
	return omcid_ev_row_find(inst, row, &ri) && !memcmp(ri.data, row, 16);
}

static bool untag_row(u16 inst, u16 v)
{
	struct omcid_ev_rowinfo ri;
	u8 row[16];
	vi_row_untag(v, row);
	return omcid_ev_row_find(inst, row, &ri) && !memcmp(ri.data, row, 16);
}

/* R8 + R9 on the CU line: every service VLAN passes tagged; the router's untagged frames keep the OLT's own rule (untagged ->
 * VID 1, trace #647) though it reaches no service — W1131: the module chooses no VLAN for them, and no exception bit goes on */
static void t_place_hgu_cu(void)
{
	struct omcid_intent none, in;
	const struct omcid_pl_map *m = omcid_place_map();
	static const u16 vid[4] = { 887, 45, 47, 46 };
	bool all = true;
	memset(&none, 0, sizeof none);
	cu_line();
	expect(compile(&none) > 0, "hgu cu: compiled");
	for (u32 k = 0; k < 4; k++)
		all = all && pass_row(0x0001, vid[k]) && svc_by((u16)(2 + k)) && !strcmp(svc_by((u16)(2 + k))->delivered, "yes") &&
		      svc_by((u16)(2 + k))->us[0].router_vid == vid[k] && svc_by((u16)(2 + k))->us[0].olt_vid == vid[k];
	expect(all, "hgu cu (R8): 887 / 45 / 47 / 46 each pass to the router as they are, each service yes");
	expect(ov_rule_n(8) == 4 && !strcmp(svc_by(2)->decision, "passed") && svc_by(2)->plan.nvids == 1 && svc_by(2)->plan.vids[0] == 887 &&
	       svc_by(2)->plan.nolt == 0 && svc_by(2)->plan.has_point && svc_by(2)->plan.point_cls == 11 && svc_by(2)->plan.point_present,
	       "hgu cu: four R8 rows; bp 0x0002's plan: VLAN 887, the OLT's rows give it nothing, its point the module's PPTP");
	all = true;
	for (u32 k = 0; k < 4; k++)
		all = all && !untag_row(0x0001, vid[k]);
	expect(m->ut.source == OMCID_PL_UT_OLT && m->ut.vid == 1 && ov_rule_n(9) == 0 && all && strstr(m->ut.why, "reaches no service"),
	       "hgu cu (R9): the OLT's own rule (untagged -> 1) stands though it reaches no service: no VLAN chosen, none tried");
	expect(strstr(svc_doc_now(), "\"untagged\":{\"source\":\"olt\",\"olt_vid\":1,\"pcp\":null,\"why\":") != NULL &&
	       !strstr(svc_doc_now(), "\"candidates\"") && !strstr(svc_doc_now(), "\"trial\""),
	       "hgu cu: the document says so (no candidates, no trial)");
	omcid_svc_tick(&C, 1500);
	omcid_svc_tick(&C, 600000);
	expect(!omcid_ut_exc_on() && !(g_exc_in[g_lan_prof[OMCID_UT_LAN_PORT]] & OMCID_UT_EXC_MASK) && ov_rule_n(9) == 0,
	       "hgu cu: ten minutes on -> the packet engine untouched, still nothing chosen");
	/* the owner's settings win: uvlan 47 -> 47 untagged; tvlan 900:887 -> 887 is not passed as it is; mgmt 46 -> 46 is not */
	cu_line();
	(void)omcid_svc_intent_parse("47", "900:887", "46", &in);
	(void)compile(&in);
	expect(m->ut.source == OMCID_PL_UT_OWNER && untag_row(0x0001, 47) && !pass_row(0x0001, 47) && !pass_row(0x0001, 887) &&
	       !pass_row(0x0001, 46) && pass_row(0x0001, 45),
	       "hgu cu: the owner's uvlan / tvlan / mgmt_vlan win -> 47 untagged; 47 / 887 / 46 not passed, 45 is");
	expect(svc_by(4) && svc_by(4)->decision && !strcmp(svc_by(4)->decision, "owner_override") && svc_by(4)->purpose_src &&
	       !strcmp(svc_by(4)->purpose_src, "owner") && !strcmp(svc_by(4)->purpose, "internet"),
	       "hgu cu: bp 0x0004 decision owner_override, the internet by the owner's PVID");
}
OMCID_UTEST(t_place_hgu_cu);

/* the VEIP line (Daniil / tester2, 2026-10-23_r660_daniil_veip: trace #971-#976): the VEIP's ME 171 has only the single-tagged
 * default (pass); the mapper takes 2007 — W1131: 2007 reaches the router tagged, as the OLT set it (the untagged default passes
 * untagged frames unchanged; no service takes them) */
static void veip_line(bool explicit_2007)
{
	u16 f2007 = 2007, itp[8];
	u8 c[21], row[16];
	fix(true);
	bridge(1);
	expect(port(0x5901, 1, 1, 11, 0x0e01) == 0, "veip: the VEIP port at P");
	mk_gem_pair(&C, &M, &K, 0x8001, 540, 6);
	for (u32 i = 0; i < 8; i++)
		itp[i] = 0x8001;
	memset(c, 0, sizeof c);
	d1pm_content(c, 0xffff, itp, 0, 0, 0);
	(void)olt(OMCI_ACT_CREATE, 130, 0x0001, c, 21);
	(void)port(0x1801, 1, 4, 3, 0x0001);
	(void)filter84(0x1801, &f2007, 1, 0x10);
	mk_gem_pair(&C, &M, &K, 0x8020, 4094, 9);
	me_set(266, 0x8020, 2, 6);
	(void)port(0x2820, 1, 2, 5, 0x8020);
	expect(ev171(0x5901, 10, 0x0e01) == 0, "veip: the VEIP's ME 171");
	hexrow("f8 00 00 00 e8 00 00 00 00 0f 00 00 00 0f 00 00", row);
	(void)ev_row(0x5901, row);
	if (explicit_2007) {
		vi_row_tvlan(100, 8, 2007, 8, row);   /* a row of the OLT's sends 2007 already (router VID 100) */
		(void)ev_row(0x5901, row);
	}
}

static void t_place_hgu_veip(void)
{
	struct omcid_intent none;
	const struct omcid_pl_map *m = omcid_place_map();
	const struct omcid_pl_svc *s;
	memset(&none, 0, sizeof none);
	veip_line(false);
	expect(compile(&none) >= 0, "hgu veip: compiled");
	s = svc_by(0x1801);
	expect(m->ut.source == OMCID_PL_UT_OLT && m->ut.vid == OMCID_PL_VID_UNTAGGED && !untag_row(0x5901, 2007) && ov_rule_n(8) == 0 &&
	       ov_rule_n(9) == 0, "hgu veip (R9): the OLT's rule stands (untagged unchanged), no row invented; R8 nothing (2007 passes)");
	expect(s && !strcmp(s->delivered, "yes") && s->nus == 1 && s->us[0].router_vid == 2007 && s->us[0].olt_vid == 2007 &&
	       s->r_vid == 2007 && !strcmp(s->d_choice, "tagged") && !strcmp(s->d_by, "engine") && s->plan.point_cls == 329,
	       "hgu veip: the service yes — 2007 > 2007, tagged, as the OLT set the VEIP");
	/* the owner's choice on it: uvlan 2007 = the row W1090 placed by itself (byte for byte the setting's) */
	{
		struct omcid_intent u;
		(void)omcid_svc_intent_parse("2007", NULL, NULL, &u);
		(void)compile(&u);
		s = svc_by(0x1801);
		expect(m->ut.source == OMCID_PL_UT_OWNER && untag_row(0x5901, 2007) && s && s->r_vid == OMCID_PL_VID_UNTAGGED &&
		       !strcmp(s->d_choice, "untagged") && !strcmp(s->d_by, "owner") && !strcmp(s->purpose_src, "owner"),
		       "hgu veip: uvlan 2007 -> untagged > 2007, by the owner");
	}
}
OMCID_UTEST(t_place_hgu_veip);

/* the CTC line (2026-11-03_r674_daniil_friend_ctc: trace #455, #457): the GEM IW port takes every VID (ME 84, no entry), P's
 * ME 171 adds 2001 to untagged frames and DISCARDS every single-tagged one — the OLT's untagged rule reaches the service (kept),
 * R8 turns the any-VID discard into a pass (a router's IPTV VLANs get through) */
static void t_place_hgu_ctc(void)
{
	struct omcid_intent none;
	const struct omcid_pl_map *m = omcid_place_map();
	const struct omcid_pl_svc *s;
	struct omcid_ev_rowinfo ri;
	u8 row[16], pass[16];
	memset(&none, 0, sizeof none);
	fix(false);
	bridge(1);
	expect(port(0x2081, 1, 1, 1, 0x0101) == 0, "ctc: the UNI port at P");
	mk_gem_pair(&C, &M, &K, 0x0108, 264, 6);
	(void)port(0x0101, 1, 2, 5, 0x0108);
	(void)filter84(0x0101, NULL, 0, 0);
	expect(ev171(0xf201, 2, 0x0101) == 0, "ctc: P's ME 171 (the OLT's id 0xf201)");
	hexrow("f8 00 00 00 f8 00 00 00 00 0f 80 00 00 00 3e 88", row);
	(void)ev_row(0xf201, row);
	hexrow("f8 00 00 00 88 00 00 00 c0 0f 80 00 00 0f 80 00", row);
	(void)ev_row(0xf201, row);
	expect(compile(&none) > 0, "hgu ctc: compiled");
	s = svc_by(0x0101);
	hexrow("f8 00 00 00 88 00 00 00 00 0f 00 00 00 0f 00 00", pass);
	expect(m->ut.source == OMCID_PL_UT_OLT && m->ut.vid == 2001 && ov_rule_n(9) == 0,
	       "hgu ctc (R9): the OLT's untagged rule (-> 2001) reaches the service -> kept");
	expect(omcid_ev_row_find(0xf201, pass, &ri) && !memcmp(ri.data, pass, 16) && ov_rule_n(8) == 1,
	       "hgu ctc (R8): the any-VID DISCARD becomes a pass (its filter kept)");
	expect(s && !strcmp(s->delivered, "yes") && s->plan.any && s->plan.nolt == 1 && s->plan.olt[0].router_vid == OMCID_PL_VID_UNTAGGED &&
	       s->plan.olt[0].olt_vid == 2001 && !strcmp(s->purpose, "internet") && s->purpose_src &&
	       !strcmp(s->purpose_src, "olt_rule") && s->decision && !strcmp(s->decision, "translated"),
	       "hgu ctc: the service yes; its plan: every VID, the OLT's untagged > 2001; the internet by the OLT's rule (translated)");
	{
		bool any = false;
		for (u8 k = 0; s && k < s->nus; k++)
			any = any || (s->us[k].router_vid == OMCID_PL_VID_ANY && s->us[k].olt_vid == OMCID_PL_VID_ANY);
		expect(any, "hgu ctc: ... and any > any for the router's tagged VLANs");
	}
	expect(strstr(svc_doc_now(), "\"plan\":{\"point\":{\"class\":11,\"inst\":257,\"present\":true},\"any\":true,\"vids\":[],"
				     "\"olt\":[{\"router_vid\":\"untagged\",\"olt_vid\":2001}]}") != NULL, "hgu ctc: the document's plan member");
}
OMCID_UTEST(t_place_hgu_ctc);

/* TASKS #700 (W1090): an RF video output the OLT set up (MEO's slot-3 video card, tester log 2026-10-28) is a service the
 * module cannot deliver — `video:0x0301`, role rf, reason needs_rf, tv — whether its Set unlocked the PPTP video UNI or wrote no
 * administrative state; a locked one (the OLT switched it off) is none. The module has no ME 82: the default policy stores the
 * Sets. Mutants rf_never / rf_locked_counts */
static const struct omcid_pl_svc *svc_video_of(u16 inst)
{
	const struct omcid_pl_map *m = omcid_place_map();
	for (u32 i = 0; i < m->nsvc; i++)
		if (m->svc[i].video && m->svc[i].tp_inst == inst)
			return &m->svc[i];
	return NULL;
}

static void t_place_rf_video(void)
{
	struct omcid_intent none;
	const struct omcid_pl_svc *s;
	const u8 unlock[3] = { 0x80, 0x00, 0x00 }, lock[3] = { 0x80, 0x00, 0x01 }, arc[3] = { 0x20, 0x00, 0x00 };
	memset(&none, 0, sizeof none);
	fix(false);
	bridge(1);
	expect(port(0x2081, 1, 1, 1, 0x0101) == 0, "rf: the UNI port at P");
	expect(olt(OMCI_ACT_SET, 82, 0x0301, unlock, 3) == OMCI_MR_OK && omcid_accept_kind(82, 0x0301, NULL) == 2,
	       "rf: the OLT unlocks PPTP video UNI 0x0301 the module lacks: answered done, stored");
	expect(olt(OMCI_ACT_SET, 82, 0x0302, lock, 3) == OMCI_MR_OK, "rf: ... and locks 0x0302");
	expect(olt(OMCI_ACT_SET, 82, 0x0303, arc, 3) == OMCI_MR_OK, "rf: ... and writes 0x0303's ARC only");
	expect(compile(&none) >= 0, "rf: compiled");
	s = svc_video_of(0x0301);
	expect(s && !strcmp(s->role, "rf") && !strcmp(s->delivered, "no") && s->absent_uni && s->reason &&
	       !strcmp(s->reason, "needs_rf") && s->decision && !strcmp(s->decision, "not_delivered") && !strcmp(s->purpose, "tv") &&
	       s->purpose_src && !strcmp(s->purpose_src, "rf_video") && s->plan.has_point && s->plan.point_cls == 82 &&
	       s->plan.point_inst == 0x0301 && !s->plan.point_present && s->r_vid == OMCID_PL_VID_NULL,
	       "rf: unlocked -> a tv service, not delivered: needs_rf (its point ME 82 0x0301, not present)");
	expect(!svc_video_of(0x0302), "rf: locked -> no service");
	expect(svc_video_of(0x0303) != NULL, "rf: no administrative state written -> set up");
	expect(strstr(svc_doc_now(), "{\"id\":\"video:0x0301\",\"bridge\":null,\"ani\":null,\"gems\":[],\"gem_ports\":[],\"mc\":false,"
				     "\"us\":[],\"ds\":[],\"role\":\"rf\",\"delivered\":\"no\"") != NULL,
	       "rf: the document's entry (no bridge, no ANI side, no GEM port)");
	expect(olt(OMCI_ACT_SET, 82, 0x0301, lock, 3) == OMCI_MR_OK && compile(&none) >= 0 && !svc_video_of(0x0301),
	       "rf: the OLT locks 0x0301 later -> the service goes");
}
OMCID_UTEST(t_place_rf_video);

/* ============================================================== TASKS #717 (W1123): R8's IP-host arm, defects A / B, delivery */
/* thaad's line (tester_logs/2026-11-05_r674_fs_thaad, W1121 §1 — DATA, the recording's Create bodies): one bridge 0; GEM IW TP
 * ports 0x0001-0x0003 (GEM 1418 / 2698 / 3997) filtering 10 / 20 / 30; the router's PPTP port 0x0004 filtering 10 with
 * forward operation `lan_op` (4 on the line); the OLT's IP-host port 0x0005 (TP type 4 -> ME 134 0) filtering 30 — every other
 * filter forward operation 4; no ME 171 (the OLT's ME 78 0x0101 left out: t_place_host_me78 adds it). `host` false: no IP-host
 * port (defect B's line) */
static void thaad_line(bool host, u8 lan_op)
{
	static const u16 gem[3] = { 1418, 2698, 3997 }, vid[3] = { 10, 20, 30 };
	fix(false);
	bridge(0x0000);
	for (u16 i = 0; i < 3; i++) {
		mk_gem_pair(&C, &M, &K, (u16)(i + 1u), gem[i], 20u + i);
		expect(port((u16)(i + 1u), 0x0000, (u8)(i + 1u), 5, (u16)(i + 1u)) == 0, "host: a GEM IW TP bridge port");
		(void)filter84((u16)(i + 1u), &vid[i], 1, 4);
	}
	expect(port(0x0004, 0x0000, 4, 1, 0x0101) == 0, "host: the router's bridge port");
	(void)filter84(0x0004, &vid[0], 1, lan_op);
	if (host) {
		expect(port(0x0005, 0x0000, 5, 4, 0x0000) == 0, "host: the OLT's IP-host bridge port (TP type 4 -> ME 134 0)");
		(void)filter84(0x0005, &vid[2], 1, 4);
	}
}

/* the router's port's ME 84 list as the overlay wants it in force: the VIDs of its attribute 1 up to attribute 3's count */
static u8 lan_list(u16 *v, u8 max)
{
	const struct omcid_ov *l = ov_find(OMCID_OV_ATTR, 84, 0x0004, 1), *c = ov_find(OMCID_OV_ATTR, 84, 0x0004, 3);
	u8 n = 0;
	if (!l || !c)
		return 0;
	for (u8 i = 0; i < c->val[0] && i < 12 && n < max; i++)
		v[n++] = (u16)(((u32)l->val[2 * i] << 8 | l->val[2 * i + 1]) & 0x0fffu);
	return n;
}

static bool svc_pair(const struct omcid_pl_svc *s, bool up, s32 router, s32 olt_vid)
{
	const struct omcid_pl_vid *a = up ? s->us : s->ds;
	u8 n = up ? s->nus : s->nds;
	for (u8 k = 0; s && k < n; k++)
		if (a[k].router_vid == router && a[k].olt_vid == olt_vid)
			return true;
	return false;
}

/* R8's IP-host arm on thaad's shape: VLAN 30, which the OLT ends at the ONT's own IP host, reaches the router both ways with no
 * setting — the router's port admits it (an overlay: the OLT reads back its own list), R9 still takes untagged -> 10 alone;
 * defect A (the shared bridge recognised); the document's delivery / ip_host members */
static void t_place_host(void)
{
	struct omcid_intent none;
	const struct omcid_pl_map *m = omcid_place_map();
	const struct omcid_pl_svc *s;
	u16 v[12];
	u8 b[24];
	memset(&none, 0, sizeof none);
	thaad_line(true, 4);
	{
		/* the IP host's MAC as the OLT last read it (attr 2 at offset 1; a locally administered stand-in) */
		static const u8 mac[6] = { 0x02, 0x00, 0x5e, 0x10, 0x00, 0x01 };
		struct me *h = mib_me_find(&M, 134, 0);
		if (h)
			memcpy(h->data + 1, mac, 6);
	}
	expect(compile(&none) > 0, "host: compiled");
	expect(lan_list(v, 12) == 2 && v[0] == 10 && v[1] == 30 && ov_find(OMCID_OV_ATTR, 84, 0x0004, 1)->rule == 8,
	       "host: the router's port admits 10 and 30 (R8's IP-host arm, an overlay of its ME 84)");
	expect(olt_get(84, 0x0004, 1, b, 24) == 0 && b[0] == 0 && b[1] == 10 && !b[2] && !b[3],
	       "host: the OLT reads back its own list (10 alone)");
	expect(m->ut.source == OMCID_PL_UT_OLT && ov_rule_n(9) == 0,
	       "host r9: the OLT's handling of the router's port stands: no VLAN given to its untagged frames (W1131)");
	s = svc_by(0x0003);
	expect(s && !strcmp(s->delivered, "yes") && svc_pair(s, true, 30, 30) && svc_pair(s, false, 30, 30) && s->host.has &&
	       s->host.port == 0x0005 && s->host.cls == 134 && s->host.inst == 0 && s->host.vid == 30 && s->host.passed &&
	       !s->host.kept && !s->host.sip && !s->host.address && (s->rules & (1u << 7)) && !strcmp(s->decision, "passed"),
	       "host: bp 0x0003 (30) delivered both ways 30 <-> 30, its IP host 0x0005 -> 134 0, passed, R8, decision passed");
	expect(s && !strcmp(s->purpose, "unknown") && !s->purpose_src && !s->reason && s->r_vid == 30 &&
	       !strcmp(s->d_choice, "tagged") && !strcmp(s->d_by, "engine") && s->d_olt_vid == 30,
	       "host: no SIP from the OLT -> purpose unknown (never guessed); the router sends 30; delivery tagged by the engine");
	s = svc_by(0x0001);
	expect(s && !strcmp(s->delivered, "yes") && !strcmp(s->purpose, "internet") && !s->host.has &&
	       !strcmp(s->d_choice, "tagged") && !strcmp(s->d_by, "engine") && s->d_olt_vid == 10,
	       "host: bp 0x0001 (10) the internet, tagged as the OLT set the router's port (W1131)");
	s = svc_by(0x0002);
	expect(s && !strcmp(s->delivered, "no") && !s->host.has && !strcmp(s->reason, "no_vlan_match") &&
	       !strcmp(s->d_choice, "none") && s->d_olt_vid == 20,
	       "host: bp 0x0002 (20: no endpoint at all) not delivered, no IP host, delivery none");
	expect(strstr(svc_doc_now(), "\"delivery\":{\"choice\":\"tagged\",\"by\":\"engine\",\"olt_vid\":30},\"ip_host\":{\"port\":5,"
				     "\"class\":134,\"inst\":0,\"vid\":30,\"passed\":true,\"kept\":null,\"address\":null,\"sip\":false,"
				     "\"mac\":\"02:00:5e:10:00:01\"}") != NULL, "host: the document's delivery and ip_host members (the MAC)");
	expect(strstr(svc_doc_now(), "\"delivery\":{\"choice\":\"none\",\"by\":\"engine\",\"olt_vid\":20},\"ip_host\":null") != NULL,
	       "host: ... and bp 0x0002's");
	svc_doc_write("service_map.ip_host.json", svc_doc_now());   /* status_check.py: the schema, ip_host.mac personal */
	/* the owner's choices on the service (uvlan / tvlan naming its VLAN, applied through R7; the router's port still admits 30) */
	(void)omcid_svc_intent_parse("30", NULL, NULL, &none);
	(void)compile(&none);
	s = svc_by(0x0003);
	expect(s && !strcmp(s->delivered, "yes") && svc_pair(s, true, OMCID_PL_VID_UNTAGGED, 30) && !strcmp(s->d_choice, "untagged") &&
	       !strcmp(s->d_by, "owner") && !strcmp(s->purpose, "unknown") && lan_list(v, 12) == 2,
	       "host owner: uvlan 30 -> the router's untagged frames to 30, by the owner; never named the internet");
	expect(svc_by(0x0001) && !strcmp(svc_by(0x0001)->delivered, "yes") && !strcmp(svc_by(0x0001)->d_choice, "tagged") &&
	       !strcmp(svc_by(0x0001)->purpose, "internet") && !strcmp(svc_by(0x0001)->purpose_src, "only_service"),
	       "host owner: ... 10 then reaches the router tagged (the internet: the one unnamed service)");
	(void)omcid_svc_intent_parse(NULL, "100:30", NULL, &none);
	(void)compile(&none);
	s = svc_by(0x0003);
	expect(s && !strcmp(s->delivered, "yes") && svc_pair(s, true, 100, 30) && s->r_vid == 100 && !strcmp(s->d_choice, "vlan") &&
	       !strcmp(s->d_by, "owner") && !strcmp(s->decision, "owner_override") && m->tr_st[0].carried == 1,
	       "host owner: tvlan 100:30 -> the router sends 100, delivery vlan by the owner, the setting carried");
	(void)omcid_svc_intent_parse(NULL, "30:30", NULL, &none);
	(void)compile(&none);
	s = svc_by(0x0003);
	expect(s && !strcmp(s->d_choice, "tagged") && !strcmp(s->d_by, "owner"), "host owner: tvlan 30:30 -> tagged, by the owner");
	/* the exceptions: the owner's management VLAN, the OLT's own addressing of the IP host, two takers, a router port's filter
	 * that cannot take one more VID — each kept on the module and said */
	(void)omcid_svc_intent_parse(NULL, NULL, "30", &none);
	(void)compile(&none);
	s = svc_by(0x0003);
	expect(s && !strcmp(s->delivered, "no") && s->host.has && !s->host.passed && s->host.kept &&
	       !strcmp(s->host.kept, "mgmt_vlan") && !strcmp(s->reason, "module_ip_host") && !strcmp(s->purpose, "management") &&
	       !ov_find(OMCID_OV_ATTR, 84, 0x0004, 1), "host mgmt: mgmt_vlan 30 keeps it on the module (the router's port as the OLT made it)");
	memset(&none, 0, sizeof none);
	thaad_line(true, 4);
	{
		u8 c[3] = { 0x80, 0x00, 0x01 };   /* IP options: DHCP enabled */
		expect(olt(OMCI_ACT_SET, 134, 0, c, 3) == 0, "host addr: the OLT enables DHCP on ME 134 0");
	}
	(void)compile(&none);
	s = svc_by(0x0003);
	expect(s && !strcmp(s->delivered, "no") && !s->host.passed && s->host.kept && !strcmp(s->host.kept, "olt_address") &&
	       s->host.address && !strcmp(s->host.address, "dhcp") && !ov_find(OMCID_OV_ATTR, 84, 0x0004, 1) &&
	       ov_rule_n(9) == 0, "host addr: the OLT addresses the IP host itself -> kept on the module, address dhcp");
	{
		u8 c[3] = { 0x80, 0x00, 0x00 };   /* DHCP off, no address */
		(void)olt(OMCI_ACT_SET, 134, 0, c, 3);
	}
	(void)compile(&none);
	expect(svc_by(0x0003) && svc_by(0x0003)->host.passed && !svc_by(0x0003)->host.address,
	       "host addr: the OLT takes its addressing back -> passed again");
	thaad_line(true, 4);
	{
		u16 thirty = 30;
		mk_gem_pair(&C, &M, &K, 0x0006, 4000, 30);
		expect(port(0x0006, 0x0000, 6, 5, 0x0006) == 0, "host dup: a second GEM IW TP port");
		(void)filter84(0x0006, &thirty, 1, 4);
	}
	(void)compile(&none);
	s = svc_by(0x0003);
	expect(s && !s->host.passed && s->host.kept && !strcmp(s->host.kept, "two_services") && !ov_find(OMCID_OV_ATTR, 84, 0x0004, 1) &&
	       svc_by(0x0006) && svc_by(0x0006)->host.has && svc_by(0x0006)->host.kept && !strcmp(svc_by(0x0006)->host.kept, "two_services") &&
	       !strcmp(svc_by(0x0006)->reason, "module_ip_host"),
	       "host dup: two services take 30 -> not passed (it would go up both), each one says so");
	thaad_line(true, 0x0c);   /* the router's port filters on the whole TCI (VID + priority) */
	(void)compile(&none);
	s = svc_by(0x0003);
	{
		bool said = false;
		for (u32 i = 0; i < m->nconf; i++)
			said = said || (m->conf[i].rule == 8 && strstr(m->conf[i].text, "VLAN 30 ends at the module's IP host") &&
					strstr(m->conf[i].text, "cannot admit"));
		expect(s && !s->host.passed && s->host.kept && !strcmp(s->host.kept, "router_filter") && said &&
		       !ov_find(OMCID_OV_ATTR, 84, 0x0004, 1),
		       "host filter: a TCI list (30 at one priority only) -> not passed, a conflict says why");
	}
	/* SIP from the OLT (stored by the default policy: omcid models no ME 150) -> voice; kept by the owner -> needs_phone */
	thaad_line(true, 4);
	{
		u8 c[2] = { 0, 0 };
		(void)olt(OMCI_ACT_CREATE, 150, 0x0001, c, 2);
		expect(omcid_accept_kind(150, 0x0001, NULL) == 1 && omcid_accept_class_held(150), "host sip: the OLT's SIP agent stored");
	}
	(void)compile(&none);
	s = svc_by(0x0003);
	expect(s && s->host.sip && !strcmp(s->purpose, "voice") && !strcmp(s->purpose_src, "sip") && !strcmp(s->delivered, "yes"),
	       "host sip: the OLT set up SIP -> voice, and delivered to the router");
	(void)omcid_svc_intent_parse(NULL, NULL, "30", &none);
	(void)compile(&none);
	s = svc_by(0x0003);
	expect(s && !strcmp(s->delivered, "no") && !strcmp(s->reason, "needs_phone"), "host sip: kept on the module -> needs_phone");
	/* mutant: no IP-host port -> 30 ends nowhere: nothing added, not delivered */
	memset(&none, 0, sizeof none);
	thaad_line(false, 4);
	(void)compile(&none);
	s = svc_by(0x0003);
	expect(s && !strcmp(s->delivered, "no") && !s->host.has && !ov_find(OMCID_OV_ATTR, 84, 0x0004, 1),
	       "host mutant: no IP-host port -> nothing added, 30 not delivered");
}
OMCID_UTEST(t_place_host);

/* W1131 (thaad r677, 2026-11-06; the user: "We should deliver the traffic as the OLT requests unless we cannot do it physically
 * because the hardware is not capable"): thaad's own shape — the router's bridge port 0x0004 on PPTP 0x0101 with ME 84 VLAN 10,
 * forward operation 4 (tagged by VID, untagged discarded), no ME 171, no ME 78 (his OLT's Create was refused on the unit,
 * result 3: the r674 recording) — delivers VLAN 10 TAGGED both ways, as his OLT asked and as r674 did; no row is invented for
 * the router's untagged frames. The owner's one-step changes (the Connection page's Change…, connection.js deliveryEdit:
 * untagged = uvlan V, tagged = tvlan "V:V") do what they say. DATA (W1131): the r674 recording replayed through r677's omcid,
 * ME 78 left out, gave the tester's r677 map (untagged -> 10, 10 -> untagged downstream) — the shape the first check refuses */
static void t_place_r9_delivery(void)
{
	struct omcid_intent in;
	const struct omcid_pl_map *m = omcid_place_map();
	const struct omcid_pl_svc *s;
	memset(&in, 0, sizeof in);
	thaad_line(true, 4);
	expect(compile(&in) > 0, "r9 delivery: compiled");
	s = svc_by(0x0001);
	expect(m->ut.source == OMCID_PL_UT_OLT && ov_rule_n(9) == 0 && ov_rule_n(7) == 0 && s &&
	       svc_pair(s, true, 10, 10) && svc_pair(s, false, 10, 10) && !svc_pair(s, true, OMCID_PL_VID_UNTAGGED, 10) &&
	       !svc_pair(s, false, OMCID_PL_VID_UNTAGGED, 10) && !strcmp(s->d_choice, "tagged") && !strcmp(s->d_by, "engine") &&
	       s->r_vid == 10 && !strcmp(s->decision, "passed"),
	       "r9 delivery olt: as the OLT set the router's port -> VLAN 10 tagged both ways, no untagged row invented (r677's regression)");
	expect(strstr(m->ut.why, "no service") != NULL && m->ut.vid == OMCID_PL_VID_UNTAGGED,
	       "r9 delivery olt: untagged frames cross P unchanged and no service takes them: said");
	(void)omcid_svc_intent_parse(NULL, "10:10", NULL, &in);
	expect(compile(&in) > 0, "r9 delivery tvlan: compiled");
	s = svc_by(0x0001);
	expect(m->ut.source == OMCID_PL_UT_OLT && s && svc_pair(s, true, 10, 10) && svc_pair(s, false, 10, 10) &&
	       !svc_pair(s, false, OMCID_PL_VID_UNTAGGED, 10) && !svc_pair(s, true, OMCID_PL_VID_UNTAGGED, 10) &&
	       !strcmp(s->d_choice, "tagged") && !strcmp(s->d_by, "owner") && !strcmp(s->decision, "owner_override"),
	       "r9 delivery tvlan: tvlan 10:10 (Change… -> tagged) -> VLAN 10 tagged both ways, by the owner");
	(void)omcid_svc_intent_parse("10", NULL, NULL, &in);
	expect(compile(&in) > 0, "r9 delivery uvlan: compiled");
	s = svc_by(0x0001);
	expect(m->ut.source == OMCID_PL_UT_OWNER && m->ut.vid == 10 && s && svc_pair(s, true, OMCID_PL_VID_UNTAGGED, 10) &&
	       svc_pair(s, false, OMCID_PL_VID_UNTAGGED, 10) && !svc_pair(s, false, 10, 10) && !strcmp(s->d_choice, "untagged") &&
	       !strcmp(s->d_by, "owner") && !strcmp(s->purpose_src, "owner"),
	       "r9 delivery uvlan: uvlan 10 (Change… -> untagged) -> VLAN 10 untagged both ways, by the owner (downstream never 10 -> 10)");
}
OMCID_UTEST(t_place_r9_delivery);

/* defect B (W1121 §3): a translation whose VID the router's own bridge port drops reaches no service — the map said `yes` /
 * owner_override for thaad's tvlan 30:30 while the GPE dropped 30 at the router's port (the line without its IP-host port,
 * so nothing admits 30 there) */
static void t_place_host_defect_b(void)
{
	struct omcid_intent in;
	const struct omcid_pl_svc *s;
	thaad_line(false, 4);
	(void)omcid_svc_intent_parse(NULL, "30:30", NULL, &in);
	(void)compile(&in);
	s = svc_by(0x0003);
	expect(s && !strcmp(s->delivered, "no") && !svc_pair(s, true, 30, 30) && omcid_place_map()->tr_st[0].carried == 0 &&
	       strstr(omcid_place_map()->tr_st[0].why, "does not admit VLAN 30"),
	       "defect b: tvlan 30:30 in force, but the router's port drops 30 -> bp 0x0003 not delivered, the setting not carried");
}
OMCID_UTEST(t_place_host_defect_b);

/* the same line with the OLT's ME 78 holding the router point's slot (the corpus replay's zero body: modes "as is") — the
 * pass-through needs only the router's port to admit 30 */
static void t_place_host_me78(void)
{
	struct omcid_intent none;
	const struct omcid_pl_svc *s;
	memset(&none, 0, sizeof none);
	thaad_line(true, 4);
	expect(me78(0x0101, 0, 0, 0, 0, 0) == 0, "host 78: ME 78 0x0101 (the zero body) accepted");
	(void)compile(&none);
	s = svc_by(0x0003);
	expect(s && !strcmp(s->delivered, "yes") && svc_pair(s, true, 30, 30) && svc_pair(s, false, 30, 30) && s->host.passed &&
	       strstr(s->why, "ME 78 0x0101"), "host 78: a ME 78 at the router point (as is) -> 30 delivered both ways");
}
OMCID_UTEST(t_place_host_me78);

/* defect A (W1121 §2) in another bridge: an IP host alone on its bridge with an ANI port (no UNI-side port of the OLT's) — the
 * service ends at the module's IP host, kept (no port of the router's is there) */
static void t_place_host_other_bridge(void)
{
	struct omcid_intent none;
	const struct omcid_pl_svc *s;
	u16 fifty = 50;
	memset(&none, 0, sizeof none);
	thaad_line(false, 4);
	bridge(0x0001);
	mk_gem_pair(&C, &M, &K, 0x0007, 4001, 31);
	expect(port(0x0007, 0x0001, 1, 5, 0x0007) == 0 && port(0x0008, 0x0001, 2, 4, 0x0000) == 0, "host bridge: bridge 1's ports");
	(void)filter84(0x0007, &fifty, 1, 4);
	(void)compile(&none);
	s = svc_by(0x0007);
	expect(s && !strcmp(s->delivered, "no") && s->host.has && s->host.port == 0x0008 && s->host.vid == 50 && !s->host.passed &&
	       s->host.kept && !strcmp(s->host.kept, "other_bridge") && !strcmp(s->reason, "module_ip_host") &&
	       !strcmp(s->d_choice, "none") && s->d_olt_vid == OMCID_PL_VID_NULL,
	       "host bridge: its own bridge -> ends at the module's IP host, kept (other_bridge), not choosable");
}
OMCID_UTEST(t_place_host_other_bridge);

/* the service-level check: armed by a router-side change after the start (never by the start), answered / unanswered /
 * no_request — what the agent's revert timer reads */
static void t_untag_check(void)
{
	struct omcid_intent a, b;
	const struct omcid_ut_state *t = omcid_ut_state();
	u8 f[400];
	u32 n;
	veip_line(false);
	(void)omcid_svc_intent_parse(NULL, NULL, NULL, &a);
	(void)omcid_svc_intent_parse("2007", NULL, NULL, &b);
	omcid_svc_init(&C);
	(void)omcid_svc_intent_set(&C, &b);
	expect(t->check == OMCID_UT_C_OFF, "check: the start's settings arm nothing");
	(void)omcid_svc_intent_set(&C, &b);
	expect(t->check == OMCID_UT_C_OFF, "check: the same settings again arm nothing");
	(void)omcid_svc_intent_set(&C, &a);
	expect(t->check == OMCID_UT_C_WATCHING, "check: uvlan cleared on a reload -> watching");
	omcid_svc_tick(&C, 1000);
	expect(omcid_ut_exc_on(), "check: ... with the exception bits set");
	n = fr_dhcp(f, true, 1, -1, false);
	feed(f, n, 1100);
	n = fr_dhcp(f, false, 2, 2007, true);
	f[n - 244 + 28 + 5] ^= 0x01;   /* the OFFER's chaddr: another host's */
	feed(f, n, 1150);
	omcid_svc_tick(&C, 1160);
	expect(t->check == OMCID_UT_C_WATCHING && !t->check_answers, "check: an answer to another host's MAC is none of the router's");
	f[n - 244 + 28 + 5] ^= 0x01;
	feed(f, n, 1200);
	omcid_svc_tick(&C, 1300);
	expect(t->check == OMCID_UT_C_ANSWERED && t->check_vid == 2007 && t->check_proto == OMCID_UT_P_DHCP && !omcid_ut_exc_on() &&
	       strstr(svc_doc_now(), "\"service_check\":{\"state\":\"answered\",\"proto\":\"dhcp\",\"vid\":2007,"),
	       "check: the router's DISCOVER answered on 2007 -> answered, said; the bits cleared");
	(void)omcid_svc_intent_set(&C, &b);
	n = fr_dhcp(f, true, 1, -1, false);
	feed(f, n, 2000);
	feed(f, n, 6000);
	omcid_svc_tick(&C, 2000 + OMCID_UT_CHECK_MS);
	expect(t->check == OMCID_UT_C_UNANSWERED && t->check_requests == 2, "check: two requests, no answer in the window -> unanswered");
	(void)omcid_svc_intent_set(&C, &a);
	omcid_svc_tick(&C, 10000 + OMCID_UT_CHECK_MS);
	expect(t->check == OMCID_UT_C_NO_REQUEST, "check: the router asked nothing -> no_request (nothing to judge)");
	/* the daemon's exit while a check watches: the bits cleared (no one would hand the frames on) */
	(void)omcid_svc_intent_set(&C, &b);   /* (armed at the test context's time 0) */
	omcid_svc_tick(&C, 5000);
	expect(omcid_ut_exc_on() && (g_exc_in[g_lan_prof[OMCID_UT_LAN_PORT]] & OMCID_UT_EXC_MASK), "check: watching again, bits set");
	expect(omcid_ut_stop(&C) == 0 && !omcid_ut_exc_on() && !(g_exc_in[g_lan_prof[OMCID_UT_LAN_PORT]] & OMCID_UT_EXC_MASK) &&
	       !(g_exc_in[OMCID_UT_GEM_PROFILE] & OMCID_UT_EXC_MASK), "check: the exit clears the bits on both profiles");
}
OMCID_UTEST(t_untag_check);

/* W1112 (TASKS #692 safety): the observer's precondition — no exception bit goes on unless each of the three redirection rows
 * COPIES (snooping 1) to a queue the exc netdev reads (176..183), and the bits go on the profile the router's port is bound to.
 * Unsafe: the check ends `unavailable`, a trial `offered` at once, both with the reason; nothing is written to the engine */
static bool any_exc_bit(void)
{
	for (u32 p = 0; p < 8; p++)
		if (g_exc_in[p] & OMCID_UT_EXC_MASK)
			return true;
	return false;
}

/* a check armed on the VEIP line (uvlan changed after the start), then one tick: did it arm? */
static bool check_arms(void)
{
	struct omcid_intent a, b;
	veip_line(false);
	(void)omcid_svc_intent_parse(NULL, NULL, NULL, &a);
	(void)omcid_svc_intent_parse("2007", NULL, NULL, &b);
	omcid_svc_init(&C);
	(void)omcid_svc_intent_set(&C, &b);
	(void)omcid_svc_intent_set(&C, &a);
	return omcid_ut_state()->check == OMCID_UT_C_WATCHING;
}

static void t_untag_unavailable(void)
{
	const struct omcid_ut_state *t = omcid_ut_state();
	static const struct { u32 q, snoop; const char *what; } bad[] = {
		{ 0xff, 0, "the driver's init (queue 255, snooping 0: the bench's r676 rows)" },
		{ 0xff, 1, "copying to queue 255 (no egress port)" },
		{ OMCID_UT_EXC_QUEUE_LO, 0, "queue 176 but redirected (snooping 0)" },
		{ OMCID_UT_EXC_QUEUE_LO - 1u, 1, "copying to queue 175 (another CPU port's)" },
		{ OMCID_UT_EXC_QUEUE_HI + 1u, 1, "copying to queue 184 (another CPU port's)" },
	};
	for (u32 k = 0; k < sizeof bad / sizeof bad[0]; k++) {
		bool armed = check_arms();
		char name[160];
		u32 sets;
		obs_rows(bad[k].q, bad[k].snoop);
		sets = g_exc_sets;
		omcid_svc_tick(&C, 1000);
		omcid_svc_tick(&C, 1000 + OMCID_UT_CHECK_MS);
		snprintf(name, sizeof name, "unavailable: %s -> the check ends unavailable, nothing written to the engine", bad[k].what);
		expect(armed && t->check == OMCID_UT_C_UNAVAILABLE && t->check_reason == OMCID_UT_REASON_OBSERVER &&
		       g_exc_sets == sets && !any_exc_bit() && !omcid_ut_exc_on() && g_row_reads > 0, name);
	}
	expect(strstr(svc_doc_now(), "\"service_check\":{\"state\":\"unavailable\",") &&
	       strstr(svc_doc_now(), "\"watch_on\":false,\"reason\":\"observer_unavailable\"}"),
	       "unavailable: the document says unavailable, with the reason (never no_request)");
	svc_doc_write("service_map.check_unavailable.json", svc_doc_now());   /* status_check.py validates it (test-status-json) */
	/* one row of the three unsafe (26), the others copying: still unavailable */
	(void)check_arms();
	g_row_q[OMCID_UT_EXC_PPPOE] = 0xff;
	omcid_svc_tick(&C, 1000);
	expect(t->check == OMCID_UT_C_UNAVAILABLE && !any_exc_bit(), "unavailable: one row of three unsafe -> unavailable");
	/* the row read refused */
	(void)check_arms();
	g_row_refused = true;
	omcid_svc_tick(&C, 1000);
	expect(t->check == OMCID_UT_C_UNAVAILABLE && !any_exc_bit(), "unavailable: the row read refused -> unavailable");
	/* a GEM port bound to another downstream profile than the one the bits go on */
	(void)check_arms();
	for (u32 i = 0; i < 256; i++)
		if (g_ani_ds[i] == OMCID_UT_GEM_PROFILE)
			g_ani_ds[i] = 3;
	omcid_svc_tick(&C, 1000);
	expect(t->check == OMCID_UT_C_UNAVAILABLE && !any_exc_bit(), "unavailable: a GEM port on another profile -> unavailable");
	/* the rows copy: the check arms as before — on the profile the router's port is BOUND to (the LCT's 1, as on the bench) */
	expect(check_arms(), "observer ok: armed");
	g_lan_prof[OMCID_UT_LAN_PORT] = 1;
	omcid_svc_tick(&C, 1000);
	expect(t->check == OMCID_UT_C_WATCHING && t->check_reason == OMCID_UT_REASON_NONE && omcid_ut_exc_on() &&
	       (g_exc_in[1] & OMCID_UT_EXC_MASK) == OMCID_UT_EXC_MASK && !(g_exc_in[0] & OMCID_UT_EXC_MASK) &&
	       (g_exc_in[OMCID_UT_GEM_PROFILE] & OMCID_UT_EXC_MASK) == OMCID_UT_EXC_MASK,
	       "observer ok: the bits on the router port's bound profile (1) and the GEM profile, never on profile 0");
	expect(strstr(svc_doc_now(), "\"watch_on\":true,\"reason\":null}") != NULL, "observer ok: the document's reason null");
	expect(omcid_ut_stop(&C) == 0 && !any_exc_bit(), "observer ok: the exit clears the bound profile's bits");
}
OMCID_UTEST(t_untag_unavailable);

/* W1108 F2: before the OLT bridges anything, the Service Map's untagged.why is a plain string (the schema's `str`), never null */
static void t_svc_untagged_pre_bridge(void)
{
	struct omcid_intent none;
	const char *d;
	memset(&none, 0, sizeof none);
	fix(false);
	(void)compile(&none);
	d = svc_doc_now();
	expect(strstr(d, "\"untagged\":{\"source\":\"none\",") && strstr(d, "\"why\":\"the OLT has set up no bridge yet\""),
	       "pre-bridge: untagged.why says the OLT has set up no bridge yet");
	svc_doc_write("service_map.pre_bridge.json", d);   /* status_check.py validates it (test-status-json) */
}
OMCID_UTEST(t_svc_untagged_pre_bridge);

/* ==================================================================================================================
 * TASKS #717 (W1187): THE OWNER'S DELIVERY CHOICE, JUDGED BY WHAT THE ROUTER RECEIVES. kytech's line (Nokia ISAM, OLT vendor
 * ALCL; the r679 report of 2026-11-09, port_scoping/a4_specs/W1187_owner_delivery_first_match.md): the OLT's ME 171 on the
 * router's PPTP maps the router's priority-tagged (VID 0), VID 1 and untagged frames all to 2132, and 103 to 103 — and ALCL's arm
 * SORTS the table by its filter bytes. On r679 the owner's "Tagged" (tvlan 2132:2132) was written and reported in force while
 * the GPE's LAN egress set held the OLT's 2132 -> VID 0 rule first (first match): his router's VLAN 2132 received nothing.
 * The judge here is INDEPENDENT of omcid's own walk: the fake driver's ext-VLAN buffers (what the program left in the GPE's
 * sets) decoded with action_add's bit layout and walked first match, non-default rules first (frame_walk H-EXT-ORDER). */
struct dw_frame { u8 n; u16 vid[2]; u8 pcp[2]; };

/* the ext-VLAN buffer of (171, inst, dir) and its rule count — false = no such entry */
static bool dw_entry(u16 inst, u8 ds, const u8 **buf, u32 *n)
{
	u32 idx = 0;
	u16 nv;
	if (omci_api_ext_vlan_idx_get(&C, omci_ext_vlan_key(171, inst), ds, &idx) != 0 || idx >= OMCID_EXT_VLAN_ENTRIES)
		return false;
	*buf = g_ev[idx];
	memcpy(&nv, g_ev[idx] + 1040, 2);
	*n = nv;
	return true;
}

static u32 dw_w(const u8 *b, u32 off)
{
	u32 w;
	memcpy(&w, b + off, 4);
	return w;
}

/* -1 discard, 0 no rule matched (unchanged), 1 matched (*o); -9 no entry */
static int dw_walk(u16 inst, u8 ds, const struct dw_frame *f, struct dw_frame *o)
{
	const u8 *b;
	u32 n;
	if (!dw_entry(inst, ds, &b, &n))
		return -9;
	for (u32 pass = 0; pass < 2; pass++)
		for (u32 i = 0; i < n && i < OMCID_EXT_VLAN_RULES; i++) {
			u32 r0 = dw_w(b, 16 + 8 * i), r1 = dw_w(b, 20 + 8 * i), t0 = dw_w(b, 16 + 512 + 8 * i), t1 = dw_w(b, 20 + 512 + 8 * i);
			struct dw_frame x;
			if (!(r1 >> 31) || ((r1 >> 29) & 1u) != pass)
				continue;
			if (((r1 >> 21) & 0x1fu) && !((r1 >> 21) & 1u))   /* an Ethertype filter other than IPoE (the frame is IPoE) */
				continue;
			if (f->n == 0 ? !(r0 & 1u) : f->n == 1 ? !(r0 & 2u) : !(r0 & 4u))
				continue;
			if (f->n >= 1 && ((r0 >> 12) & 1u) && ((r0 >> 13) & 0xfffu) != f->vid[0])
				continue;
			if (f->n >= 1 && ((r0 >> 8) & 1u) && ((r0 >> 9) & 7u) != f->pcp[0])
				continue;
			if (f->n >= 2 && ((r1 >> 4) & 1u) && ((r1 >> 5) & 0xfffu) != f->vid[1])
				continue;
			if ((t1 >> 24) & 1u)
				return -1;
			memset(&x, 0, sizeof x);
			for (u32 t = 0; t < 2; t++) {   /* tag A (treatment word 1), then tag B (word 0) */
				u32 w = t ? t0 : t1, tr = w & 15u, vc = (w >> 4) & 0x1fffu;
				if (tr > 10)
					continue;
				x.vid[x.n] = (u16)(vc <= 4094 ? vc : vc == 4097 && f->n ? f->vid[0] : 0xffff);
				x.pcp[x.n++] = (u8)(tr <= 7 ? tr : tr == 9 && f->n ? f->pcp[0] : 0);
			}
			if (f->n >= 1 && !((t1 >> 25) & 1u) && x.n < 2) {
				x.vid[x.n] = f->vid[0];
				x.pcp[x.n++] = f->pcp[0];
			}
			if (f->n >= 2 && !((t1 >> 26) & 1u) && x.n < 2) {
				x.vid[x.n] = f->vid[1];
				x.pcp[x.n++] = f->pcp[1];
			}
			*o = x;
			return 1;
		}
	*o = *f;
	return 0;
}

/* what the router receives for an OLT frame of VID v: the VID, -1 untagged (or priority-tagged when prio_ok), -2 dropped,
 * -3 another form */
static int dw_rx(u16 inst, u16 v, bool prio_ok)
{
	struct dw_frame f = { 1, { v, 0 }, { 0, 0 } }, o;
	int r = dw_walk(inst, 1, &f, &o);
	if (r < 0)
		return r == -1 ? -2 : -3;
	if (o.n == 0 || (prio_ok && o.n == 1 && o.vid[0] == 0))
		return -1;
	return o.n == 1 ? (int)o.vid[0] : -3;
}

/* what the OLT receives for the router's frame (r = a VID, -1 untagged) */
static int dw_tx(u16 inst, int r)
{
	struct dw_frame f = { (u8)(r < 0 ? 0 : 1), { (u16)(r < 0 ? 0 : r), 0 }, { 0, 0 } }, o;
	int k = dw_walk(inst, 0, &f, &o);
	if (k < 0)
		return k == -1 ? -2 : -3;
	return o.n == 0 ? -1 : o.n == 1 ? (int)o.vid[0] : -3;
}

static void kytech_line(void)
{
	static const char *const rows[] = {   /* his OLT's attribute-6 writes, in order (r679 omci_trace #470 - #558) */
		"f8 00 00 00 e8 00 50 00 c0 0f 00 00 00 0f 80 02", "e8 00 50 00 e8 00 00 00 c0 0f 00 00 00 0f 80 03",
		"f8 00 00 00 f0 00 d0 00 c0 0f 00 00 00 0f 00 0a", "f8 00 00 00 80 00 50 00 ff ff ff ff ff ff ff ff",
		"80 00 50 00 88 00 00 00 ff ff ff ff ff ff ff ff", "f8 00 00 00 80 00 d0 00 40 2f 00 00 00 08 42 a2",
		"80 00 d0 00 88 00 00 00 40 2f 00 00 00 09 42 a3", "f8 00 00 00 f0 00 d0 00 00 2f 00 00 00 00 42 a2",
		"f8 00 00 00 80 00 50 00 40 2f 00 00 00 08 42 a2", "80 00 50 00 88 00 00 00 40 2f 00 00 00 09 42 a3",
		"f8 00 00 00 80 33 d0 00 40 3f 00 00 00 08 03 3a",
	};
	static const u8 alcl[4] = { 'A', 'L', 'C', 'L' };
	u16 itp[8], f2132 = 2132, f103 = 103;
	u8 c[21], row[16];
	fix(false);
	omcid_olt_vendor_set(alcl);
	bridge(0x0101);
	expect(port(0x0101, 0x0101, 1, 1, 0x0101) == 0, "kytech: the router's port on PPTP 0x0101");
	mk_gem_pair(&C, &M, &K, 0x8001, 274, 6);
	mk_gem_pair(&C, &M, &K, 0x8005, 315, 7);
	memset(c, 0, sizeof c);
	for (u32 i = 0; i < 8; i++)
		itp[i] = 0x8001;
	d1pm_content(c, 0xffff, itp, 0, 0, 0);
	expect(olt(OMCI_ACT_CREATE, 130, 0x1102, c, 21) == 0, "kytech: mapper 0x1102 (the internet)");
	for (u32 i = 0; i < 8; i++)
		itp[i] = 0x8005;
	d1pm_content(c, 0xffff, itp, 0, 0, 0);
	expect(olt(OMCI_ACT_CREATE, 130, 0x1103, c, 21) == 0, "kytech: mapper 0x1103 (VLAN 103)");
	expect(port(0x1102, 0x0101, 2, 3, 0x1102) == 0 && port(0x1103, 0x0101, 3, 3, 0x1103) == 0, "kytech: the two ANI ports");
	(void)filter84(0x1102, &f2132, 1, 0x10);
	(void)filter84(0x1103, &f103, 1, 0x10);
	expect(ev171(0x0101, 2, 0x0101) == 0, "kytech: the OLT's ME 171 on the router's PPTP");
	for (u32 i = 0; i < sizeof rows / sizeof rows[0]; i++) {
		hexrow(rows[i], row);
		(void)ev_row(0x0101, row);
	}
}

/* the owner's choice (uvlan / tvlan texts; NULL none) compiled — twice: a second quiet tick moves nothing */
static void kytech_choice(const char *uv, const char *tv)
{
	struct omcid_intent in;
	memset(&in, 0, sizeof in);
	(void)omcid_svc_intent_parse(uv, tv, NULL, &in);
	(void)compile(&in);
	(void)compile(&in);
}

static void t_place_owner_delivery(void)
{
	const struct omcid_pl_map *m = omcid_place_map();
	const struct omcid_pl_svc *s;
	kytech_line();
	/* no choice: as the OLT set it up — his r678 / r679 map and his router's untagged WAN (2132 arrives priority-tagged) */
	kytech_choice(NULL, NULL);
	s = svc_by(0x1102);
	expect(dw_rx(0x0101, 2132, true) == -1 && dw_tx(0x0101, -1) == 2132 && dw_tx(0x0101, 0) == 2132,
	       "deliver none: 2132 reaches the router untagged (priority-tagged VID 0: the OLT's own first rule), untagged frames 2132");
	expect(s && s->d_olt_vid == 2132 && s->d_choice && !strcmp(s->d_choice, "untagged") && !strcmp(s->d_by, "engine") &&
	       s->r_vid == OMCID_PL_VID_UNTAGGED, "deliver none: delivery untagged, by the engine; the router sends untagged");
	/* Tagged (Change… -> tvlan V:V): downstream 2132 tagged ONLY, upstream 2132 -> 2132; the OLT's other forms still go up */
	kytech_choice(NULL, "2132:2132");
	s = svc_by(0x1102);
	expect(dw_rx(0x0101, 2132, false) == 2132, "deliver tagged: the router RECEIVES 2132 tagged (r679: VID 0 — the bug)");
	expect(dw_tx(0x0101, 2132) == 2132 && dw_tx(0x0101, -1) == 2132 && dw_tx(0x0101, 0) == 2132 && dw_tx(0x0101, 103) == 103,
	       "deliver tagged: 2132 -> 2132 upstream; untagged / priority-tagged frames still reach 2132; 103 untouched");
	expect(dw_rx(0x0101, 103, false) == 103, "deliver tagged: 103 still reaches the router tagged");
	{
		/* (the OLT's other downstream treatments of 2132 dropped, not only shadowed: a double-tagged 2132 frame no longer gets
		 * its outer tag turned into VID 0 by the OLT's double-tag rows' inverses — it meets the default, as it is) */
		struct dw_frame f = { 2, { 2132, 10 }, { 0, 0 } }, o;
		int r = dw_walk(0x0101, 1, &f, &o);
		expect(r >= 0 && o.n == 2 && o.vid[0] == 2132 && o.vid[1] == 10,
		       "deliver tagged: a double-tagged 2132 frame keeps 2132 outside (the OLT's 2132 -> 0 rules not programmed)");
	}
	expect((m->tr_placed & 1u) && m->tr_st[0].reason && !strcmp(m->tr_st[0].reason, "in_force") && m->tr_st[0].carried == 1,
	       "deliver tagged: the setting in force (and it IS what the router receives)");
	expect(s && s->d_choice && !strcmp(s->d_choice, "tagged") && !strcmp(s->d_by, "owner") && s->r_vid == 2132 &&
	       !strcmp(s->decision, "owner_override"), "deliver tagged: delivery tagged by the owner, router.vid 2132 (r679: untagged)");
	{
		bool only = s && s->nds > 0;
		for (u8 k = 0; s && k < s->nds; k++)
			only = only && (s->ds[k].olt_vid != 2132 || s->ds[k].router_vid == 2132);
		expect(only, "deliver tagged: the map's downstream pairs of 2132 say 2132 alone");
	}
	/* Untagged (uvlan V): downstream untagged — not priority-tagged — upstream untagged -> 2132 */
	kytech_choice("2132", NULL);
	s = svc_by(0x1102);
	expect(dw_rx(0x0101, 2132, false) == -1 && dw_tx(0x0101, -1) == 2132, "deliver untagged: 2132 reaches the router UNTAGGED");
	expect(m->untag_placed && m->untag_st.reason && !strcmp(m->untag_st.reason, "in_force") && s && s->d_choice &&
	       !strcmp(s->d_choice, "untagged") && !strcmp(s->d_by, "owner"), "deliver untagged: in force, delivery untagged by the owner");
	/* Another VLAN (tvlan R:V) */
	kytech_choice(NULL, "3001:2132");
	s = svc_by(0x1102);
	expect(dw_rx(0x0101, 2132, false) == 3001 && dw_tx(0x0101, 3001) == 2132, "deliver vlan: 2132 <-> 3001 at the router");
	expect((m->tr_placed & 1u) && m->tr_st[0].reason && !strcmp(m->tr_st[0].reason, "in_force") && s && s->d_choice &&
	       !strcmp(s->d_choice, "vlan") && !strcmp(s->d_by, "owner") && s->r_vid == 3001,
	       "deliver vlan: in force, delivery vlan 3001 by the owner");
	/* two settings for one operator VLAN: the one the router receives is in force, the other says why it is not */
	kytech_choice("2132", "3001:2132");
	expect(dw_rx(0x0101, 2132, false) == 3001 && (m->tr_placed & 1u) && !m->untag_placed && m->untag_st.reason &&
	       !strcmp(m->untag_st.reason, "not_received") && strstr(m->untag_st.why, "receives VLAN 2132 as VLAN 3001") != NULL,
	       "deliver two: uvlan and tvlan both name 2132 -> the router receives 3001; uvlan NOT in force, said");
	/* back to none: the program is the OLT's again */
	kytech_choice(NULL, NULL);
	expect(dw_rx(0x0101, 2132, true) == -1 && dw_rx(0x0101, 2132, false) == 0,
	       "deliver back: none -> the OLT's own first rule again (VID 0)");
	/* the owner's row FIRST upstream too: an OLT row that sends the router's priority-0 frames of any VID to VLAN 4000 sorts
	 * before the owner's 2132 row (filter bytes 08… < 84…) and would take the router's 2132 frames first */
	{
		u8 row[16];
		hexrow("f8 00 00 00 08 00 00 00 40 0f 00 00 00 00 7d 00", row);
		(void)ev_row(0x0101, row);
	}
	kytech_choice(NULL, NULL);
	expect(dw_tx(0x0101, 2132) == 4000, "deliver first: no choice -> the OLT's priority-0 any-VID row takes 2132 to 4000");
	kytech_choice(NULL, "2132:2132");
	expect(dw_tx(0x0101, 2132) == 2132 && dw_rx(0x0101, 2132, false) == 2132 && (m->tr_placed & 1u),
	       "deliver first: an OLT row taking priority-0 frames of any VID sorts first -> the owner's row still first both ways");
	/* the owner's row already in the OLT's table byte for byte (nothing written): the program still puts it first */
	kytech_line();
	{
		u8 row[16];
		hexrow("f8 00 00 00 84 2a 00 00 40 0f 00 00 00 08 42 a0", row);   /* vt_row 2132:2132, the OLT's own */
		(void)ev_row(0x0101, row);
	}
	kytech_choice(NULL, NULL);
	expect(dw_rx(0x0101, 2132, true) == -1, "deliver held: no choice -> the OLT's VID 0 rule first (its 2132 row sorts later)");
	kytech_choice(NULL, "2132:2132");
	expect(dw_rx(0x0101, 2132, false) == 2132 && (m->tr_placed & 1u) && !strcmp(m->tr_st[0].reason, "in_force"),
	       "deliver held: tvlan 2132:2132 equal to the OLT's own row (no write) -> re-programmed with it first, in force");
	kytech_choice(NULL, NULL);
	expect(dw_rx(0x0101, 2132, true) == -1, "deliver held: the choice removed -> the OLT's program again (re-programmed)");
}
OMCID_UTEST(t_place_owner_delivery);

/* ==================================================================================================================
 * TASKS #717 (W1200, the r680 review's M1): THE DELIVERY WALKED WITH THE PRIORITY THE SERVICE'S FRAMES CARRY. A single-tag
 * translation whose treatment sets an EXPLICIT priority has a downstream inverse that keys on the VID AND that priority (stock2's
 * ev_map); r680 walked priority 0 only, missed it, met the transparent default and read "tagged 835" for a service whose router
 * receives VLAN 10 — and, with the owner's tvlan 20@3:835@5 in force, "tagged 835, by the engine". The judge is the independent
 * one above (dw_walk over the fake driver's buffers), at the priority the frames carry. */
static int dw_rx_p(u16 inst, u16 v, u8 pcp)
{
	struct dw_frame f = { 1, { v, 0 }, { pcp, 0 } }, o;
	int r = dw_walk(inst, 1, &f, &o);
	if (r < 0)
		return r == -1 ? -2 : -3;
	return o.n == 0 ? -1 : o.n == 1 ? (int)o.vid[0] : -3;
}

static int dw_tx_p(u16 inst, int r, u8 pcp)
{
	struct dw_frame f = { (u8)(r < 0 ? 0 : 1), { (u16)(r < 0 ? 0 : r), 0 }, { pcp, 0 } }, o;
	int k = dw_walk(inst, 0, &f, &o);
	if (k < 0)
		return k == -1 ? -2 : -3;
	return o.n == 0 ? -1 : o.n == 1 ? (int)o.vid[0] : -3;
}

/* the W995 line (router point PPTP 0x0101, ANI port 0x1102 filtering 835) with the OLT's rows at P (NULL ends; "T10" =
 * vi_row_tvlan(10, any, 835, 5), "T10p0" / "T10cp" the same with priority 0 / copied, "T10@3" = vi_row_tvlan(10, 3, 835, 5),
 * "T20@3" = vi_row_tvlan(20, any, 835, 3), else a hex row) and the owner's choice (uvlan / tvlan texts, NULL none), compiled
 * twice (a second quiet tick moves nothing) */
static const struct omcid_pl_svc *dp_line(const char *const *rows, const char *uv, const char *tv)
{
	static const u16 f835 = 835;
	struct omcid_intent in;
	u8 row[16];
	w995_line(&f835, 1, NULL);
	expect(ev171(0x0101, 2, 0x0101) == 0, "deliver prio: P's ME 171");
	for (u32 i = 0; rows[i]; i++) {
		if (!strcmp(rows[i], "T10"))
			vi_row_tvlan(10, 8, 835, 5, row);
		else if (!strcmp(rows[i], "T10p0"))
			vi_row_tvlan(10, 8, 835, 0, row);
		else if (!strcmp(rows[i], "T10cp"))
			vi_row_tvlan(10, 8, 835, 8, row);
		else if (!strcmp(rows[i], "T10@3"))
			vi_row_tvlan(10, 3, 835, 5, row);
		else if (!strcmp(rows[i], "T20@3"))
			vi_row_tvlan(20, 8, 835, 3, row);
		else
			hexrow(rows[i], row);
		(void)ev_row(0x0101, row);
	}
	memset(&in, 0, sizeof in);
	expect(omcid_svc_intent_parse(uv, tv, NULL, &in) == 0, "deliver prio: the owner's choice parses");
	(void)compile(&in);
	(void)compile(&in);
	return svc_by(0x1102);
}

static bool dp_is(const struct omcid_pl_svc *s, s32 vid, const char *choice, const char *by)
{
	return s && !strcmp(s->delivered, "yes") && s->r_vid == vid && s->d_choice && !strcmp(s->d_choice, choice) && s->d_by &&
	       !strcmp(s->d_by, by);
}

static void t_place_delivery_priority(void)
{
	static const char *const a[] = { "T10", NULL }, *const b[] = { "T10p0", NULL }, *const c[] = { "T10cp", NULL };
	static const char *const ut5[] = { "f8 00 00 00 f8 00 00 00 00 0f 00 00 00 05 1a 1c", NULL };   /* untagged -> 835 prio 5 */
	static const char *const g[] = { "T10", "f8 00 00 00 f8 00 00 00 00 0f 00 00 00 05 1a 1c", NULL };
	static const char *const f3[] = { "T10@3", "f8 00 00 00 f8 00 00 00 00 0f 00 00 00 05 1a 1c", NULL };
	static const char *const two[] = { "T10", "T20@3", NULL };
	const struct omcid_pl_map *m = omcid_place_map();
	const struct omcid_pl_svc *s;
	/* A: router VLAN 10 -> 835 priority 5, no owner setting: the OLT's priority-5 frames of 835 reach the router as VLAN 10 */
	s = dp_line(a, NULL, NULL);
	expect(dw_rx_p(0x0101, 835, 5) == 10 && dw_tx_p(0x0101, 10, 0) == 835, "deliver prio A: the program gives 835@5 <-> 10");
	expect(dp_is(s, 10, "vlan", "engine") && !strcmp(s->decision, "translated"),
	       "deliver prio A: router.vid 10, vlan, by the engine (r680: tagged 835, priority 0 walked only)");
	/* B / C: the same row with priority 0 / priority copied */
	s = dp_line(b, NULL, NULL);
	expect(dp_is(s, 10, "vlan", "engine"), "deliver prio B: priority 0 -> router.vid 10, vlan");
	s = dp_line(c, NULL, NULL);
	expect(dp_is(s, 10, "vlan", "engine"), "deliver prio C: priority copied -> router.vid 10, vlan");
	/* D (control): untagged -> 835 priority 5 */
	s = dp_line(ut5, NULL, NULL);
	expect(dp_is(s, OMCID_PL_VID_UNTAGGED, "untagged", "engine"), "deliver prio D: untagged -> 835@5 stays untagged");
	/* E4: row A + the owner's tvlan 20@3:835@5 — in force, and the delivery says the same */
	s = dp_line(a, NULL, "20@3:835@5");
	expect(dw_rx_p(0x0101, 835, 5) == 20 && dw_tx_p(0x0101, 20, 3) == 835, "deliver prio E4: the program gives 835@5 <-> 20@3");
	expect((m->tr_placed & 1u) && m->tr_st[0].reason && !strcmp(m->tr_st[0].reason, "in_force"), "deliver prio E4: in force");
	expect(dp_is(s, 20, "vlan", "owner") && !strcmp(s->decision, "owner_override"),
	       "deliver prio E4: router.vid 20, vlan, by the owner (r680: tagged 835 by the engine beside in force)");
	/* E3b: the owner's tvlan 20:835@5 (the router's VLAN 20 at any priority): its downstream inverse copies a priority from a tag
	 * the one-tag frame lacks — the walk keeps the VID (r680: not in force, "another form") */
	s = dp_line(a, NULL, "20:835@5");
	expect(dw_rx_p(0x0101, 835, 5) == 20 && dw_tx_p(0x0101, 20, 0) == 835, "deliver prio E3b: the program gives 835@5 <-> 20");
	expect((m->tr_placed & 1u) && m->tr_st[0].reason && !strcmp(m->tr_st[0].reason, "in_force") && dp_is(s, 20, "vlan", "owner"),
	       "deliver prio E3b: tvlan 20:835@5 in force, router.vid 20 by the owner (r680: not in force, another form)");
	/* B4: the OLT's row with priority 0, the owner's 20@3:835@5 — the owner's setting is judged with its own priorities and the
	 * delivery walked with the same: "in force" and the delivery never disagree */
	s = dp_line(b, NULL, "20@3:835@5");
	expect((m->tr_placed & 1u) && dp_is(s, 20, "vlan", "owner"),
	       "deliver prio B4: OLT priority 0 + the owner's 20@3:835@5 -> in force and router.vid 20 by the owner");
	/* G: row A + untagged -> 835 priority 5: the OLT's 835@5 frames meet row A's inverse first -> the router receives VLAN 10 (the
	 * pairs alone say untagged) */
	s = dp_line(g, NULL, NULL);
	expect(dw_rx_p(0x0101, 835, 5) == 10, "deliver prio G: the program gives 835@5 -> 10");
	expect(dp_is(s, 10, "vlan", "engine"), "deliver prio G: router.vid 10, vlan (r680: untagged)");
	/* F3: 10@3 -> 835@5 + untagged -> 835@5: the router's VLAN 10 frames reach 835 only with priority 3 — the upstream sample
	 * takes the router-side priority of the pair giving that form */
	s = dp_line(f3, NULL, NULL);
	expect(dw_rx_p(0x0101, 835, 5) == 10 && dw_tx_p(0x0101, 10, 3) == 835 && dw_tx_p(0x0101, 10, 0) == 10,
	       "deliver prio F3: the program gives 835@5 -> 10 and 10@3 -> 835 (10@0 stays 10)");
	expect(dp_is(s, 10, "vlan", "engine"), "deliver prio F3: router.vid 10, vlan (r680: untagged)");
	/* two OLT rows on 835 with different priorities: 835@5 -> 10, 835@3 -> 20 — the samples disagree: the pairs' reading */
	s = dp_line(two, NULL, NULL);
	expect(dw_rx_p(0x0101, 835, 5) == 10 && dw_rx_p(0x0101, 835, 3) == 20,
	       "deliver prio two: the program gives 835@5 -> 10, 835@3 -> 20");
	expect(s && s->d_choice && !strcmp(s->d_choice, "vlan") && s->nus >= 2 && s->r_vid == s->us[0].router_vid,
	       "deliver prio two: samples that disagree -> the pairs' reading (the first pair's VLAN)");
}
OMCID_UTEST(t_place_delivery_priority);
