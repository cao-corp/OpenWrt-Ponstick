/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_test_accept.c — TASKS #689 "Added" (W1066): THE DEFAULT ANSWER POLICY (omcid_persona.h; omcid_accept.c) — every OLT
 * session with no persona. Each rule one by one, on omcid's own MIB and a fake driver that counts every request:
 *
 *   t_accept_unknown    an unknown class: Create / Set / Get / Delete answered from the store (no layout: the write read back
 *                       by its exact mask, any other Get 0 with no attribute), the MIB data sync counted, the probe after it
 *   t_accept_refused    a Create the class refuses (ME 84 with no ME 47; ME 171 associated with a PPTP the module lacks):
 *                       answered done, stored through the model's layout, read back (a table attribute's rows through Get /
 *                       Get next), a second Create 7, NOTHING driven
 *   t_accept_absent     a Set of an instance the module lacks (ME 11 0x0102): answered done, a Get of it reads back what
 *                       was set (W1079: never "Set 0 / Get 5"); a Get of an instance nobody set is answered as present
 *   t_accept_held       a value the class refuses on an ME it has (ME 84 forward operation 0x40): answered done, the driver
 *                       untouched, an OLT Get reads the held value; a Set the class accepts ends it
 *   t_accept_exceptions what keeps omcid's own answer: a read-only attribute (9), ONU-G / ONU2-G / software image / ONU data,
 *                       a second Create (7), the CLI's frames, a persona selected; the store GROWS (TASKS #746) and a growth
 *                       under the memory floor is a resource refusal; a MIB reset empties the store and gives its memory back
 *   t_accept_record     the owner's document: accept "default", the count, the requests (omcid.json `persona`); W1071: each
 *                       entry's last_s (the newest request, omcid's clock) and, at the cap, the OLDEST entry giving way
 */
#include "omcid_test.h"
#include "../common/omng_status.h"   /* OMNG_PERSONA_DOC_MAX: the persona member's buffer */
#include "omcid_persona.h"
#include "omcid_library.h"
#include "omcid_svc.h"
#include "omcid_uni.h"
#include "omcid_equip.h"
#include "omcid_table.h"
#include "omcid_ubusapi.h"
#include "omcid_vlan.h"
#include "omcid_rbjson.h"
#include "omcid_rows.h"   /* the store's memory rule (omcid_rows_mem_set, omcid_rows_mapped) */ /*@ TASKS #746 */
#include "str/str.h"
#include <stdio.h>
#include <string.h>

static struct omci_ctx C;
static struct mib M;
static struct cap K;
static u16 g_tci = 0x5000;
static u32 g_issued;   /* every request the fake driver answered */

static u8 g_ev[OMCID_EXT_VLAN_ENTRIES][OMCID_EXT_VLAN_BUF];
static u32 g_tf_next;
static int ac_issue(struct omci_ctx *ctx, u32 cmd, void *data, u32 size)
{
	u32 *w = (u32 *)data;
	g_issued++;
	switch (cmd) {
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

static void fix(void)
{
	omcid_test_persona_set(NULL);
	mib_init(&M);
	cap_ctx(&C, &M, &K);
	K.fake = true;
	memset(g_ev, 0, sizeof g_ev);
	g_tf_next = 3;
	C.dev_issue = ac_issue;
	omcid_omcc_version_set(0xa0);
	omci_tbl_clock_set(NULL);
	omcid_svc_doc_at(NULL);
	omcid_svc_init(&C);
	(void)omcid_mib_origin(&M, OMCID_ORIGIN_OLT);
	(void)mib_me_create(&M, 11, 0x0101, NULL);
	(void)omci_map_explicit(&C, OMCI_MAP_PPTPETHUNI, 0x0101, 0);
	(void)mib_me_create(&M, 256, 0, NULL);
	(void)mib_me_create(&M, 257, 0, NULL);
}

static struct omci_msg g_r;
static u8 g_rsp[OMCI_FRAME_MAX];
/* one frame from `origin`: the answer's result byte (0xff = no answer); the answer in g_r */
static u8 send_o(u8 origin, u8 action, u16 cls, u16 inst, const u8 *c, u32 n)
{
	u8 prev = omcid_mib_origin(&M, origin);
	int rc = xfer(&C, &M, g_tci++, action, cls, inst, c, n, g_rsp, &g_r);
	omcid_mib_origin(&M, prev);
	return rc == 0 && g_r.content_len ? g_r.content[0] : 0xff;
}
static u8 olt(u8 action, u16 cls, u16 inst, const u8 *c, u32 n) { return send_o(OMCID_ORIGIN_OLT, action, cls, inst, c, n); }
static u8 olt_get(u16 cls, u16 inst, u16 mask)
{
	u8 c[2];
	set_be16(c, mask);
	return olt(OMCI_ACT_GET, cls, inst, c, 2);
}
static u8 mds(void) { return mib_data_sync_get(&M); }
static bool zero_from(u32 from)
{
	for (u32 i = from; i < g_r.content_len; i++)
		if (g_r.content[i])
			return false;
	return true;
}

static void bridge_port(u16 bp)
{
	u8 c[17];
	msbp_content(c, 1, 0, 0x8000, 0, 300);
	(void)olt(OMCI_ACT_CREATE, 45, 1, c, 17);
	mbpcd_content(c, 1, 1, 0x0101, 0);
	c[2] = 1;
	expect(olt(OMCI_ACT_CREATE, 47, bp, c, 14) == 0, "accept: fixture bridge port");
}

static u8 filter84(u16 inst, u16 vid, u8 op)
{
	u8 c[26];
	memset(c, 0, sizeof c);
	set_be16(c, vid);
	c[24] = op;
	c[25] = 1;
	return olt(OMCI_ACT_CREATE, 84, inst, c, 26);
}

static void t_accept_unknown(void)
{
	u8 c[32], m0;
	fix();
	m0 = mds();
	memset(c, 0, sizeof c);
	set_be16(c, 0x0007);                                                   /* (a threshold data id, set by create) */
	expect(olt(OMCI_ACT_CREATE, 292, 0x0101, c, 2) == OMCI_MR_OK && omcid_accept_kind(292, 0x0101, NULL) == 1 &&
	       !mib_me_find(&M, 292, 0x0101) && mds() == (u8)(m0 + 1),
	       "accept unknown: Create of a class omcid lacks (292) -> 0, stored (never in the MIB), counted in the data sync");
	c[0] = 0x20; c[1] = 0x00; c[2] = 0xab; c[3] = 0xcd;                   /* Set attr 3 = abcd */
	expect(olt(OMCI_ACT_SET, 292, 0x0101, c, 4) == OMCI_MR_OK && zero_from(1) && mds() == (u8)(m0 + 2),
	       "accept unknown: a Set of it -> 0 (masks 0), counted");
	expect(olt_get(292, 0x0101, 0x2000) == OMCI_MR_OK && get_be16(g_r.content + 1) == 0x2000 && g_r.content[3] == 0xab &&
	       g_r.content[4] == 0xcd, "accept unknown: a Get of exactly what was set reads it back (no layout: the bytes as sent)");
	expect(olt_get(292, 0x0101, 0x6000) == OMCI_MR_OK && get_be16(g_r.content + 1) == 0 && zero_from(1),
	       "accept unknown: any other Get of it -> 0 with no attribute (its layout is not known)");
	expect(olt(OMCI_ACT_CREATE, 292, 0x0101, c, 2) == OMCI_MR_INSTANCE_EXISTS,
	       "accept unknown: a second Create -> 7 (the OLT created it)");
	expect(olt(OMCI_ACT_DELETE, 292, 0x0101, NULL, 0) == OMCI_MR_OK && omcid_accept_kind(292, 0x0101, NULL) == 0 &&
	       mds() == (u8)(m0 + 3), "accept unknown: its Delete -> 0, gone from the store, counted");
	expect(olt_get(292, 0x0101, 0x2000) == OMCI_MR_OK && get_be16(g_r.content + 1) == 0 &&
	       omcid_accept_kind(292, 0x0101, NULL) == 0,
	       "accept unknown: after the Delete a Get is a probe again -> answered as present (W1079: 0, no attribute), not stored");
	expect(olt_get(441, 0, 0x8000) == OMCI_MR_OK && get_be16(g_r.content + 1) == 0 && omcid_accept_kind(441, 0, NULL) == 0,
	       "accept unknown: a Get of a class nobody created (a probe: ME 441, no Nokia OLT) -> 0, nothing stored");
	expect(olt(OMCI_ACT_DELETE, 292, 0x0202, NULL, 0) == OMCI_MR_OK,
	       "accept unknown: the Delete of what is not there -> 0 (the state the OLT asked for holds)");
}
OMCID_UTEST(t_accept_unknown);

static void t_accept_refused(void)
{
	u8 c[32];
	u32 before;
	fix();
	/*@ ME 84 at an id with no ME 47 (stock2 refuses it, 3 — tester2 / Daniil's VEIP-id filter, W1066 §0) */
	before = g_issued;
	expect(filter84(0x0e01, 100, 0x10) == OMCI_MR_OK && !mib_me_find(&M, 84, 0x0e01) &&
	       omcid_accept_kind(84, 0x0e01, NULL) == 1 && g_issued == before,
	       "accept refused: ME 84 with no ME 47 -> 0, stored, not made and NO driver call");
	expect(olt_get(84, 0x0e01, 0x6000) == OMCI_MR_OK && get_be16(g_r.content + 1) == 0x6000 && g_r.content[3] == 0x10 &&
	       g_r.content[4] == 1 && olt_get(84, 0x0e01, 0x8000) == OMCI_MR_OK && get_be16(g_r.content + 3) == 100,
	       "accept refused: a Get reads back the Create's values (the model's layout: forward op, count, filter list)");
	memset(c, 0, sizeof c);
	c[0] = 0x40; c[2] = 0x12;                                              /* Set forward operation 0x12 */
	expect(olt(OMCI_ACT_SET, 84, 0x0e01, c, 3) == OMCI_MR_OK && olt_get(84, 0x0e01, 0x4000) == OMCI_MR_OK &&
	       g_r.content[3] == 0x12 && g_issued == before, "accept refused: a Set of it is stored and read back, nothing driven");
	expect(filter84(0x0e01, 100, 0x10) == OMCI_MR_INSTANCE_EXISTS, "accept refused: its second Create -> 7");
	/*@ ME 171 associated with a PPTP the module lacks (anime4000's 0x0102 - 0x0104) — a table class */
	c[0] = 2; c[1] = 0x01; c[2] = 0x02;
	before = g_issued;
	expect(olt(OMCI_ACT_CREATE, 171, 0x0102, c, 3) == OMCI_MR_OK && !mib_me_find(&M, 171, 0x0102) &&
	       omcid_accept_kind(171, 0x0102, NULL) == 1 && g_issued == before,
	       "accept refused: ME 171 on an absent PPTP -> 0, stored, no driver call");
	{
		u8 row[18];
		memset(row, 0, sizeof row);
		set_be16(row, 0x0400);
		row[2] = 0xf8; row[6] = 0xf8; row[10] = 0x40; row[13] = 0x0c; row[14] = 0x80; row[15] = 0x00;
		expect(olt(OMCI_ACT_SET, 171, 0x0102, row, 18) == OMCI_MR_OK, "accept refused: a rule row Set on it -> 0");
		row[13] = 0x0d;
		(void)olt(OMCI_ACT_SET, 171, 0x0102, row, 18);
		(void)olt(OMCI_ACT_SET, 171, 0x0102, row, 18);                  /* the same row again: kept once */
		expect(olt_get(171, 0x0102, 0x0400) == OMCI_MR_OK && get_be16(g_r.content + 1) == 0x0400 &&
		       get_be32(g_r.content + 3) == 32, "accept refused: its rule table reads back 2 rows (32 bytes; a repeat once)");
		memset(c, 0, sizeof c);
		c[0] = 0x04; c[2] = 0; c[3] = 0;
		expect(olt(OMCI_ACT_GET_NEXT, 171, 0x0102, c, 4) == OMCI_MR_OK && g_r.content[3] == 0xf8 &&
		       g_r.content[3 + 11] == 0x0c && g_r.content[3 + 16 + 11] == 0x0d,
		       "accept refused: Get next serves the rows as set");
		expect(g_issued == before, "accept refused: still no driver call for any of it");
	}
}
OMCID_UTEST(t_accept_refused);

static void t_accept_absent(void)
{
	u8 c[32];
	u16 held = 0;
	fix();
	memset(c, 0, sizeof c);
	c[0] = 0x81; c[1] = 0x00; c[2] = 0; c[3] = 0x06; c[4] = 0x60;          /* Set attrs 1 + 8: expected type 0, MFS 1632 */
	expect(olt(OMCI_ACT_SET, 11, 0x0102, c, 5) == OMCI_MR_OK && omcid_accept_kind(11, 0x0102, &held) == 2 &&
	       !mib_me_find(&M, 11, 0x0102), "accept absent: a Set of PPTP 0x0102 the module lacks -> 0, configured (stored)");
	expect(olt_get(11, 0x0102, 0x4600) == OMCI_MR_OK && get_be16(g_r.content + 1) == 0x4600,
	       "accept absent: a Get of it reads back (W1079: answered done, then read as set — wacke's ZTE reads 0x4600)");
	expect(olt_get(11, 0x0103, 0x4600) == OMCI_MR_OK && omcid_accept_kind(11, 0x0103, NULL) == 0,
	       "accept absent: a Get of an instance nobody created or set is a PROBE -> answered as present (W1079), not stored");
	expect(olt(OMCI_ACT_SET, 11, 0x0102, c, 5) == OMCI_MR_OK, "accept absent: a second Set -> 0");
	c[0] = 0x40;                                                           /* attribute 2 Sensed type: read-only */
	expect(olt(OMCI_ACT_SET, 11, 0x0102, c, 3) == OMCI_MR_ATTR_FAILED,
	       "accept absent: a read-only attribute of it -> 9, as the existing ME answers (W1079)");
	expect(olt(OMCI_ACT_DELETE, 11, 0x0102, NULL, 0) == OMCI_MR_OK && omcid_accept_kind(11, 0x0102, NULL) == 0,
	       "accept absent: its Delete -> 0, gone");
	c[0] = 0x80; c[2] = 0x55;
	expect(olt(OMCI_ACT_SET, 65302, 0, c, 3) == OMCI_MR_OK && omcid_accept_kind(65302, 0, NULL) == 2 &&
	       olt_get(65302, 0, 0x8000) == OMCI_MR_OK && g_r.content[3] == 0x55 && olt_get(65303, 0, 0x8000) == OMCI_MR_OK &&
	       get_be16(g_r.content + 1) == 0 && omcid_accept_kind(65303, 0, NULL) == 0,
	       "accept absent: a Set of a class omcid lacks -> 0, configured, read back; a class nobody set: 0 with no attribute");
}
OMCID_UTEST(t_accept_absent);

static void t_accept_held(void)
{
	u8 c[32];
	u16 held = 0;
	u32 before;
	fix();
	bridge_port(0x0101);
	expect(filter84(0x0101, 100, 0x10) == OMCI_MR_OK && mib_me_find(&M, 84, 0x0101), "accept held: the OLT's ME 84 made");
	memset(c, 0, sizeof c);
	c[0] = 0x40; c[2] = 0x40;                                              /* forward operation 0x40: outside 0..0x21 */
	before = g_issued;
	expect(olt(OMCI_ACT_SET, 84, 0x0101, c, 3) == OMCI_MR_OK && omcid_accept_kind(84, 0x0101, &held) == 3 && held == 0x4000 &&
	       mib_me_find(&M, 84, 0x0101)->data[24] == 0x10 && g_issued == before,
	       "accept held: a value the class refuses -> 0, HELD, the ME and the driver keep the old one (no call)");
	expect(olt_get(84, 0x0101, 0x6000) == OMCI_MR_OK && g_r.content[3] == 0x40 && g_r.content[4] == 1,
	       "accept held: an OLT Get of the ME reads the held value with the others");
	{
		u8 prev = omcid_mib_origin(&M, OMCID_ORIGIN_CLI);
		u8 q[2];
		set_be16(q, 0x4000);
		expect(xfer(&C, &M, g_tci++, OMCI_ACT_GET, 84, 0x0101, q, 2, g_rsp, &g_r) == 0 && g_r.content[3] == 0x10,
		       "accept held: the module's own reader sees what it really runs (0x10)");
		omcid_mib_origin(&M, prev);
	}
	c[2] = 0x11;
	expect(olt(OMCI_ACT_SET, 84, 0x0101, c, 3) == OMCI_MR_OK && omcid_accept_kind(84, 0x0101, NULL) == 0 &&
	       mib_me_find(&M, 84, 0x0101)->data[24] == 0x11 && olt_get(84, 0x0101, 0x4000) == OMCI_MR_OK && g_r.content[3] == 0x11,
	       "accept held: a Set the class accepts ends it — carried out, read as it runs");
	c[2] = 0x40;
	(void)olt(OMCI_ACT_SET, 84, 0x0101, c, 3);
	expect(olt(OMCI_ACT_DELETE, 84, 0x0101, NULL, 0) == OMCI_MR_OK && omcid_accept_kind(84, 0x0101, NULL) == 0,
	       "accept held: the ME's Delete ends what was held");
}
OMCID_UTEST(t_accept_held);

/* MemAvailable under the unit's floor (omng_mem.h) — every growth of a growable table refused */ /*@ TASKS #746 */
static long low_mem(void *user)
{
	(void)user;
	return 1000;
}

static void t_accept_exceptions(void)
{
	u8 c[32];
	fix();
	memset(c, 0, sizeof c);
	c[0] = 0x10; c[2] = 1;                                                 /* ONU-G attr 4 TM option: read-only */
	expect(olt(OMCI_ACT_SET, 256, 0, c, 3) == OMCI_MR_ATTR_FAILED && omcid_accept_kind(256, 0, NULL) == 0,
	       "accept exception: a read-only attribute (ONU-G TM option) -> G.988's 9 stays");
	c[0] = 0x40; c[2] = 3;                                                 /* PPTP attr 2 Sensed type: read-only */
	expect(olt(OMCI_ACT_SET, 11, 0x0101, c, 3) == OMCI_MR_ATTR_FAILED && omcid_accept_kind(11, 0x0101, NULL) == 0,
	       "accept exception: a read-only attribute of an ME the module has -> 9 stays");
	expect(olt(OMCI_ACT_CREATE, 256, 1, c, 2) != OMCI_MR_OK && olt(OMCI_ACT_CREATE, 257, 1, c, 2) != OMCI_MR_OK &&
	       olt(OMCI_ACT_CREATE, 7, 3, c, 2) != OMCI_MR_OK && olt(OMCI_ACT_DELETE, 2, 1, NULL, 0) != OMCI_MR_OK &&
	       omcid_accept_stored(NULL) == 0, "accept exception: the identity / software-image / ONU-data classes keep omcid's "
	       "answers (nothing stored)");
	expect(olt(OMCI_ACT_CREATE, 11, 0x0101, c, 2) == OMCI_MR_INSTANCE_EXISTS,
	       "accept exception: a Create of an ME the module has -> 7 stays");
	expect(send_o(OMCID_ORIGIN_CLI, OMCI_ACT_CREATE, 292, 1, c, 2) == OMCI_MR_UNKNOWN_ME && omcid_accept_kind(292, 1, NULL) == 0,
	       "accept exception: a frame that is not the OLT's (the CLI) -> omcid's own answer");
	expect(olt(OMCI_ACT_CREATE, 292, 1, c, 2) == OMCI_MR_OK && omcid_accept_kind(292, 1, NULL) == 1,
	       "accept: (the same from the OLT is stored)");
	mib_reset(&M);
	(void)omcid_mib_origin(&M, OMCID_ORIGIN_OLT);
	expect(omcid_accept_stored(NULL) == 0, "accept: a MIB reset empties the store");
	/* the store GROWS under the memory floor — 600 entries (hw_issue119's Huawei HGU session filled the
	 * old 48); with MemAvailable under the floor the next growth is refused: a RESOURCE REFUSAL (omcid's own answer, cause
	 * memory, counted), never answered done; memory back, the store grows again; a MIB reset gives its mapping back */ /*@ TASKS #746 (W1163) */
	{
		u32 full = 0, n = 0, got = 0;
		bool ok = true;
		u64 mapped0 = omcid_rows_mapped();
		const struct omcid_persona_refusal *rf;
		u32 nrf, total = 0;
		bool cause = false;
		for (u16 i = 0; i < 600; i++)
			ok = ok && olt(OMCI_ACT_CREATE, 292, (u16)(0x100 + i), c, 2) == OMCI_MR_OK;
		expect(ok && omcid_accept_stored(&full) == 600 && full == 0 && omcid_accept_kind(292, 0x100, NULL) == 1 &&
		       omcid_accept_kind(292, 0x100 + 599, NULL) == 1 && omcid_rows_mapped() > mapped0,
		       "accept: the store grows - 600 Creates of an unknown class, every one stored and answered done");
		omcid_rows_mem_set(low_mem, NULL);
		for (u16 i = 0; i < 2000 && (got = olt(OMCI_ACT_CREATE, 292, (u16)(0x1000 + i), c, 2)) == OMCI_MR_OK; i++)
			n++;   /* the free slots of the mapping it has still take entries */
		nrf = omcid_persona_refusals(&rf, &total);
		for (u32 i = 0; i < nrf; i++)
			cause |= rf[i].cls == 292 && rf[i].cause == OMCID_RES_MEMORY && rf[i].result == OMCI_MR_UNKNOWN_ME;
		expect(got == OMCI_MR_UNKNOWN_ME && n < 2000 && omcid_accept_stored(&full) == 600 + n && full == 1 && cause,
		       "accept exception: a growth under the memory floor -> omcid's own answer (4), a resource refusal "
		       "(cause memory), counted, nothing stored");
		omcid_rows_mem_set(NULL, NULL);
		expect(olt(OMCI_ACT_CREATE, 292, 0x7000, c, 2) == OMCI_MR_OK && omcid_accept_kind(292, 0x7000, NULL) == 1,
		       "accept: memory back -> the store grows again");
		mib_reset(&M);
		(void)omcid_mib_origin(&M, OMCID_ORIGIN_OLT);
		expect(omcid_accept_stored(NULL) == 0 && omcid_rows_mapped() == mapped0,
		       "accept: a MIB reset empties the store and gives its mapping back");
	}
	mib_reset(&M);
	/* a persona selected: its own rule answers (the FGW6's promiscuous 0); nothing answers from the write — it is the engine's
	 * record only (part C7: t_accept_model_record) */
	omcid_test_persona_set(omcid_persona_find("fgw6"));
	(void)omcid_mib_origin(&M, OMCID_ORIGIN_OLT);
	expect(olt(OMCI_ACT_CREATE, 292, 1, c, 2) == OMCI_MR_OK && omcid_accept_kind(292, 1, NULL) == 0,
	       "accept: under a persona its own rule answers (promiscuous: nothing kept that answers)");
	omcid_test_persona_set(NULL);
}
OMCID_UTEST(t_accept_exceptions);

/* WHAT THE OLT CONFIGURED ON WHAT THE MODULE LACKS IS THE ENGINE'S RECORD under a model's own `success`
 * rule (the FGW6's) as under the default policy — the ANSWER stays the model's, byte for byte: every write is answered and counted
 * as the rule answers it, and a Get of a recorded instance answers exactly as a Get of an id nobody wrote (no Get reads the record);
 * the placement's readers see the record (ME 171's rows included); a Delete ends it; a growth the memory floor refuses records
 * nothing and changes nothing else (no refusal noted). Under a `refuse` model nothing is recorded */ /*@ W1430 (f), W1440 part C7 */
static void t_accept_model_record(void)
{
	const struct omcid_persona *fgw6 = omcid_persona_find("fgw6"), *own = omcid_persona_find("ma5671a_own");
	u8 c[32], ref[OMCI_FRAME_MAX], m0;
	u32 before, rlen, nrf0, nrf1, full0 = 0, full1 = 1;
	bool rec = false;
	expect(fgw6 && own && fgw6->unsupported == OMCID_UNSUP_SUCCESS && own->unsupported == OMCID_UNSUP_REFUSE,
	       "model record: the library has fgw6 (success) and ma5671a_own (refuse)");
	if (!fgw6 || !own)
		return;
	fix();
	omcid_test_persona_set(fgw6);
	(void)omcid_mib_origin(&M, OMCID_ORIGIN_OLT);
	m0 = mds();
	before = g_issued;
	/* a Create the module refuses (ME 84 with no ME 47): the rule's 0, one data-sync step, recorded, nothing that answers */
	expect(filter84(0x0e01, 100, 0x10) == OMCI_MR_OK && zero_from(1) && mds() == (u8)(m0 + 1) && !mib_me_find(&M, 84, 0x0e01) &&
	       omcid_accept_kind(84, 0x0e01, NULL) == 0 && omcid_accept_recorded(84, 0x0e01, &rec) == 1 && rec &&
	       g_issued == before,
	       "model record: fgw6 — ME 84 with no ME 47 -> 0 (the rule's), counted once, RECORDED (created, record only), no driver call");
	/* its Get answers as a Get of an id nobody wrote does — never from the record */
	expect(olt_get(84, 0x0e02, 0x6000) == OMCI_MR_OK, "model record: fgw6 — the reference Get (an id nobody wrote)");
	rlen = g_r.content_len;
	memcpy(ref, g_r.content, rlen);
	expect(olt_get(84, 0x0e01, 0x6000) == OMCI_MR_OK && g_r.content_len == rlen && !memcmp(g_r.content, ref, rlen) &&
	       g_r.content[3] != 0x10,
	       "model record: fgw6 — the Get of the recorded ME 84 answers byte for byte as the Get of an id nobody wrote");
	/* a Set of it: the rule's answer, the record follows it (still created) */
	memset(c, 0, sizeof c);
	c[0] = 0x40; c[2] = 0x12;
	expect(olt(OMCI_ACT_SET, 84, 0x0e01, c, 3) == OMCI_MR_OK && zero_from(1) && mds() == (u8)(m0 + 2) &&
	       omcid_accept_recorded(84, 0x0e01, NULL) == 1 && omcid_accept_kind(84, 0x0e01, NULL) == 0,
	       "model record: fgw6 — a Set of it -> 0, counted, the record keeps it (created)");
	/* a Set of an instance the module lacks (PPTP 0x0102): recorded configured; its Get as an unwritten id's */
	memset(c, 0, sizeof c);
	c[0] = 0x81; c[2] = 0; c[3] = 0x06; c[4] = 0x60;
	expect(olt(OMCI_ACT_SET, 11, 0x0102, c, 5) == OMCI_MR_OK && zero_from(1) && mds() == (u8)(m0 + 3) &&
	       omcid_accept_recorded(11, 0x0102, &rec) == 2 && rec && omcid_accept_kind(11, 0x0102, NULL) == 0,
	       "model record: fgw6 — a Set of PPTP 0x0102 the module lacks -> 0, RECORDED (configured)");
	expect(olt_get(11, 0x0103, 0x0100) == OMCI_MR_OK, "model record: fgw6 — the reference Get of PPTP 0x0103");
	rlen = g_r.content_len;
	memcpy(ref, g_r.content, rlen);
	expect(olt_get(11, 0x0102, 0x0100) == OMCI_MR_OK && g_r.content_len == rlen && !memcmp(g_r.content, ref, rlen),
	       "model record: fgw6 — the Get of the recorded PPTP answers byte for byte as the Get of an id nobody wrote");
	{
		s32 admin = 0;
		expect(omcid_accept_configured_next(11, -1, &admin) == 0x0102 && omcid_accept_class_held(11),
		       "model record: fgw6 — the record's readers see the configured PPTP");
	}
	/* ME 171 on an absent PPTP + a rule row: the placement's reader (R5) gets the entity and its row */
	memset(c, 0, sizeof c);
	c[0] = 2; c[1] = 0x01; c[2] = 0x02;
	before = g_issued;
	expect(olt(OMCI_ACT_CREATE, 171, 0x0102, c, 3) == OMCI_MR_OK && omcid_accept_recorded(171, 0x0102, NULL) == 1 &&
	       omcid_accept_kind(171, 0x0102, NULL) == 0 && !mib_me_find(&M, 171, 0x0102),
	       "model record: fgw6 — ME 171 on an absent PPTP -> 0, recorded (created)");
	{
		u8 row[18];
		const struct me *e;
		u32 len = 0;
		const u8 *r0;
		memset(row, 0, sizeof row);
		set_be16(row, 0x0400);
		row[2] = 0xf8; row[6] = 0xf8; row[10] = 0x40; row[13] = 0x0c; row[14] = 0x80; row[15] = 0x00;
		expect(olt(OMCI_ACT_SET, 171, 0x0102, row, 18) == OMCI_MR_OK && zero_from(1),
		       "model record: fgw6 — a rule row Set on it -> 0");
		e = omcid_accept_created_next(171, NULL);
		r0 = e ? omcid_accept_row_at(e, 6, 0, &len) : NULL;
		expect(e && e->instance == 0x0102 && r0 && len == 16 && r0[11] == 0x0c && !omcid_accept_row_at(e, 6, 1, NULL),
		       "model record: fgw6 — the placement's reader gets the recorded ME 171 and its one row");
		memset(c, 0, sizeof c);
		c[0] = 0x04;
		expect(olt(OMCI_ACT_GET, 171, 0x0102, c, 2) == OMCI_MR_OK && get_be32(g_r.content + 3) == 0,
		       "model record: fgw6 — a Get of its rule table is not read from the record (size 0)");
		expect(g_issued == before, "model record: fgw6 — nothing of ME 171 driven");
	}
	/* a Delete ends the record; a Create of an id the record holds starts it again */
	expect(olt(OMCI_ACT_DELETE, 84, 0x0e01, NULL, 0) == OMCI_MR_OK && omcid_accept_recorded(84, 0x0e01, NULL) == 0,
	       "model record: fgw6 — its Delete -> 0, the record of it ends");
	expect(filter84(0x0e01, 101, 0x10) == OMCI_MR_OK && filter84(0x0e01, 102, 0x10) == OMCI_MR_OK &&
	       omcid_accept_recorded(84, 0x0e01, NULL) == 1 && omcid_accept_stored(NULL) == 3,
	       "model record: fgw6 — a Create again (twice: the rule's 0 each time, not 7) -> one record of it");
	/* the memory floor: a store with no room records nothing — the answer and the owner's refusals as without the record */
	mib_reset(&M);
	(void)omcid_mib_origin(&M, OMCID_ORIGIN_OLT);
	(void)omcid_persona_refusals(NULL, &nrf0);
	(void)omcid_accept_stored(&full0);
	omcid_rows_mem_set(low_mem, NULL);
	expect(filter84(0x0e05, 100, 0x10) == OMCI_MR_OK && zero_from(1) && omcid_accept_recorded(84, 0x0e05, NULL) == 0 &&
	       omcid_resource_cause() == OMCID_RES_NONE,
	       "model record: fgw6 — the store refused by the memory floor -> the answer 0 all the same, nothing recorded, no cause");
	omcid_rows_mem_set(NULL, NULL);
	(void)omcid_persona_refusals(NULL, &nrf1);
	expect(nrf1 == nrf0 && omcid_accept_stored(&full1) == 0 && full1 == full0,
	       "model record: fgw6 — the floor's refusal of the record is no refusal of the OLT's request (none noted or counted)");
	/* a `refuse` model: the OLT is told — nothing recorded */
	omcid_test_persona_set(own);
	mib_reset(&M);
	(void)omcid_mib_origin(&M, OMCID_ORIGIN_OLT);
	memset(c, 0, sizeof c);
	c[0] = 0x81; c[2] = 0; c[3] = 0x06; c[4] = 0x60;
	expect(filter84(0x0e01, 100, 0x10) == OMCI_MR_PARAM_ERR && olt(OMCI_ACT_SET, 11, 0x0102, c, 5) == OMCI_MR_UNKNOWN_ME_INST &&
	       omcid_accept_recorded(84, 0x0e01, NULL) == 0 && omcid_accept_recorded(11, 0x0102, NULL) == 0 &&
	       omcid_accept_stored(NULL) == 0,
	       "model record: ma5671a_own (refuse) — the refusals stand (3, 5), nothing recorded");
	omcid_test_persona_set(NULL);
}
OMCID_UTEST(t_accept_model_record);

static u64 g_fake_ms;
static u64 fake_now(void) { return g_fake_ms; }

static void t_accept_record(void)
{
	static char buf[OMNG_PERSONA_DOC_MAX];   /* (persona.json's bound: the member holds cells[] since part O5a (4)) */
	struct omcid_rbjson j;
	strbuf sb;
	const struct omcid_rb_ops *rb;
	const struct omcid_persona_note *nt;
	u32 total = 0, n;
	u8 c[32];
	omcid_test_persona_set(omcid_persona_find("fgw6"));   /* (switching persona clears the record) */
	fix();
	memset(c, 0, sizeof c);
	(void)olt(OMCI_ACT_CREATE, 292, 0x0101, c, 2);
	(void)olt(OMCI_ACT_CREATE, 292, 0x0101, c, 2);   /* 7: not a request answered done */
	c[0] = 0x80;
	(void)olt(OMCI_ACT_SET, 11, 0x0103, c, 3);
	(void)olt(OMCI_ACT_SET, 11, 0x0103, c, 3);
	n = omcid_persona_notes(&nt, &total);
	expect(n == 2 && total == 3 && nt[0].cls == 292 && nt[0].action == OMCI_ACT_CREATE && nt[0].result == OMCI_MR_UNKNOWN_ME &&
	       nt[1].cls == 11 && nt[1].inst == 0x0103 && nt[1].count == 2 && nt[1].result == OMCI_MR_UNKNOWN_ME_INST,
	       "accept record: every request answered done and not carried out, with omcid's own answer");
	sb_init(&sb, buf, sizeof buf);
	rb = omcid_rbjson_init(&j, &sb, true);
	rb->table_open(rb->u, NULL);
	omcid_test_persona_render(rb);
	rb->table_close(rb->u);
	expect(!sb.overflow && strstr(buf, "\"name\":null") && omcid_test_cell_in_force(buf, "unsupported", "\"value\":\"default\"") &&
	       strstr(buf, "\"accepted_unapplied\":3") && strstr(buf, "\"class\":292") && strstr(buf, "\"action\":\"set\""),
	       "accept record: persona.json's persona says the default policy (its row unsupported), the count and the requests");
	if (!omcid_test_cell_in_force(buf, "unsupported", "\"value\":\"default\""))
		SAY("  %s\n", buf);
	/* the Connection assistant scopes the record to the current set-up by last_s (the newest request of each entry, on
	 * omcid's clock); the record outlives MIB resets, so at its cap the entry whose newest request is the oldest gives way */ /*@ W1071 */
	omcid_persona_clock_set(fake_now);
	g_fake_ms = 7400;
	c[0] = 0x80;
	(void)olt(OMCI_ACT_SET, 11, 0x0103, c, 3);
	n = omcid_persona_notes(&nt, &total);
	expect(n == 2 && total == 4 && nt[1].count == 3 && nt[1].last_s == 7 && nt[0].last_s == 0,
	       "accept record: each entry stamped with its newest request (last_s, omcid's clock in s)");
	for (u16 i = 0; i < 31; i++) {
		g_fake_ms = 8000u + 1000u * i;
		(void)olt(OMCI_ACT_SET, 11, (u16)(0x0201 + 0x100 * i), c, 3);
	}
	n = omcid_persona_notes(&nt, &total);
	{
		bool old = false, newest = false, mid = false;
		for (u32 i = 0; i < n; i++) {
			old = old || nt[i].cls == 292;
			newest = newest || (nt[i].cls == 11 && nt[i].inst == 0x2001 && nt[i].last_s == 38);
			mid = mid || (nt[i].cls == 11 && nt[i].inst == 0x0103 && nt[i].last_s == 7);
		}
		expect(n == OMCID_PERSONA_NOTES && total == 35 && !old && newest && mid,
		       "accept record: at the cap the entry whose newest request is the oldest gives way, the total counts all");
	}
	sb_init(&sb, buf, sizeof buf);
	rb = omcid_rbjson_init(&j, &sb, true);
	rb->table_open(rb->u, NULL);
	omcid_test_persona_render(rb);
	rb->table_close(rb->u);
	expect(!sb.overflow && strstr(buf, "\"last_s\":38") && strstr(buf, "\"accepted_unapplied\":35"),
	       "accept record: omcid.json persona carries each entry's last_s");
	omcid_persona_clock_set(NULL);
}
OMCID_UTEST(t_accept_record);
